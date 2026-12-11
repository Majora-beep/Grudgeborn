// The Powers: the Psijic Order, the Daedric Princes and the Divines.
//
// They sleep until the player does something that reaches them (a Daedric quest, the Eye of Magnus, a temple's
// task, a long tally of kills) and then they remember. They never fight wars, hire men or walk the roads. What they
// feel shows rarely and sideways: their followers' mood toward the player, their worshippers' grudges, an omen in
// the chronicle once in a long while, and a mark when favour or wrath runs deep.
#include "gb/world.h"

#include "gb/calendar.h"

#include <algorithm>
#include <functional>
#include <cmath>
#include <format>

namespace gb {

namespace {
constexpr float kOmenChance = 0.004f;   // per awake Power per day, when its mood is strong enough (~once in 8 months)
constexpr float kOmenMood = 20;         // |favour| needed before omens come
constexpr float kEnvoyChance = 0.01f;   // per day, deep wrath: it turns a follower outfit on the player
constexpr float kEnvoyWrath = -50;
constexpr float kFavourFade = 0.999f;   // per day: the gods' memory is long
constexpr int kPowerCooldownDays = 7;   // one Power acts at most once a week
constexpr int kAnyCooldownDays = 1;     // all of them together at most once a day
constexpr float kLowHealth = 0.25f, kHealthyAgain = 0.5f;
// Most people are not anyone's favourite: a faith is mostly habit. It takes several things together (real devotion to
// that faith, serving a Power's followers, a fitting people, temper, vice or trade) before a Power keeps count of
// someone. Roughly one person in five or six.
constexpr float kPatronMinScore = 40;
constexpr float kConvertScore = 30;     // a deed can win over someone only if the Power already suits him this well
constexpr float kConvertChance = 0.15f;
constexpr float kFavouredAt = 50;       // "has found favour with" (chronicled once the Power is awake)
constexpr float kSpareCost = 25;        // a life saved is a debt: favour spent
std::string named(const std::string& text, const std::string& name) {
    std::string out = text;
    for (auto at = out.find("{}"); at != std::string::npos; at = out.find("{}", at + name.size())) out.replace(at, 2, name);
    return out;
}
constexpr float kInvokeFavour = 70;     // a nemesis needs this much of his patron's favour to ask
constexpr float kInvokePerHour = 0.0006f;  // per eligible nemesis (~once in two months of play for one of them)
constexpr int kInvokeCooldownDays = 10; // any nemesis, any Power
constexpr int kInvokeEachDays = 45;     // the same nemesis
constexpr float kInvokeCost = 25;       // a favour asked is a favour spent
constexpr float kBackfireCost = 50;
}  // namespace

// ---- mortals ---------------------------------------------------------------------------------
// Who a Power takes to: its faith, its followers' outfits, a people (Orcs and Malacath), a temper, a vice, a trade,
// the devout or the sharp. The best match above a floor becomes his patron; deeds in his own life move his favour.

float World::patronScore(const Outfit& power, const Person& p) const {
    if (!power.power() || !p.civilized()) return 0;
    const MortalFavour& m = power.mortals;
    float score = 0;
    if (!power.deity.empty() && p.faith == power.deity) score += 10 + std::max(0.0f, p.traits.piety) * 25;  // habit vs devotion
    if (const Outfit* o = outfit(p.outfit); o && std::ranges::find(power.followers, o->key) != power.followers.end()) score += 25;
    if (std::ranges::find(m.races, p.race) != m.races.end()) score += 15;
    if (std::ranges::find(m.tempers, p.temper) != m.tempers.end()) score += 10;
    for (std::uint32_t bit = 1; bit != 0 && bit <= m.quirks; bit <<= 1)
        if ((m.quirks & bit) && (p.quirks & bit)) score += 10;
    if (std::ranges::find(m.trades, p.trade) != m.trades.end()) score += 10;
    if (m.pious && p.traits.piety > 0.3f) score += 10 + p.traits.piety * 10;
    if (m.sharp && p.traits.wits > 0.4f) score += 10;
    return score;
}

void World::assignPatron(Person& p) {
    p.patron = kNoOutfit;
    p.patronFavour = 0;
    float best = kPatronMinScore - 0.01f;
    for (const auto& o : outfits_) {
        if (!o.power() || o.id == p.outfit) continue;  // the Psijics' own monks serve, they aren't patrons' favourites
        const float s = patronScore(o, p);
        if (s > best) {
            best = s;
            p.patron = o.id;
        }
    }
    if (p.patron != kNoOutfit) p.patronFavour = std::min(60.0f, best * 0.6f);
}

void World::mortalDeed(PersonId who, EventKind kind) {
    auto it = people_.find(who);
    if (it == people_.end()) return;
    Person& p = it->second;
    auto deltaFor = [&](const Outfit& o) {
        for (const auto& [k, d] : o.mortals.deeds)
            if (k == kind) return d;
        return 0.0f;
    };
    Outfit* patron = outfit(p.patron);
    const float before = p.patronFavour;
    if (patron && deltaFor(*patron) != 0) {
        p.patronFavour = std::clamp(p.patronFavour + deltaFor(*patron), -100.0f, 100.0f);
    } else if (!patron || p.patronFavour < 20) {
        // Another Power that loves this deed and suits him may win him over.
        Outfit* best = nullptr;
        for (auto& o : outfits_)
            if (o.power() && &o != patron && deltaFor(o) >= 5 && patronScore(o, p) >= kConvertScore && (!best || deltaFor(o) > deltaFor(*best))) best = &o;
        if (!best || !rng_.chance(kConvertChance)) return;
        p.patron = best->id;
        p.patronFavour = deltaFor(*best) * 2;
        patron = best;
    } else {
        return;
    }
    if (patron->awake && before < kFavouredAt && p.patronFavour >= kFavouredAt)
        log(EventKind::Omen, std::format("{} has found favour with {}.", p.displayName(), patron->deity.empty() ? patron->name : patron->deity), { p.id },
            p.outfit, patron->id, p.lastSeenHold);
}

bool World::patronSaves(Person& p) {
    Outfit* patron = outfit(p.patron);
    if (!patron || !patron->awake || untouchable(p)) return false;
    for (const auto& mi : patron->mortalInterventions) {
        if (mi.when != MortalIntervention::When::Death || p.patronFavour < mi.mood || !rng_.chance(mi.chance)) continue;
        p.patronFavour -= kSpareCost;
        p.story.push_back({ dateOf(now_).year, std::format("Should have died, but {} would not allow it.", patron->deity.empty() ? patron->name : patron->deity), now_ });
        log(EventKind::Omen, named(mi.text.empty() ? std::string{ "{} should have died, but was spared." } : mi.text, p.displayName()), { p.id }, p.outfit,
            patron->id, p.lastSeenHold);
        return true;
    }
    return false;
}

MortalAid World::aidFor(PersonId id) {
    MortalAid aid;
    Person* p = person(id);
    Outfit* patron = p ? outfit(p->patron) : nullptr;
    if (!patron || !patron->awake) return aid;
    for (const auto& mi : patron->mortalInterventions) {
        if (p->patronFavour < mi.mood || (mi.action.empty() && mi.pool.empty())) continue;
        const bool spawn = mi.when == MortalIntervention::When::Spawn, low = mi.when == MortalIntervention::When::LowHealth;
        if (!(spawn && aid.blessing.empty()) && !(low && aid.rescue.empty())) continue;
        if (!rng_.chance(mi.chance)) continue;
        std::string action = mi.action, text = mi.text;
        if (const PoolEffect* fx = mi.pool.empty() ? nullptr : drawPool(*patron, mi.pool)) {
            action = fx->action;
            text = text.empty() ? fx->text : text + " " + fx->text;
        }
        if (action.empty()) continue;
        (spawn ? aid.blessing : aid.rescue) = action;
        (spawn ? aid.blessingText : aid.rescueText) = named(text, p->displayName());
    }
    return aid;
}

void World::powersQuestStage(const std::string& quest, int stage) {
    const std::string tag = std::format("deed:{}:{}", quest, stage);
    for (auto& o : outfits_) {
        if (!o.power() || std::ranges::find(o.questsDone, tag) != o.questsDone.end()) continue;
        for (std::size_t d = 0; d < o.deeds.size(); ++d)
            if (o.deeds[d].quest == quest && o.deeds[d].stage == stage) {
                o.questsDone.push_back(tag);
                applyDeed(o, d);
            }
    }
}

void World::powersNoteKill(OutfitId victimOutfit) {
    const Outfit* victim = outfit(victimOutfit);
    if (!victim) return;
    for (auto& o : outfits_) {
        if (!o.power()) continue;
        for (std::size_t d = 0; d < o.deeds.size(); ++d)
            if (std::ranges::find(o.deeds[d].killsOf, victim->key) != o.deeds[d].killsOf.end()) applyDeed(o, d);
    }
}

void World::applyDeed(Outfit& o, std::size_t d) {
    const PowerDeed& deed = o.deeds[d];
    if (o.deedCounts.size() != o.deeds.size()) o.deedCounts.assign(o.deeds.size(), 0);
    ++o.deedCounts[d];
    const bool woke = !o.awake && deed.wakes && o.deedCounts[d] >= deed.wakeAt;
    if (woke) {
        o.awake = true;
        log(EventKind::Omen, o.wakeText.empty() ? std::format("{} has taken notice of you.", o.name) : o.wakeText, {}, o.id, kNoOutfit, {}, true);
    }
    if (!deed.text.empty()) log(EventKind::Omen, deed.text, {}, o.id, kNoOutfit, {}, true);
    if (deed.favour != 0) changeFavour(o, deed.favour);
}

void World::changeFavour(Outfit& o, float delta) {
    o.favour = std::clamp(o.favour + delta, -100.0f, 100.0f);
    if (!o.awake) return;  // a sleeping Power remembers, but nothing in the world moves yet

    // Followers carry its mood: favour cools their notoriety for the player, wrath heats it.
    for (const auto& key : o.followers)
        if (Outfit* f = outfitByKey(key); f && f->alive) f->playerHeat = std::clamp(f->playerHeat - delta * 0.5f, 0.0f, 100.0f);
    // So do its worshippers, a little.
    if (!o.deity.empty())
        for (auto& [id, p] : people_)
            if (p.alive && p.faith == o.deity && (p.grudge > 0 || delta < 0)) p.grudge = std::max(0.0f, p.grudge - delta * 0.1f);

    // Deep favour or wrath is remembered once.
    for (std::size_t m = 0; m < o.marks.size(); ++m) {
        const PowerMark& mark = o.marks[m];
        const std::string tag = std::format("mark:{}", m);
        const bool reached = mark.at > 0 ? o.favour >= mark.at : o.favour <= mark.at;
        if (!reached || std::ranges::find(o.questsDone, tag) != o.questsDone.end()) continue;
        o.questsDone.push_back(tag);
        log(EventKind::Omen, mark.text, {}, o.id, kNoOutfit, {}, true);
    }
}

std::optional<InterventionRequest> World::pollIntervention(const PlayerContext& ctx, float dtHours) {
    // Edges: health dropping low in a fight, and a fight starting, each count once.
    const bool lowNow = ctx.inCombat && ctx.health < kLowHealth && !lowLatch_;
    if (lowNow) lowLatch_ = true;
    if (ctx.health > kHealthyAgain || !ctx.inCombat) lowLatch_ = false;
    const bool combatStarted = ctx.inCombat && !wasInCombat_;
    wasInCombat_ = ctx.inCombat;
    const bool undeadNow = ctx.inCombat && ctx.undeadNear;
    const bool undeadJoined = undeadNow && !undeadLatch_;
    undeadLatch_ = undeadNow;

    if (ctx.inDialogue || dtHours <= 0 || now_ - lastIntervention_ < std::int64_t{ kAnyCooldownDays } * kHoursPerDay) return std::nullopt;
    const bool road = ctx.outdoors && !ctx.inCombat && !ctx.inTown;

    using W = PowerIntervention::When;
    return chooseIntervention(
        [&](W when) {
            switch (when) {
            case W::LowHealth: return lowNow;
            case W::CombatStart: return combatStarted;
            case W::Road: return road && !ctx.night;
            case W::Night: return road && ctx.night;
            case W::Undead: return undeadJoined;
            default: return false;  // event triggers come through interventionOn
            }
        },
        dtHours, ctx.hold);
}

std::optional<InterventionRequest> World::interventionOn(PowerIntervention::When when, const std::string& hold) {
    if (now_ - lastIntervention_ < std::int64_t{ kAnyCooldownDays } * kHoursPerDay) return std::nullopt;
    return chooseIntervention([&](PowerIntervention::When w) { return w == when; }, 1.0f, hold);
}

std::optional<InterventionRequest> World::chooseIntervention(const std::function<bool(PowerIntervention::When)>& fires, float dtHours,
                                                             const std::string& hold) {
    struct Candidate { Outfit* power; const PowerIntervention* iv; };
    std::vector<Candidate> ready;
    for (auto& o : outfits_) {
        if (!o.power() || !o.alive || !o.awake || o.interventions.empty()) continue;
        if (now_ - o.lastIntervention < std::int64_t{ kPowerCooldownDays } * kHoursPerDay) continue;
        for (const auto& iv : o.interventions) {
            const bool moodOk = iv.mood > 0 ? o.favour >= iv.mood : o.favour <= iv.mood;
            const bool now = fires(iv.when);
            if (moodOk && now) ready.push_back({ &o, &iv });
        }
    }
    if (ready.empty()) return std::nullopt;
    // The strongest feelings get the first chance; ties broken by the dice.
    for (std::size_t i = ready.size(); i > 1; --i) std::swap(ready[i - 1], ready[static_cast<std::size_t>(rng_.range(0, static_cast<int>(i) - 1))]);
    std::ranges::stable_sort(ready, [](const Candidate& a, const Candidate& b) { return std::abs(a.power->favour) > std::abs(b.power->favour); });
    for (const auto& c : ready) {
        const bool perHour = c.iv->when == PowerIntervention::When::Road || c.iv->when == PowerIntervention::When::Night;
        if (!rng_.chance(perHour ? c.iv->chance * dtHours : c.iv->chance)) continue;
        c.power->lastIntervention = now_;
        lastIntervention_ = now_;
        std::string action = c.iv->action, text = c.iv->text;
        if (const PoolEffect* fx = c.iv->pool.empty() ? nullptr : drawPool(*c.power, c.iv->pool)) {
            action = fx->action;
            text = text.empty() ? fx->text : text + " " + fx->text;
        }
        if (!text.empty()) log(EventKind::Omen, text, {}, c.power->id, kNoOutfit, hold, true);
        return InterventionRequest{ c.power->id, action, text };
    }
    return std::nullopt;
}

// One effect drawn from a Power's named pool (nullptr if there is no such pool).
const PoolEffect* World::drawPool(const Outfit& power, const std::string& pool) {
    const auto it = power.pools.find(pool);
    if (it == power.pools.end() || it->second.empty()) return nullptr;
    return &it->second[static_cast<std::size_t>(rng_.range(0, static_cast<int>(it->second.size()) - 1))];
}

std::optional<InterventionRequest> World::pollInvocation(const PlayerContext& ctx, float dtHours) {
    if (ctx.inDialogue || dtHours <= 0 || now_ - lastInvocation_ < std::int64_t{ kInvokeCooldownDays } * kHoursPerDay) return std::nullopt;
    std::vector<PersonId> eligible;
    for (PersonId id : sortedIds(people_)) {  // id order: a loaded world walks it the same (world.h)
        const auto& p = people_.at(id);
        if (!p.nemesis || !p.active() || p.hate < Hate::Vengeful || p.patronFavour < kInvokeFavour) continue;
        const Outfit* patron = outfit(p.patron);
        if (!patron || !patron->awake || patron->curses.empty()) continue;
        if (now_ - p.lastInvoked < std::int64_t{ kInvokeEachDays } * kHoursPerDay) continue;
        if (const Outfit* own = outfit(p.outfit); own && own->away()) continue;  // gone from Skyrim
        eligible.push_back(id);
    }
    if (eligible.empty()) return std::nullopt;
    std::ranges::sort(eligible);  // id order: the dice, not the hash map, pick him
    if (!rng_.chance(kInvokePerHour * dtHours * static_cast<float>(eligible.size()))) return std::nullopt;
    return invokePatron(people_.at(eligible[static_cast<std::size_t>(rng_.range(0, static_cast<int>(eligible.size()) - 1))]));
}

std::optional<InterventionRequest> World::invokePatron(Person& p) {
    Outfit* patron = outfit(p.patron);
    if (!patron || !patron->awake || patron->curses.empty()) return std::nullopt;
    const PowerCurse& curse = patron->curses[static_cast<std::size_t>(rng_.range(0, static_cast<int>(patron->curses.size()) - 1))];
    const std::string god = patron->deity.empty() ? patron->name : patron->deity;
    p.lastInvoked = now_;
    lastInvocation_ = now_;

    if (p.patronFavour > patron->favour) {
        // He stands higher with the Power than the player does: it listens.
        p.patronFavour -= kInvokeCost;
        p.story.push_back({ dateOf(now_).year, std::format("Called on {} against the one they hate.", god), now_ });
        std::string action = curse.action;
        std::string text = named(curse.text.empty() ? std::string{ "{} called on their patron against you." } : curse.text, p.displayName());
        if (const PoolEffect* fx = curse.pool.empty() ? nullptr : drawPool(*patron, curse.pool)) {
            action = fx->action;
            if (!fx->text.empty()) text += " " + fx->text;
        }
        log(EventKind::Omen, text, { p.id }, p.outfit, patron->id, p.lastSeenHold, true);
        return InterventionRequest{ patron->id, action, text };
    }

    // The player stands higher: the Power is insulted, and the asker pays.
    p.patronFavour -= kBackfireCost;
    changeFavour(*patron, 3);  // amused, or flattered
    std::string backfire = curse.backfire;
    if (!curse.backfires.empty()) {
        const int n = static_cast<int>(curse.backfires.size()) + (backfire.empty() ? 0 : 1);
        const int pick = rng_.range(0, n - 1);
        if (pick < static_cast<int>(curse.backfires.size())) backfire = curse.backfires[static_cast<std::size_t>(pick)];
    }
    std::string text = named(backfire.empty() ? std::string{ "{} called on their patron against you, but it favours you more. It turned on {} instead." }
                                                    : backfire,
                             p.displayName());
    const float roll = rng_.unit();
    if (roll < 0.3f && !untouchable(p)) {
        text += std::format(" {} did not survive it.", p.displayName());
        log(EventKind::Omen, text, { p.id }, p.outfit, patron->id, p.lastSeenHold, true);
        recordDeath(p.id, false, p.lastSeenHold);
    } else {
        if (roll < 0.7f) {
            p.crippled = true;
            text += std::format(" {} lived, but will never be the same.", p.displayName());
        } else {
            text += std::format(" {} crawled away, humiliated.", p.displayName());
        }
        p.story.push_back({ dateOf(now_).year, std::format("Called on {} against their enemy, and {} turned on them instead.", god, god), now_ });
        log(EventKind::Omen, text, { p.id }, p.outfit, patron->id, p.lastSeenHold, true);
    }
    return std::nullopt;
}

void World::powersDaily() {
    for (auto& o : outfits_) {
        if (!o.power() || !o.alive) continue;
        o.favour *= kFavourFade;
        if (!o.awake) continue;

        // An omen, once in a long while.
        const auto& pool = o.favour >= 0 ? o.omensFavour : o.omensWrath;
        if (std::abs(o.favour) >= kOmenMood && !pool.empty() && rng_.chance(kOmenChance))
            log(EventKind::Omen, rng_.pick(pool), {}, o.id, kNoOutfit, {}, true);

        // Deep wrath: it sets one of its followers on the player.
        if (o.favour <= kEnvoyWrath && !o.followers.empty() && rng_.chance(kEnvoyChance)) {
            std::vector<Outfit*> ready;
            for (const auto& key : o.followers)
                if (Outfit* f = outfitByKey(key); f && f->present() && f->playerHeat < 55) ready.push_back(f);
            if (!ready.empty()) {
                Outfit* f = ready[static_cast<std::size_t>(rng_.range(0, static_cast<int>(ready.size()) - 1))];
                f->playerHeat = 55;
                log(EventKind::Omen, std::format("{} have been stirred against you. They say {} demands it.", f->name, o.deity.empty() ? o.name : o.deity), {},
                    o.id, f->id, {}, true);
            }
        }
    }
}

}  // namespace gb
