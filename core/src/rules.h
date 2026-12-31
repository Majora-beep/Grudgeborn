#pragma once
// Every tuning number of the simulation lives here, so the rules can be read,
// tweaked or swapped (e.g. for enRAGE's own rules, once permitted) in one place.
#include "gb/outfit.h"
#include "gb/reputation.h"
#include "gb/rng.h"

#include <algorithm>
#include <array>
#include <string_view>

namespace gb::rules {

// Faction safeguards (World::safeguardDaily): the share of what it began with an outfit is never long without.
constexpr int kRemnantNamed = 6;            // officers and men with a name left of an army that lost the war (world_surges.cpp)

// Masks (INI [Masks] Mode): who sees through one, and how it comes out.
constexpr float kMaskKnows = 20;            // grudge against the bare face from which a man knows him under the mask
constexpr float kMaskAsks = 0.02f;          // a day: a man wronged by the masked stranger finds out who it was
constexpr float kMaskHunts = 0.04f;         // ...one of a hunting temper
constexpr float kMaskTalk = 0.005f;         // more for each other man so wronged (up to ten): it gets about

inline constexpr float kBackingArmy = 0.7f;      // the Empire, the Sons, the holds (the Thalmor's own is in outfits.json)
inline constexpr float kBackingOther = 0.35f;    // everyone else: enough to go on with
inline constexpr float kBackingPerDay = 0.1f;    // of what it began with, a day (two men at least)
inline constexpr float kBackingBare = 0.6f;      // under this much of that share, the help is there the next day

// Island outfits (Solstheim's) abroad: the rare exceptions to keeping to the island.
inline constexpr float kAbroadContract = 0.15f;  // weight of an off-island contract for an outfit whose "abroad" allows it
inline constexpr float kAbroadNemesis = 0.15f;   // an island nemesis crossing the sea after the player (weight), alone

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
    case Offense::Drink: return -8;
    case Offense::Coin: return -10;
    case Offense::Help: return -20;
    case Offense::Defused: return -12;
    case Offense::Mercy: return -18;
    case Offense::KickedWhileDown: return 12;
    case Offense::LootedWhileDown: return 24;
    case Offense::Healed: return -12;
    default: return 0;
    }
}

// Blows in one fight are one wrong, not one each: the first counts in full, the rest a little, up to this share of one.
constexpr float kFightBlowShare = 0.15f, kFightCap = 1.5f;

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

// ---- witnesses and reputation ----
// Odds of report / fear / quiet by temper (Hothead, Proud, Cold, Coward, Greedy, Loyal, Drifter).
inline std::array<float, 3> witnessOdds(Temper t) {
    static constexpr std::array<std::array<float, 3>, 7> odds{ { { 0.55f, 0.05f, 0.40f }, { 0.60f, 0.10f, 0.30f }, { 0.25f, 0.05f, 0.70f },
                                                                 { 0.20f, 0.65f, 0.15f }, { 0.20f, 0.10f, 0.70f }, { 0.70f, 0.10f, 0.20f },
                                                                 { 0.25f, 0.15f, 0.60f } } };
    return odds[static_cast<std::size_t>(std::min<int>(static_cast<int>(t), 6))];
}
inline float crimeSeverity(Crime c) {  // scales report and fear odds, infamy, the reported bounty
    switch (c) {
    case Crime::Murder: return 3.0f;
    case Crime::Assault: return 1.5f;
    case Crime::HorseTheft: return 1.2f;
    case Crime::Theft: case Crime::Pickpocket: return 0.8f;
    default: return 0.4f;
    }
}
inline int reportBounty(Crime c) {  // on top of the game's own bounty: the story reached the jarl's steward
    switch (c) {
    case Crime::Murder: return 100;
    case Crime::Assault: return 20;
    case Crime::HorseTheft: return 25;
    case Crime::Theft: case Crime::Pickpocket: return 15;
    default: return 5;
    }
}
inline bool violent(Crime c) { return c == Crime::Murder || c == Crime::Assault; }
inline float deedRenown(Deed d) {
    switch (d) {
    case Deed::Rescue: return 6;
    case Deed::Charity: return 1;
    case Deed::Healed: return 2;
    case Deed::CampCleared: return 10;
    case Deed::Mercy: return 2;
    default: return 0;
    }
}

// ---- followers ----
constexpr float kSharedBlame = 0.6f;       // each of player and follower, when both did it
constexpr float kFollowerTensionPerHour = 1.0f / 96;  // a follower's nemesis turns up less often than the player's
constexpr float kAmbushAtHomePerDay = 0.04f;  // a dismissed follower's nemesis catches him at home

