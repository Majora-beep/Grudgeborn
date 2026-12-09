#include "gb/data.h"

#include <algorithm>
#include <format>
#include <fstream>
#include <nlohmann/json.hpp>
#include <sstream>
#include <stdexcept>

namespace gb {

using nlohmann::json;

std::optional<Race> raceFromString(std::string_view s) {
    static constexpr std::pair<std::string_view, Race> table[]{
        { "Nord", Race::Nord }, { "Imperial", Race::Imperial }, { "Breton", Race::Breton }, { "Redguard", Race::Redguard }, { "Dunmer", Race::Dunmer },
        { "Altmer", Race::Altmer }, { "Bosmer", Race::Bosmer }, { "Orsimer", Race::Orsimer }, { "Khajiit", Race::Khajiit }, { "Argonian", Race::Argonian }, { "Dragon", Race::Dragon }, { "Falmer", Race::Falmer }, { "Riekling", Race::Riekling },
    };
    for (auto [name, race] : table)
        if (name == s) return race;
    return std::nullopt;
}

namespace {

json readJson(const std::filesystem::path& file) {
    std::ifstream in(file, std::ios::binary);
    if (!in) throw std::runtime_error("cannot open " + file.string());
    try {
        return json::parse(in, nullptr, true, /*ignore_comments*/ true);
    } catch (const std::exception& e) {
        throw std::runtime_error(file.string() + ": " + e.what());
    }
}

OutfitKind kindFrom(const std::string& s) {
    if (s == "army") return OutfitKind::Army;
    if (s == "clan") return OutfitKind::Clan;
    if (s == "cult") return OutfitKind::Cult;
    if (s == "order") return OutfitKind::Order;
    if (s == "covert") return OutfitKind::Covert;
    if (s == "guild") return OutfitKind::Guild;
    if (s == "brood") return OutfitKind::Brood;
    if (s == "horde") return OutfitKind::Horde;
    if (s == "family") return OutfitKind::Family;
    return OutfitKind::Gang;
}

Agenda agendaFrom(const std::string& s) {
    if (s == "expand") return Agenda::Expand;
    if (s == "revenge") return Agenda::Revenge;
    if (s == "riches") return Agenda::Riches;
    if (s == "purge") return Agenda::Purge;
    if (s == "hunt") return Agenda::HuntPlayer;
    return Agenda::Hold;
}

template <class T>
void range(const json& j, const char* key, T& lo, T& hi) {
    if (auto it = j.find(key); it != j.end()) {
        lo = it->at(0).get<T>();
        hi = it->at(1).get<T>();
    }
}

WipeRule wipeRuleFrom(const json& j, const std::string& key) {
    WipeRule w;
    w.floorMen = j.value("floorMen", w.floorMen);
    w.floorSeats = j.value("floorSeats", w.floorSeats);
    w.lastStandBelow = j.value("lastStandBelow", w.lastStandBelow);
    w.strikeChance = j.value("strikeChance", w.strikeChance);
    if (auto f = j.find("flee"); f != j.end()) {
        w.fleeTo = f->at("to").get<std::string>();
        w.fleeChance = f->value("chance", 0.5f);
        range(*f, "days", w.fleeDaysMin, w.fleeDaysMax);
    }
    w.avengerChance = j.value("avengerChance", w.avengerChance);
    w.maxAvengers = j.value("maxAvengers", w.maxAvengers);
    w.campLoss = j.value("campLoss", w.campLoss);
    w.prince = j.value("prince", "");
    w.patrons = j.value("patrons", std::vector<std::string>{});
    w.grateful = j.value("grateful", std::vector<std::string>{});
    w.lastStandText = j.value("lastStandText", "");
    w.wipedText = j.value("wipedText", "");
    w.fledText = j.value("fledText", "");
    w.headline = j.value("headline", "");
    w.title = j.value("title", "");
    w.foeTitle = j.value("foeTitle", "");
    w.rumours = j.value("rumours", std::vector<std::string>{});
    for (const auto& aj : j.value("aftermath", json::array())) {
        Aftermath a;
        const std::string kind = aj.at("kind").get<std::string>();
        if (kind == "text") a.kind = Aftermath::Kind::Text;
        else if (kind == "strengthen") a.kind = Aftermath::Kind::Strengthen;
        else if (kind == "hitSquads") a.kind = Aftermath::Kind::HitSquads;
        else if (kind == "setGlobal") a.kind = Aftermath::Kind::SetGlobal;
        else throw std::runtime_error(std::format("outfits.json: {}: unknown aftermath kind '{}'", key, kind));
        a.text = aj.value("text", "");
        a.outfit = aj.value("outfit", "");
        a.men = aj.value("men", 0);
        a.supplies = aj.value("supplies", 0);
        a.name = aj.value("name", "");
        a.from = aj.value("from", "");
        range(aj, "afterDays", a.afterDaysMin, a.afterDaysMax);
        range(aj, "everyDays", a.everyDaysMin, a.everyDaysMax);
        a.times = aj.value("times", a.times);
        range(aj, "crew", a.crewMin, a.crewMax);
        a.global = aj.value("global", "");
        a.value = aj.value("value", 0.0f);
        a.restore = aj.value("restore", 0.0f);
        w.aftermath.push_back(std::move(a));
    }
    if (auto r = j.find("resurgence"); r != j.end()) {
        w.resurgence = r->value("enabled", false);
        range(*r, "years", w.resurgeYearsMin, w.resurgeYearsMax);
        w.resurgeText = r->value("text", "");
    }
    return w;
}

}  // namespace

WorldData loadWorldData(const std::filesystem::path& folder) {
    WorldData d;

    const json world = readJson(folder / "world.json");
    d.holds = world.at("holds").get<std::vector<std::string>>();
    for (auto& [hold, towns] : world.at("towns").items()) d.holdTowns[hold] = towns.get<std::vector<std::string>>();
    d.divines = world.value("divines", std::vector<std::string>{});
    d.princes = world.value("princes", std::vector<std::string>{});

    const json outfits = readJson(folder / "outfits.json");
    for (const auto& oj : outfits.at("outfits")) {
        if (!oj.value("enabled", true)) continue;
        OutfitDef def;
        Outfit& o = def.outfit;
        o.key = oj.at("key");
        o.name = oj.at("name");
        o.kind = kindFrom(oj.value("kind", "gang"));
        o.gameFactions = oj.value("factions", std::vector<std::string>{});
        o.alsoFactions = oj.value("alsoFactions", std::vector<std::string>{});
        o.holds = oj.value("holds", std::vector<std::string>{});
        for (const auto& r : oj.value("races", std::vector<std::string>{ "Nord" })) {
            auto race = raceFromString(r);
            if (!race) throw std::runtime_error("outfits.json: unknown race '" + r + "' in " + o.key);
            o.races.push_back(*race);
        }
        o.loreLeader = oj.value("loreLeader", "");
        o.provokedOnly = oj.value("provokedOnly", false);
        o.storyWar = oj.value("storyWar", "");
        o.nameHints = oj.value("nameHints", std::vector<std::string>{});
        o.requiresPlugin = oj.value("requires", "");
        for (const auto& rj : oj.value("questRules", nlohmann::json::array())) {
            QuestRule r;
            r.quest = rj.at("quest").get<std::string>();
            r.stage = rj.at("stage").get<int>();
            const std::string effect = rj.value("effect", "leave");
            if (effect == "leave") r.effect = QuestRule::Effect::Leave;
            else if (effect == "break") r.effect = QuestRule::Effect::Break;
            else if (effect == "lastStand") r.effect = QuestRule::Effect::LastStand;
            else if (effect == "wipe") r.effect = QuestRule::Effect::Wipe;
            else if (effect == "leaderDies") r.effect = QuestRule::Effect::LeaderDies;
            else throw std::runtime_error(std::format("outfits.json: {}: unknown quest effect '{}'", o.key, effect));
            r.leaderDies = rj.value("leaderDies", false);
            if (rj.contains("global")) {
                r.global = rj["global"].at(0).get<std::string>();
                r.globalValue = rj["global"].at(1).get<float>();
            }
            r.text = rj.value("text", "");
            r.awayTo = rj.value("awayTo", "");
            if (rj.contains("awayDays")) {
                r.awayDaysMin = rj["awayDays"].at(0).get<int>();
                r.awayDaysMax = rj["awayDays"].at(1).get<int>();
            }
            r.returnHolds = rj.value("returnHolds", std::vector<std::string>{});
            r.returnText = rj.value("returnText", "");
            r.avengerChance = rj.value("avengerChance", 0.0f);
            o.questRules.push_back(std::move(r));
        }
        o.wipeable = oj.value("wipeable", false);
        if (const auto wj = oj.find("wipe"); wj != oj.end()) {
            if (!o.wipeable) throw std::runtime_error(std::format("outfits.json: {}: \"wipe\" given but not \"wipeable\"", o.key));
            o.wipe = wipeRuleFrom(*wj, o.key);
        }
        o.agenda = agendaFrom(oj.value("agenda", "hold"));
        def.startMen = oj.value("men", 20);
        def.startMoney = oj.value("money", 500);
        def.startSupplies = oj.value("supplies", 60);
        def.officers = oj.value("officers", 6);
        def.soldiers = oj.value("soldiers", 10);
        o.seatCaptains = std::max(1, def.officers / 3);
        o.seatLieutenants = std::max(0, def.officers - o.seatCaptains);
        o.namedSoldiers = def.soldiers;
        d.outfits.push_back(std::move(def));
    }
    for (const auto& r : outfits.value("relations", json::array())) d.relations.push_back({ { r[0], r[1] }, r[2] });
    for (const auto& tj : outfits.value("wipeTitles", json::array())) {
        WipeTitleRule t;
        t.title = tj.at("title").get<std::string>();
        t.text = tj.value("text", "");
        t.count = tj.value("count", 0);
        t.all = tj.value("all", std::vector<std::string>{});
        if (t.count <= 0 && t.all.size() < 2) throw std::runtime_error("outfits.json: wipeTitles '" + t.title + "' needs a count or two keys in all");
        d.wipeTitles.push_back(std::move(t));
    }

    const json camps = readJson(folder / "camps.json");
    for (const auto& cj : camps.at("camps")) {
        Camp c;
        c.name = cj.at("name");
        c.hold = cj.value("hold", "");
        c.location = cj.value("location", "");
        d.camps.push_back(std::move(c));
        d.campHolders.push_back(cj.value("holder", ""));
    }

    const json names = readJson(folder / "names.json");
    for (auto& [raceName, set] : names.items()) {
        auto race = raceFromString(raceName);
        if (!race) throw std::runtime_error("names.json: unknown race '" + raceName + "'");
        NameSet& ns = d.names[*race];
        ns.male = set.value("male", std::vector<std::string>{});
        ns.female = set.value("female", std::vector<std::string>{});
        ns.surnames = set.value("surnames", std::vector<std::string>{});
        ns.epithets = set.value("epithets", std::vector<std::string>{});
    }
    return d;
}

}  // namespace gb
