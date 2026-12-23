// Night crimes (gb/nightcrimes.h): what the shadier outfits do after dark, each as a planned event (gb/planned.h).
// The daily round plans them a few days ahead at real places; world_planned.cpp settles each when its window passes
// (or the game reports how it went live), and the handlers here decide what came of it and what was left behind.
// Gradual by design: an outfit strikes every week or two, and the towns answer (fear, doubled guards).
#include "gb/calendar.h"
#include "gb/world.h"
#include "rules_night.h"

#include <algorithm>
#include <format>
#include <nlohmann/json.hpp>

namespace gb {

using json = nlohmann::json;
namespace rn = rules::night;

namespace {

enum Unnamed { kTravellers = 0, kPoor = 1, kFarmhands = 2, kTownsfolk = 3 };

std::string subst(std::string s, std::string_view key, const std::string& value) {
    for (auto at = s.find(key); at != std::string::npos; at = s.find(key, at + value.size())) s.replace(at, key.size(), value);
    return s;
}

std::string cap(std::string s) {
    if (!s.empty()) s[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(s[0])));
    return s;
}

const char* his(bool female) { return female ? "her" : "his"; }

Spot placeSpot(const NightPlace& p, SpotKind kind) {
    Spot s;
    s.kind = kind;
    s.name = p.name;
    s.hold = p.hold;
    s.town = p.town;
    s.location = p.location;
    s.form = p.form;
    return s;
}

// Townsfolk and farm folk: no outfit, a family, or a peaceful guild (not soldiers, cultists or outlaws).
bool civilian(const World& w, const Person& p) {
    const Outfit* o = w.outfit(p.outfit);
    return !o || o->kind == OutfitKind::Family || (o->kind == OutfitKind::Guild && o->key != "companions");
}

bool ended(PlannedState s) { return s == PlannedState::Done || s == PlannedState::Foiled || s == PlannedState::Void; }

// "a|b" holds one of these Location editor IDs.
bool locationIn(const std::string& spec, const std::string& location) {
    std::size_t start = 0;
    while (start <= spec.size()) {
        const auto bar = spec.find('|', start);
        if (spec.substr(start, bar == std::string::npos ? std::string::npos : bar - start) == location) return true;
        if (bar == std::string::npos) break;
        start = bar + 1;
    }
    return false;
}

// What the menu and rumours say each behaviour is.
std::string_view behaviourWhat(std::string_view key) {
    if (key == "grave_robbing") return "dig up the fresh dead from the Halls of the Dead and the battlefields";
    if (key == "abduction") return "carry travellers and vampires off the roads to Fellglow Keep";
    if (key == "atronach") return "set conjured atronachs on travellers on the roads";
    if (key == "falmer_raid") return "come up out of the hives onto the outlying farms and drag people below";
    if (key == "namira_lure") return "lure Markarth's beggars and drunks away with the promise of a meal";
    if (key == "burglary") return "break into rich houses at night and fence the goods in Riften";
    if (key == "protection") return "collect protection money from shopkeepers, and smash the shops that won't pay";
    if (key == "assassination") return "answer the Black Sacrament with a knife in the night, or poison at a feast";
    if (key == "arrest") return "take Talos worshippers from their beds to Northwatch Keep";
    return "do their work at night";
}

bool hostileKind(std::string_view key) {
    return key == "grave_robbing" || key == "abduction" || key == "atronach" || key == "falmer_raid" || key == "assassination";
}

}  // namespace

// ---- setup -----------------------------------------------------------------------------------------------------------

// Everything the night crimes roll, and everything they set off (a death, a kidnapped man's kin, a commission), draws
// from their own stream: the world's own draws stay as they were, so a night crime changes what it touches and no more.
// Inside, rng_ is the night's stream; nested calls don't swap back.
void World::nightDraws(const std::function<void()>& f) {
    if (nightDrawing_) {
        f();
        return;
    }
    std::swap(rng_, nightRng_);
    nightDrawing_ = true;
    try {
        f();
    } catch (...) {
        nightDrawing_ = false;
        std::swap(rng_, nightRng_);
        throw;
    }
    nightDrawing_ = false;
    std::swap(rng_, nightRng_);
}

void World::registerNightCrimes() {
    nightRng_ = Rng(seed_ ^ 0x6e69676874ULL, 0x5851F42D4C957F2DULL);
    for (const auto& [key, b] : data_.night.behaviours) {
        PlannedHandler h;
        h.resolve = [this](PlannedEvent& e, const PlannedReport* r) { nightDraws([&] { resolveNight(e, r); }); };
        h.scene = [this](const PlannedEvent& e, PlannedScene& sc) {
            auto it = data_.night.behaviours.find(e.kind);
            if (it == data_.night.behaviours.end()) return;
            sc.steps = it->second.steps;
            sc.minutes = it->second.minutes;
            sc.hostile = hostileKind(e.kind);
            sc.text = subst(subst(it->second.text, "{target}", e.targetWho), "{place}", e.spot.name);
        };
        h.still = [this](const PlannedEvent& e) {
            const Outfit* o = outfit(e.outfit);
            if (!o || !o->present()) return false;
            if (e.contract) {
                auto c = std::ranges::find_if(contracts_, [&](const Contract& x) { return x.id == e.contract; });
                if (c == contracts_.end() || c->state != JobState::Active) return false;
            }
            if (e.target == kNoPerson) return true;
            const Person* t = person(e.target);
            if (!t) return false;
            if (e.kind == "grave_robbing") return !t->alive && !thralls_.contains(t->id);
            return t->active() && nightPrey(*t);
        };
        h.stageable = [this](const PlannedEvent& e) { return settings_.night.enabled && settings_.night.live && nightOn(e.kind); };
        h.hint = [this](const PlannedEvent& e) {
            auto it = data_.night.behaviours.find(e.kind);
            return it == data_.night.behaviours.end() ? std::string{} : subst(subst(it->second.hint, "{target}", e.targetWho), "{place}", e.spot.name);
        };
        addPlannedHandler(key, std::move(h));
    }
}

bool World::nightOn(const std::string& behaviour) const {
    const NightRules& r = settings_.night;
    if (!r.enabled || !data_.night.loaded || !data_.night.behaviours.contains(behaviour)) return false;
    if (behaviour == "grave_robbing") return r.graveRobbing;
    if (behaviour == "abduction") return r.abductions;
    if (behaviour == "atronach") return r.atronachs;
    if (behaviour == "falmer_raid") return r.falmer;
    if (behaviour == "namira_lure") return r.cannibals;
    if (behaviour == "burglary") return r.burglary;
    if (behaviour == "protection") return r.protection;
    if (behaviour == "assassination") return r.assassins;
    if (behaviour == "arrest") return r.justiciars;
    return true;
}

bool World::nightPrey(const Person& p) const {
    if (!p.active() || !p.civilized() || p.nemesis || untouchable(p) || shieldedFromSim(p)) return false;
    if (p.age(dateOf(now_).year) < 16) return false;  // children are never harmed
    if (thralls_.contains(p.id)) return false;
    if (const Outfit* o = outfit(p.outfit); o && (o->power() || o->leader == p.id)) return false;
    return true;
}

// ---- the daily round -------------------------------------------------------------------------------------------------

void World::nightDaily() {
    if (!settings_.night.enabled || !data_.night.loaded) return;
    nightDraws([&] { nightRound(); });
}

void World::nightRound() {
    for (auto it = nightFear_.begin(); it != nightFear_.end();) {
        it->second -= rn::kFearFade;
        it = it->second <= 0 ? nightFear_.erase(it) : std::next(it);
    }
    std::erase_if(nightAlarm_, [&](const auto& a) { return a.second <= now_; });
    if (historyMode_) return;  // the years before the player are coarse days: no one is out at night in them
    takenDaily();
    informantsDaily();
    linkContracts();
    for (const auto& [key, b] : data_.night.behaviours) {
        if (!nightOn(key)) continue;
        const Outfit* o = outfitByKey(b.outfit);
        if (!o || !o->present()) continue;
        if (!rng_.chance(b.perDay * settings_.night.rate)) continue;
        if (key == "assassination") {
            // The Black Sacrament: a desperate man with a grudge prays to the Night Mother. The Brotherhood takes the
            // contract like any other (world_jobs.cpp); linkContracts makes it a night's work.
            std::vector<std::pair<PersonId, PersonId>> pleas;
            for (PersonId id : sortedIds(people_)) {  // id order: a loaded world walks it the same (world.h)
                const auto& p = people_.at(id);
                if (!p.active() || !p.civilized() || p.outfit == o->id || p.stress < 0.5f || untouchable(p)) continue;
                for (const Bond& bd : p.bonds)
                    if (bd.kind == BondKind::Rival)
                        if (const Person* q = person(bd.other); q && q->outfit != o->id && nightPrey(*q)) pleas.emplace_back(id, q->id);
            }
            std::ranges::sort(pleas);
            if (!pleas.empty()) {
                const auto [client, victim] = pleas[static_cast<std::size_t>(rng_.range(0, static_cast<int>(pleas.size()) - 1))];
                commission(client, o->id, "contract", victim);
            }
            continue;
        }
        const auto waiting = std::ranges::count_if(planned_, [&](const PlannedEvent& e) { return e.kind == key && e.state == PlannedState::Planned; });
        if (waiting >= b.maxPlanned) continue;
        planNightNow(key, kNoPerson, -1);
    }
    linkContracts();  // a Sacrament answered today becomes tonight's (or tomorrow's) work
}