// Lawful outfits: killing their men is infamy. Outlaws and monsters: renown.
inline bool lawful(OutfitKind k) { return k == OutfitKind::Army || k == OutfitKind::Order || k == OutfitKind::Guild || k == OutfitKind::Family; }
inline bool outlaw(OutfitKind k) { return k == OutfitKind::Gang || k == OutfitKind::Cult || k == OutfitKind::Horde || k == OutfitKind::Brood; }

// What the world calls a follower, first match wins ("" = no title yet).
template <class F>
inline std::string followerTitle(const F& f) {
    if (f.dragonKills >= 1) return "Dragonbane";
    if (f.nemesisKills >= 2) return "Grudge-Ender";
    if (f.lawfulKills >= 8) return "Kinslayer";
    if (f.outlawKills >= 12) return "Bandit-Bane";
    if (f.downs >= 4) return "the Unbroken";
    if (f.mercies >= 3) return "the Merciful";
    if (f.robberies >= 4) return "Light-Fingers";
    if (f.infamy >= 60) return "the Red";
    if (f.renown >= 60) return "the Bold";
    return {};
}
// Added to what finishing a beaten man weighs (alignment.json killed_beaten, 15 points): he had given up (10), or been let live (12).
constexpr float kKilledYielded = 0.67f, kKilledLetGo = 0.8f;
constexpr float kDragonRenown = 10;                   // a nameless dragon killed in a hold (a named one: 25)
constexpr std::array<float, 3> kFameSteps{ 50, 120, 250 };  // renown + infamy that gets a chronicle mention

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
    if (a.kind == OutfitKind::Power || b.kind == OutfitKind::Power) return 0;  // Powers stand apart (followers carry their mood)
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

// Who may go down instead of dying: nemeses, and anyone whose grudge is past this share of his breaking point.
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
// Strangers who yield when beaten (DownedYields only, and only men the player met before this fight): rare, so
// Skyrim's own combat stays as it is. x YieldChanceScale.
constexpr std::array<float, 7> kYieldChance{ 0.02f, 0.01f, 0.02f, 0.06f, 0.04f, 0.02f, 0.03f };
// "Yield!" (World::yieldChance): the chance he gives up when the player demands it, by temper, at the edge of death. Just
// under SurrenderHealth it is kAskedAtEdge of that. Less with hate in him, more men beside him, or the player as badly hurt.
constexpr std::array<float, 7> kAskedYield{ 0.30f, 0.20f, 0.45f, 0.95f, 0.75f, 0.35f, 0.65f };
constexpr float kAskedAtEdge = 0.5f;
constexpr float kAskedHate = 0.6f, kAskedNemesis = 0.6f;  // both, for a nemesis who hates
constexpr float kAskedFriends = 0.7f;                     // others still fighting beside him
constexpr float kAskedPlayerHurt = 0.25f, kAskedPlayerHurtShare = 0.5f;
// Global limits on the downed state (INI overrides: MaxHostiles, CooldownMinutes).
constexpr int kDownedMaxHostiles = 4;           // more than this fighting the player: only a nemesis goes down
constexpr float kDownedCooldownMinutes = 10;    // real minutes between downings (nemeses too)
constexpr int kDownedAtOnce = 1;                // one downed man at a time, nemeses included
constexpr float kDownedAgainMinutes = 30;       // the same man won't go down again this soon

// Off-screen, the world's own fights mark people too: a duel loser who lives, a named man wounded in battle.
constexpr float kDuelSpared = 0.35f, kDuelWinnerGrows = 0.3f, kDuelMightEdge = 0.08f;
constexpr float kBattleWounded = 0.25f;

// Wars (world_wars.cpp). A war spends both sides: a long peace after it, and a chief fresh from one war (or still in one)
// is slow to start the next. Without this the same two outfits went back to war within days of every peace.
constexpr int kPeaceDaysMin = 60, kPeaceDaysMax = 120;  // the truce after a war ends; x1.5 when they agreed one
constexpr float kWarSpentGrievance = 0.7f;               // grievance left once a war has bled it
constexpr int kWarWearyDays = 240;                       // an outfit that fought a war in this window...
constexpr float kWarWeary = 0.35f;                       // ...is this much as hungry for another, per war
constexpr float kWarSecondFront = 0.15f;                 // already at war elsewhere
constexpr float kWarTiring = 1.0f / 30.0f;               // a war cools this much more a day for every day it has lasted: months, not years
constexpr int kWarRunaway = 200;                         // battles no war reaches now: one from an older save that could not end
constexpr float kNeutralFloor = -10.0f;                  // Outfit::neutral and an army never sink below this
constexpr float kWarStartChance = 0.25f;                 // a flashpoint between bitter, hungry neighbours becomes a war
// Deep enmities don't fade to nothing: without fresh wrongs, a pair outfits.json starts at kOldHatredBelow or worse
// (the Dawnguard and the Volkihar, the Forsworn and the holds) settles toward this share of it, so old enemies keep
// simmering and the world keeps having the odd war after the history's first ones are over. The rest fade to neutral.
constexpr float kOldHatredBelow = -50, kOldHatred = 0.5f;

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

