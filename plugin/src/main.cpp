// Grudgeborn SKSE plugin entry: logging, data, messages.
#include "state.h"

#include "gb/calendar.h"

namespace grudge {

State& S() {
    static State s;
    return s;
}

namespace {

void SetupLog() {
    auto dir = SKSE::log::log_directory();
    if (!dir) return;
    *dir /= "Grudgeborn.log";
    auto sink = std::make_shared<spdlog::sinks::basic_file_sink_mt>(dir->string(), true);
    auto log = std::make_shared<spdlog::logger>("global", std::move(sink));
    log->set_level(spdlog::level::info);
    log->flush_on(spdlog::level::info);
    log->set_pattern("[%Y-%m-%d %H:%M:%S.%e] %v");
    spdlog::set_default_logger(std::move(log));
}

std::int64_t NowHour() {
    auto* cal = RE::Calendar::GetSingleton();
    return gb::fromSkyrimHours(cal ? cal->GetHoursPassed() : 0.0f);
}

void StartNewWorld(const char* why) {
    auto& s = S();
    if (!s.dataOk) return;
    const auto seed = static_cast<std::uint64_t>(std::chrono::steady_clock::now().time_since_epoch().count());
    s.sim->newWorld(seed, NowHour());
    s.worldReady = true;
    ticker::ResetClock();
    spdlog::info("world: new ({}) - {}", why, s.sim->summary());
}

void OnMessage(SKSE::MessagingInterface::Message* msg) {
    auto& s = S();
    switch (msg->type) {
    case SKSE::MessagingInterface::kDataLoaded:
        if (s.dataOk) {
            factions::Resolve(s.data);
            events::Install();
            ticker::Start();
        }
        break;
    case SKSE::MessagingInterface::kNewGame:
        StartNewWorld("new game");
        break;
    case SKSE::MessagingInterface::kPostLoadGame:
        // The co-save's load callback has run by now.
        if (!s.loadedFromSave) StartNewWorld("save without a Grudgeborn world");
        else {
            s.worldReady = true;
            ticker::ResetClock();
            spdlog::info("world: loaded - {}", s.sim->summary());
        }
        break;
    default: break;
    }
}

}  // namespace
}  // namespace grudge

SKSEPluginLoad(const SKSE::LoadInterface* skse) {
    SKSE::Init(skse);
    grudge::SetupLog();
    auto& s = grudge::S();
    spdlog::info("Grudgeborn loaded, runtime {}", skse->RuntimeVersion().string());

    // Data next to the DLL: Data/SKSE/Plugins/Grudgeborn/*.json
    try {
        s.data = gb::loadWorldData("Data/SKSE/Plugins/Grudgeborn");
        s.dataOk = true;
        spdlog::info("data: {} outfits, {} camps", s.data.outfits.size(), s.data.camps.size());
    } catch (const std::exception& e) {
        spdlog::error("data: {} - Grudgeborn stays off", e.what());
    }
    s.game = grudge::people::MakeGameApi();
    s.sim = gb::makeNativeSimulation(*s.game, s.data, s.settings);
    spdlog::info("simulation backend: {}", s.sim->backendName());

    SKSE::GetMessagingInterface()->RegisterListener(grudge::OnMessage);
    grudge::persistence::Register();
    return true;
}
