// Interrogation leads in the journal (docs/DESIGN.md "Interrogation and leads"; the rules are in the core:
// world_intel.cpp, rules_intel.h). The interrogation itself is a choice in mercy.cpp's box; this file keeps the
// journal in step with the sim's leads.
//
//   * Grudgeborn.esp carries a pool of journal quests, GB_Lead00..07 (data/plugin/intel_quests.json), each with a Place
//     and a Target alias, one objective (10) aimed at both, and a deadline global GB_LeadNNUntil. The sim gives every
//     lead a slot (LeadView::slot); the quest in that slot shows it.
//   * The quest's name and the objective's text are set from the lead (TESFullName / BGSQuestObjective::displayText;
//     both revert to the plugin's text on every load, so they are set again on every pass). The Place alias takes the
//     place's map marker (BGSLocation::worldLocMarker, from its parents if it has none); the Target alias the person
//     when the lead is a man to find rather than a place.
//   * Stages and objectives go through the game's own Quest natives (SetCurrentStageID, SetObjectiveDisplayed,
//     SetObjectiveCompleted / Failed, Stop), sent to the Papyrus VM: the quests have no scripts, so the plain "Quest"
//     object is bound to the quest on first use, as the VM itself does when a form is passed to Papyrus. Stage 10 opens
//     the lead; 100 is foiled (complete), 200 missed, 210 a lie, 220 a trap, 230 moved, 240 fell through (failed).
//   * When the player is inside the lead's place (or near the man) during its window, the sim is told
//     (Simulation::leadReached): it sends the men there, or springs the trap.
//
// Everything runs on the main thread (the ticker's SKSE task).
#include "state.h"

#include "gb/calendar.h"
#include "plugin_forms.h"

