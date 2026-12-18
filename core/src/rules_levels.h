#pragma once
// Skills and levels tuning (world_levels.cpp). Practice is in "uses": a skill rises when its practice reaches
// cost(skill) = kCostBase + (skill / kCostScale)^kCostExp, so a high skill climbs slowly, as the player's does. Each rise
// gives experience equal to the skill's new value; a level needs kLevelBase + kLevelMult * (level - 1) of it.
// INI [Levels] fPace scales every gain. Its own namespace (rules::lv): gear has a kBattleLost of its own.
#include <cstdint>

namespace gb::rules::lv {

// ---- costs ----
inline constexpr float kCostBase = 1.0f;
inline constexpr float kCostScale = 20.0f;
inline constexpr float kCostExp = 1.95f;             // the player's skill curve
inline constexpr float kLevelBase = 75.0f;           // the player's fXPLevelUpBase
inline constexpr float kLevelMult = 25.0f;           // ...and fXPLevelUpMult
inline constexpr int kMaxLevel = 81;
inline constexpr int kAttrPerLevel = 10;             // health, magicka or stamina per level-up, like the player's choice
inline constexpr float kMaxPractice = 3.0f;          // one gain is at most this many ranks' worth of practice: one big day never makes a master

// ---- where people start (seeded once; a new man at his rank and age) ----
inline constexpr int kStartSoldier[2] = { 3, 11 };
inline constexpr int kStartLieutenant[2] = { 10, 18 };
inline constexpr int kStartCaptain[2] = { 14, 24 };
inline constexpr int kStartLeader[2] = { 22, 34 };
inline constexpr int kStartLoner[2] = { 1, 9 };
inline constexpr int kStartAgeFrom = 22;             // a year of life past this adds kStartPerYear levels (to kStartAgeCap)
inline constexpr float kStartPerYear = 0.25f;
inline constexpr int kStartAgeCap = 8;
inline constexpr int kSkillFloor = 15;               // every skill starts here, as the player's
inline constexpr float kStartMain = 2.2f;            // per starting level: the skill of his weapon
inline constexpr float kStartSecond = 1.4f;          // ...his shield, his armour, his second school
inline constexpr float kStartOther = 0.25f;          // ...everything else

// ---- practice from what happens (uses, before fPace) ----
inline constexpr float kKill = 5.0f;                 // killing a named man; + kKillPerLevel x his level
inline constexpr float kKillPerLevel = 0.12f;
inline constexpr float kDuelLost = 3.0f;             // lost a duel and lived
inline constexpr float kBattleWon = 2.5f;            // fought on the winning side of a battle
inline constexpr float kBattleLost = 1.5f;           // ...and lived through a lost one
inline constexpr float kRobbery = 1.5f;              // a carriage robbed (and Sneak a third of it)
inline constexpr float kSurvivedPlayer = 6.0f;       // went down before the player and lived
inline constexpr float kDefeatedByPlayer = 4.0f;     // beaten to his knees by the player
inline constexpr float kBeatPlayer = 10.0f;          // left the player beaten
inline constexpr float kThreatened = 1.0f;           // took the player's threat and readied himself
// Jobs carried out for others (world_jobs.cpp): practice by what the job asks of the men on it.
inline constexpr float kJobFight = 2.0f;             // a violent job, + kJobFightDifficulty x its difficulty (0..1)
inline constexpr float kJobFightDifficulty = 5.0f;
inline constexpr float kJobQuiet = 3.0f;             // the skills of a quiet job (theft: Sneak, Lockpicking, Pickpocket; words: Speech)
inline constexpr float kJobPayUses = 1.0f / 250.0f;  // per septim of his cut, into the job's skills
inline constexpr float kJobFailed = 0.4f;            // a botched job: this share, for those who came back
// Planned events (hunts, raids, night crimes, politics): every named man on it who is still standing.
inline constexpr float kEventFight = 2.5f;           // blood was shed (the target killed, hurt, or one of them caught)
inline constexpr float kEventQuiet = 1.5f;           // goods taken or someone carried off: the quiet skills
// Drill: a day with his outfit. Soldiers of an army or an order drill hard; officers drill their men.
inline constexpr float kDrillArmy = 0.35f;
inline constexpr float kDrillOther = 0.2f;
inline constexpr float kDrillLoner = 0.08f;
inline constexpr float kDrillOfficer = 1.3f;         // x for captains, lieutenants and leaders
inline constexpr float kDrillWar = 1.5f;             // x while his outfit is at war
inline constexpr int kDrillAgeStop = 62;             // past this he keeps what he has
// How the kit splits practice: the weapon, the rest (shield, armour, a second school, a sidearm).
inline constexpr float kShareWeapon = 1.0f;
inline constexpr float kShareShield = 0.6f;
inline constexpr float kShareArmor = 0.6f;
inline constexpr float kShareSecond = 0.35f;

// ---- what it means in the world's own fights ----
inline constexpr float kDuelSkillEdge = 0.004f;      // per point of fighting skill between two duellists (+-)
inline constexpr float kChallengeSkillEdge = 0.008f; // an outfit's challenge for its chief

// ---- the chronicle ----
inline constexpr int kShowEvery = 5;                 // a notable man's level is news at every 5th level (a nemesis: every level)

}  // namespace gb::rules::lv
