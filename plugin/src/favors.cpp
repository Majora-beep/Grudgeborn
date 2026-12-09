// Favours and debts, the game side (the rules are in the core: world_favors.cpp, rules.h).
//
//   * Rescues: when C dies, the one C was fighting (C's current combat target, B) was saved by C's killer (A), if B is
//     not hostile to A. The player can be A or B. B on his knees or under a quarter health: a life saved.
//   * Inn: entering a location with the LocTypeInn keyword; a debtor in the same cell may pay for room and drink.
//   * Arrest: a guard opens dialogue while the player has a bounty with the guard's crime faction; a debtor with standing
//     in the hold may pay it (TESFaction::SetCrimeGold, the engine's own crime gold).
//   * Near death: the player under a fifth of his health in a fight; a debtor right there may pull him out.
//   * Framed: in town, every few seconds, the people around the player are offered to the sim; a coward who hates him
//     may pay a guard to accuse him (TESFaction::ModCrimeGold on a nearby guard's crime faction, non-violent).
//   * Muscle: a debtor coming to the player's aid in an ambush is brought in by GameApi::spawnNear with ally set; he is
//     made a teammate for the fight and released when it's over.
//
// Main thread only: the ticker is an SKSE task, the sinks are called by the game on its main thread.
#include "state.h"

#include <unordered_map>

