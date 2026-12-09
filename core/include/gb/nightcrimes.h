#pragma once
// Night crimes (core/src/world_nightcrimes.cpp): what the shadier outfits do, each as a planned event (gb/planned.h).
//   grave_robbing  the necromancers dig up the fresh dead (a nemesis the player killed may come back as a thrall)
//   abduction      the Caller's warlocks carry off travellers and vampires to Fellglow Keep for their experiments
//   atronach       a warlock conjurer sets an atronach on travellers on the road
//   falmer_raid    the Falmer come up out of their hives onto the outlying farms and drag people below
//   namira_lure    Namira's cannibals lure Markarth's beggars and drunks away with the promise of a meal
//   burglary       the Thieves Guild marks a rich house, then breaks in at night; the goods are fenced in Riften
//   protection     the Guild's enforcers collect from shopkeepers (or smash the shop)
//   assassination  the Dark Brotherhood answers the Black Sacrament: an assassin at night, or poison at a feast
//   arrest         Thalmor Justiciars take Talos worshippers from their beds to Northwatch Keep (and paid informants
//                  name them, sometimes falsely)
// Data in data/nightcrimes.json (every Location and form checked with tools/check_nightcrimes.py), tuning in
// core/src/rules_night.h, the game side in plugin/src/nightcrimes.cpp.
#include "gb/planned.h"
#include "gb/types.h"

#include <filesystem>
#include <map>
#include <string>
#include <vector>

namespace gb {

// What came of a night crime, beside the shared PlannedResult bits (gb/planned.h): the bits the night crimes took when
// they were in planned.h, kept so older saves read the same.
enum NightResult : std::uint32_t {
    RMarked = 1u << 3,       // a house marked for later
    RRaised = 1u << 4,       // a dead man raised as a thrall
    RRobbedGrave = 1u << 5,
    RPaid = 1u << 6,         // protection money paid
    RSmashed = 1u << 7,      // a shop smashed for refusing
    RAccused = 1u << 9,      // a false accusation
};

// One behaviour's settings in nightcrimes.json "behaviours".
struct NightBehaviour {
    std::string key, outfit;            // behaviour key, outfit key
    float perDay = 0;                   // chance a day the outfit plans one (x INI rate)
    int startHour = 23, hours = 5;      // the window: from startHour, this many hours
    int leadMin = 1, leadMax = 3;       // planned this many days ahead
    int actorsMin = 1, actorsMax = 2;   // named men on it
    int maxPlanned = 2;                 // at most this many waiting at once
    float success = 0.7f;               // the off-screen odds before the place's watch is weighed
    float minutes = 20;                 // game minutes a live scene runs
    std::vector<std::string> steps;     // for the action layer
    std::string text;                   // a line when the player stumbles on it
    std::string hint;                   // a word in town that something is afoot ("" = none)
};

// A named place an event can happen at.
struct NightPlace {
    std::string name, hold, town;       // town "" for a farm or keep outside towns
    std::string location, form;         // Location editor ID and "Skyrim.esm:01F87E" (checked)
    std::string busyQuest;              // a quest that owns the place while it runs (nothing placed then)
    std::string hive;                   // farms: the hive the Falmer drag people down to (a camp name)
    int wealth = 0;                     // homes and shops: how much there is to take
    std::string owner;                  // homes: the family outfit that lives there (its coin is what is taken)
};

struct NightData {
    bool loaded = false;
    std::map<std::string, NightBehaviour> behaviours;
    std::vector<NightPlace> halls;      // Halls of the Dead (grave robbing)
    std::vector<NightPlace> homes;      // rich houses (burglary)
    std::vector<NightPlace> shops;      // shops (protection)
    std::vector<NightPlace> farms;      // outlying farms near the hives (Falmer raids)
    std::map<std::string, NightPlace> keeps;     // outfit key -> where the taken are held (Fellglow, Northwatch, Reachcliff)
    std::map<std::string, NightPlace> inns;      // town -> its inn
    std::map<std::string, float> guard;          // hold -> how well its towns are watched at night (0..1)
    std::vector<std::string> unnamed[4];         // descriptions: travellers, beggars/drunks, farmhands, townsfolk
    // in game (plugin), each "Plugin.esm:localID" checked against the masters
    std::map<std::string, std::vector<std::string>> spawnBases;  // outfit key -> actor bases (fills gaps in forms.json)
    std::vector<std::string> commoners;          // a live victim with no base of his own (a traveller, a beggar)
    std::map<std::string, std::vector<std::string>> corpses;     // gb race name -> body bases ("any" for the rest)
    std::map<std::string, std::string> forms;    // named forms: risenShader, shadowmark, conjure spells...
};
NightData loadNightData(const std::filesystem::path& folder);

// INI [NightCrimes].
struct NightRules {
    bool enabled = true;
    bool live = true;                   // events play in front of the player (off: always resolved off-screen)
    float rate = 1;                     // scales every behaviour's perDay
    bool graveRobbing = true, thralls = true, abductions = true, atronachs = true, falmer = true, cannibals = true,
         burglary = true, protection = true, assassins = true, justiciars = true, informants = true;
};

// Someone carried off and held at a keep (warlocks: Fellglow; Thalmor: Northwatch; cannibals: Reachcliff). The Falmer's
// captives go to World::hiveCaptives (the player-defeat code knows the hives). Saved.
struct Taken {
    PersonId who = kNoPerson;           // a named person, or none (`desc`)
    std::string desc;                   // "a traveller from Whiterun"
    Race race = Race::Nord;
    bool female = false;
    OutfitId by = kNoOutfit;
    std::string keep;                   // outfit key of the keep in NightData::keeps
    PlannedId event = 0;
    std::int64_t since = 0, fateAt = 0; // when his fate is settled
    enum class Fate : std::uint8_t { Held, Changed, Dead, Released, Freed } fate = Fate::Held;
};

// One of the taken as the game places him at a keep (Simulation::takenAt).
struct TakenView {
    PersonId who = kNoPerson;
    std::string name;                   // his name, or "a traveller from Whiterun"
    std::uint32_t gameBase = 0;         // his own actor base (0 = a commoner stand-in by race and sex)
    Race race = Race::Nord;
    bool female = false;
    bool changed = false;               // the warlocks' experiments: he fights whoever comes in
};

// A paid informant of the Thalmor in a town. Saved.
struct ThalmorInformant {
    PersonId who = kNoPerson;
    std::string town, hold;
    std::int64_t since = 0;
    int named = 0, falsely = 0;         // people he gave up, and how many of them never kept Talos
    bool exposed = false;
};

// For the menu and rumours: what a player could learn of a behaviour (who does it, where, when).
struct NightPattern {
    std::string behaviour, outfitKey, outfitName;
    std::string what;                   // "rob the Halls of the Dead of their fresh dead"
    std::string when;                   // "between 23:00 and 4:00"
    std::vector<std::string> places;    // where it has struck lately, newest first
    int times = 0;                      // how often in the last 30 days
};

// A person's night facts for the menu ("raised from his grave by Malkoran", "taken to Northwatch", "Thalmor informant").
struct NightView {
    std::vector<std::string> facts;
};

}  // namespace gb
