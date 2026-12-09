#pragma once
// Every tuning number of the simulation lives here, so the rules can be read,
// tweaked or swapped (e.g. for enRAGE's own rules, once permitted) in one place.
#include "gb/outfit.h"
#include "gb/reputation.h"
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
    case Offense::Drink: return -8;
    case Offense::Coin: return -10;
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

}  // namespace gb::rules
