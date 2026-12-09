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
    int gold = 0;
    void giveGold(int amount) override { gold += amount; }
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
