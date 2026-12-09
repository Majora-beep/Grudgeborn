// Headless check of the simulation: no Skyrim, no SKSE.
//   build/Release/sim_test.exe [data folder] [days]
// Grows a world, plays a scripted player through a few weeks, round-trips the
// save, and checks invariants. Exit code != 0 on any failure.
#include "gb/backend.h"
#include "gb/calendar.h"
#include "gb/world.h"
#include "rules.h"

#include <array>
#include <nlohmann/json.hpp>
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
    int gold = 0;
    void giveGold(int amount) override { gold += amount; }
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

    // ---- 5. mercy: a beaten nemesis at the player's feet --------------------------------
    std::cout << "\nmercy (grudge change, before grudgeScale):\n";
    {
        const std::array<Temper, 7> tempers{ Temper::Hothead, Temper::Proud, Temper::Cold, Temper::Coward, Temper::Greedy, Temper::Loyal, Temper::Drifter };
        MercyReport spare, spareRob, spareHeal, spareHealRob, kicked;
        spareRob.robbed = true;
        spareRob.robbedValue = 120;
        spareHeal.heal = HealKind::Spell;
        spareHealRob = spareHeal;
        spareHealRob.robbed = true;
        kicked.strikes = 2;
        auto d = [](Temper t, Hate h, const MercyReport& r, int n = 0) { return rules::mercyDelta(t, h, r, n).total(); };
        std::cout << std::format("  {:<8} {:>22} {:>22} {:>22} {:>22}\n", "temper", "spare R/V/M", "spare+heal R/V/M", "spare+rob R/V/M", "heal+rob R/V/M");
        for (Temper t : tempers) {
            auto row = [&](const MercyReport& r) {
                return std::format("{:>6.0f}{:>6.0f}{:>6.0f}    ", d(t, Hate::Resentful, r), d(t, Hate::Vengeful, r), d(t, Hate::Murderous, r));
            };
            std::cout << std::format("  {:<8} {}{}{}{}\n", toString(t), row(spare), row(spareHeal), row(spareRob), row(spareHealRob));
            for (Hate h : { Hate::Resentful, Hate::Vengeful, Hate::Murderous }) {
                const std::string who = std::format("{} at {}", toString(t), toString(h));
                check(d(t, h, spareRob) > d(t, h, spare), who + ": spared and robbed is worse than spared");
                check(d(t, h, spareRob) > 0, who + ": sparing and robbing a man who hates you makes him angrier");
                check(d(t, h, kicked) > d(t, h, spare), who + ": kicking him while he's down is worse than walking away");
                check(d(t, h, spare, 2) * d(t, h, spare) >= 0 && std::abs(d(t, h, spare, 2)) >= std::abs(d(t, h, spare)),
                      who + ": repeated mercy pushes further the same way");
            }
        }
        check(d(Temper::Proud, Hate::Vengeful, spare) > 0, "sparing a proud man who hates you humiliates him");
        check(d(Temper::Proud, Hate::Vengeful, spareHeal) > d(Temper::Proud, Hate::Vengeful, spare), "healing a proud man humiliates him further");
        check(d(Temper::Loyal, Hate::Vengeful, spareHeal) < d(Temper::Loyal, Hate::Vengeful, spare) && d(Temper::Loyal, Hate::Vengeful, spare) < 0,
              "healing a loyal man softens him further");
        check(d(Temper::Coward, Hate::Vengeful, spare) < -15, "a coward is relieved to be spared");
        for (Temper t : { Temper::Cold, Temper::Coward, Temper::Greedy, Temper::Loyal, Temper::Drifter }) {
            const float m = d(t, Hate::Murderous, spareHeal);
            check(m < 0 && m > -30, std::format("{}: at Murderous, spare and heal lowers the grudge only slightly", toString(t)));
        }
        check(d(Temper::Hothead, Hate::Murderous, spareHeal) > 0, "a murderous hothead is angered even by being healed");
        MercyReport seen = spare;
        seen.witnessed = true;
        check(d(Temper::Proud, Hate::Vengeful, seen) > d(Temper::Proud, Hate::Vengeful, spare), "a proud man shamed in front of his own hates it more");
        MercyReport potion = spareHeal;
        potion.heal = HealKind::Potion;
        check(d(Temper::Loyal, Hate::Vengeful, potion) < d(Temper::Loyal, Hate::Vengeful, spareHeal), "the player's own potion counts for more than a spell");

        // In a world: going down, killing, mending, coming back, life debts, the save.
        World m(99, data);
        m.genesis(start);
        auto make = [&](Temper t, float grudge) -> Person& {
            Person& p = m.createPerson(Race::Nord, false, kNoOutfit, Tier::None, "Whiterun");
            p.temper = t;
            p.grudge = grudge;
            p.lastSeenHold = "Whiterun";
            m.recordDefeat(p.id);
            return p;
        };
        int cowardsYield = 0, proudYield = 0;
        for (int i = 0; i < 100; ++i) {
            Person& c = m.createPerson(Race::Nord, false, kNoOutfit, Tier::None, "Whiterun");
            c.temper = Temper::Coward;
            cowardsYield += m.goesDown(c) ? 1 : 0;
            Person& pr = m.createPerson(Race::Nord, false, kNoOutfit, Tier::None, "Whiterun");
            pr.temper = Temper::Proud;
            proudYield += m.goesDown(pr) ? 1 : 0;
        }
        std::cout << std::format("  strangers with no grudge who yield when beaten: {} of 100 cowards, {} of 100 proud men\n", cowardsYield, proudYield);
        check(cowardsYield > proudYield && proudYield < 100 && cowardsYield > 0, "strangers may yield too, cowards far more than the proud");
        Person& doomed = make(Temper::Proud, 150);
        check(m.goesDown(doomed), "a nemesis goes down instead of dying");
        MercyReport kill;
        kill.killed = true;
        check(m.resolveMercy(doomed.id, kill) == MercyOutcome::Killed && !doomed.alive, "a downed nemesis can be finished");

        Person& hot = make(Temper::Hothead, 150);
        check(hot.nemesis && hot.hate == Hate::Murderous, "a murderous hothead nemesis");
        const float before = hot.grudge;
        MercyReport closeRob = spareRob;  // a hard fight: no abandoning hope, just rage
        closeRob.playerHealth = 0.3f;
        closeRob.fightSeconds = 90;
        const MercyOutcome out = m.resolveMercy(hot.id, closeRob);
        check(out == MercyOutcome::Enraged && hot.grudge > before, std::format("spared and robbed, he is enraged (got {})", toString(out)));
        check(!hot.nemesis && m.biding(hot) && m.goesDown(hot), "a spared nemesis goes off to mend before coming again");
        m.advanceTo(m.now() + std::int64_t{ 12 } * 24);
        check(hot.nemesis && !m.biding(hot), "mended, he comes for the player again");

        // Mercy shown again and again to loyal men: some end up owing their lives.
        std::map<MercyOutcome, int> outcomes;
        PersonId debtor = kNoPerson;
        for (int i = 0; i < 30; ++i) {
            Person& p = make(Temper::Loyal, 95);
            for (int k = 0; k < 3 && p.alive && !p.quit && p.debt == Debt::None; ++k) {
                if (k > 0) m.recordDefeat(p.id);
                const MercyOutcome o = m.resolveMercy(p.id, spareHeal);
                ++outcomes[o];
                if (o == MercyOutcome::LifeDebt) debtor = p.id;
            }
        }
        std::cout << "  30 loyal men, spared and healed up to 3 times:";
        for (auto [o, c] : outcomes) std::cout << std::format(" {}={}", toString(o), c);
        std::cout << "\n";
        check(debtor != kNoPerson, "repeated mercy can make a life debt");
        check(outcomes[MercyOutcome::Enraged] == 0 && outcomes[MercyOutcome::Humiliated] == 0, "mercy never enrages a loyal man");
        if (Person* p = m.person(debtor)) {
            check(!p->nemesis && !m.biding(*p), "a man who owes you his life stops hunting you");
            check(m.owed(Party::person(p->id), Party::player()) > 0, "his life debt is on the ledger");
            m.recordOffense(p->id, Offense::Assault, OffenseContext{});
            check(p->debt == Debt::None, "wronging him voids the debt");
        }
        std::map<MercyOutcome, int> proud;
        for (int i = 0; i < 30; ++i) {
            Person& p = make(Temper::Proud, 120);
            ++proud[m.resolveMercy(p.id, spareHeal)];
        }
        std::cout << "  30 proud men at Vengeful, spared and healed once:";
        for (auto [o, c] : proud) std::cout << std::format(" {}={}", toString(o), c);
        std::cout << "\n";
        check(proud[MercyOutcome::LifeDebt] == 0 && proud[MercyOutcome::Softened] == 0, "the proud never soften for mercy");

        // Marks for life, and coming back stronger or weaker.
        MercyReport healed = spare;
        healed.heal = HealKind::Potion;
        check(rules::injuryChance(1, healed) < rules::injuryChance(1, spare), "healing him makes a lasting injury less likely");
        check(rules::injuryChance(1, kicked) > rules::injuryChance(1, spare), "kicking him makes a lasting injury more likely");
        check(rules::injuryChance(4, spare) > rules::injuryChance(1, spare), "every beating risks more");
        MercyReport close = spare, stomp = spare;
        close.playerHealth = 0.1f;
        close.fightSeconds = 120;
        stomp.playerHealth = 0.95f;
        stomp.fightSeconds = 8;
        check(rules::growChance(Temper::Hothead, close, 1) > rules::growChance(Temper::Hothead, stomp, 1), "a close fight makes him likelier to come back stronger");
        check(rules::wiltChance(Temper::Coward, stomp) > rules::wiltChance(Temper::Coward, close), "a one-sided beating makes him likelier to lose his nerve");
        check(rules::wiltChance(Temper::Coward, stomp) > rules::wiltChance(Temper::Proud, stomp), "cowards lose their nerve, the proud don't");
        int marked = 0, named = 0, stronger = 0, weaker = 0;
        MercyReport mace = spare;
        mace.beatenBy = BeatenBy::Blunt;
        for (int i = 0; i < 40; ++i) {
            Person& p = make(Temper::Hothead, 150);
            p.epithet.clear();
            m.recordDefeat(p.id);
            m.recordDefeat(p.id);  // his third beating
            m.resolveMercy(p.id, i % 2 ? mace : close);
            marked += p.injuries ? 1 : 0;
            named += !p.epithet.empty() ? 1 : 0;
            stronger += p.might > 0 ? 1 : 0;
            weaker += p.might < 0 ? 1 : 0;
            check(p.might >= rules::kMightMin && p.might <= rules::kMightMax, "strength stays within its bounds");
        }
        std::cout << std::format("  40 hotheads spared after a third beating: {} marked for life ({} renamed for it), {} stronger, {} weaker\n", marked, named,
                                 stronger, weaker);
        check(marked > 0 && named > 0, "some spared nemeses carry a mark for life, and a name for it");
        check(stronger > 0, "some spared nemeses come back stronger");

        // Utterly beaten, some abandon hope: give up, worship you, or pay others.
        check(rules::abandonChance(1, close) == 0, "nobody abandons hope after a close fight");
        check(rules::abandonChance(1, stomp) > 0.05f && rules::abandonChance(1, stomp) < 0.2f, "after a one-sided beating, a low chance to abandon hope");
        std::map<MercyOutcome, int> hope;
        PersonId schemer = kNoPerson;
        const std::array<Temper, 6> mixed{ Temper::Hothead, Temper::Proud, Temper::Cold, Temper::Greedy, Temper::Loyal, Temper::Drifter };
        for (int i = 0; i < 120; ++i) {
            Person& p = make(mixed[static_cast<std::size_t>(i) % mixed.size()], 140);
            const MercyOutcome o = m.resolveMercy(p.id, stomp);
            ++hope[o];
            if (o == MercyOutcome::Schemer) schemer = p.id;
            if (o == MercyOutcome::GaveUp || o == MercyOutcome::Devoted || o == MercyOutcome::Schemer)
                check(!p.nemesis, "who abandons hope never comes in person again");
        }
        std::cout << "  120 nemeses stomped and spared:";
        for (auto [o, c] : hope) std::cout << std::format(" {}={}", toString(o), c);
        std::cout << "\n";
        check(hope[MercyOutcome::GaveUp] + hope[MercyOutcome::Devoted] + hope[MercyOutcome::Schemer] > 0, "some abandon hope after a one-sided beating");
        if (Person* s = m.person(schemer)) {
            const std::size_t before = m.chronicle().size();
            m.advanceTo(m.now() + std::int64_t{ 45 } * 24);
            bool paid = false;
            for (std::size_t i = before; i < m.chronicle().size(); ++i) paid |= m.chronicle()[i].text.find(s->displayName() + " paid") != std::string::npos;
            check(paid && !s->nemesis, "a schemer never comes himself, but pays others to come for you");
        } else {
            std::cout << "  (no schemer this run)\n";
        }

        // Extremely rarely, a nemesis the player killed wasn't dead.
        int cheated = 0;
        PersonId ghost = kNoPerson;
        for (int i = 0; i < 400; ++i) {
            Person& p = make(Temper::Proud, 130);
            m.resolveMercy(p.id, kill);
            if (p.alive) {
                ++cheated;
                ghost = p.id;
                check(p.presumedDead && !p.nemesis && p.gameRef == 0, "the one who cheated death lies low first");
            }
        }
        std::cout << std::format("  400 nemeses killed: {} weren't quite dead\n", cheated);
        check(cheated > 0 && cheated < 30, "cheating death is extremely rare, but happens");
        if (Person* g = m.person(ghost)) {
            m.advanceTo(m.now() + std::int64_t{ 50 } * 24);
            check(g->alive && !g->presumedDead && g->nemesis, "the nemesis you left for dead turns up again");
        }

        // What they say on their knees, by temper.
        {
            Person& c = m.createPerson(Race::Nord, false, kNoOutfit, Tier::None, "Whiterun");
            c.temper = Temper::Coward;
            c.grudge = 10;
            const std::string plea = m.downedLine(c, 0);
            check(std::ranges::find(rules::kDownedLines[3][0], plea) != rules::kDownedLines[3][0].end(), "a beaten coward begs: " + plea);
            Person& h = m.createPerson(Race::Nord, false, kNoOutfit, Tier::None, "Whiterun");
            h.temper = Temper::Hothead;
            h.nemesis = true;
            h.hate = Hate::Vengeful;
            const std::string curse = m.downedLine(h, 0);
            check(std::ranges::find(rules::kDownedLines[0][1], curse) != rules::kDownedLines[0][1].end(), "a beaten hothead who hates you curses you: " + curse);
            check(!m.downedLine(h, 1).empty(), "kicked, he says something too");
            std::cout << std::format("  on their knees: coward \"{}\", hothead \"{}\", kicked \"{}\"\n", plea, curse, m.downedLine(h, 1));
        }
        // Cowards rarely come themselves: most pay others.
        {
            int schemers = 0, hunters = 0;
            for (int i = 0; i < 100; ++i) {
                Person& c = m.createPerson(Race::Nord, false, kNoOutfit, Tier::None, "Whiterun");
                c.temper = Temper::Coward;
                c.metPlayer = true;
                m.recordOffense(c.id, Offense::Assault, OffenseContext{});
                for (int k = 0; k < 8 && !c.nemesis && c.resolve == Resolve::Hunts; ++k) m.recordOffense(c.id, Offense::Assault, OffenseContext{});
                schemers += c.resolve == Resolve::Schemer ? 1 : 0;
                hunters += c.nemesis ? 1 : 0;
            }
            std::cout << std::format("  100 cowards wronged into hatred: {} pay others, {} come themselves\n", schemers, hunters);
            check(schemers > hunters * 3 && hunters > 0, "a cowardly nemesis rarely comes himself; most pay others to come for you");
        }

        // A coward who sees you in his town may pay a guard to accuse you, rarely, and not twice in a row.
        {
            Person& c = m.createPerson(Race::Nord, false, kNoOutfit, Tier::None, "Whiterun");
            c.temper = Temper::Coward;
            c.grudge = 120;
            c.hate = Hate::Vengeful;
            c.resolve = Resolve::Schemer;
            c.gameRef = 0x7001;
            check(!m.townSighting(MomentInfo{ Moment::Town, "Whiterun", {}, 0 }), "a coward who doesn't see you can't frame you");
            int framed = 0, days = 0;
            std::optional<FalseAccusation> first;
            for (; days < 200 && framed < 2; ++days) {
                if (auto a = m.townSighting(MomentInfo{ Moment::Town, "Whiterun", { c.gameRef }, 0 }); a && a->by == c.id) {
                    if (!first) first = a;
                    ++framed;
                }
                check(!m.townSighting(MomentInfo{ Moment::Town, "Whiterun", { c.gameRef }, 0 }), "he weighs it once a day, not every look");
                m.advanceTo(m.now() + 24);
            }
            check(first && first->bounty == rules::kFrameBounty[1], "seeing you in town, a coward who hates you pays a guard to accuse you");
            check(days > 2, "it's rare");
            if (first) std::cout << "  framed: " << first->text << "\n";
        }

        const std::string mj = m.toJson();
        check(World::fromJson(mj, data)->toJson() == mj, "mercy state survives the save");
    }


    // ---- 6. favours and debts: the player, people and outfits owe each other ----------------------
    {
        World f(4242, data);
        f.genesis(start);
        auto stranger = [&](Temper t, std::uint32_t ref = 0) -> Person& {
            Person& p = f.createPerson(Race::Nord, false, kNoOutfit, Tier::None, "Whiterun");
            p.temper = t;
            p.lastSeenHold = "Whiterun";
            p.gameRef = ref;
            return p;
        };
        auto said = [&](std::size_t from, std::string_view what) {
            for (std::size_t i = from; i < f.chronicle().size(); ++i)
                if (f.chronicle()[i].text.find(what) != std::string::npos) return true;
            return false;
        };
        // An outfit holding a hold, with men in it, and another outfit to be the attackers.
        const Outfit* hold = nullptr;
        const Outfit* foe = nullptr;
        for (const auto& o : f.outfits()) {
            if (!o.alive || o.holds.empty() || f.roster(o.id).size() < 3) continue;
            if (!hold && o.key.starts_with("hold_")) hold = &o;
            else if (!foe && o.kind == OutfitKind::Gang) foe = &o;
        }
        check(hold && foe, "favours: a hold outfit and a gang to test with");
        if (hold && foe) {
            const OutfitId H = hold->id, G = foe->id;
            const std::string holdName = hold->holds.front();
            Person& guard = f.createPerson(Race::Nord, false, H, Tier::Soldier, holdName);
            guard.temper = Temper::Loyal;
            guard.gameRef = 0x5001;
            const float heatBefore = f.outfit(G)->playerHeat;

            // The player saves a hold man from the gang: he owes a life, his outfit a little, the gang holds it against you.
            f.recordRescue(Party::player(), Party::person(guard.id), Party::outfit(G), true, holdName);
            const float owes = f.owed(Party::person(guard.id), Party::player());
            check(owes > 0, "a man the player saved owes him");
            check(f.standing(H, Party::player()) > owes, "his outfit owes the player too (its share plus his)");
            bool life = false;
            for (const auto& e : f.ledger()) life |= e.debtor == Party::person(guard.id) && e.kind == FavourKind::Life;
            check(life, "saved from death: a life debt");
            check(f.outfit(G)->playerHeat > heatBefore, "the attackers' outfit holds the rescue against the player");

            // NPC to NPC.
            Person& a = stranger(Temper::Drifter);
            Person& b = stranger(Temper::Loyal);
            f.recordRescue(Party::person(a.id), Party::person(b.id), std::nullopt, false, "Whiterun");
            check(f.owed(Party::person(b.id), Party::person(a.id)) > 0 && f.owed(Party::person(a.id), Party::person(b.id)) == 0,
                  "an NPC saved by another owes him, not the other way round");

            // Repayment by means.
            gb::MomentInfo inn{ Moment::Inn, holdName, { guard.gameRef }, 0 };
            auto r = f.repayAt(inn);
            check(r && r->kind == Repayment::Hospitality && r->debtor == guard.id && r->gold > 0, "in the same inn, a debtor pays for room and drink");
            check(!f.repayAt(gb::MomentInfo{ Moment::Inn, holdName, {}, 0 }), "a debtor who isn't at the inn can't pay for your room");
            auto bail = f.repayAt(gb::MomentInfo{ Moment::Arrest, holdName, {}, 500 });
            check(bail && bail->kind == Repayment::Influence && bail->debtor == guard.id, "a debtor with standing in the hold pays off your bounty");
            Person& nobody = stranger(Temper::Greedy, 0x5002);
            f.owe(Party::person(nobody.id), Party::player(), FavourKind::Rescue, 60, "test");
            auto noBail = f.repayAt(gb::MomentInfo{ Moment::Arrest, "Winterhold", {}, 500 });
            check(!noBail || noBail->debtor != nobody.id, "a drifter with no standing can't talk the guards down");
            auto saveMe = f.repayAt(gb::MomentInfo{ Moment::NearDeath, holdName, { nobody.gameRef }, 0 });
            check(saveMe && saveMe->kind == Repayment::Life && saveMe->debtor == nobody.id, "a debtor at your side pulls you out of a lost fight");
            Person& coward = stranger(Temper::Coward, 0x5003);
            f.owe(Party::person(coward.id), Party::player(), FavourKind::Life, 120, "test");
            auto runs = f.repayAt(gb::MomentInfo{ Moment::NearDeath, holdName, { coward.gameRef }, 0 });
            check(!runs || runs->debtor != coward.id, "a coward doesn't wade into a fight for you");
            // One of the gang owes you: he knows the plan, and warns you.
            Person& insider = f.createPerson(Race::Nord, false, G, Tier::Soldier, holdName);
            insider.temper = Temper::Drifter;
            f.owe(Party::person(insider.id), Party::player(), FavourKind::Life, 80, "test");
            EncounterRequest amb{ EncounterKind::RoadAmbush, f.roster(G).front(), {}, G, "test" };
            bool warned = false;
            for (int i = 0; i < 20 && !warned; ++i)
                if (auto w = f.ambushFavour(amb, holdName); w && w->kind == Repayment::Information) warned = true;
            check(warned, "a debtor in the outfit sending the ambush warns you of it");

            // Repaying uses up favour; a big debt pays several times, then "we're even".
            Person& host = stranger(Temper::Loyal, 0x5004);
            f.owe(Party::person(host.id), Party::player(), FavourKind::Service, 22, "test");
            int rooms = 0;
            std::string last;
            for (int i = 0; i < 10; ++i) {
                auto room = f.repayAt(gb::MomentInfo{ Moment::Inn, "Whiterun", { host.gameRef }, 0 });
                if (!room) break;
                ++rooms;
                last = room->text;
            }
            check(rooms == 5, std::format("a debt of 22 buys 5 rooms at 5 favour each (got {})", rooms));
            check(last.find("even") != std::string::npos, "the last repayment says so: we're even");
            check(f.owed(Party::person(host.id), Party::player()) == 0, "paid in full, he owes nothing");

            // A resented debtor clears it by saving you once, then hunts with honour.
            Person& proud = stranger(Temper::Proud);
            proud.debt = Debt::Resented;
            proud.grudge = 90;
            f.owe(Party::person(proud.id), Party::player(), FavourKind::Life, 60, "spared by you", true);
            std::size_t mark = f.chronicle().size();
            f.recordRescue(Party::person(proud.id), Party::player(), Party::outfit(G), true, "Whiterun");
            check(f.owed(Party::person(proud.id), Party::player()) == 0 && proud.debt == Debt::None, "a resented debt clears with one life saved");
            check(said(mark, "Now we're even"), "...and he says so");
            check(f.owed(Party::player(), Party::person(proud.id)) == 0, "paying his debt doesn't put the player in his debt");

            // The player's own debts: ignored, they turn into a grudge.
            Person& helper = stranger(Temper::Greedy);
            f.recordRescue(Party::person(helper.id), Party::player(), Party::outfit(G), true, "Whiterun");
            check(f.owed(Party::player(), Party::person(helper.id)) > 0, "a man who saved the player is owed");
            mark = f.chronicle().size();
            const float g0 = helper.grudge;
            f.advanceTo(f.now() + std::int64_t{ 12 } * 24);
            check(helper.grudge > g0 && f.owed(Party::player(), Party::person(helper.id)) == 0, "an ignored debt turns into a grudge");
            check(said(mark, "ingrate"), "...and he calls the player an ingrate");
            // Paid back by a kindness instead.
            Person& friendly = stranger(Temper::Cold);
            f.recordRescue(Party::person(friendly.id), Party::player(), std::nullopt, false, "Whiterun");
            const float before = f.owed(Party::player(), Party::person(friendly.id));
            f.recordOffense(friendly.id, Offense::Gift, {});
            check(f.owed(Party::player(), Party::person(friendly.id)) < before, "a gift pays back what the player owes");

            // Killing one who spared you: Oathbreaker.
            Person& honour = stranger(Temper::Proud);
            f.recordSparedPlayer(honour.id);
            check(f.owed(Party::player(), Party::person(honour.id)) > 0, "spared by an enemy, the player owes him his life");
            f.recordDeath(honour.id, true, "Whiterun");
            check(std::ranges::find(f.playerTitles(), "Oathbreaker") != f.playerTitles().end(), "killing him makes the player an Oathbreaker");

            // The sim does it too: rescues between comrades in wars.
            int rescues = 0;
            f.advanceTo(f.now() + std::int64_t{ days } * 24);
            for (const auto& e : f.chronicle()) rescues += e.kind == EventKind::Rescue && !e.player ? 1 : 0;
            std::cout << std::format("  favours: {} off-screen rescues in {} days, {} debts on the ledger\n", rescues, days + 12, f.ledger().size());

            // Saves: round trip, and an old save's mercy debts become ledger entries.
            const std::string fj = f.toJson();
            check(World::fromJson(fj, data)->toJson() == fj, "the ledger survives the save");
            auto old = nlohmann::json::parse(fj);
            old.erase("favours");
            PersonId sworn = kNoPerson;
            for (auto& pj : old["people"])
                if (pj.value("alive", false)) {
                    pj["debt"] = static_cast<int>(Debt::Sworn);
                    sworn = pj["id"].get<PersonId>();
                    break;
                }
            auto loaded = World::fromJson(old.dump(), data);
            check(loaded && loaded->owed(Party::person(sworn), Party::player()) > 0, "an old save loads, and its sworn debts join the ledger");
        }
    }

    std::cout << (failures ? std::format("\n{} FAILURE(S)\n", failures) : "\nALL CHECKS PASSED\n");
    return failures ? 1 : 0;
}
