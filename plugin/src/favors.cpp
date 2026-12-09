// Favours and debts, the game side (the rules are in the core: world_favors.cpp, rules.h).
//
// Debts are repaid in person: every moment carries the people around the player with their distance and whether they
// share his interior cell; the core decides who is close enough (rules::kRepayRange) and asks for the others to be
// brought into the scene (GameApi::spawnNear with ally + existingRef).
//
//   * Rescues: when C dies, the one C was fighting (C's current combat target, B) was saved by C's killer (A), if B is
//     not hostile to A. The player can be A or B. B on his knees or under a quarter health: a life saved. Anyone else
//     around who saw it: word spreads.
//   * Crossing paths: every few seconds out of combat, debtors right there may repay in person (a purse, a tip).
//   * Inn: entering a location with the LocTypeInn keyword; a debtor in the same cell may pay for room and drink.
//   * Arrest: a guard opens dialogue while the player has a bounty with the guard's crime faction; a debtor with standing
//     in the hold may pay it (TESFaction::SetCrimeGold, the engine's own crime gold).
//   * Near death: the player under a fifth of his health in a fight; a debtor right there may pull him out.
//   * Framed: in town, a coward who hates the player may pay a guard to accuse him (TESFaction::ModCrimeGold on a nearby
//     guard's crime faction, non-violent). A bold one is there when the guard comes, clapping beside him.
//   * Standing: an outfit's men don't turn on the player unprovoked (safe haven), its merchants give a discount (a
//     temporary Speech bonus while bartering), and a hold's guards forget minor crimes (the bounty is put back).
//   * Muscle and bring-ins: made a teammate for the fight, released when it's over.
//
// Main thread only: the ticker is an SKSE task, the sinks are called by the game on its main thread.
#include "state.h"

#include <unordered_map>

