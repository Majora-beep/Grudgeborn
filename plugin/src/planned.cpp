// Planned events in the game (gb/event.h, docs/DESIGN.md "Hunts and beasts"): where the player is, the sim may hand
// over an event to play live (a Great Hunt, a Silver Hand ambush, a Forsworn raid, a hagraven's rite) or evidence of one
// that already happened (bodies, torn livestock). Its actors arrive through GameApi::spawnNear (people.cpp), which
// registers them here by event and side; this file sets the two sides on each other and reports how it ended.
#include "state.h"

#include "gb/calendar.h"

namespace grudge::planned {
namespace {

using Clock = std::chrono::steady_clock;
using namespace std::chrono_literals;

constexpr float kNearUnits = 1000.0f;       // ~14 m: the player has found the evidence
constexpr float kFarUnits = 6000.0f;        // ~85 m: he is no longer part of it
constexpr float kCleanupUnits = 9000.0f;    // unnamed men of a finished event are taken away beyond this
constexpr auto kFarGrace = 15s;             // that far for this long: he left
constexpr auto kUnopposed = 60s;            // nobody stood against the doers (a rite, an empty farm): done
constexpr auto kLiveLimit = 5min;           // still going: leave it to the sim

struct Staged {
    RE::ActorHandle actor;
    int side = 0;
    bool corpse = false;
    bool named = false;   // a sim person (the sim follows him by gameRef)
};

struct Event {
    std::uint32_t id = 0;
    std::string behaviour, text;
    bool targetsPlayer = false;
    bool evidence = false;
    bool ended = false;
    bool playerHelped = false, playerJoined = false;
    Clock::time_point start{}, farSince{};
    std::vector<Staged> actors;
};

std::recursive_mutex g_mutex;  // the death sink; recursive: pollEvents spawns (Register) and kills corpses (OnDeath) while Tick holds it
std::vector<Event> g_events;
std::vector<std::pair<std::uint32_t, Staged>> g_unclaimed;  // spawned before pollEvents returned the scene
int g_poll = 0;
bool g_moonSet = false;

std::string FormString(const RE::TESForm* f) {
    const auto* file = f ? f->GetFile(0) : nullptr;
    if (!file) return {};
    const std::uint32_t local = file->IsLight() ? (f->GetFormID() & 0xFFF) : (f->GetFormID() & 0xFFFFFF);
    return std::format("{}:{:06X}", file->GetFilename(), local);
}

bool Alive(const Staged& s) {
    auto a = s.actor.get();
    return a && !a->IsDead() && !a->IsDisabled();
}

float DistanceToPlayer(const Staged& s, RE::PlayerCharacter* player) {
    auto a = s.actor.get();
    return a && player ? a->GetPosition().GetDistance(player->GetPosition()) : 1e9f;
}

RE::Actor* NearestOf(const Event& e, int side, RE::Actor* from) {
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
void SetOn(Event& e, RE::PlayerCharacter* player) {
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

void Report(Event& e, const gb::EventEnd& end) {
    e.ended = true;
    if (S().sim) S().sim->eventEnded(e.id, end);
    spdlog::info("event {} ({}) ended: live {}, succeeded {}, foiled {}, helped {}, joined {}", e.id, e.behaviour, end.live, end.succeeded, end.foiled,
                 end.playerHelped, end.playerJoined);
}

void Judge(Event& e, RE::PlayerCharacter* player) {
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
    auto* cell = player->GetParentCell();
    if (cell && cell->IsInteriorCell()) nearby = false;
    if (nearby) e.farSince = {};
    else if (e.farSince == Clock::time_point{}) e.farSince = now;
    const bool left = !nearby && now - e.farSince > kFarGrace;

    gb::EventEnd end;
    end.live = true;
    end.playerHelped = e.playerHelped;
    end.playerJoined = e.playerJoined;
    if (doers > 0 && doersAlive == 0) end.foiled = true;
    else if (prey > 0 && preyAlive == 0) end.succeeded = true;
    else if (prey == 0 && !e.targetsPlayer && nearby && now - e.start > kUnopposed) end.succeeded = true;
    else if (left && e.targetsPlayer) end.foiled = true;  // he outran the hunt
    else if (left || now - e.start > kLiveLimit) end.live = false;  // the sim settles it without him
    else return;
    Report(e, end);
}

// Men of a finished event who were never anyone to the sim go away once the player is far; named men stay (the sim
// follows them by gameRef), and the dead stay where they fell.
bool CleanUp(Event& e, RE::PlayerCharacter* player) {
    bool any = false;
    for (auto& s : e.actors) {
        if (s.named || s.corpse || !Alive(s)) continue;
        if (DistanceToPlayer(s, player) < kCleanupUnits) {
            any = true;
            continue;
        }
        if (auto a = s.actor.get()) {
            a->Disable();
            a->SetDelete(true);
        }
    }
    return any;
}

gb::EventContext Context(RE::PlayerCharacter* player, const gb::PlayerState& st) {
    gb::EventContext ctx;
    ctx.hold = st.hold;
    ctx.town = st.inTown ? people::PlaceOf(player) : std::string{};
    for (auto* loc = player->GetCurrentLocation(); loc; loc = loc->parentLoc)
        if (auto s = FormString(loc); !s.empty()) ctx.locations.push_back(std::move(s));
    ctx.night = st.night;
    ctx.outdoors = st.outdoors;
    ctx.inQuestScene = st.inDialogue;
    ctx.inCombat = st.inCombat;
    return ctx;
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

void Register(std::uint32_t eventId, int side, bool corpse, bool named, RE::Actor* actor) {
    if (!actor || !eventId) return;
    std::scoped_lock lock(g_mutex);
    Staged s{ actor->GetHandle(), side, corpse, named };
    for (auto& e : g_events)
        if (e.id == eventId) {
            e.actors.push_back(s);
            return;
        }
    g_unclaimed.emplace_back(eventId, s);
}

int OnDeath(RE::Actor* dying, RE::Actor* killer) {
    if (!dying) return 0;
    const auto handle = dying->GetHandle();
    auto* player = RE::PlayerCharacter::GetSingleton();
    const bool byPlayerSide = killer && (killer == player || people::IsFollower(killer));
    std::scoped_lock lock(g_mutex);
    for (auto& e : g_events)
        for (const auto& s : e.actors)
            if (s.actor == handle) {
                if (s.corpse) return -1;  // laid out dead: not a killing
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
    if (!s.settings.hunts.enabled) return;

    std::scoped_lock lock(g_mutex);
    bool live = false;
    for (auto& e : g_events) {
        if (e.evidence) {
            for (const auto& a : e.actors)
                if (DistanceToPlayer(a, player) < kNearUnits) {
                    if (!e.text.empty()) RE::SendHUDMessage::ShowHUDMessage(e.text.c_str());
                    s.sim->evidenceFound(e.id);
                    e.ended = true;
                    break;
                }
            continue;
        }
        if (!e.ended) {
            live = true;
            SetOn(e, player);
            Judge(e, player);
        }
    }
    std::erase_if(g_events, [&](Event& e) { return e.ended && !CleanUp(e, player); });

    if (live || ++g_poll < 4) return;  // one live event at a time; ask every 2 s
    g_poll = 0;
    auto scene = s.sim->pollEvents(Context(player, st));  // spawns its actors (Register) before it returns
    if (!scene) return;
    Event e;
    e.id = scene->id;
    e.behaviour = scene->behaviour;
    e.text = scene->text;
    e.targetsPlayer = scene->targetsPlayer;
    e.evidence = scene->evidence;
    e.start = Clock::now();
    for (auto it = g_unclaimed.begin(); it != g_unclaimed.end();)
        if (it->first == e.id) {
            e.actors.push_back(it->second);
            it = g_unclaimed.erase(it);
        } else {
            ++it;
        }
    if (e.actors.empty()) {  // nothing could be placed (a base missing): let the sim settle it
        spdlog::warn("event {} ({}): no actors could be placed", e.id, e.behaviour);
        if (!e.evidence) s.sim->eventEnded(e.id, {});
        return;
    }
    if (!e.evidence && !e.text.empty()) RE::SendHUDMessage::ShowHUDMessage(e.text.c_str());
    g_events.push_back(std::move(e));
}

void Reset() {
    std::scoped_lock lock(g_mutex);
    g_events.clear();
    g_unclaimed.clear();
    g_poll = 0;
    g_moonSet = false;
}

}  // namespace grudge::planned
