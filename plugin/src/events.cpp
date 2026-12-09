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

// One offense per actor per few seconds: a flurry of sword blows is one assault.
bool Throttle(RE::FormID ref) {
    static std::unordered_map<RE::FormID, std::chrono::steady_clock::time_point> last;
    const auto now = std::chrono::steady_clock::now();
    auto& t = last[ref];
    if (now - t < 4s) return false;
    t = now;
    return true;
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
        if (target && cause == RE::PlayerCharacter::GetSingleton()) favors::NoteHit(target);
        if (target && cause && mercy::OnHit(target, cause, *e)) return RE::BSEventNotifyControl::kContinue;  // a blow on a beaten man
        if (!target || !cause || cause != RE::PlayerCharacter::GetSingleton() || IsPlayerSide(target) || target->IsDead()) return RE::BSEventNotifyControl::kContinue;
        if (!target->HasKeywordString("ActorTypeDragon") && (target->HasKeywordString("ActorTypeAnimal") || target->HasKeywordString("ActorTypeCreature"))) {
            return RE::BSEventNotifyControl::kContinue;  // TODO: horses (HorseAttacked against the owner)
        }
        if (!Throttle(target->GetFormID())) return RE::BSEventNotifyControl::kContinue;
        gb::GameEvent ev{ gb::GameEvent::Kind::Offense, people::Describe(target) };
        ev.offense = e->projectile ? gb::Offense::ShotAt : gb::Offense::Assault;
        ev.ctx.faceSeen = FaceSeen(target);
        ev.ctx.hold = ev.actor.hold;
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
        if (!dying->HasKeywordString("ActorTypeDragon") && (dying->HasKeywordString("ActorTypeAnimal") || dying->HasKeywordString("ActorTypeCreature")))
            return RE::BSEventNotifyControl::kContinue;
        auto* killer = e->actorKiller ? e->actorKiller->As<RE::Actor>() : nullptr;
        gb::GameEvent ev{ gb::GameEvent::Kind::Killed, people::Describe(dying) };
        ev.byPlayer = IsPlayerSide(killer);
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