namespace grudge::favors {
namespace {

using Clock = std::chrono::steady_clock;
using Bits = RE::Actor::BOOL_BITS;

constexpr float kUnitsPerMetre = 70.0f;
constexpr float kRescueRangeUnits = 6000.0f;  // NPC-to-NPC rescues only near the player
constexpr float kWitnessUnits = 2000.0f;
constexpr float kNearbyUnits = 4000.0f;       // who goes in a moment's list (the core applies its own range)
constexpr auto kPairCooldown = 120s;
constexpr auto kNearDeathCooldown = 600s;
constexpr auto kAllyLinger = 20s;             // out of combat this long: the ally goes his way
constexpr auto kLook = 15s;                   // crossing paths and town sightings
constexpr auto kStandingLook = 3s;            // safe haven and guards looking away
constexpr auto kProvoked = 60s;               // hit by the player this recently: no safe haven
constexpr auto kGloatWindow = 600s;           // a framer still waiting for the guard to come
constexpr float kInnCooldownHours = 24.0f;
constexpr float kSpeechPerDiscount = 250.0f;  // vanilla barter: ~0.4% of the price per Speech point
constexpr float kSpeechBonusMax = 60.0f;

RE::PlayerCharacter* Player() { return RE::PlayerCharacter::GetSingleton(); }

std::unordered_map<std::uint64_t, Clock::time_point> g_pairs;
std::unordered_map<RE::FormID, float> g_inns;  // location -> game hour last paid at
std::unordered_map<RE::FormID, RE::ActorHandle> g_allies;
std::unordered_map<RE::FormID, Clock::time_point> g_playerHits;
std::unordered_map<RE::FormID, std::pair<Clock::time_point, bool>> g_haven;  // actor -> when checked, safe haven?
std::unordered_map<const RE::TESFaction*, std::int32_t> g_crimeSeen;         // non-violent bounty last seen, by crime faction
Clock::time_point g_nearDeath{}, g_peace{}, g_look{}, g_standingLook{};
RE::FormID g_lastLoc = 0;
float g_speechBonus = 0;
struct Framer {
    RE::FormID ref = 0;
    Clock::time_point at{};
    bool gloats = false;
} g_framer;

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

// The people around the player: distance in metres, and whether they share his interior cell.
std::vector<gb::Seen> Nearby() {
    std::vector<gb::Seen> out;
    auto* player = Player();
    auto* lists = RE::ProcessLists::GetSingleton();
    if (!player || !lists) return out;
    auto* cell = player->GetParentCell();
    const bool interior = cell && cell->IsInteriorCell();
    for (auto& h : lists->highActorHandles) {
        auto ptr = h.get();
        RE::Actor* a = ptr.get();
        if (!a || a->IsDead() || !a->Is3DLoaded()) continue;
        const float d = a->GetPosition().GetDistance(player->GetPosition());
        if (d > kNearbyUnits) continue;
        out.emplace_back(a->GetFormID(), d / kUnitsPerMetre, interior && a->GetParentCell() == cell);
    }
    return out;
}

RE::TESFaction* NearbyCrimeFaction() {
    auto* lists = RE::ProcessLists::GetSingleton();
    if (!lists) return nullptr;
    for (auto& h : lists->highActorHandles) {
        auto ptr = h.get();
        RE::Actor* g = ptr.get();
        if (g && !g->IsDead() && g->IsGuard())
            if (auto* f = g->GetCrimeFaction()) return f;
    }
    return nullptr;
}

std::optional<gb::RepayAction> Ask(const gb::MomentInfo& m) {
    auto& s = S();
    if (!s.sim || !s.worldReady) return std::nullopt;
    return s.sim->moment(m);  // gold and the message: the sim already did both
}

RE::TESIdleForm* IdleNamed(std::string_view name) {
    auto* data = RE::TESDataHandler::GetSingleton();
    if (!data) return nullptr;
    for (auto* idle : data->GetFormArray<RE::TESIdleForm>())
        if (idle && name == idle->GetFormEditorID()) return idle;
    return nullptr;
}

// The framer, bold enough to watch: beside the guard, clapping or cheering.
void Gloat(RE::Actor* guard) {
    if (!g_framer.ref || !g_framer.gloats || Clock::now() - g_framer.at > kGloatWindow) return;
    auto* framer = RE::TESForm::LookupByID<RE::Actor>(g_framer.ref);
    g_framer = {};
    if (!framer || framer->IsDead() || !framer->Is3DLoaded()) return;
    if (framer->GetPosition().GetDistance(Player()->GetPosition()) > kNearbyUnits) return;
    framer->MoveTo(guard);
    auto pos = guard->GetPosition();
    const float side = guard->GetAngleZ() + RE::NI_PI / 2;
    pos.x += std::sin(side) * 90.0f;
    pos.y += std::cos(side) * 90.0f;
    framer->SetPosition(pos, true);
    static constexpr std::array<std::string_view, 6> kCelebrate{ "IdleApplaud2", "IdleApplaud3", "IdleApplaud4", "IdleApplaudSarcastic", "IdleCivilWarCheer",
                                                                 "IdleLaugh" };
    auto* idle = IdleNamed(kCelebrate[static_cast<std::size_t>(std::rand()) % kCelebrate.size()]);
    auto* process = framer->GetActorRuntimeData().currentProcess;
    if (idle && process) process->PlayIdle(framer, idle, Player());
    spdlog::info("favours: {:08X} gloats beside the guard", framer->GetFormID());
}

void StartInn(RE::BGSLocation* loc) {
    const float now = GameHours();
    if (auto it = g_inns.find(loc->GetFormID()); it != g_inns.end() && now - it->second < kInnCooldownHours) return;
    if (Ask(gb::MomentInfo{ gb::Moment::Inn, people::HoldOf(Player()), Nearby(), 0 })) g_inns[loc->GetFormID()] = now;
}

void SetDiscount(float speech) {
    auto* av = Player()->AsActorValueOwner();
    if (g_speechBonus != 0) av->ModActorValue(RE::ACTOR_VALUE_MODIFIERS::kTemporary, RE::ActorValue::kSpeech, -g_speechBonus);
    g_speechBonus = speech;
    if (g_speechBonus != 0) av->ModActorValue(RE::ACTOR_VALUE_MODIFIERS::kTemporary, RE::ActorValue::kSpeech, g_speechBonus);
}

struct MenuSink : RE::BSTEventSink<RE::MenuOpenCloseEvent> {
    RE::BSEventNotifyControl ProcessEvent(const RE::MenuOpenCloseEvent* e, RE::BSTEventSource<RE::MenuOpenCloseEvent>*) override {
        if (!e) return RE::BSEventNotifyControl::kContinue;
        auto& s = S();
        // A merchant of an outfit that thinks well of the player: a discount while bartering.
        if (e->menuName == RE::BarterMenu::MENU_NAME) {
            if (!e->opening) {
                SetDiscount(0);
            } else if (s.sim && s.worldReady) {
                auto target = RE::TESObjectREFR::LookupByHandle(RE::BarterMenu::GetTargetRefHandle());
                auto* merchant = target ? target->As<RE::Actor>() : nullptr;
                const float off = merchant ? s.sim->perksFor(people::Describe(merchant)).discount : 0.0f;
                if (off > 0) {
                    SetDiscount(std::min(kSpeechBonusMax, off * kSpeechPerDiscount));
                    spdlog::info("favours: {:.0f}% off at {:08X}", off * 100, merchant->GetFormID());
                }
            }
            return RE::BSEventNotifyControl::kContinue;
        }
        if (!e->opening || e->menuName != RE::DialogueMenu::MENU_NAME) return RE::BSEventNotifyControl::kContinue;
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
                auto* g = RE::TESForm::LookupByID<RE::Actor>(guardId);
                if (g) Gloat(g);
                if (auto a = Ask(gb::MomentInfo{ gb::Moment::Arrest, people::HoldOf(Player()), Nearby(), bounty })) {
                    crime->SetCrimeGold(0);
                    crime->SetCrimeGoldViolent(0);
                    g_crimeSeen[crime] = 0;
                    if (auto* lists = RE::ProcessLists::GetSingleton()) lists->StopCombatAndAlarmOnActor(Player(), false);
                    if (auto* q = RE::UIMessageQueue::GetSingleton()) q->AddMessage(RE::DialogueMenu::MENU_NAME, RE::UI_MESSAGE_TYPE::kHide, nullptr);
                    spdlog::info("favours: {} cleared a bounty of {} (guard {:08X})", a->debtorName, bounty, guardId);
                }
            });
        }
        return RE::BSEventNotifyControl::kContinue;
    }
};

