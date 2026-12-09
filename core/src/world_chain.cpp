// The chain of command (docs/DESIGN.md "The chain of command"; docs/NEMESIS_IDEAS.md proposals 2 and 8).
//
//   * Who answers to whom: captains to the leader, lieutenants to a captain, soldiers to a lieutenant (or the next rank
//     up when that one is empty). Links are kept when still good, so the tree only changes when the outfit does.
//   * Bodyguards: a leader keeps one or two sworn swords, some captains one. A bodyguard rides wherever his master rides.
//   * Shield-brothers: two men of the same outfit who swore to stand by each other (Skyrim's own word). When one is met,
//     the other may come into the fight a minute later; when one dies at the player's hand, the other takes up the
//     grudge at once, as kin would, and always.
//   * Rivals crash the fight: another nemesis after the same prey, or one who hates the lead, may come too.
#include "gb/world.h"
#include "gb/calendar.h"

#include "rules.h"

#include <algorithm>
#include <format>

namespace gb {
namespace {

constexpr int kLeaderGuards = 2;           // a leader keeps up to this many bodyguards
constexpr float kCaptainGuard = 0.35f;     // a captain keeps one, at a shake-up, this often
constexpr float kSwearChance = 0.2f;       // two friends or kin in an outfit swear brotherhood, per shake-up
constexpr float kSwornComes = 0.65f;       // his shield-brother hears of the fight and comes
constexpr float kCrashChance = 0.12f;      // another nemesis comes into a nemesis's fight
constexpr float kRivalWeight = 4.0f;       // ...one with a Rival bond to the lead, more likely

bool honourBound(const Outfit& o) { return o.kind != OutfitKind::Brood && o.kind != OutfitKind::Horde && !o.power(); }

// The chain rolls its own dice from a hash (world seed, who, when, what for), so adding it leaves every other system's
// random sequence exactly as it was.
std::uint64_t mix(std::uint64_t h) {
    h ^= h >> 33;
    h *= 0xff51afd7ed558ccdULL;
    h ^= h >> 33;
    h *= 0xc4ceb9fe1a85ec53ULL;
    return h ^ (h >> 33);
}
float roll(std::uint64_t seed, std::uint64_t a, std::uint64_t b, std::uint64_t what) {
    return static_cast<float>(mix(seed ^ mix(a * 0x9E3779B97F4A7C15ULL ^ mix(b + what * 0x632BE59BD9B4E019ULL))) % 1000000) / 1000000.0f;
}

}  // namespace

std::vector<PersonId> World::bodyguardsOf(PersonId master) const {
    std::vector<PersonId> out;
    for (const auto& [id, p] : people_)
        if (p.guardOf == master && p.active()) out.push_back(id);
    return out;
}

PersonId World::swornOf(PersonId who) const {
    const Person* p = person(who);
    if (!p) return kNoPerson;
    for (const Bond& b : p->bonds)
        if (b.kind == BondKind::Sworn)
            if (const Person* q = person(b.other); q && q->active()) return q->id;
    return kNoPerson;
}

void World::chainOfCommand(Outfit& o) {
    if (!o.alive || o.power()) return;
    std::vector<PersonId> captains, lieutenants, soldiers;
    for (PersonId id : roster(o.id)) {
        const Person& p = people_.at(id);
        if (p.tier == Tier::Captain) captains.push_back(id);
        else if (p.tier == Tier::Lieutenant) lieutenants.push_back(id);
        else if (p.tier == Tier::Soldier) soldiers.push_back(id);
    }
    const PersonId leader = person(o.leader) && person(o.leader)->active() ? o.leader : kNoPerson;
    auto good = [&](const Person& p, PersonId boss) {
        const Person* b = person(boss);
        return b && b->active() && b->outfit == o.id && static_cast<int>(b->tier) < static_cast<int>(p.tier);
    };
    // The one with the fewest men under him, of his own race if one is free, else anyone.
    auto pick = [&](const Person& p, const std::vector<PersonId>& bosses) {
        PersonId best = kNoPerson;
        int bestLoad = 1 << 20;
        for (PersonId b : bosses) {
            int load = 0;
            for (PersonId id : roster(o.id))
                if (people_.at(id).under == b) ++load;
            if (people_.at(b).race == p.race) load -= 1;
            if (load < bestLoad) bestLoad = load, best = b;
        }
        return best;
    };
    if (leader) people_.at(leader).under = kNoPerson;
    for (PersonId id : captains) people_.at(id).under = leader;
    for (PersonId id : lieutenants) {
        Person& p = people_.at(id);
        if (!good(p, p.under)) p.under = !captains.empty() ? pick(p, captains) : leader;
    }
    for (PersonId id : soldiers) {
        Person& p = people_.at(id);
        if (p.guardOf != kNoPerson) continue;  // a bodyguard answers to his master
        if (!good(p, p.under)) p.under = !lieutenants.empty() ? pick(p, lieutenants) : !captains.empty() ? pick(p, captains) : leader;
    }

    // Bodyguards: let go of dead or departed masters; then fill the leader's and a few captains'.
    for (PersonId id : soldiers) {
        Person& p = people_.at(id);
        if (p.guardOf == kNoPerson) continue;
        const Person* m = person(p.guardOf);
        if (!m || !m->active() || m->outfit != o.id || m->tier > Tier::Captain) p.guardOf = kNoPerson;
        else p.under = p.guardOf;
    }
    if (!honourBound(o)) return;
    auto freeSoldiers = [&] {
        std::vector<PersonId> out;
        for (PersonId id : soldiers) {
            const Person& p = people_.at(id);
            if (p.guardOf == kNoPerson && !p.nemesis && !p.crippled) out.push_back(id);
        }
        // The loyal and the quick to violence first: a bodyguard is a sword that doesn't ask.
        std::ranges::stable_sort(out, [&](PersonId a, PersonId b) {
            auto score = [&](const Person& p) { return (p.temper == Temper::Loyal ? 2.0f : 0.0f) + p.traits.violence + 0.2f * static_cast<float>(p.might); };
            return score(people_.at(a)) > score(people_.at(b));
        });
        return out;
    };
    auto assign = [&](PersonId master, PersonId guard) {
        Person& g = people_.at(guard);
        g.guardOf = master;
        g.under = master;
        log(EventKind::Promotion, std::format("{} is now the bodyguard of {} of {}.", g.displayName(), people_.at(master).displayName(), o.name), { guard, master },
            o.id);
    };
    if (leader) {
        auto pool = freeSoldiers();
        for (std::size_t n = bodyguardsOf(leader).size(), i = 0; n < kLeaderGuards && i < pool.size(); ++n, ++i) assign(leader, pool[i]);
    }
    for (PersonId c : captains)
        if (bodyguardsOf(c).empty() && roll(seed_, c, static_cast<std::uint64_t>(now_), 1) < kCaptainGuard)
            if (auto pool = freeSoldiers(); !pool.empty()) assign(c, pool.front());

    // Shield-brothers: friends or kin within the outfit, each sworn to one at most.
    std::vector<PersonId> members = lieutenants;
    members.insert(members.end(), soldiers.begin(), soldiers.end());
    members.insert(members.end(), captains.begin(), captains.end());
    for (PersonId id : members) {
        Person& p = people_.at(id);
        if (swornOf(id) != kNoPerson || p.temper == Temper::Coward || p.hasQuirk(QTraitor)) continue;
        for (const Bond& b : p.bonds) {
            if (b.kind != BondKind::Friend && b.kind != BondKind::Sibling && b.kind != BondKind::Cousin) continue;
            Person* q = person(b.other);
            if (!q || !q->active() || q->outfit != o.id || q->tier == Tier::Leader || swornOf(q->id) != kNoPerson || q->temper == Temper::Coward ||
                q->hasQuirk(QTraitor) || roll(seed_, p.id, q->id ^ static_cast<std::uint64_t>(now_), 2) >= kSwearChance)
                continue;
            p.bonds.push_back({ BondKind::Sworn, q->id });
            q->bonds.push_back({ BondKind::Sworn, p.id });
            const int year = dateOf(now_).year;
            p.story.push_back({ year, std::format("Swore to stand by {} as a shield-brother.", q->displayName()) });
            q->story.push_back({ year, std::format("Swore to stand by {} as a shield-brother.", p.displayName()) });
            log(EventKind::Feud, std::format("{} and {} of {} swore to stand by each other.", p.displayName(), q->displayName(), o.name), { p.id, q->id }, o.id);
            break;
        }
    }
}

void World::chainDaily() {
    for (auto& o : outfits_) {
        if (!o.alive || o.power()) continue;
        bool broken = false;
        for (PersonId id : roster(o.id)) {
            const Person& p = people_.at(id);
            if (p.tier == Tier::Leader) continue;
            const Person* b = person(p.under);
            if (!b || !b->active() || b->outfit != o.id) broken = true;
            if (p.guardOf != kNoPerson && (!person(p.guardOf) || !person(p.guardOf)->active())) broken = true;
        }
        if (broken) chainOfCommand(o);
    }
}

void World::bringSworn(EncounterRequest& req) {
    Person* lead = person(req.lead);
    if (!lead) return;
    auto inSkyrim = [&](const Person& p) { const Outfit* o = outfit(p.outfit); return !o || !o->away(); };
    auto riding = [&](PersonId id) { return id == req.lead || std::ranges::find(req.crew, id) != req.crew.end(); };
    // His bodyguards ride with him, first in the crew.
    for (PersonId g : bodyguardsOf(lead->id))
        if (!riding(g) && inSkyrim(people_.at(g))) req.crew.insert(req.crew.begin(), g);
    // Threatened by the player (world_threats.cpp): the cold lay an ambush with more men; everyone brings his brother.
    const bool threat = threatened(*lead);
    if (threat && lead->temper == Temper::Cold && req.outfit != kNoOutfit) {
        int more = rules::kThreatAmbushMen;
        for (PersonId id : roster(req.outfit))
            if (more > 0 && !riding(id) && people_.at(id).tier == Tier::Soldier && people_.at(id).active()) {
                req.crew.push_back(id);
                --more;
            }
        if (req.kind != EncounterKind::TownGrudge) req.kind = roll(seed_, lead->id, static_cast<std::uint64_t>(now_), 8) < 0.5f ? EncounterKind::RoadAmbush : EncounterKind::Sniper;
    }
    // His shield-brother, if he hears of it (always, when the player threatened him).
    const auto when = static_cast<std::uint64_t>(now_);
    if (const PersonId s = swornOf(lead->id); s && !riding(s) && inSkyrim(people_.at(s)) && (threat || roll(seed_, lead->id, when, 3) < kSwornComes)) {
        const Person& q = people_.at(s);
        req.late.push_back({ s, 0.15f + 0.2f * roll(seed_, s, when, 4), false, std::format("{} has come to stand by {} shield-brother {}!", q.displayName(), q.female ? "her" : "his", lead->first) });
    }
    // Another nemesis after the same prey, or after the lead.
    if (!lead->nemesis || roll(seed_, lead->id, when, 5) >= kCrashChance) return;
    std::vector<PersonId> who;
    std::vector<float> weights;
    for (const auto& [id, p] : people_) {
        if (!p.nemesis || !p.active() || p.crippled || id == lead->id || riding(id) || !inSkyrim(p)) continue;
        if (p.outfit == lead->outfit && p.outfit != kNoOutfit) continue;  // his own would ride with him, not crash it
        const bool rival = std::ranges::any_of(p.bonds, [&](const Bond& b) { return b.kind == BondKind::Rival && b.other == lead->id; });
        const bool near = p.lastSeenHold == lead->lastSeenHold;
        if (!rival && !near) continue;
        who.push_back(id);
        weights.push_back(rival ? kRivalWeight : 1.0f);
    }
    if (who.empty()) return;
    float total = 0;
    for (float w : weights) total += w;
    float r = roll(seed_, lead->id, when, 6) * total;
    std::size_t at = 0;
    while (at + 1 < who.size() && r >= weights[at]) r -= weights[at++];
    const PersonId c = who[at];
    const Person& q = people_.at(c);
    const bool rival = std::ranges::any_of(q.bonds, [&](const Bond& b) { return b.kind == BondKind::Rival && b.other == lead->id; });
    req.late.push_back({ c, 0.2f + 0.25f * roll(seed_, c, when, 7), rival,
                         rival ? std::format("{} has come for you both, you and {}!", q.displayName(), lead->first)
                               : std::format("{} won't let {} have you!", q.displayName(), lead->first) });
    log(EventKind::Nemesis, std::format("{} heard {} was hunting you, and came too.", q.displayName(), lead->displayName()), { c, lead->id }, q.outfit, kNoOutfit,
        lead->lastSeenHold, true);
}

}  // namespace gb
