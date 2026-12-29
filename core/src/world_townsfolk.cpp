// Townsfolk (gb/townsfolk.h, data/townsfolk.json, docs/DESIGN.md "Townsfolk"): more people in Skyrim's towns, each a
// sim person, and the day each of them keeps. Nothing here draws on the world's Rng: arrivals and schedules come from
// hashes of the world's seed, so the rest of the simulation runs the same with townsfolk on or off.
#include "gb/world.h"

#include "gb/calendar.h"

#include <unordered_map>
#include <algorithm>
#include <cmath>
#include <format>

namespace gb {
namespace {

std::uint64_t mix(std::uint64_t x) {
    x ^= x >> 30;
    x *= 0xbf58476d1ce4e5b9ULL;
    x ^= x >> 27;
    x *= 0x94d049bb133111ebULL;
    return x ^ (x >> 31);
}

bool hasTag(const TownSpot& s, const std::string& tag) { return std::ranges::find(s.tags, tag) != s.tags.end(); }

bool townHas(const TownDef& t, const std::string& tag) {
    return std::ranges::any_of(t.spots, [&](const TownSpot& s) { return hasTag(s, tag); });
}

}  // namespace

bool World::townsfolkOn() const { return settings_.townsfolk.enabled && data_.townsfolk.loaded; }

// A trade that fits the town and the person: no dockhands where there are no docks, serving girls are women, gentry and
// scholars only in the cities. Weighted by the table.
const TradeDef* World::pickTrade(const TownDef& t, bool female, std::uint64_t h) const {
    std::vector<const TradeDef*> fit;
    int total = 0;
    for (const auto& tr : data_.townsfolk.trades) {
        if (tr.weight <= 0 || (tr.female && !female) || (tr.male && female) || (tr.cities && !t.city)) continue;
        if (!tr.needs.empty() && !townHas(t, tr.needs)) continue;
        fit.push_back(&tr);
        total += tr.weight;
    }
    if (fit.empty()) return nullptr;
    int roll = static_cast<int>(h % static_cast<std::uint64_t>(total));
    for (const auto* tr : fit) {
        if (roll < tr->weight) return tr;
        roll -= tr->weight;
    }
    return fit.back();
}

Person& World::addTownsperson(const TownDef& t, std::uint64_t h, bool arriving) {
    const Race race = t.races[mix(h ^ 0x11ULL) % t.races.size()];
    const bool female = mix(h ^ 0x22ULL) % 2 == 0 && std::ranges::find(data_.townsfolk.menOnly, race) == data_.townsfolk.menOnly.end();
    const TradeDef* trade = pickTrade(t, female, mix(h ^ 0x33ULL));
    Person& p = createPerson(race, female, kNoOutfit, Tier::None, t.hold);
    p.lastSeenHold = t.hold;
    p.townlife.town = t.town;
    if (trade) {
        p.trade = trade->key;
        p.townlife.wanders = !trade->home;
        if (!trade->outfits.empty()) p.townlife.look = static_cast<std::uint8_t>(mix(h ^ 0x44ULL) % trade->outfits.size());
    }
    if (p.townlife.wanders) p.townlife.movesAt = now_ + static_cast<std::int64_t>(2 + mix(h ^ 0x55ULL) % 5) * kHoursPerDay;
    else p.homeHold = t.hold;
    if (arriving) {
        const int year = dateOf(now_).year;
        p.story.push_back({ year, p.townlife.wanders ? std::format("Came to {} on the road.", t.town)
                                                     : std::format("Moved to {} to find work.", t.town) });
    }
    ensureKit(p);
    return p;
}

std::vector<PersonId> World::townsfolkOf(const std::string& town) const {
    std::vector<PersonId> out;
    for (const auto& [id, p] : people_)
        if (p.townlife.town == town && p.active() && p.outfit == kNoOutfit) out.push_back(id);
    std::ranges::sort(out);
    return out;
}

// Each town keeps about `residents` times as many people as are out at once. The first day fills every town; after that
// a newcomer now and then takes the place of the dead, the jailed and those who joined an outfit. Wanderers and pilgrims
// move on every few days. Not in the years of history: the towns fill as the player arrives (genesis), or an old save's
// on its next day; history's churn (outfits recruiting them, towns refilling) would leave thousands of the gone behind.
void World::townsfolkDaily() {
    if (!townsfolkOn() || historyMode_) return;
    const auto& d = data_.townsfolk;
    const std::int64_t day = now_ / kHoursPerDay;
    for (PersonId id : sortedIds(people_)) {
        Person& p = people_.at(id);
        if (!p.townlife.wanders || !p.active() || p.outfit != kNoOutfit || now_ < p.townlife.movesAt || d.towns.size() < 2) continue;
        const std::uint64_t h = mix(seed_ ^ mix(0x7a1dULL + id) ^ static_cast<std::uint64_t>(day));
        const TownDef* next = &d.towns[h % d.towns.size()];
        if (next->town == p.townlife.town) next = &d.towns[(h + 1) % d.towns.size()];
        p.townlife.town = next->town;
        p.lastSeenHold = next->hold;
        p.townlife.movesAt = now_ + static_cast<std::int64_t>(2 + mix(h ^ 0x66ULL) % 5) * kHoursPerDay;
    }
    for (std::size_t i = 0; i < d.towns.size(); ++i) {
        const TownDef& t = d.towns[i];
        const int target = static_cast<int>(std::ceil(static_cast<float>(d.outAtOnce(t, settings_.townsfolk.density)) * d.residents));
        int have = static_cast<int>(townsfolkOf(t.town).size());
        const std::uint64_t h = mix(seed_ ^ mix(0x70c4ULL + i) ^ mix(static_cast<std::uint64_t>(day)));
        if (!townsSeeded_) {
            for (int k = 0; have < target; ++k, ++have) addTownsperson(t, mix(h ^ static_cast<std::uint64_t>(k)), false);
        } else if (have < target && h % 100 < 35) {
            addTownsperson(t, mix(h ^ 0x99ULL), true);
        }
    }
    townsSeeded_ = true;
    livesDaily();
    streetDaily();  // world_street.cpp
}

// Who is out in the town's streets this hour, and at which spot: at most as many as the town's density allows (the
// rest are indoors), picked fresh each hour.
std::vector<TownPresence> World::townsfolkOut(const std::string& town) const {
    std::vector<TownPresence> out;
    if (!townsfolkOn()) return out;
    const TownDef* t = data_.townsfolk.town(town);
    if (!t) return out;
    const std::int64_t day = now_ / kHoursPerDay;
    const int hour = static_cast<int>(now_ % kHoursPerDay);
    std::vector<std::pair<std::uint64_t, TownPresence>> cand;
    for (PersonId id : townsfolkOf(town)) {
        const Person& p = people_.at(id);
        auto stops = stopsFor(p, *t, day);
        // Someone waiting for the player to come back (an heirloom, word of a job) is out all day, not only in his own hours
        // (a player looked for his man all over Riverwood, 2026-12-28).
        if (!stops.empty() && hour >= 8 && hour < 22 && std::ranges::none_of(stops, [&](const TownStop& s) { return hour >= s.from && hour < s.to; }) && jobReturnsTo(id))
            stops = { { stops.front().spot, hour, hour + 1, Doing::Stroll } };
        for (const auto& s : stops) {
            if (hour < s.from || hour >= s.to) continue;
            if (jobKeeps(id)) break;  // held somewhere, or on the road with the player (world_notices.cpp)
            TownPresence tp;
            tp.person = id;
            tp.name = p.displayName();
            tp.race = p.race;
            tp.female = p.female;
            if (const TradeDef* tr = data_.townsfolk.trade(p.trade); tr && !tr->outfits.empty())
                tp.outfit = tr->outfits[p.townlife.look % tr->outfits.size()];
            if (std::string look = copyLook(id); !look.empty()) {  // dressed like whoever he looks up to
                tp.outfit = std::move(look);
                tp.copies = true;
            }
            tp.spot = s.spot;
            tp.door = t->spots[static_cast<std::size_t>(s.spot)].door;
            tp.doing = s.doing;
            const TradeDef* its = data_.townsfolk.trade(p.trade);
            const bool outdoors = s.doing == Doing::AskWork || s.doing == Doing::Errand || s.doing == Doing::Paid || s.doing == Doing::Fight || s.doing == Doing::Report || s.doing == Doing::Market || s.doing == Doing::Collect || s.doing == Doing::Mourn || (s.doing == Doing::Work && !(its && its->indoors));
            tp.inside = hasTag(t->spots[static_cast<std::size_t>(s.spot)], "inn") && !outdoors;
            tp.hold = t->hold;
            tp.gameRef = p.gameRef;
            cand.emplace_back(mix(seed_ ^ mix(0xb0bULL + id) ^ static_cast<std::uint64_t>(now_)), std::move(tp));
            break;
        }
    }
    // Who already stands in the street stays there; the rest by lot.
    const auto business = [this](const TownPresence& t) { return jobSeeks(t.person) || t.doing == Doing::AskWork || t.doing == Doing::Errand || t.doing == Doing::Paid || t.doing == Doing::Meet || t.doing == Doing::Collect || t.doing == Doing::Mourn || t.doing == Doing::Fight || t.doing == Doing::Report; };
    std::ranges::sort(cand, [&](const auto& a, const auto& b) {
        if ((a.second.gameRef != 0) != (b.second.gameRef != 0)) return a.second.gameRef != 0;
        if (business(a.second) != business(b.second)) return business(a.second);  // whoever has something to do with another
        return a.first < b.first;
    });
    auto cap = static_cast<std::size_t>(data_.townsfolk.outAtOnce(*t, settings_.townsfolk.density));
    const bool crowd = townStreet(town).crowd;  // a market day, a festival
    if (crowd) cap += cap / 2;
    // Never a knot of people at one door: the rest are indoors. Whoever is there to meet another is let through.
    const int most = data_.townsfolk.atOneDoor(*t, settings_.townsfolk.density, crowd);
    std::vector<int> at(t->spots.size(), 0);
    for (auto& [k, tp] : cand) {
        if (out.size() >= cap) break;
        if (!tp.inside && ++at[static_cast<std::size_t>(tp.spot)] > most && !business(tp)) continue;
        out.push_back(std::move(tp));
    }
    return out;
}

void World::townsfolkPlaced(PersonId id, std::uint32_t gameRef) {
    if (Person* p = person(id)) p->gameRef = gameRef;
}

std::string World::townsfolkFace(PersonId id, const std::vector<std::string>& faces) {
    Person* p = person(id);
    if (!p || faces.empty()) return {};
    if (!p->townlife.face.empty() && std::ranges::find(faces, p->townlife.face) != faces.end()) return p->townlife.face;
    // The one fewest wear: in his own town first, then anywhere. Between equals, by lot.
    std::unordered_map<std::string, int> worn;
    for (const auto& [other, q] : people_) {
        if (other == id || !q.alive || !q.townlife.resident() || q.townlife.face.empty() || q.race != p->race || q.female != p->female) continue;
        worn[q.townlife.face] += q.townlife.town == p->townlife.town ? 1000 : 1;
    }
    const auto wearers = [&](const std::string& f) { auto it = worn.find(f); return it == worn.end() ? 0 : it->second; };
    int least = wearers(faces.front());
    for (const auto& f : faces) least = std::min(least, wearers(f));
    std::vector<const std::string*> open;
    for (const auto& f : faces)
        if (wearers(f) == least) open.push_back(&f);
    return p->townlife.face = *open[mix(seed_ ^ mix(0xfaceULL + id)) % open.size()];
}

bool World::townsfolkGone(PersonId id) {
    Person* p = person(id);
    if (!p || !p->active() || p->outfit != kNoOutfit || !p->townlife.resident()) return false;
    p->gameRef = 0;  // indoors: placed afresh next time
    return true;
}

}  // namespace gb