// Standing: men of an outfit that owes the player a great deal don't fight him unprovoked; a hold's guards forget minor
// crimes when he stands well there.
void StandingTick(Clock::time_point now) {
    auto& s = S();
    auto* player = Player();
    auto* lists = RE::ProcessLists::GetSingleton();
    if (!lists) return;
    for (auto& h : lists->highActorHandles) {
        auto ptr = h.get();
        RE::Actor* a = ptr.get();
        if (!a || a->IsDead() || a->GetActorRuntimeData().currentCombatTarget.get().get() != player) continue;
        if (auto hit = g_playerHits.find(a->GetFormID()); hit != g_playerHits.end() && now - hit->second < kProvoked) continue;
        auto& [checked, haven] = g_haven[a->GetFormID()];
        if (now - checked > 10s) {
            checked = now;
            haven = s.sim->perksFor(people::Describe(a)).safeHaven;
        }
        if (haven) {
            a->StopCombat();
            spdlog::info("favours: {:08X} stands down (safe haven)", a->GetFormID());
        }
    }
    if (auto* crime = NearbyCrimeFaction()) {
        const std::int32_t gold = crime->GetCrimeGoldNonViolent();
        auto [it, fresh] = g_crimeSeen.try_emplace(crime, gold);
        if (!fresh && gold > it->second) {
            const auto perks = s.sim->holdPerks(people::HoldOf(player));
            if (perks.guardsLookAway && gold - it->second <= perks.minorCrimeGold) {
                crime->SetCrimeGold(it->second);
                RE::SendHUDMessage::ShowHUDMessage("The guards look the other way.");
                spdlog::info("favours: guards forgot {} gold of minor crime", gold - it->second);
                return;
            }
        }
        it->second = gold;
    }
}

}  // namespace

void NoteHit(RE::Actor* target) {
    if (target) g_playerHits[target->GetFormID()] = Clock::now();
}

