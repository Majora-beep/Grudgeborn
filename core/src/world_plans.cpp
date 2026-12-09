// Planned events (gb/plan.h): behaviours plan what their people do as events with a place, a time window and steps.
// Nobody watching: the sim moves each event along by the hour, a step at a time, using its estimate of how long each
// takes, and resolves it (with clues left behind) when the steps are done or the window closes. The player there:
// the plugin (plugin/src/actions.cpp) plays it out with real actors from the step the sim has reached, reports each
// step, and hands it back if he leaves, sleeps or waits (or simply goes quiet for rules::plans::kLiveStaleHours).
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
                                         "Take",   "Plant", "SetFire", "Fight", "StopFight", "Clue" };
static_assert(std::size(kStepNames) == static_cast<std::size_t>(StepKind::Count));
constexpr std::string_view kStepStates[]{ "Pending", "Running", "Done", "Failed", "Skipped" };
constexpr std::string_view kClueNames[]{ "Body", "Note", "MissingGoods", "MarkedDoor", "PickedLock", "Burned", "Blood" };
static_assert(std::size(kClueNames) == static_cast<std::size_t>(ClueKind::Count));
constexpr std::string_view kPlanStates[]{ "Planned", "Underway", "Live", "Done", "Failed", "Cancelled" };
constexpr std::string_view kPlanEnds[]{ "None", "OffScreen", "Live", "HandedBack", "Interrupted", "Dead" };

template <class E, std::size_t N>
std::string_view nameOf(const std::string_view (&names)[N], E e) {
    const auto i = static_cast<std::size_t>(e);
    return i < N ? names[i] : std::string_view{ "?" };
}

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
std::string_view toString(ClueKind k) { return nameOf(kClueNames, k); }
std::string_view toString(ActionState s) { return nameOf(kPlanStates, s); }
std::string_view toString(PlanEnd e) { return nameOf(kPlanEnds, e); }
std::optional<StepKind> stepKindNamed(std::string_view s) {
    for (std::size_t i = 0; i < std::size(kStepNames); ++i)
        if (kStepNames[i] == s) return static_cast<StepKind>(i);
    return std::nullopt;
}
std::optional<ClueKind> clueKindNamed(std::string_view s) {
    for (std::size_t i = 0; i < std::size(kClueNames); ++i)
        if (kClueNames[i] == s) return static_cast<ClueKind>(i);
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

ActionPlan* World::actionPlan(std::uint32_t id) {
    for (auto& e : plans_)
        if (e.id == id) return &e;
    return nullptr;
}
const ActionPlan* World::actionPlan(std::uint32_t id) const {
    for (const auto& e : plans_)
        if (e.id == id) return &e;
    return nullptr;
}

int World::campIndexNamed(const std::string& name) const {
    for (int i = 0; i < static_cast<int>(camps_.size()); ++i)
        if (camps_[i].name == name) return i;
    return -1;
}

std::uint32_t World::planAction(ActionPlan ev) {
    if (ev.steps.empty() || ev.people.empty() || ev.end <= now_ || ev.end <= ev.start) return 0;
    for (PersonId id : ev.people) {
        const Person* p = person(id);
        if (!p || !p->active()) return 0;
    }
    for (const auto& s : ev.steps) {
        if (s.who >= static_cast<int>(ev.people.size()) || s.other >= static_cast<int>(ev.people.size())) return 0;
        const Target t = parseTarget(s.target);
        if (t.kind == "place" && !data_.actions.place(t.key)) return 0;
        if (t.kind == "camp" && campIndexNamed(t.key) < 0) return 0;
    }
    if (!ev.place.empty() && !data_.actions.place(ev.place)) return 0;
    ev.id = nextPlanId_++;
    ev.state = ActionState::Planned;
    ev.how = PlanEnd::None;
    ev.step = 0;
    ev.stepSince = ev.start;
    for (auto& s : ev.steps) s.state = StepState::Pending;
    plans_.push_back(std::move(ev));
    return plans_.back().id;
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

float World::stepHours(const ActionPlan& ev, std::size_t i, std::int64_t at) const {
    const ActionStep& s = ev.steps[i];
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
    std::string from = ev.home;
    for (std::size_t j = i; j-- > 0;)
        if (!ev.steps[j].target.empty()) {
            from = ev.steps[j].target;
            break;
        }
    const std::string to = s.kind == StepKind::Flee || s.kind == StepKind::ReturnHome ? (s.target.empty() ? ev.home : s.target) : s.target;
    float h = stepTravelHours(from, to);
    if (s.kind == StepKind::Run || s.kind == StepKind::Flee) h *= R::kRunFactor;
    if (s.kind == StepKind::Sneak) h *= R::kSneakFactor;
    return h;
}

// ---- off-screen ----------------------------------------------------------------------------------

bool World::resolveStep(ActionPlan& ev, ActionStep& s) {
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
        if (const Outfit* o = outfit(ev.outfit); o && o->kind == OutfitKind::Covert) odds += R::kEnterCovertBonus;
        const bool in = rng_.chance(std::clamp(odds, 0.05f, 0.98f));
        s.note = in ? "picked the lock" : "could not get the door open";
        return in;
    }
    default:
        return true;
    }
}

