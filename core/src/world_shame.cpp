// Shame and madness (docs/NEMESIS_IDEAS.md, proposal 9).
//
// An officer beaten and spared by the player loses face, more when he was robbed, kicked or disarmed, and twice as
// much when his own men saw it. Shamed enough, he loses his seat at the next daily round: one rank down, and a
// leader's seat empty for the next shake-up. Shamed past that, a man may break in the mind (the proud most of all):
// a new epithet, stronger and erratic in a fight (the game frenzies him), laughing at nothing.
//
// Rolls come from a hash, not the world's random stream.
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
const char* his(const Person& p) { return p.female ? "her" : "his"; }
bool officer(const Person& p) { return p.tier == Tier::Leader || p.tier == Tier::Captain || p.tier == Tier::Lieutenant; }
}  // namespace

void World::shamed(Person& p, const MercyReport& r) {
    using namespace rules;
    float s = kShameSpared + (r.robbed ? kShameRobbed : 0.0f) + (r.strikes > 0 ? kShameKicked : 0.0f) + (r.tookWeapon ? kShameDisarmed : 0.0f);
    if (r.witnessed) s *= kShameWitnessed;
    p.shame += s;
    const int year = dateOf(now_).year;
    // Broken in the mind: shamed far past bearing.
    if (!p.mad && p.shame >= kShameMad && roll(seed_, p.id, static_cast<std::uint64_t>(now_), 21) < kMadChance * (p.temper == Temper::Proud ? 2.0f : 1.0f)) {
        p.mad = true;
        static constexpr const char* kNames[]{ "the Babbler", "the Laughing", "Moon-Touched", "the Giggler", "Cracked-Crown" };
        const std::string was = p.displayName();
        p.epithet = kNames[mix(seed_ ^ p.id) % std::size(kNames)];
        p.might = std::min(5, p.might + kMadMight);
        p.story.push_back({ year, "Shamed once too often by the player; something in his mind gave way. They say the Mad God laughed." });
        log(EventKind::Nemesis, std::format("{} has lost {} mind. {} laughs at nothing now, and they call {} {}.", was, his(p), p.female ? "She" : "He",
                                            p.female ? "her" : "him", p.epithet),
            { p.id }, p.outfit, kNoOutfit, p.lastSeenHold, true);
    }
}

void World::shameDaily() {
    using namespace rules;
    for (auto& [id, p] : people_) {
        if (p.shame > 0) p.shame = std::max(0.0f, p.shame - kShameFadePerDay);
        if (!p.active() || p.shame < kShameSeat || !officer(p)) continue;
        Outfit* o = outfit(p.outfit);
        if (!o || o->power()) continue;
        const char* was = p.tier == Tier::Leader ? "leader" : p.tier == Tier::Captain ? "captain" : "lieutenant";
        if (o->leader == p.id) o->leader = kNoPerson;  // the next shake-up fills it
        p.tier = p.tier == Tier::Leader ? Tier::Captain : p.tier == Tier::Captain ? Tier::Lieutenant : Tier::Soldier;
        p.under = kNoPerson;  // re-linked by the chain
        p.shame -= kShameSeat;
        p.grudge = std::min(200.0f, p.grudge + kShameSeatGrudge * settings_.grudgeScale);
        p.story.push_back({ dateOf(now_).year, std::format("Lost {} place as {} of {}: {} men saw the player spare {}.", his(p), was, o->name, his(p), p.female ? "her" : "him") });
        log(EventKind::Nemesis, std::format("{} is no longer {} of {}. {} men saw what you did to {}.", p.displayName(), was, o->name, p.female ? "Her" : "His",
                                            p.female ? "her" : "him"),
            { p.id }, p.outfit, kNoOutfit, p.lastSeenHold, true);
        updateHate(p);
    }
}

}  // namespace gb
