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
//       - strike him with a weapon or spell: he dies (a kick or punch only humiliates him: MercyReport::strikes)
//       - walk away (or wait): he is spared, gets up and runs
//       - heal him: a restoring spell on him, or a potion given from the choice box
//       - rob him: anything taken from his inventory (pickpocket, or "Search him" in the choice box)
//     The choice box opens by itself a moment after he goes down (kKneel); left unanswered, Activate by him opens it again.
//   * "Yield!" (INI DemandSurrender): Activate by a badly hurt enemy who is fighting the player. He may give up (by temper:
//     World::demandYield) and goes down as above, whoever hurt him and whatever knocked him over. If he won't, he says so and fights on.
//     One who has dropped to his knees by himself (Watch) always gives up, and a prompt says he is there.
//   * A limb the blow took (severed.cpp) marks him for life if he is spared; without a head he is dead at once.
//   * The verdict goes to the simulation as GameEvent::MercyResolved; it remembers.
//
// Everything here runs on the main thread: the ticker is an SKSE task, and the event sinks, input sink and message box
// callback are all called by the game on its main thread.
#include "state.h"

#include <unordered_set>

namespace grudge::mercy {
namespace {

using Clock = std::chrono::steady_clock;
using Flags = RE::Actor::BOOL_FLAGS;

constexpr float kWalkAwayUnits = 1800.0f;  // ~25 m: the player has walked away
constexpr auto kWindow = 120s;             // left lying this long, he crawls off by himself (spared)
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
std::unordered_map<RE::FormID, int> g_low;                           // looks in a row with his head that low
RE::FormID g_prompted = 0;                                           // the prompt on the screen is about him
std::unordered_map<RE::FormID, Clock::time_point> g_asked;           // "Yield!": when last
std::optional<std::pair<RE::FormID, Clock::time_point>> g_boxAt;     // he is beaten: his choice box opens by itself then
std::unordered_map<RE::FormID, Fight> g_fights;
std::unordered_map<RE::FormID, Down> g_down;
std::unordered_set<RE::FormID> g_flagged;  // essential flag set by us
std::unordered_map<RE::FormID, Clock::time_point> g_cooldown;
gb::DownGate g_gate;  // one at a time, and a cooldown between downings
const Clock::time_point g_epoch = Clock::now();
double Seconds(Clock::time_point t) { return std::chrono::duration<double>(t - g_epoch).count(); }

RE::PlayerCharacter* Player() { return RE::PlayerCharacter::GetSingleton(); }

bool Humanoid(RE::Actor* a) {
    return a && !a->HasKeywordString("ActorTypeAnimal") && !a->HasKeywordString("ActorTypeCreature") && !a->HasKeywordString("ActorTypeDragon");
}

// Never: creatures, undead, the game's uniques, essentials and protected (quest) actors.
bool MayGoDown(RE::Actor* a) {
    if (!Humanoid(a) || !a->HasKeywordString("ActorTypeNPC") || a->HasKeywordString("ActorTypeUndead") || a->IsProtected()) return false;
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
    else if (cur > 1.5f && a->AsActorState()->GetLifeState() != RE::ACTOR_LIFE_STATE::kBleedout) av->DamageActorValue(RE::ActorValue::kHealth, cur - 1.0f);
}

// To his knees at 1 health, whatever the blow was. One who is there by himself stays as he is; when his own bleedout runs
// out, Tick puts him down again our way.
void KnockDown(RE::Actor* a) {
    PinHealth(a);
    if (!IsDown(a)) a->SetLifeState(RE::ACTOR_LIFE_STATE::kEssentialDown);
}

std::string NameOf(RE::Actor* a) {
    const char* n = a->GetDisplayFullName();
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
    g_cooldown[id] = Clock::now() + std::chrono::seconds(static_cast<long long>(g_gate.rules().againSeconds));
}

// Spared (or healed): back on his feet with some health, and he runs.
void LetUp(RE::Actor* a, bool healed) {
    auto* av = a->AsActorValueOwner();
    const float max = av->GetPermanentActorValue(RE::ActorValue::kHealth);
    av->RestoreActorValue(RE::ActorValue::kHealth, max * (healed ? 1.0f : 0.3f));  // health first, then the essential flag goes
    Release(a);
    a->StopCombat();
    // He has had enough for today. (A per-actor change; spawned encounter actors are temporary anyway.)
    av->SetActorValue(RE::ActorValue::kConfidence, 0);
    av->SetActorValue(RE::ActorValue::kAggression, 0);
    a->EvaluatePackage(true, false);
}

void Kill(Down& d, RE::Actor* a) {
    d.report.killed = true;
    Send(d);
    Release(a);
    a->KillImmediate();
}

void Spare(Down& d, RE::Actor* a) {
    Send(d);
    events::FightOver(a->GetFormID());  // what a follower does to him from here on is not the player's wrong
    LetUp(a, false);
}

void Heal(Down& d, RE::Actor* a, gb::HealKind how) {
    d.report.heal = how;
    Send(d);
    events::FightOver(a->GetFormID());
    LetUp(a, true);
    ui::Notice("mercy", std::format("You healed {}.", NameOf(a)));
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
    ui::Notice("mercy", std::format("{} is beaten. Strike to finish, Activate to choose, or walk away.", NameOf(a)));
    spdlog::info("mercy: {} down (by {}, player at {:.0f}%, {:.0f}s fight{}; life state {}, health {:.1f})", NameOf(a), static_cast<int>(d.report.beatenBy),
                 d.report.playerHealth * 100, d.report.fightSeconds, d.report.witnessed ? ", witnessed" : "",
                 static_cast<int>(a->AsActorState()->GetLifeState()), Health(a));
    g_down[id] = std::move(d);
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

// He is pressed one way; what he says goes on the HUD, what came of it in a notification. He stays down: the player
// still decides what happens to him (the choice box comes back).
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
    if (!r->line.empty()) RE::SendHUDMessage::ShowHUDMessage(std::format("{}: \"{}\"", NameOf(a), r->line).c_str());
    if (!r->text.empty()) RE::SendHUDMessage::ShowHUDMessage(r->text.c_str());
    spdlog::info("mercy: {} pressed ({}): {}{}", NameOf(a), gb::toString(how), gb::toString(r->outcome), r->lead ? std::format(", lead {}", r->lead) : std::string{});
    if (auto* tasks = SKSE::GetTaskInterface()) tasks->AddTask([id] { ShowChoices(id); });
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
    q.text = std::format("What does {} know of {} people's plans? Make {} tell you.", NameOf(a), f ? "her" : "his", f ? "her" : "him");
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
// its sounds, but nothing showed). A task a frame later, again until the box has closed (at most ~2 s).
void OpenSearch(RE::FormID id, int tries = 120) {
    auto* tasks = SKSE::GetTaskInterface();
    if (!tasks) return;
    tasks->AddTask([id, tries] {
        auto it = g_down.find(id);
        if (it == g_down.end()) return;
        auto* ui = RE::UI::GetSingleton();
        if (ui && ui::Asking() && tries > 0) {
            OpenSearch(id, tries - 1);
            return;
        }
        auto ptr = it->second.actor.get();
        if (RE::Actor* a = ptr.get(); a && !a->IsDead()) RE::ContainerMenu::OpenMenu(a, RE::ContainerMenu::ContainerMode::kLoot);
    });
}

void Choose(RE::FormID id, int action) {
    auto it = g_down.find(id);
    if (it == g_down.end()) return;
    auto ptr = it->second.actor.get();
    RE::Actor* a = ptr.get();
    if (!a) return;
    switch (action) {
    case 0: Kill(it->second, a); g_down.erase(it); break;
    case 1: OpenSearch(id); break;  // what's taken counts (ContainerSink)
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
            if (ptr && !ptr->IsDead() && FightsPlayer(ptr.get())) ++n;
        }
    return n;
}

// How he is on the ground, "" when he isn't: by the game's own word, or by his head being no higher than a kneeling man's
// (whatever mod laid him low).
const char* OnHisKnees(RE::Actor* a) {
    if (IsDown(a)) return "bleedout";
    if (a->GetActorRuntimeData().boolFlags.any(Flags::kInBleedoutAnimation)) return "bleedout animation";
    if (bool on = false; a->GetGraphVariableBool("IsBleedingOut", on) && on) return "bleeding out";
    if (a->IsSneaking() || a->AsActorState()->GetAttackState() != RE::ATTACK_STATE_ENUM::kNone || !a->Is3DLoaded()) return "";
    auto* root = a->Get3D(false);
    auto* head = root ? root->GetObjectByName("NPC Head [Head]") : nullptr;
    // Standing, a head is some 118 units over the feet, in a fighting stance 105; on his knees 90 at most.
    return head && head->world.translate.z - a->GetPositionZ() < 90.0f * root->world.scale ? "head low" : "";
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
    if (g_down.contains(id) || g_cooldown.contains(id) || (a->IsEssential() && !g_flagged.contains(id))) return false;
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
        if (how.empty()) {
            g_low.erase(id);
            continue;
        }
        if (how == "head low" && ++g_low[id] < 2) continue;  // a lunge or a stagger takes his head down for a moment too
        if (!g_knelt.contains(id)) spdlog::info("mercy: {} is on his knees by himself at {:.0f}% health ({})", NameOf(a), HealthShare(a) * 100, how);
        g_knelt[id] = now;
        const auto f = g_fights.find(id);
        if (g_down.empty() && !g_prompted && f != g_fights.end() && f->second.playerHit && a->GetPosition().GetDistance(Player()->GetPosition()) < kWalkAwayUnits) {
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

struct MagicSink : RE::BSTEventSink<RE::TESMagicEffectApplyEvent> {
    RE::BSEventNotifyControl ProcessEvent(const RE::TESMagicEffectApplyEvent* e, RE::BSTEventSource<RE::TESMagicEffectApplyEvent>*) override {
        if (!e || !e->target || !e->caster || e->caster.get() != Player()) return RE::BSEventNotifyControl::kContinue;
        auto it = g_down.find(e->target->GetFormID());
        if (it == g_down.end()) return RE::BSEventNotifyControl::kContinue;
        auto* mgef = RE::TESForm::LookupByID<RE::EffectSetting>(e->magicEffect);
        if (!mgef || mgef->IsDetrimental() || mgef->data.primaryAV != RE::ActorValue::kHealth) return RE::BSEventNotifyControl::kContinue;
        if (auto* a = e->target->As<RE::Actor>()) {
            Heal(it->second, a, gb::HealKind::Spell);
            g_down.erase(it);
        }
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
    if (blow == gb::BeatenBy::Unarmed || e.flags.any(RE::TESHitEvent::Flag::kBashAttack)) {
        ++it->second.report.strikes;
        ui::Notice(std::format("You kick {} while {} is down.", NameOf(target), it->second.info.female ? "she" : "he"), gb::Notice::Minor);
        Say(target, it->second.report.strikes);
        return true;
    }
    Kill(it->second, target);
    g_down.erase(it);
    return true;
}

void OnDying(RE::Actor* a, RE::Actor* killer) {
    if (!a) return;
    const auto it = g_down.find(a->GetFormID());
    if (it == g_down.end() && !g_flagged.contains(a->GetFormID())) return;
    const auto ms = it != g_down.end() ? std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - it->second.since).count() : -1;
    spdlog::info("mercy: {} is dying {} (life state {}, health {:.1f}, essential {}, killer {})", NameOf(a), ms >= 0 ? std::format("{} ms after going down", ms) : "though marked to go down",
                 static_cast<int>(a->AsActorState()->GetLifeState()), Health(a), a->IsEssential(), killer ? NameOf(killer) : "nobody");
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
        if (a && !a->IsDead() && a->GetActorRuntimeData().currentCombatTarget.get().get() == player) ++hostiles;
    }

    // Who goes down instead of dying, and who just went down.
    for (auto& h : lists->highActorHandles) {
        auto ptr = h.get();
        RE::Actor* a = ptr.get();
        if (!a || a->IsDead() || PlayerSide(a) || !Humanoid(a)) continue;
        const auto id = a->GetFormID();
        if (g_down.contains(id)) continue;
        auto* base = a->GetActorBase();
        if (!base || people::IsNamed(a)) continue;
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
        if (!a || Gone(a)) {  // gone, or killed some other way (the death sink reports that)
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
        if (!choosing && (a->GetPosition().GetDistance(player->GetPosition()) > kWalkAwayUnits || now - it->second.since > kWindow)) {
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

void Install() {
    if (auto* holder = RE::ScriptEventSourceHolder::GetSingleton()) {
        static ContainerSink container;
        static MagicSink magic;
        holder->AddEventSink<RE::TESContainerChangedEvent>(&container);
        holder->AddEventSink<RE::TESMagicEffectApplyEvent>(&magic);
    }
    if (auto* input = RE::BSInputDeviceManager::GetSingleton()) {
        static InputSink sink;
        input->AddEventSink(&sink);
    }
    spdlog::info("mercy: installed");
}

}  // namespace grudge::mercy
