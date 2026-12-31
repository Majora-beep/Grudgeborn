// World <-> JSON. The static data (outfits.json etc.) is not saved; only what
// changed in this save's world. Field names are stable: bump "format" on change.
#include "gb/world.h"
#include "gb/text.h"
#include "news_json.h"
#include "xray_json.h"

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

// [year, text] or [year, text, hour] when the sim saw the day (older saves: two fields).
json lifeToJson(const LifeEvent& e) { return e.hour > 0 ? json{ e.year, e.text, e.hour } : json{ e.year, e.text }; }
LifeEvent lifeFromJson(const json& j) { return { j.at(0).get<int>(), j.at(1).get<std::string>(), j.size() > 2 ? j[2].get<std::int64_t>() : std::int64_t{ 0 } }; }

json personToJson(const Person& p) {
    json bonds = json::array();
    for (const auto& b : p.bonds) bonds.push_back({ static_cast<int>(b.kind), b.other });
    json mem = json::array();
    for (const auto& m : p.memories) mem.push_back({ { "h", m.hour }, { "w", m.what }, { "v", m.weight } });
    json story = json::array();
    for (const auto& s : p.story) story.push_back(lifeToJson(s));
    json out = {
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
        { "death", p.deathHour }, { "scars", p.scars }, { "under", p.under }, { "guard", p.guardOf },
        { "met", p.metPlayer }, { "grudge", p.grudge }, { "hate", static_cast<int>(p.hate) }, { "nemesis", p.nemesis },
        { "defeats", p.defeats }, { "mercies", p.mercies }, { "debt", static_cast<int>(p.debt) }, { "debtUntil", p.debtUntil }, { "restUntil", p.restUntil }, { "framedAt", p.framedAt }, { "turnedOn", p.turnedOn },
        { "injuries", p.injuries }, { "might", p.might }, { "resolve", static_cast<int>(p.resolve) }, { "schemeAt", p.schemeAt },
        { "presumedDead", p.presumedDead }, { "returns", p.returns }, { "threatened", p.threatenedAt }, { "threatMet", p.threatMet }, { "shame", p.shame }, { "mad", p.mad }, { "returnedAs", p.returnedAs },
        { "encounters", p.encounters }, { "ref", std::uint32_t{ p.gameRef } }, { "base", p.gameBase }, { "seen", p.lastSeenHold },
        { "wounds", xray::woundsToJson(p.wounds) },
    };
    if (p.regard != 0) out["regard"] = p.regard;
    if (p.maskGrudge > 0) out["mask"] = { p.maskGrudge, p.maskedAt, p.maskTold ? 1 : 0 };
    if (p.fightAt >= 0) out["fight"] = { p.fightAt, p.fightGrudge };
    if (p.beatenFrom >= 0) out["beaten"] = { p.beatenFrom, p.beatenHealed ? 1 : 0 };
    if (p.headless) out["headless"] = true;
    if (p.lore) {
        out["lore"] = true;
        out["loreRole"] = p.loreRole;
    }
    if (p.intel) out["intel"] = p.intel;
    if (p.style != Style::Unset) out["style"] = static_cast<int>(p.style);
    if (p.fear != Fear::Unset) out["fear"] = static_cast<int>(p.fear);
    if (p.arm != Arm::None) out["arm"] = static_cast<int>(p.arm);
    if (!p.heirloom.name.empty())
        out["heirloom"] = { { "name", p.heirloom.name }, { "arm", static_cast<int>(p.heirloom.arm) }, { "form", p.heirloom.form },
                            { "effect", p.heirloom.effect }, { "lost", p.heirloom.lost } };
    if (p.routine.inn >= 0) out["routine"] = { { "inn", p.routine.inn }, { "day", p.routine.weekday }, { "from", p.routine.from }, { "to", p.routine.to } };
    if (!p.leads.empty()) out["leads"] = p.leads;
    if (p.horseRank >= 0) out["horse"] = { p.horse, p.horseRank };  // world_travel.cpp; older saves lack it
    if (p.townlife.resident()) out["town"] = { p.townlife.town, p.townlife.wanders, p.townlife.movesAt, p.townlife.look };  // townsfolk
    if (p.townlife.resident() && !p.townlife.face.empty()) out["face"] = p.townlife.face;
    if (p.townlife.resident() && p.townlife.coin >= 0) {  // world_lives.cpp
        json diary = json::array();
        for (const auto& [h, t] : p.townlife.diary) diary.push_back({ h, t });
        out["life"] = { p.townlife.coin, p.townlife.odd, diary, p.townlife.cell };
    }
    if (!p.followerGrudges.empty()) {  // only when there are any: older saves simply lack the key
        json fg = json::array();
        for (const auto& [fid, g] : p.followerGrudges) fg.push_back({ fid, g.grudge, static_cast<int>(g.hate), g.nemesis, g.encounters });
        out["fg"] = fg;
    }
    return out;
}