void World::finishPlan(ActionPlan& ev, ActionState st, PlanEnd how) {
    if (ev.finished()) return;
    ev.state = st;
    if (ev.how != PlanEnd::HandedBack || how == PlanEnd::Dead || how == PlanEnd::Interrupted) ev.how = how;
    for (auto& s : ev.steps)
        if (s.state == StepState::Pending || s.state == StepState::Running) s.state = StepState::Skipped;
    ev.stepSince = now_;
    if (auto b = behaviours_.find(ev.kind); b != behaviours_.end() && b->second.finish) b->second.finish(*this, ev);
}

void World::advancePlan(ActionPlan& ev) {
    if (ev.finished() || ev.state == ActionState::Live) return;
    if (ev.state == ActionState::Planned) {
        if (now_ < ev.start) return;
        ev.state = ActionState::Underway;
        ev.stepSince = ev.start;
    }
    auto b = behaviours_.find(ev.kind);
    const bool windowOver = now_ >= ev.end;
    while (ev.step < static_cast<int>(ev.steps.size())) {
        ActionStep& s = ev.steps[static_cast<std::size_t>(ev.step)];
        if (s.state == StepState::Done || s.state == StepState::Skipped || (s.state == StepState::Failed && s.optional)) {
            ++ev.step;  // reported by a live run before it was handed back
            continue;
        }
        s.state = StepState::Running;
        const float need = stepHours(ev, static_cast<std::size_t>(ev.step), ev.stepSince);
        const auto done = ev.stepSince + static_cast<std::int64_t>(std::ceil(need));
        if (now_ < done && !windowOver) return;  // still at it
        const bool ok = b != behaviours_.end() && b->second.step ? b->second.step(*this, ev, s) : resolveStep(ev, s);
        s.state = ok ? StepState::Done : StepState::Failed;
        if (!ok && !s.optional) {
            finishPlan(ev, ActionState::Failed, PlanEnd::OffScreen);
            return;
        }
        ev.stepSince = std::min(done, now_);
        ++ev.step;
    }
    finishPlan(ev, ActionState::Done, PlanEnd::OffScreen);
}

void World::plansHourly() {
    for (auto& ev : plans_) {
        if (ev.finished()) continue;
        bool dead = false;
        for (PersonId id : ev.people)
            if (const Person* p = person(id); !p || !p->alive) dead = true;
        if (dead) {
            finishPlan(ev, ActionState::Cancelled, PlanEnd::Dead);
            continue;
        }
        if (ev.state == ActionState::Live) {
            if (now_ - ev.lastReport < R::kLiveStaleHours) continue;
            ev.state = ActionState::Underway;  // the player slept, waited, travelled or left: the sim takes it from here
            ev.how = PlanEnd::HandedBack;
            ev.stepSince = ev.lastReport;
        }
        advancePlan(ev);
    }
    std::erase_if(plans_, [&](const ActionPlan& e) { return e.finished() && now_ - e.stepSince > R::kKeepFinishedHours; });
}

// ---- the plugin's side ---------------------------------------------------------------------------

ActionView World::actionView(const ActionPlan& ev) const {
    ActionView v;
    v.id = ev.id;
    v.kind = ev.kind;
    for (PersonId id : ev.people) {
        ActionActor a;
        a.person = id;
        if (const Person* p = person(id)) {
            a.name = p->displayName();
            a.gameRef = p->gameRef;
            a.gameBase = p->gameBase;
            a.race = p->race;
            a.female = p->female;
            if (const Outfit* o = outfit(p->outfit)) a.outfitKey = o->key;
        }
        v.actors.push_back(std::move(a));
    }
    if (const ActionPlace* p = data_.actions.place(ev.place)) v.place = *p;
    v.home = ev.home;
    if (const Target t = parseTarget(ev.home); t.kind == "camp")
        if (int c = campIndexNamed(t.key); c >= 0) {
            v.homeLocation = camps_[c].location;
            v.homeForm = camps_[c].form;
        }
    v.start = ev.start;
    v.end = ev.end;
    v.steps = ev.steps;
    v.step = ev.step;
    v.state = ev.state;
    return v;
}

