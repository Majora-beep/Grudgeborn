// Faction politics in front of the player (core: world_politics.cpp; the pipeline: planned.cpp).
//
// The sim places a politics event's people (native_sim.cpp spawnCast: SpawnRequest::scene, side, sceneRole) and this
// file stages it by its direction: a fight between the sides (ambush, raid, burn, driveoff, duel, brawl), an
// execution, or talk shown as lines (speech, collect, escort, meet, sabotage, argue, shove, gate, perform, handoff,
// refuse, shrine). It watches who is down and whom the player struck, and gives planned.cpp the report.
// Extend() names the politics places (politics.json) in the player's Location chain by editor ID, as the sim does.
#include "state.h"

#include <map>

namespace grudge::politics {

namespace {

using namespace std::chrono_literals;
using Clock = std::chrono::steady_clock;

struct Actor {
    RE::ActorHandle handle;
    int side = 0;
    std::string role;
    bool down = false;
};

struct Scene {
    std::uint32_t id = 0;
    std::string direction;
    std::vector<std::string> lines;
    std::vector<Actor> actors;
    Clock::time_point started, nextLine;
    std::size_t line = 0;
    RE::NiPoint3 where;
    bool fought = false;          // the sides were set on each other
    bool executed = false;
    bool playerStopped = false, playerJoined = false;
};

std::optional<Scene> g_scene;
std::map<std::uint32_t, std::vector<Actor>> g_placed;   // placed for an event, before its scene starts here
std::vector<RE::ActorHandle> g_cleanup;                  // left over from ended scenes: removed once the player is far away
std::map<RE::FormID, std::string> g_locIds;              // Location form -> the editor ID politics.json uses
bool g_locIdsBuilt = false;

constexpr float kLeaveUnits = 7000.0f;    // further than this from where it began: he walked away
constexpr float kCleanupUnits = 8000.0f;
constexpr auto kTalkScene = 90s;          // a speech, a song, a hand-off: how long it plays
constexpr auto kFightScene = 240s;        // a fight left to run this long ends as it stands
constexpr auto kExecutionDelay = 25s;     // the condemned's last words, then the axe
constexpr auto kLineEvery = 8s;

bool Violent(const std::string& d) { return d == "ambush" || d == "duel" || d == "driveoff" || d == "raid" || d == "burn" || d == "brawl"; }

RE::TESForm* LookupFormString(const std::string& s) {  // "Skyrim.esm:018A56"
    const auto colon = s.rfind(':');
    auto* dh = RE::TESDataHandler::GetSingleton();
    if (!dh || colon == std::string::npos) return nullptr;
    const auto id = static_cast<RE::FormID>(std::strtoul(s.c_str() + colon + 1, nullptr, 16));
    return id ? dh->LookupForm(id, s.substr(0, colon)) : nullptr;
}

void BuildLocationIds() {
    if (g_locIdsBuilt) return;
    g_locIdsBuilt = true;
    const auto& d = S().data.politics;
    auto add = [](const gb::PoliticPlace& p) {
        if (p.place.location.empty() || p.place.form.empty()) return;
        if (auto* f = LookupFormString(p.place.form); f && f->As<RE::BGSLocation>()) g_locIds[f->GetFormID()] = p.place.location;
    };
    for (const auto* places : { &d.squares, &d.inns, &d.gates, &d.executions, &d.strongholds, &d.caravanCamps })
        for (const auto& [key, p] : *places) add(p);
    for (const auto& p : d.farms) add(p);
    for (const auto& p : d.businesses) add(p);
    spdlog::info("politics: {} watched Locations resolved", g_locIds.size());
}

RE::Actor* Get(const Actor& a) {
    auto p = a.handle.get();
    return p ? p.get() : nullptr;
}

bool TargetsPlayer(RE::Actor* a, RE::PlayerCharacter* player) {
    if (!a || !player) return false;
    auto t = a->GetActorRuntimeData().currentCombatTarget.get();
    return t && t.get() == player;
}

bool KilledByPlayer(RE::Actor* a, RE::PlayerCharacter* player) {
    if (!a || !player) return false;
    auto k = a->GetActorRuntimeData().myKiller.get();
    return k && k.get() == player;
}

void Stage(Scene& s) {
    if (s.fought || !Violent(s.direction)) return;
    // The doers go for those it falls on; those fight back. (Unverified in game: StartCombat on freshly placed actors
    // may need a frame or two to stick; brawls are stopped short of death below, not by the game's brawl quest.)
    for (auto& a : s.actors) {
        if (a.side != 0) continue;
        RE::Actor* doer = Get(a);
        if (!doer) continue;
        for (auto& b : s.actors)
            if (b.side == 1)
                if (RE::Actor* prey = Get(b); prey && !prey->IsDead()) {
                    doer->StartCombat(prey);
                    prey->StartCombat(doer);
                    break;
                }
    }
    s.fought = true;
}

void Say(Scene& s) {
    if (s.lines.empty() || Clock::now() < s.nextLine) return;
    s.nextLine = Clock::now() + kLineEvery;
    const std::string& line = s.lines[s.line++ % s.lines.size()];
    std::string who;
    for (auto& a : s.actors)
        if (a.side == 0)
            if (RE::Actor* actor = Get(a); actor && !actor->IsDead()) {
                const char* n = actor->GetDisplayFullName();
                who = n ? n : "";
                break;
            }
    const std::string text = who.empty() ? line : std::format("{}: {}", who, line);
    RE::SendHUDMessage::ShowHUDMessage(text.c_str());
}

gb::PlannedReport Report(Scene& s, bool playerLeft) {
    gb::PlannedReport r;
    r.playerLeft = playerLeft;
    r.byPlayer = s.playerStopped;
    r.playerJoined = s.playerJoined;
    for (auto& a : s.actors) {
        if (a.side == 0) {
            ++r.doers;
            if (a.down) ++r.actorsKilled;
        } else if (a.side == 1) {
            ++r.victims;
            if (a.down) ++r.victimsDown;
        } else if (a.side == 3) {
            ++r.captives;
            if (a.down) ++r.captivesDown;
        }
        g_cleanup.push_back(a.handle);
    }
    r.interrupted = s.playerStopped || (r.doers > 0 && r.actorsKilled >= r.doers);
    r.completed = !r.interrupted;
    r.actorsKilledByPlayer = s.playerStopped ? r.actorsKilled : 0;
    spdlog::info("politics: scene {} ended (left {}, stopped {}, joined {}; doers {}/{} down, victims {}/{}, captives {}/{})", s.id, playerLeft,
                 s.playerStopped, s.playerJoined, r.actorsKilled, r.doers, r.victimsDown, r.victims, r.captivesDown, r.captives);
    g_scene.reset();
    return r;
}

void Cleanup(RE::PlayerCharacter* player) {
    std::erase_if(g_cleanup, [&](const RE::ActorHandle& h) {
        auto p = h.get();
        RE::Actor* a = p ? p.get() : nullptr;
        if (!a) return true;
        if (a->GetPosition().GetDistance(player->GetPosition()) < kCleanupUnits && a->GetParentCell() == player->GetParentCell()) return false;
        if (a->IsPlayerTeammate()) return true;  // someone took him on: his to keep
        bodies::Dismiss(a);  // a named man's body is kept, only hidden
        return true;
    });
}

}  // namespace

void Extend(gb::PlanContext& ctx) {
    BuildLocationIds();
    auto* player = RE::PlayerCharacter::GetSingleton();
    for (auto* loc = player ? player->GetCurrentLocation() : nullptr; loc; loc = loc->parentLoc)
        if (auto it = g_locIds.find(loc->GetFormID()); it != g_locIds.end() && std::ranges::find(ctx.locations, it->second) == ctx.locations.end())
            ctx.locations.push_back(it->second);
    if (player) Cleanup(player);
}

void NoteSpawn(const gb::SpawnRequest& req, RE::Actor* a) {
    if (!a || req.scene.empty() || !req.planned) return;
    g_placed[req.planned].push_back({ a->GetHandle(), req.side, req.sceneRole, false });
}

bool SceneStarted(const gb::PlannedScene& scene) {
    auto placed = g_placed.find(scene.id);
    if (scene.direction.empty()) {  // not a politics scene
        g_placed.clear();
        return false;
    }
    Scene s;
    s.id = scene.id;
    s.direction = scene.direction;
    s.lines = scene.lines;
    s.started = Clock::now();
    s.nextLine = s.started + 4s;
    if (auto* player = RE::PlayerCharacter::GetSingleton()) s.where = player->GetPosition();
    if (placed != g_placed.end()) s.actors = std::move(placed->second);
    g_placed.clear();
    spdlog::info("politics: scene {} ({}) at {} with {} actors", scene.id, scene.direction, scene.spot.name, s.actors.size());
    g_scene = std::move(s);
    return true;
}

std::optional<gb::PlannedReport> Watch() {
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (!g_scene || !player) {
        gb::PlannedReport r;
        r.staged = false;
        return r;
    }
    Scene& s = *g_scene;
    if (s.actors.empty()) {  // nobody could be placed (no base): the sim settles it when the window passes
        g_scene.reset();
        gb::PlannedReport r;
        r.staged = false;
        return r;
    }
    if (player->GetPosition().GetDistance(s.where) > kLeaveUnits) return Report(s, true);
    Stage(s);
    Say(s);
    const auto now = Clock::now();
    const bool brawl = s.direction == "brawl";
    bool sideUp[4]{};
    for (auto& a : s.actors) {
        RE::Actor* actor = Get(a);
        if (!actor) {
            a.down = true;
            continue;
        }
        if (a.side == 0 && (TargetsPlayer(actor, player) || KilledByPlayer(actor, player))) s.playerStopped = true;
        if ((a.side == 1 || a.side == 3) && (TargetsPlayer(actor, player) || KilledByPlayer(actor, player))) s.playerJoined = true;
        if (!a.down) {
            if (actor->IsDead()) a.down = true;
            else if (brawl && people::HealthFraction(actor) < 0.25f) {
                a.down = true;  // beaten: out of the brawl before it kills him
                actor->StopCombat();
            }
        }
        if (!a.down && a.side >= 0 && a.side < 4) sideUp[a.side] = true;
    }
    // The execution: the axe falls after his last words, unless the player has stepped in.
    if (s.direction == "execution" && !s.executed && now - s.started >= kExecutionDelay && !s.playerStopped) {
        for (auto& a : s.actors)
            if (a.side == 3)
                if (RE::Actor* c = Get(a); c && !c->IsDead()) {
                    c->KillImmediate();  // (Unverified in game: no beheading animation; a body on the block)
                    a.down = true;
                }
        s.executed = true;
        return Report(s, false);
    }
    const bool fightOver = s.fought && (!sideUp[0] || (!sideUp[1] && !sideUp[3]));
    const bool timeUp = now - s.started >= (Violent(s.direction) ? kFightScene : kTalkScene);
    if (fightOver || timeUp || (s.playerStopped && !Violent(s.direction) && !sideUp[0])) return Report(s, false);
    return std::nullopt;
}

void Reset() {
    g_scene.reset();
    g_placed.clear();
    g_cleanup.clear();
}

}  // namespace grudge::politics
