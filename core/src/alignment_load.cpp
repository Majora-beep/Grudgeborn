// data/alignment.json -> AlignData. Optional: without the file the system stays off (AlignData::loaded false).
#include "gb/alignment.h"
#include "gb/data.h"

#include <algorithm>
#include <fstream>
#include <nlohmann/json.hpp>
#include <stdexcept>

namespace gb {

using nlohmann::json;

namespace {
template <class T>
void num(const json& j, const char* key, T& out) {
    if (auto it = j.find(key); it != j.end()) out = it->get<T>();
}
}  // namespace

AlignData loadAlignData(const std::filesystem::path& file) {
    AlignData d;
    std::ifstream in(file, std::ios::binary);
    if (!in) return d;
    json j;
    try {
        j = json::parse(in, nullptr, true, /*ignore_comments*/ true);
    } catch (const std::exception& e) {
        throw std::runtime_error(file.string() + ": " + e.what());
    }
    for (const auto& r : j.value("ranks", json::array())) {
        AlignRank k{ r.value("min", 0.0f), r.value("name", ""), r.value("line", "") };
        if (const auto s = r.find("stance"); s != r.end()) {
            if (s->is_string()) k.stanceMale = k.stanceFemale = s->get<std::string>();
            else if (s->is_object()) k.stanceMale = s->value("male", ""), k.stanceFemale = s->value("female", "");
        }
        d.ranks.push_back(std::move(k));
    }
    std::ranges::sort(d.ranks, [](const AlignRank& a, const AlignRank& b) { return a.min > b.min; });
    for (const auto& [key, v] : j.value("deeds", json::object()).items()) {
        AlignDeedType t;
        t.key = key;
        num(v, "weight", t.weight);
        num(v, "what", t.what);
        num(v, "atonement", t.atonement);
        num(v, "loud", t.loud);
        num(v, "secret", t.secret);
        num(v, "discover", t.discover);
        num(v, "discoverDays", t.discoverDays);
        d.deeds[key] = std::move(t);
    }
    for (const auto& q : j.value("quests", json::array())) {
        AlignQuest a;
        num(q, "key", a.key);
        num(q, "quest", a.quest);
        num(q, "plugin", a.plugin);
        num(q, "stage", a.stage);
        num(q, "exact", a.exact);
        num(q, "recheck", a.recheck);
        num(q, "global", a.global);
        num(q, "globalValue", a.globalValue);
        num(q, "deed", a.deed);
        num(q, "weight", a.weight);
        num(q, "what", a.what);
        num(q, "hold", a.hold);
        num(q, "story", a.story);
        if (a.key.empty() || (a.quest.empty() && a.story.empty())) throw std::runtime_error(file.string() + ": a quest without key or quest");
        if (!a.deed.empty() && !d.deeds.contains(a.deed)) throw std::runtime_error(file.string() + ": quest " + a.key + " names unknown deed " + a.deed);
        d.quests.push_back(std::move(a));
    }
    for (const auto& s : j.value("stats", json::array())) {
        AlignStat a;
        num(s, "stat", a.stat);
        num(s, "deed", a.deed);
        num(s, "perCount", a.perCount);
        num(s, "cap", a.cap);
        num(s, "live", a.live);
        num(s, "once", a.once);
        if (!a.deed.empty() && !d.deeds.contains(a.deed)) throw std::runtime_error(file.string() + ": stat " + a.stat + " names unknown deed " + a.deed);
        d.stats.push_back(std::move(a));
    }
    auto fmap = [&](const char* key, std::map<std::string, float>& out) {
        for (const auto& [k, v] : j.value(key, json::object()).items())
            if (v.is_number()) out[k] = v.get<float>();
    };
    fmap("leaning", d.leaning);
    fmap("kindLeaning", d.kindLeaning);
    fmap("faithLeaning", d.faithLeaning);
    fmap("jobs", d.jobs);
    d.seesHidden = j.value("seesHidden", std::vector<std::string>{});
    for (const auto& [k, v] : j.value("remarks", json::object()).items()) d.remarks[k] = v.get<std::vector<std::string>>();
    if (const auto k = j.find("known"); k != j.end()) {
        PublicRules& p = d.known;
        num(*k, "seenNeeded", p.seenNeeded);
        num(*k, "memory", p.memory);
        num(*k, "catchUp", p.catchUp);
        num(*k, "tradeMin", p.tradeMin);
        num(*k, "thiefMin", p.thiefMin);
        num(*k, "maxSkills", p.maxSkills);
        num(*k, "maxDeeds", p.maxDeeds);
        num(*k, "arms", p.arms);
        num(*k, "thiefCrimes", p.thiefCrimes);
        for (const auto& s : k->value("skills", json::array())) {
            const std::string how = s.value("how", "seen");
            p.skills.push_back({ s.value("skill", ""), s.value("what", ""),
                                 how == "trade" ? PublicSkill::How::Trade : how == "thief" ? PublicSkill::How::Thief : PublicSkill::How::Seen });
        }
        for (const auto& w : k->value("words", json::array())) p.words.push_back({ w.value("min", 0), w.value("word", "") });
        std::ranges::sort(p.words, std::ranges::greater{}, &std::pair<int, std::string>::first);
        for (const auto& q : k->value("deeds", json::array())) p.deeds.push_back({ q.value("key", ""), q.value("what", "") });
        for (const auto& c : k->value("crimes", json::array())) p.crimes.push_back({ c.value("keys", std::vector<std::string>{}), c.value("min", 1), c.value("what", "") });
        for (const auto& c : p.crimes)
            for (const auto& key : c.keys)
                if (!d.deeds.contains(key)) throw std::runtime_error(file.string() + ": known crime names unknown deed " + key);
    }
    if (auto r = j.find("rules"); r != j.end()) {
        num(*r, "noticeMin", d.noticeMin);
        num(*r, "badScale", d.badScale);
        num(*r, "goodScale", d.goodScale);
        num(*r, "atoneScale", d.atoneScale);
        num(*r, "atoneCapPerDay", d.atoneCapPerDay);
        num(*r, "witnessReach", d.witnessReach);
        num(*r, "rumourReach", d.rumourReach);
        num(*r, "hopFalloff", d.hopFalloff);
        num(*r, "spreadPerDay", d.spreadPerDay);
        num(*r, "minFame", d.minFame);
        num(*r, "foldDays", d.foldDays);
        num(*r, "keepRecent", d.keepRecent);
        num(*r, "neutralBand", d.neutralBand);
        num(*r, "priceSwing", d.priceSwing);
        num(*r, "speechSwing", d.speechSwing);
        num(*r, "hunterHeatPerDay", d.hunterHeatPerDay);
        num(*r, "repeatBounty", d.repeatBounty);
        num(*r, "areaMaxShift", d.areaMaxShift);
        num(*r, "areaDeedWeight", d.areaDeedWeight);
        num(*r, "areaStandingWeight", d.areaStandingWeight);
        num(*r, "areaLikedWeight", d.areaLikedWeight);
        num(*r, "areaLikedRegard", d.areaLikedRegard);
        num(*r, "factionRegardWeight", d.factionRegardWeight);
        num(*r, "areaNoticeHours", d.areaNoticeHours);
    }
    if (d.ranks.empty()) throw std::runtime_error(file.string() + ": no ranks");
    d.loaded = true;
    return d;
}

}  // namespace gb
