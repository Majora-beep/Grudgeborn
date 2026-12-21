#pragma once
// Tuning of the player's defeat (gb/defeat.h). The outcome table itself is data (data/defeat.json); these are the
// defaults when the file or a field is missing, and the numbers the table doesn't carry.
#include "gb/defeat.h"
#include "gb/person.h"

#include <cmath>

namespace gb::rules {

// A victor climbs one seat: a soldier on his first win over the player, a lieutenant on his second. Never to leader.
inline Tier promotedTier(Tier t, int wins) {
    if (t == Tier::Soldier) return Tier::Lieutenant;
    if (t == Tier::Lieutenant && wins >= 2) return Tier::Captain;
    return t;
}

// A nemesis who beats the player gloats. Some tempers are sated by it, others only hate more.
inline float gloatGrudge(const Person& p) {
    if (p.hasQuirk(QSadist) || p.temper == Temper::Proud || p.temper == Temper::Hothead) return +15.0f;
    return -35.0f;  // Cold, Greedy, Loyal, Coward, Drifter: he has had his due
}

// The chance of the real death moved by the situation, in log-odds: a sure thing (1) or never (0) stays as it is.
inline float shiftedChance(float base, float shift) {
    if (base <= 0) return 0;
    if (base >= 1) return 1;
    const float l = std::log(base / (1 - base)) + shift;
    return 1 / (1 + std::exp(-l));
}

inline constexpr int kRecruitsPerWin = 1;          // word spreads: men come to the outfit that beat the player
inline constexpr float kEscapeHeat = 10.0f;        // a captive who breaks out shames his captors
inline constexpr float kEscapeGrudge = 15.0f;
inline constexpr float kSlipHeat = 5.0f;           // slipped out unseen: they look fools, but nobody was hurt
inline constexpr float kSlipGrudge = 10.0f;
inline constexpr float kThreatGrudge = 10.0f;      // the jailer he frightened won't forget it
inline constexpr int kCaptivityMaxDays = 5;        // then they throw him out (or forget him)
inline constexpr float kFollowerRescueBond = 10.0f;
inline constexpr float kFollowerDragBond = 5.0f;
inline constexpr float kTownRepLoss = -3.0f;       // the hold saw him carried in half dead
inline constexpr float kTownFearLoss = -5.0f;
inline constexpr float kHiveFreedGrudge = -40.0f;  // freed from a hive: whatever he held against the player is gone

inline DefeatData defaultDefeatData() {
    DefeatData d;
    using O = DefeatOutcome;
    d.byKind = {
        { OutfitKind::Army, { O::Jailed } },   { OutfitKind::Gang, { O::Robbed } },  { OutfitKind::Clan, { O::Robbed } },
        { OutfitKind::Cult, { O::Captured, "sacrifice" } }, { OutfitKind::Order, { O::Safety } }, { OutfitKind::Covert, { O::Robbed } },
        { OutfitKind::Guild, { O::Safety } },  { OutfitKind::Brood, { O::Wake } },   { OutfitKind::Horde, { O::Captured, "slave" } },
        { OutfitKind::Family, { O::Safety } },
    };
    d.byKiller = { { KillerKind::Creature, O::Wake }, { KillerKind::Animal, O::Wake }, { KillerKind::Undead, O::Wake },
                   { KillerKind::Dragon, O::Wake },   { KillerKind::Fall, O::Wake },   { KillerKind::Unknown, O::Wake },
                   { KillerKind::Daedra, O::Wake },   { KillerKind::Hazard, O::Wake } };
    // Dragons, daedra, drowning and lava want nothing but his death; a long fall mostly kills.
    d.deathByKiller = { { KillerKind::Dragon, 0.95f }, { KillerKind::Daedra, 0.95f }, { KillerKind::Hazard, 1.0f }, { KillerKind::Fall, 0.8f },
                        { KillerKind::Animal, 0.25f },  { KillerKind::Creature, 0.3f }, { KillerKind::Undead, 0.35f }, { KillerKind::Unknown, 0.1f } };
    d.noDefeatLocations = { "SovngardeLocation", "SovngardeHallofHeroesLocation" };
    d.captive.rescueByReason = { { "slave", 0.5f }, { "interrogation", 0.7f }, { "sacrifice", 0.85f } };
    d.captive.talkByReason = { { "sacrifice", 0.4f }, { "feast", 0.5f }, { "cattle", 0.6f }, { "slave", 0.5f }, { "interrogation", 0.6f }, { "gloat", 0.5f } };
    return d;
}

}  // namespace gb::rules