json placesToJson(const std::map<std::string, Standing>& places) {
    json out = json::object();
    for (const auto& [name, s] : places) out[name] = { s.renown, s.infamy, s.fear };
    return out;
}
std::map<std::string, Standing> placesFromJson(const json& j) {
    std::map<std::string, Standing> out;
    for (const auto& [name, v] : j.items())
        if (v.is_array() && v.size() == 3) out[name] = { v[0].get<float>(), v[1].get<float>(), v[2].get<float>() };
    return out;
}

json followerToJson(const Follower& f) {
    json deeds = json::array();
    for (const auto& d : f.deeds) deeds.push_back(lifeToJson(d));
    json hatred = json::array();
    for (const auto& [pid, h] : f.hatred) hatred.push_back({ pid, h });
    json j = {
        { "id", f.id }, { "ref", f.gameRef }, { "base", f.gameBase }, { "name", f.name }, { "female", f.female }, { "title", f.title },
        { "with", f.withPlayer }, { "home", f.home }, { "seen", f.lastSeen },
        { "kills", { f.kills, f.namedKills, f.lawfulKills, f.outlawKills, f.dragonKills, f.nemesisKills } },
        { "downs", f.downs }, { "mercies", f.mercies }, { "robberies", f.robberies }, { "scars", f.scars }, { "wounded", f.woundedUntil },
        { "renown", f.renown }, { "infamy", f.infamy }, { "places", placesToJson(f.places) }, { "days", f.daysWithPlayer }, { "outfitHeat", f.outfitHeat }, { "fame", f.fameLogged },
        { "hatred", hatred }, { "nemesis", f.nemesis }, { "deeds", deeds },
    };
    if (f.leftAt) j["away"] = { f.leftAt, f.backAt };
    if (f.kidnapped || f.bond || f.rattledUntil) j["kidnap"] = { f.kidnapped, f.bond, f.rattledUntil };  // world_kidnap.cpp
    return j;
}

