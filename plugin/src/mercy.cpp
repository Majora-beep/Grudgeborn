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
//     Activate while looking at him opens the choice box.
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
};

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

bool PlayerSide(RE::Actor* a) { return a && (a == Player() || a->IsPlayerTeammate() || a->IsCommandedActor()); }

void SetFlag(RE::Actor* a, Flags f, bool on) {
    auto& flags = a->GetActorRuntimeData().boolFlags;
    if (on) flags.set(f);
    else flags.reset(f);
}

bool IsDown(RE::Actor* a) {
    const auto state = a->AsActorState()->GetLifeState();
    return state == RE::ACTOR_LIFE_STATE::kEssentialDown || state == RE::ACTOR_LIFE_STATE::kBleedout;
}

float HealthShare(RE::Actor* a) {
    auto* av = a->AsActorValueOwner();
    const float max = av->GetPermanentActorValue(RE::ActorValue::kHealth);
    return max > 0 ? std::clamp(av->GetActorValue(RE::ActorValue::kHealth) / max, 0.0f, 1.0f) : 1.0f;
}

float Health(RE::Actor* a) { return a->AsActorValueOwner()->GetActorValue(RE::ActorValue::kHealth); }

// Exactly 1 health: never 0 (dead), never regenerating his way back up.
void PinHealth(RE::Actor* a) {
    auto* av = a->AsActorValueOwner();
    const float cur = av->GetActorValue(RE::ActorValue::kHealth);
    if (cur < 1.0f) av->RestoreActorValue(RE::ActorValue::kHealth, 1.0f - cur);
    else if (cur > 1.5f) av->DamageActorValue(RE::ActorValue::kHealth, cur - 1.0f);
}

// To his knees at 1 health, whatever the blow was.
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

void Send(const Down& d) {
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
    LetUp(a, false);
}

void Heal(Down& d, RE::Actor* a, gb::HealKind how) {
    d.report.heal = how;
    Send(d);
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

void Begin(RE::Actor* a, Clock::time_point now) {
    const auto id = a->GetFormID();
    auto f = g_fights.find(id);
    if (f == g_fights.end() || !f->second.playerHit || now - f->second.last > kDownedByPlayer) {
        // Someone else put him down: not the player's to judge. Let him get up by himself.
        Release(a);
        return;
    }
    Down d{ a->GetHandle(), people::Describe(a), {}, now };
    d.report.beatenBy = f->second.lastBlow;
    d.report.playerHealth = HealthShare(Player());
    d.report.fightSeconds = std::chrono::duration<float>(now - f->second.start).count();
    d.report.witnessed = Witnessed(a, d.info);
    SetFlag(a, Flags::kNoBleedoutRecovery, true);
    g_gate.downed(Seconds(now));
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
    events::Push(gb::GameEvent{ gb::GameEvent::Kind::Defeated, d.info });
    Say(a, 0);
    ui::Notice("mercy", std::format("{} is beaten. Strike to finish, Activate to choose, or walk away.", NameOf(a)));
    spdlog::info("mercy: {} down (by {}, player at {:.0f}%, {:.0f}s fight{})", NameOf(a), static_cast<int>(d.report.beatenBy), d.report.playerHealth * 100,
                 d.report.fightSeconds, d.report.witnessed ? ", witnessed" : "");
    g_down[id] = std::move(d);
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

class TalkChoice final : public RE::IMessageBoxCallback {
public:
    TalkChoice(RE::FormID id, std::vector<int> actions) : id_(id), actions_(std::move(actions)) {}
    void Run(std::uint8_t button) override {
        if (button >= actions_.size()) return;
        const int act = actions_[button];
        if (act < 0) {
            const auto id = id_;
            if (auto* tasks = SKSE::GetTaskInterface()) tasks->AddTask([id] { ShowChoices(id); });
            return;
        }
        Press(id_, static_cast<gb::Pressure>(act));
    }

private:
    RE::FormID id_;
    std::vector<int> actions_;
};

void ShowTalk(RE::FormID id) {
    auto it = g_down.find(id);
    if (it == g_down.end()) return;
    auto ptr = it->second.actor.get();
    RE::Actor* a = ptr.get();
    if (!a || !CanTalk(a)) return;
    auto* data = RE::UIMessageDataFactory::Create<RE::MessageBoxData>();
    if (!data) return;
    const bool f = Female(a);
    data->bodyText = std::format("What does {} know of {} people's plans? Make {} tell you.", NameOf(a), f ? "her" : "his", f ? "her" : "him").c_str();
    std::vector<int> actions;
    auto add = [&](int action, const char* text) {
        actions.push_back(action);
        data->buttonText.push_back(RE::BSString(text));
    };
    add(static_cast<int>(gb::Pressure::Spare), "Promise him his life");
    add(static_cast<int>(gb::Pressure::Threaten), "Threaten him");
    add(static_cast<int>(gb::Pressure::Hurt), "Hurt him");
    add(static_cast<int>(gb::Pressure::Kin), "Threaten his family");
    add(-1, "Back");
    data->callback = RE::BSTSmartPointer<RE::IMessageBoxCallback>(new TalkChoice(id, std::move(actions)));
    data->isCancellable = true;
    data->cancelButtonIndex = -1;
    RE::MessageBoxMenu::QueueMessage(data);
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
        if (ui && ui->IsMenuOpen(RE::MessageBoxMenu::MENU_NAME) && tries > 0) {
            OpenSearch(id, tries - 1);
            return;
        }
        auto ptr = it->second.actor.get();
        if (RE::Actor* a = ptr.get(); a && !a->IsDead()) RE::ContainerMenu::OpenMenu(a, RE::ContainerMenu::ContainerMode::kLoot);
    });
}

