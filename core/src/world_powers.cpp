// The Powers: the Psijic Order, the Daedric Princes and the Divines.
//
// They sleep until the player does something that reaches them (a Daedric quest, the Eye of Magnus, a temple's
// task, a long tally of kills) and then they remember. They never fight wars, hire men or walk the roads. What they
// feel shows rarely and sideways: their followers' mood toward the player, their worshippers' grudges, an omen in
// the chronicle once in a long while, and a mark when favour or wrath runs deep.
#include "gb/world.h"

#include "gb/calendar.h"

#include <algorithm>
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
}  // namespace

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

    if (ctx.inDialogue || dtHours <= 0 || now_ - lastIntervention_ < std::int64_t{ kAnyCooldownDays } * kHoursPerDay) return std::nullopt;
    const bool road = ctx.outdoors && !ctx.inCombat && !ctx.inTown;

    struct Candidate { Outfit* power; const PowerIntervention* iv; };
    std::vector<Candidate> ready;
    for (auto& o : outfits_) {
        if (!o.power() || !o.alive || !o.awake || o.interventions.empty()) continue;
        if (now_ - o.lastIntervention < std::int64_t{ kPowerCooldownDays } * kHoursPerDay) continue;
        for (const auto& iv : o.interventions) {
            const bool moodOk = iv.mood > 0 ? o.favour >= iv.mood : o.favour <= iv.mood;
            bool now = false;
            switch (iv.when) {
            case PowerIntervention::When::LowHealth: now = lowNow; break;
            case PowerIntervention::When::CombatStart: now = combatStarted; break;
            case PowerIntervention::When::Road: now = road && !ctx.night; break;
            case PowerIntervention::When::Night: now = road && ctx.night; break;
            }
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
        if (!c.iv->text.empty()) log(EventKind::Omen, c.iv->text, {}, c.power->id, kNoOutfit, ctx.hold, true);
        return InterventionRequest{ c.power->id, c.iv->action, c.iv->text };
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
