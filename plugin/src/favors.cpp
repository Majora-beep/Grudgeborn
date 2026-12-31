// Favours and debts, the game side (the rules are in the core: world_favors.cpp, rules.h).
//
// Debts are repaid in person: every moment carries the people around the player with their distance and whether they
// share his interior cell; the core decides who is close enough (rules::kRepayRange) and asks for the others to be
// brought into the scene (GameApi::spawnNear with ally + existingRef).
//
//   * Rescues: when C dies, the one C was fighting (C's current combat target, B) was saved by C's killer (A), if B is
//     not hostile to A. The player can be A or B. B on his knees or under a quarter health: a life saved. Anyone else
//     around who saw it: word spreads. Summons and the raised dead are no one's rescuers and owe nothing.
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
//   * Patrol aid: armed men of an outfit that likes the player, near his fight and not busy with their own, join it
//     against his attacker (StartCombat; never teammates). World::aid decides: friendly = only against their enemies,
//     outlaws (lawful) and creatures; allied = anyone who attacks him; sworn = from farther, an officer calls the rest.
//     Never against their own or allies, nor the law when he's wanted; lawful men never when he struck first. Fighting
//     on a road, the sim may send a patrol (SpawnRequest::aid). When the fight is over they stop, the sim's unnamed men
//     are removed once out of sight, and the outfit hears how it went (patrolHelped: bond, or reckless losses).
//   * Turncoats: a known patrolman who hates the player may attack him while his comrades help (World::turnChance, asked
//     once per fight). His comrades either turn on him or look away (World::turncoat); if he lives, he may become a
//     nemesis (turncoatSurvived). Killing him costs the outfit's heat only a tenth (world.cpp recordDeath).
//
// Main thread only: the ticker is an SKSE task, the sinks are called by the game on its main thread.
#include "state.h"

#include <unordered_map>
#include <unordered_set>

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
// Called up or raised from the dead, by anyone: a summoned Dremora has the people keyword too, but he owes no one his life.
bool Conjured(RE::Actor* a) { return a && a != Player() && (a->IsSummoned() || a->IsCommandedActor()); }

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
        if (!a || a->IsDead() || !a->Is3DLoaded() || people::Mannequin(a)) continue;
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
                ui::Notice("favor", "The guards look the other way.");
                spdlog::info("favours: guards forgot {} gold of minor crime", gold - it->second);
                return;
            }
        }
        it->second = gold;
    }
}

// ---- patrol aid ----

constexpr auto kAidLook = 2s;
constexpr auto kAidRecheck = 6s;              // a patrolman who declined isn't asked again this soon
constexpr auto kPatrolLook = 20s;             // the sim's patrols: how often to ask, fighting on a road
constexpr auto kAidOver = 10s;                // out of combat this long: the patrol's fight is over
constexpr float kAidSearchMetres = 200.0f;    // no level reaches farther (rules.h: kAidRange, kAidCallRange)
constexpr float kSentAwayMetres = 80.0f;      // the sim's unnamed patrolmen vanish this far from the player

struct Aider {
    RE::ActorHandle actor, target;
    std::string outfitKey;
    bool sent = false;   // placed by the sim
    bool named = false;  // a person the world knows
};
std::unordered_map<RE::FormID, Aider> g_aid;
std::unordered_map<RE::FormID, bool> g_struck;                 // attacker -> did the player strike first?
std::unordered_map<RE::FormID, Clock::time_point> g_declined;  // patrolman -> when he last declined
std::unordered_set<std::string> g_announced;
std::vector<RE::ActorHandle> g_sentAway;
struct Turncoat {
    RE::ActorHandle actor;
    std::string outfitKey;
    bool subdued = false;  // his comrades turned on him
};
std::unordered_map<RE::FormID, Turncoat> g_turncoats;
std::unordered_set<RE::FormID> g_turnChecked;  // asked once per fight
Clock::time_point g_aidLook{}, g_patrolLook{}, g_aidPeace{};

bool Creature(RE::Actor* a) { return people::Mannequin(a) || !a->HasKeywordString("ActorTypeNPC") || a->HasKeywordString("ActorTypeUndead"); }

