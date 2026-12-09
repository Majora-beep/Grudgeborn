#pragma once
// Tuning numbers for the player's memberships (world_membership.cpp).
namespace gb::rules::member {

// Standing a member's rank adds to his outfit's standing (perks, patrol aid): base + per rank. Rank 0 is "friendly"
// for aid (15+), rank 1 "allied" (40+), rank 2 a safe haven (60+); a leader is sworn.
constexpr float kStandingBase = 30, kStandingPerRank = 12, kLeaderStanding = 90;

// The leader's jobs: one offer every few days while he has none open and fewer than two active.
constexpr float kJobChancePerDay = 0.5f;
constexpr int kJobCooldownDays = 2;
constexpr float kPayPerRank = 0.35f;            // pay x (1 + rank x this)
constexpr float kPayMemberBonus = 1.2f;         // a member is paid better than a stranger

// Demotion and expulsion.
constexpr int kDemoteFailStreak = 2;            // failed or refused the leader's jobs this many times in a row: down a rank
constexpr int kExpelFailStreak = 3;             // ...at the lowest rank, or this many: out
constexpr float kExpelHeat = 45;                // its heat for the player this high: crimes against it, out
constexpr int kExpelBarDays = 60;               // thrown out: closed this long (betrayal: for good)
constexpr int kLeftBarDays = 30;                // left of his own accord

// Joining: the outfit's foes hear of it.
constexpr float kEnemyHeatOnJoin = 12;          // outfits at war with it, or hating it (relation <= kEnemyRelation)
constexpr float kEnemyRelation = -40;            // jobFeeling: never warmer than the lore
constexpr float kHeatCapOnJoin = 5;             // the outfit forgets old trouble with a new member

// Stipends and the leader's share.
constexpr int kStipendDays = 7;
constexpr float kLeaderShare = 0.08f;           // a week's share of the outfit's coin when he leads it
constexpr int kLeaderShareMax = 600;

// Succession.
constexpr float kAppointStanding = 50;          // the seat falls empty: the top rank is appointed with this standing
constexpr int kChallengeDays = 7;               // a challenge stands this long

// The fallback reputation (no player-reputation hook): what moves the true score and what a place believes.
constexpr float kRescue = 25, kCharity = 5, kHeal = 10, kCampCleared = 15, kKindness = 4;
constexpr float kMurder = 45, kAssault = 8, kTheft = 2, kPocket = 3;
constexpr float kRenownWeight = 0.5f, kInfamyWeight = 0.7f, kFearWeight = 0.3f;
constexpr float kBountyPer = 20;                // a point of darkness per this much bounty
constexpr float kTrueScale = 300, kKnownScale = 200;  // 1000 x tanh(points / scale)
constexpr float kElsewhereShare = 0.3f;         // a place that knows nothing of him hears this much of the rest

// Faith read for the player: a Power's favour that counts as worship, and as devotion that bars.
constexpr float kWorship = 15, kDevotionBars = 20;

}  // namespace gb::rules::member
