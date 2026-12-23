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

#include <fstream>
#include <unordered_map>

namespace grudge::minds {
namespace {

using Clock = std::chrono::steady_clock;

constexpr float kUnitsPerMetre = 70.0f, kLook = 2800.0f;  // ~40 m
constexpr float kThere = 210.0f;                          // close enough to talk
constexpr float kHears = 1300.0f;                         // the player hears what is said this near
constexpr std::size_t kNearMax = 16, kWalkersMax = 3;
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

bool Standing(RE::Actor* a) { return a->AsActorState()->GetSitSleepState() == RE::SIT_SLEEP_STATE::kNormal; }

// A quest, a scene or a follower mod has given him something to do.
bool Wanted(RE::Actor* a) {
    if (a->GetCurrentScene()) return true;
    auto* inst = a->extraList.GetByType<RE::ExtraAliasInstanceArray>();
    if (!inst) return false;
    RE::BSReadLockGuard lock(inst->lock);
    for (auto* d : inst->aliases)
        if (d && d->quest && d->quest->IsRunning() && ((d->instancedPackages && !d->instancedPackages->empty()) || (d->alias && d->alias->flags.all(RE::BGSBaseAlias::FLAGS::kQuestObject)))) return true;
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
    if (!lists) return sc;
    std::vector<std::pair<float, RE::Actor*>> close;
    for (auto& h : lists->highActorHandles) {
        auto ptr = h.get();
        RE::Actor* a = ptr.get();
        if (!a || a == player || a->IsDead() || !a->Is3DLoaded() || !a->HasKeywordString("ActorTypeNPC") || a->IsSummoned() || a->IsCommandedActor() || people::IsFollower(a)) continue;
        if (a->GetActorRuntimeData().currentCombatTarget.get().get() == player) sc.foes.push_back(a->GetFormID());
        const float d = a->GetPosition().GetDistance(player->GetPosition());
        if (d <= kLook) close.push_back({ d, a });
    }
    std::ranges::sort(close, {}, &std::pair<float, RE::Actor*>::first);
    if (close.size() > kNearMax) close.resize(kNearMax);
    if (g_known.size() > 300) g_known.clear();
    for (auto& [d, a] : close) {
        gb::MindSeen s = Known(a);
        s.hold = st.hold;
        s.metres = d / kUnitsPerMetre;
        s.sees = a->RequestDetectionLevel(player) > 0;
        const auto sit = a->AsActorState()->GetSitSleepState();
        s.sitting = sit != RE::SIT_SLEEP_STATE::kNormal;
        const bool asleep = sit >= RE::SIT_SLEEP_STATE::kWantToSleep;
        const bool busy = std::ranges::any_of(g_doing, [&](const Doing& x) { return x.act.ref == s.ref || x.act.other == s.ref; }) || actions::Busy(a);
        s.free = !busy && !asleep && !a->IsInCombat() && !a->IsHostileToActor(player) && !a->GetCurrentScene() && !a->IsOnMount() && !people::GaveUp(a);
        s.movable = s.free && !s.named && !s.child && !s.sitting && !alife::Marches(a) && !carts::Has(a) && !Wanted(a);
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

void LetGo(Doing& d) {
    if (auto* a = RE::TESForm::LookupByID<RE::Actor>(d.act.ref); a && (d.to || d.held)) actions::Done(a, d.held ? 0 : d.to);
    if (auto* o = RE::TESForm::LookupByID<RE::Actor>(d.act.other); o && d.otherHeld) actions::Done(o, 0);
    d.to = 0;
    d.held = d.otherHeld = false;
}

// He stands there and says it (Walk is over, or there was none).
void Talk(Doing& d, RE::Actor* a) {
    auto* player = RE::PlayerCharacter::GetSingleton();
    RE::TESObjectREFR* at = d.act.kind == gb::MindActKind::Visit ? static_cast<RE::TESObjectREFR*>(Get(d.act.other)) : d.act.atPlayer ? player : nullptr;
    LookAt(a, at);
    Speak(a, d.act.who, d.act.line);
    Gesture(a, d.act.gesture);
    if (d.act.gold > 0) {
        S().game->giveGold(d.act.gold);
        ui::Notice("favor", std::format("{} gives you {} septims.", d.act.who, d.act.gold));
    }
    if (d.act.kind == gb::MindActKind::Visit) {
        if (auto* o = Get(d.act.other)) LookAt(o, a);
        d.step = Doing::Step::Reply;
        d.until = Seconds() + kReplyAfter;
        return;
    }
    d.step = Doing::Step::End;
    d.until = Seconds() + kLinger;
}

void Begin(gb::MindAct act) {
    auto* a = Get(act.ref);
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (!a) return;
    spdlog::info("minds: {} ({:08X}) {}{}{}", act.who, act.ref, act.kind == gb::MindActKind::Speak ? "speaks" : act.kind == gb::MindActKind::Approach ? "comes over"
                 : act.kind == gb::MindActKind::Visit ? "goes to talk with " + act.otherWho : act.kind == gb::MindActKind::BackAway ? "keeps away" : "runs",
                 act.gesture.empty() ? "" : ", " + act.gesture, act.line.empty() ? "" : ": " + act.line);
    Doing d;
    d.act = std::move(act);
    RE::TESObjectREFR* to = nullptr;
    const bool room = std::ranges::count_if(g_doing, [](const Doing& x) { return x.to || x.held; }) < static_cast<std::ptrdiff_t>(kWalkersMax);
    using K = gb::MindActKind;
    if (room && Standing(a)) {
        if (d.act.kind == K::Approach) to = player;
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
    if (to && a->GetPosition().GetDistance(player->GetPosition()) > kThere && actions::Send(a, to, false)) {
        d.to = to->GetFormID();
        d.until = Seconds() + kWalkLimit;
        g_doing.push_back(std::move(d));
        return;
    }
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
    std::erase_if(g_doing, [&](Doing& d) {
        auto* a = Get(d.act.ref);
        if (!a || a->IsInCombat() || (d.act.other && !Get(d.act.other))) {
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
            d.until = now + kLinger;
            return false;
        default:
            if (now < d.until) {
                auto* to = d.to ? RE::TESForm::LookupByID<RE::TESObjectREFR>(d.to) : nullptr;
                if (!to || a->GetPosition().GetDistance(to->GetPosition()) > kThere) return false;
            }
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
    std::ifstream in("Data/SKSE/Plugins/Grudgeborn/Grudgeborn.ini");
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
        else if (k == "fChatter") r.chatter = std::clamp(static_cast<float>(std::atof(v.c_str())), 0.05f, 10.0f);
    }
    spdlog::info("ini: Minds {}, greetings {}, behaviour {}, names {}, gossip {}, chatter {}", r.enabled, r.greetings, r.behaviour, r.names, r.gossip, r.chatter);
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
}

void Save(SKSE::SerializationInterface* s) {
    std::vector<std::pair<RE::FormID, RE::FormID>> sent = g_left;
    for (const auto& d : g_doing) {
        if (d.to || d.held) sent.push_back({ d.act.ref, d.held ? 0 : d.to });
        if (d.otherHeld) sent.push_back({ d.act.other, 0 });
    }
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
