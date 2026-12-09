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

// Dragon names: three Dovahzul-sounding syllables run together ("Vuljotnaak").
std::string dragonName(Rng& rng) {
    static const std::array<const char*, 16> a{ "Vul", "Sah", "Mir", "Od", "Kro", "Nah", "Vuth", "Ziin", "Yol", "Dov", "Krii", "Sil", "Grah", "Mul", "Qah", "Rok" };
    static const std::array<const char*, 16> b{ "jot", "lok", "mul", "ah", "sis", "kri", "rah", "thur", "vah", "ul", "nah", "dov", "gol", "zaan", "fen", "kein" };
    static const std::array<const char*, 12> c{ "naak", "nir", "yol", "viing", "iin", "aan", "lein", "kaan", "rek", "ok", "tiid", "sul" };
    return std::string(a[static_cast<std::size_t>(rng.range(0, 15))]) + b[static_cast<std::size_t>(rng.range(0, 15))] + c[static_cast<std::size_t>(rng.range(0, 11))];
}

// Falmer: what is left of Snow Elf names, harsh and short ("Vyrkhel").
std::string falmerName(Rng& rng) {
    static const std::array<const char*, 12> a{ "Vyr", "Gel", "Kha", "Ulth", "Zir", "Mal", "Thri", "Ghel", "Az", "Shu", "Ixt", "Rael" };
    static const std::array<const char*, 12> b{ "khel", "thur", "ix", "vek", "zhaal", "rin", "keth", "uul", "esh", "or", "ith", "ak" };
    return std::string(a[static_cast<std::size_t>(rng.range(0, 11))]) + b[static_cast<std::size_t>(rng.range(0, 11))];
}

// Rieklings: short, guttural ("Grukkub").
std::string rieklingName(Rng& rng) {
    static const std::array<const char*, 10> a{ "Gru", "Bor", "Kra", "Ulb", "Ska", "Vok", "Hrog", "Mub", "Tikk", "Dro" };
    static const std::array<const char*, 10> b{ "kkub", "go", "nak", "ruk", "gal", "bu", "ik", "dok", "rr", "ugg" };
    return std::string(a[static_cast<std::size_t>(rng.range(0, 9))]) + b[static_cast<std::size_t>(rng.range(0, 9))];
}

}  // namespace

GeneratedName generateName(Rng& rng, const WorldData& data, Race race, bool female, const std::string& fatherFirst) {
    GeneratedName n;
    if (race == Race::Dragon) {
        n.first = dragonName(rng);
        return n;
    }
    if (race == Race::Riekling) {
        n.first = rieklingName(rng);
        return n;
    }
    if (race == Race::Falmer) {
        static const std::array<const char*, 6> epithets{ "the Gloomlurker", "the Shadowmaster", "the Skulker", "the Nightprowler", "Chaurus-Tamer", "the Blind" };
        n.first = falmerName(rng);
        if (rng.chance(0.4f)) n.epithet = epithets[static_cast<std::size_t>(rng.range(0, 5))];
        return n;
    }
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
