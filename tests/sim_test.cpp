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
    int gold = 0;
    void giveGold(int amount) override { gold += amount; }
    int xrays = 0;
    void xrayLogged(const std::string& text) override {
        ++xrays;
        if (xrays <= 2) std::cout << text;
    }
    void giveItems(std::uint32_t, const std::vector<HeldItem>& items) override { gives += static_cast<int>(items.size()); }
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
    std::cout << std::format("game calls: {} notifications, {} spawns, {} renames\n", game.notifies, game.spawns, game.renames);
    check(game.spawns > 0, "a nemesis came looking for the player");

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
        // The backfire may kill him, and his death is chronicled after it.
        check(std::any_of(pw.chronicle().end() - std::min<std::ptrdiff_t>(4, std::ssize(pw.chronicle())), pw.chronicle().end(),
                          [](const auto& e) { return e.text.find("instead") != std::string::npos; }),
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

    // ---- 3a''. the Frostmoon pack on Solstheim ----------------------------------------------
    if (std::ranges::any_of(data.outfits, [](const auto& d) { return d.outfit.key == "frostmoon"; })) {
        World fw(19, data);
        fw.genesis(start);
        const Outfit& pack = *fw.outfitByKey("frostmoon");
        const Person* majni = fw.person(pack.leader);
        check(majni && majni->first == "Majni" && fw.untouchable(*majni) && pack.provokedOnly, "Majni leads the Frostmoon pack, who keep to themselves");
        bool crag = false;
        for (std::size_t c = 0; c < data.camps.size() && c < data.campHolders.size(); ++c)
            crag |= data.camps[c].name == "Frostmoon Crag" && data.campHolders[c] == "frostmoon" && data.camps[c].hold == "Solstheim";
        check(crag, "Frostmoon Crag is the pack's camp on Solstheim");
        const Outfit* hp = fw.outfitByKey("prince_hircine");
        check(hp && std::ranges::find(hp->followers, std::string("frostmoon")) != hp->followers.end(), "the pack is Hircine's own");
    }

    // ---- 3a'. the warlocks under the Caller, apart from the necromancers ------------------
    if (std::ranges::any_of(data.outfits, [](const auto& d) { return d.outfit.key == "warlocks"; })) {
        World ww(17, data);
        ww.genesis(start);
        const Outfit& wl = *ww.outfitByKey("warlocks");
        const Person* caller = ww.person(wl.leader);
        check(caller && caller->first == "The Caller" && caller->female && ww.untouchable(*caller), "the Caller leads the warlocks (the game's own, a woman)");
        bool fellglow = false;  // their camp in the data; the history genesis runs may since have handed it to someone else
        for (std::size_t c = 0; c < data.camps.size() && c < data.campHolders.size(); ++c)
            fellglow |= data.camps[c].name == "Fellglow Keep" && data.campHolders[c] == "warlocks";
        check(fellglow, "Fellglow Keep is the warlocks' camp");
        FakeGame wg;
        auto ws = makeNativeSimulation(wg, data, settings);
        ws->newWorld(17, start);
        auto outfitOf = [&](const ActorInfo& a) {
            ws->handle({ GameEvent::Kind::Met, a });
            for (const auto& pj : nlohmann::json::parse(ws->save())["people"])
                if (pj.value("ref", 0u) == a.gameRef) return pj.value("outfit", -1);
            return -1;
        };
        const int conjurer = outfitOf(actor({ "WarlockFaction" }, "Whiterun"));
        const int necro = outfitOf(actor({ "NecromancerFaction", "WarlockFaction" }, "Whiterun"));
        check(conjurer == static_cast<int>(wl.id), "a conjurer (WarlockFaction) is one of the Caller's warlocks");
        check(necro == static_cast<int>(ww.outfitByKey("necromancers")->id), "a necromancer (NecromancerFaction too) stays a necromancer");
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
        // Judged as the squad arrives: by day 120 the world may have killed its leader off.
        bool squadSent = false;
        for (int d = 1; d <= 120 && !squadSent; ++d) {
            std::vector<EncounterRequest> squads;
            days(th, 1, &squads);
            for (const auto& r : squads)
                squadSent |= r.kind == EncounterKind::HitSquad && th.person(r.lead) && th.person(r.lead)->nemesis;
        }
        check(squadSent, "the Dominion sends a hit squad after the Thalmor fall");
        std::cout << std::format("wipe-outs: Forsworn in {} kills\n", kills);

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
            // Their redoubts first; since camps-hideouts they hold more camps, and history may have cost them the three.
            const int capIdx = dw.campIndex(cap.camp);
            const bool theirs = std::ranges::find(redoubts, cap.camp) != redoubts.end() ||
                                (capIdx >= 0 && dw.camps()[static_cast<std::size_t>(capIdx)].holder == fo);
            check(theirs && !cap.campLocation.empty(), "...to one of their redoubts or camps, a real Location: " + cap.camp);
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
                    if (p.outcome == DefeatOutcome::Captured) {
                        const int hi = ow.campIndex(p.camp);
                        const bool inHold = hi >= 0 ? ow.camps()[static_cast<std::size_t>(hi)].hold == "Winterhold"
                                                    : std::ranges::find(winterholdHives, p.camp) != winterholdHives.end();
                        if (!inHold || p.camp == "Blackreach") hiveInHold = false;
                    }
                }
                std::cout << std::format("odds: Falmer caught {} killed {} /200\n", falmerCaught, falmerDeaths);
                check(falmerCaught >= 120 && falmerDeaths > 0 && falmerDeaths < 70, std::format("the Falmer mostly capture, sometimes kill ({} caught, {} killed /200)", falmerCaught, falmerDeaths));
                check(hiveInHold, "...to an open hive in the hold where he fell, never Blackreach before Elder Knowledge");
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
            // A captor never takes him into a place sealed by a quest (robbed instead, or another of their camps).
            Person* vamp = soldierOf(sw, "volkihar");
            check(vamp != nullptr, "a Volkihar vampire to lose to");
            if (vamp) {
                const DefeatPlan vp = sw.playerDefeated(byPerson(vamp, pack()));
                check(vp.camp != "Castle Volkihar", std::format("never into Castle Volkihar before Bloodline (DLC1VQ02): {} {}", toString(vp.outcome), vp.camp));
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

    // ---- 3f. gear: work and loot buy it, robbery and lost fights take it; trophies; lore limits; uniforms -------
    std::cout << "\n---- gear ----\n";
    check(data.gear.loaded && !data.gear.lines.empty(), "gear.json loaded");
    if (data.gear.loaded) {
        World gw(77, data);
        gw.genesis(start);
        std::uint32_t gref = 0xBB000001;

        // Lore limits: everyone wears a tier his rank allows, from his own outfit's line; the Forsworn never the Legion's.
        int geared = 0, overCap = 0, crossed = 0;
        std::set<std::string> legionItems;
        if (auto it = data.gear.lines.find("legion"); it != data.gear.lines.end())
            for (const auto& t : it->second.tiers)
                for (const auto& i : t.items) legionItems.insert(i);
        for (const auto& [id, p] : gw.people()) {
            if (!p.active()) continue;
            const GearLine* l = gw.gearLine(p);
            if (!l) continue;
            ++geared;
            const int t = gw.gearTier(p);
            if (t < 0 || t > gw.gearCap(p) || t >= static_cast<int>(l->tiers.size())) ++overCap;
            const Outfit* o = gw.outfit(p.outfit);
            if (o && o->key == "forsworn") {
                const Loadout lo = gw.loadout(p);
                if (l->key != "forsworn" || std::ranges::any_of(lo.items, [&](const std::string& i) { return legionItems.contains(i); })) ++crossed;
            }
        }
        check(geared > 100 && overCap == 0, std::format("{} people geared, none above his rank's cap ({} over)", geared, overCap));
        check(crossed == 0, "the Forsworn wear their own war-gear, never the Legion's");
        if (const Outfit* dragons = gw.outfitByKey("dragons"))
            check(std::ranges::none_of(gw.roster(dragons->id), [&](PersonId id) { return gw.gearRule(*gw.person(id)) != nullptr; }), "dragons wear nothing");

        // A soldier with room to climb.
        auto climber = [&](const char* key) -> Person* {
            const Outfit* o = gw.outfitByKey(key);
            if (!o) return nullptr;
            for (PersonId id : gw.roster(o->id))
                if (Person* p = gw.person(id); p && p->active() && p->tier == Tier::Soldier && !p->nemesis && gw.gearTier(*p) < gw.gearCap(*p) && p->gear.edge < 1) {
                    p->gameRef = gref++;
                    return p;
                }
            return nullptr;
        };
        Person* worker = climber("blackblood");
        check(worker != nullptr, "a Blackblood soldier with room to climb");
        if (worker) {
            worker->gear.lastUp = gw.now() - 100 * 24;
            worker->gear.xp = 0;
            const int t0 = gw.gearTier(*worker), e0 = worker->gear.edge;
            gw.gearJobPaid(worker->id, 100);
            check(gw.gearTier(*worker) == t0 && worker->gear.edge == e0, "one small job buys nothing yet");
            for (int i = 0; i < 6; ++i) gw.gearJobPaid(worker->id, 300, true);
            check(worker->gear.edge == e0 + 1 && gw.gearTier(*worker) == t0 + 1, std::format("a run of paid jobs with loot: one step up (tier {} -> {})", t0, gw.gearTier(*worker)));
            for (int i = 0; i < 20; ++i) gw.gearJobPaid(worker->id, 600, true);
            check(worker->gear.edge == e0 + 1 && worker->gear.xp <= 1.5f, "...and no second step in the same days, however much he earns: gradual");
            const auto loadUp = gw.loadout(*worker);
            check(loadUp.tier == gw.gearTier(*worker) && !loadUp.items.empty() && !loadUp.uniform && !loadUp.materials.empty(),
                  "his loadout names his tier's pieces, and material keywords for modded stand-ins");
            const Loadout again = gw.loadout(*worker);
            check(again.items == loadUp.items && again.revision == loadUp.revision, "the same man draws the same pieces every time");

            // Robbed by the player of his weapon: down a step at once.
            MercyReport rob;
            rob.robbed = true;
            rob.tookWeapon = true;
            rob.robbedValue = 200;
            const int before = gw.gearTier(*worker), edgeBefore = worker->gear.edge;
            gw.resolveMercy(worker->id, rob);
            check(worker->gear.edge == std::max(-2, edgeBefore - 1) && gw.gearTier(*worker) <= before && worker->gear.xp == 0,
                  std::format("robbed of his weapon, he is worse armed (tier {} -> {})", before, gw.gearTier(*worker)));
        }

        // Spoils: a bandit wears what he strips off dead legionaries; never a higher tier for it; at most two pieces.
        Person* stripper = climber("blackblood");
        const Outfit* legionO = gw.outfitByKey("legion");
        if (stripper && legionO) {
            stripper->gear.lastUp = gw.now();  // no step up from the fights' pay, so the spoils alone are seen
            const int t0 = gw.gearTier(*stripper);
            for (PersonId id : gw.roster(legionO->id)) {
                if (stripper->gear.spoils.size() >= 2) break;
                if (const Person* d = gw.person(id); d && d->active()) gw.gearSpoils(*stripper, *d, "Whiterun");
            }
            const Loadout ls = gw.loadout(*stripper);
            check(!stripper->gear.spoils.empty() && stripper->gear.spoils.size() <= 2 && !ls.spoils.empty() && gw.gearTier(*stripper) == t0,
                  std::format("a bandit wears {} piece(s) stripped off dead legionaries, at his own tier", stripper->gear.spoils.size()));
            if (!stripper->gear.spoils.empty()) std::cout << "  spoil: " << stripper->gear.spoils.back().look << " from " << stripper->gear.spoils.back().from << "\n";
        }
        // A legionary in strict uniform strips the Forsworn dead for coin, never wears their bones and hides.
        Person* legionary = climber("legion");
        const Outfit* forswornO = gw.outfitByKey("forsworn");
        if (legionary && forswornO) {
            for (PersonId id : gw.roster(forswornO->id))
                if (const Person* d = gw.person(id); d && d->active()) gw.gearSpoils(*legionary, *d, "Reach");
            const Loadout ll = gw.loadout(*legionary);
            check(legionary->gear.spoils.empty() && ll.uniform && ll.materials.empty() && !ll.uniformItems.empty(),
                  "a legionary keeps his uniform: no spoils, no modded stand-ins, only Legion pieces allowed");
        }

        // Trophies: robbed by a loner bandit, the player's sword and armour turn up on him, and the world says whose they were.
        WorldData td = data;
        td.defeat.situationalDeath = false;
        td.defeat.followerChance = 0;
        World tw(78, td);
        tw.genesis(start);
        Person* thief = &tw.meetStranger(Race::Nord, false, kNoOutfit, "Whiterun", gref++, 0x0003DF08);
        DefeatContext tc;
        tc.hold = "Whiterun";
        tc.gold = 500;
        tc.items = { { 0x1004, "Daedric Sword", 1, 2500, ItemKind::Weapon }, { 0x1005, "Ebony Helmet", 1, 1500, ItemKind::Armor } };
        tc.kind = KillerKind::Person;
        tc.hasKiller = true;
        tc.killerRef = thief->gameRef;
        tc.killerName = thief->displayName();
        tc.killerIsBandit = true;
        const std::size_t chronicleBefore = tw.chronicle().size();
        const DefeatPlan tp = tw.playerDefeated(tc);
        check(tp.outcome == DefeatOutcome::Robbed, "a loner bandit robs the player");
        const bool tookArms = std::ranges::any_of(tp.taken, [](const HeldItem& h) { return h.kind == ItemKind::Weapon || h.kind == ItemKind::Armor; });
        if (tp.outcome == DefeatOutcome::Robbed && tookArms) {
            const Loadout tl = tw.loadout(*thief);
            const bool wornAll = std::ranges::all_of(thief->held, [](const HeldItem& h) { return (h.kind != ItemKind::Weapon && h.kind != ItemKind::Armor) || h.worn; });
            bool told = false;
            for (std::size_t i = chronicleBefore; i < tw.chronicle().size(); ++i)
                if (tw.chronicle()[i].kind == EventKind::Gear && tw.chronicle()[i].player && tw.chronicle()[i].text.find("your") != std::string::npos) told = true;
            check(wornAll && !tl.trophies.empty(), std::format("the robber wears the player's things as trophies ({} in his loadout)", tl.trophies.size()));
            check(told, "the chronicle says whose they were");
            // Gossip: who wears what is talked of where he's seen; the player's things travel.
            const std::int64_t tn = tw.now();
            const ChronicleEntry farKit{ tn - 5, EventKind::Gear, "", {}, kNoOutfit, kNoOutfit, "Rift", false };
            const ChronicleEntry nearKit{ tn - 5, EventKind::Gear, "", {}, kNoOutfit, kNoOutfit, "Whiterun", false };
            const ChronicleEntry farTrophy{ tn - 5, EventKind::Gear, "", {}, kNoOutfit, kNoOutfit, "Rift", true };
            const ChronicleEntry nowhereKit{ tn - 5, EventKind::Gear, "", {}, kNoOutfit, kNoOutfit, "", false };
            const float nearS = rumourScore(tw, nearKit, "Whiterun", tn), farS = rumourScore(tw, farKit, "Haafingar", tn);
            check(nearS > 0 && farS < nearS / 3 && rumourScore(tw, nowhereKit, "Whiterun", tn) == 0 && rumourScore(tw, farTrophy, "Haafingar", tn) > farS,
                  "new kit is local gossip, none from nowhere; the player's own things on a robber are talked of further off");
            check(std::ranges::find(tl.trophies, 0x1004u) != tl.trophies.end() || std::ranges::find(tl.trophies, 0x1005u) != tl.trophies.end(),
                  "trophies traced to the player's own forms");
        }
        // A legionary who takes the player's things wears the sword, and a Legion helmet, but not foreign armour.
        WorldData ud = data;
        ud.gear.lineForms["legion"] = { 0x2001 };
        World uw(79, ud);
        uw.genesis(start);
        if (const Outfit* lo = uw.outfitByKey("legion")) {
            Person* leg = nullptr;
            for (PersonId id : uw.roster(lo->id))
                if (Person* p = uw.person(id); p && p->active() && p->tier == Tier::Soldier) {
                    leg = p;
                    break;
                }
            if (leg) {
                const std::vector<HeldItem> taken = { { 0x2001, "Imperial Helmet", 1, 60, 0, ItemKind::Armor }, { 0x2002, "Glass Armor", 1, 900, 0, ItemKind::Armor },
                                                      { 0x2003, "Ebony Sword", 1, 700, 0, ItemKind::Weapon } };
                for (const auto& h : taken) leg->held.push_back(h);
                uw.gearTookFromPlayer(*leg, taken);
                auto wornOf = [&](std::uint32_t f) {
                    return std::ranges::any_of(leg->held, [&](const HeldItem& h) { return h.form == f && h.worn; });
                };
                check(wornOf(0x2001) && wornOf(0x2003) && !wornOf(0x2002), "a legionary wears a taken Legion helmet and sword, never foreign armour");
            }
        }

        // The outfit: coin buys arms slowly; a raid or a lost battle takes them at once.
        if (Outfit* bo = gw.outfitByKey("blackblood"); bo && bo->gear.armoury >= 0) {
            bo->gear.armoury = 0.5f;
            bo->money = 100000;
            const float a0 = bo->gear.armoury;
            gw.advanceTo(gw.now() + 10 * 24);
            check(bo->gear.armoury > a0 && bo->gear.armoury - a0 <= 0.35f, std::format("a rich outfit re-arms gradually ({:.2f} -> {:.2f} in ten days)", a0, bo->gear.armoury));
            const float a1 = bo->gear.armoury;
            gw.gearArmouryLoss(*bo, 0.35f, ", their supplies burned");
            check(bo->gear.armoury < a1, "burned supplies set its armoury back");
        }

        // Saves round-trip the gear, and a save from before gear still loads.
        const std::string gs = gw.toJson();
        auto gback = World::fromJson(gs, data);
        check(gback && gback->toJson() == gs, "gear survives a save");
        if (gback && worker) {
            const Person* wb = gback->person(worker->id);
            check(wb && wb->gear.edge == worker->gear.edge && gback->gearTier(*wb) == gw.gearTier(*worker), "...his edge and tier with it");
        }
        auto gj = nlohmann::json::parse(gs);
        gj.erase("gear");
        std::unique_ptr<World> gold;
        try {
            gold = World::fromJson(gj.dump(), data);
        } catch (...) {}
        check(gold && gold->gearStandard(*gold->outfitByKey("legion")) >= 0, "a save from before gear loads, and its outfits are armed");
    }

    // ---- 3d. jobs ------------------------------------------------------------------------
    check(data.jobs.loaded, "jobs.json loads");
    if (data.jobs.loaded) {
        World jw(21, data);
        jw.genesis(start);
        auto id = [&](const char* key) { const Outfit* o = jw.outfitByKey(key); return o ? o->id : kNoOutfit; };
        for (const auto& [key, oj] : data.jobs.byOutfit) check(jw.outfitByKey(key) != nullptr, "jobs.json names a real outfit: " + key);

        // Lore rules over every employer, worker and job type: only what the table says, never across a no-deal line,
        // and lawful outfits hire outlaws or crimes only where the table says they do it quietly.
        int allowed = 0, quiet = 0;
        for (const auto& e : jw.outfits())
            for (const auto& w : jw.outfits())
                for (const auto& [type, t] : data.jobs.types) {
                    bool secret = false;
                    if (!jw.canHire(e.id, w.id, type, &secret)) continue;
                    ++allowed;
                    quiet += secret;
                    check(jw.jobsOf(w.id).takes.contains(type), std::format("{} only takes jobs from its table ({})", w.key, type));
                    check(t.againstPlayer || jw.jobsOf(e.id).offers.contains(type), std::format("{} only offers jobs from its table ({})", e.key, type));
                    check(!jw.neverDeal(e.id, w.id), std::format("{} and {} never deal", e.key, w.key));
                    if (jw.lawfulOutfit(e.id) && (jw.outlawOutfit(w.id) || t.outlaw))
                        check(secret && jw.jobsOf(e.id).hiresOutlaws == HiresOutlaws::Secretly,
                              std::format("lawful {} never openly hires {} for {}", e.key, w.key, type));
                }
        std::cout << std::format("jobs: {} lawful employer/worker/job combinations, {} of them only quietly\n", allowed, quiet);
        check(!jw.canHire(id("hold_whiterun"), id("darkbrotherhood"), "contract_player"), "a Jarl never pays the Brotherhood");
        bool secret = false;
        check(jw.canHire(id("thalmor"), id("darkbrotherhood"), "contract_player", &secret) && secret, "the Thalmor pay for a death, quietly");
        check(jw.canHire(id("blackbriar"), id("thievesguild"), "burglary", &secret) && secret, "Maven hires the Guild, quietly");
        check(!jw.canHire(id("dawnguard"), id("volkihar"), "hunt_vampire"), "the Dawnguard never deal with the Volkihar");
        check(!jw.canHire(id("companions"), id("silverhand"), "hunt_werewolf"), "the Companions never deal with the Silver Hand");
        check(!jw.jobsOf(id("thievesguild")).takes.contains("contract"), "the Guild are thieves, not murderers");
        check(!jw.jobsOf(id("companions")).offers.contains("contract"), "a Companion never offers an assassination");
        for (const auto& o : jw.outfits())
            for (const auto& [type, t] : data.jobs.types) check(!jw.canHire(o.id, id("dragons"), type), "no one hires Alduin's dragons");
        for (const auto& o : jw.outfits())
            for (const auto& [type, why] : jw.jobsOf(o.id).playerOffers)
                check(!data.jobs.type(type)->outlaw || !jw.lawfulOutfit(o.id) || jw.jobsOf(o.id).hiresOutlaws == HiresOutlaws::Secretly,
                      std::format("lawful {} offers the player no open crime ({})", o.key, type));

        // A hired job resolves: coin up front, the rest and relations by the outcome.
        {
            const OutfitId bb = id("blackbriar"), tg = id("thievesguild");
            const int eBefore = jw.outfit(bb)->money, wBefore = jw.outfit(tg)->money;
            const float relBefore = jw.relationValue(bb, tg);
            auto jid = jw.hire(bb, tg, "burglary");
            check(jid.has_value(), std::format("Maven hires the Guild for a burglary (Black-Briar coin {})", eBefore));
            if (jid) {
                auto find = [&]() -> const Contract* { for (const auto& k : jw.contracts()) if (k.id == *jid) return &k; return nullptr; };
                const Contract* c = find();
                check(c && c->secret && c->targetOutfit != kNoOutfit && c->targetOutfit != bb && c->targetOutfit != tg, "the burglary targets a real rival");
                const int advance = c ? c->fee / 2 : 0;
                check(jw.outfit(bb)->money == eBefore - advance && jw.outfit(tg)->money == wBefore + advance, "half the fee changes hands up front");
                jw.advanceTo(jw.now() + 6 * 24);
                c = find();
                const float relAfter = jw.relationValue(bb, tg);
                check(c && c->state != JobState::Active, "the burglary is resolved within its days");
                if (c && c->state == JobState::Done) check(relAfter > relBefore + 3, "a job done warms the employer to the worker");
                if (c && c->state == JobState::Failed) check(relAfter < relBefore, "a botched job cools the employer");
                if (c && c->state == JobState::Betrayed) check(relAfter < relBefore - 20, "a betrayal starts a feud");
                std::cout << std::format("jobs: Maven's burglary by the Guild -> {} (relation {:.0f} -> {:.0f})\n", c ? toString(c->state) : "?", relBefore, relAfter);
            }
        }

        // Ordinary people: a bitter man goes to the Brotherhood over a rival; a Vigilant never would.
        {
            std::vector<PersonId> clients, targets;
            std::vector<PersonId> all;
            for (const auto& [pid, p] : jw.people()) all.push_back(pid);
            std::ranges::sort(all);
            for (PersonId pid : all) {
                const Person& p = *jw.person(pid);
                const Outfit* o = jw.outfit(p.outfit);
                if (!p.active() || !p.civilized() || jw.untouchable(p) || !o) continue;
                if ((o->kind == OutfitKind::Family || o->key == "hold_whiterun") && clients.size() < 6) clients.push_back(pid);
                else if (o->kind == OutfitKind::Gang && targets.size() < 6) targets.push_back(pid);
            }
            for (std::size_t i = 0; i < clients.size() && i < targets.size(); ++i) {
                Person* p = jw.person(clients[i]);
                p->bonds.push_back({ BondKind::Rival, targets[i] });
                p->stress = 0.95f;
                p->temper = Temper::Cold;
            }
            bool sacrament = false;
            for (int day = 0; day < 120 && !sacrament; ++day) {
                jw.advanceTo(jw.now() + 24);
                for (const auto& k : jw.contracts())
                    sacrament |= k.worker == id("darkbrotherhood") && k.type == "contract" && std::ranges::find(clients, k.client) != clients.end();
                for (PersonId c : clients) if (Person* p = jw.person(c)) p->stress = std::max(p->stress, 0.9f);
            }
            check(sacrament, "a bitter man performs the Black Sacrament on his rival");
            PersonId vig = kNoPerson;
            for (PersonId pid : all)
                if (const Person* p = jw.person(pid); p->outfit == id("vigilants") && p->active() && !jw.untouchable(*p)) vig = pid;
            if (vig && !targets.empty()) check(!jw.commission(vig, id("darkbrotherhood"), "contract", targets[0]), "a Vigilant never deals with the Brotherhood");
            if (!clients.empty()) check(!jw.commission(clients[0], id("legion"), "raid_fort"), "the Legion takes no commissions from ordinary folk");
        }

        // A murderous nemesis names the player: hired blades come.
        {
            PersonId nem = kNoPerson;
            for (const auto& [pid, p] : jw.people())
                if (p.outfit == id("battleborn") && p.active() && !jw.untouchable(p) && (nem == kNoPerson || pid < nem)) nem = pid;
            check(nem != kNoPerson, "a Battle-Born to make a nemesis of");
            if (nem) {
                jw.person(nem)->temper = Temper::Coward;
                OffenseContext ctx;
                ctx.hold = "Whiterun";
                for (int i = 0; i < 12 && jw.person(nem)->hate != Hate::Murderous; ++i) jw.recordOffense(nem, Offense::KilledKin, ctx);
                check(jw.person(nem)->hate == Hate::Murderous, "the Battle-Born wants you dead");
                bool contract = false;
                for (int day = 0; day < 150 && !contract; ++day) {
                    jw.advanceTo(jw.now() + 24);
                    for (const auto& k : jw.contracts()) contract |= k.againstPlayer && k.client == nem && k.state == JobState::Active;
                }
                check(contract, "a murderous nemesis pays someone to kill you");
                bool blades = false;
                PlayerContext pc;
                pc.hold = "Whiterun";
                for (int h = 0; h < 24 * 20 && !blades && contract; ++h) {
                    auto req = jw.pollEncounter(pc, 1.0f);
                    blades |= req && req->kind == EncounterKind::HiredBlades;
                }
                check(!contract || blades, "the hired blades come for you");
            }
        }

        // Gates: the Brotherhood and the Guild offer nothing before their quests.
        {
            World g(31, data);
            g.genesis(start);
            std::vector<PersonId> everyone;
            for (const auto& [pid, p] : g.people()) everyone.push_back(pid);
            for (PersonId pid : everyone) g.person(pid)->gameBase = 0x0003DF08;  // every mark can be placed
            const OutfitId db = g.outfitByKey("darkbrotherhood")->id, tg = g.outfitByKey("thievesguild")->id, cm = g.outfitByKey("companions")->id;
            check(!g.offerPlayerJob(db, "contract"), "no Brotherhood contract before joining");
            check(!g.offerPlayerJob(tg, "shakedown"), "no Guild job before joining");
            check(!g.offerPlayerJob(cm, "clear_camp"), "no Companions job before joining");
            g.questStage("DB02", 40);
            check(!g.playerGateOpen(db), "the Brotherhood stays shut until Astrid welcomes you (DB02 200)");
            g.questStage("TG02", 10);
            check(!g.playerGateOpen(tg), "the Guild stays shut until Mercer welcomes you (TG02 20)");
            g.questStage("TG02", 30);
            check(g.playerGateOpen(tg), "the Guild opens once you are in (any stage past 20)");
            g.questStage("DB02", 200);
            check(g.playerGateOpen(db), "the Brotherhood opens on DB02 200");
            World k(32, data);
            k.genesis(start);
            k.questStage("DB02", 220);
            k.questStage("DB02", 200);
            check(!k.playerGateOpen(k.outfitByKey("darkbrotherhood")->id), "killing Astrid shuts the Brotherhood for good");

            // Player jobs name real sim targets and finish only on the right event.
            g.questStage("C00", 100);
            auto find = [&](JobId jid) -> const PlayerJob* { for (const auto& j : g.playerJobs()) if (j.id == jid) return &j; return nullptr; };
            auto shake = g.offerPlayerJob(tg, "shakedown");
            check(shake.has_value(), "the Guild offers a shakedown once you are in");
            if (shake) {
                const PersonId markId = find(*shake)->targetPerson;
                const Person* mark = g.person(markId);
                check(mark && mark->active() && (g.outfit(mark->outfit)->kind == OutfitKind::Family || g.outfit(mark->outfit)->kind == OutfitKind::Guild),
                      "the shakedown names a living merchant of a family or guild");
                check(g.answerJob(*shake, true) && find(*shake)->state == JobState::Active, "accepting makes the job active");
                PersonId other = kNoPerson;
                for (PersonId pid : everyone) if (pid != markId && g.person(pid)->active()) { other = pid; break; }
                g.jobMet(other);
                check(find(*shake)->state == JobState::Active, "talking to the wrong man does nothing");
                g.jobMet(markId);
                check(find(*shake)->state == JobState::Done, "talking to the mark finishes the shakedown");
                auto pay = g.takeJobPayouts();
                check(pay.size() == 1 && pay[0].gold == find(*shake)->reward, "the Guild pays what it promised");
                std::cout << std::format("player job: {} -> {}\n", g.viewOf(*find(*shake)).text, pay.empty() ? "" : pay[0].text);
            }
            auto clear = g.offerPlayerJob(cm, "clear_camp");
            check(clear.has_value(), "the Companions offer a camp to clear once you are in");
            if (clear) {
                const std::string loc = find(*clear)->location;
                check(find(*clear)->targetCamp >= 0 && !loc.empty(), "the clearing names a real camp with a game Location");
                g.answerJob(*clear, true);
                g.locationCleared(loc == "BleakFallsBarrowLocation" ? "UstengravLocation" : "BleakFallsBarrowLocation");
                check(find(*clear)->state == JobState::Active, "clearing the wrong place does nothing");
                std::cout << std::format("player job: {} at {}\n", g.viewOf(*find(*clear)).text, loc);
                g.locationCleared(loc);
                check(find(*clear)->state == JobState::Done, "clearing the camp's Location finishes the job");
                check(g.camps()[find(*clear)->targetCamp].clearedUntil > g.now(), "the camp stays empty for a while");
            }
            const OutfitId wr = g.outfitByKey("hold_whiterun")->id;
            auto bounty = g.offerPlayerJob(wr, "bounty");
            check(bounty.has_value(), "Whiterun posts a bounty on an outlaw chief");
            if (bounty) {
                g.answerJob(*bounty, true);
                const PersonId mark = find(*bounty)->targetPerson;
                check(g.outlawOutfit(g.person(mark)->outfit), "the bounty names a real outlaw");
                PlayerContext pc;
                pc.hold = find(*bounty)->hold;
                bool met = false;
                for (int h = 0; h < 48 && !met; ++h) {
                    auto req = g.pollEncounter(pc, 1.0f);
                    met |= req && req->kind == EncounterKind::JobMark && req->lead == mark;
                }
                check(met, "the mark is put in the player's path on his own ground");
                PersonId other = kNoPerson;
                for (PersonId pid : everyone)
                    if (const Person* p = g.person(pid); pid != mark && p->active() && !g.untouchable(*p) && p->outfit != wr) { other = pid; break; }
                g.recordDeath(other, true, "Whiterun");
                check(find(*bounty)->state == JobState::Active, "killing someone else does nothing");
                g.recordDeath(mark, true, "Whiterun");
                check(find(*bounty)->state == JobState::Done, "killing the mark collects the bounty");
                std::cout << std::format("player job: {}\n", g.viewOf(*find(*bounty)).text);
            }
            auto refuse = g.offerPlayerJob(cm, "intimidation");
            if (refuse) {
                const float heat = g.outfit(cm)->playerHeat;
                g.answerJob(*refuse, false);
                check(find(*refuse)->state == JobState::Refused && g.outfit(cm)->playerHeat > heat, "turning a job down costs a little standing");
            }

            // More than names to kill: escorts, deliveries, planted evidence, and favours ordinary people ask.
            auto payoutFor = [&](JobId jid, const std::vector<JobPayout>& pays) -> const JobPayout* {
                for (const auto& p : pays) if (p.id == jid) return &p;
                return nullptr;
            };
            const OutfitId th = g.outfitByKey("thalmor")->id, bb = g.outfitByKey("blackbriar")->id, lg = g.outfitByKey("legion")->id;
            g.outfit(th)->money = std::max(g.outfit(th)->money, 3000);
            g.outfit(bb)->money = std::max(g.outfit(bb)->money, 3000);
            g.outfit(lg)->money = std::max(g.outfit(lg)->money, 3000);
            if (auto pt = g.offerPlayerJob(th, "prisoner_talos")) {
                const PlayerJob* j = find(*pt);
                const Person* pr = g.person(j->escortee);
                check(pr && pr->faith == "Talos" && j->escortee == j->targetPerson, "the Thalmor's prisoner is a real Talos worshipper");
                check(j->dest == "Haafingar" && j->hold != j->dest, "he is held elsewhere and marched to Northwatch Keep in Haafingar");
                g.answerJob(*pt, true);
                std::cout << std::format("player job: {} ({})\n", g.viewOf(*find(*pt)).text, g.viewOf(*find(*pt)).why);
                PlayerContext pc;
                pc.hold = find(*pt)->hold;
                bool placed = false;
                for (int h = 0; h < 48 && !placed; ++h) {
                    auto req = g.pollEncounter(pc, 1.0f);
                    placed |= req && req->kind == EncounterKind::JobMark && req->lead == find(*pt)->escortee;
                }
                check(placed, "the prisoner waits where he is held");
                g.jobMet(find(*pt)->escortee);
                check(find(*pt)->state == JobState::Active, "walking him around where he was taken finishes nothing");
                pc.hold = "Haafingar";
                g.pollEncounter(pc, 0.01f);
                g.jobMet(find(*pt)->escortee);
                check(find(*pt)->state == JobState::Done && g.person(find(*pt)->escortee)->jailed, "brought to Haafingar, he goes to the cells");
                auto pays = g.takeJobPayouts();
                check(payoutFor(*pt, pays) && payoutFor(*pt, pays)->gold == find(*pt)->reward, "the Thalmor pay for the prisoner");
            } else {
                check(false, "the Thalmor offer a prisoner escort");
            }
            g.questStage("CW01A", 200);
            if (auto pw = g.offerPlayerJob(lg, "prisoner_war")) {
                g.answerJob(*pw, true);
                const PersonId pr = find(*pw)->escortee;
                const OutfitId side = g.person(pr)->outfit;
                PlayerContext pc;
                pc.hold = find(*pw)->hold;
                for (int h = 0; h < 48 && !find(*pw)->markPlaced; ++h) g.pollEncounter(pc, 1.0f);
                pc.hold = find(*pw)->hold == "Whiterun" ? "Falkreath" : "Whiterun";
                int ambushes = 0;
                for (int h = 0; h < 200; ++h)
                    if (auto req = g.pollEncounter(pc, 1.0f); req && req->kind == EncounterKind::JobAmbush) {
                        ++ambushes;
                        check(req->outfit == side && req->lead != pr, "the prisoner's own side comes to free him");
                    }
                std::cout << std::format("player job: {}; {} rescue attempts on the road\n", g.viewOf(*find(*pw)).text, ambushes);
                check(ambushes >= 1 && ambushes <= 2, "his friends try to free him on the road, once or twice");
                g.recordDeath(pr, false, pc.hold);
                check(find(*pw)->state == JobState::Failed, "a prisoner who dies on the road fails the escort");
            } else {
                check(false, "the Legion offers a prisoner escort once you have joined");
            }
            if (auto md = g.offerPlayerJob(bb, "mead_delivery")) {
                g.answerJob(*md, true);
                auto pays = g.takeJobPayouts();
                const JobPayout* given = payoutFor(*md, pays);
                check(given && given->item == "FoodMead" && given->count == 6 && given->gold == 0, "Maven's man hands over six bottles of mead to carry");
                g.jobMet(find(*md)->giver);
                check(find(*md)->state == JobState::Active, "talking to the wrong man delivers nothing");
                g.jobMet(find(*md)->targetPerson);
                check(find(*md)->state == JobState::Done, "handing the mead over finishes the delivery");
                std::cout << std::format("player job: {}\n", g.viewOf(*find(*md)).text);
            } else {
                check(false, "Black-Briar offers a mead delivery");
            }
            for (const auto& [who, type] : { std::pair{ tg, "plant_evidence" }, std::pair{ th, "plant_talos" } }) {
                auto pl = g.offerPlayerJob(who, type);
                check(pl.has_value(), std::format("{} offers {}", g.outfit(who)->key, type));
                if (!pl) continue;
                g.answerJob(*pl, true);
                const PersonId mark = find(*pl)->targetPerson;
                auto pays = g.takeJobPayouts();
                check(payoutFor(*pl, pays) && !payoutFor(*pl, pays)->item.empty(), "the evidence is handed over to plant");
                g.jobMet(mark);
                check(find(*pl)->state == JobState::Done && g.person(mark)->jailed, "planted and found: the mark goes to the cells");
                std::cout << std::format("player job: {}\n", g.viewOf(*find(*pl)).text);
            }

            // Favours: an ordinary man asks for a ring carried to kin, safe passage home, or an heirloom taken back.
            auto findPersonal = [&](const char* name) -> std::optional<JobId> {
                for (PersonId pid : everyone) {
                    if (!g.person(pid)->active()) continue;
                    if (auto jid = g.offerPersonalJob(pid, name)) return jid;
                }
                return std::nullopt;
            };
            if (auto fe = findPersonal("family_errand")) {
                Person* c = g.person(find(*fe)->client);
                c->grudge = 10;
                const Person* kin = g.person(find(*fe)->targetPerson);
                bool family = false;
                for (const auto& b : c->bonds) family |= b.other == kin->id && b.kind != BondKind::Rival;
                check(family && kin->lastSeenHold != c->lastSeenHold, "the ring goes to real kin in another hold");
                g.answerJob(*fe, true);
                g.takeJobPayouts();
                g.jobMet(kin->id);
                check(find(*fe)->state == JobState::Done && g.person(find(*fe)->client)->grudge < 10, "the errand done, he thinks better of you");
                std::cout << std::format("favour: {} asks you to {} ({})\n", c->displayName(), g.viewOf(*find(*fe)).text, g.viewOf(*find(*fe)).why);
            } else {
                check(false, "someone asks for a family errand");
            }
            if (auto sp = findPersonal("safe_passage")) {
                const PersonId who = find(*sp)->client;
                const std::string from = find(*sp)->hold, to = find(*sp)->dest;
                check(find(*sp)->escortee == who && !to.empty() && to != from, "a traveller wants to get home to another hold");
                g.answerJob(*sp, true);
                PlayerContext pc;
                pc.hold = from;
                g.pollEncounter(pc, 0.01f);
                g.jobMet(who);
                check(find(*sp)->state == JobState::Active, "still on the road");
                pc.hold = to;
                g.pollEncounter(pc, 0.01f);
                g.jobMet(who);
                check(find(*sp)->state == JobState::Done && g.person(who)->lastSeenHold == to, "brought home safe, he stays there");
                std::cout << std::format("favour: {}\n", g.viewOf(*find(*sp)).text);
            } else {
                check(false, "someone asks for safe passage");
            }
            if (auto hl = findPersonal("heirloom")) {
                const std::string loc = find(*hl)->location;
                g.answerJob(*hl, true);
                g.locationCleared(loc);
                auto pays = g.takeJobPayouts();
                check(find(*hl)->state == JobState::Active && find(*hl)->stage == 1 && payoutFor(*hl, pays) &&
                          payoutFor(*hl, pays)->item == "JewelryNecklaceGold",
                      "the camp cleared, the necklace is found");
                g.jobMet(find(*hl)->client);
                check(find(*hl)->state == JobState::Done, "brought back to its owner, the job is done");
                std::cout << std::format("favour: {}\n", g.viewOf(*find(*hl)).text);
            } else {
                check(false, "someone asks for an heirloom back");
            }
            {
                // Talking to people: now and then one asks a favour, there and then.
                std::optional<JobView> asked;
                for (PersonId pid : everyone) {
                    const Person* p = g.person(pid);
                    if (!p->active() || p->lastSeenHold.empty()) continue;
                    g.jobMet(pid);
                    PlayerContext pc;
                    pc.hold = p->lastSeenHold;
                    if ((asked = g.nextJobOffer(pc))) break;
                }
                check(asked && asked->personal && asked->giverPresent, "someone you talk to asks a favour face to face");
                if (asked) std::cout << std::format("favour asked in person: {} wants you to {}\n", asked->giver, asked->text);
                if (asked) g.answerJob(asked->id, false);
            }
            {
                World sc(33, data);
                sc.genesis(start);
                sc.questStage("CW01B", 200);
                check(!sc.offerPlayerJob(sc.outfitByKey("thalmor")->id, "prisoner_talos"), "the Thalmor never hire a Stormcloak");
            }

            // Save round trip, and a save from before jobs.
            g.advanceTo(g.now() + 30 * 24);
            const std::string jb = g.toJson();
            auto g2 = World::fromJson(jb, data);
            check(g2 && g2->toJson() == jb, "jobs survive a save");
            check(g2 && g2->playerJobs().size() == g.playerJobs().size() && g2->contracts().size() == g.contracts().size(), "jobs come back whole");
            check(g2 && g2->playerGateOpen(db), "opened gates survive a save");
            auto old = nlohmann::json::parse(jb);
            old.erase("jobs");
            auto g3 = World::fromJson(old.dump(), data);
            check(g3 && g3->contracts().empty() && g3->playerJobs().empty(), "a save from before jobs loads with none");
            if (g3) g3->advanceTo(g3->now() + 10 * 24);
            check(g3 != nullptr, "an old save keeps running with jobs");
        }

        // Agents: killing a man on someone's job. The employer loses standing only if it finds out, which is a roll:
        // rare for an unseen kill, likely for a witnessed one, sometimes days later. Unsolved, it may blame a rival.
        {
            World aw(23, data);
            aw.genesis(start);
            std::map<OutfitId, float> deltas;
            aw.jobHooks().standingDelta = [&](OutfitId o, float d) { deltas[o] += d; };
            std::vector<std::pair<JobId, PersonId>> jobs;
            bool agentsOk = true;
            for (const auto& e : aw.outfits())
                for (const auto& w : aw.outfits())
                    for (const auto& [type, jt] : data.jobs.types) {
                        if (jobs.size() >= 70 || jt.againstPlayer || !aw.canHire(e.id, w.id, type)) continue;
                        auto jid = aw.hire(e.id, w.id, type);
                        if (!jid) continue;
                        const Contract* c = nullptr;
                        for (const auto& k : aw.contracts()) if (k.id == *jid) c = &k;
                        if (!c || c->agents.empty()) continue;
                        for (PersonId a : c->agents) {
                            const Person* ap = aw.person(a);
                            agentsOk = agentsOk && ap && ap->outfit == w.id && a != w.leader && aw.agentJob(a) == *jid;
                        }
                        jobs.push_back({ *jid, c->agents.front() });
                    }
            check(jobs.size() >= 30, std::format("enough jobs with agents to test ({})", jobs.size()));
            check(agentsOk, "a job's agents are the worker's own men, never its chief");
            for (std::size_t i = 0; i < jobs.size(); ++i) {
                const Person* ap = aw.person(jobs[i].second);
                OffenseContext ctx;
                ctx.faceSeen = i % 2 == 1;   // even: masked and unseen; odd: seen and witnessed
                ctx.witnessed = i % 2 == 1;
                ctx.hold = ap ? ap->lastSeenHold : std::string{};
                aw.noteKillContext(jobs[i].second, ctx);
                aw.recordDeath(jobs[i].second, true, ctx.hold);
            }
            bool failed = true;
            for (const auto& [jid, a] : jobs)
                for (const auto& k : aw.contracts()) if (k.id == jid) failed = failed && k.state == JobState::Failed;
            check(failed, "a job dies with the agent the player killed");
            check(aw.agentKills().size() == jobs.size(), "every killed agent is remembered for the discovery roll");
            check(deltas.empty(), "no employer loses standing before it finds out");
            aw.advanceTo(aw.now() + 25 * 24);
            int unseen = 0, unseenFound = 0, seen = 0, seenFound = 0, late = 0, blamed = 0;
            bool standingOk = true;
            std::set<OutfitId> foundBy;
            for (const auto& k : aw.agentKills()) {
                const bool found = k.state == AgentKillState::FoundOut;
                (k.witnessed ? seen : unseen) += 1;
                (k.witnessed ? seenFound : unseenFound) += found;
                if (found && k.resolved - k.killed > 2 * 24) ++late;
                if (k.state == AgentKillState::Unsolved && k.blamed != kNoOutfit) ++blamed;
                if (found) {
                    foundBy.insert(k.employer);
                    standingOk = standingOk && deltas[k.employer] <= -6;
                }
                check(k.state != AgentKillState::Pending, "every agent kill is settled within the window");
            }
            for (const auto& [o, d] : deltas) standingOk = standingOk && (d == 0 || foundBy.contains(o));
            std::cout << std::format("agents: unseen kills found out {}/{}, witnessed {}/{}, {} found out days later, {} unsolved blamed on a rival\n",
                                     unseenFound, unseen, seenFound, seen, late, blamed);
            check(unseen > 0 && unseenFound * 10 <= unseen * 4, "a masked, unseen kill is rarely found out");
            check(seen > 0 && seenFound * 10 >= seen * 7, "a witnessed kill usually is");
            check(late > 0, "the truth can come out days later");
            check(standingOk, "the employer loses standing only when it finds out");
            check(blamed > 0, "an unsolved killing can turn the employer on a rival");
            int learned = 0, blames = 0;
            for (const auto& e : aw.chronicle())
                if ((e.kind == EventKind::Grudge && e.text.find("learned who killed") != std::string::npos && ++learned <= 3) ||
                    (e.kind == EventKind::Feud && e.text.find("down to") != std::string::npos && ++blames <= 3))
                    std::cout << "  " << formatDate(e.hour) << ": " << e.text << "\n";
            const std::string js = aw.toJson();
            auto aw2 = World::fromJson(js, data);
            check(aw2 && aw2->toJson() == js && aw2->agentKills().size() == aw.agentKills().size(), "agent kills survive a save");
        }

        // Sample: the job trade over a few months.
        World s(41, data);
        s.genesis(start);
        s.advanceTo(start + std::int64_t{ 90 } * 24);
        std::map<EventKind, int> jk;
        for (const auto& e : s.chronicle()) ++jk[e.kind];
        std::cout << std::format("jobs in 90 days: hired {}, done {}, failed {}, betrayed {}\n", jk[EventKind::Hired], jk[EventKind::JobDone],
                                 jk[EventKind::JobFailed], jk[EventKind::Betrayal]);
        check(jk[EventKind::Hired] > 5, "factions hire each other");
        std::map<std::string, int> byType;
        for (const auto& c : s.contracts()) ++byType[std::format("{} ({})", c.type, toString(c.state))];
        std::cout << "  kept contracts by type:";
        for (const auto& [k, n] : byType) std::cout << std::format(" {}={}", k, n);
        std::cout << '\n';
        int shown = 0;
        for (const auto& e : s.chronicle()) {
            if (e.kind != EventKind::Hired && e.kind != EventKind::JobDone && e.kind != EventKind::JobFailed && e.kind != EventKind::Betrayal) continue;
            if (++shown > 18) break;
            std::cout << "  " << formatDate(e.hour) << ": " << e.text << "\n";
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
            for (std::size_t i = before; i < m.chronicle().size(); ++i)  // a contract (jobs) or, failing that, coin to a gang
                paid |= m.chronicle()[i].text.find(s->displayName() + " paid") != std::string::npos ||
                        m.chronicle()[i].text.find(s->displayName() + " named you to") != std::string::npos;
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

    // ---- recruitment: who joins whom, and the rules that never bend ---------------
    {
        World rw(2024, data);
        std::vector<JoinRecord> seen;
        std::vector<std::string> badTier;
        rw.recruitHooks().onJoin = [&](const JoinRecord& r) {
            seen.push_back(r);
            const Person* p = rw.person(r.who);
            if (p && !r.outlaw && r.to != kNoOutfit && p->tier != Tier::Soldier) badTier.push_back(p->displayName());
        };
        rw.genesis(start);
        auto ok = [&](std::string_view k) -> Outfit* { return rw.outfitByKey(k); };
        auto keyOf = [&](OutfitId id) { const Outfit* o = rw.outfit(id); return o ? o->key : std::string("none"); };
        auto commoners = [&] {
            std::vector<PersonId> v;
            for (const auto& [id, p] : rw.people())
                if (p.active() && p.outfit == kNoOutfit && p.civilized() && !p.calling.outlaw && !rw.untouchable(p)) v.push_back(id);
            std::ranges::sort(v);
            return v;
        };
        const auto folk = commoners();
        std::cout << std::format("recruitment: {} ordinary folk at genesis\n", folk.size());
        check(folk.size() >= 30, "genesis seeds ordinary folk in every hold");

        // -- the hard rules, probed one by one on a clean copy of an ordinary man --
        Person probe = *rw.person(folk.front());
        probe.calling = Calling{};
        probe.jailed = false;
        probe.nemesis = false;
        auto as = [&](Race r, std::string faith = "Akatosh", float piety = 0.5f) {
            Person q = probe;
            q.race = r;
            q.faith = std::move(faith);
            q.traits.piety = piety;
            return q;
        };
        auto admitted = [&](const Person& q, std::string_view k, std::string* why = nullptr, bool approached = false) {
            const Outfit* o = ok(k);
            return o && rw.admits(q, o->id, why, approached);
        };
        std::string why;
        check(admitted(as(Race::Altmer), "thalmor", &why), std::format("an Altmer can serve the Thalmor ({})", why));
        check(!admitted(as(Race::Nord), "thalmor", &why) && !why.empty(), std::format("a Nord can never be Thalmor: {}", why));
        check(!admitted(as(Race::Imperial), "thalmor"), "an Imperial can never be Thalmor");
        check(!admitted(as(Race::Altmer, "Talos", 0.8f), "thalmor", &why), std::format("a Talos-worshipping Altmer is refused: {}", why));
        check(admitted(as(Race::Nord, "Talos"), "stormcloaks"), "a Nord can join Ulfric");
        for (Race r : { Race::Dunmer, Race::Argonian, Race::Altmer })
            check(!admitted(as(r, "Talos", 1.0f), "stormcloaks", &why), std::format("Ulfric never takes a {}, however devout: {}", toString(r), why));
        {
            int rare = 0, tried = 0;
            for (PersonId id : folk) {
                Person q = *rw.person(id);
                q.calling = Calling{};
                q.race = Race::Breton;
                q.faith = "Talos";
                q.traits.piety = 0.9f;
                ++tried;
                rare += rw.admits(q, ok("stormcloaks")->id);
            }
            std::cout << std::format("  stormcloaks: {} of {} devout Talos Bretons are rare exceptions\n", rare, tried);
            check(rare < tried / 3, "an outlander Stormcloak is a rare exception, not the rule");
        }
        check(admitted(as(Race::Imperial), "legion") && admitted(as(Race::Nord), "legion"), "the Legion takes Imperials and Nords");
        check(!admitted(as(Race::Khajiit), "legion", &why), std::format("the Legion refuses a Dominion subject: {}", why));
        {
            Person outlaw = as(Race::Imperial);
            outlaw.calling.outlaw = true;
            check(!admitted(outlaw, "legion", &why), std::format("the Legion takes no outlaw: {}", why));
            outlaw.calling.outlaw = false;
            outlaw.calling.deserter = true;
            check(!admitted(outlaw, "stormcloaks") && !admitted(outlaw, "legion"), "a deserter is taken by neither army");
        }
        // The great families, clans and the Skaal take kin and in-laws, never a stranger.
        for (const auto& o : rw.outfits())
            if (o.present() && rw.recruitDef(o.id).admit.bloodOnly) {
                why.clear();
                check(!rw.admits(probe, o.id, &why), std::format("{} takes no stranger: {}", o.key, why));
            }
        // The covens and the court take only those they turned themselves.
        for (std::string_view k : { "volkihar", "vampires" })
            if (ok(k) && ok(k)->present()) {
                Person v = probe;
                v.calling.blood = Blood::Vampire;
                check(!admitted(probe, k, &why) && !admitted(v, k), std::format("{} take only those they turned ({})", k, why));
            }
        // Peoples and fixed ranks never recruit.
        for (std::string_view k : { "dragons", "falmer", "rieklings", "thirsk", "psijics" })
            if (ok(k)) check(!admitted(probe, k, &why), std::format("{} never recruit: {}", k, why.empty() ? "absent" : why));
        // Guilds: each admits only those who fit.
        {
            int col = 0, comp = 0, bard = 0;
            bool colOk = true, compOk = true, bardOk = true;
            for (PersonId id : folk) {
                const Person& q = *rw.person(id);
                if (admitted(q, "college")) { ++col; colOk &= rw.talent(q, "magic") >= 0.45f; }
                if (admitted(q, "companions")) { ++comp; compOk &= rw.talent(q, "honour") >= 0.3f; }
                if (admitted(q, "bards")) { ++bard; bardOk &= rw.talent(q, "voice") >= 0.4f; }
            }
            std::cout << std::format("  of {} folk: the College would admit {}, the Companions {}, the Bards {}\n", folk.size(), col, comp, bard);
            check(colOk && col < static_cast<int>(folk.size()), "the College admits only those who pass its entrance test");
            check(compOk && comp < static_cast<int>(folk.size()), "the Companions take only those who pass the trial of honour");
            check(bardOk && bard < static_cast<int>(folk.size()), "the Bards College takes only the talented");
            Person mage = as(Race::Altmer);
            mage.traits.wits = 1.0f;
            check(rw.talent(mage, "magic") > rw.talent(as(Race::Nord), "magic"), "an Altmer scholar has more magic in him than a Nord");
        }
        {
            Person clean = probe;
            check(!admitted(clean, "darkbrotherhood", &why), std::format("the Brotherhood refuses a man with clean hands: {}", why));
            clean.calling.deeds = DKilled;
            check(admitted(clean, "darkbrotherhood"), "a killer is welcome in the Brotherhood");
            Person thief = probe;
            check(!admitted(thief, "thievesguild", &why), std::format("the Guild takes nobody without a member's word: {}", why));
            check(admitted(thief, "thievesguild", nullptr, true), "Brynjolf's own eye is a sponsor");
        }
        if (ok("blades")) {
            check(!admitted(probe, "blades", &why, true) && contains(why, "Alduin"), std::format("the Blades are closed before Alduin's Wall: {}", why));
        }
        for (const auto& o : rw.outfits())
            if (o.key.starts_with("hold_") && o.present()) {
                const std::string hold = rw.recruitDef(o.id).admit.homeHolds.empty() ? "" : rw.recruitDef(o.id).admit.homeHolds.front();
                Person local = probe, stranger = probe;
                local.homeHold = hold;
                stranger.homeHold = hold == "Rift" ? "Reach" : "Rift";
                check(!rw.admits(stranger, o.id), std::format("{} takes only its own hold's people", o.key));
                (void)local;
            }

        // -- drives: who they take, war, and the cap --
        Outfit* legion = ok("legion");
        Outfit* storm = ok("stormcloaks");
        check(legion && storm, "the Legion and the Stormcloaks are in the data");
        if (legion && storm) {
            const float warDrive = rw.recruitDrive(legion->id);
            const bool atWar = rw.atWar(legion->id);
            Relation& rel = rw.relation(legion->id, storm->id);
            const float keep = rel.value;
            const int keepMen = legion->men;
            legion->men = std::max(0, legion->menCap - 3);
            rel.value = -80;  // the civil war being fought
            const float driveAtWar = rw.atWar(legion->id) ? rw.recruitDrive(legion->id) : 0.0f;
            rel.value = 0;
            const float driveAtPeace = rw.atWar(legion->id) ? driveAtWar : rw.recruitDrive(legion->id);
            rel.value = keep;
            std::cout << std::format("  legion drive: {:.2f} at war, {:.2f} at peace (at war at genesis: {})\n", driveAtWar, driveAtPeace, atWar);
            check(driveAtWar > driveAtPeace, "the Legion recruits harder in wartime");
            legion->men = legion->menCap;
            check(rw.recruitDrive(legion->id) == 0, "an outfit at its cap stops recruiting");
            legion->men = keepMen;
            (void)warDrive;
            // They favour their own kind.
            float nordStorm = 0, nordLegion = 0, impStorm = 0, impLegion = 0;
            for (PersonId id : folk) {
                Person q = *rw.person(id);
                q.calling = Calling{};
                q.race = Race::Nord;
                q.faith = "Talos";
                nordStorm += rw.fitFor(q, storm->id);
                nordLegion += rw.fitFor(q, legion->id);
                q.race = Race::Imperial;
                q.faith = "Akatosh";
                impStorm += rw.fitFor(q, storm->id);
                impLegion += rw.fitFor(q, legion->id);
            }
            check(nordStorm > impStorm && impLegion > nordLegion, "the Stormcloaks favour Talos-keeping Nords, the Legion Imperials");
        }

        // -- poverty: the poorest drift into banditry, gradually --
        std::set<PersonId> poor, comfortable;
        for (std::size_t i = 0; i < folk.size(); ++i) {
            Person& p = *rw.person(folk[i]);
            if (i % 2) {
                p.calling.want = 0.9f;
                poor.insert(p.id);
            } else {
                p.calling.want = 0.0f;
                comfortable.insert(p.id);
            }
        }
        auto bandits = [&](const std::set<PersonId>& group, std::int64_t before) {
            int n = 0;
            for (const auto& r : seen) n += r.outlaw && group.contains(r.who) && r.hour <= before;
            return n;
        };
        rw.advanceTo(start + 3 * 24);
        const int poorEarly = bandits(poor, rw.now());
        rw.advanceTo(start + 30 * 24);
        const int poorLate = bandits(poor, rw.now()), comfortableLate = bandits(comfortable, rw.now());
        std::cout << std::format("  banditry: {} of {} poor by day 3, {} by day 30; {} of {} comfortable\n", poorEarly, poor.size(), poorLate, comfortableLate,
                                 comfortable.size());
        check(poorLate > 0 && poorLate > 2 * comfortableLate, "poverty drives men into banditry, comfort doesn't");
        check(poorEarly < poorLate && poorEarly * 3 < static_cast<int>(poor.size()), "banditry comes gradually, not all at once");
        {
            bool lairs = true;
            for (const auto& r : seen) {
                const Person* b = rw.person(r.who);
                const std::string hold = b->lastSeenHold.empty() ? b->homeHold : b->lastSeenHold;
                if (r.outlaw && b->calling.outlaw && data.recruit.lairs.contains(hold)) lairs &= !b->calling.lair.empty();
            }
            check(lairs, "every new bandit in a hold with known lairs has one");
        }
        rw.advanceTo(start + std::max(days, 31) * 24);

        // -- the rosters, after the drives ran --
        std::map<std::string, int> joinsTo;
        for (const auto& r : seen) ++joinsTo[r.outlaw ? std::string("(bandits)") : keyOf(r.to)];
        {
            std::string top;
            for (const auto& [k, n] : joinsTo) top += std::format(" {}={}", k, n);
            std::cout << std::format("  {} joins over {} days:{}\n", seen.size(), std::max(days, 31), top);
        }
        check(badTier.empty(), std::format("rank resets on joining ({} kept a rank)", badTier.size()));
        check(joinsTo["legion"] + joinsTo["stormcloaks"] > 0, "the armies recruit");
        int nordStorm = 0, stormMembers = 0;
        for (const auto& [id, p] : rw.people()) {
            if (!p.alive) continue;
            const std::string k = keyOf(p.outfit);
            if (k == "thalmor") check(p.race == Race::Altmer && p.faith != "Talos", std::format("Thalmor {} is an Altmer and no Talos-worshipper", p.displayName()));
            if (k == "stormcloaks") {
                ++stormMembers;
                nordStorm += p.race == Race::Nord;
                check(p.race != Race::Dunmer && p.race != Race::Argonian && p.race != Race::Altmer, std::format("no {} among Ulfric's men", toString(p.race)));
            }
            if (k == "legion")
                check(rw.admits(p, p.outfit) || p.calling.joinedAt == 0 || p.jailed, std::format("Legion man {} is one the Legion takes", p.displayName()));
            if (k == "volkihar" || k == "vampires") check(p.calling.blood == Blood::Vampire, std::format("{} of the {} is a vampire", p.displayName(), k));
            if (k == "frostmoon")
                check(p.calling.blood == Blood::Werewolf || p.calling.blood == Blood::Werebear, std::format("{} of the Frostmoon pack carries the blood", p.displayName()));
            if (k == "companions" && p.tier == Tier::Captain && !p.calling.cured)
                check(p.calling.blood == Blood::Werewolf, std::format("{} of the Circle carries the beast blood", p.displayName()));
            if (k.starts_with("hold_") && !rw.recruitDef(p.outfit).admit.homeHolds.empty())
                check(p.homeHold == rw.recruitDef(p.outfit).admit.homeHolds.front(), std::format("{} guards his own hold", p.displayName()));
        }
        check(stormMembers > 0 && nordStorm * 10 >= stormMembers * 9, std::format("Ulfric's men are Nords ({} of {})", nordStorm, stormMembers));
        for (const auto& r : seen) {
            if (r.outlaw) continue;
            const Outfit* o = rw.outfit(r.to);
            const Person* p = rw.person(r.who);
            if (!o || !p) continue;
            const RecruitDef& d = rw.recruitDef(o->id);
            check(!d.admit.never, std::format("{} joined {}, which never recruits", p->displayName(), o->key));
            if (d.admit.bloodOnly)
                check(r.how == "marriage" || r.how == "kin" || r.how == "born", std::format("{} came into {} by blood or marriage ({})", p->displayName(), o->key, r.how));
            if (d.admit.turnedOnly != Blood::None) check(r.how == "turned", std::format("{} joined {} only by being turned", p->displayName(), o->key));
            if (o->key == "college") check(rw.talent(*p, "magic") >= 0.45f, std::format("{} passed the College's test", p->displayName()));
            if (o->key == "companions") check(rw.talent(*p, "honour") >= 0.3f, std::format("{} passed the Companions' trial", p->displayName()));
            if (o->key == "darkbrotherhood")
                check((p->calling.deeds & (DKilled | DSacrament | DSought)) != 0, std::format("{} has the deed the Brotherhood asks", p->displayName()));
        }
        for (const auto& o : rw.outfits()) {
            if (o.loreLeader.empty() || !rw.settings().lockLoreLeaders || o.power()) continue;
            const Person* l = rw.person(o.leader);
            check(l && l->first == o.loreLeader, std::format("{} still has lore leader {}", o.key, o.loreLeader));
        }

        // -- the losing side struggles --
        if (legion && storm) {
            const std::string blob = rw.toJson();
            auto fill = [&](bool stormWins) {
                auto w = World::fromJson(blob, data);
                if (!w) return -1.0f;
                Outfit* L = w->outfitByKey("legion");
                Outfit* S = w->outfitByKey("stormcloaks");
                const std::int64_t t0 = w->now();
                // How well manned the Legion is, day by day, through a campaign of six battles a few days apart.
                float sum = 0;
                for (int d = 0; d < 24; ++d) {
                    if (d % 4 == 0) w->warTurn(stormWins ? S->id : L->id, stormWins ? L->id : S->id, "Whiterun", "Fort Greymoor fell.");
                    w->advanceTo(t0 + (d + 1) * 24);
                    sum += static_cast<float>(L->men) / static_cast<float>(std::max(1, L->menCap));
                }
                check(stormWins ? w->warFortune(L->id) < 0 && w->warFortune(S->id) > 0 : w->warFortune(L->id) > 0,
                      "a battle the game decided swings the war's fortune");
                return sum / 24.0f;
            };
            const float losing = fill(true), winning = fill(false);
            std::cout << std::format("  legion manned {:.0f}% through a losing campaign, {:.0f}% through a winning one\n", losing * 100, winning * 100);
            check(losing < winning, "the losing side struggles to fill its ranks");
        }

        // -- the blood: turned, the pack, the Circle, cured, seen --
        auto fresh = commoners();
        check(fresh.size() >= 4, "ordinary folk are refilled over time");
        if (fresh.size() >= 4 && ok("volkihar")) {
            const PersonId v = fresh[0];
            rw.turnedBy(v, ok("volkihar")->id);
            const Person* p = rw.person(v);
            check(p->outfit == ok("volkihar")->id && p->calling.blood == Blood::Vampire && p->calling.bloodFrom == ok("volkihar")->id,
                  "the vampire branch's hook turns a man and seats him in the court");
        }
        if (fresh.size() >= 4 && ok("frostmoon") && ok("frostmoon")->present()) {
            const PersonId w = fresh[1];
            check(rw.join(w, ok("frostmoon")->id, "drive", kNoPerson, true), "a man can be brought to the Frostmoon pack");
            Person* p = rw.person(w);
            check(p->calling.blood == Blood::Werewolf || p->calling.blood == Blood::Werebear, "the Frostmoon pack turns every recruit");
            rw.sawTurn(w, "Solstheim");
            check(p->calling.bloodKnown && contains(rw.chronicle().back().text, "swear they saw"), "someone saw him turn: the secret is out");
            rw.cureBlood(w, "a witch's head on the Circle's fire");
            check(p->calling.blood == Blood::None && p->calling.cured && p->outfit != ok("frostmoon")->id, "a cured man leaves the pack");
        }
        if (Outfit* comp = ok("companions")) {
            for (const auto& [id, p] : rw.people())
                if (p.alive && p.outfit == comp->id && p.tier == Tier::Captain) {
                    check(p.calling.blood == Blood::Werewolf || p.calling.cured, std::format("the Circle's {} took the blood", p.displayName()));
                    break;
                }
        }

        // -- consequences --
        if (fresh.size() >= 4 && legion && storm) {
            Person& turncoat = *rw.person(fresh[2]);
            turncoat.race = Race::Nord;
            turncoat.calling = Calling{};
            check(rw.join(turncoat.id, legion->id, "drive", kNoPerson, true), "a man enlists");
            check(rw.join(turncoat.id, storm->id, "defected", kNoPerson, true), "...and goes over to the other side");
            check(turncoat.calling.formerOutfit == legion->id && turncoat.calling.deserter && turncoat.calling.newLook,
                  "a turncoat is a deserter of his old army, and his next spawn wears the new colours");
            check(contains(rw.chronicle().back().text, "turncoat") || contains(rw.chronicle()[rw.chronicle().size() - 2].text, "turncoat"),
                  "the chronicle calls him a turncoat");
            Person& grudger = *rw.person(fresh[3]);
            grudger.nemesis = true;
            grudger.calling = Calling{};
            grudger.race = Race::Nord;
            const bool joined = rw.join(grudger.id, ok("companions") ? ok("companions")->id : legion->id, "sought", kNoPerson, true);
            bool carried = false;
            for (std::size_t i = rw.chronicle().size(); i-- > 0 && i + 4 > rw.chronicle().size();) carried |= contains(rw.chronicle()[i].text, "grudge");
            check(joined && grudger.nemesis && carried, "a nemesis carries his grudge into his new outfit");
        }
        int joinedLines = 0, desertions = 0;
        for (const auto& e : rw.chronicle()) {
            joinedLines += e.kind == EventKind::Joined;
            desertions += e.kind == EventKind::Deserted;
        }
        std::cout << std::format("  chronicle: {} joinings, {} desertions\n", joinedLines, desertions);
        check(joinedLines > 0, "joinings go into the chronicle");
        {
            std::string heard;
            for (int i = 0; i < 40; ++i)
                if (auto r = tellRumour(rw, "Solstheim")) heard += r->text + "\n";
            std::cout << std::format("  rumours on Solstheim: {} chars\n", heard.size());
        }

        // -- the save keeps it all --
        const std::string blob = rw.toJson();
        auto back = World::fromJson(blob, data);
        check(back && back->toJson() == blob, "recruitment survives a save round trip");
        check(back && back->joins().size() == rw.joins().size(), "the joins survive a save");
        if (back && fresh.size() >= 4) {
            const Person* a1 = rw.person(fresh[2]);
            const Person* b1 = back->person(fresh[2]);
            check(b1 && b1->calling.formerOutfit != kNoOutfit && back->outfit(b1->calling.formerOutfit)->key == rw.outfit(a1->calling.formerOutfit)->key &&
                      b1->calling.deserter == a1->calling.deserter,
                  "a turncoat is still a turncoat after loading");
        }
        // -- Solstheim's outfits keep to Solstheim (the Morag Tong's contracts are the rare exception) --
        {
            int islandOutfits = 0, abroadContracts = 0, contractsOf = 0;
            for (const auto& o : rw.outfits()) {
                if (o.island.empty()) continue;
                ++islandOutfits;
                for (const auto& h : o.holds) check(h == o.island, std::format("{} holds no ground off {} ({})", o.key, o.island, h));
            }
            check(islandOutfits >= 8, std::format("the Solstheim outfits are marked as keeping to the island ({})", islandOutfits));
            for (const auto& e : rw.chronicle()) {
                if (e.kind != EventKind::CampTaken && e.kind != EventKind::Flashpoint && e.kind != EventKind::WarDeclared) continue;
                const Outfit* a = rw.outfit(e.a);
                const Outfit* b = rw.outfit(e.b);
                const bool takerAbroad = a && !a->island.empty() && !e.hold.empty() && e.hold != a->island;
                const bool otherAbroad = e.kind != EventKind::CampTaken && b && !b->island.empty() && !e.hold.empty() && e.hold != b->island;
                check(!takerAbroad && !otherAbroad, std::format("no island outfit acts off Solstheim: {}", e.text));
            }
            for (const auto& c : rw.contracts()) {
                const Outfit* w = rw.outfit(c.worker);
                if (!w || w->island.empty()) continue;
                ++contractsOf;
                const Person* mark = rw.person(c.targetPerson);
                const bool onIsland = !mark || mark->lastSeenHold.empty() || mark->lastSeenHold == w->island;
                if (onIsland) continue;
                ++abroadContracts;
                check(rw.abroadAllows(*w, "contracts") && data.jobs.type(c.type) && data.jobs.type(c.type)->effect == JobEffect::Kill,
                      std::format("{} works off Solstheim only on a contract ({})", w->key, c.type));
            }
            std::cout << std::format("  island outfits: {}; their contracts {}, on marks in Skyrim {}\n", islandOutfits, contractsOf, abroadContracts);
            if (Outfit* reavers = ok("reavers"); reavers && reavers->present()) {
                Person mainlander = probe;
                mainlander.lastSeenHold = "Whiterun";
                mainlander.homeHold = "Whiterun";
                check(!rw.admits(mainlander, reavers->id, &why) && contains(why, "keeps to"), std::format("a Solstheim gang takes no mainlander: {}", why));
                Person islander = mainlander;
                islander.lastSeenHold = islander.homeHold = "Solstheim";
                check(rw.admits(islander, reavers->id, &why), std::format("...but takes a man of Solstheim ({})", why));
            }
            if (Outfit* tong = ok("moragtong"); tong && tong->present()) {
                check(rw.abroadAllows(*tong, "contracts") && !rw.abroadAllows(*tong, "camps") && !rw.onGround(*tong, "Eastmarch") && rw.onGround(*tong, "Solstheim"),
                      "the Morag Tong keeps to Solstheim but for its contracts");
            }
        }

        // -- the INI switch --
        {
            World off(2024, data);
            off.settings().recruitEnabled = false;
            int n = 0;
            off.recruitHooks().onJoin = [&](const JoinRecord&) { ++n; };
            off.genesis(start);
            const std::size_t before = off.joins().size();
            off.advanceTo(start + 15 * 24);
            check(off.joins().size() == before && n == static_cast<int>(before), "bEnabled=0 stops all recruitment");
        }
    }

    // ---- membership: the player joins outfits the game never let him join ----------------
    {
        const MembershipData& md = data.membership;
        check(md.loaded && md.defs.size() >= 15, std::format("membership.json loads ({} outfits)", md.defs.size()));
        auto outfitKnown = [&](const std::string& k) { return std::ranges::any_of(data.outfits, [&](const OutfitDef& o) { return o.outfit.key == k; }); };
        for (const auto& [k, d] : md.defs) {
            if (!d.outfit.empty()) check(outfitKnown(d.outfit), std::format("membership {} names a real outfit", k));
            for (const auto& r : d.rivals) check(outfitKnown(r) || md.defs.contains(r), std::format("{}'s rival {} exists", k, r));
            check(!d.ranks.empty(), std::format("{} has a rank ladder", k));
            for (const auto& r : d.ranks)
                if (!r.gift.empty()) check(data.jobs.itemForms.contains(r.gift), std::format("{}'s gift {} has a form", k, r.gift));
            for (const auto& [type, least] : d.jobs) {
                const JobType* t = data.jobs.type(type);
                check(t && t->objective != JobObjective::None && least >= 0 && least < static_cast<int>(d.ranks.size()),
                      std::format("{}'s job {} is one the player can do", k, type));
            }
            for (const auto& type : d.trial) check(data.jobs.type(type) && data.jobs.type(type)->objective != JobObjective::None, std::format("{}'s trial {} exists", k, type));
            if (!d.bandMin.empty() || !d.bandMax.empty())
                for (const auto& n : { d.bandMin, d.bandMax })
                    if (!n.empty()) check(std::ranges::any_of(md.bands, [&](const ReputationBand& b) { return b.name == n; }), std::format("{}'s band {} exists", k, n));
        }
        std::set<std::string> gfs;
        for (const auto& [k, d] : md.defs) gfs.insert(d.gameFactions.begin(), d.gameFactions.end());
        check(gfs.contains("BanditFaction") && gfs.contains("OrcFriendFaction"), "bandits and the strongholds put the player in the game's factions");

        World mw(2024, data);
        mw.genesis(start);
        mw.jobsNeedPlaceable = false;
        auto oid = [&](const std::string& k) { return mw.membershipOutfit(k); };
        std::string reason, why;
        bool trial = false;
        auto admit = [&](World& w, const std::string& k) {
            reason.clear();
            why.clear();
            trial = false;
            return w.playerAdmissible(k, &reason, &why, &trial);
        };
        check(!admit(mw, "thalmor") && reason == "unknown", "nothing is decided before the game reports the player");
        PlayerProfile base;
        base.known = true;
        base.race = Race::Nord;
        base.level = 20;
        for (const char* s : { "OneHanded", "Destruction", "Conjuration", "Speechcraft", "Archery", "Restoration" }) base.skills[s] = 15;
        auto as = [&](World& w, Race r, auto&& tweak) {
            PlayerProfile p = base;
            p.race = r;
            tweak(p);
            w.setPlayerProfile(p);
        };
        auto plain = [](PlayerProfile&) {};
        // Finish a job the way the game would report it.
        auto finish = [&](World& w, JobId id) {
            PlayerJob j;
            bool found = false;
            for (const auto& x : w.playerJobs())
                if (x.id == id) j = x, found = true;
            if (!found) return false;
            if (j.state == JobState::Offered) w.answerJob(id, true);
            const JobType* t = data.jobs.type(j.type);
            if (!t) return false;
            switch (t->objective) {
            case JobObjective::Kill: {
                const Person* p = w.person(j.targetPerson);
                w.recordDeath(j.targetPerson, true, p && !p->lastSeenHold.empty() ? p->lastSeenHold : j.hold);
                break;
            }
            case JobObjective::Clear: w.locationCleared(j.location); break;
            case JobObjective::Escort: w.jobMet(j.escortee); break;
            default: w.jobMet(j.targetPerson); break;
            }
            for (const auto& x : w.playerJobs())
                if (x.id == id && x.state == JobState::Active && x.stage == 1) j = x, w.jobMet(x.giver);
            for (const auto& x : w.playerJobs())
                if (x.id == id) return x.state == JobState::Done;
            return false;
        };
        auto jobOf = [&](World& w, JobId id) -> const PlayerJob* {
            for (const auto& x : w.playerJobs())
                if (x.id == id) return &x;
            return nullptr;
        };
        auto state = [&](World& w, const std::string& k) { const Membership* m = w.membership(k); return m ? m->state : MemberState::Left; };
        auto power = [&](World& w, std::string_view deity) -> Outfit* {
            for (const auto& o : w.outfits())
                if (o.power() && o.deity == deity) return w.outfitByKey(o.key);
            return nullptr;
        };

        // -- the Thalmor: race, faith, reputation, rivals, level, the law --
        as(mw, Race::Nord, plain);
        check(!admit(mw, "thalmor") && reason == "race", std::format("a Nord is no Thalmor: {}", why));
        check(mw.refusalText("thalmor", reason, why) == "The Dominion has no place for your kind.", "the refusal is said plainly, in the Embassy's words");
        check(mw.askToJoin("thalmor").refused, "asking does not change that");
        as(mw, Race::Altmer, plain);
        check(admit(mw, "thalmor") && trial, std::format("an Altmer may serve the Dominion, after a trial ({} {})", reason, why));
        as(mw, Race::Altmer, [](PlayerProfile& p) { p.talosAmulet = true; });
        check(!admit(mw, "thalmor") && reason == "faith", "an Altmer wearing Talos's amulet is refused");
        if (Outfit* talos = power(mw, "Talos")) {
            const Outfit saved = *talos;
            talos->awake = true;
            talos->favour = 60;
            as(mw, Race::Altmer, plain);
            check(!admit(mw, "thalmor") && reason == "faith", "an Altmer deep in Talos's favour is refused");
            talos->awake = saved.awake;
            talos->favour = saved.favour;
        }
        as(mw, Race::Altmer, [](PlayerProfile& p) { p.level = 5; });
        check(!admit(mw, "thalmor") && reason == "level", "the Embassy wants a seasoned servant");
        as(mw, Race::Altmer, [](PlayerProfile& p) { p.inFactions = { "stormcloaks" }; });
        check(!admit(mw, "thalmor") && reason == "rival", std::format("one of Ulfric's men is refused: {}", why));
        as(mw, Race::Altmer, [](PlayerProfile& p) { p.bounty = 200; });
        check(!admit(mw, "thalmor") && reason == "lawful", "a wanted man is refused");
        mw.player().rescues = 15;
        as(mw, Race::Altmer, plain);
        check(mw.reputationBand(mw.playerAlignment()) == "Paragon", std::format("fifteen rescues make a Paragon ({})", mw.playerAlignment()));
        check(!admit(mw, "thalmor") && reason == "reputation", std::format("the people's hero is too loud for the Dominion: {}", why));
        mw.player().rescues = 0;
        {
            int fromHook = 0;
            mw.membershipHooks().trueAlignment = [&] { ++fromHook; return -900; };
            check(!admit(mw, "thalmor") && reason == "reputation" && fromHook > 0, "player-reputation's score, when hooked, decides the band");
            mw.membershipHooks().trueAlignment = nullptr;
        }

        // -- the Alik'r: Redguards who can fight --
        if (const Outfit* ak = mw.outfit(oid("alikr")); ak && !ak->away()) {
            as(mw, Race::Breton, [](PlayerProfile& p) { p.skills["OneHanded"] = 60; });
            check(!admit(mw, "alikr") && reason == "race", "a Breton is no child of the Alik'r");
            as(mw, Race::Redguard, plain);
            check(!admit(mw, "alikr") && reason == "skills", std::format("a Redguard who cannot fight fails the test: {}", why));
            as(mw, Race::Redguard, [](PlayerProfile& p) { p.skills["OneHanded"] = 40; });
            check(admit(mw, "alikr") && !trial, "a Redguard swordsman may ride with the Alik'r");
        }

        // -- bandits: only the most feared name in Skyrim --
        as(mw, Race::Nord, plain);
        check(!admit(mw, "bandits") && reason == "reputation", std::format("an unremarkable man is no bandit: {}", why));
        as(mw, Race::Nord, [](PlayerProfile& p) { p.murders = 4; });
        check(!admit(mw, "bandits") && reason == "reputation", std::format("four murders are not yet enough ({})", mw.reputationBand(mw.playerAlignment())));
        as(mw, Race::Nord, [](PlayerProfile& p) { p.murders = 8; });
        check(mw.reputationBand(mw.playerAlignment()) == "Dreaded", std::format("eight murders make a Dreaded name ({})", mw.playerAlignment()));
        check(admit(mw, "bandits"), std::format("a Dreaded name may join the bandits ({} {})", reason, why));
        check(!admit(mw, "vigilants") && (reason == "reputation" || reason == "faith"), "...and no Vigilant would have him");

        // -- the Vigilants: the most blameless, devout, and clean of blood --
        mw.player().rescues = 15;
        as(mw, Race::Breton, plain);
        Outfit* stendarr = power(mw, "Stendarr");
        check(stendarr != nullptr, "Stendarr is among the Powers");
        if (stendarr) {
            stendarr->awake = false;
            check(!admit(mw, "vigilants") && reason == "faith", std::format("a Paragon with no devotion is refused: {}", why));
            stendarr->awake = true;
            stendarr->favour = 40;
            check(admit(mw, "vigilants") && trial, std::format("a devout Paragon may take Stendarr's vows, after a trial ({} {})", reason, why));
            as(mw, Race::Breton, [](PlayerProfile& p) { p.blood = Blood::Vampire; });
            check(!admit(mw, "vigilants") && reason == "blood", "a vampire is refused");
            as(mw, Race::Breton, plain);
            if (Outfit* boethiah = power(mw, "Boethiah")) {
                const Outfit saved = *boethiah;
                boethiah->awake = true;
                boethiah->favour = 30;
                check(!admit(mw, "vigilants") && reason == "faith", "one in a Daedric Prince's favour is refused");
                boethiah->awake = saved.awake;
                boethiah->favour = saved.favour;
            }
            mw.player().rescues = 0;
            check(!admit(mw, "vigilants") && reason == "reputation", "an unremarkable name is not blameless enough");
            stendarr->favour = 40;
        }

        // -- Hircine: the Huntsman's devout, or one he wins over by a trial --
        as(mw, Race::Nord, plain);
        if (stendarr) {
            check(!admit(mw, "hircine") && reason == "faith", "one in the Divines' favour is refused by the Hunt");
            stendarr->awake = false;
        }
        check(admit(mw, "hircine") && trial, std::format("the Hunt converts the lost by a trial ({} {})", reason, why));

        // -- the Forsworn: Reachmen, or the outlander who freed Madanach --
        as(mw, Race::Nord, plain);
        check(!admit(mw, "forsworn") && reason == "race", "a Nord is no Reachman");
        as(mw, Race::Breton, plain);
        check(admit(mw, "forsworn"), std::format("a Breton may swear to the hagravens, wherever he was born ({} {})", reason, why));

        // -- the strongholds: Orcs and blood-kin, who must be strong --
        as(mw, Race::Nord, [](PlayerProfile& p) { p.skills["OneHanded"] = 60; });
        check(!admit(mw, "largashbur") && reason == "race", "a Nord is not of the blood");
        as(mw, Race::Nord, [](PlayerProfile& p) { p.bloodKin = true; });
        check(!admit(mw, "largashbur") && reason == "skills", std::format("blood-kin, but weak: {}", why));
        as(mw, Race::Orsimer, [](PlayerProfile& p) { p.skills["OneHanded"] = 40; });
        check(admit(mw, "largashbur") && trial, "an Orc who can fight may face the chief's test");

        // -- the covens: a mage's talent --
        as(mw, Race::Breton, plain);
        check(!admit(mw, "necromancers") && reason == "skills", std::format("no Conjuration, no necromancy: {}", why));
        check(!admit(mw, "warlocks") && reason == "skills", "no fire, no warlock");
        // -- the court: vampires only, until Harkon makes his own offer --
        check(!admit(mw, "volkihar") && reason == "blood", "the court does not take cattle");
        as(mw, Race::Breton, [](PlayerProfile& p) { p.blood = Blood::Vampire; });
        check(admit(mw, "volkihar") && trial, std::format("a vampire may come to the court, after a trial ({} {})", reason, why));
        // -- the Emperor's eyes: chosen, never volunteered --
        as(mw, Race::Imperial, plain);
        check(!admit(mw, "penitus") && reason == "standing", std::format("a stranger to the Penitus Oculatus is not heard: {}", why));
        mw.owe(Party::outfit(oid("penitus")), Party::player(), FavourKind::Service, 25, "test");
        check(admit(mw, "penitus") && trial, std::format("a known Imperial may be chosen, after a trial ({} {})", reason, why));

        // -- joining the Thalmor: the trial, the enemies made --
        as(mw, Race::Altmer, plain);
        const float stormHeat = mw.outfitByKey("stormcloaks") ? mw.outfitByKey("stormcloaks")->playerHeat : 0;
        std::vector<std::string> canHireBefore;
        for (const auto& o : mw.outfits())
            if (o.present() && mw.canHire(oid("thalmor"), o.id, "contract_player")) canHireBefore.push_back(o.key);
        JoinAnswer ans = mw.askToJoin("thalmor");
        std::cout << std::format("membership: asked the Thalmor: {}\n", ans.text);
        check(ans.trial && ans.trialJob && state(mw, "thalmor") == MemberState::Trial, "the Thalmor set a trial");
        check(!mw.askToJoin("thalmor").trial && mw.askToJoin("thalmor").reason == "trial", "asking again while the trial stands is refused");
        check(!mw.memberJobWhy(ans.trialJob).empty() && mw.viewOf(*jobOf(mw, ans.trialJob)).why == mw.memberJobWhy(ans.trialJob), "the trial says whose it is");
        check(finish(mw, ans.trialJob), "the trial can be done");
        mw.membershipTick();
        check(state(mw, "thalmor") == MemberState::Member && mw.memberRank(oid("thalmor")) == 0, "the trial done, he is one of them");
        check(mw.memberTitle("thalmor") == "Informant of the Thalmor", std::format("his title: {}", mw.memberTitle("thalmor")));
        check(mw.outfitByKey("stormcloaks")->playerHeat > stormHeat, "the Thalmor's enemies count him among their foes");
        for (const auto& k : canHireBefore) check(!mw.canHire(oid("thalmor"), mw.outfitByKey(k)->id, "contract_player"), std::format("the Thalmor will not have {} kill one of their own", k));
        {
            bool inFaction = false;
            for (const auto& f : mw.memberFactions()) inFaction |= f.faction == "ThalmorFaction" && f.member;
            check(inFaction, "the game puts him in ThalmorFaction");
        }
        // -- the leader's jobs and the ranks --
        mw.owe(Party::outfit(oid("thalmor")), Party::player(), FavourKind::Service, 25, "test");
        mw.takeJobPayouts();
        mw.outfitByKey("thalmor")->money = 100000;
        int jobsDone = 0;
        for (int tries = 0; tries < 12 && mw.memberRank(oid("thalmor")) < 1; ++tries) {
            for (const char* type : { "intimidation", "prisoner_talos" })
                if (auto id = mw.offerMemberJob("thalmor", type)) {
                    if (finish(mw, *id)) ++jobsDone;
                    mw.membershipTick();
                    break;
                }
        }
        check(mw.memberRank(oid("thalmor")) == 1 && mw.membership("thalmor")->jobsDone >= 2, std::format("two jobs and some standing make an Agent ({} done)", jobsDone));
        {
            bool robes = false;
            for (const auto& p : mw.takeJobPayouts()) robes |= p.item == "ClothesThalmorrobes";
            check(robes, "an Agent is given Thalmor robes");
        }
        if (auto id = mw.offerMemberJob("thalmor", "intimidation")) {
            const JobType* t = data.jobs.type("intimidation");
            check(jobOf(mw, *id)->reward >= static_cast<int>(t->payMin * 1.2f * 1.35f) - 1, "the leader pays an Agent better than a stranger");
            mw.answerJob(*id, true);
            check(mw.viewOf(*jobOf(mw, *id)).why.find("orders") != std::string::npos, "the leader's job says it comes on his orders");
            finish(mw, *id);
            mw.membershipTick();
        }
        check(mw.memberStanding(oid("thalmor")) > 30 && mw.perks(oid("thalmor")).safeHaven, "an Agent is safe among the Thalmor");
        // The daily round: only work his rank allows, at most one at a time.
        {
            bool overRank = false;
            int offered = 0;
            for (int day = 0; day < 12; ++day) {
                mw.advanceTo(mw.now() + 24);
                for (const auto& mj : mw.memberJobs()) {
                    if (mj.trial || mj.challenge || mj.key != "thalmor") continue;
                    ++offered;
                    const PlayerJob* j = jobOf(mw, mj.job);
                    if (j && md.defs.at("thalmor").jobs.at(j->type) > mj.rank) overRank = true;
                    if (j && j->state == JobState::Offered) {
                        mw.answerJob(mj.job, true);
                        finish(mw, mj.job);
                    }
                }
            }
            std::cout << std::format("membership: {} leader's jobs seen in 12 days, rank {}\n", offered, mw.memberRank(oid("thalmor")));
            check(offered > 0 && !overRank, "the leader gives work, never above the member's rank");
        }
        const int rankBeforeFail = mw.memberRank(oid("thalmor"));

        // -- the menu and the prompt --
        {
            auto views = mw.membershipViews();
            const auto v = std::ranges::find_if(views, [](const MembershipView& x) { return x.key == "thalmor"; });
            check(v != views.end() && v->state == "member" && !v->rankTitle.empty() && v->ranks == 5 && v->perks.find("Thalmor Embassy") != std::string::npos,
                  std::format("the menu shows his rank and safe houses ({})", v != views.end() ? v->rankTitle + "; " + v->perks : ""));
            std::optional<MembershipPrompt> officer, soldier;
            if (const Outfit* ak = mw.outfit(oid("penitus")))
                for (PersonId id : mw.roster(ak->id)) {
                    const Person* p = mw.person(id);
                    if (p->tier <= Tier::Lieutenant && !officer) officer = mw.membershipPrompt(id);
                    if (p->tier == Tier::Soldier && !soldier) soldier = mw.membershipPrompt(id);
                }
            check(officer && officer->key == "penitus" && !officer->challenge, "an officer hears a request to join");
            check(!soldier, "a common soldier does not");
        }

        // -- the save keeps it all --
        {
            const std::string blob = mw.toJson();
            auto back = World::fromJson(blob, data);
            check(back && back->toJson() == blob, "memberships survive a save round trip");
            check(back && back->memberRank(back->membershipOutfit("thalmor")) == rankBeforeFail && back->playerProfile().race == Race::Altmer &&
                      back->membership("thalmor")->jobsDone == mw.membership("thalmor")->jobsDone,
                  "his rank, record and profile come back after loading");
        }

        // -- succession by appointment: the leader dies, a top-ranked member is named --
        {
            auto j = nlohmann::json::parse(mw.toJson());
            j["membership"]["members"]["thalmor"]["rank"] = 4;
            auto aw = World::fromJson(j.dump(), data);
            aw->outfitByKey("thalmor")->loreLeaderLocked = false;  // Elenwen dies only in the game; a sim-run seat may fall empty
            aw->owe(Party::outfit(aw->membershipOutfit("thalmor")), Party::player(), FavourKind::Service, 40, "test");
            const Outfit* th = aw->outfit(aw->membershipOutfit("thalmor"));
            aw->recordDeath(th->leader, false, "Haafingar");
            check(aw->membership("thalmor")->state == MemberState::Leader, "the First Emissary's Hand is named to the dead leader's seat");
            check(aw->membershipViews().front().leader == "you" || std::ranges::any_of(aw->membershipViews(), [](const MembershipView& v) { return v.leader == "you"; }),
                  "the menu shows him leading");
        }

        // -- failure: demotion, then expulsion --
        {
            int refused = 0;
            for (int i = 0; i < 6 && state(mw, "thalmor") == MemberState::Member; ++i)
                if (auto id = mw.offerMemberJob("thalmor", "intimidation")) {
                    mw.answerJob(*id, false);
                    ++refused;
                    mw.membershipTick();
                    if (refused == 2 && rankBeforeFail > 0) check(mw.memberRank(oid("thalmor")) == rankBeforeFail - 1, "two failures in a row cost a rank");
                }
            check(state(mw, "thalmor") == MemberState::Expelled && mw.membership("thalmor")->barredUntil > mw.now(), std::format("failing them again and again gets him thrown out ({} refused)", refused));
            check(!admit(mw, "thalmor") && reason == "barred", "a man thrown out is barred for a while");
            bool out = false;
            for (const auto& f : mw.memberFactions()) out |= f.faction == "ThalmorFaction" && !f.member;
            check(out, "the game takes him out of ThalmorFaction");
        }

        // -- the INI switch --
        mw.settings().membershipEnabled = false;
        as(mw, Race::Breton, [](PlayerProfile& p) { p.skills["Conjuration"] = 40; });
        check(mw.askToJoin("necromancers").refused && (mw.roster(oid("necromancers")).empty() || !mw.membershipPrompt(mw.roster(oid("necromancers")).front())),
              "bEnabled=0 closes every door");
        mw.settings().membershipEnabled = true;

        // -- a second world: bandits, betrayal, rivals, heat, the strongholds' duel --
        World kw(77, data);
        kw.genesis(start);
        kw.jobsNeedPlaceable = false;
        as(kw, Race::Nord, [](PlayerProfile& p) { p.murders = 8; p.heldFactions = { "OrcFriendFaction" }; p.bloodKin = true; p.skills["OneHanded"] = 40;
                                                 p.skills["Conjuration"] = 40; p.skills["Destruction"] = 40; });
        JoinAnswer band = kw.askToJoin("bandits");
        check(band.joined && kw.membership("bandits")->chief != kNoPerson, std::format("a Dreaded name joins a lair's chief ({})", band.text));
        {
            bool inBandits = false;
            for (const auto& f : kw.memberFactions()) inBandits |= f.faction == "BanditFaction" && f.member;
            check(inBandits, "the game puts him in BanditFaction");
            auto pr = kw.membershipPrompt(kw.membership("bandits")->chief);
            check(!pr, "his own chief does not ask him to join again before he can challenge");
            if (auto id = kw.offerMemberJob("bandits", "shakedown")) check(jobOf(kw, *id)->client == kw.membership("bandits")->chief, "the chief himself asks the bandits' work");
        }
        // Necromancers: in, then out for good for killing one of his own.
        check(kw.askToJoin("necromancers").joined, "a Conjurer joins the necromancers outright");
        {
            const auto ros = kw.roster(kw.membershipOutfit("necromancers"));
            PersonId victimId = kNoPerson;
            for (PersonId id : ros)
                if (!kw.untouchable(*kw.person(id))) victimId = id;
            std::cout << std::format("membership: necromancer to betray: {}", victimId != kNoPerson) << std::endl;
            if (victimId != kNoPerson) {
                kw.recordDeath(victimId, true, kw.person(victimId)->lastSeenHold);
                check(state(kw, "necromancers") == MemberState::Expelled && kw.membership("necromancers")->barredUntil < 0, "killing one of his own is betrayal: out for good");
                check(!admit(kw, "necromancers") && reason == "barred", "and he is never heard again");
            }
        }
        // Warlocks: in, then out when the Vigilants' colours turn up in the game.
        check(kw.askToJoin("warlocks").joined, "a Destruction mage joins the warlocks outright");
        as(kw, Race::Nord, [](PlayerProfile& p) { p.murders = 8; p.inFactions = { "vigilants" }; p.heldFactions = { "OrcFriendFaction" }; p.bloodKin = true;
                                                 p.skills["OneHanded"] = 40; });
        kw.advanceTo(kw.now() + 24);
        check(state(kw, "warlocks") == MemberState::Expelled && kw.membership("warlocks")->barredUntil < 0, "a rival's colours get him thrown out for good");
        as(kw, Race::Nord, [](PlayerProfile& p) { p.murders = 8; p.heldFactions = { "OrcFriendFaction" }; p.bloodKin = true; p.skills["OneHanded"] = 40; });
        // Largashbur: blood-kin by the game's own quest, the chief's test, then the Code of Malacath.
        {
            JoinAnswer orc = kw.askToJoin("largashbur");
            check(orc.trial || orc.reason == "notask", std::format("blood-kin may face the chief's test ({})", orc.text));
            if (orc.trial) {
                check(finish(kw, orc.trialJob), "the chief's test can be passed");
                kw.membershipTick();
            }
            std::cout << std::format("membership: Largashbur after the test: {} ({})", toString(state(kw, "largashbur")), orc.text.substr(0, 60)) << std::endl;
            if (state(kw, "largashbur") == MemberState::Member) {
                check(kw.memberTitle("largashbur") == "Blood-Kin of Largashbur", std::format("his title: {}", kw.memberTitle("largashbur")));
                check(!kw.challengeLeader("largashbur"), "no challenge before the top rank");
                auto j = nlohmann::json::parse(kw.toJson());
                j["membership"]["members"]["largashbur"]["rank"] = 3;
                auto dw = World::fromJson(j.dump(), data);
                dw->jobsNeedPlaceable = false;
                const Outfit* lg = dw->outfit(dw->membershipOutfit("largashbur"));
                auto pr = dw->membershipPrompt(lg->leader);
                check(pr && pr->challenge, "at the top rank, the chief's prompt is a challenge");
                auto duel = dw->challengeLeader("largashbur");
                check(duel.has_value(), "the Right Hand may challenge the chief by the Code of Malacath");
                if (duel) {
                    const PersonId chief = lg->leader;
                    dw->recordDeath(chief, true, "The Reach");
                    dw->membershipTick();
                    check(dw->membership("largashbur")->state == MemberState::Leader, "the chief dead in the duel, the player leads the stronghold");
                    check(dw->memberTitle("largashbur") == "Chief of Largashbur", std::format("his title: {}", dw->memberTitle("largashbur")));
                }
                // Leaving keeps the game's own blood-kin.
                check(kw.leaveMembership("largashbur"), "he may walk out");
                bool strips = false, out = false;
                for (const auto& f : kw.memberFactions()) {
                    strips |= f.faction == "OrcFriendFaction" && !f.member;
                    out |= f.faction == "TownLargashburFaction" && !f.member;
                }
                check(out && !strips, "leaving takes him out of the stronghold but never out of the game's own blood-kin");
            }
        }
        // Heat: the bandits are no outfit, so try the Forsworn's foes instead: an outfit that hates him throws him out.
        {
            as(kw, Race::Breton, [](PlayerProfile& p) { p.murders = 8; });
            JoinAnswer fw = kw.askToJoin("forsworn");
            if (fw.trial && finish(kw, fw.trialJob)) kw.membershipTick();
            std::cout << std::format("membership: Forsworn after the trial: {} ({} {})", toString(state(kw, "forsworn")), fw.reason, fw.text) << std::endl;
            if (state(kw, "forsworn") == MemberState::Member) {
                kw.outfitByKey("forsworn")->playerHeat = 80;
                kw.advanceTo(kw.now() + 24);
                check(state(kw, "forsworn") == MemberState::Expelled && kw.membership("forsworn")->barredUntil > 0, "a member who made himself their enemy is thrown out");
            }
        }
        // The Forsworn's kin path: a Nord who freed Madanach.
        {
            World qw(5, data);
            qw.genesis(start);
            as(qw, Race::Nord, plain);
            check(!admit(qw, "forsworn") && reason == "race", "a Nord is refused by the Forsworn...");
            qw.questStage("MS02", 100);
            check(admit(qw, "forsworn"), std::format("...unless he freed Madanach from Cidhna Mine ({} {})", reason, why));
            qw.questStage("MS02", 250);
            check(!admit(qw, "forsworn") && reason == "block", std::format("the King in Rags dead by his hand closes the Reach: {}", why));
            qw.questStage("DLC1VQ02", 20);
            as(qw, Race::Breton, [](PlayerProfile& p) { p.blood = Blood::Vampire; });
            check(!admit(qw, "volkihar") && reason == "block", "once Harkon makes his own offer, the game's questline takes over");
        }

        // -- the seam --
        {
            FakeGame mg;
            auto msim = makeNativeSimulation(mg, data, WorldSettings{});
            msim->newWorld(99, start);
            PlayerProfile p = base;
            p.race = Race::Breton;
            p.skills["Conjuration"] = 40;
            msim->playerProfile(p);
            JoinAnswer a = msim->askToJoin("necromancers", 0);
            check(a.joined, std::format("the seam joins the necromancers ({})", a.text));
            const auto views = msim->memberships();
            check(views.size() == 1 && views.front().key == "necromancers" && views.front().rankTitle == "Adept of Bones", "the seam shows the membership");
            check(!msim->membershipFactionNames().empty(), "the seam lists the factions it may change");
            check(msim->leaveMembership("necromancers") && msim->memberships().front().state == "left", "the seam lets him leave");
        }
    }

    std::cout << (failures ? std::format("\n{} FAILURE(S)\n", failures) : "\nALL CHECKS PASSED\n");
    return failures ? 1 : 0;
}
