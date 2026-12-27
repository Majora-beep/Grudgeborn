// data/townsfolk.json -> TownsfolkData.
#include "gb/townsfolk.h"

#include "gb/data.h"

#include <algorithm>
#include <array>
#include <format>
#include <fstream>
#include <nlohmann/json.hpp>
#include <stdexcept>

namespace gb {

using nlohmann::json;

namespace {
constexpr std::array<std::string_view, static_cast<int>(Density::Count)> kDensityNames{ "light", "normal", "busy" };
}  // namespace

std::string_view toString(Density d) {
    const auto i = static_cast<std::size_t>(d);
    return i < kDensityNames.size() ? kDensityNames[i] : "normal";
}

Density densityNamed(std::string_view s, Density fallback) {
    for (std::size_t i = 0; i < kDensityNames.size(); ++i)
        if (s == kDensityNames[i]) return static_cast<Density>(i);
    return fallback;
}

const TownDef* TownsfolkData::town(const std::string& name) const {
    for (const auto& t : towns)
        if (t.town == name) return &t;
    return nullptr;
}

const TradeDef* TownsfolkData::trade(const std::string& key) const {
    for (const auto& t : trades)
        if (t.key == key) return &t;
    return nullptr;
}

TownsfolkData loadTownsfolkData(const std::filesystem::path& folder) {
    TownsfolkData d;
    const auto file = folder / "townsfolk.json";
    std::ifstream in(file, std::ios::binary);
    if (!in) return d;
    json root;
    try {
        root = json::parse(in, nullptr, true, /*ignore_comments*/ true);
    } catch (const std::exception& e) {
        throw std::runtime_error(file.string() + ": " + e.what());
    }
    try {
        d.residents = std::max(1.0f, root.value("residents", d.residents));
        d.stay = std::clamp(root.value("stay", d.stay), 1, 12);
        d.radius = std::clamp(root.value("radius", d.radius), 200.0f, 3000.0f);
        for (const auto& r : root.value("menOnly", std::vector<std::string>{})) {
            auto race = raceFromString(r);
            if (!race) throw std::runtime_error(std::format("menOnly: unknown race '{}'", r));
            d.menOnly.push_back(*race);
        }
        for (auto& [name, v] : root.value("density", json::object()).items()) {
            const auto i = static_cast<int>(densityNamed(name, Density::Count));
            if (i >= static_cast<int>(Density::Count)) throw std::runtime_error("unknown density '" + name + "'");
            d.out[i][0] = std::max(0, v.value("town", d.out[i][0]));
            d.out[i][1] = std::max(0, v.value("city", d.out[i][1]));
        }
        for (const auto& tj : root.at("towns")) {
            TownDef t;
            t.town = tj.at("town").get<std::string>();
            t.hold = tj.at("hold").get<std::string>();
            t.city = tj.value("kind", "town") == "city";
            for (const auto& r : tj.value("races", std::vector<std::string>{})) {
                auto race = raceFromString(r);
                if (!race) throw std::runtime_error(std::format("{}: unknown race '{}'", t.town, r));
                t.races.push_back(*race);
            }
            if (t.races.empty()) t.races.push_back(Race::Nord);
            for (const auto& sj : tj.at("spots")) {
                TownSpot s;
                s.name = sj.at("name").get<std::string>();
                s.door = sj.at("door").get<std::string>();
                s.tags = sj.value("tags", std::vector<std::string>{});
                t.spots.push_back(std::move(s));
            }
            if (t.spots.empty()) throw std::runtime_error(t.town + " has no spots");
            d.towns.push_back(std::move(t));
        }
        d.errands = root.value("errands", std::vector<std::string>{});
        for (const auto& rj : root.at("trades")) {
            TradeDef t;
            t.key = rj.at("key").get<std::string>();
            t.weight = std::max(0, rj.value("weight", 1));
            t.tags = rj.value("tags", std::vector<std::string>{});
            t.outfits = rj.value("outfits", std::vector<std::string>{});
            t.needs = rj.value("needs", "");
            t.home = rj.value("home", true);
            t.night = rj.value("night", false);
            t.female = rj.value("female", false);
            t.male = rj.value("male", false);
            t.cities = rj.value("cities", false);
            t.indoors = rj.value("indoors", false);
            if (auto hours = rj.find("hours"); hours != rj.end()) {
                t.from = std::clamp(hours->at(0).get<int>(), 0, 24);
                t.to = std::clamp(hours->at(1).get<int>(), t.from, 24);
            }
            d.trades.push_back(std::move(t));
        }
    } catch (const std::exception& e) {
        throw std::runtime_error(file.string() + ": " + e.what());
    }
    d.loaded = !d.towns.empty() && !d.trades.empty();
    return d;
}

}  // namespace gb
