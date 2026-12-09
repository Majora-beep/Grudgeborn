#pragma once
#include "gb/types.h"

#include <map>

namespace gb {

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