std::optional<PlannedId> World::planNight(const std::string& behaviour, PersonId target, int place) {
    std::optional<PlannedId> out;
    nightDraws([&] { out = planNightNow(behaviour, target, place); });
    return out;
}

std::optional<PlannedId> World::planNightNow(const std::string& behaviour, PersonId target, int place) {
    auto it = data_.night.behaviours.find(behaviour);
    if (it == data_.night.behaviours.end() || !nightOn(behaviour)) return std::nullopt;
    const NightBehaviour& b = it->second;
    if (behaviour == "grave_robbing") return planGraves(b, place);
    if (behaviour == "abduction") return planAbduction(b, target);
    if (behaviour == "atronach") return planAtronach(b);
    if (behaviour == "falmer_raid") return planFalmer(b, place);
    if (behaviour == "namira_lure") return planLure(b, target);
    if (behaviour == "burglary") return planBurglary(b, place);
    if (behaviour == "protection") return planProtection(b, place);
    if (behaviour == "arrest") return planArrest(b, target, kNoPerson);
    if (behaviour == "assassination") {
        Outfit* o = outfitByKey(b.outfit);
        const Person* t = person(target);
        if (!o || !o->present() || !t || !nightPrey(*t)) return std::nullopt;
        PlannedEvent e = nightEvent(b, *o, {});
        nightHome(*t, &e.spot);
        e.target = t->id;
        e.targetWho = t->displayName();
        e.targetFemale = t->female;
        e.targetRace = t->race;
        e.verb = std::format("kill {} in {} bed", t->displayName(), his(t->female));
        return planEvent(std::move(e)).id;
    }
    return std::nullopt;
}

// ---- planning ----------------------------------------------------------------------------------------------------------

PlannedEvent World::nightEvent(const NightBehaviour& b, Outfit& o, Spot spot) {
    PlannedEvent e;
    e.kind = b.key;
    e.outfit = o.id;
    e.spot = std::move(spot);
    const std::int64_t day = now_ - now_ % kHoursPerDay + std::int64_t{ rng_.range(b.leadMin, b.leadMax) } * kHoursPerDay;
    e.from = day + b.startHour;
    if (e.from <= now_) e.from += kHoursPerDay;
    e.until = e.from + b.hours;
    e.actors = nightCrew(o, b);
    e.unnamed = std::max(0, rng_.range(b.actorsMin, b.actorsMax) - static_cast<int>(e.actors.size()));
    return e;
}

std::vector<PersonId> World::nightCrew(const Outfit& o, const NightBehaviour& b) {
    std::vector<PersonId> pool;
    for (PersonId id : roster(o.id)) {
        const Person& p = people_.at(id);
        if (p.tier != Tier::Soldier && p.tier != Tier::Lieutenant) continue;
        if (untouchable(p) || shieldedFromSim(p) || p.nemesis || p.crippled) continue;
        const bool busy = std::ranges::any_of(planned_, [&](const PlannedEvent& e) {
            return (e.state == PlannedState::Planned || e.state == PlannedState::Live) && std::ranges::find(e.actors, id) != e.actors.end();
        });
        if (!busy) pool.push_back(id);
    }
    std::ranges::sort(pool);
    std::vector<PersonId> crew;
    const int want = std::min(static_cast<int>(pool.size()), rng_.range(0, b.actorsMax));
    for (int i = 0; i < want; ++i) {
        const std::size_t k = static_cast<std::size_t>(rng_.range(0, static_cast<int>(pool.size()) - 1));
        crew.push_back(pool[k]);
        pool.erase(pool.begin() + static_cast<std::ptrdiff_t>(k));
    }
    return crew;
}

std::string World::nightHome(const Person& p, Spot* spot) const {
    const std::string hold = !p.lastSeenHold.empty() ? p.lastSeenHold : p.homeHold;
    auto towns = data_.holdTowns.find(hold);
    const std::string town = towns != data_.holdTowns.end() && !towns->second.empty() ? towns->second.front() : std::string{};
    if (spot) {
        spot->kind = town.empty() ? SpotKind::Road : SpotKind::Home;
        spot->name = town.empty() ? std::format("{}'s camp in {}", p.first, holdTitle(hold)) : std::format("{}'s home in {}", p.first, town);
        spot->hold = hold;
        spot->town = town;
        spot->location.clear();
        spot->form.clear();
    }
    return town;
}

namespace {

// A dead man the player killed (the chronicle says so).
bool killedByPlayer(const std::vector<ChronicleEntry>& chronicle, PersonId id) {
    for (auto it = chronicle.rbegin(); it != chronicle.rend(); ++it)
        if (it->kind == EventKind::Killed && it->player && std::ranges::find(it->people, id) != it->people.end()) return true;
    return false;
}

}  // namespace

std::optional<PlannedId> World::planGraves(const NightBehaviour& b, int place) {
    Outfit* o = outfitByKey(b.outfit);
    const auto& halls = data_.night.halls;
    if (!o || !o->present() || halls.empty()) return std::nullopt;
    auto taken = [&](PersonId id) {
        return std::ranges::any_of(planned_, [&](const PlannedEvent& e) { return e.kind == b.key && e.target == id && (!ended(e.state) || (e.result & RRobbedGrave)); });
    };
    auto freshDead = [&](const std::string& hold) {
        std::vector<PersonId> out;
        for (PersonId id : sortedIds(people_)) {  // id order: a loaded world walks it the same (world.h)
            const auto& p = people_.at(id);
            if (!p.alive && p.civilized() && p.deathHour >= now_ - std::int64_t{ rn::kFreshDeadDays } * kHoursPerDay && p.lastSeenHold == hold &&
                !thralls_.contains(id) && !untouchable(p) && !taken(id))
                out.push_back(id);
        }
        std::ranges::sort(out);
        return out;
    };
    // A fresh battlefield in one of their holds (no names: the unburied).
    if (place < 0 && rng_.chance(0.25f)) {
        for (auto it = chronicle_.rbegin(); it != chronicle_.rend() && it->hour >= now_ - std::int64_t{ rn::kBattleDays } * kHoursPerDay; ++it) {
            if (it->kind != EventKind::Battle || it->hold.empty() || std::ranges::find(o->holds, it->hold) == o->holds.end()) continue;
            const Outfit* a = outfit(it->a);
            if (a && (a->kind == OutfitKind::Horde || a->kind == OutfitKind::Brood)) continue;  // the Falmer and dragons leave little to raise
            Spot s;
            s.kind = SpotKind::Field;
            s.hold = it->hold;
            s.name = std::format("the battlefield in {}", holdTitle(it->hold));
            PlannedEvent e = nightEvent(b, *o, std::move(s));
            e.targetWho = "the unburied dead";
            e.verb = std::format("raise the dead on {}", e.spot.name);
            return planEvent(std::move(e)).id;
        }
    }
    int pick = place;
    std::vector<PersonId> dead;
    if (pick < 0 || pick >= static_cast<int>(halls.size())) {
        std::vector<float> w;
        for (const auto& h : halls) w.push_back(0.2f + static_cast<float>(freshDead(h.hold).size()));
        pick = static_cast<int>(rng_.weighted(w));
    }
    const NightPlace& hall = halls[static_cast<std::size_t>(pick)];
    dead = freshDead(hall.hold);
    PlannedEvent e = nightEvent(b, *o, placeSpot(hall, SpotKind::Hall));
    if (!dead.empty()) {
        // The ones the player killed first: necromancers like a corpse with a grudge.
        std::vector<PersonId> mine;
        for (PersonId id : dead)
            if (killedByPlayer(chronicle_, id)) mine.push_back(id);
        const auto& from = mine.empty() ? dead : mine;
        const Person& t = people_.at(from[static_cast<std::size_t>(rng_.range(0, static_cast<int>(from.size()) - 1))]);
        e.target = t.id;
        e.targetWho = t.displayName();
        e.targetFemale = t.female;
        e.targetRace = t.race;
    } else {
        e.targetWho = "a fresh grave";
    }
    e.verb = std::format("dig up {} at {}", e.target != kNoPerson ? e.targetWho : std::string("the newest graves"), hall.name);
    return planEvent(std::move(e)).id;
}

