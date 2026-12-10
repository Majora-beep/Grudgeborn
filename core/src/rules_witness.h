#pragma once
// Tuning for witnesses, search parties and investigations (world_witness.cpp, docs/DESIGN.md "Witnesses and
// investigations"). Hours are game hours; weights are relative to kUnknown (the "nobody can tell" side of the scale).
#include "gb/types.h"

#include <array>

namespace gb::rules::witness {

// ---- who tells, and when ----
constexpr std::int64_t kComradeHours = 1;             // his own people tell as soon as the fight is over (if one lives)
constexpr int kBystanderHoursMin = 2, kBystanderHoursMax = 6;  // a bystander walks to them (on their ground)
constexpr float kBystanderTravelShare = 0.5f;         // ...plus this share of the courier's hours when they are far off
constexpr float kFacelessConfidence = 0.0f;           // a faceless report only starts an investigation (no certainty)
constexpr float kWitnessConfidence = 0.9f;            // a stranger's word: nearly sure
constexpr float kHatesVictimRelation = -30;           // a bystander whose outfit hates the victim's keeps quiet

// ---- missing ----
// Hours before his people miss him, by rank (Leader, Captain, Lieutenant, Soldier, no rank: kin only).
constexpr std::array<std::array<int, 2>, 5> kMissHours{ { { 6, 12 }, { 12, 24 }, { 24, 48 }, { 48, 96 }, { 72, 144 } } };
constexpr float kAwayShare = 0.5f;                    // dead off their ground: + this share of the courier's hours
constexpr std::int64_t kAwayRetryHours = 24;
constexpr std::int64_t kGroupHours = 48;              // others missing there this soon go with the same search party          // the outfit is out of Skyrim: look again a day later

// ---- the search ----
constexpr int kPartyMin = 2, kPartyMax = 4;           // men sent
constexpr float kTravelShare = 0.6f;                  // of the courier's hours from their nearest ground
constexpr int kNearTravelMin = 1, kNearTravelMax = 4;  // on their own ground
constexpr int kSearchHoursMin = 2, kSearchHoursMax = 12;
constexpr float kFind = 0.8f;                         // chance per try to find a body left where it fell
constexpr float kFindTown = 0.98f, kFindInterior = 0.85f;
constexpr float kFindHidden = 0.3f;                   // dragged away and hidden
constexpr float kFindKin = 0.55f;                     // no outfit: kin and passers-by
constexpr int kMaxTries = 3;
constexpr int kRetryHoursMin = 12, kRetryHoursMax = 36;
constexpr float kEatenPerDay = 0.15f;                 // out in the wilds, beasts get to a body
constexpr std::int64_t kInGameGrace = 12;             // the game's party never arrived (player left): the sim decides
constexpr float kLostBlame = 0.25f;                   // never found: they may still suspect a rival

// ---- the investigation ----
constexpr float kUnknown = 3.0f;                      // nobody can tell
constexpr float kUnknownEaten = 2.0f;
constexpr float kPlayerBase = 0.3f;
constexpr float kFeudNemesis = 2.5f;                  // he hunted the player (or held a grudge): everyone knew
constexpr float kFeudGrudge = 40;
constexpr float kHeatSome = 1.0f, kHeatHigh = 2.0f;   // the outfit already has a quarrel with the player (heat 30 / 60)
constexpr float kSighting = 1.2f;                     // per person who saw the player near (up to kSightingCap)
constexpr int kSightingCap = 3;
constexpr float kTownVisit = 0.8f;                    // the player walked through a town of that hold within kTownWindow
constexpr std::int64_t kTownWindow = 48;
constexpr float kSeenAtBody = 5.0f;                   // the search party found the player at the body
constexpr float kFaceless = 1.5f;                     // "a hooded stranger": the stranger in the hold is the player
constexpr float kStyle = 1.5f;                        // the wounds match how the player is known to fight (share 0..1)
constexpr float kStyleKnownHeat = 15;                 // ...if they have heard of him (heat, or a name in the hold)
constexpr float kFameStep = 0.5f, kFameCap = 8;       // a weapon known to be the player's
constexpr float kFameConfidence = 0.8f;               // a kill this sure makes the weapon better known
constexpr float kEatenWeapon = 0.4f;                  // wounds torn by beasts: the weapon is harder to read
constexpr float kAmmoTakenWeapon = 0.5f;              // the arrows pulled out: only the wound is left
// Other outfits.
constexpr float kWar = 3.0f;
constexpr float kHostileFrom = -40, kHostileDiv = 30;  // relation below -40: (−rel − 40) / 30
constexpr float kGrievanceDiv = 50;
constexpr float kGround = 0.6f;                       // they hold ground in that hold
constexpr float kNoGroundFrame = 0.5f;                // a signature pointing at an outfit far from here
constexpr float kLootedOutlaws = 1.0f;                // the body was robbed: bandits
constexpr float kMinSuspect = 0.3f;
constexpr float kMagicNonMage = 0.5f;                 // spell wounds: most outfits fight with steel
// Investigators.
constexpr float kWitsScale = 0.4f;                    // clue weights × (1 + wits × this)
constexpr float kCovert = 0.3f;                       // spies read a scene better
// A frame that falls apart: a signature names an outfit with no ground here and no quarrel with them.
constexpr float kSeeThroughWits = 0.2f;               // only a sharp investigator (or spies) notices
constexpr float kSeeThrough = 0.5f;
constexpr float kSeeThroughToPlayer = 0.6f;           // share of the frame's weight that turns on the player
// Confidence when the player is blamed: his weight over everyone's (unknown counts half), clamped.
constexpr float kConfidenceMin = 0.25f;
// Blaming another outfit.
constexpr float kBlameRelation = 15, kBlameGrievance = 20;
constexpr float kBlameWarChance = 0.25f;              // ...if relations sink below kBlameWarBelow
constexpr float kBlameWarBelow = -50;
constexpr std::int64_t kForgetDays = 60;              // settled cases are dropped after this

}  // namespace gb::rules::witness
