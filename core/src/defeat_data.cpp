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
    static constexpr std::string_view n[]{ "person", "creature", "animal", "undead", "dragon", "fall", "unknown", "daedra", "hazard" };
    return k < KillerKind::Count ? n[static_cast<int>(k)] : "?";
}

std::string_view toString(CaptivityEnd e) {
    static constexpr std::string_view n[]{ "escaped", "ransomed", "rescued", "released", "slipped out", "bribed", "talked out" };
    return e < CaptivityEnd::Count ? n[static_cast<int>(e)] : "?";
}

std::string_view toString(CaptiveAct a) {
    static constexpr std::string_view n[]{ "struggle", "stop struggling", "pick the bonds", "key taken", "pay", "bribe", "persuade", "intimidate", "caught" };
    return a < CaptiveAct::Count ? n[static_cast<int>(a)] : "?";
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
    r.death = j.value("death", -1.0f);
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
    // "dragon": "wake" or "dragon": { "outcome": "wake", "death": 0.95 }
    for (auto& [k, v] : j.value("killers", json::object()).items()) {
        const KillerKind kind = killerKey(k);
        if (v.is_string()) {
            d.byKiller[kind] = outcomeKey(v.get<std::string>());
            continue;
        }
        d.byKiller[kind] = outcomeKey(v.at("outcome").get<std::string>());
        if (v.contains("death")) d.deathByKiller[kind] = v["death"].get<float>();
    }
    // "bandit": "robbed" or "bandit": { "outcome": "robbed", "death": 0.05 }
    auto stranger = [&](const json& s, const char* key, DefeatOutcome& out, float& death) {
        auto it = s.find(key);
        if (it == s.end()) return;
        if (it->is_string()) {
            out = outcomeKey(it->get<std::string>());
            return;
        }
        out = outcomeKey(it->at("outcome").get<std::string>());
        num(*it, "death", death);
    };
    if (auto s = j.find("strangers"); s != j.end()) {
        stranger(*s, "bandit", d.bandit, d.banditDeath);
        stranger(*s, "guard", d.guard, d.guardDeath);
        stranger(*s, "other", d.stranger, d.strangerDeath);
    }
    if (auto dj = j.find("death"); dj != j.end()) {
        num(*dj, "situational", d.situationalDeath);
        num(*dj, "default", d.defaultDeath);
        num(*dj, "gloat", d.gloatDeath);
        num(*dj, "murderousNemesis", d.murderousNemesisDeath);
        if (auto sh = dj->find("shifts"); sh != dj->end()) {
            num(*sh, "murderous", d.shifts.murderous);
            num(*sh, "vengeful", d.shifts.vengeful);
            num(*sh, "greedy", d.shifts.greedy);
            num(*sh, "friendsNear", d.shifts.friendsNear);
            num(*sh, "inTown", d.shifts.inTown);
            num(*sh, "nearTown", d.shifts.nearTown);
            num(*sh, "dungeon", d.shifts.dungeon);
            num(*sh, "wildsAlone", d.shifts.wildsAlone);
            num(*sh, "perRecentDefeat", d.shifts.perRecentDefeat);
        }
    }
    if (auto h = j.find("hives"); h != j.end()) {
        num(*h, "outfits", d.hiveOutfits);
        num(*h, "takeChance", d.hiveTakeChance);
        num(*h, "captiveDays", d.hiveCaptiveDays);
    }
    for (auto& [k, v] : j.value("campLocations", json::object()).items()) d.campLocations[k] = v.get<std::string>();
    for (auto& [k, v] : j.value("campHolds", json::object()).items()) d.campHolds[k] = v.get<std::string>();
    for (auto& [k, v] : j.value("campGates", json::object()).items())
        d.campGates[k] = { v.at("quest").get<std::string>(), v.value("plugin", "Skyrim.esm"), v.value("stage", 0) };
    for (auto& [hold, list] : j.value("safePlaces", json::object()).items()) {
        auto& out = d.safePlaces[hold];
        for (const auto& p : list) out.push_back({ p.value("town", ""), p.at("location").get<std::string>(), p.value("kind", "inn"), p.value("form", "") });
    }
    num(j, "noDefeatLocations", d.noDefeatLocations);
    for (auto& [k, v] : j.value("diseases", json::object()).items()) d.diseases[killerKey(k)] = v.get<std::vector<std::string>>();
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
        num(*w, "foesAwayHours", d.foesAwayHours);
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
    if (auto c = j.find("captivity"); c != j.end()) {
        CaptivityTuning& t = d.captive;
        if (auto r = c->find("rescue"); r != c->end()) {
            num(*r, "base", t.rescueBase);
            num(*r, "perBond", t.rescuePerBond);
            num(*r, "bondCap", t.rescueBondCap);
            num(*r, "perExtraFollower", t.rescuePerExtra);
            num(*r, "rattled", t.rescueRattled);
            num(*r, "max", t.rescueMax);
            num(*r, "debtor", t.debtorRescue);
            num(*r, "waitHours", t.rescueWaitHours);
            for (auto& [k, v] : r->value("byReason", json::object()).items()) t.rescueByReason[k] = v.get<float>();
        }
        if (auto r = c->find("ropes"); r != c->end()) {
            num(*r, "perHour", t.ropesPerHour);
            num(*r, "perSkill", t.ropesPerSkill);
            num(*r, "watched", t.ropesWatched);
            num(*r, "caughtPerHour", t.caughtPerHour);
            num(*r, "caughtSneakCut", t.caughtSneakCut);
            num(*r, "beating", t.beating);
            num(*r, "watchHours", t.watchHours);
            num(*r, "caughtKeeps", t.caughtKeeps);
        }
        if (auto r = c->find("lockpick"); r != c->end()) {
            num(*r, "base", t.pickBase);
            num(*r, "perSkill", t.pickPerSkill);
            num(*r, "watched", t.pickWatched);
            num(*r, "noise", t.pickNoise);
            num(*r, "chestLock", t.lockLevel);
        }
        if (auto r = c->find("jailer"); r != c->end()) {
            num(*r, "bribeFraction", t.bribeFraction);
            num(*r, "bribeMin", t.bribeMin);
            num(*r, "bribeEveryHours", t.bribeEveryHours);
            num(*r, "bribeBase", t.bribeBase);
            num(*r, "bribePerSpeech", t.bribePerSpeech);
            num(*r, "bribeGreedy", t.bribeGreedy);
            num(*r, "bribeLoyal", t.bribeLoyal);
            num(*r, "bribeKept", t.bribeKept);
            num(*r, "persuadeBase", t.persuadeBase);
            num(*r, "persuadePerSpeech", t.persuadePerSpeech);
            num(*r, "threatBase", t.threatBase);
            num(*r, "threatPerFame", t.threatPerFame);
            num(*r, "threatDragonborn", t.threatDragonborn);
            num(*r, "threatCoward", t.threatCoward);
            num(*r, "threatProud", t.threatProud);
            for (auto& [k, v] : r->value("byReason", json::object()).items()) t.talkByReason[k] = v.get<float>();
        }
    }
    return d;
}

}  // namespace gb
