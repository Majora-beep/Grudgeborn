// Politics and word of mouth (gb/politics.h): the civil war in the streets, the Black-Briars' quiet business, the
// Battle-Born and Gray-Mane feud, orc chiefs and their challengers, the Khajiit caravans, and the Bards College's songs.
// Every behaviour is a planned event (gb/planned.h, world_planned.cpp): planned here by the daily round at a real place
// and time, played live when the player is there (politicsCast / politicsResolveLive), resolved with evidence when he
// isn't (politicsResolve). Data in data/politics.json, tuning in rules_politics.h.
#include "gb/calendar.h"
#include "gb/rng.h"
#include "gb/world.h"
#include "rules.h"
#include "rules_politics.h"
#include "rules_levels.h"

#include <algorithm>
#include <format>
#include <nlohmann/json.hpp>

namespace gb {

namespace {
using nlohmann::json;
namespace rp = rules::pol;

std::string replaceAll(std::string s, std::string_view from, std::string_view to) {
    if (from.empty()) return s;
    for (std::size_t at = s.find(from); at != std::string::npos; at = s.find(from, at + to.size())) s.replace(at, from.size(), to);
    return s;
}

std::string capital(std::string s) {
    if (!s.empty() && s[0] >= 'a' && s[0] <= 'z') s[0] = static_cast<char>(s[0] - 'a' + 'A');
    return s;
}

EventKind chronicleKind(Politic p) {
    switch (p) {
    case Politic::CourierAmbush: case Politic::PrisonerWagon: case Politic::CaravanRaid: return EventKind::Ambush;
    case Politic::Execution: return EventKind::Execution;
    case Politic::Bribe: case Politic::Sabotage: case Politic::FarmBurning: return EventKind::Sabotage;
    case Politic::Brawl: case Politic::Insult: case Politic::Stall: return EventKind::Brawl;
    case Politic::ChiefChallenge: case Politic::Outcast: case Politic::Poachers: return EventKind::Challenge;
    case Politic::Song: return EventKind::Song;
    default: return EventKind::Unrest;
    }
}

bool politicOf(const PlannedEvent& e, Politic& out) { return politicFromString(e.kind, out); }
bool isPolitic(const PlannedEvent& e) {
    Politic k;
    return politicOf(e, k);
}
bool pendingEvent(const PlannedEvent& e) { return e.state == PlannedState::Planned || e.state == PlannedState::Live; }
PersonId leadOf(const PlannedEvent& e) { return e.actors.empty() ? kNoPerson : e.actors.front(); }

std::uint64_t mix(std::uint64_t a, std::uint64_t b) { return (a ^ (b + 0x9e3779b97f4a7c15ULL + (a << 6) + (a >> 2))); }
}  // namespace

// On the shared model (gb/planned.h): a handler for every behaviour, keyed by its data key.
void World::registerPolitics() {
    PlannedHandler h;
    h.still = [this](const PlannedEvent& e) { return politicsStillOn(e); };
    h.stageable = [this](const PlannedEvent&) { return settings_.politics.live; };
    h.scene = [this](const PlannedEvent& e, PlannedScene& sc) { politicsScene(e, sc); };
    h.resolve = [this](PlannedEvent& e, const PlannedReport* r) {
        if (!r) {
            politicsResolve(e);
            return;
        }
        PoliticsReport pr;
        pr.doers = r->doers;
        pr.doersDown = r->actorsKilled;
        pr.victims = r->victims;
        pr.victimsDown = r->victimsDown;
        pr.captives = r->captives;
        pr.captivesDown = r->captivesDown;
        pr.playerStopped = r->byPlayer && (r->interrupted || r->actorsKilledByPlayer > 0);
        pr.playerJoined = r->playerJoined;
        pr.playerLeft = r->playerLeft;
        politicsResolveLive(e, pr);
    };
    for (int i = 0; i < static_cast<int>(Politic::Count); ++i) addPlannedHandler(std::string(toString(static_cast<Politic>(i))), h);
}

// ---- small helpers ----------------------------------------------------------------------------------------------

bool World::canHarm(const Person& p) const {
    return p.alive && !untouchable(p) && !shieldedFromSim(p) && p.age(dateOf(now_).year) >= rp::kMinAge;
}

bool World::wartime() const {
    for (const auto& q : data_.politics.peaceQuests) {
        const auto colon = q.find(':');
        if (colon == std::string::npos) continue;
        QuestGate g;
        g.quest = q.substr(0, colon);
        g.stages = { std::atoi(q.c_str() + colon + 1) };
        if (questReached(g)) return false;
    }
    return true;
}

bool World::busy(PersonId id, std::int64_t from) const {
    if (id == kNoPerson) return false;
    for (const auto& e : planned_) {
        if (!pendingEvent(e) || std::abs(e.from - from) >= kHoursPerDay) continue;
        if (leadOf(e) == id || e.target == id || std::ranges::find(e.actors, id) != e.actors.end() || std::ranges::find(e.victims, id) != e.victims.end())
            return true;
    }
    return false;
}

std::vector<PersonId> World::pickParty(OutfitId o, int officers, int soldiers, std::int64_t from) {
    std::vector<PersonId> offs, sols, out;
    const Outfit* of = outfit(o);
    for (PersonId id : roster(o)) {
        const Person& p = people_.at(id);
        if (!canHarm(p) || p.crippled || busy(id, from) || (of && of->leader == id)) continue;
        (p.tier == Tier::Soldier ? sols : offs).push_back(id);
    }
    auto take = [&](std::vector<PersonId>& from1, std::vector<PersonId>& from2, int n) {
        for (int i = 0; i < n; ++i) {
            std::vector<PersonId>& src = !from1.empty() ? from1 : from2;
            if (src.empty()) return;
            // Roster order is sorted, so the draw is deterministic per seed.
            const auto at = static_cast<std::size_t>(polRng_.range(0, static_cast<int>(src.size()) - 1));
            out.push_back(src[at]);
            src.erase(src.begin() + static_cast<std::ptrdiff_t>(at));
        }
    };
    take(offs, sols, officers);
    take(sols, offs, soldiers);
    return out;
}

OutfitId World::boughtBy(PersonId id) const {
    auto it = bought_.find(id);
    return it == bought_.end() ? kNoOutfit : it->second;
}

bool World::farmBurned(const std::string& farm) const {
    auto it = burned_.find(farm);
    return it != burned_.end() && it->second > now_;
}

bool World::businessSpoiled(const std::string& business) const {
    auto it = spoiled_.find(business);
    return it != spoiled_.end() && it->second > now_;
}

std::vector<std::string> World::politicsPatterns() const {
    std::vector<std::string> out;
    for (int i = 0; i < static_cast<int>(Politic::Count); ++i) {
        const auto& d = data_.politics.defs[i];
        if (!d.present || d.pattern.empty() || !settings_.politics.on(d.kind)) continue;
        bool anyone = false;
        for (const auto& k : d.kind == Politic::CaravanRaid ? d.against : d.outfits)
            if (const Outfit* o = const_cast<World*>(this)->outfitByKey(k); o && o->present()) anyone = true;
        if (anyone) out.push_back(d.pattern);
    }
    return out;
}

std::optional<std::string> World::songVerse(const std::string& hold) const {
    for (auto it = ballads_.rbegin(); it != ballads_.rend(); ++it)
        if (std::ranges::find(it->holds, hold) != it->holds.end() && !it->verses.empty())
            return std::format("\"{}\": {}", it->title, it->verses[static_cast<std::size_t>(now_ / kHoursPerDay) % it->verses.size()]);
    return std::nullopt;
}

// ---- planning ---------------------------------------------------------------------------------------------------

namespace {
struct PolCtx {
    World& w;
    const PoliticsData& d;
    std::string fill(std::string t, const PlannedEvent& e) const {
        auto name = [&](PersonId id) {
            const Person* p = w.person(id);
            return p ? p->displayName() : std::string{};
        };
        const Outfit* o = w.outfit(e.outfit);
        const Outfit* a = w.outfit(e.against);
        t = replaceAll(t, "{lead}", leadOf(e) ? name(leadOf(e)) : std::string("someone"));
        t = replaceAll(t, "{outfit}", o ? o->name : std::string("bandits"));
        t = replaceAll(t, "{against}", a ? a->name : std::string("the townsfolk"));
        t = replaceAll(t, "{place}", e.spot.name);
        t = replaceAll(t, "{town}", e.spot.town.empty() ? e.spot.hold : e.spot.town);
        t = replaceAll(t, "{hold}", e.spot.hold);
        t = replaceAll(t, "{target}", e.target ? name(e.target) : std::string("someone"));
        t = replaceAll(t, "{who}", e.who);
        if (e.value == 0) t = replaceAll(t, "{n} took up", "nobody took up");
        t = replaceAll(t, "{n}", std::to_string(e.value));
        t = replaceAll(t, "{subject}", e.subject);
        return capital(std::move(t));
    }
};

std::vector<std::string> fillAll(const PolCtx& c, const std::vector<std::string>& lines, const PlannedEvent& e) {
    std::vector<std::string> out;
    for (const auto& l : lines) out.push_back(c.fill(l, e));
    return out;
}
}  // namespace

bool World::politicDue(Politic kind, const Outfit& o) const {
    int mine = 0;
    for (const auto& e : planned_) {
        if (!pendingEvent(e) || !isPolitic(e)) continue;
        const bool ours = e.outfit == o.id || (kind == Politic::CaravanRaid && e.against == o.id);
        if (!ours) continue;
        if (e.kind == toString(kind)) return false;  // one of each at a time
        ++mine;
    }
    return mine < rp::kMaxPendingPerOutfit;
}

std::optional<PlannedId> World::planPolitic(Politic kind, OutfitId want) {
    const PoliticsData& d = data_.politics;
    const PoliticDef& def = d.def(kind);
    if (!d.loaded || !def.present || !settings_.politics.on(kind) || kind == Politic::Execution) return std::nullopt;
    PolCtx c{ *this, d };

    // Whose habit it is (caravan raids: the caravans' bad luck, whoever falls on them).
    const auto& keys = kind == Politic::CaravanRaid ? def.against : def.outfits;
    std::vector<Outfit*> candidates;
    for (const auto& k : keys)
        if (Outfit* o = outfitByKey(k); o && o->present() && (want == kNoOutfit || o->id == want) && politicDue(kind, *o)) candidates.push_back(o);
    if (candidates.empty()) return std::nullopt;
    Outfit& o = *candidates[static_cast<std::size_t>(polRng_.range(0, static_cast<int>(candidates.size()) - 1))];

    PlannedEvent e;
    e.kind = std::string(toString(kind));
    e.outfit = o.id;
    if (!def.against.empty() && kind != Politic::CaravanRaid)
        if (Outfit* a = outfitByKey(def.against.front()); a && a->present()) e.against = a->id;

    // The window: leadDays ahead, between the data's hours (through midnight when they wrap).
    const std::int64_t today = now_ - now_ % kHoursPerDay;
    std::int64_t day = today + std::int64_t{ def.leadDays } * kHoursPerDay;
    if (def.leadDays == 0 && dateOf(now_).hour >= def.fromHour) day += kHoursPerDay;
    e.from = day + def.fromHour;
    e.until = day + def.toHour + (def.toHour <= def.fromHour ? kHoursPerDay : 0);

    auto holdsOf = [&](const Outfit& of) { return def.holds.empty() ? of.holds : def.holds; };
    auto pickHold = [&](const std::vector<std::string>& hs, auto ok) -> std::string {
        std::vector<std::string> pool;
        for (const auto& h : hs)
            if (ok(h)) pool.push_back(h);
        return pool.empty() ? std::string{} : polRng_.pick(pool);
    };
    auto roadIn = [&](const std::string& hold) {
        Spot p;
        p.kind = SpotKind::Road;
        p.hold = hold;
        auto it = d.roads.find(hold);
        p.name = it != d.roads.end() && !it->second.empty() ? polRng_.pick(it->second) : std::format("the roads of {}", hold);
        return p;
    };
    auto townsWith = [&](const std::map<std::string, PoliticPlace>& places, const std::string& hold) {
        std::vector<std::string> out;
        for (const auto& [town, pp] : places)
            if (pp.place.hold == hold) out.push_back(town);
        return out;
    };
    auto setParty = [&](std::vector<PersonId> party) {
        e.actors = std::move(party);
    };
    auto inHolds = [](const Outfit* of, const std::string& hold) { return of && std::ranges::find(of->holds, hold) != of->holds.end(); };
    Outfit* legion = outfitByKey("legion");
    Outfit* sons = outfitByKey("stormcloaks");

    switch (kind) {
    case Politic::Speech: {
        const std::string hold = pickHold(holdsOf(o), [&](const std::string& h) { return !townsWith(d.squares, h).empty(); });
        if (hold.empty()) return std::nullopt;
        auto towns = townsWith(d.squares, hold);
        // Folk who lean to Ulfric draw the speakers.
        std::vector<std::string> warm;
        for (const auto& t : towns)
            if (auto s = d.sympathy.find(t); s != d.sympathy.end() && s->second == o.key) warm.push_back(t);
        const std::string town = !warm.empty() && polRng_.chance(0.6f) ? polRng_.pick(warm) : polRng_.pick(towns);
        e.spot = d.squares.at(town).place;
        setParty(pickParty(o.id, def.officers, def.soldiers, e.from));
        if (!leadOf(e)) return std::nullopt;
        e.unnamed = def.unnamed;
        break;
    }
    case Politic::CourierAmbush: {
        if (!wartime() || !legion || !legion->present()) return std::nullopt;
        const std::string hold = pickHold(holdsOf(o), [&](const std::string&) { return true; });
        if (hold.empty()) return std::nullopt;
        e.spot = roadIn(hold);
        e.against = legion->id;
        e.who = "an Imperial courier";
        setParty(pickParty(o.id, def.officers, def.soldiers, e.from));
        if (!leadOf(e)) return std::nullopt;
        e.unnamed = def.unnamed;
        break;
    }
    case Politic::Shrine: {
        std::vector<std::pair<std::string, std::string>> spots;  // hold, town without a standing shrine
        for (const auto& h : holdsOf(o))
            if (auto it = d.shrineTowns.find(h); it != d.shrineTowns.end())
                for (const auto& t : it->second) {
                    const bool standing = std::ranges::any_of(shrines_, [&](const TalosShrine& s) { return s.town == t && !s.torn; });
                    if (!standing) spots.emplace_back(h, t);
                }
        if (spots.empty()) return std::nullopt;
        const auto& [hold, town] = spots[static_cast<std::size_t>(polRng_.range(0, static_cast<int>(spots.size()) - 1))];
        e.spot.kind = SpotKind::Town;
        e.spot.hold = hold;
        e.spot.town = town;
        e.spot.name = std::format("a quiet corner of {}", town);
        setParty(pickParty(o.id, def.officers, def.soldiers, e.from));
        if (!leadOf(e)) return std::nullopt;
        e.unnamed = def.unnamed;
        break;
    }
    case Politic::PrisonerWagon: {
        const std::string hold = pickHold(holdsOf(o), [&](const std::string&) { return true; });
        if (hold.empty()) return std::nullopt;
        e.spot = roadIn(hold);
        if (sons) e.against = sons->id;
        // Named Stormcloaks in Legion hands ride first; the rest are men without names.
        for (PersonId id : prisoners_) {
            const Person* p = person(id);
            if (p && p->alive && p->jailed && !busy(id, e.from) && e.victims.size() < 2) e.victims.push_back(id);
        }
        e.value = static_cast<int>(e.victims.size()) + (e.victims.empty() ? polRng_.range(2, 3) : polRng_.range(0, 1));
        e.who = "Stormcloak prisoners";
        setParty(pickParty(o.id, def.officers, def.soldiers, e.from));
        if (!leadOf(e)) return std::nullopt;
        e.unnamed = def.unnamed;
        break;
    }
    case Politic::TaxCollection: {
        const std::string hold = pickHold(holdsOf(o), [&](const std::string& h) { return !townsWith(d.squares, h).empty(); });
        if (hold.empty()) return std::nullopt;
        e.spot = d.squares.at(polRng_.pick(townsWith(d.squares, hold))).place;
        e.who = "an Imperial tax collector";
        setParty(pickParty(o.id, def.officers, def.soldiers, e.from));
        if (!leadOf(e)) return std::nullopt;
        e.unnamed = def.unnamed;
        break;
    }
    case Politic::Bribe: {
        // A guard officer of a hold the family works, not bought yet.
        std::vector<std::pair<PersonId, std::string>> marks;
        for (const auto& h : holdsOf(o)) {
            if (townsWith(d.inns, h).empty()) continue;
            for (const auto& g : outfits_) {
                if (!g.present() || g.key.rfind("hold_", 0) != 0 || g.holds.size() != 1 || g.holds[0] != h) continue;
                for (PersonId id : roster(g.id)) {
                    const Person& p = people_.at(id);
                    if ((p.tier == Tier::Captain || p.tier == Tier::Lieutenant) && canHarm(p) && !bought_.contains(id) && !busy(id, e.from))
                        marks.emplace_back(id, h);
                }
            }
        }
        if (marks.empty()) return std::nullopt;
        const auto& [mark, hold] = marks[static_cast<std::size_t>(polRng_.range(0, static_cast<int>(marks.size()) - 1))];
        e.target = mark;
        e.against = people_.at(mark).outfit;
        // At the inn of the hold's seat (the first town world.json names), else any inn in the hold.
        auto inns = townsWith(d.inns, hold);
        std::string town = inns.front();
        if (auto ht = data_.holdTowns.find(hold); ht != data_.holdTowns.end() && !ht->second.empty() && d.inns.contains(ht->second.front()))
            town = ht->second.front();
        e.spot = d.inns.at(town).place;
        setParty(pickParty(o.id, def.officers, def.soldiers, e.from));
        if (!leadOf(e)) return std::nullopt;
        break;
    }
    case Politic::Sabotage:
    case Politic::FarmBurning: {
        const auto& list = kind == Politic::Sabotage ? d.businesses : d.farms;
        std::vector<const PoliticPlace*> pool;
        for (const auto& pp : list)
            if (pp.rivalOf == o.key && !(kind == Politic::Sabotage ? businessSpoiled(pp.place.name) : farmBurned(pp.place.name))) pool.push_back(&pp);
        if (pool.empty()) return std::nullopt;
        const PoliticPlace& pp = *pool[static_cast<std::size_t>(polRng_.range(0, static_cast<int>(pool.size()) - 1))];
        e.spot = pp.place;
        e.subject = pp.place.name;
        if (Outfit* owner = outfitByKey(pp.owner); owner && owner->present()) e.against = owner->id;
        e.who = kind == Politic::FarmBurning ? std::format("the family at {}", pp.place.name) : pp.place.name;
        setParty(pickParty(o.id, def.officers, def.soldiers, e.from));
        if (!leadOf(e)) return std::nullopt;
        e.unnamed = def.unnamed;
        break;
    }
    case Politic::Brawl:
    case Politic::Insult:
    case Politic::Stall: {
        // The feud: one clan against the other (the data names both; whoever planned it is the doer).
        Outfit* other = nullptr;
        for (const auto& k : { std::string("battleborn"), std::string("graymane") })
            if (Outfit* f = outfitByKey(k); f && f->present() && f->id != o.id) other = f;
        if (!other) return std::nullopt;
        e.against = other->id;
        const auto& places = kind == Politic::Brawl ? d.inns : d.squares;
        auto it = places.find("Whiterun");
        if (it == places.end()) return std::nullopt;
        e.spot = it->second.place;
        setParty(pickParty(o.id, def.officers, def.soldiers, e.from));
        if (!leadOf(e)) return std::nullopt;
        if (kind == Politic::Stall) {
            e.who = std::format("a stallholder who sells to {}", other->name);
            e.unnamed = def.unnamed;
        } else {
            auto foes = pickParty(other->id, 0, 1, e.from);
            if (foes.empty()) return std::nullopt;
            e.target = foes.front();
            e.victims = foes;
        }
        break;
    }
    case Politic::ChiefChallenge: {
        auto sh = d.strongholds.find(o.key);
        Person* chief = person(o.leader);
        if (sh == d.strongholds.end() || !chief || !chief->active() || busy(chief->id, e.from)) return std::nullopt;
        // The hungriest of the clan's officers: a hothead or a proud one, quick to violence.
        PersonId best = kNoPerson;
        float bestScore = 0.25f;
        for (PersonId id : roster(o.id)) {
            const Person& p = people_.at(id);
            if (id == chief->id || p.tier == Tier::Soldier || !canHarm(p) || p.crippled || busy(id, e.from)) continue;
            float s = p.traits.violence * 0.5f + polRng_.unit() * 0.4f;
            if (p.temper == Temper::Hothead || p.temper == Temper::Proud || p.temper == Temper::Greedy) s += 0.35f;
            if (p.temper == Temper::Coward || p.temper == Temper::Loyal) s -= 0.5f;
            if (s > bestScore) {
                bestScore = s;
                best = id;
            }
        }
        if (!best) return std::nullopt;
        e.spot = sh->second.place;
        e.target = chief->id;
        setParty({ best });
        e.announced = true;  // word of a challenge travels
        break;
    }
    case Politic::Outcast: {
        auto sh = d.strongholds.find(o.key);
        if (sh == d.strongholds.end()) return std::nullopt;
        e.spot = sh->second.place;
        // An orc with nowhere to go: no outfit, or out of the life, from anywhere in Skyrim.
        std::vector<PersonId> pool;
        for (PersonId id : sortedIds(people_)) {  // id order: a loaded world walks it the same (world.h)
            const auto& p = people_.at(id);
            if (p.race == Race::Orsimer && p.alive && !p.jailed && !p.captive && (p.outfit == kNoOutfit || p.quit) && canHarm(p) && !busy(id, e.from))
                pool.push_back(id);
        }
        std::ranges::sort(pool);
        if (!pool.empty() && polRng_.chance(0.5f)) {
            e.target = pool[static_cast<std::size_t>(polRng_.range(0, static_cast<int>(pool.size()) - 1))];
            e.who = people_.at(e.target).displayName();
        } else {
            e.who = polRng_.chance(0.5f) ? "an outcast from another stronghold" : "a wandering orc with no clan";
        }
        setParty(pickParty(o.id, 0, def.soldiers, e.from));
        break;
    }
    case Politic::Poachers: {
        auto sh = d.strongholds.find(o.key);
        if (sh == d.strongholds.end()) return std::nullopt;
        e.spot = sh->second.place;
        e.who = "poachers";
        setParty(pickParty(o.id, def.officers, def.soldiers, e.from));
        if (!leadOf(e)) return std::nullopt;
        break;
    }
    case Politic::Song: {
        // What is worth a song: the player's great deeds, the most feared nemeses, a death on the block.
        struct Subject {
            PersonId about = kNoPerson;
            bool player = false;
            std::string name, deed, hold;
            float score = 0;
        };
        std::vector<Subject> subjects;
        const std::int64_t since = now_ - std::int64_t{ rp::kSongSubjectsDays } * kHoursPerDay;
        auto sung = [&](const Subject& s) {
            return std::ranges::any_of(ballads_, [&](const Ballad& b) { return b.about == s.about && b.aboutPlayer == s.player && b.deed == s.deed; }) ||
                   std::ranges::any_of(planned_, [&](const PlannedEvent& p) {
                       return pendingEvent(p) && p.kind == "song" && p.target == s.about && (p.won == 1) == s.player && p.detail == s.deed;
                   });
        };
        std::string stranger = titleFor("", kNoOutfit);
        if (stranger.empty()) stranger = "the Stranger";
        for (const auto& ce : chronicle_) {
            if (ce.hour < since) continue;
            Subject s;
            s.hold = ce.hold;
            if (ce.player && ce.kind == EventKind::WipedOut) {
                const Outfit* w = outfit(ce.a);
                s.player = true;
                s.name = stranger;
                s.deed = std::format("broke {} for good", w ? w->name : std::string("a whole band"));
                s.score = 3;
            } else if (ce.player && ce.kind == EventKind::Killed && !ce.people.empty()) {
                const Person* v = person(ce.people.front());
                if (!v || v->tier > Tier::Lieutenant) continue;  // songs are about chiefs and captains
                const Outfit* vo = outfit(v->outfit);
                s.player = true;
                s.name = stranger;
                s.deed = std::format("cut down {}{}", v->displayName(), vo ? " of " + vo->name : std::string{});
                s.score = v->tier == Tier::Leader ? 2.5f : 1.5f;
            } else if (ce.kind == EventKind::Execution && !ce.people.empty()) {
                const Person* v = person(ce.people.front());
                if (!v) continue;
                s.about = v->id;
                s.name = v->displayName();
                s.deed = "went to the block with his head high";
                s.score = 1.2f;
            } else {
                continue;
            }
            if (!sung(s)) subjects.push_back(std::move(s));
        }
        for (const auto& [id, p] : people_) {
            if (!p.nemesis || !p.alive) continue;
            Subject s;
            s.about = id;
            s.name = p.displayName();
            s.hold = p.lastSeenHold;
            s.deed = p.beatPlayer > 0 ? std::format("beat {} and lived to boast of it", stranger)
                                      : std::format("swore to see {} dead", stranger);
            s.score = 1.0f + static_cast<float>(p.beatPlayer) + fameOf(id) / 50.0f + (p.hate == Hate::Murderous ? 0.5f : 0.0f);
            if (!sung(s)) subjects.push_back(std::move(s));
        }
        if (subjects.empty()) return std::nullopt;
        std::ranges::stable_sort(subjects, [](const Subject& a, const Subject& b) { return a.score > b.score; });
        const Subject& s = subjects.front();
        std::string town;
        auto inns = townsWith(d.inns, s.hold);
        if (inns.empty() && !d.inns.empty()) {
            for (const auto& [t, pp] : d.inns) inns.push_back(t);
        }
        if (inns.empty()) return std::nullopt;
        town = polRng_.pick(inns);
        e.spot = d.inns.at(town).place;
        e.target = s.about;
        e.won = s.player ? 1 : 0;
        e.who = s.name;
        e.detail = s.deed;
        std::string title = d.songTitles.empty() ? "The Ballad of {subject}" : polRng_.pick(d.songTitles);
        title = replaceAll(replaceAll(title, "{subject}", s.name), "{place}", e.spot.town.empty() ? e.spot.hold : e.spot.town);
        e.subject = capital(title);
        setParty(pickParty(o.id, def.officers, def.soldiers, e.from));
        if (!leadOf(e)) return std::nullopt;
        e.announced = true;
        break;
    }
    case Politic::Skooma: {
        std::vector<std::string> towns;
        for (const auto& [t, pp] : d.caravanCamps)
            if (inHolds(&o, pp.place.hold)) towns.push_back(t);
        if (towns.empty()) return std::nullopt;
        const std::string town = polRng_.pick(towns);
        e.spot = d.caravanCamps.at(town).place;
        e.spot.town = town;
        e.who = "a skooma dealer";
        setParty(pickParty(o.id, def.officers, def.soldiers, e.from));
        if (!leadOf(e)) return std::nullopt;
        e.unnamed = def.unnamed;
        break;
    }
    case Politic::GateRefused: {
        std::vector<std::string> towns;
        for (const auto& [t, pp] : d.gates)
            if (inHolds(&o, pp.place.hold)) towns.push_back(t);
        if (towns.empty()) return std::nullopt;
        e.spot = d.gates.at(polRng_.pick(towns)).place;
        setParty(pickParty(o.id, def.officers, def.soldiers, e.from));
        if (!leadOf(e)) return std::nullopt;
        break;
    }
    case Politic::CaravanRaid: {
        // o is the caravans. The raiders: an outlaw band holding that ground, or bandits without a name.
        const std::string hold = pickHold(def.holds.empty() ? o.holds : def.holds, [&](const std::string& h) { return inHolds(&o, h); });
        if (hold.empty()) return std::nullopt;
        e.spot = roadIn(hold);
        e.against = o.id;
        e.outfit = kNoOutfit;
        for (const auto& k : def.outfits)
            if (Outfit* b = outfitByKey(k); b && b->present() && inHolds(b, hold)) e.outfit = b->id;
        if (e.outfit != kNoOutfit) setParty(pickParty(e.outfit, def.officers, def.soldiers, e.from));
        e.unnamed = def.unnamed;
        auto riders = pickParty(o.id, 0, 1, e.from);
        e.victims = riders;
        e.target = riders.empty() ? kNoPerson : riders.front();
        e.who = "a Khajiit caravan";
        break;
    }
    default: return std::nullopt;
    }

    e.verb = c.fill(def.verb, e);
    e.rumour = def.rumour.empty() ? std::string{} : c.fill(def.rumour, e);
    if (!e.rumour.empty()) e.announced = true;
    return planEvent(std::move(e)).id;
}

std::optional<PlannedId> World::planExecution(PersonId prisoner) {
    const PoliticsData& d = data_.politics;
    const PoliticDef& def = d.def(Politic::Execution);
    Outfit* legion = outfitByKey("legion");
    Person* p = person(prisoner);
    if (!d.loaded || !def.present || !settings_.politics.on(Politic::Execution) || !legion || !legion->present() || !p || !canHarm(*p)) return std::nullopt;
    auto at = d.executions.find(legion->key);
    if (at == d.executions.end()) return std::nullopt;
    for (const auto& e : planned_)
        if (pendingEvent(e) && e.kind == "execution" && e.target == prisoner) return std::nullopt;
    PolCtx c{ *this, d };
    PlannedEvent e;
    e.kind = "execution";
    e.outfit = legion->id;
    e.against = p->outfit;
    e.target = prisoner;
    e.spot = at->second.place;
    const std::int64_t day = now_ - now_ % kHoursPerDay + std::int64_t{ std::max(1, def.leadDays) } * kHoursPerDay;
    e.from = day + def.fromHour;
    e.until = day + def.toHour;
    e.actors = pickParty(legion->id, def.officers, def.soldiers, e.from);
    e.unnamed = def.unnamed;
    e.announced = true;
    e.verb = c.fill(def.verb, e);
    e.rumour = c.fill(def.rumour, e);
    return planEvent(std::move(e)).id;
}

void World::politicsDaily() {
    if (historyMode_ || !settings_.politics.enabled || !data_.politics.loaded) return;
    const PoliticsData& d = data_.politics;
    const float rate = std::max(0.0f, settings_.politics.rate);
    const bool war = wartime();
    // Songs travel; shrines are found and torn down; old marks fade.
    for (auto& b : ballads_) {
        if (b.holds.size() >= data_.holds.size() || !polRng_.chance(rp::kSongSpreadDaily)) continue;
        std::vector<std::string> rest;
        for (const auto& h : data_.holds)
            if (std::ranges::find(b.holds, h) == b.holds.end()) rest.push_back(h);
        if (rest.empty()) continue;
        b.holds.push_back(polRng_.pick(rest));
        ++b.sung;
        if (b.aboutPlayer) renown_[b.holds.back()] = std::min(rules::kRenownMax, renown_[b.holds.back()] + 1.0f);
    }
    for (auto& s : shrines_) {
        if (s.torn || !polRng_.chance(rp::kShrineTornDaily)) continue;
        s.torn = true;
        s.tornAt = now_;
        const Outfit* thalmor = outfitByKey("thalmor");
        log(EventKind::Unrest, std::format("{} found the Talos shrine in {} and tore it down.", thalmor && thalmor->present() ? "Thalmor Justiciars" : "The Legion", s.town),
            {}, thalmor ? thalmor->id : kNoOutfit, kNoOutfit, s.hold);
    }
    std::erase_if(shrines_, [&](const TalosShrine& s) { return s.torn && now_ - s.tornAt > 60 * kHoursPerDay; });
    std::erase_if(spoiled_, [&](const auto& kv) { return kv.second <= now_; });
    std::erase_if(burned_, [&](const auto& kv) { return kv.second <= now_; });
    std::erase_if(alarm_, [&](const auto& kv) { return kv.second <= now_; });
    std::erase_if(bought_, [&](const auto& kv) { const Person* p = person(kv.first); return !p || !p->alive; });
    std::erase_if(prisoners_, [&](PersonId id) { const Person* p = person(id); return !p || !p->alive || !p->jailed; });

    // Plan what each outfit means to do next.
    for (int i = 0; i < static_cast<int>(Politic::Count); ++i) {
        const Politic kind = static_cast<Politic>(i);
        const PoliticDef& def = d.def(kind);
        if (!def.present || kind == Politic::Execution || def.everyDays <= 0 || !settings_.politics.on(kind)) continue;
        for (const auto& key : kind == Politic::CaravanRaid ? def.against : def.outfits) {
            Outfit* o = outfitByKey(key);
            if (!o || !o->present()) continue;
            float chance = rate / def.everyDays;
            switch (kind) {
            case Politic::Speech: chance *= war ? 1.0f : 0.3f; break;
            case Politic::CourierAmbush: if (!war) chance = 0; break;
            case Politic::PrisonerWagon: chance *= prisoners_.empty() ? 0.6f : 1.6f; break;
            default: break;
            }
            if (chance > 0 && polRng_.chance(std::min(1.0f, chance))) (void)planPolitic(kind, o->id);
        }
    }
}

void World::politicsHourly() {
    for (auto it = releaseAt_.begin(); it != releaseAt_.end();) {
        if (it->second > now_) {
            ++it;
            continue;
        }
        if (Person* p = person(it->first); p && p->alive && p->jailed) p->jailed = false;
        it = releaseAt_.erase(it);
    }
}

// ---- resolving --------------------------------------------------------------------------------------------------

bool World::politicsStillOn(const PlannedEvent& e) const {
    Politic kind;
    if (!politicOf(e, kind)) return false;
    if (!settings_.politics.on(kind)) return false;
    if (const Outfit* o = outfit(e.outfit); e.outfit != kNoOutfit && (!o || !o->present())) return false;
    if (leadOf(e)) {
        const Person* l = person(leadOf(e));
        if (!l || !l->active()) return false;
    }
    if (e.target) {
        const Person* t = person(e.target);
        if (!t || !t->alive) return false;
        if (kind == Politic::Execution && !t->jailed) return false;  // he got away
        if (kind == Politic::ChiefChallenge) {
            const Outfit* o = outfit(e.outfit);
            if (!o || o->leader != e.target || !t->active()) return false;
        }
        if ((kind == Politic::Brawl || kind == Politic::Insult || kind == Politic::Bribe) && !t->active()) return false;
    }
    if (kind == Politic::Outcast && e.target) {
        const Person* t = person(e.target);
        if (!t || !t->alive || t->jailed || (t->outfit != kNoOutfit && !t->quit)) return false;
    }
    return true;
}

float World::politicChance(const PlannedEvent& e) const {
    Politic kind;
    if (!politicOf(e, kind)) return 0;
    const PoliticsData& d = data_.politics;
    float watch = 0.5f;
    if (auto it = d.watch.find(e.spot.hold); it != d.watch.end()) watch = it->second;
    // The Legion on alert after an ambush or an execution in that hold.
    if (auto a = alarm_.find(e.spot.hold); a != alarm_.end() && a->second > now_ && kind != Politic::Execution) watch = std::min(1.0f, watch + 0.25f);
    // Guards in the doers' pocket look the other way.
    for (const auto& [id, by] : bought_)
        if (by == e.outfit && by != kNoOutfit)
            if (const Person* g = person(id); g && g->alive)
                if (const Outfit* go = outfit(g->outfit); go && std::ranges::find(go->holds, e.spot.hold) != go->holds.end()) watch *= 0.4f;
    auto holds = [&](const char* key) {
        const Outfit* o = const_cast<World*>(this)->outfitByKey(key);
        return o && o->present() && std::ranges::find(o->holds, e.spot.hold) != o->holds.end();
    };
    auto leans = [&](const char* key) {
        auto it = d.sympathy.find(e.spot.town);
        return it != d.sympathy.end() && it->second == key;
    };
    switch (kind) {
    case Politic::Speech: return 1.0f - (holds("legion") && !holds("stormcloaks") ? rp::kSpeechStoppedImperial * watch : rp::kSpeechStoppedElsewhere);
    case Politic::CourierAmbush: return rp::kAmbushSuccess;
    case Politic::Shrine: return std::clamp(rp::kShrineSuccess - watch * 0.4f + (leans("stormcloaks") ? 0.1f : 0.0f), 0.1f, 0.95f);
    case Politic::PrisonerWagon: return 1.0f - rp::kWagonRescue * (holds("stormcloaks") ? 1.5f : 1.0f);
    case Politic::TaxCollection: return 1.0f - rp::kTaxRobbed * (leans("stormcloaks") ? 2.0f : 1.0f);
    case Politic::Execution: return 1.0f - rp::kExecutionRescue;
    case Politic::Bribe: {
        const Person* t = person(e.target);
        return t && (t->hasQuirk(QHonest) || t->temper == Temper::Loyal) ? 0.3f : rp::kBribeSuccess;
    }
    case Politic::Sabotage: return std::clamp(rp::kSabotageSuccess - watch * 0.5f, 0.1f, 0.95f);
    case Politic::FarmBurning: return std::clamp(rp::kBurnSuccess - watch * 0.5f, 0.1f, 0.95f);
    case Politic::Brawl: return 1.0f - rp::kBrawlBrokenUp * watch;
    case Politic::Insult: return 1.0f;
    case Politic::Stall: return std::clamp(rp::kStallSuccess - watch * 0.2f, 0.1f, 0.95f);
    case Politic::ChiefChallenge: return 1.0f;
    case Politic::Outcast: return rp::kOutcastTakenIn;
    case Politic::Poachers: return rp::kPoachersDriven;
    case Politic::Song: return 0.97f;
    case Politic::Skooma: return 1.0f - rp::kSkoomaCaught * watch;
    case Politic::GateRefused: return 1.0f - rp::kGateLetIn;
    case Politic::CaravanRaid: return rp::kRaidSuccess;
    default: return 0.5f;
    }
}

void World::politicsResolve(PlannedEvent& e) {
    // Its own draw (world seed and event id): the outcome never hangs on what else ended that hour.
    Rng fate(mix(seed_, 0x9E3779B97F4A7C15ULL ^ e.id), 0x2C1B3C6DULL);
    applyPolitic(e, fate.chance(politicChance(e)), nullptr);
}

void World::politicsResolveLive(PlannedEvent& e, const PoliticsReport& r) {
    Politic kind;
    if (!politicOf(e, kind)) return;
    if (r.playerLeft) {  // it ran its course without him
        applyPolitic(e, polRng_.chance(politicChance(e)), &r);
        return;
    }
    bool happened = true;
    const bool doersBeaten = r.doers > 0 && r.doersDown >= r.doers;
    const bool victimsBeaten = r.victims > 0 && r.victimsDown >= r.victims;
    switch (kind) {
    case Politic::ChiefChallenge:
        // Who walked away decides it; the player striking either side spoils the honour of it, not the result.
        e.won = r.victimsDown > 0 && r.doersDown == 0 ? 1 : (r.doersDown > 0 ? 2 : 0);
        happened = e.won != 0 || !r.playerStopped;
        break;
    case Politic::Brawl:
        e.won = r.doersDown > r.victimsDown ? 2 : (r.victimsDown > r.doersDown ? 1 : 0);
        happened = !(r.playerStopped && r.doersDown == 0 && r.victimsDown == 0);
        break;
    case Politic::Execution:
        happened = !(r.playerStopped || (r.captives > 0 && r.captivesDown == 0 && r.doersDown > 0));
        break;
    case Politic::CourierAmbush:
    case Politic::CaravanRaid:
    case Politic::Poachers:
        happened = !(doersBeaten || (r.playerStopped && !victimsBeaten));
        break;
    default: happened = !(r.playerStopped || doersBeaten); break;
    }
    applyPolitic(e, happened, &r);
}

void World::applyPolitic(PlannedEvent& e, bool happened, const PoliticsReport* live) {
    Politic kind;
    if (!politicOf(e, kind)) return;
    const PoliticsData& d = data_.politics;
    const PoliticDef& def = d.def(kind);
    PolCtx c{ *this, d };
    Outfit* o = outfit(e.outfit);
    Outfit* a = outfit(e.against);
    const std::string& hold = e.spot.hold;
    std::vector<PersonId> who = e.actors;
    if (e.target) who.push_back(e.target);
    auto kill = [&](PersonId id) {
        Person* p = person(id);
        if (!p || !canHarm(*p)) return false;
        recordDeath(id, false, hold);
        return !p->alive;
    };
    auto jail = [&](PersonId id, bool legionHands) {
        Person* p = person(id);
        if (!p || !canHarm(*p) || !p->active()) return false;
        p->jailed = true;
        if (legionHands && p->outfit != kNoOutfit && outfits_[p->outfit].key == "stormcloaks" && std::ranges::find(prisoners_, id) == prisoners_.end())
            prisoners_.push_back(id);
        return true;
    };
    auto relate = [&](Outfit* x, Outfit* y, float by) {
        if (x && y && x->id != y->id) relation(x->id, y->id).value = std::clamp(relation(x->id, y->id).value + by, -100.0f, 100.0f);
    };
    auto holdGuard = [&]() -> Outfit* {
        for (auto& g : outfits_)
            if (g.present() && g.key.rfind("hold_", 0) == 0 && g.holds.size() == 1 && g.holds[0] == hold) return &g;
        return nullptr;
    };
    Outfit* legion = outfitByKey("legion");
    Outfit* sons = outfitByKey("stormcloaks");
    std::string extra;  // added to the chronicle line

    switch (kind) {
    case Politic::Speech:
        if (happened && o) {
            int n = polRng_.range(rp::kSpeechRecruitsMin, rp::kSpeechRecruitsMax);
            if (auto s = d.sympathy.find(e.spot.town); s != d.sympathy.end()) n += s->second == o->key ? 1 : (s->second == "legion" ? -1 : 0);
            n = std::max(0, std::min(n, o->menCap - o->men));
            o->men += n;
            if (politicsHooks_.recruit) n += politicsHooks_.recruit(o->id, leadOf(e), hold, e.spot.town);  // npc-recruitment's named recruits
            e.value = n;
            relate(o, legion, -1);
        } else if (!happened) {
            const bool imperial = legion && std::ranges::find(legion->holds, hold) != legion->holds.end();
            if (imperial && leadOf(e) && jail(leadOf(e), true)) extra = " He was thrown in the cells.";
        }
        break;
    case Politic::CourierAmbush:
        if (happened) {
            if (a) a->supplies = std::max(0, a->supplies - 3);
            relate(o, a, -2);
            alarm_[hold] = now_ + std::int64_t{ rp::kAlarmDays } * kHoursPerDay;
        } else if (!e.actors.empty()) {
            const PersonId unlucky = e.actors[static_cast<std::size_t>(polRng_.range(0, static_cast<int>(e.actors.size()) - 1))];
            if (polRng_.chance(rp::kAmbushCaptured)) {
                if (jail(unlucky, true)) extra = std::format(" {} was taken alive.", people_.at(unlucky).displayName());
            } else if (polRng_.chance(0.3f) && kill(unlucky)) {
                extra = std::format(" {} was killed.", people_.at(unlucky).displayName());
            }
        }
        break;
    case Politic::Shrine:
        if (happened) {
            std::erase_if(shrines_, [&](const TalosShrine& s) { return s.town == e.spot.town; });
            shrines_.push_back({ e.spot.town, hold, now_, leadOf(e), false, 0 });
            for (PersonId id : sortedIds(people_)) {  // id order: a loaded world walks it the same (world.h)
                auto& p = people_.at(id);
                if (p.active() && p.faith == "Talos" && p.homeHold == hold) p.stress = std::max(0.0f, p.stress - 0.05f);
            }
        } else if (leadOf(e)) {
            jail(leadOf(e), legion && std::ranges::find(legion->holds, hold) != legion->holds.end());
        }
        break;
    case Politic::PrisonerWagon:
        if (happened) {
            // At Castle Dour: some are sent to the block.
            for (PersonId id : e.victims) {
                Person* p = person(id);
                if (!p || !p->alive) continue;
                if (std::ranges::find(prisoners_, id) == prisoners_.end()) prisoners_.push_back(id);
                if (polRng_.chance(rp::kExecutionChance)) (void)planExecution(id);
            }
        } else {
            for (PersonId id : e.victims)
                if (Person* p = person(id); p && p->alive) {
                    p->jailed = false;
                    std::erase(prisoners_, id);
                }
            relate(sons, legion, -2);
        }
        break;
    case Politic::TaxCollection:
        if (happened && o) {
            e.value = polRng_.range(rp::kTaxMin, rp::kTaxMax);
            o->money += e.value;
        } else if (!happened && sons && sons->present()) {
            e.value = polRng_.range(rp::kTaxMin, rp::kTaxMax);
            sons->money += e.value;
            relate(sons, legion, -1);
            extra = " Stormcloaks took the chest on the road.";
        }
        break;
    case Politic::Execution:
        if (happened) {
            if (e.target && kill(e.target)) {
                relate(a ? a : sons, o, -4);
                alarm_[hold] = now_ + std::int64_t{ rp::kAlarmDays } * kHoursPerDay;
            } else {
                happened = false;  // never a lore leader or a protected seat: he is kept in the cells instead
            }
            std::erase(prisoners_, e.target);
        } else if (Person* t = person(e.target); t && t->alive) {
            t->jailed = false;
            std::erase(prisoners_, e.target);
        }
        break;
    case Politic::Bribe:
        if (happened && o) {
            const int cost = std::min(o->money, polRng_.range(rp::kBribeCostMin, rp::kBribeCostMax));
            o->money -= cost;
            e.value = cost;
            bought_[e.target] = o->id;
            relate(o, a, 4);
        } else {
            relate(o, a, -3);
        }
        break;
    case Politic::Sabotage:
        if (happened) {
            spoiled_[e.subject] = now_ + std::int64_t{ polRng_.range(rp::kSpoiledDaysMin, rp::kSpoiledDaysMax) } * kHoursPerDay;
            if (a) {
                e.value = std::min(a->money, 200);
                a->money -= e.value;
                relate(a, o, -3);
            }
        } else if (leadOf(e)) {
            if (jail(leadOf(e), false)) releaseAt_[leadOf(e)] = now_ + std::int64_t{ polRng_.range(2, 6) } * kHoursPerDay;  // Maven buys him out
        }
        break;
    case Politic::FarmBurning:
        if (happened) {
            burned_[e.subject] = now_ + std::int64_t{ rp::kBurnedDays } * kHoursPerDay;
            if (polRng_.chance(rp::kBurnFarmhandDies)) extra = " A farmhand died in the flames.";
            if (Outfit* g = holdGuard(); g && boughtBy(g->leader) != e.outfit) relate(g, o, -2);
        } else if (e.actors.size() > 1 && polRng_.chance(0.3f)) {
            if (kill(e.actors.back())) extra = std::format(" {} was killed.", people_.at(e.actors.back()).displayName());
        }
        break;
    case Politic::Brawl:
        if (happened) {
            // Who came off worse: decided live by who went down, else by temper and luck.
            Person* l = person(leadOf(e));
            Person* t = person(e.target);
            if (e.won == 0 && l && t) e.won = (l->traits.violence + polRng_.signedUnit()) >= (t->traits.violence + polRng_.signedUnit()) ? 1 : 2;
            Person* loser = e.won == 1 ? t : l;
            if (loser) {
                e.who = loser->displayName();
                loser->stress = std::min(1.0f, loser->stress + 0.1f);
                loser->memories.push_back({ now_, std::format("beaten in a brawl at {}", e.spot.name), 0.3f });
            }
            if (polRng_.chance(rp::kBrawlJailed))
                for (PersonId id : { leadOf(e), e.target })
                    if (jail(id, false)) releaseAt_[id] = now_ + rp::kBrawlJailHours;
            relate(o, a, -2);
        } else {
            relate(o, a, -1);
        }
        break;
    case Politic::Insult:
        if (Person* l = person(leadOf(e)); l && e.target) {
            if (!std::ranges::any_of(l->bonds, [&](const Bond& b) { return b.other == e.target && b.kind == BondKind::Rival; }))
                l->bonds.push_back({ BondKind::Rival, e.target });
            if (Person* t = person(e.target); t && !std::ranges::any_of(t->bonds, [&](const Bond& b) { return b.other == leadOf(e) && b.kind == BondKind::Rival; }))
                t->bonds.push_back({ BondKind::Rival, leadOf(e) });
        }
        relate(o, a, -1);
        break;
    case Politic::Stall:
        if (happened) {
            if (a) a->money = std::max(0, a->money - 30);
            if (o) o->money += 20;
            relate(o, a, -2);
        }
        break;
    case Politic::ChiefChallenge: {
        Person* chal = person(leadOf(e));
        Person* chief = person(e.target);
        if (!chal || !chief || !o) break;
        if (e.won == 0) {
            if (untouchable(*chief) || !canHarm(*chief)) {
                e.won = 2;  // a locked lore chief never falls off-screen: the challenger dies
            } else {
                auto might = [&](const Person& p) {
                    return (p.tier == Tier::Leader ? 0.3f : 0.0f) + static_cast<float>(p.might) * 0.1f + p.traits.violence * 0.3f +
                           rules::lv::kChallengeSkillEdge * static_cast<float>(fightingSkill(p)) -

                           (p.age(dateOf(now_).year) > 55 ? 0.3f : 0.0f) + polRng_.unit();
                };
                e.won = might(*chal) > might(*chief) ? 1 : 2;
            }
        }
        Person* winner = e.won == 1 ? chal : chief;
        Person* loser = e.won == 1 ? chief : chal;
        e.who = winner->displayName();
        e.subject = loser->displayName();
        if (canHarm(*loser)) levelKill(*winner, *loser, " in a challenge for the chief's seat");  // before the dead man is gone
        const bool died = kill(loser->id) || !loser->alive;
        if (e.won == 1 && died) {
            o->leader = chal->id;
            chal->tier = Tier::Leader;
            log(EventKind::NewLeader, std::format("{} is chief of {} now, by right of combat.", chal->displayName(), o->name), { chal->id }, o->id, kNoOutfit, hold);
        } else if (e.won == 1) {
            e.won = 2;  // the old chief could not be killed (protected): the challenge failed after all
            e.who = chief->displayName();
            e.subject = chal->displayName();
            kill(chal->id);
        }
        happened = true;
        break;
    }
    case Politic::Outcast:
        if (happened && o && !remnantFull(*o)) {
            if (Person* p = person(e.target)) {
                if (politicsHooks_.joined) {
                    politicsHooks_.joined(p->id, o->id);
                } else {
                    p->outfit = o->id;
                    p->tier = Tier::Soldier;
                    p->quit = false;
                }
                p->story.push_back({ dateOf(now_).year, std::format("was taken in by {}", o->name) });
            } else {
                o->men = std::min(o->menCap, o->men + 1);
            }
        }
        break;
    case Politic::Poachers:
        if (happened) {
            e.value = polRng_.range(0, 2);
        } else if (o) {
            o->supplies = std::max(0, o->supplies - 2);
        }
        break;
    case Politic::Song:
        if (happened) {
            Ballad b;
            b.id = nextBallad_++;
            b.title = e.subject;
            b.bard = leadOf(e);
            b.about = e.target;
            b.aboutPlayer = e.won == 1;
            b.deed = e.detail;
            b.made = now_;
            b.holds = { hold };
            b.sung = 1;
            // The verses: a fixed draw for this event, so the song heard live is the song remembered.
            Rng local(mix(seed_, e.id), 0x2545F4914F6CDD1DULL);
            std::vector<std::string> pool = d.songVerses;
            for (int i = 0; i < 3 && !pool.empty(); ++i) {
                const auto at = static_cast<std::size_t>(local.range(0, static_cast<int>(pool.size()) - 1));
                std::string v = replaceAll(replaceAll(replaceAll(pool[at], "{subject}", e.who), "{deed}", e.detail), "{place}",
                                           e.spot.town.empty() ? hold : e.spot.town);
                b.verses.push_back(capital(v));
                pool.erase(pool.begin() + static_cast<std::ptrdiff_t>(at));
            }
            if (b.aboutPlayer) {
                renown_[hold] = std::min(rules::kRenownMax, renown_[hold] + 2.0f);
                if (politicsHooks_.songOfPlayer) politicsHooks_.songOfPlayer(b);
            }
            ballads_.push_back(std::move(b));
            if (ballads_.size() > 60) ballads_.erase(ballads_.begin());
        }
        break;
    case Politic::Skooma:
        if (happened && o) {
            o->money += 120;
            if (polRng_.chance(0.25f)) {
                std::vector<PersonId> pool;
                for (PersonId id : sortedIds(people_)) {  // id order: a loaded world walks it the same (world.h)
                    const auto& p = people_.at(id);
                    if (p.active() && p.homeHold == hold && p.outfit == kNoOutfit && canHarm(p) && !p.hasQuirk(QSkoomaFiend)) pool.push_back(id);
                }
                std::ranges::sort(pool);
                if (!pool.empty()) people_.at(polRng_.pick(pool)).quirks |= QSkoomaFiend;
            }
        } else if (o) {
            o->money = std::max(0, o->money - 50);
            if (leadOf(e) && polRng_.chance(0.5f)) jail(leadOf(e), false);
            relate(holdGuard(), o, -2);
        }
        break;
    case Politic::GateRefused:
        relate(holdGuard(), o, happened ? -1.0f : 1.0f);
        break;
    case Politic::CaravanRaid:
        if (happened && a) {
            e.value = std::min(a->money, polRng_.range(100, 300));
            a->money -= e.value;
            if (o) o->money += e.value / 2;
            if (e.target && polRng_.chance(rp::kRaidKhajiitDies) && kill(e.target)) extra = std::format(" {} was killed.", people_.at(e.target).displayName());
        } else if (!happened && !e.actors.empty() && polRng_.chance(0.4f)) {
            if (kill(e.actors.front())) extra = std::format(" {} was killed.", people_.at(e.actors.front()).displayName());
        }
        break;
    default: break;
    }

    // The player's hand in it, when he was there.
    if (live && !live->playerLeft) {
        e.foiledByPlayer = live->playerStopped && !happened;
        e.playerJoined = live->playerJoined;
        const std::string origin = std::format("{} at {}", e.verb.empty() ? e.kind : e.verb, e.spot.name);
        Outfit* saved = a ? a : holdGuard();
        if (live->playerStopped) {
            if (o && !o->power()) o->playerHeat = std::min(100.0f, o->playerHeat + 8.0f);
            if (saved && saved != o) owe(Party::outfit(saved->id), Party::player(), FavourKind::Service, kind == Politic::Execution ? 25.0f : 10.0f, origin);
        }
        if (live->playerJoined) {
            if (o) owe(Party::outfit(o->id), Party::player(), FavourKind::Service, 5.0f, origin);
            if (a && !a->power()) a->playerHeat = std::min(100.0f, a->playerHeat + 8.0f);
        }
    }

    // The chronicle, and what is left to find.
    std::string text = c.fill(happened ? def.done : def.stopped, e);
    if (!text.empty()) text += extra;
    auto evidence = fillAll(c, happened ? def.evidence : def.evidenceStopped, e);
    if (!text.empty()) log(chronicleKind(kind), text, who, e.outfit, e.against, hold, live && (live->playerStopped || live->playerJoined));
    closePolitic(e, happened, std::move(text), evidence, def.evidenceDays);
}

// ---- live: who stands in front of the player ----------------------------------------------------------------------

PoliticsCast World::castOf(const PlannedEvent& e, std::vector<std::string>* linesOut, std::string* textOut) const {
    PoliticsCast c;
    Politic kind;
    if (!politicOf(e, kind)) return c;
    const PoliticsData& d = data_.politics;
    const PoliticDef& def = d.def(kind);
    PolCtx pc{ const_cast<World&>(*this), d };
    c.direction = def.direction;
    c.place = e.spot.name;
    std::vector<std::string> lines;
    auto named = [&](PersonId id, const std::string& role, int side) {
        const Person* p = person(id);
        if (!p || !p->active()) return;
        PoliticsMember m;
        m.person = id;
        m.outfit = p->outfit;
        m.race = p->race;
        m.female = p->female;
        m.name = p->displayName();
        m.role = role;
        m.side = side;
        c.members.push_back(m);
    };
    auto unnamed = [&](const std::string& role, int side, OutfitId of, Race race, int n, bool hostile = false) {
        for (int i = 0; i < n; ++i) {
            PoliticsMember m;
            m.outfit = of;
            m.race = race;
            m.role = role;
            m.side = side;
            m.hostileToPlayer = hostile;
            auto it = d.names.find(role);
            m.name = it != d.names.end() ? it->second : capital(role);
            c.members.push_back(m);
        }
    };
    const Outfit* o = outfit(e.outfit);
    const Race ownRace = o && !o->races.empty() ? o->races.front() : Race::Nord;
    auto party = [&](const std::string& leadRole, const std::string& rest, const std::string& unnamedRole) {
        for (std::size_t i = 0; i < e.actors.size(); ++i) named(e.actors[i], i == 0 ? leadRole : rest, 0);
        unnamed(unnamedRole, 0, e.outfit, ownRace, e.unnamed);
    };
    switch (kind) {
    case Politic::Speech: party("speaker", "stormcloak", "stormcloak"); break;
    case Politic::CourierAmbush:
        party("ambusher", "ambusher", "stormcloak");
        unnamed("courier", 1, e.against, Race::Imperial, 1);
        break;
    case Politic::Shrine: party("builder", "lookout", "stormcloak"); break;
    case Politic::PrisonerWagon: {
        party("officer", "legionary", "legionary");
        int named3 = 0;
        for (PersonId v : e.victims) {
            named(v, "prisoner", 3);
            ++named3;
        }
        unnamed("prisoner", 3, e.against, Race::Nord, std::max(0, e.value - named3));
        break;
    }
    case Politic::TaxCollection:
        unnamed("collector", 0, e.outfit, Race::Imperial, 1);
        for (PersonId id : e.actors) named(id, "legionary", 0);
        break;
    case Politic::Execution:
        for (std::size_t i = 0; i < e.actors.size(); ++i) named(e.actors[i], i == 0 ? "officer" : "legionary", 0);
        unnamed("headsman", 0, e.outfit, Race::Imperial, std::max(1, e.unnamed));
        named(e.target, "condemned", 3);
        break;
    case Politic::Bribe:
        party("agent", "agent", "merc");
        named(e.target, "guard", 1);
        break;
    case Politic::Sabotage: party("agent", "agent", "merc"); break;
    case Politic::FarmBurning:
        party("merc", "merc", "merc");
        unnamed("farmhand", 1, kNoOutfit, Race::Nord, 2);
        break;
    case Politic::Brawl:
    case Politic::Insult:
        named(leadOf(e), "clansman", 0);
        named(e.target, "clansman", 1);
        break;
    case Politic::Stall:
        party("clansman", "clansman", "merc");
        unnamed("stallholder", 1, kNoOutfit, Race::Nord, 1);
        break;
    case Politic::ChiefChallenge: {
        // Only between people of the sim: a lore chief is the game's own man, and his fate is the game's.
        const Person* chief = person(e.target);
        if (!chief || untouchable(*chief)) return {};
        named(leadOf(e), "challenger", 0);
        named(e.target, "chief", 1);
        break;
    }
    case Politic::Outcast:
        for (PersonId id : e.actors) named(id, "orc", 0);
        if (e.target) named(e.target, "outcast", 1);
        else unnamed("outcast", 1, kNoOutfit, Race::Orsimer, 1);
        break;
    case Politic::Poachers:
        party("orc", "orc", "orc");
        unnamed("poacher", 1, kNoOutfit, Race::Nord, 2);
        break;
    case Politic::Song: {
        named(leadOf(e), "bard", 0);
        // The verses the bard sings are the song's own (the same draw as when it is remembered).
        Rng local(mix(seed_, e.id), 0x2545F4914F6CDD1DULL);
        std::vector<std::string> pool = d.songVerses;
        lines.push_back(std::format("\"{}\"", e.subject));
        for (int i = 0; i < 3 && !pool.empty(); ++i) {
            const auto at = static_cast<std::size_t>(local.range(0, static_cast<int>(pool.size()) - 1));
            lines.push_back(capital(replaceAll(replaceAll(replaceAll(pool[at], "{subject}", e.who), "{deed}", e.detail), "{place}",
                                                 e.spot.town.empty() ? e.spot.hold : e.spot.town)));
            pool.erase(pool.begin() + static_cast<std::ptrdiff_t>(at));
        }
        break;
    }
    case Politic::Skooma:
        party("smuggler", "smuggler", "dealer");
        break;
    case Politic::GateRefused: party("khajiit", "khajiit", "caravan"); break;
    case Politic::CaravanRaid:
        for (PersonId id : e.actors) named(id, "bandit", 0);
        unnamed("bandit", 0, e.outfit, Race::Nord, e.unnamed, true);
        for (PersonId id : e.victims) named(id, "khajiit", 1);
        unnamed("caravan", 1, e.against, Race::Khajiit, 1);
        break;
    default: break;
    }
    if (kind != Politic::Song) lines = fillAll(pc, def.lines, e);
    if (linesOut) *linesOut = std::move(lines);
    if (textOut) *textOut = pc.fill(def.text, e);
    return c;
}

std::optional<PoliticsCast> World::politicsCast(PlannedId id) const {
    const PlannedEvent* e = plannedEvent(id);
    if (!e || !isPolitic(*e)) return std::nullopt;
    return castOf(*e, nullptr, nullptr);
}

// The shared model's scene hook: how the game stages it, and how long it runs (game minutes).
void World::politicsScene(const PlannedEvent& e, PlannedScene& sc) const {
    std::vector<std::string> lines;
    std::string text;
    const PoliticsCast c = castOf(e, &lines, &text);
    sc.direction = c.direction;
    sc.lines = std::move(lines);
    sc.text = std::move(text);
    sc.unnamed = 0;  // the cast carries its own men without names
    sc.hostile = std::ranges::any_of(c.members, [](const PoliticsMember& m) { return m.hostileToPlayer; });
    const bool fight = c.direction == "ambush" || c.direction == "duel" || c.direction == "driveoff" || c.direction == "raid" ||
                       c.direction == "burn" || c.direction == "brawl";
    sc.minutes = c.direction == "execution" ? 20.0f : fight ? 80.0f : 30.0f;
}

// Ends a politics event on the shared model: its state, what happened, and what it left behind to find.
void World::closePolitic(PlannedEvent& e, bool happened, std::string text, const std::vector<std::string>& evidence, int evidenceDays) {
    e.state = happened ? PlannedState::Done : PlannedState::Foiled;
    e.outcome = text.empty() ? std::string(happened ? "It went ahead." : "It came to nothing.") : std::move(text);
    e.ended = now_;
    EvidenceKind kind = EvidenceKind::Fear;
    if (e.kind == "farm_burning" && happened) kind = EvidenceKind::Scorch;
    else if (e.kind == "sabotage" && happened) kind = EvidenceKind::Burgled;
    else if (e.kind == "shrine" || e.kind == "song") kind = EvidenceKind::Note;
    else if (e.kind == "tax_collection" || e.kind == "execution") kind = EvidenceKind::Guards;
    for (const auto& line : evidence) {
        if (line.empty()) continue;
        Evidence ev;
        ev.event = e.id;
        ev.kind = kind;
        ev.spot = e.spot;
        ev.text = line;
        ev.from = now_;
        ev.until = now_ + std::int64_t{ std::max(1, evidenceDays) } * kHoursPerDay;
        leaveEvidence(std::move(ev));
    }
}

// ---- knowable: rumours of what is coming ---------------------------------------------------------------------------

std::optional<std::string> World::plannedRumour(const std::string& hold) {
    std::vector<PlannedEvent*> pool;
    for (auto& e : planned_)
        if (e.state == PlannedState::Planned && isPolitic(e) && !e.rumour.empty() && !e.knownToPlayer && e.spot.hold == hold && e.from > now_ &&
            e.from - now_ <= rp::kRumourAheadHours)
            pool.push_back(&e);
    if (pool.empty()) return std::nullopt;
    // Asking never moves the world's own dice: the pick comes from the question itself.
    std::uint64_t h = 1469598103934665603ULL;
    for (char ch : hold) h = (h ^ static_cast<unsigned char>(ch)) * 1099511628211ULL;
    Rng local(seed_ ^ h ^ static_cast<std::uint64_t>(now_), 0x5bd1e995ULL);
    if (!local.chance(rp::kRumourChance)) return std::nullopt;
    PlannedEvent& e = *pool[static_cast<std::size_t>(local.range(0, static_cast<int>(pool.size()) - 1))];
    e.knownToPlayer = true;
    return e.rumour;
}

std::string World::windowText(std::int64_t from, std::int64_t until) const {
    const Date a = dateOf(from), b = dateOf(until);
    auto hourText = [](int h) {
        if (h == 0) return std::string("midnight");
        if (h == 12) return std::string("midday");
        return std::format("{}{}", h % 12 == 0 ? 12 : h % 12, h < 12 ? " in the morning" : (h < 18 ? " in the afternoon" : " at night"));
    };
    auto dayText = [](int d) {
        const char* suffix = (d % 10 == 1 && d != 11) ? "st" : (d % 10 == 2 && d != 12) ? "nd" : (d % 10 == 3 && d != 13) ? "rd" : "th";
        return std::format("{}{}", d, suffix);
    };
    return std::format("{}, {} of {}, from {} until {}", weekdayName(a.weekday), dayText(a.day), monthName(a.month), hourText(a.hour),
                       hourText(b.hour));
}

// ---- save ----------------------------------------------------------------------------------------------------------

void World::politicsToJson(json& root) const {
    json shrines = json::array();
    for (const auto& s : shrines_)
        shrines.push_back({ { "town", s.town }, { "hold", s.hold }, { "since", s.since }, { "by", s.builder }, { "torn", s.torn }, { "tornAt", s.tornAt } });
    json songs = json::array();
    for (const auto& b : ballads_)
        songs.push_back({ { "id", b.id }, { "title", b.title }, { "verses", b.verses }, { "bard", b.bard }, { "about", b.about }, { "player", b.aboutPlayer },
                          { "deed", b.deed }, { "made", b.made }, { "holds", b.holds }, { "sung", b.sung } });
    json bought = json::array();
    for (const auto& [id, by] : bought_) bought.push_back({ id, by });
    json release = json::array();
    for (const auto& [id, at] : releaseAt_) release.push_back({ id, at });
    root["politics"] = { { "shrines", std::move(shrines) }, { "songs", std::move(songs) }, { "nextSong", nextBallad_ }, { "prisoners", prisoners_ },
                         { "bought", std::move(bought) }, { "spoiled", spoiled_ }, { "burned", burned_ }, { "release", std::move(release) }, { "alarm", alarm_ },
                         { "rng", { polRng_.state(), polRng_.inc() } } };
    // The faction-politics fields of each politics event on the shared model (gb/planned.h), by event id.
    json events = json::array();
    for (const auto& e : planned_) {
        if (!isPolitic(e)) continue;
        json j{ { "id", e.id } };
        if (!e.victims.empty()) j["v"] = e.victims;
        if (!e.who.empty()) j["w"] = e.who;
        if (!e.subject.empty()) j["s"] = e.subject;
        if (!e.detail.empty()) j["d"] = e.detail;
        if (!e.rumour.empty()) j["r"] = e.rumour;
        if (e.value) j["n"] = e.value;
        if (e.won) j["won"] = e.won;
        const std::uint32_t fl = (e.announced ? 1u : 0u) | (e.knownToPlayer ? 2u : 0u) | (e.playerJoined ? 4u : 0u);
        if (fl) j["fl"] = fl;
        events.push_back(std::move(j));
    }
    root["politics"]["events"] = std::move(events);
}

void World::politicsFromJson(const json& root, const std::vector<OutfitId>& remap) {
    auto it = root.find("politics");
    if (it == root.end()) return;  // a save from before politics
    const json& pj = *it;
    for (const auto& j : pj.value("events", json::array()))  // after the "planned" block: the events are there already
        if (PlannedEvent* e = plannedEvent(j.value("id", PlannedId{ 0 }))) {
            e->victims = j.value("v", std::vector<PersonId>{});
            e->who = j.value("w", "");
            e->subject = j.value("s", "");
            e->detail = j.value("d", "");
            e->rumour = j.value("r", "");
            e->value = j.value("n", 0);
            e->won = j.value("won", 0);
            const std::uint32_t fl = j.value("fl", std::uint32_t{ 0 });
            e->announced = fl & 1u;
            e->knownToPlayer = fl & 2u;
            e->playerJoined = fl & 4u;
        }
    if (auto r = pj.find("rng"); r != pj.end() && r->is_array() && r->size() == 2) polRng_.restore((*r)[0], (*r)[1]);
    auto map = [&](OutfitId old) { return old < remap.size() ? remap[old] : kNoOutfit; };
    for (const auto& s : pj.value("shrines", json::array()))
        shrines_.push_back({ s.value("town", ""), s.value("hold", ""), s.value("since", std::int64_t{ 0 }), s.value("by", kNoPerson), s.value("torn", false),
                             s.value("tornAt", std::int64_t{ 0 }) });
    for (const auto& s : pj.value("songs", json::array())) {
        Ballad b;
        b.id = s.value("id", 0u);
        b.title = s.value("title", "");
        b.verses = s.value("verses", std::vector<std::string>{});
        b.bard = s.value("bard", kNoPerson);
        b.about = s.value("about", kNoPerson);
        b.aboutPlayer = s.value("player", false);
        b.deed = s.value("deed", "");
        b.made = s.value("made", std::int64_t{ 0 });
        b.holds = s.value("holds", std::vector<std::string>{});
        b.sung = s.value("sung", 0);
        ballads_.push_back(std::move(b));
    }
    nextBallad_ = pj.value("nextSong", 1u);
    prisoners_ = pj.value("prisoners", std::vector<PersonId>{});
    for (const auto& b : pj.value("bought", json::array()))
        if (b.is_array() && b.size() == 2) {
            const OutfitId by = map(b[1].get<OutfitId>());
            if (by != kNoOutfit) bought_[b[0].get<PersonId>()] = by;
        }
    spoiled_ = pj.value("spoiled", std::map<std::string, std::int64_t>{});
    burned_ = pj.value("burned", std::map<std::string, std::int64_t>{});
    for (const auto& r : pj.value("release", json::array()))
        if (r.is_array() && r.size() == 2) releaseAt_[r[0].get<PersonId>()] = r[1].get<std::int64_t>();
    alarm_ = pj.value("alarm", std::map<std::string, std::int64_t>{});
}

}  // namespace gb
