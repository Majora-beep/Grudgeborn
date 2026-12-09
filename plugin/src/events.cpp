// Skyrim events -> GameEvents, queued for the main-thread tick.
#include "state.h"

namespace grudge::events {
namespace {

std::mutex g_mutex;
std::vector<gb::GameEvent> g_queue;

bool IsPlayerSide(RE::Actor* a) {
    auto* player = RE::PlayerCharacter::GetSingleton();
    return a && (a == player || a->IsPlayerTeammate() || a->IsCommandedActor());
}

std::mutex g_timesMutex;

// One offense per (victim, culprit) per few seconds: a flurry of sword blows is one assault.
bool Throttle(RE::FormID victim, RE::FormID culprit, std::chrono::seconds gap = 4s) {
    static std::unordered_map<std::uint64_t, std::chrono::steady_clock::time_point> last;
    std::lock_guard lock(g_timesMutex);
    const auto now = std::chrono::steady_clock::now();
    auto& t = last[(std::uint64_t{ victim } << 32) | culprit];
    if (now - t < gap) return false;
    t = now;
    return true;
}

// When the player last struck someone: a follower's deed is shared blame if the player joined in.
std::unordered_map<RE::FormID, std::chrono::steady_clock::time_point> g_playerHits;
void MarkPlayerHit(RE::FormID victim) {
    std::lock_guard lock(g_timesMutex);
    g_playerHits[victim] = std::chrono::steady_clock::now();
}
bool PlayerHitRecently(RE::FormID victim) {
    std::lock_guard lock(g_timesMutex);
    auto it = g_playerHits.find(victim);
    return it != g_playerHits.end() && std::chrono::steady_clock::now() - it->second < 15s;
}

bool Creature(RE::Actor* a) {
    return !a->HasKeywordString("ActorTypeDragon") && (a->HasKeywordString("ActorTypeAnimal") || a->HasKeywordString("ActorTypeCreature"));
}

bool FaceSeen(RE::Actor* victim) {
    // TODO: masks / hoods (a worn helmet covering the face) and detection (did he see who did it?).
    (void)victim;
    return true;
}

struct HitSink : RE::BSTEventSink<RE::TESHitEvent> {
    RE::BSEventNotifyControl ProcessEvent(const RE::TESHitEvent* e, RE::BSTEventSource<RE::TESHitEvent>*) override {
        if (!e || !e->target || !e->cause) return RE::BSEventNotifyControl::kContinue;
        auto* target = e->target->As<RE::Actor>();
        auto* cause = e->cause->As<RE::Actor>();
        auto* player = RE::PlayerCharacter::GetSingleton();
        if (target && cause == player) favors::NoteHit(target);
        if (target && cause && mercy::OnHit(target, cause, *e)) return RE::BSEventNotifyControl::kContinue;  // a blow on a beaten man
        if (!target || !cause || target->IsDead()) return RE::BSEventNotifyControl::kContinue;

        // Someone outside the player's side hurt a follower: the follower remembers him.
        if (people::IsFollower(target) && !IsPlayerSide(cause) && !Creature(cause)) {
            const bool downed = people::HealthFraction(target) < 0.2f;
            if (Throttle(target->GetFormID(), cause->GetFormID(), downed ? 30s : 6s)) {
                gb::GameEvent ev{ gb::GameEvent::Kind::FollowerHurt, people::Describe(cause) };
                ev.follower = people::DescribeFollower(target);
                ev.downed = downed;
                ev.ctx.hold = ev.actor.hold;
                Push(std::move(ev));
            }
            return RE::BSEventNotifyControl::kContinue;
        }

        const bool byPlayer = cause == player;
        const bool byFollower = !byPlayer && people::IsFollower(cause);
        if ((!byPlayer && !byFollower) || IsPlayerSide(target) || Creature(target)) return RE::BSEventNotifyControl::kContinue;  // TODO: horses
        if (byPlayer) MarkPlayerHit(target->GetFormID());
        if (!Throttle(target->GetFormID(), cause->GetFormID())) return RE::BSEventNotifyControl::kContinue;
        gb::GameEvent ev{ gb::GameEvent::Kind::Offense, people::Describe(target) };
        ev.offense = e->projectile ? gb::Offense::ShotAt : gb::Offense::Assault;
        ev.ctx.faceSeen = FaceSeen(target);
        ev.ctx.hold = ev.actor.hold;
        if (byFollower) {
            ev.follower = people::DescribeFollower(cause);
            ev.alsoPlayer = PlayerHitRecently(target->GetFormID());
        }
        Push(std::move(ev));
        return RE::BSEventNotifyControl::kContinue;
    }
};

struct DeathSink : RE::BSTEventSink<RE::TESDeathEvent> {
    RE::BSEventNotifyControl ProcessEvent(const RE::TESDeathEvent* e, RE::BSTEventSource<RE::TESDeathEvent>*) override {
        if (!e || !e->actorDying || !e->dead) return RE::BSEventNotifyControl::kContinue;  // dead=false is the dying start
        auto* dying = e->actorDying->As<RE::Actor>();
        favors::OnDeath(dying, e->actorKiller ? e->actorKiller->As<RE::Actor>() : nullptr);  // whoever dying was fighting was saved
        if (!dying || IsPlayerSide(dying) || dying->IsSummoned()) return RE::BSEventNotifyControl::kContinue;
        auto* killer = e->actorKiller ? e->actorKiller->As<RE::Actor>() : nullptr;
        reputation::CheckRescue(dying, killer);  // wolves and bandits alike
        if (Creature(dying)) return RE::BSEventNotifyControl::kContinue;
        gb::GameEvent ev{ gb::GameEvent::Kind::Killed, people::Describe(dying) };
        ev.byPlayer = IsPlayerSide(killer);
        if (killer && people::IsFollower(killer)) {  // the follower's kill; shared if the player was in the fight
            ev.follower = people::DescribeFollower(killer);
            ev.alsoPlayer = PlayerHitRecently(dying->GetFormID());
        }
        ev.ctx.hold = ev.actor.hold;
        Push(std::move(ev));
        return RE::BSEventNotifyControl::kContinue;
    }
};

}  // namespace

void Push(gb::GameEvent ev) {
    std::lock_guard lock(g_mutex);
    if (g_queue.size() < 256) g_queue.push_back(std::move(ev));
}

std::vector<gb::GameEvent> Drain() {
    std::lock_guard lock(g_mutex);
    return std::exchange(g_queue, {});
}

void Install() {
    auto* events = RE::ScriptEventSourceHolder::GetSingleton();
    if (!events) {
        spdlog::error("events: no ScriptEventSourceHolder");
        return;
    }
    static HitSink hit;
    static DeathSink death;
    events->AddEventSink<RE::TESHitEvent>(&hit);
    events->AddEventSink<RE::TESDeathEvent>(&death);
    spdlog::info("events: hit and death sinks installed");
    mercy::Install();
    favors::Install();
    // TODO: dialogue (Met / Insult / Intimidate / Defused), theft and pickpocket.
}

}  // namespace grudge::events
