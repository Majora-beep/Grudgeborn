// Coming back wrong, and making death stick (docs/NEMESIS_IDEAS.md, proposal 5).
//
// A nemesis the player cut down and walked away from may not be dead (cheatsDeath, world_mercy.cpp): more often than
// a stranger, because he hates you. When he turns up again (wakeBiding) he comes back changed: scarred, as a Forsworn
// Briarheart with a briar where his heart was, through a bargain with the Power that favours him, or turned by the
// vampires who found him. Each time he comes back, the next time is less likely.
//
// A death the game saw made sure (his soul went into the player's gem, or he burned) is final: deathConfirmed, called
// from the death event before recordDeath, takes that one death out of cheatsDeath's hands. So is a beheading, whenever
// the head comes off: dismemberment mods cut in the killing blow, moments after it, or on the corpse, so the game keeps
// looking at the fresh bodies (bodiesToCheck) and tells bodySevered what is missing. A lost arm or leg doesn't kill a
// man who was going to crawl away, but he comes back with a maimed hand or a limp for it.
//
// Rolls come from a hash of the seed, the man and the hour, not the world's random stream.
#include "gb/calendar.h"
#include "gb/world.h"
#include "rules.h"

#include <bit>
#include <format>

namespace gb {
namespace {

std::uint64_t mix(std::uint64_t h) {
    h ^= h >> 33;
    h *= 0xff51afd7ed558ccdULL;
    h ^= h >> 33;
    h *= 0xc4ceb9fe1a85ec53ULL;
    return h ^ (h >> 33);
}
float roll(std::uint64_t seed, std::uint64_t who, std::uint64_t when, std::uint64_t what) {
    return static_cast<float>(mix(seed ^ mix(who * 0x9E3779B97F4A7C15ULL ^ mix(when + what * 0x632BE59BD9B4E019ULL))) % 1000000) / 1000000.0f;
}
const char* He(const Person& p) { return p.female ? "She" : "He"; }
const char* his(const Person& p) { return p.female ? "her" : "his"; }

}  // namespace

void World::deathConfirmed(PersonId who, bool soulTrapped, bool burned) {
    if (soulTrapped || burned) sureDeath_ = { who, soulTrapped, burned };
}

// His head is off: no luck, no Prince and no hagraven brings him back.
void World::headOff(Person& p) {
    p.headless = true;
    if (p.nemesis || p.returns > 0)
        log(EventKind::Nemesis, std::format("You took {}'s head. {} will not be back.", p.displayName(), He(p)), { p.id }, p.outfit, kNoOutfit, p.lastSeenHold, true);
}

std::vector<int> World::maim(Person& p, std::uint32_t lost) {
    static constexpr std::pair<LostPart, int> kFits[]{ { LostArm, std::countr_zero(static_cast<std::uint32_t>(IMaimedHand)) },
                                                       { LostLeg, std::countr_zero(static_cast<std::uint32_t>(ILimp)) } };
    std::vector<int> out;
    for (const auto& [part, i] : kFits) {
        if (!(lost & part) || (p.injuries & (1u << i))) continue;
        takeInjury(p, i);
        out.push_back(i);
    }
    return out;
}

std::vector<std::uint32_t> World::bodiesToCheck() const {
    std::vector<std::uint32_t> out;
    for (const auto& b : freshBodies_) {
        const Person* p = person(b.who);
        if (!p || p->headless) continue;
        if (p->presumedDead || (!p->alive && now_ - b.hour <= 1)) out.push_back(b.gameRef);
    }
    return out;
}

void World::bodySevered(std::uint32_t gameRef, std::uint32_t lost) {
    const auto it = std::ranges::find(freshBodies_, gameRef, &FreshBody::gameRef);
    if (!gameRef || it == freshBodies_.end()) return;
    Person* p = person(it->who);
    if (!p || p->headless || (p->alive && !p->presumedDead)) return;
    if (lost & LostHead) {
        const FreshBody b = std::move(*it);
        freshBodies_.erase(it);
        if (!p->presumedDead) return headOff(*p);
        // He was going to crawl away. Not any more: as if cheatsDeath had never let him (his kin have heard already).
        p->presumedDead = false;
        p->restUntil = 0;
        p->alive = false;
        p->deathHour = now_;
        if (!b.hold.empty()) p->lastSeenHold = b.hold;
        p->gameRef = b.gameRef;
        p->tier = b.tier;
        p->nemesis = b.nemesis;
        p->injuries = b.injuries;
        p->might = b.might;
        p->epithet = b.epithet;
        if (p->story.size() > b.story) p->story.erase(p->story.begin() + static_cast<std::ptrdiff_t>(b.story), p->story.end());
        leadsOnDown(p->id);
        headOff(*p);
        playerKillSettled(*p, b.hold, b.sight, true);
        return;
    }
    if (!p->presumedDead || !(lost & ~it->lost)) return;
    const std::uint32_t fresh = lost & ~it->lost;
    it->lost |= lost;
    for (const int i : maim(*p, fresh))
        p->story.push_back({ dateOf(now_).year, std::format("Left for dead by the player. Crawled out with {}.", rules::kInjuryWhat[i]), now_ });
}

float World::comebackRoll(const Person& p) const {
    // Each return makes the next less likely: halved each time.
    const float r = roll(seed_, p.id, static_cast<std::uint64_t>(now_), 11);
    return r * static_cast<float>(1 << std::min(p.returns, 4));
}

void World::comesBack(Person& p) {
    using namespace rules;
    const int year = dateOf(now_).year;
    const float r = roll(seed_, p.id, static_cast<std::uint64_t>(now_), 12);
    const Outfit* o = outfit(p.outfit);
    const Outfit* patron = outfit(p.patron);
    std::string as = "scarred", how;
    if (o && o->key == "forsworn" && r < kComebackBriarheart) {
        as = "briarheart";
        how = std::format("The Forsworn cut out {} heart and put a briar in its place.", his(p));
    } else if (patron && p.patronFavour >= kComebackBargainFavour && r < kComebackBargain) {
        as = "bargain";
        how = std::format("Struck a bargain with {} to crawl back from death.", patron->name);
    } else if (r > 1.0f - kComebackTurned && p.civilized()) {
        as = "turned";
        how = "Was found dying by vampires, who gave him their blood.";
        if (p.female) how = "Was found dying by vampires, who gave her their blood.";
    } else {
        how = "Came back with new scars and an old grudge.";
    }
    ++p.returns;
    p.returnedAs = as;
    p.story.push_back({ year, how });
    static constexpr const char* kSaid[]{ "is alive", "is alive, and a briar beats where {h} heart was", "is alive: {h} Prince would not let go of {h}",
                                          "is alive, and pale, and thirsty" };
    const int k = as == "briarheart" ? 1 : as == "bargain" ? 2 : as == "turned" ? 3 : 0;
    std::string said = kSaid[k];
    for (std::size_t at; (at = said.find("{h}")) != std::string::npos;) said.replace(at, 3, his(p));
    log(EventKind::Nemesis,
        std::format("{}, whom you left for dead, {}. {} remembers{}.", p.displayName(), said, He(p), p.returns > 1 ? std::format(" (back {} times now)", p.returns) : ""),
        { p.id }, p.outfit, kNoOutfit, p.lastSeenHold, true);
}

}  // namespace gb
