#pragma once
// Gear progression (docs/DESIGN.md "Gear"): outfits and their people re-arm over time. An outfit's armoury is the
// standard its men wear; each person rides above or below it by his own luck (jobs, loot, a Power's gift, being robbed).
// Plain data, no Skyrim types: the game layer turns a Loadout into items.
#include "gb/types.h"

#include <map>

namespace gb {

// ---- data/gear.json -------------------------------------------------------------------------------------------------

struct GearTier {
    std::string name;                              // "steel plate": what the chronicle and the menu call it
    int rank = 0;                                  // on the scale of materialRanks (what the plugin compares worn pieces with)
    std::string requiresPlugin;                       // a master the tier needs ("Dawnguard.esm"); the plugin cuts the line here
    std::vector<std::string> items;                // per piece: "A|B|C" alternatives (editor IDs or "Plugin.esp:01ABCD")
    std::vector<std::string> materials;            // material keywords a modded piece may stand in with (empty: uniform)
    std::string armor;                             // "light" | "heavy" | "clothes": what it trains (world_levels.cpp); "" = by materials, then the line's
    std::map<Race, std::vector<std::string>> byRace;  // a people's own pieces at this tier (Orcs in orcish)
};

// The piece a looter takes off one of this line's dead and wears to show it (by tier; the last one for higher tiers).
struct GearSpoilDef {
    std::string item;                              // editor ID
    std::string look;                              // "an Imperial helmet"
};

struct GearLine {
    std::string key, name;
    bool weaponsOnly = false;                      // never touches armour (guards keep their hold's uniform)
    std::string armor;                             // "light" | "heavy" | "clothes": the line's armour, for tiers that don't say
    // A strict uniform (the Legion, the Thalmor...): its people wear no armour but their own faction's, at any tier: no
    // spoils off other factions, no modded stand-ins, a trophy of the player's only if it is their own faction's armour.
    bool uniform = false;
    std::vector<GearTier> tiers;
    std::vector<GearSpoilDef> spoils;
    bool hasItem(std::string_view item) const;     // any tier, any people
};

// How one outfit (or kind, or the outfitless) uses a line.
struct GearRule {
    bool none = false;                             // no gear progression (dragons, Rieklings, the Powers)
    std::string line;
    float start = 1.0f;                            // armoury at world start (a tier index, fractional)
    int cap = 2;                                   // highest tier its soldiers reach
    int officerCap = -1;                           // captains and lieutenants (-1 = cap)
    int leaderCap = -1;                            // the leader (-1 = officerCap)
    std::map<Race, std::string> races;             // a people within it climbs its own line instead (Dunmer Reavers in chitin)
};

struct GearData {
    bool loaded = false;
    std::map<std::string, GearLine> lines;
    std::map<std::string, GearRule> outfits;       // by outfit key
    GearRule holdGuards;                           // every hold_* outfit
    std::map<OutfitKind, GearRule> kinds;          // outfits not named
    GearRule loner;                                // people with no outfit
    std::map<std::string, int> materialRanks;      // keyword -> rank (the plugin's view of what someone already wears)
    std::map<std::string, std::string> blessings;  // deity -> words ({} = his name); "default"
    std::map<std::string, std::string> forms;      // data/gear_forms.json: editor ID -> "Plugin.esm:localID"
    // Filled by the game layer once the load order is known: each line's items as runtime form IDs (a uniform line uses
    // it to tell its own faction's armour among the player's things). Not in the file.
    std::map<std::string, std::vector<std::uint32_t>> lineForms;
};

// ---- saved state ----------------------------------------------------------------------------------------------------

// A piece taken off a rival he killed, worn over his own kit in that slot: a Forsworn in a Legion helmet. It shows.
struct GearSpoil {
    std::string item;                              // editor ID (or form string) of the piece
    std::string look;                              // "an Imperial helmet"
    std::string from;                              // "a Legion soldier he killed near Karthwasten"
    std::int64_t hour = 0;
};

struct PersonGear {
    int edge = 0;                                  // his own steps above (or below) his outfit's standard
    float xp = 0;                                  // toward the next step up (0..1)
    std::int64_t lastUp = 0;                       // last step up (gradual: one step per rules::kGearStepDays at most)
    bool blessed = false;                          // his patron's gift (once)
    std::vector<GearSpoil> spoils;                 // at most rules::kMaxSpoils
    int shown = -1;                                // the worn tier the chronicle last spoke of (-1 = never)
};

struct OutfitGear {
    float armoury = -1;                            // the standard its men wear, as a tier index (-1 = not set yet)
    std::int64_t lastRefit = 0;                    // last time it spent coin on arms
    int spent = 0;                                 // septims spent on arms since world start
    int fund = 0;                                  // contract coin set aside for arms (part of its money)
    int shown = -1;                                // the standard the chronicle last spoke of
};

// ---- across the seam ------------------------------------------------------------------------------------------------

// What a person wears when the game places him (SpawnRequest::gear) or when an actor of his loads in.
struct Loadout {
    int tier = -1;                                 // -1: leave the actor as the game made him
    int rank = 0;                                  // the tier's rank (compare with materialRanks)
    std::string line, tierName;
    bool weaponsOnly = false;
    bool uniform = false;                          // wear no armour that isn't in uniformItems (or his own default outfit)
    std::vector<std::string> uniformItems;         // every item of his line, all tiers: his own faction's armour
    bool downgrade = false;                        // he has fallen below what the game gave him: worse pieces may replace better
    std::vector<std::string> items;                // one per piece, already chosen (editor IDs or "Plugin.esp:01ABCD")
    std::vector<std::string> materials;            // keywords a modded piece may stand in with
    std::vector<std::string> spoils;               // pieces off rivals, worn over his own in that slot
    std::vector<std::uint32_t> trophies;           // the player's own things he wears (runtime form IDs; given via giveItems)
    std::uint32_t seed = 0;                        // stable per person: the same picks every time
    std::uint32_t revision = 0;                    // changes whenever any of the above does
};

// For the menu and the console.
struct GearView {
    std::string line;                              // "outlaw's kit"
    std::string tier;                              // "steel"
    int tierIndex = -1, maxTier = 0;
    std::string standard;                          // the outfit's standard ("steel" for the gang), "" if outfitless
    std::vector<std::string> trophies;             // "your Ebony Helmet"
    std::vector<std::string> spoils;               // "an Imperial helmet (off a Legion soldier he killed near Karthwasten)"
    std::string note;                              // "re-armed 12 days ago", "blessed by Malacath", "robbed bare"
};

}  // namespace gb