std::vector<RE::Actor*> Attackers() {
    std::vector<RE::Actor*> out;
    auto* player = Player();
    auto* lists = RE::ProcessLists::GetSingleton();
    if (!lists) return out;
    for (auto& h : lists->highActorHandles) {
        auto ptr = h.get();
        RE::Actor* a = ptr.get();
        if (a && !a->IsDead() && a->GetActorRuntimeData().currentCombatTarget.get().get() == player) {
            out.push_back(a);
            g_struck.try_emplace(a->GetFormID(), false);  // he came at the player
        }
    }
    return out;
}

RE::Actor* Nearest(RE::Actor* from, const std::vector<RE::Actor*>& list) {
    RE::Actor* best = nullptr;
    float bestD = 0;
    for (auto* a : list) {
        const float d = a->GetPosition().GetDistance(from->GetPosition());
        if (!best || d < bestD) best = a, bestD = d;
    }
    return best;
}

gb::AidFacts FactsAgainst(RE::Actor* attacker, const std::string& hold) {
    gb::AidFacts f;
    f.hold = hold;
    f.attackerCreature = Creature(attacker);
    f.attackerIsLaw = attacker->IsGuard();
    if (auto* crime = attacker->GetCrimeFaction()) f.playerWanted = Player()->GetCrimeGoldValue(crime) > 0;
    auto it = g_struck.find(attacker->GetFormID());
    f.playerStarted = it != g_struck.end() && it->second;
    return f;
}

// Outdoors in the wild: no town, no dungeon, no house. (Skyrim has no road flag; this is the nearest the game knows.)
bool OnRoad() {
    auto* player = Player();
    auto* cell = player->GetParentCell();
    if (!cell || !cell->IsExteriorCell() || people::InTown(player)) return false;
    for (auto* loc = player->GetCurrentLocation(); loc; loc = loc->parentLoc) {
        if (loc->HasKeywordString("LocTypeHold")) break;
        if (loc->HasKeywordString("LocTypeDungeon") || loc->HasKeywordString("LocTypeClearable") || loc->HasKeywordString("LocTypeDwelling") ||
            loc->HasKeywordString("LocTypeHabitation"))
            return false;
    }
    return true;
}

void Fight(RE::Actor* a, RE::Actor* target, const gb::AidVerdict& v, bool sent) {
    if (target) a->StartCombat(target);
    auto& rec = g_aid[a->GetFormID()];
    rec.actor = a->GetHandle();
    if (target) rec.target = target->GetHandle();
    if (!v.outfitKey.empty()) rec.outfitKey = v.outfitKey;
    rec.sent |= sent;
    rec.named = S().sim->nameFor(a->GetFormID()).has_value();
    if (!v.outfitName.empty() && g_announced.insert(v.outfitKey).second) {
        std::string who = v.outfitName;
        who[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(who[0])));
        ui::Notice("favor", std::format("{} join the fight on your side.", who));
    }
    spdlog::info("favours: {:08X} ({}) joins the fight against {:08X}", a->GetFormID(), v.outfitKey, target ? target->GetFormID() : 0);
}

