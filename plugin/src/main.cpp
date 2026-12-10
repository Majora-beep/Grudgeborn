// Grudgeborn SKSE plugin entry: logging, data, messages.
#include "state.h"

#include "gb/calendar.h"

#include <fstream>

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

// Data/SKSE/Plugins/Grudgeborn/Grudgeborn.ini: a few switches over the defaults in rules.h. Missing file or keys: defaults.
void LoadIni(gb::WorldSettings& st) {
    std::ifstream in("Data/SKSE/Plugins/Grudgeborn/Grudgeborn.ini");
    if (!in) {
        spdlog::info("ini: none, defaults");
        return;
    }
    auto trim = [](std::string v) {
        constexpr const char* kSpace = " \t\r";
        const auto a = v.find_first_not_of(kSpace);
        const auto b = v.find_last_not_of(kSpace);
        return a == std::string::npos ? std::string{} : v.substr(a, b - a + 1);
    };
    std::string line, section;
    while (std::getline(in, line)) {
        line = trim(line.substr(0, line.find_first_of(";#")));
        if (line.empty()) continue;
        if (line.front() == '[') {
            section = trim(line.substr(1, line.find(']') - 1));
            continue;
        }
        const auto eq = line.find('=');
        if (eq == std::string::npos || (section != "Downed" && section != "Aid" && section != "Hunts")) continue;
        const std::string key = trim(line.substr(0, eq)), value = trim(line.substr(eq + 1));
        try {
            if (section == "Hunts") {  // planned hunts and raids (docs/DESIGN.md, "Hunts and beasts"): one switch each
                auto& h = st.hunts;
                const bool on = key != "Rate" && std::stoi(value) != 0;
                if (key == "Enabled") h.enabled = on;
                else if (key == "GreatHunts") h.greatHunts = on;
                else if (key == "PlayerPrey") h.playerPrey = on;
                else if (key == "Omens") h.omens = on;
                else if (key == "SilverHand") h.silverHand = on;
                else if (key == "CompanionContracts") h.companionContracts = on;
                else if (key == "CircleHunts") h.circleHunts = on;
                else if (key == "Briarhearts") h.briarhearts = on;
                else if (key == "ForswornRaids") h.forswornRaids = on;
                else if (key == "Rate") h.rate = std::max(0.0f, std::stof(value));
                continue;
            }
            if (section == "Aid") {
                if (key == "Enabled") st.aidEnabled = std::stoi(value) != 0;
                else if (key == "Range") st.aidRangeMetres = std::stof(value);
                else if (key == "PatrolChance") st.patrolChance = std::stof(value);
                continue;
            }
            if (key == "DownedMode") st.downedMode = std::stoi(value);
            else if (key == "YieldChanceScale") st.yieldChanceScale = std::stof(value);
            else if (key == "MaxHostiles") st.downedMaxHostiles = std::stoi(value);
            else if (key == "CooldownMinutes") st.downedCooldownMinutes = std::stof(value);
        } catch (const std::exception&) {
            spdlog::warn("ini: bad value for {}: {}", key, value);
        }
    }
    spdlog::info("ini: DownedMode {}, YieldChanceScale {}, MaxHostiles {}, CooldownMinutes {}", st.downedMode, st.yieldChanceScale, st.downedMaxHostiles,
                 st.downedCooldownMinutes);
    spdlog::info("ini: Aid {}, Range {}, PatrolChance {}", st.aidEnabled, st.aidRangeMetres, st.patrolChance);
    spdlog::info("ini: Hunts {} (great {}, prey {}, omens {}, silver hand {}, contracts {}, circle {}, briarhearts {}, raids {}), Rate {}", st.hunts.enabled,
                 st.hunts.greatHunts, st.hunts.playerPrey, st.hunts.omens, st.hunts.silverHand, st.hunts.companionContracts, st.hunts.circleHunts,
                 st.hunts.briarhearts, st.hunts.forswornRaids, st.hunts.rate);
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
    gear::PrepareData(s.data.gear);  // lines cut at missing masters; each line's runtime forms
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
    letters::Reset();
    news::ResetSession();
    xray::OnWorldReady();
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
            reputation::Install();
            letters::Install();
            news::Install();
            xray::Install();
            camps::Install();
            defeat::Install();
            gear::Install();
            jobs::Install();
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
            letters::Reset();
            news::ResetSession();
            xray::OnWorldReady();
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
    grudge::LoadIni(s.settings);
    grudge::xray::LoadSettings();
    grudge::gear::LoadSettings();
    s.game = grudge::people::MakeGameApi();
    s.sim = gb::makeNativeSimulation(*s.game, s.data, s.settings);
    spdlog::info("simulation backend: {}", s.sim->backendName());

    SKSE::GetMessagingInterface()->RegisterListener(grudge::OnMessage);
    grudge::persistence::Register();
    return true;
}
