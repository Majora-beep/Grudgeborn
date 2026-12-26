// The player's story (gb/story.h; docs/DESIGN.md, "The player's story"): every few seconds, which rules of
// data/player_story.json hold in the game right now, the misc stats it counts, and the game's own date.
#include "state.h"

#include "gb/calendar.h"

namespace grudge::story {
namespace {

bool g_catchUp = true;  // the first look after a load: what is done then gets no date of its own

std::mutex g_statsMx;
std::map<std::string, int> g_stats;  // Game.QueryStat's answers (they come back on the VM's thread)
bool g_asked = false;

class StatAnswer final : public RE::BSScript::IStackCallbackFunctor {
public:
    explicit StatAnswer(std::string name) : name_(std::move(name)) {}
    void operator()(RE::BSScript::Variable result) override {
        if (!result.IsInt()) return;
        std::lock_guard lock(g_statsMx);
        g_stats[name_] = result.GetSInt();
    }
    void SetObject(const RE::BSTSmartPointer<RE::BSScript::Object>&) override {}

private:
    std::string name_;
};

void AskStats() {
    auto* vm = RE::BSScript::Internal::VirtualMachine::GetSingleton();
    if (!vm) return;
    std::set<std::string> names;
    for (const auto& st : S().data.story.stats) names.insert(st.stat);
    for (const auto& name : names) {
        std::unique_ptr<RE::BSScript::IFunctionArguments> args{ RE::MakeFunctionArguments(RE::BSFixedString(name)) };
        RE::BSTSmartPointer<RE::BSScript::IStackCallbackFunctor> cb{ new StatAnswer(name) };
        vm->DispatchStaticCall("Game", "QueryStat", args.get(), cb);
    }
}

// Words of power unlocked (Game.IsWordUnlocked, answered on the VM's thread): a word once unlocked stays so.
std::set<RE::FormID> g_words;

class WordAnswer final : public RE::BSScript::IStackCallbackFunctor {
public:
    explicit WordAnswer(RE::FormID word) : word_(word) {}
    void operator()(RE::BSScript::Variable result) override {
        if (!result.IsBool() || !result.GetBool()) return;
        std::lock_guard lock(g_statsMx);
        g_words.insert(word_);
    }
    void SetObject(const RE::BSTSmartPointer<RE::BSScript::Object>&) override {}

private:
    RE::FormID word_;
};

bool AllWords(const gb::StoryRule& r) {
    auto* dh = RE::TESDataHandler::GetSingleton();
    auto* vm = RE::BSScript::Internal::VirtualMachine::GetSingleton();
    if (!dh || !vm) return false;
    int asked = 0;
    bool all = true;
    for (const auto local : r.words) {
        auto* w = dh->LookupForm<RE::TESWordOfPower>(local, r.plugin);
        if (!w) return false;
        {
            std::lock_guard lock(g_statsMx);
            if (g_words.contains(w->GetFormID())) continue;
        }
        all = false;
        if (++asked > 12) break;  // the rest once these are known
        std::unique_ptr<RE::BSScript::IFunctionArguments> args{ RE::MakeFunctionArguments(std::move(w)) };
        RE::BSTSmartPointer<RE::BSScript::IStackCallbackFunctor> cb{ new WordAnswer(w->GetFormID()) };
        vm->DispatchStaticCall("Game", "IsWordUnlocked", args.get(), cb);
    }
    return all;
}

bool Said(const gb::StoryRule& r) {
    auto* dh = RE::TESDataHandler::GetSingleton();
    return dh && std::ranges::any_of(r.said, [&](std::uint32_t local) {
        auto* i = dh->LookupForm<RE::TESTopicInfo>(local, r.plugin);
        return i && i->saidOnce;
    });
}

bool Loaded(const std::string& plugin) {
    auto* dh = RE::TESDataHandler::GetSingleton();
    return dh && (dh->LookupLoadedModByName(plugin) || dh->LookupLoadedLightModByName(plugin));
}

// GetStageDone, the way a condition asks it: true for a stage the quest ever ran, even one it has since passed or a
// quest that stopped there (the current stage alone misses stages a quest set on the way, and branches it did not take).
bool StageDone(RE::TESQuest* q, int stage) {
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (!q || !player) return false;
    RE::TESConditionItem cond;
    cond.data.functionData.function = RE::FUNCTION_DATA::FunctionID::kGetStageDone;
    cond.data.functionData.params[0] = q;
    cond.data.functionData.params[1] = reinterpret_cast<void*>(static_cast<std::intptr_t>(stage));
    cond.data.comparisonValue.f = 1.0f;
    cond.data.flags.opCode = RE::CONDITION_ITEM_DATA::OpCode::kEqualTo;
    cond.data.object = RE::CONDITIONITEMOBJECT::kSelf;
    RE::ConditionCheckParams params(player, nullptr);
    return cond.IsTrue(params);
}

bool ObjectiveShown(RE::TESQuest* q, int index) {
    if (!q) return false;
    for (auto* o : q->objectives) {
        if (!o || o->index != index) continue;
        const auto st = o->state.get();
        return st != RE::QUEST_OBJECTIVE_STATE::kDormant && st != RE::QUEST_OBJECTIVE_STATE::kFailed &&
               st != RE::QUEST_OBJECTIVE_STATE::kFailedDisplayed;
    }
    return false;
}

// A house is the player's once its cell is owned by PlayerFaction (HousePurchaseScript: SetFactionOwner) or the player.
bool Owned(const gb::StoryRule& r) {
    auto* dh = RE::TESDataHandler::GetSingleton();
    auto* cell = dh ? dh->LookupForm<RE::TESObjectCELL>(r.cellForm, r.plugin) : nullptr;
    if (!cell) return false;
    auto* owner = cell->GetOwner();
    if (!owner) return false;
    return owner->GetFormID() == 0x000DB1 /* PlayerFaction */ || owner->GetFormID() == 0x000007 /* Player */;
}

bool Holds(const gb::StoryRule& r) {
    if (!Loaded(r.plugin)) return false;
    if (!r.quest.empty()) {
        auto* q = RE::TESForm::LookupByEditorID<RE::TESQuest>(r.quest);
        if (!q) return false;
        if (r.objective >= 0) return ObjectiveShown(q, r.objective);
        return std::ranges::any_of(r.stages, [&](int st) { return StageDone(q, st); });
    }
    if (!r.global.empty()) {
        auto* g = RE::TESForm::LookupByEditorID<RE::TESGlobal>(r.global);
        return g && g->value == r.value;
    }
    if (r.deadRef) {
        auto* dh = RE::TESDataHandler::GetSingleton();
        auto* a = dh ? dh->LookupForm<RE::Actor>(r.deadRef, r.plugin) : nullptr;
        return a && a->IsDead();
    }
    if (r.cellForm) return Owned(r);
    if (!r.words.empty()) return AllWords(r);
    if (!r.said.empty()) return Said(r);
    return false;
}

// The game's own date, from its calendar globals (GameYear, GameMonth 0-based, GameDay, GameHour): what the wait menu shows.
std::int64_t GameHourNow() {
    auto* cal = RE::Calendar::GetSingleton();
    if (!cal || !cal->gameYear || !cal->gameMonth || !cal->gameDay || !cal->gameHour)
        return gb::fromSkyrimHours(cal ? cal->GetHoursPassed() : 0.0f);
    return gb::hourOf(static_cast<int>(cal->gameYear->value), static_cast<int>(cal->gameMonth->value), static_cast<int>(cal->gameDay->value),
                      static_cast<int>(cal->gameHour->value));
}

}  // namespace

void Reset() {
    g_catchUp = true;
    g_asked = false;
    std::lock_guard lock(g_statsMx);
    g_stats.clear();
    g_words.clear();
}

void Poll() {
    auto& s = S();
    if (!s.sim) return;
    // The game's own officers (Skjor, Kodlak, Astrid...): dead in the game is dead in the sim, whoever killed them and
    // whenever (a quest's scripted death, or before the mod was installed).
    for (const auto& lr : s.sim->loreRefs()) {
        if (!Loaded(lr.plugin)) continue;
        auto* dh = RE::TESDataHandler::GetSingleton();
        auto* a = dh ? dh->LookupForm<RE::Actor>(lr.ref, lr.plugin) : nullptr;
        if (a && a->IsDead()) s.sim->loreDead(lr.person);
    }
    // With the story off the rules are still looked at when some are Skyrim's history (the World tab's banners): all of
    // them, since a history line may require another ("cw_whiterun_legion" needs "cw_legion"). The stats are the story's.
    const bool story = s.settings.playerStory;
    if (!story && std::ranges::none_of(s.data.story.rules, [](const gb::StoryRule& x) { return x.history(); })) return;
    gb::StoryReport r;
    for (const auto& rule : s.data.story.rules)
        if (Holds(rule)) r.done.push_back(rule.key);
    if (story) {
        {
            std::lock_guard lock(g_statsMx);
            r.stats = g_stats;
        }
        if (!s.data.story.stats.empty()) AskStats();  // answers arrive for the next poll
    }
    g_asked = true;
    r.hour = GameHourNow();
    r.catchUp = g_catchUp;
    g_catchUp = false;
    s.sim->storyReport(r);
}

}  // namespace grudge::story
