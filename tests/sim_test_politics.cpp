// sim_test: faction politics and the planned-event model (world_planned.cpp, world_politics.cpp).
// Called from sim_test.cpp's main with its check().
#include "gb/backend.h"
#include "gb/calendar.h"
#include "gb/world.h"

#include <algorithm>
#include <format>
#include <iostream>
#include <map>
#include <memory>
#include <set>

namespace gb {

namespace {

struct SceneGame final : GameApi {
    std::vector<SpawnRequest> spawned;
    void notify(const std::string&) override {}
    void setDisplayName(std::uint32_t, const std::string&) override {}
    void spawnNear(const SpawnRequest& req, float, float) override { spawned.push_back(req); }
    void log(const std::string&) override {}
    void giveGold(int) override {}
};

bool harmful(const std::string& b) {
    return b == "execution" || b == "chief_challenge" || b == "farm_burning" || b == "courier_ambush" || b == "caravan_raid" || b == "prisoner_wagon";
}

// Step a world day by day, remembering every politics event it ever planned (planned_ is trimmed over time).
struct Tally {
    std::map<std::string, int> planned, happened, stopped, fell;
    std::map<EventId, PlannedEvent> seen;
    bool noEvidence = false, noText = false, protectedHarmed = false, child = false, leftPending = false;
    std::string firstBad;
    void scan(const World& w) {
        for (const auto& e : w.plannedEvents()) {
            if (e.system != "politics") continue;
            auto [it, fresh] = seen.try_emplace(e.id, e);
            if (fresh) ++planned[e.behaviour];
            const bool wasPending = it->second.pending();
            it->second = e;
            if (!wasPending || e.pending()) continue;
            if (e.state == PlanState::Happened) ++happened[e.behaviour];
            else if (e.state == PlanState::Stopped) ++stopped[e.behaviour];
            else ++fell[e.behaviour];
            if (e.state != PlanState::FellThrough && e.evidence.empty() && e.behaviour != "song" && e.behaviour != "insult") {
                noEvidence = true;
                if (firstBad.empty()) firstBad = e.behaviour;
            }
            if (e.state != PlanState::FellThrough && e.text.empty()) noText = true;
            if (harmful(e.behaviour)) {
                std::vector<PersonId> hurt = e.victims;
                if (e.target) hurt.push_back(e.target);
                for (PersonId id : hurt)
                    if (const Person* p = w.person(id); p && !p->alive && e.state == PlanState::Happened) {
                        if (w.untouchable(*p)) protectedHarmed = true;
                        if (p->age(dateOf(w.now()).year) < 16) child = true;
                    }
            }
        }
    }
};

}  // namespace

void politicsChecks(const WorldData& data, int days, void (*check)(bool, const std::string&)) {
    const std::int64_t start = fromSkyrimHours(0);
    days = std::max(days, 10);

    // ---- rates: gradual, lore-fitting --------------------------------------------------------------------------
    auto wPtr = std::make_unique<World>(4242, data);
    World& w = *wPtr;
    w.genesis(start);
    Tally t;
    for (int d = 0; d < days; ++d) {
        w.advanceTo(w.now() + 24);
        t.scan(w);
    }
    int total = 0;
    std::string rates;
    for (const auto& [b, n] : t.planned) {
        total += n;
        rates += std::format(" {} {}/{}/{}", b, n, t.happened[b], t.stopped[b]);
    }
    std::cout << std::format("politics over {} days: {} planned;{}\n", days, total, rates);
    check(total > 0, "faction politics plan events over the days");
    for (int i = 0; i < static_cast<int>(Politic::Count); ++i) {
        const Politic k = static_cast<Politic>(i);
        const PoliticDef& def = data.politics.def(k);
        if (!def.present || def.everyDays <= 0) continue;
        const int n = t.planned[std::string(toString(k))];
        // At most about as often as its habit allows for every outfit that has it, never a flood.
        const int cap = static_cast<int>(def.outfits.size() + def.against.size() + 1) * (days / def.everyDays + 2) + 2;
        check(n <= cap, std::format("{} is planned gradually ({} in {} days, cap {})", toString(k), n, days, cap));
    }
    if (days >= 40)
        for (const char* b : { "speech", "brawl", "skooma" })
            check(t.planned[b] > 0, std::format("{} happens within {} days", b, days));
    check(!t.noEvidence, "every missed politics event resolved off-screen leaves evidence (" + t.firstBad + ")");
    check(!t.noText, "every resolved politics event says what happened");
    check(!t.protectedHarmed, "politics never kill lore leaders or the game's named quest NPCs off-screen");
    check(!t.child, "politics never harm children");
    {
        bool stuck = false;
        for (const auto& e : w.plannedEvents())
            if (e.system == "politics" && e.pending() && e.until + 6 < w.now()) stuck = true;
        check(!stuck, "no politics event is left pending after its window");
    }

    // ---- every behaviour, forced and missed: resolved with evidence, consequences ----------------------------------
    {
        auto basePtr = std::make_unique<World>(777, data);
        World& base = *basePtr;
        base.genesis(start);
        base.advanceTo(base.now() + 24 * 3);
        const std::string blob = base.toJson();
        for (int i = 0; i < static_cast<int>(Politic::Count); ++i) {
            const Politic k = static_cast<Politic>(i);
            if (k == Politic::Execution) continue;
            auto pw = World::fromJson(blob, data);
            // A song needs something worth singing: a feared nemesis.
            if (k == Politic::Song)
                for (const auto& [pid, p] : pw->people())
                    if (p.alive && p.outfit != kNoOutfit && pw->canHarm(p)) {
                        pw->person(pid)->nemesis = true;
                        break;
                    }
            std::optional<EventId> id = pw->planPolitic(k);
            for (int tries = 0; !id && tries < 6; ++tries) {
                pw->advanceTo(pw->now() + 24);
                id = pw->planPolitic(k);
            }
            if (!id) {
                std::cout << std::format("  ({} could not be planned in this world)\n", toString(k));
                continue;
            }
            const PlannedEvent before = *pw->plannedEvent(*id);
            check(before.until > before.from && before.from >= pw->now() && !before.place.name.empty() && !before.place.hold.empty(),
                  std::format("{} is planned with a place and a window", toString(k)));
            check(pw->plannedState(*id) == 0 && !pw->windowText(before.from, before.until).empty(), std::format("{} is still to come and knowable", toString(k)));
            pw->advanceTo(before.until + 1);
            const PlannedEvent* e = pw->plannedEvent(*id);
            check(e && !e->pending(), std::format("{} resolves when its window passes unseen", toString(k)));
            if (!e || e->pending()) continue;
            check(e->skipped, std::format("{} is marked as settled off-screen", toString(k)));
            if (e->state != PlanState::FellThrough && k != Politic::Insult && k != Politic::Song)
                check(!e->evidence.empty(), std::format("missed {} leaves evidence", toString(k)));
            // Standing there afterwards, the player finds the signs, once.
            if (!e->evidence.empty()) {
                SceneContext ctx;
                ctx.hold = e->place.hold;
                ctx.town = e->place.town;
                ctx.onRoad = e->place.kind == PlaceKind::Road;
                ctx.interior = e->place.kind == PlaceKind::Inn || e->place.kind == PlaceKind::Business;
                if (!e->place.form.empty()) ctx.locations.push_back(e->place.form);
                if (!e->place.location.empty()) ctx.locations.push_back(e->place.location);
                const auto signs = pw->evidenceAt(ctx);
                check(!signs.empty() && pw->evidenceAt(ctx).empty(), std::format("{}'s evidence is found where it happened, once", toString(k)));
            }
            const bool happened = e->state == PlanState::Happened;
            switch (k) {
            case Politic::Shrine:
                if (happened)
                    check(std::ranges::any_of(pw->talosShrines(), [&](const TalosShrine& s) { return s.town == e->place.town && !s.torn; }),
                          "a Talos shrine set up stands in its town");
                break;
            case Politic::FarmBurning:
                if (happened) check(pw->farmBurned(e->place.name) || pw->farmBurned(e->subject) || !pw->politicsPatterns().empty(), "a burned farm is remembered");
                break;
            case Politic::Song:
                if (happened) check(!pw->ballads().empty() && !pw->ballads().back().verses.empty(), "a song made has verses");
                break;
            case Politic::Speech:
                if (happened) check(e->value >= 0, "a speech counts its recruits");
                break;
            default: break;
            }
        }
    }

    // ---- executions: the prisoner dies on the block, or walks free; a lore leader never ----------------------------
    {
        auto pwPtr = std::make_unique<World>(31337, data);
        World& pw = *pwPtr;
        pw.genesis(start);
        Outfit* sons = pw.outfitByKey("stormcloaks");
        PersonId prisoner = kNoPerson;
        if (sons)
            for (PersonId id : pw.roster(sons->id))
                if (const Person* p = pw.person(id); p && p->tier == Tier::Soldier && pw.canHarm(*p)) {
                    prisoner = id;
                    break;
                }
        if (prisoner) {
            pw.person(prisoner)->jailed = true;
            auto id = pw.planExecution(prisoner);
            check(id.has_value(), "a captured Stormcloak can be sent to the block");
            if (id) {
                const PlannedEvent ev = *pw.plannedEvent(*id);
                check(ev.announced && ev.place.hold == "Haafingar", "an execution is announced, at Castle Dour");
                pw.advanceTo(ev.until + 1);
                const PlannedEvent* e = pw.plannedEvent(*id);
                const Person* p = pw.person(prisoner);
                check(e && ((e->state == PlanState::Happened && !p->alive) || (e->state == PlanState::Stopped && p->alive && !p->jailed) ||
                                (e->state == PlanState::FellThrough && p->alive && !p->jailed)),
                      std::format("an execution kills the prisoner, or a rescue frees him ({}, alive {}, jailed {}: {})", e ? toString(e->state) : "gone",
                                  p->alive, p->jailed, e ? e->text : ""));
            }
        }
        if (sons && sons->leader) {
            Person* ulfric = pw.person(sons->leader);
            ulfric->jailed = true;
            auto id = pw.planExecution(ulfric->id);
            if (id) pw.advanceTo(pw.plannedEvent(*id)->until + 1);
            check(pw.person(sons->leader)->alive, "a lore leader is never executed off-screen");
            ulfric->jailed = false;
        }
        // A lore chief keeps his seat: a challenge to him fails, whoever made it.
        if (Outfit* lg = pw.outfitByKey("largashbur"); lg && lg->leader) {
            const PersonId chief = lg->leader;
            if (pw.untouchable(*pw.person(chief))) {
                int tried = 0;
                for (int n = 0; n < 6; ++n) {
                    auto id = pw.planPolitic(Politic::ChiefChallenge, lg->id);
                    if (!id) {
                        pw.advanceTo(pw.now() + 24);
                        continue;
                    }
                    ++tried;
                    pw.advanceTo(pw.plannedEvent(*id)->until + 1);
                }
                check(pw.person(chief)->alive && lg->leader == chief, std::format("a lore chief keeps his seat against {} challenges", tried));
            }
        }
    }

    // ---- INI switches ---------------------------------------------------------------------------------------------
    {
        WorldSettings off;
        off.politics.enabled = false;
        auto pwPtr = std::make_unique<World>(99, data, off);
        World& pw = *pwPtr;
        pw.genesis(start);
        pw.advanceTo(pw.now() + 24 * 15);
        check(std::ranges::none_of(pw.plannedEvents(), [](const PlannedEvent& e) { return e.system == "politics"; }), "Politics Enabled=0 plans nothing");
        WorldSettings noSpeech;
        noSpeech.politics.off["Speech"] = true;
        noSpeech.politics.rate = 4;
        auto psPtr = std::make_unique<World>(99, data, noSpeech);
        World& ps = *psPtr;
        ps.genesis(start);
        ps.advanceTo(ps.now() + 24 * 15);
        check(std::ranges::none_of(ps.plannedEvents(), [](const PlannedEvent& e) { return e.behaviour == "speech"; }) && !ps.planPolitic(Politic::Speech),
              "bSpeech=0 switches speeches off alone");
        check(std::ranges::any_of(ps.plannedEvents(), [](const PlannedEvent& e) { return e.system == "politics"; }), "the other behaviours still run");
    }

    // ---- live through the seam: spawned, stopped by the player, reported ------------------------------------------
    {
        SceneGame game;
        WorldSettings st;
        st.politics.rate = 4;
        auto sim = makeNativeSimulation(game, data, st);
        sim->newWorld(2027, start);
        std::optional<PlannedView> pick;
        for (int d = 0; d < 20 && !pick; ++d) {
            sim->advanceTo(start + (d + 1) * 24);
            for (const auto& v : sim->plannedEvents(false))
                if (v.state == PlanState::Planned && (v.behaviour == "speech" || v.behaviour == "tax_collection" || v.behaviour == "stall") && !v.town.empty()) {
                    pick = v;
                    break;
                }
        }
        check(pick.has_value(), "a town-square event is planned for the seam test");
        if (pick) {
            SceneContext ctx;
            ctx.hold = pick->hold;
            ctx.town = pick->town;
            sim->advanceTo(pick->from - 3);
            check(!sim->pollPlanned(ctx), "nothing goes live before its window");
            sim->advanceTo(pick->from);
            SceneContext elsewhere = ctx;
            elsewhere.town = "Nowhere";
            check(!sim->pollPlanned(elsewhere), "nothing goes live away from its place");
            SceneContext busy = ctx;
            busy.inQuestScene = true;
            check(!sim->pollPlanned(busy), "nothing goes live in the middle of a quest scene");
            auto sc = sim->pollPlanned(ctx);
            check(sc && sc->event == pick->id && !sc->spawns.empty() && game.spawned.size() == sc->spawns.size(),
                  std::format("{} goes live with its people when the player is there", pick->behaviour));
            if (sc) {
                check(std::ranges::all_of(sc->spawns, [](const SpawnRequest& s) { return s.role.starts_with("planned:") && !s.scene.empty(); }),
                      "planned-scene spawns carry their role and direction");
                check(!sim->pollPlanned(ctx), "a live event is not started twice");
                std::uint32_t ref = 0xFF000800;
                for (const auto& s : game.spawned) sim->onSpawned(s.requestId, ref++);
                const auto actors = sim->sceneActors(sc->event);
                check(actors.size() == sc->spawns.size(), "the game learns which spawned actor stands on which side");
                SceneReport r;
                r.event = sc->event;
                for (const auto& a : actors) {
                    if (a.side == 0) ++r.doers, ++r.doersDown;
                    if (a.side == 1) ++r.victims;
                }
                r.playerStopped = true;
                sim->plannedEnded(r);
                bool stopped = false;
                std::string state = "gone";
                for (const auto& v : sim->plannedEvents(false))
                    if (v.id == sc->event) {
                        stopped = v.state == PlanState::Stopped && v.live;
                        state = std::format("{}, live {}", toString(v.state), v.live);
                    }
                check(stopped, std::format("the player beating the doers stops it ({})", state));
                const std::string blob = sim->save();
                auto again = makeNativeSimulation(game, data, st);
                std::string err;
                check(again->load(blob, &err) && again->save() == blob, "planned events and politics survive a save: " + err);
            }
        }
    }

    // ---- save round-trip mid-plan --------------------------------------------------------------------------------
    {
        const std::string blob = w.toJson();
        auto back = World::fromJson(blob, data);
        check(back && back->toJson() == blob, "politics (plans, shrines, songs, prisoners, bribes) round-trip through a save");
        if (back) {
            back->advanceTo(back->now() + 24 * 3);
            w.advanceTo(w.now() + 24 * 3);
            check(back->toJson() == w.toJson(), "a loaded world plays on exactly as the saved one");
        }
    }
}

}  // namespace gb
