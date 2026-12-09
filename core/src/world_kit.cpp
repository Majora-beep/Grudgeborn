// A man's kit and habits: how he fights, the named weapon some officers carry, and the evening he keeps at an inn.
// Chosen once per man from his own hash (the world seed and his id), never from the world's Rng, so giving everyone a
// kit changes nothing else in how the world unfolds. The game equips the style and the heirloom when he is spawned
// (people.cpp) and sends back what the heirloom turned out to be; routines put him in an inn at the hour (inns.h).

#include "gb/world.h"

#include "gb/calendar.h"

#include "gb/inns.h"

#include <algorithm>
#include <array>
#include <format>

namespace gb {
namespace {

std::uint64_t mix(std::uint64_t x) {
    x ^= x >> 30;
    x *= 0xbf58476d1ce4e5b9ULL;
    x ^= x >> 27;
    x *= 0x94d049bb133111ebULL;
    return x ^ (x >> 31);
}

// Weights for Style (OneHandShield, TwoHanded, DualWield, Archer, Mage) by race.
constexpr std::array<std::array<float, 5>, 10> kStyleByRace{ {
    { 3, 4, 1, 1, 0.3f },     // Nord
    { 5, 1.5f, 1, 1.5f, 1 },  // Imperial
    { 2, 1, 1, 1.5f, 3 },     // Breton
    { 2, 2, 4, 1, 0.5f },     // Redguard
    { 1.5f, 1, 3, 1.5f, 3 },  // Dunmer
    { 1, 0.5f, 0.5f, 2, 5 },  // Altmer
    { 1, 0.5f, 1, 6, 0.5f },  // Bosmer
    { 2, 5, 1.5f, 0.5f, 0.3f },  // Orsimer
    { 1.5f, 1, 3, 3, 0.5f },  // Khajiit
    { 2, 1, 2, 2, 1.5f },     // Argonian
} };

constexpr std::array<const char*, 16> kHeirloomFirst{ "Widow", "Grief", "Oath", "Blood", "Bone", "Ash", "Raven", "Wolf",
                                                      "Crow", "Kin", "Doom", "Night", "Skull", "Storm", "Ember", "Hollow" };

std::array<const char*, 4> heirloomEnds(Arm a) {
    switch (a) {
    case Arm::Sword:
    case Arm::Greatsword: return { "Fang", "Edge", "Bite", "Song" };
    case Arm::WarAxe:
    case Arm::Battleaxe: return { "Cleaver", "Splitter", "Hewer", "Reaver" };
    case Arm::Mace:
    case Arm::Warhammer: return { "Breaker", "Crusher", "Maul", "Mourner" };
    case Arm::Bow: return { "String", "Wing", "Whisper", "Sting" };
    default: return { "Thorn", "Needle", "Sting", "Kiss" };
    }
}

}  // namespace

// Mage styles go to cults and covert outfits more, archers to the hunting races; a trade can tip it.
void World::ensureKit(Person& p) {
    if (!p.civilized()) return;  // dragons, Falmer and Rieklings fight as they fight
    const std::uint64_t h = mix(seed_ ^ mix(0x6b17ULL + p.id));
    Rng r(h, 0x5eedULL);
    if (p.style == Style::Unset) {
        const std::size_t ri = std::min<std::size_t>(static_cast<std::size_t>(p.race), kStyleByRace.size() - 1);
        std::array<float, 5> w = kStyleByRace[ri];
        const Outfit* o = outfit(p.outfit);
        if (o && (o->kind == OutfitKind::Cult)) w[4] *= 4;
        if (o && (o->kind == OutfitKind::Covert)) { w[2] *= 2; w[3] *= 1.5f; }
        if (o && (o->kind == OutfitKind::Army)) w[0] *= 2;
        if (p.trade == "hunter" || p.trade == "trapper") w[3] *= 3;
        if (p.trade == "smith" || p.trade == "miner") w[1] *= 2;
        p.style = static_cast<Style>(1 + r.weighted(w));
        switch (p.style) {
        case Style::OneHandShield: p.arm = std::array{ Arm::Sword, Arm::WarAxe, Arm::Mace }[static_cast<std::size_t>(r.range(0, 2))]; break;
        case Style::TwoHanded: p.arm = std::array{ Arm::Greatsword, Arm::Battleaxe, Arm::Warhammer }[static_cast<std::size_t>(r.range(0, 2))]; break;
        case Style::DualWield: p.arm = std::array{ Arm::Sword, Arm::WarAxe, Arm::Dagger }[static_cast<std::size_t>(r.range(0, 2))]; break;
        case Style::Archer: p.arm = Arm::Bow; break;
        case Style::Mage:
            p.arm = o && o->kind == OutfitKind::Cult && r.chance(0.5f) ? Arm::Conjure
                                                                       : std::array{ Arm::Fire, Arm::Frost, Arm::Shock }[static_cast<std::size_t>(r.range(0, 2))];
            break;
        default: break;
        }
    }
    // What he fears: a burned man fears fire, a superstitious one the dead and the daedra, a cold-blooded Nord not frost;
    // otherwise whatever his hash says, beasts and fire most often.
    if (p.fear == Fear::Unset) {
        std::array<float, 9> fw{ 3, 2, 2, 2, 2, 3, 1.5f, 2, 1 };  // Fire, Frost, Lightning, TheDead, Daedra, Beasts, Dragons, Spiders, DeepWater
        if (p.injuries & IBurned) fw[0] *= 8;
        if (p.hasQuirk(QSuperstitious)) fw[3] *= 4, fw[4] *= 4;
        if (p.race == Race::Nord) fw[1] *= 0.2f;
        if (p.race == Race::Dunmer) fw[0] *= 0.2f;
        if (p.race == Race::Argonian) fw[8] = 0;
        if (p.race == Race::Bosmer) fw[5] *= 0.3f;
        Rng fr(mix(h ^ 0xfea2ULL), 0xfea2ULL);
        p.fear = static_cast<Fear>(1 + fr.weighted(fw));
    }
    // An heirloom: by rank (a man promoted may come to carry one), never a mage's (they carry staves, not blades).
    const float roll = static_cast<float>(mix(h ^ 0xa11ULL) % 10000) / 10000.0f;
    const float chance = p.tier == Tier::Leader ? 0.6f : p.tier == Tier::Captain ? 0.35f : p.tier == Tier::Lieutenant ? 0.15f : 0.03f;
    if (p.heirloom.name.empty() && p.style != Style::Mage && p.style != Style::Unset && roll < chance) {
        p.heirloom.arm = p.arm;
        const auto ends = heirloomEnds(p.arm);
        p.heirloom.name = std::format("{}-{}", kHeirloomFirst[mix(h ^ 0xb22ULL) % kHeirloomFirst.size()], ends[mix(h ^ 0xc33ULL) % ends.size()]);
    }
    // A routine: the drinkers and gamblers, and officers who meet their people somewhere quiet, keep an evening at an inn
    // on the outfit's ground or at home. Outlaws only drink at the roadside and village inns.
    if (p.routine.inn < 0) {
        const bool habit = p.hasQuirk(QDrunk) || p.hasQuirk(QGambler) || p.hasQuirk(QSkoomaFiend);
        const bool officer = p.tier == Tier::Leader || p.tier == Tier::Captain || p.tier == Tier::Lieutenant;
        const float want = habit ? 0.7f : officer ? 0.25f : 0.0f;
        const float roll2 = static_cast<float>(mix(h ^ 0xd44ULL) % 10000) / 10000.0f;
        if (roll2 < want) {
            const Outfit* o = outfit(p.outfit);
            const bool outlaw = o && (this->outlaw(o->id) || o->kind == OutfitKind::Gang || o->kind == OutfitKind::Cult);
            std::vector<int> fits;
            for (int i = 0; i < static_cast<int>(kInns.size()); ++i) {
                const Inn& inn = kInns[static_cast<std::size_t>(i)];
                if (*inn.only && (!o || o->key != inn.only)) continue;
                if (outlaw && !inn.remote && !*inn.only) continue;
                const bool ground = o && std::ranges::find(o->holds, std::string(inn.hold)) != o->holds.end();
                if (ground || p.homeHold == inn.hold || p.lastSeenHold == inn.hold) fits.push_back(i);
            }
            if (!fits.empty()) {
                p.routine.inn = fits[mix(h ^ 0xe55ULL) % fits.size()];
                p.routine.weekday = static_cast<int>(mix(h ^ 0xf66ULL) % 7);
                p.routine.from = 18 + static_cast<int>(mix(h ^ 0x177ULL) % 3);  // 18, 19 or 20
                p.routine.to = p.routine.from + 3;
            }
        }
    }
}

void World::ensureKits() {
    for (auto& [id, p] : people_)
        if (p.alive) ensureKit(p);
}

const Inn* World::innOf(const Person& p) const {
    return p.routine.inn >= 0 && p.routine.inn < static_cast<int>(kInns.size()) ? &kInns[static_cast<std::size_t>(p.routine.inn)] : nullptr;
}

std::vector<PersonId> World::drinkersAt(int inn, std::int64_t hour) const {
    std::vector<PersonId> out;
    if (inn < 0) return out;
    const Date d = dateOf(hour);
    const int h = static_cast<int>(((hour % 24) + 24) % 24);
    for (const auto& [id, p] : people_)
        if (p.alive && !p.jailed && p.routine.inn == inn && p.routine.weekday == d.weekday && h >= p.routine.from && h < p.routine.to)
            out.push_back(id);
    std::ranges::sort(out);
    return out;
}

// The game resolved his heirloom from the enchanted lists: keep it, so he carries the same blade every time.
void World::heirloomResolved(PersonId id, std::uint32_t form, const std::string& effect) {
    Person* p = person(id);
    if (!p || p->heirloom.name.empty() || p->heirloom.form) return;
    p->heirloom.form = form;
    p->heirloom.effect = effect;
}

}  // namespace gb
