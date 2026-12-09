// data/hunts.json -> HuntsData.
#include "gb/hunts.h"

#include <algorithm>
#include <format>
#include <fstream>
#include <nlohmann/json.hpp>
#include <stdexcept>

namespace gb {

using nlohmann::json;

namespace {

EventPlace placeFrom(const json& j, const std::string& hold) {
    EventPlace p;
    p.name = j.value("name", "");
    p.hold = j.value("hold", hold);
    p.town = j.value("town", "");
    p.kind = j.value("kind", "wilds");
    p.location = j.value("location", "");
    p.form = j.value("form", "");
    p.marker = j.value("marker", "");
    if (p.name.empty()) throw std::runtime_error("hunts.json: a place with no name");
    if (p.hold.empty()) throw std::runtime_error(std::format("hunts.json: {} has no hold", p.name));
    return p;
}

std::map<std::string, std::vector<EventPlace>> placesByHold(const json& root, const char* field) {
    std::map<std::string, std::vector<EventPlace>> out;
    for (auto& [hold, list] : root.value(field, json::object()).items())
        for (const auto& pj : list) out[hold].push_back(placeFrom(pj, hold));
    return out;
}

}  // namespace

HuntsData loadHuntsData(const std::filesystem::path& folder) {
    HuntsData d;
    const auto file = folder / "hunts.json";
    std::ifstream in(file, std::ios::binary);
    if (!in) return d;
    json root;
    try {
        root = json::parse(in, nullptr, true, /*ignore_comments*/ true);
    } catch (const std::exception& e) {
        throw std::runtime_error(file.string() + ": " + e.what());
    }
    try {
        d.moonPhaseDays = std::max(1, root.value("moonPhaseDays", 3));
        d.greatHunters = root.value("greatHunters", std::vector<std::string>{});
        d.beastOutfits = root.value("beastOutfits", std::vector<std::string>{});
        d.beastShare = root.value("beastShare", std::map<std::string, float>{});
        d.silverHand = root.value("silverHand", "");
        d.companions = root.value("companions", "");
        d.forsworn = root.value("forsworn", "");
        d.circleBlood = root.value("circleBlood", true);
        d.grounds = placesByHold(root, "grounds");
        d.roads = placesByHold(root, "roads");
        d.farms = placesByHold(root, "farms");
        d.livestock = root.value("livestock", std::vector<std::string>{});
        d.contractTypes = root.value("contractTypes", std::vector<std::string>{});
        for (auto& [type, list] : root.value("lairs", json::object()).items())
            for (const auto& pj : list) d.lairs[type].push_back(placeFrom(pj, ""));
        for (const auto& pj : root.value("raidTargets", json::array())) d.raidTargets.push_back(placeFrom(pj, ""));
        d.raidVictims = root.value("raidVictims", std::vector<std::string>{});
        d.covens = root.value("covens", std::vector<std::string>{});
        d.werewolfBase = root.value("werewolfBase", "");
        d.hagravenBase = root.value("hagravenBase", "");
        d.briarAbility = root.value("briarAbility", "");
        d.trophyForm = root.value("trophyForm", "");
        d.briarHeartForm = root.value("briarHeartForm", "");
        d.livestockBases = root.value("livestockBases", std::vector<std::string>{});
    } catch (const std::runtime_error&) {
        throw;
    } catch (const std::exception& e) {
        throw std::runtime_error(file.string() + ": " + e.what());
    }
    if (d.livestock.empty()) d.livestock.push_back("a goat");
    if (d.raidVictims.empty()) d.raidVictims.push_back("a miner");
    d.loaded = true;
    return d;
}

}  // namespace gb
