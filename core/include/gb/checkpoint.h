#pragma once
// Checkpoints and roadblocks (world_checkpoints.cpp, docs/DESIGN.md "Checkpoints"): outfits at war post men on the roads
// around their ground, more as the war worsens, fewer as it cools, none in peace. Real places from
// data/checkpoint_sites.json (tools/resolve_checkpoints.py), who may and how strictly from data/checkpoints.json.
#include "gb/types.h"

#include <cstdint>
#include <filesystem>
#include <map>
#include <string>
#include <vector>

namespace gb {

// ---- data ------------------------------------------------------------------------------------------------------------

// A real place on the roads (data/checkpoint_sites.json). Forms are "Plugin.esm:XXXXXX".
struct CheckpointSite {
    std::string key;                    // "whiterun_junction3"
    std::string name;                   // "the crossroads by Pelagia Farm"
    std::string kind;                   // gate | town | approach | junction | bridge
    std::string hold;
    std::string world, ref;             // the worldspace, and the vanilla reference the post stands beside
    float x = 0, y = 0, z = 0, angle = 0;
    std::vector<std::string> roads;     // towns its signpost names
    std::string nearby;                 // the nearest named place ("near" in the json; near is a Windows macro)
    int border = 99;                    // cells from another hold's ground: low = a road into the hold
    std::vector<std::string> camps;     // data/camps.json camps within reach
    std::vector<std::string> quests;    // while one runs, the game places no post here
};

// Who may set up checkpoints, and how (data/checkpoints.json "outfits").
struct CheckpointRule {
    std::string outfit;                 // outfits.json key
    bool law = false;                   // the hold's own guard: arrests the wanted
    float strictness = 0.5f;            // 0..1
    int toll = 0;
    std::vector<std::string> seeks;     // wanted | skooma | stolen | enemy | talos
    std::vector<std::string> holds;     // only these of its ground (empty = all)
    bool nearCamps = false;             // only sites near its own camps
    std::vector<std::string> colours;   // armour its men wear
    std::map<std::string, std::string> soldiers;  // "imperial" / "sons" / "any" -> actor base
    std::string tent;                   // props key
    std::string halt;                   // the guard's first words
    bool seeksAny(std::string_view what) const;
};

struct CheckpointData {
    bool loaded = false;
    std::vector<CheckpointSite> sites;
    std::map<std::string, CheckpointRule> rules;  // by outfit key
    std::map<std::string, std::string> props;
    std::map<std::string, std::vector<std::string>> contraband;  // "skooma", "talos" -> forms
    std::map<std::string, std::string> crime;  // hold -> its crime faction (the bounty a law post looks at)
    const CheckpointSite* site(std::string_view key) const;
};
// data/checkpoints.json + checkpoint_sites.json in the folder; either missing: loaded = false (no checkpoints).
CheckpointData loadCheckpointData(const std::filesystem::path& folder);

// ---- the world's posts (saved) ------------------------------------------------------------------------------------

enum class PostState : std::uint8_t {
    Manned,      // standing
    Lifted,      // taken down: the war cooled or ended
    Abandoned,   // left for want of men, or the ground was lost
    Overrun,     // the enemy (or the player) took it
};
std::string_view toString(PostState);

// The enemy means to fall on a post: planned ahead, with a window (resolved off-screen when the window passes, unless the
// player is there: then the game plays it and reports the end). A minimal plan of its own until the shared planned-event
// model lands (docs/DESIGN.md "Checkpoints", "Raids").
struct PostRaid {
    OutfitId by = kNoOutfit;
    std::int64_t start = 0, end = 0;    // the window
    int men = 0;                        // raiders (unnamed)
    std::vector<PersonId> leaders;      // named raiders
    bool live = false;                  // the game is playing it
};

struct CheckpointPost {
    std::uint32_t id = 0;
    OutfitId outfit = kNoOutfit;
    WarId war = 0;                      // the war it was set up for
    std::string site;                   // CheckpointSite key
    std::string hold;
    int men = 0;                        // committed from the outfit's men
    std::vector<PersonId> garrison;     // named men standing it (a lieutenant or soldiers)
    PostState state = PostState::Manned;
    std::int64_t since = 0, ended = 0;
    float strictness = 0.5f;            // the rule's, raised by the war's heat
    PostRaid raid;                      // raid.by == kNoOutfit: none planned
    // what it has done
    int stopped = 0, searched = 0, turnedBack = 0, arrested = 0, seized = 0, caught = 0, tolls = 0;
    bool manned() const { return state == PostState::Manned; }
};

// How bad the war is on one outfit's ground in one hold (recomputed daily; for the menu and tests).
struct WarSeverity {
    OutfitId outfit = kNoOutfit;
    std::string hold;
    float value = 0;                    // 0..100
    WarId war = 0;                      // the war that drives it
    int wanted = 0;                     // posts it calls for
};

// ---- the player at a post (the seam) ---------------------------------------------------------------------------------

// What the game sees of the player when a guard stops him.
struct CheckpointFacts {
    int bounty = 0;                     // in the post's hold (its crime faction)
    bool skooma = false;                // carries skooma
    int stolen = 0;                     // stolen items carried
    bool talos = false;                 // wears an Amulet of Talos
    std::string wearing;                // outfit key whose colours he wears ("" = none of note)
    std::vector<std::string> member;    // outfit keys whose game factions he is in (joined the Legion...)
    int gold = 0;
    float speech = 15;                  // Speech skill
    bool thane = false;                 // thane of the post's hold (the game's word)
};

enum class CheckpointDemand : std::uint8_t {
    Wave,      // waved through
    Toll,      // pay the toll to pass
    Search,    // submit to a search
    Arrest,    // wanted: pay the bounty, go to jail, or resist
    Attack,    // enemies: they fight
};
std::string_view toString(CheckpointDemand);

enum class CheckpointOption : std::uint8_t { Pay, Bribe, Persuade, Submit, PayBounty, Jail, TurnBack, Refuse, Pass };
std::string_view toString(CheckpointOption);

struct CheckpointOffer {
    std::uint32_t post = 0;
    CheckpointDemand demand = CheckpointDemand::Wave;
    std::string line;                   // what the guard says
    int toll = 0, bribe = 0, bounty = 0;
    int persuade = 0;                   // Speech needed for even odds
    std::vector<CheckpointOption> options;  // in menu order
};

struct CheckpointOutcome {
    bool pass = false;                  // let through
    bool turnedBack = false;            // sent back the way he came
    bool hostile = false;               // they fight
    bool jail = false;                  // the game sends him to the hold's jail
    bool payBounty = false;             // the game takes the bounty (crime gold)
    int goldTaken = 0;                  // toll, bribe or fine out of his purse
    std::vector<std::string> confiscate;  // contraband kinds taken: skooma, stolen, talos
    std::string text;
};

// A post as the game needs it.
struct CheckpointView {
    std::uint32_t id = 0;
    std::string outfitKey, outfitName;
    CheckpointSite site;
    float strictness = 0;
    int toll = 0;
    int men = 0;                        // soldiers to stand there (capped by the game)
    std::string soldier;                // actor base for its unnamed men ("Plugin.esm:XXXXXX"; "" = forms.json spawnBases)
    bool hostile = false;               // they fall on the player on sight
    bool raidLive = false;              // a raid's window is open now: the game may play it
    std::string raiderKey;
    int raiders = 0;
};

// What happened at a post in the game.
struct CheckpointEvent {
    enum class Kind : std::uint8_t {
        Overrun,      // its garrison dead or fled (byPlayer: the player's doing)
        RaidLive,     // the game began playing a planned raid
        RaidEnded,    // ...and it ended: held = the post stood
        Sneaked,      // the player went round it unseen
    };
    Kind kind = Kind::Overrun;
    std::uint32_t post = 0;
    bool byPlayer = false;
    bool held = false;
};

}  // namespace gb
