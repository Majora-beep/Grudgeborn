// A beaten nemesis at the player's feet: finish him, walk away, heal him, rob him. He remembers which, and how it lands
// depends on who he is: his temper, how deep his hate runs, how often the player has spared him before, and who saw.
// Every number is in rules.h (the mercy section).
#include "gb/world.h"

#include "gb/calendar.h"
#include "gb/names.h"
#include "rules.h"
#include "rules_levels.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <format>

namespace gb {
namespace {

const char* he(const Person& p) { return p.female ? "she" : "he"; }
const char* He(const Person& p) { return p.female ? "She" : "He"; }
const char* him(const Person& p) { return p.female ? "her" : "him"; }
const char* his(const Person& p) { return p.female ? "her" : "his"; }

Hate hateFor(float grudge, float brk) {
    if (grudge < brk) return Hate::None;
    return grudge < brk + 25 ? Hate::Resentful : grudge < brk + 60 ? Hate::Vengeful : Hate::Murderous;
}

// "healed him and took his purse" style clause for the chronicle.
std::string deeds(const Person& p, const MercyReport& r) {
    std::vector<std::string> parts;
    if (r.strikes > 0) parts.push_back(std::format("kicked {} while {} lay there", him(p), he(p)));
    if (r.heal == HealKind::Spell) parts.push_back(std::format("healed {} with a spell", him(p)));
    if (r.heal == HealKind::Potion) parts.push_back(std::format("poured one of your own potions down {} throat", his(p)));
    if (r.robbed) parts.push_back(r.tookWeapon ? std::format("took {} weapon", his(p)) : r.robbedValue > 0 ? std::format("took {} septims' worth from {}", r.robbedValue, him(p)) : std::format("went through {} pockets", his(p)));
    std::string s;
    for (std::size_t i = 0; i < parts.size(); ++i) s += (i == 0 ? "" : i + 1 == parts.size() ? " and " : ", ") + parts[i];
    return s;
}

}  // namespace

std::string World::downedLine(const Person& p, int kick) const {
    using namespace rules;
    const std::uint64_t h = (static_cast<std::uint64_t>(p.id) * 2654435761u) ^ (static_cast<std::uint64_t>(p.defeats) * 40503u) ^
                            (static_cast<std::uint64_t>(kick) * 9176u) ^ static_cast<std::uint64_t>(now_);
    const std::size_t t = ti(p.temper);
    if (kick > 0) return std::string(kDownedKicked[t][h % 2]);
    if (p.mercies > 0) return std::string(kDownedAgain[t][h % 3]);
    return std::string(kDownedLines[t][p.hate != Hate::None || p.nemesis ? 1 : 0][h % 3]);
}

std::optional<FalseAccusation> World::townSighting(const MomentInfo& m) {
    using namespace rules;
    for (PersonId id : sortedIds(people_)) {  // id order: a loaded world walks it the same (world.h)
        auto& p = people_.at(id);
        if (p.temper != Temper::Coward || !p.alive || !p.active() || p.presumedDead || !p.gameRef || p.hate == Hate::None) continue;
        if (p.resolve == Resolve::GaveUp || p.resolve == Resolve::Devoted) continue;
        if (std::ranges::find(m.nearby, p.gameRef, &Seen::ref) == m.nearby.end()) continue;  // he has to see you
        if (p.framedAt > 0 && now_ - p.framedAt < kHoursPerDay) continue;      // weighed it today already
        if (p.framedAt < 0 && now_ < -p.framedAt) continue;                       // it worked lately: lying low
        p.framedAt = now_;
        if (!rng_.chance(kFrameChance)) continue;
        p.framedAt = -(now_ + static_cast<std::int64_t>(kFrameCooldownDays * kHoursPerDay));
        FalseAccusation a;
        a.by = id;
        a.byRef = p.gameRef;
        a.bounty = kFrameBounty[std::clamp(static_cast<int>(p.hate) - 1, 0, 2)];
        a.gloats = rng_.chance(gloatChance(p.hate, p.might, p.defeats));
        const std::string_view crime = kFrameCrime[static_cast<std::size_t>(rng_.range(0, 2))];
        a.text = std::format("A guard has been told you're guilty of {}. {} gold on your head in {}. {}", crime, a.bounty,
                             m.hold.empty() ? std::string("this hold") : m.hold,
                             a.gloats ? std::format("{} is there with the guard, grinning.", p.displayName())
                                      : std::format("You catch sight of {} slipping away.", p.displayName()));
        p.story.push_back({ dateOf(now_).year, std::format("Paid a guard to accuse the player of {}.", crime), now_ });
        log(EventKind::Grudge, a.text, { id }, p.outfit, kNoOutfit, m.hold, true);
        return a;
    }
    return std::nullopt;
}

void World::shapeEncounter(EncounterRequest& req) {
    using namespace rules;
    Person* boss = person(req.lead);
    if (!boss || !boss->nemesis || boss->outfit == kNoOutfit) return;
    Outfit* o = outfit(boss->outfit);
    if (!o || !o->alive || o->kind == OutfitKind::Brood || o->kind == OutfitKind::Horde) return;
    const std::size_t t = tierIndex(boss->tier);
    const bool wealthy = o->money >= kWealthyMoney || o->kind == OutfitKind::Family || (o->kind == OutfitKind::Guild && boss->tier == Tier::Leader);
    const bool promised = threatened(*boss) && !boss->threatMet;  // he said he would come himself (world_threats.cpp)
    const float send = t < 3 && !promised ? kSendOthers[t] + (wealthy ? kWealthySend : 0.0f) : 0.0f;
    const int escort = kEscort[t] + (wealthy && t < 3 ? kWealthyEscort : 0);
    if (send <= 0 && escort <= 0) return;
    // His people, best first: rank, then strength.
    std::vector<PersonId> men;
    for (PersonId id : roster(o->id))
        if (id != boss->id && !people_.at(id).nemesis) men.push_back(id);
    std::ranges::stable_sort(men, [&](PersonId a, PersonId b) {
        const Person& x = people_.at(a);
        const Person& y = people_.at(b);
        return tierIndex(x.tier) != tierIndex(y.tier) ? tierIndex(x.tier) < tierIndex(y.tier) : x.might > y.might;
    });
    if (men.empty()) return;
    const std::size_t total = static_cast<std::size_t>(std::min(kMaxCrew, std::max(static_cast<int>(req.crew.size()), escort) + 1));
    if (rng_.chance(send)) {
        // He stays where he is and sends his best.
        req.lead = men.front();
        req.crew.assign(men.begin() + 1, men.begin() + static_cast<std::ptrdiff_t>(std::min(men.size(), total)));
        req.kind = EncounterKind::BountyHunters;
        req.reason = std::format("{} sends {} and {} more of {} after you", boss->displayName(), people_.at(req.lead).displayName(), req.crew.size(), o->name);
        log(EventKind::Nemesis, std::format("{} won't come for you himself. {} sends {} of {}.", boss->displayName(), boss->female ? "She" : "He",
                                            people_.at(req.lead).displayName(), o->name),
            { boss->id, req.lead }, o->id, kNoOutfit, boss->lastSeenHold, true);
        return;
    }
    // He comes, and not alone: his best ride with him.
    req.crew.assign(men.begin(), men.begin() + static_cast<std::ptrdiff_t>(std::min(men.size(), total - 1)));
    req.reason += std::format(", with {} of {}'s best", req.crew.size(), o->name);
}

bool World::biding(const Person& p) const {
    return (p.restUntil > 0 && now_ < p.restUntil) || (p.debt == Debt::Resented && now_ < p.debtUntil);
}

DownRules World::downRules() const {
    using namespace rules;
    DownRules r;
    r.mode = std::clamp(settings_.downedMode, 0, 3);
    r.yieldScale = std::max(0.0f, settings_.yieldChanceScale);
    r.maxHostiles = settings_.downedMaxHostiles > 0 ? settings_.downedMaxHostiles : kDownedMaxHostiles;
    r.cooldownSeconds = (settings_.downedCooldownMinutes >= 0 ? settings_.downedCooldownMinutes : kDownedCooldownMinutes) * 60.0f;
    r.atOnce = kDownedAtOnce;
    r.nemesisChance = std::clamp(settings_.downedNemesisChance, 0.0f, 1.0f);
    r.grudgeChance = std::clamp(settings_.downedGrudgeChance, 0.0f, 1.0f);
    r.againSeconds = kDownedAgainMinutes * 60.0f;
    return r;
}

// One roll for one fight (no flicker between ticks), afresh after each defeat; each question has its own (salt).
static float downRoll(const Person& p, std::uint32_t salt) {
    const std::uint32_t h = ((static_cast<std::uint32_t>(p.id) + salt) * 2654435761u) ^ (static_cast<std::uint32_t>(p.defeats + 1) * 40503u);
    return static_cast<float>((h >> 8) % 10000) / 10000.0f;
}

bool World::goesDown(const Person& p, const DownContext& c) const {
    if (!mayGoDown(p, c)) return false;
    const DownRules r = downRules();
    if (p.nemesis && c.nemesisAtStart) return downRoll(p, 7919) < r.nemesisChance;
    if (biding(p) || c.grudgeAtStart >= rules::breakingPoint(p.temper) * rules::kDownedGrudgeShare) return downRoll(p, 7919) < r.grudgeChance;
    return true;  // a rare yield: mayGoDown rolled it
}

bool World::mayGoDown(const Person& p, const DownContext& c) const {
    const DownRules r = downRules();
    if (r.mode == DownedOff || !p.alive || p.quit || untouchable(p) || !p.civilized()) return false;
    if (p.nemesis && c.nemesisAtStart) return true;  // made one in this very fight: a stranger still
    if (r.mode == DownedNemeses || c.hostiles > r.maxHostiles) return false;
    if (biding(p)) return true;
    // A grudge that was already strong when this fight began: blows in this fight don't count.
    if (c.grudgeAtStart >= rules::breakingPoint(p.temper) * rules::kDownedGrudgeShare) return true;
    // Rarely, a man the player met before yields when beaten, by temper. Never on a first meeting. Stable for one
    // fight (no flicker between ticks), rolled afresh after each defeat.
    if (r.mode < DownedYields || !c.metBefore || !p.metPlayer) return false;
    return downRoll(p, 0) < rules::kYieldChance[rules::ti(p.temper)] * r.yieldScale;
}

float World::yieldChance(const Person& p, const YieldAsk& c) const {
    using namespace rules;
    const float edge = std::clamp(settings_.surrenderHealth, 0.0f, 1.0f);
    if (!settings_.demandSurrender || edge <= 0 || (c.health > edge && !c.kneeling) || !p.alive || p.quit || untouchable(p) || !p.civilized()) return 0;
    if (c.kneeling) return settings_.surrenderScale > 0 ? 1.0f : 0.0f;
    float chance = kAskedYield[ti(p.temper)] * (1.0f - (1.0f - kAskedAtEdge) * std::clamp(c.health / edge, 0.0f, 1.0f));
    if (p.hate != Hate::None) chance *= kAskedHate;
    if (p.nemesis) chance *= kAskedNemesis;
    if (c.hostiles > 1) chance *= kAskedFriends;
    if (c.playerHealth < kAskedPlayerHurt) chance *= kAskedPlayerHurtShare;
    return std::clamp(chance * std::max(0.0f, settings_.surrenderScale), 0.0f, 1.0f);
}

std::optional<YieldAnswer> World::demandYield(const Person& p, const YieldAsk& c) const {
    YieldAnswer a;
    a.chance = yieldChance(p, c);
    if (a.chance <= 0) return std::nullopt;
    const auto day = static_cast<std::uint32_t>(now_ / kHoursPerDay);
    a.yields = c.kneeling || downRoll(p, 104729u + day * 31u) < a.chance;
    if (!a.yields) a.line = rules::kYieldRefused[rules::ti(p.temper)][(static_cast<std::uint32_t>(p.id) + day) % 2];
    return a;
}

std::optional<YieldAnswer> World::demandYield(std::uint32_t gameRef, const YieldAsk& c) const {
    const Person* p = personByGameRefConst(gameRef);
    return p ? demandYield(*p, c) : std::nullopt;
}

int World::injure(Person& p, BeatenBy by) {
    using namespace rules;
    std::array<float, kInjuryKinds> w{};
    for (int i = 0; i < kInjuryKinds; ++i) w[static_cast<std::size_t>(i)] = (p.injuries & (1u << i)) ? 0.0f : kInjuryWeights[static_cast<std::size_t>(by)][i];
    if (std::ranges::none_of(w, [](float x) { return x > 0; })) return -1;
    const int i = static_cast<int>(rng_.weighted(w));
    takeInjury(p, i);
    return i;
}

void World::takeInjury(Person& p, int i) {
    using namespace rules;
    p.injuries |= 1u << i;
    p.might = std::clamp(p.might + kInjuryMight[static_cast<std::size_t>(i)], kMightMin, kMightMax);
    if (p.epithet.empty()) p.epithet = injuryEpithet(rng_, data_, i);  // "One-Eye", or a variant ("Patch-Eye")
}

bool World::goesDown(std::uint32_t gameRef, const DownContext& c) const {
    const Person* p = personByGameRefConst(gameRef);
    return p && goesDown(*p, c);
}

void World::recordDefeat(PersonId victim) {
    Person* p = person(victim);
    if (!p || !p->alive) return;
    ++p->defeats;
    p->metPlayer = true;
    // No enemy of the player before this fight: what he makes of it waits for the verdict (takesGrudge).
    if (const float from = p->grudge - (inFight(*p) ? p->fightGrudge : 0.0f);
        !p->nemesis && p->hate == Hate::None && !biding(*p) && p->resolve == Resolve::Hunts && from < rules::breakingPoint(p->temper)) {
        if (!inFight(*p)) p->fightGrudge = 0;
        p->beatenFrom = std::max(0.0f, from);
        p->beatenHealed = false;
        p->fightAt = now_;
    }
    p->grudge = std::clamp(p->grudge + rules::kDefeatDelta[rules::ti(p->temper)] * settings_.grudgeScale, 0.0f, 200.0f);
    p->memories.push_back({ now_, "beaten by the player", 1.0f });
    leadsOnDown(p->id);  // world_intel.cpp: one of the men at a lead's place
    train(*p, rules::lv::kDefeatedByPlayer, " from the beating you gave him");  // world_levels.cpp
    log(EventKind::PlayerDeed, std::format("You beat {}. {} lies at your feet.", p->displayName(), He(*p)), { p->id }, p->outfit, kNoOutfit,
        p->lastSeenHold, true);
    updateHate(*p);
}

float World::factionTies(OutfitId his, std::string* why) const {
    using namespace rules;
    const Outfit* mine = outfit(his);
    if (!mine) return 0;
    const auto feels = [&](const Outfit& o) {  // about the player, -1..1
        const bool in = std::ranges::find(profile_.inFactions, o.key) != profile_.inFactions.end();
        return std::clamp((aidStanding(o.id, {}) + o.regard) / 100.0f + (in ? kTiesMember : 0.0f), -1.0f, 1.0f);
    };
    const float own = feels(*mine);
    float others = 0, most = 0;
    std::string who;
    for (const auto& o : outfits_) {
        if (o.id == his || !o.alive) continue;
        const float f = feels(o);
        if (std::abs(f) < kTiesFloor) continue;
        const float w = f * std::clamp(std::max(relationValue(his, o.id) / 100.0f, allied(his, o.id) ? kTiesAlly : -1.0f), -1.0f, 1.0f);
        others += w;
        if (std::abs(w) > most) most = std::abs(w), who = o.name;
    }
    others = std::clamp(others, -1.0f, 1.0f);
    if (why) *why = std::format("{} {:+.2f}, others {:+.2f}{}", mine->name, own, others, who.empty() ? "" : " mostly " + who);
    return std::clamp(kTiesOwn * own + kTiesOthers * others, -1.0f, 1.0f);
}

float World::grudgeTaken(const Person& p, const MercyReport& r, bool maimed, std::string* why) const {
    using namespace rules;
    const std::size_t t = ti(p.temper);
    const float brk = breakingPoint(p.temper), scale = std::max(0.01f, settings_.grudgeScale);
    const bool proud = p.temper == Temper::Proud || p.temper == Temper::Hothead;
    // who he is, and what lay between them before
    const float nature = kTakesBase[t] + kTakesOld * std::clamp(p.beatenFrom / brk, 0.0f, 1.0f);
    // how he was beaten
    float beaten = kTakesOneSided[t] * (1 - 2 * closeness(r)) + kTakesBy[static_cast<std::size_t>(r.beatenBy) % kTakesBy.size()] +
                   std::min(kTakesAgainCap, kTakesAgain * static_cast<float>(std::max(0, p.defeats - 1)));
    if (r.witnessed) beaten += proud ? kTakesWitnessedProud : kTakesWitnessed;
    if (maimed) beaten += kTakesMaimed;
    // what was done to him as he lay there
    float done = std::min(kTakesKickCap, kTakesKick * static_cast<float>(r.strikes));
    if (r.robbed) done += kTakesRobbed + (r.tookWeapon ? kTakesWeapon : 0.0f) + std::min(kTakesValueCap, static_cast<float>(r.robbedValue) * kTakesPerSeptim);
    const float mercy = mercyDelta(p.temper, Hate::None, r, std::max(0, p.mercies - 1)).total() * scale;  // told on its own, above
    const float pressed = p.grudge - std::max(0.0f, p.beatenFrom) - p.fightGrudge - kDefeatDelta[t] * scale - mercy - (maimed ? kInjuryGrudge[t] * scale : 0.0f);
    done += std::min(kTakesPressedCap, kTakesPressed * std::max(0.0f, pressed) / brk);
    float chance = std::max(kTakesMin, nature + beaten + done);
    const float healed = r.heal == HealKind::None ? 1.0f : kTakesHealed[t] * (r.heal == HealKind::Potion ? kTakesPotion : 1.0f);
    // what he believes of the player
    const float name = std::clamp((p.outfit != kNoOutfit ? outfitBelief(p.outfit) : believedIn(p.lastSeenHold)) / kAlignMax, -1.0f, 1.0f);
    float known = 1;
    if (name > 0) known = 1 - kTakesGoodName * name * (natureOf(p).moral < 0 ? 0.5f : 1.0f);
    else known = 1 + (p.temper == Temper::Coward || p.temper == Temper::Drifter ? kTakesFeared : -kTakesBadName) * name;
    std::string factions;
    const float ties = 1 - kTakesTies * factionTies(p.outfit, why ? &factions : nullptr);
    chance = std::clamp(chance * healed * known * ties * std::clamp(settings_.grudgeScale, 0.0f, 2.0f), 0.0f, kTakesMax);
    if (why)
        *why = std::format("{:.0f}% ({}, bore {:.0f} of {:.0f} before: {:+.0f}; how he was beaten {:+.0f}; done to him since {:+.0f}; healed x{:.2f}; your name {:+.0f} x{:.2f}; factions x{:.2f}{})",
                           chance * 100, toString(p.temper), std::max(0.0f, p.beatenFrom), brk, nature * 100, beaten * 100, done * 100, healed, name * kAlignMax, known, ties, factions.empty() ? "" : ": " + factions);
    return chance;
}

// He bears no more than a sore memory of it.
void World::letsGo(Person& p) {
    const float brk = rules::breakingPoint(p.temper), from = std::max(0.0f, p.beatenFrom);
    if (p.grudge > from) p.grudge = std::min(from + rules::kTakesLeft * (p.grudge - from), std::max(from, rules::kTakesLeftCap * brk));
    p.beatenFrom = -1;
    p.restUntil = 0;
}

bool World::takesGrudge(Person& p, const MercyReport& r, bool maimed) {
    std::string why;
    const bool takes = rng_.chance(grudgeTaken(p, r, maimed, &why));
    lastWeigh_ = std::format("{} holds it against you: {} -> {}", p.displayName(), why, takes ? "yes" : "no");
    p.beatenHealed = r.heal != HealKind::None;
    p.fightAt = -1;
    p.fightGrudge = 0;
    if (takes) p.grudge = std::max(p.grudge, rules::breakingPoint(p.temper) + 1);
    else letsGo(p);
    return takes;
}

void World::healedAfter(Person& p) {
    if (p.beatenFrom < 0 || p.fightAt >= 0 || p.beatenHealed || p.nemesis || !biding(p)) return;
    p.beatenHealed = true;
    if (!rng_.chance(1 - rules::kTakesHealed[rules::ti(p.temper)])) {
        p.grudge = std::max(p.grudge, rules::breakingPoint(p.temper) + 1);  // the kindness has taken some of it off
        updateHate(p);
        return;
    }
    letsGo(p);
    updateHate(p);
    log(EventKind::Forgiven, std::format("You healed {} after all. {} will not hold the beating against you.", p.displayName(), He(p)), { p.id }, p.outfit, kNoOutfit,
        p.lastSeenHold, true);
}

MercyOutcome World::resolveMercy(PersonId victim, const MercyReport& r) {
    Person* p = person(victim);
    if (!p || !p->alive) return MercyOutcome::Killed;
    using namespace rules;
    lastWeigh_.clear();
    const bool fresh = p->beatenFrom >= 0 && inFight(*p) && !p->nemesis;  // no enemy before: takesGrudge decides below
    if (!fresh) p->beatenFrom = -1;
    if (!r.killed && !fresh) p->fightAt = -1;  // spared: he lived through it, and hates (or not) from here
    const std::size_t t = ti(p->temper);
    const float brk = breakingPoint(p->temper);
    const Hate h0 = p->hate;
    const bool wasHunting = p->nemesis || biding(*p);
    const int n = p->mercies;
    const int year = dateOf(now_).year;
    const std::string what = deeds(*p, r);

    if (r.killed) {
        p->beatenFrom = -1;
        p->story.push_back({ year, fresh ? "Beaten by the player, and finished where he lay." : "Beaten by the one he hunted, and finished where he lay.", now_ });
        log(EventKind::PlayerDeed, what.empty() ? std::format("You finished {} where {} lay.", p->displayName(), he(*p))
                                                : std::format("You {}, then finished {}.", what, him(*p)),
            { p->id }, p->outfit, kNoOutfit, p->lastSeenHold, true);
        {
            // Reputation: a beaten man, finished where he lay. Known if his own people saw it.
            AlignContext ac;
            ac.hold = p->lastSeenHold;
            ac.witnesses = r.witnessed ? 2 : 0;
            ac.victim = p->id;
            // Worse if he had given up when told to, or had been let live already.
            ac.scale = 1.0f + (r.yielded ? rules::kKilledYielded : 0.0f) + (r.letGo ? rules::kKilledLetGo : 0.0f);
            if (r.letGo) ac.what = "killed someone you had let live";
            else if (r.yielded) ac.what = "killed someone who had surrendered to you";
            alignmentDeed("killed_beaten", ac);
        }
        sureDeath_ = { p->id, false, false, true, (r.severed & LostHead) != 0 };  // finished where he lay: only plain luck saves him now
        recordDeath(p->id, true, p->lastSeenHold);
        return MercyOutcome::Killed;
    }

    shamed(*p, r);  // face lost before his men (world_shame.cpp)

    // ---- how the mercy lands, and the cruelty that came with it (rules::mercyDelta)
    const MercyDelta md = mercyDelta(p->temper, h0, r, n);
    {
        // Reputation: he lives to tell it (spared, and how cruelly).
        AlignContext ac;
        ac.hold = p->lastSeenHold;
        ac.witnesses = 1;
        ac.victim = p->id;
        if (r.yielded) {  // he gave up when told to, and the word was kept
            ac.scale = 1.5f;
            ac.what = "spared an enemy who had surrendered";
        }
        alignmentDeed("spared", ac);
        ac.scale = 1;
        ac.what.clear();
        if (r.robbed || r.strikes > 0) {
            ac.scale = static_cast<float>(std::min(3, (r.robbed ? 1 : 0) + r.strikes));
            alignmentDeed("cruelty", ac);
        }
    }
    const float cruelty = md.cruelty;
    const bool cruel = r.robbed || r.strikes > 0;
    const float delta = md.total() * settings_.grudgeScale;
    p->grudge = std::clamp(p->grudge + delta, 0.0f, 200.0f);
    ++p->mercies;
    p->metPlayer = true;
    p->memories.push_back({ now_, what.empty() ? std::string("spared by the player") : "spared by the player, who " + what, std::abs(delta) / 20.0f + 1.0f });
    if (r.robbed && r.tookWeapon && !p->heirloom.name.empty()) p->heirloom.lost = true;  // the player has his heirloom now
    if (r.robbed) {
        if (Outfit* o = outfit(p->outfit)) o->playerHeat = std::min(100.0f, o->playerHeat + cruelty * 0.1f);
        // Stripped of his weapon or a real purse: he'll be worse armed until he earns it back (world_gear.cpp).
        if (r.tookWeapon || r.robbedValue >= 120) gearLoss(*p, 1, r.tookWeapon ? std::format(" since you took {} weapon", his(*p)) : std::format(" since you robbed {}", him(*p)));
    }
    const std::string you = what.empty() ? std::string("You let ") + p->displayName() + " live" : "You " + what + " and let " + std::string(him(*p)) + " live";

    // ---- marked for life?
    std::string marks;  // appended to the chronicle line
    bool injured = false;
    std::vector<int> wounds = maim(*p, r.severed);  // the limb the player cut off him, for certain
    if (wounds.empty() && rng_.chance(injuryChance(p->defeats, r)))
        if (const int i = injure(*p, r.beatenBy); i >= 0) wounds.push_back(i);
    {
        for (const int i : wounds) {
            p->grudge = std::clamp(p->grudge + kInjuryGrudge[t] * settings_.grudgeScale, 0.0f, 200.0f);
            p->story.push_back({ year, std::format("Carries {} from the day the player beat him and let him live.", kInjuryWhat[i]), now_ });
            marks += std::format(" {} will carry {} for the rest of {} life.", He(*p), kInjuryWhat[i], his(*p));
            injured = true;
        }
    }

    // ---- stronger or weaker for it, by how the fight went
    if (rng_.chance(growChance(p->temper, r, p->defeats))) {
        p->might = std::min(kMightMax, p->might + 1);
        const bool close = closeness(r) >= 0.5f;
        p->story.push_back({ year, close ? "Came within a blow of killing his enemy, and has trained hard since." : "Learned his enemy's ways the hard way.", now_ });
        marks += close ? std::format(" {} came close, and {} knows it: {}'ll be stronger next time.", He(*p), he(*p), he(*p))
                       : std::format(" {} learned something about how you fight.", He(*p));
    } else if (rng_.chance(wiltChance(p->temper, r))) {
        p->might = std::max(kMightMin, p->might - 1);
        p->story.push_back({ year, "Lost his nerve after the beating his enemy gave him.", now_ });
        marks += std::format(" The beating took something out of {} that won't come back.", him(*p));
    }

    auto finish = [&](MercyOutcome out, std::string text, std::string story) {
        text += marks;
        if (!story.empty()) p->story.push_back({ year, std::move(story), now_ });
        log(out == MercyOutcome::Softened || out == MercyOutcome::LifeDebt || out == MercyOutcome::Forgiven ? EventKind::Forgiven
            : out == MercyOutcome::Broken                                                                 ? EventKind::QuitLife
                                                                                                          : EventKind::Grudge,
            std::move(text), { p->id }, p->outfit, kNoOutfit, p->lastSeenHold, true);
        return out;
    };

    // ---- a coward who has had enough
    const float breakChance = (p->temper == Temper::Coward ? kBreakCowardBase + kBreakCowardPer * static_cast<float>(n) + (injured ? kInjuryCowardBreak : 0.0f) : 0.0f) +
                              (p->stress >= kBreakStress ? kBreakStressed : 0.0f);
    if (!keptByQuestline(*p) && rng_.chance(std::min(1.0f, breakChance))) {
        p->quit = true;
        p->nemesis = false;
        p->hate = Hate::None;
        p->goal = {};
        if (fresh) p->fightAt = -1, letsGo(*p);
        return finish(MercyOutcome::Broken, std::format("{}. {} has had enough: {} threw down {} weapons and left the life.", you, p->displayName(), he(*p), his(*p)),
                      fresh ? "Beaten and spared by the player, he gave up the sword." : "Beaten and spared by the one he hunted, he gave up the sword.");
    }

    // ---- utterly beaten, he may abandon hope of ever harming you himself
    if (h0 != Hate::None && rng_.chance(abandonChance(p->defeats, r))) {
        std::array<float, 3> w{ kAbandonWeights[t][0], kAbandonWeights[t][1], kAbandonWeights[t][2] };
        if (p->traits.piety > 0.5f) w[1] *= kDevotionPietyScale;
        if (cruel) w[1] = 0;
        p->restUntil = 0;
        p->debt = Debt::None;
        if (p->goal.kind == GoalKind::Revenge) p->goal = {};
        switch (rng_.weighted(w)) {
        case 0:
            p->resolve = Resolve::GaveUp;
            updateHate(*p);
            return finish(MercyOutcome::GaveUp, std::format("{}. {} knows now {} can never beat you, and has stopped coming after you.", you, p->displayName(), he(*p)),
                          "Beaten so badly by the one he hunted that he gave up the hunt for good.");
        case 1:
            p->resolve = Resolve::Devoted;
            p->grudge = 0;
            updateHate(*p);
            return finish(MercyOutcome::Devoted, std::format("{}. {} has seen what you are. {} speaks of you now the way others speak of the Divines.", you, p->displayName(), He(*p)),
                          "Beaten so utterly by the one he hunted that he came to worship him.");
        default:
            p->resolve = Resolve::Schemer;
            p->schemeAt = now_ + std::int64_t{ rng_.range(2, 5) } * kHoursPerDay;
            updateHate(*p);
            return finish(MercyOutcome::Schemer,
                          std::format("{}. {} will never face you again. {} will pay others to do it.", you, p->displayName(), He(*p)),
                          "Beaten so badly by the one he hunted that he turned to coin and hired blades instead.");
        }
    }

    // ---- a life for a life (never after being robbed or kicked)
    if (!cruel) {
        const float scale = (r.heal != HealKind::None ? kDebtHealScale : 1.0f) * (h0 == Hate::Murderous ? kDebtMurderousScale : 1.0f);
        if (rng_.chance(std::min(1.0f, (kSwornDebtBase[t] + kSwornDebtPer[t] * static_cast<float>(n)) * scale))) {
            p->debt = Debt::Sworn;
            owe(Party::person(p->id), Party::player(), FavourKind::Life, kSwornLifeFavour, "spared by you");
            p->grudge = std::min(p->grudge, brk * 0.3f);
            p->nemesis = false;
            p->hate = Hate::None;
            p->restUntil = 0;
            if (fresh) p->fightAt = -1, p->beatenFrom = -1;
            if (p->goal.kind == GoalKind::Revenge) p->goal = {};
            return finish(MercyOutcome::LifeDebt,
                          std::format("{}. {} owes you {} life and knows it; {} will not raise a hand against you again.", you, p->displayName(), his(*p), he(*p)),
                          fresh ? "Owes his life to the player, who beat him and let him go." : "Owes his life to the one he swore to kill, and has sworn off the hunt.");
        }
        if (h0 != Hate::None && rng_.chance(std::min(1.0f, (kResentedDebtBase[t] + kResentedDebtPer[t] * static_cast<float>(n)) * scale))) {
            p->debt = Debt::Resented;
            owe(Party::person(p->id), Party::player(), FavourKind::Life, kResentedLifeFavour, "spared by you, and hates you for it", true);
            p->debtUntil = now_ + static_cast<std::int64_t>((kResentedDebtDays + kResentedDebtDaysPerMercy * static_cast<float>(n)) * kHoursPerDay);
            updateHate(*p);
            return finish(MercyOutcome::ResentedDebt,
                          std::format("{}. {} owes you {} life and hates you for it. Honour holds {} blade, for now.", you, p->displayName(), his(*p), his(*p)),
                          "Owes his life to the one he hates most, and cannot bear it.");
        }
    }

    // ---- no enemy of yours till now: whether he becomes one is weighed, not given
    if (fresh) {
        const bool takes = takesGrudge(*p, r, injured);
        if (takes) p->restUntil = now_ + static_cast<std::int64_t>(std::max(1.0f, (r.heal != HealKind::None ? kRestDaysHealed : kRestDaysUnhealed) + rng_.range(0.0f, kRestDaysSpread) + kRestTemperDays[t]) * kHoursPerDay);
        updateHate(*p);
        if (takes)
            return finish(cruel ? MercyOutcome::Enraged : MercyOutcome::Humiliated,
                          std::format("{}. {} means to make you pay for it, once {} has mended ({}).", you, p->displayName(), he(*p), toString(hateFor(p->grudge, brk))),
                          cruel ? "Beaten by the player and treated worse on the ground. Swore he would answer it." : "Beaten and let go by the player. Swore he would answer it.");
        if (cruel)
            return finish(MercyOutcome::Rested, std::format("{}. {} won't forget it, but {} isn't coming after you.", you, p->displayName(), he(*p)),
                          "Beaten and ill used by the player, and thought better of a feud.");
        return finish(MercyOutcome::Softened, std::format("{}. {} holds nothing against you for it.", you, p->displayName()), "Beaten by the player and let go, and left it at that.");
    }

    // ---- a Murderous man softened may drop a whole step
    if (h0 == Hate::Murderous && delta < 0 && rng_.chance(kMurderousShift[t])) p->grudge = std::min(p->grudge, brk + 24);

    // ---- forgiven entirely?
    if (wasHunting && p->grudge < brk * 0.35f) {
        p->nemesis = false;
        p->hate = Hate::None;
        p->restUntil = 0;
        if (p->goal.kind == GoalKind::Revenge) p->goal = {};
        return finish(MercyOutcome::Forgiven, std::format("{}. {} has let go of {} grudge against you.", you, p->displayName(), his(*p)),
                      "Spared by the one he hunted, and let the grudge go.");
    }

    // ---- whatever he feels, a beaten man needs time to mend before he comes again
    float restDays = (r.heal != HealKind::None ? kRestDaysHealed : kRestDaysUnhealed) + rng_.range(0.0f, kRestDaysSpread) + kRestTemperDays[t];
    if (delta < 0) restDays += -delta / kRestPointsPerDay;
    p->restUntil = now_ + static_cast<std::int64_t>(std::max(1.0f, restDays) * kHoursPerDay);
    updateHate(*p);
    const Hate h1 = hateFor(p->grudge, brk);

    if (cruel && delta > 0)
        return finish(MercyOutcome::Enraged,
                      std::format("{}. {} will remember the mercy and the insult both, and hates you more for it ({}).", you, p->displayName(), toString(h1)),
                      r.robbed ? "Beaten, spared and robbed by the one he hunted. He will have it all back, and more."
                               : "Beaten and kicked like a dog by the one he hunted.");
    if (delta > 3)
        return finish(MercyOutcome::Humiliated,
                      std::format("{}. {} would rather you had killed {}; your mercy only feeds {} hatred ({}).", you, p->displayName(), him(*p), his(*p), toString(h1)),
                      "Spared by the one he hunted, a shame he means to wash out in blood.");
    if (delta <= -8 || h1 < h0)
        return finish(MercyOutcome::Softened,
                      std::format("{}. {} stares after you as you go. Something in {} has changed ({}).", you, p->displayName(), him(*p), toString(h1)),
                      "Spared by the one he hunted, and not sure what to make of it.");
    return finish(MercyOutcome::Rested,
                  std::format("{}. {} crawls away to mend; {} will be back.", you, p->displayName(), he(*p)), "Beaten by the one he hunted, and left to lick his wounds.");
}

// The player killed him, or thinks so. Logged exactly like a death, so the player can't tell; wakeBiding reveals it.
bool World::cheatsDeath(Person& p) {
    using namespace rules;
    const SureDeath sure = sureDeath_.who == p.id ? sureDeath_ : SureDeath{};
    sureDeath_ = {};
    if (sure.head) {
        headOff(p);
        return false;
    }
    if (p.presumedDead || untouchable(p) || !mayGoDown(p, DownContext{ true, p.grudge - (inFight(p) ? p.fightGrudge : 0.0f), 1 })) return false;  // what this fight gave him doesn't count
    if (sure.soul || sure.fire) {  // a sure death (world_comeback.cpp): no crawling away from this one
        if (p.nemesis || p.returns > 0)
            log(EventKind::Nemesis, sure.soul ? std::format("{}'s soul is in your gem. {} will not be back.", p.displayName(), He(p))
                                              : std::format("{} burned. There is nothing left to come back.", p.displayName()),
                { p.id }, p.outfit, kNoOutfit, p.lastSeenHold, true);
        return false;
    }
    // Luck, as for anyone; and a nemesis's grit: an unsure death of a man who hates you is often not the end.
    const bool luck = rng_.chance(kCheatDeath * kCheatDeathTemper[ti(p.temper)]);
    if (!luck && !(p.nemesis && !sure.executed && comebackRoll(p) < kComebackNemesis * kCheatDeathTemper[ti(p.temper)])) return false;
    const int year = dateOf(now_).year;
    log(EventKind::Killed, std::format("You killed {}{}.", p.displayName(), p.outfit != kNoOutfit ? std::format(" of {}", outfits_[p.outfit].name) : ""), { p.id },
        p.outfit, kNoOutfit, p.lastSeenHold, true);
    if (Outfit* o = outfit(p.outfit); o && o->leader == p.id) {  // his people think him dead and fill his seat
        o->leader = kNoPerson;
        p.tier = Tier::Captain;
    }
    kinHearOfDeath(p, true);
    p.presumedDead = true;
    p.gameRef = 0;  // that body is a corpse now; he comes back as someone the game spawns
    p.nemesis = false;
    p.resolve = Resolve::Hunts;
    p.debt = Debt::None;
    p.restUntil = now_ + std::int64_t{ rng_.range(kCheatDeathDaysMin, kCheatDeathDaysMax) } * kHoursPerDay;
    p.grudge = std::min(200.0f, p.grudge + kCheatDeathGrudge * settings_.grudgeScale);
    if (rng_.chance(kCheatDeathInjury)) {
        if (const int i = injure(p, BeatenBy::Blade); i >= 0)
            p.story.push_back({ year, std::format("Left for dead by the player. Crawled out with {}.", kInjuryWhat[i]), now_ });
    }
    p.story.push_back({ year, "Left for dead by the player, and lived.", now_ });
    updateHate(p);
    return true;
}

// Daily: the mended come again, resented debts run out, and schemers pay others to come for the player.
void World::wakeBiding() {
    for (PersonId id : sortedIds(people_)) {  // id order: a loaded world walks it the same (world.h)
        auto& p = people_.at(id);
        if (!p.alive || p.quit) continue;
        if (p.resolve == Resolve::Schemer && p.hate != Hate::None && now_ >= p.schemeAt) {
            p.schemeAt = now_ + std::int64_t{ rng_.range(rules::kSchemeDaysMin, rules::kSchemeDaysMax) } * kHoursPerDay;
            // A real contract first (data/jobs.json "contract_player": hired blades come for the player), once at a time.
            bool contracted = false;
            for (const auto& c : contracts_) contracted |= c.state == JobState::Active && c.againstPlayer && c.client == p.id;
            if (!contracted && p.active() && p.civilized()) {
                std::vector<OutfitId> takers;
                for (const auto& o : outfits_)
                    if (o.present() && o.id != p.outfit && jobsOf(o.id).takes.contains("contract_player")) takers.push_back(o.id);
                while (!takers.empty() && !contracted) {
                    const std::size_t k = static_cast<std::size_t>(rng_.range(0, static_cast<int>(takers.size()) - 1));
                    contracted = commission(p.id, takers[k], "contract_player").has_value();
                    takers.erase(takers.begin() + static_cast<std::ptrdiff_t>(k));
                }
            }
            if (contracted) continue;
            // Else blades for hire: gangs and assassins who don't need provoking, present in Skyrim, not his own people.
            std::vector<Outfit*> hire;
            for (auto& o : outfits_)
                if (o.alive && !o.provokedOnly && o.id != p.outfit && (o.kind == OutfitKind::Gang || o.kind == OutfitKind::Covert || o.kind == OutfitKind::Clan))
                    hire.push_back(&o);
            if (!hire.empty()) {
                Outfit& o = *hire[static_cast<std::size_t>(rng_.range(0, static_cast<int>(hire.size()) - 1))];
                o.playerHeat = std::min(100.0f, o.playerHeat + rng_.range(rules::kSchemeHeatMin, rules::kSchemeHeatMax));
                log(EventKind::Grudge, std::format("{} paid {} to see you dead.", p.displayName(), o.name), { p.id }, o.id, p.outfit, {}, true);
            }
        }
        if (p.resolve != Resolve::Hunts) continue;
        bool woke = false, revealed = false;
        if (p.debt == Debt::Resented && now_ >= p.debtUntil) {
            p.debt = Debt::None;
            p.debtUntil = 0;
            std::erase_if(ledger_, [&](const LedgerEntry& e) { return e.resented && e.debtor == Party::person(p.id); });
            woke = true;
            log(EventKind::Grudge, std::format("{} counts {} debt to you paid.", p.displayName(), his(p)), { p.id }, p.outfit, kNoOutfit, {}, true);
        }
        if (p.restUntil > 0 && now_ >= p.restUntil) {
            p.restUntil = 0;
            woke = true;
            if (p.presumedDead) {
                p.presumedDead = false;
                revealed = true;
                comesBack(p);  // how he came back: scarred, a Briarheart, a Prince's bargain, turned (world_comeback.cpp)
            }
        }
        if (!woke || biding(p)) continue;
        const float brk = rules::breakingPoint(p.temper);
        const bool first = p.beatenFrom >= 0;  // mended, and only now his enemy: updateHate says so (and most cowards pay others)
        p.beatenFrom = -1;
        if (p.grudge >= brk && !p.nemesis && !first) {
            p.nemesis = true;
            p.goal = { GoalKind::Revenge, kNoPerson };
            p.hate = hateFor(p.grudge, brk);
            if (!revealed)
                log(EventKind::Nemesis, std::format("{} is back on {} feet, and comes for you again ({}).", p.displayName(), his(p), toString(p.hate)), { p.id }, p.outfit,
                kNoOutfit, p.lastSeenHold, true);
        } else {
            updateHate(p);
        }
    }
}

}  // namespace gb
