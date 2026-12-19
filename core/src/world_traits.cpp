// Combat traits (docs/NEMESIS_IDEAS.md, proposal 3): what makes this man a different fight, grown from his record.
//
// Nothing is stored: the traits are read from what already is (his fear, his scars, how he came back, his quirks,
// his temper, his dead), so they change as his history does. Burned once, he fears fire; burned and back again, he no
// longer does: he resists it. The game applies them at spawn (resistances, weaknesses, rage, frenzy) and in the hit
// sink (fears: a matching hit breaks his nerve for a few seconds). The player learns them with his blood (the Resist
// fact: grudgeborn-menu's facts, no new fact bit).
#include "gb/world.h"

#include <algorithm>
#include <array>

namespace gb {

// How dangerous he is to the player. Rank sets the floor; what his fights with the player made of him (might), the
// scars he carries from them, being a nemesis and a high level raise it.
int threatStars(const Person& p) {
    int t = p.tier == Tier::Leader ? 3 : p.tier == Tier::Captain ? 2 : p.tier == Tier::Lieutenant ? 2 : 1;
    t += std::max(0, p.might) / 2 + (p.scars >= 2 ? 1 : 0) + (p.nemesis ? 1 : 0) + (p.skills.level >= 30 ? 1 : 0);  // a seasoned fighter (world_levels.cpp)
    if (p.might <= -2 || p.crippled) --t;
    return std::clamp(t, 1, 5);
}

std::vector<CombatTrait> World::combatTraits(const Person& p) const {
    std::vector<CombatTrait> out;
    const auto add = [&](const char* key, const char* text) { out.push_back({ key, text }); };
    const bool burned = (p.injuries & IBurned) != 0;
    const bool fireScarred = burned && (p.returns > 0 || p.scars >= 2);
    const bool unbending = (p.temper == Temper::Proud || p.temper == Temper::Loyal) && !p.mad;
    // Strengths.
    if (fireScarred) add("fireScarred", "Fire-scarred: the flame no longer frightens him, and barely burns him.");
    if (p.returnedAs == "briarheart") add("briarheart", "A briar for a heart: hard to bring down.");
    if (p.returnedAs == "bargain") add("bargain", "Bought back by a Prince: magic slides off him.");
    if (unbending) add("unbending", "Unbending: nothing frightens or calms him.");
    if (p.mad) add("mad", "Mad: strong, reckless, and he strikes at anyone near, his own men too.");
    const bool grieving = std::ranges::any_of(p.memories, [](const Memory& m) { return m.what == "KilledKin" || m.what == "KilledFriend" || m.what == "KilledComrade"; });
    if (grieving && p.hate != Hate::None) add("rage", "Grief made him savage: he hits harder.");
    // Weaknesses.
    if (p.returnedAs == "turned") add("weakFire", "A vampire now: fire is his bane.");
    if (p.hasQuirk(QDrunk) || p.hasQuirk(QSkoomaFiend)) add("weakPoison", "Poisoned by his own habits: poison takes him easily.");
    // Fears: his own fear, or the fire that marked him; never for the unbending or the fire-scarred (for fire).
    if (!unbending) {
        if ((p.fear == Fear::Fire || burned) && !fireScarred) add("fearFire", "Fears fire: a burn breaks his nerve.");
        else if (p.fear == Fear::Frost) add("fearFrost", "Fears frost: the cold breaks his nerve.");
        else if (p.fear == Fear::Lightning) add("fearShock", "Fears lightning: a shock breaks his nerve.");
    }
    return out;
}

std::vector<std::string> World::combatTraitKeys(const Person& p) const {
    std::vector<std::string> keys;
    for (const auto& t : combatTraits(p)) keys.push_back(t.key);
    return keys;
}

// His second wind. The stars set the base (a common cutthroat seldom rallies; a five-star warlord nearly always does
// and comes back far stronger); his traits move it: grief and madness feed it, the unbending never break, the coward
// would rather run, and a man who already came back from the dead knows he can. Where it happens (30-50% of his
// health) is his own, from his id, so the same man rallies at the same point every fight.
SecondWind World::secondWind(const Person& p) const {
    SecondWind w;
    if (!p.alive || p.race == Race::Dragon) return w;
    w.stars = threatStars(p);
    static constexpr std::array<float, 6> kChance{ 0, 0.10f, 0.25f, 0.40f, 0.60f, 0.80f };
    static constexpr std::array<float, 6> kHeal{ 0, 0.15f, 0.20f, 0.25f, 0.35f, 0.45f };
    static constexpr std::array<float, 6> kDamage{ 0, 0.10f, 0.15f, 0.20f, 0.30f, 0.40f };
    static constexpr std::array<float, 6> kSeconds{ 0, 15, 20, 25, 30, 40 };
    w.chance = kChance[w.stars];
    w.heal = kHeal[w.stars];
    w.damage = kDamage[w.stars];
    w.seconds = kSeconds[w.stars];
    w.fearless = w.stars >= 4;
    for (const auto& t : combatTraits(p)) {
        if (t.key == "rage") w.chance += 0.15f, w.damage += 0.10f;  // grief made him savage
        else if (t.key == "mad") w.chance += 0.10f, w.seconds += 10;
        else if (t.key == "unbending") w.chance += 0.10f, w.fearless = true;
        else if (t.key == "briarheart") w.heal += 0.10f;             // the heart keeps beating
    }
    if (p.returns > 0) w.chance += 0.10f;  // he came back from the dead once already
    if (p.temper == Temper::Coward) w.chance -= 0.15f, w.fearless = false;
    if (p.crippled) w.chance *= 0.5f;
    w.chance = std::clamp(w.chance, 0.0f, 0.9f);
    std::uint64_t h = 0x9E3779B97F4A7C15ULL * (static_cast<std::uint64_t>(p.id) + 0x5EC0D3ULL);
    h ^= h >> 31;
    h *= 0xBF58476D1CE4E5B9ULL;
    h ^= h >> 29;
    w.at = 0.30f + 0.20f * static_cast<float>(h % 1000) / 999.0f;
    return w;
}

}  // namespace gb
