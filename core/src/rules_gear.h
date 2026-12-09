#pragma once
// Gear progression tuning (world_gear.cpp). Gradual by design: an outfit gains at most one tier in about five weeks of
// steady coin, a person at most one step per kGearStepDays, and kit wears out unless it is paid for.
#include <cstdint>

namespace gb::rules {

// ---- outfits: the armoury ----
inline constexpr int kRefitDays = 3;                 // days between purchases of arms
inline constexpr float kRefitStep = 0.08f;           // tiers bought per refit (~1 tier per 37 days at best)
inline constexpr int kRefitCostPerHead = 3;          // septims per head (men + named) per tier step... x (tier + 1)
inline constexpr int kRefitReserve = 1000;           // coin an outfit keeps back before spending on arms (jobs and wars need it)
inline constexpr int kRefitReservePerHead = 15;
inline constexpr float kWearPerDay = 0.004f;         // kit wears out and is lost (~1 tier in 8 months unpaid)
inline constexpr int kPoorMoney = 80;                // below this: poverty, they sell what they can
inline constexpr float kPovertyPerDay = 0.012f;
inline constexpr float kSuppliesBurned = 0.35f;      // armoury lost per whole supply cache destroyed (x share)
inline constexpr float kCaravanArrived = 0.04f;      // a caravan brings arms with the food
inline constexpr float kCaravanRaided = 0.06f;
inline constexpr float kBattleLost = 0.05f;          // the beaten leave their kit on the field
inline constexpr float kTreasuryRobbed = 0.10f;      // the player emptied their strongbox
inline constexpr float kContractShare = 0.25f;       // share of contract pay set aside for arms (OutfitGear::fund)

// ---- people: their own edge ----
inline constexpr int kGearStepDays = 12;             // at most one step up in this many days
inline constexpr int kMaxEdge = 2, kMinEdge = -2;
inline constexpr float kJobPayXp = 1.0f / 600.0f;    // per septim of a job's pay
inline constexpr float kJobLootXp = 0.35f;
inline constexpr float kRobberyXp = 1.0f / 500.0f;   // per septim of a carriage robbery
inline constexpr float kBeatPlayerXp = 0.35f;        // he left the player beaten
inline constexpr float kPlayerGoldXp = 1.0f / 400.0f;  // per septim of the player's gold he took
inline constexpr float kTrophyXp = 0.6f;             // took the player's own weapon or armour
inline constexpr float kBattleWinXp = 0.2f;          // stripped the dead after a battle won
inline constexpr float kSpoilChance = 0.25f;         // a killer takes a piece off his dead rival (lines differ)
inline constexpr int kMaxSpoils = 2;
inline constexpr float kBlessChance = 0.01f;         // per day, a favoured mortal of an awake patron
inline constexpr float kBlessFavour = 60.0f;
inline constexpr int kRobbedBareValue = 120;         // the player took this much off him (or his weapon): a step down

}  // namespace gb::rules
