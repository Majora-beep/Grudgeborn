#pragma once
// Tuning for action plans, the steps of planned events (world_plans.cpp).
#include <cstdint>

namespace gb::rules::plans {

// Off-screen travel: a step target to another in the same hold, and per unit of world.json's holdMap between holds.
inline constexpr float kSameHoldHours = 2.0f;
inline constexpr float kSamePlaceHours = 0.25f;     // e.g. the door to the bed inside
inline constexpr float kHoldTravelBase = 2.0f;
inline constexpr float kHoursPerMapUnit = 0.25f;    // Whiterun to the Rift (~43 units): ~13 hours on foot
inline constexpr float kRunFactor = 0.6f, kSneakFactor = 1.5f;
inline constexpr float kUnknownTravelHours = 6.0f;

// A live plan the plugin stopped reporting on (the player slept, waited, fast travelled, quit): handed back to the
// sim after this many hours without a word.
inline constexpr std::int64_t kLiveStaleHours = 2;

// The door of a house at night, off-screen: chance an intruder gets in. Town doors are barred at night by the game
// itself (sleep packages lock them), so a lock is assumed then; each lock level step (25) makes it harder.
inline constexpr float kEnterOpen = 0.95f;          // daytime, no lock
inline constexpr float kEnterNightBase = 0.8f;
inline constexpr float kEnterPerLockLevel = 0.005f; // 25 (Apprentice) -0.125, 100 (Master) -0.5
inline constexpr float kEnterCovertBonus = 0.1f;    // thieves, spies, assassins

// Finished step lists are kept this long (the menu can tell how it went); evidence the steps leave lasts this long.
inline constexpr std::int64_t kKeepFinishedHours = 14 * 24;
inline constexpr std::int64_t kEvidenceHours = 7 * 24;

// The test behaviour (night_visit): he is at the door by dusk, goes in at this hour, and stays this long.
inline constexpr int kVisitDusk = 20;
inline constexpr int kVisitEnterHour = 23;
inline constexpr float kVisitInsideHours = 1.0f;

}  // namespace gb::rules::plans
