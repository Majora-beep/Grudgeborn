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
