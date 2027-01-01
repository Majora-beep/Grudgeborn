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

// The effects the plugin knows how to carry out (plugin/src/people.cpp).
// "a;b" runs several at once; each must be known.
bool knownAction(const std::string& action) {
    static const std::vector<std::string> verbs{ "heal", "restore", "drain", "spell", "weather", "gold", "item", "spawn", "forget",
                                                 "unlock", "relock", "loot", "unloot", "learn", "allies", "ash", "romance", "size", "av", "rain" };
    std::size_t start = 0;
    for (auto at = action.find(';'); ; at = action.find(';', start)) {
        const std::string part = action.substr(start, at == std::string::npos ? std::string::npos : at - start);
        if (std::ranges::find(verbs, part.substr(0, part.find(':'))) == verbs.end()) return false;
        if (at == std::string::npos) return true;
        start = at + 1;
    }
}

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
    if (s == "power") return OutfitKind::Power;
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
    for (auto& [hold, xy] : world.value("holdMap", nlohmann::json::object()).items()) d.holdMap[hold] = { xy.at(0).get<float>(), xy.at(1).get<float>() };
    d.islandHolds = world.value("islandHolds", std::vector<std::string>{});
    d.princes = world.value("princes", std::vector<std::string>{});
    for (const auto& q : world.value("mainQuest", nlohmann::json::array())) d.mainQuest.push_back({ q.at(0).get<std::string>(), q.at(1).get<std::string>() });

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
        // Powers without "races" (Princes, Divines) have no mortal roster; everyone else defaults to Nords.
        const bool isPower = oj.value("kind", "") == "power";
        for (const auto& r : oj.value("races", isPower ? std::vector<std::string>{} : std::vector<std::string>{ "Nord" })) {
            auto race = raceFromString(r);
            if (!race) throw std::runtime_error("outfits.json: unknown race '" + r + "' in " + o.key);
            o.races.push_back(*race);
        }
        o.loreLeader = oj.value("loreLeader", "");
        o.loreLeaderBase = oj.value("loreLeaderBase", "");
        o.loreLeaderFamous = oj.value("loreLeaderFamous", false);
        o.loreLeaderFemale = oj.value("loreLeaderFemale", false);
        if (const auto rj = oj.find("loreLeaderRace"); rj != oj.end()) {
            o.loreLeaderRace = raceFromString(rj->get<std::string>());
            if (!o.loreLeaderRace) throw std::runtime_error(std::format("outfits.json: {}: unknown race of {}", o.key, o.loreLeader));
        }
        // The game's own officers: { name, rank (captain|lieutenant|soldier), role, race, female, ref "Plugin.esm:XXXXXX" }.
        for (const auto& lj : oj.value("loreRanks", json::array())) {
            LoreRank r;
            r.name = lj.at("name");
            const std::string rank = lj.value("rank", "captain");
            r.tier = rank == "captain" ? Tier::Captain : rank == "lieutenant" ? Tier::Lieutenant : rank == "soldier" ? Tier::Soldier : Tier::None;
            if (r.tier == Tier::None) throw std::runtime_error(std::format("outfits.json: {}: lore rank '{}' of {} is not captain, lieutenant or soldier", o.key, rank, r.name));
            r.role = lj.value("role", "");
            const auto race = raceFromString(lj.value("race", "Nord"));
            if (!race) throw std::runtime_error(std::format("outfits.json: {}: unknown race of {}", o.key, r.name));
            r.race = *race;
            r.female = lj.value("female", false);
            std::vector<std::string> refs;
            if (const auto rj = lj.find("ref"); rj != lj.end()) {
                if (rj->is_array()) refs = rj->get<std::vector<std::string>>();
                else refs.push_back(rj->get<std::string>());
            }
            for (const std::string& ref : refs) {
                const auto colon = ref.find(':');
                if (colon == std::string::npos) throw std::runtime_error(std::format("outfits.json: {}: ref of {} is not \"Plugin.esm:XXXXXX\"", o.key, r.name));
                r.refs.emplace_back(ref.substr(0, colon), static_cast<std::uint32_t>(std::stoul(ref.substr(colon + 1), nullptr, 16)));
            }
            if (r.name == o.loreLeader) throw std::runtime_error(std::format("outfits.json: {}: {} is the lore leader and a lore rank", o.key, r.name));
            o.loreRanks.push_back(std::move(r));
        }
        o.provokedOnly = oj.value("provokedOnly", false);
        o.neutral = oj.value("neutral", false);
        if (const auto rj = oj.find("remnant"); rj != oj.end())
            o.remnantRule = { rj->at("name").get<std::string>(), rj->at("holds").get<std::vector<std::string>>(), rj->at("winner").get<std::string>(),
                              rj->value("joined", ""), rj->value("text", "") };
        o.storyWar = oj.value("storyWar", "");
        o.storyLine = oj.value("storyLine", o.storyWar);
        o.nameHints = oj.value("nameHints", std::vector<std::string>{});
        o.island = oj.value("island", std::string{});
        o.abroad = oj.value("abroad", std::vector<std::string>{});
        if (const auto af = oj.find("abroadAfter"); af != oj.end()) {  // the exceptions wait on a game quest stage
            o.abroadQuest = af->at("quest").get<std::string>();
            o.abroadStage = af->at("stage").get<int>();
        }
        if (!o.island.empty() && std::ranges::any_of(o.holds, [&](const std::string& h) { return h != o.island; }))
            throw std::runtime_error(std::format("outfits.json: {} keeps to {} but holds ground off it", o.key, o.island));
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
            r.byPlayer = rj.value("byPlayer", true);
            r.successor = rj.value("successor", "");
            if (!r.successor.empty() && std::ranges::none_of(o.loreRanks, [&](const LoreRank& l) { return l.name == r.successor; }))
                throw std::runtime_error(std::format("outfits.json: {}: {} is to lead but is no lore rank of theirs", o.key, r.successor));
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
        o.deity = oj.value("deity", "");
        o.followers = oj.value("followers", std::vector<std::string>{});
        o.wakeText = oj.value("wakeText", "");
        if (oj.contains("omens")) {
            o.omensFavour = oj["omens"].value("favour", std::vector<std::string>{});
            o.omensWrath = oj["omens"].value("wrath", std::vector<std::string>{});
        }
        for (const auto& mj : oj.value("marks", nlohmann::json::array())) o.marks.push_back({ mj.at("at").get<float>(), mj.at("text").get<std::string>() });
        for (const auto& dj : oj.value("deeds", nlohmann::json::array())) {
            PowerDeed deed;
            deed.quest = dj.value("quest", "");
            deed.stage = dj.value("stage", 0);
            deed.orLater = dj.value("orLater", false);
            deed.killsOf = dj.value("kills", std::vector<std::string>{});
            deed.favour = dj.value("favour", 0.0f);
            deed.wakes = dj.value("wakes", true);
            deed.wakeAt = dj.value("wakeAt", 1);
            deed.text = dj.value("text", "");
            if (deed.quest.empty() == deed.killsOf.empty())
                throw std::runtime_error(std::format("outfits.json: {}: a deed needs either a quest or kills", o.key));
            o.deeds.push_back(std::move(deed));
        }
        o.deedCounts.assign(o.deeds.size(), 0);
        if (oj.contains("mortals")) {
            const auto& mj = oj["mortals"];
            for (const auto& r : mj.value("races", std::vector<std::string>{}))
                if (auto race = raceFromString(r)) o.mortals.races.push_back(*race);
                else throw std::runtime_error(std::format("outfits.json: {}: unknown race '{}' in mortals", o.key, r));
            for (const auto& t : mj.value("tempers", std::vector<std::string>{})) {
                bool found = false;
                for (int i = 0; i < static_cast<int>(Temper::Count); ++i)
                    if (toString(static_cast<Temper>(i)) == t) { o.mortals.tempers.push_back(static_cast<Temper>(i)); found = true; }
                if (!found) throw std::runtime_error(std::format("outfits.json: {}: unknown temper '{}'", o.key, t));
            }
            static const std::vector<std::pair<std::string, Quirk>> quirkNames{ { "Drunk", QDrunk }, { "Gambler", QGambler }, { "Braggart", QBraggart },
                { "Traitor", QTraitor }, { "Honest", QHonest }, { "Superstitious", QSuperstitious }, { "Sadist", QSadist }, { "Family", QFamily },
                { "SkoomaFiend", QSkoomaFiend } };
            for (const auto& q : mj.value("quirks", std::vector<std::string>{})) {
                auto it = std::ranges::find_if(quirkNames, [&](const auto& kv) { return kv.first == q; });
                if (it == quirkNames.end()) throw std::runtime_error(std::format("outfits.json: {}: unknown quirk '{}'", o.key, q));
                o.mortals.quirks |= it->second;
            }
            o.mortals.trades = mj.value("trades", std::vector<std::string>{});
            o.mortals.pious = mj.value("pious", false);
            o.mortals.sharp = mj.value("sharp", false);
            for (const auto& [kindName, delta] : mj.value("deeds", nlohmann::json::object()).items()) {
                bool found = false;
                for (int i = 0; i <= static_cast<int>(EventKind::Omen); ++i)
                    if (toString(static_cast<EventKind>(i)) == kindName) { o.mortals.deeds.push_back({ static_cast<EventKind>(i), delta.get<float>() }); found = true; }
                if (!found) throw std::runtime_error(std::format("outfits.json: {}: unknown deed '{}'", o.key, kindName));
            }
        }
        for (const auto& [name, entries] : oj.value("pools", nlohmann::json::object()).items()) {
            auto& pool = o.pools[name];
            for (const auto& e : entries) {
                PoolEffect fx{ e.value("action", ""), e.value("text", "") };
                if (!fx.action.empty() && !knownAction(fx.action))
                    throw std::runtime_error(std::format("outfits.json: {}: pool {}: unknown action '{}'", o.key, name, fx.action));
                pool.push_back(std::move(fx));
            }
            if (pool.empty()) throw std::runtime_error(std::format("outfits.json: {}: pool {} is empty", o.key, name));
        }
        auto checkPool = [&](const std::string& name) {
            if (!name.empty() && !o.pools.contains(name)) throw std::runtime_error(std::format("outfits.json: {}: no pool named '{}'", o.key, name));
            return name;
        };
        for (const auto& ij : oj.value("mortalInterventions", nlohmann::json::array())) {
            MortalIntervention mi;
            const std::string when = ij.at("when").get<std::string>();
            if (when == "spawn") mi.when = MortalIntervention::When::Spawn;
            else if (when == "lowHealth") mi.when = MortalIntervention::When::LowHealth;
            else if (when == "death") mi.when = MortalIntervention::When::Death;
            else throw std::runtime_error(std::format("outfits.json: {}: unknown mortal intervention trigger '{}'", o.key, when));
            mi.mood = ij.value("mood", 50.0f);
            mi.chance = ij.value("chance", 0.3f);
            mi.action = ij.value("action", "");
            mi.text = ij.value("text", "");
            mi.pool = checkPool(ij.value("pool", ""));
            o.mortalInterventions.push_back(std::move(mi));
        }
        for (const auto& cj : oj.value("curses", nlohmann::json::array())) {
            PowerCurse curse{ cj.value("action", ""), cj.value("text", ""), cj.value("backfire", "") };
            curse.pool = checkPool(cj.value("pool", ""));
            curse.backfires = cj.value("backfires", std::vector<std::string>{});
            if (curse.pool.empty() && !knownAction(curse.action))
                throw std::runtime_error(std::format("outfits.json: {}: unknown curse action '{}'", o.key, curse.action));
            o.curses.push_back(std::move(curse));
        }
        for (const auto& ij : oj.value("interventions", nlohmann::json::array())) {
            PowerIntervention iv;
            const std::string when = ij.at("when").get<std::string>();
            if (when == "lowHealth") iv.when = PowerIntervention::When::LowHealth;
            else if (when == "combat") iv.when = PowerIntervention::When::CombatStart;
            else if (when == "road") iv.when = PowerIntervention::When::Road;
            else if (when == "night") iv.when = PowerIntervention::When::Night;
            else if (when == "lockpick") iv.when = PowerIntervention::When::Lockpick;
            else if (when == "unlocked") iv.when = PowerIntervention::When::Unlocked;
            else if (when == "open") iv.when = PowerIntervention::When::Open;
            else if (when == "looted") iv.when = PowerIntervention::When::Looted;
            else if (when == "undead") iv.when = PowerIntervention::When::Undead;
            else if (when == "courting") iv.when = PowerIntervention::When::Courting;
            else throw std::runtime_error(std::format("outfits.json: {}: unknown intervention trigger '{}'", o.key, when));
            iv.mood = ij.value("mood", 30.0f);
            iv.chance = ij.value("chance", 0.2f);
            iv.action = ij.value("action", "");
            iv.pool = checkPool(ij.value("pool", ""));
            if (iv.pool.empty() && !knownAction(iv.action))
                throw std::runtime_error(std::format("outfits.json: {}: unknown intervention action '{}'", o.key, iv.action));
            iv.text = ij.value("text", "");
            o.interventions.push_back(std::move(iv));
        }
        o.wipeable = oj.value("wipeable", false);
        if (const auto wj = oj.find("wipe"); wj != oj.end()) {
            if (!o.wipeable) throw std::runtime_error(std::format("outfits.json: {}: \"wipe\" given but not \"wipeable\"", o.key));
            o.wipe = wipeRuleFrom(*wj, o.key);
        }
        o.agenda = agendaFrom(oj.value("agenda", "hold"));
        def.startMen = oj.value("men", 20);
        def.startMoney = oj.value("money", 500);
        def.backing = oj.value("backing", -1.0f);
        def.startSupplies = oj.value("supplies", 60);
        def.officers = oj.value("officers", 6);
        def.soldiers = oj.value("soldiers", 10);
        o.seatCaptains = std::max(1, def.officers / 3);
        o.seatLieutenants = std::max(0, def.officers - o.seatCaptains);
        o.namedSoldiers = def.soldiers;
        // A rank the game fills is the game's alone (user, 2026-12-17: no invented man beside Rikke or Galmar): its
        // seats are exactly the game's officers. Invented officers fill only the ranks the game leaves empty, below them.
        const auto lore = [&](Tier t) { return static_cast<int>(std::ranges::count(o.loreRanks, t, &LoreRank::tier)); };
        if (lore(Tier::Captain) > 0) o.seatCaptains = lore(Tier::Captain);
        if (lore(Tier::Lieutenant) > 0) o.seatLieutenants = lore(Tier::Lieutenant);
        o.namedSoldiers = std::max(o.namedSoldiers, lore(Tier::Soldier));
        for (const auto& other : d.outfits)  // saves find outfits by key: two with one key would swap people
            if (other.outfit.key == def.outfit.key) throw std::runtime_error(std::format("outfits.json: key '{}' is used twice", def.outfit.key));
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
        c.clears = cj.value("clears", true);
        c.dark = cj.value("dark", "");
        c.open = cj.value("open", false);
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
    using Strings = std::vector<std::string>;
    for (auto& [raceName, set] : names.items()) {
        if (raceName == "Common") {
            CommonNames& c = d.commonNames;
            c.epithets = set.value("epithets", Strings{});
            for (auto& [k, v] : set.value("temper", json::object()).items()) c.temper[k] = v.get<Strings>();
            for (auto& [k, v] : set.value("injuries", json::object()).items()) c.injuries[k] = v.get<Strings>();
            if (set.contains("generic")) {
                c.genericWords = set["generic"].value("words", Strings{});
                c.genericSharedBy = std::max(2, set["generic"].value("sharedBy", c.genericSharedBy));
            }
            continue;
        }
        auto race = raceFromString(raceName);
        if (!race) throw std::runtime_error("names.json: unknown race '" + raceName + "'");
        NameSet& ns = d.names[*race];
        ns.male = set.value("male", Strings{});
        ns.female = set.value("female", Strings{});
        ns.surnames = set.value("surnames", Strings{});
        ns.epithets = set.value("epithets", Strings{});
        ns.surnameChance = set.value("surnameChance", ns.surnames.empty() ? 0.0f : ns.surnameChance);
        ns.epithetChance = set.value("epithetChance", ns.epithetChance);
        if (set.contains("patronymic")) {
            const json& p = set["patronymic"];
            ns.patronymicChance = p.value("chance", 0.5f);
            ns.patronymicMale = p.value("male", "{f}");
            ns.patronymicFemale = p.value("female", "{f}");
        }
        if (set.contains("surnameFormat")) {
            ns.surnameMale = set["surnameFormat"].value("male", "{s}");
            ns.surnameFemale = set["surnameFormat"].value("female", "{s}");
        }
        if (set.contains("stems")) {
            ns.maleStems = set["stems"].value("male", Strings{});
            ns.femaleStems = set["stems"].value("female", Strings{});
        }
        if (set.contains("prefixes")) {
            static constexpr const char* ranks[3]{ "common", "officer", "leader" };
            for (int i = 0; i < 3; ++i) ns.prefixes[i] = set["prefixes"].value(ranks[i], Strings{});
        }
        ns.prefixChance = set.value("prefixChance", 0.0f);
        ns.suffixes = set.value("suffixes", Strings{});
        ns.suffixChance = set.value("suffixChance", 0.0f);
        if (set.contains("deeds")) {
            const json& dj = set["deeds"];
            ns.deedGo = dj.value("go", Strings{});
            ns.deedWhere = dj.value("where", Strings{});
            ns.deedDo = dj.value("do", Strings{});
            ns.deedWhat = dj.value("what", Strings{});
        }
        ns.deedChance = set.value("deedChance", 0.0f);
    }
    d.alliances = loadAllianceData(folder);
    d.night = loadNightData(folder);  // nightcrimes.json (night_load.cpp)
    d.defeat = loadDefeatData(folder / "defeat.json");
    d.renown = loadRenownData(folder / "renown.json");
    d.gear = loadGearData(folder / "gear.json");
    d.jobs = loadJobsData(folder);
    d.actions = loadActionData(folder);

    // Witnesses and investigations: optional (an older data folder has none; investigations then read wounds only).
    if (std::filesystem::exists(folder / "witness.json")) {
        const json wj = readJson(folder / "witness.json");
        d.witness.common = wj.value("common", std::vector<std::string>{});
        for (const auto& sj : wj.value("signatures", json::array())) {
            Signature s;
            s.forms = sj.value("forms", std::vector<std::string>{});
            s.keyword = sj.value("keyword", "");
            s.clue = sj.value("clue", "");
            if (sj.contains("on")) {
                const auto on = sj["on"].get<std::vector<std::string>>();
                auto has = [&](const char* w) { return std::ranges::find(on, w) != on.end(); };
                s.onWeapon = has("weapon");
                s.onArmour = has("armour");
                s.onPlanted = has("planted");
            }
            if (sj.contains("player")) {
                s.player = true;
                s.weight = sj["player"].get<float>();
            } else {
                s.outfit = sj.value("outfit", "");
                s.weight = sj.value("weight", 1.0f);
            }
            s.text = sj.value("text", "");
            if (s.forms.empty() && s.keyword.empty() && s.clue.empty()) throw std::runtime_error("witness.json: a signature with nothing to match");
            if (!s.player && s.outfit.empty()) throw std::runtime_error("witness.json: a signature that points at no one");
            d.witness.signatures.push_back(std::move(s));
        }
    }
    d.vampires = loadVampireData(folder);
    d.politics = loadPoliticsData(folder);
    d.raids = loadRaidData(folder);  // raids.json (raids_load.cpp)
    d.hunts = loadHuntsData(folder);
    d.townsfolk = loadTownsfolkData(folder);
    d.checkpoints = loadCheckpointData(folder);
    d.align = loadAlignData(folder / "alignment.json");
    {
        std::map<std::string, OutfitKind> kinds;
        for (const auto& def : d.outfits) kinds[def.outfit.key] = def.outfit.kind;
        d.recruit = loadRecruitData(folder / "recruitment.json", kinds);
    }
    d.membership = loadMembershipData(folder);
    d.story = loadStoryData((folder / "player_story.json").string());
    d.story.lore = loadLoreHistory((folder / "history.json").string());
    d.taunts = loadTauntData(folder / "taunts.json");
    d.carts = loadCartData(folder);  // world_carts.cpp
    d.minds = loadMindData(folder);  // world_minds.cpp
    d.titles = loadTitleData(folder);  // world_titles.cpp
    d.street = loadStreetData(folder);  // world_street.cpp
    d.alife = loadAlifeData(folder);  // alife_load.cpp: the road graph and the squad kinds
    d.kidnap = loadKidnapData((folder / "kidnap.json").string());
    return d;
}

}  // namespace gb
