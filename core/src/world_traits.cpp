// Combat traits (docs/NEMESIS_IDEAS.md, proposal 3): what makes this man a different fight, grown from his record.
//
// Nothing is stored: the traits are read from what already is (his fear, his scars, how he came back, his quirks,
// his temper, his dead), so they change as his history does. Burned once, he fears fire; burned and back again, he no
// longer does: he resists it. The game applies them at spawn (resistances, weaknesses, rage, frenzy) and in the hit
// sink (fears: a matching hit breaks his nerve for a few seconds). The player learns them with his blood (the Resist
// fact: grudgeborn-menu's facts, no new fact bit).
#include "gb/world.h"

#include <algorithm>

namespace gb {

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

}  // namespace gb
