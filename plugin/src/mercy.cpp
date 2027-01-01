// A beaten man drops to his knees instead of dying, and the player decides what happens to him
// (the rules are in the core: world_mercy.cpp, rules.h).
//
//   * Who goes down is rare, so ordinary combat stays ordinary (Simulation::goesDown, rules.h, INI [Downed]): nemeses;
//     men whose grudge was already strong when the fight began (snapshot at the first blow); men mending or
//     honour-bound; and, in DownedMode 3, a few men the player met before (never a first meeting). Never creatures,
//     undead, uniques, essentials, protected actors, followers; never in a fight with more than MaxHostiles enemies
//     (a nemesis excepted); one downed man at a time, and a cooldown between downings, nemeses included.
//     Those who qualify get the
//     engine's per-actor essential flag, so at zero health they fall into bleedout instead of dying. Unique NPCs and the
//     game's own essentials are never touched.
//   * Health is pinned at 1: a blow that takes him to 1 or below sets his health to exactly 1 and puts him in bleedout
//     (Actor::SetLifeState, the engine's own call), and while he lies there he is held at 1 every tick, so neither a
//     burning or poison tick nor a follower's blow can kill him, and he can't regenerate. The essential flag stays on as
//     the backstop for a blow that lands before our hit sink runs.
//   * Once he is down (and the player put him there): kNoBleedoutRecovery keeps him down while the player chooses.
//       - strike him, with anything: he dies, the same as "Finish it" (until 2026-12-28 a kick or punch only humiliated him)
//       - walk away, leave the place, or wait: he is spared
//       - heal him: any spell that heals others cast at him, or a potion given from the choice box
//       - rob him: anything taken from his inventory (pickpocket, or "Search him" in the choice box)
//     The choice box opens by itself a moment after he goes down (kKneel); left unanswered, Activate by him opens it again.
//   * Spared, he stays on the ground until the player has left the place (LeftBehind); healed, he is up at once and runs. He used
//     to get up at once, and with his friends still fighting he was back in it within seconds (user, 2026-12-28). Others'
//     blows do him nothing; the player's kill him, as they do one who still waits for the verdict. Then he makes his escape: up, running from
//     the player, and gone once out of sight (TickEscaping), not standing there when the player comes back.
//   * "Yield!" (INI DemandSurrender): Activate by a badly hurt enemy who is fighting the player. He may give up (by temper:
//     World::demandYield) and goes down as above, whoever hurt him and whatever knocked him over. If he won't, he says so and fights on.
//     One who has dropped to his knees by himself (Watch) always gives up, and a prompt says he is there.
//   * A limb the blow took (severed.cpp) marks him for life if he is spared; without a head he is dead at once.
//   * The verdict goes to the simulation as GameEvent::MercyResolved; it remembers.
//
// Everything here runs on the main thread: the ticker is an SKSE task, and the event sinks, input sink and message box
// callback are all called by the game on its main thread.
#include "state.h"

#include "plugin_forms.h"

#include <unordered_set>

