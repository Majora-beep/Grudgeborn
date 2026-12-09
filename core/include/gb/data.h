#pragma once
// Static data the world is seeded from (data/*.json). Mod-editable.
#include "gb/alignment.h"
#include "gb/defeat.h"
#include "gb/gear.h"
#include "gb/jobs.h"
#include "gb/outfit.h"
#include "gb/renown.h"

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
    std::vector<WipeTitleRule> wipeTitles;
    DefeatData defeat;                  // data/defeat.json (optional)
    RenownData renown;                  // data/renown.json (optional)
    GearData gear;                      // data/gear.json + gear_forms.json (optional: no file, no gear progression)
    JobsData jobs;                      // jobs.json (optional)
    AlignData align;                    // alignment.json (optional: no file, no light and dark)
};

// Loads outfits.json, camps.json and names.json from a folder. Throws std::runtime_error with the file and reason.
WorldData loadWorldData(const std::filesystem::path& folder);
// defeat.json alone; missing file or fields keep the defaults (core/src/rules_defeat.h).
DefeatData loadDefeatData(const std::filesystem::path& file);
// renown.json alone; missing file or fields keep the defaults (gb/renown.h).
RenownData loadRenownData(const std::filesystem::path& file);
// gear.json (+ gear_forms.json next to it) alone; missing file: an empty GearData (loaded = false).
GearData loadGearData(const std::filesystem::path& file);
// alignment.json alone; missing file: loaded = false.
AlignData loadAlignData(const std::filesystem::path& file);

std::optional<Race> raceFromString(std::string_view);

}  // namespace gb