std::optional<PlannedId> World::planAbduction(const NightBehaviour& b, PersonId target) {
    Outfit* o = outfitByKey(b.outfit);
    auto keep = data_.night.keeps.find(b.outfit);
    if (!o || !o->present() || o->holds.empty() || keep == data_.night.keeps.end()) return std::nullopt;
    const auto held = std::ranges::count_if(taken_, [&](const Taken& t) { return t.keep == b.outfit && t.fate == Taken::Fate::Held; });
    if (held >= rn::kMaxHeld) return std::nullopt;
    const Person* t = person(target);
    if (!t && rng_.chance(0.3f)) {
        // A vampire for the Caller's experiments: one of the covens' lesser blood.
        std::vector<PersonId> pool;
        for (PersonId id : sortedIds(people_)) {  // id order: a loaded world walks it the same (world.h)
            const auto& p = people_.at(id);
            const Outfit* po = outfit(p.outfit);
            if (po && (po->key == "vampires" || po->key == "volkihar") && (p.tier == Tier::Soldier || p.tier == Tier::Lieutenant) && nightPrey(p) &&
                std::ranges::find(o->holds, p.lastSeenHold) != o->holds.end())
                pool.push_back(id);
        }
        std::ranges::sort(pool);
        if (!pool.empty()) t = person(pool[static_cast<std::size_t>(rng_.range(0, static_cast<int>(pool.size()) - 1))]);
    }
    if (t && !nightPrey(*t)) return std::nullopt;
    Spot s;
    s.kind = SpotKind::Road;
    s.hold = t && !t->lastSeenHold.empty() && std::ranges::find(o->holds, t->lastSeenHold) != o->holds.end() ? t->lastSeenHold : rng_.pick(o->holds);
    s.name = std::format("the roads of {}", holdTitle(s.hold));
    PlannedEvent e = nightEvent(b, *o, std::move(s));
    if (t) {
        e.target = t->id;
        e.targetWho = t->displayName();
        e.targetFemale = t->female;
        e.targetRace = t->race;
    } else {
        const auto& names = data_.night.unnamed[kTravellers];
        e.targetWho = names.empty() ? "a traveller" : rng_.pick(names);
        e.targetFemale = rng_.chance(0.35f);
        static constexpr Race kRoad[]{ Race::Nord, Race::Nord, Race::Imperial, Race::Breton, Race::Redguard, Race::Dunmer, Race::Bosmer, Race::Khajiit };
        e.targetRace = kRoad[rng_.range(0, 7)];
    }
    e.verb = std::format("take {} off {} to {}", e.targetWho, e.spot.name, keep->second.name);
    return planEvent(std::move(e)).id;
}

std::optional<PlannedId> World::planAtronach(const NightBehaviour& b) {
    Outfit* o = outfitByKey(b.outfit);
    if (!o || !o->present() || o->holds.empty()) return std::nullopt;
    Spot s;
    s.kind = SpotKind::Road;
    s.hold = rng_.pick(o->holds);
    s.name = std::format("the roads of {}", holdTitle(s.hold));
    PlannedEvent e = nightEvent(b, *o, std::move(s));
    if (rng_.chance(0.25f)) {
        std::vector<PersonId> pool;
        for (PersonId id : sortedIds(people_)) {  // id order: a loaded world walks it the same (world.h)
            const auto& p = people_.at(id);
            if (civilian(*this, p) && p.lastSeenHold == e.spot.hold && nightPrey(p)) pool.push_back(id);
        }
        std::ranges::sort(pool);
        if (!pool.empty()) {
            const Person& t = people_.at(pool[static_cast<std::size_t>(rng_.range(0, static_cast<int>(pool.size()) - 1))]);
            e.target = t.id;
            e.targetWho = t.displayName();
            e.targetFemale = t.female;
            e.targetRace = t.race;
        }
    }
    if (e.target == kNoPerson) {
        const auto& names = data_.night.unnamed[kTravellers];
        e.targetWho = names.empty() ? "a traveller" : rng_.pick(names);
        e.targetFemale = rng_.chance(0.35f);
        e.targetRace = rng_.chance(0.6f) ? Race::Nord : Race::Imperial;
    }
    e.verb = std::format("set an atronach on travellers on {}", e.spot.name);
    return planEvent(std::move(e)).id;
}

std::optional<PlannedId> World::planFalmer(const NightBehaviour& b, int place) {
    Outfit* o = outfitByKey(b.outfit);
    const auto& farms = data_.night.farms;
    if (!o || !o->present() || farms.empty()) return std::nullopt;
    std::vector<int> open;
    for (int i = 0; i < static_cast<int>(farms.size()); ++i)
        if (campIndex(farms[static_cast<std::size_t>(i)].hive) >= 0 && std::ranges::find(o->holds, farms[static_cast<std::size_t>(i)].hold) != o->holds.end())
            open.push_back(i);
    if (place >= 0 && place < static_cast<int>(farms.size())) open = { place };
    if (open.empty()) return std::nullopt;
    const NightPlace& farm = farms[static_cast<std::size_t>(open[static_cast<std::size_t>(rng_.range(0, static_cast<int>(open.size()) - 1))])];
    PlannedEvent e = nightEvent(b, *o, placeSpot(farm, SpotKind::Farm));
    e.targetWho = "the farm folk";
    e.verb = std::format("come up at {} and drag the farm folk down to {}", farm.name, farm.hive);
    return planEvent(std::move(e)).id;
}

std::optional<PlannedId> World::planLure(const NightBehaviour& b, PersonId target) {
    Outfit* o = outfitByKey(b.outfit);
    auto inn = data_.night.inns.find("Markarth");
    if (!o || !o->present() || inn == data_.night.inns.end()) return std::nullopt;
    const Person* t = person(target);
    if (!t && rng_.chance(rn::kNamedBeggar)) {
        std::vector<PersonId> pool;
        for (PersonId id : sortedIds(people_)) {  // id order: a loaded world walks it the same (world.h)
            const auto& p = people_.at(id);
            if (p.lastSeenHold == "Reach" && civilian(*this, p) && (p.hasQuirk(QDrunk) || p.hasQuirk(QSkoomaFiend) || p.trade == "beggar") && nightPrey(p))
                pool.push_back(id);
        }
        std::ranges::sort(pool);
        if (!pool.empty()) t = person(pool[static_cast<std::size_t>(rng_.range(0, static_cast<int>(pool.size()) - 1))]);
    }
    if (t && (!nightPrey(*t) || t->outfit == o->id)) return std::nullopt;
    Spot s = placeSpot(inn->second, SpotKind::Inn);
    s.town = "Markarth";
    PlannedEvent e = nightEvent(b, *o, std::move(s));
    if (t) {
        e.target = t->id;
        e.targetWho = t->displayName();
        e.targetFemale = t->female;
        e.targetRace = t->race;
    } else {
        const auto& names = data_.night.unnamed[kPoor];
        e.targetWho = names.empty() ? "a beggar" : rng_.pick(names);
        e.targetFemale = e.targetWho.find("woman") != std::string::npos;
        e.targetRace = rng_.chance(0.7f) ? Race::Nord : Race::Breton;
    }
    e.verb = std::format("lure {} out of {} with the promise of a meal", e.targetWho, inn->second.name);
    return planEvent(std::move(e)).id;
}

std::optional<PlannedId> World::planBurglary(const NightBehaviour& b, int place) {
    Outfit* o = outfitByKey(b.outfit);
    const auto& homes = data_.night.homes;
    if (!o || !o->present() || homes.empty()) return std::nullopt;
    int pick = place;
    if (pick < 0 || pick >= static_cast<int>(homes.size())) {
        std::vector<float> w;
        for (const auto& h : homes) w.push_back(std::ranges::find(o->holds, h.hold) != o->holds.end() ? static_cast<float>(1 + h.wealth) : 0.0f);
        if (std::ranges::all_of(w, [](float x) { return x <= 0; })) return std::nullopt;
        pick = static_cast<int>(rng_.weighted(w));
    }
    const NightPlace& home = homes[static_cast<std::size_t>(pick)];
    PlannedEvent e = nightEvent(b, *o, placeSpot(home, SpotKind::Home));
    if (Outfit* owner = outfitByKey(home.owner)) e.against = owner->id;
    e.targetWho = home.name;
    e.verb = std::format("break into {} in {}", home.name, home.town);
    const PlannedId id = planEvent(std::move(e)).id;
    // Scouted first: a thieves' mark by the door, there from today until a few days after.
    const PlannedEvent& ev = *plannedEvent(id);
    Evidence mark;
    mark.event = id;
    mark.kind = EvidenceKind::Mark;
    mark.spot = ev.spot;
    mark.text = std::format("A small mark scratched by the door of {}: a thieves' sign, meaning this house is worth the trouble.", home.name);
    mark.until = ev.until + 3 * kHoursPerDay;
    leaveEvidence(std::move(mark));
    return id;
}

std::optional<PlannedId> World::planProtection(const NightBehaviour& b, int place) {
    Outfit* o = outfitByKey(b.outfit);
    const auto& shops = data_.night.shops;
    if (!o || !o->present() || shops.empty()) return std::nullopt;
    int pick = place;
    if (pick < 0 || pick >= static_cast<int>(shops.size())) {
        std::vector<float> w;
        for (const auto& s : shops) w.push_back(std::ranges::find(o->holds, s.hold) != o->holds.end() ? 1.0f : 0.0f);
        if (std::ranges::all_of(w, [](float x) { return x <= 0; })) return std::nullopt;
        pick = static_cast<int>(rng_.weighted(w));
    }
    const NightPlace& shop = shops[static_cast<std::size_t>(pick)];
    PlannedEvent e = nightEvent(b, *o, placeSpot(shop, SpotKind::Shop));
    e.targetWho = shop.name;
    e.verb = std::format("lean on {} in {} for protection money", shop.name, shop.town);
    return planEvent(std::move(e)).id;
}