namespace grudge::mercy {
namespace {

using Clock = std::chrono::steady_clock;
using Flags = RE::Actor::BOOL_FLAGS;

constexpr float kWalkAwayUnits = 1800.0f;  // ~25 m: the player has walked away
constexpr float kFarUnits = 5000.0f;       // outdoors (~70 m): far enough for the spared to try their luck, if nobody fights the player
constexpr float kLeftUnits = 8192.0f;      // ...and two cells (~115 m): the player has left the place, fight or not
constexpr auto kWindow = 120s;             // left lying this long, he is spared
constexpr auto kCooldown = 180s;           // after the verdict, the next fight with him is to the death
constexpr auto kFightGap = 30s;            // blows further apart than this start a new fight
constexpr auto kDownedByPlayer = 10s;      // the player must have hit him this recently for it to be his defeat
constexpr float kWitnessUnits = 3000.0f;   // his own people within this range saw it
constexpr float kChooseUnits = 300.0f;     // Activate picks the nearest downed man this close if the crosshair misses

struct Fight {
    Clock::time_point start{}, last{};
    gb::BeatenBy lastBlow = gb::BeatenBy::Blade;
    bool playerHit = false;
    bool metBefore = false;    // snapshot at the first blow: did the world know him?
    bool nemesisAtStart = false;  // a nemesis then already
    float grudgeAtStart = -1;  // ...and how much did he hate the player then?
};

struct Down {
    RE::ActorHandle actor;
    gb::ActorInfo info;
    gb::MercyReport report;
    Clock::time_point since;
    bool told = false;  // the world has heard of it (Tell)
};

constexpr auto kLives = 250ms;             // still alive this long after going down: now it counts as a defeat
constexpr float kDemandUnits = 250.0f;     // ~3.5 m: near enough to demand it when nothing is under the crosshair
constexpr auto kDemandGap = 3s;            // between two demands of one man
constexpr auto kKneel = 1200ms;            // he gets to his knees before the choice box pauses the game

constexpr auto kKnelt = 20s;               // on his knees this lately: up for a blow and down again still counts
std::unordered_map<RE::FormID, Clock::time_point> g_knelt;           // seen on his knees, badly hurt: when last
// Dropped to his knees by himself, and it was the player's doing: he stays there until the player has decided, killed him or
// gone. The game's own bleedout is over in seconds, and he was back in the fight with the prompt still up (user, 2026-12-30).
// Not beaten yet (g_down): a blow kills him as it would have, and it is no verdict.
struct Held { RE::ActorHandle actor; Clock::time_point since; bool marked = false, visited = false; };  // marked: got up, and put down again our way; visited: the player has been by him
std::unordered_map<RE::FormID, Held> g_held;
std::unordered_set<RE::FormID> g_own;                                // knelt by himself: his health is never taken down to 1
struct Steady { RE::ActorHandle actor; Clock::time_point since; int lost = 0; };
std::unordered_map<RE::FormID, Steady> g_steady;                     // just put down: watched every frame (TickSteady)
RE::FormID g_prompted = 0;                                           // the prompt on the screen is about him
std::unordered_map<RE::FormID, Clock::time_point> g_asked;           // "Yield!": when last
std::optional<std::pair<RE::FormID, int>> g_search;                  // his things are to be shown, once the box is gone (frames left to wait)
std::optional<std::pair<RE::FormID, Clock::time_point>> g_boxAt;     // he is beaten: his choice box opens by itself then
std::unordered_map<RE::FormID, Fight> g_fights;
std::unordered_map<RE::FormID, Down> g_down;
std::unordered_map<RE::FormID, Down> g_spared;                       // let live, and still on the ground
struct Escape { RE::ActorHandle actor; RE::FormID to = 0; Clock::time_point since = Clock::now(); bool struck = false; };
std::unordered_map<RE::FormID, Escape> g_escaping;                   // up again, and on their way out (to: the map marker they run for)
std::unordered_set<RE::FormID> g_flagged;  // essential flag set by us
struct Nerve { float confidence = 0, aggression = 0; };
std::unordered_map<RE::FormID, Nerve> g_nerve;                       // what Calm took from him
std::unordered_map<RE::FormID, Clock::time_point> g_cooldown;
// Killed at the player's feet: until his body lies there. The kill itself waits until the game runs again: chosen in a menu, it
// came while the game still stood still, and the dead woman knelt on for seconds (user, 2026-12-28).
struct Falling { RE::ActorHandle actor; Clock::time_point since; bool killed = false; int step = 0; };
std::unordered_map<RE::FormID, Falling> g_falling;
struct Rising { RE::ActorHandle actor; Clock::time_point since; };
std::unordered_map<RE::FormID, Rising> g_rising;                     // healed: up as soon as no menu holds the game
gb::DownGate g_gate;  // one at a time, and a cooldown between downings
const Clock::time_point g_epoch = Clock::now();
double Seconds(Clock::time_point t) { return std::chrono::duration<double>(t - g_epoch).count(); }

RE::PlayerCharacter* Player() { return RE::PlayerCharacter::GetSingleton(); }

bool Humanoid(RE::Actor* a) {
    return a && !a->HasKeywordString("ActorTypeAnimal") && !a->HasKeywordString("ActorTypeCreature") && !a->HasKeywordString("ActorTypeDragon");
}

// Never: creatures, undead, the game's uniques, essentials and protected (quest) actors.
bool MayGoDown(RE::Actor* a) {
    if (!Humanoid(a) || !a->HasKeywordString("ActorTypeNPC") || a->HasKeywordString("ActorTypeUndead") || a->IsProtected() || defeat::OtherHas(a)) return false;
    auto* base = a->GetActorBase();
    return base && !people::IsNamed(a) && !base->IsEssential() && !base->IsProtected();
}

bool PlayerSide(RE::Actor* a) { return people::OnPlayerSide(a); }

void SetFlag(RE::Actor* a, Flags f, bool on) {
    auto& flags = a->GetActorRuntimeData().boolFlags;
    if (on) flags.set(f);
    else flags.reset(f);
}

bool IsDown(RE::Actor* a) {
    const auto state = a->AsActorState()->GetLifeState();
    return state == RE::ACTOR_LIFE_STATE::kEssentialDown || state == RE::ACTOR_LIFE_STATE::kBleedout;
}

// Dead or dying, essential or not (IsDead alone holds back for an essential one).
bool Gone(RE::Actor* a) {
    const auto state = a->AsActorState()->GetLifeState();
    return a->IsDead() || state == RE::ACTOR_LIFE_STATE::kDead || state == RE::ACTOR_LIFE_STATE::kDying;
}

float HealthShare(RE::Actor* a) {
    auto* av = a->AsActorValueOwner();
    const float max = av->GetPermanentActorValue(RE::ActorValue::kHealth);
    return max > 0 ? std::clamp(av->GetActorValue(RE::ActorValue::kHealth) / max, 0.0f, 1.0f) : 1.0f;
}

float Health(RE::Actor* a) { return a->AsActorValueOwner()->GetActorValue(RE::ActorValue::kHealth); }

// Exactly 1 health: never 0 (dead), never regenerating his way back up. One who dropped to his knees by himself (the game's
// own bleedout, not the essential kind) only ever gains: losing health in that state looks to be what kills him, mark or no
// mark (2026-12-27: dead a frame after he was pinned from 6% to 1, and his body thrown).
void PinHealth(RE::Actor* a) {
    auto* av = a->AsActorValueOwner();
    const float cur = av->GetActorValue(RE::ActorValue::kHealth);
    if (cur < 1.0f) av->RestoreActorValue(RE::ActorValue::kHealth, 1.0f - cur);
    else if (cur > 1.5f && a->AsActorState()->GetLifeState() != RE::ACTOR_LIFE_STATE::kBleedout && !g_own.contains(a->GetFormID())) av->DamageActorValue(RE::ActorValue::kHealth, cur - 1.0f);
}

// To his knees at 1 health, whatever the blow was. One who is there by himself stays as he is; when his own bleedout runs
// out, Tick puts him down again our way.
void KnockDown(RE::Actor* a) {
    PinHealth(a);
    if (!IsDown(a)) a->SetLifeState(RE::ACTOR_LIFE_STATE::kEssentialDown);
}

std::string NameOf(RE::Actor* a) {
    const char* n = people::Shown(a);
    return n && *n ? n : "him";
}

gb::BeatenBy ElementOf(const RE::MagicItem* item) {
    const auto* e = item ? item->GetCostliestEffectItem() : nullptr;
    const auto* mgef = e ? e->baseEffect : nullptr;
    if (!mgef) return gb::BeatenBy::Blade;
    switch (mgef->data.resistVariable) {
    case RE::ActorValue::kResistFire: return gb::BeatenBy::Fire;
    case RE::ActorValue::kResistFrost: return gb::BeatenBy::Frost;
    case RE::ActorValue::kResistShock: return gb::BeatenBy::Shock;
    default: return gb::BeatenBy::Blade;
    }
}

// What a blow was dealt with (TESHitEvent::source: a weapon, a spell, a staff...).
gb::BeatenBy BlowOf(RE::FormID source, bool projectile) {
    auto* form = source ? RE::TESForm::LookupByID(source) : nullptr;
    if (!form) return gb::BeatenBy::Unarmed;
    if (auto* w = form->As<RE::TESObjectWEAP>()) {
        switch (w->GetWeaponType()) {
        case RE::WEAPON_TYPE::kHandToHandMelee: return gb::BeatenBy::Unarmed;
        case RE::WEAPON_TYPE::kOneHandMace: return gb::BeatenBy::Blunt;
        case RE::WEAPON_TYPE::kTwoHandAxe: return w->HasKeywordString("WeapTypeWarhammer") ? gb::BeatenBy::Blunt : gb::BeatenBy::Blade;
        case RE::WEAPON_TYPE::kBow:
        case RE::WEAPON_TYPE::kCrossbow: return gb::BeatenBy::Arrow;
        case RE::WEAPON_TYPE::kStaff: return ElementOf(w->formEnchanting);
        default: return projectile ? gb::BeatenBy::Arrow : gb::BeatenBy::Blade;
        }
    }
    if (auto* m = form->As<RE::MagicItem>()) return ElementOf(m);
    return gb::BeatenBy::Blade;
}

void Touch(Fight& f, Clock::time_point now, RE::FormID id) {
    if (now - f.last > kFightGap) {
        f.start = now;
        f.playerHit = false;
        // What the world thought of him before this fight: blows from now on don't count toward going down.
        auto& s = S();
        f.metBefore = s.sim && s.sim->nameFor(id).has_value();
        f.nemesisAtStart = s.sim && s.sim->isNemesis(id);
        f.grudgeAtStart = s.sim ? s.sim->grudgeOf(id).value_or(-1.0f) : -1.0f;
    }
    f.last = now;
}

// Did his own people see it? Anyone alive and standing nearby who shares one of his outfit factions.
bool Witnessed(RE::Actor* victim, const gb::ActorInfo& info) {
    auto* lists = RE::ProcessLists::GetSingleton();
    if (!lists || info.factions.empty()) return false;
    for (auto& h : lists->highActorHandles) {
        auto ptr = h.get();
        RE::Actor* a = ptr.get();
        if (!a || a == victim || a->IsDead() || PlayerSide(a) || IsDown(a)) continue;
        if (a->GetPosition().GetDistance(victim->GetPosition()) > kWitnessUnits) continue;
        for (const auto& key : factions::KeysOf(a))
            if (std::ranges::find(info.factions, key) != info.factions.end()) return true;
    }
    return false;
}

// The world hears that he was beaten: once he has lived through going down, or with the verdict. One who dies of it is just
// dead, and no nemesis comes of it.
void Tell(Down& d) {
    if (d.told) return;
    d.told = true;
    events::Push(gb::GameEvent{ gb::GameEvent::Kind::Defeated, d.info });
}

void Send(Down& d) {
    Tell(d);
    gb::GameEvent ev{ gb::GameEvent::Kind::MercyResolved, d.info };
    ev.mercy = d.report;
    ev.ctx.hold = d.info.hold;
    events::Push(std::move(ev));
}

void Release(RE::Actor* a) {
    const auto id = a->GetFormID();
    SetFlag(a, Flags::kNoBleedoutRecovery, false);
    SetFlag(a, Flags::kEssential, false);
    g_flagged.erase(id);
    g_own.erase(id);
    g_steady.erase(id);
    g_cooldown[id] = Clock::now() + std::chrono::seconds(static_cast<long long>(g_gate.rules().againSeconds));
}

// Out of the fight, and in no mood for another. (A per-actor change; spawned encounter actors are temporary anyway.)
void Calm(RE::Actor* a) {
    a->StopCombat();
    auto* av = a->AsActorValueOwner();
    const Nerve had{ av->GetBaseActorValue(RE::ActorValue::kConfidence), av->GetBaseActorValue(RE::ActorValue::kAggression) };
    if (had.aggression > 0) g_nerve.insert_or_assign(a->GetFormID(), had);
    av->SetActorValue(RE::ActorValue::kConfidence, 0);
    av->SetActorValue(RE::ActorValue::kAggression, 0);
}

// As ready to fight as he was: a quest waits for his death, and one who never fights again can't be found.
void Embolden(RE::Actor* a) {
    const auto it = g_nerve.find(a->GetFormID());
    const Nerve had = it != g_nerve.end() ? it->second : Nerve{ 3, 1 };  // calmed before the save was made: brave, aggressive
    if (it != g_nerve.end()) g_nerve.erase(it);
    auto* av = a->AsActorValueOwner();
    av->SetActorValue(RE::ActorValue::kConfidence, had.confidence);
    av->SetActorValue(RE::ActorValue::kAggression, had.aggression);
    a->EvaluatePackage(true, false);
}

// Back on his feet with some health, and he runs (calm), or fights on.
void LetUp(RE::Actor* a, bool healed, bool calm = true) {
    auto* av = a->AsActorValueOwner();
    const float max = av->GetPermanentActorValue(RE::ActorValue::kHealth);
    av->RestoreActorValue(RE::ActorValue::kHealth, max * (healed ? 1.0f : 0.3f));  // health first, then the essential flag goes
    Release(a);
    if (IsDown(a)) {  // on his feet now, not when his own bleedout has run its course
        a->SetLifeState(RE::ACTOR_LIFE_STATE::kAlive);
        a->NotifyAnimationGraph("BleedoutStop");
    }
    if (calm) Calm(a);
    a->EvaluatePackage(true, false);
}

// The verdict is in and he lives: he stays where he lies (TickSpared).
void LieStill(const Down& d, RE::Actor* a) {
    const auto id = a->GetFormID();
    g_flagged.erase(id);  // his mark is g_spared's now: nobody else's turn takes it off him
    SetFlag(a, Flags::kEssential, true);
    SetFlag(a, Flags::kNoBleedoutRecovery, true);
    Calm(a);
    g_spared[id] = d;
}

// Lying, not kneeling: the ragdoll has him, or his head is down by the ground.
bool Fallen(RE::Actor* a) {
    if (!a->Is3DLoaded() || a->IsInRagdollState()) return true;
    auto* root = a->Get3D(false);
    auto* head = root ? root->GetObjectByName("NPC Head [Head]") : nullptr;
    return !head || head->world.translate.z - a->GetPositionZ() < 35.0f * root->world.scale;
}

// Every frame while someone is to fall: the kill as soon as no menu holds the game, then a look whether he fell. One who
// kneels on, dead, is helped along, the gentlest way first. The log says what it took.
void TickFalling() {
    static constexpr std::chrono::milliseconds kHelp[]{ 150ms, 450ms, 800ms };
    auto* ui = RE::UI::GetSingleton();
    const auto now = Clock::now();
    const bool still = !ui || ui->GameIsPaused() || ui::Asking();
    for (auto it = g_falling.begin(); it != g_falling.end();) {
        auto& f = it->second;
        auto ptr = f.actor.get();
        RE::Actor* a = ptr.get();
        if (!a) {
            it = g_falling.erase(it);
            continue;
        }
        if (still) {  // his time counts from when the game goes on
            f.since = now;
            ++it;
            continue;
        }
        if (!f.killed) {
            spdlog::info("mercy: {} is finished now (life state {})", NameOf(a), static_cast<int>(a->AsActorState()->GetLifeState()));
            Release(a);
            const Doing doing("the killing blow (the game's own kill)");
            if (!Gone(a)) a->KillImmediate();
            f.killed = true;
            f.since = now;
            ++it;
            continue;
        }
        const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(now - f.since);
        const bool fell = ms > 100ms && Fallen(a);
        if (fell || ms > 1500ms) {
            if (f.step || !fell)
                spdlog::info("mercy: {} {} {} ms after the kill (life state {}, helped {} time(s))", NameOf(a), fell ? "fell" : "still kneels", ms.count(),
                             static_cast<int>(a->AsActorState()->GetLifeState()), f.step);
            it = g_falling.erase(it);
            continue;
        }
        if (f.step < static_cast<int>(std::size(kHelp)) && ms >= kHelp[f.step]) {
            const Doing doing("helping the dead one fall");
            switch (f.step++) {
            case 0: a->NotifyAnimationGraph("RagdollInstant"); break;
            case 1: a->PotentiallyFixRagdollState(); break;
            default:
                if (auto* process = a->GetActorRuntimeData().currentProcess) {  // a nudge, not a throw
                    auto from = a->GetPosition();
                    from.z -= 20.0f;
                    process->KnockExplosion(a, from, 0.1f);
                }
            }
        }
        ++it;
    }
}

void Kill(Down& d, RE::Actor* a) {
    d.report.killed = true;
    Send(d);
    g_steady.erase(a->GetFormID());
    g_flagged.erase(a->GetFormID());
    g_falling[a->GetFormID()] = { a->GetHandle(), Clock::now() };
}

void Spare(Down& d, RE::Actor* a) {
    Send(d);
    events::FightOver(a->GetFormID());  // what a follower does to him from here on is not the player's wrong
    LieStill(d, a);
}

// The first moments on the ground, every frame: his mark stays on and his health above nothing. One who had given up was dead
// 42 ms later, the mark gone and 20 health with it (user's log, 2026-12-30); Tick looks too seldom for that.
void TickSteady() {
    const auto now = Clock::now();
    for (auto it = g_steady.begin(); it != g_steady.end();) {
        auto ptr = it->second.actor.get();
        RE::Actor* a = ptr.get();
        if (!a || Gone(a) || now - it->second.since > 3s) {
            it = g_steady.erase(it);
            continue;
        }
        const float hp = Health(a);
        if (!a->IsEssential() || hp < 1.0f) {
            if (!it->second.lost++)
                spdlog::info("mercy: {} kept alive {} ms after going down (essential {}, health {:.1f}, life state {})", NameOf(a),
                             std::chrono::duration_cast<std::chrono::milliseconds>(now - it->second.since).count(), a->IsEssential(), hp, static_cast<int>(a->AsActorState()->GetLifeState()));
            SetFlag(a, Flags::kEssential, true);
            PinHealth(a);
        }
        ++it;
    }
}
void Steadily(RE::Actor* a) { g_steady[a->GetFormID()] = { a->GetHandle(), Clock::now() }; }

bool Female(RE::Actor* a);

void Heal(Down& d, RE::Actor* a, gb::HealKind how) {
    d.report.heal = how;
    if (!g_spared.contains(a->GetFormID())) Send(d);  // let live already: the world has the verdict, and hears of the healing as of any other
    events::FightOver(a->GetFormID());
    g_flagged.erase(a->GetFormID());
    g_rising[a->GetFormID()] = { a->GetHandle(), Clock::now() };  // up and away at once, fight or not (user, 2026-12-28)
    ui::Notice("mercy", std::format("You healed {}. {} gets up and runs.", NameOf(a), Female(a) ? "She" : "He"));
}

// What he says on his knees (by temper and hate: the sim picks it): in his own voice when it's recorded for his voice
// type (voice.cpp), as a line on the HUD otherwise.
void Say(RE::Actor* a, int kick) {
    auto& s = S();
    if (!s.sim) return;
    if (auto line = s.sim->downedLine(a->GetFormID(), kick))
        if (voice::ShowText(voice::Say(a, *line))) ui::Notice("mercy", std::format("{}: \"{}\"", NameOf(a), *line));
}

// gaveUp: he yielded because the player demanded it, so it is the player's to judge whoever hurt him last.
void Begin(RE::Actor* a, Clock::time_point now, bool gaveUp = false) {
    const auto id = a->GetFormID();
    auto f = g_fights.find(id);
    if (!gaveUp && (f == g_fights.end() || !f->second.playerHit || now - f->second.last > kDownedByPlayer)) {
        // Someone else put him down: not the player's to judge. Let him get up by himself.
        Release(a);
        return;
    }
    Down d{ a->GetHandle(), people::Describe(a), {}, now };
    if (f != g_fights.end()) d.report.beatenBy = f->second.lastBlow;
    d.report.playerHealth = HealthShare(Player());
    if (f != g_fights.end()) d.report.fightSeconds = std::chrono::duration<float>(now - f->second.start).count();
    d.report.witnessed = Witnessed(a, d.info);
    d.report.yielded = gaveUp;
    SetFlag(a, Flags::kNoBleedoutRecovery, true);
    if (!gaveUp) g_gate.downed(Seconds(now));  // asked for, he doesn't use up the next one's chance
    // One at a time: nobody else is spared death while he lies there.
    for (auto it = g_flagged.begin(); it != g_flagged.end();) {
        auto* other = *it != id ? RE::TESForm::LookupByID<RE::Actor>(*it) : nullptr;
        if (other && !IsDown(other)) {
            SetFlag(other, Flags::kEssential, false);
            it = g_flagged.erase(it);
        } else {
            ++it;
        }
    }
    Say(a, 0);
    ui::Notice("mercy", std::format("{} is beaten. Strike to finish, heal to send {} off, Activate to choose, or walk away.", NameOf(a), Female(a) ? "her" : "him"));
    spdlog::info("mercy: {} down (by {}, player at {:.0f}%, {:.0f}s fight{}; life state {}, health {:.1f})", NameOf(a), static_cast<int>(d.report.beatenBy),
                 d.report.playerHealth * 100, d.report.fightSeconds, d.report.witnessed ? ", witnessed" : "",
                 static_cast<int>(a->AsActorState()->GetLifeState()), Health(a));
    g_down[id] = std::move(d);
    g_held.erase(id);
    Steadily(a);
    g_boxAt = { id, now + kKneel };  // the choice comes to the player (2026-12-26: few knew to press Activate)
}

// A healing potion in the player's pack, cheapest first.
RE::AlchemyItem* HealingPotion() {
    RE::AlchemyItem* best = nullptr;
    for (auto& [obj, entry] : Player()->GetInventory()) {
        auto* potion = obj ? obj->As<RE::AlchemyItem>() : nullptr;
        if (!potion || entry.first <= 0 || potion->IsPoison() || potion->IsFood()) continue;
        const auto* e = potion->GetCostliestEffectItem();
        if (!e || !e->baseEffect || e->baseEffect->IsDetrimental() || e->baseEffect->data.primaryAV != RE::ActorValue::kHealth) continue;
        if (!best || potion->GetGoldValue() < best->GetGoldValue()) best = potion;
    }
    return best;
}

void ShowChoices(RE::FormID id);
void ShowTalk(RE::FormID id);

// ---- making him talk (the rules: world_intel.cpp) ------------------------------------------------------------------

constexpr float kFollowerUnits = 2000.0f;  // the player's followers standing this close are there to see it

int FollowersNear(RE::Actor* a) {
    int n = 0;
    if (auto* lists = RE::ProcessLists::GetSingleton())
        for (auto& handle : lists->highActorHandles) {
            auto f = handle.get();
            if (f && !f->IsDead() && people::IsFollower(f.get()) && f->GetPosition().GetDistance(a->GetPosition()) < kFollowerUnits) ++n;
        }
    return n;
}

bool Female(RE::Actor* a) {
    auto* base = a ? a->GetActorBase() : nullptr;
    return base && base->GetSex() == RE::SEX::kFemale;
}

bool CanTalk(RE::Actor* a) {
    auto& s = S();
    return a && s.sim && s.settings.intel.enabled && s.sim->interrogable(a->GetFormID());
}

// What he said, in a box of its own (it went by as small text at the edge of the screen until 2026-12-28), then back to the choices.
void ShowAnswer(RE::FormID id, const gb::InterrogationResult& r) {
    auto it = g_down.find(id);
    if (it == g_down.end()) return;
    auto ptr = it->second.actor.get();
    RE::Actor* a = ptr.get();
    if (!a) return;
    const bool f = Female(a), told = r.lead != 0;
    ui::Prompt q;
    q.title = NameOf(a);
    q.sub = told ? (f ? "What she told you" : "What he told you") : r.outcome == gb::TalkOutcome::Nothing ? (f ? "She knows nothing" : "He knows nothing") : (f ? "She won't talk" : "He won't talk");
    if (!r.line.empty()) q.text = std::format("\"{}\"", r.line);
    if (!r.text.empty()) q.text += (q.text.empty() ? "" : "\n\n") + r.text;
    q.person = ui::PersonOf(a);
    q.name = NameOf(a);
    const bool again = r.again && CanTalk(a);
    if (again) q.buttons.emplace_back(f ? "Press her again" : "Press him again");
    q.buttons.emplace_back(again ? "Leave it" : "Continue");
    q.cancel = static_cast<int>(q.buttons.size()) - 1;
    q.then = [id, again](int button) {
        if (again && button == 0) ShowTalk(id);
        else ShowChoices(id);
    };
    ui::Ask(std::move(q));
}

// He is pressed one way, and a box says what came of it. He stays down: the player still decides what happens to him (the
// choice box comes back).
void Press(RE::FormID id, gb::Pressure how) {
    auto it = g_down.find(id);
    auto& s = S();
    if (it == g_down.end() || !s.sim) return;
    auto ptr = it->second.actor.get();
    RE::Actor* a = ptr.get();
    if (!a) return;
    gb::InterrogationContext ctx;
    ctx.how = how;
    ctx.followers = FollowersNear(a);
    ctx.strikes = it->second.report.strikes;
    ctx.witnessed = it->second.report.witnessed;
    ctx.hold = people::HoldOf(Player());
    ctx.place = people::PlaceOf(Player());
    const auto r = s.sim->interrogate(a->GetFormID(), ctx);
    if (!r) return;
    it->second.since = Clock::now();  // he does not crawl off while he is being questioned
    spdlog::info("mercy: {} pressed ({}): {}{}", NameOf(a), gb::toString(how), gb::toString(r->outcome), r->lead ? std::format(", lead {}", r->lead) : std::string{});
    if (auto* tasks = SKSE::GetTaskInterface()) tasks->AddTask([id, r = *r] { ShowAnswer(id, r); });
}

void ShowTalk(RE::FormID id) {
    auto it = g_down.find(id);
    if (it == g_down.end()) return;
    auto ptr = it->second.actor.get();
    RE::Actor* a = ptr.get();
    if (!a || !CanTalk(a)) return;
    const bool f = Female(a);
    ui::Prompt q;
    q.title = NameOf(a);
    q.sub = "At your mercy";
    q.text = std::format("What does {} know? Plans, hideouts, where the coin is kept: make {} tell you.", NameOf(a), f ? "her" : "him");
    q.person = ui::PersonOf(a);
    q.name = NameOf(a);
    std::vector<int> actions;
    auto add = [&](int action, const char* text) {
        actions.push_back(action);
        q.buttons.emplace_back(text);
    };
    add(static_cast<int>(gb::Pressure::Spare), f ? "Promise her her life" : "Promise him his life");
    add(static_cast<int>(gb::Pressure::Threaten), f ? "Threaten her" : "Threaten him");
    add(static_cast<int>(gb::Pressure::Hurt), f ? "Hurt her" : "Hurt him");
    add(static_cast<int>(gb::Pressure::Kin), f ? "Threaten her family" : "Threaten his family");
    add(-1, "Back");
    q.cancel = static_cast<int>(actions.size()) - 1;
    q.then = [id, actions](int button) {
        if (button < 0 || static_cast<std::size_t>(button) >= actions.size()) return;
        const int act = actions[static_cast<std::size_t>(button)];
        if (act < 0) ShowChoices(id);
        else Press(id, static_cast<gb::Pressure>(act));
    };
    ui::Ask(std::move(q));
}

// "Search": his inventory opens only once the choice box is fully gone. Opened from inside the box's callback, the
// container menu came up while the box was still closing, and drew nothing (2026-12-20: the menu took input and played
// its sounds, but nothing showed). Looked at every frame until the box has closed (at most ~2 s).
void TickSearch() {
    if (!g_search || (ui::Asking() && --g_search->second > 0)) return;
    const auto it = g_down.find(g_search->first);
    g_search.reset();
    if (it == g_down.end()) return;
    auto ptr = it->second.actor.get();
    if (RE::Actor* a = ptr.get(); a && !a->IsDead()) RE::ContainerMenu::OpenMenu(a, RE::ContainerMenu::ContainerMode::kLoot);
}

void Choose(RE::FormID id, int action) {
    const Doing doing("the choice");
    auto it = g_down.find(id);
    if (it == g_down.end()) return;
    auto ptr = it->second.actor.get();
    RE::Actor* a = ptr.get();
    if (!a) return;
    switch (action) {
    case 0: Kill(it->second, a); g_down.erase(it); break;
    case 1: g_search = { id, 120 }; break;  // what's taken counts (ContainerSink)
    case 2:
        if (auto* potion = HealingPotion()) {
            Player()->RemoveItem(potion, 1, RE::ITEM_REMOVE_REASON::kRemove, nullptr, nullptr);
            Heal(it->second, a, gb::HealKind::Potion);
            g_down.erase(it);
        }
        break;
    case 3: Spare(it->second, a); g_down.erase(it); break;
    case 4: ShowTalk(id); break;
    default: break;
    }
}

void ShowChoices(RE::FormID id) {
    if (g_boxAt && g_boxAt->first == id) g_boxAt.reset();  // Activate was quicker: not a second time by itself
    auto it = g_down.find(id);
    if (it == g_down.end()) return;
    auto ptr = it->second.actor.get();
    RE::Actor* a = ptr.get();
    if (!a || Gone(a)) return;
    Tell(it->second);
    const std::string name = NameOf(a);
    ui::Prompt q;
    q.title = name;
    q.sub = "At your mercy";
    q.text = a->GetPosition().GetDistance(Player()->GetPosition()) <= kChooseUnits ? std::format("{} lies at your feet.", name)
                                                                                 : std::format("{} is on the ground, beaten.", name);
    q.person = ui::PersonOf(a);
    q.name = name;
    std::vector<int> actions;
    auto add = [&](int action, const std::string& text) {
        actions.push_back(action);
        q.buttons.push_back(text);
    };
    add(0, "Finish it");
    add(1, "Search");
    if (CanTalk(a)) add(4, Female(a) ? "Make her talk" : "Make him talk");
    if (auto* potion = HealingPotion()) add(2, std::format("Give a potion ({})", potion->GetName()));
    add(3, "Let live");
    q.cancel = ui::kLeave;
    q.then = [id, actions](int button) {
        if (button >= 0 && static_cast<std::size_t>(button) < actions.size()) Choose(id, actions[static_cast<std::size_t>(button)]);
    };
    ui::Ask(std::move(q));
}

// ---- "Yield!" ----------------------------------------------------------------------------------------------------

bool FightsPlayer(RE::Actor* a) { return a->IsInCombat() && a->GetActorRuntimeData().currentCombatTarget.get().get() == Player(); }

int Hostiles() {
    int n = 0;
    if (auto* lists = RE::ProcessLists::GetSingleton())
        for (auto& h : lists->highActorHandles) {
            auto ptr = h.get();
            if (ptr && !ptr->IsDead() && !g_spared.contains(ptr->GetFormID()) && FightsPlayer(ptr.get())) ++n;
        }
    return n;
}

// The player has left the place where he is: through a door, or `beyond` that far outdoors.
bool LeftBehind(RE::Actor* a, float beyond) {
    auto* here = Player()->GetParentCell();
    auto* there = a->GetParentCell();
    if (!here) return false;  // between two places
    if (!there || !a->Is3DLoaded()) return true;
    if (here->IsInteriorCell() || there->IsInteriorCell()) return here != there;
    return a->GetWorldspace() != Player()->GetWorldspace() || a->GetPosition().GetDistance(Player()->GetPosition()) > beyond;
}

// Someone the place needs: the law and the townsfolk, a quest's man, a camp's leader (it counts as cleared by his death).
// He gets up like the others, but stays about.
bool Needed(RE::Actor* a) {
    if (a->IsGuard() || a->GetCrimeFaction() || a->extraList.HasType(RE::ExtraDataType::kLocationRefType)) return true;
    return people::QuestMan(a);
}

// Where he runs: the nearest place on the map that takes him away from the player.
RE::TESObjectREFR* WayOut(RE::Actor* a) {
    auto* cell = a->GetParentCell();
    auto* ws = cell && !cell->IsInteriorCell() ? a->GetWorldspace() : nullptr;
    if (!ws) return nullptr;
    const auto at = a->GetPosition();
    auto from = at - Player()->GetPosition();
    from.z = 0;
    const float fl = std::max(1.0f, from.Length());
    RE::TESObjectREFR* best = nullptr;
    float least = 1e9f;
    for (const auto& h : travel::MapMarkers(ws)) {
        auto m = h.get();
        if (!m) continue;
        auto way = m->GetPosition() - at;
        way.z = 0;
        const float d = way.Length();
        if (d < kFarUnits || d >= least || (way.x * from.x + way.y * from.y) / (d * fl) < 0.3f) continue;
        least = d;
        best = m.get();
    }
    return best;
}

// Under a roof, or inside a town's walls: the nearest door out of here, one past the player only for want of another.
RE::TESObjectREFR* DoorOut(RE::Actor* a) {
    auto* tes = RE::TES::GetSingleton();
    if (!tes) return nullptr;
    const auto at = a->GetPosition(), him = Player()->GetPosition();
    RE::TESObjectREFR* best = nullptr;
    float least = 1e9f;
    tes->ForEachReferenceInRange(a, 10000.0f, [&](RE::TESObjectREFR* r) {
        if (!r || r->IsDisabled() || !r->GetBaseObject() || r->GetBaseObject()->GetFormType() != RE::FormType::Door || !r->extraList.HasType(RE::ExtraDataType::kTeleport))
            return RE::BSContainer::ForEachResult::kContinue;
        const float d = at.GetDistance(r->GetPosition()) * (him.GetDistance(r->GetPosition()) < at.GetDistance(r->GetPosition()) ? 3.0f : 1.0f);
        if (d < least) least = d, best = r;
        return RE::BSContainer::ForEachResult::kContinue;
    });
    return best;
}

// Up, and away from here.
void Flee(RE::Actor* a, bool healed) {
    LetUp(a, healed);
    Escape e{ a->GetHandle() };
    if (a->Is3DLoaded() && !people::QuestMan(a))  // a quest's man stays where the quest looks for him
        if (auto* to = WayOut(a); (to || (to = DoorOut(a))) && actions::Send(a, to, true)) e.to = to->GetFormID();
    g_escaping[a->GetFormID()] = e;
}

void TickRising() {
    auto* ui = RE::UI::GetSingleton();
    const bool still = !ui || ui->GameIsPaused() || ui::Asking();
    for (auto it = g_rising.begin(); it != g_rising.end() && !still;) {
        auto ptr = it->second.actor.get();
        RE::Actor* a = ptr.get();
        if (a && !Gone(a)) {
            Flee(a, true);
            const auto to = g_escaping[a->GetFormID()].to;
            spdlog::info("mercy: {}, healed, gets up and runs (life state {}, to {:08X})", NameOf(a), static_cast<int>(a->AsActorState()->GetLifeState()), to);
        }
        it = g_rising.erase(it);
    }
}

// The ones getting away: gone as soon as the player can't see them go.
void TickEscaping() {
    for (auto it = g_escaping.begin(); it != g_escaping.end();) {
        auto ptr = it->second.actor.get();
        RE::Actor* a = ptr.get();
        if (!a || Gone(a) || a->IsDisabled() || PlayerSide(a)) {
            it = g_escaping.erase(it);
            continue;
        }
        const auto* way = it->second.to ? RE::TESForm::LookupByID<RE::TESObjectREFR>(it->second.to) : nullptr;
        const bool out = way && Clock::now() - it->second.since > 4s && way->extraList.HasType(RE::ExtraDataType::kTeleport) && a->GetPosition().GetDistance(way->GetPosition()) < 160.0f;  // through the door
        if (!out && !LeftBehind(a, kLeftUnits)) {
            if (IsDown(a)) LetUp(a, false);  // still on his knees
            else if (a->IsInCombat()) {      // his friends fight on: he has had enough of it
                Calm(a);
                a->EvaluatePackage(true, false);
            }
            ++it;
            continue;
        }
        if (it->second.to) actions::Done(a, it->second.to);
        const bool stays = Needed(a);
        spdlog::info("mercy: {} {}", NameOf(a), stays ? "is back on his feet, and stays about (the law's, a quest's or a camp's own)" : "got away");
        if (people::QuestMan(a)) Embolden(a);  // let live or healed: he fights again when the player comes back
        if (!stays && !bodies::Release(a)) a->Disable();  // never deleted: if the sim sends him again, he comes as himself
        it = g_escaping.erase(it);
    }
}

// The spared: held where they lie, whatever their friends do, until the player has left. One he heals gets up at once (Heal).
void TickSpared() {
    if (g_spared.empty()) return;
    const bool fighting = Hostiles() > 0;
    for (auto it = g_spared.begin(); it != g_spared.end();) {
        auto ptr = it->second.actor.get();
        RE::Actor* a = ptr.get();
        if (!a || Gone(a)) {
            it = g_spared.erase(it);
            continue;
        }
        const bool left = LeftBehind(a, fighting ? kLeftUnits : kFarUnits);
        if (left) {
            spdlog::info("mercy: {} gets up and makes off (the player has left)", NameOf(a));
            Flee(a, false);
            it = g_spared.erase(it);
            continue;
        }
        if (a->IsInCombat()) Calm(a);  // his friends pull him back in
        PinHealth(a);
        if (!IsDown(a)) {
            spdlog::info("mercy: {}, spared, got up by himself (life state {}); down again", NameOf(a), static_cast<int>(a->AsActorState()->GetLifeState()));
            KnockDown(a);
        }
        ++it;
    }
}

// How he is on the ground, "" when he isn't: by the game's own word. (A low head counted too until 2026-12-30: one crouching
// for cover was announced as on her knees and fought on.)
const char* OnHisKnees(RE::Actor* a) {
    if (IsDown(a)) return "bleedout";
    if (a->GetActorRuntimeData().boolFlags.any(Flags::kInBleedoutAnimation)) return "bleedout animation";
    if (bool on = false; a->GetGraphVariableBool("IsBleedingOut", on) && on) return "bleeding out";
    return "";
}

bool Knelt(RE::FormID id) {
    const auto it = g_knelt.find(id);
    return it != g_knelt.end() && Clock::now() - it->second < kKnelt;
}

// Someone the player could demand it of: an enemy fighting him, badly hurt, one of the kind who may go down at all, and
// not essential (the game's own; one of ours is fine).
bool MayDemand(RE::Actor* a) {
    const auto& st = S().settings;
    if (!st.demandSurrender || !a || a->IsDead() || PlayerSide(a) || a->IsInKillMove() || !MayGoDown(a)) return false;
    const auto id = a->GetFormID();
    if (g_down.contains(id) || g_spared.contains(id) || g_falling.contains(id) || g_rising.contains(id) || g_cooldown.contains(id) || (a->IsEssential() && !g_flagged.contains(id))) return false;
    const bool down = IsDown(a);
    return (down || HealthShare(a) <= st.surrenderHealth) && (FightsPlayer(a) || ((down || Knelt(id)) && a->IsHostileToActor(Player())));
}

// Twice a second: the badly hurt who drop to their knees by themselves, and a word to the player that this one is his.
void Watch(RE::ProcessLists* lists, Clock::time_point now) {
    std::erase_if(g_knelt, [&](const auto& kv) { return now - kv.second > kKnelt; });
    if (!S().settings.demandSurrender) return;
    for (auto& h : lists->highActorHandles) {
        auto ptr = h.get();
        RE::Actor* a = ptr.get();
        if (!a || !MayDemand(a)) continue;
        const auto id = a->GetFormID();
        const std::string_view how = OnHisKnees(a);
        if (how.empty()) continue;
        if (!g_knelt.contains(id)) spdlog::info("mercy: {} is on his knees by himself at {:.0f}% health ({})", NameOf(a), HealthShare(a) * 100, how);
        g_knelt[id] = now;
        const auto f = g_fights.find(id);
        // (Held when the game was saved: the mark is still on him, and he must not be left lying for good.)
        const bool his = (f != g_fights.end() && f->second.playerHit) || a->GetActorRuntimeData().boolFlags.all(Flags::kNoBleedoutRecovery);
        if (his && !g_held.contains(id)) {
            g_held[id] = { a->GetHandle(), now };
            SetFlag(a, Flags::kNoBleedoutRecovery, true);
        }
        if (g_down.empty() && !g_prompted && his && a->GetPosition().GetDistance(Player()->GetPosition()) < kWalkAwayUnits) {
            g_prompted = id;
            ui::Notice("mercy", std::format("{} is on {} knees. Activate to decide what becomes of {}.", NameOf(a), Female(a) ? "her" : "his", Female(a) ? "her" : "him"));
        }
    }
    if (g_prompted && !g_down.empty()) g_prompted = 0;  // the beaten man's own prompt took its place
    if (g_prompted) {
        auto* a = RE::TESForm::LookupByID<RE::Actor>(g_prompted);
        if (!a || !Knelt(g_prompted) || !MayDemand(a)) {
            g_prompted = 0;
            grudge::ui::NoticeDone("mercy");
        }
    }
}

// Those who dropped to their knees by themselves: still there? One the game let up goes down again, our way.
void TickHeld(Clock::time_point now) {
    for (auto it = g_held.begin(); it != g_held.end();) {
        auto& h = it->second;
        const auto id = it->first;
        auto ptr = h.actor.get();
        RE::Actor* a = ptr.get();
        if (!a || Gone(a)) {
            g_flagged.erase(id);
            g_own.erase(id);
            it = g_held.erase(it);
            continue;
        }
        // Struck down from afar: he waits for the player to come, and isn't let go for the distance alone (a player's report, 2026-12-30).
        if (!h.visited) h.visited = !LeftBehind(a, kWalkAwayUnits);
        if (LeftBehind(a, h.visited ? kWalkAwayUnits : kLeftUnits) || now - h.since > kWindow) {
            if (people::QuestMan(a)) {
                spdlog::info("mercy: {} gets up and fights on (on his knees by himself, nobody decided, and a quest needs him)", NameOf(a));
                it = g_held.erase(it);
                LetUp(a, false, false);
                continue;
            }
            spdlog::info("mercy: {} gets up and makes off (on his knees by himself, and nobody decided)", NameOf(a));
            it = g_held.erase(it);
            Flee(a, false);
            continue;
        }
        g_knelt[id] = now;
        if (!IsDown(a)) {
            spdlog::info("mercy: {} was getting up by himself (life state {}, health {:.1f}); held down", NameOf(a), static_cast<int>(a->AsActorState()->GetLifeState()), Health(a));
            g_own.insert(id);
            g_flagged.insert(id);
            SetFlag(a, Flags::kEssential, true);  // first, as in Demand
            SetFlag(a, Flags::kNoBleedoutRecovery, true);
            KnockDown(a);
            h.marked = true;
            Steadily(a);
        }
        ++it;
    }
}

// Activate at an enemy who fights him, and no demand comes of it: why, for the log. Main thread.
void WhyNot(RE::Actor* a) {
    if (!S().settings.demandSurrender || !a || a->IsDead() || !FightsPlayer(a)) return;
    const auto id = a->GetFormID();
    const char* why = HealthShare(a) > S().settings.surrenderHealth ? "not hurt enough"
                      : !MayGoDown(a)                              ? "not one who may go down"
                      : g_cooldown.contains(id)                    ? "down a short while ago"
                      : a->IsEssential() && !g_flagged.contains(id) ? "essential"
                                                                   : "a killmove, or on his side";
    spdlog::info("mercy: Activate at {} ({:.0f}% health), no demand: {}", NameOf(a), HealthShare(a) * 100, why);
}

void Demand(RE::FormID id) {
    auto& s = S();
    auto* a = RE::TESForm::LookupByID<RE::Actor>(id);
    if (!s.sim || !g_down.empty() || !MayDemand(a)) return;  // one at a time, as ever
    if (Player()->IsDead() || IsDown(Player()) || Player()->AsActorState()->IsBleedingOut()) return;  // he is the beaten one (a Game Over page's Accept is A too)
    const auto now = Clock::now();
    const bool low = *OnHisKnees(a) != 0, kneeling = low || Knelt(id);
    if (auto it = g_asked.find(id); !kneeling && it != g_asked.end() && now - it->second < kDemandGap) return;
    g_asked[id] = now;
    const gb::YieldAsk ask{ HealthShare(a), HealthShare(Player()), std::max(1, Hostiles()), kneeling };
    const auto r = s.sim->demandYield(id, ask);
    auto* root = a->Get3D(false);
    auto* head = root ? root->GetObjectByName("NPC Head [Head]") : nullptr;
    spdlog::info("mercy: {} told to yield at {:.0f}% health, {} fighting, {} (life state {}, head {:.0f} up, chance {:.0f}%): {}", NameOf(a), ask.health * 100,
                 ask.hostiles, low ? OnHisKnees(a) : kneeling ? "on his knees a moment ago" : "on his feet", static_cast<int>(a->AsActorState()->GetLifeState()),
                 head ? (head->world.translate.z - a->GetPositionZ()) / std::max(0.01f, root->world.scale) : -1.0f, r ? r->chance * 100 : 0.0f,
                 !r ? "not one who can" : r->yields ? "gives up" : "won't");
    if (!r) return;
    if (!r->yields) {
        voice::Line(a, NameOf(a), r->line, false, true);  // a subtitle, at once: a Minor notice only reaches the log (2026-12-26)
        return;
    }
    SetFlag(a, Flags::kEssential, true);  // first: he must not die of being put on his knees
    if (kneeling) g_own.insert(id);
    g_flagged.insert(id);
    KnockDown(a);
    Begin(a, now, true);
    if (low) g_boxAt = { id, now + 300ms };  // on his knees already: nothing to wait for
}

// ---- event sinks -----------------------------------------------------------------------------------------------

struct ContainerSink : RE::BSTEventSink<RE::TESContainerChangedEvent> {
    RE::BSEventNotifyControl ProcessEvent(const RE::TESContainerChangedEvent* e, RE::BSTEventSource<RE::TESContainerChangedEvent>*) override {
        if (!e || e->newContainer != Player()->GetFormID()) return RE::BSEventNotifyControl::kContinue;
        auto it = g_down.find(e->oldContainer);
        if (it == g_down.end()) return RE::BSEventNotifyControl::kContinue;
        auto* item = RE::TESForm::LookupByID(e->baseObj);
        auto& r = it->second.report;
        r.robbed = true;
        if (item) {
            r.robbedValue += std::max(0, item->GetGoldValue()) * std::max(1, e->itemCount);
            r.tookWeapon |= item->IsWeapon();
        }
        return RE::BSEventNotifyControl::kContinue;
    }
};

// ---- healing by magic -------------------------------------------------------------------------------------------

// Gives health back. Not what only pretends to touch it: "NPCs Take Cover" marks whoever the player aims at with a hostile
// effect on health that does no harm ("Fake Damage Spell").
bool Mends(const RE::EffectSetting* e) {
    if (!e || e->IsDetrimental() || e->IsHostile()) return false;
    const auto av = e->data.primaryAV;  // the rates: Requiem's healing auras
    return av == RE::ActorValue::kHealth || av == RE::ActorValue::kHealRate || av == RE::ActorValue::kHealRateMult || e->HasKeywordString("MagicRestoreHealth");
}
bool Mends(const RE::MagicItem* m) {
    return m && std::ranges::any_of(m->effects, [](const RE::Effect* e) { return e && Mends(e->baseEffect); });
}
bool AtOthers(const RE::MagicItem* m) { return Mends(m) && m->GetDelivery() != RE::MagicSystem::Delivery::kSelf; }

// Magic that does harm: it takes health. The rest of what flies about (a calming spell, a healing one) is no blow.
bool Harms(const RE::MagicItem* m) {
    return m && std::ranges::any_of(m->effects, [](const RE::Effect* e) {
               return e && e->baseEffect && e->baseEffect->IsDetrimental() && (e->baseEffect->data.primaryAV == RE::ActorValue::kHealth || e->baseEffect->data.secondaryAV == RE::ActorValue::kHealth);
           });
}

std::optional<Clock::time_point> g_mendCast;  // the player last cast something that heals

const RE::MagicItem* Casting() {  // what heals and is in the player's hands right now, going
    for (const auto src : { RE::MagicSystem::CastingSource::kLeftHand, RE::MagicSystem::CastingSource::kRightHand, RE::MagicSystem::CastingSource::kOther }) {
        const auto* c = Player()->GetMagicCaster(src);
        if (c && c->currentSpell && c->state.all(RE::MagicCaster::State::kCasting) && Mends(c->currentSpell)) return c->currentSpell;
    }
    return nullptr;
}

void MendHim(RE::FormID id) {
    if (auto it = g_down.find(id); it != g_down.end()) {
        if (auto ptr = it->second.actor.get(); ptr && !Gone(ptr.get())) {
            Heal(it->second, ptr.get(), gb::HealKind::Spell);
            g_down.erase(it);
        }
    } else if (auto sp = g_spared.find(id); sp != g_spared.end()) {
        if (auto ptr = sp->second.actor.get(); ptr && !Gone(ptr.get())) {
            Heal(sp->second, ptr.get(), gb::HealKind::Spell);
            g_spared.erase(sp);
        }
    }
}

// Cast at one on the ground: the one under the crosshair, or the one right in front of the player, for a man that low often
// isn't under it, and the spell then reaches nobody.
void MendAimed() {
    if (g_down.empty() && g_spared.empty()) return;
    if (auto* cross = RE::CrosshairPickData::GetSingleton())
        if (auto on = cross->GetActiveTarget().get(); on && on->As<RE::Actor>()) {
            if (g_down.contains(on->GetFormID()) || g_spared.contains(on->GetFormID())) return MendHim(on->GetFormID());
            if (!on->As<RE::Actor>()->IsDead()) return;  // meant for someone else
        }
    const auto at = Player()->GetPosition();
    RE::FormID pick = 0;
    float best = 0.45f;  // radians to either side
    for (const auto* lying : { &g_down, &g_spared })
        for (const auto& [id, d] : *lying) {
            auto ptr = d.actor.get();
            if (!ptr || !ptr->Is3DLoaded()) continue;
            const auto to = ptr->GetPosition() - at;
            if (to.Length() > 700.0f) continue;  // 10 m
            float off = std::abs(std::remainder(std::atan2(to.x, to.y) - Player()->GetAngleZ(), 2 * std::numbers::pi_v<float>));
            if (std::hypot(to.x, to.y) < 80.0f) off = 0;  // standing over him
            if (off < best) best = off, pick = id;
        }
    if (pick) MendHim(pick);
}

struct CastSink : RE::BSTEventSink<RE::TESSpellCastEvent> {
    RE::BSEventNotifyControl ProcessEvent(const RE::TESSpellCastEvent* e, RE::BSTEventSource<RE::TESSpellCastEvent>*) override {
        if (!e || e->object.get() != Player()) return RE::BSEventNotifyControl::kContinue;
        const auto* m = RE::TESForm::LookupByID<RE::MagicItem>(e->spell);
        if (!Mends(m)) return RE::BSEventNotifyControl::kContinue;
        g_mendCast = Clock::now();
        if (auto* tasks = SKSE::GetTaskInterface(); tasks && AtOthers(m)) tasks->AddTask([] { MendAimed(); });
        return RE::BSEventNotifyControl::kContinue;
    }
};

struct MagicSink : RE::BSTEventSink<RE::TESMagicEffectApplyEvent> {
    RE::BSEventNotifyControl ProcessEvent(const RE::TESMagicEffectApplyEvent* e, RE::BSTEventSource<RE::TESMagicEffectApplyEvent>*) override {
        if (!e || !e->target || !e->caster || e->caster.get() != Player()) return RE::BSEventNotifyControl::kContinue;
        const auto id = e->target->GetFormID();
        if (!g_down.contains(id) && !g_spared.contains(id)) return RE::BSEventNotifyControl::kContinue;
        if (!Mends(RE::TESForm::LookupByID<RE::EffectSetting>(e->magicEffect))) return RE::BSEventNotifyControl::kContinue;
        // Only from a spell he casts: a perk's aura that heals whoever is near is no choice of his.
        if (!Casting() && (!g_mendCast || Clock::now() - *g_mendCast > 4s)) return RE::BSEventNotifyControl::kContinue;
        if (auto* tasks = SKSE::GetTaskInterface()) tasks->AddTask([id] { MendHim(id); });  // not while the lists are being gone through
        return RE::BSEventNotifyControl::kContinue;
    }
};

struct InputSink : RE::BSTEventSink<RE::InputEvent*> {
    RE::BSEventNotifyControl ProcessEvent(RE::InputEvent* const* events, RE::BSTEventSource<RE::InputEvent*>*) override {
        if (!events || (g_down.empty() && !S().settings.demandSurrender)) return RE::BSEventNotifyControl::kContinue;
        auto* ui = RE::UI::GetSingleton();
        // Any menu up, paused or not: Skyrim Souls keeps the world running in the container menu, where Activate is "Take",
        // and every press used to queue the choice box again behind it.
        if (!ui || ui->GameIsPaused() || ui::Asking() || ui->IsItemMenuOpen() ||
            ui->IsMenuOpen(RE::ContainerMenu::MENU_NAME))
            return RE::BSEventNotifyControl::kContinue;
        for (auto* e = *events; e; e = e->next) {
            auto* button = e->AsButtonEvent();
            if (!button || !button->IsDown() || button->QUserEvent() != RE::UserEvents::GetSingleton()->activate) continue;
            RE::FormID pick = 0;
            RE::NiPointer<RE::TESObjectREFR> on;
            if (auto* cross = RE::CrosshairPickData::GetSingleton()) on = cross->GetActiveTarget().get();
            if (g_down.empty()) {  // nobody at his feet: a badly hurt enemy he looks at, or (looking at nothing) the nearest
                RE::Actor* him = on ? on->As<RE::Actor>() : nullptr;
                if (on && !MayDemand(him)) {  // a door, a chest, someone else: Activate is for that
                    if (auto* tasks = SKSE::GetTaskInterface(); him && tasks)
                        tasks->AddTask([id = him->GetFormID()] { WhyNot(RE::TESForm::LookupByID<RE::Actor>(id)); });
                    continue;
                }
                if (auto* lists = RE::ProcessLists::GetSingleton(); !on && lists) {
                    float best = kDemandUnits;
                    for (auto& h : lists->highActorHandles) {
                        auto ptr = h.get();
                        if (!ptr) continue;
                        const float dist = ptr->GetPosition().GetDistance(Player()->GetPosition());
                        if (dist < best && MayDemand(ptr.get())) best = dist, him = ptr.get();
                    }
                }
                if (auto* tasks = SKSE::GetTaskInterface(); him && tasks) tasks->AddTask([id = him->GetFormID()] { Demand(id); });
                continue;
            }
            if (on && g_down.contains(on->GetFormID())) pick = on->GetFormID();
            if (!pick) {  // a downed hostile may not take the crosshair: the nearest one at arm's reach
                float best = kChooseUnits;
                for (auto& [id, d] : g_down) {
                    auto ptr = d.actor.get();
                    if (!ptr) continue;
                    const float dist = ptr->GetPosition().GetDistance(Player()->GetPosition());
                    if (dist < best) best = dist, pick = id;
                }
            }
            if (pick) {
                if (auto* tasks = SKSE::GetTaskInterface()) tasks->AddTask([pick] { ShowChoices(pick); });
            }
        }
        return RE::BSEventNotifyControl::kContinue;
    }
};

}  // namespace

bool OnHit(RE::Actor* target, RE::Actor* cause, const RE::TESHitEvent& e) {
    if (!target || !cause) return false;
    const auto now = Clock::now();
    // A blow on a body: nobody is beaten by it. One who had died with our mark on him was "beaten" again by every blow on his
    // corpse, with a prompt to choose what becomes of him (a player's log, 2026-12-26).
    if (Gone(target)) {
        g_flagged.erase(target->GetFormID());
        return false;
    }
    if (target == Player()) {  // he hit the player: part of the same fight
        Touch(g_fights[cause->GetFormID()], now, cause->GetFormID());
        return false;
    }
    if (g_falling.contains(target->GetFormID())) return true;  // killed already
    // On his knees by himself: a blow does what it always did. Our mark, if he has it, comes off first, and one it took to
    // nothing dies by whoever struck.
    if (auto h = g_held.find(target->GetFormID()); h != g_held.end() && h->second.marked && PlayerSide(cause)) {
        const auto* m = RE::TESForm::LookupByID<RE::MagicItem>(e.source);
        if (!m || Harms(m)) {
            g_steady.erase(target->GetFormID());
            g_flagged.erase(target->GetFormID());
            SetFlag(target, Flags::kEssential, false);
            if (Health(target) <= 1.5f) target->KillImpl(cause, 0.0f, true, false);
        }
    }
    if (const auto* m = RE::TESForm::LookupByID<RE::MagicItem>(e.source); m && !Harms(m) && (g_down.contains(target->GetFormID()) || g_spared.contains(target->GetFormID()) || g_rising.contains(target->GetFormID())))
        return true;  // healing, calming, a mod's marker: the game calls that a hit too
    // One the player let live: the others' blows do him nothing, the player's own kills him.
    if (auto sp = g_spared.find(target->GetFormID()); sp != g_spared.end()) {
        PinHealth(target);
        if (cause != Player()) return true;
        spdlog::info("mercy: {} was spared, and is struck down after all", NameOf(target));
        Down d = sp->second;
        g_spared.erase(sp);
        d.report.letGo = true;
        Kill(d, target);
        return true;
    }
    // Healing is no blow, whoever it lands on: Healing Hands on a bandit he had let go was "attacked someone you had let go"
    // (a player's report, 2026-12-30).
    const auto* magic = RE::TESForm::LookupByID<RE::MagicItem>(e.source);
    if (magic && Mends(magic) && !Harms(magic)) return false;
    if (auto run = g_escaping.find(target->GetFormID()); run != g_escaping.end() && cause == Player() && !run->second.struck && (!magic || Harms(magic))) {
        run->second.struck = true;
        reputation::DeedSoon("struck_let_go");
    }
    if (!PlayerSide(cause)) return false;
    auto& f = g_fights[target->GetFormID()];
    Touch(f, now, target->GetFormID());
    const gb::BeatenBy blow = BlowOf(e.source, e.projectile != 0);
    if (cause == Player()) {
        f.playerHit = true;
        f.lastBlow = blow;
    }
    auto it = g_down.find(target->GetFormID());
    if (it == g_down.end()) {
        // This blow took one of ours to 1 health or below: he goes down at 1, and the blow doesn't also finish him.
        if (g_flagged.contains(target->GetFormID()) && Health(target) <= 1.0f) {
            KnockDown(target);
            Begin(target, now);
            return true;
        }
        return false;
    }
    PinHealth(target);
    if (cause != Player()) return true;  // a follower's blow on a beaten man changes nothing: the choice is the player's
    Kill(it->second, target);
    g_down.erase(it);
    return true;
}

void OnDying(RE::Actor* a, RE::Actor* killer) {
    if (!a) return;
    if (g_spared.contains(a->GetFormID())) spdlog::info("mercy: {}, spared, dies where he lies (killer {})", NameOf(a), killer ? NameOf(killer) : "nobody");
    const auto it = g_down.find(a->GetFormID());
    if (it == g_down.end() && !g_flagged.contains(a->GetFormID())) return;
    const auto ms = it != g_down.end() ? std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - it->second.since).count() : -1;
    spdlog::info("mercy: {} is dying {} (life state {}, health {:.1f}, essential {}, killer {})", NameOf(a), ms >= 0 ? std::format("{} ms after going down", ms) : "though marked to go down",
                 static_cast<int>(a->AsActorState()->GetLifeState()), Health(a), a->IsEssential(), killer ? NameOf(killer) : "nobody");
}

