// The player's jobs in the journal (docs/DESIGN.md "Jobs in the journal"; the rules are in the core: world_jobs.cpp,
// World::jobJournal). jobs.cpp offers the jobs and watches what finishes them; this file keeps the journal in step.
//
//   * Grudgeborn.esp carries a pool of journal quests, GB_Job00..07 (data/plugin/job_quests.json), each with a Place, a
//     Target and a Giver alias, two objectives (10: the job, aimed at Place and Target; 20: bring back what was found,
//     aimed at Giver) and a deadline global GB_JobNNUntil. The sim gives every active job a slot (JobView::slot, saved
//     with the job); the quest in that slot shows it, so several jobs at once each have their own entry.
//   * The quest's name and the objectives' text are set from the job (TESFullName / BGSQuestObjective::displayText; both
//     revert to the plugin's text on every load, so they are set again on every pass). Target takes the person the job is
//     about (a mark, a recipient, the man to escort) once the game has him; Place takes the map marker of the camp or
//     place it is at, else (an escort's destination, or a mark not yet met) the marker of the hold's town.
//   * Stages and objectives go through the game's own Quest natives (SetCurrentStageID, SetObjectiveDisplayed,
//     SetObjectiveCompleted / Failed, Stop) sent to the Papyrus VM, as intel.cpp does for leads. Stage 10 opens the job;
//     20 the item is found (objective 10 done, 20 shown); 100 done (complete); 200 failed, its deadline missed or the
//     man in the player's keeping dead (fail); 210 it came to nothing (fail).
//
// Everything runs on the main thread (the ticker's SKSE task).
#include "state.h"

#include "gb/calendar.h"
#include "plugin_forms.h"

