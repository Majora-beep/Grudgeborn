#pragma once
// Every tuning number of the simulation lives here, so the rules can be read,
// tweaked or swapped (e.g. for enRAGE's own rules, once permitted) in one place.
#include "gb/outfit.h"
#include "gb/rng.h"

#include <algorithm>
#include <array>

namespace gb::rules {

inline float offenseWeight(Offense o) {
    switch (o) {
    case Offense::Insult: return 8;
    case Offense::Brawl: return 15;
    case Offense::Assault: return 25;
    case Offense::ShotAt: return 18;
    case Offense::Robbery: return 30;
    case Offense::Theft: return 12;
    case Offense::Pickpocket: return 10;
    case Offense::Intimidate: return 10;
    case Offense::HorseAttacked: return 20;
    case Offense::HorseStolen: return 30;
    case Offense::KilledFriend: return 40;
    case Offense::KilledKin: return 70;
    case Offense::KilledComrade: return 25;
    case Offense::Spared: return 10;  // humiliation: a proud man hates being let go
    case Offense::Greeting: return -2;
    case Offense::Gift: return -15;
    case Offense::Help: return -20;
    case Offense::Defused: return -12;
    case Offense::Mercy: return -18;
    default: return 0;
    }
}

// Past this score a stranger becomes the player's nemesis.
inline float breakingPoint(Temper t) {
    static constexpr std::array<float, 7> v{ 40, 50, 70, 90, 60, 55, 80 };  // Hothead Proud Cold Coward Greedy Loyal Drifter
    return v[static_cast<std::size_t>(t)];
}

// Daily grudge fade below the breaking point.
inline float grudgeFadePerDay(Temper t) {
    static constexpr std::array<float, 7> v{ 0.6f, 0.3f, 0.15f, 1.2f, 0.8f, 0.4f, 1.5f };
    return v[static_cast<std::size_t>(t)];
}

inline float temperGrudgeScale(Temper t, Offense o) {
    if (o == Offense::Spared) return t == Temper::Proud ? 2.0f : t == Temper::Coward ? -1.5f : 0.3f;
    if (o == Offense::Robbery || o == Offense::Theft || o == Offense::Pickpocket) return t == Temper::Greedy ? 1.8f : 1.0f;
    if (o == Offense::Insult) return t == Temper::Proud ? 2.0f : t == Temper::Cold ? 0.5f : 1.0f;
    if (o == Offense::KilledKin || o == Offense::KilledFriend) return t == Temper::Loyal ? 1.6f : t == Temper::Drifter ? 0.6f : 1.0f;
    return t == Temper::Hothead ? 1.3f : 1.0f;
}

inline float killHeat(Tier t) {
    switch (t) {
    case Tier::Leader: return 30;
    case Tier::Captain: return 15;
    case Tier::Lieutenant: return 9;
    default: return 5;
    }
}

inline Temper rollTemper(Rng& rng, OutfitKind kind, Tier tier) {
    // Hothead Proud Cold Coward Greedy Loyal Drifter
    std::array<float, 7> w{ 3, 2, 2, 2, 3, 2, 2 };
    if (kind == OutfitKind::Army || kind == OutfitKind::Order) { w[5] += 3; w[1] += 2; w[3] -= 1; }
    if (kind == OutfitKind::Gang) { w[4] += 2; w[0] += 1; }
    if (kind == OutfitKind::Clan) { w[5] += 2; w[0] += 2; }
    if (kind == OutfitKind::Cult) { w[2] += 3; }
    if (kind == OutfitKind::Brood) { w = { 2, 6, 4, 0.2f, 1, 1, 0.3f }; }
    if (kind == OutfitKind::Horde) { w = { 5, 1, 4, 1, 1, 2, 0.3f }; }
    if (tier == Tier::Leader || tier == Tier::Captain) { w[1] += 2; w[2] += 2; w[3] = 0.5f; w[6] = 0.5f; }
    return static_cast<Temper>(rng.weighted(w));
}

inline float defaultRelation(const Outfit& a, const Outfit& b) {
    if (a.kind == OutfitKind::Brood || b.kind == OutfitKind::Brood) return -60;
    if (a.kind == OutfitKind::Horde || b.kind == OutfitKind::Horde) return -75;
    // Families deal with everyone; gangs and cults prey on them.
    if (a.kind == OutfitKind::Family || b.kind == OutfitKind::Family) {
        const Outfit& other = a.kind == OutfitKind::Family ? b : a;
        return (other.kind == OutfitKind::Gang || other.kind == OutfitKind::Cult) ? -30.0f : 0.0f;
    }
    auto lawful = [](const Outfit& o) { return o.kind == OutfitKind::Army || o.kind == OutfitKind::Order; };
    if (lawful(a) && lawful(b)) return 10;
    if (lawful(a) != lawful(b)) return -45;
    if (a.kind == OutfitKind::Gang && b.kind == OutfitKind::Gang) return -10;
    return -20;
}

inline float tensionPerHour(bool night, float speed, float worstHeat, int nemeses) {
    float r = 1.0f / 72.0f;                       // ~one encounter every three game days at baseline
    r *= 1.0f + std::min(nemeses, 6) * 0.15f;
    r *= 1.0f + worstHeat / 60.0f;
    if (night) r *= 1.6f;
    if (speed > 300) r *= 1.3f;                   // riding covers ground
    return r;
}

inline int crewSize(Notoriety n, Hate h) {
    int base = 1 + static_cast<int>(n);
    if (h == Hate::Vengeful) base += 1;
    if (h == Hate::Murderous) base += 2;
    return std::clamp(base, 1, 7);
}

// Coin an outfit gets each day regardless of raids: the Empire's pay chests, Thalmor gold, temple alms.
inline int dailyStipend(OutfitKind k) {
    switch (k) {
    case OutfitKind::Army: return 60;
    case OutfitKind::Covert: return 80;
    case OutfitKind::Order: return 30;
    case OutfitKind::Cult: return 30;
    case OutfitKind::Clan: return 10;
    case OutfitKind::Guild: return 20;
    case OutfitKind::Family: return 40;  // farms, meaderies, ships
    default: return 0;
    }
}

// Seats per outfit come from outfits.json (officers / soldiers). Shake-ups every few days.
constexpr int kShakeupDays = 3;

// ---- camps, treasuries, supplies, caravans (world_camps.cpp) ----
constexpr int kEmptyDaysMin = 3, kEmptyDaysMax = 7;   // a cleared camp stands empty this long before anyone moves in
constexpr float kResettleChancePerDay = 0.4f;
constexpr float kLawfulRaidChance = 0.0001f;           // per outlaw camp and lawful outfit on that ground, per day (~one raid in three weeks)
constexpr float kTreasuryShare = 0.4f;                 // of an outfit's coin kept in its strongbox
constexpr int kTreasuryMaxCoin = 3000;
constexpr float kTreasuryRobbedHeat = 25;              // notoriety jump when its treasury is robbed
constexpr float kSuppliesBurnedHeat = 10;
constexpr float kClearedHeat = 15;
constexpr float kSupplyLoss = 50;                      // supplies lost when the whole cache goes
constexpr int kBurnedDaysMin = 6, kBurnedDaysMax = 10; // after losing its cache an outfit can't stock up...
constexpr int kBurnedSupplyCap = 20;                   // ...past this (below 25 it can't start a war)
constexpr float kCaravanChancePerDay = 0.3f;
constexpr int kCaravanCost = 60;
constexpr float kCaravanAmbushChance = 0.08f;          // a rival on the road
constexpr float kCaravanRaidedHeat = 12;

inline int treasuryCoin(int money) { return std::clamp(static_cast<int>(money * kTreasuryShare) / 5 * 5, 0, kTreasuryMaxCoin); }
// Coin taken from the strongbox -> money the outfit loses (the chest held kTreasuryShare of it).
inline int treasuryDrain(int coinTaken, int money) { return std::min(money, static_cast<int>(coinTaken / kTreasuryShare)); }
// Who runs supply carts: not dragons, not the Falmer.
inline bool runsCaravans(OutfitKind k) { return k != OutfitKind::Brood && k != OutfitKind::Horde; }
// Who raids outlaw camps: the armies and orders on that ground.
inline bool lawful(OutfitKind k) { return k == OutfitKind::Army || k == OutfitKind::Order; }

}  // namespace gb::rules