namespace grudge::intel {
namespace {

constexpr int kStageOpen = 10, kObjective = 10;
constexpr float kNearTargetUnits = 3000.0f;  // ~40 m from the man the lead names: reached

constexpr std::array<std::uint32_t, 8> kQuests{ forms::GB_Lead00, forms::GB_Lead01, forms::GB_Lead02, forms::GB_Lead03,
                                                forms::GB_Lead04, forms::GB_Lead05, forms::GB_Lead06, forms::GB_Lead07 };
constexpr std::array<std::uint32_t, 8> kGlobals{ forms::GB_Lead00Until, forms::GB_Lead01Until, forms::GB_Lead02Until, forms::GB_Lead03Until,
                                                 forms::GB_Lead04Until, forms::GB_Lead05Until, forms::GB_Lead06Until, forms::GB_Lead07Until };

int StageOf(gb::LeadState s) {
    switch (s) {
    case gb::LeadState::Foiled: return 100;
    case gb::LeadState::Missed: return 200;
    case gb::LeadState::Empty: return 210;
    case gb::LeadState::Ambushed: return 220;
    case gb::LeadState::Moved: return 230;
    case gb::LeadState::Void: return 240;
    default: return kStageOpen;
    }
}

// What the journal of one slot shows. Not saved: the quests' own state is in the save, and the first pass after a load
// takes it as it finds it (Adopt).
struct Slot {
    gb::LeadId lead = 0;
    bool adopted = false;      // first look since the load: take the quest as it is
    bool startAsked = false;   // Start() called, waiting for it to run
    bool shown = false;        // stage 10 and the objective sent
    bool ended = false;        // the outcome sent
    int waits = 0;             // passes spent waiting for the quest to start
    int asks = 0;              // passes since stage and objective were sent, and the quest still doesn't show them
};
std::array<Slot, kQuests.size()> g_slots;
int g_poll = 0;
bool g_missingWarned = false;

RE::TESQuest* QuestOf(std::size_t i) {
    auto* dh = RE::TESDataHandler::GetSingleton();
    return dh ? dh->LookupForm<RE::TESQuest>(kQuests[i], forms::kPlugin) : nullptr;
}

RE::TESGlobal* GlobalOf(std::size_t i) {
    auto* dh = RE::TESDataHandler::GetSingleton();
    return dh ? dh->LookupForm<RE::TESGlobal>(kGlobals[i], forms::kPlugin) : nullptr;
}

RE::BGSQuestObjective* ObjectiveOf(RE::TESQuest* q) {
    for (auto* o : q->objectives)
        if (o && o->index == kObjective) return o;
    return nullptr;
}

// ---- Quest natives through the VM ----------------------------------------------------------------------------------

bool QuestCall(RE::TESQuest* q, const char* fn, RE::BSScript::IFunctionArguments* raw) {
    std::unique_ptr<RE::BSScript::IFunctionArguments> args{ raw };
    auto* vm = RE::BSScript::Internal::VirtualMachine::GetSingleton();
    auto* policy = vm ? vm->GetObjectHandlePolicy() : nullptr;
    auto* bind = vm ? vm->GetObjectBindPolicy() : nullptr;
    if (!q || !policy || !bind) return false;
    const RE::VMHandle h = policy->GetHandleForObject(RE::TESQuest::FORMTYPE, q);
    if (h == policy->EmptyHandle()) return false;
    RE::BSTSmartPointer<RE::BSScript::Object> obj;
    if (!vm->FindBoundObject(h, "Quest", obj) || !obj) {  // no script on our quests: bind the plain Quest object
        if (!vm->CreateObject2("Quest", obj) || !obj) return false;
        bind->BindObject(obj, h);
    }
    RE::BSTSmartPointer<RE::BSScript::IStackCallbackFunctor> none;
    const bool ok = vm->DispatchMethodCall(h, "Quest", fn, args.get(), none);
    if (!ok) spdlog::warn("intel: Quest.{} on {:08X} not sent", fn, q->GetFormID());
    return ok;
}

void SetStage(RE::TESQuest* q, int stage) { QuestCall(q, "SetCurrentStageID", RE::MakeFunctionArguments(static_cast<std::int32_t>(stage))); }
void ShowObjective(RE::TESQuest* q) { QuestCall(q, "SetObjectiveDisplayed", RE::MakeFunctionArguments(static_cast<std::int32_t>(kObjective), true, false)); }
void CompleteObjective(RE::TESQuest* q) { QuestCall(q, "SetObjectiveCompleted", RE::MakeFunctionArguments(static_cast<std::int32_t>(kObjective), true)); }
void FailObjective(RE::TESQuest* q) { QuestCall(q, "SetObjectiveFailed", RE::MakeFunctionArguments(static_cast<std::int32_t>(kObjective), true)); }
void StopQuest(RE::TESQuest* q) { QuestCall(q, "Stop", RE::MakeFunctionArguments()); }

// ---- places --------------------------------------------------------------------------------------------------------

std::unordered_map<std::string, RE::BGSLocation*> g_locCache;

RE::BGSLocation* LocationOf(const gb::LeadView& v) {
    const std::string& key = v.form.empty() ? v.location : v.form;
    if (key.empty()) return nullptr;
    if (auto it = g_locCache.find(key); it != g_locCache.end()) return it->second;
    RE::BGSLocation* loc = nullptr;
    if (!v.form.empty()) {  // "Plugin.esm|FormID" (jobs) or "Plugin.esm:FormID" (camps)
        const auto sep = v.form.find_last_of("|:");
        auto* dh = RE::TESDataHandler::GetSingleton();
        if (sep != std::string::npos && dh) {
            const auto id = static_cast<RE::FormID>(std::strtoul(v.form.c_str() + sep + 1, nullptr, 16));
            loc = dh->LookupForm<RE::BGSLocation>(id, v.form.substr(0, sep));
        }
    }
    if (!loc && !v.location.empty()) loc = RE::TESForm::LookupByEditorID<RE::BGSLocation>(v.location);
    if (!loc) spdlog::warn("intel: lead {} - location {} / {} not found", v.id, v.location, v.form);
    g_locCache[key] = loc;
    return loc;
}

bool Within(RE::BGSLocation* inner, RE::BGSLocation* outer) {
    for (auto* l = inner; l; l = l->parentLoc)
        if (l == outer) return true;
    return false;
}

RE::TESObjectREFR* MarkerOf(RE::BGSLocation* loc) {
    for (auto* l = loc; l; l = l->parentLoc)
        if (auto ref = l->worldLocMarker.get()) return ref.get();
    return nullptr;
}

RE::Actor* TargetOf(const gb::LeadView& v) { return v.targetRef ? RE::TESForm::LookupByID<RE::Actor>(v.targetRef) : nullptr; }

double DaysPassedAt(std::int64_t worldHour) { return static_cast<double>(worldHour - gb::fromSkyrimHours(0)) / 24.0; }

// ---- one slot ------------------------------------------------------------------------------------------------------

std::string NameFor(const gb::LeadView& v) { return v.title.empty() ? std::string("A lead") : v.title; }
std::string TextFor(const gb::LeadView& v) {
    if (v.state != gb::LeadState::Active && !v.outcome.empty()) return v.objective + " " + v.outcome;
    return v.objective;
}

// Name, objective text, aliases and the deadline: idempotent, every pass (the text reverts on load).
void Dress(std::size_t i, RE::TESQuest* q, const gb::LeadView& v) {
    const std::string name = NameFor(v), text = TextFor(v);
    if (q->fullName != name.c_str()) q->fullName = name.c_str();
    if (auto* o = ObjectiveOf(q); o && o->displayText != text.c_str()) o->displayText = text.c_str();
    if (auto* g = GlobalOf(i)) g->value = static_cast<float>(DaysPassedAt(v.until));
    if (!quests::Running(q) || v.state != gb::LeadState::Active) return;
    for (auto* base : q->aliases) {
        auto* a = base && base->GetVMTypeID() == RE::BGSRefAlias::VMTYPEID ? static_cast<RE::BGSRefAlias*>(base) : nullptr;
        if (!a) continue;
        RE::TESObjectREFR* want = nullptr;
        if (a->aliasID == 0) want = v.targetRef ? nullptr : MarkerOf(LocationOf(v));
        else if (a->aliasID == 1) want = TargetOf(v);
        if (want && a->GetReference() != want) a->ForceRefTo(want);
    }
}

void Notice(const std::string& text) {
    RE::SendHUDMessage::ShowHUDMessage(text.c_str());
    spdlog::info("intel: {}", text);
}

void Sync(std::size_t i, const gb::LeadView* v) {
    Slot& sl = g_slots[i];
    auto* q = QuestOf(i);
    if (!q) return;
    if (!v) {  // the slot is free: whatever it showed stays in the journal until a new lead takes it
        sl = Slot{ .adopted = true };
        return;
    }
    const bool active = v->state == gb::LeadState::Active;
    if (!sl.adopted) {  // just loaded: the save already holds the quest as it was
        sl = Slot{ .lead = v->id, .adopted = true };
        sl.shown = quests::Step(q, ObjectiveOf(q), kStageOpen) == gb::JournalStep::Shown || q->IsCompleted();
        sl.startAsked = quests::Running(q);
        sl.ended = !active && (q->IsCompleted() || q->data.flags.any(RE::QuestFlag::kFailed) || !quests::Running(q));
    }
    if (sl.lead != v->id) {  // a new lead takes the slot: clear the old one out of the journal first
        q->Stop();
        q->Reset();
        sl = Slot{ .lead = v->id, .adopted = true };
    }
    Dress(i, q, *v);
    if (active) {
        if (!quests::Running(q)) {
            if (!sl.startAsked || ++sl.waits > 20) {  // ~40 s without starting: ask again
                sl.startAsked = true;
                sl.waits = 0;
                if (!q->Start()) spdlog::warn("intel: {} did not start", NameFor(*v));
            }
            return;
        }
        if (!sl.shown) {  // sent until the quest itself says it shows
            const auto* first = ObjectiveOf(q);
            if (quests::Step(q, first, kStageOpen) != gb::JournalStep::Shown) {
                if (q->currentStage < kStageOpen) SetStage(q, kStageOpen);
                ShowObjective(q);
                if (++sl.asks == quests::kAskAgain) spdlog::warn("intel: {} still not in the journal: {}", NameFor(*v), quests::Told(q, first));
                return;
            }
            sl.shown = true;
            Notice(v->deadline.empty() ? std::format("New lead: {}.", NameFor(*v)) : std::format("New lead: {}, {}.", NameFor(*v), v->deadline));
        }
        return;
    }
    if (sl.ended) return;
    sl.ended = true;
    if (!sl.shown) return;  // ended before it ever reached the journal
    if (!quests::Running(q)) q->Start();  // stopped meanwhile: the stage needs it running
    if (v->state == gb::LeadState::Foiled) CompleteObjective(q);
    else FailObjective(q);
    SetStage(q, StageOf(v->state));
    StopQuest(q);
    Notice(v->outcome.empty() ? std::format("{}: {}", NameFor(*v), gb::toString(v->state)) : v->outcome);
}

// The player at the place (or by the man) while the window is open: the sim sends whoever is coming.
void Reach(const std::vector<gb::LeadView>& views, std::int64_t now) {
    auto* player = RE::PlayerCharacter::GetSingleton();
    auto& s = S();
    if (!player || !s.sim) return;
    auto* here = player->GetCurrentLocation();
    for (const auto& v : views) {
        if (v.state != gb::LeadState::Active || v.road || now < v.from || now > v.until) continue;
        bool there = false;
        if (auto* t = TargetOf(v); t && t->Is3DLoaded()) there = t->GetPosition().GetDistance(player->GetPosition()) < kNearTargetUnits;
        if (!there)
            if (auto* loc = LocationOf(v)) there = Within(here, loc);
        if (there) s.sim->leadReached(v.id);
    }
}

}  // namespace

void Reset() {
    g_slots = {};
    g_poll = 0;
}

void Tick(const gb::PlayerState&) {
    auto& s = S();
    if (!s.sim || !s.settings.intel.enabled || ++g_poll < 4) return;  // every 2 s
    g_poll = 0;
    if (!QuestOf(0)) {
        if (!g_missingWarned) spdlog::warn("intel: Grudgeborn.esp (GB_Lead quests) not loaded: leads stay out of the journal");
        g_missingWarned = true;
        return;
    }
    const auto views = s.sim->leads();
    std::array<const gb::LeadView*, kQuests.size()> bySlot{};
    for (const auto& v : views)
        if (v.slot >= 0 && static_cast<std::size_t>(v.slot) < bySlot.size()) bySlot[static_cast<std::size_t>(v.slot)] = &v;
    for (std::size_t i = 0; i < bySlot.size(); ++i) Sync(i, bySlot[i]);
    if (auto* cal = RE::Calendar::GetSingleton()) Reach(views, gb::fromSkyrimHours(cal->GetHoursPassed()));
}

}  // namespace grudge::intel
