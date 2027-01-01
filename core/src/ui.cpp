// Grudgeborn's UI (gb/ui.h): how loud a line is, and the menu's payload (JSON for the HTML menu, a book without it).
// Built only from the Simulation seam, so any backend that fills the views gets the same menu.
#include "gb/ui.h"

#include "gb/backend.h"

#include <nlohmann/json.hpp>

#include <format>

namespace gb {

using nlohmann::json;

std::string_view toString(Notice n) {
    switch (n) {
    case Notice::Minor: return "minor";
    case Notice::Normal: return "normal";
    case Notice::Major: return "major";
    case Notice::Prompt: return "prompt";
    }
    return "?";
}

Notice noticeLevel(const ChronicleEntry& e) {
    switch (e.kind) {
    case EventKind::Nemesis: return e.player ? Notice::Major : Notice::Normal;  // a companion's nemesis is news too
    case EventKind::Omen: return Notice::Major;                                  // a Power stirs: rare by design
    case EventKind::WarDeclared: return Notice::Normal;
    case EventKind::WipedOut: return Notice::Major;    // an outfit is gone: the player's doing, or news everywhere
    case EventKind::LastStand: return Notice::Normal;  // they go to ground
    default: break;
    }
    if (!e.player) return Notice::Minor;  // the world's daily life: the Chronicle tab, not the screen
    switch (e.kind) {
    case EventKind::Killed:
    case EventKind::Death:
    case EventKind::Birth:
    case EventKind::Drunk:
    case EventKind::Sick: return Notice::Minor;  // the player was there, or it is small
    default: return Notice::Normal;
    }
}

namespace ui {
namespace {

constexpr std::size_t logMax = 1000;  // the World log: the newest lines, everywhere

json rowJson(const NemesisRow& r) {
    return { { "person", r.person },   { "name", r.name },     { "outfit", r.outfit },     { "rank", r.rank },     { "hate", r.hate },
             { "grudge", r.grudge },   { "why", r.why },       { "lastSeen", r.lastSeen }, { "status", r.status }, { "nemesis", r.nemesis },
             { "alive", r.alive },     { "met", r.met },         { "known", r.known }, { "named", r.named }, { "facts", r.facts }, { "factsTotal", r.factsTotal }, { "threat", r.threat },         { "encounters", r.encounters }, { "defeats", r.defeats }, { "mercies", r.mercies }, { "scars", r.scars },
             { "against", r.against }, { "female", r.female } };
}

json rowJson(const FactionRow& r) {
    return { { "key", r.key },         { "name", r.name },       { "kind", r.kind },     { "standing", r.standing }, { "heat", r.heat },
             { "favour", r.favour },   { "owesYou", r.owesYou }, { "youOwe", r.youOwe }, { "leader", r.leader },     { "named", r.named },
             { "men", r.men },         { "holds", r.holds },     { "wars", r.wars },     { "camps", r.camps },       { "perks", r.perks },
             { "away", r.away },       { "wealth", r.wealth },   { "supplies", r.supplies }, { "power", r.power },   { "members", r.members },
             { "lastStand", r.lastStand },
             { "chain", [&] {
                  json a = json::array();
                  for (const auto& c : r.chain)
                      a.push_back({ { "person", c.person }, { "name", c.name }, { "rank", c.rank }, { "hate", c.hate },
                                    { "fullName", c.fullName }, { "epithet", c.epithet }, { "state", c.state }, { "line", c.line },
                                    { "threat", c.threat }, { "owes", c.owes }, { "nemesis", c.nemesis }, { "met", c.met }, { "known", c.known }, { "named", c.named }, { "facts", c.facts }, { "factsTotal", c.factsTotal }, { "vacant", c.vacant },
                                    { "female", c.female }, { "under", c.under }, { "guardOf", c.guardOf }, { "sworn", c.sworn }, { "role", c.role } });
                  return a;
              }() },
             { "strengthWord", r.strengthWord }, { "strength", r.strength }, { "ground", r.ground }, { "menShare", r.menShare },
             { "money", r.money }, { "supplyShare", r.supplyShare }, { "fallenCount", r.fallenCount },
             { "fallen", [&] {
                  json a = json::array();
                  for (const auto& f : r.fallen)
                      a.push_back({ { "person", f.person }, { "name", f.name }, { "epithet", f.epithet }, { "rank", f.rank }, { "byPlayer", f.byPlayer } });
                  return a;
              }() } };
}

json alignJson(const AlignPage& a) {
    json holds = json::array(), outfits = json::array(), deeds = json::array();
    for (const auto& r : a.holds)
        holds.push_back({ { "name", r.name }, { "rank", r.rank }, { "believed", r.believed }, { "heard", r.heard }, { "here", r.here }, { "shift", r.shift } });
    for (const auto& r : a.outfits)
        outfits.push_back({ { "name", r.name }, { "rank", r.rank }, { "word", r.word }, { "believed", r.believed }, { "shift", r.shift }, { "favoursBad", r.favoursBad } });
    json known = json::array();
    for (const auto& k : a.known) known.push_back({ { "kind", k.kind }, { "icon", k.icon }, { "text", k.text }, { "note", k.note } });
    for (const auto& d : a.deeds) deeds.push_back({ { "date", d.date }, { "what", d.what }, { "hold", d.hold }, { "delta", d.delta }, { "known", d.known } });
    return { { "on", a.on },       { "truth", a.truth },     { "overall", a.overall }, { "trueRank", a.trueRank },
             { "rank", a.rank },   { "line", a.line },         { "band", a.band },
             { "hereHold", a.hereHold }, { "here", a.here }, { "hereRank", a.hereRank }, { "hereHeard", a.hereHeard },
             { "ranks", a.ranks }, { "rankMins", a.rankMins }, { "holds", holds }, { "outfits", outfits }, { "deeds", deeds }, { "titles", a.titles },
             { "known", known },   { "seenFight", a.seenFight } };
}

json rowJson(const ChronicleRow& r) {
    json items = json::array();
    for (const auto& i : r.items) items.push_back({ { "day", i.day }, { "text", i.text } });
    return { { "hour", r.hour }, { "day", r.day },       { "month", r.month },   { "kind", r.kind },     { "icon", r.icon },     { "mark", r.mark },
             { "text", r.text }, { "detail", r.detail }, { "hold", r.hold },     { "holdKey", r.holdKey }, { "player", r.player }, { "items", items } };
}

json rowJson(const HistoryRow& r) {
    return { { "hour", r.hour }, { "date", r.date }, { "day", r.day },   { "month", r.month },     { "title", r.title },
             { "text", r.text }, { "hold", r.hold }, { "holdKey", r.holdKey }, { "lore", r.lore } };
}

json rowJson(const LedgerRow& r) {
    return { { "debtor", r.debtor }, { "creditor", r.creditor }, { "kind", r.kind }, { "origin", r.origin }, { "made", r.made },
             { "favour", r.favour }, { "gold", r.gold },         { "due", r.due },   { "playerOwes", r.playerOwes }, { "resented", r.resented } };
}

json rowJson(const FollowerRow& r) {
    json places = json::array(), hunters = json::array(), away = json::array(), story = json::array();
    for (const auto& p : r.places) places.push_back({ { "name", p.name }, { "word", p.word } });
    for (const auto& h : r.hunters) hunters.push_back({ { "person", h.person }, { "name", h.name }, { "outfit", h.outfit }, { "hate", h.hate } });
    for (const auto& n : r.away) away.push_back({ { "date", n.date }, { "text", n.text } });
    for (const auto& n : r.story) story.push_back({ { "date", n.date }, { "text", n.text } });
    return { { "figure", r.figure },   { "female", r.female }, { "nemesisPerson", r.nemesisPerson }, { "held", r.held }, { "wounded", r.wounded },
             { "rattled", r.rattled }, { "dragonKills", r.dragonKills }, { "nemesisKills", r.nemesisKills }, { "mercies", r.mercies },
             { "robberies", r.robberies }, { "kidnapped", r.kidnapped }, { "places", places }, { "hunters", hunters }, { "awaySince", r.awaySince },
             { "awayUntil", r.awayUntil }, { "awayDays", r.awayDays }, { "away", away }, { "story", story },
             { "name", r.name },       { "title", r.title }, { "display", r.display }, { "with", r.withPlayer }, { "home", r.home },
             { "standing", r.standing }, { "nemesis", r.nemesis }, { "kills", r.kills }, { "namedKills", r.namedKills }, { "scars", r.scars },
             { "days", r.days },       { "downs", r.downs } };
}

json rowJson(const MetRow& r) {
    const auto notes = [](const std::vector<MetRow::Note>& v) {
        json out = json::array();
        for (const auto& n : v) out.push_back({ { "date", n.date }, { "text", n.text } });
        return out;
    };
    return { { "figure", r.figure }, { "person", r.person }, { "name", r.name }, { "role", r.role }, { "place", r.place }, { "seen", r.seen }, { "feeling", r.feeling }, { "bond", r.bond },
             { "tone", r.tone }, { "temper", r.temper }, { "mood", r.mood }, { "opinion", r.opinion }, { "fear", r.fear }, { "meetings", r.meetings }, { "talks", r.talks },
             { "female", r.female }, { "named", r.named }, { "memories", notes(r.memories) }, { "life", r.life }, { "diary", notes(r.diary) }, { "ties", notes(r.ties) } };
}

json rowJson(const TalkRow& r) { return { { "date", r.date }, { "town", r.town }, { "text", r.text } }; }

json rowJson(const LetterView& v) {
    json j = { { "id", v.id },         { "kind", v.kind },   { "fromPlayer", v.fromPlayer }, { "correspondent", v.correspondent },
               { "subject", v.subject }, { "body", v.body }, { "gold", v.gold },             { "sentOn", v.sentOn },
               { "status", v.status },   { "read", v.read } };
    if (!v.handRace.empty()) j["hand"] = { { "race", v.handRace }, { "seed", v.handSeed }, { "wits", v.handWits }, { "drunk", v.handDrunk } };
    if (!v.sealOutfit.empty()) j["seal"] = { { "outfit", v.sealOutfit }, { "name", v.sealName } };
    return j;
}

json rowJson(const Correspondent& c) {
    return { { "person", c.person }, { "name", c.name }, { "outfit", c.outfit }, { "hold", c.hold }, { "standing", c.standing } };
}

json rowJson(const PlaceStanding& p) {
    return { { "place", p.place }, { "renown", p.renown }, { "infamy", p.infamy }, { "fear", p.fear }, { "word", p.word } };
}

json rowJson(const CampView& c) {
    return { { "name", c.name },       { "hold", c.hold },     { "holder", c.holderName }, { "outlaw", c.outlaw }, { "hostile", c.hostile },
             { "empty", c.holderKey.empty() }, { "suppliesBurned", c.suppliesBurned }, { "dark", c.dark } };
}

template <class T>
json list(const std::vector<T>& v) {
    json a = json::array();
    for (const auto& x : v) a.push_back(rowJson(x));
    return a;
}

json settingsJson(const Settings& s) { return json::parse(settingsText(s)); }  // notices.cpp

json jobsJson(const std::vector<JobRow>& rows) {
    json a = json::array();
    for (const auto& r : rows)
        a.push_back({ { "id", r.id }, { "state", r.state }, { "kind", r.kind }, { "employer", r.employer }, { "giver", r.giver }, { "giverPerson", r.giverPerson },
                      { "text", r.text }, { "why", r.why }, { "hold", r.hold }, { "item", r.item }, { "deadline", r.deadline }, { "note", r.note },
                      { "reward", r.reward }, { "personal", r.personal }, { "title", r.title }, { "objective", r.objective }, { "giverRole", r.giverRole },
                      { "daysLeft", r.daysLeft }, { "mark", r.mark }, { "markName", r.markName }, { "markRole", r.markRole }, { "markKnown", r.markKnown },
                      { "markDead", r.markDead }, { "notes", r.notes }, { "difficulty", r.difficulty }, { "tracked", r.tracked } });
    return a;
}

// The broadsheets the player bought and the sim still keeps (the Letters section lists them): each the issue as its page
// reads it (news.h issueJson).
json papersJson(const std::vector<BroadsheetInfo>& owned) {
    json a = json::array();
    for (const auto& b : owned) {
        json issue = json::parse(b.pageJson, nullptr, false);
        if (issue.is_discarded()) continue;
        a.push_back(std::move(issue));
    }
    return a;
}

json wearableJson(const std::vector<PlayerPage::Wearable>& rows) {
    json out = json::array();
    for (const auto& r : rows) out.push_back({ { "title", r.title }, { "how", r.how }, { "foe", r.foe } });
    return out;
}

// The outfits he belongs to or is on trial for, and for the debug page those he could be put in.
json membershipsJson(const Simulation& sim) {
    json in = json::array(), can = json::array();
    for (const auto& m : sim.memberships())
        if (m.in || m.trial)
            in.push_back({ { "key", m.key }, { "name", m.name }, { "title", m.rankTitle }, { "trial", m.trial }, { "leader", m.state == "leader" }, { "stipend", m.stipend },
                           { "perks", m.perks }, { "nextTitle", m.nextTitle }, { "nextNeeds", m.nextNeeds } });
    for (const auto& [key, name] : sim.joinable()) can.push_back({ { "key", key }, { "name", name } });
    return { { "in", in }, { "can", can } };
}

// The squad map (world_squadmap.cpp): the land as SVG paths, 100 game units to the pixel, north up, and the marks on it.
json squadMapsJson(const Simulation& sim) {
    json out = json::array();
    const auto maps = sim.squadMaps();
    if (maps.empty()) return out;
    constexpr float kUnit = 100.0f, kEdge = 9000.0f;
    for (const auto& g : sim.squadGround()) {
        const auto m = std::ranges::find(maps, g.world, &SquadMap::world);
        if (m == maps.end()) continue;
        const auto x = [&](float v) { return static_cast<int>(std::lround((v - g.x0 + kEdge) / kUnit)); };
        const auto y = [&](float v) { return static_cast<int>(std::lround((g.y1 + kEdge - v) / kUnit)); };
        std::string roads;
        for (const auto& r : g.roads)
            for (std::size_t i = 0; i < r.size(); ++i) roads += std::format("{}{} {}", i ? "L" : "M", x(r[i].x), y(r[i].y));
        json land = json::array();
        for (const auto& l : g.land) {
            std::string d;
            for (const auto& p : l) d += std::format("M{} {}h0", x(p.x), y(p.y));
            land.push_back(std::move(d));
        }
        const auto places = [&](const std::vector<SquadGround::Place>& v) {
            json a = json::array();
            for (const auto& p : v) a.push_back({ { "name", p.name }, { "kind", p.kind }, { "x", x(p.x) }, { "y", y(p.y) } });
            return a;
        };
        json marks = json::array();
        for (const auto& k : m->marks)
            marks.push_back({ { "id", k.squad }, { "name", k.name }, { "side", k.side }, { "outfit", k.outfit }, { "icon", k.icon }, { "beast", k.beast }, { "place", k.place }, { "count", k.count },
                              { "doing", k.doing }, { "when", k.when }, { "hours", k.hours }, { "source", k.source }, { "x", x(k.x) }, { "y", y(k.y) }, { "r", std::lround(k.radius / kUnit) },
                              { "fresh", std::round(k.fresh * 100.0f) / 100.0f }, { "now", k.now }, { "own", k.own } });
        json find;
        if (!m->find.empty()) find = { { "what", m->find }, { "place", m->findPlace }, { "x", x(m->findX) }, { "y", y(m->findY) } };
        out.push_back({ { "find", find }, { "name", g.name }, { "here", m->here }, { "px", x(m->x) }, { "py", y(m->y) }, { "w", x(g.x1 + kEdge) }, { "h", y(g.y0 - kEdge) },
                        { "roads", roads }, { "land", land }, { "towns", places(g.towns) }, { "holds", places(g.holds) }, { "marks", marks } });
    }
    return out;
}

// Men of the player's own (world_squadlife.cpp): what they do, and where he may send them.
json commandJson(const SquadCommand& c) {
    if (!c.can) return nullptr;
    const auto targets = [](const std::vector<SquadCommand::Target>& v) {
        json a = json::array();
        for (const auto& t : v) a.push_back({ { "at", t.location }, { "name", t.name }, { "holder", t.holder } });
        return a;
    };
    constexpr const char* kTask[]{ "muster", "follow", "patrol", "hold", "raid", "dismiss" };
    return { { "outfit", c.outfit }, { "key", c.outfitKey }, { "mustered", c.mustered }, { "why", c.why }, { "cost", c.cost }, { "men", c.men }, { "task", kTask[static_cast<std::size_t>(c.task)] },
             { "doing", c.doing }, { "place", c.place }, { "names", c.names }, { "holds", targets(c.holds) }, { "raids", targets(c.raids) } };
}

json rankingsJson(const Rankings& r) {
    json f = json::array(), p = json::array();
    const auto news = [](const std::vector<StandingNews>& list) {
        json a = json::array();
        for (const auto& n : list) a.push_back({ { "day", n.day }, { "text", n.text } });
        return a;
    };
    const auto names = [](const std::vector<std::pair<std::string, std::string>>& list) {
        json a = json::array();
        for (const auto& [key, name] : list) a.push_back({ { "key", key }, { "name", name } });
        return a;
    };
    for (const auto& x : r.factions)
        if (!x.known) f.push_back({ { "place", x.place }, { "known", false } });
        else f.push_back({ { "place", x.place }, { "known", true }, { "key", x.key }, { "name", x.name }, { "side", x.side }, { "share", x.share }, { "men", x.men }, { "camps", x.camps }, { "word", x.word }, { "moved", x.moved },
                           { "leader", x.leader }, { "leaderName", x.leaderName }, { "foes", names(x.foes) }, { "friends", names(x.friends) }, { "news", news(x.news) } });
    for (const auto& x : r.fighters)
        if (!x.known) p.push_back({ { "place", x.place }, { "known", false } });
        else p.push_back({ { "place", x.place }, { "known", true }, { "player", x.player }, { "name", x.name }, { "outfit", x.outfit }, { "outfitKey", x.outfitKey }, { "title", x.title }, { "person", x.person }, { "kills", x.kills }, { "where", x.where },
                           { "threat", x.threat }, { "bySight", x.bySight }, { "nemesis", x.nemesis }, { "met", x.met }, { "beaten", x.beaten }, { "beatYou", x.beatYou }, { "news", news(x.news) } });
    return { { "factions", f }, { "fighters", p } };
}

json defeatsJson(const std::vector<DefeatRow>& rows) {
    json a = json::array();
    for (const auto& d : rows)
        a.push_back({ { "date", d.date }, { "what", d.what }, { "victor", d.victor }, { "victorPerson", d.victorPerson }, { "hold", d.hold } });
    return a;
}

}  // namespace

std::string menuJson(const Simulation& sim, const Settings& s, std::size_t chronicleMax, std::size_t xrayLines) {
    const PlayerPage pp = sim.playerPage();
    std::string date = sim.summary();
    date = date.substr(0, date.find(" | "));
    json root{
        { "date", date },
        { "settings", settingsJson(s) },
        { "nemeses", list(sim.nemesisList()) },
        { "command", commandJson(sim.squadCommand()) },
        { "factions", list(sim.factionList()) },
        { "camps", list(sim.camps()) },
        { "chronicle", list(sim.chronicleRows(chronicleMax)) },
        { "log", list(sim.logRows(logMax)) },
        { "history", list(sim.historyRows()) },
        { "letters", list(sim.letters()) },
        { "correspondents", list(sim.correspondents()) },
        { "papers", papersJson(sim.broadsheetsOwned()) },
        { "mailWaiting", sim.mailWaiting() },
        { "belongs", membershipsJson(sim) },
        { "standings", list(sim.standings()) },
        { "ledger", list(sim.ledgerRows()) },
        { "followers", list(sim.followerRows()) },
        { "met", list(sim.metRows()) },
        { "talk", list(sim.townTalk()) },
        { "squadMaps", squadMapsJson(sim) },
        { "rankings", rankingsJson(sim.rankings()) },
        { "player",
          { { "jobs", jobsJson(pp.jobs) },
            { "bounties", pp.bounties },
            { "jobsDone", pp.jobsDone },
            { "jobsFailed", pp.jobsFailed },
            { "defeats", defeatsJson(pp.defeats) },
            { "defeatCount", pp.defeatCount },
            { "captive", pp.captive },
            { "title", { { "holder", pp.title.holder }, { "female", pp.title.female }, { "name", pp.title.name }, { "epithet", pp.title.epithet }, { "outfit", pp.title.outfit },
                         { "since", pp.title.since }, { "fame", pp.title.fame }, { "passes", pp.title.passes }, { "admirers", pp.title.admirers },
                         { "band", pp.title.band }, { "gateOpen", pp.title.gateOpen }, { "knownIn", pp.title.knownIn } } },
            { "titles", pp.titles },
            { "wearable", wearableJson(pp.wearable) },
            { "worn", pp.worn },
            { "earned", pp.earned },
            { "wipedOut", pp.wipedOut },
            { "openGround", pp.openGround },
            { "mainQuest", pp.mainQuest },
            { "visited", pp.visited },
            { "align", alignJson(pp.align) },
            { "counts",
              { { "crimesSeen", pp.crimesSeen }, { "reported", pp.reported }, { "silenced", pp.silenced }, { "rescues", pp.rescues },
                { "charity", pp.charity }, { "heals", pp.heals }, { "campsCleared", pp.campsCleared }, { "kindnesses", pp.kindnesses } } } } },
        { "xray", sim.xrayText(xrayLines) },
    };
    return root.dump(-1, ' ', false, json::error_handler_t::replace);
}

std::string pageJson(const PersonPage& p) {
    const json j{ { "person", p.person },   { "name", p.name },   { "epithet", p.epithet }, { "outfit", p.outfit },   { "rank", p.rank },
                  { "race", p.race },       { "temper", p.temper }, { "trade", p.trade },   { "faith", p.faith },     { "patron", p.patron },
                  { "home", p.home },       { "age", p.age },     { "hate", p.hate },       { "status", p.status },   { "debt", p.debt },
                  { "marks", p.marks },     { "remembers", p.remembers }, { "story", p.story }, { "kin", p.kin },
                  { "encounters", p.encounters }, { "defeats", p.defeats }, { "mercies", p.mercies }, { "scars", p.scars }, { "threat", p.threat },
                  { "grudge", p.grudge },   { "nemesis", p.nemesis }, { "alive", p.alive }, { "met", p.met }, { "known", p.known }, { "named", p.named }, { "leads", p.leads }, { "factsKnown", p.factsKnown }, { "why", p.why },
                  { "beatPlayer", p.beatPlayer }, { "took", p.took }, { "title", p.title }, { "fame", p.fame },
                  { "level", p.level }, { "levelGained", p.levelGained }, { "levelProgress", p.levelProgress }, { "trains", p.trains } };
    json jj = j;
    jj["female"] = p.female;
    jj["life"] = p.life;
    jj["diary"] = json::array();
    for (const auto& [date, text] : p.diary) jj["diary"].push_back({ { "date", date }, { "text", text } });
    jj["skills"] = json::array();
    for (const auto& [name, value] : p.skills) jj["skills"].push_back({ { "name", name }, { "value", value } });
    jj["facts"] = json::array();
    for (const auto& f : p.facts)
        jj["facts"].push_back({ { "key", f.key }, { "label", f.label }, { "text", f.text }, { "known", f.known }, { "tone", f.tone } });
    return jj.dump(-1, ' ', false, json::error_handler_t::replace);
}

std::string cardJson(const NameCard& c) {
    const json j{ { "name", c.name }, { "outfit", c.outfit }, { "rank", c.rank }, { "line", c.line }, { "hate", c.hate }, { "nemesis", c.nemesis }, { "level", c.level } };
    return j.dump(-1, ' ', false, json::error_handler_t::replace);
}

std::string cardJson(const TitleCard& c) {
    const json j{ { "name", c.name }, { "epithet", c.epithet }, { "display", c.display }, { "subtitle", c.subtitle }, { "line", c.line }, { "taunt", c.taunt }, { "join", c.join }, { "person", c.person } };
    return j.dump(-1, ' ', false, json::error_handler_t::replace);
}

BookText menuBook(const Simulation& sim, std::size_t chronicleMax) {
    BookText b;
    auto e = [](const std::string& s) { return escapeBookText(s); };
    std::string date = sim.summary();
    date = date.substr(0, date.find(" | "));
    b.title("Grudgeborn").center(e(date)).rule();

    b.heading("Who Hates You");
    const auto nem = sim.nemesisList();
    if (nem.empty()) b.para("No one you know of holds a grudge.");
    for (std::size_t i = 0; i < nem.size() && i < 14; ++i) {
        const auto& r = nem[i];
        std::string line = std::format("<b>{}</b>{} - {}", e(r.name), r.outfit.empty() ? "" : ", " + e(r.outfit), e(r.hate));
        if (!r.against.empty()) line += " (against " + e(r.against) + ")";
        if (!r.why.empty()) line += ". Remembers " + e(r.why);
        line += std::format(". {}{}.", e(r.status), r.lastSeen.empty() ? "" : ", last seen in " + e(r.lastSeen));
        b.para(line);
    }

    if (const auto al = sim.playerPage().align; al.on) {
        b.pageBreak().heading("Reputation");
        b.para(std::format("Across Skyrim: <b>{}</b> ({}). {}", e(al.rank), al.overall, e(al.line)));
        if (!al.hereHold.empty())
            b.para(std::format("In {} you are {}.", e(al.hereHold), e(al.hereRank)));
        if (al.trueRank != al.rank) b.para(std::format("Only you know you are {}.", e(al.trueRank)));
        if (!al.known.empty()) {
            b.para("What people know of you:");
            static constexpr std::pair<const char*, const char*> kLabels[]{ { "who", "Who you are" }, { "arm", "You fight with" }, { "voice", "You fight with" },
                { "skill", "Skilled in" }, { "with", "You stand with" }, { "deed", "Known for" }, { "crime", "Crimes" }, { "wanted", "Wanted in" } };
            std::string line, last;
            for (const auto& k : al.known) {
                const auto it = std::ranges::find(kLabels, std::string_view(k.kind), [](const auto& l) { return std::string_view(l.first); });
                const std::string label = it == std::end(kLabels) ? "" : it->second;
                if (label != last && !line.empty()) b.para(line + "."), line.clear();
                line += (label == last ? ", " : label + ": ") + e(k.text) + (k.note.empty() ? "" : " (" + e(k.note) + ")");
                last = label;
            }
            b.para(line + ".");
        }
        for (const auto& r : al.outfits) b.para(std::format("{} {}.", e(r.name), e(r.word)));
        for (std::size_t i = 0; i < al.deeds.size() && i < 8; ++i)
            b.para(std::format("{}: you {}{}.", e(al.deeds[i].date), e(al.deeds[i].what), al.deeds[i].known ? "" : " (no one knows)"));
    }

    b.pageBreak().heading("Factions");
    const auto fac = sim.factionList();
    if (fac.empty()) b.para("No outfit knows your name yet.");
    for (std::size_t i = 0; i < fac.size() && i < 12; ++i) {
        const auto& f = fac[i];
        std::string line = std::format("<b>{}</b> - {}", e(f.name), e(f.standing));
        if (!f.power) {
            if (!f.leader.empty()) line += ", led by " + e(f.leader);
            line += std::format(", {} named men and {} more", f.named, f.men);
            if (!f.favour.empty()) line += ". " + e(f.favour);
            for (const auto& w : f.wars) line += ". " + e(w);
        }
        b.para(line + ".");
    }
    const auto led = sim.ledgerRows();
    if (!led.empty()) {
        b.heading("Debts");
        for (std::size_t i = 0; i < led.size() && i < 10; ++i) {
            const auto& d = led[i];
            b.para(std::format("{} {} {}{} ({}).", e(d.debtor), d.playerOwes ? "owe" : "owes", e(d.creditor), d.gold > 0 ? std::format(" {} septims", d.gold) : "",
                               e(d.origin.empty() ? d.kind : d.origin)));
        }
    }

    b.pageBreak().heading("Your Name");
    const PlayerPage pp = sim.playerPage();
    if (!pp.titles.empty()) {
        std::string t;
        for (const auto& x : pp.titles) t += (t.empty() ? "" : ", ") + e(x);
        b.para("They call you " + t + ".");
    }
    for (const auto& x : pp.earned) b.para(e(x) + ".");
    for (const auto& x : pp.wipedOut) b.para(e(x) + ".");
    for (const auto& s : sim.standings()) b.para(std::format("{}: {}.", e(s.place), e(s.word)));
    for (const auto& f : sim.followerRows())
        b.para(std::format("<b>{}</b>{}: {} kills{}.", e(f.display), f.withPlayer ? " (with you)" : "", f.kills,
                           f.nemesis.empty() ? "" : ", wants " + e(f.nemesis) + " dead"));

    b.pageBreak().heading("History");
    for (const auto& h : sim.historyRows()) b.fine(e(h.date)).para("<b>" + e(h.title) + ".</b> " + e(h.text));
    b.pageBreak().heading("Chronicle");
    const auto ch = sim.chronicleRows(chronicleMax);
    if (ch.empty()) b.para("Nothing has reached your ears.");
    for (const auto& c : ch) {
        const std::string count = c.items.size() > 1 ? std::format(" ({} times)", c.items.size()) : std::string{};
        b.fine(e(c.date + ", " + c.hold)).para(e(c.text + count + (c.detail.empty() ? "" : " " + c.detail)));
    }
    b.pageBreak().heading("World log");
    const auto lg = sim.logRows(chronicleMax);
    if (lg.empty()) b.para("Nothing has happened yet.");
    for (const auto& c : lg) b.fine(e(c.day + ", " + c.month + " - " + c.hold)).para(e(c.text));
    return b;
}

}  // namespace ui
}  // namespace gb
