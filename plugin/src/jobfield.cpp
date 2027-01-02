// The player's jobs out in the world (core/src/world_notices.cpp): the pack a hunt is after stands where the notice said,
// the prisoner sits bound among those who took him, the man in disguise goes about among them, and goods asked for are
// counted in the player's pack. Main thread only (the ticker); the hit sink only queues.
#include "state.h"

#include <algorithm>
#include <map>
#include <set>

namespace grudge::jobfield {
namespace {

constexpr std::uint32_t kVersion = 1;
constexpr RE::FormID kBossContainer = 0x000130F8;  // LocRefType BossContainer, as kidnap.cpp
constexpr RE::FormID kCenterMarker = 0x0001BDF1, kCaptiveMarker = 0x000130FA;  // LocRefTypes LocationCenterMarker, CaptiveMarker
constexpr RE::FormID kPrisonerFaction = 0x0AA784;  // dunPrisonerFaction: whoever lives in such places is friendly to it
constexpr RE::FormID kIdleBound = 0x0A19E4;        // IdleBoundKneesStart
constexpr RE::FormID kIdleBoundExit = 0x0A19E2;    // IdleBoundKneesExit
constexpr float kSpread = 220.0f;
constexpr float kFreeUnits = 180.0f;               // close enough to cut him loose
constexpr float kGuardUnits = 1800.0f;             // his guards standing this near
constexpr float kFightUnits = 5000.0f;             // a fight of the player's has somebody in it this near
constexpr int kCalmLooks = 90, kCalmCleared = 30;  // looks (2 s) in a quiet room before he is brought there; in a place marked cleared
constexpr auto kSameBlow = std::chrono::milliseconds(1500);  // a flame spell strikes many times

struct Beast {
    RE::FormID ref = 0;
    bool dead = false;
};
struct Held {
    RE::FormID ref = 0;
    bool agent = false;
    float aggression = 0;
    std::vector<RE::FormID> added;  // factions he was put in
    bool bound = false;             // session: the idle was sent since his 3D loaded
};
std::map<std::uint32_t, std::vector<Beast>> g_packs;  // by job (saved)
std::map<std::uint32_t, Held> g_held;                 // by job (saved)
struct Mark { RE::FormID ref = 0; int over = 0; };
std::map<std::uint32_t, Mark> g_marks;                // by job (saved): the marker at a pack's spot, for the journal
std::map<std::uint32_t, int> g_waited;                // looks spent where he should be without a spot to put him at
struct Calm { RE::FormID room = 0; int looks = 0; };
std::map<std::uint32_t, Calm> g_calm;                 // looks in a row in one room of the place with nobody to fight
std::map<std::uint32_t, std::string> g_why;           // what a job with a prisoner waits for, as last logged
std::map<std::uint32_t, int> g_quiet;                 // looks in a row without a keeper of his about
std::set<std::uint32_t> g_found;                      // jobs whose prisoner the journal points at: his keepers are dealt with
std::map<std::uint32_t, bool> g_goods;                // job -> all of it carried, as last told
std::map<std::uint32_t, std::chrono::steady_clock::time_point> g_notNow;  // job -> "Not yet": ask again after

std::mutex g_mutex;
std::set<RE::FormID> g_guarded;      // the ones a blow of the player's matters to
std::vector<RE::FormID> g_struck;
std::map<RE::FormID, std::chrono::steady_clock::time_point> g_lastBlow;

struct HitSink : RE::BSTEventSink<RE::TESHitEvent> {
    RE::BSEventNotifyControl ProcessEvent(const RE::TESHitEvent* e, RE::BSTEventSource<RE::TESHitEvent>*) override {
        if (!e || !e->target || !e->cause || e->cause.get() != RE::PlayerCharacter::GetSingleton()) return RE::BSEventNotifyControl::kContinue;
        std::lock_guard lock(g_mutex);
        if (g_guarded.contains(e->target->GetFormID()) && g_struck.size() < 16) g_struck.push_back(e->target->GetFormID());
        return RE::BSEventNotifyControl::kContinue;
    }
};

RE::Actor* ActorOf(RE::FormID id) {
    auto* a = id ? RE::TESForm::LookupByID<RE::Actor>(id) : nullptr;
    return a && !a->IsDeleted() ? a : nullptr;
}

bool Within(RE::BGSLocation* inner, const RE::BGSLocation* outer) {
    for (auto* l = inner; l; l = l->parentLoc)
        if (l == outer) return true;
    return false;
}

RE::BGSLocation* LocationOf(const gb::JobWatch& w) {
    const auto sep = w.placeForm.find_last_of(":|");
    if (sep != std::string::npos)
        if (auto* l = look::Up<RE::BGSLocation>(static_cast<RE::FormID>(std::strtoul(w.placeForm.c_str() + sep + 1, nullptr, 16)), w.placeForm.substr(0, sep))) return l;
    return w.location.empty() ? nullptr : RE::TESForm::LookupByEditorID<RE::BGSLocation>(w.location);
}

// ---- hunts ---------------------------------------------------------------------------------------------------------------

void PlacePack(const gb::HuntPack& p, std::vector<Beast>& pack, int count, const RE::NiPoint3& at) {
    auto* pc = RE::PlayerCharacter::GetSingleton();
    auto* base = alife::BaseOf(p.form);
    int placed = 0;
    for (int i = 0; base && i < count; ++i) {
        const auto r = pc->PlaceObjectAtMe(base, true);
        auto* a = r ? r->As<RE::Actor>() : nullptr;
        if (!a) continue;
        const float ang = static_cast<float>(i) * 2.4f, off = i ? kSpread : 0.0f;
        a->SetPosition({ at.x + std::sin(ang) * off, at.y + std::cos(ang) * off, at.z }, true);
        a->MoveToNearestNavmesh();
        pack.push_back({ a->GetFormID() });
        ++placed;
    }
    if (placed) spdlog::info("jobfield: job {}: {} of {} {} placed at {:.0f}, {:.0f}", p.id, placed, count, p.name, at.x, at.y);
    else spdlog::warn("jobfield: job {}: no {} from {}", p.id, p.name, p.form);
}

// A marker at the spot. Made beside the player, taken to that world by way of one of its map markers, then to the spot.
RE::TESObjectREFR* MarkerAt(const gb::HuntPack& p) {
    auto* base = look::Up<RE::TESBoundObject>(0x00003B, "Skyrim.esm");  // XMarker, as alife.cpp
    RE::TESWorldSpace* ws = nullptr;
    for (const auto& g : S().data.alife.graphs)
        if (const auto sep = g.form.find_last_of(":|"); g.key == p.world && sep != std::string::npos)
            ws = look::Up<RE::TESWorldSpace>(static_cast<RE::FormID>(std::strtoul(g.form.c_str() + sep + 1, nullptr, 16)), g.form.substr(0, sep));
    if (!base || !ws) return nullptr;
    const RE::NiPoint3 at{ p.x, p.y, p.z };
    RE::NiPointer<RE::TESObjectREFR> closest;
    for (const auto& h : travel::MapMarkers(ws))
        if (auto r = h.get(); r && (!closest || r->GetPosition().GetDistance(at) < closest->GetPosition().GetDistance(at))) closest = r;
    if (!closest) return nullptr;
    const auto r = RE::PlayerCharacter::GetSingleton()->PlaceObjectAtMe(base, true);
    if (!r) return nullptr;
    r->MoveTo(closest.get());
    r->SetPosition(at);
    spdlog::info("jobfield: job {}: marker {:08X} at {:.0f}, {:.0f} in {}", p.id, r->GetFormID(), at.x, at.y, p.world);
    return r.get();
}

void TickMarks(const std::vector<gb::HuntPack>& packs) {
    constexpr int kOver = 10;  // looks (20 s) after the hunt is over: the journal has let go of it by then
    std::erase_if(g_marks, [&](auto& kv) {
        if (std::ranges::any_of(packs, [&](const gb::HuntPack& p) { return p.id == kv.first; })) return false;
        if (++kv.second.over < kOver) return false;
        removal::Take(RE::TESForm::LookupByID<RE::TESObjectREFR>(kv.second.ref));
        return true;
    });
}

void TickHunts() {
    auto& sim = *S().sim;
    const auto packs = sim.huntPacks();
    const auto where = alife::Where();
    TickMarks(packs);
    for (const auto& p : packs) {
        const RE::NiPoint3 at{ p.x, p.y, p.z };
        const bool clear = !where.world.empty() && where.world == p.world && alife::InLoadedArea(at) && !alife::InSight(at);
        auto it = g_packs.find(p.id);
        if (it == g_packs.end()) {
            if (clear) PlacePack(p, g_packs[p.id], p.left, at);
            continue;
        }
        auto& pack = it->second;
        for (auto& b : pack)
            if (!b.dead)
                if (auto* a = ActorOf(b.ref); a && a->IsDead()) b.dead = true;
        // Beasts the game lost while the player was elsewhere stand there again.
        const auto lost = std::erase_if(pack, [](const Beast& b) { return !b.dead && !ActorOf(b.ref); });
        const int living = static_cast<int>(std::ranges::count(pack, false, &Beast::dead));
        if (lost || living == 0) {
            if (living < p.left && lost) {
                if (clear) PlacePack(p, pack, p.left - living, at);
                continue;  // counted once they are back
            }
        }
        if (living < p.left) {
            sim.packCounted(p.id, living);
            spdlog::info("jobfield: job {}: {} {} left", p.id, living, p.name);
        }
    }
    // A hunt that is over: what is left of the pack goes once nobody sees it.
    std::erase_if(g_packs, [&](auto& kv) {
        if (std::ranges::any_of(packs, [&](const gb::HuntPack& p) { return p.id == kv.first; })) return false;
        std::erase_if(kv.second, [](const Beast& b) {
            auto* a = ActorOf(b.ref);
            if (!a || a->IsDead()) return true;
            if (a->Is3DLoaded()) return false;
            removal::Take(a);
            return true;
        });
        return kv.second.empty();
    });
}

// ---- prisoners, and people in disguise -------------------------------------------------------------------------------------

bool Indoors(const RE::TESObjectREFR* r) {
    const auto* cell = r ? r->GetParentCell() : nullptr;
    return cell && cell->IsInteriorCell();
}

// Whether a place has rooms of its own: the ground round a cave's mouth belongs to the cave as well.
bool HasInside(const RE::BGSLocation* loc) {
    static std::map<RE::FormID, bool> known;
    const auto [it, first] = known.try_emplace(loc->GetFormID(), false);
    if (auto* dh = first ? RE::TESDataHandler::GetSingleton() : nullptr)
        it->second = std::ranges::any_of(dh->interiorCells, [&](auto* c) { return c && Within(c->GetLocation(), loc); });
    return it->second;
}

// Where in his place he is kept: by the chief's chest, else in the middle of it, else where its prisoners are.
struct Spot {
    RE::TESObjectREFR* ref = nullptr;
    RE::FormID room = 0;  // the interior it is in, when known
    bool here = false;    // the player is where he should be
    bool any = false;     // not his own spot: any quiet room will do by now (Brought)
};
Spot SpotIn(RE::BGSLocation* loc, RE::PlayerCharacter* player) {
    const bool indoors = Indoors(player);
    const RE::FormID in = indoors ? player->GetParentCell()->GetFormID() : 0;
    for (const auto type : { kBossContainer, kCenterMarker, kCaptiveMarker }) {
        Spot out;
        bool any = false;
        for (const auto& sr : loc->specialRefs) {
            if (!sr.type || sr.type->GetFormID() != type) continue;
            any = true;
            auto* r = RE::TESForm::LookupByID<RE::TESObjectREFR>(sr.refData.refID);
            if (r && r->IsDeleted()) r = nullptr;
            const bool attached = r && r->GetParentCell() && r->GetParentCell()->IsAttached();
            auto* cell = RE::TESForm::LookupByID<RE::TESObjectCELL>(sr.refData.parentSpaceID);
            Spot s;
            if (cell && cell->IsInteriorCell()) {
                s.room = cell->GetFormID();
                s.here = in == s.room;
                if (s.here) s.ref = r;
            } else if (RE::TESForm::LookupByID<RE::TESWorldSpace>(sr.refData.parentSpaceID)) {
                s.here = !indoors;
                if (s.here && (attached || type != kBossContainer)) s.ref = r;
            } else if (attached) {  // neither known: only what stands round the player counts
                s.here = true;
                s.ref = r;
            } else {
                s.here = indoors || !HasInside(loc);
            }
            if (s.ref) return s;
            if (s.here || !out.here) out = s;
        }
        if (any) return out;
    }
    if (indoors) return { .here = true };
    if (HasInside(loc)) return {};  // he is in there, not out here
    for (auto* l = loc; l; l = l->parentLoc)
        if (auto m = l->worldLocMarker.get()) return { .ref = m.get(), .here = true };
    return { .here = true };
}

// No such spot in reach after a while: he is brought in behind the player.
bool Waited(std::uint32_t job, const Spot& spot) {
    if (!spot.here) {
        g_waited.erase(job);
        return false;
    }
    return spot.ref || ++g_waited[job] > (spot.room ? 5 : 20);
}

// The log says once what a prisoner's job waits for, and again when that changes: reports came without a trace of it.
void Say(std::uint32_t job, std::string what) {
    auto& last = g_why[job];
    if (last == what) return;
    last = std::move(what);
    spdlog::info("jobfield: job {}: {}", job, last);
}

void Put(RE::Actor* a, const Spot& spot, RE::PlayerCharacter* player) {
    if (spot.ref) {
        a->MoveTo(spot.ref);
    } else {
        if (a->GetParentCell() != player->GetParentCell()) a->MoveTo(player);
        auto pos = player->GetPosition();
        const float ang = player->GetAngleZ() + RE::NI_PI;
        pos.x += std::sin(ang) * 900.0f, pos.y += std::cos(ang) * 900.0f;
        a->SetPosition(pos, true);
    }
    a->MoveToNearestNavmesh();
}

const gb::Outfit* OutfitOf(const std::string& key) {
    for (const auto& d : S().data.outfits)
        if (d.outfit.key == key) return &d.outfit;
    return nullptr;
}

void Quieten(RE::Actor* a, Held& h, const std::string& holder) {
    auto* av = a->AsActorValueOwner();
    h.aggression = av->GetBaseActorValue(RE::ActorValue::kAggression);
    av->SetBaseActorValue(RE::ActorValue::kAggression, 0);
    if (const auto* o = OutfitOf(holder))
        for (const auto& key : o->gameFactions)
            if (auto* f = RE::TESForm::LookupByEditorID<RE::TESFaction>(key); f && !a->IsInFaction(f)) {
                a->AddToFaction(f, 0);
                h.added.push_back(f->GetFormID());
            }
    a->StopCombat();
}

// Nobody who lives there falls on him: Pinemoon Cave's vampires are strangers to the Volkihar Clan, and fall on strangers.
// Should a blow find him all the same, only the player's can kill him while he is held.
void Shield(RE::Actor* a, Held& h) {
    if (auto* f = RE::TESForm::LookupByID<RE::TESFaction>(kPrisonerFaction); f && !a->IsInFaction(f)) {
        a->AddToFaction(f, 0);
        if (std::ranges::find(h.added, f->GetFormID()) == h.added.end()) h.added.push_back(f->GetFormID());
    }
    a->GetActorRuntimeData().boolFlags.set(RE::Actor::BOOL_FLAGS::kProtected);
}

void Restrain(RE::Actor* a, bool on) {
    auto* state = a->AsActorState();
    state->actorState1.lifeState = on ? RE::ACTOR_LIFE_STATE::kRestrained : RE::ACTOR_LIFE_STATE::kAlive;
}

void SendIdle(RE::Actor* a, RE::FormID id, bool& sent) {
    auto* proc = a->GetActorRuntimeData().currentProcess;
    if (auto* idle = RE::TESForm::LookupByID<RE::TESIdleForm>(id); idle && proc) sent = proc->PlayIdle(a, idle, nullptr);
}

// He is his own man again; the captors' factions leave a prisoner, not someone still in disguise.
void LetGo(Held& h) {
    auto* a = ActorOf(h.ref);
    if (!a || a->IsDead()) return;
    if (!h.agent) {
        Restrain(a, false);
        bool sent = false;
        if (a->Is3DLoaded()) SendIdle(a, kIdleBoundExit, sent);
    }
    for (const auto id : h.added)
        if (auto* f = RE::TESForm::LookupByID<RE::TESFaction>(id)) a->AddToFaction(f, -1);
    h.added.clear();
    if (const auto* base = a->GetActorBase(); base && !base->actorData.actorBaseFlags.any(RE::ACTOR_BASE_DATA::Flag::kProtected))
        a->GetActorRuntimeData().boolFlags.reset(RE::Actor::BOOL_FLAGS::kProtected);
    a->AsActorValueOwner()->SetBaseActorValue(RE::ActorValue::kAggression, h.aggression);
}

bool GuardsNear(RE::Actor* him, RE::PlayerCharacter* player, float within = kGuardUnits) {
    auto* lists = RE::ProcessLists::GetSingleton();
    if (!lists) return false;
    for (auto& handle : lists->highActorHandles) {
        auto a = handle.get();
        if (a && a.get() != him && !a->IsDead() && !a->IsDisabled() && a->IsHostileToActor(player) && a->GetPosition().GetDistance(him->GetPosition()) < within) return true;
    }
    return false;
}

// In a fight with somebody who is there: the game's own word alone can stay on long after the last of them.
bool Fighting(RE::PlayerCharacter* player) { return player->IsInCombat() && GuardsNear(player, player, kFightUnits); }

// In a room of the place, not on the ground outside it.
bool InRooms(const RE::Actor* a, const RE::BGSLocation* loc) {
    const auto* cell = a->GetParentCell();
    return cell && cell->IsInteriorCell() && Within(cell->GetLocation(), loc);
}

// His own room was not found, or can't be got into: after long enough in a quiet room of the place, he is there.
void Brought(std::uint32_t job, RE::BGSLocation* loc, RE::PlayerCharacter* player, Spot& spot) {
    const RE::FormID room = Indoors(player) ? player->GetParentCell()->GetFormID() : 0;
    const bool cleared = loc->IsCleared();
    auto& calm = g_calm[job];
    if (spot.here || !room || calm.room != room || (!cleared && GuardsNear(player, player, 1.0e9f))) {
        calm = { room, 0 };
        return;
    }
    if (++calm.looks >= (cleared ? kCalmCleared : kCalmLooks)) spot = { .here = true, .any = true };
}

void AskHim(std::uint32_t job, const Held& h, RE::Actor* a) {
    const char* shown = people::Shown(a);
    const std::string name = shown ? shown : "The prisoner";
    ui::Prompt q;
    q.title = h.agent ? "The one you came for" : "Taken";
    q.text = h.agent ? std::format("{} knows you by the word you were given. Leave together, and keep your blade clear of friends.", name)
                     : std::format("{} is bound here, and the guards are dealt with.", name);
    q.buttons = { h.agent ? "Time to go" : "Cut the ropes", "Not yet" };
    q.cancel = 1;
    q.then = [job, ref = a->GetFormID()](int b) {
        auto* him = ActorOf(ref);
        const auto it = g_held.find(job);
        if (it == g_held.end() || !him || him->IsDead() || !S().sim) return;
        if (b != 0) {
            g_notNow[job] = std::chrono::steady_clock::now() + std::chrono::seconds(20);
            return;
        }
        if (!it->second.agent) LetGo(it->second);
        events::Push({ gb::GameEvent::Kind::Met, people::Describe(him) });
        spdlog::info("jobfield: job {}: {:08X} comes along", job, ref);
    };
    ui::Ask(std::move(q));
}

void TickHeld(const std::vector<gb::JobWatch>& watches) {
    auto& sim = *S().sim;
    auto* player = RE::PlayerCharacter::GetSingleton();
    auto* here = player->GetCurrentLocation();
    for (const auto& w : watches) {
        if (!w.captive) {
            g_found.erase(w.id);  // free by now: the way is to where he is taken
            g_why.erase(w.id);
            g_calm.erase(w.id);
            continue;
        }
        auto it = g_held.find(w.id);
        if (it == g_held.end()) {
            auto* loc = LocationOf(w);
            if (!loc || !Within(here, loc)) {
                Say(w.id, std::format("someone is held at {} ({}): {}", w.location, w.placeForm, loc ? "the player is not there yet" : "no such place in this game"));
                continue;
            }
            if (Fighting(player) && !loc->IsCleared()) {
                Say(w.id, std::format("the player is at {}, in a fight", w.location));
                continue;
            }
            Spot spot = SpotIn(loc, player);
            Brought(w.id, loc, player, spot);
            if (!spot.any && !Waited(w.id, spot)) {
                const auto* cell = player->GetParentCell();
                Say(w.id, std::format("the player is at {}, in {:08X}{}; he is to be in {:08X}{}", w.location, cell ? cell->GetFormID() : 0, Indoors(player) ? "" : " (outside)", spot.room,
                                      spot.here ? ", no spot there yet" : ""));
                continue;
            }
            bool known = false;
            for (const auto& c : sim.jobCaptives(w.location)) {
                if (c.job != w.id) continue;
                known = true;
                bool inView = false;
                auto* a = people::Create(c.who, player, &inView);
                if (!a) {
                    Say(w.id, "no body could be made for him");
                    break;
                }
                if (!inView) Put(a, spot, player);
                Held h{ .ref = a->GetFormID(), .agent = c.agent };
                Quieten(a, h, c.holder);
                Shield(a, h);
                if (!c.agent) Restrain(a, true);
                g_held[w.id] = h;
                spdlog::info("jobfield: job {}: {:08X} is {} at {}", w.id, h.ref, c.agent ? "in disguise" : "held", w.location);
                spdlog::info("jobfield: job {}: put {} {:08X}", w.id, inView ? "nowhere new, he was in view;" : spot.ref ? "at" : "behind the player in", spot.ref ? spot.ref->GetFormID() : spot.room);
            }
            if (!known) Say(w.id, "the world knows nobody held for it");
            continue;
        }
        Held& h = it->second;
        auto* a = ActorOf(h.ref);
        if (!a) {
            g_held.erase(it);  // lost with an old save: placed again next time
            continue;
        }
        if (a->IsDead()) {  // the simulation hears of his death like any other
            Say(w.id, std::format("{:08X} is dead", h.ref));
            continue;
        }
        {
            const auto* cell = a->GetParentCell();
            Say(w.id, std::format("{:08X} is held in {:08X}{}{}", h.ref, cell ? cell->GetFormID() : 0, a->IsDisabled() ? ", put away" : "", a->Is3DLoaded() ? ", near the player" : ""));
        }
        // Left outside by an older version, or put away by bodies.cpp while the player was gone for days: back to his spot.
        auto* loc = LocationOf(w);
        const bool there = loc && Within(here, loc);
        if (there && (loc->IsCleared() || !Fighting(player))) {
            const bool away = a->IsDisabled() && bodies::Kept(a);
            Spot spot = SpotIn(loc, player);
            Brought(w.id, loc, player, spot);
            const bool astray = spot.here && Indoors(player) && !a->Is3DLoaded() && (a->GetParentCell() ? !InRooms(a, loc) : !spot.any);
            if ((away || astray) && (spot.any || Waited(w.id, spot))) {
                g_calm.erase(w.id);
                bodies::InUse(a);
                if (away) a->Enable(false);
                Put(a, spot, player);
                h.bound = false;
                spdlog::info("jobfield: job {}: {:08X} was {}, back in {}", w.id, h.ref, away ? "put away" : "astray", w.location);
                continue;
            }
        }
        const bool quiet = there && loc->IsCleared() ? a->Is3DLoaded() || InRooms(a, loc)
                                                     : a->Is3DLoaded() && !Fighting(player) && !GuardsNear(a, player, 1.0e9f);
        if (!quiet) g_quiet.erase(w.id);
        else if (!g_found.contains(w.id) && ++g_quiet[w.id] >= 3) {  // (a few looks: those in a room just entered may not be up yet)
            g_found.insert(w.id);  // no one left to fight: the journal says where he is
            spdlog::info("jobfield: job {}: no keepers left, the journal points at {:08X}", w.id, h.ref);
        }
        if (!a->Is3DLoaded()) {
            h.bound = false;
            continue;
        }
        Shield(a, h);
        if (a->AsActorState()->IsBleedingOut()) {  // struck down all the same: on his knees again, not dead
            auto* av = a->AsActorValueOwner();
            av->RestoreActorValue(RE::ActorValue::kHealth, av->GetPermanentActorValue(RE::ActorValue::kHealth));
            h.bound = false;
            continue;
        }
        if (!h.agent) {
            Restrain(a, true);
            if (!h.bound) SendIdle(a, kIdleBound, h.bound);
        }
        const auto later = g_notNow.find(w.id);
        if (a->GetPosition().GetDistance(player->GetPosition()) > kFreeUnits || Fighting(player) || ui::Asking() || RE::UI::GetSingleton()->GameIsPaused() ||
            (later != g_notNow.end() && std::chrono::steady_clock::now() < later->second) || (!h.agent && GuardsNear(a, player)))
            continue;
        AskHim(w.id, h, a);
    }
    // Out of there, or it came to nothing: put back what was changed.
    std::erase_if(g_held, [&](auto& kv) {
        const auto w = std::ranges::find(watches, kv.first, &gb::JobWatch::id);
        if (w != watches.end() && (w->captive || w->objective == gb::JobObjective::Escort)) return false;
        LetGo(kv.second);
        g_waited.erase(kv.first);
        g_found.erase(kv.first);
        g_quiet.erase(kv.first);
        return true;
    });
    const auto over = [&](const auto& kv) { return std::ranges::find(watches, kv.first, &gb::JobWatch::id) == watches.end(); };
    std::erase_if(g_why, over);
    std::erase_if(g_calm, over);
}

// ---- goods, blows ----------------------------------------------------------------------------------------------------------

void TickGoods(const std::vector<gb::JobWatch>& watches) {
    auto* player = RE::PlayerCharacter::GetSingleton();
    std::map<std::uint32_t, bool> now;
    RE::TESObjectREFR::InventoryCountMap counts;
    bool counted = false;
    for (const auto& w : watches) {
        if (w.objective != gb::JobObjective::Fetch || w.item.empty()) continue;
        if (!counted) counts = player->GetInventoryCounts(), counted = true;
        auto* item = jobs::ItemOf(w.item);
        const auto it = item ? counts.find(item) : counts.end();
        const bool ready = it != counts.end() && it->second >= w.count;
        now[w.id] = ready;
        const auto was = g_goods.find(w.id);
        if (was != g_goods.end() && was->second == ready) continue;
        S().sim->jobGoods(w.id, ready);
        if (ready && was != g_goods.end()) RE::SendHUDMessage::ShowHUDMessage(std::format("You have all {} that were asked for.", w.itemName).c_str());
    }
    g_goods = std::move(now);
}

void TickBlows(const std::vector<gb::JobWatch>& watches) {
    std::vector<RE::FormID> struck;
    {
        std::lock_guard lock(g_mutex);
        g_guarded.clear();
        for (const auto& w : watches)
            if (w.targetRef && (w.captive || w.objective == gb::JobObjective::Escort)) g_guarded.insert(w.targetRef);
        struck.swap(g_struck);
    }
    const auto now = std::chrono::steady_clock::now();
    for (const auto ref : struck) {
        if (const auto it = g_lastBlow.find(ref); it != g_lastBlow.end() && now - it->second < kSameBlow) continue;
        g_lastBlow[ref] = now;
        const std::string said = S().sim->escortStruck(ref);
        if (said.empty()) continue;
        RE::SendHUDMessage::ShowHUDMessage(said.c_str());
        if (auto* a = ActorOf(ref); a && !a->IsDead()) a->StopCombat();
    }
}

}  // namespace

// A hunt in the wilds has no Location, and the journal pointed at the hold's own town: the gate of Whiterun, for skeletons near
// Riverwood (a player's report, 2026-12-30).
RE::TESObjectREFR* HuntMark(std::uint32_t job) {
    if (const auto it = g_packs.find(job); it != g_packs.end())
        for (const auto& b : it->second)
            if (auto* a = b.dead ? nullptr : ActorOf(b.ref); a && !a->IsDead() && a->Is3DLoaded()) return a;
    if (const auto it = g_marks.find(job); it != g_marks.end())
        if (auto* r = RE::TESForm::LookupByID<RE::TESObjectREFR>(it->second.ref); r && !r->IsDeleted()) return r;
    for (const auto& p : S().sim->huntPacks())
        if (p.id == job)
            if (auto* r = MarkerAt(p)) {
                g_marks[job] = { r->GetFormID() };
                return r;
            }
    return nullptr;
}

RE::TESObjectREFR* CaptiveMark(std::uint32_t job) {
    const auto it = g_found.contains(job) ? g_held.find(job) : g_held.end();
    auto* a = it != g_held.end() ? ActorOf(it->second.ref) : nullptr;
    return a && !a->IsDead() && !a->IsDisabled() ? a : nullptr;
}

void Install() {
    static HitSink hit;
    if (auto* events = RE::ScriptEventSourceHolder::GetSingleton()) events->AddEventSink<RE::TESHitEvent>(&hit);
}

void Tick() {
    static int pass = 0;
    if (!S().sim || !S().data.jobs.loaded || !RE::PlayerCharacter::GetSingleton()) return;
    const auto watches = S().sim->jobWatches();
    TickBlows(watches);
    if (++pass % 4) return;  // every 2 s
    TickHunts();
    TickHeld(watches);
    TickGoods(watches);
}

void Save(SKSE::SerializationInterface* s) {
    if ((g_packs.empty() && g_held.empty() && g_marks.empty()) || !s->OpenRecord(kRecord, kVersion)) return;
    const auto put = [&](const auto& v) { s->WriteRecordData(&v, sizeof(v)); };
    put(static_cast<std::uint32_t>(g_packs.size()));
    for (const auto& [job, pack] : g_packs) {
        put(job);
        put(static_cast<std::uint32_t>(pack.size()));
        for (const auto& b : pack) put(b.ref), put(static_cast<std::uint8_t>(b.dead));
    }
    put(static_cast<std::uint32_t>(g_held.size()));
    for (const auto& [job, h] : g_held) {
        put(job), put(h.ref), put(static_cast<std::uint8_t>(h.agent)), put(h.aggression);
        put(static_cast<std::uint32_t>(h.added.size()));
        for (const auto id : h.added) put(id);
    }
    put(static_cast<std::uint32_t>(g_marks.size()));  // since 0.2.3: older versions stop reading before it
    for (const auto& [job, m] : g_marks) put(job), put(m.ref);
}

bool Load(SKSE::SerializationInterface* s, std::uint32_t type, std::uint32_t version, std::uint32_t) {
    if (type != kRecord) return false;
    if (version != kVersion) return true;
    const auto get = [&](auto& v) { return s->ReadRecordData(&v, sizeof(v)) == sizeof(v); };
    // A made-up reference keeps its ID; a plugin's may have moved with the load order.
    const auto form = [&](RE::FormID id) { RE::FormID now = 0; return s->ResolveFormID(id, now) ? now : 0; };
    std::uint32_t n = 0, m = 0, job = 0;
    if (!get(n)) return true;
    for (std::uint32_t i = 0; i < n; ++i) {
        if (!get(job) || !get(m) || m > 64) return true;
        auto& pack = g_packs[job];
        for (std::uint32_t k = 0; k < m; ++k) {
            Beast b;
            std::uint8_t dead = 0;
            if (!get(b.ref) || !get(dead)) return true;
            b.ref = form(b.ref), b.dead = dead != 0;
            pack.push_back(b);
        }
    }
    if (!get(n)) return true;
    for (std::uint32_t i = 0; i < n; ++i) {
        Held h;
        std::uint8_t agent = 0;
        if (!get(job) || !get(h.ref) || !get(agent) || !get(h.aggression) || !get(m) || m > 64) return true;
        h.ref = form(h.ref), h.agent = agent != 0;
        for (std::uint32_t k = 0; k < m; ++k) {
            RE::FormID f = 0;
            if (!get(f)) return true;
            if (f = form(f); f) h.added.push_back(f);
        }
        g_held[job] = h;
    }
    if (!get(n)) return true;  // saved before 0.2.3
    for (std::uint32_t i = 0; i < n; ++i) {
        RE::FormID ref = 0;
        if (!get(job) || !get(ref)) return true;
        if (ref = form(ref); ref) g_marks[job] = { ref };
    }
    return true;
}

void Revert() {
    g_packs.clear();
    g_held.clear();
    g_marks.clear();
    g_waited.clear();
    g_found.clear();
    g_quiet.clear();
    g_calm.clear();
    g_why.clear();
    g_goods.clear();
    g_notNow.clear();
    g_lastBlow.clear();
    std::lock_guard lock(g_mutex);
    g_guarded.clear();
    g_struck.clear();
}

}  // namespace grudge::jobfield
