// Witnesses in the game (gb/witness.h): who saw a kill and what the body tells, what happens to the body afterwards, and
// the search party that walks to it. The world decides who knows what; this file only looks and reports.
#include "state.h"

#include "gb/calendar.h"

#include <random>
#include <unordered_set>

namespace grudge::witness {
namespace {

constexpr float kUnitsPerMetre = 70.0f;
constexpr float kScanRadius = 3000.0f;     // onlookers further than this saw nothing worth telling
constexpr float kSightingRadius = 2500.0f; // noticed the killer near, not the blow
constexpr float kFaceDay = 1500.0f, kFaceNight = 800.0f;
constexpr float kMovedUnits = 1000.0f;     // a body this far from where it fell was dragged away
constexpr float kPlantUnits = 300.0f;      // dropped this close to a body: left on it
constexpr float kArriveUnits = 250.0f;     // a searcher this close to the body found it
constexpr std::size_t kMaxCorpses = 40;

// Beast forms, checked against the masters (tools/list_records.py): WerewolfBeastRace, DLC1VampireBeastRace.
constexpr const char* kWerewolfRace = "Skyrim.esm:0CDD84";
constexpr const char* kVampireLordRace = "Dawnguard.esm:00283A";

// "Plugin.esm:LocalId", as data/witness.json and forms.json write them ("" for forms made in game).
std::string FormString(const RE::TESForm* f) {
    if (!f) return {};
    const auto* file = f->GetFile(0);
    if (!file) return {};
    const std::uint32_t local = file->IsLight() ? (f->GetFormID() & 0xFFF) : (f->GetFormID() & 0xFFFFFF);
    return std::format("{}:{:06X}", file->GetFilename(), local);
}

void KeywordsOf(RE::TESForm* f, std::vector<std::string>& out) {
    auto* kf = f ? f->As<RE::BGSKeywordForm>() : nullptr;
    if (!kf) return;
    kf->ForEachKeyword([&](RE::BGSKeyword* k) {
        if (k) {
            const char* id = k->GetFormEditorID();
            if (id && *id && std::ranges::find(out, std::string_view{ id }) == out.end()) out.emplace_back(id);
        }
        return RE::BSContainer::ForEachResult::kContinue;
    });
}

bool Creature(RE::Actor* a) {
    return !a->HasKeywordString("ActorTypeDragon") && (a->HasKeywordString("ActorTypeAnimal") || a->HasKeywordString("ActorTypeCreature"));
}
bool PlayerSide(RE::Actor* a) {
    auto* player = RE::PlayerCharacter::GetSingleton();
    return a && (a == player || a->IsPlayerTeammate() || a->IsCommandedActor() || people::IsFollower(a));
}
float Rand(float a, float b) {
    static std::mt19937 rng{ std::random_device{}() };
    return std::uniform_real_distribution<float>(a, b)(rng);
}
bool Night() {
    const float hour = RE::Calendar::GetSingleton()->GetHour();
    return hour >= 21.0f || hour < 5.0f;
}
std::int64_t GameHour() {
    auto* cal = RE::Calendar::GetSingleton();
    return cal ? gb::fromSkyrimHours(cal->GetHoursPassed()) : 0;
}

// ---- the killing blow ------------------------------------------------------------------------------------------------

struct LastHit {
    RE::FormID cause = 0, source = 0;
    bool projectile = false;
    std::chrono::steady_clock::time_point at;
};
std::mutex g_mutex;  // hits, corpses (sinks and the tick)
std::unordered_map<RE::FormID, LastHit> g_hits;  // by target

void Clues(RE::Actor* dying, RE::Actor* killer, gb::KillClues& c) {
    LastHit hit;
    {
        std::lock_guard lock(g_mutex);
        if (auto it = g_hits.find(dying->GetFormID()); it != g_hits.end()) {
            if (std::chrono::steady_clock::now() - it->second.at < 30s && (!killer || it->second.cause == killer->GetFormID())) hit = it->second;
            g_hits.erase(it);
        }
    }
    RE::TESForm* src = hit.source ? RE::TESForm::LookupByID(hit.source) : nullptr;
    if (!src && killer) src = killer->GetEquippedObject(false);  // no hit seen (a fall, a burn): what he held
    if (auto* spell = src ? src->As<RE::SpellItem>() : nullptr) {
        c.spell = true;
        c.shout = spell->GetSpellType() == RE::MagicSystem::SpellType::kVoicePower;
    } else if (src && src->Is(RE::FormType::Shout)) {
        c.shout = true;
    } else if (auto* weap = src ? src->As<RE::TESObjectWEAP>() : nullptr) {
        c.ranged = weap->IsBow() || weap->IsCrossbow();
        c.unarmed = weap->IsHandToHandMelee() && weap->GetWeaponType() == RE::WEAPON_TYPE::kHandToHandMelee;
        if (c.ranged && killer)
            if (auto* ammo = killer->GetCurrentAmmo()) {
                c.ammoForm = FormString(ammo);
                KeywordsOf(ammo, c.keywords);
            }
    }
    if (src) {
        c.weaponForm = FormString(src);
        KeywordsOf(src, c.keywords);
        if (const char* n = src->GetName(); n && *n) c.weaponName = n;
    }
    if (killer)
        if (const auto race = FormString(killer->GetRace()); !race.empty()) {
            c.werewolf = race == kWerewolfRace;
            c.vampireLord = race == kVampireLordRace;
        }
    c.inTown = people::InTown(dying);
    auto* cell = dying->GetParentCell();
    c.interior = cell && cell->IsInteriorCell();
}

// What the killer wore: a faceless figure in Forsworn hides is a Forsworn to those who saw him.
void Worn(RE::Actor* killer, std::vector<std::string>& forms, std::vector<std::string>& keywords) {
    if (!killer) return;
    for (auto& [obj, entry] : killer->GetInventory([](RE::TESBoundObject& o) { return o.IsArmor(); })) {
        if (!entry.second || !entry.second->IsWorn()) continue;
        if (auto s = FormString(obj); !s.empty()) forms.push_back(std::move(s));
        KeywordsOf(obj, keywords);
    }
}

// Who saw it. The victim's own people fighting beside him saw it all; others saw it if they had the killer in sight.
void Onlookers(RE::Actor* dying, RE::Actor* killer, std::vector<gb::GameEvent::Onlooker>& out) {
    auto* lists = RE::ProcessLists::GetSingleton();
    if (!lists || !killer) return;
    const bool invisible = killer->AsMagicTarget() && killer->AsMagicTarget()->HasEffectWithArchetype(RE::EffectArchetypes::ArchetypeID::kInvisibility);
    auto* cell = dying->GetParentCell();
    const float faceRange = (cell && cell->IsInteriorCell()) ? kFaceDay : Night() ? kFaceNight : kFaceDay;
    const auto at = dying->GetPosition();
    for (auto& h : lists->highActorHandles) {
        auto a = h.get();
        if (!a || a.get() == dying || a->IsDead() || Creature(a.get()) || PlayerSide(a.get()) || a->IsSummoned()) continue;
        const float d = a->GetPosition().GetDistance(at);
        if (d > kScanRadius) continue;
        const bool detects = a->RequestDetectionLevel(killer) > 0;
        if (!detects) continue;  // sneaking, invisible, or simply looking away
        bool dummy = false;
        const bool sawKill = a->HasLineOfSight(killer, dummy) || a->HasLineOfSight(dying, dummy);
        if (!sawKill && a->GetPosition().GetDistance(killer->GetPosition()) > kSightingRadius) continue;
        gb::GameEvent::Onlooker o;
        o.who = people::Describe(a.get());
        o.metres = d / kUnitsPerMetre;
        o.sawKill = sawKill;
        o.sawFace = !invisible && a->GetPosition().GetDistance(killer->GetPosition()) < faceRange;
        out.push_back(std::move(o));
    }
}

// ---- bodies ------------------------------------------------------------------------------------------------------------

struct Corpse {
    RE::FormID id = 0;
    RE::NiPoint3 fell;
    RE::FormID cell = 0;
    std::chrono::steady_clock::time_point at;
    bool moved = false, looted = false, ammoTaken = false;
};
std::vector<Corpse> g_corpses;  // the player's recent kills, newest last

void PushCorpse(gb::GameEvent::Kind kind, RE::FormID body, bool ammo = false, std::string item = {}, std::vector<std::string> keywords = {}) {
    gb::GameEvent ev{ kind, {} };
    ev.actor.gameRef = body;
    ev.ammo = ammo;
    ev.item = std::move(item);
    ev.itemKeywords = std::move(keywords);
    events::Push(std::move(ev));
}

void TickCorpses() {
    std::vector<std::pair<gb::GameEvent::Kind, RE::FormID>> out;
    {
        std::lock_guard lock(g_mutex);
        for (auto it = g_corpses.begin(); it != g_corpses.end();) {
            auto* ref = RE::TESForm::LookupByID<RE::TESObjectREFR>(it->id);
            if (!ref || ref->IsDisabled() || ref->IsMarkedForDeletion() || ref->IsDeleted()) {
                out.emplace_back(gb::GameEvent::Kind::CorpseGone, it->id);  // ash, disintegrated, eaten, cleaned away
                it = g_corpses.erase(it);
                continue;
            }
            if (!it->moved && ref->Is3DLoaded()) {
                auto* cell = ref->GetParentCell();
                if ((cell && cell->GetFormID() != it->cell) || ref->GetPosition().GetDistance(it->fell) > kMovedUnits) {
                    it->moved = true;
                    out.emplace_back(gb::GameEvent::Kind::CorpseMoved, it->id);
                }
            }
            ++it;
        }
    }
    for (auto& [kind, id] : out) PushCorpse(kind, id);
}

struct ContainerSink : RE::BSTEventSink<RE::TESContainerChangedEvent> {
    RE::BSEventNotifyControl ProcessEvent(const RE::TESContainerChangedEvent* e, RE::BSTEventSource<RE::TESContainerChangedEvent>*) override {
        auto* player = RE::PlayerCharacter::GetSingleton();
        if (!e || !player || e->itemCount <= 0) return RE::BSEventNotifyControl::kContinue;
        const RE::FormID me = player->GetFormID();
        auto* base = RE::TESForm::LookupByID(e->baseObj);
        std::unique_lock lock(g_mutex);
        auto find = [&](RE::FormID id) { return std::ranges::find(g_corpses, id, &Corpse::id); };
        if (e->newContainer == me && e->oldContainer) {  // taken from a body
            auto it = find(e->oldContainer);
            if (it == g_corpses.end()) return RE::BSEventNotifyControl::kContinue;
            const bool ammo = base && base->Is(RE::FormType::Ammo);
            if ((ammo && it->ammoTaken) || (!ammo && it->looted)) return RE::BSEventNotifyControl::kContinue;
            (ammo ? it->ammoTaken : it->looted) = true;
            const RE::FormID body = it->id;
            lock.unlock();
            PushCorpse(gb::GameEvent::Kind::CorpseLooted, body, ammo);
            return RE::BSEventNotifyControl::kContinue;
        }
        if (e->oldContainer != me) return RE::BSEventNotifyControl::kContinue;
        RE::FormID body = 0;
        if (e->newContainer) {  // put on a body
            if (auto it = find(e->newContainer); it != g_corpses.end()) body = it->id;
        } else if (auto dropped = e->reference.get()) {  // dropped beside one
            for (const auto& c : g_corpses)
                if (auto* ref = RE::TESForm::LookupByID<RE::TESObjectREFR>(c.id); ref && ref->GetPosition().GetDistance(dropped->GetPosition()) < kPlantUnits) {
                    body = c.id;
                    break;
                }
        }
        lock.unlock();
        if (!body || !base) return RE::BSEventNotifyControl::kContinue;
        std::vector<std::string> keywords;
        KeywordsOf(base, keywords);
        PushCorpse(gb::GameEvent::Kind::CorpsePlanted, body, false, FormString(base), std::move(keywords));
        return RE::BSEventNotifyControl::kContinue;
    }
};

// ---- search parties ----------------------------------------------------------------------------------------------------

struct Party {
    std::uint32_t caseId = 0;
    RE::FormID body = 0;
    std::vector<RE::FormID> men;
    std::vector<RE::NiPoint3> lastPos;
    bool hostile = false;
    bool arrived = false;
    float since = 0, stuckClock = 0, farFor = 0, releaseIn = 0;
};
std::vector<Party> g_parties;
std::unordered_set<std::uint32_t> g_placed;  // cases placed this session (never twice)
float g_clock = 0, g_corpseClock = 0;

// Actor.PathToReference: walks there on navmesh like anyone would, then his own packages again.
void PathTo(RE::Actor* a, RE::TESObjectREFR* target) {
    auto* vm = RE::BSScript::Internal::VirtualMachine::GetSingleton();
    if (!vm || !a || !target) return;
    const auto handle = vm->GetObjectHandlePolicy()->GetHandleForObject(a->GetFormType(), a);
    RE::BSTSmartPointer<RE::BSScript::IStackCallbackFunctor> none;
    vm->DispatchMethodCall(handle, "Actor", "PathToReference", RE::MakeFunctionArguments(static_cast<RE::TESObjectREFR*>(target), 0.5f), none);
}

RE::Actor* PlaceMan(const gb::SpawnRequest& req, RE::TESObjectREFR* anchor, const RE::NiPoint3& pos) {
    auto* base = req.gameBase ? RE::TESForm::LookupByID<RE::TESBoundObject>(req.gameBase) : nullptr;
    if (!base) base = camps::SpawnBaseFor(req.outfitKey);
    const auto body = bodies::Take(req, base, anchor);  // a named man's own body if he has one
    auto* a = body.actor;
    if (!a) return nullptr;
    if (!body.inView) {
        a->SetPosition(pos, true);
        a->MoveToNearestNavmesh();
    }
    if (!req.displayName.empty()) a->SetDisplayName(req.displayName.c_str(), true);
    if (req.outlaw) camps::MakeOutlaw(a, req.outfitKey);
    if (S().sim) S().sim->onSpawned(req.requestId, a->GetFormID());
    return a;
}

void Remove(RE::FormID id) {
    if (auto* a = RE::TESForm::LookupByID<RE::Actor>(id); a && !a->IsDead()) bodies::Dismiss(a);  // a kept body is only hidden
}

// A party the sim has on its way to a body near the player: put them out of sight beyond it and let them walk in.
void PlaceParties() {
    auto* player = RE::PlayerCharacter::GetSingleton();
    const std::int64_t now = GameHour();
    for (auto& sp : S().sim->searchParties(people::HoldOf(player))) {
        if (g_placed.contains(sp.caseId) || sp.men.empty() || now < sp.foundAt - 3) continue;
        auto* body = RE::TESForm::LookupByID<RE::TESObjectREFR>(sp.bodyRef);
        if (!body || !body->Is3DLoaded() || body->GetPosition().GetDistance(player->GetPosition()) > 6000.0f) continue;
        g_placed.insert(sp.caseId);
        // From the far side of the body, away from the player, and never close to him.
        const auto b = body->GetPosition(), p = player->GetPosition();
        float dx = b.x - p.x, dy = b.y - p.y;
        const float len = std::sqrt(dx * dx + dy * dy);
        if (len < 1.0f) dx = 0, dy = 1;
        else dx /= len, dy /= len;
        auto* cell = body->GetParentCell();
        const float out = (cell && cell->IsInteriorCell()) ? 2000.0f : Rand(3500.0f, 4500.0f);
        Party party;
        party.caseId = sp.caseId;
        party.body = sp.bodyRef;
        float side = -200;
        for (const auto& req : sp.men) {
            RE::NiPoint3 pos{ b.x + dx * out - dy * side, b.y + dy * out + dx * side, b.z };
            if (pos.GetDistance(p) < 3000.0f) pos = { b.x + dx * (out + 1500) - dy * side, b.y + dy * (out + 1500) + dx * side, b.z };
            side += 200;
            if (auto* a = PlaceMan(req, body, pos)) {
                party.men.push_back(a->GetFormID());
                party.lastPos.push_back(a->GetPosition());
                party.hostile |= req.hostile;
                PathTo(a, body);
            }
        }
        if (party.men.empty()) continue;  // no actor base: the sim finds the body itself
        S().sim->searchPlaced(sp.caseId);
        spdlog::info("witness: search party for {} ({}) placed: {} men", sp.victimName, sp.outfitKey, party.men.size());
        g_parties.push_back(std::move(party));
    }
}

void TickParties(float dt) {
    auto* player = RE::PlayerCharacter::GetSingleton();
    for (auto it = g_parties.begin(); it != g_parties.end();) {
        Party& pt = *it;
        pt.since += dt;
        auto* body = RE::TESForm::LookupByID<RE::TESObjectREFR>(pt.body);
        if (!pt.arrived) {
            // The player walked off: they search without him (the sim settles it after its grace).
            const float away = body ? body->GetPosition().GetDistance(player->GetPosition()) : 1e9f;
            pt.farFor = away > 8000.0f ? pt.farFor + dt : 0.0f;
            int alive = 0;
            for (RE::FormID id : pt.men)
                if (auto* a = RE::TESForm::LookupByID<RE::Actor>(id); a && !a->IsDead()) ++alive;
            if (!body || pt.farFor > 30.0f || alive == 0 || pt.since > 600.0f) {
                for (RE::FormID id : pt.men) Remove(id);
                it = g_parties.erase(it);
                continue;
            }
            pt.stuckClock += dt;
            for (std::size_t i = 0; i < pt.men.size(); ++i) {
                auto* a = RE::TESForm::LookupByID<RE::Actor>(pt.men[i]);
                if (!a || a->IsDead()) continue;
                if (a->GetPosition().GetDistance(body->GetPosition()) < kArriveUnits) pt.arrived = true;
                if (pt.stuckClock > 15.0f) {  // stood still: path again (a door, a fight that ended)
                    if (a->GetPosition().GetDistance(pt.lastPos[i]) < 100.0f && !a->IsInCombat()) PathTo(a, body);
                    pt.lastPos[i] = a->GetPosition();
                }
            }
            if (pt.stuckClock > 15.0f) pt.stuckClock = 0;
            if (pt.arrived) {
                bool seen = false;
                if (body->GetPosition().GetDistance(player->GetPosition()) < 1200.0f)
                    for (RE::FormID id : pt.men)
                        if (auto* a = RE::TESForm::LookupByID<RE::Actor>(id); a && !a->IsDead() && a->RequestDetectionLevel(player) > 0) seen = true;
                const std::string text = S().sim->searchArrived(pt.caseId, seen);
                if (!text.empty()) RE::SendHUDMessage::ShowHUDMessage(text.c_str());
                if (seen && pt.hostile)
                    for (RE::FormID id : pt.men)
                        if (auto* a = RE::TESForm::LookupByID<RE::Actor>(id); a && !a->IsDead()) a->StartCombat(player);
                pt.releaseIn = 20.0f;  // they stand over him a while, then go about their business
            }
            ++it;
            continue;
        }
        if (pt.releaseIn > 0 && (pt.releaseIn -= dt) <= 0)
            for (RE::FormID id : pt.men)
                if (auto* a = RE::TESForm::LookupByID<RE::Actor>(id); a && !a->IsDead() && !a->IsInCombat()) a->EvaluatePackage();
        if (pt.releaseIn > 0) {
            ++it;
            continue;
        }
        // Gone home: once well out of the player's way, they leave the world.
        bool left = true;
        for (RE::FormID id : pt.men) {
            auto* a = RE::TESForm::LookupByID<RE::Actor>(id);
            if (!a || a->IsDead()) continue;
            if (a->IsInCombat() || a->GetPosition().GetDistance(player->GetPosition()) < 4000.0f) left = false;
        }
        if (left) {
            for (RE::FormID id : pt.men) Remove(id);
            it = g_parties.erase(it);
            continue;
        }
        ++it;
    }
}

}  // namespace

void NoteHit(RE::Actor* target, RE::Actor* cause, const RE::TESHitEvent& e) {
    if (!target || !cause || !PlayerSide(cause)) return;
    // An enchantment's hit follows the weapon's: keep the weapon.
    if (auto* src = RE::TESForm::LookupByID(e.source); src && src->Is(RE::FormType::Enchantment)) return;
    std::lock_guard lock(g_mutex);
    g_hits[target->GetFormID()] = { cause->GetFormID(), e.source, e.projectile != 0, std::chrono::steady_clock::now() };
    if (g_hits.size() > 200) g_hits.clear();
}

void Scan(RE::Actor* dying, RE::Actor* killer, gb::GameEvent& ev) {
    if (!dying || !killer || !PlayerSide(killer)) return;
    ev.sightScanned = true;
    Clues(dying, killer, ev.clues);
    Onlookers(dying, killer, ev.seenBy);
    Worn(killer, ev.killerWore, ev.killerWoreKeywords);
    {
        std::lock_guard lock(g_mutex);
        Corpse c;
        c.id = dying->GetFormID();
        c.fell = dying->GetPosition();
        if (auto* cell = dying->GetParentCell()) c.cell = cell->GetFormID();
        c.at = std::chrono::steady_clock::now();
        std::erase_if(g_corpses, [&](const Corpse& x) { return x.id == c.id; });
        g_corpses.push_back(c);
        if (g_corpses.size() > kMaxCorpses) g_corpses.erase(g_corpses.begin());
    }
    int saw = 0;
    for (const auto& o : ev.seenBy) saw += o.sawKill ? 1 : 0;
    spdlog::info("witness: {} killed ({}); {} saw it, {} saw the killer near; weapon {}{}{}", ev.actor.gameName, ev.clues.weaponName, saw,
                 ev.seenBy.size() - saw, ev.clues.weaponForm, ev.clues.shout ? " (shout)" : "", ev.clues.inTown ? " in town" : "");
}

void Tick(const gb::PlayerState& st) {
    (void)st;
    static auto last = std::chrono::steady_clock::now();
    const auto now = std::chrono::steady_clock::now();
    const float dt = std::min(1.0f, std::chrono::duration<float>(now - last).count());
    last = now;
    if (!S().sim || !S().worldReady) return;
    if ((g_corpseClock += dt) >= 2.0f) {
        g_corpseClock = 0;
        TickCorpses();
    }
    if ((g_clock += dt) >= 1.0f) {
        const float step = g_clock;
        g_clock = 0;
        TickParties(step);
        PlaceParties();
    }
}

void Reset() {
    std::lock_guard lock(g_mutex);
    g_hits.clear();
    g_corpses.clear();
    g_parties.clear();  // men placed before a load stay as the save has them; the sim settles their search after its grace
    g_placed.clear();
}

void Install() {
    if (auto* events = RE::ScriptEventSourceHolder::GetSingleton()) {
        static ContainerSink containers;
        events->AddEventSink<RE::TESContainerChangedEvent>(&containers);
        spdlog::info("witness: corpse loot sink installed");
    }
}

}  // namespace grudge::witness