// Once a frame, from the player's own update (ui.cpp): what can't wait for Tick. Not by a task that puts itself back in the
// queue: SKSE works its queue until it is empty, all in one frame, so such a task held the game until it gave up. Three
// seconds for everyone put down (0.2.2 and 0.2.3; a player's report, 2026-12-31), and for good if it waited for a menu to close.
void Frame() {
    static std::atomic_bool queued{ false };
    if ((g_steady.empty() && g_falling.empty() && g_rising.empty() && !g_search) || queued.exchange(true)) return;
    auto* tasks = SKSE::GetTaskInterface();
    if (!tasks) return;
    tasks->AddTask([] {
        queued = false;
        const Doing doing("those on their knees");
        TickSteady();
        TickFalling();
        TickRising();
        TickSearch();
    });
}

void Tick() {
    auto& s = S();
    auto* player = Player();
    auto* lists = RE::ProcessLists::GetSingleton();
    auto* ui = RE::UI::GetSingleton();
    if (!s.sim || !player || !lists || !ui) return;
    const auto now = Clock::now();
    std::erase_if(g_cooldown, [&](const auto& kv) { return now > kv.second; });
    std::erase_if(g_asked, [&](const auto& kv) { return now - kv.second > 1min; });
    std::erase_if(g_fights, [&](const auto& kv) { return now - kv.second.last > 5min; });
    std::erase_if(g_flagged, [](RE::FormID id) {
        auto* a = RE::TESForm::LookupByID<RE::Actor>(id);
        const bool gone = a && Gone(a);
        if (gone) spdlog::info("mercy: {} was to go down and died all the same (health {:.0f}, essential {})", NameOf(a), Health(a), a->IsEssential());
        return !a || gone;
    });
    g_gate.setRules(s.sim->downRules());

    // How many are fighting the player right now (a big fight stays a fight to the death).
    int hostiles = 0;
    for (auto& h : lists->highActorHandles) {
        auto ptr = h.get();
        RE::Actor* a = ptr.get();
        if (a && !a->IsDead() && !g_spared.contains(a->GetFormID()) && a->GetActorRuntimeData().currentCombatTarget.get().get() == player) ++hostiles;
    }

    // Who goes down instead of dying, and who just went down.
    for (auto& h : lists->highActorHandles) {
        auto ptr = h.get();
        RE::Actor* a = ptr.get();
        if (!a || a->IsDead() || PlayerSide(a) || !Humanoid(a)) continue;
        const auto id = a->GetFormID();
        if (g_down.contains(id) || g_spared.contains(id) || g_falling.contains(id) || g_rising.contains(id) || g_escaping.contains(id) || g_held.contains(id)) continue;
        auto* base = a->GetActorBase();
        if (!base || people::IsNamed(a)) continue;
        // On the ground by our hand when the game was saved: he lies there still.
        if (a->GetActorRuntimeData().boolFlags.all(Flags::kEssential, Flags::kNoBleedoutRecovery) && !base->IsEssential() && !Gone(a) && s.sim->nameFor(id)) {
            spdlog::info("mercy: {} was on the ground in this save (life state {})", NameOf(a), static_cast<int>(a->AsActorState()->GetLifeState()));
            Down d{ a->GetHandle(), people::Describe(a), {}, now };
            d.told = true;
            LieStill(d, a);
            continue;
        }
        // Ours: flagged this session, or essential at runtime though his base isn't and the sim knows him (a reload).
        const bool ours = g_flagged.contains(id) || (a->IsEssential() && !base->IsEssential() && s.sim->nameFor(id));
        if (!ours && a->IsEssential()) continue;  // the game's own (quest aliases)
        gb::DownContext ctx;
        ctx.hostiles = hostiles;
        if (auto f = g_fights.find(id); f != g_fights.end()) {
            ctx.metBefore = f->second.metBefore;
            ctx.grudgeAtStart = f->second.grudgeAtStart;
            ctx.nemesisAtStart = f->second.nemesisAtStart;
        }
        if (Gone(a)) continue;  // dying: too late for him to go down
        const bool want = MayGoDown(a) && !g_cooldown.contains(id) && s.sim->goesDown(id, ctx) &&
                          (IsDown(a) || g_gate.allows(Seconds(now), static_cast<int>(g_down.size())));
        if (want && !ours) {
            SetFlag(a, Flags::kEssential, true);
            g_flagged.insert(id);
        } else if (!want && ours && !IsDown(a)) {
            SetFlag(a, Flags::kEssential, false);
            g_flagged.erase(id);
        }
        if (want && !IsDown(a) && Health(a) <= 1.0f) KnockDown(a);  // burned or poisoned down between hits
        if (want && IsDown(a)) {
            PinHealth(a);
            Begin(a, now);
        }
    }

    Watch(lists, now);
    TickHeld(now);
    if (const auto* m = Casting(); AtOthers(m)) MendAimed();  // held on him, or brought round to him
    TickSpared();
    TickEscaping();

    if (g_boxAt && now >= g_boxAt->second) {
        const auto id = g_boxAt->first;
        if (!g_down.contains(id)) g_boxAt.reset();  // struck down, healed or let go before it opened
        else if (!ui::Asking() && !ui->GameIsPaused() && !ui->IsItemMenuOpen() && !ui->IsMenuOpen(RE::ContainerMenu::MENU_NAME) &&
                 !player->IsDead() && !IsDown(player) && !player->AsActorState()->IsBleedingOut() && !defeat::Staging())
            ShowChoices(id);  // else it waits until the screen is free and he is on his feet
    }

    // The ones lying there: walked away from, or left long enough to crawl off.
    const bool choosing = ui::Asking() || ui->IsMenuOpen(RE::ContainerMenu::MENU_NAME);
    for (auto it = g_down.begin(); it != g_down.end();) {
        auto ptr = it->second.actor.get();
        RE::Actor* a = ptr.get();
        if (!a) {  // unloaded: the player went through a door and left him there
            spdlog::info("mercy: {} spared (left behind, and no longer loaded)", it->second.info.gameName);
            Send(it->second);
            events::FightOver(it->first);
            g_flagged.erase(it->first);
            it = g_down.erase(it);
            continue;
        }
        if (Gone(a)) {  // killed some other way (the death sink reports that)
            it = g_down.erase(it);
            grudge::ui::NoticeDone("mercy");
            continue;
        }
        if (now - it->second.since >= kLives) Tell(it->second);
        PinHealth(a);  // held at 1 while he lies there
        if (!IsDown(a)) {  // something let him up (a bleedout of his own that ran out): not before the player has chosen
            spdlog::info("mercy: {} got up by himself (life state {}); down again", NameOf(a), static_cast<int>(a->AsActorState()->GetLifeState()));
            KnockDown(a);
        }
        // The blow that put him down may have cut something off him: a dismemberment mod takes it for a killing blow.
        it->second.report.severed |= severed::Of(a);
        if (it->second.report.severed & gb::LostHead) {
            spdlog::info("mercy: {} is on his knees without a head - dead", NameOf(a));
            Kill(it->second, a);
            it = g_down.erase(it);
            continue;
        }
        if (!choosing && (LeftBehind(a, kWalkAwayUnits) || now - it->second.since > kWindow)) {  // another place, or out of reach here
            spdlog::info("mercy: {} spared ({}{})", NameOf(a), it->second.report.robbed ? "robbed" : "untouched", it->second.report.strikes ? ", kicked" : "");
            Spare(it->second, a);
            it = g_down.erase(it);
            continue;
        }
        ++it;
    }
    static bool anyDown = false;  // the last one dealt with: the prompt leaves the screen
    if (anyDown && g_down.empty()) grudge::ui::NoticeDone("mercy");
    anyDown = !g_down.empty();
}

