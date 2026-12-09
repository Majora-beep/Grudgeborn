// Game time and the player: twice a second, on the main thread.
#include "state.h"

#include "gb/calendar.h"

#include <set>

namespace grudge::ticker {
namespace {

std::atomic_bool g_started{ false };
std::atomic_bool g_queued{ false };
float g_lastHours = -1;
RE::NiPoint3 g_lastPos;
std::chrono::steady_clock::time_point g_lastReal;
int g_questPoll = 0;
std::set<std::string> g_questsSent;  // this session; the world also applies each outcome only once

// Quest outcomes the outfits care about (outfits.json "questRules"). MS08's endings just Stop() the quest without
// setting a later stage, so the current stage still names the ending when we look. Quests keep their editor IDs.
// The Powers' quest deeds work the same way: their endings sit on the stage the quest stopped at.
void PollQuests() {
    auto& s = S();
    auto watch = [&](const std::string& quest, int stage, const std::string& who, bool orLater = false) {
        const std::string tag = std::format("{}:{}", quest, stage);
        if (g_questsSent.contains(tag)) return;
        auto* q = RE::TESForm::LookupByEditorID<RE::TESQuest>(quest);
        if (!q) return;
        const int now = q->GetCurrentStageID();
        if (orLater ? now < stage : now != stage) return;
        g_questsSent.insert(tag);
        gb::GameEvent ev{ gb::GameEvent::Kind::QuestStage };
        ev.quest = quest;
        ev.stage = stage;
        s.sim->handle(ev);
        spdlog::info("quest: {} reached stage {} ({})", quest, stage, who);
    };
    for (const auto& def : s.data.outfits) {
        for (const auto& r : def.outfit.questRules) watch(r.quest, r.stage, def.outfit.key);
        for (const auto& d : def.outfit.deeds)
            if (!d.quest.empty()) watch(d.quest, d.stage, def.outfit.key, d.orLater);
    }
}

void Tick() {
    g_queued = false;
    auto& s = S();
    auto* player = RE::PlayerCharacter::GetSingleton();
    auto* cal = RE::Calendar::GetSingleton();
    auto* ui = RE::UI::GetSingleton();
    if (!s.worldReady || !s.sim || !player || !cal || !ui || ui->GameIsPaused() || !player->Is3DLoaded()) return;

    for (auto& ev : events::Drain()) s.sim->handle(ev);
    people::TickRescues();
    if (++g_questPoll >= 4) {  // every 2 s
        g_questPoll = 0;
        PollQuests();
    }

    const float hours = cal->GetHoursPassed();
    s.sim->advanceTo(gb::fromSkyrimHours(hours));
    const float dt = g_lastHours < 0 ? 0.0f : std::max(0.0f, hours - g_lastHours);
    g_lastHours = hours;

    const auto now = std::chrono::steady_clock::now();
    const float realDt = std::chrono::duration<float>(now - g_lastReal).count();
    g_lastReal = now;
    const auto pos = player->GetPosition();
    const float speed = realDt > 0 ? pos.GetDistance(g_lastPos) / realDt : 0.0f;
    g_lastPos = pos;

    gb::PlayerState st;
    st.hold = people::HoldOf(player);
    st.inTown = people::InTown(player);
    const float hour = cal->GetHour();
    st.night = hour >= 21.0f || hour < 5.0f;
    st.speed = speed > 5000 ? 0 : speed;  // a load-door jump is not riding
    // Stay out of the game's own scenes: dialogue, combat already under way, interiors for now.
    auto* cell = player->GetParentCell();
    st.inQuestScene = ui->IsMenuOpen(RE::DialogueMenu::MENU_NAME) || player->IsInCombat() || (cell && cell->IsInteriorCell());
    st.inDialogue = ui->IsMenuOpen(RE::DialogueMenu::MENU_NAME);
    st.inCombat = player->IsInCombat();
    st.outdoors = !(cell && cell->IsInteriorCell());
    st.undeadNear = false;
    if (st.inCombat)
        if (auto* lists = RE::ProcessLists::GetSingleton())
            for (auto& handle : lists->highActorHandles) {
                auto a = handle.get();
                if (a && !a->IsDead() && a->HasKeywordString("ActorTypeUndead") && a->IsHostileToActor(player) &&
                    a->GetPosition().GetDistance(player->GetPosition()) < 2500.0f) {
                    st.undeadNear = true;
                    break;
                }
            }
    auto* av = player->AsActorValueOwner();
    const float maxHealth = av->GetPermanentActorValue(RE::ActorValue::kHealth);
    st.health = maxHealth > 0 ? std::clamp(av->GetActorValue(RE::ActorValue::kHealth) / maxHealth, 0.0f, 1.0f) : 1.0f;
    if (dt > 0 && dt < 2.0f) s.sim->tickPlayer(st, dt);  // waits and fast travel don't spawn ambushes on arrival
}

}  // namespace

void ResetClock() {
    g_lastHours = -1;
    g_questsSent.clear();
    g_lastReal = std::chrono::steady_clock::now();
    if (auto* p = RE::PlayerCharacter::GetSingleton()) g_lastPos = p->GetPosition();
}

void Start() {
    if (g_started.exchange(true)) return;
    std::thread([] {
        for (;;) {
            std::this_thread::sleep_for(500ms);
            if (g_queued.exchange(true)) continue;
            if (auto* tasks = SKSE::GetTaskInterface()) tasks->AddTask(Tick);
            else g_queued = false;
        }
    }).detach();
    spdlog::info("ticker: started");
}

}  // namespace grudge::ticker
