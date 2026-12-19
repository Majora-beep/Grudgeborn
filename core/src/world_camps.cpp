// World: camps and hideouts as places. Who holds which, clearing and moving in, lawful raids on outlaw camps, the
// treasury (one strongbox per outfit, known to a few officers), the supply cache and the supply caravans that fill it.
// The plugin reports what the player does there (plugin/src/camps.cpp); everything else happens off-screen.
#include "gb/calendar.h"
#include "gb/world.h"
#include "rules.h"
#include "rules_gear.h"

#include <algorithm>
#include <format>
#include <nlohmann/json.hpp>

namespace gb {

using nlohmann::json;

// ---- queries --------------------------------------------------------------------------------------------------

bool World::outlaw(OutfitId id) const {
    const Outfit* o = outfit(id);
    return o && std::ranges::find(data_.outlaws, o->key) != data_.outlaws.end();
}

bool World::dweller(OutfitId id) const {
    const Outfit* o = outfit(id);
    return o && std::ranges::find(data_.dwellers, o->key) != data_.dwellers.end();
}

// The Falmer live under the earth, in their hives and the Dwemer ruins they took; they never come up to hold a camp in
// the open. And no one from above settles in a Falmer hive (a Dwemer ruin may hold bandits or the Afflicted).
bool World::canHold(OutfitId id, const Camp& c) const {
    return dweller(id) ? !c.dark.empty() : c.dark != "hive";
}

int World::campIndex(std::string_view key) const {
    for (std::size_t i = 0; i < camps_.size(); ++i)
        if (camps_[i].name == key || (!camps_[i].location.empty() && camps_[i].location == key)) return static_cast<int>(i);
    return -1;
}

int World::treasuryCamp(OutfitId id) const {
    for (std::size_t i = 0; i < camps_.size(); ++i)
        if (camps_[i].holder == id && camps_[i].treasury) return static_cast<int>(i);
    return -1;
}

int World::suppliesCamp(OutfitId id) const {
    for (std::size_t i = 0; i < camps_.size(); ++i)
        if (camps_[i].holder == id && camps_[i].supplies) return static_cast<int>(i);
    return -1;
}

int World::treasuryCoin(OutfitId id) const {
    const Outfit* o = outfit(id);
    return o ? rules::treasuryCoin(o->money) : 0;
}

bool World::suppliesBurned(OutfitId id) const {
    auto it = burnedUntil_.find(id);
    return it != burnedUntil_.end() && it->second > now_;
}

bool World::campHostile(int camp) const {
    if (camp < 0 || camp >= static_cast<int>(camps_.size())) return false;
    const Camp& c = camps_[static_cast<std::size_t>(camp)];
    const Outfit* o = outfit(c.holder);
    if (!o) return false;
    if (o->playerHeat >= 30) return true;  // Wanted or worse
    for (const auto& [id, p] : people_)
        if (p.outfit == c.holder && p.nemesis && p.active() && p.lastSeenHold == c.hold) return true;
    return false;
}

float World::suspicion(PersonId id) const {
    auto it = suspicion_.find(id);
    return it == suspicion_.end() ? 0.0f : it->second;
}

std::vector<PersonId> World::campGarrison(int camp, int count) const {
    std::vector<PersonId> out;
    if (camp < 0 || camp >= static_cast<int>(camps_.size()) || count <= 0) return out;
    const Camp& c = camps_[static_cast<std::size_t>(camp)];
    if (c.holder == kNoOutfit) return out;
    // One officer who knows the strongbox, then soldiers.
    for (PersonId id : c.knowers) {
        const Person* p = person(id);
        if (p && p->active() && p->outfit == c.holder && p->tier != Tier::Leader && !untouchable(*p)) {
            out.push_back(id);
            break;
        }
    }
    for (PersonId id : roster(c.holder)) {
        if (static_cast<int>(out.size()) >= count) break;
        const Person& p = people_.at(id);
        if (p.tier == Tier::Soldier && !p.crippled && std::ranges::find(out, id) == out.end()) out.push_back(id);
    }
    return out;
}

// ---- duties: where the treasury and the supplies are kept ---------------------------------------------------------

void World::pickKnowers(Camp& c, const Outfit& o) {
    // The leader, the captains and one or two lieutenants know; the men don't.
    c.knowers.clear();
    std::vector<PersonId> lieutenants;
    for (PersonId id : roster(o.id)) {
        const Person& p = people_.at(id);
        if (p.tier == Tier::Leader || p.tier == Tier::Captain) c.knowers.push_back(id);
        else if (p.tier == Tier::Lieutenant) lieutenants.push_back(id);
    }
    const int extra = std::min(static_cast<int>(lieutenants.size()), rng_.range(1, 2));
    for (int i = 0; i < extra; ++i) {
        const auto k = static_cast<std::size_t>(rng_.range(0, static_cast<int>(lieutenants.size()) - 1));
        c.knowers.push_back(lieutenants[k]);
        lieutenants.erase(lieutenants.begin() + static_cast<std::ptrdiff_t>(k));
    }
}

void World::ensureCampDuties() {
    for (const auto& o : outfits_) {
        std::vector<std::size_t> own;
        int treasury = 0, supplies = 0;
        for (std::size_t c = 0; c < camps_.size(); ++c) {
            if (camps_[c].holder != o.id) continue;
            own.push_back(c);
            treasury += camps_[c].treasury;
            supplies += camps_[c].supplies;
        }
        if (own.empty()) continue;
        // More than one (an old save, a war's camp swap): keep one.
        for (std::size_t c : own) {
            if (camps_[c].treasury && treasury > 1) { camps_[c].treasury = false; --treasury; }
            if (camps_[c].supplies && supplies > 1) { camps_[c].supplies = false; --supplies; }
        }
        if (treasury == 0) {
            Camp& c = camps_[own[static_cast<std::size_t>(rng_.range(0, static_cast<int>(own.size()) - 1))]];
            c.treasury = true;
            c.stocked = c.taken = 0;
            c.strongboxRef = 0;
            pickKnowers(c, o);
        }
        if (supplies == 0) {
            Camp& c = camps_[own[static_cast<std::size_t>(rng_.range(0, static_cast<int>(own.size()) - 1))]];
            c.supplies = true;
            c.suppliesLost = 0;
        }
    }
    for (auto& c : camps_) {
        if (!c.treasury) c.knowers.clear();
        if (c.holder == kNoOutfit) c.treasury = c.supplies = false;
    }
}

void World::moveTreasury(Outfit& o, int fromCamp, bool robbed) {
    Camp* from = fromCamp >= 0 ? &camps_[static_cast<std::size_t>(fromCamp)] : nullptr;
    std::vector<PersonId> oldKnowers = from ? from->knowers : std::vector<PersonId>{};
    std::vector<std::size_t> own;
    for (std::size_t c = 0; c < camps_.size(); ++c)
        if (camps_[c].holder == o.id && static_cast<int>(c) != fromCamp) own.push_back(c);
    if (from) {
        from->treasury = false;
        from->knowers.clear();
        from->taken = 0;
    }
    std::string where = "on the road";
    if (!own.empty()) {
        Camp& to = camps_[own[static_cast<std::size_t>(rng_.range(0, static_cast<int>(own.size()) - 1))]];
        to.treasury = true;
        to.stocked = to.taken = 0;
        to.strongboxRef = 0;
        // Fewer know this time: the leader and his captains.
        to.knowers.clear();
        for (PersonId id : roster(o.id)) {
            const Person& p = people_.at(id);
            if (p.tier == Tier::Leader || p.tier == Tier::Captain) to.knowers.push_back(id);
        }
        where = to.name;
    }
    if (!robbed) return;
    // Whoever knew where it was falls under suspicion; the leader himself doesn't.
    std::vector<PersonId> suspects;
    for (PersonId id : oldKnowers) {
        Person* p = person(id);
        if (!p || !p->active() || p->outfit != o.id || id == o.leader) continue;
        float s = 0.35f + rng_.range(0.0f, 0.3f);
        if (p->hasQuirk(QTraitor)) s += 0.25f;
        if (p->hasQuirk(QBraggart) || p->hasQuirk(QDrunk)) s += 0.15f;  // talks in taverns
        if (p->hasQuirk(QHonest)) s -= 0.15f;
        suspicion_[id] = std::clamp(suspicion(id) + s, 0.0f, 1.0f);
        p->stress = std::min(1.0f, p->stress + 0.2f);
        p->memories.push_back({ now_, "suspected over the lost treasury", 1.5f });
        suspects.push_back(id);
    }
    std::string names;
    for (std::size_t i = 0; i < suspects.size() && i < 3; ++i) names += (names.empty() ? "" : ", ") + people_.at(suspects[i]).displayName();
    log(EventKind::Feud,
        std::format("{} moved what was left of their coin to {}{}.", o.name, where, names.empty() ? "" : std::format("; {} are under suspicion", names)),
        suspects, o.id, kNoOutfit, from ? from->hold : std::string{});
}

// ---- clearing and moving in ---------------------------------------------------------------------------------------

void World::campSeen(int camp, bool gameCleared) {
    if (camp < 0 || camp >= static_cast<int>(camps_.size())) return;
    camps_[static_cast<std::size_t>(camp)].gameCleared = gameCleared ? 1 : 0;
}

void World::campCleared(int camp, bool byPlayer) {
    if (camp < 0 || camp >= static_cast<int>(camps_.size())) return;
    kidnapCampLost(camp, byPlayer);  // a follower held there (world_kidnap.cpp)
    Camp& c = camps_[static_cast<std::size_t>(camp)];
    c.clearedAt = now_;
    c.clearedUntil = now_ + std::int64_t{ rng_.range(rules::kEmptyDaysMin, rules::kEmptyDaysMax) } * kHoursPerDay;
    Outfit* o = outfit(c.holder);
    if (!o) {
        log(EventKind::CampCleared, byPlayer ? std::format("You cleared {}.", c.name) : std::format("{} was emptied.", c.name), {}, kNoOutfit, kNoOutfit,
            c.hold, byPlayer);
        return;
    }
    c.formerHolder = o->id;
    if (byPlayer && o->alive && !o->away() && o->wipeable && o->lastStand()) {
        // A last stand gave up every other camp: this is its base, and clearing it ends them, whoever is still inside.
        wipeOut(*o, false, std::format("You cleared {}, the last hold of {}. They are finished.", c.name, o->name), 0.7f);
        c.holder = kNoOutfit;
        c.treasury = c.supplies = false;
        c.knowers.clear();
        ensureCampDuties();
        return;
    }
    if (byPlayer) papersFound(camp, false);  // orders left behind name who ran it (world_leads.cpp)
    c.holder = kNoOutfit;
    const bool hadTreasury = c.treasury, hadSupplies = c.supplies;
    c.treasury = c.supplies = false;
    c.knowers.clear();
    c.suppliesLost = 0;
    if (hadSupplies) o->supplies = std::max(0, o->supplies - static_cast<int>(rules::kSupplyLoss / 2));
    if (byPlayer) {
        if (o->wipeable) wipeableCampLoss(*o, c.hold);        // counts toward their last stand and wipe-out
        else o->men = std::max(0, o->men - rng_.range(3, 8));  // the unnamed men who fell there
        o->playerHeat = std::min(100.0f, o->playerHeat + rules::kClearedHeat);
    }
    // Cleared by the player: they lose the ground there too, unless another of their camps still stands in that hold.
    const bool stillThere = std::ranges::any_of(camps_, [&](const Camp& k) { return k.holder == o->id && k.hold == c.hold; });
    std::string ground;
    if (byPlayer && !stillThere && o->holds.size() > 1) {
        if (auto it = std::ranges::find(o->holds, c.hold); it != o->holds.end()) {
            o->holds.erase(it);
            ground = std::format(" and their hold on {}", c.hold);
        }
    }
    log(EventKind::CampCleared,
        byPlayer ? std::format("You cleared {}; {} lost it{}.", c.name, o->name, ground) : std::format("{} lost {}{}.", o->name, c.name, ground), {}, o->id,
        kNoOutfit, c.hold, byPlayer);
    if (hadTreasury) moveTreasury(*o, camp, false);
    ensureCampDuties();
}

void World::campReset(int camp) {
    if (camp < 0 || camp >= static_cast<int>(camps_.size())) return;
    Camp& c = camps_[static_cast<std::size_t>(camp)];
    c.gameCleared = 0;
    c.stocked = c.taken = 0;  // the reset refilled the containers with the game's own loot: stock again on the next visit
    c.strongboxRef = 0;
    c.suppliesLost = 0;
    if (c.holder == kNoOutfit) resettle(c, true);  // the game filled it: someone holds it now
    c.clearedUntil = 0;
}

// Someone moves into an empty camp: its old holder coming back, or a rival from that ground (outlaws take outlaw
// places, the lawful take forts). Story-war rivals never take each other's places.
void World::resettle(Camp& c, bool now) {
    if (c.holder != kNoOutfit) return;
    if (!now && (c.clearedUntil > now_ || !rng_.chance(rules::kResettleChancePerDay))) return;
    const Outfit* former = outfit(c.formerHolder);
    const bool wantOutlaw = former ? outlaw(former->id) : true;
    std::vector<OutfitId> pool;
    std::vector<float> weights;
    for (const auto& o : outfits_) {
        if (!o.present() || o.kind == OutfitKind::Brood || outlaw(o.id) != wantOutlaw || !canHold(o.id, c) || !onGround(o, c.hold)) continue;
        const bool isFormer = former && o.id == former->id;
        if (!isFormer) {
            if (std::ranges::find(o.holds, c.hold) == o.holds.end()) continue;
            if (former) {
                if (relationValue(o.id, former->id) >= 0) continue;
                if (!o.storyWar.empty() && o.storyWar == former->storyWar) continue;
            }
        }
        float w = (isFormer ? 1.5f : 1.0f) + static_cast<float>(o.men) / 20.0f;
        if (!isFormer && o.agenda == Agenda::Expand) w += 1.0f;
        pool.push_back(o.id);
        weights.push_back(w);
    }
    c.clearedUntil = 0;
    if (pool.empty()) return;
    Outfit& o = outfits_[pool[rng_.weighted(weights)]];
    c.holder = o.id;
    if (std::ranges::find(o.holds, c.hold) == o.holds.end() && !c.hold.empty()) o.holds.push_back(c.hold);  // back on that ground
    const bool back = former && o.id == former->id;
    log(EventKind::CampTaken,
        back ? std::format("{} came back to {}.", o.name, c.name)
             : std::format("{} moved into {}{}.", o.name, c.name, former ? std::format(", empty since {} lost it", former->name) : std::string{}),
        {}, o.id, former ? former->id : kNoOutfit, c.hold);
    ensureCampDuties();
}

// The hold guard, the armies and the orders go after outlaw camps near their own ground. Off-screen: the game's own
// occupants stay until its respawn; then whoever holds the camp in the world is who lives there.
void World::lawfulRaids() {
    if (raidsOn() && settings_.raids.lawful) return;  // the law's purges are planned as raids (world_raids.cpp lawfulRaidPlans)
    for (std::size_t i = 0; i < camps_.size(); ++i) {
        Camp& c = camps_[i];
        if (c.holder == kNoOutfit || !outlaw(c.holder) || c.hold.empty() || c.dark == "hive") continue;  // no one storms a hive
        Outfit& holder = outfits_[c.holder];
        if (!holder.present()) continue;
        for (auto& law : outfits_) {
            if (!law.present() || !rules::raidsOutlaws(law.kind) || outlaw(law.id)) continue;
            if (std::ranges::find(law.holds, c.hold) == law.holds.end()) continue;
            const float hate = relationValue(law.id, holder.id) < -40 ? 1.5f : 1.0f;
            if (!rng_.chance(rules::kLawfulRaidChance * hate * (1.0f + static_cast<float>(law.men) / 40.0f))) continue;
            int camps = 0;
            for (const auto& k : camps_) camps += k.holder == holder.id;
            const float garrison = (static_cast<float>(holder.men) / std::max(1, camps) + 3.0f) * 1.3f * rng_.range(0.7f, 1.3f);
            const float raiders = (static_cast<float>(law.men) * 0.3f + 2.0f) * rng_.range(0.7f, 1.3f);
            std::vector<PersonId> fallen;
            const bool won = raiders > garrison;
            killMembers(holder.id, won ? rng_.range(2, 4) : rng_.range(0, 2), nullptr, &fallen);
            killMembers(law.id, won ? rng_.range(0, 2) : rng_.range(1, 3), nullptr, &fallen);
            Relation& r = relation(law.id, holder.id);
            r.value -= 3;
            r.grievance += 2;
            if (won) {
                log(EventKind::Battle, std::format("{} stormed {} and drove {} out.", law.name, c.name, holder.name), fallen, law.id, holder.id, c.hold);
                campCleared(static_cast<int>(i), false);
            } else {
                log(EventKind::Battle, std::format("{} went for {} at {} and were beaten back.", law.name, holder.name, c.name), fallen, law.id, holder.id, c.hold);
            }
            return;  // one raid a day across Skyrim at most
        }
    }
}

// A war won the camp: what was kept there changes hands too.
void World::campTaken(Camp& c, OutfitId from, OutfitId to) {
    kidnapCampLost(static_cast<int>(&c - camps_.data()), false);  // a follower held there (world_kidnap.cpp)
    Outfit& d = outfits_[from];
    Outfit& a = outfits_[to];
    c.formerHolder = from;
    if (c.treasury) {
        const int loot = d.money * 2 / 5;
        d.money -= loot;
        a.money += loot;
        log(EventKind::Robbery, std::format("{} found {}'s strongbox at {}: {} septims.", a.name, d.name, c.name, loot), {}, to, from, c.hold);
        moveTreasury(d, static_cast<int>(&c - camps_.data()), false);
    }
    if (c.supplies) {
        d.supplies = std::max(0, d.supplies - 20);
        a.supplies = std::min(100, a.supplies + 15);
    }
    c.treasury = c.supplies = false;
    c.knowers.clear();
    c.stocked = c.taken = 0;
    c.strongboxRef = 0;
    c.suppliesLost = 0;
}

// ---- the player at the strongbox and the supply cache ---------------------------------------------------------------

void World::treasuryStocked(int camp, int coin, std::uint32_t strongboxRef) {
    if (camp < 0 || camp >= static_cast<int>(camps_.size())) return;
    Camp& c = camps_[static_cast<std::size_t>(camp)];
    c.stocked = std::max(0, coin);
    c.taken = 0;
    c.strongboxRef = coin > 0 ? strongboxRef : c.strongboxRef;
}

int World::robTreasury(int camp, int coinTaken) {
    if (camp < 0 || camp >= static_cast<int>(camps_.size()) || coinTaken <= 0) return 0;
    Camp& c = camps_[static_cast<std::size_t>(camp)];
    Outfit* o = outfit(c.holder != kNoOutfit ? c.holder : c.formerHolder);
    if (!o) return 0;
    if (c.treasury) leadsOnCamp(camp, PlanKind::Treasury);  // world_intel.cpp: before they move it
    const int drained = rules::treasuryDrain(coinTaken, o->money);
    o->money -= drained;
    o->gear.fund = std::min(o->gear.fund, o->money);
    const int before = c.stocked;
    c.stocked = std::max(0, c.stocked - coinTaken);
    c.taken += coinTaken;
    if (c.taken == coinTaken) papersFound(camp, true);  // the first look inside: the ledger    // Robbed once a real share is gone: they move it and come looking.
    if (c.treasury && c.holder == o->id && c.taken >= std::min(100, std::max(1, (c.taken + c.stocked) / 2))) {
        o->playerHeat = std::min(100.0f, o->playerHeat + rules::kTreasuryRobbedHeat);
        if (const Person* l = person(o->leader); l && (l->temper == Temper::Greedy || l->temper == Temper::Proud))
            o->playerHeat = std::min(100.0f, o->playerHeat + 10);
        log(EventKind::PlayerDeed, std::format("You robbed {}'s strongbox at {} ({} septims).", o->name, c.name, c.taken), {}, o->id, kNoOutfit, c.hold, true);
        gearArmouryLoss(*o, rules::kTreasuryRobbed, " since their strongbox was robbed");
        moveTreasury(*o, camp, true);
    } else if (before > 0 && c.stocked == 0 && !c.treasury) {
        log(EventKind::PlayerDeed, std::format("You took the last of {}'s coin from {}.", o->name, c.name), {}, o->id, kNoOutfit, c.hold, true);
    }
    return drained;
}

void World::destroySupplies(int camp, float share) {
    if (camp < 0 || camp >= static_cast<int>(camps_.size()) || share <= 0) return;
    Camp& c = camps_[static_cast<std::size_t>(camp)];
    Outfit* o = outfit(c.holder);
    if (!o || !c.supplies) return;
    share = std::min(share, 1.0f - c.suppliesLost);
    if (share <= 0) return;
    c.suppliesLost += share;
    gearArmouryLoss(*o, rules::kSuppliesBurned * share, " since their stores were burned");
    o->supplies = std::max(0, o->supplies - static_cast<int>(rules::kSupplyLoss * share + 0.5f));
    o->playerHeat = std::min(100.0f, o->playerHeat + rules::kSuppliesBurnedHeat * share);
    if (c.suppliesLost >= 0.5f) {
        leadsOnCamp(camp, PlanKind::Supplies);  // world_intel.cpp
        // The cache is gone: they can't stock up for a while, and keep the next one elsewhere if they can.
        burnedUntil_[o->id] = now_ + std::int64_t{ rng_.range(rules::kBurnedDaysMin, rules::kBurnedDaysMax) } * kHoursPerDay;
        o->supplies = std::min(o->supplies, rules::kBurnedSupplyCap);
        c.supplies = false;
        c.suppliesLost = 0;
        log(EventKind::PlayerDeed, std::format("You destroyed {}'s supplies at {}. They are short of food and horses.", o->name, c.name), {}, o->id,
            kNoOutfit, c.hold, true);
        std::vector<std::size_t> other;
        for (std::size_t k = 0; k < camps_.size(); ++k)
            if (camps_[k].holder == o->id && &camps_[k] != &c) other.push_back(k);
        if (!other.empty()) camps_[other[static_cast<std::size_t>(rng_.range(0, static_cast<int>(other.size()) - 1))]].supplies = true;
        else c.supplies = true;  // nowhere else: they start again in the same place
    }
}

// ---- caravans ------------------------------------------------------------------------------------------------------

void World::caravansDaily() {
    for (auto& o : outfits_) {
        if (!o.present() || !rules::runsCaravans(o.kind) || o.supplies >= 75 || o.money < rules::kCaravanCost + 20) continue;
        if (std::ranges::any_of(caravans_, [&](const Caravan& k) { return k.outfit == o.id && k.state == Caravan::State::Underway; })) continue;
        const int to = suppliesCamp(o.id);
        if (to < 0 || !rng_.chance(rules::kCaravanChancePerDay)) continue;
        const Camp& dest = camps_[static_cast<std::size_t>(to)];
        Caravan k;
        k.id = nextCaravanId_++;
        k.outfit = o.id;
        k.to = dest.name;
        k.toHold = dest.hold;
        // From another of their camps, preferably in another hold; else from a market town on their ground.
        std::vector<std::size_t> from;
        for (std::size_t c = 0; c < camps_.size(); ++c)
            if (camps_[c].holder == o.id && static_cast<int>(c) != to) from.push_back(c);
        std::ranges::stable_partition(from, [&](std::size_t c) { return camps_[c].hold != dest.hold; });
        if (!from.empty() && rng_.chance(0.7f)) {
            const Camp& src = camps_[from[static_cast<std::size_t>(rng_.range(0, std::min(1, static_cast<int>(from.size()) - 1)))]];
            k.from = src.name;
            k.fromHold = src.hold;
        } else {
            k.fromHold = o.holds.empty() ? dest.hold : rng_.pick(o.holds);
            auto towns = data_.holdTowns.find(k.fromHold);
            if (towns == data_.holdTowns.end() || towns->second.empty()) continue;
            k.fromTown = rng_.pick(towns->second);
        }
        const bool sameHold = k.fromHold == k.toHold;
        k.departs = now_ + rng_.range(1, 10);
        k.arrives = k.departs + (sameHold ? rng_.range(8, 16) : rng_.range(18, 40));
        k.cargo = rng_.range(12, 20);
        k.coin = rng_.range(30, 120);
        o.money -= rules::kCaravanCost;
        // A lieutenant and a few soldiers ride with it.
        for (PersonId id : roster(o.id)) {
            const Person& p = people_.at(id);
            if (untouchable(p) || p.crippled) continue;
            if (p.tier == Tier::Lieutenant && std::ranges::none_of(k.guards, [&](PersonId g) { return people_.at(g).tier == Tier::Lieutenant; })) k.guards.push_back(id);
            else if (p.tier == Tier::Soldier && static_cast<int>(k.guards.size()) < 4) k.guards.push_back(id);
        }
        // A rival who shares that road may be waiting for it.
        for (const auto& r : outfits_) {
            if (r.id == o.id || !r.present() || relationValue(r.id, o.id) > -40) continue;
            const bool onRoad = std::ranges::find(r.holds, k.fromHold) != r.holds.end() || std::ranges::find(r.holds, k.toHold) != r.holds.end();
            if (onRoad && rng_.chance(rules::kCaravanAmbushChance)) { k.ambusher = r.id; break; }
        }
        caravans_.push_back(std::move(k));
    }
    // Keep the record short: the last few per outfit are enough.
    std::erase_if(caravans_, [&](const Caravan& k) { return k.state != Caravan::State::Underway && now_ - k.arrives > std::int64_t{ 20 } * kHoursPerDay; });
}

void World::caravansHourly() {
    for (auto& k : caravans_) {
        if (k.state != Caravan::State::Underway || now_ < k.arrives) continue;
        Outfit& o = outfits_[k.outfit];
        if (k.ambusher != kNoOutfit && !k.encountered && outfits_[k.ambusher].present()) {
            Outfit& r = outfits_[k.ambusher];
            k.state = Caravan::State::Raided;
            r.money += k.coin + k.cargo * 5;
            Relation& rel = relation(r.id, o.id);
            rel.value -= 8;
            rel.grievance += 6;
            std::vector<PersonId> fallen;
            killMembers(o.id, rng_.range(0, 2), nullptr, &fallen);
            log(EventKind::Robbery, std::format("{} fell on a supply caravan of {} on the road to {}.", r.name, o.name, k.to), fallen, r.id, o.id, k.toHold);
            continue;
        }
        k.state = Caravan::State::Arrived;
        o.supplies = std::min(suppliesBurned(o.id) ? rules::kBurnedSupplyCap : 100, o.supplies + k.cargo);
        leadsOnCaravan(k, true);  // world_intel.cpp: met on the road, its ambushers never struck
        if (o.gear.armoury >= 0) o.gear.armoury += rules::kCaravanArrived * settings_.gearPace;  // arms came with the food (capped daily)
    }
}

void World::raidCaravan(std::uint32_t id, bool byPlayer) {
    for (auto& k : caravans_) {
        if (k.id != id || k.state != Caravan::State::Underway) continue;
        k.state = Caravan::State::Raided;
        k.raidedByPlayer = byPlayer;
        leadsOnCaravan(k, false);  // world_intel.cpp
        Outfit& o = outfits_[k.outfit];
        if (byPlayer) o.playerHeat = std::min(100.0f, o.playerHeat + rules::kCaravanRaidedHeat);
        gearArmouryLoss(o, rules::kCaravanRaided, " since a caravan of theirs was raided");
        log(EventKind::PlayerDeed,
            byPlayer ? std::format("You raided a supply caravan of {} bound for {}.", o.name, k.to) : std::format("A supply caravan of {} never reached {}.", o.name, k.to),
            k.guards, o.id, kNoOutfit, k.toHold, byPlayer);
        return;
    }
}

const Caravan* World::caravanThrough(const std::string& hold) const {
    if (hold.empty()) return nullptr;
    for (const auto& k : caravans_) {
        if (k.state != Caravan::State::Underway || k.encountered) continue;
        if (now_ < k.departs + 1 || now_ > k.arrives - 1) continue;
        if (k.fromHold == hold || k.toHold == hold) return &k;
    }
    return nullptr;
}

void World::caravanEncountered(std::uint32_t id) {
    for (auto& k : caravans_)
        if (k.id == id) k.encountered = true;
}

// ---- suspects ------------------------------------------------------------------------------------------------------

void World::suspectsDaily() {
    for (auto it = suspicion_.begin(); it != suspicion_.end();) {
        Person* p = person(it->first);
        if (!p || !p->active()) { it = suspicion_.erase(it); continue; }
        Outfit* o = outfit(p->outfit);
        const Person* leader = o ? person(o->leader) : nullptr;
        // A hard leader makes an example of a man he can't stop suspecting.
        if (o && leader && it->second > 0.6f && !untouchable(*p) && (leader->temper == Temper::Hothead || leader->temper == Temper::Cold) &&
            rng_.chance(0.03f)) {
            log(EventKind::Death, std::format("{} had {} put to death over the lost treasury.", leader->displayName(), p->displayName()), { p->id, leader->id }, o->id,
                kNoOutfit, p->lastSeenHold);
            recordDeath(p->id, false, p->lastSeenHold);
            it = suspicion_.erase(it);
            continue;
        }
        it->second -= 0.01f;  // slowly forgotten, never quite
        if (it->second <= 0.05f) it = suspicion_.erase(it);
        else ++it;
    }
}

// ---- the day ---------------------------------------------------------------------------------------------------------

void World::campsDaily() {
    for (auto& c : camps_) {
        if (c.holder == kNoOutfit && c.clearedAt != 0) resettle(c, false);
        else if (c.clearedUntil && c.clearedUntil <= now_) c.clearedUntil = 0;
    }
    lawfulRaids();
    caravansDaily();
    suspectsDaily();
    // No cache, no stocking up: the cap holds until they have somewhere to keep it again.
    for (auto it = burnedUntil_.begin(); it != burnedUntil_.end();) {
        if (it->second <= now_) { it = burnedUntil_.erase(it); continue; }
        Outfit& o = outfits_[it->first];
        o.supplies = std::min(o.supplies, rules::kBurnedSupplyCap);
        ++it;
    }
    // Knowers who died are replaced by whoever holds the seat now.
    for (auto& c : camps_) {
        if (!c.treasury || c.holder == kNoOutfit) continue;
        std::erase_if(c.knowers, [&](PersonId id) { const Person* p = person(id); return !p || !p->active() || p->outfit != c.holder; });
        const Outfit& o = outfits_[c.holder];
        if (std::ranges::none_of(c.knowers, [&](PersonId id) { return id != o.leader; })) pickKnowers(c, o);  // new officers are told
    }
}

// ---- save ------------------------------------------------------------------------------------------------------------

json World::campsToJson() const {
    json camps = json::array();
    for (const auto& c : camps_) {
        camps.push_back({ { "name", c.name }, { "holder", c.holder }, { "cleared", c.clearedUntil }, { "treasury", c.treasury }, { "supplies", c.supplies },
                          { "former", c.formerHolder }, { "clearedAt", c.clearedAt }, { "gameCleared", c.gameCleared }, { "knowers", c.knowers },
                          { "stocked", c.stocked }, { "taken", c.taken }, { "box", c.strongboxRef }, { "lost", c.suppliesLost } });
    }
    return camps;
}

void World::campsFromJson(const json& camps, const std::vector<OutfitId>& remap) {
    auto map = [&](OutfitId old) { return old < remap.size() ? remap[old] : kNoOutfit; };
    camps_ = data_.camps;
    std::vector<bool> inSave(camps_.size(), false);
    for (const auto& cj : camps) {
        for (std::size_t i = 0; i < camps_.size(); ++i) {
            Camp& c = camps_[i];
            if (c.name != cj.value("name", "")) continue;
            inSave[i] = true;
            c.holder = map(cj.value("holder", kNoOutfit));
            c.clearedUntil = cj.value("cleared", std::int64_t{ 0 });
            c.treasury = cj.value("treasury", false);
            c.supplies = cj.value("supplies", false);
            c.formerHolder = map(cj.value("former", kNoOutfit));
            c.clearedAt = cj.value("clearedAt", std::int64_t{ 0 });
            c.gameCleared = cj.value("gameCleared", std::int8_t{ -1 });
            c.knowers = cj.value("knowers", std::vector<PersonId>{});
            c.stocked = cj.value("stocked", 0);
            c.taken = cj.value("taken", 0);
            c.strongboxRef = cj.value("box", 0u);
            c.suppliesLost = cj.value("lost", 0.0f);
        }
    }
    // Camps the data gained since this save (the resolver's proposals): their holders from the data.
    for (std::size_t i = 0; i < camps_.size() && i < data_.campHolders.size(); ++i) {
        if (inSave[i]) continue;
        if (Outfit* o = outfitByKey(data_.campHolders[i])) camps_[i].holder = o->id;
    }
    // A holder that may not hold its camp (a save from before the Falmer kept to the dark) leaves it; it is resettled.
    for (auto& c : camps_) {
        if (c.holder == kNoOutfit || canHold(c.holder, c)) continue;
        c.formerHolder = c.holder;
        c.holder = kNoOutfit;
        c.treasury = c.supplies = false;
        c.knowers.clear();
        c.clearedUntil = 0;
    }
}

void World::hideoutsToJson(json& root) const {
    json caravans = json::array();
    for (const auto& k : caravans_) {
        caravans.push_back({ { "id", k.id }, { "outfit", k.outfit }, { "from", k.from }, { "to", k.to }, { "fromHold", k.fromHold }, { "toHold", k.toHold },
                             { "fromTown", k.fromTown }, { "departs", k.departs }, { "arrives", k.arrives }, { "cargo", k.cargo }, { "coin", k.coin },
                             { "guards", k.guards }, { "state", static_cast<int>(k.state) }, { "ambusher", k.ambusher }, { "met", k.encountered },
                             { "byPlayer", k.raidedByPlayer } });
    }
    json suspects = json::array();
    for (const auto& [id, s] : suspicion_) suspects.push_back({ id, s });
    json burned = json::array();
    for (const auto& [id, until] : burnedUntil_) burned.push_back({ id, until });
    root["hideouts"] = { { "caravans", caravans }, { "nextCaravan", nextCaravanId_ }, { "suspects", suspects }, { "burned", burned } };
}

void World::hideoutsFromJson(const json& root, const std::vector<OutfitId>& remap) {
    auto map = [&](OutfitId old) { return old < remap.size() ? remap[old] : kNoOutfit; };
    if (auto h = root.find("hideouts"); h != root.end()) {
        nextCaravanId_ = h->value("nextCaravan", 1u);
        for (const auto& kj : h->value("caravans", json::array())) {
            Caravan k;
            k.id = kj.at("id");
            k.outfit = map(kj.value("outfit", kNoOutfit));
            if (k.outfit == kNoOutfit) continue;
            k.from = kj.value("from", "");
            k.to = kj.value("to", "");
            k.fromHold = kj.value("fromHold", "");
            k.toHold = kj.value("toHold", "");
            k.fromTown = kj.value("fromTown", "");
            k.departs = kj.value("departs", std::int64_t{ 0 });
            k.arrives = kj.value("arrives", std::int64_t{ 0 });
            k.cargo = kj.value("cargo", 0);
            k.coin = kj.value("coin", 0);
            k.guards = kj.value("guards", std::vector<PersonId>{});
            k.state = static_cast<Caravan::State>(kj.value("state", 0));
            k.ambusher = map(kj.value("ambusher", kNoOutfit));
            k.encountered = kj.value("met", false);
            k.raidedByPlayer = kj.value("byPlayer", false);
            caravans_.push_back(std::move(k));
        }
        for (const auto& s : h->value("suspects", json::array())) suspicion_[s[0].get<PersonId>()] = s[1].get<float>();
        for (const auto& b : h->value("burned", json::array())) {
            const OutfitId o = map(b[0].get<OutfitId>());
            if (o != kNoOutfit) burnedUntil_[o] = b[1].get<std::int64_t>();
        }
    }
    // An old save (or new camps): every outfit with camps keeps its treasury and supplies somewhere.
    ensureCampDuties();
}

}  // namespace gb
