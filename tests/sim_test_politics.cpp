// sim_test: faction politics on the shared planned-event model (world_politics.cpp on world_planned.cpp).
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

#include <nlohmann/json.hpp>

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

bool isPolitic(const PlannedEvent& e) {
    Politic k;
    return politicFromString(e.kind, k);
}
bool pending(const PlannedEvent& e) { return e.state == PlannedState::Planned || e.state == PlannedState::Live; }

// Standing at an event's place, as the game would report it.
PlanContext contextAt(const Spot& s) {
    PlanContext ctx;
    ctx.hold = s.hold;
    ctx.outdoors = s.kind == SpotKind::Road || s.kind == SpotKind::Field || s.kind == SpotKind::Town || s.kind == SpotKind::Farm;
    ctx.town = s.kind == SpotKind::Road || s.kind == SpotKind::Field ? std::string{} : s.town;
    if (!s.location.empty()) ctx.locations.push_back(s.location);
    return ctx;
}

bool harmful(const std::string& b) {
    return b == "execution" || b == "chief_challenge" || b == "farm_burning" || b == "courier_ambush" || b == "caravan_raid" || b == "prisoner_wagon";
}

// Step a world day by day, remembering every politics event it ever planned (planned_ is trimmed over time).
struct Tally {
    std::map<std::string, int> planned, happened, stopped, fell;
    std::map<PlannedId, PlannedEvent> seen;
    bool noEvidence = false, noText = false, protectedHarmed = false, child = false, leftPending = false;
    std::string firstBad;
    void scan(const World& w) {
        for (const auto& e : w.plannedEvents()) {
            if (!isPolitic(e)) continue;
            auto [it, fresh] = seen.try_emplace(e.id, e);
            if (fresh) ++planned[e.kind];
            const bool wasPending = pending(it->second);
            it->second = e;
            if (!wasPending || pending(e)) continue;
            if (e.state == PlannedState::Done) ++happened[e.kind];
            else if (e.state == PlannedState::Foiled) ++stopped[e.kind];
            else ++fell[e.kind];
            if (e.state != PlannedState::Void && !e.evidence && e.kind != "song" && e.kind != "insult") {
                noEvidence = true;
                if (firstBad.empty()) firstBad = e.kind;
            }
            if (e.state != PlannedState::Void && e.outcome.empty()) noText = true;
            if (harmful(e.kind)) {
                std::vector<PersonId> hurt = e.victims;
                if (e.target) hurt.push_back(e.target);
                for (PersonId id : hurt)
                    if (const Person* p = w.person(id); p && !p->alive && e.state == PlannedState::Done) {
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
        for (const char* b : { "speech", "brawl", "skooma" }) {
            // One world in thirty or so goes forty days without one: then another world has to have it.
            int n = t.planned[b];
            if (n == 0) {
                auto otherPtr = std::make_unique<World>(4243, data);
                World& other = *otherPtr;
                other.genesis(start);
                Tally t2;
                for (int d = 0; d < days; ++d) {
                    other.advanceTo(other.now() + 24);
                    t2.scan(other);
                }
                n = t2.planned[b];
                std::cout << std::format("  (no {} in {} days here; {} in another world)\n", b, days, n);
            }
            check(n > 0, std::format("{} happens within {} days", b, days));
        }
    check(!t.noEvidence, "every missed politics event resolved off-screen leaves evidence (" + t.firstBad + ")");
    check(!t.noText, "every resolved politics event says what happened");
    check(!t.protectedHarmed, "politics never kill lore leaders or the game's named quest NPCs off-screen");
    check(!t.child, "politics never harm children");
    {
        bool stuck = false;
        for (const auto& e : w.plannedEvents())
            if (isPolitic(e) && pending(e) && e.until + 6 < w.now()) stuck = true;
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
            std::optional<PlannedId> id = pw->planPolitic(k);
            for (int tries = 0; !id && tries < 6; ++tries) {
                pw->advanceTo(pw->now() + 24);
                id = pw->planPolitic(k);
            }
            if (!id) {
                std::cout << std::format("  ({} could not be planned in this world)\n", toString(k));
                continue;
            }
            const PlannedEvent before = *pw->plannedEvent(*id);
            check(before.until > before.from && before.from >= pw->now() && !before.spot.name.empty() && !before.spot.hold.empty(),
                  std::format("{} is planned with a place and a window", toString(k)));
            check(pw->plannedEvent(*id)->state == PlannedState::Planned && !pw->windowText(before.from, before.until).empty(), std::format("{} is still to come and knowable", toString(k)));
            pw->advanceTo(before.until + 1);
            const PlannedEvent* e = pw->plannedEvent(*id);
            check(e && !pending(*e), std::format("{} resolves when its window passes unseen", toString(k)));
            if (!e || pending(*e)) continue;
            // Whoever it hung on may have died or been jailed first: then it is off, and nothing was settled.
            const Person* lead = e->actors.empty() ? nullptr : pw->person(e->actors.front());
            const Person* mark = e->target ? pw->person(e->target) : nullptr;
            const Outfit* whose = pw->outfit(e->outfit);
            if (e->state == PlannedState::Void && ((lead && !lead->active()) || (mark && !mark->active()) || (whose && !whose->present()))) {
                std::cout << std::format("  ({} was called off: {} is out of it)\n", toString(k), lead && !lead->active() ? lead->displayName() : mark && !mark->active() ? mark->displayName() : whose->name);
                continue;
            }
            check(e->skipped, std::format("{} is marked as settled off-screen{}", toString(k),
                                          e->skipped ? std::string{} : std::format(" (state {}, tag {}, outcome {})", toString(e->state), e->tag, e->outcome)));
            if (e->state != PlannedState::Void && k != Politic::Insult && k != Politic::Song)
                check(e->evidence != 0, std::format("missed {} leaves evidence", toString(k)));
            // Standing there afterwards, the player finds the signs, once.
            if (e->evidence != 0) {
                const PlanContext ctx = contextAt(e->spot);
                const auto signs = pw->evidenceAt(ctx);
                check(!signs.empty() && pw->evidenceAt(ctx).empty(), std::format("{}'s evidence is found where it happened, once", toString(k)));
            }
            const bool happened = e->state == PlannedState::Done;
            switch (k) {
            case Politic::Shrine:
                if (happened)
                    check(std::ranges::any_of(pw->talosShrines(), [&](const TalosShrine& s) { return s.town == e->spot.town && !s.torn; }),
                          "a Talos shrine set up stands in its town");
                break;
            case Politic::FarmBurning:
                if (happened) check(pw->farmBurned(e->spot.name) || pw->farmBurned(e->subject) || !pw->politicsPatterns().empty(), "a burned farm is remembered");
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
                check(ev.announced && ev.spot.hold == "Haafingar", "an execution is announced, at Castle Dour");
                pw.advanceTo(ev.until + 1);
                const PlannedEvent* e = pw.plannedEvent(*id);
                const Person* p = pw.person(prisoner);
                check(e && ((e->state == PlannedState::Done && !p->alive) || (e->state == PlannedState::Foiled && p->alive && !p->jailed) ||
                                (e->state == PlannedState::Void && p->alive && !p->jailed)),
                      std::format("an execution kills the prisoner, or a rescue frees him ({}, alive {}, jailed {}: {})", e ? toString(e->state) : "gone",
                                  p->alive, p->jailed, e ? e->outcome : ""));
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
        check(std::ranges::none_of(pw.plannedEvents(), [](const PlannedEvent& e) { return isPolitic(e); }), "Politics Enabled=0 plans nothing");
        WorldSettings noSpeech;
        noSpeech.politics.off["Speech"] = true;
        noSpeech.politics.rate = 4;
        auto psPtr = std::make_unique<World>(99, data, noSpeech);
        World& ps = *psPtr;
        ps.genesis(start);
        ps.advanceTo(ps.now() + 24 * 15);
        check(std::ranges::none_of(ps.plannedEvents(), [](const PlannedEvent& e) { return e.kind == "speech"; }) && !ps.planPolitic(Politic::Speech),
              "bSpeech=0 switches speeches off alone");
        check(std::ranges::any_of(ps.plannedEvents(), [](const PlannedEvent& e) { return isPolitic(e); }), "the other behaviours still run");
    }

    // ---- live through the seam: spawned, stopped by the player, reported ------------------------------------------
    {
        SceneGame game;
        WorldSettings st;
        st.politics.rate = 4;
        auto sim = makeNativeSimulation(game, data, st);
        sim->newWorld(2027, start);
        std::optional<PlannedEvent> pick;
        for (int d = 0; d < 20 && !pick; ++d) {
            sim->advanceTo(start + (d + 1) * 24);
            for (const auto& v : sim->plannedEvents())
                if (v.state == PlannedState::Planned && (v.kind == "speech" || v.kind == "tax_collection" || v.kind == "stall") && !v.spot.town.empty()) {
                    pick = v;
                    break;
                }
        }
        check(pick.has_value(), "a town-square event is planned for the seam test");
        if (pick) {
            const PlanContext ctx = contextAt(pick->spot);
            sim->advanceTo(pick->from - 3);
            check(!sim->pollPlanned(ctx), "nothing goes live before its window");
            sim->advanceTo(pick->from);
            PlanContext elsewhere = ctx;
            elsewhere.town = "Nowhere";
            check(!sim->pollPlanned(elsewhere), "nothing goes live away from its place");
            PlanContext busy = ctx;
            busy.inQuestScene = true;
            check(!sim->pollPlanned(busy), "nothing goes live in the middle of a quest scene");
            auto sc = sim->pollPlanned(ctx);
            check(sc && !sc->hint && sc->id == pick->id && !sc->direction.empty() && !game.spawned.empty(),
                  std::format("{} goes live with its people when the player is there", pick->kind));
            if (sc && !sc->hint) {
                check(std::ranges::all_of(game.spawned, [&](const SpawnRequest& s) { return s.role == "planned" && s.planned == sc->id && !s.scene.empty(); }),
                      "a politics scene's spawns carry their event, side and direction");
                {
                    const auto again = sim->pollPlanned(ctx);
                    check(!again, std::format("a live event is not started twice{}", again ? std::format(" (then {} {}, hint {}; ours {})", again->id, again->kind, again->hint, sc->id) : std::string{}));
                }
                std::uint32_t ref = 0xFF000800;
                for (const auto& s : game.spawned) sim->onSpawned(s.requestId, ref++);
                PlannedReport r;
                for (const auto& s : game.spawned) {
                    if (s.side == 0) ++r.doers, ++r.actorsKilled;
                    if (s.side == 1) ++r.victims;
                }
                r.interrupted = true;
                r.byPlayer = true;
                r.actorsKilledByPlayer = r.actorsKilled;
                sim->plannedEnded(sc->id, r);
                bool stopped = false;
                std::string state = "gone";
                for (const auto& v : sim->plannedEvents())
                    if (v.id == sc->id) {
                        stopped = v.state == PlannedState::Foiled && v.live && v.foiledByPlayer;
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
            const std::string a = back->toJson(), b = w.toJson();
            std::string where;
            if (a != b) {  // which parts differ, so a failure says where to look
                const auto ja = nlohmann::json::parse(a), jb = nlohmann::json::parse(b);
                for (const auto& [k, v] : jb.items())
                    if (!ja.contains(k) || ja[k] != v) where += " " + k;
                if (ja.contains("alife") && jb.contains("alife"))
                    for (const auto& [k, v] : jb["alife"].items())
                        if (!ja["alife"].contains(k) || ja["alife"][k] != v) where += " alife." + k;
            }
            check(a == b, "a loaded world plays on exactly as the saved one" + (where.empty() ? std::string{} : " (differs:" + where + ")"));
        }
    }
}

}  // namespace gb
