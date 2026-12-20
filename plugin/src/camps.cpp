// Camps in the game: the location's cleared flag, the strongbox, the supply cache, wary outlaws, supply caravans on the
// road. The world (core/src/world_camps.cpp) decides; this file only looks at the game and reports what the player did.
//
// Everything here runs on the main thread from ticker.cpp; event sinks only queue. Optional parts are switched in
// Data/SKSE/Plugins/Grudgeborn/Grudgeborn.ini ([Camps]).
#include "state.h"

#include <fstream>
#include <nlohmann/json.hpp>
#include <random>
#include <set>

namespace grudge::camps {
namespace {

// ---- settings ----------------------------------------------------------------------------------------------------

struct Settings {
    bool clearing = true;      // follow the game's cleared flag
    bool treasury = true;      // stock strongboxes with the outfit's coin
    bool supplies = true;      // supply caches can be burned, emptied, their horses killed
    bool wary = true;          // outlaw camps start wary instead of hostile
    bool caravans = true;      // supply caravans on the roads
    int treasuryGuards = 2;
    float suspicionRate = 1.0f;
};
Settings g_ini;

void ReadIni() {
    std::ifstream in("Data/SKSE/Plugins/Grudgeborn/Grudgeborn.ini");
    std::string line, section;
    while (std::getline(in, line)) {
        if (auto c = line.find_first_of(";#"); c != std::string::npos) line.erase(c);
        auto trim = [](std::string s) {
            s.erase(0, s.find_first_not_of(" \t\r"));
            s.erase(s.find_last_not_of(" \t\r") + 1);
            return s;
        };
        line = trim(line);
        if (line.empty()) continue;
        if (line.front() == '[') { section = trim(line.substr(1, line.find(']') - 1)); continue; }
        const auto eq = line.find('=');
        if (eq == std::string::npos || section != "Camps") continue;
        const std::string key = trim(line.substr(0, eq)), val = trim(line.substr(eq + 1));
        const bool on = val == "1" || val == "true";
        if (key == "bClearing") g_ini.clearing = on;
        else if (key == "bTreasury") g_ini.treasury = on;
        else if (key == "bSupplies") g_ini.supplies = on;
        else if (key == "bWaryCamps") g_ini.wary = on;
        else if (key == "bCaravans") g_ini.caravans = on;
        else if (key == "iTreasuryGuards") g_ini.treasuryGuards = std::clamp(std::atoi(val.c_str()), 0, 6);
        else if (key == "fSuspicionRate") g_ini.suspicionRate = std::clamp(static_cast<float>(std::atof(val.c_str())), 0.1f, 10.0f);
    }
    spdlog::info("camps: clearing {} treasury {} supplies {} wary {} caravans {}", g_ini.clearing, g_ini.treasury, g_ini.supplies, g_ini.wary, g_ini.caravans);
}

// ---- forms (data/forms.json, from tools/resolve_forms.py) ----------------------------------------------------------

RE::TESForm* LookupFormString(const std::string& s) {
    const auto colon = s.rfind(':');
    auto* dh = RE::TESDataHandler::GetSingleton();
    if (colon == std::string::npos || !dh) return nullptr;
    const auto id = static_cast<RE::FormID>(std::strtoul(s.c_str() + colon + 1, nullptr, 16));
    return dh->LookupForm(id, s.substr(0, colon));
}

struct Forms {
    std::unordered_map<std::string, std::vector<RE::TESBoundObject*>> spawn;
    RE::TESBoundObject* cart = nullptr;
    RE::TESBoundObject* barrel = nullptr;
    RE::TESBoundObject* sack = nullptr;
    RE::TESBoundObject* horse = nullptr;
    RE::TESBoundObject* packHorse = nullptr;
    RE::TESBoundObject* gold = nullptr;
    RE::BGSLocationRefType* bossBox = nullptr;
    RE::BGSKeyword* fire = nullptr;
};
Forms g_forms;

void ReadForms() {
    std::ifstream in("Data/SKSE/Plugins/Grudgeborn/forms.json", std::ios::binary);
    if (!in) {
        spdlog::warn("camps: no forms.json - caravans and strongbox coin stay off");
        return;
    }
    nlohmann::json j;
    try {
        j = nlohmann::json::parse(in);
    } catch (const std::exception& e) {
        spdlog::error("camps: forms.json: {}", e.what());
        return;
    }
    for (auto& [outfit, list] : j.value("spawnBases", nlohmann::json::object()).items())
        for (const auto& f : list)
            if (auto* b = LookupFormString(f.get<std::string>()); b && b->IsBoundObject()) g_forms.spawn[outfit].push_back(static_cast<RE::TESBoundObject*>(b));
    const auto props = j.value("props", nlohmann::json::object());
    auto bound = [&](const char* key) -> RE::TESBoundObject* {
        auto* f = props.contains(key) ? LookupFormString(props[key].get<std::string>()) : nullptr;
        if (!f || !f->IsBoundObject()) spdlog::warn("camps: prop {} not found", key);
        return f && f->IsBoundObject() ? static_cast<RE::TESBoundObject*>(f) : nullptr;
    };
    g_forms.cart = bound("cart");
    g_forms.barrel = bound("barrel");
    g_forms.sack = bound("sack");
    g_forms.horse = bound("horse");
    g_forms.packHorse = bound("packHorse");
    g_forms.gold = bound("gold");
    auto form = [&](const char* key) { return props.contains(key) ? LookupFormString(props[key].get<std::string>()) : nullptr; };
    if (auto* f = form("bossContainerType")) g_forms.bossBox = f->As<RE::BGSLocationRefType>();
    if (auto* f = form("fireKeyword")) g_forms.fire = f->As<RE::BGSKeyword>();
    spdlog::info("camps: spawn bases for {} outfits", g_forms.spawn.size());
}

std::mt19937& Rng() {
    static std::mt19937 r{ std::random_device{}() };
    return r;
}
float Rand(float a, float b) { return std::uniform_real_distribution<float>(a, b)(Rng()); }

// ---- queued events (sinks) -----------------------------------------------------------------------------------------

struct Pending {
    enum class Kind { Taken, Hit, Death } kind;
    RE::FormID from = 0, to = 0, base = 0;
    int count = 0;
    RE::FormID target = 0, source = 0;
    bool byPlayer = false;
};
std::mutex g_mutex;
std::vector<Pending> g_pending;

void Queue(Pending p) {
    std::lock_guard lock(g_mutex);
    if (g_pending.size() < 256) g_pending.push_back(p);
}

struct ContainerSink : RE::BSTEventSink<RE::TESContainerChangedEvent> {
    RE::BSEventNotifyControl ProcessEvent(const RE::TESContainerChangedEvent* e, RE::BSTEventSource<RE::TESContainerChangedEvent>*) override {
        auto* player = RE::PlayerCharacter::GetSingleton();
        if (e && player && e->newContainer == player->GetFormID() && e->oldContainer && e->itemCount > 0)
            Queue({ Pending::Kind::Taken, e->oldContainer, e->newContainer, e->baseObj, e->itemCount });
        return RE::BSEventNotifyControl::kContinue;
    }
};

struct HitSink : RE::BSTEventSink<RE::TESHitEvent> {
    RE::BSEventNotifyControl ProcessEvent(const RE::TESHitEvent* e, RE::BSTEventSource<RE::TESHitEvent>*) override {
        auto* player = RE::PlayerCharacter::GetSingleton();
        if (e && e->target && e->cause && e->cause.get() == player)
            Queue({ .kind = Pending::Kind::Hit, .target = e->target->GetFormID(), .source = e->source, .byPlayer = true });
        return RE::BSEventNotifyControl::kContinue;
    }
};

struct DeathSink : RE::BSTEventSink<RE::TESDeathEvent> {
    RE::BSEventNotifyControl ProcessEvent(const RE::TESDeathEvent* e, RE::BSTEventSource<RE::TESDeathEvent>*) override {
        auto* player = RE::PlayerCharacter::GetSingleton();
        if (e && e->dead && e->actorDying)
            Queue({ .kind = Pending::Kind::Death, .target = e->actorDying->GetFormID(), .byPlayer = e->actorKiller && e->actorKiller.get() == player });
        return RE::BSEventNotifyControl::kContinue;
    }
};

// ---- locations ----------------------------------------------------------------------------------------------------

std::unordered_map<std::string, RE::BGSLocation*> g_locCache;

RE::BGSLocation* LocationOf(const gb::CampView& v) {
    const std::string& key = v.location.empty() ? v.form : v.location;
    if (auto it = g_locCache.find(key); it != g_locCache.end()) return it->second;
    RE::BGSLocation* loc = v.location.empty() ? nullptr : RE::TESForm::LookupByEditorID<RE::BGSLocation>(v.location);
    if (!loc && !v.form.empty())
        if (auto* f = LookupFormString(v.form)) loc = f->As<RE::BGSLocation>();
    if (!loc) spdlog::warn("camps: {} - location {} / {} not found", v.name, v.location, v.form);
    g_locCache[key] = loc;
    return loc;
}

bool Within(RE::BGSLocation* inner, RE::BGSLocation* camp) {
    for (auto* l = inner; l; l = l->parentLoc)
        if (l == camp) return true;
    return false;
}

bool InCampLoc(RE::TESObjectREFR* ref, RE::BGSLocation* camp) { return ref && camp && Within(ref->GetCurrentLocation(), camp); }

const gb::OutfitDef* OutfitDef(const std::string& key) {
    for (const auto& d : S().data.outfits)
        if (d.outfit.key == key) return &d;
    return nullptr;
}

bool InOutfit(RE::Actor* a, const std::string& outfitKey) {
    const auto* def = OutfitDef(outfitKey);
    if (!def || !a) return false;
    for (const auto& k : factions::KeysOf(a))
        if (std::ranges::find(def->outfit.gameFactions, k) != def->outfit.gameFactions.end()) return true;
    return false;
}

// ---- spawning --------------------------------------------------------------------------------------------------------

void ApplyOutlaw(RE::Actor* a, const std::string& outfitKey) {
    // Outlaws stay outlaws: in their outfit's factions, in no crime faction, so killing them is no crime.
    const auto* def = OutfitDef(outfitKey);
    if (!a || !def) return;
    for (const auto& key : def->outfit.gameFactions)
        if (auto* f = RE::TESForm::LookupByEditorID<RE::TESFaction>(key)) a->AddToFaction(f, 0);
    if (a->GetCrimeFaction()) {
        if (auto* fc = a->extraList.GetByType<RE::ExtraFactionChanges>()) fc->crimeFaction = nullptr;
        if (a->GetCrimeFaction()) spdlog::warn("camps: {:08X} keeps crime faction {:08X} from its base", a->GetFormID(), a->GetCrimeFaction()->GetFormID());
    }
}

RE::Actor* PlaceAt(const gb::SpawnRequest& req, RE::TESObjectREFR* anchor, const RE::NiPoint3& pos) {
    auto* base = req.gameBase ? RE::TESForm::LookupByID<RE::TESBoundObject>(req.gameBase) : nullptr;
    if (!base) base = SpawnBaseFor(req.outfitKey);
    if ((!base && req.person == gb::kNoPerson) || !anchor) {
        spdlog::info("camps: no actor base for {} ({})", req.displayName, req.outfitKey);
        return nullptr;
    }
    const auto body = bodies::Take(req, base, anchor);  // a named man's own body if he has one
    auto* a = body.actor;
    if (!a) return nullptr;
    if (!body.inView) {
        a->SetPosition(pos, true);
        a->MoveToNearestNavmesh();
    }
    a->SetDisplayName(req.displayName.c_str(), true);
    if (req.outlaw) ApplyOutlaw(a, req.outfitKey);
    recruit::Dress(a, req);
    gear::Apply(a, req.gear);
    if (S().sim) S().sim->onSpawned(req.requestId, a->GetFormID());
    spdlog::info("camps: {} {} ({}) as {:08X}", req.role, req.displayName, req.outfitKey, a->GetFormID());
    return a;
}

RE::NiPoint3 Around(const RE::NiPoint3& c, float minR, float maxR) {
    const float ang = Rand(0, 2 * RE::NI_PI), r = Rand(minR, maxR);
    return { c.x + std::sin(ang) * r, c.y + std::cos(ang) * r, c.z };
}

// ---- the strongbox ----------------------------------------------------------------------------------------------------

RE::TESObjectREFR* FindStrongbox(const gb::CampView& v, RE::BGSLocation* loc) {
    if (!v.strongbox.empty())
        if (auto* f = LookupFormString(v.strongbox))
            if (auto* r = f->As<RE::TESObjectREFR>()) return r;
    if (loc && g_forms.bossBox)
        for (const auto& sr : loc->specialRefs)
            if (sr.type == g_forms.bossBox)
                if (auto* r = RE::TESForm::LookupByID<RE::TESObjectREFR>(sr.refData.refID)) return r;
    // Fallback: a chest in the player's cell inside the camp, locked ones first.
    RE::TESObjectREFR* best = nullptr;
    auto* cell = RE::PlayerCharacter::GetSingleton()->GetParentCell();
    if (!cell) return nullptr;
    cell->ForEachReference([&](RE::TESObjectREFR* r) {
        auto* b = r ? r->GetBaseObject() : nullptr;
        if (!b || !b->Is(RE::FormType::Container) || !InCampLoc(r, loc)) return RE::BSContainer::ForEachResult::kContinue;
        const std::string_view n = r->GetDisplayFullName() ? r->GetDisplayFullName() : "";
        if (n.find("Chest") == n.npos && n.find("Strongbox") == n.npos) return RE::BSContainer::ForEachResult::kContinue;
        if (!best || (r->IsLocked() && !best->IsLocked())) best = r;
        return RE::BSContainer::ForEachResult::kContinue;
    });
    return best;
}

int GoldIn(RE::TESObjectREFR* box) {
    if (!box || !g_forms.gold) return 0;
    auto counts = box->GetInventoryCounts();
    auto it = counts.find(g_forms.gold);
    return it == counts.end() ? 0 : it->second;
}

void HandleTreasury(const gb::CampView& v, RE::BGSLocation* loc, bool here) {
    auto& sim = *S().sim;
    if (!g_forms.gold) return;
    // The treasury moved away: whatever coin of theirs is left goes with it (never in front of the player).
    if (!v.treasury && v.stocked > 0 && v.strongboxRef) {
        if (here) return;
        auto* box = RE::TESForm::LookupByID<RE::TESObjectREFR>(v.strongboxRef);
        if (box && box->Is3DLoaded()) {
            const int n = std::min(GoldIn(box), v.stocked);
            if (n > 0) box->RemoveItem(g_forms.gold, n, RE::ITEM_REMOVE_REASON::kRemove, nullptr, nullptr);
            sim.campEvent({ .kind = gb::CampEvent::Kind::CoinStocked, .camp = v.index, .amount = 0, .ref = v.strongboxRef });
        }
        return;
    }
    if (!v.treasury || v.holderKey.empty() || v.treasuryCoin <= 0) return;
    auto* box = FindStrongbox(v, loc);
    if (!box || !box->Is3DLoaded()) return;
    if (v.stocked > 0 && v.strongboxRef == box->GetFormID()) return;  // already done this visit (or an earlier one)
    box->AddObjectToContainer(g_forms.gold, nullptr, v.treasuryCoin, nullptr);
    sim.campEvent({ .kind = gb::CampEvent::Kind::CoinStocked, .camp = v.index, .amount = v.treasuryCoin, .ref = box->GetFormID() });
    spdlog::info("camps: {} keep {} septims at {} ({:08X})", v.holderKey, v.treasuryCoin, v.name, box->GetFormID());
    // Extra guards on the strongbox.
    for (const auto& req : sim.campGuards(v.index, g_ini.treasuryGuards)) PlaceAt(req, box, Around(box->GetPosition(), 150, 350));
}

// ---- quest gates ----------------------------------------------------------------------------------------------------

}  // namespace

bool QuestDone(const std::string& questForm, int stage) {
    auto* f = LookupFormString(questForm);
    auto* q = f ? f->As<RE::TESQuest>() : nullptr;
    if (!q) return false;  // unknown quest (a master missing): keep the place closed
    return q->IsCompleted() || q->GetCurrentStageID() >= stage;
}

bool CampOpen(const gb::CampView& v) {
    return v.gateForm.empty() || QuestDone(v.gateForm, v.gateStage);
}

namespace {

// ---- the supply cache ---------------------------------------------------------------------------------------------------

struct Cache {
    int camp = -1;
    std::set<RE::FormID> containers;  // barrels and sacks
    std::set<RE::FormID> horses;
    std::set<RE::FormID> gone;        // already counted as destroyed
    int total = 0;
};
Cache g_cache;

bool IsSupplyContainer(RE::TESObjectREFR* r) {
    auto* b = r ? r->GetBaseObject() : nullptr;
    if (!b || !b->Is(RE::FormType::Container)) return false;
    const std::string_view n = r->GetDisplayFullName() ? r->GetDisplayFullName() : "";
    return n.find("Barrel") != n.npos || n.find("Sack") != n.npos || n.find("Crate") != n.npos;
}

void ScanCache(const gb::CampView& v, RE::BGSLocation* loc) {
    auto* player = RE::PlayerCharacter::GetSingleton();
    g_cache = {};
    g_cache.camp = v.index;
    auto visit = [&](RE::TESObjectREFR* r) {
        if (!r || r->IsDisabled() || !InCampLoc(r, loc)) return RE::BSContainer::ForEachResult::kContinue;
        if (auto* a = r->As<RE::Actor>()) {
            if (!a->IsDead() && a->HasKeywordString("ActorTypeHorse") && !a->IsPlayerTeammate()) g_cache.horses.insert(a->GetFormID());
        } else if (IsSupplyContainer(r)) {
            g_cache.containers.insert(r->GetFormID());
        }
        return RE::BSContainer::ForEachResult::kContinue;
    };
    if (auto* cell = player->GetParentCell(); cell && cell->IsInteriorCell()) cell->ForEachReference(visit);
    else if (auto* tes = RE::TES::GetSingleton()) tes->ForEachReferenceInRange(player, 8000.0f, visit);
    // None here: the outfit keeps a barrel and a sack by the strongbox (not the Falmer: their hives keep what they keep).
    if (g_cache.containers.empty() && !v.dweller && g_forms.barrel && g_forms.sack) {
        if (auto* box = FindStrongbox(v, loc); box && box->Is3DLoaded()) {
            for (auto* base : { g_forms.barrel, g_forms.sack }) {
                auto ref = box->PlaceObjectAtMe(base, false);
                if (!ref) continue;
                ref->SetPosition(Around(box->GetPosition(), 90, 140));
                g_cache.containers.insert(ref->GetFormID());
            }
        }
    }
    g_cache.total = static_cast<int>(g_cache.containers.size()) + static_cast<int>(g_cache.horses.size());
    spdlog::info("camps: {} supply cache at {}: {} containers, {} horses", v.holderKey, v.name, g_cache.containers.size(), g_cache.horses.size());
}

void Destroyed(RE::FormID what, float weight) {
    if (g_cache.camp < 0 || g_cache.total <= 0 || g_cache.gone.contains(what)) return;
    g_cache.gone.insert(what);
    S().sim->campEvent({ .kind = gb::CampEvent::Kind::SuppliesDestroyed, .camp = g_cache.camp, .share = weight / static_cast<float>(g_cache.total) });
}

bool IsFire(RE::FormID source) {
    auto* f = RE::TESForm::LookupByID(source);
    auto* m = f ? f->As<RE::MagicItem>() : nullptr;
    if (!m || !g_forms.fire) return false;
    for (auto* eff : m->effects)
        if (eff && eff->baseEffect && eff->baseEffect->HasKeyword(g_forms.fire)) return true;
    return false;
}

// ---- wary camps -------------------------------------------------------------------------------------------------------

struct Wary {
    float suspicion = 0;
    int stage = 0;
    bool hostile = false;
    std::vector<RE::FormID> corpses;
};
std::unordered_map<int, Wary> g_wary;
std::unordered_map<RE::FormID, float> g_aggression;  // wary men -> their own aggression (saved in the co-save)
int g_waryCamp = -1;

void Restore(RE::FormID id, float value) {
    if (auto* a = RE::TESForm::LookupByID<RE::Actor>(id)) a->AsActorValueOwner()->SetBaseActorValue(RE::ActorValue::kAggression, value);
}

void RestoreAll() {
    for (auto [id, v] : g_aggression) Restore(id, v);
    g_aggression.clear();
}

void TurnHostile(const gb::CampView& v, Wary& w, const char* why) {
    if (w.hostile) return;
    w.hostile = true;
    auto* player = RE::PlayerCharacter::GetSingleton();
    for (auto [id, value] : g_aggression) {
        Restore(id, value);
        if (auto* a = RE::TESForm::LookupByID<RE::Actor>(id); a && !a->IsDead() && a->RequestDetectionLevel(player) > 0) a->StartCombat(player);
    }
    g_aggression.clear();
    const auto* def = OutfitDef(v.holderKey);
    ui::Notice("camp.turned", std::format("{} at {} turn on you ({}).", def ? def->outfit.name : v.holderKey, v.name, why));
    spdlog::info("camps: {} hostile ({})", v.name, why);
}

void TickWary(const gb::CampView& v, RE::BGSLocation* loc, float dtReal) {
    auto* player = RE::PlayerCharacter::GetSingleton();
    Wary& w = g_wary[v.index];
    if (w.hostile) return;
    bool seen = false;
    float closest = 1e9f;
    std::vector<RE::Actor*> men;
    RE::ProcessLists::GetSingleton()->ForEachHighActor([&](RE::Actor* a) {
        if (!a || a == player || a->IsDead() || a->IsPlayerTeammate() || !InCampLoc(a, loc)) return RE::BSContainer::ForEachResult::kContinue;
        auto* base = a->GetActorBase();
        if ((base && people::IsNamed(a)) || !InOutfit(a, v.holderKey)) return RE::BSContainer::ForEachResult::kContinue;
        men.push_back(a);
        return RE::BSContainer::ForEachResult::kContinue;
    });
    for (auto* a : men) {
        if (a->IsInCombat() && a->IsHostileToActor(player) && !g_aggression.contains(a->GetFormID())) {
            TurnHostile(v, w, "already fighting");
            return;
        }
        if (!g_aggression.contains(a->GetFormID())) {
            auto* av = a->AsActorValueOwner();
            g_aggression[a->GetFormID()] = av->GetBaseActorValue(RE::ActorValue::kAggression);
            av->SetBaseActorValue(RE::ActorValue::kAggression, 0);  // Unaggressive: they fight back, they don't start it
            if (a->IsInCombat()) a->StopCombat();
        }
        if (a->RequestDetectionLevel(player) > 0) {
            seen = true;
            closest = std::min(closest, a->GetPosition().GetDistance(player->GetPosition()));
        }
    }
    // A body found turns them.
    for (RE::FormID id : w.corpses) {
        auto* body = RE::TESForm::LookupByID<RE::TESObjectREFR>(id);
        if (!body) continue;
        for (auto* a : men) {
            bool dummy = false;
            if (a->GetPosition().GetDistance(body->GetPosition()) < 1500.0f && a->HasLineOfSight(body, dummy)) {
                TurnHostile(v, w, "they found a body");
                return;
            }
        }
    }
    // Suspicion: faster up close and in daylight; sneaking, night and foul weather slow it.
    if (seen) {
        float rate = 0.06f * g_ini.suspicionRate;
        rate *= closest < 600 ? 2.0f : closest < 1400 ? 1.0f : 0.4f;
        if (player->IsSneaking()) rate *= 0.4f;
        const float hour = RE::Calendar::GetSingleton()->GetHour();
        if (hour >= 21.0f || hour < 5.0f) rate *= 0.6f;
        if (auto* sky = RE::Sky::GetSingleton(); sky && (sky->IsRaining() || sky->IsSnowing())) rate *= 0.7f;
        w.suspicion += rate * dtReal;
    } else {
        w.suspicion = std::max(0.0f, w.suspicion - 0.01f * dtReal);
    }
    const auto* def = OutfitDef(v.holderKey);
    const std::string who = def ? def->outfit.name : v.holderKey;
    if (w.stage < 1 && w.suspicion >= 0.33f) {
        w.stage = 1;
        ui::Notice("camp.alert", std::format("{} at {} have noticed you.", who, v.name));
    } else if (w.stage < 2 && w.suspicion >= 0.66f) {
        w.stage = 2;
        ui::Notice("camp.alert", std::format("{} at {} are growing suspicious.", who, v.name));
    }
    if (w.suspicion >= 1.0f) TurnHostile(v, w, "suspicion");
}

// ---- caravans on the road -----------------------------------------------------------------------------------------------

struct ActiveCaravan {
    std::uint32_t id = 0;
    std::vector<RE::FormID> riders, props;
    RE::FormID cart = 0, sack = 0;
    bool raided = false;
    float farFor = 0;
};
ActiveCaravan g_caravan;
std::deque<RE::NiPoint3> g_trail;  // the player's road, a point every ~2 s
float g_trailClock = 0, g_caravanClock = 0;

void PlaceCaravan(const gb::CaravanEncounter& enc) {
    auto* player = RE::PlayerCharacter::GetSingleton();
    // A point on the road the player just rode, ~80-120 m back, the cart pulled over to the side.
    const auto here = player->GetPosition();
    std::size_t at = g_trail.size();
    for (std::size_t i = g_trail.size(); i-- > 1;) {
        const float d = g_trail[i].GetDistance(here);
        if (d > 5600.0f && d < 8400.0f) { at = i; break; }
    }
    if (at >= g_trail.size()) return;
    const RE::NiPoint3 spot = g_trail[at];
    RE::NiPoint3 dir = g_trail[at + 1 < g_trail.size() ? at + 1 : at] - g_trail[at > 0 ? at - 1 : at];
    const float len = std::sqrt(dir.x * dir.x + dir.y * dir.y);
    if (len < 1.0f) return;
    dir = { dir.x / len, dir.y / len, 0 };
    const RE::NiPoint3 side{ dir.y, -dir.x, 0 };
    const float heading = std::atan2(dir.x, dir.y);
    auto at3 = [&](float s, float f) { return RE::NiPoint3{ spot.x + side.x * s + dir.x * f, spot.y + side.y * s + dir.y * f, spot.z }; };

    g_caravan = {};
    g_caravan.id = enc.caravan;
    if (g_forms.cart) {
        if (auto ref = player->PlaceObjectAtMe(g_forms.cart, false)) {
            ref->SetPosition(at3(380, 0));
            ref->SetAngle({ 0, 0, heading });
            g_caravan.cart = ref->GetFormID();
            g_caravan.props.push_back(ref->GetFormID());
        }
    }
    if (g_forms.sack) {
        if (auto ref = player->PlaceObjectAtMe(g_forms.sack, false)) {
            ref->SetPosition(at3(300, -160));
            if (g_forms.gold && enc.coin > 0) ref->AddObjectToContainer(g_forms.gold, nullptr, enc.coin, nullptr);
            g_caravan.sack = ref->GetFormID();
            g_caravan.props.push_back(ref->GetFormID());
        }
    }
    if (auto* horse = g_forms.packHorse ? g_forms.packHorse : g_forms.horse) {
        if (auto ref = player->PlaceObjectAtMe(horse, false); ref && ref->As<RE::Actor>()) {
            ref->As<RE::Actor>()->SetPosition(at3(380, 260), true);
            g_caravan.props.push_back(ref->GetFormID());
        }
    }
    float f = -250;
    for (const auto& req : enc.riders) {
        if (auto* a = PlaceAt(req, player, at3(Rand(-150, 150), f))) {
            g_caravan.riders.push_back(a->GetFormID());
            if (enc.hostile) a->StartCombat(player);
        }
        f += 160;
    }
    const auto* def = OutfitDef(enc.outfitKey);
    spdlog::info("camps: caravan {} of {} on the road ({} riders) from {} to {}", enc.caravan, enc.outfitKey, g_caravan.riders.size(), enc.from, enc.to);
    ui::Notice("caravan", std::format("A supply cart of {} is on the road behind you.", def ? def->outfit.name : enc.outfitKey));
}

void TickCaravan(float dtReal) {
    if (!g_caravan.id) return;
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (!g_caravan.raided) {
        int dead = 0;
        for (RE::FormID id : g_caravan.riders)
            if (auto* a = RE::TESForm::LookupByID<RE::Actor>(id); !a || a->IsDead()) ++dead;
        if (!g_caravan.riders.empty() && dead * 2 >= static_cast<int>(g_caravan.riders.size())) {
            g_caravan.raided = true;
            S().sim->campEvent({ .kind = gb::CampEvent::Kind::CaravanRaided, .caravan = g_caravan.id, .byPlayer = true });
        }
    }
    auto* cart = RE::TESForm::LookupByID<RE::TESObjectREFR>(g_caravan.cart ? g_caravan.cart : g_caravan.sack);
    const float dist = cart ? cart->GetPosition().GetDistance(player->GetPosition()) : 1e9f;
    g_caravan.farFor = dist > 12000.0f ? g_caravan.farFor + dtReal : 0.0f;
    if (g_caravan.farFor > 30.0f) {
        // Gone down the road: tidy up what we placed (bodies stay for the game to clean).
        for (RE::FormID id : g_caravan.props)
            if (auto* r = RE::TESForm::LookupByID<RE::TESObjectREFR>(id)) { r->Disable(); r->SetDelete(true); }
        for (RE::FormID id : g_caravan.riders)
            if (auto* a = RE::TESForm::LookupByID<RE::Actor>(id); a && !a->IsDead()) bodies::Dismiss(a);  // a named rider's body is kept
        g_caravan = {};
    }
}

// ---- the tick ---------------------------------------------------------------------------------------------------------

float g_pollClock = 0;
std::chrono::steady_clock::time_point g_lastTick;

int CurrentCamp(const std::vector<gb::CampView>& views, RE::BGSLocation** outLoc) {
    auto* here = RE::PlayerCharacter::GetSingleton()->GetCurrentLocation();
    if (!here) return -1;
    for (const auto& v : views) {
        auto* loc = LocationOf(v);
        if (loc && Within(here, loc)) {
            *outLoc = loc;
            return v.index;
        }
    }
    return -1;
}

void Drain(const std::vector<gb::CampView>& views) {
    std::vector<Pending> todo;
    {
        std::lock_guard lock(g_mutex);
        todo.swap(g_pending);
    }
    auto& sim = *S().sim;
    for (const auto& p : todo) {
        switch (p.kind) {
        case Pending::Kind::Taken:
            if (g_forms.gold && p.base == g_forms.gold->GetFormID()) {
                for (const auto& v : views)
                    if (v.strongboxRef == p.from && v.stocked > 0) sim.campEvent({ .kind = gb::CampEvent::Kind::CoinTaken, .camp = v.index, .amount = std::min(p.count, v.stocked) });
            }
            if (g_caravan.id && !g_caravan.raided && p.from == g_caravan.sack) {
                g_caravan.raided = true;
                sim.campEvent({ .kind = gb::CampEvent::Kind::CaravanRaided, .caravan = g_caravan.id, .byPlayer = true });
            }
            if (g_cache.containers.contains(p.from)) {
                auto* r = RE::TESForm::LookupByID<RE::TESObjectREFR>(p.from);
                if (r && r->GetInventoryCounts().empty()) Destroyed(p.from, 1.0f);  // emptied
            }
            break;
        case Pending::Kind::Hit:
            if (g_cache.containers.contains(p.target) && IsFire(p.source)) Destroyed(p.target, 1.0f);  // set alight
            if (g_aggression.contains(p.target) && g_waryCamp >= 0) {
                auto* a = RE::TESForm::LookupByID<RE::Actor>(p.target);
                const auto& v = views[static_cast<std::size_t>(g_waryCamp)];
                // A blow they survive alerts the camp; a killing blow leaves a body for them to find.
                if (a && !a->IsDead()) TurnHostile(v, g_wary[g_waryCamp], "you attacked them");
            }
            break;
        case Pending::Kind::Death:
            if (g_cache.horses.contains(p.target)) Destroyed(p.target, 1.0f);
            if (g_aggression.contains(p.target) && g_waryCamp >= 0) {
                g_wary[g_waryCamp].corpses.push_back(p.target);
                g_aggression.erase(p.target);
            }
            break;
        }
    }
}

}  // namespace

RE::TESBoundObject* SpawnBaseFor(const std::string& outfitKey) {
    auto it = g_forms.spawn.find(outfitKey);
    if (it == g_forms.spawn.end() || it->second.empty()) return nullptr;
    return it->second[std::uniform_int_distribution<std::size_t>(0, it->second.size() - 1)(Rng())];
}

void MakeOutlaw(RE::Actor* a, const std::string& outfitKey) { ApplyOutlaw(a, outfitKey); }

void Install() {
    ReadIni();
    ReadForms();
    auto* events = RE::ScriptEventSourceHolder::GetSingleton();
    if (!events) return;
    static ContainerSink container;
    static HitSink hit;
    static DeathSink death;
    events->AddEventSink<RE::TESContainerChangedEvent>(&container);
    events->AddEventSink<RE::TESHitEvent>(&hit);
    events->AddEventSink<RE::TESDeathEvent>(&death);
    spdlog::info("camps: sinks installed");
}

void Tick(const gb::PlayerState& st) {
    auto& s = S();
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (!s.sim || !player) return;
    const auto now = std::chrono::steady_clock::now();
    const float dtReal = g_lastTick.time_since_epoch().count() ? std::min(2.0f, std::chrono::duration<float>(now - g_lastTick).count()) : 0.0f;
    g_lastTick = now;

    auto views = s.sim->camps();
    if (views.empty()) return;
    Drain(views);

    // The game's cleared flags, every 2 s.
    g_pollClock += dtReal;
    if (g_ini.clearing && g_pollClock >= 2.0f) {
        g_pollClock = 0;
        auto* here = player->GetCurrentLocation();
        for (const auto& v : views) {
            auto* loc = LocationOf(v);
            if (!loc) continue;
            const bool cleared = loc->IsCleared();
            if (v.gameCleared < 0) s.sim->campEvent({ .kind = gb::CampEvent::Kind::Seen, .camp = v.index, .cleared = cleared });
            else if (cleared && v.gameCleared == 0) {
                s.sim->campEvent({ .kind = gb::CampEvent::Kind::Cleared, .camp = v.index, .byPlayer = Within(here, loc) });
                spdlog::info("camps: {} cleared", v.name);
            } else if (!cleared && v.gameCleared == 1) {
                s.sim->campEvent({ .kind = gb::CampEvent::Kind::Reset, .camp = v.index });
                spdlog::info("camps: {} reset by the game", v.name);
            }
        }
        views = s.sim->camps();
    }

    RE::BGSLocation* loc = nullptr;
    int camp = CurrentCamp(views, &loc);
    // A camp its questline still seals is left as the game made it: no coin, no guards, no barrels, no wariness.
    if (camp >= 0 && !CampOpen(views[static_cast<std::size_t>(camp)])) camp = -1;
    if (camp != g_waryCamp) {
        // Left a camp: everyone back to their own temper; suspicion cools.
        RestoreAll();
        if (g_waryCamp >= 0) {
            auto& w = g_wary[g_waryCamp];
            w.suspicion *= 0.5f;
            w.stage = 0;
            w.hostile = false;
            w.corpses.clear();
        }
        g_waryCamp = camp;
        g_cache = {};
    }
    if (camp >= 0) {
        const auto& v = views[static_cast<std::size_t>(camp)];
        if (g_ini.treasury) HandleTreasury(v, loc, true);
        if (g_ini.supplies && v.supplies && !v.suppliesBurned && g_cache.camp != camp) ScanCache(v, loc);
        // The Falmer are never wary: they fall on anyone who comes down into the dark.
        if (g_ini.wary && v.outlaw && !v.dweller && !v.hostile && !v.holderKey.empty() && !st.inQuestScene) TickWary(v, loc, dtReal);
    }
    // Leftover coin in a strongbox the treasury left (another camp, loaded nearby).
    if (g_ini.treasury)
        for (const auto& v : views)
            if (!v.treasury && v.stocked > 0 && v.index != camp) HandleTreasury(v, LocationOf(v), false);

    // Supply caravans: the player's road, then a cart on it now and then.
    g_trailClock += dtReal;
    if (g_trailClock >= 2.0f) {
        g_trailClock = 0;
        auto* cell = player->GetParentCell();
        if (cell && !cell->IsInteriorCell()) {
            if (g_trail.empty() || g_trail.back().GetDistance(player->GetPosition()) > 300.0f) g_trail.push_back(player->GetPosition());
            while (g_trail.size() > 90) g_trail.pop_front();
        } else {
            g_trail.clear();
        }
    }
    TickCaravan(dtReal);
    g_caravanClock += dtReal;
    if (g_ini.caravans && !g_caravan.id && g_caravanClock >= 15.0f && camp < 0 && !st.inTown && !st.inQuestScene && st.speed > 50.0f && g_trail.size() > 10) {
        g_caravanClock = 0;
        if (auto enc = s.sim->pollCaravan(st)) PlaceCaravan(*enc);
    }
}

// ---- co-save: wary men's own aggression, so it comes back even if the game was saved in a camp ----------------------

void Save(SKSE::SerializationInterface* s) {
    if (g_aggression.empty() || !s->OpenRecord(kRecord, 1)) return;
    const auto n = static_cast<std::uint32_t>(g_aggression.size());
    s->WriteRecordData(&n, sizeof(n));
    for (auto [id, v] : g_aggression) {
        s->WriteRecordData(&id, sizeof(id));
        s->WriteRecordData(&v, sizeof(v));
    }
}

bool Load(SKSE::SerializationInterface* s, std::uint32_t type, std::uint32_t version, std::uint32_t) {
    if (type != kRecord) return false;
    std::uint32_t n = 0;
    if (version != 1 || !s->ReadRecordData(&n, sizeof(n))) return true;
    for (std::uint32_t i = 0; i < n; ++i) {
        RE::FormID id = 0, fixed = 0;
        float v = 0;
        if (!s->ReadRecordData(&id, sizeof(id)) || !s->ReadRecordData(&v, sizeof(v))) break;
        if (s->ResolveFormID(id, fixed)) Restore(fixed, v);
    }
    spdlog::info("camps: restored {} wary men's aggression", n);
    return true;
}

void Revert() {
    g_aggression.clear();
    g_wary.clear();
    g_waryCamp = -1;
    g_cache = {};
    g_caravan = {};
    g_trail.clear();
    {
        std::lock_guard lock(g_mutex);
        g_pending.clear();
    }
}

}  // namespace grudge::camps
