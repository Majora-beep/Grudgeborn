// Headless check of the simulation: no Skyrim, no SKSE.
//   build/Release/sim_test.exe [data folder] [days]
// Grows a world, plays a scripted player through a few weeks, round-trips the
// save, and checks invariants. Exit code != 0 on any failure.
#include "gb/backend.h"
#include "gb/calendar.h"
#include "gb/world.h"
#include "rules.h"
#include "gb/xray.h"

#include <algorithm>

#include <array>
#include <nlohmann/json.hpp>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <format>
#include <iostream>
#include <map>
#include <nlohmann/json.hpp>
#include <set>
#include <optional>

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
    // Everyone the sim sends to the player comes this way (world_travel.cpp): counted apart from spawnNear.
    int approaches = 0;
    std::vector<Approach> hows;
    void approach(const SpawnRequest& req, const Approach& how) override {
        ++approaches;
        pending.push_back(req);
        hows.push_back(how);
    }
    std::vector<std::string> logs;
    bool keepLogs = false;
    void log(const std::string& line) override {
        if (keepLogs) logs.push_back(line);
    }
    int gold = 0;
    void giveGold(int amount) override { gold += amount; }
    int xrays = 0;
    void xrayLogged(const std::string& text) override {
        ++xrays;
        if (xrays <= 2) std::cout << text;
    }
};