// Beaten and let live, and no enemy of the player before that fight: does he become one? (World::grudgeTaken; user, 2026-12-28:
// healing or sparing someone must not make a nemesis of him by itself.) The anger of the fight is not enough: it is weighed
// once, when the player is done with him. Temper order: Hothead Proud Cold Coward Greedy Loyal Drifter.
constexpr std::array<float, 7> kTakesBase{ 0.28f, 0.32f, 0.14f, 0.06f, 0.14f, 0.10f, 0.06f };  // plainly spared by a player nobody knows
constexpr float kTakesOld = 0.40f;          // x the share of his breaking point he already bore before the fight
// One-sided (+) or close (-): being swatted aside shames the proud, and tells the rest to leave it be.
constexpr std::array<float, 7> kTakesOneSided{ 0.05f, 0.12f, -0.06f, -0.05f, -0.06f, -0.04f, -0.05f };
constexpr std::array<float, 7> kTakesBy{ 0, 0.02f, 0.03f, 0.08f, 0.03f, 0.05f, -0.08f };  // BeatenBy: fire hurts longest, fists are a brawl
constexpr float kTakesWitnessed = 0.08f, kTakesWitnessedProud = 0.15f;  // his own people saw it
constexpr float kTakesAgain = 0.08f, kTakesAgainCap = 0.24f;            // each beating before this one
constexpr float kTakesMaimed = 0.20f;
constexpr float kTakesRobbed = 0.22f, kTakesWeapon = 0.10f, kTakesPerSeptim = 1.0f / 3000.0f, kTakesValueCap = 0.12f;
constexpr float kTakesKick = 0.12f, kTakesKickCap = 0.36f;
constexpr float kTakesPressed = 0.30f, kTakesPressedCap = 0.25f;  // threatened as he lay there: x that grudge / his breaking point
constexpr std::array<float, 7> kTakesHealed{ 0.55f, 0.90f, 0.45f, 0.25f, 0.55f, 0.25f, 0.35f };  // x, healed; a potion of the player's own a little further
constexpr float kTakesPotion = 0.85f;
constexpr float kTakesGoodName = 0.6f;      // x (1 - this) for one revered; half of that for the wicked, who like him no better for it
constexpr float kTakesBadName = 0.6f;       // x (1 + this) for one reviled...
constexpr float kTakesFeared = 0.5f;        // ...but cowards and drifters would rather not: x (1 - this)
// The player's ties to the factions (World::factionTies, -1..1; user, 2026-12-28): x (1 - this x ties), so a friend of his own
// people is halved, and a friend of their enemies half as much again.
constexpr float kTakesTies = 0.5f;
constexpr float kTiesOwn = 0.6f, kTiesOthers = 0.4f;  // what his own faction thinks of the player, and the company the player keeps
constexpr float kTiesMember = 0.6f;         // the player is one of them (the game's own factions)
constexpr float kTiesFloor = 0.15f;         // weaker feelings than this about the player are not worth counting
constexpr float kTiesAlly = 0.6f;           // sworn allies: at least this close
constexpr float kTakesMin = 0.01f, kTakesMax = 0.95f;
constexpr float kTakesLeft = 0.25f;         // let go: what is left of the anger of that fight...
constexpr float kTakesLeftCap = 0.55f;      // ...at most this share of his breaking point (or what he bore before)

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
constexpr float kCheatDeath = 0.002f;
constexpr std::array<float, 7> kCheatDeathTemper{ 1.5f, 1.5f, 1.0f, 0.5f, 1.0f, 1.0f, 1.0f };
constexpr int kCheatDeathDaysMin = 20, kCheatDeathDaysMax = 45;  // until he turns up again
constexpr float kCheatDeathGrudge = 30, kCheatDeathInjury = 0.7f;
// Shame and madness (world_shame.cpp): shame per beating the player spares him, by what came with it.
constexpr float kShameSpared = 1, kShameRobbed = 1, kShameKicked = 1, kShameDisarmed = 0.5f;
constexpr float kShameWitnessed = 2;       // his own men saw it
constexpr float kShameSeat = 3;            // an officer this shamed loses his seat at the next daily round
constexpr float kShameSeatGrudge = 15;
constexpr float kShameBarsRise = 1.5f;     // this much shame and no shake-up raises him
constexpr float kShameFadePerDay = 0.03f;  // face slowly regained     // and hates the player more for it
constexpr float kShameMad = 8;             // past this, his mind may break
constexpr float kMadChance = 0.1f;         // per shaming past kShameMad (doubled for the proud)
constexpr int kMadMight = 2;               // the mad fight harder