std::optional<PlannedId> World::planArrest(const NightBehaviour& b, PersonId target, PersonId accuser) {
    Outfit* o = outfitByKey(b.outfit);
    if (!o || !o->present()) return std::nullopt;
    if (std::ranges::count_if(taken_, [&](const Taken& t) { return t.keep == b.outfit && t.fate == Taken::Fate::Held; }) >= rn::kMaxHeld) return std::nullopt;
    const Person* t = person(target);
    if (!t) {
        std::vector<PersonId> pool;
        for (PersonId id : sortedIds(people_)) {  // id order: a loaded world walks it the same (world.h)
            const auto& p = people_.at(id);
            if (p.faith == "Talos" && p.outfit != o->id && nightPrey(p) && !p.lastSeenHold.empty() && data_.holdTowns.contains(p.lastSeenHold))
                pool.push_back(id);
        }
        std::ranges::sort(pool);
        if (pool.empty()) return std::nullopt;
        t = person(pool[static_cast<std::size_t>(rng_.range(0, static_cast<int>(pool.size()) - 1))]);
    }
    if (!t || !nightPrey(*t) || t->outfit == o->id) return std::nullopt;
    if (std::ranges::any_of(planned_, [&](const PlannedEvent& e) { return e.kind == b.key && e.target == t->id && !ended(e.state); })) return std::nullopt;
    PlannedEvent e = nightEvent(b, *o, {});
    nightHome(*t, &e.spot);
    e.target = t->id;
    e.targetWho = t->displayName();
    e.targetFemale = t->female;
    e.targetRace = t->race;
    e.client = accuser;
    e.verb = std::format("take {} from {} bed for keeping Talos", t->displayName(), his(t->female));
    return planEvent(std::move(e)).id;
}

std::optional<PlannedId> World::planContract(JobRef job) {
    auto c = std::ranges::find_if(contracts_, [&](const Contract& x) { return x.id == job; });
    if (c == contracts_.end() || c->state != JobState::Active) return std::nullopt;
    const bool kill = c->type == "contract";
    const std::string key = kill ? "assassination" : "arrest";
    auto bit = data_.night.behaviours.find(key);
    Outfit* o = outfit(c->worker);
    const Person* t = person(c->targetPerson);
    if (bit == data_.night.behaviours.end() || !o || !t || !nightPrey(*t)) return std::nullopt;
    const NightBehaviour& b = bit->second;
    PlannedEvent e = nightEvent(b, *o, {});
    const std::string town = nightHome(*t, &e.spot);
    e.target = t->id;
    e.targetWho = t->displayName();
    e.targetFemale = t->female;
    e.targetRace = t->race;
    e.client = c->client;
    e.contract = c->id;
    const bool married = std::ranges::any_of(t->bonds, [](const Bond& bd) { return bd.kind == BondKind::Spouse; });
    if (kill && !town.empty() && (t->tier == Tier::Captain || t->tier == Tier::Lieutenant || married) && rng_.chance(rn::kFeastChance)) {
        e.spot.kind = SpotKind::Town;
        e.spot.name = std::format("a feast in {}", town);
        e.from = e.from - e.from % kHoursPerDay + 19;  // the feast is in the evening
        e.until = e.from + 4;
        e.verb = std::format("poison {} at a feast in {}", t->displayName(), town);
    } else {
        e.verb = kill ? std::format("kill {} in {} bed", t->displayName(), his(t->female)) : std::format("take {} to Northwatch Keep", t->displayName());
    }
    const PlannedEvent& planned = planEvent(std::move(e));
    c->due = std::max(c->due, planned.until + kHoursPerDay);  // the job waits on the night
    return planned.id;
}

void World::linkContracts() {
    if (historyMode_) return;
    for (std::size_t i = 0; i < contracts_.size(); ++i) {
        const Contract& c = contracts_[i];
        if (c.state != JobState::Active || c.againstPlayer || c.targetPerson == kNoPerson) continue;
        const Outfit* w = outfit(c.worker);
        if (!w) continue;
        const bool sacrament = c.type == "contract" && w->key == "darkbrotherhood" && nightOn("assassination");
        const bool warrant = c.type == "talos_purge" && w->key == "thalmor" && nightOn("arrest");
        if (!sacrament && !warrant) continue;
        if (std::ranges::any_of(planned_, [&](const PlannedEvent& e) { return e.contract == c.id; })) continue;
        planContract(c.id);
    }
}

// ---- the odds and the towns -------------------------------------------------------------------------------------------

float World::nightOdds(const NightBehaviour& b, const PlannedEvent& e) const {
    float s = b.success;
    auto g = data_.night.guard.find(e.spot.hold);
    const float guard = g != data_.night.guard.end() ? g->second : rn::kGuardDefault;
    s -= guard * rn::kWatchWeight * (e.spot.town.empty() ? 0.5f : 1.0f);
    const std::string& key = e.spot.town.empty() ? e.spot.hold : e.spot.town;
    if (auto a = nightAlarm_.find(key); a != nightAlarm_.end() && a->second > now_) s -= rn::kAlarmWatch;
    if (e.kind == "burglary" && std::ranges::any_of(evidence_, [&](const Evidence& ev) { return ev.event == e.id && ev.kind == EvidenceKind::Mark; }))
        s += rn::kMarkedSuccess;
    return std::clamp(s, 0.05f, 0.95f);
}

void World::nightFrighten(const std::string& place, float by) {
    if (place.empty()) return;
    float& f = nightFear_[place];
    f = std::min(1.0f, f + by);
    if (f < rn::kAlarmAt || nightAlarm_.contains(place)) return;
    nightAlarm_[place] = now_ + std::int64_t{ rn::kAlarmDays } * kHoursPerDay;
    bool town = false;
    std::string hold = place;
    for (const auto& [h, towns] : data_.holdTowns)
        if (std::ranges::find(towns, place) != towns.end()) {
            town = true;
            hold = h;
        }
    Evidence ev;
    ev.kind = EvidenceKind::Guards;
    ev.spot.kind = town ? SpotKind::Town : SpotKind::Road;
    ev.spot.name = town ? place : std::format("the roads of {}", holdTitle(place));
    ev.spot.town = town ? place : std::string{};
    ev.spot.hold = hold;
    ev.text = town ? std::format("The guards of {} stand doubled at the doors after dark, and folk bar their shutters.", place)
                   : std::format("Farmers in {} sit up with lanterns and pitchforks; nobody walks the roads after dark.", holdTitle(place));
    ev.until = now_ + std::int64_t{ rn::kAlarmDays } * kHoursPerDay;
    leaveEvidence(std::move(ev));
}

float World::nightFear(const std::string& town) const {
    auto it = nightFear_.find(town);
    return it == nightFear_.end() ? 0.0f : it->second;
}

// ---- resolving ----------------------------------------------------------------------------------------------------------

