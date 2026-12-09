// Loads data/checkpoints.json (who may, how strictly) and data/checkpoint_sites.json (where: from the masters).
#include "gb/checkpoint.h"

#include <algorithm>
#include <fstream>
#include <nlohmann/json.hpp>
#include <optional>
#include <stdexcept>

namespace gb {

using json = nlohmann::json;

bool CheckpointRule::seeksAny(std::string_view what) const { return std::ranges::find(seeks, what) != seeks.end(); }

const CheckpointSite* CheckpointData::site(std::string_view key) const {
    for (const auto& s : sites)
        if (s.key == key) return &s;
    return nullptr;
}

std::string_view toString(PostState s) {
    static constexpr std::string_view n[]{ "manned", "lifted", "abandoned", "overrun" };
    return n[static_cast<int>(s)];
}

std::string_view toString(CheckpointDemand d) {
    static constexpr std::string_view n[]{ "wave", "toll", "search", "arrest", "attack" };
    return n[static_cast<int>(d)];
}

std::string_view toString(CheckpointOption o) {
    static constexpr std::string_view n[]{ "pay", "bribe", "persuade", "submit", "pay bounty", "jail", "turn back", "refuse", "pass" };
    return n[static_cast<int>(o)];
}

namespace {
std::optional<json> readOptional(const std::filesystem::path& file) {
    std::ifstream in(file, std::ios::binary);
    if (!in) return std::nullopt;
    try {
        return json::parse(in, nullptr, true, /*ignore_comments*/ true);
    } catch (const std::exception& e) {
        throw std::runtime_error(file.string() + ": " + e.what());
    }
}
}  // namespace

CheckpointData loadCheckpointData(const std::filesystem::path& folder) {
    CheckpointData d;
    auto rules = readOptional(folder / "checkpoints.json");
    auto sites = readOptional(folder / "checkpoint_sites.json");
    if (!rules || !sites) return d;
    for (const auto& s : sites->value("sites", json::array())) {
        CheckpointSite c;
        c.key = s.at("key").get<std::string>();
        c.name = s.value("name", c.key);
        c.kind = s.value("kind", "junction");
        c.hold = s.value("hold", "");
        c.world = s.value("world", "");
        c.ref = s.value("ref", "");
        if (const auto& p = s.value("pos", json::array()); p.size() == 3) {
            c.x = p[0].get<float>();
            c.y = p[1].get<float>();
            c.z = p[2].get<float>();
        }
        c.angle = s.value("angle", 0.0f);
        c.roads = s.value("roads", std::vector<std::string>{});
        c.nearby = s.value("near", "");
        c.border = s.value("border", 99);
        c.camps = s.value("camps", std::vector<std::string>{});
        c.quests = s.value("quests", std::vector<std::string>{});
        if (!c.hold.empty()) d.sites.push_back(std::move(c));
    }
    for (auto& [key, r] : rules->value("outfits", json::object()).items()) {
        CheckpointRule c;
        c.outfit = key;
        c.law = r.value("law", false);
        c.strictness = std::clamp(r.value("strictness", 0.5f), 0.0f, 1.0f);
        c.toll = std::max(0, r.value("toll", 0));
        c.seeks = r.value("seeks", std::vector<std::string>{});
        c.holds = r.value("holds", std::vector<std::string>{});
        c.nearCamps = r.value("nearCamps", false);
        c.colours = r.value("colours", std::vector<std::string>{});
        for (auto& [k, v] : r.value("soldiers", json::object()).items()) c.soldiers[k] = v.get<std::string>();
        c.tent = r.value("tent", "");
        c.halt = r.value("halt", "");
        d.rules[key] = std::move(c);
    }
    for (auto& [k, v] : rules->value("props", json::object()).items()) d.props[k] = v.get<std::string>();
    for (auto& [k, v] : rules->value("contraband", json::object()).items()) d.contraband[k] = v.get<std::vector<std::string>>();
    for (auto& [k, v] : rules->value("crime", json::object()).items()) d.crime[k] = v.get<std::string>();
    d.loaded = !d.sites.empty() && !d.rules.empty();
    return d;
}

}  // namespace gb