namespace grudge::favors {
namespace {

using Clock = std::chrono::steady_clock;
using Flags = RE::Actor::BOOL_BITS;

constexpr float kRescueRangeUnits = 6000.0f;  // NPC-to-NPC rescues only near the player
constexpr float kNearbyUnits = 4000.0f;
constexpr auto kPairCooldown = 120s;
constexpr auto kNearDeathCooldown = 600s;
constexpr auto kAllyLinger = 20s;             // out of combat this long: the ally goes his way
constexpr float kInnCooldownHours = 24.0f;
constexpr auto kTownLook = 15s;

RE::PlayerCharacter* Player() { return RE::PlayerCharacter::GetSingleton(); }

std::unordered_map<std::uint64_t, Clock::time_point> g_pairs;
std::unordered_map<RE::FormID, float> g_inns;      // location -> game hour last paid at
std::unordered_map<RE::FormID, RE::ActorHandle> g_allies;
Clock::time_point g_nearDeath{}, g_peace{}, g_townLook{};
RE::FormID g_lastLoc = 0;

float HealthShare(RE::Actor* a) {
    auto* av = a->AsActorValueOwner();
    const float max = av->GetPermanentActorValue(RE::ActorValue::kHealth);
    return max > 0 ? std::clamp(av->GetActorValue(RE::ActorValue::kHealth) / max, 0.0f, 1.0f) : 1.0f;
}

bool Person(RE::Actor* a) { return a && (a == Player() || a->HasKeywordString("ActorTypeNPC")); }

float GameHours() {
    auto* cal = RE::Calendar::GetSingleton();
    return cal ? cal->GetHoursPassed() : 0.0f;
}

std::vector<std::uint32_t> Nearby(bool sameCell) {
    std::vector<std::uint32_t> out;
    auto* player = Player();
    auto* lists = RE::ProcessLists::GetSingleton();
    if (!player || !lists) return out;
    for (auto& h : lists->highActorHandles) {
        auto ptr = h.get();
        RE::Actor* a = ptr.get();
        if (!a || a->IsDead() || !a->Is3DLoaded()) continue;
        if (sameCell ? a->GetParentCell() != player->GetParentCell() : a->GetPosition().GetDistance(player->GetPosition()) > kNearbyUnits) continue;
        out.push_back(a->GetFormID());
    }
    return out;
}

void Ask(gb::MomentInfo m, const std::function<void(const gb::RepayAction&)>& carryOut) {
    auto& s = S();
    if (!s.sim || !s.worldReady) return;
    if (auto a = s.sim->moment(m)) carryOut(*a);
}

void StartInn(RE::BGSLocation* loc) {
    const float now = GameHours();
    if (auto it = g_inns.find(loc->GetFormID()); it != g_inns.end() && now - it->second < kInnCooldownHours) return;
    gb::MomentInfo m{ gb::Moment::Inn, people::HoldOf(Player()), Nearby(true), 0 };
    Ask(std::move(m), [&](const gb::RepayAction&) { g_inns[loc->GetFormID()] = now; });  // gold and message: the sim already did both
}

struct MenuSink : RE::BSTEventSink<RE::MenuOpenCloseEvent> {
    RE::BSEventNotifyControl ProcessEvent(const RE::MenuOpenCloseEvent* e, RE::BSTEventSource<RE::MenuOpenCloseEvent>*) override {
        if (!e || !e->opening || e->menuName != RE::DialogueMenu::MENU_NAME) return RE::BSEventNotifyControl::kContinue;
        auto* topics = RE::MenuTopicManager::GetSingleton();
        auto speakerRef = topics ? topics->speaker.get() : RE::NiPointer<RE::TESObjectREFR>{};
        auto* guard = speakerRef ? speakerRef->As<RE::Actor>() : nullptr;
        auto* player = Player();
        if (!guard || !player || !guard->IsGuard()) return RE::BSEventNotifyControl::kContinue;
        auto* crime = guard->GetCrimeFaction();
        const int bounty = crime ? static_cast<int>(player->GetCrimeGoldValue(crime)) : 0;
        if (bounty <= 0) return RE::BSEventNotifyControl::kContinue;
        const RE::FormID guardId = guard->GetFormID();
        // Out of the sink: the dialogue menu is still opening.
        if (auto* tasks = SKSE::GetTaskInterface()) {
            tasks->AddTask([guardId, crime, bounty] {
                gb::MomentInfo m{ gb::Moment::Arrest, people::HoldOf(Player()), Nearby(false), bounty };
                Ask(std::move(m), [&](const gb::RepayAction& a) {
                    crime->SetCrimeGold(0);
                    crime->SetCrimeGoldViolent(0);
                    if (auto* lists = RE::ProcessLists::GetSingleton()) lists->StopCombatAndAlarmOnActor(Player(), false);
                    if (auto* q = RE::UIMessageQueue::GetSingleton()) q->AddMessage(RE::DialogueMenu::MENU_NAME, RE::UI_MESSAGE_TYPE::kHide, nullptr);
                    spdlog::info("favours: {} cleared a bounty of {} (guard {:08X})", a.debtorName, bounty, guardId);
                });
            });
        }
        return RE::BSEventNotifyControl::kContinue;
    }
};

}  // namespace

void MakeAlly(RE::Actor* a) {
    auto* player = Player();
    auto* lists = RE::ProcessLists::GetSingleton();
    if (!a || !player || !lists) return;
    a->GetActorRuntimeData().boolBits.set(Flags::kPlayerTeammate);
    a->StopCombat();
    // Turn him on whoever is after the player.
    for (auto& h : lists->highActorHandles) {
        auto ptr = h.get();
        RE::Actor* e = ptr.get();
        if (!e || e->IsDead() || e == a) continue;
        if (e->GetActorRuntimeData().currentCombatTarget.get().get() == player) {
            a->StartCombat(e);
            break;
        }
    }
    g_allies[a->GetFormID()] = a->GetHandle();
    spdlog::info("favours: {:08X} fights at the player's side", a->GetFormID());
}

void OnDeath(RE::Actor* dying, RE::Actor* killer) {
    auto* player = Player();
    if (!dying || !killer || !player || dying == killer || killer->IsSummoned()) return;
    auto savedPtr = dying->GetActorRuntimeData().currentCombatTarget.get();
    RE::Actor* saved = savedPtr.get();
    if (!saved || saved == killer || saved->IsDead() || !Person(saved) || !Person(killer)) return;
    // Followers get their own records later (the followers work): leave their rescues alone for now.
    if ((saved != player && saved->IsPlayerTeammate()) || (killer != player && killer->IsPlayerTeammate())) return;
    if (saved != player && killer != player && saved->GetPosition().GetDistance(player->GetPosition()) > kRescueRangeUnits) return;
    if (killer->IsHostileToActor(saved) || saved->IsHostileToActor(killer)) return;  // two enemies of the one who died
    const std::uint64_t pair = (static_cast<std::uint64_t>(killer->GetFormID()) << 32) | saved->GetFormID();
    const auto now = Clock::now();
    if (auto it = g_pairs.find(pair); it != g_pairs.end() && now - it->second < kPairCooldown) return;
    g_pairs[pair] = now;

    gb::GameEvent ev{ gb::GameEvent::Kind::Rescue, killer == player ? gb::ActorInfo{} : people::Describe(killer) };
    ev.rescuerIsPlayer = killer == player;
    ev.rescuedIsPlayer = saved == player;
    if (saved != player) ev.other = people::Describe(saved);
    ev.third = people::Describe(dying);
    ev.lifeSaved = saved->IsInBleedout() || HealthShare(saved) < 0.25f;
    if (ev.actor.hold.empty()) ev.actor.hold = people::HoldOf(dying);
    spdlog::info("favours: rescue {:08X} saved {:08X} from {:08X}{}", killer->GetFormID(), saved->GetFormID(), dying->GetFormID(),
                 ev.lifeSaved ? " (life)" : "");
    events::Push(std::move(ev));
}

void Tick() {
    auto* player = Player();
    auto& s = S();
    if (!player || !s.sim || !s.worldReady) return;
    const auto now = Clock::now();
    std::erase_if(g_pairs, [&](const auto& kv) { return now - kv.second > kPairCooldown; });

    // Walking into an inn.
    auto* loc = player->GetCurrentLocation();
    const RE::FormID locId = loc ? loc->GetFormID() : 0;
    if (locId != g_lastLoc) {
        g_lastLoc = locId;
        if (loc && loc->HasKeywordString("LocTypeInn")) StartInn(loc);
    }

    // Seen in town by someone who hates you (a coward pays a guard to accuse you).
    if (now - g_townLook > kTownLook && people::InTown(player) && !player->IsInCombat()) {
        g_townLook = now;
        RE::TESFaction* crime = nullptr;
        if (auto* lists = RE::ProcessLists::GetSingleton()) {
            for (auto& h : lists->highActorHandles) {
                auto ptr = h.get();
                RE::Actor* g = ptr.get();
                if (g && !g->IsDead() && g->IsGuard() && (crime = g->GetCrimeFaction()) != nullptr) break;
            }
        }
        if (crime) {  // no guard about, nobody to bribe
            gb::MomentInfo m{ gb::Moment::Town, people::HoldOf(player), Nearby(false), 0 };
            if (auto a = s.sim->townSighting(m)) {
                crime->ModCrimeGold(a->bounty, false);
                spdlog::info("favours: framed for {} gold in {}", a->bounty, m.hold);
            }
        }
    }

    // Losing a fight.
    if (player->IsInCombat() && HealthShare(player) < 0.2f && now - g_nearDeath > kNearDeathCooldown) {
        g_nearDeath = now;
        gb::MomentInfo m{ gb::Moment::NearDeath, people::HoldOf(player), Nearby(false), 0 };
        Ask(std::move(m), [&](const gb::RepayAction& a) {
            auto* av = player->AsActorValueOwner();
            av->RestoreActorValue(RE::ActorValue::kHealth, av->GetPermanentActorValue(RE::ActorValue::kHealth) * 0.5f);
            if (auto* d = RE::TESForm::LookupByID<RE::Actor>(a.debtorRef); d && !d->IsDead()) MakeAlly(d);
        });
    }

    // Allies go their way once the fight is over.
    if (player->IsInCombat()) g_peace = now;
    else if (!g_allies.empty() && now - g_peace > kAllyLinger) {
        for (auto& [id, h] : g_allies) {
            auto ptr = h.get();
            if (RE::Actor* a = ptr.get()) {
                a->GetActorRuntimeData().boolBits.reset(Flags::kPlayerTeammate);
                a->EvaluatePackage(true, false);
            }
        }
        g_allies.clear();
    }
}

void Install() {
    if (auto* ui = RE::UI::GetSingleton()) {
        static MenuSink menus;
        ui->AddEventSink<RE::MenuOpenCloseEvent>(&menus);
    }
    spdlog::info("favours: menu sink installed");
}

}  // namespace grudge::favors
