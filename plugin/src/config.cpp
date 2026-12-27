// Grudgeborn.ini as everyone reads it: the file's text with what the player picked in the menu's Settings tab laid over
// it (gb/game_settings.h). The picks live in a file of their own, so the mod's update leaves them alone.
#include "state.h"

#include "gb/game_settings.h"

#include <nlohmann/json.hpp>

#include <fstream>

namespace grudge::config {
namespace {

constexpr const char* kIni = "Data/SKSE/Plugins/Grudgeborn/Grudgeborn.ini";
constexpr const char* kPage = "Data/SKSE/Plugins/Grudgeborn/settings_page.json";
constexpr const char* kPicks = "Data/SKSE/Plugins/Grudgeborn/GrudgebornGameplay.json";

gb::GameSettings g_page;
std::string g_ini;
bool g_read = false;

std::string Text(const char* path) {
    std::ifstream f(path);
    return { std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>() };
}

void Read() {
    if (std::exchange(g_read, true)) return;
    g_ini = Text(kIni);
    if (std::string err; !g_page.load(Text(kPage), &err)) spdlog::warn("config: {}: {} - no gameplay settings in the menu", kPage, err);
    g_page.loadPicks(Text(kPicks));
    spdlog::info("config: {}, picked in the menu: {}", g_ini.empty() ? "no Grudgeborn.ini, defaults" : "Grudgeborn.ini read", nlohmann::json::parse(g_page.picksText()).dump());
}

void Keep() {
    if (std::ofstream out(kPicks, std::ios::trunc); out) out << g_page.picksText();
    else spdlog::warn("config: can't write {}: the change lasts until the game is closed", kPicks);
}

}  // namespace

std::istringstream Open() {
    Read();
    return std::istringstream(g_page.laidOver(g_ini));
}

std::string PageJson() {
    Read();
    return g_page.pageText(g_ini);
}

bool Pick(const std::string& id, const std::string& value) {
    Read();
    if (!g_page.pick(g_ini, id, value)) {
        spdlog::warn("config: {} = {} is not offered", id, value);
        return false;
    }
    spdlog::info("config: {} = {} (picked in the menu)", id, value);
    Keep();
    return true;
}

void ClearPicks() {
    Read();
    g_page.clearPicks();
    spdlog::info("config: the menu's picks are cleared, Grudgeborn.ini holds");
    Keep();
}

}  // namespace grudge::config
