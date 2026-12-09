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
        }
        check(!stateOf("reavers").value("alive", true) && stateOf("reavers")["fate"].value("byPlayer", false), "kills in game wipe the Reavers out");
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
