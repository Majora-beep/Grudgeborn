// The game's own officers (outfits.json "loreRanks"): the chain of command Skyrim already has under each lore leader.
// Galmar Stone-Fist is Ulfric's second, Legate Rikke is Tullius's, Brynjolf is Mercer's. They take their seats before
// any invented officer; invented men fill only the seats left over. Like the lore leader, a lore officer keeps his
// real name and lives and dies by the game: the sim never kills, promotes or moves him (World::untouchable), and his
// death comes from his reference in the game (loreWatch / loreDied) or from the player's own hand.
#include "gb/world.h"
#include "gb/calendar.h"

#include <algorithm>
#include <format>

namespace gb {

namespace {

Tier below(Tier t) { return t == Tier::Leader ? Tier::Captain : t == Tier::Captain ? Tier::Lieutenant : Tier::Soldier; }

}  // namespace

bool World::isLore(const Person& p) const {
    if (p.lore) return true;
    const Outfit* o = outfit(p.outfit);
    return o && !o->loreLeader.empty() && p.first == o->loreLeader && p.last.empty();
}

bool World::seatLoreRanks(OutfitId oid) {
    Outfit& o = outfits_[oid];
    bool changed = false;
    for (const LoreRank& r : o.loreRanks) {
        // Already in the world, living or dead: the game's one man, never made twice. An older save may hold him
        // unmarked (the old lore leader of Clan Gray-Mane, Fralia, now under Vignar): he is marked and takes his seat.
        Person* found = nullptr;
        for (PersonId id : sortedIds(people_))  // id order: a loaded world finds the same one (world.h)
            if (Person& q = people_.at(id); q.first == r.name && q.last.empty() && (q.lore || q.outfit == oid)) {
                found = &q;
                break;
            }
        if (found) {
            const bool fresh = !found->lore;
            changed |= fresh;
            found->lore = true;
            found->loreRole = r.role;
            if (fresh && found->active() && found->outfit == oid) {
                found->tier = r.tier;
                found->race = r.race;  // the old leader seat rolled them by chance; the game says who they are
                found->female = r.female;
                if (o.leader == found->id) o.leader = kNoPerson;  // the seat is filled at once below (adoptLoreRanks)
            }
            continue;
        }
        Person& p = createPerson(r.race, r.female, oid, r.tier, {});
        p.first = r.name;  // his name as the game shows it, titles and all ("Legate Rikke")
        p.last.clear();
        p.epithet.clear();
        p.lore = true;
        p.loreRole = r.role;
        // His life is the game's: no invented past to contradict it.
        p.story.clear();
        p.story.push_back({ dateOf(now_).year, r.role.empty() ? std::format("Serves {}.", o.name) : r.role + ".", now_ });
        changed = true;
    }
    return changed;
}

void World::adoptLoreRanks() {
    // Lore leaders the data once misnamed (2026-12-17: the game's own spelling), so an older save keeps its man.
    static const std::pair<std::string_view, std::string_view> kRenamed[] = { { "Idgrod Ravencrest", "Idgrod Ravencrone" } };
    for (auto& [id, p] : people_)
        for (const auto& [was, is] : kRenamed)
            if (p.first == was && p.last.empty()) p.first = is;
    // Lore leaders an older version rolled by chance (Elisif a man, Yamarz a woman): as the game has them. One the player has
    // stood before is as his own game showed him.
    for (const auto& o : outfits_) {
        if (o.loreLeader.empty() || o.power()) continue;
        for (auto& [id, p] : people_)
            if (p.first == o.loreLeader && p.last.empty() && !p.skills.based) {
                p.female = o.loreLeaderFemale;
                p.race = o.loreLeaderRace.value_or(p.race);
            }
    }
    for (OutfitId oid = 0; oid < outfits_.size(); ++oid) {
        Outfit& o = outfits_[oid];
        if (!o.alive || o.power()) continue;
        // Only an outfit where the game's men are new to this world is touched: a save that already has them loads
        // exactly as it was saved (no ranks shuffled, no chain rebuilt).
        bool changed = false;
        // A lore leader new to the data (the Cruel-Seas' Torsten): the invented leader steps down to captain.
        if (!o.loreLeader.empty()) {
            const bool known = std::ranges::any_of(people_, [&](const auto& kv) { return kv.second.first == o.loreLeader && kv.second.last.empty(); });
            if (!known) {
                if (Person* old = person(o.leader); old && old->active()) old->tier = Tier::Captain;
                const Race race = rosterRace(o);
                Person& l = createPerson(o.loreLeaderRace.value_or(race), o.loreLeaderFemale, oid, Tier::Leader, {});
                l.first = o.loreLeader;
                l.last.clear();
                l.epithet.clear();
                l.story.insert(l.story.begin(), { dateOf(now_).year, "Leads " + o.name + ".", now_ });
                o.leader = l.id;
                changed = true;
            }
        }
        if (!o.loreRanks.empty()) changed |= seatLoreRanks(oid);
        if (!changed) continue;
        // The invented officers make room, the least of them first: never one the player knows or hates.
        for (Tier t : { Tier::Captain, Tier::Lieutenant }) {
            const int seats = t == Tier::Captain ? o.seatCaptains : o.seatLieutenants;
            for (;;) {
                std::vector<Person*> rank;
                for (PersonId id : sortedIds(people_))  // id order: a loaded world picks the same men (world.h)
                    if (Person& p = people_.at(id); p.outfit == oid && p.active() && p.tier == t) rank.push_back(&p);
                if (static_cast<int>(rank.size()) <= seats) break;
                Person* out = nullptr;
                const auto score = [](const Person& p) { return (p.nemesis ? 100 : 0) + (p.metPlayer ? 10 : 0) + static_cast<int>(p.grudge / 10); };
                for (Person* p : rank)
                    if (!p->lore && (!out || score(*p) < score(*out))) out = p;
                if (!out) break;  // only the game's own men in this rank: the seats grew to fit them
                out->tier = below(t);
            }
        }
        chainOfCommand(o);  // who answers to whom, with the game's officers in their places (world_chain.cpp)
    }
}

void World::loreDied(PersonId id) {
    Person* p = person(id);
    if (!p || !p->alive || !p->lore) return;
    p->alive = false;
    p->deathHour = now_;
    log(EventKind::Death, std::format("{} is dead.", p->displayName()), { p->id }, p->outfit, kNoOutfit, p->lastSeenHold);
    kinHearOfDeath(*p, false);
    titleHolderDied(*p, false);
    jobsOnDeath(p->id, false);
    raidsOnDeath(p->id, false);
    membershipOnDeath(p->id, false);
}

std::vector<World::LoreWatch> World::loreWatch() const {
    std::vector<LoreWatch> out;
    for (PersonId id : sortedIds(people_)) {
        const Person& p = people_.at(id);
        if (!p.lore || !p.alive) continue;
        for (const auto& o : outfits_)
            for (const LoreRank& r : o.loreRanks)
                if (r.name == p.first)
                    for (const auto& [plugin, ref] : r.refs) out.push_back({ id, plugin, ref });
    }
    return out;
}

}  // namespace gb