void AidTick(Clock::time_point now) {
    auto& s = S();
    auto* player = Player();
    auto* lists = RE::ProcessLists::GetSingleton();
    const auto attackers = Attackers();
    if (!lists || attackers.empty()) return;
    const std::string hold = people::HoldOf(player);
    std::erase_if(g_declined, [&](const auto& kv) { return now - kv.second > kAidRecheck; });

    // His man is down: on to the next one (not a comrade who turned, unless they've turned on him).
    std::vector<RE::Actor*> targets;
    for (auto* t : attackers)
        if (auto tc = g_turncoats.find(t->GetFormID()); tc == g_turncoats.end() || tc->second.subdued) targets.push_back(t);
    for (auto& [id, rec] : g_aid) {
        auto ap = rec.actor.get();
        auto tp = rec.target.get();
        RE::Actor* a = ap.get();
        RE::Actor* t = tp.get();
        if (!a || a->IsDead() || (t && !t->IsDead())) continue;
        if (auto* next = Nearest(a, targets)) {
            if (s.sim->aidFor(people::Describe(a), people::Describe(next), FactsAgainst(next, hold)).join || rec.sent) {
                a->StartCombat(next);
                rec.target = next->GetHandle();
            }
        }
    }

    // Patrolmen nearby who'd join; a sworn officer among them calls the rest of his outfit from farther away.
    std::unordered_set<std::string> called;
    for (int pass = 0; pass < 2; ++pass) {
        for (auto& h : lists->highActorHandles) {
            auto ptr = h.get();
            RE::Actor* a = ptr.get();
            if (!a || a->IsDead() || a == player || a->IsPlayerTeammate() || a->IsCommandedActor() || g_aid.contains(a->GetFormID())) continue;
            if (Creature(a) || a->IsChild() || a->IsInCombat() || a->IsHostileToActor(player) || std::ranges::find(attackers, a) != attackers.end()) continue;
            const float dist = a->GetPosition().GetDistance(player->GetPosition()) / kUnitsPerMetre;
            if (dist > kAidSearchMetres || (pass == 0 && g_declined.contains(a->GetFormID()))) continue;
            RE::Actor* target = Nearest(a, attackers);
            const auto v = s.sim->aidFor(people::Describe(a), people::Describe(target), FactsAgainst(target, hold));
            const float range = called.contains(v.outfitKey) ? v.callRangeMetres : v.rangeMetres;
            if (!v.join || dist > range) {
                if (pass == 0) g_declined[a->GetFormID()] = now;
                continue;
            }
            Fight(a, target, v, false);
            if (v.callsOthers && s.sim->isOfficer(a->GetFormID()) && called.insert(v.outfitKey).second)
                spdlog::info("favours: officer {:08X} calls the rest of {}", a->GetFormID(), v.outfitKey);
        }
        if (called.empty()) break;
    }

    // A known man among them who hates the player may turn on him.
    bool alone = true;
    for (auto& h : lists->highActorHandles) {
        auto ptr = h.get();
        if (RE::Actor* f = ptr.get(); f && !f->IsDead() && f->IsPlayerTeammate()) alone = false;
    }
    std::vector<RE::FormID> turned;
    for (auto& [id, rec] : g_aid) {
        if (!rec.named || !g_turnChecked.insert(id).second) continue;
        auto ap = rec.actor.get();
        RE::Actor* a = ap.get();
        if (!a || a->IsDead()) continue;
        gb::TurnFacts tf;
        for (const auto& [oid, other] : g_aid) {
            if (oid == id || other.outfitKey != rec.outfitKey) continue;
            auto op = other.actor.get();
            if (RE::Actor* o = op.get(); o && !o->IsDead()) {
                ++tf.comrades;
                if (o->IsInCombat()) ++tf.comradesBusy;
            }
        }
        tf.playerAlone = alone;
        tf.playerHealth = HealthShare(player);
        if (s.sim->turnsOnPlayer(id, tf)) turned.push_back(id);
    }
    for (RE::FormID id : turned) {
        auto rec = g_aid[id];
        g_aid.erase(id);
        auto ap = rec.actor.get();
        RE::Actor* a = ap.get();
        if (!a) continue;
        a->StopCombat();
        a->StartCombat(player);
        const bool subdued = s.sim->turncoat(id, hold);
        g_turncoats[id] = { rec.actor, rec.outfitKey, subdued };
        const auto name = s.sim->nameFor(id).value_or("One of them");
        ui::Notice("betrayal", std::format("{} turns on you!", name));
        if (subdued) {
            for (auto& [oid, other] : g_aid) {
                auto op = other.actor.get();
                if (RE::Actor* o = op.get(); o && !o->IsDead() && other.outfitKey == rec.outfitKey) {
                    o->StartCombat(a);
                    other.target = a->GetHandle();
                }
            }
            ui::Notice("betrayal", "His comrades turn on him.");
        }
        spdlog::info("favours: {:08X} ({}) turns on the player; comrades {}", id, rec.outfitKey, subdued ? "subdue him" : "look away");
    }

    // Fighting on a road: the sim may send a patrol.
    if (now - g_patrolLook > kPatrolLook) {
        g_patrolLook = now;
        if (OnRoad()) {
            RE::Actor* t = Nearest(player, attackers);
            if (s.sim->patrolCall(people::Describe(t), FactsAgainst(t, hold), true)) spdlog::info("favours: the sim sends a patrol up the road in {}", hold);
        }
    }
}

