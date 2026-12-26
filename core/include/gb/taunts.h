#pragma once
// What a nemesis says to the player's face: data/taunts.json, chosen from his own record (core/src/world_taunts.cpp).
// docs/DESIGN.md "The meeting".

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace gb {

// When he says it. Append only (the plugin asks by number).
enum class TauntMoment : std::uint8_t {
    Intro,      // he has come for the player: the encounter beat (out of combat, the camera on him)
    Join,       // the same, but the player is already fighting: a shout across the field
    Hurt,       // first time below a third of his health
    Yield,      // beaten down at the player's feet
    LastWords,  // he dies
    Rally,      // his second wind: he heals and rages (World::secondWind)
    Won,        // he has just put the player down (only lines about the title the player wears)
    Count
};

std::string_view toString(TauntMoment m);
std::optional<TauntMoment> tauntMomentFromString(std::string_view s);

struct TauntLine {
    TauntMoment moment = TauntMoment::Intro;
    std::vector<std::string> when;   // tags that must all hold ("!tag" = must not); see tauntTags()
    std::string text;                // first person; {placeholders}, see world_taunts.cpp
    float weight = 1;
};

struct TauntData {
    std::vector<TauntLine> lines;
    bool empty() const { return lines.empty(); }
};

// data/taunts.json; no file = no lines (the title card's own line still shows).
TauntData loadTauntData(const std::filesystem::path& file);

}  // namespace gb
