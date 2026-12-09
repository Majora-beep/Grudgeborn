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
