// Planned events: the general part (gb/event.h). A behaviour plans events ahead with a place, a window and the people
// taking part; here they wait, go live when the player is at the place inside the window, and are resolved off-screen
// by the behaviour's resolver when the window passes with the player elsewhere (a wait, a sleep or fast travel goes
// through advanceTo hour by hour, so it resolves them the same way). Behaviours: world_hunts.cpp.
#include "gb/calendar.h"
#include "gb/world.h"
#include "rules_hunts.h"

#include <algorithm>
#include <format>
#include <nlohmann/json.hpp>

namespace gb {

namespace H = rules::hunts;
using nlohmann::json;

std::string_view toString(EventState s) {
    switch (s) {
    case EventState::Planned: return "planned";
    case EventState::Live: return "live";
    case EventState::Done: return "done";
    case EventState::Missed: return "missed";
    case EventState::Foiled: return "foiled";
    case EventState::Cancelled: return "cancelled";
    }
    return "?";
}

EventId World::planEvent(PlannedEvent e) {
    e.id = nextEvent_++;
    e.plannedAt = now_;
    e.state = EventState::Planned;
    if (e.end <= e.start) e.end = e.start + 1;
    if (e.lead == kNoPerson && !e.actors.empty()) e.lead = e.actors.front();
    events_.push_back(std::move(e));
    return events_.back().id;
}

PlannedEvent* World::plannedEvent(EventId id) {
    for (auto& e : events_)
        if (e.id == id) return &e;
    return nullptr;
}
const PlannedEvent* World::plannedEvent(EventId id) const {
    for (const auto& e : events_)
        if (e.id == id) return &e;
    return nullptr;
}

std::vector<const PlannedEvent*> World::upcomingEvents(const std::string& hold, int withinHours) const {
    std::vector<const PlannedEvent*> out;
    for (const auto& e : events_)
        if (e.state == EventState::Planned && e.end > now_ && e.start <= now_ + withinHours && (hold.empty() || e.place.hold == hold)) out.push_back(&e);
    std::ranges::sort(out, [](const PlannedEvent* a, const PlannedEvent* b) { return a->start != b->start ? a->start < b->start : a->id < b->id; });
    return out;
}

bool World::eventHere(const PlannedEvent& e, const EventContext& ctx) const {
    if (e.targetsPlayer) return ctx.hold == e.place.hold && ctx.outdoors;  // they come to him wherever he is in their ground
    if (!e.place.form.empty() && std::ranges::find(ctx.locations, e.place.form) != ctx.locations.end()) return true;
    if (!e.place.town.empty() && e.place.town == ctx.town && ctx.hold == e.place.hold) return true;
    if (e.place.form.empty() && (e.place.kind == "wilds" || e.place.kind == "road"))
        return ctx.hold == e.place.hold && ctx.outdoors && ctx.town.empty();
    return false;
}

std::optional<EventScene> World::pollEvents(const EventContext& ctx) {
    if (ctx.inQuestScene) return std::nullopt;
    for (const auto& e : events_)
        if (e.live()) return std::nullopt;  // one scene at a time
    // An event going live: the player is at the place inside the window (or arrives part-way through it).
    for (auto& e : events_) {
        if (e.state != EventState::Planned || now_ < e.start || now_ >= e.end || !eventHere(e, ctx)) continue;
        if (!e.targetsPlayer && std::ranges::none_of(e.actors, [&](PersonId a) { const Person* p = person(a); return p && p->active(); })) continue;
        e.state = EventState::Live;
        e.seen = true;
        EventScene s;
        s.id = e.id;
        s.behaviour = e.behaviour;
        s.place = e.place;
        s.targetsPlayer = e.targetsPlayer;
        for (PersonId a : e.actors)
            if (const Person* p = person(a); p && p->active()) s.actors.push_back({ a, 0 });
        for (PersonId t : e.targets)
            if (const Person* p = person(t); p && p->active()) s.actors.push_back({ t, 1 });
        if (auto st = stagers_.find(e.behaviour); st != stagers_.end()) st->second(*this, e, s);
        return s;
    }
    // Evidence where he stands: bodies and carcasses from what happened while he was elsewhere.
    for (auto& e : events_) {
        if (!finished(e.state) || e.evidence.empty() || !eventHere(e, ctx)) continue;
        EventScene s;
        s.id = e.id;
        s.behaviour = e.behaviour;
        s.place = e.place;
        s.evidence = true;
        for (auto& ev : e.evidence) {
            if (ev.found || now_ < ev.from || now_ >= ev.until) continue;
            if (ev.kind == "body") {
                EventActor a{ ev.who, 2 };
                a.corpse = true;
                if (ev.who == kNoPerson) a.name = ev.text;
                s.actors.push_back(a);
            } else if (ev.kind == "livestock" && !data_.hunts.livestockBases.empty()) {
                EventActor a{ kNoPerson, 2 };
                a.corpse = true;
                a.base = data_.hunts.livestockBases[static_cast<std::size_t>(e.id) % data_.hunts.livestockBases.size()];
                s.actors.push_back(a);
            }
            ev.found = true;
            if (s.text.empty()) s.text = ev.text;
        }
        if (!s.text.empty()) return s;
    }
    return std::nullopt;
}

void World::eventEnded(EventId id, const EventEnd& end) {
    PlannedEvent* e = plannedEvent(id);
    if (!e || !e->live()) return;
    resolveEvent(*e, end);
}

void World::evidenceFound(EventId id) {
    if (PlannedEvent* e = plannedEvent(id)) e->seen = true;
}

void World::resolveEvent(PlannedEvent& e, const EventEnd& end) {
    if (finished(e.state)) return;
    const bool anyActor = std::ranges::any_of(e.actors, [&](PersonId a) { const Person* p = person(a); return p && p->active(); });
    if (!end.live && !anyActor && !e.actors.empty()) {
        e.state = EventState::Cancelled;
        e.outcome = "cancelled";
        e.summary = "Never happened: those meant to do it were dead or gone.";
        return;
    }
    const EventState before = e.state;
    if (auto r = resolvers_.find(e.behaviour); r != resolvers_.end()) r->second(*this, e, end);
    if (e.state == before)  // the resolver left the state to us
        e.state = !end.live ? EventState::Missed : end.foiled ? EventState::Foiled : EventState::Done;
}

void World::eventsHourly() {
    for (std::size_t i = 0; i < events_.size(); ++i) {  // by index: a resolver may plan more
        PlannedEvent& e = events_[i];
        if (e.state == EventState::Planned && now_ >= e.end) resolveEvent(e, {});
        else if (e.live() && now_ >= e.end + H::kLiveGraceHours) resolveEvent(events_[i], {});  // the game never reported it
    }
    // Keep the running ones and the last few finished (evidence, the menu, leads).
    int finishedCount = 0;
    for (const auto& e : events_) finishedCount += finished(e.state);
    while (finishedCount > H::kKeepFinishedEvents) {
        auto it = std::ranges::find_if(events_, [](const PlannedEvent& e) { return finished(e.state); });
        events_.erase(it);
        --finishedCount;
    }
}

std::vector<EventWatch> World::eventWatches() const {
    std::vector<EventWatch> out;
    for (const auto& e : events_) {
        if (e.state == EventState::Planned && e.start <= now_ + 48 && e.end > now_) out.push_back({ e.id, e.behaviour, e.place, e.start, e.end, false });
        else if (finished(e.state))
            for (const auto& ev : e.evidence)
                if (!ev.found && ev.until > now_) {
                    out.push_back({ e.id, e.behaviour, e.place, ev.from, ev.until, true });
                    break;
                }
    }
    return out;
}

// ---- saves --------------------------------------------------------------------------------

namespace {

json placeJson(const EventPlace& p) {
    return { { "name", p.name }, { "hold", p.hold }, { "town", p.town }, { "kind", p.kind }, { "loc", p.location }, { "form", p.form },
             { "marker", p.marker }, { "camp", p.camp } };
}
EventPlace placeOf(const json& j) {
    EventPlace p;
    p.name = j.value("name", "");
    p.hold = j.value("hold", "");
    p.town = j.value("town", "");
    p.kind = j.value("kind", "");
    p.location = j.value("loc", "");
    p.form = j.value("form", "");
    p.marker = j.value("marker", "");
    p.camp = j.value("camp", -1);
    return p;
}

}  // namespace

void World::eventsToJson(json& root) const {
    json list = json::array();
    for (const auto& e : events_) {
        json ev = json::array();
        for (const auto& x : e.evidence)
            ev.push_back({ { "k", x.kind }, { "t", x.text }, { "who", x.who }, { "race", static_cast<int>(x.race) }, { "f", x.female }, { "form", x.form },
                           { "from", x.from }, { "until", x.until }, { "found", x.found } });
        list.push_back({ { "id", e.id }, { "b", e.behaviour }, { "o", e.outfit }, { "lead", e.lead }, { "actors", e.actors }, { "targets", e.targets },
                         { "tt", e.targetText }, { "tp", e.targetsPlayer }, { "place", placeJson(e.place) }, { "pa", e.plannedAt }, { "s", e.start },
                         { "e", e.end }, { "st", static_cast<int>(e.state) }, { "oc", e.outcome }, { "sum", e.summary }, { "ev", ev },
                         { "pat", e.pattern }, { "signs", e.signs }, { "link", e.link }, { "stage", e.stage }, { "seen", e.seen } });
    }
    root["events"] = { { "next", nextEvent_ }, { "list", list } };
}

void World::eventsFromJson(const json& root, const std::vector<OutfitId>& remap) {
    auto it = root.find("events");
    if (it == root.end()) return;  // a save from before planned events
    nextEvent_ = it->value("next", EventId{ 1 });
    auto map = [&](OutfitId old) { return old < remap.size() ? remap[old] : kNoOutfit; };
    for (const auto& j : it->value("list", json::array())) {
        PlannedEvent e;
        e.id = j.value("id", EventId{ 0 });
        e.behaviour = j.value("b", "");
        e.outfit = map(j.value("o", kNoOutfit));
        e.lead = j.value("lead", kNoPerson);
        e.actors = j.value("actors", std::vector<PersonId>{});
        e.targets = j.value("targets", std::vector<PersonId>{});
        e.targetText = j.value("tt", "");
        e.targetsPlayer = j.value("tp", false);
        e.place = placeOf(j.value("place", json::object()));
        e.plannedAt = j.value("pa", std::int64_t{ 0 });
        e.start = j.value("s", std::int64_t{ 0 });
        e.end = j.value("e", std::int64_t{ 0 });
        e.state = static_cast<EventState>(j.value("st", 0));
        if (e.state == EventState::Live) e.state = EventState::Planned;  // a scene doesn't survive a load: it can go live again
        e.outcome = j.value("oc", "");
        e.summary = j.value("sum", "");
        for (const auto& x : j.value("ev", json::array())) {
            Evidence v;
            v.kind = x.value("k", "");
            v.text = x.value("t", "");
            v.who = x.value("who", kNoPerson);
            v.race = static_cast<Race>(x.value("race", 0));
            v.female = x.value("f", false);
            v.form = x.value("form", "");
            v.from = x.value("from", std::int64_t{ 0 });
            v.until = x.value("until", std::int64_t{ 0 });
            v.found = x.value("found", false);
            e.evidence.push_back(std::move(v));
        }
        e.pattern = j.value("pat", "");
        e.signs = j.value("signs", std::vector<std::string>{});
        e.link = j.value("link", std::uint32_t{ 0 });
        e.stage = j.value("stage", 0);
        e.seen = j.value("seen", false);
        if (e.outfit == kNoOutfit && j.value("o", kNoOutfit) != kNoOutfit) continue;  // its outfit is gone from the data
        events_.push_back(std::move(e));
    }
}

}  // namespace gb
