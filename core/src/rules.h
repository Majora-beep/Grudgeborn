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
    case Offense::KickedWhileDown: return 12;
    case Offense::LootedWhileDown: return 24;
    case Offense::Healed: return -12;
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
    if (o == Offense::LootedWhileDown) return t == Temper::Greedy ? 1.8f : t == Temper::Proud ? 1.3f : 1.0f;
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


// ---- mercy: a beaten nemesis at the player's feet (world_mercy.cpp) ----------------------------------------------
// Tables are [temper][hate]: Temper Hothead Proud Cold Coward Greedy Loyal Drifter; Hate None Resentful Vengeful Murderous.
// Negative softens the grudge, positive hardens it. The deeper the hate, the less a kindness moves him, and for the
// proud the more it stings. Every number of the system is here.

// Who goes down instead of dying: nemeses, and anyone whose grudge is past this share of his breaking point.
constexpr float kDownedGrudgeShare = 0.6f;

// Being beaten at all.
constexpr std::array<float, 7> kDefeatDelta{ 8, 12, 4, -6, 2, 5, -4 };

// Walking away and leaving him alive.
constexpr float kSpareDelta[7][4] = {
    /* Hothead */ { -10, 6, 10, 14 },
    /* Proud   */ { 4, 14, 20, 26 },      // being let go is worse than losing
    /* Cold    */ { -8, -6, -4, -1 },     // notes the debt, changes little
    /* Coward  */ { -25, -28, -24, -16 }, // relief
    /* Greedy  */ { -10, -8, -5, -2 },
    /* Loyal   */ { -22, -20, -16, -10 }, // honour: a life for a life
    /* Drifter */ { -18, -15, -11, -6 },
};

// Healing him on top of sparing him. A potion out of the player's own pack counts for more than a spell.
constexpr float kHealDelta[7][4] = {
    /* Hothead */ { -8, -4, -2, 2 },
    /* Proud   */ { 2, 8, 12, 16 },       // patched up by the one who beat him
    /* Cold    */ { -10, -10, -8, -5 },
    /* Coward  */ { -15, -15, -12, -8 },
    /* Greedy  */ { -6, -6, -4, -2 },
    /* Loyal   */ { -18, -16, -14, -9 },
    /* Drifter */ { -14, -12, -10, -6 },
};
constexpr float kPotionHealScale = 1.25f;

// Robbing a beaten man (offenseWeight(LootedWhileDown) x temperGrudgeScale), then:
constexpr float kRobAfterSpareScale = 1.5f;     // spared and robbed: not even worth killing, only robbing
constexpr float kRobAfterHealScale = 1.2f;      // healed only to be robbed...
constexpr float kRobAfterHealColdScale = 0.8f;  // ...unless Cold or Greedy, who call it a fair trade
constexpr float kRobPerSeptim = 1.0f / 50.0f;   // and the more taken the worse, up to
constexpr float kRobValueCap = 15;
constexpr std::array<float, 7> kTookWeaponDelta{ 14, 14, 6, 4, 8, 10, 5 };
// Hit again without being killed.
constexpr std::array<float, 7> kStrikeScale{ 1.0f, 1.5f, 1.0f, 0.7f, 1.0f, 1.2f, 0.8f };

// Repeated mercy: each earlier mercy multiplies this one by (1 + step x mercies), up to the cap. Tempers that soften
// soften more each time (a growing debt); tempers that harden harden more each time (growing humiliation).
constexpr float kRepeatStepSoft = 0.4f, kRepeatCapSoft = 2.2f;
constexpr float kRepeatStepHard = 0.5f, kRepeatCapHard = 2.5f;
// Seen by his own people going soft (or being shamed): softening x0.8, humiliation x1.5.
constexpr float kWitnessSoftScale = 0.8f, kWitnessHardScale = 1.5f;

// A spared man needs time to mend before he can come again (days), whatever he feels. Healed, he mends faster, but a
// kindness that moved him adds days of thinking it over (|net softening| / this many points per day).
constexpr float kRestDaysUnhealed = 5, kRestDaysHealed = 2, kRestDaysSpread = 2;
constexpr float kRestPointsPerDay = 4;
constexpr std::array<float, 7> kRestTemperDays{ -1, 0, 1, 3, 0, 1, 1 };  // hotheads come back early, cowards late

