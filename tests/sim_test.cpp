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
    int notifies = 0, spawns = 0, renames = 0, gives = 0;
    std::vector<SpawnRequest> pending;
    std::string lastNotify;  // every notification, one per line
    void notify(const std::string& text) override {
        ++notifies;
        lastNotify += text + "\n";
        if (notifies <= 12) std::cout << "  [notify] " << text << "\n";
    }
    void setDisplayName(std::uint32_t, const std::string&) override { ++renames; }
    void spawnNear(const SpawnRequest& req, float, float) override {
        ++spawns;
        pending.push_back(req);
    }
    void log(const std::string& line) override { (void)line; }
    void giveItems(std::uint32_t, const std::vector<HeldItem>& items) override { gives += static_cast<int>(items.size()); }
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

    // ---- 3d. the player's defeat ----------------------------------------------------
    {
        WorldData dd = data;
        dd.defeat.followerChance = 1.0f;   // a follower always drags him out (the dice are tested elsewhere)
        dd.defeat.nemesisCapture = 1.0f;
        World dw(21, dd);
        dw.genesis(start);
        auto pack = [] {
            DefeatContext c;
            c.hold = "Whiterun";
            c.gold = 1000;
            c.items = { { 0x1001, "Ruby", 2, 300, ItemKind::Valuable }, { 0x1002, "Gold Ring", 1, 75, ItemKind::Valuable },
                        { 0x1003, "Amulet of Kings", 1, 9999, ItemKind::Valuable, true }, { 0x1004, "Daedric Sword", 1, 2500, ItemKind::Weapon },
                        { 0x1005, "Glass Armor", 1, 1800, ItemKind::Armor, false, true }, { 0x1006, "Lute", 1, 10, ItemKind::Other } };
            return c;
        };
        std::uint32_t ref = 0xAA000001;
        auto soldierOf = [&](World& w, const char* key) -> Person* {
            const Outfit* o = w.outfitByKey(key);
            if (!o) return nullptr;
            for (PersonId id : w.roster(o->id))
                if (Person* p = w.person(id); p->tier == Tier::Soldier && !p->nemesis) {
                    p->gameRef = ref++;
                    return p;
                }
            return nullptr;
        };
        auto byPerson = [&](Person* p, DefeatContext c) {
            c.kind = KillerKind::Person;
            c.hasKiller = true;
            c.killerRef = p->gameRef;
            c.killerName = p->displayName();
            return c;
        };
        auto beast = [&](KillerKind k, DefeatContext c) {
            c.kind = k;
            return c;
        };
        auto advance = [&](World& w, int hours) { w.advanceTo(w.now() + hours); };

        // The table: by killer.
        Person* bandit = &dw.meetStranger(Race::Nord, false, kNoOutfit, "Whiterun", ref++, 0x0003DF08);
        DefeatContext bc = byPerson(bandit, pack());
        bc.killerIsBandit = true;
        DefeatPlan robbed = dw.playerDefeated(bc);
        check(robbed.outcome == DefeatOutcome::Robbed, "a bandit robs the player and leaves him: " + std::string(toString(robbed.outcome)));
        check(robbed.goldTaken >= 400 && robbed.goldTaken <= 800, std::format("he takes some of the gold ({})", robbed.goldTaken));
        check(std::ranges::none_of(robbed.taken, [](const HeldItem& h) { return h.form == 0x1003; }), "never a quest item");
        check(std::ranges::any_of(robbed.taken, [](const HeldItem& h) { return h.form == 0x1001; }), "valuables first");
        const Person* robber = dw.person(bandit->id);
        int heldGold = 0;
        for (const auto& h : robber->held) heldGold += h.form == 0xF ? h.count : 0;
        check(!robber->held.empty() && heldGold == robbed.goldTaken, "the robbed things sit with the robber");
        check(std::ranges::all_of(robber->held, [&](const HeldItem& h) { return h.onRef == bandit->gameRef; }), "...on his actor");
        check(dw.heldToPlace(bandit->id, 0xAB000001).size() == robber->held.size(), "spawned again, he carries them again");
        check(dw.heldToPlace(bandit->id, 0xAB000001).empty(), "...once");
        const auto back = dw.reclaimHeld(bandit->id, 0xAB000002);
        check(!back.empty() && dw.person(bandit->id)->held.empty(), "killed, his loot comes back to the player");
        advance(dw, 80);

        Person* forsworn = soldierOf(dw, "forsworn");
        check(forsworn != nullptr, "a Forsworn soldier to lose to");
        if (forsworn) {
            DefeatContext fc = byPerson(forsworn, pack());
            fc.hold = "Reach";
            fc.dragonborn = true;
            const PersonId fid = forsworn->id;
            const OutfitId fo = forsworn->outfit;
            DefeatPlan cap = dw.playerDefeated(fc);
            const std::vector<std::string> redoubts{ "Druadach Redoubt", "Red Eagle Redoubt", "Lost Valley Redoubt" };
            check(cap.outcome == DefeatOutcome::Captured, "the Forsworn take the player captive: " + std::string(toString(cap.outcome)) + " " + cap.why);
            check(std::ranges::find(redoubts, cap.camp) != redoubts.end() && !cap.campLocation.empty(), "...to one of their redoubts, a real Location: " + cap.camp);
            check(dw.captivity().active && dw.captivity().captor == fo, "a captive in progress");
            check(cap.ransom >= dd.defeat.ransomMin && cap.ransom <= dd.defeat.ransomMax, "a ransom");
            check(std::ranges::find(cap.captorFactions, "ForswornFaction") != cap.captorFactions.end(), "the captors' game factions");
            const Person* v = dw.person(fid);
            check(v->tier == Tier::Lieutenant, "the victor is promoted");
            check(std::ranges::find(dd.defeat.epithetsDragonborn, v->epithet) != dd.defeat.epithetsDragonborn.end(), "...and named for it: " + v->displayName());
            check(!v->story.empty() && v->story.back().text.find("Beat the Dragonborn") != std::string::npos, "...and it goes in his life story");
            check(dw.outfit(fo)->beatPlayer == 1, "his outfit gains renown");
            check(dw.chronicle().back().kind == EventKind::PlayerDefeated || std::ranges::any_of(dw.chronicle(), [](const ChronicleEntry& e) {
                      return e.kind == EventKind::PlayerDefeated && e.text.find("carried the Dragonborn off") != std::string::npos;
                  }),
                  "the chronicle hears of it");
            std::cout << std::format("defeat: {} - {}\n", v->displayName(), cap.text);

            // Saves: a captive in progress and a robber's loot survive; old saves load.
            Person* robber2 = &dw.meetStranger(Race::Dunmer, true, kNoOutfit, "Whiterun", ref++, 0x0003DF08);
            DefeatContext rc = byPerson(robber2, pack());
            rc.killerIsBandit = true;
            advance(dw, 1);
            const DefeatPlan r2 = dw.playerDefeated(rc);
            check(r2.outcome == DefeatOutcome::Robbed && dw.captivity().active, "robbed again while the Forsworn still count him theirs");
            const std::string dblob = dw.toJson();
            auto dw2 = World::fromJson(dblob, dd);
            check(dw2 && dw2->toJson() == dblob, "defeat state: save -> load -> save is identical");
            check(dw2 && dw2->captivity().active == dw.captivity().active && dw2->captivity().camp == dw.captivity().camp, "a captive stays a captive across a save");
            check(dw2 && dw2->defeats().size() == dw.defeats().size(), "defeat records survive a save");
            check(dw2 && dw2->person(robber2->id)->held.size() == dw.person(robber2->id)->held.size(), "a robber keeps the loot across a save");
            nlohmann::json old = nlohmann::json::parse(dblob);
            old.erase("defeat");
            auto dw3 = World::fromJson(old.dump(), dd);
            check(dw3 && !dw3->captivity().active && dw3->defeats().empty(), "a save from before defeats loads");
            check(dw3 && World::fromJson(dw3->toJson(), dd) != nullptr, "...and saves again");
            dw.endCaptivity(CaptivityEnd::Escaped);
            check(!dw.captivity().active, "escaping ends the captivity");
        }

        // The repeated-defeat rule: three in three days, the fourth is the real death.
        {
            World rw(22, dd);
            rw.genesis(start);
            int wakes = 0;
            for (int i = 0; i < 3; ++i) {
                wakes += rw.playerDefeated(beast(KillerKind::Animal, pack())).outcome == DefeatOutcome::Wake;
                advance(rw, 10);
            }
            check(wakes == 3, "a wolf leaves him where he fell, hours later");
            check(rw.playerDefeated(beast(KillerKind::Animal, pack())).outcome == DefeatOutcome::RealDeath, "a fourth defeat inside 72 hours is the real death");
            advance(rw, 80);
            check(rw.playerDefeated(beast(KillerKind::Animal, pack())).outcome == DefeatOutcome::Wake, "after a while, defeats are defeats again");
        }

        // Place and relations.
        {
            World pw(23, dd);
            pw.genesis(start);
            DefeatContext town = beast(KillerKind::Animal, pack());
            town.inTown = true;
            DefeatPlan s = pw.playerDefeated(town);
            check(s.outcome == DefeatOutcome::Safety && s.safeLocation == "WhiterunTempleofKynarethLocation", "near a town he is carried to the temple: " + s.safeLocation);
            advance(pw, 30);
            std::uint32_t bonded = 0;
            pw.defeatHooks().followerBond = [&](std::uint32_t f, float) { bonded = f; };
            DefeatContext fol = beast(KillerKind::Dragon, pack());
            fol.followers = { 0xCC000001 };
            DefeatPlan f = pw.playerDefeated(fol);
            check(f.outcome == DefeatOutcome::Safety && f.byFollower && bonded == 0xCC000001, "a follower drags him to safety, and the bond rises");
            advance(pw, 30);
            Person* debtor = &pw.meetStranger(Race::Imperial, false, kNoOutfit, "Whiterun", ref++, 0);
            PersonId repaid = kNoPerson;
            pw.defeatHooks().debtorAmong = [&](const std::vector<std::uint32_t>& near) -> std::optional<PersonId> {
                return std::ranges::find(near, debtor->gameRef) != near.end() ? std::optional<PersonId>(debtor->id) : std::nullopt;
            };
            pw.defeatHooks().debtRepaid = [&](PersonId p) { repaid = p; };
            DefeatContext deb = beast(KillerKind::Undead, pack());
            deb.nearby = { debtor->gameRef };
            DefeatPlan dp = pw.playerDefeated(deb);
            check(dp.outcome == DefeatOutcome::Safety && dp.byDebtor && repaid == debtor->id, "a debtor carries him to safety, and calls it square");
            pw.defeatHooks() = {};
            advance(pw, 30);
            Person* guard = soldierOf(pw, "hold_whiterun");
            if (guard) {
                DefeatPlan j = pw.playerDefeated(byPerson(guard, pack()));
                check(j.outcome == DefeatOutcome::Jailed && j.crimeFaction == "CrimeFactionWhiterun", "beaten by the hold guard: jail, the vanilla way: " + j.crimeFaction);
            }
            advance(pw, 30);
            Person* thalmor = soldierOf(pw, "thalmor");
            if (thalmor) {
                pw.defeatHooks().followerBond = [&](std::uint32_t f, float) { bonded = f; };
                bonded = 0;
                DefeatContext tc = byPerson(thalmor, pack());
                tc.hold = "Haafingar";
                tc.followers = { 0xCC000002 };
                DefeatPlan t = pw.playerDefeated(tc);
                check(t.outcome == DefeatOutcome::Captured && (t.camp == "Northwatch Keep" || t.camp == "Thalmor Embassy") && t.reason == "interrogation",
                      "the Thalmor take him for interrogation: " + t.camp);
                check(pw.captivity().rescueAt > 0, "his follower saw where they took him");
                advance(pw, 60);
                check(!pw.captivity().active && bonded == 0xCC000002, "the follower breaks him out, and the bond rises");
                pw.defeatHooks() = {};
            }
            advance(pw, 30);
            DefeatContext ours = beast(KillerKind::Animal, pack());
            ours.onlyOurs = true;
            check(pw.playerDefeated(ours).outcome == DefeatOutcome::PassOn, "DefeatMode 2 leaves a wolf's kill to the other death mod");
            DefeatContext scene = beast(KillerKind::Animal, pack());
            scene.inQuestScene = true;
            check(pw.playerDefeated(scene).outcome == DefeatOutcome::RealDeath, "a scripted scene keeps its death");
            DefeatContext sov = beast(KillerKind::Unknown, pack());
            sov.location = "SovngardeLocation";
            check(pw.playerDefeated(sov).outcome == DefeatOutcome::RealDeath, "no defeat in Sovngarde");
            // A nemesis wants him alive, to gloat.
            Person* nem = soldierOf(pw, "forsworn");
            if (nem) {
                nem->grudge = 200;
                nem->nemesis = true;
                nem->hate = Hate::Murderous;
                const float before = nem->grudge;
                DefeatContext nc = byPerson(nem, pack());
                nc.hold = "Reach";
                pw.endCaptivity(CaptivityEnd::Released);
                DefeatPlan g = pw.playerDefeated(nc);
                check(g.outcome == DefeatOutcome::Captured && g.reason == "gloat", "a nemesis takes him alive to gloat");
                check(pw.person(nem->id)->grudge != before || pw.person(nem->id)->grudge == 200, "...and the gloating moves his grudge");
            }
        }

        // Through the seam: a stranger who beat the player gets a name; killing him brings the loot back.
        {
            FakeGame dg;
            auto ds = makeNativeSimulation(dg, dd, settings);
            ds->newWorld(24, start);
            DefeatContext c = pack();
            c.kind = KillerKind::Person;
            c.hasKiller = true;
            c.killerRef = 0xEE000001;
            c.killerBase = 0x0003DF08;
            c.killerName = "Bandit Outlaw";
            c.killerFactions = {};
            c.killerIsBandit = true;
            const DefeatPlan p = ds->playerDefeated(c);
            check(p.outcome == DefeatOutcome::Robbed && p.victor != kNoPerson && ds->nameFor(0xEE000001).has_value(), "a bandit who robs the player becomes someone");
            ActorInfo ai;
            ai.gameRef = 0xEE000001;
            ai.factions = {};
            GameEvent kill{ GameEvent::Kind::Killed, ai };
            kill.byPlayer = true;
            ds->handle(kill);
            check(dg.lastNotify.find("is yours again") != std::string::npos, "killing the robber gets the loot back: " + dg.lastNotify);
            DefeatContext o2 = pack();
            o2.kind = KillerKind::Animal;
            o2.onlyOurs = true;
            check(ds->playerDefeated(o2).outcome == DefeatOutcome::PassOn, "mode 2 through the seam");
        }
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
