#pragma once
// Static data the world is seeded from (data/*.json). Mod-editable.
#include "gb/outfit.h"

#include <filesystem>
#include <map>
#include <optional>

namespace gb {

struct OutfitDef {
    Outfit outfit;                      // template: key, name, kind, factions, holds, races, flags
    int startMen = 20;
    int startMoney = 500;
    int startSupplies = 60;
    int officers = 6;                   // named officers (captains + lieutenants) at world start
    int soldiers = 10;                  // named soldiers at world start
    std::vector<std::string> trades;    // jobs his men had before
};

struct NameSet {
    std::vector<std::string> male, female, surnames, epithets;
};

// A title for wiping out several outfits (outfits.json "wipeTitles"): after `count` wipe-outs, or once every outfit in
// `all` that this load order has is gone (missing keys are skipped; at least two must be present).
struct WipeTitleRule {
    std::string title, text;
    int count = 0;
    std::vector<std::string> all;
};

struct WorldData {
    std::vector<OutfitDef> outfits;
    std::vector<Camp> camps;            // holder given by outfit key below
    std::vector<std::string> campHolders;
    std::vector<std::pair<std::pair<std::string, std::string>, float>> relations;  // (keyA,keyB) -> value
    std::map<Race, NameSet> names;
    std::vector<std::string> holds;
    std::map<std::string, std::vector<std::string>> holdTowns;  // hold -> towns in it
    std::vector<std::string> divines, princes;
    std::vector<WipeTitleRule> wipeTitles;
};

// Loads outfits.json, camps.json and names.json from a folder. Throws std::runtime_error with the file and reason.
WorldData loadWorldData(const std::filesystem::path& folder);

std::optional<Race> raceFromString(std::string_view);

}  // namespace gb
