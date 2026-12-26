#pragma once
// The life of the street (docs/DESIGN.md "What happens around you"): what a killing leaves behind it, towns that are
// afraid or in a good mood, market days and festivals, loans that fall due, people who ask the player into their
// feuds, how a taproom takes him in, kindness that comes back, and the young who copy him or his enemies. The sim is
// core/src/world_street.cpp; who does what in front of the player goes out as MindActs (gb/minds.h).
#include "gb/types.h"

#include <cstdint>
#include <filesystem>
#include <map>
#include <string>
#include <vector>

namespace gb {

// Grudgeborn.ini [Street]
struct StreetRules {
    bool aftermath = true;              // people come to the dead: to look, mourn, rob, tend the hurt, carry them off
    bool standoffs = true;              // rival bands meet on the road (world_standoffs.cpp)
    bool pleas = true;                  // townsfolk ask the player into their feuds
    bool debts = true;                  // they borrow, and are called on when they can't pay
    bool moods = true;                  // a killing empties the streets and doubles the watch
    bool markets = true;                // market days and the festivals of the calendar
    bool stalls = true;                 // ...with stalls put up in the street
    bool inns = true;                   // the taproom knows who walks in
    bool kindness = true;               // what the player did for the poor comes back to him
    bool copycats = true;               // the young dress and talk like whoever they look up to
    bool pyre = true;                   // the Companions burn their dead on the Skyforge
    bool funerals = true;               // in the Halls of the Dead the mourners stand round a coffin and speak (world_rites.cpp)
};

struct Holiday {
    std::string name;                   // "the Merchants' Festival"
    int month = 0, day = 1;             // calendar.h: 0 = Morning Star
    std::string what;                   // "everything is cheaper and everybody is out"
    bool solemn = false;                // prayers, not drink
    std::vector<std::string> towns;     // only there; empty: everywhere
};

struct StreetData {
    std::vector<Holiday> holidays;
    std::map<std::string, int> marketDay;                       // town -> weekday (0 = Sundas)
    std::map<std::string, std::vector<std::string>> looks;      // "heavy" / "light" / "robes" / "dark" -> OTFT editor IDs
    std::map<std::string, std::vector<std::string>> stalls;     // town ("" = any other) -> stall statics
    std::vector<std::string> wares;                             // things laid out on them
    std::vector<std::string> onlookers;                         // actor bases of those who come upon the dead on a road
    bool loaded = false;
};
StreetData loadStreetData(const std::filesystem::path& folder);  // data/street.json; missing: loaded = false

// Something that weighs on a town, or lifts it. Fades.
struct TownShock {
    std::string town, what;             // "Hrolf was murdered"
    std::int64_t at = 0;
    float weight = 0;                   // > 0 fear, < 0 cheer
};

// The town as the game shows it now.
struct TownStreet {
    float fear = 0, cheer = 0;          // 0..1
    std::string why;                    // the worst of what weighs on it
    bool market = false;                // market day, and the stalls are up
    std::string festival, festivalWhat; // "" = no festival today
    bool solemn = false;
    bool crowd = false;                 // more people out than on other days
    int watch = 0;                      // extra guards about
    int stalls = 0;
};

// Coin lent among townsfolk. Saved as numbers: append only.
enum class PleaKind : std::uint8_t { None, StandBy, FindOut, ScareOff, Peace, Collect };  // what the player was asked into (PlayerJob::personal: "plea_...")
enum class DebtStage : std::uint8_t { Running, Collecting, Over, Hiding };
struct TownDebt {
    std::uint32_t id = 0;
    std::string town;
    PersonId debtor = kNoPerson, lender = kNoPerson, collector = kNoPerson;  // collector: whom the lender sends (himself, or a strong arm)
    int gold = 0;
    std::int64_t made = 0, due = 0;     // Collecting: the hour he is called on
    int spot = 0;                       // where they find him
    DebtStage stage = DebtStage::Running;
    bool played = false;                // it happened in front of the player
    int calls = 0;                      // how often they have been to him for it already
    std::string world;                  // Hiding: his camp in the wilds near town, on the road graph's map
    float x = 0, y = 0, z = 0;
    bool hired = false;                 // the player was asked to fetch it
};

// What one of them can ask of the player: a box with buttons once he stands before him.
struct StreetAsk {
    std::uint32_t id = 0;
    std::string text;
    std::vector<std::string> buttons;   // the last one: no
};
// What came of his answer.
struct StreetAnswer {
    std::string line, reply;            // said by the one who asked; by the other one
    std::string notice;
    int gold = 0;                       // the player gets (or pays: negative)
    std::uint32_t speaker = 0, other = 0;  // who says them (references)
    std::vector<std::uint32_t> foes;    // they go for the player, with their fists: brawlEnded(id, won) when it is over
    std::uint32_t brawl = 0;
    std::uint32_t runs = 0;             // he makes off
};

// A dead body near the player, as the game sees it.
struct BodySeen {
    std::uint32_t ref = 0, base = 0;
    std::string name;
    float x = 0, y = 0;
    float metres = 0;                   // from the player
    int coin = 0;                       // what is left in his purse
    bool villain = false;               // a bandit, a necromancer: nobody weeps
    bool mayGo = false;                 // nobody's quest wants the body, and the player is not at it
};

// The pyre on the Skyforge tonight.
struct PyreView {
    PersonId dead = kNoPerson;
    std::string name;
    std::uint32_t gameBase = 0;
    Race race = Race::Nord;
    bool female = false;
    std::string outfitKey;
    bool byPlayer = false;
    std::vector<std::uint32_t> mourners;  // those of them who are there (references)
};

// Rites under way in the Hall of the Dead the player stands in (World::ritesAt).
struct RiteMourner {
    PersonId who = kNoPerson;
    std::uint32_t ref = 0;
    std::string bond;                   // what he was to the dead: "sister", "friend"; empty = one of the same band
    std::string tie;                    // "parent", "child", "spouse", "sibling": those have words of their own
    bool kin = false;
    int hate = 0;                       // for the player (Hate)
};
struct RiteView {
    PersonId dead = kNoPerson;
    std::string name, first;
    bool female = false;
    bool byPlayer = false;              // the player killed him, and people know
    std::string outfitKey;
    std::vector<RiteMourner> mourners;  // those of them who are there; nobody who has come to kill
};
// One thing said or done at them (World::riteSteps), in order.
struct RiteStep {
    PersonId who = kNoPerson;           // kNoPerson: the priest
    bool all = false;                   // everyone, in silence
    std::string line, gesture;
    bool toPlayer = false;              // to his face, not to the coffin
    float seconds = 0;                  // until the next
};

}  // namespace gb
