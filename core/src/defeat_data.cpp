// data/defeat.json -> DefeatData. The file is optional: missing fields keep rules_defeat.h's defaults.
#include "gb/data.h"
#include "gb/defeat.h"

#include "rules_defeat.h"

#include <fstream>
#include <nlohmann/json.hpp>
#include <stdexcept>

namespace gb {

using nlohmann::json;

std::string_view toString(DefeatOutcome o) {
    static constexpr std::string_view n[]{ "death", "robbed", "captured", "jailed", "safety", "wake", "pass on" };
    return o < DefeatOutcome::Count ? n[static_cast<int>(o)] : "?";
}

std::string_view toString(KillerKind k) {
    static constexpr std::string_view n[]{ "person", "creature", "animal", "undead", "dragon", "fall", "unknown" };
    return k < KillerKind::Count ? n[static_cast<int>(k)] : "?";
}

std::optional<DefeatOutcome> defeatOutcomeFrom(std::string_view s) {
    if (s == "robbed") return DefeatOutcome::Robbed;
    if (s == "captured") return DefeatOutcome::Captured;
    if (s == "jailed") return DefeatOutcome::Jailed;
    if (s == "safety") return DefeatOutcome::Safety;
    if (s == "wake") return DefeatOutcome::Wake;
    if (s == "death") return DefeatOutcome::RealDeath;
    return std::nullopt;
}

namespace {

OutfitKind kindKey(const std::string& s) {
    static const std::map<std::string, OutfitKind> m{ { "army", OutfitKind::Army },   { "gang", OutfitKind::Gang },     { "clan", OutfitKind::Clan },
                                                      { "cult", OutfitKind::Cult },   { "order", OutfitKind::Order },   { "covert", OutfitKind::Covert },
                                                      { "guild", OutfitKind::Guild }, { "brood", OutfitKind::Brood },   { "horde", OutfitKind::Horde },
                                                      { "family", OutfitKind::Family } };
    auto it = m.find(s);
    if (it == m.end()) throw std::runtime_error("defeat.json: unknown outfit kind '" + s + "'");
    return it->second;
}

KillerKind killerKey(const std::string& s) {
    for (int k = 0; k < static_cast<int>(KillerKind::Count); ++k)
        if (toString(static_cast<KillerKind>(k)) == s) return static_cast<KillerKind>(k);
    throw std::runtime_error("defeat.json: unknown killer kind '" + s + "'");
}

DefeatOutcome outcomeKey(const std::string& s) {
    auto o = defeatOutcomeFrom(s);
    if (!o) throw std::runtime_error("defeat.json: unknown outcome '" + s + "'");
    return *o;
}

DefeatRule ruleFrom(const json& j) {
    DefeatRule r;
    if (j.is_string()) {
        r.outcome = outcomeKey(j.get<std::string>());
        return r;
    }
    r.outcome = outcomeKey(j.at("outcome").get<std::string>());
    r.reason = j.value("reason", "");
    r.text = j.value("text", "");
    r.camps = j.value("camps", std::vector<std::string>{});
    return r;
}

template <class T>
void num(const json& j, const char* key, T& out) {
    if (auto it = j.find(key); it != j.end()) out = it->get<T>();
}

}  // namespace

DefeatData loadDefeatData(const std::filesystem::path& file) {
    DefeatData d = rules::defaultDefeatData();
    std::ifstream in(file, std::ios::binary);
    if (!in) return d;  // optional
    json j;
    try {
        j = json::parse(in, nullptr, true, /*ignore_comments*/ true);
    } catch (const std::exception& e) {
        throw std::runtime_error(file.string() + ": " + e.what());
    }
    if (auto r = j.find("repeat"); r != j.end()) {
        num(*r, "windowHours", d.repeatWindowHours);
        num(*r, "maxDefeats", d.repeatMax);
    }
    num(j, "realDeathChance", d.realDeathChance);
    num(j, "nemesisCapture", d.nemesisCapture);
    for (auto& [k, v] : j.value("kinds", json::object()).items()) d.byKind[kindKey(k)] = ruleFrom(v);
    for (auto& [k, v] : j.value("outfits", json::object()).items()) d.byOutfit[k] = ruleFrom(v);
    for (auto& [k, v] : j.value("killers", json::object()).items()) d.byKiller[killerKey(k)] = outcomeKey(v.get<std::string>());
    if (auto s = j.find("strangers"); s != j.end()) {
        if (s->contains("bandit")) d.bandit = outcomeKey((*s)["bandit"].get<std::string>());
        if (s->contains("guard")) d.guard = outcomeKey((*s)["guard"].get<std::string>());
        if (s->contains("other")) d.stranger = outcomeKey((*s)["other"].get<std::string>());
    }
    for (auto& [k, v] : j.value("campLocations", json::object()).items()) d.campLocations[k] = v.get<std::string>();
    for (auto& [hold, list] : j.value("safePlaces", json::object()).items()) {
        auto& out = d.safePlaces[hold];
        for (const auto& p : list) out.push_back({ p.value("town", ""), p.at("location").get<std::string>(), p.value("kind", "inn") });
    }
    num(j, "noDefeatLocations", d.noDefeatLocations);
    for (auto& [k, v] : j.value("diseases", json::object()).items()) d.diseases[killerKey(k)] = v.get<std::vector<std::string>>();
    if (auto e = j.find("epithets"); e != j.end()) {
        num(*e, "dragonborn", d.epithetsDragonborn);
        num(*e, "default", d.epithets);
    }
    for (auto& [k, v] : j.value("reasons", json::object()).items()) d.reasonText[k] = v.get<std::string>();
    if (auto r = j.find("robbery"); r != j.end()) {
        num(*r, "goldMin", d.goldMin);
        num(*r, "goldMax", d.goldMax);
        num(*r, "valuables", d.valuables);
        num(*r, "gearChance", d.gearChance);
    }
    if (auto w = j.find("wake"); w != j.end()) {
        num(*w, "hoursMin", d.wakeHoursMin);
        num(*w, "hoursMax", d.wakeHoursMax);
        num(*w, "health", d.wakeHealth);
        num(*w, "injuryChance", d.injuryChance);
        num(*w, "scavengeChance", d.scavengeChance);
        num(*w, "diseaseChance", d.diseaseChance);
        num(*w, "entranceChance", d.entranceChance);
    }
    if (auto s = j.find("safety"); s != j.end()) {
        num(*s, "hoursMin", d.safeHoursMin);
        num(*s, "hoursMax", d.safeHoursMax);
        num(*s, "health", d.safeHealth);
        num(*s, "followerChance", d.followerChance);
    }
    if (auto c = j.find("capture"); c != j.end()) {
        num(*c, "hoursMin", d.captureHoursMin);
        num(*c, "hoursMax", d.captureHoursMax);
        num(*c, "health", d.captureHealth);
        num(*c, "ransomFraction", d.ransomFraction);
        num(*c, "ransomMin", d.ransomMin);
        num(*c, "ransomMax", d.ransomMax);
        num(*c, "rescueHoursMin", d.rescueHoursMin);
        num(*c, "rescueHoursMax", d.rescueHoursMax);
    }
    if (auto jl = j.find("jail"); jl != j.end()) num(*jl, "bounty", d.bounty);
    return d;
}

}  // namespace gb
