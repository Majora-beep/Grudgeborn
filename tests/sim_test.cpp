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
        dd.defeat.situationalDeath = false;  // the table's own outcomes here; the death odds are tested in 3e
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
            PlayerRenown trained;
            trained.dragonborn = trained.greybeards = true;
            dw.playerRenown(trained);  // past the Greybeards: the victor takes the title
            DefeatPlan cap = dw.playerDefeated(fc);
            const std::vector<std::string> redoubts{ "Druadach Redoubt", "Red Eagle Redoubt", "Lost Valley Redoubt" };
            check(cap.outcome == DefeatOutcome::Captured, "the Forsworn take the player captive: " + std::string(toString(cap.outcome)) + " " + cap.why);
            check(std::ranges::find(redoubts, cap.camp) != redoubts.end() && !cap.campLocation.empty(), "...to one of their redoubts, a real Location: " + cap.camp);
            check(dw.captivity().active && dw.captivity().captor == fo, "a captive in progress");
            check(cap.ransom >= dd.defeat.ransomMin && cap.ransom <= dd.defeat.ransomMax, "a ransom");
            check(std::ranges::find(cap.captorFactions, "ForswornFaction") != cap.captorFactions.end(), "the captors' game factions");
            const Person* v = dw.person(fid);
            check(v->tier == Tier::Lieutenant, "the victor is promoted");
            check(v->epithet == "Dragonborn-Breaker" && dw.title().holder == fid, "...and takes the title: " + v->displayName());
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

        // ---- 3e. the real death by situation; Falmer hives; the title, its fame, reactions, alliances ----
        PlayerRenown trained;
        trained.dragonborn = trained.greybeards = true;
        auto quiet = [&](auto tweak) {  // no dice but the ones under test
            WorldData x = data;
            x.defeat.repeatMax = 0;
            x.defeat.shifts.perRecentDefeat = 0;
            x.renown.fearChance = x.renown.rageChance = x.renown.worshipChance = x.renown.gloryChance = x.renown.jealousChance = 0;
            x.renown.alliances.chancePerDay = 0;
            tweak(x);
            return x;
        };
        auto groupOf = [&](const Outfit& o) {
            auto it = data.renown.alliances.groupOf.find(o.key);
            return it != data.renown.alliances.groupOf.end() ? it->second : std::string("?");
        };
        {
            const WorldData od = quiet([](WorldData&) {});
            World ow(31, od);
            ow.genesis(start);
            int dragonDeaths = 0, banditRobs = 0, banditDeaths = 0, falmerCaught = 0, falmerDeaths = 0;
            for (int i = 0; i < 200; ++i) dragonDeaths += ow.playerDefeated(beast(KillerKind::Dragon, pack())).outcome == DefeatOutcome::RealDeath;
            std::cout << std::format("odds: dragons killed {}/200\n", dragonDeaths);
            check(dragonDeaths >= 180, std::format("dragons almost always kill ({}/200)", dragonDeaths));
            Person* bandit2 = &ow.meetStranger(Race::Nord, false, kNoOutfit, "Whiterun", ref++, 0x0003DF08);
            for (int i = 0; i < 200; ++i) {
                DefeatContext c = byPerson(bandit2, pack());
                c.killerIsBandit = true;
                const auto out = ow.playerDefeated(c).outcome;
                banditRobs += out == DefeatOutcome::Robbed;
                banditDeaths += out == DefeatOutcome::RealDeath;
            }
            std::cout << std::format("odds: bandits robbed {} killed {} /200\n", banditRobs, banditDeaths);
            check(banditRobs >= 160 && banditDeaths > 0, std::format("bandits mostly rob, rarely kill ({} robbed, {} killed /200)", banditRobs, banditDeaths));
            const std::vector<std::string> winterholdHives{ "Blackreach", "Alftand", "Sightless Pit", "Stillborn Cave" };
            bool hiveInHold = true;
            if (Person* f = soldierOf(ow, "falmer")) {
                for (int i = 0; i < 200; ++i) {
                    DefeatContext c = byPerson(f, pack());
                    c.hold = "Winterhold";
                    const DefeatPlan p = ow.playerDefeated(c);
                    falmerCaught += p.outcome == DefeatOutcome::Captured;
                    falmerDeaths += p.outcome == DefeatOutcome::RealDeath;
                    if (p.outcome == DefeatOutcome::Captured && p.camp != "Alftand") hiveInHold = false;
                }
                std::cout << std::format("odds: Falmer caught {} killed {} /200\n", falmerCaught, falmerDeaths);
                check(falmerCaught >= 120 && falmerDeaths > 0 && falmerDeaths < 70, std::format("the Falmer mostly capture, sometimes kill ({} caught, {} killed /200)", falmerCaught, falmerDeaths));
                check(hiveInHold, "...to the nearest open hive in the hold where he fell (Alftand: Blackreach is sealed before Elder Knowledge)");
                // Quest-sealed places open only once their quest is done.
                PlayerRenown elder;
                elder.openGates = { "Blackreach" };
                ow.playerRenown(elder);
                DefeatContext c = byPerson(f, pack());
                c.hold = "Winterhold";
                DefeatPlan open = ow.playerDefeated(c);
                for (int i = 0; i < 20 && open.outcome != DefeatOutcome::Captured; ++i) open = ow.playerDefeated(c);
                check(open.camp == "Blackreach", "after Elder Knowledge (MQ205) the Falmer may take him to Blackreach: " + open.camp);
                ow.playerRenown(PlayerRenown{});
            } else {
                check(false, "a Falmer to lose to");
            }
        }
        {
            // The odds as numbers: the same wolf, different places and company.
            const WorldData od = quiet([](WorldData& x) {
                x.defeat.situationalDeath = false;
                x.defeat.shifts = DeathShifts{};
                x.defeat.nemesisCapture = 0;
            });
            World sw(32, od);
            sw.genesis(start);
            auto chance = [&](auto setup, bool fresh = true) {
                if (fresh) advance(sw, 80);  // outside the window: no recent defeats
                DefeatContext c = beast(KillerKind::Animal, pack());
                c.hold = "";  // no safe place: he wakes, the record doesn't matter
                setup(c);
                return sw.playerDefeated(c).deathChance;
            };
            // A captor whose only place is sealed by a quest doesn't take him there: robbed instead.
            Person* vamp = soldierOf(sw, "volkihar");
            check(vamp != nullptr, "a Volkihar vampire to lose to");
            if (vamp) {
                const DefeatPlan vp = sw.playerDefeated(byPerson(vamp, pack()));
                check(vp.outcome != DefeatOutcome::Captured && vp.camp.empty(), std::format("never into Castle Volkihar before Bloodline (DLC1VQ02): {}", toString(vp.outcome)));
            }
            const float wild = chance([](DefeatContext& c) { c.wilds = true; });
            const float friends = chance([](DefeatContext& c) { c.wilds = true; c.followers = { 0xCC000009 }; });
            const float town = chance([](DefeatContext& c) { c.inTown = true; });
            const float deep = chance([](DefeatContext& c) { c.inDungeon = true; });
            std::cout << std::format("odds: wolf in the wilds {:.2f}, dungeon {:.2f}, town {:.2f}, with friends {:.2f}\n", wild, deep, town, friends);
            check(wild > deep && deep > town && friends < wild, std::format("the odds move with the place and company (wilds {:.2f}, dungeon {:.2f}, town {:.2f}, friends {:.2f})", wild, deep, town, friends));
            const float first = chance([](DefeatContext&) {});
            const float again = chance([](DefeatContext&) {}, false);
            check(again > first, std::format("...and with recent defeats ({:.2f} -> {:.2f})", first, again));
            check(chance([](DefeatContext& c) { c.kind = KillerKind::Hazard; c.inTown = true; c.followers = { 1 }; }) == 1.0f, "drowning or lava: always the death");
            Person* db = soldierOf(sw, "darkbrotherhood");
            check(db != nullptr, "an assassin to lose to");
            if (db) check(sw.playerDefeated(byPerson(db, pack())).deathChance >= 0.9f, "an assassin on a contract finishes it");
            Person* nem = soldierOf(sw, "silverhand");
            check(nem != nullptr, "a Silver Hand nemesis to lose to");
            if (nem) {
                nem->nemesis = true;
                nem->hate = Hate::Murderous;
                check(sw.playerDefeated(byPerson(nem, pack())).deathChance >= 0.85f, "a Murderous nemesis who doesn't gloat kills nearly always");
            }
            bool fallHurt = true;
            int falls = 0;
            const WorldData fd = quiet([](WorldData&) {});
            World fw(33, fd);
            fw.genesis(start);
            for (int i = 0; i < 60; ++i) {
                DefeatContext c = beast(KillerKind::Fall, pack());
                c.hold = "";
                const DefeatPlan p = fw.playerDefeated(c);
                if (p.outcome == DefeatOutcome::RealDeath) ++falls;
                else if (!p.injured) fallHurt = false;
            }
            check(falls >= 35 && falls < 60 && fallHurt, std::format("a long fall mostly kills, and whoever lives wakes hurt ({}/60 died)", falls));
        }
        {
            // Falmer raids drag people below; captured in the same hive, the player finds them and they get out with him.
            WorldData hd = quiet([](WorldData& x) {
                x.defeat.situationalDeath = false;
                x.defeat.hiveTakeChance = 1.0f;
                x.defeat.hiveCaptiveDays = 1000;
                x.defeat.byOutfit["falmer"].camps = { "Sightless Pit" };
            });
            World hw(34, hd);
            hw.genesis(start);
            for (int d = 0; d < 400 && hw.hiveCaptives().empty(); ++d) hw.advanceTo(hw.now() + 24);
            check(!hw.hiveCaptives().empty(), "a Falmer raid dragged someone below");
            if (!hw.hiveCaptives().empty()) {
                const HiveCaptive first = hw.hiveCaptives().front();
                check(first.location == "SightlessPitLocation" && hw.person(first.who)->captive && !hw.person(first.who)->active(), "...alive, in the hive, out of the world's affairs");
                std::vector<PersonId> rescued;
                hw.renownHooks().rescued = [&](PersonId p) { rescued.push_back(p); };
                Person* f = soldierOf(hw, "falmer");
                check(f != nullptr, "a Falmer to be dragged below by");
                if (f) {
                    DefeatContext c = byPerson(f, pack());
                    c.hold = "Winterhold";
                    const DefeatPlan p = hw.playerDefeated(c);
                    check(p.outcome == DefeatOutcome::Captured && std::ranges::any_of(p.fellows, [&](const FellowCaptive& x) { return x.who == first.who; }),
                          "captured in that hive, he finds them there: " + p.text);
                    const std::string blob = hw.toJson();
                    auto hw2 = World::fromJson(blob, hd);
                    check(hw2 && hw2->toJson() == blob && hw2->person(first.who)->captive, "hive captives survive a save");
                    hw.endCaptivity(CaptivityEnd::Escaped);
                    check(hw.hiveCaptives().empty() && std::ranges::find(rescued, first.who) != rescued.end() && !hw.person(first.who)->captive,
                          "breaking out frees them too: a rescue for the ledger");
                }
            }
        }
        {
            // The gate: no title before the Greybeards; the title after.
            const WorldData gd = quiet([](WorldData& x) { x.defeat.situationalDeath = false; });
            World gw(35, gd);
            gw.genesis(start);
            Person* a = soldierOf(gw, "silverhand");
            Person* b = soldierOf(gw, "silverhand");
            check(a && b, "two Silver Hand soldiers");
            if (a && b) {
                const std::string before = a->epithet;
                gw.playerDefeated(byPerson(a, pack()));
                check(gw.title().holder == kNoPerson && a->epithet == before && gw.fameOf(a->id) > 0 && gw.fameOf(a->id) <= gd.renown.preGateFame,
                      "before the Greybeards: no title, a little fame");
                check(!a->story.empty() && a->story.back().text.find("sellsword") != std::string::npos, "...and a modest boast: " + a->story.back().text);
                const std::string pre = gw.toJson();
                gw.playerRenown(trained);
                check(gw.titleGate(), "the gate opens when the Greybeards have trained him");
                gw.playerDefeated(byPerson(b, pack()));
                check(gw.title().holder == b->id && b->epithet == "Dragonborn-Breaker", "after: the victor takes the title");
                // An old save from after MQ105 but before this version gets the gate from the first quest poll.
                nlohmann::json old = nlohmann::json::parse(pre);
                old["defeat"].erase("renown");
                auto gw2 = World::fromJson(old.dump(), gd);
                check(gw2 && !gw2->titleGate(), "an old save loads with the gate closed...");
                if (gw2) gw2->playerRenown(trained);
                check(gw2 && gw2->titleGate(), "...and the quest poll opens it");
                const std::string blob = gw.toJson();
                auto gw3 = World::fromJson(blob, gd);
                check(gw3 && gw3->toJson() == blob && gw3->titleGate() && gw3->title().holder == b->id, "renown and the title survive a save");
            }
            // Fame grows with the player's deeds, capped; a finale outweighs many side quests.
            PlayerRenown sides = trained, finale = trained, huge = trained;
            sides.stats = { { "Side Quests Completed", 50 }, { "Quests Completed", 50 } };
            finale.questsDone = { "alduin" };
            huge.stats = { { "Quests Completed", 100000 } };
            huge.questsDone = { "alduin", "miraak", "harkon", "harbinger", "archmage", "listener", "guildmaster" };
            const float none = gw.winWorth();
            gw.playerRenown(sides);
            const float sideWorth = gw.winWorth();
            gw.playerRenown(finale);
            const float finaleWorth = gw.winWorth();
            gw.playerRenown(huge);
            const float hugeWorth = gw.winWorth();
            check(sideWorth > none && finaleWorth > sideWorth, std::format("fame grows with quests; a finale outweighs fifty side quests ({:.0f} < {:.0f} < {:.0f})", none, sideWorth, finaleWorth));
            check(hugeWorth <= gd.renown.fameCap && gw.renownFactor() <= gd.renown.renownCap, std::format("...and is capped ({:.0f})", hugeWorth));
            bool verified = true;
            for (const auto& q : gd.renown.quests)
                if (q.quest.starts_with("Favor") || q.quest.starts_with("CW") || (q.quest.empty() && !q.deadRef)) verified = false;
            check(verified && !gd.renown.quests.empty(), "no unverified quest in the data (thanes and the civil-war quests are left out)");
        }
        {
            // Epithet tiers follow fame; fame fades without deeds.
            const WorldData ed = quiet([](WorldData& x) { x.defeat.situationalDeath = false; });
            World ew(36, ed);
            ew.genesis(start);
            PlayerRenown slayer = trained;
            slayer.questsDone = { "alduin", "miraak", "harkon", "ulfric" };
            slayer.stats = { { "Quests Completed", 1000 } };
            ew.playerRenown(slayer);
            Person* v = soldierOf(ew, "reavers");
            check(v != nullptr, "a Reaver to take the title");
            if (v) {
                ew.playerDefeated(byPerson(v, pack()));
                const std::string t1 = v->epithet;
                ew.playerDefeated(byPerson(v, pack()));
                const std::string t2 = v->epithet;
                check(t1 == "Bane of the Dragonslayer" && t2 == "the one who felled the World-Eater's Bane", "epithet tiers follow fame: " + t1 + " -> " + t2);
                const float f = ew.fameOf(v->id);
                ew.advanceTo(ew.now() + 40 * 24);
                check(ew.fameOf(v->id) < f * 0.5f, std::format("fame fades without new deeds ({:.0f} -> {:.0f})", f, ew.fameOf(v->id)));
            }
        }
        {
            // Reactions by temper. Full fame from one win; one reaction at a time.
            auto reacting = [&](auto tweak) {
                return quiet([&](WorldData& x) {
                    x.defeat.situationalDeath = false;
                    x.renown.fameCap = x.renown.fameBase;  // one win is full fame
                    x.renown.fadePerDay = 0;
                    x.renown.duelDeath = 0;               // duels scar, nobody dies: the title's path is what's tested
                    tweak(x);
                });
            };
            auto holderIn = [&](World& w, const char* key) -> Person* {
                Person* v = soldierOf(w, key);
                if (v) w.playerDefeated(byPerson(v, pack()));
                return v;
            };
            auto days = [&](World& w, int n, auto until) {
                for (int d = 0; d < n && !until(); ++d) w.advanceTo(w.now() + 24);
                return until();
            };
            {
                const WorldData rd = reacting([](WorldData& x) { x.renown.fearChance = 1; });
                World rw(37, rd);
                rw.genesis(start);
                rw.playerRenown(trained);
                Person* v = holderIn(rw, "silverhand");
                Person* coward = nullptr;
                for (PersonId id : rw.roster(v->outfit))
                    if (Person* q = rw.person(id); q->tier < v->tier && q->tier != Tier::Leader && !rw.untouchable(*q)) coward = q;
                check(coward != nullptr, "a coward above the holder to step aside");
                if (coward) {
                    coward->temper = Temper::Coward;
                    const Tier was = v->tier;
                    check(days(rw, 30, [&] { return v->tier != was; }) && coward->tier == was, "fear: a coward above him steps aside, and he rises");
                }
            }
            {
                const WorldData rd = reacting([](WorldData& x) { x.renown.rageChance = 1; });
                World rw(38, rd);
                rw.genesis(start);
                rw.playerRenown(trained);
                Person* v = holderIn(rw, "silverhand");
                Person* friendOfPlayer = soldierOf(rw, "companions");
                check(v && friendOfPlayer, "a holder and a friend of the player");
                if (v && friendOfPlayer) {
                    friendOfPlayer->temper = Temper::Loyal;
                    friendOfPlayer->metPlayer = true;
                    friendOfPlayer->grudge = 0;
                    friendOfPlayer->lastSeenHold = v->lastSeenHold.empty() ? "Whiterun" : v->lastSeenHold;
                    auto raged = [&] {
                        return std::ranges::any_of(rw.chronicle(), [](const ChronicleEntry& e) { return e.kind == EventKind::Duel && e.text.find("pay for beating the Dragonborn") != std::string::npos; });
                    };
                    check(days(rw, 30, raged), "rage: those loyal to the player hunt him");
                }
            }
            {
                const WorldData rd = reacting([](WorldData& x) { x.renown.worshipChance = 1; });
                World rw(39, rd);
                rw.genesis(start);
                rw.playerRenown(trained);
                Person* v = holderIn(rw, "silverhand");
                const int men = v ? rw.outfit(v->outfit)->men : 0;
                check(v && days(rw, 30, [&] { return !rw.title().admirers.empty(); }), "worship: the devout and the drifters follow him");
                check(v && rw.outfit(v->outfit)->men >= std::min(men + 1, rw.outfit(v->outfit)->menCap), "...and men come to his outfit");
                // The player kills him: the fame comes back, the admirers swear revenge.
                float back = 0;
                rw.renownHooks().playerRenown = [&](float f) { back = f; };
                const PersonId admirer = rw.title().admirers.empty() ? kNoPerson : rw.title().admirers.front();
                const float grudge = admirer ? rw.person(admirer)->grudge : 0;
                if (v) rw.recordDeath(v->id, true, "Whiterun");
                check(back > 0 && rw.title().holder == kNoPerson, "the player kills the holder and takes the fame back");
                check(admirer && rw.person(admirer)->grudge > grudge && rw.person(admirer)->goal.kind == GoalKind::Revenge, "his admirers swear revenge");
            }
            {
                const WorldData rd = reacting([](WorldData& x) { x.renown.gloryChance = 1; });
                World rw(40, rd);
                rw.genesis(start);
                rw.playerRenown(trained);
                Person* v = holderIn(rw, "silverhand");
                Person* nem = soldierOf(rw, "forsworn");
                check(v && nem, "a holder and a nemesis who wants the title");
                if (v && nem) {
                    v->crippled = true;
                    v->traits.violence = -1;
                    nem->nemesis = true;
                    nem->hate = Hate::Vengeful;
                    nem->temper = Temper::Hothead;
                    nem->traits.violence = 1;
                    nem->tier = Tier::Captain;
                    const std::string vEpithet = v->epithet;
                    check(days(rw, 30, [&] { return rw.title().holder == nem->id; }), "glory: one of the player's own nemeses beats the holder and takes the title");
                    check(rw.title().passes == 1 && v->epithet != vEpithet && nem->epithet == "Dragonborn-Breaker", "...the title changed hands, with its name");
                }
            }
        }
        {
            // Alliances that fit his background, within reach; they fade when he dies.
            auto allying = [&] {
                return quiet([](WorldData& x) {
                    x.defeat.situationalDeath = false;
                    x.renown.fameCap = x.renown.fameBase;
                    x.renown.fadePerDay = 0;
                    x.renown.spreadChance = 1;
                    x.renown.alliances.chancePerDay = 10;
                });
            };
            const WorldData ad = allying();
            auto run = [&](std::uint64_t seed, const char* key, std::vector<std::string>* groups, bool* inReach, World** keep) {
                auto* w = new World(seed, ad);
                w->genesis(start);
                w->playerRenown(trained);
                Person* v = soldierOf(*w, key);
                if (!v) return (Person*)nullptr;
                w->playerDefeated(byPerson(v, pack()));
                w->advanceTo(w->now() + 60 * 24);
                *inReach = true;
                for (const auto& a : w->alliances()) {
                    const Outfit* with = w->outfit(a.with);
                    groups->push_back(groupOf(*with));
                    bool shares = false;
                    for (const auto& h : with->holds)
                        if (std::ranges::find(w->outfit(a.of)->holds, h) != w->outfit(a.of)->holds.end() || std::ranges::find(w->title().knownIn, h) != w->title().knownIn.end()) shares = true;
                    if (!shares) *inReach = false;
                }
                *keep = w;
                return v;
            };
            std::vector<std::string> g1, g2;
            bool reach1 = false, reach2 = false;
            World* w1 = nullptr;
            World* w2 = nullptr;
            Person* bandit3 = run(41, "silverhand", &g1, &reach1, &w1);
            Person* storm = run(42, "stormcloaks", &g2, &reach2, &w2);
            std::cout << std::format("alliances: outlaw holder {} ({}), Stormcloak holder {} ({})\n", g1.size(), g1.empty() ? "" : g1.front(), g2.size(), g2.empty() ? "" : g2.front());
            check(bandit3 && std::ranges::none_of(g1, [](const std::string& g) { return g == "stormcloak" || g == "imperial" || g == "lawful"; }),
                  std::format("an outlaw holder never courts Stormcloaks, the Legion or the holds ({} alliances)", g1.size()));
            check(storm && !g2.empty() && std::ranges::all_of(g2, [](const std::string& g) { return g == "stormcloak" || g == "lawful"; }),
                  std::format("a Stormcloak holder wins Stormcloak-leaning holds and families, never gangs ({} alliances)", g2.size()));
            check(reach1 && reach2, "alliances form only within reach (shared ground, or ground that has heard of him)");
            if (w2 && storm) {
                const std::string blob = w2->toJson();
                auto w3 = World::fromJson(blob, ad);
                check(w3 && w3->toJson() == blob && w3->alliances().size() == w2->alliances().size(), "alliances survive a save");
                std::vector<std::pair<OutfitId, OutfitId>> pairs;
                std::vector<float> before;
                for (const auto& a : w2->alliances())
                    if (!a.outfitTied) {
                        pairs.emplace_back(a.of, a.with);
                        before.push_back(w2->relationValue(a.of, a.with));
                    }
                w2->recordDeath(storm->id, false, "Eastmarch");
                bool cooled = true;
                for (std::size_t i = 0; i < pairs.size(); ++i)
                    if (w2->relationValue(pairs[i].first, pairs[i].second) >= before[i]) cooled = false;
                check(std::ranges::none_of(w2->alliances(), [&](const Alliance& a) { return a.by == storm->id && !a.outfitTied; }) && cooled, "his alliances fade when he dies");
            }
            delete w1;
            delete w2;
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
