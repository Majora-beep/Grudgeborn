// Action plans (gb/plan.h): the steps the actors of a planned event (gb/planned.h) carry out at a real place.
// Nobody watching: the sim moves the steps along by the hour, using its estimate of how long each takes, and when they
// are done (or the window closes) settles the event through its handler. The player there: the plugin
// (plugin/src/actions.cpp) plays them out with real actors from the step the sim has reached, reports each step, and
// hands them back if he leaves, sleeps or waits (or simply goes quiet for rules::plans::kLiveStaleHours).
#include "gb/calendar.h"
#include "gb/world.h"
#include "rules_plans.h"

#include <algorithm>
#include <cmath>
#include <format>
#include <fstream>
#include <nlohmann/json.hpp>
#include <stdexcept>

namespace gb {

namespace R = rules::plans;
using nlohmann::json;

// ---- names ---------------------------------------------------------------------------------------

namespace {
constexpr std::string_view kStepNames[]{ "Travel", "Run",  "Sneak", "WaitUntil", "Loiter", "EnterHome", "LeaveHome", "Sleep",
                                         "Follow", "Escort", "Flee", "ReturnHome", "Cast", "Idle", "Knockout", "Kill",
                                         "Take",   "Plant", "SetFire", "Fight", "StopFight", "Evidence" };
static_assert(std::size(kStepNames) == static_cast<std::size_t>(StepKind::Count));
constexpr std::string_view kStepStates[]{ "Pending", "Running", "Done", "Failed", "Skipped" };
constexpr std::string_view kPlanStates[]{ "Planned", "Underway", "Live", "Done", "Failed", "Cancelled" };
constexpr std::string_view kPlanEnds[]{ "None", "OffScreen", "Live", "HandedBack", "Interrupted", "Dead" };

template <class E, std::size_t N>
std::string_view nameOf(const std::string_view (&names)[N], E e) {
    const auto i = static_cast<std::size_t>(e);
    return i < N ? names[i] : std::string_view{ "?" };
}

bool eventOver(PlannedState s) { return s == PlannedState::Done || s == PlannedState::Foiled || s == PlannedState::Void; }

bool isTravel(StepKind k) {
    switch (k) {
    case StepKind::Travel: case StepKind::Run: case StepKind::Sneak: case StepKind::Escort: case StepKind::Flee:
    case StepKind::ReturnHome: return true;
    default: return false;
    }
}

// "place:riverwood_alvor.inside" -> ("place", "riverwood_alvor", "inside")
struct Target {
    std::string kind, key, part;
};
Target parseTarget(const std::string& t) {
    Target out;
    const auto colon = t.find(':');
    if (colon == std::string::npos) return out;
    out.kind = t.substr(0, colon);
    out.key = t.substr(colon + 1);
    if (out.kind == "place")
        if (const auto dot = out.key.find('.'); dot != std::string::npos) {
            out.part = out.key.substr(dot + 1);
            out.key.resize(dot);
        }
    return out;
}
}  // namespace

std::string_view toString(StepKind k) { return nameOf(kStepNames, k); }
std::string_view toString(StepState s) { return nameOf(kStepStates, s); }
std::string_view toString(ActionState s) { return nameOf(kPlanStates, s); }
std::string_view toString(PlanEnd e) { return nameOf(kPlanEnds, e); }
std::optional<StepKind> stepKindNamed(std::string_view s) {
    for (std::size_t i = 0; i < std::size(kStepNames); ++i)
        if (kStepNames[i] == s) return static_cast<StepKind>(i);
    return std::nullopt;
}
std::optional<EvidenceKind> evidenceKindNamed(std::string_view s) {
    for (int i = 0; i < static_cast<int>(EvidenceKind::Count); ++i)
        if (toString(static_cast<EvidenceKind>(i)) == s) return static_cast<EvidenceKind>(i);
    return std::nullopt;
}

// ---- data/actions.json ---------------------------------------------------------------------------

const ActionPlace* ActionData::place(const std::string& key) const {
    for (const auto& p : places)
        if (p.key == key) return &p;
    return nullptr;
}

ActionData loadActionData(const std::filesystem::path& folder) {
    ActionData d;
    const auto file = folder / "actions.json";
    std::ifstream in(file, std::ios::binary);
    if (!in) return d;
    json root;
    try {
        root = json::parse(in, nullptr, true, /*ignore_comments*/ true);
        for (const auto& pj : root.value("places", json::array())) {
            ActionPlace p;
            p.key = pj.at("key");
            p.name = pj.value("name", p.key);
            p.kind = pj.value("kind", "house");
            p.hold = pj.at("hold");
            p.town = pj.value("town", "");
            p.door = pj.value("door", "");
            p.insideDoor = pj.value("insideDoor", "");
            p.bed = pj.value("bed", "");
            p.container = pj.value("container", "");
            p.marker = pj.value("marker", "");
            p.cell = pj.value("cell", "");
            p.lockLevel = pj.value("lockLevel", 0);
            p.owner = pj.value("owner", "");
            if (d.place(p.key)) throw std::runtime_error("place " + p.key + " twice");
            d.places.push_back(std::move(p));
        }
        const json forms = root.value("forms", json::object());
        d.forms.spells = forms.value("spells", std::map<std::string, std::string>{});
        d.forms.idles = forms.value("idles", std::map<std::string, std::string>{});
        d.forms.items = forms.value("items", std::map<std::string, std::string>{});
        d.forms.hazards = forms.value("hazards", std::map<std::string, std::string>{});
    } catch (const std::exception& e) {
        throw std::runtime_error(file.string() + ": " + e.what());
    }
    d.loaded = true;
    return d;
}

// ---- planning ------------------------------------------------------------------------------------

void World::registerBehaviour(const std::string& kind, PlanBehaviour b) { behaviours_[kind] = std::move(b); }

ActionPlan* World::actionPlan(PlannedId event) {
    for (auto& a : plans_)
        if (a.event == event) return &a;
    return nullptr;
}
const ActionPlan* World::actionPlan(PlannedId event) const {
    for (const auto& a : plans_)
        if (a.event == event) return &a;
    return nullptr;
}

int World::campIndexNamed(const std::string& name) const {
    for (int i = 0; i < static_cast<int>(camps_.size()); ++i)
        if (camps_[i].name == name) return i;
    return -1;
}

PlannedId World::planAction(PlannedEvent e, ActionPlan a) {
    if (e.kind.empty() || a.steps.empty() || e.actors.empty() || e.until <= now_ || e.until <= e.from) return 0;
    for (PersonId id : e.actors) {
        const Person* p = person(id);
        if (!p || !p->active()) return 0;
    }
    for (const auto& s : a.steps) {
        if (s.who >= static_cast<int>(e.actors.size()) || s.other >= static_cast<int>(e.actors.size())) return 0;
        const Target t = parseTarget(s.target);
        if (t.kind == "place" && !data_.actions.place(t.key)) return 0;
        if (t.kind == "camp" && campIndexNamed(t.key) < 0) return 0;
        if (s.kind == StepKind::Evidence && !evidenceKindNamed(s.param)) return 0;
    }
    if (!a.place.empty() && !data_.actions.place(a.place)) return 0;
    if (const Target h = parseTarget(a.home); h.kind == "camp" && campIndexNamed(h.key) < 0) return 0;
    const std::int64_t from = e.from;
    const PlannedId id = planEvent(std::move(e)).id;
    a.event = id;
    a.state = ActionState::Planned;
    a.how = PlanEnd::None;
    a.step = 0;
    a.stepSince = from;
    a.lastReport = 0;
    a.seen = false;
    for (auto& s : a.steps) s.state = StepState::Pending;
    plans_.push_back(std::move(a));
    return id;
}

// ---- where things are, how long they take ---------------------------------------------------------

std::string World::targetHold(const std::string& target) const {
    const Target t = parseTarget(target);
    if (t.kind == "place")
        if (const ActionPlace* p = data_.actions.place(t.key)) return p->hold;
    if (t.kind == "camp")
        if (int c = campIndexNamed(t.key); c >= 0) return camps_[c].hold;
    if (t.kind == "person")
        if (const Person* p = person(static_cast<PersonId>(std::strtoul(t.key.c_str(), nullptr, 10)))) return p->lastSeenHold.empty() ? p->homeHold : p->lastSeenHold;
    return {};
}

float World::stepTravelHours(const std::string& from, const std::string& to) const {
    if (from == to || to.empty()) return 0;
    const Target a = parseTarget(from), b = parseTarget(to);
    if (a.kind == "place" && b.kind == "place" && a.key == b.key) return R::kSamePlaceHours;
    const std::string ha = targetHold(from), hb = targetHold(to);
    if (ha.empty() || hb.empty()) return R::kUnknownTravelHours;
    if (ha == hb) return R::kSameHoldHours;
    auto pa = data_.holdMap.find(ha), pb = data_.holdMap.find(hb);
    if (pa == data_.holdMap.end() || pb == data_.holdMap.end()) return R::kUnknownTravelHours;
    const float dx = pa->second.first - pb->second.first, dy = pa->second.second - pb->second.second;
    return R::kHoldTravelBase + std::sqrt(dx * dx + dy * dy) * R::kHoursPerMapUnit;
}

float World::stepHours(const ActionPlan& a, std::size_t i, std::int64_t at) const {
    const ActionStep& s = a.steps[i];
    auto untilHour = [&](int hour) {
        const int h = dateOf(at).hour;
        return static_cast<float>(hour >= h ? hour - h : hour + kHoursPerDay - h);
    };
    switch (s.kind) {
    case StepKind::WaitUntil:
    case StepKind::Sleep: return s.until >= 0 ? untilHour(s.until) : s.hours;
    case StepKind::Loiter: return s.hours;
    default: break;
    }
    if (s.hours > 0) return s.hours;
    if (!isTravel(s.kind) && s.kind != StepKind::Follow) return 0;
    // From the last place a step went to (or home) to this one.
    std::string from = a.home;
    for (std::size_t j = i; j-- > 0;)
        if (!a.steps[j].target.empty()) {
            from = a.steps[j].target;
            break;
        }
    const std::string to = s.kind == StepKind::Flee || s.kind == StepKind::ReturnHome ? (s.target.empty() ? a.home : s.target) : s.target;
    float h = stepTravelHours(from, to);
    if (s.kind == StepKind::Run || s.kind == StepKind::Flee) h *= R::kRunFactor;
    if (s.kind == StepKind::Sneak) h *= R::kSneakFactor;
    return h;
}

// ---- off-screen ----------------------------------------------------------------------------------

namespace {
// An Evidence step done (by the sim or in front of the player): the event leaves that evidence at the step's place.
void leaveStepEvidence(World& w, const PlannedEvent& e, const ActionPlan& a, const ActionStep& s) {
    const auto kind = evidenceKindNamed(s.param);
    if (!kind) return;
    Evidence ev;
    ev.event = e.id;
    ev.kind = *kind;
    ev.spot = e.spot;
    const Target t = parseTarget(s.target);
    ev.place = t.kind == "place" ? t.key : a.place;
    if (s.other >= 0 && s.other < static_cast<int>(e.actors.size())) ev.person = e.actors[static_cast<std::size_t>(s.other)];
    const ActionPlace* p = w.data().actions.place(ev.place);
    ev.text = !s.note.empty() ? s.note : std::format("{} at {}.", toString(*kind), p ? p->name : e.spot.name);
    ev.until = w.now() + R::kEvidenceHours;
    w.leaveEvidence(std::move(ev));
}
}  // namespace

bool World::resolveStep(const PlannedEvent& e, ActionPlan& a, ActionStep& s) {
    switch (s.kind) {
    case StepKind::EnterHome: {
        const Target t = parseTarget(s.target);
        const ActionPlace* p = data_.actions.place(t.key);
        const int hour = dateOf(now_).hour;
        const bool night = hour >= 21 || hour < 6;
        const int lock = p ? std::max(p->lockLevel, night && p->kind == "house" ? 1 : 0) : 0;
        if (lock == 0) {
            s.note = "the door was open";
            return rng_.chance(R::kEnterOpen);
        }
        float odds = R::kEnterNightBase - R::kEnterPerLockLevel * static_cast<float>(std::max(0, p->lockLevel));
        if (const Outfit* o = outfit(e.outfit); o && o->kind == OutfitKind::Covert) odds += R::kEnterCovertBonus;
        const bool in = rng_.chance(std::clamp(odds, 0.05f, 0.98f));
        s.note = in ? "picked the lock" : "could not get the door open";
        return in;
    }
    case StepKind::Evidence:
        leaveStepEvidence(*this, e, a, s);
        return true;
    default:
        return true;
    }
}

void World::finishPlan(ActionPlan& a, ActionState st, PlanEnd how) {
    if (a.finished()) return;
    a.state = st;
    if (a.how != PlanEnd::HandedBack || how == PlanEnd::Dead || how == PlanEnd::Interrupted) a.how = how;
    bool begun = false;
    for (auto& s : a.steps) {
        begun |= s.state == StepState::Done;
        if (s.state == StepState::Pending || s.state == StepState::Running) s.state = StepState::Skipped;
    }
    a.stepSince = now_;
    // The steps are over: the event is settled by its handler, which reads them (unless it ended some other way).
    PlannedEvent* e = plannedEvent(a.event);
    if (!e || eventOver(e->state)) return;
    if (st == ActionState::Cancelled && !begun && !e->live) {
        e->state = PlannedState::Void;
        e->ended = now_;
        if (e->outcome.empty()) e->outcome = "It never happened.";
        return;
    }
    if (!e->live) {
        settlePlanned(*e, nullptr);
        return;
    }
    PlannedReport r;
    r.completed = st == ActionState::Done;
    r.interrupted = how == PlanEnd::Interrupted;
    r.byPlayer = how == PlanEnd::Interrupted;
    r.playerLeft = a.how == PlanEnd::HandedBack;
    for (PersonId id : e->actors)
        if (const Person* p = person(id); p && !p->alive) ++r.actorsKilled;
    settlePlanned(*e, &r);
}

void World::advancePlan(ActionPlan& a) {
    if (a.finished() || a.state == ActionState::Live) return;
    const PlannedEvent* found = plannedEvent(a.event);
    if (!found) return;
    const PlannedEvent e = *found;  // a copy: a behaviour's step may plan further events
    if (a.state == ActionState::Planned) {
        if (now_ < e.from) return;
        a.state = ActionState::Underway;
        a.stepSince = e.from;
    }
    auto b = behaviours_.find(e.kind);
    const bool windowOver = now_ >= e.until;
    while (a.step < static_cast<int>(a.steps.size())) {
        ActionStep& s = a.steps[static_cast<std::size_t>(a.step)];
        if (s.state == StepState::Done || s.state == StepState::Skipped || (s.state == StepState::Failed && s.optional)) {
            ++a.step;  // reported by a live run before it was handed back
            continue;
        }
        s.state = StepState::Running;
        const float need = stepHours(a, static_cast<std::size_t>(a.step), a.stepSince);
        const auto done = a.stepSince + static_cast<std::int64_t>(std::ceil(need));
        if (now_ < done && !windowOver) return;  // still at it
        const bool ok = b != behaviours_.end() && b->second.step ? b->second.step(*this, e, a, s) : resolveStep(e, a, s);
        s.state = ok ? StepState::Done : StepState::Failed;
        if (!ok && !s.optional) {
            finishPlan(a, ActionState::Failed, PlanEnd::OffScreen);
            return;
        }
        a.stepSince = std::min(done, now_);
        ++a.step;
    }
    finishPlan(a, ActionState::Done, PlanEnd::OffScreen);
}

void World::plansHourly() {
    // By index: settling an event runs its handler, which may plan more (and so grow plans_).
    for (std::size_t i = 0; i < plans_.size(); ++i) {
        if (plans_[i].finished()) continue;
        PlannedEvent* e = plannedEvent(plans_[i].event);
        if (!e || eventOver(e->state)) {  // foiled by a lead, called off, or settled already: the steps stop here
            ActionPlan& a = plans_[i];
            a.state = ActionState::Cancelled;
            for (auto& s : a.steps)
                if (s.state == StepState::Pending || s.state == StepState::Running) s.state = StepState::Skipped;
            a.stepSince = now_;
            continue;
        }
        bool dead = false;
        for (PersonId id : e->actors)
            if (const Person* p = person(id); !p || !p->alive) dead = true;
        if (dead) {
            finishPlan(plans_[i], ActionState::Cancelled, PlanEnd::Dead);
            continue;
        }
        if (plans_[i].state == ActionState::Live) {
            ActionPlan& a = plans_[i];
            if (now_ - a.lastReport < R::kLiveStaleHours) continue;
            a.state = ActionState::Underway;  // the player slept, waited, travelled or left: the sim takes it from here
            a.how = PlanEnd::HandedBack;
            a.stepSince = a.lastReport;
            e->state = PlannedState::Planned;
        }
        advancePlan(plans_[i]);
    }
    std::erase_if(plans_, [&](const ActionPlan& a) { return a.finished() && (now_ - a.stepSince > R::kKeepFinishedHours || !plannedEvent(a.event)); });
}

// ---- the plugin's side ---------------------------------------------------------------------------

ActionView World::actionView(const ActionPlan& a) const {
    ActionView v;
    v.id = a.event;
    if (const PlannedEvent* e = plannedEvent(a.event)) {
        v.kind = e->kind;
        v.start = e->from;
        v.end = e->until;
        for (PersonId id : e->actors) {
            ActionActor x;
            x.person = id;
            if (const Person* p = person(id)) {
                x.name = p->displayName();
                x.gameRef = p->gameRef;
                x.gameBase = p->gameBase;
                x.race = p->race;
                x.female = p->female;
                if (const Outfit* o = outfit(p->outfit)) x.outfitKey = o->key;
            }
            v.actors.push_back(std::move(x));
        }
    }
    if (const ActionPlace* p = data_.actions.place(a.place)) v.place = *p;
    v.home = a.home;
    if (const Target t = parseTarget(a.home); t.kind == "camp")
        if (int c = campIndexNamed(t.key); c >= 0) {
            v.homeLocation = camps_[c].location;
            v.homeForm = camps_[c].form;
        }
    v.steps = a.steps;
    v.step = a.step;
    v.state = a.state;
    return v;
}

std::vector<ActionView> World::actionsNear(const ActionContext& ctx) const {
    std::vector<ActionView> out;
    if (ctx.inQuestScene) return out;
    auto near = [&](const std::vector<std::string>& v, const std::string& k) { return !k.empty() && std::ranges::find(v, k) != v.end(); };
    for (const auto& a : plans_) {
        const PlannedEvent* e = plannedEvent(a.event);
        if (!e || eventOver(e->state) || a.finished() || a.state == ActionState::Planned || now_ >= e->until) continue;
        bool here = a.state == ActionState::Live || near(ctx.placesNear, a.place);
        // where the step under way goes, and where they set out from
        if (!here && a.step < static_cast<int>(a.steps.size())) {
            const Target t = parseTarget(a.steps[static_cast<std::size_t>(a.step)].target);
            here = (t.kind == "place" && near(ctx.placesNear, t.key)) || (t.kind == "camp" && near(ctx.campsNear, t.key));
        }
        if (!here && a.step == 0)
            if (const Target h = parseTarget(a.home); h.kind == "camp") here = near(ctx.campsNear, h.key);
        if (here) out.push_back(actionView(a));
    }
    return out;
}

bool World::actionGoLive(PlannedId id) {
    ActionPlan* a = actionPlan(id);
    PlannedEvent* e = plannedEvent(id);
    if (!a || !e || a->finished() || eventOver(e->state) || now_ >= e->until) return false;
    if (a->state == ActionState::Planned) {
        a->step = 0;
        a->stepSince = now_;
    }
    a->state = ActionState::Live;
    a->lastReport = now_;
    e->state = PlannedState::Live;
    e->live = true;
    return true;
}

void World::actionReport(PlannedId id, int step, StepState st, const std::string& note, bool seen) {
    ActionPlan* a = actionPlan(id);
    if (!a || a->state != ActionState::Live || step < 0 || step >= static_cast<int>(a->steps.size())) return;
    a->lastReport = now_;
    a->seen |= seen;
    ActionStep& s = a->steps[static_cast<std::size_t>(step)];
    s.state = st;
    if (!note.empty()) s.note = note;
    if (st == StepState::Running) {
        a->step = step;
        return;
    }
    if (st == StepState::Done && s.kind == StepKind::Evidence)
        if (const PlannedEvent* e = plannedEvent(id)) leaveStepEvidence(*this, *e, *a, s);
    if (st == StepState::Failed && !s.optional) {
        finishPlan(*a, ActionState::Failed, PlanEnd::Live);
        return;
    }
    a->step = step + 1;
    a->stepSince = now_;
    if (a->step >= static_cast<int>(a->steps.size())) finishPlan(*a, ActionState::Done, PlanEnd::Live);
}

void World::actionEnded(PlannedId id, PlanEnd how) {
    ActionPlan* a = actionPlan(id);
    if (!a || a->finished()) return;
    switch (how) {
    case PlanEnd::HandedBack:
        a->state = ActionState::Underway;
        a->how = PlanEnd::HandedBack;
        a->stepSince = now_;
        if (PlannedEvent* e = plannedEvent(id); e && e->state == PlannedState::Live) e->state = PlannedState::Planned;
        advancePlan(*a);
        break;
    case PlanEnd::Interrupted:
    case PlanEnd::Dead:
        finishPlan(*a, ActionState::Failed, how);
        break;
    default:
        finishPlan(*a, a->step >= static_cast<int>(a->steps.size()) ? ActionState::Done : ActionState::Failed, PlanEnd::Live);
        break;
    }
}

void World::actionSpawned(PlannedId id, int actor, std::uint32_t gameRef) {
    const PlannedEvent* e = plannedEvent(id);
    if (!e || actor < 0 || actor >= static_cast<int>(e->actors.size())) return;
    if (Person* p = person(e->actors[static_cast<std::size_t>(actor)])) p->gameRef = gameRef;
}

std::vector<EvidenceView> World::evidenceToPlace(const ActionContext& ctx) const {
    std::vector<EvidenceView> out;
    for (const auto& ev : evidence_) {
        if (ev.placed || ev.place.empty() || now_ < ev.from || now_ >= ev.until) continue;
        if (std::ranges::find(ctx.placesNear, ev.place) == ctx.placesNear.end()) continue;
        EvidenceView v;
        v.evidence = ev;
        if (const ActionPlace* p = data_.actions.place(ev.place)) v.place = *p;
        if (const Person* p = person(ev.person)) {
            v.person.person = p->id;
            v.person.name = p->displayName();
            v.person.gameBase = p->gameBase;
            v.person.race = p->race;
            v.person.female = p->female;
            if (const Outfit* o = outfit(p->outfit)) v.person.outfitKey = o->key;
        }
        out.push_back(std::move(v));
    }
    return out;
}

void World::evidencePlaced(std::uint32_t evidenceId) {
    for (auto& ev : evidence_)
        if (ev.id == evidenceId) ev.placed = true;
}

// ---- the test behaviour: a night visit -------------------------------------------------------------

PlannedId World::planNightVisit(PersonId who, const std::string& placeKey, std::int64_t day) {
    const Person* p = person(who);
    const ActionPlace* place = data_.actions.place(placeKey);
    if (!p || !p->active() || !place) return 0;
    // Home: a camp his outfit holds, the nearest to the house.
    int home = -1;
    float best = 1e9f;
    for (int c = 0; c < static_cast<int>(camps_.size()); ++c) {
        if (camps_[c].holder != p->outfit || now_ < camps_[c].clearedUntil) continue;
        const float h = stepTravelHours("camp:" + camps_[c].name, "place:" + placeKey);
        if (h < best) best = h, home = c;
    }
    if (home < 0) return 0;
    PlannedEvent e;
    e.kind = "night_visit";
    e.outfit = p->outfit;
    e.actors = { who };
    e.spot.kind = SpotKind::Home;
    e.spot.name = place->name;
    e.spot.hold = place->hold;
    e.spot.town = place->town;
    e.verb = std::format("get into {} by night", place->name);
    ActionPlan a;
    a.place = placeKey;
    a.home = "camp:" + camps_[home].name;
    const std::string at = "place:" + placeKey;
    auto step = [&](StepKind k, std::string target) {
        ActionStep s;
        s.kind = k;
        s.target = std::move(target);
        return s;
    };
    a.steps.push_back(step(StepKind::Travel, at));
    ActionStep wait = step(StepKind::WaitUntil, at);
    wait.until = R::kVisitEnterHour;
    a.steps.push_back(wait);
    a.steps.push_back(step(StepKind::EnterHome, at));
    ActionStep inside = step(StepKind::Loiter, at + ".inside");
    inside.hours = R::kVisitInsideHours;
    a.steps.push_back(inside);
    a.steps.push_back(step(StepKind::LeaveHome, at));
    a.steps.push_back(step(StepKind::ReturnHome, a.home));
    // Set out to be at the door by dusk; the window closes once he could be home again, with a few hours to spare.
    const std::int64_t midnight = day - dateOf(day).hour;
    const auto travel = static_cast<std::int64_t>(std::ceil(best));
    e.from = std::max(now_, midnight + R::kVisitDusk - travel);
    e.until = midnight + R::kVisitEnterHour + static_cast<std::int64_t>(std::ceil(R::kVisitInsideHours)) + travel + 4;
    return planAction(std::move(e), std::move(a));
}

PlannedId World::planTestVisit(const std::string& placeKey) {
    const ActionPlace* place = data_.actions.place(placeKey);
    if (!place) return 0;
    // Someone ordinary (no leader) of an outfit that holds a camp, nearest camps first.
    struct Pick {
        float hours;
        PersonId who;
    };
    std::vector<Pick> picks;
    for (const auto& c : camps_) {
        if (c.holder == kNoOutfit || now_ < c.clearedUntil) continue;
        const Outfit* o = outfit(c.holder);
        if (!o || !o->alive || o->power()) continue;
        const float h = stepTravelHours("camp:" + c.name, "place:" + placeKey);
        for (PersonId id : roster(o->id)) {
            const Person* p = person(id);
            if (p && p->tier >= Tier::Lieutenant && p->tier != Tier::None && p->civilized() && !p->nemesis) picks.push_back({ h, id });
        }
    }
    if (picks.empty()) return 0;
    std::ranges::stable_sort(picks, {}, &Pick::hours);
    const PersonId who = picks.front().who;
    const int hour = dateOf(now_).hour;
    const std::int64_t day = hour >= R::kVisitEnterHour - 2 ? now_ + kHoursPerDay : now_;  // too late for tonight: tomorrow
    return planNightVisit(who, placeKey, day);
}

// The night visit's handler (gb/planned.h): how it went, from its steps, and the forced lock it leaves.
void World::registerBuiltinBehaviours() {
    PlannedHandler visit;
    visit.resolve = [this](PlannedEvent& e, const PlannedReport* r) {
        const ActionPlan* a = actionPlan(e.id);
        const ActionPlace* place = a ? data_.actions.place(a->place) : nullptr;
        const Person* p = e.actors.empty() ? nullptr : person(e.actors.front());
        const std::string who = p ? p->displayName() : "someone";
        const std::string where = place ? place->name : e.spot.name;
        bool picked = false, inside = false;
        if (a)
            for (const auto& s : a->steps) {
                picked |= s.kind == StepKind::EnterHome && s.state == StepState::Done && s.note == "picked the lock";
                inside |= s.kind == StepKind::EnterHome && s.state == StepState::Done;
            }
        if (picked) {
            Evidence ev;
            ev.event = e.id;
            ev.kind = EvidenceKind::Burgled;
            ev.spot = e.spot;
            ev.place = a->place;
            ev.person = e.actors.front();
            ev.text = std::format("The lock of {} was forced in the night.", where);
            ev.until = now_ + R::kEvidenceHours;
            leaveEvidence(std::move(ev));
        }
        if (a && a->how == PlanEnd::Dead) {
            e.state = PlannedState::Foiled;
            e.outcome = std::format("{} set out for {} after dark, and never came back.", who, where);
            return;
        }
        if (r && r->interrupted) {
            e.state = PlannedState::Foiled;
            e.foiledByPlayer = r->byPlayer;
            e.outcome = std::format("{} was caught at {} after dark.", who, where);
            if (r->actorsKilled) e.result |= RCaught;
            return;
        }
        e.state = PlannedState::Done;
        e.outcome = a && a->state == ActionState::Done ? std::format("{} went into {} after dark{}, and left again.", who, where, picked ? " by a forced lock" : "")
                    : inside                          ? std::format("{} got into {} after dark, but left in a hurry.", who, where)
                                                      : std::format("{} came to {} after dark, but could not get in.", who, where);
    };
    addPlannedHandler("night_visit", std::move(visit));
}

// ---- saves ---------------------------------------------------------------------------------------

// Saved after the planned events and loaded before them: a step list whose event is gone is dropped the next hour.
void World::plansToJson(json& root) const {
    if (plans_.empty()) return;
    json ps = json::array();
    for (const auto& a : plans_) {
        json steps = json::array();
        for (const auto& s : a.steps)
            steps.push_back({ { "k", static_cast<int>(s.kind) }, { "t", s.target }, { "p", s.param }, { "w", s.who }, { "o", s.other }, { "u", s.until },
                              { "h", s.hours }, { "a", s.amount }, { "opt", s.optional }, { "s", static_cast<int>(s.state) }, { "n", s.note } });
        ps.push_back({ { "event", a.event }, { "place", a.place }, { "home", a.home }, { "steps", steps }, { "step", a.step }, { "since", a.stepSince },
                       { "state", static_cast<int>(a.state) }, { "how", static_cast<int>(a.how) }, { "report", a.lastReport }, { "seen", a.seen } });
    }
    root["plans"] = { { "steps", ps } };
}

void World::plansFromJson(const json& root, const std::vector<OutfitId>& remap) {
    (void)remap;  // nothing here names an outfit: the event does
    auto it = root.find("plans");
    if (it == root.end()) return;  // a save from before the action layer
    for (const auto& pj : it->value("steps", json::array())) {
        ActionPlan a;
        a.event = pj.value("event", PlannedId{ 0 });
        a.place = pj.value("place", "");
        a.home = pj.value("home", "");
        for (const auto& sj : pj.value("steps", json::array())) {
            ActionStep s;
            s.kind = static_cast<StepKind>(std::clamp(sj.value("k", 0), 0, static_cast<int>(StepKind::Count) - 1));
            s.target = sj.value("t", "");
            s.param = sj.value("p", "");
            s.who = sj.value("w", 0);
            s.other = sj.value("o", -1);
            s.until = sj.value("u", -1);
            s.hours = sj.value("h", 0.0f);
            s.amount = sj.value("a", 0);
            s.optional = sj.value("opt", false);
            s.state = static_cast<StepState>(std::clamp(sj.value("s", 0), 0, static_cast<int>(StepState::Count) - 1));
            s.note = sj.value("n", "");
            a.steps.push_back(std::move(s));
        }
        a.step = pj.value("step", 0);
        a.stepSince = pj.value("since", std::int64_t{ 0 });
        a.state = static_cast<ActionState>(std::clamp(pj.value("state", 0), 0, static_cast<int>(ActionState::Count) - 1));
        a.how = static_cast<PlanEnd>(std::clamp(pj.value("how", 0), 0, static_cast<int>(PlanEnd::Count) - 1));
        a.lastReport = pj.value("report", std::int64_t{ 0 });
        a.seen = pj.value("seen", false);
        if (!a.event) continue;
        // A place gone from the data: the steps can't be carried out any more.
        if (!a.place.empty() && !data_.actions.place(a.place) && !a.finished()) a.state = ActionState::Cancelled;
        plans_.push_back(std::move(a));
    }
}

}  // namespace gb
