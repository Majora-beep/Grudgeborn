#pragma once
// Hunts and beasts (world_hunts.cpp), built on the shared planned events (gb/planned.h):
//   - the Hunters of Hircine and the Frostmoon pack: Great Hunts on the nights both moons are full, with omens before
//     (livestock torn apart at the farms);
//   - the Silver Hand: hunting known werewolves by name, trophies, raids on the Companions' people;
//   - the Companions: the Jarls' monster-hunting contracts (world_jobs.cpp) carried out at a real lair or camp, and the
//     Circle hunting in beast form on full moons;
//   - the Forsworn: a fallen chief or a nemesis the player killed raised as a Briarheart by a hagraven coven, and raids on
//     Karthwasten and the Reach's mines.
// Data in data/hunts.json, tuning in core/src/rules_hunts.h, the game side in plugin/src/hunts.cpp.
#include "gb/planned.h"
#include "gb/types.h"

#include <filesystem>
#include <map>
#include <string>
#include <vector>

namespace gb {

// What the hunts know of one person (saved in the "hunts" block, only for people with something in it).
struct HuntMark {
    bool beast = false;                 // a werewolf (or werebear): Hircine's blood
    std::string blood;                  // where it came from: "the Frostmoon pack", "the Circle", "Hircine's gift"
    std::int64_t bloodSince = 0;
    bool exposed = false;               // the Silver Hand knows his name and what he is
    std::int64_t exposedAt = 0;
    std::string exposedHow;             // "seen changing on the full moon near Whiterun"
    int beastHunts = 0, beastKills = 0; // full-moon hunts in beast form, and the people he took
    bool briarheart = false;            // raised by a hagraven with a briar heart
    std::int64_t raisedAt = 0;
    std::string raisedAtPlace;
    bool riteFoiled = false;            // the rite to raise him was stopped: he stays dead
    bool riteWeighed = false;           // a coven has weighed raising him (once per fallen man)
    bool hunted = false;                // marked as the prey of a Great Hunt (lived through one)
    std::string trophyAt;               // his pelt hangs in this Silver Hand camp
    bool any() const {
        return beast || exposed || beastHunts || briarheart || riteFoiled || hunted || !trophyAt.empty();
    }
};

// How a hold takes the hunts and raids. Fear rises with what folk find and fades by the day.
struct HuntAlarm {
    float fear = 0;                     // 0..1
    std::int64_t guardsUntil = 0;       // guards on the doors, watchmen at the mines: raids there go worse
    std::string why;                    // the last thing that frightened them
};

// A trophy in a Silver Hand camp.
struct Trophy {
    PersonId who = kNoPerson;
    std::string name, camp;             // whose pelt, where it hangs
    std::int64_t hour = 0;
};

// How a live hunt ended, as the hunts read a PlannedReport (World::huntEnd). live false: settled off-screen (the window
// passed, the game could not stage it, or the player left part-way).
struct HuntEnd {
    bool live = false;
    bool succeeded = false;             // the doers did what they came for
    bool foiled = false;                // they were driven off or killed
    bool playerHelped = false;          // the player fought on the prey's side
    bool playerJoined = false;          // ...or on the doers' side
};

// INI [Hunts].
struct HuntRules {
    bool enabled = true;
    bool greatHunts = true;             // Hircine's hunters and the Frostmoon pack on full moons
    bool playerPrey = true;             // ...who may choose the player as their prey
    bool omens = true;                  // livestock torn apart in the days before
    bool silverHand = true;             // werewolf hunts, trophies, raids on the Companions
    bool companionContracts = true;     // the Companions' contracts at real lairs and camps
    bool circleHunts = true;            // the Circle in beast form on full moons
    bool briarhearts = true;            // hagravens raising the fallen with briar hearts
    bool forswornRaids = true;          // raids on Karthwasten and the Reach's mines
    float rate = 1;                     // scales how often every hunt and raid is planned
    float moonDayOffset = 0;            // the game's GameDaysPassed minus the sim's day count (the plugin sets it)
};

// data/hunts.json.
struct HuntsData {
    bool loaded = false;
    int moonPhaseDays = 3;                               // the climate's moon phase length (Skyrim.esm SkyrimClimate: 3)
    std::vector<std::string> greatHunters;               // outfit keys holding Great Hunts
    std::vector<std::string> beastOutfits;               // outfit keys whose every member carries the beast blood
    std::map<std::string, float> beastShare;             // outfit key -> share of its members with the blood (the Hunters)
    std::string silverHand, companions, forsworn;        // outfit keys
    bool circleBlood = true;                             // the Companions' officers carry the blood (until npc-recruitment's hook)
    std::map<std::string, std::vector<Spot>> grounds;    // hold -> hunting grounds in the wilds
    std::map<std::string, std::vector<Spot>> roads;      // hold -> road stretches (ambushes on the road)
    std::map<std::string, std::vector<Spot>> farms;      // hold -> farms (livestock)
    std::vector<std::string> livestock;                  // "two goats", "a milk cow"
    std::vector<std::string> contractTypes;              // the Companions' job types carried out as planned events
    std::map<std::string, std::vector<Spot>> lairs;      // job type -> lairs (giant camps, troll dens) for jobs with no camp
    std::vector<Spot> raidTargets;                       // Karthwasten and the Reach's mines
    std::vector<bool> raidMine;                          // ...which of them are mines (hunts.json kind "mine")
    std::vector<std::string> raidVictims;                // "a miner", "a smelter's boy" (never a child: these are grown)
    std::vector<std::string> covens;                     // camps (camps.json names) where a hagraven coven keeps its rites
    // in game (plugin): every editor ID and form checked against the masters
    std::string werewolfBase;                            // LVLN for a beast in the wild ("LCharWerewolf")
    std::string hagravenBase;                            // NPC_ for the coven's hagraven
    std::string briarAbility;                            // SPEL the raised man carries ("AbForswornBriarHeart")
    std::string trophyForm, briarHeartForm;              // the pelt and the heart, "Skyrim.esm:0FE6A9"
    std::vector<std::string> livestockBases;             // NPC_ laid out torn open at a farm (cow, goat)
};
HuntsData loadHuntsData(const std::filesystem::path& folder);

// For the menu: what the hunts say about a person.
struct HuntView {
    bool beast = false, exposed = false, briarheart = false, hunted = false;
    std::vector<std::string> facts;     // "carries the beast blood (the Circle)", "raised with a briar heart at Lost Valley Redoubt"
};

}  // namespace gb