// Death threats (world_threats.cpp).
constexpr float kThreatTakenGrudge = 10;   // a threatened man's grudge: at least his breaking point plus this
constexpr float kThreatTakenGear = 1.0f;   // gear xp: one step, readied for the player
constexpr float kThreatWeight = 6;         // added to his weight among the nemeses who might come
constexpr int kThreatGapHours = 12;        // between two threatened men setting out
constexpr int kThreatAmbushMen = 2;        // the cold bring this many more to their ambush
constexpr float kThreatKeptHeat = 10, kThreatKeptStress = 0.25f;  // kill him anyway: his outfit is shaken
constexpr float kComebackNemesis = 0.015f;  // a nemesis whose death was not made sure (soul trap, fire) comes back this often (x temper): very rare
constexpr float kComebackBriarheart = 0.6f;     // a Forsworn back from the dead: this often a Briarheart
constexpr float kComebackBargain = 0.5f, kComebackBargainFavour = 25;  // a man his Power favours: a bargain
constexpr float kComebackTurned = 0.12f;        // anyone: turned by vampires who found him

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


// ---- favours and debts (world_favors.cpp) ---------------------------------------------------------------------------
// Temper order everywhere: Hothead Proud Cold Coward Greedy Loyal Drifter.

// What a rescue is worth to the one saved (x gratitude by temper). The rescued's outfit owes a share too.
constexpr float kRescueFavour = 35, kLifeFavour = 80, kOutfitShare = 0.25f;
constexpr std::array<float, 7> kGratitude{ 1.0f, 0.8f, 0.8f, 1.2f, 0.7f, 1.3f, 0.9f };
// Saved by the player while hating him: the grudge falls by this much (x gratitude); the proud owe it resentfully.
constexpr float kRescueSoftens = 25;
constexpr float kRescueHeat = 5;  // the attacker's outfit holds it against the rescuer
// The mercy debts as ledger entries.
constexpr float kSwornLifeFavour = 100, kResentedLifeFavour = 60, kSparedPlayerFavour = 100;

// Daily fade of favour owed, by the debtor's temper: the loyal remember, the greedy and cold forget. Life debts fade at
// half speed; outfits forget slowly; the player's own debts don't fade (the creditor's patience runs out instead).
constexpr std::array<float, 7> kFavourFade{ 0.6f, 0.4f, 1.2f, 0.5f, 1.5f, 0.1f, 0.8f };
constexpr float kOutfitFavourFade = 0.3f, kLifeFadeScale = 0.5f;

// Repayment costs (favour spent) and what a debtor needs to pay that way.
constexpr std::array<float, static_cast<std::size_t>(Repayment::Count)> kRepayCost{ 5, 15, 25, 0 /* by bounty */, 0 /* by gold */, 50 };
constexpr float kInfluencePerBounty = 1.0f / 25.0f, kInfluenceMin = 10, kInfluenceMax = 80;
constexpr float kLifeRepayMin = 40;            // only a big debt pulls you out of a lost fight
constexpr int kRoomPrice = 10, kDrinkPrice = 5;
constexpr float kCoinPerFavour = 3, kCoinMin = 25, kCoinMax = 400, kGoldPerFavourSpent = 8;
// Debts are repaid in person only. To the player: a loaded debtor within kRepayRange metres or in the same interior cell,
// or a sim person last seen in the player's hold, brought into the scene by the game (Influence, Muscle, ambush
// warnings). NPC to NPC off-screen: last seen in the same hold. Outfit to outfit: sharing ground; in a war, only on the
// contested hold. Debts that never meet only fade.
constexpr float kRepayRange = 30;
constexpr float kCrossingRepay = 0.25f;     // paths crossed: chance a present debtor repays (x haste), once a day at most
constexpr float kNpcRepay = 0.05f, kNpcRepayCost = 15;          // daily, NPC to NPC in the same hold (x haste)
constexpr float kOutfitRepay = 0.03f, kOutfitRepayCost = 15;   // daily, outfits sharing ground: coin sent over
constexpr int kOutfitRepayGold = 100;