namespace grudge::job_journal {
namespace {

constexpr int kStageOpen = 10, kStageFound = 20, kObjective = 10, kReturn = 20;
constexpr std::uint32_t kPlace = forms::GB_Job00_Place, kTarget = forms::GB_Job00_Target, kGiver = forms::GB_Job00_Giver;

constexpr std::array<std::uint32_t, 8> kQuests{ forms::GB_Job00, forms::GB_Job01, forms::GB_Job02, forms::GB_Job03,
                                                forms::GB_Job04, forms::GB_Job05, forms::GB_Job06, forms::GB_Job07 };
constexpr std::array<std::uint32_t, 8> kGlobals{ forms::GB_Job00Until, forms::GB_Job01Until, forms::GB_Job02Until, forms::GB_Job03Until,
                                                 forms::GB_Job04Until, forms::GB_Job05Until, forms::GB_Job06Until, forms::GB_Job07Until };

int StageOf(gb::JobState s) {
    switch (s) {
    case gb::JobState::Done: return 100;
    case gb::JobState::Failed: return 200;
    default: return 210;  // Expired, Betrayed: someone else got there first, or the one it was for is gone
    }
}

// What the journal of one slot shows. Not saved: the quests' own state is in the save, and the first pass after a load
// takes it as it finds it.
struct Slot {
    gb::JobId job = 0;
    bool adopted = false;      // first look since the load: take the quest as it is
    bool startAsked = false;   // Start() called, waiting for it to run
    bool shown = false;        // stage 10 and objective 10 sent
    bool found = false;        // stage 20 and objective 20 sent (the item to bring back is found)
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

RE::BGSQuestObjective* ObjectiveOf(RE::TESQuest* q, int index) {
    for (auto* o : q->objectives)
        if (o && o->index == index) return o;
    return nullptr;
}

RE::BGSRefAlias* AliasOf(RE::TESQuest* q, std::uint32_t id) {
    for (auto* base : q->aliases)
        if (base && base->aliasID == id && base->GetVMTypeID() == RE::BGSRefAlias::VMTYPEID) return static_cast<RE::BGSRefAlias*>(base);
    return nullptr;
}

// ---- natives through the VM (the quests and aliases have no scripts: the plain object is bound on first use) ----------

bool Call(RE::VMTypeID type, const void* form, const char* cls, const char* fn, RE::BSScript::IFunctionArguments* raw) {
    std::unique_ptr<RE::BSScript::IFunctionArguments> args{ raw };
    auto* vm = RE::BSScript::Internal::VirtualMachine::GetSingleton();
    auto* policy = vm ? vm->GetObjectHandlePolicy() : nullptr;
    auto* bind = vm ? vm->GetObjectBindPolicy() : nullptr;
    if (!form || !policy || !bind) return false;
    const RE::VMHandle h = policy->GetHandleForObject(type, form);
    if (h == policy->EmptyHandle()) return false;
    RE::BSTSmartPointer<RE::BSScript::Object> obj;
    if (!vm->FindBoundObject(h, cls, obj) || !obj) {
        if (!vm->CreateObject2(cls, obj) || !obj) return false;
        bind->BindObject(obj, h);
    }
    RE::BSTSmartPointer<RE::BSScript::IStackCallbackFunctor> none;
    const bool ok = vm->DispatchMethodCall(h, cls, fn, args.get(), none);
    if (!ok) spdlog::warn("jobs: {}.{} not sent", cls, fn);
    return ok;
}

bool QuestCall(RE::TESQuest* q, const char* fn, RE::BSScript::IFunctionArguments* args) { return Call(static_cast<RE::VMTypeID>(RE::TESQuest::FORMTYPE), q, "Quest", fn, args); }
void SetStage(RE::TESQuest* q, int stage) { QuestCall(q, "SetCurrentStageID", RE::MakeFunctionArguments(static_cast<std::int32_t>(stage))); }
void ShowObjective(RE::TESQuest* q, int o) { QuestCall(q, "SetObjectiveDisplayed", RE::MakeFunctionArguments(static_cast<std::int32_t>(o), true, false)); }
void CompleteObjective(RE::TESQuest* q, int o) { QuestCall(q, "SetObjectiveCompleted", RE::MakeFunctionArguments(static_cast<std::int32_t>(o), true)); }
void FailObjective(RE::TESQuest* q, int o) { QuestCall(q, "SetObjectiveFailed", RE::MakeFunctionArguments(static_cast<std::int32_t>(o), true)); }
void StopQuest(RE::TESQuest* q) { QuestCall(q, "Stop", RE::MakeFunctionArguments()); }
void ClearAlias(RE::BGSRefAlias* a) { Call(RE::BGSRefAlias::VMTYPEID, a, "ReferenceAlias", "Clear", RE::MakeFunctionArguments()); }

// ---- places --------------------------------------------------------------------------------------------------------

std::unordered_map<std::string, RE::BGSLocation*> g_locCache;

RE::BGSLocation* LocationOf(const std::string& form) {  // "Plugin.esm:01916F" (camps, towns) or "Plugin.esm|01916F" (places)
    if (form.empty()) return nullptr;
    if (auto it = g_locCache.find(form); it != g_locCache.end()) return it->second;
    RE::BGSLocation* loc = nullptr;
    const auto sep = form.find_last_of("|:");
    if (auto* dh = RE::TESDataHandler::GetSingleton(); dh && sep != std::string::npos) {
        const auto id = static_cast<RE::FormID>(std::strtoul(form.c_str() + sep + 1, nullptr, 16));
        if (id) loc = dh->LookupForm<RE::BGSLocation>(id, form.substr(0, sep));
    }
    if (!loc) spdlog::warn("jobs: location {} not found (no journal marker for it)", form);
    g_locCache[form] = loc;
    return loc;
}

RE::TESObjectREFR* MarkerOf(RE::BGSLocation* loc) {
    for (auto* l = loc; l; l = l->parentLoc)
        if (auto ref = l->worldLocMarker.get()) return ref.get();
    return nullptr;
}

RE::Actor* ActorOf(std::uint32_t ref) { return ref ? RE::TESForm::LookupByID<RE::Actor>(ref) : nullptr; }

double DaysPassedAt(std::int64_t worldHour) { return static_cast<double>(worldHour - gb::fromSkyrimHours(0)) / 24.0; }

// ---- one slot ------------------------------------------------------------------------------------------------------

void Fill(RE::TESQuest* q, std::uint32_t id, RE::TESObjectREFR* want) {
    auto* a = AliasOf(q, id);
    if (!a) return;
    if (want && a->GetReference() != want) a->ForceRefTo(want);
    else if (!want && a->GetReference()) ClearAlias(a);
}

// Name, objective texts, aliases and the deadline: idempotent, every pass (the text reverts on load).
void Dress(std::size_t i, RE::TESQuest* q, const gb::JobView& v) {
    if (q->fullName != v.title.c_str()) q->fullName = v.title.c_str();
    if (auto* o = ObjectiveOf(q, kObjective); o && o->displayText != v.objectiveText.c_str()) o->displayText = v.objectiveText.c_str();
    if (auto* o = ObjectiveOf(q, kReturn); o && !v.returnText.empty() && o->displayText != v.returnText.c_str()) o->displayText = v.returnText.c_str();
    if (auto* g = GlobalOf(i)) g->value = v.deadline ? static_cast<float>(DaysPassedAt(v.deadline)) : 0.0f;
    if (!quests::Running(q) || v.state != gb::JobState::Active) return;
    RE::Actor* mark = ActorOf(v.markRef);
    RE::TESObjectREFR* place = MarkerOf(LocationOf(v.placeForm));
    // The town only when there is nothing better to point at: the man himself, or the place the job is at. An escort's
    // destination is always the town, beside the man walking with the player.
    const bool escort = v.objective == gb::JobObjective::Escort;
    if (!place && v.objective == gb::JobObjective::Hunt) place = jobfield::HuntMark(v.id);
    if (!place && !mark && v.mark != gb::kNoPerson) place = street::HideoutOf(v.mark);
    if (!place && (escort || !mark)) place = MarkerOf(LocationOf(v.townForm));
    auto* captive = jobfield::CaptiveMark(v.id);  // nothing left but to find him: to him, not to the door
    Fill(q, kPlace, captive ? nullptr : place);
    Fill(q, kTarget, captive ? captive : mark);
    RE::TESObjectREFR* giver = v.stage == 1 ? ActorOf(v.giverRef) : nullptr;
    if (v.stage == 1 && !giver) giver = MarkerOf(LocationOf(v.townForm));  // indoors or far off: his town
    Fill(q, kGiver, giver);
}

void Sync(std::size_t i, const gb::JobView* v) {
    Slot& sl = g_slots[i];
    auto* q = QuestOf(i);
    if (!q) return;
    if (!v) {  // the slot is free: whatever it showed stays in the journal until a new job takes it
        if (sl.job && sl.shown && !sl.ended && quests::Running(q)) {  // taken out of the quest log by the player, the job not over
            q->Stop();
            q->Reset();
            spdlog::info("jobs: job {} is out of the journal", sl.job);
        }
        sl = Slot{ .adopted = true };
        return;
    }
    const bool active = v->state == gb::JobState::Active;
    if (!sl.adopted) {  // just loaded: the save already holds the quest as it was
        sl = Slot{ .job = v->id, .adopted = true };
        sl.shown = quests::Step(q, ObjectiveOf(q, kObjective), kStageOpen) == gb::JournalStep::Shown || q->IsCompleted();
        sl.startAsked = quests::Running(q);
        sl.found = sl.shown && q->GetCurrentStageID() >= kStageFound;
        sl.ended = !active && (q->IsCompleted() || q->data.flags.any(RE::QuestFlag::kFailed) || !quests::Running(q));
    }
    if (sl.job != v->id) {  // a new job takes the slot: clear the old one out of the journal first
        q->Stop();
        q->Reset();
        sl = Slot{ .job = v->id, .adopted = true };
    }
    Dress(i, q, *v);
    if (active) {
        if (!quests::Running(q)) {
            if (!sl.startAsked || ++sl.waits > 20) {  // ~40 s without starting: ask again
                sl.startAsked = true;
                sl.waits = 0;
                if (!q->Start()) spdlog::warn("jobs: journal quest for {} did not start", v->title);
            }
            return;
        }
        if (!sl.shown) {  // sent until the quest itself says it shows
            const auto* first = ObjectiveOf(q, kObjective);
            if (quests::Step(q, first, kStageOpen) != gb::JournalStep::Shown) {
                if (q->currentStage < kStageOpen) SetStage(q, kStageOpen);
                ShowObjective(q, kObjective);
                if (++sl.asks == quests::kAskAgain) spdlog::warn("jobs: job {} still not in the journal ({}): {}", v->id, v->title, quests::Told(q, first));
                return;
            }
            sl.shown = true;
            spdlog::info("jobs: job {} in the journal ({}; {}): {}", v->id, v->title, quests::Told(q, first), v->objectiveText);
        }
        if (v->stage == 1 && !sl.found) {
            CompleteObjective(q, kObjective);
            SetStage(q, kStageFound);
            ShowObjective(q, kReturn);
            sl.found = true;
        }
        return;
    }
    if (sl.ended) return;
    sl.ended = true;
    if (!sl.shown) return;  // ended before it ever reached the journal
    if (!quests::Running(q)) q->Start();  // stopped meanwhile: the stage needs it running
    const int objective = sl.found ? kReturn : kObjective;
    if (v->state == gb::JobState::Done) CompleteObjective(q, objective);
    else FailObjective(q, objective);
    SetStage(q, StageOf(v->state));
    StopQuest(q);
    spdlog::info("jobs: job {} ends in the journal ({})", v->id, gb::toString(v->state));
}

}  // namespace

void Reset() {
    g_slots = {};
    g_poll = 0;
}

void Tick() {
    auto& s = S();
    if (!s.sim || !s.data.jobs.loaded || ++g_poll < 4) return;  // every 2 s
    g_poll = 0;
    if (!QuestOf(0)) {
        if (!g_missingWarned) spdlog::warn("jobs: Grudgeborn.esp (GB_Job quests) not loaded: jobs stay out of the journal");
        g_missingWarned = true;
        return;
    }
    const auto views = s.sim->jobJournal();
    std::array<const gb::JobView*, kQuests.size()> bySlot{};
    for (const auto& v : views)
        if (v.slot >= 0 && static_cast<std::size_t>(v.slot) < bySlot.size()) bySlot[static_cast<std::size_t>(v.slot)] = &v;
    for (std::size_t i = 0; i < bySlot.size(); ++i) Sync(i, bySlot[i]);
}

}  // namespace grudge::job_journal