void MakeAlly(RE::Actor* a) {
    auto* player = Player();
    auto* lists = RE::ProcessLists::GetSingleton();
    if (!a || !player || !lists) return;
    a->GetActorRuntimeData().boolBits.set(Bits::kPlayerTeammate);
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
    spdlog::info("favours: {:08X} at the player's side", a->GetFormID());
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
    // Someone else saw it: word spreads.
    if (auto* lists = RE::ProcessLists::GetSingleton()) {
        for (auto& h : lists->highActorHandles) {
            auto ptr = h.get();
            RE::Actor* w = ptr.get();
            if (!w || w == killer || w == saved || w == dying || w->IsDead() || !w->HasKeywordString("ActorTypeNPC") || w->IsPlayerTeammate()) continue;
            if (w->GetPosition().GetDistance(saved->GetPosition()) <= kWitnessUnits) {
                ev.witnessed = true;
                break;
            }
        }
    }
    spdlog::info("favours: rescue {:08X} saved {:08X} from {:08X}{}{}", killer->GetFormID(), saved->GetFormID(), dying->GetFormID(), ev.lifeSaved ? " (life)" : "",
                 ev.witnessed ? ", witnessed" : "");
    events::Push(std::move(ev));
}

void Tick() {
    auto* player = Player();
    auto& s = S();
    if (!player || !s.sim || !s.worldReady) return;
    const auto now = Clock::now();
    std::erase_if(g_pairs, [&](const auto& kv) { return now - kv.second > kPairCooldown; });
    std::erase_if(g_playerHits, [&](const auto& kv) { return now - kv.second > kProvoked; });
    std::erase_if(g_haven, [&](const auto& kv) { return now - kv.second.first > 60s; });

    // Walking into an inn.
    auto* loc = player->GetCurrentLocation();
    const RE::FormID locId = loc ? loc->GetFormID() : 0;
    if (locId != g_lastLoc) {
        g_lastLoc = locId;
        if (loc && loc->HasKeywordString("LocTypeInn")) StartInn(loc);
    }

    if (now - g_standingLook > kStandingLook) {
        g_standingLook = now;
        StandingTick(now);
    }

    // Crossing paths with debtors, and being seen in town by someone who hates you.
    if (now - g_look > kLook && !player->IsInCombat()) {
        g_look = now;
        const std::string hold = people::HoldOf(player);
        auto nearby = Nearby();
        Ask(gb::MomentInfo{ gb::Moment::Crossing, hold, nearby, 0 });
        if (people::InTown(player)) {
            if (auto* crime = NearbyCrimeFaction()) {  // no guard about, nobody to bribe
                if (auto a = s.sim->townSighting(gb::MomentInfo{ gb::Moment::Town, hold, nearby, 0 })) {
                    crime->ModCrimeGold(a->bounty, false);
                    g_crimeSeen[crime] = crime->GetCrimeGoldNonViolent();  // the guards don't look away from this one
                    g_framer = { a->byRef, now, a->gloats };  // a bold one waits for the guard to come
                    spdlog::info("favours: framed for {} gold in {}{}", a->bounty, hold, a->gloats ? " (he'll gloat)" : "");
                }
            }
        }
    }

    // Losing a fight.
    if (player->IsInCombat() && HealthShare(player) < 0.2f && now - g_nearDeath > kNearDeathCooldown) {
        g_nearDeath = now;
        if (auto a = Ask(gb::MomentInfo{ gb::Moment::NearDeath, people::HoldOf(player), Nearby(), 0 })) {
            auto* av = player->AsActorValueOwner();
            av->RestoreActorValue(RE::ActorValue::kHealth, av->GetPermanentActorValue(RE::ActorValue::kHealth) * 0.5f);
            if (auto* d = RE::TESForm::LookupByID<RE::Actor>(a->debtorRef); d && !d->IsDead()) MakeAlly(d);
        }
    }

    // Allies go their way once the fight is over.
    if (player->IsInCombat()) g_peace = now;
    else if (!g_allies.empty() && now - g_peace > kAllyLinger) {
        for (auto& [id, h] : g_allies) {
            auto ptr = h.get();
            if (RE::Actor* a = ptr.get()) {
                a->GetActorRuntimeData().boolBits.reset(Bits::kPlayerTeammate);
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
