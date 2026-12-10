// Planned events in the game (gb/planned.h): every faction behaviour the sim plans at a place and a time window. A few
// times a second the ticker tells the sim where the player is; if a planned event's window is open here it goes live
// and its actors arrive (people.cpp spawnNear, role "planned"); this file watches them and reports how it ended. Missed
// events leave evidence (a body bled white, an empty bed) that is laid out or told when the player reaches the place.
//
// The sim names places by Location editor ID, but the game keeps no editor IDs on Locations: the data's
// "locationForms" tables (vampires.json) map them to forms, and the player's Location chain is matched by form;
// nightcrimes.cpp adds the night crimes' places (nightcrimes.json) and stages their extras.
#include "state.h"

#include <map>

namespace grudge::planned {
namespace {

struct Live {
    std::uint32_t id = 0;
    std::string kind;
    bool politics = false;                     // staged and watched by politics.cpp
    bool hunt = false;                         // staged and watched by hunts.cpp
    float minutes = 0;                         // game minutes it runs unless stopped
    float startHours = 0;                      // game hours when it went live
    std::chrono::steady_clock::time_point started;
    std::vector<RE::ActorHandle> actors;
    bool confronted = false;                   // an actor turned on the player (or the player on him)
    int poll = 0;
};

std::optional<Live> g_live;
std::map<std::uint32_t, std::vector<RE::ActorHandle>> g_spawned;  // placed during pollPlanned, before the scene is known here
std::map<RE::FormID, std::string> g_locIds;  // Location form -> the editor ID the sim uses
bool g_locIdsBuilt = false;
int g_poll = 0;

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
    for (const auto& [edid, form] : S().data.vampires.locationForms)
        if (auto* f = LookupFormString(form); f && f->As<RE::BGSLocation>()) g_locIds[f->GetFormID()] = edid;
    spdlog::info("planned: {} watched Locations resolved", g_locIds.size());
}

gb::PlanContext ContextOf(const gb::PlayerState& st) {
    BuildLocationIds();
    gb::PlanContext c;
    auto* player = RE::PlayerCharacter::GetSingleton();
    c.hold = st.hold;
    c.town = st.inTown ? people::PlaceOf(player) : std::string{};
    c.outdoors = st.outdoors;
    c.night = st.night;
    c.inCombat = st.inCombat;
    c.inQuestScene = st.inDialogue;
    for (auto* loc = player ? player->GetCurrentLocation() : nullptr; loc; loc = loc->parentLoc)
        if (auto it = g_locIds.find(loc->GetFormID()); it != g_locIds.end()) c.locations.push_back(it->second);
    nightcrimes::Extend(c);  // the night crimes' places (nightcrimes.json), and quests that own a place while they run
    politics::Extend(c);     // the politics places (politics.json) in the player's Location chain, as editor IDs
    hunts::Extend(c);        // the hunts' grounds, roads, farms and lairs (hunts.json)
    return c;
}

void End(gb::PlannedReport r) {
    if (!g_live) return;
    const auto id = g_live->id;
    spdlog::info("planned: #{} ended (completed {}, interrupted {}, by player {}, left {}, killed {})", id, r.completed, r.interrupted, r.byPlayer, r.playerLeft,
                 r.actorsKilled);
    g_live.reset();
    nightcrimes::SceneEnded(id, r);  // its target, and the men it placed taken away
    if (S().sim) S().sim->plannedEnded(id, r);
}

void Watch() {
    auto* player = RE::PlayerCharacter::GetSingleton();
    auto* cal = RE::Calendar::GetSingleton();
    if (!g_live || !player || !cal) return;
    Live& L = *g_live;
    if (L.politics) {  // faction politics stages and watches its own scenes
        if (auto r = politics::Watch()) End(*r);
        return;
    }
    if (L.hunt) {  // so do the hunts
        if (auto r = hunts::Watch()) End(*r);
        return;
    }
    const auto realSecs = std::chrono::duration<float>(std::chrono::steady_clock::now() - L.started).count();
    if (L.actors.empty()) {
        if (realSecs > 10.0f) {  // the game could place no one: the sim settles it when the window passes
            gb::PlannedReport r;
            r.staged = false;
            End(r);
        }
        return;
    }
    int alive = 0, dead = 0;
    float nearest = 1e9f;
    for (auto& h : L.actors) {
        auto a = h.get();
        if (!a || a->IsDead()) {
            ++dead;
            continue;
        }
        ++alive;
        nearest = std::min(nearest, a->GetPosition().GetDistance(player->GetPosition()));
        if (a->IsInCombat() && a->GetActorRuntimeData().currentCombatTarget.get().get() == player) L.confronted = true;
    }
    gb::PlannedReport r;
    r.actorsKilled = dead;
    if (dead > 0 && alive == 0) {  // all its men down: stopped (by the player if he was in it)
        r.interrupted = true;
        r.byPlayer = L.confronted || player->IsInCombat() || nearest < 4000.0f;
        r.actorsKilledByPlayer = r.byPlayer ? dead : 0;
        End(r);
        return;
    }
    if (nearest > 8000.0f && realSecs > 20.0f) {  // the player walked away: the sim finishes it
        r.playerLeft = true;
        End(r);
        return;
    }
    const float gameMinutes = (cal->GetHoursPassed() - L.startHours) * 60.0f;
    if (gameMinutes >= L.minutes) {
        if (L.confronted) {  // he came at them and they broke off: no blood tonight
            r.interrupted = true;
            r.byPlayer = true;
        } else {
            r.completed = vampires::FedInScene(L.id) || L.kind != "night_hunt";
        }
        End(r);
    }
}

}  // namespace