// Life debts. Chance = base + per x earlier mercies, x kDebtHealScale if healed, x kDebtMurderousScale at Murderous.
// No debt if he was robbed or kicked.
constexpr std::array<float, 7> kSwornDebtBase{ 0.03f, 0.0f, 0.05f, 0.10f, 0.05f, 0.25f, 0.12f };
constexpr std::array<float, 7> kSwornDebtPer{ 0.10f, 0.0f, 0.15f, 0.10f, 0.10f, 0.25f, 0.15f };
constexpr std::array<float, 7> kResentedDebtBase{ 0.10f, 0.25f, 0.05f, 0.0f, 0.0f, 0.0f, 0.0f };  // honour binds the proud
constexpr std::array<float, 7> kResentedDebtPer{ 0.10f, 0.20f, 0.05f, 0.0f, 0.0f, 0.0f, 0.0f };
constexpr float kDebtHealScale = 1.6f, kDebtMurderousScale = 0.5f;
constexpr float kResentedDebtDays = 30, kResentedDebtDaysPerMercy = 15;

// A coward who has had enough leaves the life: base + per x earlier mercies (or anyone this stressed: kBreakStressed).
constexpr float kBreakCowardBase = 0.25f, kBreakCowardPer = 0.2f, kBreakStress = 0.85f, kBreakStressed = 0.10f;

// Mercy that softened a Murderous man may drop him a whole step, to Resentful.
constexpr std::array<float, 7> kMurderousShift{ 0.15f, 0.0f, 0.30f, 0.80f, 0.30f, 0.70f, 0.50f };

// Marks for life. Chance when spared: base + per earlier defeat (capped), x healed scale, + per kick.
constexpr float kInjuryBase = 0.22f, kInjuryPerDefeat = 0.08f, kInjuryCap = 0.6f, kInjuryHealedScale = 0.4f, kInjuryPerStrike = 0.12f;
// Which mark, by what beat him: ScarredFace OneEye Limp MaimedHand BrokenJaw Burned.
constexpr float kInjuryWeights[7][kInjuryKinds] = {
    /* Blade   */ { 4, 1, 1, 2, 0, 0 },
    /* Blunt   */ { 1, 0, 3, 1, 3, 0 },
    /* Arrow   */ { 1, 1, 3, 1, 0, 0 },
    /* Fire    */ { 1, 1, 0, 0, 0, 5 },
    /* Frost   */ { 1, 0, 1, 4, 0, 0 },  // frostbitten fingers
    /* Shock   */ { 0, 1, 1, 1, 0, 3 },
    /* Unarmed */ { 1, 1, 0, 0, 4, 0 },
};
constexpr std::array<float, 7> kInjuryGrudge{ 10, 15, 5, 0, 5, 5, 3 };  // marked for life by his enemy
constexpr std::array<int, kInjuryKinds> kInjuryMight{ 0, -1, -1, -1, 0, 0 };  // one eye, a limp, a maimed hand weaken him
constexpr float kInjuryCowardBreak = 0.15f;  // a marked coward is likelier to give up
constexpr const char* kInjuryWhat[kInjuryKinds]{ "a scar across the face", "the loss of an eye", "a limp", "a maimed hand", "a jaw that healed crooked",
                                                 "burns that never healed" };
constexpr const char* kInjuryEpithet[kInjuryKinds]{ "the Scarred", "One-Eye", "the Lame", "Three-Fingers", "Crooked-Jaw", "the Burned" };

// Not only nemeses go down: anyone the world knows may yield when beaten, by temper.
constexpr std::array<float, 7> kYieldChance{ 0.15f, 0.08f, 0.20f, 0.60f, 0.35f, 0.20f, 0.40f };

// Off-screen, the world's own fights mark people too: a duel loser who lives, a named man wounded in battle.
constexpr float kDuelSpared = 0.35f, kDuelWinnerGrows = 0.3f, kDuelMightEdge = 0.08f;
constexpr float kBattleWounded = 0.25f;

inline float injuryChance(int defeats, const MercyReport& r) {
    float c = std::min(kInjuryCap, kInjuryBase + kInjuryPerDefeat * static_cast<float>(std::max(0, defeats - 1)));
    if (r.heal != HealKind::None) c *= kInjuryHealedScale;
    return std::min(1.0f, c + kInjuryPerStrike * static_cast<float>(r.strikes));
}

// Stronger or weaker after the fight. Closeness: 0 a stomp .. 1 he nearly killed the player (health 70%, length 30%).
// A close fight teaches him (he trains, he learns the player's ways); a one-sided beating can break his nerve.
constexpr std::array<float, 7> kGrowBase{ 0.30f, 0.35f, 0.30f, 0.05f, 0.15f, 0.20f, 0.10f };
constexpr std::array<float, 7> kWiltBase{ 0.10f, 0.05f, 0.05f, 0.40f, 0.15f, 0.10f, 0.25f };
constexpr float kGrowPerDefeat = 0.05f;  // every loss teaches him a little more
constexpr float kFightSecondsFull = 90;
constexpr int kMightMin = -3, kMightMax = 5;