// ---- made-up skeletons for the X-ray (Skyrim's bone names, a Nord-sized man and an elk-sized beast) ----
using xray::Vec3;
struct SkelBuilder {
    xray::Skeleton s;
    int add(const char* name, int parent, Vec3 p) {
        s.bones.push_back({ name, parent, p });
        return static_cast<int>(s.bones.size()) - 1;
    }
};
// Facing +y, feet at the origin, ~128 units tall. Left is -x.
xray::Skeleton man() {
    SkelBuilder b;
    const int pelvis = b.add("NPC Pelvis [Pelv]", -1, { 0, 0, 68 });
    const int s0 = b.add("NPC Spine [Spn0]", pelvis, { 0, 0, 74 });
    const int s1 = b.add("NPC Spine1 [Spn1]", s0, { 0, 0, 84 });
    const int s2 = b.add("NPC Spine2 [Spn2]", s1, { 0, 0, 94 });
    const int neck = b.add("NPC Neck [Neck]", s2, { 0, 0, 105 });
    b.add("NPC Head [Head]", neck, { 0, 0, 115 });
    for (int side : { -1, 1 }) {
        const float x = static_cast<float>(side);
        const bool l = side < 0;
        const int clv = b.add(l ? "NPC L Clavicle [LClv]" : "NPC R Clavicle [RClv]", s2, { 3 * x, 0, 102 });
        const int uar = b.add(l ? "NPC L UpperArm [LUar]" : "NPC R UpperArm [RUar]", clv, { 12 * x, 0, 100 });
        const int lar = b.add(l ? "NPC L Forearm [LLar]" : "NPC R Forearm [RLar]", uar, { 13 * x, 0, 82 });
        const int hnd = b.add(l ? "NPC L Hand [LHnd]" : "NPC R Hand [RHnd]", lar, { 14 * x, 0, 66 });
        b.add(l ? "NPC L Finger10 [LF10]" : "NPC R Finger10 [RF10]", hnd, { 14 * x, 1, 62 });  // not body: ignored
        const int thg = b.add(l ? "NPC L Thigh [LThg]" : "NPC R Thigh [RThg]", pelvis, { 7 * x, 0, 64 });
        const int clf = b.add(l ? "NPC L Calf [LClf]" : "NPC R Calf [RClf]", thg, { 7 * x, 1, 35 });
        b.add(l ? "NPC L Foot [Lft ]" : "NPC R Foot [Rft ]", clf, { 7 * x, 0, 6 });
    }
    b.add("WEAPON", s2, { 20, 5, 70 });  // gear: ignored
    return b.s;
}
// Facing +y on all fours: spine along y at ~62 units, neck base to pelvis ~55 units.
xray::Skeleton beast() {
    SkelBuilder b;
    const int pelvis = b.add("Elk_Pelvis", -1, { 0, -30, 60 });
    const int s1 = b.add("Elk_Spine1", pelvis, { 0, -15, 62 });
    const int s2 = b.add("Elk_Spine2", s1, { 0, 0, 63 });
    const int s3 = b.add("Elk_Spine3", s2, { 0, 15, 64 });
    const int n1 = b.add("Elk_Neck1", s3, { 0, 25, 68 });
    const int n2 = b.add("Elk_Neck2", n1, { 0, 32, 80 });
    b.add("Elk_Head", n2, { 0, 38, 90 });
    b.add("Elk_Tail1", pelvis, { 0, -36, 62 });
    for (int side : { -1, 1 }) {
        const float x = 8.0f * static_cast<float>(side);
        const bool l = side < 0;
        const int f1 = b.add(l ? "Elk_LFrontLeg1" : "Elk_RFrontLeg1", s3, { x, 18, 50 });
        const int f2 = b.add(l ? "Elk_LFrontLeg2" : "Elk_RFrontLeg2", f1, { x, 18, 28 });
        b.add(l ? "Elk_LFrontLeg3" : "Elk_RFrontLeg3", f2, { x, 18, 4 });
        const int h1 = b.add(l ? "Elk_LBackLeg1" : "Elk_RBackLeg1", pelvis, { x, -28, 50 });
        const int h2 = b.add(l ? "Elk_LBackLeg2" : "Elk_RBackLeg2", h1, { x, -30, 28 });
        b.add(l ? "Elk_LBackLeg3" : "Elk_RBackLeg3", h2, { x, -30, 4 });
    }
    return b.s;
}
bool contains(const std::string& s, std::string_view part) { return s.find(part) != std::string::npos; }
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
        if (o.power() && o.races.empty()) continue;  // Princes and Divines have no mortal roster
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
    std::cout << std::format("game calls: {} notifications, {} spawns, {} approaches, {} renames\n", game.notifies, game.spawns, game.approaches, game.renames);
    check(game.approaches > 0, "a nemesis came looking for the player");
    check(game.spawns == 0, "nobody who came for the player was placed beside him (all travelled)");

    // ---- 3. save round trip ------------------------------------------------------------
    const std::string blob = sim->save();
    auto sim2 = makeNativeSimulation(game, data, settings);
    std::string err;
    check(sim2->load(blob, &err), "save loads: " + err);
    check(sim2->save() == blob, "save -> load -> save is identical");
    std::cout << std::format("save: {:.1f} KB\n", blob.size() / 1024.0);

    // ---- 3a. the Powers: Psijics, Princes, Divines ---------------------------------------
    if (std::ranges::any_of(data.outfits, [](const auto& d) { return d.outfit.key == "prince_molagbal"; })) {
        World pw(21, data);
        pw.genesis(start);
        bool allAsleep = true;
        for (const auto& o : pw.outfits()) allAsleep &= !o.power() || (!o.awake && o.favour == 0);
        check(allAsleep, "every Power sleeps at world start");
        check(pw.roster(pw.outfitByKey("prince_molagbal")->id).empty(), "a Prince has no mortal roster");
        const Outfit& ps = *pw.outfitByKey("psijics");
        const auto monks = pw.roster(ps.id);
        check(monks.size() == 4 && pw.person(ps.leader) && pw.person(ps.leader)->first == "Quaranir", "the Psijic Order is Quaranir and three monks");
        check(std::ranges::all_of(monks, [&](PersonId m) { return pw.person(m)->lastSeenHold == "Artaeum"; }), "the Psijic monks keep to Artaeum");

        pw.questStage("MQ104", 50);  // a stage no deed names
        check(!pw.outfitByKey("divine_akatosh")->awake, "a stage no deed names wakes nothing");
        pw.questStage("MG02", 50);
        check(pw.outfitByKey("psijics")->awake, "the Saarthal vision wakes the Psijic Order");
        pw.questStage("MG08", 200);
        check(pw.outfitByKey("psijics")->favour > 40, "taking back the Eye of Magnus earns the Psijics' favour");

        // Wrath reaches the followers: kill Eola and Namira's coven comes for you.
        pw.questStage("DA11", 250);
        const Outfit& namira = *pw.outfitByKey("prince_namira");
        check(namira.awake && namira.favour < -35, "killing Eola wakes Namira's wrath");
        check(pw.outfitByKey("namira")->playerHeat >= 15, "Namira's wrath heats her coven against you");
        pw.questStage("DA11", 250);
        check(pw.outfitByKey("prince_namira")->favour > -45, "a quest deed counts once");

        // Kill deeds: necromancers wake Arkay at ten; Stendarr needs fifteen but already remembers.
        const OutfitId necro = pw.outfitByKey("necromancers")->id;
        int killed = 0;
        for (int i = 0; i < 40 && killed < 10; ++i) {
            const auto r = pw.roster(necro);
            if (r.empty()) break;
            for (PersonId id : r)
                if (!pw.untouchable(*pw.person(id))) {
                    pw.recordDeath(id, true, "Falkreath");
                    ++killed;
                    break;
                }
        }
        check(killed == 10, "ten necromancers to kill");
        check(pw.outfitByKey("divine_arkay")->awake && pw.outfitByKey("divine_arkay")->favour > 5, "ten dead necromancers wake Arkay's favour");
        check(!pw.outfitByKey("divine_stendarr")->awake && pw.outfitByKey("divine_stendarr")->favour > 5, "Stendarr remembers before he wakes");
        check(pw.outfitByKey("prince_meridia")->favour > 5 && !pw.outfitByKey("prince_meridia")->awake, "Meridia's favour moves, but kills alone don't wake her");

        // Betrayal: the Black Star angers Azura.
        pw.questStage("DA01", 110);
        check(pw.outfitByKey("prince_azura")->awake && pw.outfitByKey("prince_azura")->favour < -40, "the Black Star earns Azura's wrath");

        const std::string powersBlob = pw.toJson();
        auto pw2 = World::fromJson(powersBlob, data);
        check(pw2 && pw2->toJson() == powersBlob && pw2->outfitByKey("divine_arkay")->awake, "the Powers' favour and sleep survive a save");

        pw.advanceTo(start + std::int64_t{ 200 } * 24);
        bool noPowerWars = true;
        for (const auto& war : pw.wars()) noPowerWars &= !pw.outfit(war.attacker)->power() && !pw.outfit(war.defender)->power();
        check(noPowerWars, "the Powers never go to war");
        check(pw.outfitByKey("psijics")->alive && pw.outfitByKey("prince_molagbal")->alive, "Powers don't die out for lack of men");
        // Interventions: a hundred days of fights. Awake Powers with strong feelings step in, rarely; sleeping ones never.
        std::map<std::string, std::vector<std::int64_t>> acted;
        std::vector<std::int64_t> anyActed;
        const std::int64_t t0 = pw.now();
        for (std::int64_t h = 1; h <= 100 * 24; ++h) {
            pw.advanceTo(t0 + h);
            PlayerContext fight{ "Falkreath", false, true, (h % 24) < 5, 0, 1.0f, true, false, true };
            PlayerContext hurt = fight;
            hurt.health = 0.1f;
            PlayerContext calm{ "Falkreath", false, false, (h % 24) < 5, 0, 1.0f, false, false, true };
            for (const PlayerContext& c : { fight, hurt, calm })
                if (auto iv = pw.pollIntervention(c, 1.0f)) {
                    acted[pw.outfit(iv->power)->key].push_back(pw.now());
                    anyActed.push_back(pw.now());
                }
        }
        bool gapsOk = true, onlyAwake = true;
        for (std::size_t i = 1; i < anyActed.size(); ++i) gapsOk &= anyActed[i] - anyActed[i - 1] >= 24;
        for (const auto& [key, times] : acted) {
            onlyAwake &= pw.outfitByKey(key)->awake;
            for (std::size_t i = 1; i < times.size(); ++i) gapsOk &= times[i] - times[i - 1] >= 7 * 24;
        }
        check(!anyActed.empty(), "awake Powers step in now and then");
        check(gapsOk, "interventions keep their cooldowns (a day for all, a week each)");
        check(onlyAwake, "sleeping Powers never step in");
        check(!acted.contains("prince_sheogorath"), "a Power you never met leaves you alone");
        std::cout << std::format("interventions in 100 days of constant fighting: {}", anyActed.size());
        for (const auto& [key, times] : acted) std::cout << std::format(" {}={}", key, times.size());
        std::cout << "\n";
        PlayerContext talking{ "Falkreath", false, true, false, 0, 0.1f, true, true, true };
        pw.advanceTo(pw.now() + 30 * 24);
        check(!pw.pollIntervention(talking, 1.0f), "no intervention in the middle of a conversation");

        // ---- mortals and their patrons ----
        int withPatron = 0, orcs = 0, orcsMalacath = 0;
        const OutfitId malacath = pw.outfitByKey("prince_malacath")->id, arkay = pw.outfitByKey("divine_arkay")->id,
                       sanguine = pw.outfitByKey("prince_sanguine")->id;
        for (const auto& [id, p] : pw.people()) {
            withPatron += p.patron != kNoOutfit;
            if (p.race == Race::Orsimer) {
                ++orcs;
                orcsMalacath += p.patron == malacath;
            }
        }
        check(withPatron > static_cast<int>(pw.people().size()) / 12 && withPatron < static_cast<int>(pw.people().size()) / 3,
              "some mortals have a patron Power, most don't");
        check(orcs == 0 || orcsMalacath * 2 > orcs, "most Orcs are Malacath's");
        std::cout << std::format("patrons: {} of {} people; {} of {} Orcs with Malacath\n", withPatron, pw.people().size(), orcsMalacath, orcs);

        PersonId drunkard = kNoPerson, devout = kNoPerson;
        for (const auto& [id, p] : pw.people()) {
            if (!p.alive || pw.untouchable(p)) continue;
            if (drunkard == kNoPerson) drunkard = id;
            else if (devout == kNoPerson) { devout = id; break; }
        }
        Person& sot = *pw.person(drunkard);
        sot.patron = sanguine;
        sot.patronFavour = 10;
        for (int i = 0; i < 5; ++i) pw.log(EventKind::Drunk, "A test drinker drank a tavern dry.", { drunkard });
        check(sot.patronFavour >= 35, "drinking wins Sanguine's favour");

        Person& saint = *pw.person(devout);
        saint.patron = arkay;  // awake (the necromancers above)
        saint.patronFavour = 100;
        int saved = 0;
        for (int i = 0; i < 40; ++i) {
            saint.patronFavour = 100;
            saved += pw.patronSaves(saint);
        }
        check(saved > 0 && saved < 40, "Arkay sometimes turns his favourite's death away");
        int rescues = 0;
        for (int i = 0; i < 40; ++i) rescues += !pw.aidFor(devout).rescue.empty();
        check(rescues > 0, "a favoured mortal's patron may rescue him in a fight with you");
        sot.patronFavour = 100;
        check(pw.aidFor(drunkard).rescue.empty() && pw.aidFor(drunkard).blessing.empty(), "a sleeping patron does nothing for its favourite");
        const float arkayBefore = pw.outfit(arkay)->favour;
        saint.patronFavour = 80;
        pw.recordDeath(devout, true, "Falkreath");
        check(pw.outfit(arkay)->favour < arkayBefore, "killing a Power's favourite costs you its favour");

        // ---- effect pools: Sheogorath's whims ----
        {
            Outfit& sheo = *pw.outfitByKey("prince_sheogorath");
            std::set<std::string> good, bad;
            for (int i = 0; i < 200; ++i) {
                if (const PoolEffect* fx = pw.drawPool(sheo, "good")) good.insert(fx->action);
                if (const PoolEffect* fx = pw.drawPool(sheo, "bad")) bad.insert(fx->action);
            }
            bool overlap = false;
            for (const auto& a : good) overlap |= bad.contains(a);
            check(good.size() >= 6 && bad.size() >= 6 && !overlap, std::format("Sheogorath draws at random from separate good ({}) and bad ({}) pools", good.size(), bad.size()));
            const OutfitId hm = pw.outfitByKey("prince_hermaeusmora")->id;
            bool forgets = false;
            for (const auto& c : pw.outfit(hm)->curses) forgets |= c.action == "forget:5";
            check(forgets, "Hermaeus Mora can take what you were learning in five skills");
        }

        // ---- Nocturnal: locks and loot ----
        {
            Outfit& noct = *pw.outfitByKey("prince_nocturnal");
            using W = PowerIntervention::When;
            auto rolls = [&](W when, float favour) {
                std::map<std::string, int> seen;
                for (int i = 0; i < 400; ++i) {
                    noct.awake = true;
                    noct.favour = favour;
                    noct.lastIntervention = -100000;
                    pw.resetInterventionCooldown();
                    if (auto iv = pw.interventionOn(when, "Riften"); iv && iv->power == noct.id) ++seen[iv->action];
                }
                return seen;
            };
            const auto pick = rolls(W::Lockpick, 60), open = rolls(W::Open, 60), relock = rolls(W::Unlocked, -60), unloot = rolls(W::Looted, -60);
            check(pick.contains("unlock") && !rolls(W::Lockpick, -60).contains("unlock"), "Nocturnal may open a lock for her favourite, never for her enemy");
            check(!open.empty() && relock.contains("relock") && unloot.contains("unloot"), "Nocturnal adds loot when pleased, relocks and takes it back when angry");
            check(!rolls(W::Unlocked, 60).contains("relock"), "a pleased Nocturnal never relocks");
            std::cout << std::format("nocturnal: unlock {} / 400, extra loot {} / 400, relock {} / 400, take back {} / 400\n", pick.contains("unlock") ? pick.at("unlock") : 0,
                                     [&] { int n = 0; for (auto& [k, v] : open) n += v; return n; }(), relock.contains("relock") ? relock.at("relock") : 0,
                                     unloot.contains("unloot") ? unloot.at("unloot") : 0);
            noct.favour = 0;
            noct.awake = false;
        }

        // ---- Meridia, Mara, Hermaeus Mora ----
        {
            using W = PowerIntervention::When;
            Outfit& meridia = *pw.outfitByKey("prince_meridia");
            meridia.awake = true;
            meridia.favour = 80;
            int ash = 0, ashWithoutUndead = 0;
            for (int i = 0; i < 300; ++i) {
                meridia.lastIntervention = -100000;
                pw.resetInterventionCooldown();
                PlayerContext calm{ "Falkreath", false, false, false, 0, 1.0f, false, false, true, false };
                pw.pollIntervention(calm, 0.01f);  // out of the fight: resets the edges
                PlayerContext fight{ "Falkreath", false, false, false, 0, 1.0f, true, false, true, false };
                if (auto iv = pw.pollIntervention(fight, 0.01f); iv && iv->action == "ash:2500") ++ashWithoutUndead;
                PlayerContext undead{ "Falkreath", false, false, false, 0, 1.0f, true, false, true, true };
                if (auto iv = pw.pollIntervention(undead, 0.01f); iv && iv->action == "ash:2500") ++ash;
            }
            check(ash > 50 && ashWithoutUndead == 0, std::format("Meridia burns the undead to ash only when they join your fight ({} / 300)", ash));
            meridia.awake = false;
            meridia.favour = 0;

            Outfit& mara = *pw.outfitByKey("divine_mara");
            mara.awake = true;
            mara.favour = 40;
            int romance = 0;
            for (int i = 0; i < 200; ++i) {
                mara.lastIntervention = -100000;
                pw.resetInterventionCooldown();
                if (auto iv = pw.interventionOn(W::Courting, "Whiterun"); iv && iv->action == "romance") ++romance;
            }
            check(romance > 50, std::format("Mara helps you court someone you could marry ({} / 200)", romance));
            mara.awake = false;
            mara.favour = 0;

            const Outfit& hm = *pw.outfitByKey("prince_hermaeusmora");
            bool learn = false, forget = false;
            for (const auto& iv : hm.interventions) {
                learn |= iv.action == "learn:5" && iv.mood == 50;
                forget |= iv.action == "forget:5" && iv.mood == -50;
            }
            check(learn && forget, "Hermaeus Mora gives skill progress when pleased and takes it when angry");
        }

        // ---- a favoured nemesis calls on his patron ----
        pw.questStage("DA05", 100);  // the player helped Hircine: favour 40
        const OutfitId hircine = pw.outfitByKey("prince_hircine")->id;
        PersonId hunterId = kNoPerson;
        for (const auto& [id, p] : pw.people())
            if (p.alive && p.active() && !pw.untouchable(p) && p.civilized() && id != drunkard && (!pw.outfit(p.outfit) || !pw.outfit(p.outfit)->power())) {
                hunterId = id;
                break;
            }
        Person& hunter = *pw.person(hunterId);
        hunter.nemesis = true;
        hunter.hate = Hate::Murderous;
        hunter.grudge = 200;
        hunter.patron = hircine;
        hunter.patronFavour = 90;
        auto cursed = pw.invokePatron(hunter);
        static const std::set<std::string> hunts{ "spawn:LCharWerewolf:1", "spawn:DLC2EncWerebear:1", "spawn:LCharWolf:5", "spawn:EncBearSnow:2" };
        check(cursed && hunts.contains(cursed->action), "a nemesis Hircine favours more than you sets a hunt on you (werewolf, werebear, wolves or bears)");
        check(!pw.chronicle().empty() && pw.chronicle().back().text.find(hunter.displayName() + " used their favour with Hircine") != std::string::npos,
              "the chronicle says who sent it");
        std::cout << "  invocation: " << pw.chronicle().back().text << "\n";
        check(hunter.patronFavour < 90, "calling in a favour spends it");

        pw.outfit(hircine)->favour = 100;  // now Hircine likes the player better
        hunter.patronFavour = 90;
        const bool wasAlive = hunter.alive;
        auto backfired = pw.invokePatron(hunter);
        check(!backfired, "when Hircine favours you more, nothing reaches you");
        check(pw.chronicle().back().text.find("instead") != std::string::npos,
              "the backfire is chronicled");
        check(wasAlive && (!hunter.alive || hunter.crippled || hunter.patronFavour <= 40), "the backfire costs the nemesis dearly");
        std::cout << "  invocation: " << pw.chronicle().back().text << "\n";

        // Through the poll: extremely rare, with cooldowns.
        if (hunter.alive) {
            pw.outfit(hircine)->favour = 0;
            int calls = 0;
            const std::int64_t t1 = pw.now();
            std::int64_t lastCall = -100000;
            bool spaced = true;
            for (std::int64_t h = 1; h <= 365 * 24; ++h) {
                pw.advanceTo(t1 + h);
                hunter.patronFavour = 95;  // keep him eligible
                hunter.nemesis = true;
                hunter.hate = Hate::Murderous;
                PlayerContext road{ "Falkreath", false, false, false, 0, 1.0f, false, false, true };
                const std::size_t before = pw.chronicle().size();
                pw.pollInvocation(road, 1.0f);
                if (pw.chronicle().size() > before && pw.chronicle().back().text.find(hunter.displayName()) != std::string::npos) {
                    ++calls;
                    spaced &= pw.now() - lastCall >= 45 * 24;
                    lastCall = pw.now();
                }
            }
            check(calls >= 1 && calls <= 9 && spaced, std::format("a favoured nemesis calls on his patron rarely ({} times in a year)", calls));
        }

        int omens = 0;
        for (const auto& e : pw.chronicle()) omens += e.kind == EventKind::Omen;
        std::cout << std::format("powers: {} omen entries after 200 days (wakings and deeds included)\n", omens);
        std::set<std::string> shown;
        for (const auto& e : pw.chronicle())
            if (e.kind == EventKind::Omen && shown.insert(e.text).second) std::cout << "  omen: " << e.text << "\n";
    }

    // ---- 3c. letters and the courier -----------------------------------------------
    {
        World w(23, data);
        w.genesis(start);
        w.setPlayerName("Hadvar's friend");
        // Test subjects: living members of outfits, met by the player, placed in the Rift.
        std::vector<PersonId> pool;
        for (const auto& [id, p] : w.people())
            if (p.active() && p.civilized() && p.outfit != kNoOutfit && !w.untouchable(p)) pool.push_back(id);
        std::ranges::sort(pool);
        std::size_t next = 0;
        auto subject = [&](Temper t, float grudgeOverBreak) -> Person& {
            Person& p = *w.person(pool.at(next++));
            p.temper = t;
            p.metPlayer = true;
            p.lastSeenHold = "Rift";
            p.memories.push_back({ w.now(), "Robbery", 2.0f });
            const float brk = t == Temper::Hothead ? 40.0f : t == Temper::Proud ? 50.0f : t == Temper::Cold ? 70.0f : t == Temper::Coward ? 90.0f : t == Temper::Greedy ? 60.0f : t == Temper::Loyal ? 55.0f : 80.0f;
            p.grudge = std::max(0.0f, brk + grudgeOverBreak);
            p.nemesis = p.grudge >= brk;
            p.hate = !p.nemesis ? Hate::None : grudgeOverBreak < 25 ? Hate::Resentful : grudgeOverBreak < 60 ? Hate::Vengeful : Hate::Murderous;
            return p;
        };
        auto settle = [&](int days) {
            for (int d = 0; d < days; ++d) w.advanceTo(w.now() + kHoursPerDay);
        };
        auto outcomeOf = [&](LetterId id) { const Letter* l = w.letter(id); return l ? l->outcome : LetterOutcome::None; };

        // The road takes time: not there an hour early, there on the hour.
        Person& far = subject(Temper::Drifter, -100);
        const auto sent = w.sendLetter(LetterKind::Note, far.id, 0, "Whiterun");
        check(sent.ok, "a letter can be sent to someone met");
        check(sent.arrives - w.now() == w.courierHours("Whiterun", "Rift") && sent.arrives - w.now() > 24, "Whiterun to the Rift takes more than a day by courier");
        check(!w.sendLetter(LetterKind::Threat, far.id, 100, "Whiterun").ok, "a threat carries no gold");
        w.advanceTo(sent.arrives - 1);
        check(!w.letter(sent.id)->arrived, "a letter isn't there before the courier is");
        w.advanceTo(sent.arrives);
        check(w.letter(sent.id)->arrived, "a letter arrives when the courier does");
        settle(8);
        auto mail = w.collectMail();
        check(!mail.letters.empty(), "an answer comes back by courier");

        // Peace offers by temper. Cowards take an apology with gold; the proud send money back insulted.
        int accepted = 0, refunded = 0, proudInsults = 0;
        std::vector<std::pair<LetterId, PersonId>> cowards, prouds;
        for (int i = 0; i < 8; ++i) {
            Person& c = subject(Temper::Coward, 5);
            cowards.push_back({ w.sendLetter(LetterKind::Peace, c.id, 500, "Rift").id, c.id });
            Person& pr = subject(Temper::Proud, 5);
            prouds.push_back({ w.sendLetter(LetterKind::Peace, pr.id, 200, "Rift").id, pr.id });
        }
        std::map<PersonId, float> grudgeBefore;
        for (auto [l, id] : cowards) grudgeBefore[id] = w.person(id)->grudge;
        settle(6);
        mail = w.collectMail();
        for (auto [l, id] : cowards) {
            accepted += outcomeOf(l) == LetterOutcome::Accepted;
            if (outcomeOf(l) == LetterOutcome::Accepted) check(w.person(id)->grudge < grudgeBefore[id], "an accepted peace offer buys the grudge down");
        }
        for (auto [l, id] : prouds) proudInsults += outcomeOf(l) == LetterOutcome::Insulted;
        refunded = mail.gold;
        check(accepted >= 6, std::format("cowards accept a peace offer with gold ({} of 8)", accepted));
        check(proudInsults == 8, std::format("the proud are insulted by money ({} of 8)", proudInsults));
        check(refunded >= 8 * 200, std::format("refused gold comes back by courier ({} septims)", refunded));

        // A Murderous nemesis never just accepts; any gold comes back.
        Person& killer = subject(Temper::Cold, 80);
        const auto mo = w.sendLetter(LetterKind::Peace, killer.id, 300, "Rift");
        settle(6);
        mail = w.collectMail();
        check(outcomeOf(mo.id) == LetterOutcome::Refused || outcomeOf(mo.id) == LetterOutcome::Meeting, "a Murderous nemesis refuses peace (or names a place)");
        check(mail.gold == 300, "his gold comes back too");

        // Threats: cowards back off, hotheads get angrier.
        int backed = 0, angered = 0;
        std::vector<std::pair<LetterId, PersonId>> tc, th;
        for (int i = 0; i < 24; ++i) {
            Person& c = subject(Temper::Coward, 10);
            tc.push_back({ w.sendLetter(LetterKind::Threat, c.id, 0, "Rift").id, c.id });
            Person& hh = subject(Temper::Hothead, 10);
            th.push_back({ w.sendLetter(LetterKind::Threat, hh.id, 0, "Rift").id, hh.id });
        }
        std::map<PersonId, float> before;
        for (auto [l, id] : th) before[id] = w.person(id)->grudge;
        settle(6);
        w.collectMail();
        for (auto [l, id] : tc) backed += outcomeOf(l) == LetterOutcome::BackedOff || outcomeOf(l) == LetterOutcome::QuitLife;
        for (auto [l, id] : th) {
            const bool a = outcomeOf(l) == LetterOutcome::Angered;
            angered += a;
            if (a) check(w.person(id)->grudge > before[id], "an angered hothead's grudge grows");
        }
        check(backed >= 12, std::format("a threat makes most cowards back off ({} of 24)", backed));
        check(angered >= 15, std::format("a threat makes most hotheads angrier ({} of 24)", angered));

        // Pen pals write their news, taken from the chronicle.
        Person& pal = w.meetStranger(Race::Nord, false, kNoOutfit, "Whiterun", 0xFF00AA01, 0);
        pal.bonds.clear();
        pal.temper = Temper::Loyal;
        pal.traits.warmth = 1.0f;
        pal.metPlayer = true;
        pal.grudge = 0;
        pal.lastSeenHold = "Whiterun";
        w.sendLetter(LetterKind::Note, pal.id, 0, "Whiterun");
        settle(4);
        w.sendLetter(LetterKind::Note, pal.id, 0, "Whiterun");
        settle(4);
        w.collectMail();
        check(w.penPal(pal.id), "two warm letters make a pen pal");
        w.log(EventKind::Marriage, std::format("{} was married at the Temple of Mara in Whiterun.", pal.displayName()), { pal.id }, kNoOutfit, kNoOutfit, "Whiterun");
        bool gotNews = false, newsFromChronicle = false;
        for (int d = 0; d < 400 && !gotNews; ++d) {
            settle(1);
            if (d % 60 == 59) w.sendLetter(LetterKind::Note, pal.id, 0, "Whiterun");  // keep writing, as a friend would
            for (LetterId id : w.collectMail().letters) {
                const Letter* l = w.letter(id);
                if (l && l->kind == LetterKind::News && l->person == pal.id) {
                    gotNews = true;
                    newsFromChronicle = l->body.find("married") != std::string::npos;
                    const auto a0 = l->body.find("\n\n") + 2;
                    std::cout << "pen pal news: " << l->body.substr(a0, l->body.find("\n\n", a0) - a0) << "\n";
                }
            }
        }
        if (!gotNews) {
            int news = 0, fromPal = 0;
            for (const auto& l : w.letters()) { news += l.kind == LetterKind::News; fromPal += l.person == pal.id; }
            std::cout << std::format("  debug: penPal {} alive {} quit {} news letters {} letters from/to pal {}\n", w.penPal(pal.id), pal.alive, pal.quit, news, fromPal);
        }
        check(gotNews, "a pen pal writes with news");
        check(newsFromChronicle, "the news is his own, from the chronicle");

        // Saves: letters round-trip, and a save from before letters still loads.
        const std::string withLetters = w.toJson();
        auto back = World::fromJson(withLetters, data);
        check(back && back->toJson() == withLetters && back->letters().size() == w.letters().size(), "letters survive a save");
        auto j = nlohmann::json::parse(withLetters);
        j.erase("letters");
        std::unique_ptr<World> old;
        try {
            old = World::fromJson(j.dump(), data);
        } catch (...) {
        }
        check(old && old->letters().empty(), "a save from before letters loads");
        std::cout << std::format("letters: {} in the archive, sample reply:\n", w.letters().size());
        for (const auto& l : w.letters())
            if (l.kind == LetterKind::Reply && l.person != kNoPerson && l.body.size() > 80) {
                std::cout << l.body << "\n";
                break;
            }
    }

    // ---- 3c. camps, treasuries, supplies, caravans -------------------------------------
    {
        World c(21, data);
        c.genesis(start);
        // Every camp resolved to a real Location; every outfit with camps keeps one treasury and one supply cache.
        for (const auto& camp : c.camps()) check(!camp.location.empty() && !camp.form.empty(), std::format("{} has a Location", camp.name));
        for (const auto& o : c.outfits()) {
            int own = 0, tr = 0, su = 0;
            for (const auto& camp : c.camps()) {
                own += camp.holder == o.id;
                tr += camp.holder == o.id && camp.treasury;
                su += camp.holder == o.id && camp.supplies;
            }
            if (own) check(tr == 1 && su == 1, std::format("{} keeps one treasury and one supply cache ({} / {})", o.key, tr, su));
        }
        const OutfitId fw = c.outfitByKey("forsworn")->id;
        check(c.outlaw(fw) && !c.outlaw(c.outfitByKey("legion")->id), "the Forsworn are outlaws, the Legion are not");
        // The Falmer keep to the dark: they hold only hives and Dwemer ruins, and no one else holds a hive.
        const OutfitId fal = c.outfitByKey("falmer") ? c.outfitByKey("falmer")->id : kNoOutfit;
        auto keptToTheDark = [](const World& w, const char* when) {
            for (const auto& camp : w.camps()) {
                if (camp.holder != kNoOutfit && !w.canHold(camp.holder, camp))
                    check(false, std::format("{}: {} holds {} ({})", when, w.outfit(camp.holder)->key, camp.name, camp.dark.empty() ? "the surface" : camp.dark));
            }
        };
        check(fal != kNoOutfit && c.dweller(fal) && !c.dweller(fw), "the Falmer dwell in the dark, the Forsworn do not");
        keptToTheDark(c, "after six years");
        int falmerCamps = 0;
        for (std::size_t i = 0; i < c.camps().size() && i < c.data().campHolders.size(); ++i) {
            if (c.data().campHolders[i] != "falmer") continue;
            ++falmerCamps;
            check(!c.camps()[i].dark.empty(), std::format("the Falmer camp {} is under the earth", c.camps()[i].name));
        }
        check(falmerCamps >= 3, "the Falmer have hives to hold");
        // Places a questline seals stay closed until that quest is done (the plugin asks the game; defeat must too).
        for (const char* sealed : { "Blackreach", "Castle Volkihar", "Thalmor Embassy", "Temple of Miraak" }) {
            const int si = c.campIndex(sealed);
            if (si < 0) continue;  // a DLC not loaded
            const Camp& sc = c.camps()[static_cast<std::size_t>(si)];
            check(!sc.gateQuest.empty() && !sc.gateForm.empty() && sc.gateStage > 0, std::format("{} is sealed until its quest is done", sealed));
        }
        check(c.camps()[static_cast<std::size_t>(c.campIndex("Blackreach"))].gateQuest == "MQ205", "Blackreach waits for Elder Knowledge");
        check(c.camps()[static_cast<std::size_t>(c.campIndex("Druadach Redoubt"))].gateQuest.empty(), "an ordinary camp is never sealed");
        if (auto h = World::fromJson(c.toJson(), data)) {  // a copy, so the checks below run on the same world
            const int br = h->campIndex("Blackreach");
            check(br >= 0 && h->camps()[static_cast<std::size_t>(br)].dark == "hive", "Blackreach is a Falmer hive");
            if (br >= 0) {
                h->camps()[static_cast<std::size_t>(br)].holder = fal;
                h->campCleared(br, true);
                const std::int64_t tb = h->now();
                for (int d = 1; d <= 40 && h->camps()[static_cast<std::size_t>(br)].holder == kNoOutfit; ++d) h->advanceTo(tb + d * 24);
                check(h->camps()[static_cast<std::size_t>(br)].holder == fal, "only the Falmer move back into a cleared hive");
                keptToTheDark(*h, "forty days on");
            }
        }

        // Clearing: the camp empties, stays empty for days, then the old owner or a rival moves in.
        const int red = c.campIndex("Druadach Redoubt");
        check(red >= 0, "Druadach Redoubt is a camp");
        c.camps()[static_cast<std::size_t>(red)].holder = fw;
        const float heat0 = c.outfit(fw)->playerHeat;
        c.campCleared(red, true);
        check(c.camps()[static_cast<std::size_t>(red)].holder == kNoOutfit, "a cleared camp is empty");
        check(c.outfit(fw)->playerHeat > heat0, "clearing a camp makes its outfit notice the player");
        check(c.treasuryCamp(fw) != red && c.suppliesCamp(fw) != red, "a cleared camp keeps no treasury or supplies");
        const std::int64_t t0 = c.now();
        c.advanceTo(t0 + 2 * 24);
        check(c.camps()[static_cast<std::size_t>(red)].holder == kNoOutfit, "still empty two days later");
        for (int d = 3; d <= 40 && c.camps()[static_cast<std::size_t>(red)].holder == kNoOutfit; ++d) c.advanceTo(t0 + d * 24);
        const OutfitId newHolder = c.camps()[static_cast<std::size_t>(red)].holder;
        check(newHolder != kNoOutfit, "someone moves into the empty camp within weeks");
        check(newHolder == kNoOutfit || newHolder == fw || (c.outlaw(newHolder) && c.relationValue(newHolder, fw) < 0),
              "the old owner or an outlaw rival moves in");
        keptToTheDark(c, "after the clearing");
        std::cout << std::format("camps: Druadach Redoubt cleared, then held by {} after {} days\n",
                                 newHolder != kNoOutfit ? c.outfit(newHolder)->name : "(nobody)", (c.now() - t0) / 24);
        // The game's respawn fills a cleared camp at once.
        const int lost = c.campIndex("Lost Valley Redoubt");
        c.campCleared(lost, true);
        c.campReset(lost);
        check(c.camps()[static_cast<std::size_t>(lost)].holder != kNoOutfit, "the game's respawn puts a holder back in a cleared camp");

        // Treasury: robbing it drains money and moves it; officers who knew fall under suspicion. Pick an outlaw outfit
        // holding two camps or more (six years of history moved camps around).
        OutfitId rich = kNoOutfit;
        for (const auto& o : c.outfits()) {
            int own = 0;
            for (const auto& camp : c.camps()) own += camp.holder == o.id;
            if (o.present() && c.outlaw(o.id) && own >= 2 && c.roster(o.id).size() > 4) { rich = o.id; break; }
        }
        check(rich != kNoOutfit, "an outlaw outfit holds two camps");
        if (rich == kNoOutfit) rich = fw;
        Outfit& f = *c.outfit(rich);
        f.money = 2000;
        int tc = c.treasuryCamp(rich);
        check(tc >= 0, std::format("{} keep a treasury at a camp", f.name));
        if (tc < 0) tc = 0;
        const std::vector<PersonId> knew = c.camps()[static_cast<std::size_t>(tc)].knowers;
        check(!knew.empty() && knew.size() < c.roster(rich).size(), std::format("only some of {} know where the treasury is", f.name));
        const int coin = c.treasuryCoin(rich);
        c.treasuryStocked(tc, coin, 0xFF001234);
        const float heat1 = f.playerHeat;
        const int drained = c.robTreasury(tc, coin);
        check(drained > 0 && f.money == 2000 - drained, std::format("robbing the strongbox drains their money ({} coin, {} drained)", coin, drained));
        check(c.treasuryCamp(rich) >= 0 && c.treasuryCamp(rich) != tc, "the treasury moves to another camp");
        std::cout << std::format("treasury: robbed {} at {} ({} septims), moved to {}\n", f.name, c.camps()[static_cast<std::size_t>(tc)].name, coin,
                                 c.treasuryCamp(rich) >= 0 ? c.camps()[static_cast<std::size_t>(c.treasuryCamp(rich))].name : "(none)");
        check(f.playerHeat >= heat1 + 20, "their notoriety jumps after the robbery");
        bool suspected = false;
        for (PersonId id : knew) suspected |= id != f.leader && c.suspicion(id) > 0;
        check(suspected, "the officers who knew fall under suspicion");

        // Supplies: burning the cache stops a war start. Two outfits with supply camps on shared ground, free to fight.
        OutfitId fa = kNoOutfit, leg = kNoOutfit;
        for (const auto& a : c.outfits()) {
            for (const auto& b : c.outfits()) {
                if (fa != kNoOutfit) break;
                if (a.id >= b.id || !a.present() || !b.present() || c.suppliesCamp(a.id) < 0 || c.suppliesCamp(b.id) < 0) continue;
                if (a.kind == OutfitKind::Brood || a.kind == OutfitKind::Horde || b.kind == OutfitKind::Brood || b.kind == OutfitKind::Horde) continue;
                if (!a.storyWar.empty() && a.storyWar == b.storyWar) continue;
                if (std::ranges::none_of(a.holds, [&](const std::string& h) { return std::ranges::find(b.holds, h) != b.holds.end(); })) continue;
                fa = a.id;
                leg = b.id;
            }
        }
        check(fa != kNoOutfit, "two outfits with supply camps share ground");
        if (fa == kNoOutfit) { fa = fw; leg = c.outfitByKey("legion")->id; }
        std::cout << std::format("supplies: burning the caches of {} and {}\n", c.outfit(fa)->name, c.outfit(leg)->name);
        for (OutfitId id : { fa, leg }) {
            Outfit& o = *c.outfit(id);
            o.supplies = 80;
            o.agenda = Agenda::Expand;
            const int sc = c.suppliesCamp(id);
            check(sc >= 0, std::format("{} keep supplies at a camp", o.key));
            c.destroySupplies(sc, 1.0f);
            check(o.supplies < 25 && c.suppliesBurned(id), std::format("{} lose their supplies", o.key));
        }
        Relation& rel = c.relation(fa, leg);
        rel.value = -95;
        rel.grievance = 80;
        rel.truceUntil = 0;
        if (War* w = c.warBetween(fa, leg)) w->ended = c.now();
        const std::size_t warsBefore = c.wars().size();
        c.advanceTo(c.now() + 5 * 24);
        bool warStarted = false;
        for (std::size_t i = warsBefore; i < c.wars().size(); ++i) {
            const War& w = c.wars()[i];
            warStarted |= (w.attacker == fa || w.attacker == leg) && (w.defender == fa || w.defender == leg);
        }
        check(!warStarted, "an outfit with burned supplies starts no war");
        check(c.outfit(fa)->supplies <= 20 && c.outfit(leg)->supplies <= 20, "burned supplies can't be restocked for days");

        // Caravans: supplies go by road to the supply camp.
        World k(22, data);
        k.genesis(start);
        for (const auto& o : k.outfits()) {
            Outfit* m = k.outfit(o.id);
            m->supplies = std::min(m->supplies, 40);
            m->money = std::max(m->money, 600);
        }
        k.advanceTo(start + 6 * 24);
        int arrived = 0, raided = 0, underway = 0;
        for (const auto& cv : k.caravans()) {
            arrived += cv.state == Caravan::State::Arrived;
            raided += cv.state == Caravan::State::Raided;
            underway += cv.state == Caravan::State::Underway;
        }
        check(arrived > 0, "supply caravans reach their camps");
        std::cout << std::format("caravans: {} arrived, {} raided by rivals, {} on the road after 6 days\n", arrived, raided, underway);
        // Through the seam: a caravan on the road where the player rides becomes an encounter with riders.
        FakeGame cg;
        auto cs = makeNativeSimulation(cg, data, settings);
        cs->newWorld(23, start);
        std::optional<CaravanEncounter> enc;
        for (int h = 1; h <= 24 * 10 && !enc; ++h) {
            cs->advanceTo(start + h);
            for (const auto& hold : data.holds) {
                PlayerState st;
                st.hold = hold;
                if ((enc = cs->pollCaravan(st))) break;
            }
        }
        check(enc.has_value() && !enc->riders.empty(), "a supply caravan can be met on the road, with riders");
        if (enc) {
            std::cout << std::format("caravan met: {} from {} to {}, {} riders\n", enc->outfitKey, enc->from, enc->to, enc->riders.size());
            CampEvent raid{ CampEvent::Kind::CaravanRaided };
            raid.caravan = enc->caravan;
            cs->campEvent(raid);
        }
        // The plugin's view of the camps.
        const auto views = cs->camps();
        check(views.size() == data.camps.size(), "the game sees every camp");
        check(std::ranges::any_of(views, [](const CampView& v) { return v.name == "Blackreach" && v.gateForm == "Skyrim.esm:02D516" && v.gateStage == 100; }),
              "the game is told Blackreach waits for Elder Knowledge");
        check(std::ranges::any_of(views, [](const CampView& v) { return v.treasury && v.treasuryCoin > 0 && !v.strongbox.empty(); }),
              "some treasury sits in a camp with a known strongbox");

        keptToTheDark(c, "after the treasury, supplies and caravans");
        // Save round trip with camp state, caravans, suspects and burned supplies.
        const std::string campBlob = c.toJson();
        auto c2 = World::fromJson(campBlob, data);
        check(c2 && c2->toJson() == campBlob, "camp state survives a save");
        const std::string simBlob = cs->save();
        auto cs2 = makeNativeSimulation(cg, data, settings);
        check(cs2->load(simBlob, &err) && cs2->save() == simBlob, "caravans survive a save");

        // An old save: no camp fields, no hideouts, and none of the resolver's proposed camps.
        nlohmann::json old = nlohmann::json::parse(campBlob);
        old.erase("hideouts");
        nlohmann::json oldCamps = nlohmann::json::array();
        for (const auto& cj : old["camps"]) {
            const int ci = c.campIndex(cj["name"].get<std::string>());
            if (ci >= 0 && c.camps()[static_cast<std::size_t>(ci)].proposed) continue;
            // A save from before the Falmer kept to the dark: they had won a Forsworn redoubt in the open.
            const nlohmann::json holder = cj["name"] == "Druadach Redoubt" ? nlohmann::json(fal) : cj["holder"];
            oldCamps.push_back({ { "name", cj["name"] }, { "holder", holder }, { "cleared", 0 }, { "treasury", cj["treasury"] }, { "supplies", cj["supplies"] } });
        }
        old["camps"] = oldCamps;
        std::unique_ptr<World> o2;
        try {
            o2 = World::fromJson(old.dump(), data);
        } catch (const std::exception& e) {
            std::cout << "old save: " << e.what() << "\n";
        }
        check(o2 != nullptr, "an old save without camp state loads");
        if (o2) {
            int proposedHeld = 0, proposed = 0;
            for (const auto& camp : o2->camps()) {
                proposed += camp.proposed;
                proposedHeld += camp.proposed && camp.holder != kNoOutfit;
            }
            check(proposed > 0 && proposedHeld == proposed, "camps added since an old save get their holders from the data");
            bool duties = true;
            for (const auto& o : o2->outfits()) {
                int own = 0, tr = 0;
                for (const auto& camp : o2->camps()) {
                    own += camp.holder == o.id;
                    tr += camp.holder == o.id && camp.treasury;
                }
                duties &= own == 0 || tr == 1;
            }
            check(duties, "an old save's outfits keep their treasuries");
            keptToTheDark(*o2, "an old save");
            check(o2->camps()[static_cast<std::size_t>(o2->campIndex("Druadach Redoubt"))].holder != fal, "an old save's Falmer leave a camp in the open");
            o2->advanceTo(o2->now() + 3 * 24);
        }
    }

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
            fsim->advanceTo(start + h);  // he has to travel there: time must pass
            fsim->tickPlayer(st, 1.0f);
            for (const auto& s : fgame.pending) came |= s.targetRef == 0x000A2C94;
        }
        check(came, "followers: a follower's nemesis comes for the follower (spawn targets Lydia)");
    }

    // ---- 3e. travelling to the player: journeys, mounts, changing course -------------------
    {
        World tw(31, data);
        tw.genesis(start);
        // Road times on the couriers' map.
        const float same = tw.travelHours("Whiterun", "Whiterun", false), near = tw.travelHours("Whiterun", "Falkreath", false);
        const float far = tw.travelHours("Haafingar", "Rift", false), farRide = tw.travelHours("Haafingar", "Rift", true);
        std::cout << std::format("travel: same hold {:.1f} h, Whiterun-Falkreath {:.1f} h, Haafingar-Rift {:.1f} h on foot / {:.1f} h mounted\n", same, near, far, farRide);
        check(same > 0 && same < near && near < far, "travel: the road is longer the farther he comes from");
        check(farRide < far * 0.6f && farRide > far * 0.4f, "travel: a rider is about twice as fast");
        check(tw.travelHours("Eastmarch", "Solstheim", true) > tw.travelHours("Eastmarch", "Winterhold", true) + 25, "travel: Solstheim is a sea crossing away");
        check(tw.travelHours("Nowhere", "Rift", false) >= 36, "travel: a hold off the map is a long way");
        check(tw.travelHours("Haafingar", "Rift", false, true) > far, "travel: a limp slows a man on foot");
        check(tw.travelHours("Haafingar", "Rift", true, true) == farRide, "travel: a limp doesn't slow a rider");

        // Two soldiers of one outfit, both nemeses last seen in Haafingar: one walks, one rides.
        std::vector<PersonId> men;
        for (const auto& o : tw.outfits()) {
            if (o.kind != OutfitKind::Gang && o.kind != OutfitKind::Army) continue;
            men.clear();
            for (PersonId id : tw.roster(o.id))
                if (tw.person(id)->tier == Tier::Soldier && !tw.untouchable(*tw.person(id))) men.push_back(id);
            if (men.size() >= 4) break;
        }
        check(men.size() >= 4, "travel: an outfit with soldiers to send");
        if (men.size() >= 4) {
            for (PersonId id : men) {
                Person& p = *tw.person(id);
                p.nemesis = true;
                p.hate = Hate::Vengeful;
                p.temper = Temper::Proud;
                p.lastSeenHold = "Haafingar";
                p.injuries = 0;
                p.horseRank = static_cast<int>(p.tier);  // decided: on foot...
                p.horse.clear();
            }
            tw.person(men[1])->horse = "EncHorseSaddledBlack";  // ...but this one rides
            const PersonId walker = men[0], rider = men[1];
            PlayerContext ctx;
            ctx.hold = "Rift";
            ctx.outdoors = true;
            EncounterRequest r{};
            r.kind = EncounterKind::RoadAmbush;
            r.lead = walker;
            r.outfit = tw.person(walker)->outfit;
            r.reason = "test walker";
            // Nobody knows where the player is for free: word of him in the Rift has to reach Haafingar first.
            tw.notePlayer(ctx);
            check(tw.trail().size() == 1 && tw.trail().back().hold == "Rift", "travel: the player's trail starts where he is");
            {
                const Journey* waits = tw.setOut(r, ctx);
                check(waits && waits->clue == 0 && waits->toHold == "Haafingar" && waits->fromHold == "Haafingar",
                      "travel: with no word of the player, he waits at home for some");
                check(!tw.pollArrival(ctx) && tw.journeys().size() == 1 && tw.journeys().front().toHold == "Haafingar", "travel: waiting for word goes nowhere");
            }
            const OutfitId theirs = tw.person(walker)->outfit;
            const std::int64_t seenAt = tw.now();
            while (!tw.wordOf(theirs, "Haafingar") && tw.now() < seenAt + 400) tw.advanceTo(tw.now() + 1);
            std::cout << std::format("travel: word of the player in the Rift reached Haafingar after {} h (courier {} h)\n", tw.now() - seenAt,
                                     tw.courierHours("Rift", "Haafingar"));
            check(tw.wordOf(theirs, "Haafingar") != 0 && tw.now() - seenAt >= 2, "travel: word of him travels, and takes time");
            check(tw.wordHours(theirs, "Rift", "Rift") < tw.wordHours(theirs, "Rift", "Haafingar"), "travel: word is quickest in the hold itself");
            const std::int64_t t0 = tw.now();
            const Journey* jw = tw.setOut(r, ctx);
            check(jw && jw->toHold == "Rift" && jw->fromHold == "Haafingar" && !jw->mounted, "travel: he sets out from where he was last seen");
            check(jw && jw->clue == tw.trail().back().id && (jw->mode == JourneyMode::Chase || jw->mode == JourneyMode::Track),
                  "travel: he goes on the word he has");
            const std::int64_t walkArrives = jw ? jw->arrives : 0;
            check(std::abs(static_cast<float>(walkArrives - t0) - far) <= 2.0f, std::format("travel: arrival matches the road ({} h vs {:.1f})", walkArrives - t0, far));
            check(jw && jw->givesUp >= jw->arrives + 36, "travel: patience outlasts the road and a wait");
            check(!tw.pollArrival(ctx), "travel: nobody arrives the moment he sets out");
            r.lead = rider;
            r.reason = "test rider";
            const Journey* jr = tw.setOut(r, ctx);
            check(jr && jr->mounted, "travel: a man with a horse rides");
            const std::int64_t rideArrives = jr ? jr->arrives : 0;
            check(rideArrives > t0 && rideArrives < walkArrives, "travel: the rider gets there first");
            check(tw.onJourney(walker) && tw.onJourney(rider) && tw.hunting() == 2, "travel: both are on the road");

            // Saved mid-journey, loaded, identical.
            const std::string blob = tw.toJson();
            auto tw2 = World::fromJson(blob, data);
            check(tw2 && tw2->journeys().size() == 2 && tw2->journeys()[0].arrives == walkArrives && tw2->journeys()[1].mounted,
                  "travel: journeys survive a save");
            check(tw2 && tw2->person(rider)->horse == "EncHorseSaddledBlack" && tw2->person(walker)->horseRank == static_cast<int>(tw2->person(walker)->tier),
                  "travel: horses survive a save");
            check(tw2 && tw2->toJson() == blob, "travel: save -> load -> save with journeys is identical");
            {
                auto old = nlohmann::json::parse(blob);
                old.erase("journeys");
                old.erase("nextJourney");
                old.erase("trail");
                old.erase("nextStop");
                for (auto& pj : old["people"]) pj.erase("horse");
                auto tw3 = World::fromJson(old.dump(), data);
                check(tw3 && tw3->journeys().empty() && tw3->person(rider)->horseRank == -1, "travel: a save from before journeys loads");
            }

            // The rider arrives, from the north-west (Haafingar seen from the Rift).
            tw.advanceTo(rideArrives);
            auto a = tw.pollArrival(ctx);
            check(a && a->req.lead == rider && a->mounted && !a->ally, "travel: the rider arrives when his road is done");
            check(a && a->bearingKnown && a->bearing < -0.2f && a->bearing > -1.4f, std::format("travel: he comes from the north-west ({:.2f} rad)", a ? a->bearing : 0.0f));
            check(a && a->hoursOnRoad >= static_cast<float>(rideArrives - t0) - 0.5f, "travel: hours on the road are told");
            check(tw.person(rider)->lastSeenHold == "Rift", "travel: once there, he was last seen in the player's hold");
            check(tw.journeys().size() == 1, "travel: an arrived journey is over");

            // The player rides on to Whiterun. The walker turns only once word of it reaches him, from wherever he has got to.
            check(!tw.journeys().empty(), "travel: the walker is still on the road");
            if (!tw.journeys().empty()) {
            const Journey before = tw.journeys().front();
            PlayerContext moved = ctx;
            moved.hold = "Whiterun";
            tw.notePlayer(moved);
            check(tw.trail().size() == 2 && tw.trail().front().left == tw.now(), "travel: leaving a hold ends that stop on his trail");
            check(!tw.pollArrival(moved) && tw.journeys().front().toHold == "Rift", "travel: the moment the player moves, nobody knows it");
            const std::int64_t movedAt = tw.now();
            while (tw.journeys().front().retargets == 0 && tw.now() < before.arrives) {
                tw.advanceTo(tw.now() + 1);
                check(!tw.pollArrival(moved), "travel: changing course is no arrival");
            }
            std::cout << std::format("travel: word of Whiterun turned the walker after {} h\n", tw.now() - movedAt);
            const Journey& after = tw.journeys().front();
            check(tw.now() > movedAt, "travel: word of the move took time to reach him");
            const float t = std::clamp(static_cast<float>(tw.now() - before.legStart) / static_cast<float>(before.legEnd - before.legStart), 0.0f, 1.0f);
            const float px = before.x0 + (before.x1 - before.x0) * t, py = before.y0 + (before.y1 - before.y0) * t;
            const auto wr = data.holdMap.at("Whiterun");
            const float expect = static_cast<float>(tw.now()) + std::ceil(std::hypot(wr.first - px, wr.second - py) * 0.9f) + 3.0f;
            check(after.toHold == "Whiterun" && after.retargets == 1, "travel: he follows the player to his new hold");
            check(std::abs(static_cast<float>(after.arrives) - expect) <= 1.0f,
                  std::format("travel: the new road starts where he was ({} vs {:.0f})", after.arrives, expect));
            check(after.givesUp == before.givesUp, "travel: following doesn't renew his patience");

            // He gets there while the player is indoors: he waits, then comes when the player steps out.
            tw.advanceTo(after.arrives);
            PlayerContext inside = moved;
            inside.outdoors = false;
            check(!tw.pollArrival(inside), "travel: nobody is brought in while the player is indoors");
            check(tw.journeys().size() == 1 && tw.journeys().front().waitingSince == tw.now(), "travel: he waits in the hold");
            tw.advanceTo(tw.now() + 5);
            auto b = tw.pollArrival(moved);
            check(b && b->req.lead == walker && b->bearingKnown, "travel: he comes when the player steps out");

            // A third waits too long and gives up; he stays away for a day.
            r.lead = men[2];
            r.reason = "test patience";
            tw.person(men[2])->lastSeenHold = "Whiterun";  // already in the hold: word reaches him within hours
            tw.setOut(r, inside);
            const std::int64_t third = tw.journeys().back().arrives;
            tw.advanceTo(third);
            tw.pollArrival(inside);
            tw.advanceTo(third + 37);
            check(!tw.pollArrival(inside) && tw.journeys().empty(), "travel: after a day and a half of waiting he gives up");
            check(tw.person(men[2])->restUntil >= tw.now() + 20, "travel: having given up, he stays away a while");

            // No one is on two journeys; a meeting kept is already there.
            r.lead = men[3];
            tw.setOut(r, ctx);
            EncounterRequest meet{};
            meet.kind = EncounterKind::Meeting;
            meet.lead = men[3];
            meet.here = true;
            meet.reason = "test meeting";
            const Journey* jm = tw.setOut(meet, ctx);
            check(jm && jm->arrives == tw.now() && tw.journeys().size() == 1, "travel: a meeting is kept where the player is, and he leaves his other road");
            auto m = tw.pollArrival(ctx);
            check(m && m->req.kind == EncounterKind::Meeting && !m->bearingKnown, "travel: the meeting is handed to the game at once");

            // At most three hunts on the road: the tension waits.
            for (int i = 0; i < 3; ++i) {
                r.lead = men[static_cast<std::size_t>(i)];
                tw.setOut(r, ctx);
            }
            check(tw.hunting() == 3 && !tw.pollEncounter(ctx, 500.0f), "travel: no more set out while three are on the road");

            // Allies use the same road.
            const Journey* ja = tw.setOutAlly(men[3], ctx);
            check(ja && ja->ally && tw.hunting() == 3, "travel: a debtor coming to help travels too (not counted as a hunt)");
            }  // the walker was on the road
        }

        // Mounts: never the Falmer, dragons or Rieklings; most army officers; few gang soldiers.
        int never = 0, officers = 0, officersRiding = 0, gangSoldiers = 0, gangRiding = 0;
        std::vector<PersonId> ids;
        for (const auto& [id, p] : tw.people()) ids.push_back(id);
        std::ranges::sort(ids);
        for (PersonId id : ids) {
            Person& p = *tw.person(id);
            if (p.horseRank >= 0) continue;  // the ones set above
            const Outfit* o = tw.outfit(p.outfit);
            const bool rides = !tw.horseOf(id).empty();
            if (p.race == Race::Falmer || p.race == Race::Dragon || p.race == Race::Riekling || (o && (o->key == "falmer" || o->key == "forsworn" || o->key == "rieklings"))) {
                ++never;
                check(!rides, std::format("travel: {} ({}) never rides", p.displayName(), o ? o->key : "-"));
            }
            if (o && o->kind == OutfitKind::Army && (p.tier == Tier::Captain || p.tier == Tier::Leader)) {
                ++officers;
                officersRiding += rides;
            }
            if (o && o->kind == OutfitKind::Gang && p.tier == Tier::Soldier) {
                ++gangSoldiers;
                gangRiding += rides;
            }
        }
        std::cout << std::format("travel: horses: {}/{} army captains and leaders, {}/{} gang soldiers, {} who never ride\n", officersRiding, officers, gangRiding,
                                 gangSoldiers, never);
        check(never > 0 && officers > 0 && officersRiding * 10 >= officers * 8, "travel: army officers almost all ride");
        check(gangSoldiers > 0 && gangRiding * 10 <= gangSoldiers * 2, "travel: gang soldiers seldom ride");
        {
            World tw4(31, data);
            tw4.genesis(start);
            int compared = 0;
            bool sameHorses = true;
            for (PersonId id : ids) {
                const Person* p4 = tw4.person(id);
                const Person* p = tw.person(id);
                if (std::ranges::find(men, id) != men.end() || !p4 || p4->tier != p->tier) continue;
                ++compared;
                sameHorses &= tw4.horseOf(id) == p->horse;
            }
            check(compared > 50 && sameHorses, "travel: who owns a horse is the same in the same world");
        }

        // Through the seam: the encounter sets out, and the game is asked to bring him in only hours later.
        FakeGame tg;
        tg.keepLogs = true;
        auto tsim = makeNativeSimulation(tg, data, settings);
        tsim->newWorld(9, start);
        ActorInfo foe{ 0xFF00ABCD, 0x0003DF08, "Bandit", { "BanditFaction" }, Race::Nord, false, false, "Whiterun" };
        for (Offense o : { Offense::Insult, Offense::Robbery, Offense::Brawl, Offense::Assault, Offense::Robbery, Offense::Assault, Offense::Assault }) {
            GameEvent ev{ GameEvent::Kind::Offense, foe, o };
            ev.ctx.faceSeen = true;
            ev.ctx.hold = "Whiterun";
            tsim->handle(ev);
        }
        PlayerState tst;
        tst.hold = "Rift";
        std::int64_t setOutAt = -1, cameAt = -1;
        bool sawJourney = false;
        for (int step = 0; step < 24 * 40 * 2 && cameAt < 0; ++step) {
            const std::int64_t h = start + step / 2;
            tsim->advanceTo(h);
            tsim->tickPlayer(tst, 0.5f);
            if (setOutAt < 0)
                for (const auto& l : tg.logs)
                    if (l.starts_with("encounter:")) setOutAt = h;
            sawJourney |= !tsim->journeys().empty();
            if (tg.approaches > 0) cameAt = h;
        }
        std::cout << std::format("travel: through the seam: set out at +{} h, brought in at +{} h, {} approach(es)\n", setOutAt - start, cameAt - start, tg.approaches);
        check(setOutAt >= 0 && cameAt >= 0, "travel: through the seam someone set out and got there");
        check(sawJourney, "travel: the seam shows who is on the road");
        check(cameAt - setOutAt >= 3, "travel: he was brought in hours after he set out, not at once");
        check(tg.spawns == 0, "travel: the seam never places anyone beside the player");
        check(!tg.hows.empty() && tg.hows.front().journey != 0 && !tg.hows.front().fromHold.empty(), "travel: the game is told where he came from");
    }

    // ---- 3f. what they know: word of the player, asking around, tracking, lying in wait -----------------------------
    {
        auto setUp = [](World& w, PersonId id) {
            Person& p = *w.person(id);
            p.nemesis = true;
            p.hate = Hate::Vengeful;
            p.temper = Temper::Proud;
            p.traits.wits = 0;
            p.injuries = 0;
            p.lastSeenHold = "Whiterun";
            p.horseRank = static_cast<int>(p.tier);
            p.horse.clear();
        };
        auto pick = [](World& w, auto pred) -> PersonId {
            for (const auto& o : w.outfits()) {
                if (!pred(o)) continue;
                for (PersonId id : w.roster(o.id)) {
                    const Person* p = w.person(id);
                    if (p->tier == Tier::Soldier && p->active() && !w.untouchable(*p) && !w.tracks(*p)) return id;
                }
            }
            return kNoPerson;
        };
        // One trial: he comes to Whiterun, where the player sits in the inn, bound for Eastmarch. The player slips off to
        // Solstheim (word of it is slow to cross the sea), so the hunter has to ask around.
        struct Trial {
            bool ran = false, investigated = false, learned = false, ambush = false, hired = false, sprang = false;
        };
        auto trial = [&](std::uint64_t seed, float renown, float dread) {
            Trial t;
            World w(seed, data);
            w.genesis(start);
            const PersonId a = pick(w, [&](const Outfit& o) {
                return (o.kind == OutfitKind::Gang || o.kind == OutfitKind::Clan || o.kind == OutfitKind::Army || o.kind == OutfitKind::Cult) &&
                       std::ranges::find(o.holds, std::string("Solstheim")) == o.holds.end();
            });
            if (a == kNoPerson) {
                int gangs = 0, soldiers = 0, act = 0, untouch = 0, trk = 0;
                for (const auto& o : w.outfits())
                    if (o.kind == OutfitKind::Gang) {
                        ++gangs;
                        for (PersonId id : w.roster(o.id)) {
                            const Person* p = w.person(id);
                            if (p->tier != Tier::Soldier) continue;
                            ++soldiers;
                            act += p->active();
                            untouch += w.untouchable(*p);
                            trk += w.tracks(*p);
                        }
                    }
                std::cout << std::format("know: no asker in seed {} ({} gangs, {} soldiers, {} active, {} untouchable, {} track)\n", seed, gangs, soldiers, act, untouch, trk);
                return t;
            }
            setUp(w, a);
            if (renown > 0 || dread > 0) w.player().places["Whiterun"] = Standing{ renown, dread * 0.5f, dread * 0.5f };
            std::vector<std::string> notes;
            w.onTravelNote = [&](const std::string& l) { notes.push_back(l); };
            PlayerContext inn;
            inn.hold = "Whiterun";
            inn.outdoors = false;
            inn.bound = "Eastmarch";
            w.notePlayer(inn);
            w.advanceTo(w.now() + 3);
            EncounterRequest r{};
            r.lead = a;
            r.outfit = w.person(a)->outfit;
            r.reason = "test asker";
            const Journey* j = w.setOut(r, inn);
            if (!j) {
                std::cout << "know: the asker didn't set out in seed " << seed << (notes.empty() ? std::string{} : ": " + notes.back()) << '\n';
                return t;
            }
            const std::uint32_t id = j->id;
            for (int h = 0; h < 12; ++h) {
                w.advanceTo(w.now() + 1);
                w.notePlayer(inn);
                w.pollArrival(inn);
            }
            t.ran = true;
            PlayerContext sol;
            sol.hold = "Solstheim";
            sol.outdoors = false;
            sol.bound = "Eastmarch";
            std::string lair;
            for (int h = 0; h < 30; ++h) {
                w.advanceTo(w.now() + 1);
                w.notePlayer(sol);
                w.pollArrival(sol);
                for (const auto& jj : w.journeys()) {
                    if (jj.id != id) continue;
                    t.investigated |= jj.mode == JourneyMode::Investigate;
                    if (jj.mode == JourneyMode::Ambush) {
                        t.ambush = true;
                        lair = jj.toHold;
                    }
                }
            }
            for (const auto& l : notes) {
                t.learned |= l.find("learned in") != std::string::npos || l.find(" told ") != std::string::npos;
                t.hired |= l.find("hired a tracker") != std::string::npos;
            }
            if (t.ambush) {  // the player comes on to where the informant said: the ambush springs
                PlayerContext there;
                there.hold = lair;
                there.outdoors = true;
                for (int h = 0; h < 80 && !t.sprang; ++h) {
                    w.advanceTo(w.now() + 1);
                    w.notePlayer(there);
                    if (auto arr = w.pollArrival(there); arr && arr->journey == id) t.sprang = arr->ambush;
                }
            }
            return t;
        };
        int ran = 0, investigated = 0, learned = 0, ambushes = 0, sprang = 0, hired = 0;
        for (std::uint64_t seed = 101; seed < 125; ++seed) {
            const Trial t = trial(seed, 0, 0);
            ran += t.ran;
            investigated += t.investigated;
            learned += t.learned;
            ambushes += t.ambush;
            sprang += t.sprang;
            hired += t.hired;
        }
        std::cout << std::format("know: of {} hunters who lost the player: {} asked around, {} learned something, {} lay in wait ({} sprang), {} hired a tracker\n",
                                 ran, investigated, learned, ambushes, sprang, hired);
        check(ran >= 20, "know: the trials ran");
        check(investigated == ran, "know: a hunter who finds the player gone asks around");
        check(learned > 0 && learned < ran, "know: asking around sometimes works, not always");
        check(ambushes > 0 && sprang == ambushes, "know: an informant sends some to lie in wait, and the ambush springs when the player comes");
        int likedLearned = 0, fearedLearned = 0;
        for (std::uint64_t seed = 201; seed < 225; ++seed) {
            likedLearned += trial(seed, 100, 0).learned;
            fearedLearned += trial(seed, 0, 100).learned;
        }
        std::cout << std::format("know: where he is liked {} of 24 learned anything; where he is feared, {}\n", likedLearned, fearedLearned);
        check(fearedLearned > likedLearned, "know: folk who fear the player give him up; folk who like him cover for him");

        // Haunts: the player keeps going back and forth between Whiterun and Falkreath. Folk there know it, and a hunter
        // who asks may stake one out and wait for him to come back.
        int hauntRuns = 0, stakeOuts = 0, hauntSprang = 0;
        bool hauntsSeen = false;
        for (std::uint64_t seed = 301; seed < 325; ++seed) {
            World w(seed, data);
            w.genesis(start);
            const PersonId a = pick(w, [&](const Outfit& o) {
                return (o.kind == OutfitKind::Gang || o.kind == OutfitKind::Clan || o.kind == OutfitKind::Army || o.kind == OutfitKind::Cult) &&
                       std::ranges::find(o.holds, std::string("Solstheim")) == o.holds.end();
            });
            if (a == kNoPerson) continue;
            setUp(w, a);
            PlayerContext pc;
            pc.outdoors = false;
            for (int v = 0; v < 8; ++v) {
                pc.hold = v % 2 ? "Falkreath" : "Whiterun";
                w.notePlayer(pc);
                w.advanceTo(w.now() + 10);
            }
            pc.hold = "Whiterun";
            w.notePlayer(pc);
            const auto hs = w.haunts();
            hauntsSeen |= hs.size() == 2 && hs[0].second >= 4 && hs[1].second >= 4;
            w.advanceTo(w.now() + 3);
            EncounterRequest r{};
            r.lead = a;
            r.outfit = w.person(a)->outfit;
            r.reason = "test haunt";
            const Journey* j = w.setOut(r, pc);
            if (!j) continue;
            const std::uint32_t id = j->id;
            for (int h = 0; h < 12; ++h) {
                w.advanceTo(w.now() + 1);
                w.notePlayer(pc);
                w.pollArrival(pc);
            }
            ++hauntRuns;
            PlayerContext sol;
            sol.hold = "Solstheim";
            sol.outdoors = false;
            std::string lair;
            for (int h = 0; h < 30 && lair.empty(); ++h) {
                w.advanceTo(w.now() + 1);
                w.notePlayer(sol);
                w.pollArrival(sol);
                for (const auto& jj : w.journeys())
                    if (jj.id == id && jj.mode == JourneyMode::Ambush) lair = jj.toHold;
            }
            if (lair.empty()) continue;
            ++stakeOuts;
            check(lair == "Whiterun" || lair == "Falkreath", std::format("know: he lies in wait in one of the player's haunts ({})", lair));
            PlayerContext back;  // a few days later the player comes back, as he always does
            back.hold = lair;
            back.outdoors = true;
            w.advanceTo(w.now() + 48);
            for (int h = 0; h < 80; ++h) {
                w.advanceTo(w.now() + 1);
                w.notePlayer(back);
                if (auto arr = w.pollArrival(back); arr && arr->journey == id) {
                    hauntSprang += arr->ambush;
                    break;
                }
            }
        }
        std::cout << std::format("know: haunts: {} hunters asked where the player keeps coming back; {} staked a haunt out, {} sprang it when he came back\n",
                                 hauntRuns, stakeOuts, hauntSprang);
        check(hauntsSeen, "know: Whiterun and Falkreath are the player's haunts");
        check(stakeOuts > 0 && hauntSprang == stakeOuts, "know: hunters stake out the player's haunts, and spring the ambush when he comes back");

        // A tracker never asks: he follows the trail stop by stop.
        {
            World w(47, data);
            w.genesis(start);
            PersonId tr = kNoPerson;
            for (const auto& o : w.outfits()) {
                if (o.key != "forsworn" && o.key != "silverhand" && o.key != "companions") continue;
                for (PersonId id : w.roster(o.id))
                    if (w.person(id)->active() && !w.untouchable(*w.person(id))) tr = id;
                if (tr != kNoPerson) break;
            }
            check(tr != kNoPerson && w.tracks(*w.person(tr)), "know: the Forsworn, the Silver Hand and the Companions read trails");
            if (tr != kNoPerson) {
                setUp(w, tr);
                PlayerContext pc;
                pc.hold = "Whiterun";
                pc.outdoors = false;
                w.notePlayer(pc);
                w.advanceTo(w.now() + 3);
                EncounterRequest r{};
                r.lead = tr;
                r.outfit = w.person(tr)->outfit;
                r.reason = "test tracker";
                const Journey* j = w.setOut(r, pc);
                check(j && j->tracker && j->mode == JourneyMode::Track, "know: a tracker sets out tracking");
                bool asked = false, found = false;
                const char* route[]{ "Falkreath", "Haafingar", "Hjaalmarch" };
                int leg = 0;
                for (int h = 0; h < 24 * 8 && !found; ++h) {
                    if (h % 6 == 0 && leg < 3) pc.hold = route[leg++];  // the player keeps moving, indoors
                    pc.outdoors = leg >= 3 && h > 24 * 3;               // and at last shows himself
                    w.advanceTo(w.now() + 1);
                    w.notePlayer(pc);
                    if (auto arr = w.pollArrival(pc); arr && arr->req.lead == tr) found = true;
                    for (const auto& jj : w.journeys()) asked |= jj.req.lead == tr && jj.mode == JourneyMode::Investigate;
                }
                check(found && !asked, "know: the tracker ran the player down in Hjaalmarch without asking anyone");
            }
        }

        // A hit squad from abroad comes ashore at a port and takes the road from there; it is never made in the player's hold.
        {
            World w(53, data);
            w.genesis(start);
            std::vector<PersonId> squad;
            for (const auto& o : w.outfits()) {
                if (o.kind != OutfitKind::Army) continue;
                for (PersonId id : w.roster(o.id))
                    if (squad.size() < 3 && w.person(id)->tier == Tier::Soldier && w.person(id)->active() && !w.untouchable(*w.person(id))) squad.push_back(id);
                if (squad.size() >= 3) break;
            }
            check(squad.size() == 3, "know: soldiers for a hit squad");
            if (squad.size() == 3) {
                for (PersonId id : squad) {
                    setUp(w, id);
                    w.person(id)->lastSeenHold = "Rift";  // made where the player is, as the wipe-out makes them
                }
                PlayerContext pc;
                pc.hold = "Rift";
                pc.outdoors = true;
                w.notePlayer(pc);
                w.advanceTo(w.now() + 200);
                EncounterRequest r{ EncounterKind::HitSquad };
                r.lead = squad[0];
                r.crew = { squad[1], squad[2] };
                r.outfit = w.person(squad[0])->outfit;
                r.reason = "test hit squad";
                const Journey* j = w.setOut(r, pc);
                const bool port = j && (j->fromHold == "Haafingar" || j->fromHold == "Eastmarch" || j->fromHold == "Pale");
                std::cout << std::format("know: the hit squad came ashore in {}, to reach the Rift {}\n", j ? j->fromHold : std::string("-"),
                                         j ? formatDate(j->arrives) : std::string("-"));
                check(port && j->toHold == "Rift" && j->arrives > w.now() + 3, "know: a hit squad lands at a port and travels to the player");
            }
        }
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

    // ---- 3c. the X-ray -------------------------------------------------------------------
    {
        using namespace xray;
        const Skeleton m = man(), elk = beast();
        check(detectPlan(m) == BodyPlan::Humanoid && detectPlan(elk) == BodyPlan::Quadruped, "x-ray: body plans read from the bones");
        check(classifyBone("NPC L UpperArm [LUar]").tag == BoneTag::UpperArm && classifyBone("NPC L UpperArm [LUar]").side == Side::Left &&
                  classifyBone("HorseFrontLLegUpperArm").front && classifyBone("Canine_RBackLeg2").tag == BoneTag::Calf &&
                  classifyBone("NPC R Finger10 [RF10]").tag == BoneTag::Ignore && classifyBone("WEAPON").tag == BoneTag::Ignore,
              "x-ray: bone names classified");
        struct Case {
            const char* what;
            const Skeleton* skel;
            Shot shot;
            Outcome out;
            Region region;
            std::string_view wound;
            std::string_view verdict;
        };
        const Outcome alive{ false, false, false, 120 }, dead{ false, true, false, 120 };
        const Outcome deer{ true, false, false, 60 }, deerDead{ true, true, false, 60 };
        const std::vector<Case> cases{
            { "arrow to the heart", &m, { WeaponClass::Arrow, 0, 30, { -2, 16, 89 }, { 0, -1, 0 } }, dead, Region::Chest, "arrow through the heart", "clean kill through the heart" },
            { "arrow in the knee", &m, { WeaponClass::Arrow, 0, 12, { -7, 5, 37 }, { 0.3f, -1, 0 } }, alive, Region::LeftLeg, "left knee", "serious wound" },
            { "arrow through the lung", &m, { WeaponClass::Arrow, 0, 25, { -8, 16, 91 }, { 0, -1, 0 } }, alive, Region::Chest, "arrow through the left lung", "mortal wound" },
            { "side arrow, arm first", &m, { WeaponClass::Arrow, 0, 25, { -15, 3, 92 }, { 1, 0, 0 } }, alive, Region::LeftArm, "arrow through the heart", "grievous wound" },
            { "warhammer to the head", &m, { WeaponClass::Warhammer, HPower, 40, { 0, 8, 120 }, { 0, -1, -0.2f } }, alive, Region::Head, "skull cracked by a warhammer", "grievous" },
            { "battleaxe in the back", &m, { WeaponClass::Battleaxe, 0, 30, { 0, -12, 90 }, { 0, 1, 0 } }, alive, Region::Chest, "spine severed by a battleaxe", "grievous" },
            { "mace on the forearm", &m, { WeaponClass::Mace, 0, 22, { -18, 0, 75 }, { 1, 0, 0 } }, alive, Region::LeftArm, "left forearm broken by a mace", "serious" },
            { "fire on the chest", &m, { WeaponClass::Fire, 0, 15, { 0, 16, 95 }, { 0, -1, 0 } }, alive, Region::Chest, "chest burned by fire", "light" },
            { "deer: heart shot", &elk, { WeaponClass::Arrow, 0, 20, { -13, 14, 50 }, { 1, 0, 0 } }, deerDead, Region::Chest, "arrow through the heart", "Clean kill" },
            { "deer: gut shot", &elk, { WeaponClass::Arrow, 0, 20, { -13, -15, 48 }, { 1, 0, 0 } }, deer, Region::Abdomen, "the guts", "Gut shot" },
            { "deer: lung shot", &elk, { WeaponClass::Arrow, 0, 20, { -14, 8, 58 }, { 1, 0, 0 } }, deerDead, Region::Chest, "lung", "Good shot" },
            { "deer: leg shot", &elk, { WeaponClass::Arrow, 0, 20, { -12, -29, 35 }, { 1, 0, 0 } }, deer, Region::LeftLeg, "left hind leg", "Wounded and ran" },
        };
        for (const auto& c : cases) {
            const Trace t = trace(*c.skel, c.shot);
            const Description d = describe(t, c.shot, c.out);
            std::string organs;
            for (Organ o : t.organs) organs += std::string(toString(o)) + " ";
            std::cout << std::format("x-ray {:<24} {:<9} {:<14} organs [{}] broken {} | {} | {}\n", c.what, toString(t.region), t.where, organs, t.broken.size(), d.wound, d.verdict);
            check(t.region == c.region, std::format("x-ray {}: region {} (got {})", c.what, toString(c.region), toString(t.region)));
            check(contains(d.wound, c.wound), std::format("x-ray {}: wound has \"{}\" (got \"{}\")", c.what, c.wound, d.wound));
            check(contains(d.verdict, c.verdict), std::format("x-ray {}: verdict has \"{}\" (got \"{}\")", c.what, c.verdict, d.verdict));
        }
        // The X-ray comes true for an arrow in the heart, not for one in the guts; the people version needs sneak + skull.
        const Shot heart{ WeaponClass::Arrow, 0, 20, { -13, 14, 50 }, { 1, 0, 0 } }, guts{ WeaponClass::Arrow, 0, 20, { -13, -15, 48 }, { 1, 0, 0 } };
        check(vitalShot(trace(elk, heart), heart) && !vitalShot(trace(elk, guts), guts), "x-ray: a heart shot drops an animal, a gut shot doesn't");
        const Shot sneakHead{ WeaponClass::Arrow, HSneak, 25, { 0, 9, 120 }, { 0, -1, 0 } }, loudHead{ WeaponClass::Arrow, 0, 25, { 0, 9, 120 }, { 0, -1, 0 } };
        check(sneakHeadshot(trace(m, sneakHead), sneakHead) && !sneakHeadshot(trace(m, loudHead), loudHead), "x-ray: sneak headshots need sneak and the skull");
        const Shot mammoth{ WeaponClass::Arrow, 0, 20, { -13, 14, 50 }, { 1, 0, 0 } };
        Skeleton big = elk;
        for (auto& b : big.bones) b.pos = b.pos * 5.0f;
        check(!vitalShot(trace(big, Shot{ WeaponClass::Arrow, 0, 20, Vec3{ -65, 70, 250 }, { 1, 0, 0 } }), mammoth), "x-ray: an arrow can't reach a giant beast's heart");
        // The engine's Havok body wins over the nearest capsule.
        Shot named{ WeaponClass::Arrow, 0, 15, { -7, 5, 50 }, { 0, -1, 0 } };
        named.boneHit = 1;  // NPC Spine [Spn0]
        check(trace(m, named).region != Region::LeftLeg, "x-ray: the bone the engine names decides the part");

        // Wounds into a survivor's scars and story, through the seam.
        FakeGame xg;
        auto xs = makeNativeSimulation(xg, data, settings);
        xs->newWorld(77, start);
        ActorInfo shotMan = actor({ "BanditFaction" }, "Whiterun");
        xs->handle({ GameEvent::Kind::Met, shotMan });
        const Shot knee{ WeaponClass::Arrow, 0, 12, { -7, 5, 37 }, { 0.3f, -1, 0 } };
        const Trace kt = trace(m, knee);
        GameEvent sev{ GameEvent::Kind::Shot, shotMan };
        sev.shot = makeEntry(m, knee, kt, describe(kt, knee, alive));
        sev.shot.weaponName = "Hunting Bow, Iron Arrow";
        sev.shot.healthBefore = 120, sev.shot.healthAfter = 108, sev.shot.healthMax = 120;
        sev.shot.source = "impact";
        xs->handle(sev);
        check(xg.xrays == 1, "x-ray: a shot person is logged through the seam");
        // A shot deer: only the log.
        const Trace ht = trace(elk, heart);
        GameEvent dev{ GameEvent::Kind::Shot, actor({}, "Falkreath") };
        dev.shot = makeEntry(elk, heart, ht, describe(ht, heart, deerDead));
        dev.shot.animal = true, dev.shot.target = "Elk", dev.shot.killed = true, dev.shot.dropped = true;
        xs->handle(dev);
        check(contains(xs->xrayText(), "Clean kill"), "x-ray: the log reads back");
        check(contains(xs->xrayText(), "left knee"), "x-ray: the log names the knee");
        xs->advanceTo(start + 48);
        if (const char* dump = std::getenv("GB_XRAY_DUMP")) std::ofstream(dump, std::ios::binary) << xs->save();  // for tools/xray_view.py
        auto xw = World::fromJson(xs->save(), data);
        const Person* scarred = nullptr;
        for (const auto& [id, p] : xw->people())
            if (p.gameRef == shotMan.gameRef) scarred = &p;
        check(scarred && !scarred->wounds.empty() && scarred->wounds[0].scarred, "x-ray: a survivor's wound becomes a scar");
        check(scarred && scarred->scars >= 1, "x-ray: a serious wound counts as a scar");
        check(scarred && std::ranges::any_of(scarred->story, [](const LifeEvent& e) { return e.text == "took an arrow in the left knee from the Dragonborn"; }),
              "x-ray: the scar is a line in his story");
        if (scarred) std::cout << std::format("x-ray: {} - {}\n", scarred->displayName(), scarred->story.back().text);
        check(xw->xrayLog().entries.size() == 2 && xw->xrayLog().entries.back().animal && xw->xrayLog().entries.front().pose.size() == m.bones.size(),
              "x-ray: the log and its poses survive a save");

        // The cap, and the save round trip.
        WorldSettings capped;
        capped.xrayCap = 5;
        World cw(3, data, capped);
        cw.genesis(start);
        for (int i = 0; i < 8; ++i) cw.recordShot(makeEntry(m, knee, kt, describe(kt, knee, alive)));
        check(cw.xrayLog().entries.size() == 5 && cw.xrayLog().entries.front().id == 4 && cw.xrayLog().entries.back().id == 8, "x-ray: the log keeps to its cap");
        const std::string cj = cw.toJson();
        auto cw2 = World::fromJson(cj, data, capped);
        check(cw2->toJson() == cj, "x-ray: log save -> load -> save is identical");
        check(cw2->xrayLog().nextId == 9, "x-ray: numbering goes on after a load");
    }

    // ---- 3c. wiped out by the player ----------------------------------------------------
    {
        // Kill members the sim never met until the outfit breaks, then finish it. A locked lore leader has to be killed
        // himself (in game: his own death event), so kill him once they're in their last stand. With a base, clearing it
        // is the last thing to do.
        auto grind = [](World& w, const std::string& key, bool* sawLastStand = nullptr) {
            Outfit* o = w.outfitByKey(key);
            int kills = 0;
            while (o && o->alive && kills < 3000) {
                if (o->lastStand()) {
                    if (sawLastStand) *sawLastStand = true;
                    if (Person* l = w.person(o->leader); l && w.untouchable(*l)) w.recordDeath(l->id, true, {});
                    if (o->alive && o->fate.cornered) w.playerClearedCamp(static_cast<std::size_t>(w.baseOf(*o)));
                }
                if (!o->alive) break;
                w.recordUnnamedKill(o->id, {});
                ++kills;
            }
            return kills;
        };
        auto days = [&](World& w, int n, std::vector<EncounterRequest>* seen = nullptr, std::string hold = "Haafingar") {
            const std::int64_t from = w.now();
            for (int d = 1; d <= n; ++d) {
                w.advanceTo(from + std::int64_t{ d } * 24);
                PlayerContext ctx{ hold };
                if (auto r = w.pollWipeout(ctx, 1.0f); r && seen) seen->push_back(*r);
            }
        };

        // A year of the sim alone never wipes a wipeable outfit out, nor any other.
        World y(21, data);
        y.genesis(start);
        days(y, 365);
        int wipeable = 0;
        for (const auto& o : y.outfits()) {
            wipeable += o.wipeable;
            check(o.alive || o.key == "alikr", std::format("{} still exists after a year without the player", o.key));
            if (o.wipeable) check(o.fate.stage == WipeStage::Standing && y.strength(o) >= o.wipe.floorMen, std::format("the sim alone never breaks {}", o.key));
        }
        check(wipeable >= 20, std::format("enough outfits are wipeable ({})", wipeable));
        check(y.wipeouts().empty(), "no wipe-outs without the player");

        // The Forsworn: the player's kills send them into their last stand, then he finishes them.
        World f(31, data);
        f.genesis(start);
        Outfit& fw = *f.outfitByKey("forsworn");
        const OutfitId fid = fw.id;
        int kills = 0;
        while (!fw.lastStand() && kills < 1000) {
            f.recordUnnamedKill(fid, "Reach");
            ++kills;
        }
        check(fw.lastStand() && fw.alive, std::format("the player's kills drive the Forsworn into their last stand ({} kills)", kills));
        check(std::ranges::none_of(f.wars(), [&](const War& w) { return w.running() && (w.attacker == fid || w.defender == fid); }),
              "an outfit in its last stand fights no wars");
        int forswornCamps = 0;
        for (const auto& c : f.camps()) forswornCamps += c.holder == fid;
        check(forswornCamps <= 1 && (forswornCamps == 0 || !fw.fate.lastCamp.empty()), "they pull back to their last camp");
        std::vector<EncounterRequest> seen;
        days(f, 4, &seen, "Reach");
        if (fw.fate.strikeAt) check(std::ranges::any_of(seen, [](const auto& r) { return r.kind == EncounterKind::DesperateStrike; }), "the desperate strike comes");
        check(fw.lastStand() && fw.alive, "a last stand doesn't end on its own");
        const float reachRegard = f.outfitByKey("hold_reach")->regard;
        f.questStage("MS02", 250);  // the pardon for killing Madanach
        check(!f.person(fw.leader) || f.person(fw.leader)->first != "Madanach", "MS02 250: Madanach is dead");
        // Killing every last one of them isn't the end: the base still has to be cleared.
        for (int k = 0; k < 500 && fw.alive && !fw.fate.cornered; ++k, ++kills) f.recordUnnamedKill(fid, "Reach");
        for (int k = 0; k < 20; ++k, ++kills) f.recordUnnamedKill(fid, "Reach");
        const int base = f.baseOf(fw);
        check(fw.alive && fw.fate.cornered && f.roster(fid).empty() && base >= 0, "with every named Forsworn dead, they hold out in their base");
        if (base >= 0) f.playerClearedCamp(static_cast<std::size_t>(base));
        check(!fw.alive && fw.wipedByPlayer() && fw.fate.wipedHour == f.now(), std::format("the player wipes the Forsworn out ({} kills in all)", kills));
        check(f.wipeouts().size() == 1 && !f.wipeouts()[0].headline.empty() && !f.wipeouts()[0].rumours.empty(), "the wipe-out is on record with a headline");
        check(std::ranges::any_of(f.chronicle(), [](const auto& e) { return e.kind == EventKind::WipedOut && e.player; }), "the chronicle has it");
        check(f.titleFor("Reach", kNoOutfit) == "Shield of the Reach" && f.wipeouts()[0].title == "Shield of the Reach", "in the Reach they call you Shield of the Reach");
        check(f.titleFor("Rift", kNoOutfit).empty(), "a title is used where it was earned");
        check(f.outfitByKey("hold_reach")->regard > reachRegard + 20, "the Reach is grateful");
        check(f.outfitByKey("stormcloaks")->regard > 0 && f.outfitByKey("legion")->regard > 0, "the Forsworn's enemies warm to the player");
        int stayed = 0;
        for (PersonId id : f.roster(fid)) stayed += f.person(id)->nemesis;
        check(static_cast<int>(f.roster(fid).size()) == stayed, "survivors quit the life; only avengers stay");
        // The ground opens up and a rival moves in.
        days(f, 60);
        const bool taken = std::ranges::any_of(f.vacancies(), [&](const Vacancy& v) {
            const Outfit* t = f.outfit(v.takenBy);
            return v.from == fid && t && t->alive && std::ranges::find(t->holds, v.hold) != t->holds.end() &&
                   (v.camp < 0 || f.camps()[static_cast<std::size_t>(v.camp)].holder == v.takenBy);
        });
        check(taken, "a rival moves into the ground the Forsworn left");
        check(!f.outfit(fid)->alive, "the Forsworn stay dead (no resurgence unless the data turns it on)");
        std::cout << "the fall of the Forsworn:\n";
        for (const auto& e : f.chronicle())
            if ((e.a == fid || e.b == fid) && (e.player || e.kind == EventKind::CampTaken || e.kind == EventKind::Flashpoint) && e.kind != EventKind::Killed)
                std::cout << "  " << formatDate(e.hour) << ": " << e.text << "\n";

        // Save round trip with a wiped outfit; then an old save without any of it.
        const std::string fblob = f.toJson();
        auto f2 = World::fromJson(fblob, data);
        check(f2 && f2->toJson() == fblob && f2->outfitByKey("forsworn")->wipedByPlayer() && f2->wipeouts().size() == 1, "a wipe-out survives a save");
        nlohmann::json old;  // a fresh world saved...
        {
            World fresh(3, data);
            fresh.genesis(start);
            old = nlohmann::json::parse(fresh.toJson());
        }
        for (auto& oj : old["outfits"]) {  // ...as a save from before wipe-outs existed
            oj.erase("fate");
            oj.erase("regard");
        }
        old.erase("wipeouts");
        old.erase("vacancies");
        auto o2 = World::fromJson(old.dump(), data);
        check(o2 && std::ranges::all_of(o2->outfits(), [](const Outfit& o) { return o.fate.stage == WipeStage::Standing && o.regard == 0; }),
              "a save from before wipe-outs loads, everyone standing");

        // The Black-Briars: their allies and patrons (the Thieves Guild, the Brotherhood) turn on the player.
        World bb(41, data);
        bb.genesis(start);
        const float tgRegard = bb.outfitByKey("thievesguild")->regard, tgHeat = bb.outfitByKey("thievesguild")->playerHeat;
        bool sawLast = false;
        grind(bb, "blackbriar", &sawLast);
        check(sawLast && bb.outfitByKey("blackbriar")->wipedByPlayer(), "the Black-Briars go through a last stand and fall");
        check(bb.outfitByKey("thievesguild")->regard < tgRegard - 10 && bb.outfitByKey("thievesguild")->playerHeat > tgHeat + 10, "the Thieves Guild turns on the player");
        check(bb.outfitByKey("darkbrotherhood")->regard < 0, "so does the Dark Brotherhood");
        check(bb.titleFor("Rift", bb.outfitByKey("thievesguild")->id) == "Maven's Bane" && bb.titleFor("Rift", kNoOutfit) == "Riften's Liberator",
              "Riften calls you its Liberator; the Thieves Guild calls you Maven's Bane");
        // Milestones: both Solstheim gangs gone (no base on Solstheim: killing the last of the named ends them).
        grind(bb, "reavers");
        grind(bb, "blackblood");
        check(bb.outfitByKey("reavers")->wipedByPlayer() && bb.outfitByKey("blackblood")->wipedByPlayer(), "an outfit without a base ends with its last named member");
        check(std::ranges::count_if(bb.earnedTitles(), [](const EarnedTitle& t) { return t.outfitKey.empty(); }) == 2, "three wipe-outs and both Solstheim gangs: two milestones");
        check(bb.titleFor("Haafingar", kNoOutfit) == "Warden of Solstheim", "a milestone is known everywhere");
        const std::string bbBlob = bb.toJson();
        auto bb2 = World::fromJson(bbBlob, data);
        check(bb2 && bb2->toJson() == bbBlob && bb2->earnedTitles().size() == bb.earnedTitles().size(), "titles survive a save");

        // A last stand survives a save.
        World ls(43, data);
        ls.genesis(start);
        Outfit& vt = *ls.outfitByKey("vampires");
        for (int k = 0; k < 1000 && !vt.lastStand(); ++k) ls.recordUnnamedKill(vt.id, {});
        const std::string lsBlob = ls.toJson();
        auto ls2 = World::fromJson(lsBlob, data);
        check(vt.lastStand() && ls2 && ls2->outfitByKey("vampires")->lastStand() && ls2->toJson() == lsBlob, "a last stand survives a save");

        // A non-wipeable outfit can't be wiped: the Legion loses every man and every officer, and regroups.
        World lg(51, data);
        lg.genesis(start);
        Outfit& legion = *lg.outfitByKey("legion");
        for (int k = 0; k < 500; ++k) lg.recordUnnamedKill(legion.id, {});
        for (PersonId id : lg.roster(legion.id)) lg.recordDeath(id, true, {});
        for (std::size_t c = 0; c < lg.camps().size(); ++c)
            if (lg.camps()[c].holder == legion.id) lg.playerClearedCamp(c);
        check(legion.alive && legion.fate.stage == WipeStage::Standing, "the Legion can't be wiped out");
        days(lg, 10);
        check(legion.alive && lg.person(legion.leader) && lg.strength(legion) > 0, "the Legion regroups under a new general");

        // Quest outcomes: Destroy the Dark Brotherhood; the two endings of Kindred Judgment.
        World q(61, data);
        q.genesis(start);
        q.questStage("DBDestroy", 40);
        check(q.outfitByKey("darkbrotherhood")->wipedByPlayer(), "DBDestroy 40 wipes out the Dark Brotherhood");
        q.questStage("DBDestroy", 200);
        check(q.wipeouts().size() == 1, "and only once");
        q.questStage("DLC1VQ08", 200);  // no condition checked: neither ending fires
        check(q.outfitByKey("volkihar")->fate.stage == WipeStage::Standing && q.outfitByKey("dawnguard")->fate.stage == WipeStage::Standing,
              "a conditional quest ending needs the game's word");
        q.questStage("DLC1VQ08", 200, "volkihar");  // Dawnguard line: the plugin saw DLC1PlayingVampireLine == 0
        const Outfit& vk = *q.outfitByKey("volkihar");
        check(vk.lastStand() || vk.wipedByPlayer(), "Kindred Judgment on the Dawnguard line breaks the Volkihar Clan");
        check(!q.person(vk.leader) || q.person(vk.leader)->first != "Harkon", "Harkon is dead");
        check(q.outfitByKey("dawnguard")->fate.stage == WipeStage::Standing, "the Dawnguard stand");

        // The Thalmor: wiped or driven out, the Dominion sends Justiciars.
        World th(71, data);
        th.genesis(start);
        grind(th, "thalmor");
        std::vector<EncounterRequest> squads;
        days(th, 120, &squads);
        const auto squad = std::ranges::find_if(squads, [](const auto& r) { return r.kind == EncounterKind::HitSquad; });
        check(squad != squads.end() && th.person(squad->lead) && th.person(squad->lead)->nemesis, "the Dominion sends a hit squad after the Thalmor fall");
        std::cout << std::format("wipe-outs: Forsworn in {} kills; Thalmor squads in 120 days: {}\n", kills,
                                 std::ranges::count_if(squads, [](const auto& r) { return r.kind == EncounterKind::HitSquad; }));

        // Resurgence, when the data turns it on (off by default): a new movement years later, never the old leader.
        WorldData rdata = data;
        for (auto& d : rdata.outfits)
            if (d.outfit.key == "forsworn") {
                d.outfit.wipe.resurgence = true;
                d.outfit.wipe.resurgeYearsMin = d.outfit.wipe.resurgeYearsMax = 1;
            }
        World rs(81, rdata);
        rs.genesis(start);
        rs.questStage("MS02", 250);
        grind(rs, "forsworn");
        const Outfit& rf = *rs.outfitByKey("forsworn");
        check(!rf.alive && rf.fate.resurgeAt > 0, "a wipe-out with resurgence on schedules the rising");
        days(rs, 390);
        check(rf.alive && rf.fate.resurgences == 1 && rs.person(rf.leader) && rs.person(rf.leader)->first != "Madanach" && !rs.untouchable(*rs.person(rf.leader)),
              "the Forsworn rise again under a new Briarheart");

        // Through the seam: the game kills Forsworn the sim never met and Madanach himself. That corners them in their
        // base but doesn't end them. The Reavers have no base: killing them ends them, and a Reaver the game spawns
        // afterwards is a remnant, never one of them again (nor taken in by the Blackblood Marauders, who share the faction).
        FakeGame g2;
        auto s3 = makeNativeSimulation(g2, data, settings);
        s3->newWorld(91, start);
        auto stateOf = [&](const char* key) {
            for (const auto& oj : nlohmann::json::parse(s3->save())["outfits"])
                if (oj["key"] == key) return oj;
            return nlohmann::json{};
        };
        std::uint32_t ref = 0xFF100000;
        for (int k = 0; k < 2000 && !stateOf("forsworn")["fate"].value("cornered", false); ++k) {
            ActorInfo fa = actor({ "ForswornFaction" }, "Reach");
            fa.gameRef = ref++;
            GameEvent kill{ GameEvent::Kind::Killed, fa };
            kill.byPlayer = true;
            s3->handle(kill);
            if (stateOf("forsworn")["fate"].value("stage", 0) == static_cast<int>(WipeStage::LastStand)) {
                ActorInfo mad;
                mad.gameName = "Madanach";
                mad.unique = true;
                mad.factions = { "ForswornFaction" };
                mad.gameRef = 0x000133FB;
                GameEvent dies{ GameEvent::Kind::Killed, mad };
                dies.byPlayer = true;
                s3->handle(dies);  // killed in game: a unique actor, known to the sim by name
            }
        }
        check(stateOf("forsworn")["fate"].value("cornered", false) && stateOf("forsworn").value("alive", false), "kills in game corner the Forsworn in their base");
        for (int k = 0; k < 2000 && stateOf("reavers").value("alive", true); ++k) {
            ActorInfo ra = actor({ "BanditFaction" }, "Solstheim");
            ra.gameName = "Reaver Marauder";
            GameEvent kill{ GameEvent::Kind::Killed, ra };
            kill.byPlayer = true;
            s3->handle(kill);
            // Their camps on Solstheim (camps.json) make one of them a base: cornered there, clearing it ends them.
            if (const auto fate = stateOf("reavers")["fate"]; fate.value("cornered", false))
                for (const auto& c : s3->camps())
                    if (c.name == fate.value("lastCamp", std::string{})) {
                        CampEvent cleared{ CampEvent::Kind::Cleared, c.index };
                        cleared.byPlayer = true;
                        s3->campEvent(cleared);
                    }
        }
        check(!stateOf("reavers").value("alive", true) && stateOf("reavers")["fate"].value("byPlayer", false), "kills in game, then clearing their base, wipe the Reavers out");
        ActorInfo late = actor({ "BanditFaction" }, "Solstheim");
        late.gameName = "Reaver Outlaw";
        s3->handle({ GameEvent::Kind::Met, late });
        bool remnant = false;
        for (const auto& pj : nlohmann::json::parse(s3->save())["people"])
            if (pj.value("ref", 0u) == late.gameRef) remnant = pj.value("outfit", 0) == kNoOutfit;
        check(remnant && s3->nameFor(late.gameRef).has_value(), "a Reaver the game spawns after the wipe-out is an unaffiliated remnant");
        check(!stateOf("reavers").value("alive", true), "remnants never bring the outfit back");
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
        if (o.power()) continue;  // listed above, but Powers keep no seats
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
        {
            WorldSettings yields;
            yields.downedMode = DownedYields;
            World y(99, data, yields);
            y.genesis(start);
            const DownContext metBefore{ true, 0.0f, 1 };
            for (int i = 0; i < 1000; ++i) {
                Person& c = y.createPerson(Race::Nord, false, kNoOutfit, Tier::None, "Whiterun");
                c.temper = Temper::Coward;
                c.metPlayer = true;
                cowardsYield += y.goesDown(c, metBefore) ? 1 : 0;
                Person& pr = y.createPerson(Race::Nord, false, kNoOutfit, Tier::None, "Whiterun");
                pr.temper = Temper::Proud;
                pr.metPlayer = true;
                proudYield += y.goesDown(pr, metBefore) ? 1 : 0;
            }
        }
        std::cout << std::format("  men met before, with no grudge, who yield when beaten (mode 3): {} of 1000 cowards, {} of 1000 proud men\n", cowardsYield,
                                 proudYield);
        check(cowardsYield > proudYield && cowardsYield > 20 && cowardsYield < 100 && proudYield < 25, "yielding is rare: cowards ~6%, the proud ~1%");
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

            // The player's own debts: ignored, they turn into a grudge. (Not a greedy man: he may sell the debt to a gang.)
            Person& helper = stranger(Temper::Hothead);  // patience: 10 days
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

            // In person only: nothing while apart, repaid once together.
            {
                Person& proudD = stranger(Temper::Proud, 0x5101);
                f.owe(Party::person(proudD.id), Party::player(), FavourKind::Rescue, 120, "test");
                const MomentInfo far{ Moment::Crossing, "Whiterun", { Seen(proudD.gameRef, 200.0f, false) }, 0 };
                const MomentInfo close{ Moment::Crossing, "Whiterun", { Seen(proudD.gameRef, 10.0f, false) }, 0 };
                bool farPaid = false, closePaid = false;
                for (int day = 0; day < 20; ++day) {
                    if (auto a = f.repayAt(far); a && a->debtor == proudD.id) farPaid = true;
                    f.advanceTo(f.now() + 24);
                }
                for (int day = 0; day < 20 && !closePaid; ++day) {
                    if (auto a = f.repayAt(close); a && a->debtor == proudD.id) closePaid = true;
                    f.advanceTo(f.now() + 24);
                }
                check(!farPaid, "a debtor 200 m away doesn't repay in passing");
                check(closePaid, "the same debtor repays once paths cross (within reach)");
                Person& saver = stranger(Temper::Loyal, 0x5102);
                f.owe(Party::person(saver.id), Party::player(), FavourKind::Life, 120, "test");
                check(!f.repayAt(MomentInfo{ Moment::NearDeath, "Whiterun", { Seen(saver.gameRef, 80.0f, false) }, 0 }),
                      "a debtor 80 m away can't pull you out of a fight");
                auto life = f.repayAt(MomentInfo{ Moment::NearDeath, "Whiterun", { Seen(saver.gameRef, 12.0f, false) }, 0 });
                check(life && life->debtor == saver.id, "close by, he can");
                // Off-screen: two pairs of NPCs, one pair in the same hold, one apart.
                Person& d1 = stranger(Temper::Loyal);
                Person& c1 = stranger(Temper::Loyal);
                Person& d2 = stranger(Temper::Loyal);
                Person& c2 = stranger(Temper::Loyal);
                c2.lastSeenHold = "Winterhold";
                f.owe(Party::person(d1.id), Party::person(c1.id), FavourKind::Rescue, 150, "test");
                f.owe(Party::person(d2.id), Party::person(c2.id), FavourKind::Rescue, 150, "test");
                f.advanceTo(f.now() + std::int64_t{ 60 } * 24);
                int near = 0, apart = -1;
                for (const auto& e : f.ledger()) {
                    if (e.debtor == Party::person(d1.id)) near = e.repaid;
                    if (e.debtor == Party::person(d2.id)) apart = e.repaid;
                }
                check(near > 0, "NPCs in the same hold repay each other");
                check(apart == 0, "NPCs who never meet don't: the debt only fades");
            }

            // Timing by temper: the cold never repay in passing; hotheads repay only with violence; cowards never fight for you.
            {
                Person& cold = stranger(Temper::Cold, 0x5201);
                Person& hot = stranger(Temper::Hothead, 0x5202);
                f.owe(Party::person(cold.id), Party::player(), FavourKind::Rescue, 150, "test");
                f.owe(Party::person(hot.id), Party::player(), FavourKind::Rescue, 150, "test");
                const MomentInfo here{ Moment::Crossing, "Whiterun", { Seen(cold.gameRef, 5.0f), Seen(hot.gameRef, 5.0f) }, 0 };
                int coldPaid = 0, hotPaid = 0;
                for (int day = 0; day < 30; ++day) {
                    if (auto a = f.repayAt(here)) {
                        if (a->debtor == cold.id) ++coldPaid;
                        if (a->debtor == hot.id) ++hotPaid;
                    }
                    f.advanceTo(f.now() + 24);
                }
                check(coldPaid == 0, "the cold wait for a fitting moment: never in passing");
                check(hotPaid == 0, "a hothead doesn't hand you coin or tips");
                auto fight = f.repayAt(MomentInfo{ Moment::NearDeath, "Whiterun", { Seen(hot.gameRef, 5.0f) }, 0 });
                check(fight && fight->kind == Repayment::Life, "a debtor at hand repays by fighting for you");
                Person& scared = stranger(Temper::Coward);
                scared.lastSeenHold = holdName;
                f.owe(Party::person(scared.id), Party::player(), FavourKind::Life, 150, "test");
                bool muscle = false;
                EncounterRequest amb2{ EncounterKind::RoadAmbush, f.roster(G).front(), {}, G, "test" };
                for (int i = 0; i < 30; ++i)
                    if (auto h = f.ambushFavour(amb2, holdName); h && h->debtor == scared.id && h->kind == Repayment::Muscle) muscle = true;
                check(!muscle, "a coward never comes to fight at your side");
            }

            // Word spreads: a rescue someone saw.
            {
                Person& seen = f.createPerson(Race::Nord, false, H, Tier::Soldier, holdName);
                f.outfit(H)->playerHeat = 30;
                const float r0 = f.renown(holdName);
                f.recordRescue(Party::player(), Party::person(seen.id), Party::outfit(G), true, holdName, true);
                check(f.renown(holdName) > r0, "a rescue others saw raises the player's name in the hold");
                check(f.outfit(H)->playerHeat < 30, "...and cools the rescued's outfit");
                const std::size_t at = f.chronicle().size();
                f.advanceTo(f.now() + 24);
                check(said(at, "In the taverns"), "the taverns tell it the next day");
                const float r1 = f.renown(holdName);
                Person& unseen = f.createPerson(Race::Nord, false, H, Tier::Soldier, holdName);
                f.recordRescue(Party::player(), Party::person(unseen.id), Party::outfit(G), true, holdName, false);
                check(f.renown(holdName) <= r1, "no one saw it: no word spreads");
            }

            // Debts outlive people.
            {
                Person& saverD = stranger(Temper::Loyal);
                Person& son = stranger(Temper::Loyal);
                saverD.bonds.push_back({ BondKind::Child, son.id });
                f.recordRescue(Party::person(saverD.id), Party::player(), Party::outfit(G), true, "Whiterun");
                f.recordDeath(saverD.id, false, "Whiterun");
                const std::size_t at = f.chronicle().size();
                f.advanceTo(f.now() + 24);
                check(f.owed(Party::player(), Party::person(son.id)) > 0, "a dead creditor's kin inherit the claim");
                check(said(at, "saved your life"), "...and say so: he saved your life");
                int honoured = 0, greedyHonoured = 0;
                for (int i = 0; i < 12; ++i) {
                    Person& debtorD = stranger(Temper::Drifter);
                    Person& brother = stranger(i % 2 ? Temper::Loyal : Temper::Greedy);
                    debtorD.bonds.push_back({ BondKind::Sibling, brother.id });
                    f.owe(Party::person(debtorD.id), Party::player(), FavourKind::Life, 120, "test");
                    f.recordDeath(debtorD.id, false, "Whiterun");
                    f.advanceTo(f.now() + 24);
                    if (f.owed(Party::person(brother.id), Party::player()) > 0) {
                        if (brother.temper == Temper::Loyal) ++honoured;
                        else ++greedyHonoured;
                    }
                }
                check(honoured > 0, "a loyal brother honours a dead man's debt");
                check(greedyHonoured == 0, "a greedy one never does");
            }

            // Loans with interest; collectors when overdue; paying back raises standing.
            if (Outfit* bank = f.outfitByKey("blackbriar"); bank && bank->alive && f.roster(bank->id).size() >= 3) {
                const OutfitId B = bank->id;
                bank->money = std::max(bank->money, 5000);
                check(f.lends(Party::outfit(B)), "the Black-Briars lend");
                LedgerEntry* loan = f.borrow(Party::outfit(B), 500);
                check(loan && loan->gold == 500, "borrowed 500 septims");
                const float standingBefore = f.standing(B, Party::player());
                check(!f.pollCollectors(holdName), "no collectors before it's due");
                f.advanceTo(f.now() + std::int64_t{ 16 } * 24);
                int owedGold = 0;
                for (const auto& e : f.ledger())
                    if (e.kind == FavourKind::Loan && e.creditor == Party::outfit(B)) owedGold = e.gold;
                check(owedGold > 500, std::format("interest grows by the day ({} owed after 16 days)", owedGold));
                auto col = f.pollCollectors(holdName);
                check(col && col->outfit == B, "overdue: the lender sends collectors");
                check(!f.pollCollectors(holdName), "...not every moment");
                check(f.payDebt(Party::outfit(B), 10000) == owedGold, "paid in full");
                check(f.standing(B, Party::player()) > standingBefore, "paying back raises standing with the lender");
                Person& plain = stranger(Temper::Loyal);
                check(!f.lends(Party::person(plain.id)), "a plain loyal man doesn't lend");
            } else {
                check(false, "favours: the Black-Briars to test loans with");
            }

            // A creditor short of coin sells the debt to a gang, who collect.
            {
                const std::string gangHold = foe->holds.front();
                for (int i = 0; i < 40; ++i) {  // 2% a day each: enough creditors and days that one always sells
                    Person& c = stranger(Temper::Greedy);
                    c.lastSeenHold = gangHold;
                    f.recordRescue(Party::person(c.id), Party::player(), std::nullopt, false, gangHold);
                }
                bool sold = false;
                for (int day = 0; day < 14 && !sold; ++day) {
                    f.advanceTo(f.now() + 24);
                    for (const auto& e : f.ledger()) sold |= e.sold && e.debtor.isPlayer() && e.creditor.kind == PartyKind::Outfit;
                }
                check(sold, "a greedy creditor sells what the player owes him to a gang");
                f.advanceTo(f.now() + std::int64_t{ 8 } * 24);
                bool gangCollects = false;
                for (int i = 0; i < 30 && !gangCollects; ++i) {
                    if (auto c = f.pollCollectors(gangHold); c && f.outfit(c->outfit)->kind == OutfitKind::Gang) gangCollects = true;
                    f.advanceTo(f.now() + 24);
                }
                check(gangCollects, "the gang comes to collect it their own way");
            }

            // Standing unlocks.
            {
                f.owe(Party::outfit(H), Party::player(), FavourKind::Service, 150, "test");
                f.outfit(H)->playerHeat = 0;
                const StandingPerks after = f.perks(H);
                check(after.safeHaven && after.discount > 0 && after.guardsLookAway, "high standing: safe haven, a discount, guards who look away");
                check(f.holdPerks(holdName).guardsLookAway, "...in the outfit's hold");
                Person& nobodyOutfit = stranger(Temper::Drifter);
                (void)nobodyOutfit;
                check(!f.perks(G).safeHaven, "no standing with the gang: no safe haven there");
            }

            // A nemesis of rank sends his best men more often than he comes; when he comes, he brings them.
            {
                const auto men = f.roster(H);
                Person* chief = f.person(f.outfit(H)->leader);
                check(chief && men.size() >= 5, "favours: a hold outfit leader with men to send");
                if (chief && men.size() >= 5) {
                    chief->nemesis = true;
                    chief->hate = Hate::Vengeful;
                    int sent = 0, came = 0, escorted = 0, officers = 0;
                    for (int i = 0; i < 100; ++i) {
                        EncounterRequest r{ EncounterKind::RoadAmbush, chief->id, {}, H, "test" };
                        f.shapeEncounter(r);
                        if (r.lead != chief->id) {
                            ++sent;
                            if (f.person(r.lead)->tier <= Tier::Lieutenant) ++officers;
                        } else {
                            ++came;
                            if (r.crew.size() >= 3) ++escorted;
                        }
                    }
                    std::cout << std::format("  a nemesis leading {}: sent others {} times, came himself {} ({} with an escort)\n", f.outfit(H)->name, sent, came, escorted);
                    check(sent > came, "a nemesis of rank sends others more often than he comes himself");
                    check(came == 0 || escorted == came, "when he comes, he doesn't come alone");
                    check(officers > 0, "he sends his best: officers first");
                    Person& grunt = f.createPerson(Race::Nord, false, H, Tier::Soldier, holdName);
                    grunt.nemesis = true;
                    grunt.hate = Hate::Vengeful;
                    EncounterRequest r{ EncounterKind::RoadAmbush, grunt.id, {}, H, "test" };
                    f.shapeEncounter(r);
                    check(r.lead == grunt.id && r.crew.empty(), "a common soldier comes himself, with nobody to send");
                    chief->nemesis = false;
                    chief->hate = Hate::None;
                    grunt.nemesis = false;
                    grunt.hate = Hate::None;
                }
            }

            // The framer's nerve.
            check(rules::gloatChance(Hate::Murderous, 2, 0) > 0.5f && rules::gloatChance(Hate::Resentful, 0, 3) == 0.0f,
                  "a bold coward stays to gloat; one the player has beaten slips away");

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

    // ---- 7. going down is rare: ordinary combat stays ordinary ---------------------------------------
    {
        WorldSettings ws;
        ws.downedMode = DownedYields;  // the most permissive mode
        World d(77, data, ws);
        d.genesis(start);
        const std::array<Temper, 7> all{ Temper::Hothead, Temper::Proud, Temper::Cold, Temper::Coward, Temper::Greedy, Temper::Loyal, Temper::Drifter };
        auto someone = [&](Temper t, float grudge, bool met) -> Person& {
            Person& p = d.createPerson(Race::Nord, false, kNoOutfit, Tier::None, "Whiterun");
            p.temper = t;
            p.grudge = grudge;
            p.metPlayer = met;
            return p;
        };
        // A brawl: 50 strangers the player has met before, all hating him by the end of it (from this fight).
        int downs = 0;
        for (int i = 0; i < 50; ++i) {
            Person& p = someone(all[static_cast<std::size_t>(i) % all.size()], 150, true);
            downs += d.goesDown(p, DownContext{ true, 0.0f, 2 }) ? 1 : 0;
        }
        std::cout << std::format("  a brawl with 50 strangers met before: {} go down (mode 3)\n", downs);
        check(downs <= 5, "in a brawl, at most a handful go down");
        // A first meeting never goes down, however beaten.
        int firsts = 0;
        for (int i = 0; i < 200; ++i) firsts += d.goesDown(someone(Temper::Coward, 150, false), DownContext{ false, -1.0f, 1 }) ? 1 : 0;
        check(firsts == 0, "a first meeting never goes down");
        // A nemesis always does, even in a big fight.
        Person& nem = someone(Temper::Hothead, 150, true);
        nem.nemesis = true;
        nem.hate = Hate::Vengeful;
        check(d.goesDown(nem, DownContext{ true, 150.0f, 9 }), "a nemesis always goes down instead of dying");
        // The grudge must have been there before the fight.
        Person& sore = someone(Temper::Proud, 150, true);
        WorldSettings grudgeMode;
        World g(78, data, grudgeMode);
        g.genesis(start);
        Person& sore2 = g.createPerson(Race::Nord, false, kNoOutfit, Tier::None, "Whiterun");
        sore2.temper = Temper::Proud;
        sore2.grudge = 150;
        sore2.metPlayer = true;
        check(!g.goesDown(sore2, DownContext{ true, 0.0f, 1 }), "a grudge from this fight doesn't count");
        check(g.goesDown(sore2, DownContext{ true, 150.0f, 1 }), "a grudge he carried into the fight does");
        check(!g.goesDown(sore2, DownContext{ true, 150.0f, 5 }), "...but not in a fight with more than 4 enemies");
        (void)sore;
        // Creatures and the uncivilized never do.
        Person& wyrm = d.createPerson(Race::Dragon, false, kNoOutfit, Tier::None, "Whiterun");
        wyrm.nemesis = true;
        wyrm.grudge = 200;
        Person& falmer = d.createPerson(Race::Falmer, false, kNoOutfit, Tier::None, "Whiterun");
        falmer.nemesis = true;
        check(!d.goesDown(wyrm, DownContext{ true, 200.0f, 1 }) && !d.goesDown(falmer, DownContext{ true, 200.0f, 1 }), "a creature never goes down");
        // Modes.
        WorldSettings off, nemOnly;
        off.downedMode = DownedOff;
        nemOnly.downedMode = DownedNemeses;
        World o(79, data, off), n(80, data, nemOnly);
        o.genesis(start);
        n.genesis(start);
        Person& on = o.createPerson(Race::Nord, false, kNoOutfit, Tier::None, "Whiterun");
        on.nemesis = true;
        check(!o.goesDown(on, DownContext{ true, 150.0f, 1 }), "DownedMode 0: nobody goes down");
        Person& nn = n.createPerson(Race::Nord, false, kNoOutfit, Tier::None, "Whiterun");
        nn.grudge = 150;
        check(!n.goesDown(nn, DownContext{ true, 150.0f, 1 }), "DownedMode 1: a strong grudge isn't enough");
        nn.nemesis = true;
        check(n.goesDown(nn, DownContext{ true, 150.0f, 1 }), "DownedMode 1: nemeses still do");
        // The global limits: one at a time, and a cooldown between downings (a nemesis ignores the cooldown only).
        const DownRules r = g.downRules();
        check(r.maxHostiles == 4 && r.cooldownSeconds == 600 && r.atOnce == 1, "the default limits: 4 enemies, 10 minutes, one at a time");
        DownGate gate(r);
        check(gate.allows(false, 0, 0), "the first downing is allowed");
        gate.downed(0);
        check(!gate.allows(false, 60, 0), "not another one a minute later");
        check(gate.allows(true, 60, 0), "a nemesis ignores the cooldown");
        check(!gate.allows(true, 60, 1), "but not the one-at-a-time limit");
        check(gate.allows(false, 601, 0), "after the cooldown, another may go down");
        WorldSettings ini;
        ini.downedMaxHostiles = 2;
        ini.downedCooldownMinutes = 1;
        ini.yieldChanceScale = 0;
        World iw(81, data, ini);
        check(iw.downRules().maxHostiles == 2 && iw.downRules().cooldownSeconds == 60 && iw.downRules().yieldScale == 0, "the INI overrides the limits");
    }

    // ---- 8. patrols come to the player's aid, by how much their outfit likes him -------------------------
    {
        WorldSettings ws;
        ws.patrolChance = 1.0f;  // the roll always passes: the rules alone decide
        World a(55, data, ws);
        a.genesis(start);
        Outfit* guard = a.outfitByKey("hold_whiterun");
        Outfit* gang = a.outfitByKey("silverhand");
        Outfit* comp = a.outfitByKey("companions");
        Outfit* college = a.outfitByKey("college");
        Outfit* family = a.outfitByKey("battleborn");
        check(guard && gang && comp && college && family, "the outfits for the aid tests exist");
        if (guard && gang && comp && college && family) {
            for (Outfit* o : { guard, gang, comp, college, family }) o->alive = true;
            auto setStanding = [&](Outfit* o, float target) {
                o->playerHeat = 0;
                const float diff = target - a.aidStanding(o->id, "Whiterun");
                if (diff > 0) a.owe(Party::outfit(o->id), Party::player(), FavourKind::Service, diff, "test");
                else o->playerHeat = std::min(100.0f, -2.0f * diff);
            };
            auto neutral = [&](Outfit* x, Outfit* y) {
                a.relation(x->id, y->id).value = 0;
                if (War* w = a.warBetween(x->id, y->id)) w->ended = 1;
            };
            AidFacts f;
            f.hold = "Whiterun";
            AidFacts beast = f;
            beast.attackerCreature = true;
            neutral(guard, comp);
            neutral(comp, gang);

            // Levels by standing.
            setStanding(guard, 5);
            check(a.aidLevel(guard->id, "Whiterun") == AidLevel::None && !a.aid(guard->id, gang->id, f).join && !a.aid(guard->id, kNoOutfit, beast).join,
                  "low standing: a patrol ignores the player's fight");
            setStanding(guard, 20);
            check(a.aidLevel(guard->id, "Whiterun") == AidLevel::Friendly, "standing 20: friendly");
            check(a.aid(guard->id, kNoOutfit, beast).join, "friendly: they help against creatures");
            check(a.aid(guard->id, gang->id, f).join, "friendly lawful men: they help against outlaws");
            check(!a.aid(guard->id, comp->id, f).join, "friendly: not against a man they've no quarrel with");
            a.relation(guard->id, comp->id).value = -50;
            check(a.aid(guard->id, comp->id, f).join, "friendly: they help against their enemies");
            neutral(guard, comp);
            setStanding(guard, 50);
            const AidVerdict allied = a.aid(guard->id, comp->id, f);
            check(allied.join && allied.level == AidLevel::Allied && allied.rangeMetres == 60, "allied: against anyone who attacks the player, from 60 m");
            check(!a.aid(guard->id, guard->id, f).join, "never against their own");
            a.relation(guard->id, comp->id).value = 60;
            check(!a.aid(guard->id, comp->id, f).join, "never against their allies");
            neutral(guard, comp);
            setStanding(guard, 90);
            const AidVerdict sworn = a.aid(guard->id, comp->id, f);
            check(sworn.join && sworn.level == AidLevel::Sworn && sworn.rangeMetres == 100 && sworn.callsOthers && sworn.callRangeMetres == 150,
                  "sworn: from 100 m, and an officer calls the rest from 150 m");

            // The law, and who started it.
            AidFacts wanted = f;
            wanted.attackerIsLaw = true;
            wanted.playerWanted = true;
            check(!a.aid(guard->id, comp->id, wanted).join, "never against the law of their own hold when the player is wanted");
            AidFacts started = f;
            started.playerStarted = true;
            check(!a.aid(guard->id, comp->id, started).join, "lawful men never help the player in a fight he started, sworn or not");
            setStanding(comp, 90);
            check(a.aid(comp->id, gang->id, started).join, "sworn men of a lawless sort follow him even into a fight he started");
            check(!a.aid(comp->id, guard->id, wanted).join, "...but not against the law of their own hold when he's wanted");
            setStanding(comp, 50);
            check(!a.aid(comp->id, gang->id, started).join, "allied but not sworn: not in a fight he started");
            setStanding(college, 90);
            setStanding(family, 90);
            check(!a.aid(college->id, gang->id, f).join && !a.aid(family->id, gang->id, f).join, "mages and great families don't patrol");

            // A bond, and reckless losses.
            setStanding(guard, 50);
            const float before = a.aidStanding(guard->id, "Whiterun");
            PatrolReport good;
            good.outfitKey = guard->key;
            good.hold = "Whiterun";
            good.helpers = 3;
            a.patrolHelped(guard->id, good);
            const float bonded = a.aidStanding(guard->id, "Whiterun");
            PatrolReport bad = good;
            bad.deaths = 2;
            bad.unnamedDeaths = 2;
            bad.playerStarted = true;
            const int menBefore = guard->men;
            a.patrolHelped(guard->id, bad);
            const float after = a.aidStanding(guard->id, "Whiterun");
            std::cout << std::format("  patrol aid: standing {:.1f}, after a good fight {:.1f}, after a reckless one with 2 lost {:.1f}\n", before, bonded, after);
            check(bonded > before, "a patrol that helps raises the player's bond with it");
            check(after < bonded && guard->men == std::max(0, menBefore - 2), "a reckless fight that costs men costs standing");

            // The sim's patrols: only on roads, only in their own holds.
            setStanding(guard, 50);
            comp->alive = false;  // the Companions like him too: leave the road to the guards
            for (PersonId m : a.roster(guard->id))
                if (Person* pm = a.person(m); pm && (pm->tier == Tier::Lieutenant || pm->tier == Tier::Soldier)) pm->gameBase = 0x00012345;
            guard->men = std::max(guard->men, 10);
            check(!a.patrolArrives("Whiterun", false, kNoOutfit, beast), "no sim patrol off the road");
            check(!a.patrolArrives("the Reach", true, kNoOutfit, beast), "no sim patrol on a road outside the liked outfit's holds");
            const auto arrival = a.patrolArrives("Whiterun", true, kNoOutfit, beast);
            check(arrival && arrival->outfit == guard->id && !arrival->members.empty() &&
                      static_cast<int>(arrival->members.size()) + arrival->extra >= rules::kPatrolMin,
                  "on a road in its hold, a patrol of the outfit that likes the player comes");
            check(!a.patrolArrives("Whiterun", true, kNoOutfit, beast), "...and not again right away");
            WorldSettings off;
            off.aidEnabled = false;
            World o(56, data, off);
            o.genesis(start);
            Outfit* og = o.outfitByKey("hold_whiterun");
            if (og) o.owe(Party::outfit(og->id), Party::player(), FavourKind::Service, 150, "test");
            check(og && !o.aid(og->id, kNoOutfit, beast).join, "Aid Enabled = 0: no patrol joins");
        }
    }

    // ---- 9. turncoats: one man of a helping patrol who hates the player may turn on him -----------------------
    {
        World t(66, data);
        t.genesis(start);
        Outfit* g = t.outfitByKey("hold_whiterun");
        check(g != nullptr, "the guards exist for the turncoat tests");
        if (g) {
            g->alive = true;
            g->playerHeat = 0;
            auto setStanding = [&](float target) {
                g->playerHeat = 0;
                const float diff = target - t.aidStanding(g->id, "Whiterun");
                if (diff > 0) t.owe(Party::outfit(g->id), Party::player(), FavourKind::Service, diff, "test");
                else g->playerHeat = std::min(100.0f, -2.0f * diff);
            };
            setStanding(50);
            auto guardsman = [&](Temper tp, float grudgeShare, Hate h) -> Person& {
                Person& m = t.createPerson(Race::Nord, false, g->id, Tier::Soldier, "Whiterun");
                m.temper = tp;
                m.grudge = rules::breakingPoint(tp) * grudgeShare;
                m.hate = h;
                m.lastSeenHold = "Whiterun";
                m.metPlayer = true;
                return m;
            };
            TurnFacts busy{ 3, 3, true, 0.6f };
            Person& hot = guardsman(Temper::Hothead, 0.9f, Hate::Vengeful);
            int turns = 0;
            for (int i = 0; i < 400; ++i) turns += t.turnsOnPlayer(hot, busy) ? 1 : 0;
            std::cout << std::format("  a hateful hothead in an allied patrol turns {} times in 400 fights (chance {:.2f})\n", turns, t.turnChance(hot, busy));
            check(turns > 0 && turns < 400, "a hateful hothead in an allied patrol sometimes turns on the player");
            Person& calm = guardsman(Temper::Hothead, 0.0f, Hate::None);
            check(t.turnChance(calm, busy) == 0, "a man with no grudge never turns");
            Person& liked = guardsman(Temper::Hothead, 0.9f, Hate::Vengeful);
            t.owe(Party::person(liked.id), Party::player(), FavourKind::Rescue, 20, "test");
            check(t.turnChance(liked, busy) == 0, "a man who owes the player never turns");
            {
                FakeGame fg;
                auto ns = makeNativeSimulation(fg, data, settings);
                ns->newWorld(5, start);
                check(!ns->turnsOnPlayer(0x00ABCDEF, busy), "an unknown patrolman never turns");
            }
            Person& coward = guardsman(Temper::Coward, 1.0f, Hate::Vengeful);
            check(t.turnChance(coward, busy) == 0 && t.turnChance(coward, TurnFacts{ 3, 3, true, 0.2f }) > 0, "a coward turns only when the player is losing");
            Person& cold = guardsman(Temper::Cold, 1.0f, Hate::Vengeful);
            check(t.turnChance(cold, TurnFacts{ 4, 0, false, 0.9f }) == 0 && t.turnChance(cold, TurnFacts{ 1, 1, true, 0.9f }) > 0, "a cold man turns only when it's safe");
            Person& loyal = guardsman(Temper::Loyal, 0.9f, Hate::Vengeful);
            check(t.turnChance(loyal, busy) < t.turnChance(hot, busy) * 0.25f, "a loyal man rarely defies his patrol");
            const float alliedChance = t.turnChance(hot, busy);
            setStanding(90);
            check(t.turnChance(hot, busy) < alliedChance, "sworn to the player: his comrades hold him back");
            Person& nem = guardsman(Temper::Proud, 1.5f, Hate::Murderous);
            nem.nemesis = true;
            check(t.turnChance(nem, busy) > 0, "a nemesis in the patrol may join against the player on his own grudge");
            setStanding(50);

            // The breach: killing him in self-defence costs the outfit little.
            Person& plain = guardsman(Temper::Proud, 0.0f, Hate::None);
            float h0 = g->playerHeat;
            t.recordDeath(plain.id, true, "Whiterun");
            const float plainHeat = g->playerHeat - h0;
            Person& traitor = guardsman(Temper::Hothead, 0.9f, Hate::Vengeful);
            t.turncoat(traitor.id, "Whiterun");
            h0 = g->playerHeat;
            t.recordDeath(traitor.id, true, "Whiterun");
            const float traitorHeat = g->playerHeat - h0;
            std::cout << std::format("  killing a guard: heat +{:.1f}; killing a turncoat in self-defence: +{:.1f}\n", plainHeat, traitorHeat);
            check(plainHeat > 0 && traitorHeat <= plainHeat * 0.15f, "the outfit's standing drops little when the player kills the turncoat");
            // He lives: he may become a nemesis.
            int nemeses = 0;
            for (int i = 0; i < 20; ++i) {
                Person& tc = guardsman(Temper::Hothead, 0.35f, Hate::Resentful);
                t.turncoat(tc.id, "Whiterun");
                nemeses += t.turncoatSurvived(tc.id) && tc.nemesis ? 1 : 0;
            }
            std::cout << std::format("  turncoats who lived (grudge at 35%): {} of 20 hotheads became nemeses\n", nemeses);
            check(nemeses > 0, "a turncoat who survives can become a nemesis");
        }
    }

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
            // Told rumours rotate (toldRecently) through the best dozen, so when most candidates are near the two shares meet
            // and wobble with the world: allow 5 points. Freshness (above) is the strong signal.
            check(toldNear / told >= candNear / cands.size() - 0.05,
                  std::format("told rumours are at least as near as the average tellable event ({:.3f} vs {:.3f})", toldNear / told, candNear / cands.size()));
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
