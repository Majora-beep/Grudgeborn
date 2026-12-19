// War battles on the contested ground (crowd-engine-compat; docs/CROWD_ENGINE_COMPAT.md). A running war's battle used to
// be settled the moment the daily round rolled it (world_wars.cpp battle). Now it is planned ahead as a raid of kind
// Field: a window on the open ground of the contested hold, each side's warband named and counted. The raid machinery
// does the rest: rumours, couriers and overheard plans tell the player; a side may ask his help or let him ride with
// it; in the window he is there, both warbands are placed and fight it out (he may join either or watch). Missed, the
// sim settles it as before. Patrols may also clash by chance where he walks (skirmishes: no warning, a few men).
//
// Sizes come from the factions, not from what the engine can carry (user, 2026-12-19): a side sends a share of its own
// men and named men, a fifth when the war is cool, up to two fifths when it burns or is fought to the end. The INI's
// battleMenMax is only a ceiling, which the plugin raises when Crowd Engine is loaded.
#include "gb/calendar.h"
#include "gb/news.h"
#include "gb/world.h"
#include "rules.h"
#include "rules_raids.h"

#include <algorithm>
#include <cmath>
#include <format>

namespace gb {

namespace R = rules::raids;

namespace {

// The hour such men take the field: armies and orders at dawn, the rest when they please (as world_raids.cpp).
bool goodHour(const Outfit& o, int hour) {
    switch (o.kind) {
    case OutfitKind::Army:
    case OutfitKind::Order: return hour >= 4 && hour <= 6;
    case OutfitKind::Family:
    case OutfitKind::Guild: return hour >= 7 && hour <= 17;
    default: return hour >= 5 && hour <= 20;
    }
}

bool sameWar(const Raid& r, const War& w) {
    return (r.raiders == w.attacker && r.target == w.defender) || (r.raiders == w.defender && r.target == w.attacker);
}

}  // namespace

bool World::planFieldBattle(War& w, bool skirmish) {
    if (historyMode_ || !raidsOn() || !settings_.raids.battles || w.hold.empty() || !w.running()) return false;
    if (skirmish && (!settings_.raids.skirmishes || !settings_.raids.live)) return false;
    for (const auto& r : raids_) {
        if (r.end != RaidEnd::Pending || r.kind != RaidTarget::Field || !sameWar(r, w)) continue;
        if (!r.skirmish) {
            if (!skirmish) return true;  // the battle already waits: no second one
            const PlannedEvent* e = plannedEvent(r.event);
            if (e && e->from - now_ < R::kSkirmishQuietHours) return false;  // on the eve of the battle the patrols hold back
            continue;
        }
        if (skirmish) return false;  // one skirmish at a time
    }
    Outfit& a = outfits_[w.attacker];
    Outfit& d = outfits_[w.defender];
    if (!a.present() || !d.present() || a.lastStand() || d.lastStand()) return false;
    // Those who never raid don't march out to a field either (broods, hordes, Powers, raids.json "never"): their wars stay
    // settled off-screen, as before.
    if (a.power() || a.kind == OutfitKind::Brood || a.kind == OutfitKind::Horde ||
        std::ranges::find(data_.raids.never, a.key) != data_.raids.never.end())
        return false;

    const float heat = std::clamp(w.heat / 100.0f, 0.0f, 1.0f);
    float share = R::kBattleShareMin + R::kBattleShareHeat * heat;
    if (w.goal == WarGoal::Exterminate || w.goal == WarGoal::TakeCamp) share += R::kBattleShareGoal;
    share = std::min(share, R::kBattleShareMax);
    const int cap = skirmish ? R::kSkirmishMenMax : std::max(2, settings_.raids.battleMenMax);
    auto men = [&](const Outfit& o, float sh) {
        if (o.men <= 0) return 0;
        return std::min(o.men, std::clamp(static_cast<int>(std::lround(static_cast<float>(o.men) * sh)), skirmish ? 1 : 2, cap));
    };
    auto named = [&](OutfitId id, float sh) {
        std::vector<PersonId> pool = roster(id);
        const bool small = pool.size() <= 4;
        std::erase_if(pool, [&](PersonId p) {
            const Person& x = people_.at(p);
            if (!x.active() || untouchable(x) || x.crippled) return true;
            return x.tier == Tier::Leader && (skirmish || (!small && !raidRng_.chance(R::kBattleLeaderChance)));
        });
        std::ranges::stable_sort(pool, [&](PersonId x, PersonId y) { return people_.at(x).tier < people_.at(y).tier; });
        const int want = skirmish ? (raidRng_.chance(0.5f) && !pool.empty() ? 1 : 0)
                                  : std::clamp(static_cast<int>(std::lround(static_cast<float>(pool.size()) * sh)), pool.empty() ? 0 : 1,
                                               R::kBattleNamedMax);
        if (pool.size() <= static_cast<std::size_t>(want)) return pool;
        // The highest-ranking man leads; the rest are drawn.
        std::vector<PersonId> crew{ pool.front() };
        std::vector<PersonId> rest(pool.begin() + 1, pool.end());
        while (crew.size() < static_cast<std::size_t>(want) && !rest.empty()) {
            const std::size_t i = static_cast<std::size_t>(raidRng_.range(0, static_cast<int>(rest.size()) - 1));
            crew.push_back(rest[i]);
            rest.erase(rest.begin() + static_cast<std::ptrdiff_t>(i));
        }
        return crew;
    };

    Raid r;
    r.raiders = w.attacker;
    r.target = w.defender;
    r.motive = RaidMotive::War;
    r.kind = RaidTarget::Field;
    r.skirmish = skirmish;
    r.defMen = men(d, share * R::kBattleDefendShare);
    r.defNamed = named(d.id, share);

    PlannedEvent e;
    e.kind = "raid";
    e.outfit = a.id;
    e.against = d.id;
    e.targetWho = d.name;
    e.spot = Spot{ SpotKind::Field,
                   (skirmish ? "the open ground of " : "the contested ground of ") + holdTitle(w.hold), w.hold, "", "", "" };
    e.actors = named(a.id, share);
    e.unnamed = men(a, share);
    if ((e.actors.empty() && e.unnamed <= 0) || (r.defNamed.empty() && r.defMen <= 0)) return false;
    if (skirmish) {
        e.from = now_;
        e.until = now_ + R::kSkirmishHours;
        e.verb = std::format("clash with {}", d.name);
    } else {
        e.from = now_ + raidRng_.range(R::kBattleLeadMin, R::kBattleLeadMax);
        for (int i = 0; i < kHoursPerDay && !goodHour(a, dateOf(e.from).hour); ++i) ++e.from;
        e.until = e.from + raidRng_.range(R::kBattleWindowMin, R::kBattleWindowMax);
        e.verb = std::format("meet {} in battle on {}", d.name, e.spot.name);
        // Allies at war with the other side may send a band (world_alliances.cpp decides who stands with whom).
        for (OutfitId al : raidAllies(a.id)) {
            const Outfit* x = outfit(al);
            if (!x || al == d.id || !x->present() || relationValue(al, d.id) > 0 || !raidRng_.chance(0.3f)) continue;
            r.raiderAllies.push_back(al);
            r.allyMen += raidRng_.range(R::kAllyMenMin, R::kAllyMenMax);
            break;
        }
        for (OutfitId al : raidAllies(d.id)) {
            const Outfit* x = outfit(al);
            if (!x || al == a.id || !x->present() || relationValue(al, a.id) > 0 || !raidRng_.chance(0.3f)) continue;
            r.targetAllies.push_back(al);
            r.defMen += raidRng_.range(R::kAllyMenMin, R::kAllyMenMax);
            break;
        }
    }
    r.suppliesAtPlan = !suppliesBurned(a.id);
    r.event = planEvent(std::move(e)).id;
    raids_.push_back(std::move(r));
    return true;
}

void World::fieldSkirmish(const PlanContext& ctx) {
    if (now_ == lastSkirmishRoll_) return;  // once per game hour
    lastSkirmishRoll_ = now_;
    if (!ctx.outdoors || !ctx.town.empty() || ctx.inCombat || ctx.inQuestScene || ctx.hold.empty()) return;
    for (auto& w : wars_) {
        if (!w.running() || w.hold != ctx.hold) continue;
        const float chance = R::kSkirmishPerHour * (0.5f + std::clamp(w.heat / 100.0f, 0.0f, 1.0f)) * settings_.raids.rate;
        if (raidRng_.chance(chance) && planFieldBattle(w, true)) return;
    }
}

void World::resolveFieldBattle(Raid& r, PlannedEvent& e, const PlannedReport* rep) {
    Outfit& a = outfits_[r.raiders];
    Outfit& t = outfits_[r.target];
    const std::string& hold = e.spot.hold;
    War* w = warBetween(r.raiders, r.target);
    e.state = PlannedState::Done;
    if (!w || !w->running()) {
        e.outcome = "The war was over before they met.";
        finishRaid(r, e, RaidEnd::CalledOff, false);
        return;
    }
    const bool live = rep && r.reported && !r.lastReport.playerLeft;
    if (!live) {
        if (r.skirmish) {  // patrols that never met in front of anyone: nothing worth a chronicle line
            e.outcome = "The patrols missed each other.";
            finishRaid(r, e, RaidEnd::CalledOff, false);
            return;
        }
        const bool attackersWon = battle(*w) == (w->attacker == r.raiders);
        e.outcome = std::format("{} carried the day on {}.", attackersWon ? a.name : t.name, e.spot.name);
        if (r.helpAccepted && attackersWon) standingLoss(t.id, R::kAcceptedNoShow, "promised to stand with them in battle and never came");
        finishRaid(r, e, attackersWon ? RaidEnd::Success : RaidEnd::Repelled, false);
        return;
    }

    // It was fought in front of the player: the game's count of who fell decides it.
    const RaidReport& lr = r.lastReport;
    std::vector<PersonId> fallen;
    int namedDeadA = 0, namedDeadD = 0;
    for (PersonId id : e.actors)
        if (const Person* p = person(id); p && !p->alive) fallen.push_back(id), ++namedDeadA;
    for (PersonId id : r.defNamed)
        if (const Person* p = person(id); p && !p->alive) fallen.push_back(id), ++namedDeadD;
    const int unnamedDeadA = std::clamp(lr.raidersKilled - namedDeadA, 0, e.unnamed);
    const int unnamedDeadD = std::clamp(lr.defendersKilled - namedDeadD, 0, r.defMen);
    a.men = std::max(0, a.men - unnamedDeadA);
    t.men = std::max(0, t.men - unnamedDeadD);
    (w->attacker == r.raiders ? w->deadAttacker : w->deadDefender) += lr.raidersKilled;
    (w->attacker == r.raiders ? w->deadDefender : w->deadAttacker) += lr.defendersKilled;

    auto standing = [](int placed, int killed) { return placed > 0 ? static_cast<float>(placed - killed) / static_cast<float>(placed) : 0.0f; };
    const float ra = standing(lr.raidersPlaced, lr.raidersKilled), rd = standing(lr.defendersPlaced, lr.defendersKilled);
    const bool attackersWon = ra > 0.0f && (rd <= 0.0f || ra > rd * R::kBattleHoldEdge);
    const bool withAttackers = lr.defendersKilledByPlayer > 0 && lr.raidersKilledByPlayer == 0;
    const bool withDefenders = lr.raidersKilledByPlayer > 0 && lr.defendersKilledByPlayer == 0;
    const bool player = withAttackers || withDefenders;

    if (r.skirmish) {
        log(EventKind::Battle, std::format("Patrols of {} and {} clashed in {}; {} had the better of it.", a.name, t.name, holdTitle(hold),
                                           attackersWon ? a.name : t.name),
            fallen, a.id, t.id, hold, player);
        w->heat = std::min(100.0f, w->heat + 2.0f);
    } else {
        battleAftermath(*w, attackersWon == (w->attacker == r.raiders), fallen, player);
    }
    e.outcome = std::format("{} carried the day on {}.", attackersWon ? a.name : t.name, e.spot.name);

    // The player's part: favour with the side he fought for, and the other side's grudge.
    const float scale = r.skirmish ? 0.5f : 1.0f;
    if (withDefenders) {
        raidStandingMove(t.id, a.id, R::kHelpFavour * scale * (attackersWon ? 0.5f : 1.0f), R::kFoilLoss * scale,
                         std::format("stood with them against {} on {}", a.name, e.spot.name));
        if (!attackersWon) raidersHoldGrudge(r, e);
        log(EventKind::PlayerDeed, std::format("You fought beside {} against {} on {}{}.", t.name, a.name, e.spot.name,
                                               attackersWon ? ", and lost the field" : ", and held it"),
            {}, t.id, a.id, hold, true);
    } else if (withAttackers) {
        raidStandingMove(a.id, t.id, R::kJoinFavour * scale * (attackersWon ? 1.0f : 0.5f), R::kJoinLoss * scale,
                         std::format("fought with {} against them on {}", a.name, e.spot.name));
        log(EventKind::PlayerDeed, std::format("You fought beside {} against {} on {}{}.", a.name, t.name, e.spot.name,
                                               attackersWon ? ", and won the field" : ", and were beaten back"),
            {}, a.id, t.id, hold, true);
    }
    finishRaid(r, e, attackersWon ? RaidEnd::Success : RaidEnd::Repelled, player);
}

}  // namespace gb
