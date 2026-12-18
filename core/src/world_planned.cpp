// Planned events: the shared model (gb/planned.h). A behaviour plans an event at a place and a time window; each hour,
// events whose window passed are resolved by their kind's handler, live ones when the game reports how they ended.
// Nothing here knows what an event means: each behaviour registers its kinds (World::addPlannedHandler).
#include "gb/calendar.h"
#include "gb/world.h"
#include "rules_planned.h"

#include <algorithm>
#include <format>
#include <nlohmann/json.hpp>

namespace gb {

using json = nlohmann::json;
namespace rn = rules::planned;

std::string_view toString(SpotKind k) {
    static constexpr std::string_view n[]{ "road", "home", "shop", "inn", "farm", "hall", "field", "town", "keep", "wilds" };
    static_assert(std::size(n) == static_cast<std::size_t>(SpotKind::Count));
    return n[static_cast<int>(k)];
}
std::string_view toString(PlannedState s) {
    static constexpr std::string_view n[]{ "planned", "live", "done", "foiled", "void" };
    static_assert(std::size(n) == static_cast<std::size_t>(PlannedState::Count));
    return n[static_cast<int>(s)];
}
std::string_view toString(EvidenceKind k) {
    static constexpr std::string_view n[]{ "body", "missing", "open grave", "burgled", "mark", "tunnel", "scorch", "trail", "guards", "fear", "note", "carcass" };
    static_assert(std::size(n) == static_cast<std::size_t>(EvidenceKind::Count));
    return n[static_cast<int>(k)];
}

namespace {

bool ended(PlannedState s) { return s == PlannedState::Done || s == PlannedState::Foiled || s == PlannedState::Void; }

// "a|b": any of these Location editor IDs.
bool locationMatches(const std::string& spec, const std::vector<std::string>& here) {
    if (spec.empty()) return false;
    std::size_t start = 0;
    while (start <= spec.size()) {
        const auto bar = spec.find('|', start);
        const std::string one = spec.substr(start, bar == std::string::npos ? std::string::npos : bar - start);
        if (!one.empty() && std::ranges::find(here, one) != here.end()) return true;
        if (bar == std::string::npos) break;
        start = bar + 1;
    }
    return false;
}

bool busyAt(const Spot& s, const PlanContext& ctx) { return !s.location.empty() && locationMatches(s.location, ctx.busy); }

json spotJson(const Spot& s) {
    return { { "k", static_cast<int>(s.kind) }, { "n", s.name }, { "h", s.hold }, { "t", s.town }, { "l", s.location }, { "f", s.form } };
}
Spot spotFrom(const json& j) {
    Spot s;
    s.kind = static_cast<SpotKind>(std::clamp(j.value("k", 0), 0, static_cast<int>(SpotKind::Count) - 1));
    s.name = j.value("n", "");
    s.hold = j.value("h", "");
    s.town = j.value("t", "");
    s.location = j.value("l", "");
    s.form = j.value("f", "");
    return s;
}

}  // namespace

void World::addPlannedHandler(const std::string& kind, PlannedHandler h) { plannedHandlers_[kind] = std::move(h); }

const PlannedEvent& World::planEvent(PlannedEvent e) {
    e.id = nextPlanned_++;
    e.planned = now_;
    e.state = PlannedState::Planned;
    if (e.until <= e.from) e.until = e.from + 1;
    planned_.push_back(std::move(e));
    return planned_.back();
}

PlannedEvent* World::plannedEvent(PlannedId id) {
    for (auto& e : planned_)
        if (e.id == id) return &e;
    return nullptr;
}
const PlannedEvent* World::plannedEvent(PlannedId id) const {
    for (const auto& e : planned_)
        if (e.id == id) return &e;
    return nullptr;
}

std::vector<const PlannedEvent*> World::upcomingPlanned(OutfitId outfit) const {
    std::vector<const PlannedEvent*> out;
    for (const auto& e : planned_)
        if (e.state == PlannedState::Planned && e.until > now_ && (outfit == kNoOutfit || e.outfit == outfit)) out.push_back(&e);
    std::ranges::sort(out, [](const PlannedEvent* a, const PlannedEvent* b) { return a->from != b->from ? a->from < b->from : a->id < b->id; });
    return out;
}

bool World::foilPlanned(PlannedId id, const std::string& how) {
    PlannedEvent* e = plannedEvent(id);
    if (!e || ended(e->state)) return false;
    e->state = PlannedState::Foiled;
    e->foiledByPlayer = true;
    e->ended = now_;
    e->outcome = how;
    return true;
}

bool World::callOffPlanned(PlannedId id, const std::string& why) {
    PlannedEvent* e = plannedEvent(id);
    if (!e || e->state != PlannedState::Planned) return false;
    e->state = PlannedState::Void;
    e->ended = now_;
    e->outcome = why;
    return true;
}

void World::settlePlanned(PlannedEvent& e, const PlannedReport* report) {
    auto it = plannedHandlers_.find(e.kind);
    e.skipped = !report && skipping_;
    if (it != plannedHandlers_.end() && it->second.resolve) it->second.resolve(e, report);
    if (!ended(e.state)) e.state = PlannedState::Done;  // a handler that forgot to say: it happened
    e.ended = now_;
    levelsPlanned(e);  // the men on it practised: blood, or quiet work (world_levels.cpp)
}

void World::plannedHourly() {
    // By index: a handler may plan further events or leave evidence while we walk the list.
    for (std::size_t i = 0; i < planned_.size(); ++i) {
        PlannedEvent& e = planned_[i];
        if (e.state == PlannedState::Planned) {
            auto it = plannedHandlers_.find(e.kind);
            if (it != plannedHandlers_.end() && it->second.still && !it->second.still(e)) {
                planned_[i].state = PlannedState::Void;
                planned_[i].ended = now_;
                if (planned_[i].outcome.empty()) planned_[i].outcome = "It never happened.";
                continue;
            }
            if (now_ >= planned_[i].until) settlePlanned(planned_[i], nullptr);
        } else if (e.state == PlannedState::Live && now_ >= e.until + rn::kLiveGrace) {
            settlePlanned(planned_[i], nullptr);  // the game never said how it ended: the sim settles it
        }
    }
    if (now_ % kHoursPerDay == 0) prunePlanned();
}

void World::prunePlanned() {
    std::erase_if(evidence_, [&](const Evidence& ev) { return ev.until <= now_; });
    if (evidence_.size() > static_cast<std::size_t>(rn::kEvidenceMax)) evidence_.erase(evidence_.begin(), evidence_.end() - rn::kEvidenceMax);
    std::erase_if(planned_, [&](const PlannedEvent& e) { return ended(e.state) && now_ - e.ended > rn::kKeepEnded; });
    std::size_t done = static_cast<std::size_t>(std::ranges::count_if(planned_, [](const PlannedEvent& e) { return ended(e.state); }));
    for (auto it = planned_.begin(); it != planned_.end() && done > static_cast<std::size_t>(rn::kKeepEndedMax);) {
        if (ended(it->state)) {
            it = planned_.erase(it);
            --done;
        } else {
            ++it;
        }
    }
}

bool World::atSpot(const Spot& s, const PlanContext& ctx) const {
    switch (s.kind) {
    case SpotKind::Road:
    case SpotKind::Field: return ctx.outdoors && !s.hold.empty() && ctx.hold == s.hold && ctx.town.empty();
    case SpotKind::Town: return !s.town.empty() && ctx.town == s.town;
    default:
        if (!s.location.empty()) return locationMatches(s.location, ctx.locations);
        return !s.town.empty() && ctx.town == s.town;  // "his home in Whiterun": anywhere in that town
    }
}

std::optional<PlannedScene> World::plannedScene(const PlanContext& ctx, std::vector<PersonId>* actors) {
    if (ctx.inQuestScene || ctx.inCombat) return std::nullopt;
    for (auto& e : planned_) {
        if (e.state != PlannedState::Planned || e.unstageable || now_ < e.from || now_ >= e.until) continue;
        if (actionPlan(e.id)) continue;  // action-layer: an event with steps is played by the action toolkit (pollActions)
        if (!atSpot(e.spot, ctx) || busyAt(e.spot, ctx)) continue;
        auto it = plannedHandlers_.find(e.kind);
        if (it == plannedHandlers_.end()) continue;
        if (it->second.stageable && !it->second.stageable(e)) continue;
        e.state = PlannedState::Live;
        e.live = true;
        PlannedScene sc;
        sc.id = e.id;
        sc.kind = e.kind;
        if (const Outfit* o = outfit(e.outfit)) sc.outfitKey = o->key;
        sc.spot = e.spot;
        sc.progress = std::clamp(static_cast<float>(now_ - e.from) / static_cast<float>(std::max<std::int64_t>(1, e.until - e.from)), 0.0f, 1.0f);
        if (const Person* t = person(e.target)) sc.targetRef = t->gameRef;
        sc.targetWho = e.targetWho;
        sc.targetRace = e.targetRace;
        sc.targetFemale = e.targetFemale;
        sc.unnamed = e.unnamed;
        if (it->second.scene) it->second.scene(e, sc);
        if (actors) *actors = e.actors;
        return sc;
    }
    // Nothing here, but something under way nearby: a word in town, now and then.
    if (now_ - lastHint_ < rn::kHintCooldown || ctx.town.empty()) return std::nullopt;
    for (auto& e : planned_) {
        if (e.state != PlannedState::Planned || e.hinted || now_ < e.from || now_ >= e.until) continue;
        const bool near = e.spot.town == ctx.town || (e.spot.town.empty() && e.spot.hold == ctx.hold);
        if (!near || atSpot(e.spot, ctx)) continue;
        auto it = plannedHandlers_.find(e.kind);
        if (it == plannedHandlers_.end() || !it->second.hint) continue;
        std::string text = it->second.hint(e);
        if (text.empty()) continue;
        e.hinted = true;
        lastHint_ = now_;
        PlannedScene sc;
        sc.id = e.id;
        sc.kind = e.kind;
        sc.spot = e.spot;
        sc.hint = true;
        sc.text = std::move(text);
        return sc;
    }
    return std::nullopt;
}

void World::plannedEnded(PlannedId id, const PlannedReport& r) {
    PlannedEvent* e = plannedEvent(id);
    if (!e || e->state != PlannedState::Live) return;
    if (!r.staged) {  // the game could place no one: back to waiting, and the sim settles it when the window passes
        e->state = PlannedState::Planned;
        e->live = false;
        e->unstageable = true;
        return;
    }
    settlePlanned(*e, &r);
}

const Evidence& World::leaveEvidence(Evidence ev) {
    ev.id = nextEvidence_++;
    if (ev.from == 0) ev.from = now_;
    if (ev.until <= ev.from) ev.until = ev.from + 3 * kHoursPerDay;
    if (PlannedEvent* e = plannedEvent(ev.event); e && !e->evidence) e->evidence = ev.id;
    evidence_.push_back(std::move(ev));
    return evidence_.back();
}

std::vector<Evidence> World::evidenceAt(const PlanContext& ctx) {
    std::vector<Evidence> out;
    for (auto& ev : evidence_) {
        if (ev.found || now_ < ev.from || now_ >= ev.until || !atSpot(ev.spot, ctx) || busyAt(ev.spot, ctx)) continue;
        ev.found = true;
        out.push_back(ev);
    }
    std::ranges::sort(out, [](const Evidence& a, const Evidence& b) { return a.step != b.step ? a.step < b.step : a.id < b.id; });
    return out;
}

// ---- saves ---------------------------------------------------------------------------------------

// A live scene can't outlast the game session that played it: it is saved as still waiting.
void World::plannedToJson(json& root) const {
    json events = json::array();
    for (const auto& e : planned_) {
        json j{ { "id", e.id }, { "k", e.kind }, { "o", e.outfit }, { "a", e.actors }, { "u", e.unnamed }, { "t", e.target }, { "tw", e.targetWho },
                { "tr", static_cast<int>(e.targetRace) }, { "tf", e.targetFemale }, { "ag", e.against }, { "c", e.client }, { "j", e.contract },
                { "s", spotJson(e.spot) }, { "p", e.planned }, { "fr", e.from }, { "un", e.until }, { "st", static_cast<int>(e.state == PlannedState::Live ? PlannedState::Planned : e.state) },
                { "v", e.verb }, { "out", e.outcome }, { "end", e.ended }, { "r", e.result }, { "loot", e.loot }, { "ev", e.evidence } };
        std::uint32_t flags = (e.live ? 1u : 0u) | (e.unstageable ? 2u : 0u) | (e.skipped ? 4u : 0u) | (e.hinted ? 8u : 0u) | (e.foiledByPlayer ? 16u : 0u);
        if (flags) j["fl"] = flags;
        // faction-hunts: the hunts' own fields, only when set
        if (!e.targets.empty()) j["hT"] = e.targets;
        if (e.targetsPlayer) j["hP"] = true;
        if (!e.pattern.empty()) j["hPat"] = e.pattern;
        if (!e.signs.empty()) j["hS"] = e.signs;
        if (!e.tag.empty()) j["hTag"] = e.tag;
        if (e.link) j["hL"] = e.link;
        events.push_back(std::move(j));
    }
    json ev = json::array();
    for (const auto& x : evidence_)
        ev.push_back({ { "id", x.id }, { "e", x.event }, { "k", static_cast<int>(x.kind) }, { "s", spotJson(x.spot) }, { "t", x.text }, { "p", x.person },
                       { "r", static_cast<int>(x.race) }, { "f", x.female }, { "b", x.gameBase }, { "n", x.step }, { "fr", x.from }, { "un", x.until },
                       { "fd", x.found }, { "pl", x.place }, { "pd", x.placed } });  // pl, pd: action-layer
    root["planned"] = { { "next", nextPlanned_ }, { "nextEvidence", nextEvidence_ }, { "events", std::move(events) }, { "evidence", std::move(ev) } };
}

void World::plannedFromJson(const json& root, const std::vector<OutfitId>& remap) {
    auto it = root.find("planned");
    if (it == root.end()) return;  // a save from before planned events
    const json& pj = *it;
    auto map = [&](OutfitId old) { return old < remap.size() ? remap[old] : kNoOutfit; };
    nextPlanned_ = pj.value("next", PlannedId{ 1 });
    nextEvidence_ = pj.value("nextEvidence", std::uint32_t{ 1 });
    for (const auto& j : pj.value("events", json::array())) {
        PlannedEvent e;
        e.id = j.value("id", PlannedId{ 0 });
        e.kind = j.value("k", "");
        e.outfit = map(j.value("o", kNoOutfit));
        e.actors = j.value("a", std::vector<PersonId>{});
        e.unnamed = j.value("u", 0);
        e.target = j.value("t", kNoPerson);
        e.targetWho = j.value("tw", "");
        e.targetRace = static_cast<Race>(std::clamp(j.value("tr", 0), 0, static_cast<int>(Race::Count) - 1));
        e.targetFemale = j.value("tf", false);
        e.against = map(j.value("ag", kNoOutfit));
        e.client = j.value("c", kNoPerson);
        e.contract = j.value("j", JobRef{ 0 });
        e.spot = spotFrom(j.value("s", json::object()));
        e.planned = j.value("p", std::int64_t{ 0 });
        e.from = j.value("fr", std::int64_t{ 0 });
        e.until = j.value("un", std::int64_t{ 0 });
        e.state = static_cast<PlannedState>(std::clamp(j.value("st", 0), 0, static_cast<int>(PlannedState::Count) - 1));
        e.verb = j.value("v", "");
        e.outcome = j.value("out", "");
        e.ended = j.value("end", std::int64_t{ 0 });
        e.result = j.value("r", std::uint32_t{ 0 });
        e.loot = j.value("loot", 0);
        e.evidence = j.value("ev", std::uint32_t{ 0 });
        const std::uint32_t fl = j.value("fl", std::uint32_t{ 0 });
        e.live = fl & 1u;
        e.unstageable = fl & 2u;
        e.skipped = fl & 4u;
        e.hinted = fl & 8u;
        e.foiledByPlayer = fl & 16u;
        e.targets = j.value("hT", std::vector<PersonId>{});  // faction-hunts
        e.targetsPlayer = j.value("hP", false);
        e.pattern = j.value("hPat", "");
        e.signs = j.value("hS", std::vector<std::string>{});
        e.tag = j.value("hTag", "");
        e.link = j.value("hL", std::uint32_t{ 0 });
        if (e.id && !e.kind.empty()) planned_.push_back(std::move(e));
    }
    for (const auto& j : pj.value("evidence", json::array())) {
        Evidence x;
        x.id = j.value("id", std::uint32_t{ 0 });
        x.event = j.value("e", PlannedId{ 0 });
        x.kind = static_cast<EvidenceKind>(std::clamp(j.value("k", 0), 0, static_cast<int>(EvidenceKind::Count) - 1));
        x.spot = spotFrom(j.value("s", json::object()));
        x.text = j.value("t", "");
        x.person = j.value("p", kNoPerson);
        x.race = static_cast<Race>(std::clamp(j.value("r", 0), 0, static_cast<int>(Race::Count) - 1));
        x.female = j.value("f", false);
        x.gameBase = j.value("b", std::uint32_t{ 0 });
        x.step = j.value("n", 0);
        x.from = j.value("fr", std::int64_t{ 0 });
        x.until = j.value("un", std::int64_t{ 0 });
        x.found = j.value("fd", false);
        x.place = j.value("pl", "");      // action-layer
        x.placed = j.value("pd", false);  // action-layer
        evidence_.push_back(std::move(x));
    }
}

}  // namespace gb