// Timing by temper. Weights per repayment (Hospitality Information Muscle Influence Coin Life): 0 = never that way.
// Hotheads repay with violence; cowards only in safe ways (coin, warnings, a word or a room), never muscle.
constexpr std::array<std::array<float, 6>, 7> kRepayWeight{ {
    { 1, 0, 1.5f, 0, 0, 1.5f },  // Hothead
    { 1, 1, 1, 1, 1, 1 },        // Proud
    { 1, 1, 1, 1, 1, 1 },        // Cold
    { 1, 1, 0, 1, 1, 0 },        // Coward
    { 1, 1, 1, 1, 0.5f, 1 },     // Greedy
    { 1, 1, 1, 1, 1, 1 },        // Loyal
    { 1, 1, 1, 1, 1, 1 },        // Drifter
} };
// How eagerly he repays unprompted (crossing paths, off-screen): the proud hate owing, the cold wait for a fitting
// moment (an inn, an arrest, a lost fight, an ambush) and never repay in passing.
constexpr std::array<float, 7> kRepayHaste{ 1.0f, 3.0f, 0.0f, 1.0f, 0.5f, 1.5f, 1.0f };
inline float repayWeight(Temper t, Repayment r) { return kRepayWeight[static_cast<std::size_t>(t)][static_cast<std::size_t>(r)]; }

// Word spreads: a rescue others saw raises the player's renown in the hold and cools the rescued's outfit; the taverns
// tell it the next day.
constexpr float kRenownRescue = 10, kRenownLifeScale = 2, kRenownMax = 100, kRenownFade = 0.2f;
constexpr float kWitnessedHeatDrop = 10, kWitnessedOutfitShare = 0.25f;

// Debts outlive people: a dead creditor's claim passes to his nearest kin; a dead debtor's kin honour it by temper.
constexpr std::array<float, 7> kHonourInherited{ 0.4f, 0.6f, 0.3f, 0.3f, 0.0f, 0.85f, 0.2f };
constexpr float kInheritedScale = 0.75f;

// Loans: the greedy (lieutenant or better, or rich outfits) and money-minded outfits lend to the player.
inline constexpr std::array<std::string_view, 3> kLenderOutfits{ "blackbriar", "thievesguild", "caravans" };
constexpr int kLoanMax = 2000, kPersonLoanMax = 500;
constexpr float kLoanRatePerDay = 0.01f, kGreedyLoanRatePerDay = 0.02f, kSoldRatePerDay = 0.03f;
constexpr float kLoanDays = 14, kSoldDays = 7, kCollectEveryDays = 3, kGoldPerFavour = 8;
constexpr float kLoanRepaidFavour = 15, kLoanRepaidLateScale = 0.4f;
// Selling a debt: a creditor short of coin (greedy, or his outfit poor) sells what the player owes him to a gang.
constexpr float kSellDebt = 0.02f;
constexpr int kPoorOutfit = 200;

// Standing unlocks (World::perks): favour the outfit owes the player, less half its heat for him.
constexpr float kHavenStanding = 60, kDiscountStanding = 30, kLookAwayStanding = 50;
constexpr float kDiscountPerStanding = 0.002f, kDiscountMax = 0.25f;
constexpr int kMinorCrimeGold = 100;

