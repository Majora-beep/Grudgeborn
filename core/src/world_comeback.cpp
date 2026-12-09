// Coming back wrong, and making death stick (docs/NEMESIS_IDEAS.md, proposal 5).
//
// A nemesis the player cut down and walked away from may not be dead (cheatsDeath, world_mercy.cpp): more often than
// a stranger, because he hates you. When he turns up again (wakeBiding) he comes back changed: scarred, as a Forsworn
// Briarheart with a briar where his heart was, through a bargain with the Power that favours him, or turned by the
// vampires who found him. Each time he comes back, the next time is less likely.
//
// A death the game saw made sure (his soul went into the player's gem, or he burned) is final: deathConfirmed, called
// from the death event before recordDeath, takes that one death out of cheatsDeath's hands.
//
// Rolls come from a hash of the seed, the man and the hour, not the world's random stream.
#include "gb/calendar.h"
#include "gb/world.h"
#include "rules.h"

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
