// data/recruitment.json -> RecruitData.
#include "gb/data.h"
#include "gb/recruit.h"

#include <format>
#include <fstream>
#include <nlohmann/json.hpp>
#include <stdexcept>

namespace gb {

using nlohmann::json;

std::string_view toString(BloodKind b) {
    static constexpr std::string_view n[]{ "none", "werewolf", "werebear", "vampire" };
    return n[static_cast<int>(b)];
}

std::optional<BloodKind> bloodFromString(std::string_view s) {
    if (s == "none" || s.empty()) return BloodKind::None;
    if (s == "werewolf") return BloodKind::Werewolf;
    if (s == "werebear") return BloodKind::Werebear;
    if (s == "vampire") return BloodKind::Vampire;
    return std::nullopt;
}

namespace {

std::optional<OutfitKind> kindNamed(const std::string& s) {
    static constexpr std::pair<std::string_view, OutfitKind> table[]{
        { "army", OutfitKind::Army }, { "gang", OutfitKind::Gang }, { "clan", OutfitKind::Clan }, { "cult", OutfitKind::Cult },
        { "order", OutfitKind::Order }, { "covert", OutfitKind::Covert }, { "guild", OutfitKind::Guild }, { "brood", OutfitKind::Brood },
        { "horde", OutfitKind::Horde }, { "family", OutfitKind::Family }, { "power", OutfitKind::Power },
    };
    for (auto [n, k] : table)
        if (n == s) return k;
    return std::nullopt;
}

std::optional<Temper> temperNamed(std::string_view s) {
    for (int t = 0; t < static_cast<int>(Temper::Count); ++t)
        if (toString(static_cast<Temper>(t)) == s) return static_cast<Temper>(t);
    return std::nullopt;
}

std::optional<Tier> tierNamed(std::string_view s) {
    if (s == "leader") return Tier::Leader;
    if (s == "captain") return Tier::Captain;
    if (s == "lieutenant") return Tier::Lieutenant;
    if (s == "soldier") return Tier::Soldier;
    return std::nullopt;
}

QuestGate gateFrom(const json& j) {
    QuestGate g;
    if (!j.is_object()) return g;
    g.quest = j.value("quest", "");
    g.stages = j.value("stages", std::vector<int>{});
    g.exact = j.value("exact", false);
    return g;
}

std::vector<Race> racesFrom(const json& j, const std::string& who) {
    std::vector<Race> out;
    for (const auto& r : j) {
        auto race = raceFromString(r.get<std::string>());
        if (!race) throw std::runtime_error(std::format("recruitment.json: {}: unknown race '{}'", who, r.get<std::string>()));
        out.push_back(*race);
    }
    return out;
}

BloodKind bloodFrom(const json& j, const std::string& who) {
    auto b = bloodFromString(j.get<std::string>());
    if (!b) throw std::runtime_error(std::format("recruitment.json: {}: unknown blood '{}'", who, j.get<std::string>()));
    return *b;
}

std::uint32_t deedsFrom(const json& j, const std::string& who) {
    std::uint32_t out = 0;
    for (const auto& d : j) {
        const std::string s = d.get<std::string>();
        if (s == "killed") out |= DKilled;
        else if (s == "sacrament") out |= DSacrament;
        else if (s == "sought") out |= DSought;
        else if (s == "theft") out |= DTheft;
        else if (s == "outlaw") out |= DOutlaw;
        else throw std::runtime_error(std::format("recruitment.json: {}: unknown deed '{}'", who, s));
    }
    return out;
}

Admission admissionFrom(const json& j, const std::string& who) {
    Admission a;
    if (!j.is_object()) return a;
    a.never = j.value("never", false);
    a.neverWhy = j.value("neverWhy", "");
    if (j.contains("races")) a.races = racesFrom(j["races"], who);
    a.racesWhy = j.value("racesWhy", "");
    if (j.contains("racesNot")) a.racesNot = racesFrom(j["racesNot"], who);
    a.racesNotWhy = j.value("racesNotWhy", "");
    for (auto& [race, holds] : j.value("raceHolds", json::object()).items()) {
        auto r = raceFromString(race);
        if (!r) throw std::runtime_error(std::format("recruitment.json: {}: unknown race '{}' in raceHolds", who, race));
        a.raceHolds[*r] = holds.get<std::vector<std::string>>();
    }
    if (auto rare = j.find("rare"); rare != j.end()) {
        a.rareRaces = racesFrom(rare->value("races", json::array()), who);
        a.rareFaith = rare->value("faith", "");
        a.rareChance = rare->value("chance", 0.0f);
    }
    a.spouseAnyRace = j.value("spouseAnyRace", false);
    a.homeHolds = j.value("homeHolds", std::vector<std::string>{});
    a.homeWhy = j.value("homeWhy", "");
    a.bloodOnly = j.value("bloodOnly", false);
    a.bloodWhy = j.value("bloodWhy", "");
    if (j.contains("turnedOnly")) a.turnedOnly = bloodFrom(j["turnedOnly"], who);
    a.turnedWhy = j.value("turnedWhy", "");
    if (j.contains("turns")) a.turns = bloodFrom(j["turns"], who);
    a.werebearShare = j.value("werebearShare", 0.0f);
    a.turnsWhy = j.value("turnsWhy", "");
    for (const auto& b : j.value("bloodNot", json::array())) a.bloodNot.push_back(bloodFrom(b, who));
    a.bloodNotWhy = j.value("bloodNotWhy", "");
    a.faiths = j.value("faiths", std::vector<std::string>{});
    a.minPiety = j.value("minPiety", -1.0f);
    a.faithWhy = j.value("faithWhy", "");
    a.converts = j.value("converts", false);
    a.faithsNot = j.value("faithsNot", std::vector<std::string>{});
    a.faithNotDevout = j.value("faithNotDevout", -1.0f);
    a.faithNotWhy = j.value("faithNotWhy", "");
    if (j.contains("deeds")) a.deeds = deedsFrom(j["deeds"], who);
    a.deedWhy = j.value("deedWhy", "");
    a.sponsor = j.value("sponsor", false);
    a.sponsorWhy = j.value("sponsorWhy", "");
    a.test = j.value("test", "");
    if (!a.test.empty() && a.test != "magic" && a.test != "voice" && a.test != "honour")
        throw std::runtime_error(std::format("recruitment.json: {}: unknown test '{}'", who, a.test));
    a.testBar = j.value("bar", 0.0f);
    a.testWhy = j.value("testWhy", "");
    if (j.contains("gate")) a.gate = gateFrom(j["gate"]);
    a.gateWhy = j.value("gateWhy", "");
    a.lawful = j.value("lawful", false);
    a.pardons = j.value("pardons", false);
    if (a.converts && a.faiths.empty() && who.rfind("kind:", 0) != 0)
        throw std::runtime_error(std::format("recruitment.json: {}: converts needs a faith to convert to", who));
    return a;
}

template <class K, class F>
std::map<K, float> weights(const json& j, const std::string& who, const char* what, F parse) {
    std::map<K, float> out;
    for (auto& [name, w] : j.items()) {
        auto k = parse(name);
        if (!k) throw std::runtime_error(std::format("recruitment.json: {}: unknown {} '{}'", who, what, name));
        out[*k] = w.get<float>();
    }
    return out;
}

void defFrom(const json& j, const std::string& who, RecruitDef& d) {
    d.set = true;
    if (j.contains("admit")) d.admit = admissionFrom(j["admit"], who);
    if (j.contains("ranks")) d.ranks.clear();
    for (const auto& rj : j.value("ranks", json::array())) {
        RankRule r;
        auto t = tierNamed(rj.value("tier", "captain"));
        if (!t) throw std::runtime_error(std::format("recruitment.json: {}: unknown tier '{}'", who, rj.value("tier", "")));
        r.tier = *t;
        if (rj.contains("needs")) r.needs = admissionFrom(rj["needs"], who);
        if (rj.contains("grants")) r.grants = bloodFrom(rj["grants"], who);
        r.grantText = rj.value("grantText", "");
        r.why = rj.value("why", "");
        d.ranks.push_back(std::move(r));
    }
    d.drive = j.value("drive", d.drive);
    d.warDrives = j.value("warDrives", d.warDrives);
    d.pays = j.value("pays", d.pays);
    d.huntsDeserters = j.value("huntsDeserters", d.huntsDeserters);
    d.takesOutlaws = j.value("takesOutlaws", d.takesOutlaws);
    if (j.contains("holds")) d.holds = j["holds"].get<std::vector<std::string>>();
    if (j.contains("races")) d.races = weights<Race>(j["races"], who, "race", raceFromString);
    if (j.contains("faiths")) d.faiths = j["faiths"].get<std::map<std::string, float>>();
    if (j.contains("trades")) d.trades = j["trades"].get<std::map<std::string, float>>();
    if (j.contains("tempers")) d.tempers = weights<Temper>(j["tempers"], who, "temper", temperNamed);
    d.violence = j.value("violence", d.violence);
    d.wits = j.value("wits", d.wits);
    d.piety = j.value("piety", d.piety);
    d.warmth = j.value("warmth", d.warmth);
    if (j.contains("pushes")) {
        d.pushes = j["pushes"].get<std::map<std::string, float>>();
        for (const auto& [k, v] : d.pushes) {
            static constexpr std::string_view known[]{ "want", "grief", "revenge", "crime", "faith", "lost", "grudge" };
            if (std::ranges::find(known, k) == std::end(known)) throw std::runtime_error(std::format("recruitment.json: {}: unknown push '{}'", who, k));
        }
    }
    if (auto b = j.find("boost"); b != j.end()) {
        d.boost = gateFrom(*b);
        d.boostMult = b->value("mult", 1.0f);
    }
    if (auto k = j.find("keepsOriginals"); k != j.end()) {
        d.keepsOriginals.clear();
        for (const auto& g : *k) {
            QuestGate q = gateFrom(g);
            if (q.empty()) throw std::runtime_error(std::format("recruitment.json: {}: keepsOriginals needs a quest and stages", who));
            d.keepsOriginals.push_back(std::move(q));
        }
        d.keepWhy = j.value("keepWhy", d.keepWhy);
    }
    if (j.contains("seeksDeed")) d.seeksDeed = deedsFrom(json::array({ j["seeksDeed"] }), who);
    d.verb = j.value("verb", d.verb);
    if (j.contains("lines")) d.lines = j["lines"].get<std::vector<std::string>>();
    d.why = j.value("why", d.why);
}

}  // namespace

std::vector<QuestGate> RecruitData::gates() const {
    std::vector<QuestGate> out;
    auto add = [&](const QuestGate& g) {
        if (!g.empty()) out.push_back(g);
    };
    auto fromDef = [&](const RecruitDef& d) {
        add(d.admit.gate);
        add(d.boost);
        for (const auto& g : d.keepsOriginals) add(g);
        for (const auto& r : d.ranks) add(r.needs.gate);
    };
    for (const auto& [k, d] : kinds) fromDef(d);
    for (const auto& [k, d] : outfits) fromDef(d);
    for (const auto& e : warEvents)
        for (const auto& s : e.sides) add(s.joined);
    return out;
}

RecruitData loadRecruitData(const std::filesystem::path& file, const std::map<std::string, OutfitKind>& outfitKinds) {
    RecruitData d;
    std::ifstream in(file);
    if (!in) return d;  // optional: no recruitment without it
    json root;
    try {
        root = json::parse(in, nullptr, true, /*ignore_comments*/ true);
    } catch (const std::exception& e) {
        throw std::runtime_error(std::format("{}: {}", file.string(), e.what()));
    }
    for (auto& [kind, j] : root.value("kinds", json::object()).items()) {
        auto k = kindNamed(kind);
        if (!k) throw std::runtime_error(std::format("recruitment.json: unknown kind '{}'", kind));
        defFrom(j, "kind:" + kind, d.kinds[*k]);
    }
    // An outfit's entry is laid over its kind's: what it names replaces the kind's, the rest is kept ("admit" whole).
    for (auto& [key, j] : root.value("outfits", json::object()).items()) {
        RecruitDef& def = d.outfits[key];
        if (auto k = outfitKinds.find(key); k != outfitKinds.end())
            if (auto base = d.kinds.find(k->second); base != d.kinds.end()) def = base->second;
        defFrom(j, key, def);
    }
    for (auto& [hold, lairs] : root.value("lairs", json::object()).items()) d.lairs[hold] = lairs.get<std::vector<std::string>>();
    d.poorTrades = root.value("poorTrades", std::vector<std::string>{});
    d.gear = root.value("gear", std::map<std::string, std::string>{});
    d.banditFactions = root.value("banditFactions", std::vector<std::string>{});
    for (const auto& ej : root.value("warEvents", json::array())) {
        WarEvent e;
        e.quest = ej.value("quest", "");
        e.stage = ej.value("stage", 0);
        e.text = ej.value("text", "");
        for (const auto& sj : ej.value("sides", json::array()))
            e.sides.push_back({ gateFrom(sj.value("joined", json::object())), sj.value("winner", ""), sj.value("loser", "") });
        d.warEvents.push_back(std::move(e));
    }
    return d;
}

}  // namespace gb
