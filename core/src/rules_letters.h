#pragma once
// Tuning for letters and the courier (world_letters.cpp). Kept apart from rules.h so other systems' tables don't
// collide with these. Rows are tempers in Temper order: Hothead, Proud, Cold, Coward, Greedy, Loyal, Drifter.
// Hate columns are Hate order: None, Resentful, Vengeful, Murderous.
#include "gb/types.h"

#include <array>

namespace gb::rules::letters {

// ---- the courier --------------------------------------------------------------------------------
// Hours on the road = base + map distance between the two holds' seats x per-unit (world.json "holdMap", a 0..100
// map of Skyrim) + a crossing to Solstheim. Unknown holds count as kUnknownHoldHours.
constexpr float kCourierBaseHours = 8;
constexpr float kCourierHoursPerUnit = 1.1f;
constexpr float kSeaCrossingHours = 48;
constexpr float kUnknownHoldHours = 48;
// A recipient takes this long to sit down and answer (hours, uniform).
constexpr int kReplyDelayMin = 2, kReplyDelayMax = 30;
// Gold a player may enclose (the menu offers these).
constexpr std::array<int, 6> kGoldChoices{ 0, 50, 100, 250, 500, 1000 };

// ---- peace offers -------------------------------------------------------------------------------
// Chance an apology alone is accepted.
constexpr float kPeaceBase[7][4] = {
    /* Hothead */ { 0.80f, 0.30f, 0.10f, 0.0f },
    /* Proud   */ { 0.70f, 0.25f, 0.08f, 0.0f },
    /* Cold    */ { 0.85f, 0.40f, 0.15f, 0.0f },
    /* Coward  */ { 0.95f, 0.65f, 0.35f, 0.0f },
    /* Greedy  */ { 0.75f, 0.30f, 0.10f, 0.0f },
    /* Loyal   */ { 0.85f, 0.45f, 0.20f, 0.0f },
    /* Drifter */ { 0.90f, 0.50f, 0.25f, 0.0f },
};
// Added to that chance per 100 septims enclosed. The proud take money as an insult (handled apart).
constexpr std::array<float, 7> kPeaceGoldPer100{ 0.05f, 0.0f, 0.10f, 0.08f, 0.18f, 0.03f, 0.08f };
constexpr float kPeaceWarmthBonus = 0.15f;  // x traits.warmth (-1..1)
constexpr float kPeacePietyBonus = 0.10f;   // x traits.piety, for a follower of Mara, Stendarr or Arkay
constexpr float kPeaceRepeatPenalty = 0.15f;  // per earlier peace offer to the same man in the last kRepeatDays
constexpr int kRepeatDays = 30;
// Accepted: grudge cut, and the extra cut per 100 septims.
constexpr std::array<float, 7> kPeaceCut{ 30, 25, 35, 45, 30, 40, 40 };
constexpr std::array<float, 7> kPeaceCutPer100{ 4, 0, 8, 6, 14, 3, 6 };
// The proud, offered money: refused with scorn.
constexpr float kInsultGrudge = 12;
// Not accepted: chance he names a place to meet instead, and the chance that meeting is a trap.
constexpr std::array<float, 7> kMeetChance{ 0.25f, 0.30f, 0.20f, 0.05f, 0.15f, 0.25f, 0.15f };
constexpr float kTrapChance[7][4] = {
    /* Hothead */ { 0.05f, 0.30f, 0.60f, 0.90f },
    /* Proud   */ { 0.00f, 0.10f, 0.35f, 0.70f },  // the proud would rather duel in the open
    /* Cold    */ { 0.10f, 0.40f, 0.75f, 0.95f },
    /* Coward  */ { 0.05f, 0.30f, 0.60f, 0.90f },
    /* Greedy  */ { 0.10f, 0.35f, 0.65f, 0.90f },
    /* Loyal   */ { 0.00f, 0.10f, 0.30f, 0.60f },
    /* Drifter */ { 0.05f, 0.25f, 0.55f, 0.85f },
};
constexpr std::array<float, 7> kMurderousMeetChance{ 0.35f, 0.30f, 0.45f, 0.10f, 0.35f, 0.25f, 0.30f };  // always a trap? see kTrapChance
constexpr int kMeetWaitDays = 3;          // he waits this long past the reply's arrival
constexpr float kMeetHonestCut = 40;      // turning up to an honest meeting
constexpr float kMeetStoodUpGrudge = 10;  // not turning up

// ---- threats ------------------------------------------------------------------------------------
// Chance a threat makes him back off, and the chance it makes him angrier; the rest he shrugs off.
constexpr std::array<float, 7> kThreatBackOff{ 0.05f, 0.00f, 0.15f, 0.70f, 0.35f, 0.05f, 0.30f };
constexpr std::array<float, 7> kThreatAnger{ 0.85f, 0.90f, 0.30f, 0.10f, 0.30f, 0.70f, 0.40f };
constexpr float kThreatFearPerHeat = 0.004f;  // x his outfit's heat toward the player (0..100): a feared name works
constexpr std::array<float, 7> kThreatCut{ 15, 0, 20, 45, 25, 10, 25 };
constexpr std::array<float, 7> kThreatGrudge{ 20, 25, 8, 5, 10, 15, 10 };
constexpr float kThreatQuitChance = 0.35f;     // a coward who backs off may leave the life altogether...
constexpr float kThreatQuitStress = 0.5f;      // ...more likely past this much stress (x2)
constexpr float kThreatLoyalHeat = 8;          // a loyal man shows it to his captain: outfit heat

// ---- pay-offs -----------------------------------------------------------------------------------
// Septims to buy off one point of grudge. 0 = can't be bought (the proud send it back and hate you more).
constexpr std::array<float, 7> kSeptimsPerPoint{ 9, 0, 6, 5, 3.5f, 12, 6 };
constexpr float kPayOffMinCutShare = 0.15f;  // less than this share of his grudge: "an insult", sent back
constexpr float kPayOffMurderousScale = 0.25f;  // a Murderous man takes the coin and forgives little (only the greedy take it)

// ---- plain letters and pen pals -----------------------------------------------------------------
constexpr std::array<float, 7> kNoteRegard{ 10, 8, 6, 14, 8, 16, 14 };
constexpr float kNoteWarmthRegard = 10;     // x traits.warmth
constexpr float kNoteColdShare = 0.5f;      // a grudge past this share of his breaking point: a cold answer
constexpr float kNoteGrudgeCut = 4;         // a kind letter takes a little off a small grudge
constexpr float kPenPalRegard = 25;         // regard to become a pen pal
constexpr float kRegardFadePerDay = 0.15f;  // pen pals who hear nothing drift away
constexpr float kNewsChancePerDay = 0.035f;
constexpr int kNewsMinDays = 7;             // between one pen pal's letters
constexpr float kNewsRegard = 3;            // each letter of news warms him a little

// ---- the world writes first ---------------------------------------------------------------------
constexpr float kTauntChancePerDay = 0.012f;  // per nemesis at Vengeful or worse
constexpr int kTauntMinDays = 8;              // between any two taunts
constexpr float kSummonsStanding = 60;        // LetterHooks::standing at or past this
constexpr float kSummonsChancePerDay = 0.02f;
constexpr int kSummonsMinDays = 20;           // between one outfit's summonses
constexpr int kDebtReminderDays = 10;         // between reminders from one creditor
constexpr int kMaxLetters = 300;              // oldest collected letters trimmed past this

}  // namespace gb::rules::letters
