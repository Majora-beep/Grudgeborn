#pragma once
// Tuning for planned events and the night crimes (world_planned.cpp, world_nightcrimes.cpp). Each behaviour's rate,
// window and odds are in data/nightcrimes.json; these are the shared knobs. Gradual by design: an outfit strikes every
// week or two, kills now and then, and never empties a town.
#include <cstdint>

namespace gb::rules::night {

// ---- the event model ----
constexpr std::int64_t kLiveGrace = 3;      // hours past its window a live event may run before the sim settles it
constexpr std::int64_t kKeepEnded = 24 * 40;  // finished events are kept this long (rumours, the menu, leads)
constexpr int kKeepEndedMax = 160;
constexpr int kEvidenceMax = 120;
constexpr float kPlanHistoryScale = 0.35f;  // the years before the player: fewer events (the chronicle isn't all crime)

// ---- the watch ----
constexpr float kGuardDefault = 0.35f;      // a hold nightcrimes.json doesn't name
constexpr float kWatchWeight = 0.35f;       // success -= guard x this (towns); roads and farms are weighed at half
constexpr float kAlarmWatch = 0.15f;        // a frightened town (guards doubled) adds this for a few days
constexpr int kAlarmDays = 7;

// ---- grave robbing ----
constexpr int kFreshDeadDays = 12;          // the dead buried this recently are worth digging up
constexpr int kBattleDays = 5;              // a battlefield stays fresh this long
constexpr float kRaiseKilledByPlayer = 0.5f;  // a dead man the player killed (a nemesis, or one who knew him) rises as a thrall
constexpr float kRaiseOther = 0.06f;        // anyone else dug up
constexpr float kCaughtAtGrave = 0.3f;      // of failed robberies: the guards catch the necromancer

// ---- the taken ----
constexpr int kTakenMinDays = 4, kTakenMaxDays = 14;  // until a captive's fate is settled
constexpr float kWarlockChanged = 0.45f, kWarlockDead = 0.25f;       // else still held (then let go, broken, later)
constexpr float kThalmorDead = 0.2f, kThalmorBroken = 0.45f;         // else released
constexpr float kRenounce = 0.4f;           // of the broken: he gives up Talos
constexpr float kExposed = 0.3f;            // a falsely accused man comes home: his informant is found out
constexpr int kMaxHeld = 6;                 // at one keep

// ---- the Falmer ----
constexpr int kDraggedMax = 2;              // people dragged below in one raid
constexpr float kFarmGuardLoss = 0.35f;     // the hold guard loses a man answering a raid

// ---- cannibals ----
constexpr float kNamedBeggar = 0.4f;        // the victim is someone the world knows (if any fits)
constexpr int kTrailDays = 10;             // the trail to Reachcliff stays this long
constexpr int kEatenMinDays = 1, kEatenMaxDays = 3;  // a lured man is alive at Reachcliff this long

// ---- burglary and protection ----
constexpr float kFenceShare = 0.6f;         // of what is taken, the Guild keeps this after the fence's cut
constexpr float kMarkedSuccess = 0.1f;      // a house marked days before is easier
constexpr float kPaysUp = 0.7f;             // a shopkeeper pays (else the shop is smashed)
constexpr int kProtectionMin = 40, kProtectionMax = 160;

// ---- Brotherhood ----
constexpr float kFeastChance = 0.25f;       // poison at a feast instead of a knife at night (men of rank, the married)

// ---- Thalmor ----
constexpr float kInformantPerDay = 0.04f;   // the Thalmor buy a new informant somewhere
constexpr int kInformantsMax = 4;
constexpr float kFalseAccusation = 0.3f;    // a greedy informant names a man who never kept Talos
constexpr float kArrestFear = 0.12f;

// ---- the towns answer ----
constexpr float kFearKilled = 0.12f, kFearTaken = 0.09f, kFearRobbed = 0.04f, kFearGrave = 0.06f;
constexpr float kFearFade = 0.02f;          // per day
constexpr float kAlarmAt = 0.3f;            // fear past this: guards doubled on the doors

// ---- live scenes ----
constexpr std::int64_t kHintCooldown = 6;   // hours between "something is afoot" words

}  // namespace gb::rules::night