class Choice final : public RE::IMessageBoxCallback {
public:
    Choice(RE::FormID id, std::vector<int> actions) : id_(id), actions_(std::move(actions)) {}
    void Run(std::uint8_t button) override {
        auto it = g_down.find(id_);
        if (it == g_down.end() || button >= actions_.size()) return;
        auto ptr = it->second.actor.get();
        RE::Actor* a = ptr.get();
        if (!a) return;
        switch (actions_[button]) {
        case 0: Kill(it->second, a); g_down.erase(it); break;
        case 1: OpenSearch(id_); break;  // what's taken counts (ContainerSink)
        case 2:
            if (auto* potion = HealingPotion()) {
                Player()->RemoveItem(potion, 1, RE::ITEM_REMOVE_REASON::kRemove, nullptr, nullptr);
                Heal(it->second, a, gb::HealKind::Potion);
                g_down.erase(it);
            }
            break;
        case 3: Spare(it->second, a); g_down.erase(it); break;
        case 4: {
            const auto id = id_;
            if (auto* tasks = SKSE::GetTaskInterface()) tasks->AddTask([id] { ShowTalk(id); });  // after this box closes
            break;
        }
        default: break;
        }
    }

private:
    RE::FormID id_;
    std::vector<int> actions_;
};

void ShowChoices(RE::FormID id) {
    auto it = g_down.find(id);
    if (it == g_down.end()) return;
    auto ptr = it->second.actor.get();
    RE::Actor* a = ptr.get();
    if (!a) return;
    auto* data = RE::UIMessageDataFactory::Create<RE::MessageBoxData>();
    if (!data) return;
    const std::string name = NameOf(a);
    data->bodyText = std::format("{} lies at your feet.", name).c_str();
    std::vector<int> actions;
    auto add = [&](int action, const std::string& text) {
        actions.push_back(action);
        data->buttonText.push_back(RE::BSString(text.c_str()));
    };
    add(0, "Finish it");
    add(1, "Search");
    if (CanTalk(a)) add(4, Female(a) ? "Make her talk" : "Make him talk");
    if (auto* potion = HealingPotion()) add(2, std::format("Give a potion ({})", potion->GetName()));
    add(3, "Let live");
    data->callback = RE::BSTSmartPointer<RE::IMessageBoxCallback>(new Choice(id, std::move(actions)));
    data->isCancellable = true;
    data->cancelButtonIndex = -1;
    RE::MessageBoxMenu::QueueMessage(data);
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
        if (!events || g_down.empty()) return RE::BSEventNotifyControl::kContinue;
        auto* ui = RE::UI::GetSingleton();
        // Any menu up, paused or not: Skyrim Souls keeps the world running in the container menu, where Activate is "Take",
        // and every press used to queue the choice box again behind it.
        if (!ui || ui->GameIsPaused() || ui->IsMenuOpen(RE::MessageBoxMenu::MENU_NAME) || ui->IsItemMenuOpen() ||
            ui->IsMenuOpen(RE::ContainerMenu::MENU_NAME))
            return RE::BSEventNotifyControl::kContinue;
        for (auto* e = *events; e; e = e->next) {
            auto* button = e->AsButtonEvent();
            if (!button || !button->IsDown() || button->QUserEvent() != RE::UserEvents::GetSingleton()->activate) continue;
            RE::FormID pick = 0;
            if (auto* cross = RE::CrosshairPickData::GetSingleton()) {
                auto ref = cross->GetActiveTarget().get();
                if (ref && g_down.contains(ref->GetFormID())) pick = ref->GetFormID();
            }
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

void Tick() {
    auto& s = S();
    auto* player = Player();
    auto* lists = RE::ProcessLists::GetSingleton();
    auto* ui = RE::UI::GetSingleton();
    if (!s.sim || !player || !lists || !ui) return;
    const auto now = Clock::now();
    std::erase_if(g_cooldown, [&](const auto& kv) { return now > kv.second; });
    std::erase_if(g_fights, [&](const auto& kv) { return now - kv.second.last > 5min; });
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

    // The ones lying there: walked away from, or left long enough to crawl off.
    const bool choosing = ui->IsMenuOpen(RE::MessageBoxMenu::MENU_NAME) || ui->IsMenuOpen(RE::ContainerMenu::MENU_NAME);
    for (auto it = g_down.begin(); it != g_down.end();) {
        auto ptr = it->second.actor.get();
        RE::Actor* a = ptr.get();
        if (!a || a->IsDead()) {  // gone, or killed some other way (the death sink reports that)
            it = g_down.erase(it);
            continue;
        }
        PinHealth(a);  // held at 1 while he lies there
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
