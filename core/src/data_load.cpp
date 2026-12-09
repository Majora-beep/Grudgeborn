#include "gb/data.h"

#include <algorithm>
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
            else throw std::runtime_error(std::format("outfits.json: {}: unknown quest effect '{}'", o.key, effect));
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

    const json camps = readJson(folder / "camps.json");
    d.outlaws = camps.value("outlaws", std::vector<std::string>{});
    d.dwellers = camps.value("dwellers", std::vector<std::string>{});
    for (const auto& cj : camps.at("camps")) {
        Camp c;
        c.name = cj.at("name");
        c.hold = cj.value("hold", "");
        c.location = cj.value("location", "");
        c.form = cj.value("form", "");
        c.strongbox = cj.value("strongbox", "");
        c.proposed = cj.value("proposed", false);
        c.dark = cj.value("dark", "");
        if (cj.contains("gate")) {
            const auto& g = cj.at("gate");
            c.gateQuest = g.value("quest", "");
            c.gateForm = g.value("form", "");
            c.gateStage = g.value("stage", 0);
        }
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
