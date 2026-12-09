// Headless check of the simulation: no Skyrim, no SKSE.
//   build/Release/sim_test.exe [data folder] [days]
// Grows a world, plays a scripted player through a few weeks, round-trips the
// save, and checks invariants. Exit code != 0 on any failure.
#include "gb/backend.h"
#include "gb/calendar.h"
#include "gb/world.h"

#include <algorithm>

#include <cstdio>
#include <filesystem>
#include <format>
#include <iostream>
#include <map>

using namespace gb;

namespace {
int failures = 0;
void check(bool ok, const std::string& what) {
    if (!ok) {
        ++failures;
        std::cout << "FAIL: " << what << "\n";
    }
}

struct FakeGame final : GameApi {
    int notifies = 0, spawns = 0, renames = 0;
    std::vector<SpawnRequest> pending;
    void notify(const std::string& text) override {
        ++notifies;
        if (notifies <= 12) std::cout << "  [notify] " << text << "\n";
    }
    void setDisplayName(std::uint32_t, const std::string&) override { ++renames; }
    void spawnNear(const SpawnRequest& req, float, float) override {
        ++spawns;
        pending.push_back(req);
    }
    void log(const std::string& line) override { (void)line; }
};
}  // namespace

int main(int argc, char** argv) {
    const std::filesystem::path dataDir = argc > 1 ? argv[1] : "data";
    const int days = argc > 2 ? std::atoi(argv[2]) : 40;

    WorldData data;
    try {
        data = loadWorldData(dataDir);
    } catch (const std::exception& e) {
        std::cout << "data: " << e.what() << "\n";
        return 2;
    }
    std::cout << std::format("data: {} outfits, {} camps, {} name sets\n", data.outfits.size(), data.camps.size(), data.names.size());

    // ---- 1. genesis is deterministic ------------------------------------------------
    const std::int64_t start = fromSkyrimHours(0);
    std::cout << "start: " << formatDate(start) << "\n";
    World a(1234, data), b(1234, data);
    a.genesis(start);
    b.genesis(start);
    check(a.toJson() == b.toJson(), "same seed grows the same world");
    std::cout << std::format("genesis: {} people, {} chronicle entries, {} wars so far\n", a.people().size(), a.chronicle().size(), a.wars().size());

    // Every outfit has a living leader and officers.
    for (const auto& o : a.outfits()) {
        const Person* l = a.person(o.leader);
        check(l && l->active(), std::format("{} has an active leader", o.key));
        if (!o.loreLeader.empty() && a.settings().lockLoreLeaders) check(l && l->first == o.loreLeader, std::format("{} keeps lore leader {}", o.key, o.loreLeader));
    }

    // ---- 2. a scripted player, through the Simulation seam -------------------------
    FakeGame game;
    WorldSettings settings;
    auto sim = makeNativeSimulation(game, data, settings);
    sim->newWorld(42, start);
    std::cout << "sim: " << sim->summary() << "\n";

    std::uint32_t nextRef = 0xFF000800;
    auto actor = [&](std::vector<std::string> factions, std::string hold) {
        ActorInfo ai;
        ai.gameRef = nextRef++;
        ai.gameBase = 0x0003DF08;
        ai.gameName = "Bandit";
        ai.factions = std::move(factions);
        ai.hold = std::move(hold);
        ai.race = Race::Nord;
        return ai;
    };
    // Rob, beat and insult a bandit until he becomes a nemesis.
    // Even the most patient temper (Coward, breaking point 90) breaks within a handful of these.
    ActorInfo victim = actor({ "BanditFaction" }, "Whiterun");
    int offenses = 0;
    for (Offense o : { Offense::Insult, Offense::Robbery, Offense::Brawl, Offense::Assault, Offense::Robbery, Offense::Assault }) {
        GameEvent ev{ GameEvent::Kind::Offense, victim, o };
        ev.ctx.faceSeen = true;
        ev.ctx.hold = "Whiterun";
        sim->handle(ev);
        ++offenses;
    }
    std::cout << std::format("wronged one bandit {} times: {}\n", offenses, sim->summary());
    check(sim->summary().find(" 1 nemeses") != std::string::npos, "a wronged stranger becomes a nemesis");
    check(sim->nameFor(victim.gameRef).has_value(), "a wronged stranger gets a name");
    // A masked robbery leaves no grudge.
    ActorInfo masked = actor({ "BanditFaction" }, "Whiterun");
    {
        GameEvent ev{ GameEvent::Kind::Met, masked };
        sim->handle(ev);
        GameEvent rob{ GameEvent::Kind::Offense, masked, Offense::Robbery };
        rob.ctx.faceSeen = false;
        sim->handle(rob);
    }
    // Kill a Forsworn and a few bandits.
    for (int i = 0; i < 4; ++i) {
        ActorInfo k = actor({ i == 0 ? "ForswornFaction" : "BanditFaction" }, i == 0 ? "Reach" : "Whiterun");
        sim->handle({ GameEvent::Kind::Met, k });
        GameEvent kill{ GameEvent::Kind::Killed, k };
        kill.byPlayer = true;
        sim->handle(kill);
    }

    // Ride around for `days` days, an update every in-game 10 minutes.
    std::int64_t now = start;
    for (int step = 0; step < days * 24 * 6; ++step) {
        if (step % 6 == 0) {
            ++now;
            sim->advanceTo(now);
        }
        PlayerState st;
        st.hold = data.holds[static_cast<std::size_t>((step / 600) % data.holds.size())];
        st.night = dateOf(now).hour >= 21 || dateOf(now).hour < 5;
        st.speed = (step % 3 == 0) ? 350.0f : 120.0f;
        sim->tickPlayer(st, 1.0f / 6.0f);
        for (const auto& req : game.pending) sim->onSpawned(req.requestId, nextRef++);
        game.pending.clear();
    }
    std::cout << "after " << days << " days: " << sim->summary() << "\n";
    std::cout << std::format("game calls: {} notifications, {} spawns, {} renames\n", game.notifies, game.spawns, game.renames);
    check(game.spawns > 0, "a nemesis came looking for the player");

    // ---- 3. save round trip ------------------------------------------------------------
    const std::string blob = sim->save();
    auto sim2 = makeNativeSimulation(game, data, settings);
    std::string err;
    check(sim2->load(blob, &err), "save loads: " + err);
    check(sim2->save() == blob, "save -> load -> save is identical");
    std::cout << std::format("save: {:.1f} KB\n", blob.size() / 1024.0);

    // ---- 3b. the Alik'r and "In My Time of Need" -------------------------------------
    if (std::ranges::any_of(data.outfits, [](const auto& d) { return d.outfit.key == "alikr"; })) {
        World q(11, data);
        q.genesis(start);
        const OutfitId ak = q.outfitByKey("alikr")->id;
        q.outfit(ak)->playerHeat = 60;
        q.questStage("MS08", 201);  // handed Saadia over
        check(q.outfit(ak)->away() && q.outfit(ak)->awayTo == "Hammerfell", "siding with the Alik'r sends them home to Hammerfell");
        check(q.outfit(ak)->playerHeat == 0, "the Alik'r hold nothing against the one who helped them");
        q.questStage("MS08", 201);
        int left = 0;
        for (const auto& e : q.chronicle()) left += e.text.find("left Skyrim with Saadia") != std::string::npos;
        check(left == 1, "a quest outcome is applied once");
        const std::string awayBlob = q.toJson();
        auto q2 = World::fromJson(awayBlob, data);
        check(q2 && q2->outfit(ak)->away() && q2->toJson() == awayBlob, "being away survives a save");
        q.advanceTo(start + std::int64_t{ 60 } * 24);
        check(q.outfit(ak)->away(), "still away after two months");
        q.advanceTo(start + std::int64_t{ 160 } * 24);
        check(!q.outfit(ak)->away() && q.outfit(ak)->alive, "the Alik'r come back within half a year");
        check(q.outfit(ak)->holds.size() == 3, "they come back to new ground");
        std::cout << std::format("alik'r: left and came back, leader {}\n", q.person(q.outfit(ak)->leader) ? q.person(q.outfit(ak)->leader)->displayName() : "(none)");

        World k(12, data);
        k.genesis(start);
        k.questStage("MS08", 200);  // killed Kematu
        check(!k.outfit(ak)->alive, "killing Kematu breaks the Alik'r");
        int avengers = 0;
        for (const auto& [id, p] : k.people()) avengers += p.outfit == ak && p.alive && p.nemesis;
        check(static_cast<int>(k.roster(ak).size()) == avengers && avengers <= 1, "only an avenger stays behind from the broken band");
        std::cout << std::format("alik'r: broken, {} avenger(s)\n", avengers);
    }

    // ---- 4. long run: the world keeps living ---------------------------------------
    World w(7, data);
    w.genesis(start);
    w.advanceTo(start + std::int64_t{ 120 } * 24);
    std::map<EventKind, int> kinds;
    for (const auto& e : w.chronicle()) ++kinds[e.kind];
    std::cout << "120 days of chronicle:";
    for (auto [k, n] : kinds) std::cout << std::format(" {}={}", toString(k), n);
    std::cout << "\n";
    int wars = 0;
    for (const auto& war : w.wars()) wars += 1;
    std::cout << std::format("wars ever: {}\n", wars);
    for (const auto& o : w.outfits()) {
        std::cout << std::format("  {:<26} men {:>3}  roster {:>3}  coin {:>6}  supplies {:>3}  leader {}\n", o.name, o.men, w.roster(o.id).size(), o.money,
                                 o.supplies, w.person(o.leader) ? w.person(o.leader)->displayName() : "(none)");
        check(!o.alive || w.person(o.leader) != nullptr, std::format("{} has a leader after 120 days", o.key));
    }
    // Story-locked armies never go to war in the sim.
    for (const auto& war : w.wars()) {
        const auto& sa = w.outfit(war.attacker)->storyWar;
        check(sa.empty() || sa != w.outfit(war.defender)->storyWar, "no sim war between outfits of the same story war");
    }

    // A sample person, to eyeball the life stories.
    for (const auto& [id, p] : w.people()) {
        if (p.tier != Tier::Captain || p.story.size() < 4) continue;
        std::cout << std::format("\nsample: {} ({}, {}, {} of {}), {} temper, faith {}\n", p.displayName(), toString(p.race), p.female ? "woman" : "man",
                                 toString(p.tier), w.outfit(p.outfit)->name, toString(p.temper), p.faith);
        for (const auto& s : p.story) std::cout << std::format("  4E {}: {}\n", s.year, s.text);
        break;
    }
    std::cout << "\nlast chronicle entries:\n";
    const auto& ch = w.chronicle();
    for (std::size_t i = ch.size() > 10 ? ch.size() - 10 : 0; i < ch.size(); ++i) std::cout << "  " << formatDate(ch[i].hour) << ": " << ch[i].text << "\n";

    // ---- 5. news: rumours and the broadsheet --------------------------------------------
    std::cout << "\n---- news ----\n";
    {
        // Scoring: recent beats old, near beats far, notable beats petty.
        const std::int64_t t = w.now();
        auto entry = [&](EventKind k, std::int64_t hour, std::string hold) {
            return ChronicleEntry{ hour, k, "", {}, kNoOutfit, kNoOutfit, std::move(hold), false };
        };
        check(rumourScore(w, entry(EventKind::Robbery, t - 20, "Whiterun"), "Whiterun", t) >
                  rumourScore(w, entry(EventKind::Robbery, t - 10 * 24, "Whiterun"), "Whiterun", t), "rumours: recent beats old");
        const float same = rumourScore(w, entry(EventKind::Robbery, t - 20, "Whiterun"), "Whiterun", t);
        const float next = rumourScore(w, entry(EventKind::Robbery, t - 20, "Falkreath"), "Whiterun", t);
        const float far = rumourScore(w, entry(EventKind::Robbery, t - 20, "Haafingar"), "Whiterun", t);
        check(same > next && next > far, "rumours: same hold beats a neighbour beats far away");
        check(rumourScore(w, entry(EventKind::Battle, t - 20, "Whiterun"), "Whiterun", t) >
                  rumourScore(w, entry(EventKind::Drunk, t - 20, "Whiterun"), "Whiterun", t), "rumours: a battle beats a drunk");
        check(rumourScore(w, entry(EventKind::History, t - 20, "Whiterun"), "Whiterun", t) == 0, "rumours: history is not gossip");
        check(holdDistance("Whiterun", "Falkreath") == 1 && holdDistance("Haafingar", "Rift") == 3, "hold road distances");

        // What innkeepers actually tell, over many askings, leans recent and near against all they could tell.
        const auto cands = rumourCandidates(w, "Whiterun", t);
        double candAge = 0, candNear = 0;
        for (const auto& c : cands) {
            candAge += static_cast<double>(t - c.hour) / 24.0;
            candNear += holdDistance(c.hold, "Whiterun") <= 1;
        }
        double toldAge = 0, toldNear = 0;
        int told = 0;
        for (int i = 0; i < 200; ++i) {
            auto r = tellRumour(w, "Whiterun");
            if (!r) continue;
            ++told;
            toldAge += static_cast<double>(t - r->hour) / 24.0;
            toldNear += holdDistance(r->hold, "Whiterun") <= 1;
        }
        check(!cands.empty() && told > 150, std::format("innkeepers have rumours to tell ({} candidates, {} told)", cands.size(), told));
        if (told && !cands.empty()) {
            std::cout << std::format("rumours in Whiterun: {} candidates, mean age {:.1f} d, {:.0f}% near | told: mean age {:.1f} d, {:.0f}% near\n", cands.size(),
                                     candAge / cands.size(), 100 * candNear / cands.size(), toldAge / told, 100 * toldNear / told);
            check(toldAge / told < candAge / cands.size(), "told rumours are fresher than the average tellable event");
            check(toldNear / told >= candNear / cands.size(), "told rumours are nearer than the average tellable event");
        }

        // A world where the player has been busy in Whiterun Hold, just before a press day.
        World pw(4242, data);
        pw.genesis(start);
        const int firstIssue = issueNumber(start + 10 * 24);
        pw.advanceTo(issueHour(firstIssue) - 3);
        pw.news().playerName = "Thane Testrun";
        std::vector<PersonId> victims, grudges;
        {
            std::vector<PersonId> ids;
            for (const auto& [id, p] : pw.people())
                if (p.active() && p.civilized() && p.tier == Tier::Soldier && p.outfit != kNoOutfit && !pw.untouchable(p)) ids.push_back(id);
            std::ranges::sort(ids);
            for (std::size_t i = 0; i < ids.size() && i < 7; ++i) (i < 4 ? victims : grudges).push_back(ids[i * 13 % ids.size()]);
        }
        for (PersonId id : victims) pw.recordDeath(id, true, "Whiterun");
        for (PersonId id : grudges) {
            OffenseContext ctx;
            ctx.hold = "Whiterun";
            for (int k = 0; k < 6; ++k) pw.recordOffense(id, k % 2 ? Offense::Robbery : Offense::Assault, ctx);
        }
        pw.advanceTo(issueHour(firstIssue) + 2);
        int about = 0, named = 0;
        std::vector<std::string> samples;
        for (int i = 0; i < 300; ++i) {
            static const char* holds[]{ "Whiterun", "Falkreath", "Rift", "Reach", "Whiterun" };
            auto r = tellRumour(pw, holds[i % 5]);
            if (!r) continue;
            about += r->aboutPlayer;
            named += r->namesPlayer;
            if (samples.size() < 8 && (i % 37 == 0 || (r->aboutPlayer && samples.size() < 3))) samples.push_back(std::format("[{}] {}", holds[i % 5], r->text));
        }
        std::cout << std::format("rumours about the player: {} of 300, {} naming them\n", about, named);
        check(about >= 20, "the player's deeds reach the taverns");
        check(named > 0 && named * 10 <= about * 3, "the player is rarely named (at most 30% of the rumours about them)");
        std::cout << "sample rumours:\n";
        for (const auto& s : samples) std::cout << "  " << s << "\n";

        // The issue on sale in Whiterun.
        const Issue& is = currentIssue(pw, "Whiterun");
        check(is.number == firstIssue && !is.masthead.empty() && is.edition.find("4E") != std::string::npos, "an issue has a dated masthead");
        check(!is.headlines.empty() && !is.headlines[0].headline.empty() && !is.headlines[0].dateline.empty(), "an issue has headlines with datelines");
        int nemesisNotices = 0;
        for (const auto& n : is.wanted) {
            const Person* p = pw.person(n.person);
            check(p && p->alive, "a wanted notice names a living person");
            if (n.nemesis) {
                ++nemesisNotices;
                check(p && p->nemesis, "a nemesis notice names a real nemesis");
            }
        }
        check(nemesisNotices > 0, "the player's nemeses are on the wanted notices");
        int victimFunerals = 0;
        for (const auto& f : is.funerals) {
            const Person* p = pw.person(f.dead);
            check(p && !p->alive && p->deathHour > is.hour - 5 * 24 && p->deathHour <= is.hour, "funeral notices are for recent deaths");
            check(!f.hall.empty() && f.hour > is.hour - 8, "a funeral names a hall and a day still to come");
            victimFunerals += std::ranges::find(victims, f.dead) != victims.end();
        }
        check(victimFunerals > 0, "the player's victims get funeral notices");
        int deedsNamed = 0;
        for (const auto& a : is.deeds) deedsNamed += a.namesPlayer;
        std::cout << std::format("issue {}: {} headlines, {} deeds ({} naming the player), {} war, {} gossip, {} wanted, {} funerals\n", is.number,
                                 is.headlines.size(), is.deeds.size(), deedsNamed, is.war.size(), is.gossip.size(), is.wanted.size(), is.funerals.size());
        const std::string sample = renderIssue(is, pw).str(BookText::Format::Plain);
        const std::string book = renderIssue(is, pw).str(BookText::Format::Skyrim);
        check(book.find("<font size='34'>") != std::string::npos && book.find(is.masthead) != std::string::npos, "the issue renders as book markup");
        std::cout << "\nsample issue:\n" << sample << "\n";

        // The player is rarely named in print either, over many issues.
        int printAbout = 0, printNamed = 0;
        for (int n = firstIssue - 30; n <= firstIssue; ++n)
            for (const auto& paper : papers()) {
                const Issue x = makeIssue(pw, paper, n);
                for (const auto* list : { &x.headlines, &x.deeds })
                    for (const auto& a : *list) {
                        printAbout += a.aboutPlayer;
                        printNamed += a.namesPlayer;
                    }
            }
        check(printNamed * 10 <= std::max(1, printAbout) * 3, std::format("the press rarely names the player ({} of {})", printNamed, printAbout));

        // Deterministic per seed; asking for news never changes the world.
        {
            World d1(555, data), d2(555, data), d3(555, data);
            for (World* d : { &d1, &d2, &d3 }) {
                d->genesis(start);
                d->advanceTo(start + 9 * 24);
            }
            const Paper& bell = paperFor("Eastmarch");
            const int n = issueNumber(d1.now());
            check(renderIssue(makeIssue(d1, bell, n), d1).str(BookText::Format::Plain) == renderIssue(makeIssue(d2, bell, n), d2).str(BookText::Format::Plain),
                  "the same seed prints the same issue");
            World other(556, data);
            other.genesis(start);
            other.advanceTo(start + 9 * 24);
            check(renderIssue(makeIssue(d1, bell, n), d1).str(BookText::Format::Plain) != renderIssue(makeIssue(other, bell, n), other).str(BookText::Format::Plain),
                  "another seed prints another issue");
            std::string r1, r2;
            for (int i = 0; i < 5; ++i) {
                if (auto r = tellRumour(d1, "Eastmarch")) r1 += r->text;
                if (auto r = tellRumour(d2, "Eastmarch")) r2 += r->text;
            }
            check(!r1.empty() && r1 == r2, "the same seed tells the same rumours");
            (void)currentIssue(d1, "Eastmarch");
            d1.advanceTo(start + 20 * 24);
            d3.advanceTo(start + 20 * 24);
            d3.news() = d1.news();
            check(d1.toJson() == d3.toJson(), "asking for news doesn't change how the world unfolds");
        }

        // Buying, keeping and saving issues.
        pw.news().bought.push_back(std::format("{}:{}", is.paper, is.number));
        const std::string headline = is.headlines[0].headline;
        const std::string pwBlob = pw.toJson();
        auto pw2 = World::fromJson(pwBlob, data);
        check(pw2 && pw2->toJson() == pwBlob, "news survives a save round trip");
        const Issue* again = pw2 ? findIssue(*pw2, is.paper, is.number) : nullptr;
        check(again && again->headlines[0].headline == headline && pw2->news().owns(is.paper, is.number), "a bought issue reads the same after loading");

        // Attending a printed funeral: once, during the rites.
        const FuneralNotice* fn = nullptr;
        for (const auto& f : is.funerals)
            if (std::ranges::find(victims, f.dead) != victims.end()) fn = &f;
        if (fn) {
            const FuneralNotice notice = *fn;
            check(!attendFuneral(pw, notice.hallTown), "no funeral before its day");
            pw.advanceTo(notice.hour + 2);
            // Several rites can fall on one day at one hall: each plays out once.
            std::size_t due = 0, held = 0;
            bool victimHeld = false;
            for (const auto& f : is.funerals) due += f.hallTown == notice.hallTown && f.hour == notice.hour;
            while (auto g = attendFuneral(pw, notice.hallTown)) {
                ++held;
                victimHeld |= g->notice.dead == notice.dead;
                std::cout << std::format("funeral of {} at {}: {} mourners, {} softened, nemesis {}\n", g->notice.name, g->notice.hall, g->mourners.size(),
                                         g->softened.size(), g->nemesis ? pw.person(g->nemesis)->displayName() : "none");
                if (held > 10) break;
            }
            check(victimHeld && held == due, std::format("each funeral plays out once, on its day at its hall ({} of {})", held, due));
        }

        // Through the seam.
        auto ns = makeNativeSimulation(game, data, settings);
        ns->newWorld(77, start);
        ns->setPlayerName("Thane Testrun");
        ns->advanceTo(start + 12 * 24);
        auto bs = ns->broadsheet("Rift");
        check(bs && bs->paper == "bellman" && bs->price == kBroadsheetPrice && !bs->owned && bs->bookText.find("WINDHELM BELLMAN") != std::string::npos,
              "the seam sells the Bellman in the Rift");
        if (bs) {
            ns->broadsheetBought(bs->paper, bs->number);
            check(ns->broadsheet("Eastmarch")->owned, "a bought issue is owned");
        }
        check(ns->rumour("Rift").has_value(), "the seam tells a rumour");
    }

    std::cout << (failures ? std::format("\n{} FAILURE(S)\n", failures) : "\nALL CHECKS PASSED\n");
    return failures ? 1 : 0;
}