void Install() {}

void Reset() {
    g_live.reset();
    g_spawned.clear();
    g_poll = 0;
    politics::Reset();
}

void NoteSpawn(const gb::SpawnRequest& req, RE::Actor* a) {
    if (!a || req.role != "planned" || !req.planned) return;
    politics::NoteSpawn(req, a);
    if (g_live && req.planned == g_live->id) g_live->actors.push_back(a->GetHandle());
    else g_spawned[req.planned].push_back(a->GetHandle());
}

bool LiveActor(RE::Actor* a) {
    if (!a || !g_live) return false;
    return std::ranges::any_of(g_live->actors, [&](const RE::ActorHandle& h) { return h.get().get() == a; });
}

void Tick(const gb::PlayerState& st) {
    auto& s = S();
    if (!s.sim) return;
    if (g_live) {
        Watch();
        return;
    }
    if (++g_poll < 4) return;  // every 2 s
    g_poll = 0;
    const auto ctx = ContextOf(st);
    hunts::LayOutEvidence(s.sim->evidenceAt(ctx));  // bodies laid out and the rest told by the sim; torn livestock by hunts
    auto scene = s.sim->pollPlanned(ctx);
    if (!scene || scene->hint) return;
    Live L;
    L.id = scene->id;
    L.kind = scene->kind;
    L.minutes = std::max(5.0f, scene->minutes * (1.0f - scene->progress));
    L.startHours = RE::Calendar::GetSingleton() ? RE::Calendar::GetSingleton()->GetHoursPassed() : 0.0f;
    L.started = std::chrono::steady_clock::now();
    if (auto it = g_spawned.find(L.id); it != g_spawned.end()) L.actors = std::move(it->second);
    g_spawned.clear();
    L.politics = politics::SceneStarted(*scene);
    L.hunt = !L.politics && hunts::SceneStarted(*scene);
    g_live = std::move(L);
    vampires::SceneStarted(*scene);
    nightcrimes::SceneStarted(*scene, g_live->actors);  // a night crime's unnamed men, a stand-in target, its spells
    spdlog::info("planned: #{} {} live at {}", scene->id, scene->kind, scene->spot.name);
}

}  // namespace grudge::planned
