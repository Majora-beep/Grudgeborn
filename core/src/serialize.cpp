// World <-> JSON. The static data (outfits.json etc.) is not saved; only what
// changed in this save's world. Field names are stable: bump "format" on change.
#include "gb/world.h"

#include <algorithm>
#include <format>
#include <nlohmann/json.hpp>

namespace gb {

namespace {
constexpr float kPatronUnknown = -999.0f;
}  // namespace


using nlohmann::json;
constexpr int kFormat = 1;

namespace {

json personToJson(const Person& p) {
    json bonds = json::array();
    for (const auto& b : p.bonds) bonds.push_back({ static_cast<int>(b.kind), b.other });
    json mem = json::array();
    for (const auto& m : p.memories) mem.push_back({ { "h", m.hour }, { "w", m.what }, { "v", m.weight } });
    json story = json::array();
    for (const auto& s : p.story) story.push_back({ s.year, s.text });
    return {
        { "id", p.id }, { "first", p.first }, { "last", p.last }, { "epithet", p.epithet },
        { "race", static_cast<int>(p.race) }, { "female", p.female }, { "born", p.birthYear },
        { "home", p.homeHold }, { "trade", p.trade }, { "faith", p.faith },
        { "temper", static_cast<int>(p.temper) },
        { "traits", { p.traits.warmth, p.traits.violence, p.traits.wits, p.traits.piety } },
        { "quirks", p.quirks },
        { "needs", { p.needs.drink, p.needs.company, p.needs.worship, p.needs.coin, p.needs.violence } },
        { "stress", p.stress }, { "goal", { static_cast<int>(p.goal.kind), p.goal.target } },
        { "memories", mem }, { "story", story }, { "bonds", bonds },
        { "outfit", p.outfit }, { "tier", static_cast<int>(p.tier) }, { "patron", p.patron }, { "patronFavour", p.patronFavour }, { "invoked", p.lastInvoked },
        { "alive", p.alive }, { "crippled", p.crippled }, { "jailed", p.jailed }, { "quit", p.quit },
        { "death", p.deathHour }, { "scars", p.scars },
        { "met", p.metPlayer }, { "grudge", p.grudge }, { "hate", static_cast<int>(p.hate) }, { "nemesis", p.nemesis },
        { "encounters", p.encounters }, { "ref", p.gameRef }, { "base", p.gameBase }, { "seen", p.lastSeenHold },
    };
}

Person personFromJson(const json& j) {
    Person p;
    p.id = j.at("id");
    p.first = j.value("first", "");
    p.last = j.value("last", "");
    p.epithet = j.value("epithet", "");
    p.race = static_cast<Race>(j.value("race", 0));
    p.female = j.value("female", false);
    p.birthYear = j.value("born", 170);
    p.homeHold = j.value("home", "");
    p.trade = j.value("trade", "");
    p.faith = j.value("faith", "");
    p.temper = static_cast<Temper>(j.value("temper", 6));
    if (auto t = j.find("traits"); t != j.end() && t->size() == 4) p.traits = { (*t)[0], (*t)[1], (*t)[2], (*t)[3] };
    p.quirks = j.value("quirks", 0u);
    if (auto n = j.find("needs"); n != j.end() && n->size() == 5) p.needs = { (*n)[0], (*n)[1], (*n)[2], (*n)[3], (*n)[4] };
    p.stress = j.value("stress", 0.0f);
    if (auto g = j.find("goal"); g != j.end() && g->size() == 2) p.goal = { static_cast<GoalKind>((*g)[0].get<int>()), (*g)[1].get<PersonId>() };
    for (const auto& m : j.value("memories", json::array())) p.memories.push_back({ m.at("h"), m.at("w"), m.at("v") });
    for (const auto& s : j.value("story", json::array())) p.story.push_back({ s[0], s[1] });
    for (const auto& b : j.value("bonds", json::array())) p.bonds.push_back({ static_cast<BondKind>(b[0].get<int>()), b[1].get<PersonId>() });
    p.outfit = j.value("outfit", kNoOutfit);
    p.patron = j.value("patron", kNoOutfit);
    p.lastInvoked = j.value("invoked", std::int64_t{ -100000 });
    p.patronFavour = j.value("patronFavour", kPatronUnknown);  // a save from before patrons: assigned after load
    p.tier = static_cast<Tier>(j.value("tier", 255));
    p.alive = j.value("alive", true);
    p.crippled = j.value("crippled", false);
    p.jailed = j.value("jailed", false);
    p.quit = j.value("quit", false);
    p.deathHour = j.value("death", std::int64_t{ -1 });
    p.scars = j.value("scars", 0u);
    p.metPlayer = j.value("met", false);
    p.grudge = j.value("grudge", 0.0f);
    p.hate = static_cast<Hate>(j.value("hate", 0));
    p.nemesis = j.value("nemesis", false);
    p.encounters = j.value("encounters", 0);
    p.gameRef = j.value("ref", 0u);
    p.gameBase = j.value("base", 0u);
    p.lastSeenHold = j.value("seen", "");
    return p;
}

}  // namespace

std::string World::toJson() const {
    std::vector<const Person*> sorted;
    for (const auto& [id, p] : people_) sorted.push_back(&p);
    std::ranges::sort(sorted, [](const Person* a, const Person* b) { return a->id < b->id; });
    json people = json::array();
    for (const Person* p : sorted) people.push_back(personToJson(*p));
    json outfits = json::array();
    for (const auto& o : outfits_) {
        outfits.push_back({ { "key", o.key }, { "leader", o.leader }, { "agenda", static_cast<int>(o.agenda) }, { "agendaTarget", o.agendaTarget },
                            { "men", o.men }, { "menCap", o.menCap }, { "money", o.money }, { "supplies", o.supplies }, { "heat", o.playerHeat },
                            { "shakeup", o.lastShakeup }, { "alive", o.alive }, { "loreLocked", o.loreLeaderLocked },
                            { "questsDone", o.questsDone }, { "awayUntil", o.awayUntil }, { "awayTo", o.awayTo }, { "holds", o.holds },
                            { "awake", o.awake }, { "favour", o.favour }, { "deedCounts", o.deedCounts }, { "lastIntervention", o.lastIntervention } });
    }
    json relations = json::array();
    for (const auto& [pair, r] : relations_) relations.push_back({ pair.first, pair.second, r.value, r.grievance, r.truceUntil });
    json wars = json::array();
    for (const auto& w : wars_) {
        wars.push_back({ { "id", w.id }, { "a", w.attacker }, { "d", w.defender }, { "goal", static_cast<int>(w.goal) }, { "hold", w.hold },
                         { "heat", w.heat }, { "start", w.started }, { "end", w.ended }, { "battles", w.battles }, { "deadA", w.deadAttacker },
                         { "deadD", w.deadDefender }, { "outcome", w.outcome } });
    }
    json camps = json::array();
    for (const auto& c : camps_) camps.push_back({ { "name", c.name }, { "holder", c.holder }, { "cleared", c.clearedUntil }, { "treasury", c.treasury }, { "supplies", c.supplies } });
    json chron = json::array();
    for (const auto& e : chronicle_) {
        chron.push_back({ { "h", e.hour }, { "k", static_cast<int>(e.kind) }, { "t", e.text }, { "p", e.people }, { "a", e.a }, { "b", e.b }, { "hold", e.hold }, { "pl", e.player } });
    }
    json root{
        { "format", kFormat }, { "now", now_ }, { "tension", tension_ }, { "lastIntervention", lastIntervention_ }, { "lastInvocation", lastInvocation_ }, { "nextPerson", nextPersonId_ }, { "nextWar", nextWarId_ },
        { "rng", { rng_.state(), rng_.inc() } }, { "people", people }, { "outfits", outfits }, { "relations", relations },
        { "wars", wars }, { "camps", camps }, { "chronicle", chron },
    };
    return root.dump();
}

std::unique_ptr<World> World::fromJson(const std::string& text, WorldData data, WorldSettings settings) {
    const json root = json::parse(text);
    if (root.value("format", 0) != kFormat) throw std::runtime_error("unsupported world format");
    auto w = std::make_unique<World>(0, std::move(data), settings);
    w->now_ = root.at("now");
    w->tension_ = root.value("tension", 0.0f);
    w->lastIntervention_ = root.value("lastIntervention", std::int64_t{ -100000 });
    w->lastInvocation_ = root.value("lastInvocation", std::int64_t{ -100000 });
    w->nextPersonId_ = root.at("nextPerson");
    w->nextWarId_ = root.at("nextWar");
    w->rng_.restore(root.at("rng")[0], root.at("rng")[1]);
    for (const auto& pj : root.at("people")) {
        Person p = personFromJson(pj);
        w->people_.emplace(p.id, std::move(p));
    }
    // Outfits: rebuilt from the data, then this save's state laid over by key.
    for (const auto& def : w->data_.outfits) {
        Outfit o = def.outfit;
        o.id = static_cast<OutfitId>(w->outfits_.size());
        w->outfits_.push_back(std::move(o));
    }
    // Saved ids are positions in the saved list; the data may have gained or lost outfits since (a DLC added or
    // removed), so map every saved id to the outfit with the same key now.
    std::vector<OutfitId> remap;
    std::vector<bool> restored(w->outfits_.size(), false);
    for (const auto& oj : root.at("outfits")) {
        Outfit* o = w->outfitByKey(oj.at("key").get<std::string>());
        remap.push_back(o ? o->id : kNoOutfit);
        if (!o) continue;  // an outfit no longer in the data: its people stay, unaffiliated
        restored[o->id] = true;
        o->leader = oj.value("leader", kNoPerson);
        o->agenda = static_cast<Agenda>(oj.value("agenda", 0));
        o->agendaTarget = oj.value("agendaTarget", kNoOutfit);
        o->men = oj.value("men", 0);
        o->menCap = oj.value("menCap", 60);
        o->money = oj.value("money", 0);
        o->supplies = oj.value("supplies", 50);
        o->playerHeat = oj.value("heat", 0.0f);
        o->lastShakeup = oj.value("shakeup", std::int64_t{ 0 });
        o->alive = oj.value("alive", true);
        o->loreLeaderLocked = oj.value("loreLocked", true);
        o->questsDone = oj.value("questsDone", std::vector<std::string>{});
        o->awayUntil = oj.value("awayUntil", std::int64_t{ 0 });
        o->awayTo = oj.value("awayTo", std::string{});
        o->awake = oj.value("awake", false);
        o->favour = oj.value("favour", 0.0f);
        o->lastIntervention = oj.value("lastIntervention", std::int64_t{ -100000 });
        if (auto counts = oj.value("deedCounts", std::vector<int>{}); counts.size() == o->deeds.size()) o->deedCounts = counts;  // deeds edited: start over
        if (oj.contains("holds")) o->holds = oj["holds"].get<std::vector<std::string>>();  // ground can change (a return)
    }
    auto map = [&](OutfitId old) { return old < remap.size() ? remap[old] : kNoOutfit; };
    for (auto& [id, p] : w->people_) {
        p.outfit = map(p.outfit);
        if (p.outfit == kNoOutfit) p.tier = Tier::None;
        p.patron = map(p.patron);
    }
    {
        std::vector<PersonId> ids;  // id order, so the result doesn't depend on hash order
        for (const auto& [id, p] : w->people_)
            if (p.patronFavour == kPatronUnknown) ids.push_back(id);
        std::ranges::sort(ids);
        for (PersonId id : ids) w->assignPatron(w->people_.at(id));
    }
    for (const auto& r : root.at("relations")) {
        const OutfitId a = map(r[0].get<OutfitId>()), b = map(r[1].get<OutfitId>());
        if (a != kNoOutfit && b != kNoOutfit) w->relations_[{ std::min(a, b), std::max(a, b) }] = { r[2], r[3], r[4] };
    }
    for (const auto& wj : root.at("wars")) {
        War war;
        war.id = wj.at("id");
        war.attacker = map(wj.at("a").get<OutfitId>());
        war.defender = map(wj.at("d").get<OutfitId>());
        if (war.attacker == kNoOutfit || war.defender == kNoOutfit) continue;
        war.goal = static_cast<WarGoal>(wj.value("goal", 0));
        war.hold = wj.value("hold", "");
        war.heat = wj.value("heat", 0.0f);
        war.started = wj.value("start", std::int64_t{ 0 });
        war.ended = wj.value("end", std::int64_t{ 0 });
        war.battles = wj.value("battles", 0);
        war.deadAttacker = wj.value("deadA", 0);
        war.deadDefender = wj.value("deadD", 0);
        war.outcome = wj.value("outcome", "");
        w->wars_.push_back(std::move(war));
    }
    // Camps: from the data, state matched by name.
    w->camps_ = w->data_.camps;
    for (const auto& cj : root.at("camps")) {
        for (auto& c : w->camps_) {
            if (c.name != cj.value("name", "")) continue;
            c.holder = map(cj.value("holder", kNoOutfit));
            c.clearedUntil = cj.value("cleared", std::int64_t{ 0 });
            c.treasury = cj.value("treasury", false);
            c.supplies = cj.value("supplies", false);
        }
    }
    for (const auto& e : root.at("chronicle")) {
        w->chronicle_.push_back({ e.at("h"), static_cast<EventKind>(e.at("k").get<int>()), e.at("t"), e.at("p").get<std::vector<PersonId>>(),
                                  map(e.value("a", kNoOutfit)), map(e.value("b", kNoOutfit)), e.value("hold", ""), e.value("pl", false) });
    }
    // Outfits new to this save (content added since): give them people, relations and their camps now.
    for (OutfitId id = 0; id < w->outfits_.size(); ++id) {
        if (restored[id]) continue;
        w->populateOutfit(id);
        w->seedRelations(id);
        for (std::size_t c = 0; c < w->camps_.size() && c < w->data_.campHolders.size(); ++c)
            if (w->data_.campHolders[c] == w->outfits_[id].key && w->camps_[c].holder == kNoOutfit) w->camps_[c].holder = id;
        w->log(EventKind::History, std::format("{} arrive in the chronicle.", w->outfits_[id].name), {}, id);
    }
    return w;
}

}  // namespace gb
