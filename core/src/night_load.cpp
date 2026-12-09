// data/nightcrimes.json -> NightData (gb/nightcrimes.h).
#include "gb/nightcrimes.h"

#include <fstream>
#include <nlohmann/json.hpp>
#include <stdexcept>

namespace gb {

using nlohmann::json;

namespace {

NightPlace placeFrom(const json& j) {
    NightPlace p;
    p.name = j.value("name", "");
    p.hold = j.value("hold", "");
    p.town = j.value("town", "");
    p.location = j.value("location", "");
    p.form = j.value("form", "");
    p.busyQuest = j.value("busyQuest", "");
    p.hive = j.value("hive", "");
    p.wealth = j.value("wealth", 0);
    p.owner = j.value("owner", "");
    return p;
}

std::vector<NightPlace> placesFrom(const json& root, const char* key) {
    std::vector<NightPlace> out;
    if (auto it = root.find(key); it != root.end() && it->is_array())
        for (const auto& j : *it) out.push_back(placeFrom(j));
    return out;
}

}  // namespace

NightData loadNightData(const std::filesystem::path& folder) {
    NightData d;
    std::ifstream in(folder / "nightcrimes.json");
    if (!in) return d;
    json root;
    try {
        root = json::parse(in, nullptr, true, /*ignore_comments*/ true);
    } catch (const std::exception& e) {
        throw std::runtime_error(std::string("nightcrimes.json: ") + e.what());
    }
    if (auto it = root.find("behaviours"); it != root.end() && it->is_object()) {
        for (const auto& [key, j] : it->items()) {
            NightBehaviour b;
            b.key = key;
            b.outfit = j.value("outfit", "");
            b.perDay = j.value("perDay", 0.0f);
            if (auto w = j.find("window"); w != j.end() && w->is_array() && w->size() == 2) {
                b.startHour = (*w)[0].get<int>();
                b.hours = (*w)[1].get<int>();
            }
            if (auto l = j.find("lead"); l != j.end() && l->is_array() && l->size() == 2) {
                b.leadMin = (*l)[0].get<int>();
                b.leadMax = (*l)[1].get<int>();
            }
            if (auto a = j.find("actors"); a != j.end() && a->is_array() && a->size() == 2) {
                b.actorsMin = (*a)[0].get<int>();
                b.actorsMax = (*a)[1].get<int>();
            }
            b.maxPlanned = j.value("maxPlanned", 2);
            b.success = j.value("success", 0.7f);
            b.minutes = j.value("minutes", 20.0f);
            b.steps = j.value("steps", std::vector<std::string>{});
            b.text = j.value("text", "");
            b.hint = j.value("hint", "");
            if (b.startHour < 0 || b.startHour > 23 || b.hours < 1 || b.hours > 12 || b.leadMin < 0 || b.leadMax < b.leadMin)
                throw std::runtime_error("nightcrimes.json: bad window or lead for " + key);
            d.behaviours[key] = std::move(b);
        }
    }
    d.halls = placesFrom(root, "halls");
    d.homes = placesFrom(root, "homes");
    d.shops = placesFrom(root, "shops");
    d.farms = placesFrom(root, "farms");
    if (auto it = root.find("keeps"); it != root.end() && it->is_object())
        for (const auto& [key, j] : it->items()) d.keeps[key] = placeFrom(j);
    if (auto it = root.find("inns"); it != root.end() && it->is_object())
        for (const auto& [town, j] : it->items()) {
            NightPlace p = placeFrom(j);
            if (p.town.empty()) p.town = town;
            d.inns[town] = std::move(p);
        }
    if (auto it = root.find("guard"); it != root.end() && it->is_object())
        for (const auto& [hold, v] : it->items()) d.guard[hold] = v.get<float>();
    if (auto it = root.find("unnamed"); it != root.end() && it->is_object()) {
        static constexpr const char* kKeys[4]{ "travellers", "poor", "farmhands", "townsfolk" };
        for (int i = 0; i < 4; ++i) d.unnamed[i] = it->value(kKeys[i], std::vector<std::string>{});
    }
    if (auto it = root.find("game"); it != root.end() && it->is_object()) {
        const json& g = *it;
        if (auto s = g.find("spawnBases"); s != g.end() && s->is_object())
            for (const auto& [k, v] : s->items()) d.spawnBases[k] = v.get<std::vector<std::string>>();
        d.commoners = g.value("commoners", std::vector<std::string>{});
        if (auto c = g.find("corpses"); c != g.end() && c->is_object())
            for (const auto& [k, v] : c->items()) d.corpses[k] = v.get<std::vector<std::string>>();
        if (auto f = g.find("forms"); f != g.end() && f->is_object())
            for (const auto& [k, v] : f->items()) d.forms[k] = v.get<std::string>();
    }
    d.loaded = true;
    return d;
}

}  // namespace gb
