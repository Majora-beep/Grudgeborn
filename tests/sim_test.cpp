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
#include <nlohmann/json.hpp>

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
    std::cout.setf(std::ios::unitbuf);  // nothing lost if a check crashes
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

    // ---- 3c. followers: blame, reputation, their own grudges ---------------------------
    {
        World fw(21, data);
        fw.genesis(start);
        Follower& lydia = fw.follower(0x000A2C94, 0x000A2C8E, "Lydia", true);
        const FollowerId lid = lydia.id;
        fw.setFollowerWithPlayer(lid, true, "");

        // A victim and three siblings, made here so the check doesn't hang on the world's own families.
        // The siblings are hotheads: blood calls for blood.
        std::vector<PersonId> pool;
        for (const auto& [id, p] : fw.people())
            if (p.active() && !fw.untouchable(p) && p.followerGrudges.empty()) pool.push_back(id);
        std::ranges::sort(pool);
        std::size_t next = 0;
        auto victimWithKin = [&](const std::vector<PersonId>&) -> PersonId {
            if (next + 4 > pool.size()) return kNoPerson;
            const PersonId v = pool[next++];
            for (int i = 0; i < 3; ++i) {
                const PersonId k = pool[next++];
                fw.person(v)->bonds.push_back({ BondKind::Sibling, k });
                fw.person(k)->bonds.push_back({ BondKind::Sibling, v });
            }
            return v;
        };
        auto kinOf = [&](PersonId id) {
            std::vector<PersonId> out;
            for (const auto& b : fw.person(id)->bonds)
                if (b.kind == BondKind::Sibling && fw.person(b.other)->active()) out.push_back(b.other);
            return out;
        };

        const PersonId v1 = victimWithKin({});
        check(v1 != kNoPerson, "followers: found a victim with kin");
        if (v1 != kNoPerson) {
            const auto kin1 = kinOf(v1);
            std::map<PersonId, float> playerBefore;
            for (PersonId k : kin1) {
                fw.person(k)->temper = Temper::Hothead;
                playerBefore[k] = fw.person(k)->grudge;
            }
            fw.recordKill(v1, Blame{ false, lid }, "Whiterun");
            bool followerHated = false, playerBlamed = false;
            for (PersonId k : kin1) {
                const FollowerGrudge* g = fw.grudgeAgainst(*fw.person(k), lid);
                followerHated |= g && g->grudge > 0;
                playerBlamed |= fw.person(k)->grudge > playerBefore[k];
            }
            check(!fw.person(v1)->alive, "followers: a follower's kill kills");
            check(followerHated, "followers: the victim's kin hate the follower who killed him");
            check(!playerBlamed, "followers: ...and not the player, who had no part in it");

            std::vector<PersonId> avoid = kin1;
            avoid.push_back(v1);
            const PersonId v2 = victimWithKin(avoid);
            if (v2 != kNoPerson) {
                const auto kin2 = kinOf(v2);
                for (PersonId k : kin2) {
                    fw.person(k)->temper = Temper::Hothead;
                    playerBefore[k] = fw.person(k)->grudge;
                }
                fw.recordKill(v2, Blame{ true, lid }, "Whiterun");
                bool both = false;
                for (PersonId k : kin2) {
                    const FollowerGrudge* g = fw.grudgeAgainst(*fw.person(k), lid);
                    both |= g && g->grudge > 0 && fw.person(k)->grudge > playerBefore[k];
                }
                check(both, "followers: shared blame when the player joined in (kin hate both)");
            }
        }

        // Reputation and an epithet: a dozen outlaws put down.
        int outlaws = 0;
        std::vector<PersonId> ids;
        for (const auto& [id, p] : fw.people()) ids.push_back(id);
        std::ranges::sort(ids);
        for (PersonId id : ids) {
            const Person& p = *fw.person(id);
            const Outfit* o = fw.outfit(p.outfit);
            if (!p.active() || fw.untouchable(p) || !o || (o->kind != OutfitKind::Gang && o->kind != OutfitKind::Cult)) continue;
            fw.recordKill(id, Blame{ false, lid }, o->holds.empty() ? std::string{} : o->holds.front());
            if (++outlaws >= 14) break;
        }
        const Follower& l = *fw.followerById(lid);
        check(l.renown > 0 && l.outlawKills >= 12, "followers: killing outlaws earns renown");
        check(!l.title.empty(), "followers: a follower earns a title");
        std::cout << std::format("followers: {} ({} kills, renown {:.0f}, infamy {:.0f})\n", l.displayName(), l.kills, l.renown, l.infamy);

        // His own grudge: beaten down twice by the same man.
        PersonId brute = kNoPerson;
        for (PersonId id : ids)
            if (fw.person(id)->active() && !fw.untouchable(*fw.person(id))) { brute = id; break; }
        fw.recordFollowerHurt(lid, brute, true, "Whiterun");
        fw.recordFollowerHurt(lid, brute, true, "Whiterun");
        check(fw.followerById(lid)->nemesis == brute, "followers: whoever beats a follower down twice becomes his nemesis");

        // Saves: round trip, and an old save without any follower data.
        const std::string fblob = fw.toJson();
        auto fw2 = World::fromJson(fblob, data);
        check(fw2 && fw2->toJson() == fblob, "followers: save -> load -> save is identical");
        auto old = nlohmann::json::parse(fblob);
        old.erase("followers");
        old.erase("nextFollower");
        old.erase("followerTension");
        for (auto& pj : old["people"]) pj.erase("fg");
        auto fw3 = World::fromJson(old.dump(), data);
        check(fw3 && fw3->followers().empty(), "followers: a save from before followers still loads");

        // Through the seam: a stranger robbed by Lydia comes for her, and the spawn names her as the target.
        FakeGame fgame;
        auto fsim = makeNativeSimulation(fgame, data, settings);
        fsim->newWorld(5, start);
        GameEvent join{ GameEvent::Kind::FollowerStatus };
        join.follower = { 0x000A2C94, 0x000A2C8E, "Lydia", true, "" };
        join.with = true;
        fsim->handle(join);
        ActorInfo mark{ 0xFF001234, 0x00039CFC, "Bandit", {}, Race::Nord, false, false, "Whiterun" };
        for (int i = 0; i < 8; ++i) {
            GameEvent rob{ GameEvent::Kind::Offense, mark };
            rob.offense = Offense::Robbery;
            rob.follower = join.follower;
            rob.ctx.hold = "Whiterun";
            fsim->handle(rob);
        }
        PlayerState st;
        st.hold = "Whiterun";
        bool came = false;
        for (int h = 0; h < 2000 && !came; ++h) {
            fsim->tickPlayer(st, 1.0f);
            for (const auto& s : fgame.pending) came |= s.targetRef == 0x000A2C94;
        }
        check(came, "followers: a follower's nemesis comes for the follower (spawn targets Lydia)");
    }

    // ---- 3d. the player's reputation: witnesses, deeds, kindness, his own page ---------
    {
        World rw(31, data);
        rw.genesis(start);
        int bounties = 0, bountyGold = 0;
        std::string bountyHold;
        rw.onBounty = [&](const std::string& hold, int gold, bool) {
            ++bounties;
            bountyGold += gold;
            bountyHold = hold;
        };
        auto fresh = [&](Temper t) {
            Person& p = rw.createPerson(Race::Nord, false, kNoOutfit, Tier::None, "Whiterun");
            p.temper = t;
            return Witness{ p.id, 0, p.displayName(), t };
        };
        const float infamyBefore = rw.standing("Whiterun").infamy;

        const Witness teller = fresh(Temper::Loyal);
        rw.witnessed(teller, Crime::Assault, WitnessReaction::Report, "Whiterun", "Whiterun");
        rw.advanceTo(rw.now() + 6);
        check(bounties == 1 && bountyGold > 0 && bountyHold == "Whiterun", "reputation: a witness who tells the law raises that hold's bounty");

        const Witness quiet = fresh(Temper::Cold);
        rw.witnessed(quiet, Crime::Assault, WitnessReaction::Quiet, "Whiterun", "Whiterun");
        rw.advanceTo(rw.now() + 6);
        check(bounties == 1, "reputation: a witness who keeps quiet tells no one");

        const Witness proud = fresh(Temper::Proud);
        rw.witnessed(proud, Crime::Theft, WitnessReaction::Report, "Whiterun", "Whiterun");
        const bool stopped = rw.intimidated(proud, "Whiterun");
        rw.advanceTo(rw.now() + 6);
        check(stopped && bounties == 1, "reputation: intimidating a witness stops his report");
        check(rw.person(proud.person)->grudge > 0, "reputation: ...but a proud man holds it against you");
        check(rw.standing("Whiterun").infamy > infamyBefore, "reputation: crimes lower the town's opinion");

        int loyalTalk = 0, coldTalk = 0;
        for (int i = 0; i < 400; ++i) {
            loyalTalk += rw.rollWitness(Witness{ kNoPerson, 1, "x", Temper::Loyal }, Crime::Assault) == WitnessReaction::Report;
            coldTalk += rw.rollWitness(Witness{ kNoPerson, 1, "x", Temper::Cold }, Crime::Assault) == WitnessReaction::Report;
        }
        check(loyalTalk > coldTalk, "reputation: loyal witnesses talk more than cold ones");

        Person& saved = rw.createPerson(Race::Nord, true, kNoOutfit, Tier::None, "Whiterun");
        rw.deed(Deed::Rescue, "Riverwood", saved.id);
        const float afterRescue = rw.standing("Riverwood").renown;
        rw.deed(Deed::Charity, "Riverwood", kNoPerson);
        check(afterRescue > 0, "reputation: a rescue raises the town's reputation");
        check(rw.standing("Riverwood").renown > afterRescue, "reputation: charity raises it too");
        check(saved.regard > 0, "reputation: the one you saved thinks well of you");

        Person& sore = rw.createPerson(Race::Nord, false, kNoOutfit, Tier::None, "Whiterun");
        sore.grudge = 50;
        rw.kindness(sore.id, Offense::Drink, "Whiterun");
        check(sore.grudge < 50, "reputation: buying a man a drink softens his grudge");
        Person& stranger = rw.createPerson(Race::Nord, false, kNoOutfit, Tier::None, "Whiterun");
        rw.kindness(stranger.id, Offense::Coin, "Whiterun");
        check(stranger.regard > 0, "reputation: a kindness warms a stranger");

        rw.mainQuestProgress("MQ103", 50, false);
        rw.mainQuestProgress("MQ101", 1000, true);  // an old step: no going back
        check(rw.player().mainQuestIndex == 2 && rw.player().mainQuestStage == 50, "player page: main quest progress is tracked");

        // A report still on its way survives a save, and saves round-trip.
        rw.witnessed(fresh(Temper::Loyal), Crime::Murder, WitnessReaction::Report, "Whiterun", "Whiterun");
        const std::string rblob = rw.toJson();
        auto rw2 = World::fromJson(rblob, data);
        check(rw2 && rw2->toJson() == rblob, "reputation: save -> load -> save is identical");
        int lateBounty = 0;
        if (rw2) {
            rw2->onBounty = [&](const std::string&, int, bool) { ++lateBounty; };
            rw2->advanceTo(rw2->now() + 6);
        }
        check(lateBounty == 1, "reputation: a witness on his way still reports after a load");
        auto oldj = nlohmann::json::parse(rblob);
        oldj.erase("player");
        oldj.erase("reports");
        for (auto& pj : oldj["people"]) pj.erase("regard");
        auto rw3 = World::fromJson(oldj.dump(), data);
        check(rw3 && rw3->player().places.empty() && rw3->player().mainQuestIndex == -1, "reputation: a save from before reputation still loads");

        // Through the seam: a named game NPC sees a murder; the town's standing shows in the summary.
        FakeGame rgame;
        auto rsim = makeNativeSimulation(rgame, data, settings);
        rsim->newWorld(9, start);
        GameEvent seen{ GameEvent::Kind::Witnessed, ActorInfo{ 0x00013BBF, 0x00013BA3, "Adrianne Avenicci", {}, Race::Imperial, true, true, "Whiterun" } };
        seen.crime = Crime::Murder;
        seen.place = "Whiterun";
        seen.ctx.hold = "Whiterun";
        rsim->handle(seen);
        const auto st = rsim->standings();
        check(!st.empty() && st.front().place == "Whiterun" && st.front().infamy > 0, "reputation: a named NPC's witness counts against the town");
        check(rsim->summary().find("standing: Whiterun") != std::string::npos, "reputation: the summary lists the town");
        std::cout << "reputation: " << rsim->summary().substr(rsim->summary().find("standing")) << "\n";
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

    std::cout << (failures ? std::format("\n{} FAILURE(S)\n", failures) : "\nALL CHECKS PASSED\n");
    return failures ? 1 : 0;
}
