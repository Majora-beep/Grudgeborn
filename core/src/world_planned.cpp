// Planned events (gb/planned.h): the schedule, windows opening and closing, missed events resolved with evidence,
// live scenes in front of the player, rumours of what is coming, views for the menu, leads, and the save. A system
// gives its behaviours meaning through World::PlannedHandler (world_politics.cpp registers "politics").
#include "gb/calendar.h"
#include "gb/rng.h"
#include "gb/world.h"
#include "rules_politics.h"

#include <algorithm>
#include <format>
#include <nlohmann/json.hpp>

namespace gb {

namespace {
using nlohmann::json;
namespace rp = rules::plan;

std::uint64_t hashOf(std::string_view s) {
    std::uint64_t h = 1469598103934665603ULL;
    for (char c : s) h = (h ^ static_cast<unsigned char>(c)) * 1099511628211ULL;
    return h;
}

json placeToJson(const EventPlace& p) {
    return { { "k", static_cast<int>(p.kind) }, { "n", p.name }, { "h", p.hold }, { "t", p.town }, { "l", p.location }, { "f", p.form } };
}
EventPlace placeFromJson(const json& j) {
    EventPlace p;
    p.kind = static_cast<PlaceKind>(std::clamp(j.value("k", 0), 0, static_cast<int>(PlaceKind::Count) - 1));
    p.name = j.value("n", "");
    p.hold = j.value("h", "");
    p.town = j.value("t", "");
    p.location = j.value("l", "");
    p.form = j.value("f", "");
    return p;
}
}  // namespace

PlannedEvent& World::schedule(PlannedEvent e) {
    e.id = nextEvent_++;
    e.state = PlanState::Planned;
    e.planned = now_;
    planned_.push_back(std::move(e));
    return planned_.back();
}

const PlannedEvent* World::plannedEvent(EventId id) const {
    for (const auto& e : planned_)
        if (e.id == id) return &e;
    return nullptr;
}

const World::PlannedHandler* World::handlerOf(const PlannedEvent& e) const {
    auto it = plannedHandlers_.find(e.system);
    return it == plannedHandlers_.end() ? nullptr : &it->second;
}

std::vector<const PlannedEvent*> World::upcomingOf(OutfitId outfit) const {
    std::vector<const PlannedEvent*> out;
    for (const auto& e : planned_)
        if (e.state == PlanState::Planned && e.outfit == outfit && e.until > now_) out.push_back(&e);
    return out;
}

int World::plannedState(EventId id) const {
    const PlannedEvent* e = plannedEvent(id);
    if (!e || e->pending()) return 0;
    return e->state == PlanState::Happened ? 1 : 2;
}

void World::endPlanned(PlannedEvent& e, PlanState state, std::string text, std::vector<std::string> evidence, int evidenceDays) {
    e.state = state;
    e.ended = now_;
    e.text = std::move(text);
    e.evidence = std::move(evidence);
    e.evidenceUntil = e.evidence.empty() ? 0 : now_ + std::int64_t{ std::max(1, evidenceDays) } * kHoursPerDay;
    if (liveEvent_ == e.id) liveEvent_ = 0;
}

bool World::foilPlanned(EventId id) {
    for (auto& e : planned_) {
        if (e.id != id || !e.pending()) continue;
        const PlannedHandler* h = handlerOf(e);
        if (!h || !h->resolveLive) return false;
        SceneReport r;
        r.event = id;
        r.playerStopped = true;
        e.playerStopped = true;
        (this->*h->resolveLive)(e, r);
        if (e.pending()) endPlanned(e, PlanState::Stopped, e.text, {}, 0);
        return true;
    }
    return false;
}

bool World::movePlanned(EventId id) {
    for (auto& e : planned_) {
        if (e.id != id || e.state != PlanState::Planned || e.moved) continue;
        const std::int64_t by = std::int64_t{ rng_.range(1, 2) } * kHoursPerDay;
        e.from += by;
        e.until += by;
        e.moved = true;
        e.knownToPlayer = false;
        return true;
    }
    return false;
}

void World::plannedHourly() {
    for (auto& e : planned_) {
        if (!e.pending()) continue;
        const PlannedHandler* h = handlerOf(e);
        if (!h) continue;  // a system not in this build: kept as it is
        if (e.state == PlanState::Planned && now_ < e.from && h->stillOn && !(this->*h->stillOn)(e)) {
            endPlanned(e, PlanState::FellThrough, {}, {}, 0);
            continue;
        }
        if (e.state == PlanState::Planned && now_ >= e.until) {
            e.skipped = true;  // the window passed with the player elsewhere, or waiting, sleeping, travelling
            if (h->resolve) (this->*h->resolve)(e);
            if (e.pending()) endPlanned(e, PlanState::FellThrough, {}, {}, 0);
        } else if (e.state == PlanState::Live && now_ >= e.until + rp::kLiveGraceHours) {
            // The game never reported the end (the player waited it out, a load): it ran its course without him.
            SceneReport r;
            r.event = e.id;
            r.playerLeft = true;
            if (h->resolveLive) (this->*h->resolveLive)(e, r);
            if (e.pending()) endPlanned(e, PlanState::FellThrough, {}, {}, 0);
        }
    }
    // Keep what is still to come and what ended in the last weeks.
    const std::int64_t keepFrom = now_ - std::int64_t{ rp::kKeepDays } * kHoursPerDay;
    std::erase_if(planned_, [&](const PlannedEvent& e) { return !e.pending() && e.ended < keepFrom; });
    int ended = 0;
    for (const auto& e : planned_) ended += !e.pending();
    for (auto it = planned_.begin(); ended > rp::kMaxKept && it != planned_.end();) {
        if (!it->pending()) {
            it = planned_.erase(it);
            --ended;
        } else {
            ++it;
        }
    }
    std::erase_if(evidenceTold_, [&](EventId id) { return !plannedEvent(id); });
}

bool World::atPlace(const EventPlace& place, const SceneContext& ctx) {
    auto inLocation = [&]() {
        for (const auto& l : ctx.locations)
            if (!l.empty() && (l == place.form || l == place.location)) return true;
        return false;
    };
    switch (place.kind) {
    case PlaceKind::Road: return ctx.onRoad && !ctx.interior && ctx.town.empty() && ctx.hold == place.hold;
    case PlaceKind::Square:
    case PlaceKind::Gate:
    case PlaceKind::Shrine:
    case PlaceKind::Market: return !ctx.interior && !place.town.empty() && ctx.town == place.town;
    default: return (!place.form.empty() || !place.location.empty()) && inLocation();
    }
}

std::optional<SceneCast> World::plannedScene(const SceneContext& ctx) {
    if (ctx.inQuestScene || liveEvent_ || now_ - lastScene_ < rp::kSceneCooldownHours) return std::nullopt;
    for (auto& e : planned_) {
        if (e.state != PlanState::Planned || now_ < e.from - rp::kArriveEarlyHours || now_ >= e.until) continue;
        if (!atPlace(e.place, ctx)) continue;
        const PlannedHandler* h = handlerOf(e);
        if (!h || !h->cast || !h->resolveLive) continue;
        if (h->stillOn && !(this->*h->stillOn)(e)) continue;
        SceneCast cast = (this->*h->cast)(e);
        if (cast.members.empty()) continue;
        e.state = PlanState::Live;
        e.live = true;
        liveEvent_ = e.id;
        lastScene_ = now_;
        cast.event = e.id;
        cast.system = e.system;
        cast.behaviour = e.behaviour;
        cast.place = e.place;
        return cast;
    }
    return std::nullopt;
}

void World::plannedSceneEnded(const SceneReport& r) {
    for (auto& e : planned_) {
        if (e.id != r.event || e.state != PlanState::Live) continue;
        const PlannedHandler* h = handlerOf(e);
        e.playerStopped = e.playerStopped || r.playerStopped;
        e.playerJoined = e.playerJoined || r.playerJoined;
        if (h && h->resolveLive) (this->*h->resolveLive)(e, r);
        if (e.pending()) endPlanned(e, PlanState::FellThrough, {}, {}, 0);
        break;
    }
    if (liveEvent_ == r.event) liveEvent_ = 0;
}

std::vector<std::string> World::evidenceAt(const SceneContext& ctx) {
    std::vector<std::string> out;
    for (const auto& e : planned_) {
        if (e.pending() || e.live || e.evidence.empty() || now_ >= e.evidenceUntil) continue;
        if (std::ranges::find(evidenceTold_, e.id) != evidenceTold_.end() || !atPlace(e.place, ctx)) continue;
        evidenceTold_.push_back(e.id);
        out.insert(out.end(), e.evidence.begin(), e.evidence.end());
    }
    return out;
}

std::optional<std::string> World::plannedRumour(const std::string& hold) {
    std::vector<PlannedEvent*> pool;
    for (auto& e : planned_)
        if (e.state == PlanState::Planned && !e.rumour.empty() && !e.knownToPlayer && e.place.hold == hold && e.from > now_ &&
            e.from - now_ <= rp::kRumourAheadHours)
            pool.push_back(&e);
    if (pool.empty()) return std::nullopt;
    // Asking never moves the world's own dice: the pick comes from the question itself.
    Rng local(seed_ ^ hashOf(hold) ^ static_cast<std::uint64_t>(now_), 0x5bd1e995ULL);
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

PlannedView World::viewOf(const PlannedEvent& e) const {
    PlannedView v;
    v.id = e.id;
    v.system = e.system;
    v.behaviour = e.behaviour;
    if (const Outfit* o = outfit(e.outfit)) v.outfit = o->name;
    v.verb = e.verb;
    v.place = e.place.name;
    v.hold = e.place.hold;
    v.town = e.place.town;
    v.when = windowText(e.from, e.until);
    v.from = e.from;
    v.until = e.until;
    v.state = e.state;
    v.text = e.text;
    if (now_ < e.evidenceUntil) v.evidence = e.evidence;
    v.announced = e.announced;
    v.knownToPlayer = e.knownToPlayer;
    v.live = e.live;
    return v;
}

std::vector<PlannedView> World::plannedViews(bool knownOnly) const {
    std::vector<PlannedView> out;
    for (const auto& e : planned_)
        if (!knownOnly || e.knownToPlayer || e.live || (!e.pending() && now_ < e.evidenceUntil)) out.push_back(viewOf(e));
    return out;
}

// ---- save --------------------------------------------------------------------------------------------------------

void World::plannedToJson(json& root) const {
    json events = json::array();
    for (const auto& e : planned_) {
        json j{ { "id", e.id }, { "sys", e.system }, { "b", e.behaviour }, { "o", e.outfit }, { "a", e.against }, { "lead", e.lead },
                { "party", e.party }, { "un", e.unnamed }, { "tgt", e.target }, { "vic", e.victims }, { "who", e.who }, { "subj", e.subject },
                { "place", placeToJson(e.place) }, { "planned", e.planned }, { "from", e.from }, { "until", e.until },
                { "st", static_cast<int>(e.state == PlanState::Live ? PlanState::Planned : e.state) }, { "live", e.live }, { "skip", e.skipped }, { "ps", e.playerStopped }, { "pj", e.playerJoined },
                { "ann", e.announced }, { "known", e.knownToPlayer }, { "moved", e.moved }, { "out", e.outcome }, { "val", e.value },
                { "verb", e.verb }, { "detail", e.detail }, { "rumour", e.rumour }, { "text", e.text }, { "ev", e.evidence },
                { "evUntil", e.evidenceUntil }, { "ended", e.ended } };
        events.push_back(std::move(j));
    }
    root["planned"] = { { "next", nextEvent_ }, { "events", std::move(events) }, { "told", evidenceTold_ } };
}

void World::plannedFromJson(const json& root, const std::vector<OutfitId>& remap) {
    auto it = root.find("planned");
    if (it == root.end()) return;  // a save from before planned events
    const json& pj = *it;
    auto map = [&](OutfitId old) { return old < remap.size() ? remap[old] : kNoOutfit; };
    nextEvent_ = pj.value("next", EventId{ 1 });
    evidenceTold_ = pj.value("told", std::vector<EventId>{});
    for (const auto& j : pj.value("events", json::array())) {
        PlannedEvent e;
        e.id = j.value("id", EventId{ 0 });
        e.system = j.value("sys", "");
        e.behaviour = j.value("b", "");
        e.outfit = map(j.value("o", kNoOutfit));
        e.against = map(j.value("a", kNoOutfit));
        e.lead = j.value("lead", kNoPerson);
        e.party = j.value("party", std::vector<PersonId>{});
        e.unnamed = j.value("un", 0);
        e.target = j.value("tgt", kNoPerson);
        e.victims = j.value("vic", std::vector<PersonId>{});
        e.who = j.value("who", "");
        e.subject = j.value("subj", "");
        e.place = placeFromJson(j.value("place", json::object()));
        e.planned = j.value("planned", std::int64_t{ 0 });
        e.from = j.value("from", std::int64_t{ 0 });
        e.until = j.value("until", std::int64_t{ 0 });
        e.state = static_cast<PlanState>(std::clamp(j.value("st", 0), 0, static_cast<int>(PlanState::Count) - 1));
        if (e.state == PlanState::Live) e.state = PlanState::Planned;  // a scene never survives a load: it plays again or resolves
        e.live = j.value("live", false);
        e.skipped = j.value("skip", false);
        e.playerStopped = j.value("ps", false);
        e.playerJoined = j.value("pj", false);
        e.announced = j.value("ann", false);
        e.knownToPlayer = j.value("known", false);
        e.moved = j.value("moved", false);
        e.outcome = j.value("out", 0);
        e.value = j.value("val", 0);
        e.verb = j.value("verb", "");
        e.detail = j.value("detail", "");
        e.rumour = j.value("rumour", "");
        e.text = j.value("text", "");
        e.evidence = j.value("ev", std::vector<std::string>{});
        e.evidenceUntil = j.value("evUntil", std::int64_t{ 0 });
        e.ended = j.value("ended", std::int64_t{ 0 });
        planned_.push_back(std::move(e));
    }
}

}  // namespace gb
