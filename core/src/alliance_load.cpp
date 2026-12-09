// data/alliances.json: causes, each outfit's stances, lore bonds and vetoes, the pacts standing at world start.
#include "gb/alliance.h"

#include <format>
#include <fstream>
#include <nlohmann/json.hpp>
#include <stdexcept>

namespace gb {

namespace {
using json = nlohmann::json;

AllianceTier tierFrom(const std::string& s) {
    if (s == "sworn") return AllianceTier::Sworn;
    if (s == "alliance") return AllianceTier::Alliance;
    if (s == "pact") return AllianceTier::Pact;
    throw std::runtime_error("alliances.json: unknown tier '" + s + "'");
}

std::optional<OutfitKind> kindFrom(const std::string& s) {
    static const std::pair<const char*, OutfitKind> kinds[]{ { "army", OutfitKind::Army },     { "gang", OutfitKind::Gang },     { "clan", OutfitKind::Clan },
                                                             { "cult", OutfitKind::Cult },     { "order", OutfitKind::Order },   { "covert", OutfitKind::Covert },
                                                             { "guild", OutfitKind::Guild },   { "brood", OutfitKind::Brood },   { "horde", OutfitKind::Horde },
                                                             { "family", OutfitKind::Family }, { "power", OutfitKind::Power } };
    for (const auto& [n, k] : kinds)
        if (s == n) return k;
    return std::nullopt;
}

void read(const json& j, const char* key, float& v) { v = j.value(key, v); }
void read(const json& j, const char* key, int& v) { v = j.value(key, v); }
void read3(const json& j, const char* key, float (&v)[3]) {
    if (auto it = j.find(key); it != j.end() && it->is_array() && it->size() == 3)
        for (std::size_t i = 0; i < 3; ++i) v[i] = (*it)[i].get<float>();
}
}  // namespace

AllianceData loadAllianceData(const std::filesystem::path& folder) {
    AllianceData d;
    const auto file = folder / "alliances.json";
    std::ifstream in(file, std::ios::binary);
    if (!in) return d;  // no table: no alliances
    json j;
    try {
        j = json::parse(in, nullptr, true, /*ignore_comments*/ true);
    } catch (const std::exception& e) {
        throw std::runtime_error(file.string() + ": " + e.what());
    }
    for (auto& [key, cj] : j.value("causes", json::object()).items()) {
        Cause c;
        c.key = key;
        c.weight = cj.value("weight", 20.0f);
        c.forText = cj.value("for", key);
        c.againstText = cj.value("against", "against " + key);
        d.causes[key] = std::move(c);
    }
    for (auto& [key, oj] : j.value("outfits", json::object()).items()) {
        OutfitStance s;
        for (auto& [cause, v] : oj.value("causes", json::object()).items()) {
            if (!d.causes.contains(cause)) throw std::runtime_error(std::format("alliances.json: {} names unknown cause '{}'", key, cause));
            const int stance = v.get<int>();
            if (stance < -3 || stance > 3) throw std::runtime_error(std::format("alliances.json: {} {} must be -3..3", key, cause));
            s.causes[cause] = stance;
        }
        s.maxAllies = oj.value("maxAllies", -1);
        s.hatesRaces = oj.value("hatesRaces", std::vector<std::string>{});
        s.diplomacy = oj.value("diplomacy", 1.0f);
        s.seat = oj.value("seat", "");
        d.outfits[key] = std::move(s);
    }
    for (const auto& b : j.value("bonds", json::array()))
        d.bonds.push_back({ b.at(0).get<std::string>(), b.at(1).get<std::string>(), b.at(2).get<float>(), b.size() > 3 ? b.at(3).get<std::string>() : std::string{} });
    for (const auto& n : j.value("never", json::array())) d.never.emplace_back(n.at(0).get<std::string>(), n.at(1).get<std::string>());
    for (const auto& n : j.value("rivalPowers", json::array())) d.rivalPowers.emplace_back(n.at(0).get<std::string>(), n.at(1).get<std::string>());
    for (const auto& p : j.value("pacts", json::array())) {
        StartPact s;
        s.a = p.at("a").get<std::string>();
        s.b = p.at("b").get<std::string>();
        s.tier = tierFrom(p.value("tier", "pact"));
        s.secret = p.value("secret", false);
        s.why = p.value("why", "");
        d.pacts.push_back(std::move(s));
    }
    if (auto r = j.find("rules"); r != j.end() && r->is_object()) {
        AllianceRules& R = d.rules;
        read(*r, "threshold", R.threshold);
        read(*r, "allianceAt", R.allianceAt);
        read(*r, "swornAt", R.swornAt);
        read(*r, "breakBelow", R.breakBelow);
        read(*r, "minRelation", R.minRelation);
        read(*r, "maxGrievance", R.maxGrievance);
        read(*r, "commonEnemyRelief", R.commonEnemyRelief);
        read(*r, "playerThreatRelief", R.playerThreatRelief);
        read(*r, "envoyChance", R.envoyChance);
        read(*r, "acceptScale", R.acceptScale);
        read(*r, "sharedEnemyBonus", R.sharedEnemyBonus);
        read(*r, "sharedEnemyCap", R.sharedEnemyCap);
        read(*r, "friendOfEnemyMalus", R.friendOfEnemyMalus);
        read(*r, "friendOfEnemyCap", R.friendOfEnemyCap);
        read(*r, "samePowerBonus", R.samePowerBonus);
        read(*r, "powerClash", R.powerClash);
        read(*r, "sameRaceBonus", R.sameRaceBonus);
        read(*r, "raceHate", R.raceHate);
        read(*r, "relationShare", R.relationShare);
        read(*r, "grievanceShare", R.grievanceShare);
        read3(*r, "relationGain", R.relationGain);
        read3(*r, "heatShare", R.heatShare);
        read(*r, "askChance", R.askChance);
        read3(*r, "willing", R.willing);
        read(*r, "joinWarChance", R.joinWarChance);
        read(*r, "standAidChance", R.standAidChance);
        read(*r, "coinAidChance", R.coinAidChance);
        read(*r, "campShareChance", R.campShareChance);
        read(*r, "jointNemesisChance", R.jointNemesisChance);
        read(*r, "jointCrewChance", R.jointCrewChance);
        read(*r, "avengerChance", R.avengerChance);
        read(*r, "betrayalChance", R.betrayalChance);
        read(*r, "renounceChance", R.renounceChance);
        read(*r, "cooldownDays", R.cooldownDays);
        read(*r, "betrayalCooldownDays", R.betrayalCooldownDays);
        read(*r, "refusedCooldownDays", R.refusedCooldownDays);
        read(*r, "sworeDays", R.sworeDays);
        for (auto& [kind, n] : r->value("maxAllies", json::object()).items()) {
            auto k = kindFrom(kind);
            if (!k) throw std::runtime_error("alliances.json: rules.maxAllies has unknown kind '" + kind + "'");
            R.maxAllies[*k] = n.get<int>();
        }
    }
    d.loaded = true;
    return d;
}

std::string_view toString(AllianceTier t) {
    static constexpr std::string_view n[]{ "pact", "alliance", "sworn" };
    return n[static_cast<int>(t)];
}
std::string_view toString(AllianceOrigin o) {
    static constexpr std::string_view n[]{ "envoys", "common enemy", "shared defeat", "the player", "champion", "lore" };
    return n[static_cast<int>(o)];
}
std::string_view toString(AllianceEnd e) {
    static constexpr std::string_view n[]{ "drift", "refused", "betrayal", "new leader", "turned", "feud", "fell", "faded" };
    return n[static_cast<int>(e)];
}

}  // namespace gb
