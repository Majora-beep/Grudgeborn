// World: the hourly and daily life of everyone, whether the player watches or not.
#include "gb/calendar.h"
#include "gb/world.h"
#include "rules.h"
#include "rules_levels.h"

#include <algorithm>
#include <format>

namespace gb {

void World::hourly() {
    // A few life events a day across the whole world, more at night (taverns, card games).
    const int hour = dateOf(now_).hour;
    const float odds = (hour >= 19 || hour < 2) ? 0.35f : 0.12f;
    if (rng_.chance(odds)) lifeEvents();
    fightsOver();
    reportsHourly();
    casesHourly();  // kills: witnesses that came to nothing, men missed, search parties (world_witness.cpp)
    lettersHourly();
    discoverySweep(false);  // world_discovery.cpp: the famous, and outfits that came to know him
    caravansHourly();
    captivityHourly();
    plansHourly();    // world_plans.cpp: the steps of planned events move along (before their events settle)
    checkpointsHourly();  // caravans and travellers at the roadblocks, raids on them (world_checkpoints.cpp)
    leadsHourly();  // world_intel.cpp
    plannedHourly();  // world_planned.cpp: events whose window passed are settled
    politicsHourly();  // world_politics.cpp: brawlers let out of the cells
    raidsHourly();    // world_raids.cpp
    surgesCheck();    // world_surges.cpp
    alifeHourly();    // world_alife.cpp: squads walk the roads, meet and fight
    standoffsHourly();  // world_standoffs.cpp: rivals meeting on the road (own dice)
    kidnapHourly();   // world_kidnap.cpp: deadlines (no rolls from the world's stream)
    mindDeathsHourly();  // world_minds.cpp: who was close to the dead learns who did it
    feudsHourly();    // world_feuds.cpp: fights called, the guard's verdicts (no rolls from the world's stream)
    debtsHourly();    // world_street.cpp: debtors called on where the player is not (own dice)
    jobsHourly();     // world_jobs.cpp: the player's jobs past their deadline fail
}

void World::daily() {
    ensureKits();  // newcomers get their style, heirloom and routine (world_kit.cpp)
    for (PersonId id : sortedIds(people_)) {  // id order: a loaded world walks it the same (world.h)
        auto& p = people_.at(id);
        if (p.active()) needsAndStress(p);
    }
    grudgeDecay();
    masksDaily();  // who was behind the mask (world.cpp)
    healWounds();
    shameDaily();  // the shamed lose their seats (world_shame.cpp)
    chainDaily();  // who answers to whom, after deaths and departures (world_chain.cpp)

    for (auto& o : outfits_) {
        if (!o.alive || o.power()) continue;  // Powers: no coin, no men, no shake-ups (powersDaily)
        // Economy: raids and tithes bring coin, coin hires men, men eat supplies.
        const int named = static_cast<int>(roster(o.id).size());
        o.money += std::max(0, o.men) * 2 + rules::dailyStipend(o.kind) + rng_.range(0, 15);  // raids, tithes, pay chests
        o.money = std::max(0, o.money - o.men - named);                                       // wages
        if (o.money > 2500) o.money -= (o.money - 2500) / 50;                                 // the rest goes on drink and bribes
        o.supplies = std::clamp(o.supplies + rng_.range(-2, 1), 0, 100);                              // eaten and spent
        if (o.supplies < 60 && o.money >= 40) {
            o.money -= 40;
            o.supplies = std::min(100, o.supplies + 5);
        }
        if (o.money > 150 && o.men < o.menCap && !o.lastStand() && rng_.chance(0.25f)) {  // gone to ground: nobody joins
            o.money -= 150;
            o.men += 1;
        }
        o.playerHeat *= 0.985f;  // notoriety fades
        if (now_ - o.lastShakeup >= std::int64_t{ rules::kShakeupDays } * kHoursPerDay) shakeup(o);
        // No outfit dies out on its own: the sim keeps wipeable ones above a floor (shieldedFromSim, killMembers) and
        // everyone else regroups. Only the player wipes an outfit out (world_wipeout.cpp), or a quest's outcome.
        if (!o.lastStand() && o.men <= 0 && roster(o.id).empty()) o.men = std::max(o.wipe.floorMen, 3);
    }
    remnantsDaily();  // world_surges.cpp: the army that lost the war
    safeguardDaily();
    gearDaily();  // armouries bought up or worn down, people re-armed (world_gear.cpp)
    levelsDaily();  // drill: practice for the skills of what each man carries (world_levels.cpp)
    wipeDaily();
    vacancyDaily();

    campsDaily();  // moving into empty camps, lawful raids, caravans, suspects (world_camps.cpp)

    raids();
    followersDaily();
    returns();
    powersDaily();
    lettersDaily();
    jobsDaily();
    vampiresDaily();  // world_vampires.cpp: thirst, night hunts, turnings, dread
    politicsDaily();  // world_politics.cpp: plan what the factions do next, songs spread, shrines torn down
    raidsDaily();  // world_raids.cpp: after the jobs (raid jobs become raids)
    alifeDaily();  // world_alife.cpp: squads heal, spawn, split off to empty camps
    alignmentDaily();  // reputation: word travels, hidden deeds come out (world_alignment.cpp)
    membershipDaily();  // world_membership.cpp: the player's ranks, the leader's jobs, pay
    recruitDaily();  // world_recruit.cpp: people joining, leaving, being turned
    townsfolkDaily();  // world_townsfolk.cpp: the towns filled, newcomers for the gone, wanderers moving on
    relationsDrift();
    flashpoints();
    for (auto& w : wars_)
        if (w.running()) warStep(w);
    checkpointsDaily();  // roadblocks go up as wars worsen and come down as they cool (world_checkpoints.cpp)
    titleDaily();  // world_title.cpp
    hiveDaily();
    alliancesDaily();  // world_alliances.cpp
    nightDaily();  // world_nightcrimes.cpp
    huntsDaily();  // Great Hunts, the Silver Hand, the Companions' contracts and the Circle, Briarhearts and raids
    leadInformantsDaily();  // world_intel.cpp
    mindsDaily();  // world_minds.cpp: they forget, and talk among themselves (no rolls from the world's stream)
    ensureKits();  // and those who came today (recruits, the taken, farmhands): kitted today, after their trade is set (no shared rolls)
}

bool World::lostCivilWar(const Outfit& o) const {
    if ((o.key != "legion" && o.key != "stormcloaks") || wartime()) return false;
    bool lives = false, dead = false;
    for (const auto& [id, p] : people_)
        if (p.first == o.loreLeader && p.last.empty()) (p.alive ? lives : dead) = true;
    return dead && !lives;
}

// Nobody stays short of men or coin for long: the Empire, the Dominion and the holds send what an army needs, a small
// outfit scrapes together a little. Below its share of what it began with, help comes day by day, and what can't wait at
// once; above it, losses are losses. What the player himself did to an outfit he can wipe out is never made good, and the
// side that lost the civil war gets nothing more. In a war of its own nobody is made good either, or no war could end:
// whoever has bled too much gives it up (bledOut, warStep), and the help comes then. No dice: no other roll moves.
float World::backing(const Outfit& o) const {
    if (!settings_.alife.safeguards || !o.present() || o.lastStand() || o.kind == OutfitKind::Brood || o.kind == OutfitKind::Horde || o.id >= data_.outfits.size() || lostCivilWar(o)) return 0;
    const float own = data_.outfits[o.id].backing;
    return own >= 0 ? own : o.kind == OutfitKind::Army ? rules::kBackingArmy : rules::kBackingOther;
}

bool World::bledOut(const Outfit& o) const {
    const float start = o.id < data_.outfits.size() ? static_cast<float>(data_.outfits[o.id].startMen) : 0.0f;
    return static_cast<float>(o.men) < start * backing(o) * rules::kBackingBare;
}

void World::safeguardDaily() {
    if (!settings_.alife.safeguards) return;
    for (auto& o : outfits_) {
        const float share = backing(o);
        if (share <= 0) continue;
        const OutfitDef& def = data_.outfits[o.id];
        const bool war = std::ranges::any_of(wars_, [&](const War& w) { return w.running() && (w.attacker == o.id || w.defender == o.id); });
        const auto help = [share](int now, int start, int lost, int little) {
            const int least = static_cast<int>(static_cast<float>(start) * share) - lost;
            if (now >= least) return now;
            const int bare = static_cast<int>(static_cast<float>(least) * rules::kBackingBare);
            return std::min(least, std::max(now + std::max(little, static_cast<int>(static_cast<float>(start) * rules::kBackingPerDay)), bare));
        };
        if (!war) o.men = help(o.men, def.startMen, o.wipeable ? o.fate.playerLosses : 0, 2);
        o.money = help(o.money, def.startMoney, 0, 10);
    }
}

// Outfits that never declare wars strike at towns instead. Dragons once Alduin is back (Skyrim's own start); the Falmer
// creep out of the Dwemer ruins at night and drag people below. The hold's own guard pays in men.
void World::raids() {
    for (auto& brood : outfits_) {
        const bool dragons = brood.kind == OutfitKind::Brood;
        if ((!dragons && brood.kind != OutfitKind::Horde) || !brood.present() || brood.holds.empty()) continue;
        if (dragons && now_ < fromSkyrimHours(0)) continue;
        if (!rng_.chance(dragons ? 0.12f : 0.06f)) continue;
        std::vector<PersonId> pool;
        for (PersonId id : roster(brood.id))
            if (!untouchable(people_.at(id))) pool.push_back(id);
        if (pool.empty()) continue;
        Person& dragon = people_.at(pool[static_cast<std::size_t>(rng_.range(0, static_cast<int>(pool.size()) - 1))]);
        const std::string hold = rng_.pick(brood.holds);
        auto towns = data_.holdTowns.find(hold);
        const std::string town = towns != data_.holdTowns.end() && !towns->second.empty() ? rng_.pick(towns->second) : hold;
        dragon.lastSeenHold = hold;
        // The hold's own guard answers first, then any army or order on that ground.
        Outfit* defender = nullptr;
        for (auto& o : outfits_)
            if (o.present() && o.kind == OutfitKind::Army && o.holds.size() == 1 && o.holds[0] == hold) { defender = &o; break; }
        for (auto& o : outfits_) {
            if (defender) break;
            if (o.present() && (o.kind == OutfitKind::Army || o.kind == OutfitKind::Order) && std::ranges::find(o.holds, hold) != o.holds.end()) defender = &o;
        }
        std::vector<PersonId> fallen;
        const int losses = rng_.range(1, dragons ? 4 : 3);
        if (defender) killMembers(defender->id, losses, nullptr, &fallen);
        if (defender && dragons) noteDefeat(defender->id, brood.id);  // holds the dragons burn may band together (world_alliances.cpp)
        const std::string loss = defender ? std::format("; {} lost {} men", defender->name, losses) : std::string{};
        log(EventKind::Battle,
            dragons ? std::format("The dragon {} fell on {}{}.", dragon.displayName(), town, loss)
                    : std::format("Falmer led by {} crept out of the dark near {} and dragged people below{}.", dragon.displayName(), town, loss),
            fallen, brood.id, defender ? defender->id : kNoOutfit, hold);
        if (!dragons) takeHiveCaptive(brood, hold, town);  // world_title.cpp: someone dragged below, alive
        recruitRaided(hold);  // burned farms: the poor get poorer (world_recruit.cpp)
    }
}

void World::needsAndStress(Person& p) {
    auto rise = [&](float& need, float amount) { need = std::min(1.0f, need + amount); };
    rise(p.needs.drink, p.hasQuirk(QDrunk) ? 0.12f : 0.03f);
    rise(p.needs.company, p.traits.warmth > 0 ? 0.06f : 0.02f);
    rise(p.needs.worship, p.traits.piety > 0.3f ? 0.05f : 0.0f);
    rise(p.needs.coin, p.temper == Temper::Greedy ? 0.08f : 0.03f);
    rise(p.needs.violence, p.hasQuirk(QSadist) || p.temper == Temper::Hothead ? 0.07f : 0.01f);

    // Off-screen, needs get met by chance; unmet needs become stress.
    float unmet = 0;
    for (float* n : { &p.needs.drink, &p.needs.company, &p.needs.worship, &p.needs.coin, &p.needs.violence }) {
        if (*n > 0.6f && rng_.chance(0.5f)) *n = rng_.unit() * 0.2f;
        unmet += std::max(0.0f, *n - 0.7f);
    }
    p.stress = std::clamp(p.stress + unmet * 0.05f - 0.01f, 0.0f, 1.0f);

    for (auto& m : p.memories) m.weight *= m.weight > 1.0f ? 0.999f : 0.98f;
    std::erase_if(p.memories, [](const Memory& m) { return m.weight < 0.05f; });
}

void World::lifeEvents() {
    if (people_.empty()) return;
    // Pick a random active person (bounded tries; the map is unordered).
    Person* p = nullptr;
    for (int tries = 0; tries < 8 && !p; ++tries) {
        auto it = people_.begin();
        std::advance(it, rng_.range(0, static_cast<int>(people_.size()) - 1));
        if (it->second.active()) p = &it->second;
    }
    if (!p) return;
    if (untouchable(*p)) return;  // lore leaders live their lives in the game's quests
    if (!p->civilized()) return;  // no taverns, card games or temples for dragons and Falmer
    if (const Outfit* o = outfit(p->outfit); o && o->power()) return;  // Psijic monks keep to Artaeum
    const std::string where = p->lastSeenHold;
    const std::string town = [&] {
        auto it = data_.holdTowns.find(where);
        return it != data_.holdTowns.end() && !it->second.empty() ? rng_.pick(it->second) : where;
    }();

    const float roll = rng_.unit();
    if (p->stress > 0.85f && rng_.chance(0.4f)) {
        if ((p->temper == Temper::Coward || p->temper == Temper::Drifter || p->goal.kind == GoalKind::GetOut) && !shieldedFromSim(*p) && !keptByQuestline(*p)) {
            p->quit = true;
            p->stress = 0.2f;
            log(EventKind::QuitLife, std::format("{} has had enough and left the life for good.", p->displayName()), { p->id }, p->outfit, kNoOutfit, where);
            if (Outfit* o = outfit(p->outfit); o && o->leader == p->id) o->leader = kNoPerson;
        } else {
            p->stress = 0.4f;
            log(EventKind::Feud, std::format("{} snapped in camp and beat a man half to death.", p->displayName()), { p->id }, p->outfit, kNoOutfit, where);
        }
        return;
    }
    if (roll < 0.25f && (p->hasQuirk(QDrunk) || p->needs.drink > 0.5f)) {
        p->needs.drink = 0;
        if (rng_.chance(0.3f)) {
            log(EventKind::Drunk, std::format("{} drank {} dry and started a brawl.", p->displayName(), town.empty() ? "a tavern" : "a tavern in " + town),
                { p->id }, p->outfit, kNoOutfit, where);
        }
        return;
    }
    if (roll < 0.40f && (p->hasQuirk(QGambler) || p->temper == Temper::Hothead)) {
        // A card game goes bad: a rivalry, sometimes a duel.
        for (int tries = 0; tries < 6; ++tries) {
            auto it = people_.begin();
            std::advance(it, rng_.range(0, static_cast<int>(people_.size()) - 1));
            Person& q = it->second;
            if (q.id == p->id || !q.active() || untouchable(q) || !q.civilized() || (outfit(q.outfit) && outfit(q.outfit)->power()) || q.lastSeenHold != p->lastSeenHold) continue;
            p->bonds.push_back({ BondKind::Rival, q.id });
            q.bonds.push_back({ BondKind::Rival, p->id });
            if (rng_.chance(p->temper == Temper::Hothead ? 0.35f : 0.12f) && !shieldedFromSim(*p) && !shieldedFromSim(q)) {
                Person& loser = rng_.chance(0.5f + p->traits.violence * 0.2f + rules::kDuelMightEdge * static_cast<float>(p->might - q.might) +
                                                  rules::lv::kDuelSkillEdge * static_cast<float>(fightingSkill(*p) - fightingSkill(q))) ? q : *p;
                Person& winner = &loser == p ? q : *p;
                if (rng_.chance(rules::kDuelSpared)) {  // lost, and lived to carry it
                    const std::string before = loser.displayName();
                    const int i = injure(loser, rng_.chance(0.7f) ? BeatenBy::Blade : BeatenBy::Unarmed);
                    if (rng_.chance(rules::kDuelWinnerGrows)) winner.might = std::min(rules::kMightMax, winner.might + 1);
                    train(winner, rules::lv::kDuelLost, " after a duel");  // both learned something (world_levels.cpp)
                    train(loser, rules::lv::kDuelLost, " after losing a duel");
                    if (i >= 0) loser.story.push_back({ dateOf(now_).year, std::format("Lost a duel to {} and carries {} for it.", winner.displayName(), rules::kInjuryWhat[i]), now_ });
                    log(EventKind::Duel, std::format("{} and {} fell out over cards; {} lost the duel that followed{}.", winner.displayName(), before, before,
                                                     i >= 0 ? std::format(" and carries {} for it", rules::kInjuryWhat[i]) : std::string{}),
                        { winner.id, loser.id }, winner.outfit, loser.outfit, where);
                } else if (!patronSaves(loser)) {
                    log(EventKind::Duel, std::format("{} and {} fell out over cards; {} died in the duel that followed.", winner.displayName(), loser.displayName(),
                                                     loser.displayName()),
                        { winner.id, loser.id }, winner.outfit, loser.outfit, where);
                    gearSpoils(winner, loser, where);
                    levelKill(winner, loser, " after a duel to the death");
                    recordDeath(loser.id, false, where);
                }
            } else {
                log(EventKind::Feud, std::format("{} and {} fell out over a game of cards.", p->displayName(), q.displayName()), { p->id, q.id }, p->outfit,
                    q.outfit, where);
            }
            if (p->outfit != kNoOutfit && q.outfit != kNoOutfit && p->outfit != q.outfit) {
                Relation& r = relation(p->outfit, q.outfit);
                r.value -= 3;
                r.grievance += 2;
            }
            break;
        }
        return;
    }
    if (roll < 0.52f && p->outfit != kNoOutfit && outfits_[p->outfit].kind == OutfitKind::Gang) {
        Outfit& o = outfits_[p->outfit];
        const int take = rng_.range(30, 250);
        o.money += take;
        gearGain(*p, static_cast<float>(take) * (1.0f / 500.0f), ", bought with a carriage's purses");
        train(*p, rules::lv::kRobbery, "");
        trainSkills(*p, { Skill::Sneak }, rules::lv::kRobbery / 3.0f, "");
        log(EventKind::Robbery, std::format("{} of {} robbed a carriage on the road{} and got away with {} septims.", p->displayName(), o.name,
                                            town.empty() ? "" : " outside " + town, take),
            { p->id }, o.id, kNoOutfit, where);
        if (rng_.chance(0.15f)) {
            p->jailed = true;
            log(EventKind::Jailed, std::format("{} was caught by the guard and thrown in the cells.", p->displayName()), { p->id }, o.id, kNoOutfit, where);
        }
        return;
    }
    if (roll < 0.58f && !p->hasQuirk(QFamily) && p->age(dateOf(now_).year) > 20 && rng_.chance(0.3f)) {
        p->quirks |= QFamily;
        log(EventKind::Marriage, std::format("{} was married at the Temple of Mara{}.", p->displayName(), town.empty() ? "" : " in " + town), { p->id },
            p->outfit, kNoOutfit, where);
        return;
    }
    if (roll < 0.62f && rng_.chance(0.3f)) {
        static const std::vector<std::string> ills{ "rockjoint", "brain rot", "the Witbane", "Ataxia", "a fever from a skeever bite" };
        const std::string ill = rng_.pick(ills);
        if (rng_.chance(0.03f) && !shieldedFromSim(*p)) {
            if (!patronSaves(*p)) {
                log(EventKind::Sick, std::format("{} died of {}.", p->displayName(), ill), { p->id }, p->outfit, kNoOutfit, where);
                recordDeath(p->id, false, where);
            }
        } else if (p->tier <= Tier::Lieutenant) {
            log(EventKind::Sick, std::format("{} caught {}.", p->displayName(), ill), { p->id }, p->outfit, kNoOutfit, where);
        }
        return;
    }
    // Otherwise: release one jailed man now and then.
    for (PersonId id : sortedIds(people_)) {  // id order: a loaded world walks it the same (world.h)
        auto& q = people_.at(id);
        if (q.jailed && q.alive && rng_.chance(0.02f)) {
            q.jailed = false;
            log(EventKind::Jailed, std::format("{} walked out of the cells.", q.displayName()), { q.id }, q.outfit, kNoOutfit, q.lastSeenHold);
            break;
        }
    }
}

void World::shakeup(Outfit& o) {
    o.lastShakeup = now_;
    // An empty leader seat is filled first (1-4 days after a death, by shake-up cadence).
    const Person* leader = person(o.leader);
    if (!leader || !leader->active()) fillSeat(o, Tier::Leader, o.leader);
    if (o.lastStand()) return;  // gone to ground: the last of them close ranks, no new blood

    auto countTier = [&](Tier t) {
        int n = 0;
        for (PersonId id : sortedIds(people_)) {  // id order: a loaded world walks it the same (world.h)
            const auto& p = people_.at(id);
            if (p.outfit == o.id && p.active() && p.tier == t) ++n;
        }
        return n;
    };
    for (int n = countTier(Tier::Captain); n < o.seatCaptains; ++n) fillSeat(o, Tier::Captain, kNoPerson);
    for (int n = countTier(Tier::Lieutenant); n < o.seatLieutenants; ++n) fillSeat(o, Tier::Lieutenant, kNoPerson);
    // Keep a pool of named soldiers for encounters; new recruits come from the men.
    for (int n = countTier(Tier::Soldier); n < o.namedSoldiers && o.men > 0 && !o.remnant; ++n) {
        --o.men;
        const Race r = rosterRace(o);  // the roster mix, filtered by who it admits (world_recruit.cpp)
        createPerson(r, rng_.chance(0.2f), o.id, Tier::Soldier, {});
    }
    chainOfCommand(o);  // the new men find their places; bodyguards, shield-brothers (world_chain.cpp)
}

void World::fillSeat(Outfit& o, Tier tier, PersonId replacing) {
    const Tier from = static_cast<Tier>(static_cast<int>(tier) + 1);
    std::vector<PersonId> pool;
    std::vector<float> w;
    for (auto& [id, p] : people_) {
        if (p.outfit != o.id || !p.active() || p.tier != from || p.crippled) continue;
        // The game's own officers keep the game's ranks; only the leader's seat can pass to one (Galmar after Ulfric).
        if (p.lore && tier != Tier::Leader) continue;
        if (!rankAllows(p, o.id, tier)) continue;  // a rank's own rule (world_recruit.cpp)
        if (p.shame >= rules::kShameBarsRise) continue;  // no one follows a man they saw shamed (world_shame.cpp)
        pool.push_back(id);
        float ambition = 1.0f;
        if (p.temper == Temper::Proud || p.temper == Temper::Hothead) ambition += 1.5f;
        if (p.temper == Temper::Coward || p.temper == Temper::Drifter) ambition *= 0.4f;
        if (p.goal.kind == GoalKind::Rise) ambition += 2.0f;
        ambition += p.traits.wits;
        if (p.lore) ambition += 6.0f;  // the game's own second in command is the one they look to
        w.push_back(std::max(0.1f, ambition));
    }
    Person* chosen = nullptr;
    if (!pool.empty()) {
        chosen = &people_.at(pool[rng_.weighted(w)]);
    } else if (tier != Tier::Leader && remnantFull(o)) {
        return;  // a beaten army stays small: the seat stays empty
    } else if (tier != Tier::Soldier && !o.lastStand()) {  // in a last stand nobody new steps up
        chosen = &createPerson(rosterRace(o), rng_.chance(0.2f), o.id, from, {});
    }
    if (!chosen) return;
    chosen->tier = tier;
    if (chosen->goal.kind == GoalKind::Rise) chosen->goal = {};
    for (const auto& r : recruitDef(o.id).ranks)  // a rank's power: raised to the Circle, he is given the blood
        if (tier <= r.tier && r.grants != BloodKind::None && bloodOf(*chosen) != r.grants) {
            std::string text = r.grantText;
            if (auto at = text.find("{year}"); at != std::string::npos) text.replace(at, 6, std::to_string(dateOf(now_).year));
            giveBlood(*chosen, r.grants, o.id, text);
        }
    if (tier == Tier::Leader) {
        o.leader = chosen->id;
        const Person* old = person(replacing);
        // A new leader may keep his predecessor's aim, or throw it over for his own.
        if (rng_.chance(0.5f)) {
            static constexpr Agenda pickable[]{ Agenda::Hold, Agenda::Expand, Agenda::Revenge, Agenda::Riches };
            o.agenda = pickable[rng_.range(0, 3)];
            if (chosen->temper == Temper::Greedy) o.agenda = Agenda::Riches;
            if (chosen->temper == Temper::Hothead && o.playerHeat > 50) o.agenda = Agenda::HuntPlayer;
        }
        log(EventKind::NewLeader,
            std::format("{} now leads {}{}. {}", chosen->displayName(), o.name, old ? std::format(" after {}", old->displayName()) : "",
                        std::format("Aim: {}.", toString(o.agenda))),
            { chosen->id }, o.id);
    } else {
        log(EventKind::Promotion, std::format("{} was made {} in {}.", chosen->displayName(), toString(tier), o.name), { chosen->id }, o.id);
    }
}

void World::grudgeDecay() {
    wakeBiding();
    favoursDaily();
    for (auto& [id, p] : people_) {
        if (!p.alive || p.grudge <= 0) continue;
        if (p.beatenFrom >= 0 && p.fightAt < 0 && biding(p)) continue;  // made up his mind as he lay there (takesGrudge): it keeps till he has mended
        const bool hating = p.nemesis || biding(p);
        const float fade = rules::grudgeFadePerDay(p.temper) * (hating ? 0.25f : 1.0f);
        p.grudge = std::max(0.0f, p.grudge - fade);
        if (hating) updateHate(p);
    }
}

void World::kinHearOfDeath(const Person& dead, bool byPlayer, float certainty) {
    for (const auto& b : dead.bonds) {
        Person* q = person(b.other);
        if (!q || !q->active()) continue;
        if (b.kind == BondKind::Rival) continue;
        const bool kin = b.kind != BondKind::Friend;
        q->memories.push_back({ now_, std::format("{} died", dead.displayName()), kin ? 2.0f : 1.0f });
        q->stress = std::min(1.0f, q->stress + (kin ? 0.25f : 0.12f));
        if (!byPlayer) continue;
        // Some grieve. Some come for blood.
        const bool sworn = b.kind == BondKind::Sworn;  // a shield-brother always takes it up, and at once
        const float vengeful = (q->temper == Temper::Loyal || q->temper == Temper::Hothead || q->temper == Temper::Proud) ? 0.8f : 0.45f;
        if (sworn || rng_.chance(vengeful * certainty)) {  // sworn to it, or as a rumour moves fewer of them than a witness
            q->metPlayer = true;
            q->grudge += rules::offenseWeight(kin ? Offense::KilledKin : Offense::KilledFriend) * settings_.grudgeScale *
                         rules::temperGrudgeScale(q->temper, kin ? Offense::KilledKin : Offense::KilledFriend);
            if (sworn) {
                q->memories.push_back({ now_, "KilledKin", 3.0f });
                q->grudge = std::max(q->grudge, rules::breakingPoint(q->temper) + 5.0f);
                q->story.push_back({ dateOf(now_).year, std::format("Swore over the body of {} to kill the one who did it.", dead.displayName()) });
                log(EventKind::Nemesis, std::format("{} swore over the body of {} shield-brother {} to kill you.", q->displayName(), q->female ? "her" : "his",
                                                    dead.displayName()),
                    { q->id, dead.id }, q->outfit, kNoOutfit, q->lastSeenHold, true);
            }
            updateHate(*q);
        } else {
            log(EventKind::Funeral, std::format("{} grieves for {}.", q->displayName(), dead.displayName()), { q->id, dead.id }, q->outfit);
        }
    }
}

}  // namespace gb
