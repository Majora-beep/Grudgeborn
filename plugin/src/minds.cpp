// Everyone you meet has a mind, in the game (core/src/world_minds.cpp, gb/minds.h, docs/DESIGN.md "Everyone you meet has
// a mind"). Every two seconds: who is near the player, who sees him, what he is doing -> the sim, which answers with
// what some of them do about it. Here they do it: turn their heads, make the game's own gestures, say a line (a
// recording of it in their voice if there is one, else the speech balloon), and, if they are nameless and no quest or
// scene wants them, walk up to him, keep away from him, run, or go and talk to somebody else.
//
// The game's named people never leave their own routines: they only look, gesture and speak. Whoever is sent somewhere
// goes by the action toolkit's packages (actions.cpp) for a few seconds and is then given back to his own AI; a save
// made meanwhile remembers them (co-save 'MIND') so that they are given back after it is loaded. Main thread only.
#include "state.h"

#include <deque>
#include <fstream>
#include <functional>
#include <unordered_map>

namespace grudge::minds {
namespace {

using Clock = std::chrono::steady_clock;

constexpr float kUnitsPerMetre = 70.0f, kLook = 2800.0f;  // ~40 m
constexpr float kThere = 210.0f;                          // close enough to talk
constexpr float kHears = 1300.0f;                         // the player hears what is said this near
constexpr std::size_t kNearMax = 16, kWalkersMax = 5;
constexpr double kWalkLimit = 14, kRunLimit = 9, kLookFor = 5, kReplyAfter = 3.5, kLinger = 3.5;

const Clock::time_point g_t0 = Clock::now();
double Seconds() { return std::chrono::duration<double>(Clock::now() - g_t0).count(); }

// One of them doing something that takes a while.
struct Doing {
    gb::MindAct act;
    enum class Step : std::uint8_t { Walk, Talk, Reply, End } step = Step::Walk;
    RE::FormID to = 0;       // where he is going (0 = nowhere)
    bool held = false;       // he stands still for us
    bool otherHeld = false;  // Visit: so does the other
    double until = 0;
};
std::vector<Doing> g_doing;
std::vector<RE::ObjectRefHandle> g_carried;                    // the dead someone has taken up: gone once out of sight
struct Later { double at; RE::FormID ref; std::string line; };
std::vector<Later> g_later;                                    // the second one's answer
struct Box { double until; std::string text; std::vector<std::string> buttons; std::function<void(int)> then; std::uint32_t from = 0; };
std::deque<Box> g_boxes;                                       // questions for the player, one at a time
bool g_boxUp = false;
struct Undo { RE::FormID ref; double at; bool gesture; };
std::vector<Undo> g_undo;                                      // heads to turn back, gestures to stop
std::vector<std::pair<RE::FormID, RE::FormID>> g_left;         // from a save: who was sent where when it was made
std::unordered_map<RE::FormID, gb::MindSeen> g_known;          // what does not change about them
int g_poll = 0;

template <class... Args>
void Papyrus(RE::TESObjectREFR* ref, const char* cls, const char* fn, Args&&... args) {
    auto* vm = RE::BSScript::Internal::VirtualMachine::GetSingleton();
    if (!vm || !ref) return;
    const auto handle = vm->GetObjectHandlePolicy()->GetHandleForObject(ref->GetFormType(), ref);
    RE::BSTSmartPointer<RE::BSScript::IStackCallbackFunctor> none;
    vm->DispatchMethodCall(handle, cls, fn, RE::MakeFunctionArguments(static_cast<std::decay_t<Args>>(args)...), none);
}

RE::Actor* Get(RE::FormID ref) {
    auto* a = ref ? RE::TESForm::LookupByID<RE::Actor>(ref) : nullptr;
    return a && !a->IsDead() && !a->IsDisabled() && a->Is3DLoaded() ? a : nullptr;
}

RE::TESObjectREFR* Thing(RE::FormID ref) {  // a body, too
    auto* r = ref ? RE::TESForm::LookupByID<RE::TESObjectREFR>(ref) : nullptr;
    return r && !r->IsDisabled() && !r->IsDeleted() && r->Is3DLoaded() ? r : nullptr;
}
bool AtBody(gb::MindActKind k) { return k == gb::MindActKind::Attend || k == gb::MindActKind::Rob || k == gb::MindActKind::Carry; }

// By the model it lies on the ground with, then by name: the name is in the player's own language.
bool Robe(const RE::TESObjectARMO* worn) {
    std::string has = worn->worldModels[RE::SEXES::kMale].GetModel() ? worn->worldModels[RE::SEXES::kMale].GetModel() : "";
    has += worn->GetName() ? worn->GetName() : "";
    std::ranges::transform(has, has.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return has.find("robe") != has.npos;
}

int Purse(RE::Actor* a) {
    auto* gold = RE::TESForm::LookupByID<RE::TESBoundObject>(0xF);  // Gold001
    if (!a || !gold) return 0;
    const auto has = a->GetInventoryCounts([&](RE::TESBoundObject& o) { return &o == gold; });
    const auto it = has.find(gold);
    return it == has.end() ? 0 : std::max(0, static_cast<int>(it->second));
}

bool Standing(RE::Actor* a) { return a->AsActorState()->GetSitSleepState() == RE::SIT_SLEEP_STATE::kNormal; }

// A quest, a scene or a follower mod has given him something to do.
bool Wanted(RE::Actor* a) {
    if (a->GetCurrentScene()) return true;
    auto* inst = a->extraList.GetByType<RE::ExtraAliasInstanceArray>();
    if (!inst) return false;
    RE::BSReadLockGuard lock(inst->lock);
    for (auto* d : inst->aliases)
        if (d && quests::Running(d->quest) && ((d->instancedPackages && !d->instancedPackages->empty()) || (d->alias && d->alias->flags.all(RE::BGSBaseAlias::FLAGS::kQuestObject)))) return true;
    return false;
}

bool Beast(RE::Actor* player) {
    auto* race = player->GetRace();
    const std::string_view e = race && race->GetFormEditorID() ? race->GetFormEditorID() : "";
    return e == "WerewolfBeastRace" || e == "DLC1VampireBeastRace" || e == "DLC2WerebearBeastRace";
}

// Whom one of the game's named people loves or can't stand, by the game's own records.
std::vector<gb::MindTie> TiesOf(RE::TESNPC* base) {
    static constexpr float kLevel[]{ 90, 75, 60, 45, 0, -35, -55, -75, -90 };
    std::vector<gb::MindTie> out;
    if (!base || !base->relationships) return out;
    for (auto* r : *base->relationships) {
        auto* other = !r ? nullptr : r->npc1 == base ? r->npc2 : r->npc1;
        const auto level = r ? static_cast<std::size_t>(r->level.get()) : 4;
        if (!other || other == base || other->GetFormID() == 0x7 || level >= std::size(kLevel)) continue;  // 0x7: the player
        gb::MindTie t{ .base = other->GetFormID(), .value = kLevel[level] };
        if (const char* n = other->GetFullName()) t.name = n;
        if (auto* as = r->assocType) {  // "wife", "brother": npc1 is the parent's side of it
            const auto side = r->npc1 == other ? RE::BGSAssociationType::Members::kParent : RE::BGSAssociationType::Members::kChild;
            const auto sex = other->GetSex() == RE::SEX::kFemale ? RE::BGSAssociationType::Sexes::kFemale : RE::BGSAssociationType::Sexes::kMale;
            if (const char* w = as->associationLabels[side][sex].c_str()) t.word = w;
            std::ranges::transform(t.word, t.word.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            if (t.value == 0 && as->flags.all(RE::BGSAssociationType::FLAGS::kFamily)) t.value = 40;
        }
        if (t.value != 0 && !t.name.empty()) out.push_back(std::move(t));
    }
    std::ranges::sort(out, [](const gb::MindTie& x, const gb::MindTie& y) { return std::abs(x.value) > std::abs(y.value); });
    if (out.size() > 12) out.resize(12);
    return out;
}

const gb::MindSeen& Known(RE::Actor* a) {
    const auto id = a->GetFormID();
    auto* base = a->GetActorBase();
    const gb::ActorInfo info = [&] {
        const auto it = g_known.find(id);
        return it == g_known.end() ? people::Describe(a) : gb::ActorInfo{};
    }();
    if (info.gameRef) {
        gb::MindSeen s;
        s.ref = id;
        s.base = info.gameBase;
        s.named = info.unique;
        // Not the name we may have given him: what he is.
        s.name = !s.named && base && base->GetFullName() && *base->GetFullName() ? base->GetFullName() : info.gameName;
        s.outfitFactions = info.factions;
        s.factions = info.ways;
        if (s.named) s.ties = TiesOf(base);
        s.race = info.race;
        s.female = info.female;
        s.modAdded = info.modAdded;
        s.guard = a->IsGuard();
        s.child = a->IsChild();
        if (auto* av = a->AsActorValueOwner()) {
            static constexpr float kMoral[]{ -0.8f, -0.35f, 0.15f, 0.6f };
            s.moral = kMoral[std::clamp(static_cast<int>(av->GetBaseActorValue(RE::ActorValue::kMorality)), 0, 3)];
            s.courage = std::clamp(av->GetBaseActorValue(RE::ActorValue::kConfidence), 0.0f, 4.0f) / 4.0f;
        }
        g_known[id] = std::move(s);
    }
    return g_known[id];
}

gb::MindScene Look(const gb::PlayerState& st) {
    gb::MindScene sc;
    auto* player = RE::PlayerCharacter::GetSingleton();
    auto* lists = RE::ProcessLists::GetSingleton();
    sc.seconds = Seconds();
    sc.place = people::PlaceOf(player);
    sc.inn = st.inn >= 0;
    sc.settled = st.inTown || sc.inn;
    sc.indoors = !st.outdoors;
    sc.combat = st.inCombat;
    sc.talking = st.inDialogue;
    sc.health = st.health;
    sc.blade = player->AsActorState()->IsWeaponDrawn();
    sc.sneaking = player->IsSneaking();
    sc.beast = Beast(player);
    sc.faceHidden = sc.beast ? false : alignment::FaceHidden(player);
    sc.gold = Purse(player);
    if (auto* worn = player->GetWornArmor(RE::BGSBipedObjectForm::BipedObjectSlot::kBody))
        sc.dress = worn->IsHeavyArmor() ? "heavy" : worn->IsLightArmor() ? "light" : Robe(worn) ? "robes" : "light";
    if (!lists) return sc;
    std::vector<std::pair<float, RE::Actor*>> close;
    for (auto& h : lists->highActorHandles) {
        auto ptr = h.get();
        RE::Actor* a = ptr.get();
        if (a && a != player && a->IsDead() && a->Is3DLoaded() && sc.bodies.size() < 6 && a->HasKeywordString("ActorTypeNPC") && !a->IsSummoned() && !a->IsDisabled() &&
            std::ranges::none_of(g_carried, [&](const auto& c) { return c.get().get() == a; })) {
            const float d = a->GetPosition().GetDistance(player->GetPosition());
            if (d > 2100.0f) continue;
            const auto& known = Known(a);
            gb::BodySeen b;
            b.ref = a->GetFormID();
            b.base = known.base;
            if (const std::string shown = people::Shown(a); known.named || shown != known.name) b.name = shown;  // not "Bandit"
            b.x = a->GetPositionX();
            b.y = a->GetPositionY();
            b.metres = d / kUnitsPerMetre;
            b.coin = Purse(a);
            const auto& bad = S().data.minds.villains;
            b.villain = std::ranges::any_of(known.factions, [&](const std::string& f) { return std::ranges::find(bad, f) != bad.end(); });
            b.mayGo = d > 500.0f && !known.named && !Wanted(a) && !a->IsPlayerTeammate();
            sc.bodies.push_back(std::move(b));
            continue;
        }
        if (!a || a == player || a->IsDead() || !a->Is3DLoaded() || !a->HasKeywordString("ActorTypeNPC") || a->IsSummoned() || a->IsCommandedActor() || people::IsFollower(a)) continue;
        if (people::Mannequin(a)) {  // a player home's armour stand talked (a player, 2026-12-30); one met before is forgotten
            S().sim->mindForget(a->GetFormID());
            continue;
        }
        if (news::IsCourier(a)) continue;  // at work: he brings letters and papers, never a quarrel, a favour or gossip of his own
        if (a->GetActorRuntimeData().currentCombatTarget.get().get() == player) sc.foes.push_back(a->GetFormID());
        const float d = a->GetPosition().GetDistance(player->GetPosition());
        if (d <= kLook) close.push_back({ d, a });
    }
    std::ranges::sort(close, {}, &std::pair<float, RE::Actor*>::first);
    if (close.size() > kNearMax) close.resize(kNearMax);
    if (g_known.size() > 300) g_known.clear();
    for (auto& [d, a] : close) {
        gb::MindSeen s = Known(a);
        if (s.named) {  // a name learned and a friendship made since the last look
            auto now = people::MindNow(a);
            if (!now.name.empty()) s.name = std::move(now.name);
            s.bond = now.bond;
        }
        s.hold = st.hold;
        s.metres = d / kUnitsPerMetre;
        s.x = a->GetPositionX();
        s.y = a->GetPositionY();
        s.health = people::HealthFraction(a);
        s.sees = a->RequestDetectionLevel(player) > 0;
        const auto sit = a->AsActorState()->GetSitSleepState();
        s.sitting = sit != RE::SIT_SLEEP_STATE::kNormal;
        const bool asleep = sit >= RE::SIT_SLEEP_STATE::kWantToSleep;
        const bool busy = std::ranges::any_of(g_doing, [&](const Doing& x) { return x.act.ref == s.ref || x.act.other == s.ref; }) || actions::Busy(a);
        s.free = !busy && !asleep && !a->IsInCombat() && !a->IsHostileToActor(player) && !a->GetCurrentScene() && !a->IsOnMount() && !people::GaveUp(a);
        s.movable = s.free && !s.named && !s.child && !s.sitting && !alife::Marches(a) && !carts::Has(a) && !street::Watches(a) && !Wanted(a);
        sc.around.push_back(std::move(s));
    }
    return sc;
}

// ---- doing it ------------------------------------------------------------------------------------------------------

void LookAt(RE::Actor* a, RE::TESObjectREFR* at) {
    if (!a || !at) return;
    Papyrus(a, "Actor", "SetLookAt", static_cast<RE::TESObjectREFR*>(at), false);
    std::erase_if(g_undo, [&](const Undo& u) { return u.ref == a->GetFormID() && !u.gesture; });
    g_undo.push_back({ a->GetFormID(), Seconds() + kLookFor, false });
}

void Gesture(RE::Actor* a, const std::string& key) {
    const auto* g = key.empty() || !a ? nullptr : S().sim->mindGesture(key);
    if (!g || !Standing(a) || a->IsMoving() || a->IsInCombat() || a->AsActorState()->IsWeaponDrawn()) return;
    if (actions::Idle(a, g->idle)) {
        g_undo.push_back({ a->GetFormID(), Seconds() + g->seconds, true });
    } else {
        static std::set<std::string> told;
        if (told.insert(key).second) spdlog::info("minds: the gesture {} ({}) would not play for {:08X}", key, g->idle, a->GetFormID());
    }
}

void Speak(RE::Actor* a, const std::string& who, const std::string& line) {
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (!a || line.empty() || !player || a->GetPosition().GetDistance(player->GetPosition()) > kHears) return;
    if (!voice::Say(a, line) || voice::ShowText(true)) ui::Remark(who, line);
}

// Somewhere away from the player to go to: a thing standing in the world, `most` away at the furthest.
RE::TESObjectREFR* Away(RE::Actor* a, float least, float most) {
    auto* tes = RE::TES::GetSingleton();
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (!tes || !player) return nullptr;
    const auto from = player->GetPosition(), at = a->GetPosition();
    RE::TESObjectREFR* best = nullptr;
    float bestScore = -1e9f;
    tes->ForEachReferenceInRange(a, most, [&](RE::TESObjectREFR* r) {
        const auto* base = r ? r->GetBaseObject() : nullptr;
        if (!base || r->IsDisabled() || !(base->Is(RE::FormType::Door) || base->Is(RE::FormType::Furniture) || base->Is(RE::FormType::Container))) return RE::BSContainer::ForEachResult::kContinue;
        const auto p = r->GetPosition();
        const float d = p.GetDistance(at), gained = p.GetDistance(from) - at.GetDistance(from);
        if (d < least || std::abs(p.z - at.z) > 300.0f || gained < 0.6f * d) return RE::BSContainer::ForEachResult::kContinue;
        if (gained > bestScore) best = r, bestScore = gained;
        return RE::BSContainer::ForEachResult::kContinue;
    });
    return best;
}

// The questions, one after the other, never over a menu, a talk or a fight.
void PumpBoxes() {
    auto* ui = RE::UI::GetSingleton();
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (g_boxUp && ui && !ui::Asking()) g_boxUp = false;
    while (!g_boxes.empty() && Seconds() > g_boxes.front().until) g_boxes.pop_front();
    if (g_boxes.empty() || g_boxUp || !ui || !player || ui->GameIsPaused() || ui->IsMenuOpen(RE::DialogueMenu::MENU_NAME) || ui::Asking() || player->IsInCombat()) return;
    Box b = std::move(g_boxes.front());
    g_boxes.pop_front();
    ui::Prompt q;
    q.text = b.text;
    if (auto* a = b.from ? RE::TESForm::LookupByID<RE::Actor>(b.from) : nullptr) {
        q.title = people::Shown(a);
        q.person = ui::PersonOf(a);
        q.name = q.title;
    }
    q.buttons = std::move(b.buttons);
    q.then = [then = std::move(b.then)](int button) {
        g_boxUp = false;
        if (then) then(button);
    };
    g_boxUp = true;
    ui::Ask(std::move(q));
}

void LetGo(Doing& d) {
    if (auto* a = RE::TESForm::LookupByID<RE::Actor>(d.act.ref); a && (d.to || d.held)) actions::Done(a, d.held ? 0 : d.to);
    if (auto* o = RE::TESForm::LookupByID<RE::Actor>(d.act.other); o && d.otherHeld) actions::Done(o, 0);
    d.to = 0;
    d.held = d.otherHeld = false;
}

void Give(const std::string& form, int n = 1) {
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (auto* b = alife::BaseOf(form)) player->AddObjectToContainer(b, nullptr, n, nullptr);
}

void Pay(int n) {
    auto* gold = RE::TESForm::LookupByID<RE::TESBoundObject>(0xF);
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (gold && n > 0) player->RemoveItem(gold, std::min(n, Purse(player)), RE::ITEM_REMOVE_REASON::kRemove, nullptr, nullptr);
}

// What his hands are there for, when he is done at a body or with someone's wounds.
void Finish(const Doing& d, RE::Actor* a) {
    using K = gb::MindActKind;
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (d.act.kind == K::Rob) {
        auto* gold = RE::TESForm::LookupByID<RE::TESBoundObject>(0xF);
        auto* body = Thing(d.act.other);
        auto* dead = body ? body->As<RE::Actor>() : nullptr;
        if (const int n = gold ? Purse(dead) : 0; n > 0) dead->RemoveItem(gold, n, RE::ITEM_REMOVE_REASON::kSteal, nullptr, a);
    } else if (d.act.kind == K::Carry) {
        if (auto* body = Thing(d.act.other)) g_carried.push_back(body->GetHandle());
    } else if (d.act.kind == K::Tend) {
        auto* hurt = d.act.other ? Get(d.act.other) : static_cast<RE::Actor*>(player);
        if (!hurt) return;
        auto* av = hurt->AsActorValueOwner();
        const float full = av->GetPermanentActorValue(RE::ActorValue::kHealth);
        av->RestoreActorValue(RE::ActorValue::kHealth, full * (hurt == player ? 0.35f : 0.6f));
        if (hurt == player) ui::Notice("street", std::format("{} binds your wounds.", d.act.who));
    }
}

// He stands there and says it (Walk is over, or there was none).
void Talk(Doing& d, RE::Actor* a) {
    auto* player = RE::PlayerCharacter::GetSingleton();
    using K = gb::MindActKind;
    const bool toOther = d.act.kind == K::Speak && d.act.other && !d.act.reply.empty();  // to someone standing by
    RE::TESObjectREFR* at = d.act.kind == K::Visit || toOther ? static_cast<RE::TESObjectREFR*>(Get(d.act.other)) : AtBody(d.act.kind) || (d.act.kind == K::Tend && d.act.other) ? Thing(d.act.other) : d.act.atPlayer ? player : nullptr;
    if (d.act.kind == K::Pick) {  // his hand in the purse, and off
        const auto off = a->GetPosition().GetDistance(player->GetPosition());
        LetGo(d);
        if (off <= kThere * 1.5f) {
            Pay(d.act.gold);
            ui::Notice("street", std::format("Your purse feels lighter. {} septims are gone.", d.act.gold));
        }
        if (auto* to = Away(a, 900.0f, 4500.0f); to && actions::Send(a, to, false)) d.to = to->GetFormID();
        d.step = Doing::Step::End;
        d.until = Seconds() + kWalkLimit;
        return;
    }
    // Nameless to us, but another mod may show a name over his head: one name for him in what he says and what we ask.
    if (const char* n = people::Shown(a); n && *n && d.act.who != n && d.act.who == people::RoleOf(a)) {
        const std::string shown = n;
        if (const auto at0 = d.act.ask.text.find(d.act.who); !d.act.who.empty() && at0 != std::string::npos) d.act.ask.text.replace(at0, d.act.who.size(), shown);
        d.act.who = shown;
    }
    LookAt(a, at);
    Speak(a, d.act.who, d.act.line);
    Gesture(a, d.act.gesture);
    for (const auto ref : d.act.also)
        if (auto* o = ref == d.act.ref ? nullptr : Get(ref)) LookAt(o, player);
    if (!d.act.item.empty()) {
        Give(d.act.item);
        ui::Notice("street", std::format("{} gives you {}.", d.act.who, d.act.itemName));
    }
    if (d.act.ask.id && a->GetPosition().GetDistance(player->GetPosition()) < 700.0f)
        AskPlayer(d.act.ref, d.act.ask.text, d.act.ask.buttons, [id = d.act.ask.id](int choice) {
            if (S().sim) Answered(S().sim->streetAnswer(id, choice));
        });
    if (d.act.gold > 0) {
        S().game->giveGold(d.act.gold);
        ui::Notice("favor", std::format("{} gives you {} septims.", d.act.who, d.act.gold));
    }
    if (d.act.kind == K::Visit || toOther || (d.act.kind == K::Tend && !d.act.reply.empty())) {
        if (auto* o = Get(d.act.other)) LookAt(o, a);
        d.step = Doing::Step::Reply;
        d.until = Seconds() + kReplyAfter;
        return;
    }
    d.step = Doing::Step::End;
    d.until = Seconds() + std::max(kLinger, d.act.seconds);
}

void Begin(gb::MindAct act) {
    auto* a = Get(act.ref);
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (!a) return;
    spdlog::info("minds: {} ({:08X}) {}{}{}", act.who, act.ref, act.kind == gb::MindActKind::Speak ? "speaks" : act.kind == gb::MindActKind::Approach ? "comes over"
                 : act.kind == gb::MindActKind::Visit ? "goes to talk with " + act.otherWho : act.kind == gb::MindActKind::BackAway ? "keeps away" : act.kind == gb::MindActKind::Hurry ? "runs"
                 : act.kind == gb::MindActKind::Attend ? "goes to the body" : act.kind == gb::MindActKind::Rob ? "robs the dead" : act.kind == gb::MindActKind::Tend ? "tends the hurt"
                 : act.kind == gb::MindActKind::Carry ? "carries off the dead" : act.kind == gb::MindActKind::Room ? "and the whole room look up" : "picks a pocket",
                 act.gesture.empty() ? "" : ", " + act.gesture, act.line.empty() ? "" : ": " + act.line);
    Doing d;
    d.act = std::move(act);
    RE::TESObjectREFR* to = nullptr;
    const bool room = std::ranges::count_if(g_doing, [](const Doing& x) { return x.to || x.held; }) < static_cast<std::ptrdiff_t>(kWalkersMax);
    using K = gb::MindActKind;
    if (room && Standing(a)) {
        if (d.act.kind == K::Approach || d.act.kind == K::Pick || (d.act.kind == K::Tend && !d.act.other)) to = player;
        else if (AtBody(d.act.kind)) to = Thing(d.act.other);
        else if (d.act.kind == K::Tend) to = Get(d.act.other);
        else if (d.act.kind == K::Visit) to = Get(d.act.other);
        else if (d.act.kind == K::BackAway) to = Away(a, 250.0f, 1100.0f);
        else if (d.act.kind == K::Hurry) to = Away(a, 900.0f, 4500.0f);
    }
    if (d.act.kind == K::BackAway || d.act.kind == K::Hurry) {  // he says it as he goes
        LookAt(a, player);
        Speak(a, d.act.who, d.act.line);
        const bool run = d.act.kind == K::Hurry;
        if (to && actions::Send(a, to, run)) {
            d.to = to->GetFormID();
            d.until = Seconds() + (run ? kRunLimit : kWalkLimit * 0.5);
            d.step = Doing::Step::End;
            g_doing.push_back(std::move(d));
        } else {
            Gesture(a, run ? "cower" : "nervous");
        }
        return;
    }
    if (d.act.kind == K::Visit) {
        auto* o = Get(d.act.other);
        if (!to || !o || !actions::Send(a, to, false)) return;  // nobody to talk to: he keeps it to himself
        d.to = to->GetFormID();
        if (Standing(o) && !people::IsNamed(o) && !Wanted(o)) d.otherHeld = actions::Stay(o);
        d.until = Seconds() + kWalkLimit;
        g_doing.push_back(std::move(d));
        return;
    }
    const bool byIt = AtBody(d.act.kind) || (d.act.kind == K::Tend && d.act.other);
    if (byIt && !to) return;
    if (to && a->GetPosition().GetDistance(byIt ? to->GetPosition() : player->GetPosition()) > kThere && actions::Send(a, to, false)) {
        d.to = to->GetFormID();
        d.until = Seconds() + kWalkLimit * (byIt ? 1.5 : 1.0);
        if (auto* o = d.act.kind == K::Tend && d.act.other ? Get(d.act.other) : nullptr; o && Standing(o) && !people::IsNamed(o) && !Wanted(o)) d.otherHeld = actions::Stay(o);
        g_doing.push_back(std::move(d));
        return;
    }
    if (d.act.kind == K::Pick && a->GetPosition().GetDistance(player->GetPosition()) > kThere) return;
    // Where he stands. The nameless stop for it; the rest speak in passing.
    if (room && !d.act.gesture.empty() && Standing(a) && !people::IsNamed(a) && !a->IsInCombat() && !Wanted(a) && !alife::Marches(a) && !carts::Has(a)) d.held = actions::Stay(a);
    Talk(d, a);
    if (const auto* g = d.act.gesture.empty() ? nullptr : S().sim->mindGesture(d.act.gesture)) d.until = std::max(d.until, Seconds() + g->seconds);
    g_doing.push_back(std::move(d));
}

void Go() {
    const double now = Seconds();
    for (auto& [ref, to] : std::exchange(g_left, {}))
        if (auto* a = RE::TESForm::LookupByID<RE::Actor>(ref)) actions::Done(a, to);
    std::erase_if(g_undo, [&](const Undo& u) {
        if (now < u.at) return false;
        if (auto* a = Get(u.ref)) {
            if (u.gesture) a->NotifyAnimationGraph("IdleStop");
            else Papyrus(a, "Actor", "ClearLookAt");
        }
        return true;
    });
    std::erase_if(g_carried, [&](RE::ObjectRefHandle& h) {
        auto r = h.get();
        if (!r || r->IsDeleted()) return true;
        if (alife::InSight(r->GetPosition())) return false;
        r->Disable();
        return true;
    });
    for (auto& l : std::exchange(g_later, {})) {
        auto* a = Get(l.ref);
        if (now < l.at) g_later.push_back(std::move(l));
        else if (a) LookAt(a, RE::PlayerCharacter::GetSingleton()), Speak(a, people::Shown(a), l.line);
    }
    PumpBoxes();
    std::erase_if(g_doing, [&](Doing& d) {
        auto* a = Get(d.act.ref);
        if (!a || a->IsInCombat() || (d.act.other && !(AtBody(d.act.kind) ? Thing(d.act.other) : static_cast<RE::TESObjectREFR*>(Get(d.act.other))))) {
            LetGo(d);
            return true;
        }
        switch (d.step) {
        case Doing::Step::Walk: {
            auto* to = RE::TESForm::LookupByID<RE::TESObjectREFR>(d.to);
            const bool there = to && a->GetPosition().GetDistance(to->GetPosition()) <= kThere;
            if (!there && now < d.until) return false;
            actions::Done(a, d.to);
            d.to = 0;
            if (!there) {  // he gave it up
                LetGo(d);
                return true;
            }
            d.held = actions::Stay(a);
            Talk(d, a);
            return false;
        }
        case Doing::Step::Reply:
            if (now < d.until) return false;
            if (auto* o = Get(d.act.other)) Speak(o, d.act.otherWho, d.act.reply);
            d.step = Doing::Step::End;
            d.until = now + std::max(kLinger, d.act.seconds - kReplyAfter);
            return false;
        default:
            if (now < d.until) {
                auto* to = d.to ? RE::TESForm::LookupByID<RE::TESObjectREFR>(d.to) : nullptr;
                if (!to || a->GetPosition().GetDistance(to->GetPosition()) > kThere) return false;
            }
            Finish(d, a);
            LetGo(d);
            return true;
        }
    });
}

std::string Trim(std::string v) {
    constexpr const char* kSpace = " \t\r";
    const auto a = v.find_first_not_of(kSpace);
    const auto b = v.find_last_not_of(kSpace);
    return a == std::string::npos ? std::string{} : v.substr(a, b - a + 1);
}

}  // namespace

void LoadSettings(gb::MindRules& r) {
    auto in = config::Open();
    std::string line, section;
    while (std::getline(in, line)) {
        if (auto c = line.find(';'); c != std::string::npos) line.erase(c);
        line = Trim(line);
        if (line.empty()) continue;
        if (line.front() == '[') {
            section = Trim(line.substr(1, line.find(']') - 1));
            continue;
        }
        const auto eq = line.find('=');
        if (section != "Minds" || eq == std::string::npos) continue;
        const std::string k = Trim(line.substr(0, eq)), v = Trim(line.substr(eq + 1));
        const bool on = v == "1" || v == "true";
        if (k == "bEnabled") r.enabled = on;
        else if (k == "bGreetings") r.greetings = on;
        else if (k == "bBehaviour") r.behaviour = on;
        else if (k == "bNames") r.names = on;
        else if (k == "bGossip") r.gossip = on;
        else if (k == "bAvenge") r.avenge = on;
        else if (k == "bTitles") r.titles = on;
        else if (k == "bMoraBlessing") r.moraBlessing = on;
        else if (k == "fChatter") r.chatter = std::clamp(static_cast<float>(std::atof(v.c_str())), 0.05f, 10.0f);
    }
    spdlog::info("ini: Minds {}, greetings {}, behaviour {}, names {}, gossip {}, chatter {}", r.enabled, r.greetings, r.behaviour, r.names, r.gossip, r.chatter);
}

void Says(RE::Actor* a, RE::TESObjectREFR* to, const std::string& who, const std::string& line, const std::string& gesture) {
    LookAt(a, to);
    Speak(a, who, line);
    Gesture(a, gesture);
}

void Looks(RE::Actor* a, RE::TESObjectREFR* at, double) { LookAt(a, at); }

void AskPlayer(std::uint32_t from, const std::string& text, const std::vector<std::string>& buttons, std::function<void(int)> then) {
    if (!buttons.empty()) g_boxes.push_back({ Seconds() + 12, text, buttons, std::move(then), from });
}

void Answered(const gb::StreetAnswer& r) {
    auto* player = RE::PlayerCharacter::GetSingleton();
    auto* a = Get(r.speaker);
    auto* b = Get(r.other);
    if (a && !r.line.empty()) LookAt(a, player), Speak(a, people::Shown(a), r.line);
    if (b && !r.reply.empty()) g_later.push_back({ Seconds() + (r.line.empty() ? 0.0 : kReplyAfter), r.other, r.reply });
    if (r.gold > 0) S().game->giveGold(r.gold);
    else if (r.gold < 0) Pay(-r.gold);
    if (!r.notice.empty()) ui::Notice("street", r.notice);
    if (r.runs)
        if (auto* x = Get(r.runs)) {
            std::erase_if(g_doing, [&](Doing& d) { return (d.act.ref == r.runs || d.act.other == r.runs) && (LetGo(d), true); });
            gb::MindAct off{ .ref = r.runs, .kind = gb::MindActKind::Hurry, .who = people::Shown(x) };
            Begin(std::move(off));
        }
    if (r.brawl && !r.foes.empty()) {
        auto* foe = Get(r.foes.front());
        std::erase_if(g_doing, [&](Doing& d) { return (d.act.ref == r.foes.front() || d.act.other == r.foes.front()) && (LetGo(d), true); });
        if (!foe || !street::StartBrawl(foe, r.brawl)) spdlog::info("minds: a fist fight could not begin");
    }
}

void Tick(const gb::PlayerState& st) {
    auto& s = S();
    Go();
    if (!s.sim || !s.sim->mindsOn() || ++g_poll % 4) return;  // every two seconds
    for (auto& act : s.sim->mindsTick(Look(st))) Begin(std::move(act));
}

void Reset() {  // a new game or a load: the actors are the save's own again
    g_doing.clear();
    g_undo.clear();
    g_known.clear();
    g_carried.clear();
    g_later.clear();
    g_boxes.clear();
    g_boxUp = false;
}

void Save(SKSE::SerializationInterface* s) {
    std::vector<std::pair<RE::FormID, RE::FormID>> sent = g_left;
    for (const auto& d : g_doing) {
        if (d.to || d.held) sent.push_back({ d.act.ref, d.held ? 0 : d.to });
        if (d.otherHeld) sent.push_back({ d.act.other, 0 });
    }
    mercy::Runners(sent);
    if (sent.empty() || !s->OpenRecord(kRecord, 1)) return;
    const auto n = static_cast<std::uint32_t>(sent.size());
    s->WriteRecordData(&n, sizeof(n));
    for (const auto& [ref, to] : sent) {
        s->WriteRecordData(&ref, sizeof(ref));
        s->WriteRecordData(&to, sizeof(to));
    }
}

bool Load(SKSE::SerializationInterface* s, std::uint32_t type, std::uint32_t version, std::uint32_t) {
    if (type != kRecord) return false;
    std::uint32_t n = 0;
    if (version != 1 || !s->ReadRecordData(&n, sizeof(n))) return true;
    for (std::uint32_t i = 0; i < n && i < 64; ++i) {
        RE::FormID ref = 0, to = 0, r2 = 0, t2 = 0;
        if (!s->ReadRecordData(&ref, sizeof(ref)) || !s->ReadRecordData(&to, sizeof(to))) break;
        if (!s->ResolveFormID(ref, r2)) continue;
        if (to && !s->ResolveFormID(to, t2)) t2 = 0xFFFFFFFF;  // where he was going is gone: given back all the same
        g_left.push_back({ r2, t2 });
    }
    return true;
}

void Revert() {
    Reset();
    g_left.clear();
}

}  // namespace grudge::minds