void World::resolveNight(PlannedEvent& e, const PlannedReport* r) {
    auto bit = data_.night.behaviours.find(e.kind);
    Outfit* o = outfit(e.outfit);
    if (bit == data_.night.behaviours.end() || !o) {
        e.state = PlannedState::Void;
        return;
    }
    const NightBehaviour& b = bit->second;
    const std::string& hold = e.spot.hold;
    const std::string town = e.spot.town;
    const std::string fearAt = town.empty() ? hold : town;
    auto leave = [&](EvidenceKind kind, std::string text, int days = 4, Spot where = {}) {
        Evidence ev;
        ev.event = e.id;
        ev.kind = kind;
        ev.spot = where.name.empty() ? e.spot : std::move(where);
        ev.text = std::move(text);
        ev.person = e.target;
        ev.race = e.targetRace;
        ev.female = e.targetFemale;
        if (const Person* t = person(e.target)) ev.gameBase = t->gameBase;
        ev.until = now_ + std::int64_t{ days } * kHoursPerDay;
        leaveEvidence(std::move(ev));
    };

    // Live: the game says how it went. Missed (or the player walked off before the end): the odds.
    bool success = false;
    bool stopped = false;
    if (r && !r->playerLeft) {
        success = r->completed && !r->interrupted;
        stopped = r->interrupted;
        int namedDead = 0;
        for (PersonId a : e.actors)
            if (const Person* p = person(a); p && !p->alive) ++namedDead;
        o->men = std::max(0, o->men - std::max(0, r->actorsKilled - namedDead));
        if (stopped) e.foiledByPlayer = r->byPlayer;
    } else {
        success = rng_.chance(nightOdds(b, e));
    }
    if (r && r->targetDead) success = success || e.kind == "assassination" || e.kind == "atronach";

    // A crewman caught or killed when it goes wrong.
    auto caught = [&](const std::string& doing) {
        e.result |= RCaught;
        std::vector<PersonId> free;
        for (PersonId a : e.actors)
            if (const Person* p = person(a); p && p->active() && !shieldedFromSim(*p)) free.push_back(a);
        if (!free.empty()) {
            Person& p = people_.at(free[static_cast<std::size_t>(rng_.range(0, static_cast<int>(free.size()) - 1))]);
            p.jailed = true;
            log(EventKind::Jailed, std::format("{} of {} was caught {} and thrown in the cells.", p.displayName(), o->name, doing), { p.id }, o->id, kNoOutfit, hold);
        } else {
            o->men = std::max(0, o->men - 1);
        }
    };

    const std::string who = e.targetWho;
    Person* t = person(e.target);

    if (e.kind == "grave_robbing") {
        if (!success) {
            e.state = PlannedState::Foiled;
            if (!stopped && rng_.chance(rn::kCaughtAtGrave)) caught(std::format("digging at {}", e.spot.name));
            e.outcome = stopped ? std::format("Stopped at {} before a grave was opened.", e.spot.name) : std::format("Driven off from {}.", e.spot.name);
            return;
        }
        e.result |= RRobbedGrave;
        if (e.spot.kind == SpotKind::Field) {
            leave(EvidenceKind::OpenGrave, std::format("On {} the dead have been dragged from where they fell; drag marks lead away from the field, and the grass is scorched in a circle.", e.spot.name), 6);
            e.outcome = std::format("The necromancers carried off the dead from {}.", e.spot.name);
            log(EventKind::History, std::format("The dead on {} were gone by morning; necromancers had been at them.", e.spot.name), {}, o->id, kNoOutfit, hold);
        } else {
            leave(EvidenceKind::OpenGrave, t ? std::format("The grave of {} at {} lies open, dug from above; the body is gone.", who, e.spot.name)
                                              : std::format("A fresh grave at {} lies open, dug from above; the body is gone.", e.spot.name), 6);
            e.outcome = std::format("{} was dug up at {}.", t ? who : std::string("A fresh grave"), e.spot.name);
            log(EventKind::History, std::format("{} was found dug open at {}, the body gone.", t ? std::format("The grave of {}", who) : std::string("A fresh grave"), e.spot.name),
                t ? std::vector<PersonId>{ t->id } : std::vector<PersonId>{}, o->id, kNoOutfit, hold);
            nightFrighten(fearAt, rn::kFearGrave);
        }
        if (t && !t->alive && !t->headless && settings_.night.thralls) {
            const bool playerKill = t->nemesis || killedByPlayer(chronicle_, t->id);
            const bool leads = std::ranges::any_of(outfits_, [&](const Outfit& x) { return x.leader == t->id; });
            if (!leads && !untouchable(*t) && rng_.chance(playerKill ? rn::kRaiseKilledByPlayer : rn::kRaiseOther)) {
                const PersonId master = !e.actors.empty() ? e.actors.front() : o->leader;
                raiseThrall(*t, master, e.spot.name);
                e.result |= RRaised;
            }
        }
        return;
    }

    if (e.kind == "abduction") {
        if (!success) {
            e.state = PlannedState::Foiled;
            e.outcome = stopped ? std::format("The warlocks were stopped on {}; {} got away.", e.spot.name, who) : std::format("{} got away from the warlocks on {}.", cap(who), e.spot.name);
            return;
        }
        e.result |= RTaken;
        takeTo(e, b.outfit);
        leave(EvidenceKind::Missing, std::format("An abandoned pack lies in the road, the stones scorched black around it; {} was taken here.", who), 5);
        e.outcome = std::format("{} was carried off {} to {}.", cap(who), e.spot.name, data_.night.keeps.at(b.outfit).name);
        nightFrighten(hold, rn::kFearTaken);
        return;
    }

    if (e.kind == "atronach") {
        if (!success) {
            e.state = PlannedState::Foiled;
            e.outcome = std::format("A conjurer's atronach on {} found no one.", e.spot.name);
            return;
        }
        const bool dies = (r && r->targetDead) || rng_.chance(0.6f);
        if (t) {
            t->memories.push_back({ now_, dies ? "burned by a conjured atronach on the road" : "survived a conjured atronach on the road", 2.0f });
            if (dies) recordDeath(t->id, false, hold);
        }
        e.result |= dies ? RKilled : RHurt;
        leave(EvidenceKind::Scorch, std::format("A ring of scorched, frozen or shattered ground on {}: something was conjured here.", e.spot.name), 5);
        if (dies) leave(EvidenceKind::Body, std::format("{} lies dead by the road, burned and broken.", cap(who)), 3);
        if (!t || !dies) log(EventKind::History, std::format("{} was {} by a conjured atronach on {}.", cap(who), dies ? "killed" : "hurt", e.spot.name), {}, o->id, kNoOutfit, hold);
        e.outcome = std::format("{} was {} by an atronach on {}.", cap(who), dies ? "killed" : "hurt", e.spot.name);
        nightFrighten(hold, dies ? rn::kFearKilled : rn::kFearRobbed);
        return;
    }

    if (e.kind == "falmer_raid") {
        auto farm = std::ranges::find_if(data_.night.farms, [&](const NightPlace& f) { return f.name == e.spot.name; });
        const int ci = farm != data_.night.farms.end() ? campIndex(farm->hive) : -1;
        Outfit* defender = nullptr;
        for (auto& x : outfits_)
            if (x.present() && x.kind == OutfitKind::Army && x.holds.size() == 1 && x.holds[0] == hold) { defender = &x; break; }
        if (!success) {
            e.state = PlannedState::Foiled;
            o->men = std::max(0, o->men - rng_.range(1, 2));
            e.outcome = std::format("The Falmer came up at {} but were driven back into the dark.", e.spot.name);
            log(EventKind::History, std::format("Falmer came up at {} in the night and were driven back below.", e.spot.name), {}, o->id, defender ? defender->id : kNoOutfit, hold);
            return;
        }
        std::vector<PersonId> dragged, fallen;
        const int n = rng_.range(1, rn::kDraggedMax);
        for (int i = 0; i < n && ci >= 0; ++i) {
            const Camp& camp = camps_[static_cast<std::size_t>(ci)];
            if (std::ranges::count_if(hiveCaptives_, [&](const HiveCaptive& h) { return h.location == camp.location; }) >= 4) break;  // the pens are full
            Person* v = nullptr;
            if (rng_.chance(0.4f)) {
                std::vector<PersonId> pool;
                for (PersonId id : sortedIds(people_)) {  // id order: a loaded world walks it the same (world.h)
                    const auto& p = people_.at(id);
                    if (p.lastSeenHold == hold && civilian(*this, p) && nightPrey(p) && std::ranges::find(dragged, id) == dragged.end()) pool.push_back(id);
                }
                std::ranges::sort(pool);
                if (!pool.empty()) v = person(pool[static_cast<std::size_t>(rng_.range(0, static_cast<int>(pool.size()) - 1))]);
            }
            if (!v) {
                static constexpr Race kFarm[]{ Race::Nord, Race::Nord, Race::Nord, Race::Imperial, Race::Breton, Race::Dunmer, Race::Argonian };
                v = &createPerson(kFarm[rng_.range(0, 6)], rng_.chance(0.45f), kNoOutfit, Tier::None, hold);
                v->trade = "farmhand";
                v->birthYear = std::min(v->birthYear, dateOf(now_).year - 18);  // a farmhand, never a child
            }
            v->captive = true;
            v->lastSeenHold = hold;
            v->memories.push_back({ now_, std::format("dragged below from {} by the Falmer", e.spot.name), 3.0f });
            hiveCaptives_.push_back({ v->id, o->id, camp.name, camp.location, now_ });
            dragged.push_back(v->id);
        }
        if (defender && rng_.chance(rn::kFarmGuardLoss)) killMembers(defender->id, 1, nullptr, &fallen);
        e.result |= dragged.empty() ? RHurt : RTaken;
        const std::string hive = farm != data_.night.farms.end() ? farm->hive : std::string("the dark");
        std::vector<PersonId> named = dragged;
        named.insert(named.end(), fallen.begin(), fallen.end());
        log(EventKind::Battle, std::format("Falmer crept out of the dark at {} and dragged {} below to {}.", e.spot.name, dragged.size() == 1 ? std::string("one of the farm folk") : std::format("{} of the farm folk", dragged.size()), hive),
            named, o->id, defender ? defender->id : kNoOutfit, hold);
        leave(EvidenceKind::Tunnel, std::format("A hole has been dug up from below near {}; chaurus chitin in the dirt, the livestock torn apart, drag marks leading down.", e.spot.name), 6);
        leave(EvidenceKind::Missing, std::format("Beds left empty at {}; the survivors talk of white shapes in the dark.", e.spot.name), 6);
        e.outcome = std::format("The Falmer took {} from {} down to {}.", dragged.empty() ? std::string("livestock") : std::format("{} people", dragged.size()), e.spot.name, hive);
        nightFrighten(hold, rn::kFearTaken);
        return;
    }

    if (e.kind == "namira_lure") {
        if (!success) {
            e.state = PlannedState::Foiled;
            e.outcome = std::format("{} turned down a stranger's offer of a meal at {}.", cap(who), e.spot.name);
            return;
        }
        e.result |= RTaken;
        takeTo(e, b.outfit);
        // The trail: the inn, the Hall of the Dead, the cave.
        {
            Evidence ev;
            ev.event = e.id;
            ev.kind = EvidenceKind::Trail;
            ev.spot = e.spot;
            ev.text = std::format("At {} they say {} left last night with a well-dressed stranger who promised a hot meal, and hasn't been seen since.", e.spot.name, who);
            ev.person = e.target;
            ev.step = 1;
            ev.until = now_ + std::int64_t{ rn::kTrailDays } * kHoursPerDay;
            leaveEvidence(std::move(ev));
        }
        if (auto hall = std::ranges::find_if(data_.night.halls, [](const NightPlace& h) { return h.town == "Markarth"; }); hall != data_.night.halls.end()) {
            Evidence ev;
            ev.event = e.id;
            ev.kind = EvidenceKind::Trail;
            ev.spot = placeSpot(*hall, SpotKind::Hall);
            ev.text = "The priest of the Hall of the Dead mutters about well-fed strangers who ask too many questions about the dead, and come and go after dark.";
            ev.step = 2;
            ev.until = now_ + std::int64_t{ rn::kTrailDays } * kHoursPerDay;
            leaveEvidence(std::move(ev));
        }
        if (auto keep = data_.night.keeps.find(b.outfit); keep != data_.night.keeps.end()) {
            Evidence ev;
            ev.event = e.id;
            ev.kind = EvidenceKind::Trail;
            ev.spot = placeSpot(keep->second, SpotKind::Keep);
            ev.text = std::format("Torn rags at the mouth of {}, and bones gnawed clean: someone brought {} here.", keep->second.name, who);
            ev.step = 3;
            ev.until = now_ + std::int64_t{ rn::kTrailDays } * kHoursPerDay;
            leaveEvidence(std::move(ev));
        }
        log(EventKind::History, std::format("{} has not been seen since leaving {} with a stranger.", cap(who), e.spot.name), t ? std::vector<PersonId>{ t->id } : std::vector<PersonId>{}, o->id,
            kNoOutfit, hold);
        e.outcome = std::format("{} was lured away from {}.", cap(who), e.spot.name);
        nightFrighten(fearAt, rn::kFearTaken);
        return;
    }

    if (e.kind == "burglary") {
        auto home = std::ranges::find_if(data_.night.homes, [&](const NightPlace& h) { return h.name == e.spot.name; });
        const int wealth = home != data_.night.homes.end() ? home->wealth : 1;
        if (!success) {
            e.state = PlannedState::Foiled;
            if (stopped || rng_.chance(0.5f)) caught(std::format("breaking into {}", e.spot.name));
            e.outcome = std::format("A break-in at {} went wrong.", e.spot.name);
            return;
        }
        int loot = wealth * rng_.range(120, 320);
        if (Outfit* owner = outfit(e.against)) {
            loot = std::min(loot, std::max(owner->money, 60));
            owner->money = std::max(0, owner->money - loot);
        }
        e.loot = loot;
        e.result |= RStolen;
        o->money += static_cast<int>(static_cast<float>(loot) * rn::kFenceShare);
        leave(EvidenceKind::Burgled, std::format("The lock on {} was picked in the night: drawers turned out, the silver gone, not a window broken.", e.spot.name), 5);
        log(EventKind::History, std::format("{} in {} was burgled in the night; the goods will turn up with a fence in Riften.", cap(e.spot.name), town), {}, o->id, e.against, hold);
        e.outcome = std::format("{} was burgled; about {} septims' worth went to Riften.", cap(e.spot.name), loot);
        nightFrighten(fearAt, rn::kFearRobbed);
        return;
    }

    if (e.kind == "protection") {
        const bool pays = success && rng_.chance(rn::kPaysUp);
        if (pays) {
            e.loot = rng_.range(rn::kProtectionMin, rn::kProtectionMax);
            o->money += e.loot;
            e.result |= RPaid;
            leave(EvidenceKind::Fear, std::format("The keeper of {} is jumpy, and talks of 'friends from Riften' who look after the place.", e.spot.name), 4);
            e.outcome = std::format("{} paid the Guild {} septims.", cap(e.spot.name), e.loot);
        } else if (!stopped) {
            e.result |= RSmashed;
            leave(EvidenceKind::Burgled, std::format("{} has been smashed up in the night: shelves broken, stock spilled across the floor.", cap(e.spot.name)), 4);
            log(EventKind::History, std::format("{} in {} was smashed up in the night for not paying.", cap(e.spot.name), town), {}, o->id, kNoOutfit, hold);
            e.outcome = std::format("{} wouldn't pay, and was smashed up.", cap(e.spot.name));
            nightFrighten(fearAt, rn::kFearRobbed);
        } else {
            e.state = PlannedState::Foiled;
            e.outcome = std::format("The Guild's enforcers were run off from {}.", e.spot.name);
        }
        return;
    }

    if (e.kind == "assassination" || e.kind == "arrest") {
        const bool kill = e.kind == "assassination";
        Contract* c = nullptr;
        for (auto& x : contracts_)
            if (x.id == e.contract && x.state == JobState::Active) c = &x;
        const bool wasActive = t && t->active();
        if (c) {
            if (t && !t->alive && r && r->targetDead) {  // the game already killed him in the scene
                c->state = JobState::Done;
                log(EventKind::JobDone, std::format("{} finished the contract on {}.", o->name, who), { t->id }, o->id, c->employer, hold);
            } else {
                resolveContract(*c, r && !r->playerLeft ? std::optional<bool>(success) : std::nullopt);
            }
            success = t && (kill ? !t->alive : t->jailed);
        } else if (success && t && wasActive) {
            if (kill) {
                t->memories.push_back({ now_, "visited by the Dark Brotherhood", 1.0f });
                recordDeath(t->id, false, hold);
            } else {
                t->jailed = true;
            }
            success = kill ? !t->alive : true;
        }
        if (!success) {
            e.state = PlannedState::Foiled;
            e.outcome = kill ? std::format("{} lived through the night.", cap(who)) : std::format("The Justiciars came for {} and found {} gone.", who, t && t->female ? "her" : "him");
            if (stopped && !kill) caught(std::format("trying to take {}", who));
            return;
        }
        if (kill) {
            e.result |= RKilled;
            const bool feast = e.spot.kind == SpotKind::Town;
            leave(EvidenceKind::Body, feast ? std::format("{} died at a feast in {}, clutching {} throat; the cup still smells of nightshade.", cap(who), town, his(e.targetFemale))
                                            : std::format("{} was found dead in {} bed, a single wound, the door unforced.", cap(who), his(e.targetFemale)), 4);
            e.outcome = feast ? std::format("{} was poisoned at a feast.", cap(who)) : std::format("{} was killed in {} bed.", cap(who), his(e.targetFemale));
            nightFrighten(fearAt, rn::kFearKilled);
        } else {
            t->jailed = false;
            e.result |= RTaken;
            if (t->faith != "Talos") e.result |= RAccused;
            takeTo(e, b.outfit);
            log(EventKind::Jailed, std::format("Thalmor Justiciars took {} from {} bed in {} and carried {} off to Northwatch Keep.", who, his(t->female), town.empty() ? holdTitle(hold) : town,
                                               t->female ? "her" : "him"),
                { t->id }, o->id, kNoOutfit, hold);
            leave(EvidenceKind::Missing, std::format("Neighbours saw black-robed Thalmor at {}'s door before dawn; the house stands empty.", who), 5);
            e.outcome = std::format("{} was taken to Northwatch Keep{}.", cap(who), (e.result & RAccused) ? " on a false word" : "");
            nightFrighten(fearAt, rn::kArrestFear);
        }
        return;
    }
}

