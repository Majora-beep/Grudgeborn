// data/kidnap.json -> KidnapData (docs/DESIGN.md "Kidnappings"). Optional: without the file there are no bandit lairs and
// no items to ask for; nemeses and outfits still take followers to their own camps and ask for gold.
#include "gb/kidnap.h"

#include <fstream>
#include <nlohmann/json.hpp>
#include <stdexcept>

namespace gb {

using nlohmann::json;

KidnapData loadKidnapData(const std::string& file) {
    KidnapData d;
    std::ifstream in(file, std::ios::binary);
    if (!in) return d;
    json j;
    try {
        j = json::parse(in, nullptr, true, /*ignore_comments*/ true);
    } catch (const std::exception& e) {
        throw std::runtime_error(file + ": " + e.what());
    }
    for (const auto& l : j.value("lairs", json::array())) {
        KidnapLair x;
        x.name = l.at("name").get<std::string>();
        x.hold = l.value("hold", "");
        x.location = l.value("location", "");
        x.form = l.value("form", "");
        if (x.location.empty() && x.form.empty()) throw std::runtime_error(file + ": lair " + x.name + " has neither location nor form");
        d.lairs.push_back(std::move(x));
    }
    for (const auto& i : j.value("items", json::array())) {
        KidnapItem x;
        x.form = i.at("form").get<std::string>();
        x.name = i.at("name").get<std::string>();
        x.count = std::max(1, i.value("count", 1));
        x.value = i.value("value", 0);
        x.outfits = i.value("outfits", std::vector<std::string>{});
        x.kinds = i.value("kinds", std::vector<std::string>{});
        d.items.push_back(std::move(x));
    }
    d.gangNames = j.value("gangNames", std::vector<std::string>{});
    d.banditFactions = j.value("banditFactions", std::vector<std::string>{});
    d.loaded = true;
    return d;
}

}  // namespace gb
