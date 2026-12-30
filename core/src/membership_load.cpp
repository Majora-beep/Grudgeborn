// data/membership.json -> MembershipData.
#include "gb/membership.h"

#include <algorithm>
#include <format>
#include <fstream>
#include <nlohmann/json.hpp>
#include <stdexcept>

namespace gb {

using nlohmann::json;

std::string_view toString(MemberState s) {
    static constexpr std::string_view n[]{ "trial", "member", "leader", "expelled", "left" };
    return n[static_cast<int>(s)];
}

std::string_view toString(Succession s) {
    static constexpr std::string_view n[]{ "none", "duel", "force", "appointment" };
    return n[static_cast<int>(s)];
}

bool MembershipDef::waives(std::string_view field) const { return std::ranges::find(waive, field) != waive.end(); }

std::vector<QuestGate> MembershipData::gates() const {
    std::vector<QuestGate> out;
    for (const auto& [key, d] : defs) {
        if (!d.block.empty()) out.push_back(d.block);
        for (const auto& k : d.kin)
            if (!k.gate.empty()) out.push_back(k.gate);
    }
    return out;
}

namespace {

QuestGate gateFrom(const json& j) {
    QuestGate g;
    if (!j.is_object()) return g;
    g.quest = j.value("quest", "");
    g.stages = j.value("stages", std::vector<int>{});
    g.exact = j.value("exact", false);
    return g;
}

Succession successionNamed(const std::string& s, const std::string& where) {
    if (s == "none") return Succession::None;
    if (s == "duel") return Succession::Duel;
    if (s == "force") return Succession::Force;
    if (s == "appointment" || s.empty()) return Succession::Appointment;
    throw std::runtime_error(std::format("membership.json {}: unknown succession '{}'", where, s));
}

}  // namespace

MembershipData loadMembershipData(const std::filesystem::path& folder) {
    MembershipData d;
    const auto file = folder / "membership.json";
    std::ifstream in(file);
    if (!in) return d;
    json root;
    try {
        root = json::parse(in, nullptr, true, /*ignore_comments*/ true);
    } catch (const std::exception& e) {
        throw std::runtime_error(std::format("{}: {}", file.string(), e.what()));
    }
    for (const auto& b : root.value("bands", json::array())) d.bands.push_back({ b.value("name", ""), b.value("min", -1000) });
    std::ranges::sort(d.bands, [](const ReputationBand& a, const ReputationBand& b) { return a.min > b.min; });
    auto band = [&](const std::string& name, const std::string& where) {
        if (!name.empty() && std::ranges::none_of(d.bands, [&](const ReputationBand& b) { return b.name == name; }))
            throw std::runtime_error(std::format("membership.json {}: unknown band '{}'", where, name));
        return name;
    };
    for (auto& [name, j] : root.value("tests", json::object()).items())
        d.tests[name] = { j.value("skills", std::vector<std::string>{}), j.value("atBar0", 20.0f), j.value("perBar", 50.0f) };
    for (auto& [key, j] : root.value("outfits", json::object()).items()) {
        MembershipDef m;
        m.key = key;
        m.outfit = j.value("outfit", key);
        m.why = j.value("why", "");
        m.gameFactions = j.value("gameFactions", std::vector<std::string>{});
        m.waive = j.value("waive", std::vector<std::string>{});
        for (const auto& kj : j.value("kin", json::array())) {
            KinPath k;
            k.gate = gateFrom(kj.value("gate", json::object()));
            k.spouse = kj.value("spouse", false);
            k.bloodKin = kj.value("bloodKin", false);
            if (auto b = bloodFromString(kj.value("blood", ""))) k.blood = *b;
            else throw std::runtime_error(std::format("membership.json {}: unknown blood", key));
            k.why = kj.value("why", "");
            m.kin.push_back(std::move(k));
        }
        if (auto bj = j.find("band"); bj != j.end()) {
            m.bandMin = band(bj->value("min", ""), key);
            m.bandMax = band(bj->value("max", ""), key);
            m.bandWhy = bj->value("why", "");
        }
        m.trueScore = j.value("trueScore", false);
        m.minStanding = j.value("standing", -1000.0f);
        m.maxKills = j.value("maxKills", 1000);
        m.killsWhy = j.value("killsWhy", "");
        m.rivals = j.value("rivals", std::vector<std::string>{});
        m.rivalWhy = j.value("rivalWhy", "");
        m.minLevel = j.value("level", 0);
        m.skills = j.value("skills", std::map<std::string, int>{});
        m.skillsWhy = j.value("skillsWhy", "");
        m.trial = j.value("trial", std::vector<std::string>{});
        m.trialWhy = j.value("trialWhy", "");
        m.block = gateFrom(j.value("block", json::object()));
        m.blockWhy = j.value("blockWhy", "");
        m.says = j.value("says", std::map<std::string, std::string>{});
        m.faithsFine = j.value("faithsFine", std::vector<std::string>{});
        m.welcome = j.value("welcome", "");
        for (const auto& rj : j.value("ranks", json::array())) {
            MemberRank r;
            r.title = rj.value("title", "");
            r.female = rj.value("female", "");
            r.jobs = rj.value("jobs", 0);
            r.standing = rj.value("standing", -1000.0f);
            r.deeds = rj.value("deeds", 0);
            r.gift = rj.value("gift", "");
            r.stipend = rj.value("stipend", 0);
            r.perk = rj.value("perk", "");
            m.ranks.push_back(std::move(r));
        }
        if (m.ranks.empty()) throw std::runtime_error(std::format("membership.json {}: no ranks", key));
        m.jobs = j.value("jobs", std::map<std::string, int>{});
        m.succession = successionNamed(j.value("succession", ""), key);
        m.safeHouses = j.value("safeHouses", std::vector<std::string>{});
        d.defs[key] = std::move(m);
    }
    d.loaded = true;
    return d;
}

}  // namespace gb