// ---- patrol aid: allied patrols nearby join the player's fight, by how much the outfit likes him -------------------
// Standing here = what the outfit owes the player (ledger) - heat/2 + renown in its own holds.
constexpr float kAidFriendly = 15;              // friendly: only against their own enemies, outlaws (lawful), creatures
constexpr float kAidAllied = 40;                // allied: against anyone who attacks the player
constexpr float kAidSworn = 75;                 // sworn: from farther away; an officer brings the rest
constexpr std::array<float, 4> kAidRange{ 0, 40, 60, 100 };  // metres, by level (INI AidRange scales the allied 60)
constexpr float kAidCallRange = 150;            // a sworn officer's call
constexpr float kAidAllyRelation = 40;          // relation at/above which the attacker's outfit is their ally
constexpr float kAidEnemyRelation = -30;        // ...at/below which it's their enemy (or a running war)
constexpr std::array<std::string_view, 1> kUnarmedOutfits{ "college" };  // never patrol (Families never either)
constexpr float kAidBondHeat = 3;               // a patrol that helped: heat down (standing up 1.5)
constexpr float kAidBondGrudge = 5;             // ...and the named men who were there hold a little less against him
constexpr float kAidLossHeat = 6;               // each man lost in a reckless fight (the player started it, or half fell)
constexpr float kPatrolChance = 0.04f;          // per check (the plugin asks every 20 s fighting on a road)
constexpr float kPatrolCooldownHours = 12;      // game hours between sim patrols
constexpr int kPatrolMin = 2, kPatrolMax = 4;   // men; sworn +1
// Turncoats: a man of a helping patrol who hates the player may attack him anyway (the most he'd ever turn, at a full
// grudge). Cold men only when it's safe; cowards only when the player is losing; loyal men rarely defy their patrol.
constexpr std::array<float, 7> kTurnChance{ 0.20f, 0.12f, 0.10f, 0.04f, 0.08f, 0.03f, 0.10f };
constexpr float kTurnMinGrudge = 0.35f;         // share of his breaking point below which he never turns (unless he hates)
constexpr float kTurnNemesis = 0.6f;            // a nemesis in the patrol: his own grudge, not the patrol's standing
constexpr float kTurnHeldBack = 0.3f;           // the outfit is sworn to the player: his comrades hold him back
constexpr float kTurnFewComrades = 1.6f, kTurnBusyComrades = 1.15f, kTurnAlone = 1.2f, kTurnHurt = 1.3f, kTurnLosing = 1.6f;
constexpr float kTurnCowardHealth = 0.3f;       // a coward turns only with the player this low
constexpr float kTurnMax = 0.9f;
constexpr std::array<float, 4> kTurnSubdued{ 0.0f, 0.25f, 0.5f, 0.8f };  // his comrades side with the player, by aid level
constexpr float kTurncoatHeatShare = 0.1f;      // killing him in self-defence: this share of the usual heat
constexpr std::int64_t kTurncoatWindowHours = 6;  // ...if he turned this recently
constexpr std::array<float, 7> kTurncoatNemesis{ 0.7f, 0.5f, 0.4f, 0.15f, 0.3f, 0.35f, 0.3f };  // he lives: a nemesis
constexpr float kTurncoatGrudge = 15;           // ...or at least a deeper grudge
constexpr float kAmbushHelp = 0.5f, kAmbushCancel = 0.5f;  // a debtor in the hold acts; a warning calls it off this often

// The player's debts: ignored past the creditor's patience, they turn into a grudge (an ingrate).
constexpr std::array<float, 7> kIngratePatienceDays{ 10, 12, 30, 40, 8, 45, 20 };
constexpr std::array<float, 7> kIngrateScale{ 0.5f, 0.6f, 0.3f, 0.2f, 0.5f, 0.4f, 0.3f };
constexpr float kWrongedCreditorScale = 0.5f;  // wronging someone you owe: favour x this, as grudge, on top
constexpr float kGiftRepays = 1.0f;            // a kindness to your creditor repays |offenseWeight| x this

// Oaths under pressure: a sworn debtor whose outfit is after the player (heat >= kOathPressureHeat) may break his oath
// (Oathbreaker, nemesis again) or, if loyal, leave his outfit rather than break it. Daily chance x heat/100.
constexpr float kOathPressureHeat = 40;
constexpr std::array<float, 7> kOathPressure{ 0.04f, 0.03f, 0.03f, 0.05f, 0.05f, 0.03f, 0.04f };

// Indebted officers soften their outfit's heat for the player; an indebted leader keeps it from hunting unprovoked.
constexpr float kOfficerSoften = 1.5f, kLeaderOwesCap = 25, kProvoked = 10;

// Debts between outfits and people feed relations; an outfit deep in another's debt joins its wars.
constexpr float kOutfitDebtRelation = 0.01f, kPersonDebtRelation = 0.002f;
constexpr float kAllyThreshold = 30, kAllyChance = 0.3f, kAllyCost = 20, kAllyEnemyRelation = 15;
// Off-screen: rescues between named comrades in a war, and a third outfit relieving a hard-pressed one.
constexpr float kWarRescue = 0.15f, kWarRescueLife = 0.4f, kWarRelief = 0.05f, kReliefFavour = 30, kReliefRelation = 10;


