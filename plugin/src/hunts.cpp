// Hunts and beasts in the game (gb/hunts.h, docs/DESIGN.md "Hunts and beasts"), on the shared planned events
// (gb/planned.h): where the player is, the sim may put a hunt live in front of him (a Great Hunt, a Silver Hand ambush,
// a Forsworn raid, a hagraven's rite) through Simulation::pollPlanned, or hand over what a missed one left
// (Simulation::evidenceAt: bodies, torn livestock). The actors arrive through GameApi::spawnNear (people.cpp, role
// "planned"), which registers them here by event and side (PlannedCast); this file sets the two sides on each other,
// lays out the evidence and reports how a live hunt ended (plannedEnded).
//
// The sim names places by Location editor ID; the game keeps no editor IDs on Locations, so the player's Location chain
// is matched by form against the places hunts.json and camps.json give both for.
//
// When this branch meets faction-night-crimes' plugin/src/planned.cpp (the shared poller), that file polls and this one
// only stages the hunts' kinds: Tick's poll moves there, Register / OnDeath / Judge stay.
#include "state.h"

#include "gb/calendar.h"

#include <map>

namespace grudge::hunts {
namespace {

using Clock = std::chrono::steady_clock;
using namespace std::chrono_literals;

constexpr float kFarUnits = 6000.0f;        // ~85 m: he is no longer part of it
constexpr float kCleanupUnits = 9000.0f;    // unnamed men of a finished hunt are taken away beyond this
constexpr float kLayOutMin = 600.0f, kLayOutMax = 1200.0f;  // evidence is laid out this far from him (~8-17 m)
constexpr auto kFarGrace = 15s;             // that far for this long: he left
constexpr auto kNoOneFor = 10s;             // nobody could be placed: the sim settles it
constexpr auto kLiveLimit = 5min;           // still going: leave it to the sim

struct Staged {
    RE::ActorHandle actor;
    int side = 0;
    bool corpse = false;
    bool named = false;   // a sim person (the sim follows him by gameRef)
};

struct Live {
    std::uint32_t id = 0;
    std::string kind;
    bool targetsPlayer = false;
    bool ended = false;
    bool playerHelped = false, playerJoined = false;
    float minutes = 0;                      // game minutes it runs unless stopped
    float startHours = 0;
    Clock::time_point start{}, farSince{};
    std::vector<Staged> actors;
    std::optional<gb::PlannedReport> report;  // how it ended, for planned.cpp to hand the sim (once)
};

std::recursive_mutex g_mutex;  // the death sink; recursive: pollPlanned spawns (Register) and kills bodies (OnDeath) while Tick holds it
std::vector<Live> g_events;
std::vector<std::pair<std::uint32_t, Staged>> g_unclaimed;  // spawned before pollPlanned returned the scene
std::vector<RE::ActorHandle> g_laidOut;                     // evidence bodies: not killings
std::map<RE::FormID, std::string> g_locIds;                 // Location form -> the editor ID the sim uses
bool g_locIdsBuilt = false;
int g_poll = 0;
bool g_moonSet = false;

RE::TESForm* LookupFormString(const std::string& s) {  // "Skyrim.esm:018E3F"
    const auto colon = s.find(':');
    auto* dh = RE::TESDataHandler::GetSingleton();
    if (!dh || colon == std::string::npos) return nullptr;
    const auto id = static_cast<RE::FormID>(std::strtoul(s.c_str() + colon + 1, nullptr, 16));
    return id ? dh->LookupForm(id, s.substr(0, colon)) : nullptr;
}

void BuildLocationIds() {
    if (g_locIdsBuilt) return;
    g_locIdsBuilt = true;
    auto add = [](const gb::Spot& s) {
        if (s.location.empty() || s.form.empty()) return;
        if (auto* f = LookupFormString(s.form); f && f->As<RE::BGSLocation>()) g_locIds[f->GetFormID()] = s.location;
    };
    const auto& h = S().data.hunts;
    for (const auto* table : { &h.grounds, &h.roads, &h.farms, &h.lairs })
        for (const auto& [key, spots] : *table)
            for (const auto& s : spots) add(s);
    for (const auto& s : h.raidTargets) add(s);
    for (const auto& c : S().data.camps) add(gb::Spot{ gb::SpotKind::Keep, c.name, c.hold, "", c.location, c.form });
    spdlog::info("hunts: {} watched Locations resolved", g_locIds.size());
}

bool Alive(const Staged& s) {
    auto a = s.actor.get();
    return a && !a->IsDead() && !a->IsDisabled();
}

float DistanceToPlayer(const Staged& s, RE::PlayerCharacter* player) {
    auto a = s.actor.get();
    return a && player ? a->GetPosition().GetDistance(player->GetPosition()) : 1e9f;
}

RE::Actor* NearestOf(const Live& e, int side, RE::Actor* from) {
    RE::Actor* best = nullptr;
    float bestDist = 1e9f;
    for (const auto& s : e.actors)
        if (s.side == side && !s.corpse && Alive(s))
            if (auto a = s.actor.get()) {
                const float d = a->GetPosition().GetDistance(from->GetPosition());
                if (d < bestDist) bestDist = d, best = a.get();
            }
    return best;
}

// The doers go for their prey (the player, when he is the prey), the prey fights back. Freshly placed actors may need a
// few passes before StartCombat sticks, so this runs every pass for anyone not yet fighting.
void SetOn(Live& e, RE::PlayerCharacter* player) {
    for (auto& s : e.actors) {
        if (s.corpse || s.side > 1 || !Alive(s)) continue;
        auto a = s.actor.get();
        if (!a || !a->Is3DLoaded() || a->IsInCombat()) continue;
        RE::Actor* target = nullptr;
        if (s.side == 0) target = e.targetsPlayer ? player : NearestOf(e, 1, a.get());
        else target = NearestOf(e, 0, a.get());
        if (target) a->StartCombat(target);
    }
}

void Report(Live& e, const gb::PlannedReport& r) {
    e.ended = true;
    e.report = r;  // planned.cpp's Watch passes it on (plannedEnded): one pipeline for every planned event
    spdlog::info("hunts: #{} ({}) ended: staged {}, completed {}, interrupted {}, by player {}, joined {}, left {}, killed {}", e.id, e.kind, r.staged,
                 r.completed, r.interrupted, r.byPlayer, r.playerJoined, r.playerLeft, r.actorsKilled);
}

// How it ended: the doers all dead = stopped; the prey all dead = done; nobody standing against them for the scene's
// time (a rite, a pen of goats) = done; the hunted player outrunning them = stopped; the player gone = the sim finishes.
void Judge(Live& e, RE::PlayerCharacter* player) {
    int doers = 0, doersAlive = 0, prey = 0, preyAlive = 0;
    bool nearby = false;
    for (const auto& s : e.actors) {
        if (s.corpse) continue;
        const bool alive = Alive(s);
        if (s.side == 0) ++doers, doersAlive += alive;
        if (s.side == 1) ++prey, preyAlive += alive;
        if (alive && DistanceToPlayer(s, player) < kFarUnits) nearby = true;
    }
    const auto now = Clock::now();
    if (e.actors.empty()) {
        if (now - e.start > kNoOneFor) {
            gb::PlannedReport r;
            r.staged = false;
            Report(e, r);
        }
        return;
    }
    auto* cell = player->GetParentCell();
    if (cell && cell->IsInteriorCell()) nearby = false;
    if (nearby) e.farSince = {};
    else if (e.farSince == Clock::time_point{}) e.farSince = now;
    const bool left = !nearby && now - e.farSince > kFarGrace;
    auto* cal = RE::Calendar::GetSingleton();
    const float gameMinutes = cal ? (cal->GetHoursPassed() - e.startHours) * 60.0f : 0.0f;

    gb::PlannedReport r;
    r.byPlayer = e.playerHelped;
    r.playerJoined = e.playerJoined;
    r.actorsKilled = doers - doersAlive;
    if (doers > 0 && doersAlive == 0) r.interrupted = true;
    else if (prey > 0 && preyAlive == 0) r.completed = r.targetDead = true;
    else if (prey == 0 && !e.targetsPlayer && nearby && e.minutes > 0 && gameMinutes >= e.minutes) r.completed = true;
    else if (left && e.targetsPlayer) r.interrupted = r.byPlayer = true;  // he outran the hunt
    else if (left || now - e.start > kLiveLimit) r.playerLeft = true;     // the sim settles it without him
    else return;
    Report(e, r);
}

// Men of a finished hunt go away once the player is far: those who were never anyone to the sim for good, named men
// hidden in their kept bodies until the sim sends them again (bodies.cpp); the dead stay where they fell.
bool CleanUp(Live& e, RE::PlayerCharacter* player) {
    bool any = false;
    for (auto& s : e.actors) {
        if (s.corpse || !Alive(s)) continue;
        if (DistanceToPlayer(s, player) < kCleanupUnits) {
            any = true;
            continue;
        }
        if (auto a = s.actor.get()) bodies::Dismiss(a.get());  // a named man's body is kept, only hidden
    }
    return any;
}

// What a missed hunt left: a body (his own actor, killed where he lies), torn livestock, or only words (an unnamed
// victim waits on per-race stand-ins; tracks, ash and guards are told).
void LayOut(const gb::Evidence& ev, RE::PlayerCharacter* player, bool tell = true) {
    if (tell && !ev.text.empty()) RE::SendHUDMessage::ShowHUDMessage(ev.text.c_str());
    RE::TESBoundObject* base = nullptr;
    if (ev.kind == gb::EvidenceKind::Body && ev.gameBase) base = RE::TESForm::LookupByID<RE::TESBoundObject>(ev.gameBase);
    if (ev.kind == gb::EvidenceKind::Carcass) {
        const auto& bases = S().data.hunts.livestockBases;
        if (!bases.empty())
            if (auto* f = RE::TESForm::LookupByEditorID(bases[ev.id % bases.size()]); f && f->IsBoundObject()) base = static_cast<RE::TESBoundObject*>(f);
    }
    if (!base) return;
    auto placed = player->PlaceObjectAtMe(base, false);
    auto* actor = placed ? placed->As<RE::Actor>() : nullptr;
    if (!actor) return;
    const float angle = static_cast<float>(std::rand() % 6283) / 1000.0f;
    const float dist = kLayOutMin + (kLayOutMax - kLayOutMin) * static_cast<float>(std::rand() % 1000) / 1000.0f;
    auto pos = player->GetPosition();
    pos.x += std::sin(angle) * dist;
    pos.y += std::cos(angle) * dist;
    actor->SetPosition(pos, true);
    g_laidOut.push_back(actor->GetHandle());
    actor->KillImmediate();
    spdlog::info("hunts: evidence #{} ({}) laid out as {:08X}", ev.id, gb::toString(ev.kind), actor->GetFormID());
}

// The sim's moons follow the game's: the phase is GameDaysPassed / 3 (SkyrimClimate), so tell it how the game's day
// count stands against its own clock. Once per loaded save.
void SetMoon() {
    auto* cal = RE::Calendar::GetSingleton();
    if (!cal || !S().sim) return;
    const float hours = cal->GetHoursPassed();
    const double simDays = static_cast<double>(gb::fromSkyrimHours(hours) - gb::fromSkyrimHours(0)) / 24.0;
    const double offset = std::round((static_cast<double>(cal->GetDaysPassed()) - simDays) * 24.0) / 24.0;
    S().sim->setMoonDayOffset(static_cast<float>(offset));
    spdlog::info("moon: day offset {:.3f} (game day {:.2f})", offset, cal->GetDaysPassed());
    g_moonSet = true;
}

}  // namespace

void Register(std::uint32_t planned, int side, bool corpse, bool named, RE::Actor* actor) {
    if (!actor || !planned) return;
    std::scoped_lock lock(g_mutex);
    Staged s{ actor->GetHandle(), side, corpse, named };
    for (auto& e : g_events)
        if (e.id == planned) {
            e.actors.push_back(s);
            return;
        }
    g_unclaimed.emplace_back(planned, s);
}

int OnDeath(RE::Actor* dying, RE::Actor* killer) {
    if (!dying) return 0;
    const auto handle = dying->GetHandle();
    auto* player = RE::PlayerCharacter::GetSingleton();
    const bool byPlayerSide = killer && (killer == player || people::IsFollower(killer));
    std::scoped_lock lock(g_mutex);
    if (std::ranges::find(g_laidOut, handle) != g_laidOut.end()) return -1;  // evidence laid out dead: not a killing
    for (auto& e : g_events)
        for (const auto& s : e.actors)
            if (s.actor == handle) {
                if (s.corpse) return -1;  // a body on an altar
                if (byPlayerSide && s.side == 0) e.playerHelped = true;
                if (byPlayerSide && s.side == 1) e.playerJoined = true;
                return 1;
            }
    for (const auto& [id, s] : g_unclaimed)
        if (s.actor == handle) return s.corpse ? -1 : 1;
    return 0;
}

void Tick(const gb::PlayerState& st) {
    auto* player = RE::PlayerCharacter::GetSingleton();
    auto& s = S();
    if (!player || !s.sim) return;
    if (!g_moonSet) SetMoon();
    std::scoped_lock lock(g_mutex);
    if (!s.settings.hunts.enabled && g_events.empty()) return;  // one underway is seen through
    bool live = false;
    for (auto& e : g_events)
        if (!e.ended) {
            live = true;
            SetOn(e, player);
            Judge(e, player);
        }
    std::erase_if(g_events, [&](Live& e) { return e.ended && !e.report && !CleanUp(e, player); });  // kept until Watch passed its report on
    if (g_laidOut.size() > 64) g_laidOut.erase(g_laidOut.begin(), g_laidOut.end() - 64);

    (void)live;
    (void)st;
    // Polling the sim (pollPlanned, evidenceAt) is planned.cpp's: it hands hunts their scenes (SceneStarted) and asks
    // here how they ended (Watch); carcasses come through LayOutEvidence.
}

bool SceneStarted(const gb::PlannedScene& scene) {
    static constexpr std::string_view kKinds[]{ "great_hunt", "hunt_omen", "circle_hunt", "briar_rite", "forsworn_raid",
                                                "silver_hand_hunt", "silver_hand_raid", "companions_contract" };
    if (std::ranges::find(kKinds, std::string_view(scene.kind)) == std::end(kKinds)) return false;
    if (!S().settings.hunts.enabled) return false;  // Tick judges hunts only when they are on: the generic watch takes it
    std::scoped_lock lock(g_mutex);
    Live e;
    e.id = scene.id;
    e.kind = scene.kind;
    e.targetsPlayer = scene.hostile;
    e.minutes = scene.minutes;
    e.start = Clock::now();
    if (auto* cal = RE::Calendar::GetSingleton()) e.startHours = cal->GetHoursPassed();
    for (auto it = g_unclaimed.begin(); it != g_unclaimed.end();)
        if (it->first == e.id) {
            e.actors.push_back(it->second);
            it = g_unclaimed.erase(it);
        } else {
            ++it;
        }
    spdlog::info("hunts: #{} ({}) live at {} with {} actors", e.id, e.kind, scene.spot.name, e.actors.size());
    g_events.push_back(std::move(e));
    return true;
}

std::optional<gb::PlannedReport> Watch() {
    std::scoped_lock lock(g_mutex);
    for (auto& e : g_events)
        if (e.report) {
            auto r = std::move(e.report);
            e.report.reset();
            return r;
        }
    // Ended without a report would leave planned.cpp waiting: no live hunt left means it's over (not staged).
    if (std::ranges::none_of(g_events, [](const Live& e) { return !e.ended; })) {
        gb::PlannedReport r;
        r.staged = false;
        return r;
    }
    return std::nullopt;
}

void Extend(gb::PlanContext& ctx) {
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (!player) return;
    BuildLocationIds();
    for (auto* loc = player->GetCurrentLocation(); loc; loc = loc->parentLoc)
        if (auto it = g_locIds.find(loc->GetFormID()); it != g_locIds.end() && std::ranges::find(ctx.locations, it->second) == ctx.locations.end())
            ctx.locations.push_back(it->second);
}

void LayOutEvidence(const std::vector<gb::Evidence>& found) {
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (!player) return;
    std::scoped_lock lock(g_mutex);
    for (const auto& ev : found)
        if (ev.kind == gb::EvidenceKind::Carcass) LayOut(ev, player, false);  // the sim already told it and laid out the bodies
}

void Reset() {
    std::scoped_lock lock(g_mutex);
    g_events.clear();
    g_unclaimed.clear();
    g_laidOut.clear();
    g_poll = 0;
    g_moonSet = false;
}

}  // namespace grudge::hunts