// ---- the taken ---------------------------------------------------------------------------------------------------------

void World::takeTo(PlannedEvent& e, const std::string& keep) {
    Taken t;
    t.who = e.target;
    t.desc = e.targetWho;
    t.race = e.targetRace;
    t.female = e.targetFemale;
    t.by = e.outfit;
    t.keep = keep;
    t.event = e.id;
    t.since = now_;
    const bool eaten = keep == "namira";
    t.fateAt = now_ + std::int64_t{ eaten ? rng_.range(rn::kEatenMinDays, rn::kEatenMaxDays) : rng_.range(rn::kTakenMinDays, rn::kTakenMaxDays) } * kHoursPerDay;
    if (Person* p = person(t.who)) {
        p->captive = true;
        if (auto k = data_.night.keeps.find(keep); k != data_.night.keeps.end()) p->lastSeenHold = k->second.hold;
        p->memories.push_back({ now_, std::format("carried off by {}", outfit(e.outfit) ? outfit(e.outfit)->name : std::string("strangers")), 3.0f });
    }
    taken_.push_back(std::move(t));
}

void World::takenDaily() {
    for (std::size_t i = 0; i < taken_.size(); ++i) {
        Taken& t = taken_[i];
        if (t.fate != Taken::Fate::Held || now_ < t.fateAt) continue;
        Person* p = person(t.who);
        if (t.who != kNoPerson && (!p || !p->alive)) {
            t.fate = Taken::Fate::Dead;
            continue;
        }
        const auto keep = data_.night.keeps.find(t.keep);
        const std::string keepName = keep != data_.night.keeps.end() ? keep->second.name : std::string("a keep");
        const std::string hold = keep != data_.night.keeps.end() ? keep->second.hold : std::string{};
        const std::string name = p ? p->displayName() : t.desc;
        auto body = [&](const std::string& text) {
            if (keep == data_.night.keeps.end()) return;
            Evidence ev;
            ev.event = t.event;
            ev.kind = EvidenceKind::Body;
            ev.spot = placeSpot(keep->second, SpotKind::Keep);
            ev.text = text;
            ev.person = t.who;
            ev.race = t.race;
            ev.female = t.female;
            if (p) ev.gameBase = p->gameBase;
            ev.until = now_ + 20 * kHoursPerDay;
            leaveEvidence(std::move(ev));
        };
        auto die = [&](const std::string& how) {
            t.fate = Taken::Fate::Dead;
            if (p) {
                p->captive = false;
                if (shieldedFromSim(*p)) {  // never off-screen: he is let go instead
                    t.fate = Taken::Fate::Released;
                    return;
                }
                recordDeath(p->id, false, hold);
            } else {
                log(EventKind::History, std::format("{} {} at {}.", cap(t.desc), how, keepName), {}, t.by, kNoOutfit, hold);
            }
            body(std::format("The body of {} lies at {}.", name, keepName));
        };
        auto release = [&](const std::string& why) {
            t.fate = Taken::Fate::Released;
            if (p) {
                p->captive = false;
                p->lastSeenHold = !p->homeHold.empty() ? p->homeHold : p->lastSeenHold;
                p->story.push_back({ dateOf(now_).year, why });
            }
        };
        if (t.keep == "namira") {
            die("was eaten");
        } else if (t.keep == "thalmor") {
            const float roll = rng_.unit();
            if (roll < rn::kThalmorDead) {
                die("died under questioning");
            } else if (roll < rn::kThalmorDead + rn::kThalmorBroken) {
                const bool renounce = p && p->faith == "Talos" && rng_.chance(rn::kRenounce);
                if (renounce) p->faith = "Akatosh";
                release(renounce ? std::format("Came back from {} broken, and swore off Talos.", keepName) : std::format("Came back from {} broken, and will not speak of it.", keepName));
            } else {
                release(std::format("Was held at {} by the Thalmor, and let go.", keepName));
            }
            // A falsely accused man comes home: the informant who named him may be found out.
            if (t.fate == Taken::Fate::Released && p && p->faith != "Talos") {
                const PlannedEvent* ev = plannedEvent(t.event);
                if (ev && ev->client != kNoPerson && rng_.chance(rn::kExposed)) {
                    for (auto& inf : informants_)
                        if (inf.who == ev->client && !inf.exposed) {
                            inf.exposed = true;
                            p->bonds.push_back({ BondKind::Rival, inf.who });
                            if (const Person* q = person(inf.who))
                                log(EventKind::Feud, std::format("It came out that {} had sold {} to the Thalmor.", q->displayName(), p->displayName()), { q->id, p->id }, kNoOutfit, kNoOutfit, inf.hold);
                        }
                }
            }
            if (p && t.fate == Taken::Fate::Released) log(EventKind::History, std::format("{} came back from {}.", p->displayName(), keepName), { p->id }, t.by, kNoOutfit, p->lastSeenHold);
        } else {  // the warlocks
            const float roll = rng_.unit();
            if (roll < rn::kWarlockDead) {
                die("died in the cells");
            } else if (roll < rn::kWarlockDead + rn::kWarlockChanged) {
                t.fate = Taken::Fate::Changed;
                if (p) p->story.push_back({ dateOf(now_).year, std::format("Was changed by the warlocks' experiments at {}.", keepName) });
            } else {
                t.fateAt = now_ + std::int64_t{ rng_.range(rn::kTakenMinDays, rn::kTakenMaxDays) } * kHoursPerDay;  // still held
            }
        }
    }
    // The settled are forgotten after a while.
    std::erase_if(taken_, [&](const Taken& t) {
        return t.fate != Taken::Fate::Held && t.fate != Taken::Fate::Changed && now_ - t.fateAt > std::int64_t{ 30 } * kHoursPerDay;
    });
}

