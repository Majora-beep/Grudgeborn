#pragma once
// Static data the world is seeded from (data/*.json). Mod-editable.
#include "gb/outfit.h"
#include "gb/witness.h"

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

struct WorldData {
    std::vector<OutfitDef> outfits;
    std::vector<Camp> camps;            // holder given by outfit key below
    std::vector<std::string> campHolders;
    std::vector<std::string> dwellers;  // camps.json "dwellers": keep to the dark (only hive/ruin camps; no one else takes a hive)
    std::vector<std::string> outlaws;   // camps.json "outlaws": killing their men is no crime; lawful outfits raid their camps
    std::vector<std::pair<std::pair<std::string, std::string>, float>> relations;  // (keyA,keyB) -> value
    std::map<Race, NameSet> names;
    std::vector<std::string> holds;
    std::map<std::string, std::vector<std::string>> holdTowns;  // hold -> towns in it
    std::vector<std::string> divines, princes;
    struct QuestStep { std::string quest, title; };
    std::vector<QuestStep> mainQuest;  // in order (world.json "mainQuest"); the player's page tracks how far he got
    // Couriers: each hold's seat on a 0..100 map of Skyrim (x east, y south), and holds across the sea.
    std::map<std::string, std::pair<float, float>> holdMap;
    std::vector<std::string> islandHolds;
    WitnessData witness;                // witness.json: clues investigators read (optional file)
};

// Loads outfits.json, camps.json and names.json from a folder. Throws std::runtime_error with the file and reason.
WorldData loadWorldData(const std::filesystem::path& folder);

std::optional<Race> raceFromString(std::string_view);

}  // namespace gb