// ---- what a beaten man says (World::downedLine) -----------------------------------------------------------------
// By temper (Hothead Proud Cold Coward Greedy Loyal Drifter); [0] when he doesn't hate the player, [1] when he does.
using Lines3 = std::array<std::string_view, 3>;
inline constexpr std::array<std::array<Lines3, 2>, 7> kDownedLines{ {
    { { { "Enough! Enough, I yield!", "Gah... you got lucky.", "Finish it, or get out of my sight." },
        { "Curse you!", "Go ahead, do it! I'll see you in Sovngarde.", "This isn't over. You hear me? It's never over." } } },
    { { { "I yield. You fought well.", "Do it quickly, if you've any honour.", "Beaten... by you." },
        { "Go ahead, do it.", "I won't beg. Not to you.", "Kill me, or I'll never stop." } } },
    { { { "Well. Get on with it.", "You've made your point.", "Do what you came to do." },
        { "Finish it. You'll regret it if you don't.", "Remember my face.", "Go on, then." } } },
    { { { "Spare me, please!", "Don't kill me! I'll go, I swear!", "Please! I have gold, take it!" },
        { "I won't ever come after you again, I swear it!", "Mercy! Please, it was a mistake!", "Spare me, please, I beg you!" } } },
    { { { "Take my coin, just let me live!", "Wait, wait! We can make a deal!", "Gold? I've got gold. Name it." },
        { "Alright, you win! What's my life worth to you?", "Spare me and I'll pay. Anything.", "Curse you... how much?" } } },
    { { { "I yield. Do with me what you will.", "Spare me, and I'll not forget it.", "Tell my kin I fought well." },
        { "Do it. My brothers will avenge me.", "Kill me, and they'll come for you.", "Curse you. Go ahead." } } },
    { { { "Easy, easy. I'm done.", "Spare me. I'm leaving these parts.", "You win. I won't ever come after you again." },
        { "Curse you!", "Spare me... please.", "Go ahead, do it." } } },
} };
// Beaten by the player before: what he says the second time round.
// "Yield!" - and he won't.
inline constexpr std::array<std::array<std::string_view, 2>, 7> kYieldRefused{ {
    { "Yield? To you? Never!", "I'll bleed on you first!" },
    { "I kneel to no one.", "You'll have to take my life. I won't hand it to you." },
    { "No.", "You haven't won yet." },
    { "And let you cut my throat? No!", "Stay back! Stay back, I said!" },
    { "My life's worth more than your word.", "Not for free, I won't." },
    { "I won't shame my own by kneeling.", "They'd never kneel for you. Nor will I." },
    { "I've come through worse than you.", "Not today, friend." },
} };
inline constexpr std::array<Lines3, 7> kDownedAgain{ {
    { "Again?! Curse you!", "You again... just end it.", "Every time. Every damned time." },
    { "Twice now. Don't shame me with mercy again.", "Finish it this time.", "You again. Do it properly." },
    { "So. Again.", "You should have killed me last time.", "Get it over with." },
    { "Not again, please! I learned, I swear!", "Spare me again, I'll never cross you!", "Please, not again!" },
    { "Last time I paid you nothing. This time, name a price!", "Again? Let's talk.", "Spare me once more, it'll be worth your while." },
    { "Spare me again, and I owe you twice.", "You again. Do what you must.", "My brothers warned me about you." },
    { "Should've left these parts. Spare me?", "Alright, alright, I'm done for good.", "You again. I'm finished." },
} };
// Kicked while he's down.
inline constexpr std::array<std::array<std::string_view, 2>, 7> kDownedKicked{ {
    { "Coward! Fight me standing!", "Curse you!" },
    { "Have you no honour?", "Just kill me already!" },
    { "Are you done?", "I'll remember that." },
    { "Please, stop! Please!", "I yield, I yield!" },
    { "Stop! I'll pay!", "Bastard!" },
    { "My kin will hear of this.", "Curse you!" },
    { "Ow! Enough!", "Just kill me already!" },
} };
// A coward whose grudge would make him a nemesis mostly pays others instead (Resolve::Schemer): he rarely comes himself.
constexpr float kCowardSchemes = 0.85f;
// ...and, seeing the player in his town, he may pay a guard to accuse him of a crime he didn't commit. Weighed once a
// day per coward who sees him; after it works, not again for a while. Bounty by hate (Resentful, Vengeful, Murderous).
constexpr float kFrameChance = 0.12f, kFrameCooldownDays = 10;
// ...and when the guard comes for the player, a bolder coward stands beside him clapping and cheering; a more cowardly one
// slips away. His nerve: hate emboldens him, strength too; every beating the player gave him takes some away.
constexpr float kGloatBase = 0.25f, kGloatPerHate = 0.15f, kGloatPerMight = 0.06f, kGloatPerDefeat = 0.1f, kGloatMax = 0.8f;
inline float gloatChance(Hate h, int might, int defeats) {
    const float nerve = kGloatBase + kGloatPerHate * static_cast<float>(static_cast<int>(h) - 1) + kGloatPerMight * static_cast<float>(might) -
                        kGloatPerDefeat * static_cast<float>(defeats);
    return std::clamp(nerve, 0.0f, kGloatMax);
}
constexpr std::array<int, 3> kFrameBounty{ 40, 100, 250 };
inline constexpr std::array<std::string_view, 3> kFrameCrime{ "theft", "pickpocketing", "trespassing" };


