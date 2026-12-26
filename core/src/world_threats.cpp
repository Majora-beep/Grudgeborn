// Death threats (docs/NEMESIS_IDEAS.md, proposal 7). The player's threat letter (world_letters.cpp) can raise the
// stakes on purpose: a man it angers (or a proud man or hothead it fails to frighten) takes it as a death threat.
//   - the proud, hotheads, the loyal, the greedy, drifters: come in person, soon, readied (a gear step) and with
//     every bodyguard and his shield-brother (world_chain.cpp). They set out by themselves, without waiting for the
//     tension of World::pollEncounter: one every kThreatGapHours, and again if they gave up before they met him;
//   - the cold: set an ambush (more men, a road ambush or a sniper);
//   - cowards: pay others to come (a schemer).
// Kill him anyway and his outfit is shaken (stress on every man, heat), and the chronicle remembers you kept your word.
#include "gb/calendar.h"
#include "gb/world.h"
#include "rules.h"
#include "rules_levels.h"
#include "rules_travel.h"

#include <format>

namespace gb {
namespace {
const char* He(const Person& p) { return p.female ? "She" : "He"; }
}  // namespace

bool World::threatened(const Person& p) const { return p.threatenedAt >= 0; }

void World::takeThreat(Person& p) {
    using namespace rules;
    if (!p.active()) return;
    if (threatened(p)) {
        if (!p.threatMet || p.resolve != Resolve::Hunts) return;
        p.threatMet = false;  // threatened again after they had met: he comes again
        p.restUntil = now_;
        log(EventKind::Nemesis, std::format("{} has read your new threat. {} is coming again.", p.displayName(), He(p)), { p.id }, p.outfit, kNoOutfit, p.lastSeenHold, true);
        return;
    }
    p.threatenedAt = now_;
    const int year = dateOf(now_).year;
    if (p.temper == Temper::Coward) {
        p.resolve = Resolve::Schemer;
        p.schemeAt = now_;
        p.story.push_back({ year, "Answered the player's death threat by hiring blades." });
        log(EventKind::Nemesis, std::format("{} read your threat and is paying others to come for you.", p.displayName()), { p.id }, p.outfit, kNoOutfit,
            p.lastSeenHold, true);
        return;
    }
    p.grudge = std::max(p.grudge, breakingPoint(p.temper) + kThreatTakenGrudge);
    p.resolve = Resolve::Hunts;
    p.restUntil = now_;
    updateHate(p);
    if (p.temper == Temper::Cold) {
        p.story.push_back({ year, "Took the player's death threat coldly, and laid an ambush." });
        log(EventKind::Nemesis, std::format("{} read your threat without a word. {} men are watching the roads.", p.displayName(), p.female ? "Her" : "His"),
            { p.id }, p.outfit, kNoOutfit, p.lastSeenHold, true);
        return;
    }
    gearGain(p, kThreatTakenGear, ", readied for the player's threat");
    train(p, rules::lv::kThreatened, ", readying for you");  // world_levels.cpp
    p.story.push_back({ year, "Took the player's death threat as a challenge." });
    log(EventKind::Nemesis, std::format("{} has read your threat. {} is coming, and not alone.", p.displayName(), He(p)), { p.id }, p.outfit, kNoOutfit,
        p.lastSeenHold, true);
}

PersonId World::threatDue() const {
    if (hunting() >= rules::travel::kMaxJourneys || now_ - threatTried_ < rules::kThreatGapHours) return kNoPerson;
    for (const auto& j : journeys_)
        if (const Person* p = person(j.req.lead); p && threatened(*p) && now_ - j.setOut < rules::kThreatGapHours) return kNoPerson;  // one after the other
    const Person* due = nullptr;
    for (const auto& [id, p] : people_) {
        if (!threatened(p) || p.threatMet || !p.nemesis || p.resolve != Resolve::Hunts || !p.active() || p.crippled || p.restUntil > now_ || onJourney(id)) continue;
        if (const Outfit* o = outfit(p.outfit); o && (o->away() || (!o->abroadQuest.empty() && !abroadAllows(*o, "hunt")))) continue;  // not in Skyrim, or not yet
        if (!due || p.threatenedAt < due->threatenedAt || (p.threatenedAt == due->threatenedAt && id < due->id)) due = &p;
    }
    return due ? due->id : kNoPerson;
}

void World::threatKept(Person& p, const std::string& hold) {
    using namespace rules;
    if (!threatened(p)) return;
    log(EventKind::Nemesis, std::format("You promised {} death in a letter, and kept your word.", p.displayName()), { p.id }, p.outfit, kNoOutfit, hold, true);
    if (Outfit* o = outfit(p.outfit)) {
        o->playerHeat = std::min(100.0f, o->playerHeat + kThreatKeptHeat);
        for (PersonId id : roster(o->id))
            if (Person* q = person(id); q && q->active() && q->id != p.id) q->stress = std::min(1.0f, q->stress + kThreatKeptStress);
    }
}

}  // namespace gb
