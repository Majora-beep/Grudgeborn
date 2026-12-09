#include "gb/names.h"

#include <array>

namespace gb {
namespace {

const NameSet* setFor(const WorldData& data, Race race) {
    auto it = data.names.find(race);
    if (it != data.names.end()) return &it->second;
    it = data.names.find(Race::Nord);
    return it != data.names.end() ? &it->second : nullptr;
}

// Argonian deed-names: "Swims-In-Mud", "Keeps-The-Dark".
std::string argonianDeedName(Rng& rng) {
    static const std::array<const char*, 18> verbs{ "Swims", "Walks", "Keeps", "Hides", "Wanders", "Sees", "Hears", "Waits", "Runs",
                                                    "Sleeps", "Talks", "Strikes", "Drinks", "Counts", "Bites", "Seeks", "Climbs", "Tends" };
    static const std::array<const char*, 18> tails{ "In-Mud", "The-Dark", "Many-Roads", "Under-Roots", "Beyond-Fog", "In-Reeds", "Through-Rain",
                                                    "The-Hist", "By-Water", "Low-Tide", "The-Coin", "Quiet-Steps", "Two-Moons", "In-Ash",
                                                    "Deep-Water", "Far-Shores", "The-Nets", "Old-Bones" };
    return std::string(verbs[static_cast<std::size_t>(rng.range(0, 17))]) + "-" + tails[static_cast<std::size_t>(rng.range(0, 17))];
}

}  // namespace

GeneratedName generateName(Rng& rng, const WorldData& data, Race race, bool female, const std::string& fatherFirst) {
    GeneratedName n;
    const NameSet* set = setFor(data, race);
    if (race == Race::Argonian && rng.chance(0.6f)) {
        n.first = argonianDeedName(rng);
    } else if (set) {
        const auto& firsts = female ? set->female : set->male;
        if (!firsts.empty()) n.first = rng.pick(firsts);
    }
    if (n.first.empty()) n.first = female ? "Hilde" : "Jon";

    switch (race) {
    case Race::Nord:
        // Half the Nords go by their father's name, the rest by a clan name.
        if (!fatherFirst.empty() || rng.chance(0.5f)) {
            std::string father = fatherFirst;
            if (father.empty() && set && !set->male.empty()) father = rng.pick(set->male);
            n.last = father + (female ? "-Dottir" : "-Son");
        } else if (set && !set->surnames.empty()) {
            n.last = rng.pick(set->surnames);
        }
        break;
    case Race::Orsimer:
        if (set && !set->surnames.empty()) n.last = std::string(female ? "gra-" : "gro-") + rng.pick(set->surnames);
        break;
    case Race::Khajiit:
    case Race::Argonian:
        break;  // one name, maybe an epithet
    default:
        if (set && !set->surnames.empty() && rng.chance(0.85f)) n.last = rng.pick(set->surnames);
        break;
    }
    if (set && !set->epithets.empty() && rng.chance(race == Race::Khajiit || race == Race::Argonian ? 0.25f : 0.12f)) {
        n.epithet = rng.pick(set->epithets);
    }
    return n;
}

}  // namespace gb
