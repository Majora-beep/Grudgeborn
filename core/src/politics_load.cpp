// data/politics.json -> PoliticsData, and the names of the planned-event enums.
#include "gb/politics.h"

#include <cctype>
#include <fstream>
#include <nlohmann/json.hpp>
#include <stdexcept>

namespace gb {

using nlohmann::json;

namespace {
constexpr std::string_view kPoliticKeys[]{ "speech",     "courier_ambush", "shrine", "prisoner_wagon", "tax_collection", "execution",
                                           "bribe",      "sabotage",       "farm_burning", "brawl",    "insult",     "stall",          "chief_challenge",
                                           "outcast",    "poachers",       "song",   "skooma",         "gate_refused", "caravan_raid" };
static_assert(std::size(kPoliticKeys) == static_cast<std::size_t>(Politic::Count), "a key for every behaviour");

EventPlace placeOf(const json& j, PlaceKind kind, const std::string& town) {
    EventPlace p;
    p.kind = kind;
    p.name = j.value("name", "");
    p.hold = j.value("hold", "");
    p.town = j.value("town", town);
    p.location = j.value("location", "");
    p.form = j.value("form", "");
    return p;
}

PoliticPlace politicPlace(const json& j, PlaceKind kind, const std::string& town = {}) {
    PoliticPlace p;
    p.place = placeOf(j, kind, town);
    p.owner = j.value("owner", "");
    p.rivalOf = j.value("rivalOf", "");
    return p;
}

std::map<std::string, PoliticPlace> byTown(const json& j, PlaceKind kind) {
    std::map<std::string, PoliticPlace> out;
    if (!j.is_object()) return out;
    for (auto it = j.begin(); it != j.end(); ++it) out[it.key()] = politicPlace(it.value(), kind, it.key());
    return out;
}
}  // namespace

std::string_view toString(Politic p) { return p < Politic::Count ? kPoliticKeys[static_cast<int>(p)] : "?"; }

bool politicFromString(std::string_view key, Politic& out) {
    for (int i = 0; i < static_cast<int>(Politic::Count); ++i)
        if (kPoliticKeys[i] == key) {
            out = static_cast<Politic>(i);
            return true;
        }
    return false;
}

std::string_view toString(PlaceKind k) {
    static constexpr std::string_view n[]{ "road", "square", "inn", "market", "farm", "business", "shrine", "gate", "stronghold", "castle", "camp" };
    static_assert(std::size(n) == static_cast<std::size_t>(PlaceKind::Count));
    return k < PlaceKind::Count ? n[static_cast<int>(k)] : "?";
}

std::string_view toString(PlanState s) {
    static constexpr std::string_view n[]{ "planned", "live", "happened", "stopped", "fell through" };
    static_assert(std::size(n) == static_cast<std::size_t>(PlanState::Count));
    return s < PlanState::Count ? n[static_cast<int>(s)] : "?";
}

bool PoliticsRules::on(Politic p) const {
    if (!enabled) return false;
    // INI keys are the data keys in CamelCase: speech -> Speech, courier_ambush -> CourierAmbush.
    std::string key;
    bool up = true;
    for (char c : toString(p)) {
        if (c == '_') { up = true; continue; }
        key += up ? static_cast<char>(std::toupper(static_cast<unsigned char>(c))) : c;
        up = false;
    }
    auto it = off.find(key);
    return it == off.end() || !it->second;
}

PoliticsData loadPoliticsData(const std::filesystem::path& folder) {
    PoliticsData d;
    for (int i = 0; i < static_cast<int>(Politic::Count); ++i) d.defs[i].kind = static_cast<Politic>(i);
    const auto file = folder / "politics.json";
    std::ifstream in(file, std::ios::binary);
    if (!in) return d;
    json j;
    try {
        j = json::parse(in, nullptr, true, /*ignore_comments*/ true);
    } catch (const std::exception& e) {
        throw std::runtime_error(file.string() + ": " + e.what());
    }
    try {
        const json beh = j.value("behaviours", json::object());
        for (auto it = beh.begin(); it != beh.end(); ++it) {
            Politic kind;
            if (!politicFromString(it.key(), kind)) throw std::runtime_error("unknown behaviour \"" + it.key() + "\"");
            const json& b = it.value();
            PoliticDef& def = d.defs[static_cast<int>(kind)];
            def.present = true;
            def.outfits = b.value("outfits", std::vector<std::string>{});
            def.against = b.value("against", std::vector<std::string>{});
            def.holds = b.value("holds", std::vector<std::string>{});
            def.everyDays = b.value("everyDays", def.everyDays);
            if (const auto hours = b.value("hours", std::vector<int>{}); hours.size() == 2) {
                def.fromHour = hours[0];
                def.toHour = hours[1];
            }
            def.leadDays = b.value("leadDays", def.leadDays);
            const json party = b.value("party", json::object());
            def.officers = party.value("officers", def.officers);
            def.soldiers = party.value("soldiers", def.soldiers);
            def.unnamed = party.value("unnamed", def.unnamed);
            def.direction = b.value("direction", "");
            def.verb = b.value("verb", "");
            def.done = b.value("done", "");
            def.stopped = b.value("stopped", "");
            def.evidence = b.value("evidence", std::vector<std::string>{});
            def.evidenceStopped = b.value("evidenceStopped", std::vector<std::string>{});
            def.lines = b.value("lines", std::vector<std::string>{});
            def.rumour = b.value("rumour", "");
            def.pattern = b.value("pattern", "");
            def.text = b.value("text", "");
            def.evidenceDays = b.value("evidenceDays", def.evidenceDays);
        }
        const json places = j.value("places", json::object());
        d.squares = byTown(places.value("squares", json::object()), PlaceKind::Square);
        d.inns = byTown(places.value("inns", json::object()), PlaceKind::Inn);
        d.gates = byTown(places.value("gates", json::object()), PlaceKind::Gate);
        d.caravanCamps = byTown(places.value("caravanCamps", json::object()), PlaceKind::Camp);
        d.executions = byTown(places.value("executions", json::object()), PlaceKind::Square);
        d.strongholds = byTown(places.value("strongholds", json::object()), PlaceKind::Stronghold);
        for (auto& [key, p] : d.executions) p.place.town = places["executions"][key].value("town", "");  // keyed by outfit, not town
        for (auto& [key, p] : d.strongholds) p.place.town.clear();
        for (const auto& f : places.value("farms", json::array())) d.farms.push_back(politicPlace(f, PlaceKind::Farm));
        for (const auto& b : places.value("businesses", json::array())) d.businesses.push_back(politicPlace(b, PlaceKind::Business));
        d.roads = places.value("roads", std::map<std::string, std::vector<std::string>>{});
        d.shrineTowns = places.value("shrineTowns", std::map<std::string, std::vector<std::string>>{});
        d.watch = j.value("watch", std::map<std::string, float>{});
        d.sympathy = j.value("sympathy", std::map<std::string, std::string>{});
        d.peaceQuests = j.value("peace", std::vector<std::string>{});
        d.wartimeQuests = j.value("wartime", std::vector<std::string>{});
        d.bandits = j.value("bandits", std::vector<std::string>{});
        d.names = j.value("names", std::map<std::string, std::string>{});
        d.spawnAs = j.value("spawnAs", std::map<std::string, std::string>{});
        d.songTitles = j.value("songTitles", std::vector<std::string>{});
        d.songVerses = j.value("songVerses", std::vector<std::string>{});
        d.crowd = j.value("crowd", std::vector<std::string>{});
    } catch (const std::exception& e) {
        throw std::runtime_error(file.string() + ": " + e.what());
    }
    d.loaded = true;
    return d;
}

}  // namespace gb
