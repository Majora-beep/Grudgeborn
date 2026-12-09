#pragma once
#include "gb/types.h"

#include <map>

namespace gb {

// What a game quest's outcome does to an outfit (from outfits.json "questRules"). Example: the Alik'r leave Skyrim with
// Saadia when the player sides with them (MS08 stage 201), and scatter when he kills Kematu (stage 200).
struct QuestRule {
    std::string quest;                  // quest editor ID ("MS08")
    int stage = 0;                      // the stage that means this outcome
    // Leave / Break: see below. LastStand: a wipeable outfit goes to ground (world_wipeout.cpp). Wipe: the quest itself
    // destroyed it (DBDestroy). LeaderDies: the quest's own leader died at the player's hand (MS02 250, Madanach).
    enum class Effect : std::uint8_t { Leave, Break, LastStand, Wipe, LeaderDies } effect = Effect::Leave;
    bool leaderDies = false;            // LastStand: the leader fell in the quest that broke them (Harkon)
    std::string global;                 // only when this game global has globalValue (checked by the plugin, which knows
    float globalValue = 0;              // the game; DLC1PlayingVampireLine tells the two Dawnguard endings apart)
    std::string text;                   // chronicle line when it happens
    std::string awayTo;                 // Leave: where they go ("Hammerfell")
    int awayDaysMin = 0, awayDaysMax = 0;  // Leave: how long until they come back (0 = never)
    std::vector<std::string> returnHolds;  // Leave: ground on their return (empty = as before)
    std::string returnText;             // Leave: chronicle line on their return
    float avengerChance = 0;            // Break: chance a survivor swears vengeance on the player
};

// What follows a wipe-out, outfit by outfit (outfits.json "wipe" / "aftermath"). See docs/DESIGN.md "Wiped out by the player".
struct Aftermath {
    enum class Kind : std::uint8_t { Text, Strengthen, HitSquads, SetGlobal } kind = Kind::Text;
    std::string text;                   // chronicle line when it happens (HitSquads: when the first squad lands)
    std::string outfit;                 // Strengthen: who grows; HitSquads: whose look the squad spawns with
    int men = 0, supplies = 0;          // Strengthen
    std::string name, from;             // HitSquads: "Thalmor Justiciars", "Alinor"
    int afterDaysMin = 30, afterDaysMax = 90;   // HitSquads: the first one
    int everyDaysMin = 60, everyDaysMax = 150;  // HitSquads: then one every so often
    int times = 3;                      // HitSquads: how many in all
    int crewMin = 2, crewMax = 4;       // HitSquads
    std::string global;                 // SetGlobal: game global set on the wipe-out and put back on a resurgence
    float value = 0, restore = 0;
};

struct WipeRule {
    int floorMen = 3;                   // the sim never takes its men below this...
    int floorSeats = 2;                 // ...nor kills or retires a named member while this few are left
    float lastStandBelow = 0.25f;       // the player's losses take it under this share of its starting strength: last stand
    float strikeChance = 0.5f;          // in its last stand: one desperate strike at the player
    std::string fleeTo;                 // or it tries to leave Skyrim for good ("Alinor"); empty = it never runs
    float fleeChance = 0;
    int fleeDaysMin = 5, fleeDaysMax = 12;  // days in its last stand before it tries to run
    float avengerChance = 0.35f;        // a survivor swears vengeance (each, up to maxAvengers)
    int maxAvengers = 2;
    float campLoss = 0.34f;             // share of its strength lost when the player clears one of its camps
    std::string prince;                 // the Daedric Prince who notices (cults), for the Powers
    std::vector<std::string> patrons;   // outfits that hate the player for it beyond relations (keys; missing ones ignored)
    std::vector<std::string> grateful;  // outfits that thank the player beyond relations
    std::string lastStandText, wipedText, fledText, headline;
    std::string title;                  // what the grateful call the player afterwards ("" = "Bane of <name>")
    std::string foeTitle;               // what its friends and kin call him ("" = "Butcher of <name>")
    std::vector<std::string> rumours;   // tavern talk afterwards
    std::vector<Aftermath> aftermath;
    // Resurgence: off unless the data turns it on. A movement (not the same people) rises again years later.
    bool resurgence = false;
    int resurgeYearsMin = 5, resurgeYearsMax = 10;
    std::string resurgeText;
};

enum class WipeStage : std::uint8_t { Standing, LastStand, Wiped };

// Saved: where a wipeable outfit stands with the player.
struct WipeState {
    WipeStage stage = WipeStage::Standing;
    int playerLosses = 0;               // members lost to the player and his followers (named and unnamed)
    std::int64_t since = 0;             // last stand began
    std::int64_t strikeAt = 0;          // last stand: when the desperate strike comes (0 = no strike)
    bool struck = false;
    std::int64_t fleeAt = 0;            // last stand: when they try to run (0 = they won't)
    std::string lastCamp;               // last stand: the camp they pulled back to: clearing it is what finishes them
    bool cornered = false;              // last stand: every named member is dead; only the base is left to clear
    std::int64_t wipedHour = 0;
    bool byPlayer = false;              // wipedByPlayer
    bool fled = false;                  // ended by fleeing Skyrim rather than dying
    std::int64_t resurgeAt = 0;         // 0 = never
    int resurgences = 0;
    std::vector<std::string> formerHolds;  // ground it held when it fell (the vacuum, and a resurgence's ground)
};

// A faction that runs its own affairs: leader, officers, men, coin, supplies, ground.
struct Outfit {
    OutfitId id = kNoOutfit;
    std::string key;                    // "forsworn"
    std::string name;                   // "the Forsworn"
    OutfitKind kind = OutfitKind::Gang;
    std::vector<std::string> gameFactions;  // Skyrim faction editor IDs whose members belong here (any of them)
    std::vector<std::string> alsoFactions;  // ...and who are in every one of these too (guards: crime faction + IsGuardFaction)
    std::vector<std::string> holds;     // ground they claim
    std::vector<Race> races;            // who they recruit (weights by repetition)

