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

// Outfits from DLC or Creation Club content that isn't loaded are dropped (with their camps) before any world exists.
void DropMissingContent() {
    auto& s = S();
    auto* dh = RE::TESDataHandler::GetSingleton();
    if (!dh) return;
    std::vector<std::string> dropped;
    std::erase_if(s.data.outfits, [&](const gb::OutfitDef& def) {
        const auto& req = def.outfit.requiresPlugin;
        if (req.empty() || dh->LookupLoadedModByName(req) || dh->LookupLoadedLightModByName(req)) return false;
        dropped.push_back(def.outfit.key + " (needs " + req + ")");
        return true;
    });
    for (std::size_t i = 0; i < s.data.camps.size();) {
        const bool orphan = !s.data.campHolders[i].empty() &&
                            std::ranges::none_of(s.data.outfits, [&](const gb::OutfitDef& d) { return d.outfit.key == s.data.campHolders[i]; });
        if (orphan) {
            s.data.camps.erase(s.data.camps.begin() + static_cast<std::ptrdiff_t>(i));
            s.data.campHolders.erase(s.data.campHolders.begin() + static_cast<std::ptrdiff_t>(i));
        } else {
            ++i;
        }
    }
    for (const auto& d : dropped) spdlog::info("data: dropped {}", d);
    spdlog::info("data: {} outfits in play", s.data.outfits.size());
    s.sim = gb::makeNativeSimulation(*s.game, s.data, s.settings);  // no world exists yet: rebuild on the trimmed data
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
            DropMissingContent();
            factions::Resolve(s.data);
            events::Install();
            defeat::Install();
            ticker::Start();
        }
        break;
    case SKSE::MessagingInterface::kNewGame:
        StartNewWorld("new game");
        defeat::OnGameLoaded();
        break;
    case SKSE::MessagingInterface::kPostLoadGame:
        // The co-save's load callback has run by now.
        if (!s.loadedFromSave) StartNewWorld("save without a Grudgeborn world");
        else {
            s.worldReady = true;
            ticker::ResetClock();
            spdlog::info("world: loaded - {}", s.sim->summary());
        }
        defeat::OnGameLoaded();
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
        grudge::defeat::LoadConfig(s.data.defeat);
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
