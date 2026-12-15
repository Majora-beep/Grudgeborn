// Townsfolk (gb/townsfolk.h, data/townsfolk.json, docs/DESIGN.md "Townsfolk"): more people in Skyrim's towns, each a
// sim person, and the day each of them keeps. Nothing here draws on the world's Rng: arrivals and schedules come from
// hashes of the world's seed, so the rest of the simulation runs the same with townsfolk on or off.
#include "gb/world.h"

#include "gb/calendar.h"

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

constexpr int kDayStart = 7, kDayEnd = 20;   // the streets by day
constexpr int kNightFrom = 21, kNightTo = 24; // a few still about after dark (beggars, drunks, wanderers)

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
}

// A person's stops on one day: two to four by day, chosen by trade (most of them at the spots his trade goes to, the
// rest anywhere in town, never the same spot twice running), each an hour to three; one in seven days he keeps
// indoors (not the out-of-work, wanderers or beggars). Some trades keep one late stop after dark now and then.
std::vector<World::TownStop> World::stopsFor(const Person& p, const TownDef& t, std::int64_t day) const {
    std::vector<TownStop> out;
    const TradeDef* trade = data_.townsfolk.trade(p.trade);
    const std::uint64_t h = mix(seed_ ^ mix(0x5709ULL + p.id) ^ mix(static_cast<std::uint64_t>(day)));
    const bool restless = !trade || !trade->home || trade->night || p.trade == "out of work";
    const int n = static_cast<int>(t.spots.size());
    auto pick = [&](std::uint64_t k, int previous, const std::vector<std::string>* tags) {
        std::vector<int> fit;
        if (tags)
            for (std::size_t ti = 0; ti < tags->size() && fit.empty(); ++ti)  // the first of his tags this town has
                for (int s = 0; s < n; ++s)
                    if (s != previous && hasTag(t.spots[static_cast<std::size_t>(s)], (*tags)[ti])) fit.push_back(s);
        if (fit.empty())
            for (int s = 0; s < n; ++s)
                if (s != previous || n == 1) fit.push_back(s);
        return fit[mix(k) % fit.size()];
    };
    if (restless || h % 7 != 0) {
        const int stops = 2 + static_cast<int>(mix(h ^ 1) % 3);
        int hour = kDayStart + static_cast<int>(mix(h ^ 2) % 4);
        int previous = -1;
        for (int i = 0; i < stops && hour < kDayEnd; ++i) {
            const std::uint64_t k = mix(h ^ (0x100ULL + static_cast<std::uint64_t>(i)));
            // A third of his stops go anywhere in town; the rest by trade, his first tag most often.
            std::vector<std::string> tags;
            if (trade && !trade->tags.empty() && k % 3 != 0) {
                const std::size_t first = (k >> 8) % 4 == 0 && trade->tags.size() > 1 ? 1 + (k >> 12) % (trade->tags.size() - 1) : 0;
                tags.assign(trade->tags.begin() + static_cast<std::ptrdiff_t>(first), trade->tags.end());
            }
            const int spot = pick(k >> 16, previous, tags.empty() ? nullptr : &tags);
            const int len = 1 + static_cast<int>((k >> 24) % 3);
            out.push_back({ spot, hour, std::min(kDayEnd, hour + len) });
            previous = spot;
            hour += len;
        }
    }
    if (trade && trade->night && mix(h ^ 3) % 10 < 3) {
        static const std::vector<std::string> kNightTags{ "inn", "temple", "market" };
        const int from = kNightFrom + static_cast<int>(mix(h ^ 4) % 2);
        out.push_back({ pick(mix(h ^ 5), -1, &kNightTags), from, kNightTo });
    }
    return out;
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
        for (const auto& s : stopsFor(p, *t, day)) {
            if (hour < s.from || hour >= s.to) continue;
            TownPresence tp;
            tp.person = id;
            tp.name = p.displayName();
            tp.race = p.race;
            tp.female = p.female;
            if (const TradeDef* tr = data_.townsfolk.trade(p.trade); tr && !tr->outfits.empty())
                tp.outfit = tr->outfits[p.townlife.look % tr->outfits.size()];
            tp.spot = s.spot;
            tp.door = t->spots[static_cast<std::size_t>(s.spot)].door;
            tp.hold = t->hold;
            tp.gameRef = p.gameRef;
            cand.emplace_back(mix(seed_ ^ mix(0xb0bULL + id) ^ static_cast<std::uint64_t>(now_)), std::move(tp));
            break;
        }
    }
    // Who already stands in the street stays there; the rest by lot.
    std::ranges::sort(cand, [](const auto& a, const auto& b) {
        if ((a.second.gameRef != 0) != (b.second.gameRef != 0)) return a.second.gameRef != 0;
        return a.first < b.first;
    });
    const auto cap = static_cast<std::size_t>(data_.townsfolk.outAtOnce(*t, settings_.townsfolk.density));
    for (auto& [k, tp] : cand) {
        if (out.size() >= cap) break;
        out.push_back(std::move(tp));
    }
    return out;
}

void World::townsfolkPlaced(PersonId id, std::uint32_t gameRef) {
    if (Person* p = person(id)) p->gameRef = gameRef;
}

bool World::townsfolkGone(PersonId id) {
    Person* p = person(id);
    if (!p || !p->active() || p->outfit != kNoOutfit || !p->townlife.resident()) return false;
    p->gameRef = 0;  // indoors: placed afresh next time
    return true;
}

}  // namespace gb