std::vector<ActionView> World::actionsNear(const ActionContext& ctx) const {
    std::vector<ActionView> out;
    if (ctx.inQuestScene) return out;
    auto near = [&](const std::vector<std::string>& v, const std::string& k) { return !k.empty() && std::ranges::find(v, k) != v.end(); };
    for (const auto& ev : plans_) {
        if (ev.finished() || ev.state == ActionState::Planned || now_ >= ev.end) continue;
        bool here = ev.state == ActionState::Live || near(ctx.placesNear, ev.place);
        // where the step under way goes, and where they set out from
        if (!here && ev.step < static_cast<int>(ev.steps.size())) {
            const Target t = parseTarget(ev.steps[static_cast<std::size_t>(ev.step)].target);
            here = (t.kind == "place" && near(ctx.placesNear, t.key)) || (t.kind == "camp" && near(ctx.campsNear, t.key));
        }
        if (!here && ev.step == 0)
            if (const Target h = parseTarget(ev.home); h.kind == "camp") here = near(ctx.campsNear, h.key);
        if (here) out.push_back(actionView(ev));
    }
    return out;
}

bool World::actionGoLive(std::uint32_t id) {
    ActionPlan* ev = actionPlan(id);
    if (!ev || ev->finished() || now_ >= ev->end) return false;
    if (ev->state == ActionState::Planned) {
        ev->step = 0;
        ev->stepSince = now_;
    }
    ev->state = ActionState::Live;
    ev->lastReport = now_;
    return true;
}

void World::actionReport(std::uint32_t id, int step, StepState st, const std::string& note, bool seen) {
    ActionPlan* ev = actionPlan(id);
    if (!ev || ev->state != ActionState::Live || step < 0 || step >= static_cast<int>(ev->steps.size())) return;
    ev->lastReport = now_;
    ev->seen |= seen;
    ActionStep& s = ev->steps[static_cast<std::size_t>(step)];
    s.state = st;
    if (!note.empty()) s.note = note;
    if (st == StepState::Running) {
        ev->step = step;
        return;
    }
    if (st == StepState::Failed && !s.optional) {
        finishPlan(*ev, ActionState::Failed, PlanEnd::Live);
        return;
    }
    ev->step = step + 1;
    ev->stepSince = now_;
    if (ev->step >= static_cast<int>(ev->steps.size())) finishPlan(*ev, ActionState::Done, PlanEnd::Live);
}

void World::actionEnded(std::uint32_t id, PlanEnd how) {
    ActionPlan* ev = actionPlan(id);
    if (!ev || ev->finished()) return;
    switch (how) {
    case PlanEnd::HandedBack:
        ev->state = ActionState::Underway;
        ev->how = PlanEnd::HandedBack;
        ev->stepSince = now_;
        advancePlan(*ev);
        break;
    case PlanEnd::Interrupted:
    case PlanEnd::Dead:
        finishPlan(*ev, ActionState::Failed, how);
        break;
    default:
        finishPlan(*ev, ev->step >= static_cast<int>(ev->steps.size()) ? ActionState::Done : ActionState::Failed, PlanEnd::Live);
        break;
    }
}

void World::actionSpawned(std::uint32_t id, int actor, std::uint32_t gameRef) {
    const ActionPlan* ev = actionPlan(id);
    if (!ev || actor < 0 || actor >= static_cast<int>(ev->people.size())) return;
    if (Person* p = person(ev->people[static_cast<std::size_t>(actor)])) p->gameRef = gameRef;
}

