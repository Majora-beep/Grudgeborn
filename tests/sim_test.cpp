// Headless check of the simulation: no Skyrim, no SKSE.
//   build/Release/sim_test.exe [data folder] [days]
// Grows a world, plays a scripted player through a few weeks, round-trips the
// save, and checks invariants. Exit code != 0 on any failure.
#include "gb/backend.h"
#include "gb/calendar.h"
#include "gb/world.h"
#include "rules.h"

#include <array>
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
        const MercyOutcome out = m.resolveMercy(hot.id, spareRob);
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
            check(!p->nemesis && !m.goesDown(*p), "a man who owes you his life stops hunting you");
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

        const std::string mj = m.toJson();
        check(World::fromJson(mj, data)->toJson() == mj, "mercy state survives the save");
    }

    std::cout << (failures ? std::format("\n{} FAILURE(S)\n", failures) : "\nALL CHECKS PASSED\n");
    return failures ? 1 : 0;
}