std::vector<Taken> World::takenAt(const std::string& location) const {
    std::vector<Taken> out;
    for (const auto& t : taken_) {
        auto keep = data_.night.keeps.find(t.keep);
        if (keep == data_.night.keeps.end() || !locationIn(keep->second.location, location)) continue;
        if (t.fate == Taken::Fate::Held || t.fate == Taken::Fate::Changed) out.push_back(t);
    }
    return out;
}

std::vector<PersonId> World::freeTakenAt(const std::string& location, bool byPlayer) {
    std::vector<PersonId> freed;
    nightDraws([&] { freed = freeTakenNow(location, byPlayer); });
    return freed;
}

std::vector<PersonId> World::freeTakenNow(const std::string& location, bool byPlayer) {
    std::vector<PersonId> freed;
    std::string keepName;
    for (auto& t : taken_) {
        auto keep = data_.night.keeps.find(t.keep);
        if (keep == data_.night.keeps.end() || !locationIn(keep->second.location, location)) continue;
        if (t.fate == Taken::Fate::Held) {
            t.fate = Taken::Fate::Freed;
            t.fateAt = now_;
            keepName = keep->second.name;
            if (Person* p = person(t.who); p && p->alive) {
                p->captive = false;
                if (byPlayer) {
                    p->metPlayer = true;
                    p->regard = std::min(100.0f, p->regard + 25);
                    p->memories.push_back({ now_, "The player freed me from " + keep->second.name, 3.0f });
                    if (renownHooks_.rescued) renownHooks_.rescued(p->id);
                }
                freed.push_back(p->id);
            }
        } else if (t.fate == Taken::Fate::Changed) {
            t.fate = Taken::Fate::Dead;  // what was done to him can't be undone; he dies in the fighting
            t.fateAt = now_;
            if (Person* p = person(t.who); p && p->alive) {
                p->captive = false;
                if (!shieldedFromSim(*p)) recordDeath(p->id, false, keep->second.hold);
            }
        }
    }
    if (!freed.empty() && byPlayer) {
        std::string names;
        for (std::size_t i = 0; i < freed.size(); ++i) names += (i ? (i + 1 == freed.size() ? " and " : ", ") : "") + people_.at(freed[i]).displayName();
        log(EventKind::PlayerDeed, std::format("You found {} alive in {} and set them free.", names, keepName), freed, kNoOutfit, kNoOutfit, {}, true);
    }
    return freed;
}

// ---- the thralls -------------------------------------------------------------------------------------------------------

void World::raiseThrall(Person& dead, PersonId master, const std::string& where) {
    Outfit* necro = outfitByKey("necromancers");
    if (!necro) return;
    const bool playerKill = dead.nemesis || killedByPlayer(chronicle_, dead.id);
    const std::string was = outfit(dead.outfit) ? outfit(dead.outfit)->name : std::string{};
    dead.alive = true;
    dead.deathHour = -1;
    dead.captive = dead.jailed = dead.quit = false;
    dead.outfit = necro->id;
    dead.tier = Tier::Soldier;
    dead.gameRef = 0;  // the old body is gone; he walks again from his own base
    if (dead.epithet.empty()) dead.epithet = "the Risen";
    dead.story.push_back({ dateOf(now_).year, std::format("Was dug up at {} and raised by the necromancers.", where) });
    dead.memories.push_back({ now_, "raised from the grave", 5.0f });
    thralls_[dead.id] = master;
    const Person* m = person(master);
    if (playerKill)
        log(EventKind::Nemesis,
            std::format("{}{}, whom you killed, has risen from the grave at {}{}. {} remembers you.", dead.displayName(), was.empty() ? "" : std::format(", once of {}", was), where,
                        m ? std::format(", raised by {}", m->displayName()) : std::string{}, dead.female ? "She" : "He"),
            { dead.id }, necro->id, kNoOutfit, dead.lastSeenHold, true);
    else
        log(EventKind::History, std::format("{} was raised from the grave at {} by the necromancers.", dead.displayName(), where), { dead.id }, necro->id, kNoOutfit, dead.lastSeenHold);
}

bool World::isThrall(PersonId id) const { return thralls_.contains(id); }

PersonId World::thrallMaster(PersonId id) const {
    auto it = thralls_.find(id);
    return it == thralls_.end() ? kNoPerson : it->second;
}

// ---- the Thalmor's informants ------------------------------------------------------------------------------------------