std::vector<ClueView> World::cluesNear(const ActionContext& ctx) const {
    std::vector<ClueView> out;
    for (const auto& ev : plans_) {
        if (!ev.finished()) continue;
        for (int i = 0; i < static_cast<int>(ev.clues.size()); ++i) {
            const Clue& e = ev.clues[static_cast<std::size_t>(i)];
            if (e.placed || now_ - e.hour > R::kClueHours) continue;
            if (e.place.empty() ? e.hold != ctx.hold : std::ranges::find(ctx.placesNear, e.place) == ctx.placesNear.end()) continue;
            ClueView v;
            v.plan = ev.id;
            v.index = i;
            v.clue = e;
            if (const ActionPlace* p = data_.actions.place(e.place)) v.place = *p;
            if (const Person* p = person(e.person)) {
                v.person.person = p->id;
                v.person.name = p->displayName();
                v.person.gameBase = p->gameBase;
                v.person.race = p->race;
                v.person.female = p->female;
                if (const Outfit* o = outfit(p->outfit)) v.person.outfitKey = o->key;
            }
            out.push_back(std::move(v));
        }
    }
    return out;
}

void World::cluePlaced(std::uint32_t id, int index) {
    ActionPlan* ev = actionPlan(id);
    if (ev && index >= 0 && index < static_cast<int>(ev->clues.size())) ev->clues[static_cast<std::size_t>(index)].placed = true;
}

// ---- the test behaviour: a night visit -------------------------------------------------------------

std::uint32_t World::planNightVisit(PersonId who, const std::string& placeKey, std::int64_t day) {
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
    ActionPlan ev;
    ev.kind = "night_visit";
    ev.outfit = p->outfit;
    ev.people = { who };
    ev.hold = place->hold;
    ev.town = place->town;
    ev.place = placeKey;
    ev.home = "camp:" + camps_[home].name;
    const std::string at = "place:" + placeKey;
    auto step = [&](StepKind k, std::string target) {
        ActionStep s;
        s.kind = k;
        s.target = std::move(target);
        return s;
    };
    ev.steps.push_back(step(StepKind::Travel, at));
    ActionStep wait = step(StepKind::WaitUntil, at);
    wait.until = R::kVisitEnterHour;
    ev.steps.push_back(wait);
    ev.steps.push_back(step(StepKind::EnterHome, at));
    ActionStep inside = step(StepKind::Loiter, at + ".inside");
    inside.hours = R::kVisitInsideHours;
    ev.steps.push_back(inside);
    ev.steps.push_back(step(StepKind::LeaveHome, at));
    ev.steps.push_back(step(StepKind::ReturnHome, ev.home));
    // Set out to be at the door by dusk; the window closes once he could be home again, with a few hours to spare.
    const std::int64_t midnight = day - dateOf(day).hour;
    const auto travel = static_cast<std::int64_t>(std::ceil(best));
    ev.start = std::max(now_, midnight + R::kVisitDusk - travel);
    ev.end = midnight + R::kVisitEnterHour + static_cast<std::int64_t>(std::ceil(R::kVisitInsideHours)) + travel + 4;
    return planAction(std::move(ev));
}