inline float closeness(const MercyReport& r) {
    return std::clamp(1.0f - r.playerHealth, 0.0f, 1.0f) * 0.7f + std::clamp(r.fightSeconds / kFightSecondsFull, 0.0f, 1.0f) * 0.3f;
}
inline float growChance(Temper t, const MercyReport& r, int defeats) {
    return std::min(0.9f, kGrowBase[static_cast<std::size_t>(t)] * (0.4f + 1.2f * closeness(r)) + kGrowPerDefeat * static_cast<float>(std::max(0, defeats - 1)));
}
inline float wiltChance(Temper t, const MercyReport& r) { return std::min(0.9f, kWiltBase[static_cast<std::size_t>(t)] * (1.6f - 1.2f * closeness(r))); }

// Abandoning hope: only after an utterly one-sided fight (closeness under kAbandonCloseness); a low chance.
constexpr float kAbandonCloseness = 0.25f, kAbandonBase = 0.12f, kAbandonPerDefeat = 0.05f, kAbandonCap = 0.35f;
// What he does instead, by temper: GaveUp Devoted Schemer. Pious men lean to devotion; never devoted after being robbed or kicked.
constexpr float kAbandonWeights[7][3] = {
    /* Hothead */ { 2, 1, 1 },
    /* Proud   */ { 1, 0.2f, 4 },
    /* Cold    */ { 1, 0.3f, 5 },
    /* Coward  */ { 5, 2, 1 },
    /* Greedy  */ { 1, 0.5f, 4 },  // he has the coin for it
    /* Loyal   */ { 2, 3, 0.5f },
    /* Drifter */ { 4, 2, 0.5f },
};
constexpr float kDevotionPietyScale = 2.0f;  // traits.piety > 0.5
// A schemer pays a gang or an assassins' guild every so often; their heat for the player rises by this much.
constexpr int kSchemeDaysMin = 8, kSchemeDaysMax = 20;
constexpr float kSchemeHeatMin = 15, kSchemeHeatMax = 30;

inline float abandonChance(int defeats, const MercyReport& r) {
    const float c = closeness(r);
    if (c >= kAbandonCloseness) return 0;
    return std::min(kAbandonCap, kAbandonBase + kAbandonPerDefeat * static_cast<float>(std::max(0, defeats - 1))) * (1 - 0.5f * c / kAbandonCloseness);
}

// Cheating death: a nemesis the player killed wasn't quite dead. Extremely slim; the stubborn more so.
constexpr float kCheatDeath = 0.01f;
constexpr std::array<float, 7> kCheatDeathTemper{ 1.5f, 1.5f, 1.0f, 0.5f, 1.0f, 1.0f, 1.0f };
constexpr int kCheatDeathDaysMin = 20, kCheatDeathDaysMax = 45;  // until he turns up again
constexpr float kCheatDeathGrudge = 30, kCheatDeathInjury = 0.7f;

inline std::size_t ti(Temper t) { return static_cast<std::size_t>(t); }
inline std::size_t hi(Hate h) { return static_cast<std::size_t>(h); }

// How far a spared man's grudge moves (before WorldSettings::grudgeScale). mercies = times spared before this one.
// Split into the mercy (spare + heal) and the cruelty (robbed, kicked) so callers can tell them apart.
struct MercyDelta {
    float mercy = 0, cruelty = 0;
    float total() const { return mercy + cruelty; }
};
inline MercyDelta mercyDelta(Temper temper, Hate hate, const MercyReport& r, int mercies) {
    const std::size_t t = ti(temper), h = hi(hate);
    const float n = static_cast<float>(mercies);
    MercyDelta d;
    d.mercy = kSpareDelta[t][h];
    if (r.heal != HealKind::None) d.mercy += kHealDelta[t][h] * (r.heal == HealKind::Potion ? kPotionHealScale : 1.0f);
    if (d.mercy < 0) d.mercy *= std::min(kRepeatCapSoft, 1 + kRepeatStepSoft * n);  // a growing debt
    else d.mercy *= std::min(kRepeatCapHard, 1 + kRepeatStepHard * n);              // growing humiliation
    if (r.witnessed) d.mercy *= d.mercy < 0 ? kWitnessSoftScale : kWitnessHardScale;
    if (r.robbed) {
        float rob = offenseWeight(Offense::LootedWhileDown) * temperGrudgeScale(temper, Offense::LootedWhileDown);
        if (r.heal != HealKind::None) rob *= (temper == Temper::Cold || temper == Temper::Greedy) ? kRobAfterHealColdScale : kRobAfterHealScale;
        else rob *= kRobAfterSpareScale;
        rob += std::min(kRobValueCap, static_cast<float>(r.robbedValue) * kRobPerSeptim);
        if (r.tookWeapon) rob += kTookWeaponDelta[t];
        d.cruelty += rob;
    }
    d.cruelty += static_cast<float>(r.strikes) * offenseWeight(Offense::KickedWhileDown) * kStrikeScale[t];
    if (r.witnessed) d.cruelty *= kWitnessHardScale;
    return d;
}

}  // namespace gb::rules
