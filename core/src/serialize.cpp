// World <-> JSON. The static data (outfits.json etc.) is not saved; only what
// changed in this save's world. Field names are stable: bump "format" on change.
#include "gb/world.h"

#include <algorithm>
#include <format>
#include <nlohmann/json.hpp>

namespace gb {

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
        { "outfit", p.outfit }, { "tier", static_cast<int>(p.tier) },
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

// Wipe-out state (world_wipeout.cpp). Every field optional on load: saves from before it load as Standing.
json fateToJson(const Outfit& o) {
    const WipeState& f = o.fate;
    return { { "stage", static_cast<int>(f.stage) }, { "losses", f.playerLosses }, { "since", f.since }, { "strikeAt", f.strikeAt },
             { "struck", f.struck }, { "fleeAt", f.fleeAt }, { "lastCamp", f.lastCamp }, { "cornered", f.cornered }, { "wiped", f.wipedHour }, { "byPlayer", f.byPlayer },
             { "fled", f.fled }, { "resurgeAt", f.resurgeAt }, { "resurgences", f.resurgences }, { "formerHolds", f.formerHolds } };
}

void fateFromJson(const json& j, WipeState& f) {
    f.stage = static_cast<WipeStage>(j.value("stage", 0));
    f.playerLosses = j.value("losses", 0);
    f.since = j.value("since", std::int64_t{ 0 });
    f.strikeAt = j.value("strikeAt", std::int64_t{ 0 });
    f.struck = j.value("struck", false);
    f.fleeAt = j.value("fleeAt", std::int64_t{ 0 });
    f.lastCamp = j.value("lastCamp", "");
    f.cornered = j.value("cornered", false);
    f.wipedHour = j.value("wiped", std::int64_t{ 0 });
    f.byPlayer = j.value("byPlayer", false);
    f.fled = j.value("fled", false);
    f.resurgeAt = j.value("resurgeAt", std::int64_t{ 0 });
    f.resurgences = j.value("resurgences", 0);
    f.formerHolds = j.value("formerHolds", std::vector<std::string>{});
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
                            { "fate", fateToJson(o) }, { "regard", o.regard } });
    }
    json wipeouts = json::array();
    for (const auto& r : wipeouts_) {
        wipeouts.push_back({ { "key", r.key }, { "name", r.name }, { "h", r.hour }, { "fled", r.fled }, { "fledTo", r.fledTo }, { "holds", r.holds },
                             { "prince", r.prince }, { "headline", r.headline }, { "rumours", r.rumours }, { "renown", r.renown }, { "fear", r.fear },
                             { "fallen", r.fallen }, { "nextAt", r.nextAt }, { "left", r.left }, { "title", r.title }, { "foeTitle", r.foeTitle },
                             { "foes", r.foes } });
    }
    json titles = json::array();
    for (const auto& t : earnedTitles_)
        titles.push_back({ { "title", t.title }, { "foeTitle", t.foeTitle }, { "outfit", t.outfitKey }, { "holds", t.holds }, { "foes", t.foes }, { "h", t.hour } });
    json vacancies = json::array();
    for (const auto& v : vacancies_)
        vacancies.push_back({ { "hold", v.hold }, { "camp", v.camp >= 0 ? camps_[static_cast<std::size_t>(v.camp)].name : std::string{} }, { "from", v.from },
                              { "since", v.since }, { "takenBy", v.takenBy }, { "closed", v.closed } });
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
        { "format", kFormat }, { "now", now_ }, { "tension", tension_ }, { "nextPerson", nextPersonId_ }, { "nextWar", nextWarId_ },
        { "rng", { rng_.state(), rng_.inc() } }, { "people", people }, { "outfits", outfits }, { "relations", relations },
        { "wars", wars }, { "camps", camps }, { "chronicle", chron }, { "wipeouts", wipeouts }, { "vacancies", vacancies }, { "wipeTitles", titles },
    };
    return root.dump();
}

std::unique_ptr<World> World::fromJson(const std::string& text, WorldData data, WorldSettings settings) {
    const json root = json::parse(text);
    if (root.value("format", 0) != kFormat) throw std::runtime_error("unsupported world format");
    auto w = std::make_unique<World>(0, std::move(data), settings);
    w->now_ = root.at("now");
    w->tension_ = root.value("tension", 0.0f);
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
        if (oj.contains("holds")) o->holds = oj["holds"].get<std::vector<std::string>>();  // ground can change (a return)
        if (auto f = oj.find("fate"); f != oj.end()) fateFromJson(*f, o->fate);
        o->regard = oj.value("regard", 0.0f);
    }
    auto map = [&](OutfitId old) { return old < remap.size() ? remap[old] : kNoOutfit; };
    for (auto& [id, p] : w->people_) {
        p.outfit = map(p.outfit);
        if (p.outfit == kNoOutfit) p.tier = Tier::None;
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
    for (const auto& rj : root.value("wipeouts", json::array())) {
        Wipeout r;
        r.key = rj.value("key", "");
        const Outfit* o = w->outfitByKey(r.key);
        r.outfit = o ? o->id : kNoOutfit;  // an outfit no longer in the data keeps its record (headline, rumours)
        r.name = rj.value("name", "");
        r.hour = rj.value("h", std::int64_t{ 0 });
        r.fled = rj.value("fled", false);
        r.fledTo = rj.value("fledTo", "");
        r.holds = rj.value("holds", std::vector<std::string>{});
        r.prince = rj.value("prince", "");
        r.headline = rj.value("headline", "");
        r.rumours = rj.value("rumours", std::vector<std::string>{});
        r.renown = rj.value("renown", 0);
        r.fear = rj.value("fear", 0);
        r.fallen = rj.value("fallen", 0);
        r.nextAt = rj.value("nextAt", std::vector<std::int64_t>{});
        r.left = rj.value("left", std::vector<int>{});
        r.left.resize(r.nextAt.size(), 0);
        r.title = rj.value("title", "");
        r.foeTitle = rj.value("foeTitle", "");
        r.foes = rj.value("foes", std::vector<std::string>{});
        w->wipeouts_.push_back(std::move(r));
    }
    for (const auto& vj : root.value("vacancies", json::array())) {
        Vacancy v;
        v.hold = vj.value("hold", "");
        const std::string camp = vj.value("camp", "");
        for (std::size_t c = 0; c < w->camps_.size() && !camp.empty(); ++c)
            if (w->camps_[c].name == camp) v.camp = static_cast<int>(c);
        if (!camp.empty() && v.camp < 0) continue;  // a camp no longer in the data
        v.from = map(vj.value("from", kNoOutfit));
        v.since = vj.value("since", std::int64_t{ 0 });
        v.takenBy = map(vj.value("takenBy", kNoOutfit));
        v.closed = vj.value("closed", false);
        w->vacancies_.push_back(std::move(v));
    }
    for (const auto& tj : root.value("wipeTitles", json::array()))
        w->earnedTitles_.push_back({ tj.value("title", ""), tj.value("foeTitle", ""), tj.value("outfit", ""), tj.value("holds", std::vector<std::string>{}),
                                     tj.value("foes", std::vector<std::string>{}), tj.value("h", std::int64_t{ 0 }) });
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
