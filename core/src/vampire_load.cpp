// data/vampires.json -> VampireData.
#include "gb/vampire.h"

#include <fstream>
#include <nlohmann/json.hpp>
#include <stdexcept>

namespace gb {

using nlohmann::json;

std::string_view toString(FeedPlace p) {
    static constexpr std::string_view n[]{ "road", "inn", "farm", "home", "camp" };
    return p < FeedPlace::Count ? n[static_cast<int>(p)] : "?";
}
std::string_view toString(FeedOutcome o) {
    static constexpr std::string_view n[]{ "quiet", "infected", "embraced", "drained", "interrupted" };
    return o < FeedOutcome::Count ? n[static_cast<int>(o)] : "?";
}

VampireData loadVampireData(const std::filesystem::path& folder) {
    VampireData d;
    const auto file = folder / "vampires.json";
    std::ifstream in(file, std::ios::binary);
    if (!in) return d;
    json j;
    try {
        j = json::parse(in, nullptr, true, /*ignore_comments*/ true);
    } catch (const std::exception& e) {
        throw std::runtime_error(file.string() + ": " + e.what());
    }
    d.covens = j.value("covens", std::vector<std::string>{});
    d.thirstPerDay = j.value("thirstPerDay", std::map<std::string, float>{});
    d.lairFeed = j.value("lairFeed", std::map<std::string, float>{});
    d.hunters = j.value("hunters", std::vector<std::string>{});
    d.patron = j.value("patron", "");
    d.watch = j.value("watch", std::map<std::string, float>{});
    d.inns = j.value("inns", std::map<std::string, std::string>{});
    d.farms = j.value("farms", std::map<std::string, std::vector<std::string>>{});
    d.temples = j.value("temples", std::map<std::string, std::vector<std::string>>{});
    const json places = j.value("places", json::object());
    auto readPlaces = [&](const char* key, std::vector<HuntPlace>& out) {
        for (const auto& p : places.value(key, json::array()))
            out.push_back({ p.value("name", ""), p.value("hold", ""), p.value("town", ""), p.value("location", ""), p.value("form", "") });
    };
    readPlaces("farms", d.farmPlaces);
    readPlaces("homes", d.homePlaces);
    d.locationForms = places.value("locationForms", std::map<std::string, std::string>{});
    const json unnamed = j.value("unnamed", json::object());
    for (int p = 0; p < static_cast<int>(FeedPlace::Count); ++p)
        d.unnamed[p] = unnamed.value(std::string(toString(static_cast<FeedPlace>(p))), std::vector<std::string>{});
    d.vampireRaces = j.value("vampireRaces", std::map<std::string, std::string>{});
    d.corpses = j.value("corpses", std::map<std::string, std::vector<std::string>>{});
    d.vampireFaction = j.value("vampireFaction", "");
    d.covenFactions = j.value("covenFactions", std::map<std::string, std::string>{});
    d.invisibility = j.value("invisibility", "");
    d.disease = j.value("disease", "");
    d.drain = j.value("drain", "");
    d.cure = j.value("cure", "");
    d.feedIdles = j.value("feedIdles", std::vector<std::string>{});
    d.bedIdles = j.value("bedIdles", std::vector<std::string>{});
    d.homeKeywords = j.value("homeKeywords", std::vector<std::string>{});
    d.loaded = !d.covens.empty();
    return d;
}

}  // namespace gb
