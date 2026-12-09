// Planned events in front of the player (core: world_planned.cpp, gb/planned.h; faction politics: world_politics.cpp).
//
// Every few seconds: where is the player (hold, town, the Location chain)? If a planned event is due here, the sim
// spawns its people (Simulation::pollPlanned -> GameApi::spawnNear) and this file stages it by its direction:
// a fight between the sides, an execution, or talk shown as lines. It watches who is down and whom the player
// struck, and reports the end (Simulation::plannedEnded). Walk away and the rest is settled off-screen.
// Elsewhere it shows the signs of what happened here (Simulation::evidenceHere).
#include "state.h"

namespace grudge::planned {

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
    gb::EventId event = 0;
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
std::vector<RE::ActorHandle> g_cleanup;   // left over from ended scenes: removed once the player is far away
int g_poll = 0, g_evidence = 0;

constexpr float kLeaveUnits = 7000.0f;    // further than this from where it began: he walked away
constexpr float kCleanupUnits = 8000.0f;
constexpr auto kTalkScene = 90s;          // a speech, a song, a hand-off: how long it plays
constexpr auto kFightScene = 240s;        // a fight left to run this long ends as it stands
constexpr auto kExecutionDelay = 25s;     // the condemned's last words, then the axe
constexpr auto kLineEvery = 8s;

bool Violent(const std::string& d) { return d == "ambush" || d == "duel" || d == "driveoff" || d == "raid" || d == "burn" || d == "brawl"; }

// "Skyrim.esm:018A56" for a form; light plugins keep the low three digits.
std::string FormString(const RE::TESForm* f) {
    const auto* file = f ? f->GetFile(0) : nullptr;
    if (!file) return {};
    const bool light = file->IsLight();
    const RE::FormID local = f->GetFormID() & (light ? 0xFFFu : 0xFFFFFFu);
    return std::format("{}:{:06X}", file->GetFilename(), local);
}

gb::SceneContext Context(RE::PlayerCharacter* player) {
    gb::SceneContext c;
    c.hold = people::HoldOf(player);
    if (people::InTown(player)) c.town = people::PlaceOf(player);
    for (auto* loc = player->GetCurrentLocation(); loc; loc = loc->parentLoc) {
        if (auto s = FormString(loc); !s.empty()) c.locations.push_back(std::move(s));
        if (const char* id = loc->GetFormEditorID(); id && *id) c.locations.emplace_back(id);
    }
    auto* cell = player->GetParentCell();
    c.interior = cell && cell->IsInteriorCell();
    c.onRoad = !c.interior && c.town.empty();
    if (auto* cal = RE::Calendar::GetSingleton()) {
        const float h = cal->GetHour();
        c.night = h >= 21.0f || h < 5.0f;
    }
    auto* ui = RE::UI::GetSingleton();
    c.inQuestScene = (ui && ui->IsMenuOpen(RE::DialogueMenu::MENU_NAME)) || player->IsInCombat();
    return c;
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

void Begin(const gb::PlannedScene& sc, RE::PlayerCharacter* player) {
    Scene s;
    s.event = sc.event;
    s.direction = sc.direction;
    s.lines = sc.lines;
    s.started = Clock::now();
    s.nextLine = s.started + 4s;
    s.where = player->GetPosition();
    for (const auto& a : S().sim->sceneActors(sc.event))
        if (auto* actor = RE::TESForm::LookupByID<RE::Actor>(a.ref)) s.actors.push_back({ actor->GetHandle(), a.side, a.role, false });
    if (!sc.text.empty()) RE::SendHUDMessage::ShowHUDMessage(sc.text.c_str());
    spdlog::info("planned: scene {} ({}) at {} with {} actors", sc.event, sc.direction, sc.place, s.actors.size());
    if (s.actors.empty()) {
        // Nobody could be placed (no base): it plays out off-screen as if he had walked away.
        gb::SceneReport r;
        r.event = sc.event;
        r.playerLeft = true;
        S().sim->plannedEnded(r);
        return;
    }
    g_scene = std::move(s);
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

void End(Scene& s, bool playerLeft) {
    gb::SceneReport r;
    r.event = s.event;
    r.playerLeft = playerLeft;
    r.playerStopped = s.playerStopped;
    r.playerJoined = s.playerJoined;
    for (auto& a : s.actors) {
        int* count = a.side == 0 ? &r.doers : a.side == 1 ? &r.victims : a.side == 3 ? &r.captives : nullptr;
        int* down = a.side == 0 ? &r.doersDown : a.side == 1 ? &r.victimsDown : a.side == 3 ? &r.captivesDown : nullptr;
        if (!count) continue;
        ++*count;
        if (a.down) ++*down;
        g_cleanup.push_back(a.handle);
    }
    spdlog::info("planned: scene {} ended (left {}, stopped {}, joined {}; doers {}/{} down, victims {}/{}, captives {}/{})", s.event, playerLeft,
                 r.playerStopped, r.playerJoined, r.doersDown, r.doers, r.victimsDown, r.victims, r.captivesDown, r.captives);
    S().sim->plannedEnded(r);
    g_scene.reset();
}

void Watch(Scene& s, RE::PlayerCharacter* player) {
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
        End(s, false);
        return;
    }
    const bool fightOver = s.fought && (!sideUp[0] || (!sideUp[1] && !sideUp[3]));
    const bool timeUp = now - s.started >= (Violent(s.direction) ? kFightScene : kTalkScene);
    if (fightOver || timeUp || (s.playerStopped && !Violent(s.direction) && !sideUp[0])) End(s, false);
}

void Cleanup(RE::PlayerCharacter* player) {
    std::erase_if(g_cleanup, [&](const RE::ActorHandle& h) {
        auto p = h.get();
        RE::Actor* a = p ? p.get() : nullptr;
        if (!a) return true;
        if (a->GetPosition().GetDistance(player->GetPosition()) < kCleanupUnits && a->GetParentCell() == player->GetParentCell()) return false;
        if (a->IsPlayerTeammate()) return true;  // someone took him on: his to keep
        a->Disable();
        a->SetDelete(true);
        return true;
    });
}

}  // namespace

void Reset() {
    g_scene.reset();
    g_cleanup.clear();
    g_poll = g_evidence = 0;
}

void Tick() {
    auto& s = S();
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (!s.sim || !s.worldReady || !player) return;
    if (g_scene) {
        Scene& sc = *g_scene;
        if (player->GetPosition().GetDistance(sc.where) > kLeaveUnits || player->GetParentCell() == nullptr) {
            End(sc, true);
            return;
        }
        Stage(sc);
        Say(sc);
        Watch(sc, player);
        return;
    }
    if (++g_poll >= 6) {  // every 3 s
        g_poll = 0;
        Cleanup(player);
        const gb::SceneContext ctx = Context(player);
        if (!ctx.inQuestScene)
            if (auto sc = s.sim->pollPlanned(ctx)) {
                Begin(*sc, player);
                return;
            }
        if (++g_evidence >= 3) {  // every 9 s: the signs of what happened here
            g_evidence = 0;
            for (const auto& text : s.sim->evidenceHere(ctx)) RE::SendHUDMessage::ShowHUDMessage(text.c_str());
        }
    }
}

}  // namespace grudge::planned
