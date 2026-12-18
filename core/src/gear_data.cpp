// data/gear.json (+ gear_forms.json) -> GearData. Optional: without the file nobody's gear changes.
#include "gb/data.h"
#include "gb/gear.h"

#include <fstream>
#include <nlohmann/json.hpp>
#include <stdexcept>

namespace gb {

using nlohmann::json;

namespace {

json readOptional(const std::filesystem::path& file, bool* found) {
    std::ifstream in(file, std::ios::binary);
    *found = static_cast<bool>(in);
    if (!in) return json::object();
    try {
        return json::parse(in, nullptr, true, /*ignore_comments*/ true);
    } catch (const std::exception& e) {
        throw std::runtime_error(file.string() + ": " + e.what());
    }
}

std::optional<OutfitKind> kindFrom(std::string_view s) {
    static constexpr std::pair<std::string_view, OutfitKind> t[]{ { "army", OutfitKind::Army },     { "gang", OutfitKind::Gang },     { "clan", OutfitKind::Clan },
                                                                  { "cult", OutfitKind::Cult },     { "order", OutfitKind::Order },   { "covert", OutfitKind::Covert },
                                                                  { "guild", OutfitKind::Guild },   { "brood", OutfitKind::Brood },   { "horde", OutfitKind::Horde },
                                                                  { "family", OutfitKind::Family }, { "power", OutfitKind::Power } };
    for (auto [n, k] : t)
        if (n == s) return k;
    return std::nullopt;
}

GearRule ruleFrom(const json& j, const std::string& where) {
    GearRule r;
    r.none = j.value("none", false);
    r.line = j.value("line", "");
    r.start = j.value("start", 1.0f);
    r.cap = j.value("cap", 2);
    r.officerCap = j.value("officerCap", -1);
    r.leaderCap = j.value("leaderCap", -1);
    for (auto& [race, line] : j.value("races", json::object()).items()) {
        auto rc = raceFromString(race);
        if (!rc) throw std::runtime_error("gear.json: " + where + ": unknown race '" + race + "'");
        r.races[*rc] = line.get<std::string>();
    }
    if (!r.none && r.line.empty()) throw std::runtime_error("gear.json: " + where + ": no line");
    return r;
}

}  // namespace

GearData loadGearData(const std::filesystem::path& file) {
    GearData d;
    bool found = false;
    const json j = readOptional(file, &found);
    if (!found) return d;
    for (auto& [kw, rank] : j.value("materialRanks", json::object()).items()) d.materialRanks[kw] = rank.get<int>();
    for (auto& [key, lj] : j.value("lines", json::object()).items()) {
        GearLine line;
        line.key = key;
        line.name = lj.value("name", key);
        line.weaponsOnly = lj.value("weaponsOnly", false);
        line.armor = lj.value("armor", std::string{});
        line.uniform = lj.value("uniform", false);
        for (const auto& tj : lj.at("tiers")) {
            GearTier t;
            t.name = tj.at("name").get<std::string>();
            t.rank = tj.value("rank", 0);
            t.requiresPlugin = tj.value("requires", "");
            t.items = tj.value("items", std::vector<std::string>{});
            t.materials = tj.value("materials", std::vector<std::string>{});
            t.armor = tj.value("armor", std::string{});
            for (auto& [race, items] : tj.value("byRace", json::object()).items()) {
                auto rc = raceFromString(race);
                if (!rc) throw std::runtime_error("gear.json: line " + key + ": unknown race '" + race + "'");
                t.byRace[*rc] = items.get<std::vector<std::string>>();
            }
            if (t.items.empty()) throw std::runtime_error("gear.json: line " + key + " tier '" + t.name + "' has no items");
            line.tiers.push_back(std::move(t));
        }
        for (const auto& sj : lj.value("spoils", json::array())) line.spoils.push_back({ sj.value("item", ""), sj.value("look", "") });
        if (line.tiers.empty()) throw std::runtime_error("gear.json: line " + key + " has no tiers");
        if (line.uniform)
            for (const auto& t : line.tiers)
                if (!t.materials.empty()) throw std::runtime_error("gear.json: line " + key + " is a uniform: no \"materials\" (modded stand-ins)");
        d.lines[key] = std::move(line);
    }
    auto checkLine = [&](const GearRule& r, const std::string& where) {
        if (r.none) return;
        if (!d.lines.contains(r.line)) throw std::runtime_error("gear.json: " + where + ": no line '" + r.line + "'");
        for (const auto& [race, l] : r.races)
            if (!d.lines.contains(l)) throw std::runtime_error("gear.json: " + where + ": no line '" + l + "'");
    };
    for (auto& [key, rj] : j.value("outfits", json::object()).items()) {
        d.outfits[key] = ruleFrom(rj, key);
        checkLine(d.outfits[key], key);
    }
    if (j.contains("holdGuards")) {
        d.holdGuards = ruleFrom(j.at("holdGuards"), "holdGuards");
        checkLine(d.holdGuards, "holdGuards");
    } else {
        d.holdGuards.none = true;
    }
    for (auto& [kind, rj] : j.value("kinds", json::object()).items()) {
        auto k = kindFrom(kind);
        if (!k) throw std::runtime_error("gear.json: unknown kind '" + kind + "'");
        d.kinds[*k] = ruleFrom(rj, kind);
        checkLine(d.kinds[*k], kind);
    }
    if (j.contains("loner")) {
        d.loner = ruleFrom(j.at("loner"), "loner");
        checkLine(d.loner, "loner");
    } else {
        d.loner.none = true;
    }
    for (auto& [deity, text] : j.value("blessings", json::object()).items()) d.blessings[deity] = text.get<std::string>();

    bool formsFound = false;
    const json f = readOptional(file.parent_path() / "gear_forms.json", &formsFound);
    for (auto& [edid, form] : f.value("forms", json::object()).items()) d.forms[edid] = form.get<std::string>();
    d.loaded = true;
    return d;
}

}  // namespace gb
