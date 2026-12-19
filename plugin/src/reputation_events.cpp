// The player's deeds the world notices: crimes and who saw them, intimidation and bribes, coin, gifts and rounds of
// drinks, healing, rescues, cleared camps. Event sinks only gather facts; scanning for witnesses or bystanders runs
// as an SKSE task on the main thread.
#include "state.h"

namespace grudge::reputation {
namespace {

constexpr RE::FormID kPlayer = 0x14, kGold = 0xF;

bool InFaction(RE::Actor* a, const char* editorID) {
    auto* f = RE::TESForm::LookupByEditorID<RE::TESFaction>(editorID);
    return a && f && a->IsInFaction(f);
}
bool Creature(RE::Actor* a) {
    return !a->HasKeywordString("ActorTypeDragon") && (a->HasKeywordString("ActorTypeAnimal") || a->HasKeywordString("ActorTypeCreature"));
}
bool Bystander(RE::Actor* a) {
    auto* player = RE::PlayerCharacter::GetSingleton();
    return a && a != player && !a->IsDead() && !Creature(a) && !people::IsFollower(a) && !a->IsCommandedActor() && !a->IsSummoned();
}
RE::Actor* Speaker() {
    auto* mtm = RE::MenuTopicManager::GetSingleton();
    if (!mtm) return nullptr;
    auto ref = mtm->speaker.get();
    if (!ref) ref = mtm->lastSpeaker.get();
    return ref ? ref->As<RE::Actor>() : nullptr;
}
bool MenuOpen(std::string_view name) {
    auto* ui = RE::UI::GetSingleton();
    return ui && ui->IsMenuOpen(name);
}
// Loaded bystanders within `radius` units of the player, nearest first.
std::vector<RE::Actor*> Around(float radius, std::size_t max) {
    std::vector<std::pair<float, RE::Actor*>> found;
    auto* player = RE::PlayerCharacter::GetSingleton();
    auto* lists = RE::ProcessLists::GetSingleton();
    if (!player || !lists) return {};
    const auto pos = player->GetPosition();
    for (auto& h : lists->highActorHandles) {
        auto a = h.get();
        if (!a || !Bystander(a.get())) continue;
        const float d = a->GetPosition().GetDistance(pos);
        if (d <= radius) found.emplace_back(d, a.get());
    }
    std::ranges::sort(found, {}, &std::pair<float, RE::Actor*>::first);
    std::vector<RE::Actor*> out;
    for (auto& [d, a] : found)
        if (out.size() < max) out.push_back(a);
    return out;
}
void Main(std::function<void()> fn) {
    if (auto* tasks = SKSE::GetTaskInterface()) tasks->AddTask(std::move(fn));
}
bool Throttle(RE::FormID key, std::chrono::seconds gap) {
    static std::mutex m;
    static std::unordered_map<RE::FormID, std::chrono::steady_clock::time_point> last;
    std::lock_guard lock(m);
    const auto now = std::chrono::steady_clock::now();
    auto& t = last[key];
    if (now - t < gap) return false;
    t = now;
    return true;
}

// Who saw it: bystanders near the player who detect him, except the guards (they are the law already) and anyone
// fighting him. Each gets his own reaction in the sim.
void ScanWitnesses(gb::Crime crime) {
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (!player) return;
    const std::string place = people::PlaceOf(player), hold = people::HoldOf(player);
    int n = 0;
    for (auto* a : Around(2500.0f, 8)) {
        if (InFaction(a, "IsGuardFaction")) continue;
        if (a->IsInCombat() && a->GetActorRuntimeData().currentCombatTarget.get().get() == player) continue;
        if (a->RequestDetectionLevel(player) <= 0) continue;
        gb::GameEvent ev{ gb::GameEvent::Kind::Witnessed, people::Describe(a) };
        ev.crime = crime;
        ev.place = place;
        ev.ctx.hold = hold;
        events::Push(std::move(ev));
        ++n;
    }
    spdlog::info("crime: {} at {} ({} witnesses)", gb::toString(crime), place, n);
    alignment::Deed(std::string(gb::alignCrimeKey(crime)), n);  // reputation: once per crime, seen or not
}

struct StatsSink : RE::BSTEventSink<RE::TESTrackedStatsEvent> {
    RE::BSEventNotifyControl ProcessEvent(const RE::TESTrackedStatsEvent* e, RE::BSTEventSource<RE::TESTrackedStatsEvent>*) override {
        if (!e || e->stat.empty()) return RE::BSEventNotifyControl::kContinue;
        const std::string_view stat = e->stat.c_str();
        // Skyrim's own crime statistics (vanilla stat names; unverified across every version).
        static const std::pair<std::string_view, gb::Crime> crimes[]{ { "Murders", gb::Crime::Murder }, { "Assaults", gb::Crime::Assault },
                                                                      { "Items Stolen", gb::Crime::Theft }, { "Pockets Picked", gb::Crime::Pickpocket },
                                                                      { "Trespasses", gb::Crime::Trespass }, { "Horses Stolen", gb::Crime::HorseTheft } };
        for (auto& [name, crime] : crimes)
            if (stat == name) {
                const gb::Crime c = crime;
                Main([c] { ScanWitnesses(c); });
                return RE::BSEventNotifyControl::kContinue;
            }
        if (stat == "Necks Bitten") {
            // A vampire feeding: who saw it (guards too: they are people), for reputation.
            Main([] {
                auto* player = RE::PlayerCharacter::GetSingleton();
                int n = 0;
                for (auto* a : Around(2500.0f, 8))
                    if (player && a->RequestDetectionLevel(player) > 0 && !(a->IsInCombat() && a->GetActorRuntimeData().currentCombatTarget.get().get() == player)) ++n;
                alignment::Deed("feed", n);
            });
            return RE::BSEventNotifyControl::kContinue;
        }
        if (stat == "Intimidations" || stat == "Bribes") {
            const bool bribe = stat == "Bribes";
            Main([bribe] {
                auto* who = Speaker();
                if (!who || !Bystander(who)) return;
                if (!bribe) alignment::Threat(who);  // reputation: "I know who you are..."
                gb::GameEvent ev{ bribe ? gb::GameEvent::Kind::Bribed : gb::GameEvent::Kind::Intimidated, people::Describe(who) };
                ev.place = people::PlaceOf(who);
                events::Push(std::move(ev));
            });
        }
        return RE::BSEventNotifyControl::kContinue;
    }
};

// Coin to a beggar (charity), a round at the inn (a drink for everyone near), gifts.
struct ContainerSink : RE::BSTEventSink<RE::TESContainerChangedEvent> {
    RE::BSEventNotifyControl ProcessEvent(const RE::TESContainerChangedEvent* e, RE::BSTEventSource<RE::TESContainerChangedEvent>*) override {
        if (!e || e->oldContainer != kPlayer || MenuOpen(RE::BarterMenu::MENU_NAME) || MenuOpen(RE::ContainerMenu::MENU_NAME)) return RE::BSEventNotifyControl::kContinue;
        const bool gold = e->baseObj == kGold;
        const RE::FormID to = e->newContainer;
        const int count = e->itemCount;
        Main([gold, to, count] {
            if (gold && to == 0 && MenuOpen(RE::DialogueMenu::MENU_NAME)) {
                auto* who = Speaker();
                if (!who || !Bystander(who)) return;
                if (InFaction(who, "JobPriestFaction") && count >= 25 && Throttle(who->GetFormID() ^ 0x20000000u, 60s)) {
                    alignment::TempleGift(count);  // reputation: atonement at the temple
                } else if (InFaction(who, "FavorJobsBeggarsFaction") || InFaction(who, "DLC2RRBeggarFaction")) {
                    gb::GameEvent ev{ gb::GameEvent::Kind::GoodDeed, people::Describe(who) };
                    ev.deed = gb::Deed::Charity;
                    ev.place = people::PlaceOf(who);
                    events::Push(std::move(ev));
                } else if ((InFaction(who, "JobInnkeeperFaction") || InFaction(who, "JobInnServer")) && count <= 30 && Throttle(who->GetFormID(), 60s)) {
                    // A small payment at the inn: a round. Everyone close by gets one (heuristic: a room costs about the same).
                    for (auto* a : Around(500.0f, 4)) {
                        if (a == who || InFaction(a, "IsGuardFaction")) continue;
                        gb::GameEvent ev{ gb::GameEvent::Kind::Kindness, people::Describe(a) };
                        ev.offense = gb::Offense::Drink;
                        ev.place = people::PlaceOf(a);
                        events::Push(std::move(ev));
                    }
                }
                return;
            }
            if (!to) return;
            auto* a = RE::TESForm::LookupByID<RE::Actor>(to);
            if (!a || !Bystander(a) || !(MenuOpen(RE::DialogueMenu::MENU_NAME) || MenuOpen(RE::GiftMenu::MENU_NAME)) || !Throttle(to, 10s)) return;
            gb::GameEvent ev{ gb::GameEvent::Kind::Kindness, people::Describe(a) };
            ev.offense = gold ? gb::Offense::Coin : gb::Offense::Gift;
            ev.place = people::PlaceOf(a);
            events::Push(std::move(ev));
        });
        return RE::BSEventNotifyControl::kContinue;
    }
};

// The player healed someone who was hurt.
struct MagicSink : RE::BSTEventSink<RE::TESMagicEffectApplyEvent> {
    RE::BSEventNotifyControl ProcessEvent(const RE::TESMagicEffectApplyEvent* e, RE::BSTEventSource<RE::TESMagicEffectApplyEvent>*) override {
        if (!e || !e->caster || !e->target || e->caster->GetFormID() != kPlayer) return RE::BSEventNotifyControl::kContinue;
        auto* target = e->target->As<RE::Actor>();
        auto* mgef = RE::TESForm::LookupByID<RE::EffectSetting>(e->magicEffect);
        if (!target || !mgef || !Bystander(target) || mgef->IsDetrimental() || mgef->data.primaryAV != RE::ActorValue::kHealth) return RE::BSEventNotifyControl::kContinue;
        const auto arch = mgef->GetArchetype();
        if (arch != RE::EffectSetting::Archetype::kValueModifier && arch != RE::EffectSetting::Archetype::kPeakValueModifier) return RE::BSEventNotifyControl::kContinue;
        if (people::HealthFraction(target) > 0.9f || !Throttle(target->GetFormID() ^ 0x40000000u, 60s)) return RE::BSEventNotifyControl::kContinue;
        gb::GameEvent ev{ gb::GameEvent::Kind::GoodDeed, people::Describe(target) };
        ev.deed = gb::Deed::Healed;
        ev.place = people::PlaceOf(target);
        events::Push(std::move(ev));
        return RE::BSEventNotifyControl::kContinue;
    }
};

// A dungeon or camp cleared while the player is in it.
struct ClearedSink : RE::BSTEventSink<RE::LocationCleared::Event> {
    RE::BSEventNotifyControl ProcessEvent(const RE::LocationCleared::Event*, RE::BSTEventSource<RE::LocationCleared::Event>*) override {
        Main([] {
            auto* player = RE::PlayerCharacter::GetSingleton();
            auto* loc = player ? player->GetCurrentLocation() : nullptr;
            if (!loc || alife::SettledByAlife(loc)) return;  // the guards cleared it off-screen, not he
            gb::GameEvent ev{ gb::GameEvent::Kind::GoodDeed };
            ev.deed = gb::Deed::CampCleared;
            ev.campName = loc->GetName() ? loc->GetName() : "";
            ev.place = people::HoldOf(player);
            events::Push(std::move(ev));
        });
        return RE::BSEventNotifyControl::kContinue;
    }
};

}  // namespace

// Called from the death sink: the one who died was fighting a bystander, and the player's side killed him.
void CheckRescue(RE::Actor* dying, RE::Actor* killer) {
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (!dying || !killer || !player || (killer != player && !people::IsFollower(killer))) return;
    auto saved = dying->GetActorRuntimeData().currentCombatTarget.get();
    RE::Actor* s = saved.get();
    if (!s || !Bystander(s) || s->IsHostileToActor(player)) return;
    gb::GameEvent ev{ gb::GameEvent::Kind::GoodDeed, people::Describe(s) };
    ev.deed = gb::Deed::Rescue;
    ev.place = people::PlaceOf(s);
    events::Push(std::move(ev));
}

void Install() {
    auto* holder = RE::ScriptEventSourceHolder::GetSingleton();
    if (!holder) return;
    static StatsSink stats;
    static ContainerSink container;
    static MagicSink magic;
    static ClearedSink cleared;
    holder->AddEventSink<RE::TESTrackedStatsEvent>(&stats);
    holder->AddEventSink<RE::TESContainerChangedEvent>(&container);
    holder->AddEventSink<RE::TESMagicEffectApplyEvent>(&magic);
    if (auto* src = RE::LocationCleared::GetEventSource()) src->AddEventSink(&cleared);
    spdlog::info("reputation: crime, kindness, healing and cleared-location sinks installed");
}

}  // namespace grudge::reputation