bool Lying(RE::Actor* a) { return a && (g_down.contains(a->GetFormID()) || g_spared.contains(a->GetFormID()) || g_falling.contains(a->GetFormID())); }

void Runners(std::vector<std::pair<RE::FormID, RE::FormID>>& out) {
    for (const auto& [id, e] : g_escaping)
        if (e.to) out.push_back({ id, e.to });
}

void Revert() {  // another save: its actors are its own (who lay on the ground is found again by his marks)
    g_down.clear();
    g_spared.clear();
    g_falling.clear();
    g_rising.clear();
    g_mendCast.reset();
    g_search.reset();
    g_escaping.clear();
    g_flagged.clear();
    g_nerve.clear();
    g_fights.clear();
    g_knelt.clear();
    g_held.clear();
    g_own.clear();
    g_steady.clear();
    g_asked.clear();
    g_cooldown.clear();
    g_boxAt.reset();
    g_prompted = 0;
}

void Install() {
    if (auto* holder = RE::ScriptEventSourceHolder::GetSingleton()) {
        static ContainerSink container;
        static MagicSink magic;
        holder->AddEventSink<RE::TESContainerChangedEvent>(&container);
        holder->AddEventSink<RE::TESMagicEffectApplyEvent>(&magic);
        static CastSink cast;
        holder->AddEventSink<RE::TESSpellCastEvent>(&cast);
    }
    if (auto* input = RE::BSInputDeviceManager::GetSingleton()) {
        static InputSink sink;
        input->AddEventSink(&sink);
    }
    spdlog::info("mercy: installed");
}

}  // namespace grudge::mercy
