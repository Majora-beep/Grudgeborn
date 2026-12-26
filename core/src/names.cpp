#include "gb/names.h"

#include "rules.h"

#include <array>
#include <cctype>

namespace gb {
namespace {

const NameSet* setFor(const WorldData& data, Race race) {
    auto it = data.names.find(race);
    if (it != data.names.end()) return &it->second;
    it = data.names.find(Race::Nord);
    return it != data.names.end() ? &it->second : nullptr;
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

std::string fill(const std::string& format, std::string_view key, const std::string& value) {
    std::string out = format;
    if (const auto at = out.find(key); at != std::string::npos) out.replace(at, key.size(), value);
    else out = value;
    return out;
}

int rankOf(Tier t) { return t == Tier::Leader ? 2 : (t == Tier::Captain || t == Tier::Lieutenant) ? 1 : 0; }

// An epithet: by temper, this race's own, or one earned anywhere (names.json Common), whichever lists exist.
std::string pickEpithet(Rng& rng, const WorldData& data, const NameSet* set, const NameHints& hints) {
    const std::vector<std::string>* temper = nullptr;
    if (hints.temper) {
        auto it = data.commonNames.temper.find(std::string(toString(*hints.temper)));
        if (it != data.commonNames.temper.end() && !it->second.empty()) temper = &it->second;
    }
    const std::vector<std::string>* race = set && !set->epithets.empty() ? &set->epithets : nullptr;
    const std::vector<std::string>* common = data.commonNames.epithets.empty() ? nullptr : &data.commonNames.epithets;
    const float roll = rng.unit();
    const std::vector<std::string>* first = roll < 0.35f ? temper : roll < 0.7f ? race : common;
    for (const auto* list : { first, race, common, temper })
        if (list) return rng.pick(*list);
    return {};
}

}  // namespace

GeneratedName generateName(Rng& rng, const WorldData& data, Race race, bool female, const std::string& fatherFirst, const NameHints& hints) {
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
    if (set && set->deedChance > 0 && !set->deedGo.empty() && !set->deedWhere.empty() && !set->deedDo.empty() && !set->deedWhat.empty() &&
        rng.chance(set->deedChance)) {
        if (rng.chance(0.5f)) n.first = rng.pick(set->deedGo) + "-" + rng.pick(set->deedWhere);
        else n.first = rng.pick(set->deedDo) + "-" + rng.pick(set->deedWhat);
    } else if (set && set->prefixChance > 0 && !(female ? set->femaleStems : set->maleStems).empty() &&
               !set->prefixes[rankOf(hints.tier)].empty() && rng.chance(set->prefixChance)) {
        n.first = rng.pick(set->prefixes[rankOf(hints.tier)]) + rng.pick(female ? set->femaleStems : set->maleStems);
        if (!set->suffixes.empty() && rng.chance(set->suffixChance)) n.first += rng.pick(set->suffixes);
    } else if (set) {
        const auto& firsts = female ? set->female : set->male;
        if (!firsts.empty()) n.first = rng.pick(firsts);
    }
    if (n.first.empty()) n.first = female ? "Hilde" : "Jon";

    if (set) {
        if (set->patronymicChance > 0 && (!fatherFirst.empty() || rng.chance(set->patronymicChance))) {
            std::string father = fatherFirst;
            if (father.empty() && !set->male.empty()) father = rng.pick(set->male);
            if (!father.empty()) n.last = fill(female ? set->patronymicFemale : set->patronymicMale, "{f}", father);
        } else if (!set->surnames.empty() && rng.chance(set->surnameChance)) {
            n.last = fill(female ? set->surnameFemale : set->surnameMale, "{s}", rng.pick(set->surnames));
        }
        const float rankScale = hints.tier == Tier::Leader ? 2.5f : hints.tier == Tier::Captain ? 1.6f : 1.0f;
        if (rng.chance(set->epithetChance * rankScale)) n.epithet = pickEpithet(rng, data, set, hints);
    }
    return n;
}

GeneratedName splitName(std::string_view name) {
    GeneratedName n;
    if (const auto by = name.find(" the "); by != std::string_view::npos) {
        n.epithet = name.substr(by + 1);
        name = name.substr(0, by);
    }
    const auto gap = name.find(' ');
    n.first = name.substr(0, gap);
    if (gap != std::string_view::npos) n.last = name.substr(gap + 1);
    return n;
}

std::string plainName(std::string_view shown, std::string_view role) {
    for (const std::string_view title : { "\n", " - ", " (", " [" }) shown = shown.substr(0, shown.find(title));
    while (!shown.empty() && (shown.front() == ' ')) shown.remove_prefix(1);
    while (!shown.empty() && (shown.back() == ' ' || shown.back() == ',')) shown.remove_suffix(1);
    if (shown == role || shown.size() > 60) return {};
    return std::string(shown);
}

bool roleName(const CommonNames& rules, std::string_view name, int basesWithName) {
    if (name.empty() || basesWithName >= rules.genericSharedBy) return true;
    auto lower = [](std::string_view v) {
        std::string r(v);
        for (auto& c : r) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        return r;
    };
    const std::string padded = " " + lower(name) + " ";  // whole words: "Guard" is a role, "Guardsdottir" is not
    for (const auto& w : rules.genericWords)
        if (!w.empty() && padded.find(" " + lower(w) + " ") != std::string::npos) return true;
    return false;
}

std::string injuryEpithet(Rng& rng, const WorldData& data, int injury) {
    if (injury < 0 || injury >= kInjuryKinds) return {};
    const std::string key = rules::kInjuryEpithet[injury];
    auto it = data.commonNames.injuries.find(kInjuryKeys[injury]);
    if (it == data.commonNames.injuries.end() || it->second.empty() || rng.chance(0.5f)) return key;
    return rng.pick(it->second);
}

}  // namespace gb
