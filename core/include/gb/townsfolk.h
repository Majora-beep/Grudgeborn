#pragma once
// Townsfolk (docs/DESIGN.md "Townsfolk", data/townsfolk.json): more people in Skyrim's towns. Each is a sim person with
// a name and a past: most live in one town and keep a trade there, some are out of work, wanderers and pilgrims drift
// from town to town. Every day a person makes a few stops at the town's spots (an inn's door, the temple, the market),
// chosen by trade and walked between, so the streets fill without everyone standing in one place. The core says who is
// out where each hour (World::townsfolkOut); the game (plugin/src/townsfolk.cpp) brings them out of doors, walks them
// from stop to stop and sends them back in.

#include "gb/types.h"

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace gb {

enum class Density : std::uint8_t { Light, Normal, Busy, Count };
std::string_view toString(Density);
Density densityNamed(std::string_view, Density fallback = Density::Normal);

struct TownSpot {
    std::string name;                 // "the Bannered Mare"
    std::string door;                 // "Skyrim.esm:01A6F4": the exterior load door they come out of and mill about
    std::vector<std::string> tags;    // market, inn, temple, keep, smithy, gate, square, docks, mine, greyquarter
};

struct TownDef {
    std::string town, hold;
    bool city = false;
    std::vector<Race> races;          // weights: a race repeated
    std::vector<TownSpot> spots;
};

struct TradeDef {
    std::string key;                  // "labourer", also Person::trade
    int weight = 1;
    std::vector<std::string> tags;    // the spots their day goes to, best first
    std::vector<std::string> outfits; // vanilla OTFT editor IDs; one picked per person (Townlife::look)
    std::string needs;                // a tag the town must have ("docks"): no dockhands in Morthal
    bool home = true;                 // false: wanders between towns
    bool night = false;               // also out after dark, a few
    bool female = false, male = false, cities = false;
};

struct TownsfolkData {
    bool loaded = false;
    float residents = 1.6f;           // people kept per one out at a time
    float radius = 900;               // sandbox radius around a spot, game units
    int out[static_cast<int>(Density::Count)][2]{ { 2, 5 }, { 4, 12 }, { 8, 25 } };  // [density][city?]
    std::vector<Race> menOnly;        // races the game has no generic women of (no face to lend): men only
    std::vector<TownDef> towns;
    std::vector<TradeDef> trades;
    const TownDef* town(const std::string& name) const;
    const TradeDef* trade(const std::string& key) const;
    int outAtOnce(const TownDef& t, Density d) const { return out[static_cast<int>(d)][t.city ? 1 : 0]; }
};
// data/townsfolk.json; a missing file: loaded = false (no townsfolk).
TownsfolkData loadTownsfolkData(const std::filesystem::path& folder);

// INI [Townsfolk].
struct TownsfolkRules {
    bool enabled = true;
    Density density = Density::Normal;
};

// A person's life in a town (Person::townlife). Empty town: not one of the townsfolk.
struct Townlife {
    std::string town;                 // where he lives, or where a wanderer is now
    bool wanders = false;             // moves on to another town at movesAt
    std::int64_t movesAt = 0;
    std::uint8_t look = 0;            // which of his trade's outfits he wears
    bool resident() const { return !town.empty(); }
};

// One of the townsfolk out in the street now, at one of the town's spots.
struct TownPresence {
    PersonId person = kNoPerson;
    std::string name;
    Race race = Race::Nord;
    bool female = false;
    std::string outfit;               // OTFT editor ID ("" = his base's own)
    int spot = 0;                     // index in the town's spots
    std::string door;                 // that spot's door
    std::string hold;
    std::uint32_t gameRef = 0;        // where the game already has him (0: not placed)
};

}  // namespace gb
