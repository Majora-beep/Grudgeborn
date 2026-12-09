// Headless check of the simulation: no Skyrim, no SKSE.
//   build/Release/sim_test.exe [data folder] [days]
// Grows a world, plays a scripted player through a few weeks, round-trips the
// save, and checks invariants. Exit code != 0 on any failure.
#include "gb/backend.h"
#include "gb/calendar.h"
#include "gb/world.h"
#include "gb/xray.h"

#include <algorithm>

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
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
