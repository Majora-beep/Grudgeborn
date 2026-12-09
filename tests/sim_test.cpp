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
#include <set>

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

    std::cout << (failures ? std::format("\n{} FAILURE(S)\n", failures) : "\nALL CHECKS PASSED\n");
    return failures ? 1 : 0;
}