// ---- great men send others (World::shapeEncounter) -------------------------------------------------------------
// A nemesis of rank or wealth mostly sends his people after the player; when he comes himself he brings his best.
// By tier (Leader Captain Lieutenant Soldier): chance he sends others instead, and the escort he brings.
constexpr std::array<float, 4> kSendOthers{ 0.7f, 0.5f, 0.25f, 0.0f };
constexpr std::array<int, 4> kEscort{ 4, 3, 2, 0 };
constexpr float kWealthySend = 0.15f;  // a rich outfit (or a family, or a guild he leads) makes sending easier...
constexpr int kWealthyEscort = 1;      // ...and the escort bigger
constexpr int kWealthyMoney = 2000, kMaxCrew = 6;
inline std::size_t tierIndex(Tier t) { return t == Tier::None ? 3 : std::min<std::size_t>(static_cast<std::size_t>(t), 3); }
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
// Carts on the roads (world_carts.cpp)
constexpr float kTradeAmbushChance = 0.03f;            // ...waiting for a cart of trade goods (one goes out every day)
constexpr float kCartBanditChance = 0.05f;             // bandits without a name waiting for a cart no rival wants
constexpr float kCartLiveAmbush = 0.3f;                // one in front of the player that nobody waited for is fallen on after all
constexpr int kCartDepartMin = 4, kCartDepartMax = 11; // they set out in the morning (hours after midnight)
constexpr float kCartOnline = 7000.0f;                 // on the road in the game this near the player
constexpr float kCartMinSpawn = 3500.0f;               // never put down nearer than this
constexpr float kCartSlackHours = 3.0f;                // early or late by up to this, to cross the player's way
constexpr float kCartAhead = 1700.0f;                  // the horse walks to a point this far down the road
constexpr double kCartPause = 1.5;                     // hours between one cart in front of the player and the next
constexpr int kWreckDays = 4;                          // a robbed cart's wreck stands this long
constexpr int kCartAttackMin = 3, kCartAttackMax = 5;
constexpr float kCaravanRaidedHeat = 12;

inline int treasuryCoin(int money) { return std::clamp(static_cast<int>(money * kTreasuryShare) / 5 * 5, 0, kTreasuryMaxCoin); }
// Coin taken from the strongbox -> money the outfit loses (the chest held kTreasuryShare of it).
inline int treasuryDrain(int coinTaken, int money) { return std::min(money, static_cast<int>(coinTaken / kTreasuryShare)); }
// Who runs supply carts: not dragons, not the Falmer.
inline bool runsCaravans(OutfitKind k) { return k != OutfitKind::Brood && k != OutfitKind::Horde; }
// Who raids outlaw camps: the armies and orders on that ground.
inline bool raidsOutlaws(OutfitKind k) { return k == OutfitKind::Army || k == OutfitKind::Order; }

// ---- a spared man giving up the man above him (world_leads.cpp) ----
// By temper (Hothead, Proud, Cold, Coward, Greedy, Loyal, Drifter): the chance he talks, before anything else.
inline constexpr std::array<float, 7> kTalkBase{ 0.15f, 0.05f, 0.25f, 0.5f, 0.35f, 0.03f, 0.45f };
inline constexpr float kTalkSoftened = 1.3f;     // Softened, Forgiven
inline constexpr float kTalkLifeDebt = 1.6f;
inline constexpr float kTalkBroken = 1.8f;       // leaving the life: what's left to lose
inline constexpr float kTalkRested = 0.8f;
inline constexpr float kTalkResented = 0.3f;     // honour-bound but bitter
inline constexpr float kTalkHardLeader = 0.7f;   // the leader is Cold or a Hothead: what happens to men who talk
inline constexpr float kTalkHardLeaderCoward = 0.4f;  // a coward fears that more than he fears you
inline constexpr float kTalkSecretive = 0.6f;    // cults and covert outfits (the Dark Brotherhood, the Thalmor)
inline constexpr float kTalkLastStand = 1.5f;    // the outfit is finished: no one left to punish him
inline constexpr float kTalkPerTie = 0.75f;      // each brother, cousin or friend he has in the outfit
inline constexpr float kTalkTraitor = 2.0f;
inline constexpr float kTalkBraggart = 1.3f;
inline constexpr float kTalkMax = 0.9f;
inline constexpr int kTalkFacts = 2;             // facts a man who talks gives up (+0..1, more for gratitude or a traitor)
inline constexpr int kTalkFactsMax = 5;

}  // namespace gb::rules
