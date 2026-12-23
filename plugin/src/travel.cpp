// Everyone the sim sends to the player starts out of sight and travels to him (GameApi::approach). Nobody is put in
// the player's loaded area: he is created at a far anchor (his camp's marker, a map marker, a road point the player
// rode, all outside every attached cell) on the side he comes from, or comes through a load door in a walled city,
// and walks or rides in on a vanilla travel package aimed at the player. Design: docs/DESIGN.md "Travelling to the
// player". Forms are looked up by form ID; the editor IDs in the comments were checked with tools/list_records.py.
#include "state.h"

#include <numbers>
#include <random>

namespace grudge::travel {
namespace {

constexpr float kMinFar = 15000.0f;       // never closer than this when starting (~215 m), and never in a loaded cell
constexpr float kMaxFar = 60000.0f;
constexpr float kPreferredFar = 28000.0f;
constexpr float kArrived = 3500.0f;       // ~50 m and loaded: he is here
constexpr float kDoorMin = 1400.0f;       // a door at least ~20 m off
constexpr float kStuckSeconds = 30.0f;    // unloaded and gaining less than kProgress in this long: hop him forward
constexpr float kProgress = 1000.0f;
constexpr float kGiveUpWalk = 480.0f;     // seconds with the player outdoors
constexpr float kGiveUpRide = 360.0f;
constexpr float kQueueSeconds = 180.0f;   // a request with no way in yet is retried this long

// Skyrim.esm WEDL06LouisLetrushTravelPlayer: Travel template, location near PlayerRef (radius 64), no owner quest, no
// conditions, no idles. Not overridden by Update or the DLCs.
constexpr RE::FormID kTravelPackage = 0x0B91BF;

// The five vanilla saddled horses (Skyrim.esm), keyed by the editor ID the core stores on the person.
constexpr std::pair<std::string_view, RE::FormID> kHorses[]{
    { "EncHorseSaddledBlack", 0x068CFA },    { "EncHorseSaddledBlackAndWhite", 0x068D02 }, { "EncHorseSaddledGrey", 0x068D03 },
    { "EncHorseSaddledPalomino", 0x068D04 }, { "EncHorseSaddledBrown", 0x023AB2 },
};

RE::TESPackage* TravelPackage() {
    static RE::TESPackage* p = [] {
        auto* dh = RE::TESDataHandler::GetSingleton();
        auto* pack = dh ? dh->LookupForm<RE::TESPackage>(kTravelPackage, "Skyrim.esm") : nullptr;
        if (!pack) spdlog::error("travel: travel package Skyrim.esm:{:06X} not found", kTravelPackage);
        return pack;
    }();
    return p;
}

RE::TESNPC* HorseBase(const std::string& editorId) {
    auto* dh = RE::TESDataHandler::GetSingleton();
    for (const auto& [id, form] : kHorses)
        if (id == editorId) return dh ? dh->LookupForm<RE::TESNPC>(form, "Skyrim.esm") : nullptr;
    if (!editorId.empty()) spdlog::warn("travel: unknown horse {}", editorId);
    return nullptr;
}

RE::PlayerCharacter* Player() { return RE::PlayerCharacter::GetSingleton(); }

float Dist2D(const RE::NiPoint3& a, const RE::NiPoint3& b) { return std::hypot(a.x - b.x, a.y - b.y); }

float Wrap(float a) {
    while (a > std::numbers::pi_v<float>) a -= 2 * std::numbers::pi_v<float>;
    while (a < -std::numbers::pi_v<float>) a += 2 * std::numbers::pi_v<float>;
    return a;
}

float HeadingTo(const RE::NiPoint3& from, const RE::NiPoint3& to) { return std::atan2(to.x - from.x, to.y - from.y); }

// Is this point inside one of the cells Skyrim has loaded around the player? Anything there could be seen.
bool InLoadedArea(const RE::NiPoint3& p) {
    bool inside = false;
    if (auto* tes = RE::TES::GetSingleton()) {
        tes->ForEachCell([&](RE::TESObjectCELL* c) {
            if (inside || !c || c->IsInteriorCell()) return;
            if (auto* xy = c->GetCoordinates()) inside = p.x >= xy->worldX && p.x < xy->worldX + 4096.0f && p.y >= xy->worldY && p.y < xy->worldY + 4096.0f;
        });
    }
    return inside;
}

// "Plugin.esm:01916F" or an editor ID.
RE::TESForm* LookupLoose(const std::string& s) {
    if (const auto colon = s.rfind(':'); colon != std::string::npos) {
        auto* dh = RE::TESDataHandler::GetSingleton();
        const auto id = static_cast<RE::FormID>(std::strtoul(s.c_str() + colon + 1, nullptr, 16));
        return dh ? dh->LookupForm(id, s.substr(0, colon)) : nullptr;
    }
    return RE::TESForm::LookupByEditorID(s);
}

// ---- where to start -----------------------------------------------------------------------------------------------

// Map markers of a worldspace (persistent refs with a map marker), cached per worldspace.
const std::vector<RE::ObjectRefHandle>& MarkersOf(RE::TESWorldSpace* ws) {
    static std::unordered_map<RE::FormID, std::vector<RE::ObjectRefHandle>> cache;
    static const std::vector<RE::ObjectRefHandle> none;
    if (!ws) return none;
    auto it = cache.find(ws->GetFormID());
    if (it != cache.end()) return it->second;
    auto& out = cache[ws->GetFormID()];
    if (auto* cell = ws->persistentCell) {
        cell->ForEachReference([&](RE::TESObjectREFR* r) {
            if (r && r->extraList.HasType(RE::ExtraDataType::kMapMarker)) out.push_back(r->GetHandle());
            return RE::BSContainer::ForEachResult::kContinue;
        });
    }
    spdlog::info("travel: {} map markers in {}", out.size(), ws->GetFormEditorID() ? ws->GetFormEditorID() : "?");
    return out;
}

// The road the player rode: a point every ~2 s for the last half hour (same worldspace only).
struct TrailPoint {
    RE::NiPoint3 pos;
    RE::FormID worldspace = 0;
};
std::deque<TrailPoint> g_trail;
float g_trailClock = 0;

struct Anchor {
    RE::TESObjectREFR* ref = nullptr;  // a marker or a door
    RE::NiPoint3 pos;                  // ref's position, or a trail point
    bool door = false;
    bool valid = false;
    float score = 1e9f;
};

// Score a far point: the right distance, on the side he comes from (or behind the camera if that is unknown).
float FarScore(const RE::NiPoint3& at, const gb::Approach& how) {
    auto* pc = Player();
    const auto here = pc->GetPosition();
    const float d = Dist2D(here, at);
    if (d < kMinFar || d > kMaxFar || InLoadedArea(at)) return 1e9f;
    float s = std::abs(d - kPreferredFar) / kPreferredFar;
    const float heading = HeadingTo(here, at);
    if (how.bearingKnown) s += std::abs(Wrap(heading - how.bearing)) / std::numbers::pi_v<float> * 2.0f;
    if (how.ambush)  // lying in wait: ahead of him on his road (the bearing is his heading), still out of view
        s += std::abs(Wrap(heading - pc->GetAngleZ())) / std::numbers::pi_v<float> * 0.25f;
    else
        s += std::abs(Wrap(heading - (pc->GetAngleZ() + std::numbers::pi_v<float>))) / std::numbers::pi_v<float> * 0.5f;  // behind the camera
    return s;
}

// ---- where the player is bound ------------------------------------------------------------------------------------

// The compass targets of the player's tracked quests: the first one in another hold is where he is bound. Read every
// 10 s. Its position (same worldspace) also gives an ambush his heading.
struct Bound {
    std::string hold;
    RE::NiPoint3 pos;
    RE::FormID worldspace = 0;
};
Bound g_bound;
float g_boundClock = 1e9f;

void ReadBound(float dt) {
    g_boundClock += dt;
    if (g_boundClock < 10.0f) return;
    g_boundClock = 0;
    g_bound = {};
    auto* pc = Player();
    if (!pc) return;
    const std::string here = people::HoldOf(pc);
    RE::BSSpinLockGuard guard(pc->GetQuestTargetsLock());
    for (const auto& [quest, targets] : pc->GetQuestTargets()) {
        if (!quest || !targets) continue;
        for (auto* target : *targets) {
            if (!target) continue;
            auto ref = quest->GetAliasedRef(target->alias).get();
            if (!ref) continue;
            const std::string hold = people::HoldOf(ref.get());
            if (hold.empty() || hold == here) continue;
            g_bound.hold = hold;
            g_bound.pos = ref->GetPosition();
            if (auto* ws = ref->GetWorldspace()) g_bound.worldspace = ws->GetFormID();
            return;
        }
    }
}

// Which way the player is going: toward his quest's target, else the way he has been moving, else the way he faces.
float AheadBearing() {
    auto* pc = Player();
    auto* ws = pc->GetWorldspace();
    const auto here = pc->GetPosition();
    if (ws && g_bound.worldspace == ws->GetFormID() && Dist2D(here, g_bound.pos) > 2000.0f) return HeadingTo(here, g_bound.pos);
    if (g_trail.size() > 30) {
        const auto& was = g_trail[g_trail.size() - 31];
        if (ws && was.worldspace == ws->GetFormID() && Dist2D(was.pos, here) > 500.0f) return HeadingTo(was.pos, here);
    }
    return pc->GetAngleZ();
}

Anchor FarAnchor(const gb::Approach& how) {
    Anchor best;
    auto* pc = Player();
    auto* ws = pc->GetWorldspace();
    if (!ws) return best;
    // His camp, when he set out from one in this hold.
    if (!how.fromLocation.empty()) {
        auto* form = LookupLoose(how.fromLocation);
        if (auto* loc = form ? form->As<RE::BGSLocation>() : nullptr) {
            auto marker = loc->worldLocMarker.get();
            if (marker && marker->GetWorldspace() == ws) {
                const float d = Dist2D(pc->GetPosition(), marker->GetPosition());
                if (d >= kMinFar && d <= kMaxFar * 1.5f && !InLoadedArea(marker->GetPosition())) {
                    best = { marker.get(), marker->GetPosition(), false, true, -1.0f };
                    return best;
                }
            }
        }
    }
    for (const auto& h : MarkersOf(ws)) {
        auto r = h.get();
        if (!r) continue;
        const float s = FarScore(r->GetPosition(), how);
        if (s < best.score) best = { r.get(), r->GetPosition(), false, true, s };
    }
    for (const auto& t : g_trail) {
        if (how.ambush || t.worldspace != ws->GetFormID()) continue;  // the trail is behind him: no use to an ambush
        const float s = FarScore(t.pos, how) + 0.25f;  // a marker is a surer footing than a remembered point
        if (s < best.score) best = { nullptr, t.pos, false, true, s };
    }
    if (best.score >= 1e8f) best.valid = false;
    return best;
}

// A load door near the player but out of his view: the city gate, an inn's door. How anyone comes into a walled town.
Anchor DoorAnchor() {
    Anchor best;
    auto* pc = Player();
    auto* tes = RE::TES::GetSingleton();
    if (!tes) return best;
    const auto here = pc->GetPosition();
    tes->ForEachReferenceInRange(pc, 12000.0f, [&](RE::TESObjectREFR* r) {
        if (!r || !r->GetBaseObject() || r->GetBaseObject()->GetFormType() != RE::FormType::Door || !r->extraList.HasType(RE::ExtraDataType::kTeleport))
            return RE::BSContainer::ForEachResult::kContinue;
        const float d = here.GetDistance(r->GetPosition());
        if (d < kDoorMin) return RE::BSContainer::ForEachResult::kContinue;
        const float behind = std::abs(Wrap(HeadingTo(here, r->GetPosition()) - pc->GetAngleZ()));  // 0 = straight ahead
        if (behind < std::numbers::pi_v<float> * 0.55f) return RE::BSContainer::ForEachResult::kContinue;  // in front: he'd be seen popping out
        const float s = d / 4000.0f + (std::numbers::pi_v<float> - behind);
        if (s < best.score) best = { r, r->GetPosition(), true, true, s };
        return RE::BSContainer::ForEachResult::kContinue;
    });
    return best;
}

// ---- the travellers ---------------------------------------------------------------------------------------------

struct Queued {
    gb::SpawnRequest req;
    gb::Approach how;
    float age = 0;
};

struct Traveller {
    RE::ActorHandle actor, horse;
    gb::SpawnRequest req;
    gb::Approach how;
    bool ours = true;        // we created him (an existing man is never deleted)
    float bestDist = 1e9f, stuck = 0, outdoors = 0, mountClock = 0;
    int hops = 0, mountTries = 0;
};

std::vector<Queued> g_queue;
std::vector<Traveller> g_travellers;

void SendOnTheRoad(RE::Actor* a) {
    auto* pack = TravelPackage();
    if (!a || !pack || a->IsDead() || a->IsInCombat()) return;
    if (!a->GetActorRuntimeData().currentProcess) return;  // no AI process to give it to (yet)
    if (a->GetCurrentPackage() != pack) a->PutCreatedPackage(pack, true, false, false);
}

void LetGo(RE::Actor* a) {
    if (a && !a->IsDead() && a->GetCurrentPackage() == TravelPackage()) a->EvaluatePackage(true, false);  // his own AI again
}

// His horse beside him, his, and him in the saddle.
RE::Actor* Saddle(RE::Actor* rider, const std::string& horseId, RE::TESObjectREFR* at, const RE::NiPoint3& pos) {
    auto* base = HorseBase(horseId);
    if (!rider || !base) return nullptr;
    auto placed = (at ? at : static_cast<RE::TESObjectREFR*>(Player()))->PlaceObjectAtMe(base, false);
    auto* horse = placed ? placed->As<RE::Actor>() : nullptr;
    if (!horse) return nullptr;
    horse->SetPosition({ pos.x + 120.0f, pos.y + 60.0f, pos.z }, true);
    horse->SetOwner(rider->GetActorBase());
    rider->SetLastRiddenMount(horse->GetHandle());
    rider->PutActorOnMountQuick();
    spdlog::info("travel: {} rides {} ({:08X})", rider->GetDisplayFullName() ? rider->GetDisplayFullName() : "?", horseId, horse->GetFormID());
    return horse;
}

// Try to put one request on the road. False: no way in yet (retry later).
bool Place(const Queued& q) {
    auto* pc = Player();
    if (!pc || !pc->Is3DLoaded()) return false;
    const auto& req = q.req;
    Traveller t;
    t.req = req;
    t.how = q.how;
    // A man already in the world (his camp, the inn) comes himself, from wherever he is.
    if (req.existingRef) {
        auto* a = RE::TESForm::LookupByID<RE::Actor>(req.existingRef);
        const char* n = a ? a->GetDisplayFullName() : nullptr;
        if (a && !a->IsDead() && !a->IsDisabled() && n && (req.displayName.empty() || req.displayName == n)) {
            t.actor = a->GetHandle();
            t.ours = false;
            gear::Apply(a, req.gear);  // what he wears now: his tier, spoils, trophies
            vampires::Dress(a, req);
            planned::NoteSpawn(req, a);
            SendOnTheRoad(a);
            if (S().sim) S().sim->onSpawned(req.requestId, a->GetFormID());
            raids::OnSpawned(a, req);
            spdlog::info("travel: {} ({:08X}) sets off toward you from where he is", req.displayName, a->GetFormID());
            g_travellers.push_back(std::move(t));
            return true;
        }
    }
    auto* cell = pc->GetParentCell();
    const bool outside = cell && !cell->IsInteriorCell();
    gb::Approach how = q.how;
    if (how.ambush) {  // he lay in wait: he comes down the road toward the player, from ahead
        how.bearing = AheadBearing();
        how.bearingKnown = true;
    }
    Anchor at = outside ? FarAnchor(how) : Anchor{};
    if (!at.valid) at = DoorAnchor();  // a walled city or an interior: through a door, out of view
    if (!at.valid) return false;
    bool inView = false;
    RE::Actor* a = people::Create(req, at.ref ? at.ref : static_cast<RE::TESObjectREFR*>(pc), &inView);
    if (!a) return true;  // no actor base: nothing to retry
    if (!inView) {  // his own body already in view walks from where it is
        if (at.ref && !at.door) a->MoveTo(at.ref);
        else a->SetPosition(at.pos, true);  // same frame as the placement: never drawn beside the player
        if (at.door) a->MoveToNearestNavmesh();
    }
    t.actor = a->GetHandle();
    if (!req.horse.empty() && !at.door && !inView) {  // no horses through a city gate
        if (auto* horse = Saddle(a, req.horse, at.ref, a->GetPosition())) t.horse = horse->GetHandle();
    }
    SendOnTheRoad(a);
    spdlog::info("travel: {} starts {:.0f} units out ({}{}{}){}", req.displayName, Dist2D(pc->GetPosition(), a->GetPosition()),
                 at.door ? "through a door" : at.ref ? "at a marker" : "on your trail", how.ambush ? ", lying in wait ahead" : how.bearingKnown ? ", from his side" : "",
                 q.how.urgent ? ", urgent" : "", t.horse.get() ? ", mounted" : "");
    g_travellers.push_back(std::move(t));
    return true;
}

// Unloaded and not getting closer: carry him forward to a nearer anchor, still unloaded and out of view.
void Hop(Traveller& t, RE::Actor* a) {
    auto* pc = Player();
    gb::Approach toward = t.how;
    toward.bearing = HeadingTo(pc->GetPosition(), a->GetPosition());  // keep him on his own side
    toward.bearingKnown = true;
    const float d = Dist2D(pc->GetPosition(), a->GetPosition());
    Anchor best;
    auto consider = [&](RE::TESObjectREFR* ref, const RE::NiPoint3& pos, float bias) {
        const float nd = Dist2D(pc->GetPosition(), pos);
        if (nd > d * 0.8f && a->GetWorldspace() == pc->GetWorldspace()) return;  // must be real progress
        const float s = FarScore(pos, toward) + bias;
        if (s < best.score) best = { ref, pos, false, true, s };
    };
    if (auto* ws = pc->GetWorldspace()) {
        for (const auto& h : MarkersOf(ws))
            if (auto r = h.get()) consider(r.get(), r->GetPosition(), 0);
        for (const auto& tp : g_trail)
            if (tp.worldspace == ws->GetFormID()) consider(nullptr, tp.pos, 0.25f);
    }
    if (best.score >= 1e8f) {
        if (a->GetWorldspace() == pc->GetWorldspace()) return;  // at the edge of the loaded cells already: he'll walk in
        best = DoorAnchor();                                     // the player is in a walled city: through the gate
        if (!best.valid) return;
    }
    auto horse = t.horse.get();
    if (best.ref && !best.door) a->MoveTo(best.ref);
    else a->SetPosition(best.pos, true);
    if (best.door) a->MoveToNearestNavmesh();
    if (horse && !horse->IsDead()) {
        if (best.door) {
            horse->Disable();  // no horse through the gate
            horse->SetDelete(true);
            t.horse = {};
        } else {
            horse->SetPosition({ a->GetPosition().x + 120.0f, a->GetPosition().y + 60.0f, a->GetPosition().z }, true);
            a->PutActorOnMountQuick();
        }
    }
    ++t.hops;
    t.stuck = 0;
    t.bestDist = Dist2D(pc->GetPosition(), a->GetPosition());
    SendOnTheRoad(a);
    spdlog::info("travel: {} carried on to {:.0f} units out (hop {})", t.req.displayName, t.bestDist, t.hops);
}

void Remove(Traveller& t, const char* why) {
    auto a = t.actor.get();
    auto h = t.horse.get();
    if (t.ours) {
        if (a && !a->IsDead()) bodies::Dismiss(a.get());  // a named man's body is kept: hidden once out of sight
        if (h && !h->IsDead()) { h->Disable(); h->SetDelete(true); }
    } else if (a) {
        LetGo(a.get());
        bodies::Release(a.get());  // a kept body: hidden once out of sight (no-op for the game's own people)
    }
    spdlog::info("travel: {} {}", t.req.displayName, why);
}

}  // namespace

void Approach(const gb::SpawnRequest& req, const gb::Approach& how) {
    Queued q{ req, how, 0 };
    if (!Place(q)) {
        spdlog::info("travel: {} waits for a way in", req.displayName);
        g_queue.push_back(std::move(q));
    }
}

void Reset() {
    g_queue.clear();
    g_travellers.clear();  // after a load, a man still on his way is an ordinary NPC wherever he got to
    g_trail.clear();
    g_trailClock = 0;
    g_bound = {};
    g_boundClock = 1e9f;
}

std::string BoundHold() { return g_bound.hold; }

const std::vector<RE::ObjectRefHandle>& MapMarkers(RE::TESWorldSpace* ws) { return MarkersOf(ws); }

bool Loaded(const RE::NiPoint3& p) { return InLoadedArea(p); }

void Tick() {
    constexpr float dt = 0.5f;  // the ticker runs twice a second
    auto* pc = Player();
    if (!pc || !pc->Is3DLoaded()) return;
    auto* cell = pc->GetParentCell();
    const bool outside = cell && !cell->IsInteriorCell();
    ReadBound(dt);
    // The player's road.
    if (outside && (g_trailClock += dt) >= 2.0f) {
        g_trailClock = 0;
        if (auto* ws = pc->GetWorldspace()) {
            if (g_trail.empty() || g_trail.back().pos.GetDistance(pc->GetPosition()) > 300.0f) g_trail.push_back({ pc->GetPosition(), ws->GetFormID() });
            while (g_trail.size() > 900) g_trail.pop_front();
        }
    }
    // Requests waiting for a way in.
    for (auto it = g_queue.begin(); it != g_queue.end();) {
        it->age += dt;
        if (Place(*it)) it = g_queue.erase(it);
        else if (it->age > kQueueSeconds) {
            spdlog::info("travel: {} found no way to you and turned back", it->req.displayName);
            it = g_queue.erase(it);
        } else
            ++it;
    }
    // Those on the road.
    for (auto it = g_travellers.begin(); it != g_travellers.end();) {
        Traveller& t = *it;
        auto ptr = t.actor.get();
        RE::Actor* a = ptr.get();
        if (!a || a->IsDead() || a->IsDisabled()) {
            it = g_travellers.erase(it);
            continue;
        }
        const bool sameSpace = a->GetWorldspace() == pc->GetWorldspace() && (outside || a->GetParentCell() == cell);
        const float d = sameSpace ? Dist2D(pc->GetPosition(), a->GetPosition()) : 1e9f;
        const bool loaded = a->Is3DLoaded();
        if (a->IsInCombat() || (loaded && sameSpace && d < kArrived)) {
            LetGo(a);
            people::Engage(a, t.req);
            spdlog::info("travel: {} arrived ({} hops, {:.0f} units)", t.req.displayName, t.hops, d);
            it = g_travellers.erase(it);
            continue;
        }
        SendOnTheRoad(a);  // his own AI may have swapped it out
        // Back in the saddle once he is loaded and not fighting (three tries, ten seconds apart).
        if (auto horse = t.horse.get(); horse && loaded && !horse->IsDead() && !a->IsOnMount() && t.mountTries < 3 &&
                                        (t.mountClock += dt) >= 10.0f && a->GetPosition().GetDistance(horse->GetPosition()) < 1500.0f) {
            t.mountClock = 0;
            ++t.mountTries;
            horse->ActivateRef(a, 0, nullptr, 0, false);
        }
        if (outside) {  // the clocks stop while the player is indoors
            t.outdoors += dt;
            if (!loaded) {
                if (d < t.bestDist - kProgress) {
                    t.bestDist = d;
                    t.stuck = 0;
                } else if ((t.stuck += dt) >= (sameSpace ? kStuckSeconds : 10.0f)) {
                    Hop(t, a);
                }
            }
            const float limit = t.horse.get() ? kGiveUpRide : kGiveUpWalk;
            if (!loaded && t.outdoors > limit) {
                Remove(t, "lost your trail");
                it = g_travellers.erase(it);
                continue;
            }
        }
        ++it;
    }
}

}  // namespace grudge::travel