Follower followerFromJson(const json& j) {
    Follower f;
    f.id = j.at("id");
    f.gameRef = j.value("ref", 0u);
    f.gameBase = j.value("base", 0u);
    f.name = j.value("name", "");
    f.female = j.value("female", false);
    f.title = j.value("title", "");
    f.withPlayer = j.value("with", false);
    f.home = j.value("home", "");
    f.lastSeen = j.value("seen", std::int64_t{ 0 });
    if (auto a = j.find("away"); a != j.end() && a->size() == 2) f.leftAt = (*a)[0], f.backAt = (*a)[1];
    if (auto k = j.find("kills"); k != j.end() && k->size() == 6) {
        f.kills = (*k)[0]; f.namedKills = (*k)[1]; f.lawfulKills = (*k)[2]; f.outlawKills = (*k)[3]; f.dragonKills = (*k)[4]; f.nemesisKills = (*k)[5];
    }
    f.downs = j.value("downs", 0);
    f.mercies = j.value("mercies", 0);
    f.robberies = j.value("robberies", 0);
    f.scars = j.value("scars", 0);
    f.woundedUntil = j.value("wounded", std::int64_t{ 0 });
    f.renown = j.value("renown", 0.0f);
    f.infamy = j.value("infamy", 0.0f);
    f.places = placesFromJson(j.value("places", json::object()));
    f.daysWithPlayer = j.value("days", 0);
    f.outfitHeat = j.value("outfitHeat", std::map<std::string, float>{});
    f.fameLogged = j.value("fame", 0);
    for (const auto& h : j.value("hatred", json::array())) f.hatred[h[0].get<PersonId>()] = h[1].get<float>();
    f.nemesis = j.value("nemesis", kNoPerson);
    for (const auto& d : j.value("deeds", json::array())) f.deeds.push_back(lifeFromJson(d));
    if (auto k = j.find("kidnap"); k != j.end() && k->size() == 3) {
        f.kidnapped = (*k)[0];
        f.bond = (*k)[1];
        f.rattledUntil = (*k)[2];
    }
    return f;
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
    if (auto t = j.find("town"); t != j.end() && t->is_array() && t->size() == 4) {  // townsfolk; older saves lack it
        p.townlife.town = (*t)[0].get<std::string>();
        p.townlife.wanders = (*t)[1].get<bool>();
        p.townlife.movesAt = (*t)[2].get<std::int64_t>();
        p.townlife.look = (*t)[3].get<std::uint8_t>();
        p.townlife.face = j.value("face", "");
        if (auto l = j.find("life"); l != j.end() && l->is_array() && l->size() == 4) {
            p.townlife.coin = (*l)[0].get<int>();
            p.townlife.odd = (*l)[1].get<int>();
            p.townlife.cell = (*l)[3].get<std::int64_t>();
            for (const auto& e : (*l)[2]) p.townlife.diary.emplace_back(e[0].get<std::int64_t>(), e[1].get<std::string>());
        }
    }
    p.faith = j.value("faith", "");
    p.temper = static_cast<Temper>(j.value("temper", 6));
    if (auto t = j.find("traits"); t != j.end() && t->size() == 4) p.traits = { (*t)[0], (*t)[1], (*t)[2], (*t)[3] };
    p.quirks = j.value("quirks", 0u);
    if (auto n = j.find("needs"); n != j.end() && n->size() == 5) p.needs = { (*n)[0], (*n)[1], (*n)[2], (*n)[3], (*n)[4] };
    p.stress = j.value("stress", 0.0f);
    if (auto g = j.find("goal"); g != j.end() && g->size() == 2) p.goal = { static_cast<GoalKind>((*g)[0].get<int>()), (*g)[1].get<PersonId>() };
    for (const auto& m : j.value("memories", json::array())) p.memories.push_back({ m.at("h"), m.at("w"), m.at("v") });
    for (const auto& s : j.value("story", json::array())) p.story.push_back(lifeFromJson(s));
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
    p.under = j.value("under", kNoPerson);   // older saves: filled in at the next chain pass
    p.guardOf = j.value("guard", kNoPerson);
    if (j.contains("wounds")) p.wounds = xray::woundsFromJson(j["wounds"]);
    p.metPlayer = j.value("met", false);
    p.intel = j.value("intel", 0u);
    p.style = static_cast<Style>(j.value("style", 0));
    p.fear = static_cast<Fear>(j.value("fear", 0));
    p.arm = static_cast<Arm>(j.value("arm", 0));
    if (j.contains("heirloom")) {
        const auto& h = j["heirloom"];
        p.heirloom = { h.value("name", ""), static_cast<Arm>(h.value("arm", 0)), h.value("form", 0u), h.value("effect", ""), h.value("lost", false) };
    }
    if (j.contains("routine")) {
        const auto& r = j["routine"];
        p.routine = { r.value("inn", -1), r.value("day", 0), r.value("from", 19), r.value("to", 23) };
    }
    p.leads = j.value("leads", std::vector<std::string>{});
    p.grudge = j.value("grudge", 0.0f);
    p.hate = static_cast<Hate>(j.value("hate", 0));
    p.nemesis = j.value("nemesis", false);
    p.lore = j.value("lore", false);
    p.loreRole = j.value("loreRole", std::string{});
    if (auto it = j.find("fight"); it != j.end() && it->is_array() && it->size() == 2) p.fightAt = (*it)[0].get<std::int64_t>(), p.fightGrudge = (*it)[1].get<float>();
    if (auto it = j.find("beaten"); it != j.end() && it->is_array() && it->size() == 2) p.beatenFrom = (*it)[0].get<float>(), p.beatenHealed = (*it)[1].get<int>() != 0;
    p.encounters = j.value("encounters", 0);
    p.defeats = j.value("defeats", 0);
    p.mercies = j.value("mercies", 0);
    p.debt = static_cast<Debt>(j.value("debt", 0));
    p.debtUntil = j.value("debtUntil", std::int64_t{ 0 });
    p.framedAt = j.value("framedAt", std::int64_t{ 0 });
    p.turnedOn = j.value("turnedOn", std::int64_t{ 0 });
    p.restUntil = j.value("restUntil", std::int64_t{ 0 });
    p.injuries = j.value("injuries", 0u);
    p.might = j.value("might", 0);
    p.resolve = static_cast<Resolve>(j.value("resolve", 0));
    p.schemeAt = j.value("schemeAt", std::int64_t{ 0 });
    p.presumedDead = j.value("presumedDead", false);
    p.headless = j.value("headless", false);
    p.returns = j.value("returns", 0);
    p.threatenedAt = j.value("threatened", std::int64_t{ -1 });
    p.threatMet = j.value("threatMet", false);
    p.shame = j.value("shame", 0.0f);
    p.mad = j.value("mad", false);
    p.returnedAs = j.value("returnedAs", std::string{});
    p.gameRef = j.value("ref", 0u);
    p.gameBase = j.value("base", 0u);
    p.lastSeenHold = j.value("seen", "");
    p.regard = j.value("regard", 0.0f);
    if (auto m = j.find("mask"); m != j.end() && m->size() == 3) {
        p.maskGrudge = (*m)[0].get<float>();
        p.maskedAt = (*m)[1].get<std::int64_t>();
        p.maskTold = (*m)[2].get<int>() != 0;
    }
    if (auto h = j.find("horse"); h != j.end() && h->size() == 2) {
        p.horse = (*h)[0].get<std::string>();
        p.horseRank = (*h)[1].get<int>();
    }
    for (const auto& g : j.value("fg", json::array()))
        p.followerGrudges[g[0].get<FollowerId>()] = { g[1].get<float>(), static_cast<Hate>(g[2].get<int>()), g[3].get<bool>(), g[4].get<int>() };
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
                            { "men", o.men }, { "menCap", o.menCap }, { "money", o.money }, { "supplies", o.supplies }, { "heat", o.playerHeat }, { "known", o.known },
                            { "shakeup", o.lastShakeup }, { "alive", o.alive }, { "loreLocked", o.loreLeaderLocked },
                            { "questsDone", o.questsDone }, { "awayUntil", o.awayUntil }, { "awayTo", o.awayTo }, { "holds", o.holds },
                            { "awake", o.awake }, { "favour", o.favour }, { "deedCounts", o.deedCounts }, { "lastIntervention", o.lastIntervention }, { "fate", fateToJson(o) }, { "regard", o.regard } });
        if (o.remnant) outfits.back()["remnant"] = true;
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
    json camps = campsToJson();  // world_camps.cpp
    json chron = json::array();
    for (const auto& e : chronicle_) {
        chron.push_back({ { "h", e.hour }, { "k", static_cast<int>(e.kind) }, { "t", e.text }, { "p", e.people }, { "a", e.a }, { "b", e.b }, { "hold", e.hold }, { "pl", e.player } });
    }
    json root{
        { "format", kFormat }, { "discovery", 2 }, { "now", now_ }, { "tension", tension_ }, { "lastIntervention", lastIntervention_ }, { "lastInvocation", lastInvocation_ }, { "nextPerson", nextPersonId_ }, { "nextWar", nextWarId_ },
        { "rng", { rng_.state(), rng_.inc() } }, { "people", people }, { "outfits", outfits }, { "relations", relations },
        { "wars", wars }, { "camps", camps }, { "chronicle", chron }, { "xray", xray::logToJson(xray_) },
        { "wipeouts", wipeouts }, { "vacancies", vacancies }, { "wipeTitles", titles },
        { "seed", seed_ }, { "news", newsToJson(news_) },
    };
    favoursToJson(&root);  // the ledger (world_favors.cpp)
    // The player's page and reports on their way: only when there is something (older saves lack both).
    const PlayerRecord blank;
    if (!player_.places.empty() || player_.mainQuestIndex != blank.mainQuestIndex || player_.crimesSeen || player_.kindnesses || player_.rescues ||
        player_.charity || player_.heals || player_.campsCleared || !player_.visited.empty()) {
        root["player"] = { { "places", placesToJson(player_.places) },
                           { "mq", { player_.mainQuestIndex, player_.mainQuestStage, player_.mainQuestDone } },
                           { "counts", { player_.crimesSeen, player_.reported, player_.silenced, player_.rescues, player_.charity, player_.heals,
                                         player_.campsCleared, player_.kindnesses } } };
        if (!player_.visited.empty()) root["player"]["visited"] = player_.visited;
    }
    if (!reports_.empty()) {
        json rs = json::array();
        for (const auto& r : reports_)
        {
            json one{ r.witness.person, r.witness.gameRef, r.witness.name, static_cast<int>(r.witness.temper), static_cast<int>(r.crime), r.place, r.hold, r.due, r.silenced };
            if (r.killCase) {  // a kill seen: three more fields (older saves never have them)
                one.push_back(r.killCase);
                one.push_back(r.comrade);
                one.push_back(r.sawFace);
            }
            rs.push_back(std::move(one));
        }
        root["reports"] = rs;
    }
    if (!followers_.empty() || nextFollowerId_ != 1) {
        json fs = json::array();
        for (const auto& [id, f] : followers_) fs.push_back(followerToJson(f));
        root["followers"] = fs;
        root["nextFollower"] = nextFollowerId_;
        root["followerTension"] = followerTension_;
    }
    lettersToJson(root);
    witnessToJson(root);   // kill cases, searches, the player's known weapons (world_witness.cpp)
    hideoutsToJson(root);  // caravans, suspects, burned supplies (world_camps.cpp)
    plannedToJson(root);   // world_planned.cpp
    alliancesToJson(root);  // world_alliances.cpp
    nightToJson(root);     // world_nightcrimes.cpp
    defeatToJson(root);
    gearToJson(root);  // world_gear.cpp
    levelsToJson(root);  // world_levels.cpp
    checkpointsToJson(root);  // world_checkpoints.cpp
    jobsToJson(root);  // world_jobs.cpp
    plansToJson(root);  // world_plans.cpp
    journeysToJson(root);  // on the road to the player (world_travel.cpp)
    vampiresToJson(root);  // world_vampires.cpp
    politicsToJson(root);  // world_politics.cpp
    raidsToJson(root);    // world_raids.cpp
    huntsToJson(root);   // world_hunts.cpp: beasts, Briarhearts, alarms, trophies
    alifeToJson(root);   // world_alife.cpp: squads, their remains, the bandit camps' garrisons
    livesToJson(root);
    streetToJson(root);
    root["townsfolk"] = { { "seeded", townsSeeded_ } };  // world_townsfolk.cpp
    intelToJson(root);  // world_intel.cpp
    alignToJson(&root);  // the player's reputation (world_alignment.cpp)
    publicToJson(&root);  // ...and what people know of him (world_public.cpp)
    recruitToJson(root);  // world_recruit.cpp
    membershipToJson(root);  // world_membership.cpp
    storyToJson(root);  // world_story.cpp
    mindsToJson(root);   // world_minds.cpp
    if (!wornTitle_.empty()) root["wornTitle"] = wornTitle_;
    if (moraDay_ >= 0) root["moraDay"] = moraDay_;
    kidnapToJson(root);  // world_kidnap.cpp (only once there was one)
    return dumpText(root);  // a name in another encoding never costs the save (gb/text.h)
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
    for (const auto& fj : root.value("followers", json::array())) {  // absent in saves from before followers
        Follower f = followerFromJson(fj);
        w->followers_.emplace(f.id, std::move(f));
    }
    w->nextFollowerId_ = root.value("nextFollower", FollowerId{ 1 });
    if (auto pj = root.find("player"); pj != root.end()) {
        w->player_.places = placesFromJson(pj->value("places", json::object()));
        if (auto mq = pj->find("mq"); mq != pj->end() && mq->size() == 3) {
            w->player_.mainQuestIndex = (*mq)[0];
            w->player_.mainQuestStage = (*mq)[1];
            w->player_.mainQuestDone = (*mq)[2];
        }
        if (auto c = pj->find("counts"); c != pj->end() && c->size() == 8) {
            auto& r = w->player_;
            r.crimesSeen = (*c)[0]; r.reported = (*c)[1]; r.silenced = (*c)[2]; r.rescues = (*c)[3];
            r.charity = (*c)[4]; r.heals = (*c)[5]; r.campsCleared = (*c)[6]; r.kindnesses = (*c)[7];
        }
        w->player_.visited = pj->value("visited", std::vector<std::string>{});
    }
    for (const auto& rj : root.value("reports", json::array())) {
        PendingReport r{ Witness{ rj[0].get<PersonId>(), rj[1].get<std::uint32_t>(), rj[2].get<std::string>(), static_cast<Temper>(rj[3].get<int>()) },
                         static_cast<Crime>(rj[4].get<int>()), rj[5].get<std::string>(), rj[6].get<std::string>(), rj[7].get<std::int64_t>(), rj[8].get<bool>() };
        if (rj.size() >= 12) {
            r.killCase = rj[9].get<std::uint32_t>();
            r.comrade = rj[10].get<bool>();
            r.sawFace = rj[11].get<bool>();
        }
        w->reports_.push_back(std::move(r));
    }
    w->followerTension_ = root.value("followerTension", 0.0f);
    w->seed_ = root.value("seed", std::uint64_t{ 0 });
    if (auto n = root.find("news"); n != root.end()) newsFromJson(*n, w->news_);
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
    bool olderThanDiscovery = false;  // a save from before world_discovery.cpp: what it knew is known, quietly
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
        o->known = oj.value("known", false);
        if (!oj.contains("known")) olderThanDiscovery = true;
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
        if (auto f = oj.find("fate"); f != oj.end()) fateFromJson(*f, o->fate);
        o->regard = oj.value("regard", 0.0f);
        if (oj.value("remnant", false)) w->asRemnant(*o);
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
    // Camps: from the data, state matched by name (world_camps.cpp).
    w->campsFromJson(root.at("camps"), remap);
    for (const auto& e : root.at("chronicle")) {
        w->chronicle_.push_back({ e.at("h"), static_cast<EventKind>(e.at("k").get<int>()), e.at("t"), e.at("p").get<std::vector<PersonId>>(),
                                  map(e.value("a", kNoOutfit)), map(e.value("b", kNoOutfit)), e.value("hold", ""), e.value("pl", false) });
    }
    w->lettersFromJson(root);  // older saves have none
    for (auto& l : w->letters_) l.outfit = map(l.outfit);
    {
        std::map<OutfitId, std::int64_t> summons;
        for (auto [o, h] : w->lastSummons_) if (OutfitId m = map(o); m != kNoOutfit) summons[m] = h;
        w->lastSummons_ = std::move(summons);
    }
    w->xray_.cap = static_cast<std::size_t>(std::max(1, w->settings_.xrayCap));
    if (root.contains("xray")) xray::logFromJson(root["xray"], w->xray_);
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
    for (auto& t : w->earnedTitles_)  // an older save's "Bane of ...": they have a name of their own now
        if (const Outfit* o = t.outfitKey.empty() ? nullptr : w->outfitByKey(t.outfitKey); o && !o->wipe.title.empty() && t.title.starts_with("Bane of ")) {
            for (auto& r : w->wipeouts_)
                if (r.title == t.title) r.title = o->wipe.title;
            t.title = o->wipe.title;
        }
    w->wornTitle_ = root.value("wornTitle", "");
    w->moraDay_ = root.value("moraDay", std::int64_t{ -1 });
    w->jobsFromJson(root, remap);  // world_jobs.cpp; absent in older saves
    w->plansFromJson(root, remap);  // world_plans.cpp; absent in older saves
    w->huntsFromJson(root);          // world_hunts.cpp; absent in older saves
    w->livesFromJson(root);
    w->streetFromJson(root);
    if (auto tf = root.find("townsfolk"); tf != root.end()) w->townsSeeded_ = tf->value("seeded", false);  // older saves: filled next day
    // Outfits new to this save (content added since): give them people, relations and their camps now.
    for (OutfitId id = 0; id < w->outfits_.size(); ++id) {
        if (restored[id]) continue;
        w->populateOutfit(id);
        w->seedRelations(id);
        for (std::size_t c = 0; c < w->camps_.size() && c < w->data_.campHolders.size(); ++c)
            if (w->data_.campHolders[c] == w->outfits_[id].key && w->camps_[c].holder == kNoOutfit) w->camps_[c].holder = id;
        w->log(EventKind::History, std::format("{} arrive in the chronicle.", w->outfits_[id].name), {}, id);
    }
    w->favoursFromJson(&root);  // the ledger; older saves get their mercy debts converted
    w->alignFromJson(&root);  // the player's reputation; absent in older saves (the catch-up comes from the game's stats)
    w->publicFromJson(&root);
    w->hideoutsFromJson(root, remap);
    w->plannedFromJson(root, remap);  // world_planned.cpp; absent in older saves
    w->alliancesFromJson(root);  // by outfit key; a save from before alliances gets the lore's pacts
    w->nightFromJson(root, remap);    // world_nightcrimes.cpp; absent in older saves
    w->raidsFromJson(root, remap);    // world_raids.cpp; absent in older saves (after the planned events it points at)
    w->alifeFromJson(root);           // world_alife.cpp; outfits by key; absent in older saves (seeded on the next hour)
    w->defeatFromJson(root, remap);  // after the outfits: ids remapped by key; absent in old saves
    w->intelFromJson(root, remap);   // world_intel.cpp; absent in older saves
    w->gearFromJson(root);           // after people, outfits and what they hold; absent in old saves
    w->levelsFromJson(root);         // after gear (a seed reads his kit); absent in old saves
    w->witnessFromJson(root, remap);
    w->journeysFromJson(root);  // outfits by key; older saves have none
    w->vampiresFromJson(root, remap);  // world_vampires.cpp; absent in old saves
    w->politicsFromJson(root, remap);  // world_politics.cpp; absent in old saves
    w->checkpointsFromJson(root, remap);  // absent in old saves
    w->recruitFromJson(root, remap);  // world_recruit.cpp; old saves get their ordinary folk and their outfits' blood
    w->membershipFromJson(root);      // world_membership.cpp; by outfit key; absent in old saves
    w->adoptLoreRanks();  // world_lore.cpp: the game's own officers, in older saves too (invented ones step down)
    w->kidnapFromJson(root, remap);  // world_kidnap.cpp; absent in older saves
    w->mindsFromJson(root);  // world_minds.cpp; absent in older saves
    w->storyFromJson(root);  // last: an older save's story is filled from its chronicle and people
    if (olderThanDiscovery) w->discoverySweep(true);
    else if (root.value("discovery", 1) < 2) w->forgetFameOnly();  // world_discovery.cpp: fame alone no longer makes them known
    w->mendWars();
    return w;
}

}  // namespace gb
