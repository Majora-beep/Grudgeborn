// Jobs in the game: the quest gates that open job offers, offers put in front of the player (a message box while the
// member who brings it walks up), the marks and cleared Locations that complete jobs, and paying the player.
// Everything that touches the simulation runs on the main thread (the ticker); the dialogue sink only queues.
#include "state.h"

#include <map>
#include <set>
#include <unordered_set>

namespace grudge::jobs {
namespace {

std::mutex g_watchMutex;
std::unordered_set<RE::FormID> g_watchRefs;          // meet/kill marks: talking to one completes a meet job
std::map<std::string, bool> g_locCleared;            // watched Location editor ID -> cleared when last looked
std::set<std::string> g_gatesSent;                   // "TG02:20" sent this session (the world keeps them anyway)
std::atomic_bool g_boxOpen{ false };
int g_poll = 0;

std::pair<std::string, RE::FormID> SplitForm(const std::string& s) {
    const auto bar = s.find('|');
    if (bar == std::string::npos) return { {}, 0 };
    return { s.substr(0, bar), static_cast<RE::FormID>(std::strtoul(s.c_str() + bar + 1, nullptr, 16)) };
}

template <class T>
T* LookupForm(const std::string& pluginForm) {
    auto [plugin, id] = SplitForm(pluginForm);
    auto* dh = RE::TESDataHandler::GetSingleton();
    return dh && id ? dh->LookupForm<T>(id, plugin) : nullptr;
}

// A Location by the editor ID the sim uses: through jobs.json's plugin|FormID (Locations keep no editor IDs at
// runtime), else by editor ID if a mod restored them.
RE::BGSLocation* FindLocation(const std::string& editorId) {
    for (const auto& p : S().data.jobs.places)
        if (p.location == editorId && !p.form.empty())
            if (auto* loc = LookupForm<RE::BGSLocation>(p.form)) return loc;
    return RE::TESForm::LookupByEditorID<RE::BGSLocation>(editorId);
}

// Job gates (jobs.json playerGate / playerBlock): the game's current stage of each quest.
void PollGates() {
    auto& s = S();
    for (const auto& g : s.sim->jobGates()) {
        auto* q = RE::TESForm::LookupByEditorID<RE::TESQuest>(g.quest);
        if (!q || g.stages.empty()) continue;
        const int cur = q->GetCurrentStageID();
        const bool hit = g.exact ? std::ranges::find(g.stages, cur) != g.stages.end() : cur >= g.stages.front();
        if (!hit) continue;
        const std::string tag = std::format("{}:{}", g.quest, cur);
        if (!g_gatesSent.insert(tag).second) continue;
        gb::GameEvent ev{ gb::GameEvent::Kind::QuestStage };
        ev.quest = g.quest;
        ev.stage = cur;
        s.sim->handle(ev);
        spdlog::info("jobs: quest {} at stage {} (job gate)", g.quest, cur);
    }
}

// Marks to watch and Locations whose cleared flag completes a job. Only a false -> true change counts.
void PollWatches() {
    auto& s = S();
    const auto watches = s.sim->jobWatches();
    {
        std::lock_guard lock(g_watchMutex);
        g_watchRefs.clear();
        for (const auto& w : watches)
            if (w.targetRef) g_watchRefs.insert(w.targetRef);
    }
    std::map<std::string, bool> seen;
    for (const auto& w : watches) {
        if (w.objective != gb::JobObjective::Clear || w.location.empty()) continue;
        auto* loc = FindLocation(w.location);
        if (!loc) {
            if (!g_locCleared.contains(w.location)) spdlog::warn("jobs: location {} not found", w.location);
            seen[w.location] = false;
            continue;
        }
        const bool cleared = loc->IsCleared();
        auto it = g_locCleared.find(w.location);
        if (it != g_locCleared.end() && !it->second && cleared) {
            gb::GameEvent ev{ gb::GameEvent::Kind::LocationCleared };
            ev.location = w.location;
            s.sim->handle(ev);
            spdlog::info("jobs: {} cleared", w.location);
        } else if (it == g_locCleared.end() && cleared) {
            spdlog::info("jobs: {} was already cleared when the job began; it counts once it is held again and cleared", w.location);
        }
        seen[w.location] = cleared;
    }
    g_locCleared = std::move(seen);
}

void Pay() {
    auto& s = S();
    auto* player = RE::PlayerCharacter::GetSingleton();
    for (const auto& p : s.sim->collectJobPayouts()) {
        if (p.gold > 0)
            if (auto* gold = RE::TESForm::LookupByID<RE::TESBoundObject>(0x0000000F)) player->AddObjectToContainer(gold, nullptr, p.gold, nullptr);
        std::string text = p.text;
        if (!p.item.empty()) {
            auto it = s.data.jobs.itemForms.find(p.item);
            auto* item = it != s.data.jobs.itemForms.end() ? LookupForm<RE::TESBoundObject>(it->second) : nullptr;
            if (item) {
                player->AddObjectToContainer(item, nullptr, 1, nullptr);
                if (const char* n = item->GetName(); n && *n) text += std::format(" And: {}.", n);
            } else {
                spdlog::warn("jobs: reward item {} not found", p.item);
            }
        }
        RE::SendHUDMessage::ShowHUDMessage(text.c_str());
        spdlog::info("jobs: paid {} gold{} for job {}", p.gold, p.item.empty() ? "" : " and " + p.item, p.id);
    }
}

class OfferAnswer final : public RE::IMessageBoxCallback {
public:
    explicit OfferAnswer(std::uint32_t id) : id_(id) {}
    void Run(std::uint8_t button) override {
        const std::uint32_t id = id_;
        const bool accept = button == 0;
        g_boxOpen = false;
        if (auto* tasks = SKSE::GetTaskInterface()) {
            tasks->AddTask([id, accept] {
                if (auto& s = S(); s.sim && s.worldReady) {
                    s.sim->answerJob(id, accept);
                    spdlog::info("jobs: offer {} {}", id, accept ? "accepted" : "refused");
                }
            });
        }
    }

private:
    std::uint32_t id_;
};

void ShowOffer(const gb::JobView& v) {
    std::string who = v.giver.empty() ? std::format("A runner from {}", v.employer) : std::format("{} of {}", v.giver, v.employer);
    std::string body = std::format("{} has work for you.\n\n{}{}.\n\n{}\n\nPay: {} septims{}. Ten days to see it done.", who,
                                   static_cast<char>(std::toupper(static_cast<unsigned char>(v.text.empty() ? ' ' : v.text[0]))),
                                   v.text.empty() ? std::string{} : v.text.substr(1), v.why.empty() ? std::string{} : "(" + v.why + ")", v.reward,
                                   v.item.empty() ? "" : ", and something extra");
    auto* box = RE::UIMessageDataFactory::Create<RE::MessageBoxData>();
    if (!box) {
        spdlog::warn("jobs: no message box; offer {} left unanswered", v.id);
        RE::SendHUDMessage::ShowHUDMessage(std::format("{} wanted to offer you work, but could not find you.", who).c_str());
        return;
    }
    box->bodyText = RE::BSString(body.c_str());
    box->buttonText.push_back(RE::BSString("Take the job"));
    box->buttonText.push_back(RE::BSString("Turn it down"));
    box->callback = RE::make_smart<OfferAnswer>(v.id);
    box->warningType = 25;
    box->menuDepth = 4;
    g_boxOpen = true;
    RE::MessageBoxMenu::QueueMessage(box);
}

// Talking to a job's mark: a meet job is done when the dialogue opens.
struct DialogueSink : RE::BSTEventSink<RE::MenuOpenCloseEvent> {
    RE::BSEventNotifyControl ProcessEvent(const RE::MenuOpenCloseEvent* e, RE::BSTEventSource<RE::MenuOpenCloseEvent>*) override {
        if (!e || !e->opening || e->menuName != RE::DialogueMenu::MENU_NAME) return RE::BSEventNotifyControl::kContinue;
        auto* topics = RE::MenuTopicManager::GetSingleton();
        auto speaker = topics ? topics->speaker.get() : RE::NiPointer<RE::TESObjectREFR>{};
        auto* actor = speaker ? speaker->As<RE::Actor>() : nullptr;
        if (!actor) return RE::BSEventNotifyControl::kContinue;
        {
            std::lock_guard lock(g_watchMutex);
            if (!g_watchRefs.contains(actor->GetFormID())) return RE::BSEventNotifyControl::kContinue;
        }
        events::Push({ gb::GameEvent::Kind::Met, people::Describe(actor) });
        return RE::BSEventNotifyControl::kContinue;
    }
};

}  // namespace

void Install() {
    static DialogueSink sink;
    if (auto* ui = RE::UI::GetSingleton()) {
        ui->AddEventSink<RE::MenuOpenCloseEvent>(&sink);
        spdlog::info("jobs: dialogue sink installed; {} job types, {} quest gates", S().data.jobs.types.size(), S().data.jobs.gates().size());
    }
}

void Reset() {
    g_gatesSent.clear();
    g_locCleared.clear();
    g_boxOpen = false;
    std::lock_guard lock(g_watchMutex);
    g_watchRefs.clear();
}

void Tick(const gb::PlayerState& st) {
    auto& s = S();
    if (!s.sim || !s.data.jobs.loaded) return;
    if (++g_poll >= 4) {  // every 2 s
        g_poll = 0;
        PollGates();
        PollWatches();
    }
    Pay();
    auto* ui = RE::UI::GetSingleton();
    auto* player = RE::PlayerCharacter::GetSingleton();
    // A queued box the game dropped (a load, another menu) would block offers for good: give up on it after 30 s.
    static int unshown = 0;
    if (g_boxOpen && ui && !ui->IsMenuOpen(RE::MessageBoxMenu::MENU_NAME) && !ui->GameIsPaused()) {
        if (++unshown > 60) {
            g_boxOpen = false;
            spdlog::warn("jobs: offer box never showed; offers resume");
        }
    } else {
        unshown = 0;
    }
    if (g_boxOpen || st.inQuestScene || !ui || !player || ui->GameIsPaused() || ui->IsMenuOpen(RE::MessageBoxMenu::MENU_NAME) ||
        player->IsInCombat())
        return;
    if (auto offer = s.sim->pollJobOffer(st)) ShowOffer(*offer);
}

}  // namespace grudge::jobs
