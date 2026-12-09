#pragma once
// Tuning for planned events (world_planned.cpp) and politics (world_politics.cpp). Rates per behaviour live in
// data/politics.json ("everyDays"); these are the odds and sizes behind them.
#include <cstdint>

namespace gb::rules::plan {

constexpr int kKeepDays = 40;               // ended events kept this long (rumours, the menu, leads, evidence)
constexpr int kMaxKept = 400;               // and never more than this many ended ones
constexpr int kArriveEarlyHours = 1;        // the cast is already gathering an hour before the window
constexpr int kLiveGraceHours = 3;          // a live scene the game never reported ends this long after its window
constexpr int kRumourAheadHours = 48;       // innkeepers tell of events this close
constexpr int kSceneCooldownHours = 1;      // between two live scenes
constexpr float kRumourChance = 0.6f;       // an innkeeper tells of an announced event rather than old news

}  // namespace gb::rules::plan

namespace gb::rules::pol {

constexpr int kMinAge = 16;                 // nobody younger is ever harmed, taken or jailed by these
constexpr int kMaxPendingPerOutfit = 3;     // planned events of one outfit at a time (all behaviours)

// Speeches
constexpr float kSpeechStoppedImperial = 0.45f;  // x watch: shouted down and dragged off in an Imperial hold
constexpr float kSpeechStoppedElsewhere = 0.08f;
constexpr int kSpeechRecruitsMin = 1, kSpeechRecruitsMax = 3;
// Couriers
constexpr float kAmbushSuccess = 0.7f;
constexpr float kAmbushCaptured = 0.35f;    // stopped: one of the ambushers taken alive (a prisoner for the wagon)
constexpr int kAlarmDays = 5;               // the Legion is on alert in that hold: Stormcloak work there is watched closer
// Shrines
constexpr float kShrineSuccess = 0.85f;     // minus watch x 0.4
constexpr float kShrineTornDaily = 0.03f;   // the Thalmor or the Legion find and tear down a standing shrine
// Prisoner wagons and executions
constexpr float kWagonRescue = 0.12f;       // off-screen: Stormcloaks free the prisoners on the road
constexpr float kExecutionChance = 0.5f;    // a named prisoner brought to Castle Dour is sent to the block
constexpr float kExecutionRescue = 0.06f;
// Tax
constexpr int kTaxMin = 40, kTaxMax = 160;
constexpr float kTaxRobbed = 0.08f;         // Stormcloaks rob the collector on his way out
// Black-Briars
constexpr float kBribeSuccess = 0.8f;
constexpr int kBribeCostMin = 100, kBribeCostMax = 300;
constexpr float kSabotageSuccess = 0.7f;    // minus watch x 0.5 (bought guards don't count)
constexpr int kSpoiledDaysMin = 7, kSpoiledDaysMax = 14;
constexpr float kBurnSuccess = 0.65f;       // minus watch x 0.5
constexpr int kBurnedDays = 30;
constexpr float kBurnFarmhandDies = 0.15f;
// The feud
constexpr float kBrawlBrokenUp = 0.3f;      // x watch: the guard gets there first
constexpr float kBrawlJailed = 0.3f;
constexpr int kBrawlJailHours = 12;
constexpr float kStallSuccess = 0.7f;
// Orc strongholds
constexpr float kOutcastTakenIn = 0.8f;
constexpr float kPoachersDriven = 0.8f;
// Songs
constexpr float kSongSpreadDaily = 0.3f;    // a song reaches a neighbouring hold
constexpr int kSongSubjectsDays = 45;       // deeds this recent can be sung about
// Caravans
constexpr float kSkoomaCaught = 0.5f;       // x watch
constexpr float kGateLetIn = 0.05f;
constexpr float kRaidSuccess = 0.55f;
constexpr float kRaidKhajiitDies = 0.25f;

}  // namespace gb::rules::pol