std::uint32_t World::planTestVisit(const std::string& placeKey) {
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

void World::registerBuiltinBehaviours() {
    PlanBehaviour visit;
    visit.finish = [](World& w, ActionPlan& ev) {
        const ActionPlace* place = w.data().actions.place(ev.place);
        const Person* p = w.person(ev.people.front());
        const std::string who = p ? p->displayName() : "someone";
        const std::string where = place ? place->name : ev.place;
        bool picked = false, inside = false;
        for (const auto& s : ev.steps) {
            picked |= s.kind == StepKind::EnterHome && s.state == StepState::Done && s.note == "picked the lock";
            inside |= s.kind == StepKind::EnterHome && s.state == StepState::Done;
        }
        if (picked) {
            Clue e;
            e.kind = ClueKind::PickedLock;
            e.place = ev.place;
            e.hold = ev.hold;
            e.town = ev.town;
            e.person = ev.people.front();
            e.text = std::format("The lock of {} was forced in the night.", where);
            e.hour = w.now();
            ev.clues.push_back(std::move(e));
        }
        ev.outcome = ev.state == ActionState::Done ? std::format("{} went into {} after dark{}, and left again.", who, where, picked ? " by a forced lock" : "")
                     : inside                     ? std::format("{} got into {} after dark, but left in a hurry.", who, where)
                                                  : std::format("{} came to {} after dark, but could not get in.", who, where);
    };
    registerBehaviour("night_visit", std::move(visit));
}

// ---- saves ---------------------------------------------------------------------------------------

void World::plansToJson(json& root) const {
    if (plans_.empty() && nextPlanId_ == 1) return;
    json ps = json::array();
    for (const auto& ev : plans_) {
        json steps = json::array();
        for (const auto& s : ev.steps)
            steps.push_back({ { "k", static_cast<int>(s.kind) }, { "t", s.target }, { "p", s.param }, { "w", s.who }, { "o", s.other }, { "u", s.until },
                              { "h", s.hours }, { "a", s.amount }, { "opt", s.optional }, { "s", static_cast<int>(s.state) }, { "n", s.note } });
        json clues = json::array();
        for (const auto& e : ev.clues)
            clues.push_back({ { "k", static_cast<int>(e.kind) }, { "place", e.place }, { "hold", e.hold }, { "town", e.town }, { "who", e.person },
                                 { "text", e.text }, { "h", e.hour }, { "placed", e.placed } });
        const Outfit* o = outfit(ev.outfit);
        ps.push_back({ { "id", ev.id }, { "kind", ev.kind }, { "event", ev.event }, { "outfit", o ? o->key : std::string{} }, { "people", ev.people }, { "hold", ev.hold },
                       { "town", ev.town }, { "place", ev.place }, { "home", ev.home }, { "start", ev.start }, { "end", ev.end }, { "steps", steps },
                       { "step", ev.step }, { "since", ev.stepSince }, { "state", static_cast<int>(ev.state) }, { "how", static_cast<int>(ev.how) },
                       { "report", ev.lastReport }, { "seen", ev.seen }, { "clues", clues }, { "outcome", ev.outcome } });
    }
    root["plans"] = { { "next", nextPlanId_ }, { "events", ps } };
}

void World::plansFromJson(const json& root, const std::vector<OutfitId>& remap) {
    (void)remap;  // outfits are saved by key
    auto it = root.find("plans");
    if (it == root.end()) return;  // a save from before planned events
    nextPlanId_ = it->value("next", std::uint32_t{ 1 });
    for (const auto& pj : it->value("events", json::array())) {
        ActionPlan ev;
        ev.id = pj.at("id");
        ev.kind = pj.value("kind", "");
        ev.event = pj.value("event", 0u);
        const Outfit* o = outfitByKey(pj.value("outfit", ""));
        ev.outfit = o ? o->id : kNoOutfit;
        ev.people = pj.value("people", std::vector<PersonId>{});
        ev.hold = pj.value("hold", "");
        ev.town = pj.value("town", "");
        ev.place = pj.value("place", "");
        ev.home = pj.value("home", "");
        ev.start = pj.value("start", std::int64_t{ 0 });
        ev.end = pj.value("end", std::int64_t{ 0 });
        for (const auto& sj : pj.value("steps", json::array())) {
            ActionStep s;
            s.kind = static_cast<StepKind>(sj.value("k", 0));
            s.target = sj.value("t", "");
            s.param = sj.value("p", "");
            s.who = sj.value("w", 0);
            s.other = sj.value("o", -1);
            s.until = sj.value("u", -1);
            s.hours = sj.value("h", 0.0f);
            s.amount = sj.value("a", 0);
            s.optional = sj.value("opt", false);
            s.state = static_cast<StepState>(sj.value("s", 0));
            s.note = sj.value("n", "");
            ev.steps.push_back(std::move(s));
        }
        ev.step = pj.value("step", 0);
        ev.stepSince = pj.value("since", std::int64_t{ 0 });
        ev.state = static_cast<ActionState>(pj.value("state", 0));
        ev.how = static_cast<PlanEnd>(pj.value("how", 0));
        ev.lastReport = pj.value("report", std::int64_t{ 0 });
        ev.seen = pj.value("seen", false);
        for (const auto& ej : pj.value("clues", json::array())) {
            Clue e;
            e.kind = static_cast<ClueKind>(ej.value("k", 0));
            e.place = ej.value("place", "");
            e.hold = ej.value("hold", "");
            e.town = ej.value("town", "");
            e.person = ej.value("who", kNoPerson);
            e.text = ej.value("text", "");
            e.hour = ej.value("h", std::int64_t{ 0 });
            e.placed = ej.value("placed", false);
            ev.clues.push_back(std::move(e));
        }
        ev.outcome = pj.value("outcome", "");
        // A place or camp gone from the data: the event can't happen any more.
        if (!ev.place.empty() && !data_.actions.place(ev.place) && !ev.finished()) ev.state = ActionState::Cancelled;
        plans_.push_back(std::move(ev));
    }
}

}  // namespace gb
