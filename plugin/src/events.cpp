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

// ---- locks and containers (the Powers' event triggers: Nocturnal's luck) ----
std::mutex g_lootMutex;
RE::ObjectRefHandle g_lockRef, g_container;
std::chrono::steady_clock::time_point g_lockpickAt;
std::vector<Loot> g_loot;  // taken from g_container recently

gb::GameEvent PlayerEvent(gb::GameEvent::Kind kind) {
    gb::GameEvent ev{ kind, {} };
    ev.ctx.hold = people::HoldOf(RE::PlayerCharacter::GetSingleton());
    return ev;
}

struct ActivateSink : RE::BSTEventSink<RE::TESActivateEvent> {
    RE::BSEventNotifyControl ProcessEvent(const RE::TESActivateEvent* e, RE::BSTEventSource<RE::TESActivateEvent>*) override {
        auto* player = RE::PlayerCharacter::GetSingleton();
        if (!e || !e->objectActivated || e->actionRef.get() != player) return RE::BSEventNotifyControl::kContinue;
        auto* ref = e->objectActivated.get();
        const auto* base = ref->GetBaseObject();
        if (!base) return RE::BSEventNotifyControl::kContinue;
        if (ref->IsLocked()) {
            std::lock_guard lock(g_lootMutex);
            g_lockRef = ref->GetHandle();
            g_lockpickAt = std::chrono::steady_clock::now();
            Push(PlayerEvent(gb::GameEvent::Kind::PlayerLockpick));
        } else if (base->Is(RE::FormType::Container) || (ref->As<RE::Actor>() && ref->As<RE::Actor>()->IsDead())) {
            std::lock_guard lock(g_lootMutex);
            if (g_container != ref->GetHandle()) g_loot.clear();
            g_container = ref->GetHandle();
            Push(PlayerEvent(gb::GameEvent::Kind::PlayerOpened));
        }
        return RE::BSEventNotifyControl::kContinue;
    }
};

struct LockSink : RE::BSTEventSink<RE::TESLockChangedEvent> {
    RE::BSEventNotifyControl ProcessEvent(const RE::TESLockChangedEvent* e, RE::BSTEventSource<RE::TESLockChangedEvent>*) override {
        if (!e || !e->lockedObject || e->lockedObject->IsLocked()) return RE::BSEventNotifyControl::kContinue;
        std::lock_guard lock(g_lootMutex);
        // Only a lock the player was just picking (keys and scripts open others too).
        if (e->lockedObject->GetHandle() != g_lockRef || std::chrono::steady_clock::now() - g_lockpickAt > 120s) return RE::BSEventNotifyControl::kContinue;
        Push(PlayerEvent(gb::GameEvent::Kind::PlayerUnlocked));
        return RE::BSEventNotifyControl::kContinue;
    }
};

struct ContainerSink : RE::BSTEventSink<RE::TESContainerChangedEvent> {
    RE::BSEventNotifyControl ProcessEvent(const RE::TESContainerChangedEvent* e, RE::BSTEventSource<RE::TESContainerChangedEvent>*) override {
        auto* player = RE::PlayerCharacter::GetSingleton();
        if (!e || !player || e->newContainer != player->GetFormID() || e->oldContainer == 0 || e->itemCount <= 0) return RE::BSEventNotifyControl::kContinue;
        std::lock_guard lock(g_lootMutex);
        auto container = g_container.get();
        if (!container || container->GetFormID() != e->oldContainer) return RE::BSEventNotifyControl::kContinue;
        const bool first = g_loot.empty();
        g_loot.push_back({ e->baseObj, e->itemCount, std::chrono::steady_clock::now() });
        if (first) Push(PlayerEvent(gb::GameEvent::Kind::PlayerLooted));  // one chance per container visit
        return RE::BSEventNotifyControl::kContinue;
    }
};

// Talking to someone the player could marry: Mara's chance (once per person per ten minutes).
struct MenuSink : RE::BSTEventSink<RE::MenuOpenCloseEvent> {
    RE::BSEventNotifyControl ProcessEvent(const RE::MenuOpenCloseEvent* e, RE::BSTEventSource<RE::MenuOpenCloseEvent>*) override {
        if (!e || !e->opening || e->menuName != RE::DialogueMenu::MENU_NAME) return RE::BSEventNotifyControl::kContinue;
        auto* topics = RE::MenuTopicManager::GetSingleton();
        auto speaker = topics ? topics->speaker.get() : nullptr;
        auto* npc = speaker ? speaker->As<RE::Actor>() : nullptr;
        static auto* potential = RE::TESForm::LookupByID<RE::TESFaction>(0x00019809);  // PotentialMarriageFaction
        static auto* married = RE::TESForm::LookupByID<RE::TESFaction>(0x000C6472);    // PlayerMarriedFaction
        if (!npc || !potential || !npc->IsInFaction(potential) || (married && npc->IsInFaction(married))) return RE::BSEventNotifyControl::kContinue;
        static std::unordered_map<RE::FormID, std::chrono::steady_clock::time_point> last;
        const auto now = std::chrono::steady_clock::now();
        auto& t = last[npc->GetFormID()];
        if (t.time_since_epoch().count() != 0 && now - t < 10min) return RE::BSEventNotifyControl::kContinue;
        t = now;
        Push(PlayerEvent(gb::GameEvent::Kind::PlayerCourting));
        return RE::BSEventNotifyControl::kContinue;
    }
};

}  // namespace

RE::ObjectRefHandle LastLock() {
    std::lock_guard lock(g_lootMutex);
    return g_lockRef;
}

RE::ObjectRefHandle LastContainer() {
    std::lock_guard lock(g_lootMutex);
    return g_container;
}

std::vector<Loot> RecentLoot() {
    std::lock_guard lock(g_lootMutex);
    const auto now = std::chrono::steady_clock::now();
    std::erase_if(g_loot, [&](const Loot& l) { return now - l.at > 120s; });
    return g_loot;
}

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
    static ActivateSink activate;
    static LockSink locks;
    static ContainerSink containers;
    events->AddEventSink<RE::TESActivateEvent>(&activate);
    events->AddEventSink<RE::TESLockChangedEvent>(&locks);
    events->AddEventSink<RE::TESContainerChangedEvent>(&containers);
    if (auto* ui = RE::UI::GetSingleton()) {
        static MenuSink menus;
        ui->AddEventSink<RE::MenuOpenCloseEvent>(&menus);
    }
    spdlog::info("events: hit, death, activate, lock and container sinks installed");
    // TODO: dialogue (Met / Insult / Intimidate / Defused), theft and pickpocket, bleedout (Downed), surrender (Spared / Mercy).
}

}  // namespace grudge::events
