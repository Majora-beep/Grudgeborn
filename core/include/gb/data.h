#pragma once
// Static data the world is seeded from (data/*.json). Mod-editable.
#include "gb/alife.h"
#include "gb/carts.h"
#include "gb/minds.h"
#include "gb/alliance.h"
#include "gb/checkpoint.h"
#include "gb/alignment.h"
#include "gb/defeat.h"
#include "gb/gear.h"
#include "gb/hunts.h"
#include "gb/jobs.h"
#include "gb/kidnap.h"
#include "gb/nightcrimes.h"
#include "gb/membership.h"
#include "gb/outfit.h"
#include "gb/plan.h"
#include "gb/politics.h"
#include "gb/raids.h"
#include "gb/recruit.h"
#include "gb/renown.h"
#include "gb/witness.h"
#include "gb/vampire.h"
#include "gb/story.h"
#include "gb/taunts.h"
#include "gb/titles.h"
#include "gb/townsfolk.h"

#include <filesystem>
#include <map>
#include <optional>

namespace gb {

struct OutfitDef {
    Outfit outfit;                      // template: key, name, kind, factions, holds, races, flags
    int startMen = 20;
    int startMoney = 500;
    float backing = -1.0f;              // share of both it is never long without (World::safeguardDaily); < 0 = by its kind
    int startSupplies = 60;
    int officers = 6;                   // named officers (captains + lieutenants) at world start
    int soldiers = 10;                  // named soldiers at world start
    std::vector<std::string> trades;    // jobs his men had before
};

// One race's names (names.json). Optional parts are empty when the race does not use them.
struct NameSet {
    std::vector<std::string> male, female, surnames, epithets;
    float surnameChance = 0.85f, epithetChance = 0.12f;
    // Patronymic: "{f}" is the father's first name ("{f}-Son", "gro-{f}"); patronymicChance 0 = never.
    float patronymicChance = 0;
    std::string patronymicMale, patronymicFemale;
    std::string surnameMale = "{s}", surnameFemale = "{s}";  // "{s}" is the surname ("gra-{s}")
    // Khajiit: rank prefix (0 common, 1 officer, 2 leader) on a lower-case stem, sometimes a suffix ("Ri'zahjar-dar").
    std::vector<std::string> maleStems, femaleStems, suffixes;
    std::vector<std::string> prefixes[3];
    float prefixChance = 0, suffixChance = 0;
    // Argonian deed-names: go + where ("Wades-In-Reeds") or do + what ("Counts-Every-Debt").
    std::vector<std::string> deedGo, deedWhere, deedDo, deedWhat;
    float deedChance = 0;
};

// Epithets every race can get (names.json "Common").
struct CommonNames {
    std::vector<std::string> epithets;                   // earned by some deed
    std::map<std::string, std::vector<std::string>> temper;    // by toString(Temper)
    std::map<std::string, std::vector<std::string>> injuries;  // by injury key (scar, eye, limp, hand, jaw, burn)
    // Which game NPCs the pools may rename (names.json "Common" "generic"): only those whose own name is a role. A name
    // with one of these words in it ("Bandit Marauder", "Whiterun Guard"), or one that `sharedBy` or more NPC bases in the
    // load order carry, is a role; any other name is the NPC's own and stays, unique flag or not.
    std::vector<std::string> genericWords;
    int genericSharedBy = 3;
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
    CommonNames commonNames;
    std::vector<std::string> holds;
    std::map<std::string, std::vector<std::string>> holdTowns;  // hold -> towns in it
    std::vector<std::string> divines, princes;
    struct QuestStep { std::string quest, title; };
    std::vector<QuestStep> mainQuest;  // in order (world.json "mainQuest"); the player's page tracks how far he got
    // Couriers: each hold's seat on a 0..100 map of Skyrim (x east, y south), and holds across the sea.
    std::map<std::string, std::pair<float, float>> holdMap;
    std::vector<std::string> islandHolds;
    std::vector<WipeTitleRule> wipeTitles;
    AllianceData alliances;             // alliances.json (docs/DESIGN.md "Alliances")
    DefeatData defeat;                  // data/defeat.json (optional)
    NightData night;                    // data/nightcrimes.json (optional): the night crimes' places and settings
    RenownData renown;                  // data/renown.json (optional)
    GearData gear;                      // data/gear.json + gear_forms.json (optional: no file, no gear progression)
    CheckpointData checkpoints;         // checkpoints.json + checkpoint_sites.json (optional: none, no checkpoints)
    JobsData jobs;                      // jobs.json (optional)
    ActionData actions;                 // actions.json (optional): places and forms for planned events (gb/plan.h)
    WitnessData witness;                // witness.json: clues investigators read (optional file)
    VampireData vampires;               // vampires.json (optional)
    PoliticsData politics;              // politics.json (optional)
    RaidData raids;                     // raids.json (optional; world_raids.cpp)
    HuntsData hunts;                    // hunts.json (optional)
    AlignData align;                    // alignment.json (optional: no file, no reputation system)
    RecruitData recruit;                // recruitment.json (optional)
    MembershipData membership;          // membership.json (optional): outfits the player can join
    StoryData story;                    // player_story.json (optional): the player's own story (gb/story.h)
    TauntData taunts;                   // taunts.json (optional): what nemeses say to the player
    MindData minds;                     // minds.json (optional): what the people you meet say and do (gb/minds.h)
    TitleData titles;                   // titles.json (optional): the titles the player can wear (gb/titles.h)
    StreetData street;                  // street.json (optional): market days, festivals, stalls (world_street.cpp)
    CartData carts;                     // carts.json (optional): who sends carts, and with what (gb/carts.h)
    AlifeData alife;                    // alife.json + alife_graph.json (optional: either missing, no A-Life)
    KidnapData kidnap;                  // kidnap.json (optional): bandit lairs, items an ultimatum asks for (world_kidnap.cpp)
    TownsfolkData townsfolk;            // townsfolk.json (optional): more people in the towns (gb/townsfolk.h)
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
