#pragma once
// Townsfolk (docs/DESIGN.md "Townsfolk", data/townsfolk.json): more people in Skyrim's towns. Each is a sim person with
// a name and a past: most live in one town and keep a trade there, some are out of work, wanderers and pilgrims drift
// from town to town. Every day a person makes a few stops at the town's spots (an inn's door, the temple, the market),
// chosen by trade and walked between, so the streets fill without everyone standing in one place. The core says who is
// out where each hour (World::townsfolkOut); the game (plugin/src/townsfolk.cpp) brings them out of doors, walks them
// from stop to stop and sends them back in.

#include "gb/types.h"

#include <algorithm>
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
    int from = 8, to = 17;            // the hours he works; from == to: no work to go to (gentry, the out of work)
    bool indoors = false;             // works inside an inn, not at its door (cooks, serving girls)
};

// How he lives (docs/DESIGN.md "Lives of their own"): his own from his seed, temper and trade; not saved.
enum class Livelihood : std::uint8_t { Job, OddJobs, Idle, Road };  // steady work; what he is given; none; from town to town
enum class Evening : std::uint8_t { Home, Tavern, Temple, Stroll, Count };
struct Life {
    Livelihood work = Livelihood::Idle;
    Evening evening = Evening::Home;  // what he does after work, most days
    int workSpot = -1, haunt = 0;     // where he works; where he hangs about otherwise (index in the town's spots)
    int inn = -1, temple = -1;        // his tavern, his temple (-1: none in town)
    int from = 8, to = 17;
    float whim = 0.1f;                // how often his day is not like the others: 0 = clockwork, 0.6 = you never know
};
// What he is out for at a stop.
enum class Doing : std::uint8_t { Home, Work, Break, Tavern, Temple, Stroll, Hang, AskWork, Errand, Paid, Meet, Travel, Fight, Report, Market, Collect, Mourn, Count };
std::string_view toString(Doing);     // the key in data/minds.json ("life.ask_work")

// An odd job one of the townsfolk does for another in one day: asked for, done, paid (or not).
struct TownErrand {
    PersonId taker = kNoPerson, giver = kNoPerson;
    std::string what;                 // "carry a crate of ale"
    int at = 0, to = 0;               // from the giver's workplace to another spot
    int hour = 9;                     // asked at hour, on the way at hour+1, paid at hour+2
    int pay = 0;
    bool cheated = false;             // the giver won't pay
};

struct TownsfolkData {
    bool loaded = false;
    float residents = 1.6f;           // people kept per one out at a time
    float radius = 900;               // sandbox radius around a spot, game units
    int stay = 2;                     // hours at one place at most, then on (world_lives.cpp)
    int out[static_cast<int>(Density::Count)][2]{ { 2, 5 }, { 4, 12 }, { 8, 25 } };  // [density][city?]
    std::vector<Race> menOnly;        // races the game has no generic women of (no face to lend): men only
    std::vector<TownDef> towns;
    std::vector<TradeDef> trades;
    std::vector<std::string> errands; // what odd jobs there are: "carry a crate of ale"
    const TownDef* town(const std::string& name) const;
    const TradeDef* trade(const std::string& key) const;
    // Most that stand about one door at a time (inside an inn: no limit): a crowd only on a market day.
    int atOneDoor(const TownDef& t, Density d, bool crowd) const { return std::max(2, (outAtOnce(t, d) + 4) / 5) * (crowd ? 2 : 1); }
    int outAtOnce(const TownDef& t, Density d) const { return out[static_cast<int>(d)][t.city ? 1 : 0]; }
};
// data/townsfolk.json; a missing file: loaded = false (no townsfolk).
TownsfolkData loadTownsfolkData(const std::filesystem::path& folder);

// INI [Townsfolk].
struct TownsfolkRules {
    bool enabled = true;
    Density density = Density::Normal;
    bool feuds = true;                // they wrong each other and do each other good turns (world_feuds.cpp)
};

// A person's life in a town (Person::townlife). Empty town: not one of the townsfolk.
struct Townlife {
    std::string town;                 // where he lives, or where a wanderer is now
    bool wanders = false;             // moves on to another town at movesAt
    std::int64_t movesAt = 0;
    std::uint8_t look = 0;            // which of his trade's outfits he wears
    std::string face;                 // whose face he has, for good: a base in the game ("Plugin.esp:00ABCD"; "" = none yet)
    // his life so far (world_lives.cpp; saved in "life", older saves lack it)
    int coin = -1;                    // what he has put by; -1 = not decided yet
    int odd = 0;                      // odd jobs done since he last had steady work
    std::int64_t cell = 0;            // in the cells until this hour (world_feuds.cpp)
    std::vector<std::pair<std::int64_t, std::string>> diary;  // what befell him lately, newest last (at most 6)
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
    Doing doing = Doing::Stroll;
    bool inside = false;              // in the inn there, not out at its door
    std::string hold;
    std::uint32_t gameRef = 0;        // where the game already has him (0: not placed)
    bool copies = false;              // dressed like whoever he looks up to (gb/street.h)
};

// Someone in hiding from what he owes: his camp, for the game to put there (core/src/world_collect.cpp).
struct Hideout {
    std::uint32_t debt = 0;
    std::string world;                  // graph key ("tamriel")
    float x = 0, y = 0, z = 0;
    TownPresence who;
    bool sought = false;                // the player has the job of finding him
};

}  // namespace gb