void World::informantsDaily() {
    const Outfit* thalmor = outfitByKey("thalmor");
    if (!settings_.night.informants || !nightOn("arrest") || !thalmor || !thalmor->present()) return;
    std::erase_if(informants_, [&](const ThalmorInformant& i) {
        const Person* p = person(i.who);
        return !p || !p->alive || (i.exposed && now_ - i.since > std::int64_t{ 60 } * kHoursPerDay);
    });
    const auto active = std::ranges::count_if(informants_, [](const ThalmorInformant& i) { return !i.exposed; });
    if (active < rn::kInformantsMax && rng_.chance(rn::kInformantPerDay)) {
        std::vector<PersonId> pool;
        for (PersonId id : sortedIds(people_)) {  // id order: a loaded world walks it the same (world.h)
            const auto& p = people_.at(id);
            if (!p.active() || !p.civilized() || p.faith == "Talos" || untouchable(p) || !civilian(*this, p)) continue;
            if (!(p.temper == Temper::Greedy || p.temper == Temper::Coward || p.race == Race::Altmer)) continue;
            if (p.age(dateOf(now_).year) < 18 || !data_.holdTowns.contains(p.lastSeenHold)) continue;
            if (std::ranges::any_of(informants_, [&](const ThalmorInformant& i) { return i.who == id; })) continue;
            pool.push_back(id);
        }
        std::ranges::sort(pool);
        if (!pool.empty()) {
            const Person& p = people_.at(pool[static_cast<std::size_t>(rng_.range(0, static_cast<int>(pool.size()) - 1))]);
            ThalmorInformant inf;
            inf.who = p.id;
            inf.hold = p.lastSeenHold;
            inf.town = data_.holdTowns.at(inf.hold).empty() ? std::string{} : data_.holdTowns.at(inf.hold).front();
            inf.since = now_;
            informants_.push_back(std::move(inf));
        }
    }
    auto bit = data_.night.behaviours.find("arrest");
    if (bit == data_.night.behaviours.end()) return;
    for (std::size_t k = 0; k < informants_.size(); ++k) {
        ThalmorInformant& inf = informants_[k];
        if (inf.exposed || !rng_.chance(0.1f)) continue;
        const Person* me = person(inf.who);
        if (!me) continue;
        const bool lie = rng_.chance(rn::kFalseAccusation * (me->temper == Temper::Greedy ? 1.5f : 1.0f));
        std::vector<PersonId> pool;
        for (PersonId id : sortedIds(people_)) {  // id order: a loaded world walks it the same (world.h)
            const auto& p = people_.at(id);
            if (id != inf.who && p.lastSeenHold == inf.hold && nightPrey(p) && p.outfit != thalmor->id && (lie ? p.faith != "Talos" : p.faith == "Talos")) pool.push_back(id);
        }
        std::ranges::sort(pool);
        if (pool.empty()) continue;
        const PersonId target = pool[static_cast<std::size_t>(rng_.range(0, static_cast<int>(pool.size()) - 1))];
        if (planArrest(bit->second, target, inf.who)) {
            ++informants_[k].named;
            if (lie) ++informants_[k].falsely;
        }
    }
}

// ---- what can be known ------------------------------------------------------------------------------------------------

std::vector<NightPattern> World::nightPatterns() const {
    std::vector<NightPattern> out;
    for (const auto& [key, b] : data_.night.behaviours) {
        NightPattern pat;
        pat.behaviour = key;
        pat.outfitKey = b.outfit;
        const Outfit* o = nullptr;
        for (const auto& x : outfits_)
            if (x.key == b.outfit) o = &x;
        pat.outfitName = o ? o->name : b.outfit;
        pat.what = std::string(behaviourWhat(key));
        pat.when = std::format("between {}:00 and {}:00", b.startHour, (b.startHour + b.hours) % 24);
        for (auto it = planned_.rbegin(); it != planned_.rend(); ++it) {
            if (it->kind != key || it->state != PlannedState::Done || now_ - it->ended > std::int64_t{ 30 } * kHoursPerDay) continue;
            ++pat.times;
            if (std::ranges::find(pat.places, it->spot.name) == pat.places.end()) pat.places.push_back(it->spot.name);
        }
        if (pat.times > 0) out.push_back(std::move(pat));
    }
    return out;
}

NightView World::nightView(PersonId id) const {
    NightView v;
    if (auto it = thralls_.find(id); it != thralls_.end()) {
        const Person* m = person(it->second);
        v.facts.push_back(m ? std::format("Raised from the grave by {}", m->displayName()) : std::string("Raised from the grave by the necromancers"));
    }
    for (const auto& [thrall, master] : thralls_)
        if (master == id)
            if (const Person* t = person(thrall); t && t->alive) v.facts.push_back(std::format("Raised {} from the grave", t->displayName()));
    for (const auto& t : taken_) {
        if (t.who != id) continue;
        auto keep = data_.night.keeps.find(t.keep);
        const std::string where = keep != data_.night.keeps.end() ? keep->second.name : t.keep;
        switch (t.fate) {
        case Taken::Fate::Held: v.facts.push_back(std::format("Held at {}", where)); break;
        case Taken::Fate::Changed: v.facts.push_back(std::format("Held at {}, changed by what was done there", where)); break;
        case Taken::Fate::Dead: v.facts.push_back(std::format("Died at {}", where)); break;
        case Taken::Fate::Released: v.facts.push_back(std::format("Came back from {}", where)); break;
        case Taken::Fate::Freed: v.facts.push_back(std::format("Freed from {}", where)); break;
        }
    }
    for (const auto& inf : informants_)
        if (inf.who == id)
            v.facts.push_back(inf.exposed ? std::format("Known to have informed for the Thalmor in {}", inf.town)
                                          : std::format("A paid informant of the Thalmor in {} ({} named)", inf.town, inf.named));
    return v;
}

// ---- saves -------------------------------------------------------------------------------------------------------------

void World::nightToJson(json& root) const {
    json taken = json::array();
    for (const auto& t : taken_)
        taken.push_back({ { "w", t.who }, { "d", t.desc }, { "r", static_cast<int>(t.race) }, { "f", t.female }, { "b", t.by }, { "k", t.keep }, { "e", t.event },
                          { "s", t.since }, { "a", t.fateAt }, { "x", static_cast<int>(t.fate) } });
    json inf = json::array();
    for (const auto& i : informants_)
        inf.push_back({ { "w", i.who }, { "t", i.town }, { "h", i.hold }, { "s", i.since }, { "n", i.named }, { "f", i.falsely }, { "x", i.exposed } });
    json thralls = json::array();
    for (const auto& [a, m] : thralls_) thralls.push_back({ a, m });
    root["night"] = { { "rng", { nightRng_.state(), nightRng_.inc() } }, { "taken", std::move(taken) }, { "informants", std::move(inf) },
                      { "thralls", std::move(thralls) }, { "fear", nightFear_ }, { "alarm", nightAlarm_ } };
}

void World::nightFromJson(const json& root, const std::vector<OutfitId>& remap) {
    auto it = root.find("night");
    if (it == root.end()) return;  // a save from before the night crimes
    const json& n = *it;
    auto map = [&](OutfitId old) { return old < remap.size() ? remap[old] : kNoOutfit; };
    if (n.contains("rng")) nightRng_.restore(n["rng"][0], n["rng"][1]);
    for (const auto& j : n.value("taken", json::array())) {
        Taken t;
        t.who = j.value("w", kNoPerson);
        t.desc = j.value("d", "");
        t.race = static_cast<Race>(std::clamp(j.value("r", 0), 0, static_cast<int>(Race::Count) - 1));
        t.female = j.value("f", false);
        t.by = map(j.value("b", kNoOutfit));
        t.keep = j.value("k", "");
        t.event = j.value("e", PlannedId{ 0 });
        t.since = j.value("s", std::int64_t{ 0 });
        t.fateAt = j.value("a", std::int64_t{ 0 });
        t.fate = static_cast<Taken::Fate>(std::clamp(j.value("x", 0), 0, 4));
        // Person::captive isn't saved: whoever holds him puts it back (as the hive does). A man the warlocks changed is still
        // held (freeTakenNow), so he is put back too (crowd-engine-compat: a loaded world let him walk free).
        if (t.fate == Taken::Fate::Held || t.fate == Taken::Fate::Changed)
            if (Person* p = person(t.who)) p->captive = true;
        taken_.push_back(std::move(t));
    }
    for (const auto& j : n.value("informants", json::array())) {
        ThalmorInformant i;
        i.who = j.value("w", kNoPerson);
        i.town = j.value("t", "");
        i.hold = j.value("h", "");
        i.since = j.value("s", std::int64_t{ 0 });
        i.named = j.value("n", 0);
        i.falsely = j.value("f", 0);
        i.exposed = j.value("x", false);
        informants_.push_back(std::move(i));
    }
    for (const auto& j : n.value("thralls", json::array()))
        if (j.is_array() && j.size() == 2) thralls_[j[0].get<PersonId>()] = j[1].get<PersonId>();
    nightFear_ = n.value("fear", std::map<std::string, float>{});
    nightAlarm_ = n.value("alarm", std::map<std::string, std::int64_t>{});
}

}  // namespace gb
