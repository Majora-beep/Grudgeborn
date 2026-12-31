// Skyrim events -> GameEvents, queued for the main-thread tick.
#include "state.h"

namespace grudge::events {
namespace {

std::mutex g_mutex;
std::vector<gb::GameEvent> g_queue;

bool IsPlayerSide(RE::Actor* a) {
    return people::OnPlayerSide(a);
}

// Whose kill is the player's: narrower, or a guard who happens to walk with him would kill in his name.
bool KillsForPlayer(RE::Actor* a) {
    return a && (a == RE::PlayerCharacter::GetSingleton() || a->IsPlayerTeammate() || a->IsCommandedActor());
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

using people::Creature;

// Did he see who did it? A follower's face is his own (byPlayer false).
void Face(gb::OffenseContext& ctx, RE::Actor* victim, bool byPlayer) {
    ctx.masked = byPlayer && masks::HidesFrom(victim);
    ctx.faceSeen = !ctx.masked;
}

// Healing, courage, a ward: the game calls that a hit too.
bool Harmless(const RE::TESHitEvent& e) {
    const auto* m = RE::TESForm::LookupByID<RE::MagicItem>(e.source);
    return m && !m->effects.empty() && std::ranges::none_of(m->effects, [](const RE::Effect* fx) { return fx && fx->baseEffect && (fx->baseEffect->IsHostile() || fx->baseEffect->IsDetrimental()); });
}

bool Open(RE::TESQuest* q, std::initializer_list<std::uint16_t> objectives) {
    if (!q || !quests::Running(q)) return false;
    for (const auto* o : q->objectives)
        if (o && std::ranges::find(objectives, o->index) != objectives.end() && o->state == RE::QUEST_OBJECTIVE_STATE::kDisplayed) return true;
    return false;
}

// The player's blow was asked for by the game: no wrong to anyone. (A player's report, 2026-12-29: the Greybeards disliked him
// for the shout they had told him to use on them.) Skyrim.esm, checked in the records:
//   MQ105 0242BA objectives 20 and 40 "Demonstrate your 'Unrelenting Force' Shout": the Voice on anyone of GreybeardFaction 02C6C8
//   C00 04B2D9 objective 20 "Train with Vilkas": Vilkas 01A694
//   DGIntimidateQuest: the game's own brawls, against the one in its alias
bool AskedFor(RE::Actor* target, const RE::TESHitEvent& e) {
    const auto* base = target->GetActorBase();
    if (base && base->GetFormID() == 0x01A694 && Open(RE::TESForm::LookupByID<RE::TESQuest>(0x04B2D9), { 20 })) return true;
    if (auto* greybeards = RE::TESForm::LookupByID<RE::TESFaction>(0x02C6C8); greybeards && target->IsInFaction(greybeards)) {
        const auto* src = RE::TESForm::LookupByID(e.source);
        if (!(src && src->Is(RE::FormType::Weapon)) && Open(RE::TESForm::LookupByID<RE::TESQuest>(0x0242BA), { 20, 40 })) return true;
    }
    auto* brawl = RE::TESForm::LookupByEditorID<RE::TESQuest>("DGIntimidateQuest");
    if (brawl && quests::Running(brawl))
        for (auto* al : brawl->aliases)
            if (auto* ref = al ? skyrim_cast<RE::BGSRefAlias*>(al) : nullptr; ref && ref->GetReference() == target) return true;
    return false;
}

struct HitSink : RE::BSTEventSink<RE::TESHitEvent> {
    RE::BSEventNotifyControl ProcessEvent(const RE::TESHitEvent* e, RE::BSTEventSource<RE::TESHitEvent>*) override {
        if (!e || !e->target || !e->cause) return RE::BSEventNotifyControl::kContinue;
        auto* target = e->target->As<RE::Actor>();
        auto* cause = e->cause->As<RE::Actor>();
        auto* player = RE::PlayerCharacter::GetSingleton();
        if (street::Fights(target, cause)) return RE::BSEventNotifyControl::kContinue;  // fists, agreed on
        const bool noWrong = target && cause && cause != target && (Harmless(*e) || (cause == player && AskedFor(target, *e)));
        if (target && cause == player && !noWrong) favors::NoteHit(target);
        if (target && cause == player && !noWrong) reputation::OnHit(target, *e);
        if (target && cause) witness::NoteHit(target, cause, *e);
        if (target && cause && mercy::OnHit(target, cause, *e)) return RE::BSEventNotifyControl::kContinue;  // a blow on a beaten man
        if (!target || !cause || target->IsDead() || noWrong) return RE::BSEventNotifyControl::kContinue;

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
        Face(ev.ctx, target, byPlayer);
        ev.ctx.hold = ev.actor.hold;
        ev.ctx.blow = true;
        if (byFollower) {
            ev.follower = people::DescribeFollower(cause);
            ev.alsoPlayer = PlayerHitRecently(target->GetFormID());
        }
        Push(std::move(ev));
        return RE::BSEventNotifyControl::kContinue;
    }
};

// Making death stick (world_comeback.cpp): was a soul trap on him, or fire, as he died? Read at the dying start, when
// his effects are still on him, and kept for the death that follows.
struct SureMarks { bool soul = false, fire = false; };
std::unordered_map<RE::FormID, SureMarks> g_sure;
SureMarks ReadSure(RE::Actor* a) {
    SureMarks m;
    auto* mt = a ? a->AsMagicTarget() : nullptr;
    if (!mt) return m;
    m.soul = mt->HasEffectWithArchetype(RE::EffectArchetypes::ArchetypeID::kSoulTrap);
    if (auto* list = mt->GetActiveEffectList())
        for (auto* ae : *list)
            if (auto* fx = ae ? ae->GetBaseObject() : nullptr; fx && !ae->flags.any(RE::ActiveEffect::Flag::kInactive) &&
                fx->data.resistVariable == RE::ActorValue::kResistFire && fx->IsHostile())
                m.fire = true;
    return m;
}

struct DeathSink : RE::BSTEventSink<RE::TESDeathEvent> {
    RE::BSEventNotifyControl ProcessEvent(const RE::TESDeathEvent* e, RE::BSTEventSource<RE::TESDeathEvent>*) override {
        if (e && e->actorDying && !e->dead) mercy::OnDying(e->actorDying->As<RE::Actor>(), e->actorKiller ? e->actorKiller->As<RE::Actor>() : nullptr);
        if (e && e->actorDying && !e->dead) reputation::OnDying(e->actorDying->As<RE::Actor>(), e->actorKiller ? e->actorKiller->As<RE::Actor>() : nullptr);
        if (e && e->actorDying && !e->dead)  // the dying start
            if (auto* a = e->actorDying->As<RE::Actor>(); a && !IsPlayerSide(a)) {
                if (const SureMarks m = ReadSure(a); m.soul || m.fire) g_sure[a->GetFormID()] = m;
                else g_sure.erase(a->GetFormID());
            }
        if (!e || !e->actorDying || !e->dead) return RE::BSEventNotifyControl::kContinue;  // dead=false is the dying start
        auto* dying = e->actorDying->As<RE::Actor>();
        favors::OnDeath(dying, e->actorKiller ? e->actorKiller->As<RE::Actor>() : nullptr);  // whoever dying was fighting was saved
        raids::OnDeath(dying, KillsForPlayer(e->actorKiller ? e->actorKiller->As<RE::Actor>() : nullptr));  // a raider, defender or courier
        if (dying) reputation::OnDeath(dying, e->actorKiller ? e->actorKiller->As<RE::Actor>() : nullptr, KillsForPlayer(e->actorKiller ? e->actorKiller->As<RE::Actor>() : nullptr));
        if (!dying || IsPlayerSide(dying) || dying->IsSummoned()) return RE::BSEventNotifyControl::kContinue;
        auto* killer = e->actorKiller ? e->actorKiller->As<RE::Actor>() : nullptr;
        const int staged = hunts::OnDeath(dying, killer);  // -1: a body laid out for an event, 1: a man in one
        if (staged < 0) return RE::BSEventNotifyControl::kContinue;
        reputation::CheckRescue(dying, killer);  // wolves and bandits alike
        if (Creature(dying) && staged == 0 && !(S().sim && S().sim->nameFor(dying->GetFormID()))) return RE::BSEventNotifyControl::kContinue;  // a werewolf of the sim's is still a man; so is a machine an older version named
        gb::GameEvent ev{ gb::GameEvent::Kind::Killed, people::Describe(dying) };
        ev.byPlayer = KillsForPlayer(killer);
        ev.questKill = ev.actor.race == gb::Race::Dragon && reputation::QuestDragon(dying);
        if (killer && people::IsFollower(killer)) {  // the follower's kill; shared if the player was in the fight
            ev.follower = people::DescribeFollower(killer);
            ev.alsoPlayer = PlayerHitRecently(dying->GetFormID());
        }
        Face(ev.ctx, dying, ev.byPlayer && killer == RE::PlayerCharacter::GetSingleton());
        ev.ctx.hold = ev.actor.hold;
        if (ev.byPlayer) witness::Scan(dying, killer, ev);  // who saw it, and what the body tells
        {
            SureMarks m = ReadSure(dying);
            if (auto it = g_sure.find(dying->GetFormID()); it != g_sure.end()) {
                m.soul |= it->second.soul;
                m.fire |= it->second.fire;
                g_sure.erase(it);
            }
            ev.soulTrapped = m.soul && ev.byPlayer;
            ev.burned = m.fire && ev.byPlayer;
        }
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
    std::vector<gb::GameEvent> out;
    {
        std::lock_guard lock(g_mutex);
        out = std::exchange(g_queue, {});
    }
    for (auto& ev : out)  // the blow that killed him: known only now, his death event comes a moment later
        if (ev.kind == gb::GameEvent::Kind::Offense && ev.ctx.blow)
            if (auto* a = RE::TESForm::LookupByID<RE::Actor>(ev.actor.gameRef)) {
                auto* av = a->AsActorValueOwner();
                ev.ctx.lethal = a->IsDead() || (av && av->GetActorValue(RE::ActorValue::kHealth) <= 0);
            }
    return out;
}

void FightOver(RE::FormID who) {
    std::lock_guard lock(g_timesMutex);
    g_playerHits.erase(who);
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
    mercy::Install();
    favors::Install();
    // TODO: dialogue (Met / Insult / Intimidate / Defused), theft and pickpocket, bleedout (Downed), surrender (Spared / Mercy).
}

}  // namespace grudge::events