    PersonId leader = kNoPerson;
    std::string loreLeader;             // the game's own leader (Madanach, Tullius...) if any
    bool loreLeaderLocked = true;       // lore leaders are met only in the game's quests
    bool provokedOnly = false;          // Legion, Vigilants...: never hunt the player unprovoked
    std::string storyWar;               // outfits sharing a story war ("civilwar", "dawnguard") fight it only in the game's quests
    std::vector<std::string> nameHints; // name fragments that pick this outfit when several share a game faction ("Reaver")
    std::string requiresPlugin;               // master/plugin it needs ("Dawnguard.esm"); dropped when that isn't loaded

    Agenda agenda = Agenda::Hold;
    OutfitId agendaTarget = kNoOutfit;

    int seatCaptains = 2, seatLieutenants = 4, namedSoldiers = 6;  // seats refilled at each shake-up (from the data)
    int men = 0;                        // fighting men beyond the named roster
    int menCap = 60;                    // most men it can keep
    int money = 0;
    int supplies = 0;                   // 0..100; below 25 they can't start a war
    float playerHeat = 0;               // notoriety score 0..100
    std::int64_t lastShakeup = 0;
    bool alive = true;

    std::vector<QuestRule> questRules;  // from the data
    std::vector<std::string> questsDone;  // "MS08:201" once applied (saved)
    std::int64_t awayUntil = 0;         // gone from Skyrim until this hour (-1 = for good); 0 = here
    std::string awayTo;
    bool away() const { return awayUntil != 0; }
    bool present() const { return alive && !away(); }

    // Wipe-out (world_wipeout.cpp). Only the player can finish a wipeable outfit; the others never die out at all.
    bool wipeable = false;              // from the data
    WipeRule wipe;                      // from the data
    WipeState fate;                     // saved
    float regard = 0;                   // -100..100: how it feels about the player beyond notoriety (saved)
    bool lastStand() const { return fate.stage == WipeStage::LastStand; }
    bool wipedByPlayer() const { return fate.stage == WipeStage::Wiped && fate.byPlayer; }

    Notoriety notoriety() const;
};

// How a pair of outfits feels. -100 blood feud .. +100 sworn allies.
struct Relation {
    float value = 0;
    float grievance = 0;                // remembered wrongs; slow to fade
    std::int64_t truceUntil = 0;
};

enum class WarGoal : std::uint8_t { TakeCamp, DriveOut, WinGround, Avenge, Exterminate };

struct War {
    WarId id = 0;
    OutfitId attacker = kNoOutfit, defender = kNoOutfit;
    WarGoal goal = WarGoal::WinGround;
    std::string hold;                   // contested ground
    float heat = 50;                    // 0..100; hotter = more battles
    std::int64_t started = 0;
    std::int64_t ended = 0;             // 0 while running
    int battles = 0;
    int deadAttacker = 0, deadDefender = 0;
    std::string outcome;
    bool running() const { return ended == 0; }
};

}  // namespace gb
