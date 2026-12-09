#pragma once
// Tuning for travelling to the player (world_travel.cpp). Hours are game hours on the couriers' 0..100 hold map
// (data.holdMap), not Skyrim's real distances: a believable time on the road, as the world tells it.
#include "gb/types.h"

namespace gb::rules::travel {

// On the road.
constexpr float kWalkSetOutHours = 2;      // gathering his men, leaving camp
constexpr float kRideSetOutHours = 1;      // saddling up
constexpr float kWalkHoursPerUnit = 0.9f;  // Whiterun -> the Rift (~43 units): ~39 h on the road
constexpr float kRideHoursPerUnit = 0.45f; // twice as fast
constexpr float kWalkLocalHours = 3;       // the last stretch inside the player's hold (or the whole road, same hold)
constexpr float kRideLocalHours = 1.5f;
constexpr float kLimpFactor = 1.25f;       // a limp slows a man on foot (not a rider)
constexpr float kSeaCrossingHours = 30;    // Windhelm <-> Raven Rock by boat; riding doesn't shorten it
constexpr float kUnknownWalkHours = 36;    // a hold not on the map
constexpr float kUnknownRideHours = 18;

// Patience: how long he keeps after the player before he goes home.
constexpr float kPatienceBaseHours = 72;
constexpr float kPatiencePerHate = 48;     // per step of hate (Resentful 1 .. Murderous 3)
constexpr float kWaitHours = 36;           // waiting in the player's hold for him to step outside (an inn)
constexpr float kGiveUpRestHours = 24;     // after giving up, he stays away this long
constexpr float kAllyPatienceHours = 48;   // a debtor coming to help

constexpr int kMaxJourneys = 3;

// Word of the player: how fast news of a trail stop reaches a hunter (multiplies the courier's hours).
constexpr float kWordSameHoldHours = 2;
constexpr float kWordOwnGround = 0.5f;     // his outfit holds ground or a camp there: their men saw him
constexpr float kWordNotorious = 0.7f;     // the player is notorious there
constexpr float kWordCovert = 0.6f;        // a covert outfit's spies
constexpr float kWordGossip = 1.5f;        // otherwise, gossip on the roads
constexpr float kNotorious = 30;           // renown + infamy + fear in a hold for word to spread fast
constexpr int kMaxTrail = 64;              // stops kept

// Investigating where the player was.
constexpr float kInvestigateHours = 6;
constexpr float kInvestigateSharpHours = 4;  // wits > 0.3, or a covert outfit
constexpr float kInvestigateBase = 0.4f;
constexpr float kInvestigateWits = 0.25f;    // per point of wits (-1..1)
constexpr float kInvestigateCovert = 0.15f;
constexpr float kInvestigateGreedy = 0.1f;   // a greedy man pays for answers
constexpr float kInvestigateFeared = 0.3f;   // at infamy + fear 100 there: folk give the player up
constexpr float kInvestigateLiked = 0.25f;   // at renown 100 there: folk cover for him (and lie)
constexpr float kInvestigateAgePerDay = 0.04f; // an old trail holds less
constexpr int kInvestigateRounds = 3;        // failed rounds before he falls back on word or goes home
constexpr float kInformantChance = 0.45f;    // he also learns where the player was bound (if anyone knew)
constexpr float kInformantCovert = 0.2f;

// Hiring a tracker after a failed round (his outfit pays).
constexpr int kTrackerFee = 150;
constexpr int kTrackerMinPurse = 400;      // the outfit must have this much
constexpr float kHireTrackerChance = 0.5f;

// Haunts: holds the player keeps coming back to. Folk there know it; a hunter who asks may stake one out.
constexpr int kHauntVisits = 3;            // visits within the window to count as a haunt
constexpr int kHauntWindowDays = 30;
constexpr float kHauntTell = 0.35f;        // a successful round also tells him of a haunt elsewhere
constexpr float kHauntTellCovert = 0.15f;
constexpr float kStakeOutChance = 0.5f;    // a failed round in a haunt: he stays and lies in wait for the player to come back
constexpr float kHauntWaitHours = 120;     // he waits longer for a man who keeps coming back

// Lying in wait.
constexpr float kAmbushWaitHours = 72;
constexpr float kWaylayNear = 12;          // map units off the line from the player to his destination            // on the road at once; the tension waits while full

inline float patienceScale(Temper t) {
    switch (t) {
    case Temper::Coward: return 0.6f;
    case Temper::Hothead:
    case Temper::Proud: return 1.3f;
    case Temper::Loyal: return 1.2f;
    case Temper::Drifter: return 0.85f;
    default: return 1.0f;
    }
}

// Who rides, by kind of outfit and rank: chance a man of that rank owns a horse.
struct RideChances {
    float leader, captain, lieutenant, soldier;
};
inline RideChances rideChances(OutfitKind k) {
    switch (k) {
    case OutfitKind::Army: return { 1.0f, 0.95f, 0.8f, 0.12f };
    case OutfitKind::Family: return { 0.95f, 0.8f, 0.6f, 0.25f };   // the rich houses
    case OutfitKind::Covert: return { 0.6f, 0.5f, 0.35f, 0.08f };   // the Thalmor get their own line below
    case OutfitKind::Order: return { 0.7f, 0.5f, 0.3f, 0.08f };
    case OutfitKind::Guild: return { 0.6f, 0.4f, 0.25f, 0.08f };
    case OutfitKind::Gang: return { 0.5f, 0.4f, 0.25f, 0.05f };
    case OutfitKind::Cult: return { 0.35f, 0.2f, 0.1f, 0.02f };
    case OutfitKind::Clan: return { 0.2f, 0.1f, 0.05f, 0.02f };     // Orc strongholds and the like
    default: return { 0, 0, 0, 0 };                                 // broods, hordes, Powers
    }
}
constexpr float kThalmorOfficer = 1.0f, kThalmorSoldier = 0.5f;
constexpr float kCaravanGuard = 0.55f;     // the Khajiit caravans' guards
constexpr float kHunterBonus = 0.35f;      // bounty hunters and collectors ride more often
constexpr float kRichMoney = 3000;         // an outfit this rich adds kRichBonus
constexpr float kRichBonus = 0.1f;     // officers; a quarter of it for soldiers

}  // namespace gb::rules::travel
