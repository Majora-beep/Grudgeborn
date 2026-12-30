// World: relations, flashpoints and wars between outfits. Nothing is scripted:
// wars come out of shared ground, bitterness and a leader's temper.
#include "gb/calendar.h"
#include "gb/world.h"
#include "rules.h"
#include "rules_gear.h"

#include <algorithm>
#include <format>

namespace gb {

bool World::sharesGround(const Outfit& a, const Outfit& b, std::string* hold) const {
    if (a.away() || b.away()) return false;  // gone from Skyrim
    if (a.power() || b.power()) return false;
    std::vector<std::string> shared;
    for (const auto& h : a.holds)
        if (std::ranges::find(b.holds, h) != b.holds.end() && onGround(a, h) && onGround(b, h)) shared.push_back(h);
    if (shared.empty()) return false;
    if (hold) *hold = shared[static_cast<std::size_t>(const_cast<Rng&>(rng_).range(0, static_cast<int>(shared.size()) - 1))];
    return true;
}

bool World::abroadAllows(const Outfit& o, std::string_view what) const {
    if (o.island.empty()) return true;
    if (std::ranges::find(o.abroad, what) == o.abroad.end()) return false;
    return o.abroadQuest.empty() || questReached(QuestGate{ o.abroadQuest, { o.abroadStage }, false });
}

void World::relationsDrift() {
    if (naturalRelation_.empty()) {  // the deep enmities outfits.json sets (seedRelations); a sentinel when there are none
        naturalRelation_[{ kNoOutfit, kNoOutfit }] = 0;
        for (const auto& [keys, value] : data_.relations) {
            const Outfit* a = outfitByKey(keys.first);
            const Outfit* b = outfitByKey(keys.second);
            if (a && b && value <= rules::kOldHatredBelow) naturalRelation_[{ std::min(a->id, b->id), std::max(a->id, b->id) }] = value;
        }
    }
    for (auto& [pair, r] : relations_) {
        r.grievance *= 0.99f;
        // Without fresh wrongs, relations creep back toward neutral, or toward a share of a deep old enmity; grievance
        // holds them down further.
        const auto nat = naturalRelation_.find(pair);
        const float old = nat == naturalRelation_.end() ? 0.0f : nat->second * rules::kOldHatred;
        const float target = old - r.grievance;
        r.value += (target - r.value) * 0.004f;
        r.value = std::clamp(r.value, -100.0f, 100.0f);
        if (pair.first < outfits_.size() && pair.second < outfits_.size() && atPeaceAlways(outfits_[pair.first], outfits_[pair.second])) {
            r.value = std::max(r.value, rules::kNeutralFloor);
            r.grievance = 0;
        }
    }
}

bool World::atPeaceAlways(const Outfit& a, const Outfit& b) const {
    return (a.neutral && b.kind == OutfitKind::Army) || (b.neutral && a.kind == OutfitKind::Army);
}

void World::mendWars() {
    for (War& w : wars_) {
        if (!w.running()) continue;
        Outfit& a = outfits_[w.attacker];
        Outfit& d = outfits_[w.defender];
        const bool runaway = w.battles > rules::kWarRunaway;
        if (!runaway && !atPeaceAlways(a, d)) continue;
        endWar(w, "both sides laid it down");
        if (!runaway) continue;
        for (Outfit* o : { &a, &d }) {
            const OutfitDef* def = nullptr;
            for (const auto& x : data_.outfits)
                if (x.outfit.key == o->key) def = &x;
            if (def && o->alive && !o->lastStand()) o->men = std::max(o->men, def->startMen / 2);
        }
    }
}

void World::flashpoints() {
    for (std::size_t i = 0; i < outfits_.size(); ++i) {
        for (std::size_t j = i + 1; j < outfits_.size(); ++j) {
            Outfit& a = outfits_[i];
            Outfit& b = outfits_[j];
            if (!a.alive || !b.alive || a.lastStand() || b.lastStand()) continue;  // gone to ground: no feuds, no wars
            auto raiders = [](const Outfit& o) { return o.kind == OutfitKind::Brood || o.kind == OutfitKind::Horde; };
            if (raiders(a) || raiders(b)) continue;
            if (a.power() || b.power()) continue;  // the Powers never go to war in the sim  // dragons and Falmer raid towns instead (World::raids)
            if (atPeaceAlways(a, b)) continue;
            std::string hold;
            if (!sharesGround(a, b, &hold)) continue;
            Relation& r = relation(a.id, b.id);
            if (r.value > -20 || r.truceUntil > now_) continue;
            if (!rng_.chance(0.015f * (-r.value / 100.0f))) continue;

            static const std::vector<std::string> sparks{ "a killing in a tavern", "a stolen herd", "an insult to {}'s leader", "a robbed caravan",
                                                          "a body left on the road" };
            std::string spark = rng_.pick(sparks);
            if (spark.find("{}") != std::string::npos) spark = std::vformat(spark, std::make_format_args(b.name));
            r.value -= rng_.range(4.0f, 12.0f);
            r.grievance += 5;
            log(EventKind::Flashpoint, std::format("Blood between {} and {} in {}: {}.", a.name, b.name, hold, spark), {}, a.id, b.id, hold);

            // Story-locked pairs (the Legion and the Stormcloaks) fight only in the game's own quests.
            if (!a.storyWar.empty() && a.storyWar == b.storyWar) continue;
            if (warBetween(a.id, b.id) || r.value > -55 || r.grievance < 15) continue;

            // The hungrier leader attacks. Hotheads and proud men start wars; cowards rarely.
            auto hunger = [&](const Outfit& o) {
                float h = 1.0f;
                if (o.agenda == Agenda::Expand || o.agenda == Agenda::Revenge) h += 1.0f;
                if (const Person* l = person(o.leader)) {
                    if (l->temper == Temper::Hothead || l->temper == Temper::Proud) h *= 2.0f;
                    if (l->temper == Temper::Coward) h *= 0.3f;
                }
                if (o.supplies < 25 || o.men < 4) h = 0;  // can't start a war without supplies, or men to send
                return h * warWeariness(o.id);
            };
            const float ha = hunger(a), hb = hunger(b);
            if (ha + hb <= 0) continue;
            if (!rng_.chance(rules::kWarStartChance * std::max(ha, hb) / 2.0f)) continue;
            if (ha >= hb) startWar(a.id, b.id, hold);
            else startWar(b.id, a.id, hold);
        }
    }
}

float World::warWeariness(OutfitId o) const {
    // Every war fought lately, and any still running, takes the appetite for another.
    float m = 1.0f;
    for (const War& w : wars_) {
        if (w.attacker != o && w.defender != o) continue;
        if (w.running()) m *= rules::kWarSecondFront;
        else if (now_ - w.ended < std::int64_t{ rules::kWarWearyDays } * kHoursPerDay) m *= rules::kWarWeary;
    }
    return m;
}

void World::startWar(OutfitId attacker, OutfitId defender, const std::string& hold) {
    if (atPeaceAlways(outfits_[attacker], outfits_[defender])) return;
    War w;
    w.id = nextWarId_++;
    w.attacker = attacker;
    w.defender = defender;
    w.hold = hold;
    w.started = now_;
    w.heat = rng_.range(40.0f, 70.0f);
    const Relation& r = relation(attacker, defender);
    w.goal = r.grievance > 40 ? WarGoal::Avenge : outfits_[attacker].agenda == Agenda::Expand ? WarGoal::WinGround : WarGoal::TakeCamp;
    wars_.push_back(w);
    static constexpr std::string_view goals[]{ "to take a camp", "to drive them out", "to win ground", "for vengeance", "to wipe them out" };
    log(EventKind::WarDeclared,
        std::format("{} went to war with {} over {} ({}).", outfits_[attacker].name, outfits_[defender].name, hold, goals[static_cast<int>(w.goal)]), {},
        attacker, defender, hold);
}

void World::endWar(War& w, std::string outcome) {
    w.ended = now_;
    w.outcome = outcome;
    Relation& r = relation(w.attacker, w.defender);
    // Both sides are spent: a long peace (longer when they agreed one), and some of the bitterness bled out.
    std::int64_t peace = rng_.range(rules::kPeaceDaysMin, rules::kPeaceDaysMax);
    if (outcome == "a truce") peace = peace * 3 / 2;
    r.truceUntil = std::max(r.truceUntil, now_ + peace * kHoursPerDay);
    r.grievance *= rules::kWarSpentGrievance;
    log(EventKind::Peace, std::format("The war between {} and {} is over: {}.", outfits_[w.attacker].name, outfits_[w.defender].name, outcome), {},
        w.attacker, w.defender, w.hold);
}

void World::killMembers(OutfitId oid, int count, War* w, std::vector<PersonId>* named) {
    Outfit& o = outfits_[oid];
    int fell = 0;  // who really died: not the wounded, nor men the outfit no longer has
    for (int k = 0; k < count; ++k) {
        if (rng_.chance(0.22f)) {
            // A named man falls (never a locked lore leader, nor one of a wipeable outfit's last seats).
            auto r = roster(oid);
            // A battle in a hold: a man away on the road (after the player, to a meeting) is not on the field.
            std::erase_if(r, [&](PersonId id) { return shieldedFromSim(people_.at(id)) || (w && onJourney(id)); });
            if (!r.empty()) {
                const PersonId victim = r[static_cast<std::size_t>(rng_.range(0, static_cast<int>(r.size()) - 1))];
                if (rng_.chance(rules::kBattleWounded)) {  // carried off the field alive, marked for life
                    Person& v = people_.at(victim);
                    static constexpr BeatenBy kField[]{ BeatenBy::Blade, BeatenBy::Blade, BeatenBy::Blunt, BeatenBy::Arrow };
                    if (const int i = injure(v, kField[rng_.range(0, 3)]); i >= 0)
                        v.story.push_back({ dateOf(now_).year, std::format("Wounded fighting for {}{}; carries {} since.", o.name, w ? " in " + w->hold : std::string{},
                                                                           rules::kInjuryWhat[i]), now_ });
                    o.men = std::max(0, o.men - 1);
                    continue;
                }
                if (patronSaves(people_.at(victim))) continue;
                if (named) named->push_back(victim);
                recordDeath(victim, false, w ? w->hold : std::string{});
                if (!people_.at(victim).alive) ++fell;
                if (o.leader == victim && !people_.at(victim).alive) o.leader = kNoPerson;
                continue;
            }
        }
        // A wipeable outfit always keeps a few men the sim can't take: only the player finishes it.
        const int floor = o.wipeable ? std::min(o.men, o.wipe.floorMen) : 0;
        const int had = o.men;
        o.men = std::max(floor, o.men - 1);
        fell += o.men < had;
    }
    if (w) (oid == w->attacker ? w->deadAttacker : w->deadDefender) += fell;
}

bool World::battle(War& w) {
    Outfit& a = outfits_[w.attacker];
    Outfit& d = outfits_[w.defender];
    auto strength = [&](const Outfit& o) {
        const float supply = 0.5f + o.supplies / 100.0f;
        return (o.men + static_cast<float>(roster(o.id).size()) * 2.5f) * supply * rng_.range(0.7f, 1.3f);
    };
    const float sa = strength(a), sd = strength(d) * 1.15f;  // defenders hold ground
    const bool attackerWins = sa > sd;
    const int lossesWinner = rng_.range(1, 4), lossesLoser = rng_.range(3, 8);
    std::vector<PersonId> fallen;
    killMembers(attackerWins ? d.id : a.id, lossesLoser, &w, &fallen);
    killMembers(attackerWins ? a.id : d.id, lossesWinner, &w, &fallen);
    battleAftermath(w, attackerWins, fallen, false);
    return attackerWins;
}

// What a battle leaves, however it was fought (settled here, or played live as a Field raid, world_battles.cpp).
void World::battleAftermath(War& w, bool attackerWins, const std::vector<PersonId>& fallen, bool player) {
    Outfit& a = outfits_[w.attacker];
    Outfit& d = outfits_[w.defender];
    ++w.battles;
    w.heat = std::min(100.0f, w.heat + 8.0f + static_cast<float>(fallen.size()) * 4.0f);
    a.supplies = std::max(0, a.supplies - 4);
    d.supplies = std::max(0, d.supplies - 3);

    std::string names;
    for (std::size_t i = 0; i < fallen.size() && i < 3; ++i) {
        if (const Person* p = person(fallen[i])) names += (names.empty() ? "" : ", ") + p->displayName();
    }
    log(EventKind::Battle,
        std::format("{} and {} clashed in {}; {} carried the day{}.", a.name, d.name, w.hold, attackerWins ? a.name : d.name,
                    names.empty() ? "" : std::format(" ({} among the dead)", names)),
        fallen, a.id, d.id, w.hold, player);
    noteBattle(attackerWins ? a.id : d.id, attackerWins ? d.id : a.id);  // how the war goes: drives and desertions (world_recruit.cpp)

    // The beaten leave their kit on the field; the winners strip their dead (world_gear.cpp).
    {
        Outfit& winner = attackerWins ? a : d;
        Outfit& loser = attackerWins ? d : a;
        gearArmouryLoss(loser, rules::kBattleLost, std::format(" after the fighting in {}", w.hold));
        const auto victors = roster(winner.id);
        int stripped = 0;
        for (PersonId f : fallen) {
            const Person* dead = person(f);
            if (!dead || dead->outfit != loser.id || victors.empty() || stripped >= 2) continue;
            gearSpoils(people_.at(victors[gearRng_.next() % victors.size()]), *dead, w.hold);
            ++stripped;
        }
    }

    levelsBattle(attackerWins ? a.id : d.id, attackerWins ? d.id : a.id, w.hold);  // those who fought practised (world_levels.cpp)
    checkpointsAfterBattle(w, attackerWins);  // the loser's roadblocks there may be overrun (world_checkpoints.cpp)

    // Take a camp in the contested hold.
    if (attackerWins && (w.goal == WarGoal::TakeCamp || w.goal == WarGoal::WinGround) && rng_.chance(0.4f)) {
        for (auto& c : camps_) {
            if (c.holder == d.id && c.hold == w.hold && canHold(a.id, c)) {  // the Falmer take no camp in the open
                campTaken(c, d.id, a.id);
                noteDefeat(d.id, a.id);  // world_alliances.cpp: those who lost to the same hand may band together
                c.holder = a.id;
                log(EventKind::CampTaken, std::format("{} took {} from {}.", a.name, c.name, d.name), {}, a.id, d.id, c.hold);
                ensureCampDuties();
                if (w.goal == WarGoal::TakeCamp) endWar(w, std::format("{} took {}", a.name, c.name));
                break;
            }
        }
    }
}

void World::warStep(War& w) {
    Outfit& a = outfits_[w.attacker];
    Outfit& d = outfits_[w.defender];
    if (!a.alive || !d.alive) {
        endWar(w, a.alive ? std::format("{} broke", d.name) : std::format("{} broke", a.name));
        return;
    }
    // No one left to send: his captains can't fight a war alone. (They did: a side whose named men the sim may not kill never
    // "broke", and three wars went on for six years, a battle a day, with thousands of dead nobody had. 2026-12-26)
    for (Outfit* o : { &a, &d })
        if (o->men <= 0) {
            noteDefeat(o->id, o == &a ? d.id : a.id);
            endWar(w, std::format("{} broke", o->name));
            return;
        }
    const std::int64_t days = (now_ - w.started) / kHoursPerDay;
    w.heat = std::max(0.0f, w.heat - 2.5f - static_cast<float>(days) * rules::kWarTiring);  // days of war wear it down
    if (rng_.chance(w.heat / 100.0f * 0.6f) && !planFieldBattle(w)) battle(w);  // planned on its ground, or settled now
    if (!w.running()) return;

    for (const auto& [x, y] : { std::pair{ &a, &d }, std::pair{ &d, &a } })
        if (bledOut(*x)) {  // it draws back while it still has an army: help from home comes once the war is over
            noteDefeat(x->id, y->id);
            endWar(w, std::format("{} had lost too many", x->name));
            return;
        }
    if (a.men + static_cast<int>(roster(a.id).size()) < 6) { noteDefeat(a.id, d.id); endWar(w, std::format("{} broke", a.name)); return; }
    if (d.men + static_cast<int>(roster(d.id).size()) < 6) { noteDefeat(d.id, a.id); endWar(w, std::format("{} broke", d.name)); return; }
    if (w.heat < 4) { endWar(w, "it burned out"); return; }

    if (days > 7 && w.heat < 35) {
        // Cowards sue for peace first.
        auto peaceOdds = [&](const Outfit& o) {
            const Person* l = person(o.leader);
            float p = 0.05f;
            if (l && l->temper == Temper::Coward) p *= 4;
            if (l && (l->temper == Temper::Hothead || l->temper == Temper::Proud)) p *= 0.4f;
            return p;
        };
        if (rng_.chance(peaceOdds(a) + peaceOdds(d))) {
            relation(a.id, d.id).value += 15;
            log(EventKind::Truce, std::format("{} and {} agreed a truce.", a.name, d.name), {}, a.id, d.id, w.hold);
            endWar(w, "a truce");
        }
    }
}

}  // namespace gb