// The fight is over: they stop, the sim hears how it went, the sim's unnamed men go once out of sight.
void AidEnd() {
    auto& s = S();
    bool started = false;
    for (const auto& [id, first] : g_struck) started |= first;
    std::unordered_map<std::string, gb::PatrolReport> reports;
    const std::string hold = people::HoldOf(Player());
    for (auto& [id, rec] : g_aid) {
        auto ptr = rec.actor.get();
        RE::Actor* a = ptr.get();
        auto& r = reports[rec.outfitKey];
        r.outfitKey = rec.outfitKey;
        r.hold = hold;
        r.playerStarted = started;
        ++r.helpers;
        r.helperRefs.push_back(id);
        if (!a || a->IsDead()) {
            ++r.deaths;
            if (!rec.named) ++r.unnamedDeaths;
            continue;
        }
        if (a->IsInCombat()) a->StopCombat();
        a->EvaluatePackage(true, false);
        if (rec.sent && !rec.named) g_sentAway.push_back(rec.actor);
    }
    for (auto& [id, tc] : g_turncoats) {
        auto ptr = tc.actor.get();
        if (RE::Actor* a = ptr.get(); a && !a->IsDead() && s.sim->turncoatSurvived(id))
            spdlog::info("favours: turncoat {:08X} lived and is a nemesis now", id);
    }
    g_turncoats.clear();
    g_turnChecked.clear();
    for (const auto& [key, r] : reports) {
        if (key.empty()) continue;
        s.sim->patrolHelped(r);
        spdlog::info("favours: {} helped ({} men, {} lost{})", key, r.helpers, r.deaths, r.playerStarted ? ", the player started it" : "");
    }
    g_aid.clear();
    g_struck.clear();
    g_announced.clear();
}

void SendAway() {
    auto* player = Player();
    std::erase_if(g_sentAway, [&](RE::ActorHandle& h) {
        auto ptr = h.get();
        RE::Actor* a = ptr.get();
        if (!a) return true;
        if (a->GetPosition().GetDistance(player->GetPosition()) / kUnitsPerMetre < kSentAwayMetres) return false;
        bodies::Dismiss(a);  // a named man's body is kept, only hidden
        return true;
    });
}

}  // namespace

void NoteHit(RE::Actor* target) {
    if (!target) return;
    g_playerHits[target->GetFormID()] = Clock::now();
    g_struck.try_emplace(target->GetFormID(), !target->IsInCombat());  // he wasn't fighting anyone: the player started it
}

void JoinAid(RE::Actor* a, bool sentBySim) {
    auto& s = S();
    if (!a || !s.sim || !s.settings.aidEnabled) return;
    const auto attackers = Attackers();
    RE::Actor* t = attackers.empty() ? nullptr : Nearest(a, attackers);
    gb::AidVerdict v = t ? s.sim->aidFor(people::Describe(a), people::Describe(t), FactsAgainst(t, people::HoldOf(Player()))) : gb::AidVerdict{};
    Fight(a, t, v, sentBySim);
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
    if (!dying || !killer || !player || dying == killer || Conjured(killer)) return;
    auto savedPtr = dying->GetActorRuntimeData().currentCombatTarget.get();
    RE::Actor* saved = savedPtr.get();
    if (!saved || saved == killer || saved->IsDead() || !Person(saved) || !Person(killer) || Conjured(saved)) return;
    // Followers get their own records later (the followers work): leave their rescues alone for now.
    // Not only teammates: a mod's companion the game doesn't mark as one came to owe the player his life in every fight,
    // and to hold the next stray blow against him.
    if ((saved != player && people::OnPlayerSide(saved)) || (killer != player && people::OnPlayerSide(killer))) return;
    if (saved != player && killer != player && saved->GetPosition().GetDistance(player->GetPosition()) > kRescueRangeUnits) return;
    if (killer->IsHostileToActor(saved) || saved->IsHostileToActor(killer)) return;  // two enemies of the one who died
    if ((killer == player && people::Foe(saved)) || (saved == player && people::Foe(killer))) return;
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
            if (!w || w == killer || w == saved || w == dying || w->IsDead() || !w->HasKeywordString("ActorTypeNPC") || people::Mannequin(w) || w->IsPlayerTeammate()) continue;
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

    // Patrols that like the player join his fights.
    SendAway();
    if (player->IsInCombat()) {
        g_aidPeace = now;
        if (s.settings.aidEnabled && now - g_aidLook > kAidLook) {
            g_aidLook = now;
            AidTick(now);
        }
    } else if (now - g_aidPeace > kAidOver && (!g_aid.empty() || !g_struck.empty() || !g_turncoats.empty())) {
        AidEnd();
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
