#pragma once
// Tuning for checkpoints and roadblocks (world_checkpoints.cpp, docs/DESIGN.md "Checkpoints").

namespace gb::rules::checkpoints {

// How bad the war is on an outfit's ground in a hold (0..100).
constexpr int kQuietDays = 2;              // a war's first days: nobody has had time to put up a barricade
constexpr int kRampDays = 3;               // ...then severity comes up to full over this many days
constexpr float kContestedWeight = 1.0f;   // the war's own hold
constexpr float kEnemyGroundWeight = 0.7f; // a hold where the enemy also has ground
constexpr float kHomeWeight = 0.35f;       // the rest of the outfit's ground
constexpr float kBattleWeight = 6.0f;      // per recent battle (recent battles decay by kBattleDecay a day)
constexpr float kBattleCap = 24.0f;
constexpr float kBattleDecay = 0.75f;
constexpr float kDeadWeight = 0.6f;        // per man of its own lost in the war
constexpr float kDeadCap = 15.0f;
constexpr float kEnemyCampThreat = 10.0f;  // the enemy holds a camp in the hold
constexpr float kNemesisThreat = 8.0f;     // a nemesis of the enemy's is about in the hold

// Posts called for by severity: below 25 none, a gate post, then the roads into the hold, then junctions and bridges.
constexpr float kLevels[]{ 25.0f, 45.0f, 65.0f, 80.0f };
constexpr int kPostsAt[]{ 0, 1, 3, 5, 7 };
constexpr float kHysteresis = 8.0f;        // a post stays until severity falls this far below the level that raised it
constexpr int kMaxNewPerDay = 2;           // per outfit
constexpr int kMaxLiftPerDay = 2;          // per outfit: lifted over a few days as a war cools or ends

// Men.
constexpr int kMenPerPost = 4;
constexpr int kMenPerGate = 6;
constexpr float kReserve = 0.4f;           // share of its men an outfit never ties up at posts
constexpr int kGarrisonNamed = 2;          // named men standing a post, at most

// Battles and raids.
constexpr float kOverrunAfterBattle = 0.3f;  // each of the loser's posts in the contested hold
constexpr float kRaidChance = 0.04f;         // per manned post per day, + severity / 1000
constexpr int kRaidLeadMinHours = 10, kRaidLeadMaxHours = 40;
constexpr int kRaidWindowHours = 6;
constexpr float kBarricade = 1.3f;           // defenders behind a barricade

// Off-screen effects.
constexpr float kSeizeBase = 0.2f;           // an enemy caravan at a post: seized at this + strictness x kSeizeStrict
constexpr float kSeizeStrict = 0.6f;
constexpr float kDelayPerPost = 0.25f;        // hours a traveller loses at each post in a hold (queues, questions)
constexpr float kDelayCap = 1.0f;
constexpr float kEnemyDelay = 6.0f;          // an enemy traveller goes the long way round
constexpr float kCatchPerDay = 0.06f;        // an enemy's named man about in the hold, per post per day, x strictness
constexpr int kSmugglerLoss = 8;             // coin a day per post lost by smugglers (covert outfits and gangs) in that hold

// The player.
// Only the enemy and those the outfit already hates are trouble; an outsider is waved through but for the odd stop.
constexpr float kHostileRegard = -50;        // regard at or below which its posts fall on the player
constexpr float kStopBase = 0.15f;           // an outsider it has no feeling about: stopped at this x strictness
constexpr float kStopSuspicion = 0.6f;       // ...plus this x (dislike + notoriety) / 100
constexpr float kHostileHeat = 60;           // the outfit's notoriety for the player at which its posts fall on him
constexpr float kKnownFace = 40;             // at this notoriety a disguise in its own colours no longer fools them
constexpr float kRefuseHeat = 10;            // refusing a post and fighting it
constexpr float kOverrunHeat = 20;           // the player broke one of its posts
constexpr float kFriendRegard = 30;          // regard at which its men wave him through
constexpr float kFriendRelation = 40;        // an outfit he belongs to this friendly with the post's: waved through
constexpr float kNoBribe = 0.85f;            // strictness above which nobody takes a bribe (the Thalmor)
constexpr float kSearchContrabandNerves = 0.3f;  // carrying something makes a man look nervous

}  // namespace gb::rules::checkpoints
