// data/raids.json -> RaidData.
#include "gb/raids.h"

#include <format>
#include <fstream>
#include <nlohmann/json.hpp>
#include <stdexcept>

namespace gb {

using nlohmann::json;

std::string_view toString(RaidTarget k) {
    static constexpr std::string_view n[]{ "camp", "caravan", "home", "mine", "farm", "temple", "stores", "leader", "field" };
    static_assert(std::size(n) == static_cast<std::size_t>(RaidTarget::Count));
    return n[static_cast<int>(k)];
}
std::string_view toString(RaidMotive m) {
    static constexpr std::string_view n[]{ "war", "revenge", "loot", "an ally's request", "a contract", "the law", "for the ground" };
    static_assert(std::size(n) == static_cast<std::size_t>(RaidMotive::Count));
    return n[static_cast<int>(m)];
}
std::string_view toString(RaidSource s) {
    static constexpr std::string_view n[]{ "", "rumour", "a frightened target", "scouts", "overheard", "a courier's orders", "a debtor's tip",
                                           "an interrogation", "asked for help", "the menu" };
    static_assert(std::size(n) == static_cast<std::size_t>(RaidSource::Count));
    return n[static_cast<int>(s)];
}
std::string_view toString(RaidEnd e) {
    static constexpr std::string_view n[]{ "pending", "success", "repelled", "called off", "foiled" };
    static_assert(std::size(n) == static_cast<std::size_t>(RaidEnd::Count));
    return n[static_cast<int>(e)];
}

namespace {

RaidTarget targetNamed(const std::string& s, const std::string& where) {
    for (int i = 0; i < static_cast<int>(RaidTarget::Count); ++i)
        if (toString(static_cast<RaidTarget>(i)) == s) return static_cast<RaidTarget>(i);
    throw std::runtime_error(std::format("raids.json: {}: unknown target kind '{}'", where, s));
}

}  // namespace

RaidData loadRaidData(const std::filesystem::path& folder) {
    RaidData d;
    const auto file = folder / "raids.json";
    std::ifstream in(file);
    if (!in) return d;  // optional
    json root;
    try {
        root = json::parse(in, nullptr, true, /*ignore_comments*/ true);
    } catch (const std::exception& e) {
        throw std::runtime_error(std::format("raids.json: {}", e.what()));
    }
    for (const auto& j : root.value("places", json::array())) {
        RaidPlace p;
        p.name = j.value("name", "");
        p.owner = j.value("owner", "");
        p.kind = targetNamed(j.value("kind", "home"), p.name);
        p.hold = j.value("hold", "");
        p.town = j.value("town", "");
        p.location = j.value("location", "");
        p.form = j.value("form", "");
        p.guards = j.value("guards", 3);
        p.quest = j.value("quest", false);
        if (p.name.empty() || p.owner.empty() || p.hold.empty()) throw std::runtime_error("raids.json: a place needs name, owner and hold");
        if (p.kind == RaidTarget::Camp || p.kind == RaidTarget::Caravan || p.kind == RaidTarget::Leader)
            throw std::runtime_error(std::format("raids.json: {}: camps, caravans and leaders come from the world, not places", p.name));
        d.places.push_back(std::move(p));
    }
    for (const auto& j : root.value("preys", json::array())) {
        RaidPrey p;
        p.raider = j.value("raider", "");
        p.target = j.value("target", "");
        p.weight = j.value("weight", 1.0f);
        p.why = j.value("why", "");
        for (const auto& k : j.value("on", std::vector<std::string>{})) p.on.push_back(targetNamed(k, p.raider + " -> " + p.target));
        if (p.raider.empty() || p.target.empty() || p.on.empty()) throw std::runtime_error("raids.json: a prey needs raider, target and on");
        d.preys.push_back(std::move(p));
    }
    d.never = root.value("never", std::vector<std::string>{});
    d.spawnBases = root.value("spawnBases", std::map<std::string, std::string>{});
    d.loaded = true;
    return d;
}

}  // namespace gb
