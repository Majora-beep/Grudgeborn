// Game time and the player: twice a second, on the main thread.
#include "state.h"

#include "gb/calendar.h"

namespace grudge::ticker {
namespace {

std::atomic_bool g_started{ false };
std::atomic_bool g_queued{ false };
float g_lastHours = -1;
RE::NiPoint3 g_lastPos;
std::chrono::steady_clock::time_point g_lastReal;

void Tick() {
    g_queued = false;
    auto& s = S();
    auto* player = RE::PlayerCharacter::GetSingleton();
    auto* cal = RE::Calendar::GetSingleton();
    auto* ui = RE::UI::GetSingleton();
    if (!s.worldReady || !s.sim || !player || !cal || !ui || ui->GameIsPaused() || !player->Is3DLoaded()) return;

    mercy::Tick();
    favors::Tick();
    for (auto& ev : events::Drain()) s.sim->handle(ev);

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
    if (dt > 0 && dt < 2.0f) s.sim->tickPlayer(st, dt);  // waits and fast travel don't spawn ambushes on arrival
}

}  // namespace

void ResetClock() {
    g_lastHours = -1;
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
