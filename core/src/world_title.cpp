// The player's renown and the title of the one who beat him.
//
//   the game reports the player's deeds (PlayerRenown) --> a win over him is worth base x renown (winWorth)
//   after the Greybeards (MQ105): the victor takes the title --> fame spreads by hold and bond, fades without deeds
//   each day: fear (cowards step aside), rage (the player's friends hunt him), worship (admirers, men), glory hunters
//   (the player's own nemeses; a winner takes the title), jealous outfits, a leader who sees a rival, alliances that
//   fit his background. The player killing him takes the fame back; his admirers swear revenge.
//
// Also here: the people the Falmer drag below (hive captives), freed with the player or by him.
#include "gb/calendar.h"
#include "gb/world.h"

#include "rules_defeat.h"

#include <algorithm>
#include <format>
#include <nlohmann/json.hpp>

namespace gb {

using nlohmann::json;

namespace {

bool has(const std::vector<std::string>& v, std::string_view s) { return std::ranges::find(v, s) != v.end(); }
template <class T>
bool hasId(const std::vector<T>& v, T id) { return std::ranges::find(v, id) != v.end(); }
const char* him(const Person& p) { return p.female ? "her" : "him"; }
const char* his(const Person& p) { return p.female ? "her" : "his"; }

// How a duel goes: rank, violence, the scars of a crippling.
float personStrength(const Person& p) {
    float s = 0.2f;
    switch (p.tier) {
    case Tier::Leader: s = 1.2f; break;
    case Tier::Captain: s = 0.9f; break;
    case Tier::Lieutenant: s = 0.6f; break;
    case Tier::Soldier: s = 0.3f; break;
    default: break;
    }
    s += p.traits.violence * 0.4f;
    if (p.temper == Temper::Hothead) s += 0.1f;
    if (p.crippled) s -= 0.5f;
    return s;
}

bool rivals(const Person& a, PersonId b) {
    return std::ranges::any_of(a.bonds, [&](const Bond& x) { return x.kind == BondKind::Rival && x.other == b; });
}

std::string names(const World& w, const std::vector<PersonId>& ids) {
    std::string out;
    for (std::size_t i = 0; i < ids.size(); ++i) {
        if (i) out += i + 1 == ids.size() ? " and " : ", ";
        const Person* p = w.person(ids[i]);
        out += p ? p->displayName() : "someone";
    }
    return out;
}

}  // namespace

// ---- the player's renown -------------------------------------------------------------------------------------------

void World::playerRenown(const PlayerRenown& r) {
    const bool was = titleGate();
    playerRenown_ = r;
    std::ranges::sort(playerRenown_.questsDone);
    playerRenown_.questsDone.erase(std::ranges::unique(playerRenown_.questsDone).begin(), playerRenown_.questsDone.end());
    std::ranges::sort(playerRenown_.openGates);
    if (!was && titleGate())
        log(EventKind::Title, "The Greybeards have trained the Dragonborn. Whoever beats you now will be famous for it.", {}, kNoOutfit, kNoOutfit, {}, true);
    updateEpithet();  // tiers that need a deed
    // What he did for a hold, its people know him for: once each, also what a save had done before this was counted.
    for (const auto& q : data_.renown.quests) {
        if (q.standing <= 0 || q.hold.empty() || !has(playerRenown_.questsDone, q.key) || has(standingFor_, q.key)) continue;
        standingFor_.push_back(q.key);
        for (const auto& h : data_.holds)
            if (q.hold == "*" || q.hold == h) standing(h).renown += q.standing;
    }
    alignmentFromRenown(r);  // reputation: quest outcomes and the misc stats (world_alignment.cpp)
    discoverByFactions(r.factions);  // world_discovery.cpp: an outfit he has joined in the game
}

float World::renownFactor() const {
    const RenownData& rd = data_.renown;
    float stats = 0;
    for (const auto& [name, weight] : rd.statWeights)
        if (auto it = playerRenown_.stats.find(name); it != playerRenown_.stats.end()) stats += weight * static_cast<float>(it->second);
    float deeds = 0;
    for (const auto& q : rd.quests)
        if (has(playerRenown_.questsDone, q.key)) deeds += q.weight;
    return std::min(rd.renownCap, 1.0f + std::min(rd.statCap, stats) + deeds);
}

float World::winWorth() const { return std::min(data_.renown.fameCap, data_.renown.fameBase * renownFactor()); }

float World::fameOf(PersonId p) const {
    auto it = fame_.find(p);
    return it == fame_.end() ? 0.0f : it->second;
}

// ---- the title -----------------------------------------------------------------------------------------------------

void World::titleWon(Person& v, float gained, const Person* from) {
    const RenownData& rd = data_.renown;
    fame_[v.id] = std::min(rd.fameCap, fameOf(v.id) + gained);
    if (title_.holder != v.id) {
        const Person* old = person(title_.holder);
        const std::string oldName = old ? old->displayName() : std::string{};
        const bool held = old != nullptr;
        std::vector<std::string> known = held ? title_.knownIn : std::vector<std::string>{};
        if (held) {
            if (from && old->alive) fame_[old->id] = 0;  // beaten for it: his fame went with it
            endTitle("");
        }
        const int passes = title_.passes + (held || from ? 1 : 0);
        title_ = {};
        title_.holder = v.id;
        title_.since = now_;
        title_.passes = passes;
        title_.knownIn = std::move(known);
        title_.formerEpithet = v.epithet;
        for (const std::string& h : { v.lastSeenHold, v.homeHold })
            if (!h.empty() && !has(title_.knownIn, h)) title_.knownIn.push_back(h);
        const Outfit* o = outfit(v.outfit);
        const std::string of = o ? " of " + o->name : std::string{};
        std::string text;
        if (from) text = std::format("{}{} beat {} and took the title of the one who beat the Dragonborn.", v.fullName(), of, from->fullName());
        else if (held) text = std::format("{}{} beat the Dragonborn. Nobody talks of {} now.", v.fullName(), of, oldName);
        else text = std::format("{}{} beat the Dragonborn, and all Skyrim will hear of it.", v.fullName(), of);
        log(EventKind::Title, text, from ? std::vector<PersonId>{ v.id, from->id } : std::vector<PersonId>{ v.id }, v.outfit, kNoOutfit, v.lastSeenHold, true);
    }
    title_.lastDeed = now_;
    updateEpithet();
}

void World::updateEpithet() {
    Person* h = person(title_.holder);
    if (!h) return;
    const float f = fameOf(h->id);
    std::string best;
    for (const auto& t : data_.renown.epithets)  // rising order
        if (f >= t.fame && std::ranges::all_of(t.needs, [&](const std::string& k) { return has(playerRenown_.questsDone, k); })) best = t.name;
    if (best.empty() || best == title_.epithet) return;
    const bool first = title_.epithet.empty();
    title_.epithet = best;
    h->epithet = best;
    if (!first) log(EventKind::Title, std::format("They call {} {} now.", h->fullName(), best), { h->id }, h->outfit, kNoOutfit, h->lastSeenHold, true);
}

void World::endTitle(const std::string& why) {
    if (Person* h = person(title_.holder)) {
        fadeAlliances(h->id);
        if (h->epithet == title_.epithet) h->epithet = title_.formerEpithet;
        if (!why.empty()) log(EventKind::Title, why, { h->id }, h->outfit, kNoOutfit, h->lastSeenHold, true);
    }
    const int passes = title_.passes;
    title_ = {};
    title_.passes = passes;
}

void World::titleHolderDied(const Person& p, bool byPlayer) {
    if (p.id != title_.holder) return;
    const RenownData& rd = data_.renown;
    if (byPlayer) {
        const float back = fameOf(p.id) * rd.playerKillFame;
        if (renownHooks_.playerRenown) renownHooks_.playerRenown(back);
        log(EventKind::Title, std::format("You killed {}, the one who beat you. Skyrim hears the Dragonborn has settled it.", p.displayName()), { p.id }, p.outfit,
            kNoOutfit, p.lastSeenHold, true);
        std::vector<PersonId> swore;
        for (PersonId a : title_.admirers) {
            Person* ad = person(a);
            if (!ad || !ad->alive || ad->captive) continue;
            ad->grudge = std::min(200.0f, ad->grudge + rd.admirerGrudge * settings_.grudgeScale);
            ad->goal = { GoalKind::Revenge, kNoPerson };
            ad->memories.push_back({ now_, "The player killed " + p.displayName(), 2.0f });
            updateHate(*ad);
            swore.push_back(a);
        }
        if (!swore.empty())
            log(EventKind::Grudge, std::format("{} swore to avenge {}.", names(*this, swore), p.displayName()), swore, p.outfit, kNoOutfit, p.lastSeenHold, true);
        fame_.erase(p.id);
        endTitle("");
        return;
    }
    fame_.erase(p.id);
    endTitle(std::format("{} is dead, and with {} the title of the one who beat the Dragonborn.", p.displayName(), him(p)));
}

// ---- each day -------------------------------------------------------------------------------------------------------

void World::titleDaily() {
    const RenownData& rd = data_.renown;
    const bool fresh = now_ - title_.lastDeed < std::int64_t{ rd.freshDays } * kHoursPerDay;
    for (auto it = fame_.begin(); it != fame_.end();) {
        if (!(it->first == title_.holder && fresh)) it->second *= 1.0f - rd.fadePerDay;
        if (it->second < 0.5f && it->first != title_.holder) it = fame_.erase(it);
        else ++it;
    }
    Person* h = person(title_.holder);
    if (!h) return;
    if (!h->alive) {
        endTitle(std::format("{} is dead, and with {} the title of the one who beat the Dragonborn.", h->displayName(), him(*h)));
        return;
    }
    if (fameOf(h->id) < 1.0f) {
        endTitle(std::format("Nobody talks of {} beating the Dragonborn any more.", h->displayName()));
        return;
    }
    updateEpithet();
    if (!h->active()) return;
    const float f = std::clamp(fameOf(h->id) / rd.fameCap, 0.0f, 1.0f);

    // Word spreads: first where his kin and friends live, then any hold.
    if (rng_.chance(rd.spreadChance * f + 0.05f)) {
        std::vector<std::string> next;
        for (const auto& b : h->bonds)
            if (const Person* o = person(b.other))
                for (const std::string& hold : { o->lastSeenHold, o->homeHold })
                    if (!hold.empty() && !has(title_.knownIn, hold) && !has(next, hold)) next.push_back(hold);
        if (next.empty())
            for (const auto& hold : data_.holds)
                if (!has(title_.knownIn, hold)) next.push_back(hold);
        if (!next.empty()) title_.knownIn.push_back(rng_.pick(next));
    }
    reactions(*h);
    if (Person* still = person(title_.holder); still == h && h->alive && h->active()) courtAlliance(*h);
}

void World::leaderSeesRival(Person& h, Outfit& o, const std::string& why) {
    if (title_.leaderRival || h.tier == Tier::Leader || o.leader == h.id) return;
    Person* lead = person(o.leader);
    if (!lead || !lead->alive || lead->id == h.id) return;
    title_.leaderRival = true;
    if (!rivals(*lead, h.id)) lead->bonds.push_back({ BondKind::Rival, h.id });
    if (!rivals(h, lead->id)) h.bonds.push_back({ BondKind::Rival, lead->id });
    log(EventKind::Feud, std::format("{} sees a rival in {}: {}.", lead->displayName(), h.displayName(), why), { lead->id, h.id }, o.id, kNoOutfit, h.lastSeenHold, true);
    if (renownHooks_.powerStruggle) renownHooks_.powerStruggle(o.id, lead->id, h.id);
}

bool World::duel(Person& a, Person& h, const std::string& why) {
    const RenownData& rd = data_.renown;
    const float edge = fameOf(h.id) / rd.fameCap * 0.3f;  // the one who beat the Dragonborn is no easy mark
    const bool hunterWins = personStrength(a) + rng_.range(0.0f, 1.0f) > personStrength(h) + edge + rng_.range(0.0f, 1.0f);
    Person& winner = hunterWins ? a : h;
    Person& loser = hunterWins ? h : a;
    const bool dies = !untouchable(loser) && rng_.chance(rd.duelDeath);
    const std::string hold = h.lastSeenHold;
    std::string reason;
    if (why == "glory") reason = std::format("for the glory of beating the one who beat the Dragonborn");
    else if (why == "rage") reason = std::format("to make {} pay for beating the Dragonborn", him(h));
    else reason = std::format("sent by {}, who will not have {} grow any bigger", outfit(a.outfit) ? outfit(a.outfit)->name : "rivals", him(h));
    log(EventKind::Duel,
        std::format("{} went after {} {}. {} {} {}.", a.displayName(), h.displayName(), reason, winner.displayName(), dies ? "killed" : "left", dies ? loser.displayName() : loser.displayName() + " scarred"),
        { a.id, h.id }, a.outfit, h.outfit, hold, true);
    if (dies) {
        recordDeath(loser.id, false, hold);
    } else {
        ++loser.scars;
        loser.memories.push_back({ now_, "Lost a duel to " + winner.displayName(), 1.5f });
    }
    if (!hunterWins && title_.holder == h.id) {  // each one he beats makes him bigger
        fame_[h.id] = std::min(rd.fameCap, fameOf(h.id) + rd.fameBase * 0.25f);
        title_.lastDeed = now_;
    }
    return hunterWins;
}

void World::reactions(Person& h) {
    const RenownData& rd = data_.renown;
    const float f = std::clamp(fameOf(h.id) / rd.fameCap, 0.0f, 1.0f);
    const float famous = 0.5f + std::clamp((renownFactor() - 1.0f) / std::max(0.01f, rd.renownCap - 1.0f), 0.0f, 1.0f);  // a more famous Dragonborn
    const PersonId hid = h.id;
    auto stillHolder = [&] { return title_.holder == hid && h.alive; };
    auto knows = [&](const Person& q) { return rivals(q, hid) || q.outfit == h.outfit || has(title_.knownIn, q.lastSeenHold) || q.kinOf(hid) || q.friendOf(hid); };
    auto pickFrom = [&](std::vector<PersonId> pool) -> Person* {
        if (pool.empty()) return nullptr;
        std::ranges::sort(pool);
        return person(pool[static_cast<std::size_t>(rng_.range(0, static_cast<int>(pool.size()) - 1))]);
    };
    Outfit* o = outfit(h.outfit);

    // Fear: a coward or a rival above him in his outfit steps aside, and he rises.
    if (o && h.tier != Tier::None && h.tier != Tier::Leader && rng_.chance(rd.fearChance * f)) {
        Person* above = nullptr;
        for (PersonId id : roster(o->id)) {
            Person& q = people_.at(id);
            if (q.id == hid || untouchable(q) || q.tier == Tier::Leader || q.tier >= h.tier) continue;
            if (q.temper != Temper::Coward && !rivals(q, hid)) continue;
            if (!above || q.tier > above->tier) above = &q;  // the nearest seat above him
        }
        if (above) {
            std::swap(above->tier, h.tier);
            log(EventKind::Promotion, std::format("{} would not stand against the one who beat the Dragonborn and stepped aside: {} is {} in {} now.", above->displayName(),
                                                  h.displayName(), toString(h.tier), o->name),
                { above->id, hid }, o->id, kNoOutfit, h.lastSeenHold, true);
        }
    }
    // Rage: the player's loyal friends, and those who hated him already, hunt him.
    if (rng_.chance(rd.rageChance * f)) {
        std::vector<PersonId> pool;
        for (PersonId id : sortedIds(people_)) {  // id order: a loaded world walks it the same (world.h)
            const auto& q = people_.at(id);
            if (id == hid || !q.active() || !q.civilized() || q.crippled || untouchable(q) || (q.outfit == h.outfit && q.outfit != kNoOutfit)) continue;
            const bool loyal = q.temper == Temper::Loyal && q.metPlayer && q.grudge < 10 && !q.nemesis && knows(q);
            const bool hater = rivals(q, hid) || (q.outfit != kNoOutfit && h.outfit != kNoOutfit && warBetween(q.outfit, h.outfit));
            if (loyal || hater) pool.push_back(id);
        }
        if (Person* q = pickFrom(pool)) duel(*q, h, "rage");
        if (!stillHolder()) return;
    }
    // Worship: the devout and the drifters follow him; men come to his outfit; enough of them and he has a band.
    if (rng_.chance(rd.worshipChance * f * famous)) {
        std::vector<PersonId> pool;
        for (PersonId id : sortedIds(people_)) {  // id order: a loaded world walks it the same (world.h)
            const auto& q = people_.at(id);
            if (id == hid || !q.active() || !q.civilized() || untouchable(q) || q.nemesis || hasId(title_.admirers, id)) continue;
            if (q.tier != Tier::None && q.tier != Tier::Soldier) continue;
            if ((q.traits.piety > 0.5f || q.temper == Temper::Drifter) && knows(q)) pool.push_back(id);
        }
        if (Person* q = pickFrom(pool)) {
            title_.admirers.push_back(q->id);
            if (q->outfit == kNoOutfit && o && !remnantFull(*o)) {
                q->outfit = o->id;
                q->tier = Tier::Soldier;
            }
            if (o) o->men = std::min(o->menCap, o->men + 1);
            q->memories.push_back({ now_, "Follows " + h.displayName(), 1.5f });
            log(EventKind::Title, std::format("{} has taken to following {}, the one who beat the Dragonborn.", q->displayName(), h.displayName()), { q->id, hid }, h.outfit,
                kNoOutfit, q->lastSeenHold, true);
            const auto alive = std::ranges::count_if(title_.admirers, [&](PersonId a) { const Person* p = person(a); return p && p->alive; });
            if (!title_.band && alive >= rd.bandAdmirers) {
                title_.band = true;
                log(EventKind::Title, std::format("{}'s admirers ride with {} now: a band of {} own{}.", h.displayName(), him(h), his(h), o ? " within " + o->name : std::string{}),
                    title_.admirers, h.outfit, kNoOutfit, h.lastSeenHold, true);
            }
        }
    }
    // Glory hunters: the player's own nemeses, the hotheads and the proud, want the title for themselves.
    if (rng_.chance(rd.gloryChance * f * famous)) {
        std::vector<PersonId> pool;
        for (PersonId id : sortedIds(people_)) {  // id order: a loaded world walks it the same (world.h)
            const auto& q = people_.at(id);
            if (id != hid && q.nemesis && q.active() && !q.crippled && !untouchable(q) && (q.temper == Temper::Hothead || q.temper == Temper::Proud)) pool.push_back(id);
        }
        if (Person* q = pickFrom(pool)) {
            const float prize = fameOf(hid);
            Person& holder = h;
            if (duel(*q, holder, "glory") && q->alive) titleWon(*q, prize, &holder);
        }
        if (!stillHolder()) return;
    }
    // Jealous outfits send men after him.
    if (o && rng_.chance(rd.jealousChance * f)) {
        std::vector<OutfitId> pool;
        for (const auto& x : outfits_)
            if (x.present() && x.id != o->id && (relationValue(x.id, o->id) < -20 || (x.kind == o->kind && sharesGround(x, *o, nullptr)))) pool.push_back(x.id);
        if (!pool.empty()) {
            const OutfitId jealous = pool[static_cast<std::size_t>(rng_.range(0, static_cast<int>(pool.size()) - 1))];
            Person* champ = nullptr;
            for (PersonId id : roster(jealous)) {
                Person& q = people_.at(id);
                if (q.tier == Tier::Leader || untouchable(q) || q.crippled) continue;
                if (!champ || q.tier < champ->tier) champ = &q;
            }
            if (champ) duel(*champ, h, "jealous");
        }
        if (!stillHolder()) return;
    }
    // His own leader sees a rival once he is famous enough.
    if (o && fameOf(hid) >= rd.rivalLeaderFame) leaderSeesRival(h, *o, "too many men drink to the one who beat the Dragonborn");
}

// ---- alliances -------------------------------------------------------------------------------------------------------

bool World::mayCourt(const Person& h, const Outfit& his, const Outfit& other) const {
    const ChampionAllianceRules& ar = data_.renown.alliances;
    auto group = [&](const Outfit& x) -> std::string {
        if (auto it = ar.groupOf.find(x.key); it != ar.groupOf.end()) return it->second;
        switch (x.kind) {
        case OutfitKind::Brood:
        case OutfitKind::Horde: return "never";
        case OutfitKind::Cult: return "cult";
        case OutfitKind::Gang: return "outlaw";
        default: return x.provokedOnly ? "lawful" : "outlaw";
        }
    };
    const std::string g = group(his), t = group(other);
    if (g == "never" || t == "never") return false;
    // The Thalmor: only Altmer with Thalmor sympathies, never a Talos worshipper.
    if (other.key == ar.thalmor || his.key == ar.thalmor) {
        if (h.faith == "Talos") return false;
        if (other.key == ar.thalmor) {
            if (h.race != Race::Altmer) return false;
            const bool sympathy = std::ranges::any_of(h.story, [&](const LifeEvent& e) {
                return std::ranges::any_of(ar.thalmorSympathy, [&](const std::string& w) { return e.text.find(w) != std::string::npos; });
            });
            if (!sympathy) return false;
        }
    }
    // Cults: the same or a friendly Prince. An outlaw may take up with the cult of his own faith.
    auto princeOf = [&](const Outfit& x) {
        auto it = ar.princeOf.find(x.key);
        return it != ar.princeOf.end() ? it->second : std::string{};
    };
    if (g == "cult" || t == "cult") {
        if (g == t) {
            const std::string a = princeOf(his), b = princeOf(other);
            if (a.empty() || b.empty()) return false;
            if (a == b) return true;
            return std::ranges::any_of(ar.friendlyPrinces, [&](const auto& p) { return (p.first == a && p.second == b) || (p.first == b && p.second == a); });
        }
        const std::string& notCult = g == "cult" ? t : g;
        if (notCult != "outlaw" && notCult != "shady") return false;
        const std::string prince = princeOf(g == "cult" ? his : other);
        return !prince.empty() && prince == h.faith;
    }
    if (g == "outlaw" || g == "shady") return t == "outlaw" || t == "shady";
    if (g == "imperial") return t == "imperial" || t == "lawful";
    if (g == "stormcloak") return t == "stormcloak" || t == "lawful";
    if (g == "lawful") return t == "lawful" || t == "imperial" || t == "stormcloak";
    return false;
}

void World::courtAlliance(Person& h) {
    const RenownData& rd = data_.renown;
    const ChampionAllianceRules& ar = rd.alliances;
    Outfit* o = outfit(h.outfit);
    if (!o || !o->present()) return;
    const float f = std::clamp(fameOf(h.id) / rd.fameCap, 0.0f, 1.0f);
    const float standing = std::clamp(static_cast<float>(o->men) / static_cast<float>(std::max(1, o->menCap)), 0.1f, 1.0f);
    if (!rng_.chance(ar.chancePerDay * f * (0.5f + standing))) return;
    const float famous = std::clamp((renownFactor() - 1.0f) / std::max(0.01f, rd.renownCap - 1.0f), 0.0f, 1.0f);
    std::vector<OutfitId> pool;
    for (const auto& x : outfits_) {
        if (!x.present() || x.id == o->id || warBetween(o->id, x.id) || relationValue(o->id, x.id) < ar.minRelation) continue;
        if (std::ranges::any_of(alliances_, [&](const Alliance& a) { return (a.of == o->id && a.with == x.id) || (a.of == x.id && a.with == o->id); })) continue;
        if (!mayCourt(h, *o, x)) continue;
        // Within reach: shared ground, or ground where word of him has gone (further the more famous the Dragonborn).
        const bool near = sharesGround(*o, x, nullptr);
        const bool heard = std::ranges::any_of(x.holds, [&](const std::string& hold) { return has(title_.knownIn, hold); });
        if (near || (heard && rng_.chance(0.3f + 0.7f * famous))) pool.push_back(x.id);
    }
    if (pool.empty()) return;
    Outfit& ally = outfits_[pool[static_cast<std::size_t>(rng_.range(0, static_cast<int>(pool.size()) - 1))]];
    Relation& r = relation(o->id, ally.id);
    const float before = r.value;
    r.value = std::min(100.0f, r.value + ar.relationGain);
    const bool truce = before < 0;
    if (truce) r.truceUntil = std::max(r.truceUntil, now_ + static_cast<std::int64_t>(ar.truceDays * kHoursPerDay));
    o->men = std::min(o->menCap, o->men + ar.menGain);
    alliances_.push_back({ o->id, ally.id, h.id, r.value - before, now_, o->leader == h.id });
    alliances_.back().origin = AllianceOrigin::Champion;  // one of the alliances (world_alliances.cpp): strength, intel, aid, breaks
    alliances_.back().feudBelow = std::min(-45.0f, before - 15);
    alliances_.back().strength = allianceTarget(alliances_.back());
    log(EventKind::Alliance,
        std::format("{} of {} won the friendship of {}{}. The name of the one who beat the Dragonborn opens doors.", h.displayName(), o->name, ally.name, truce ? ", and a truce" : ""),
        { h.id }, o->id, ally.id, h.lastSeenHold, true);
    // The cost: the new friend's enemies cool toward his outfit.
    std::vector<std::string> cooled;
    for (auto& e : outfits_) {
        if (!e.present() || e.id == o->id || e.id == ally.id || relationValue(ally.id, e.id) > -40) continue;
        Relation& er = relation(o->id, e.id);
        er.value = std::max(-100.0f, er.value - ar.enemyCool);
        cooled.push_back(e.name);
    }
    if (!cooled.empty()) {
        std::string list;
        for (std::size_t i = 0; i < cooled.size(); ++i) list += (i ? (i + 1 == cooled.size() ? " and " : ", ") : "") + cooled[i];
        log(EventKind::Alliance, std::format("{} took note: friends of {} are no friends of theirs.", list, ally.name), {}, o->id, kNoOutfit, {}, true);
    }
    // Too ambitious: an army, or an outfit far stronger than his own.
    if (ally.kind == OutfitKind::Army || ally.men > o->men * 2) leaderSeesRival(h, *o, std::format("{} deals with {} as if he led", h.displayName(), ally.name));
}

void World::fadeAlliances(PersonId by) {
    for (auto it = alliances_.begin(); it != alliances_.end();) {
        if (it->by != by || it->outfitTied) {
            ++it;
            continue;
        }
        Relation& r = relation(it->of, it->with);
        r.value = std::clamp(r.value - it->delta, -100.0f, 100.0f);
        const Outfit* a = outfit(it->of);
        const Outfit* b = outfit(it->with);
        const Person* p = person(by);
        if (a && b)
            log(EventKind::Alliance, std::format("Without {}, the friendship between {} and {} cools.", p ? p->displayName() : "its champion", a->name, b->name), {}, a->id, b->id, {}, true);
        it = alliances_.erase(it);
    }
}

// ---- the people the Falmer drag below ----------------------------------------------------------------------------------

void World::takeHiveCaptive(const Outfit& brood, const std::string& hold, const std::string& town) {
    const DefeatData& d = data_.defeat;
    if (historyMode_ || !has(d.hiveOutfits, brood.key) || !rng_.chance(d.hiveTakeChance)) return;
    auto rit = d.byOutfit.find(brood.key);
    if (rit == d.byOutfit.end()) return;
    std::string camp, loc;
    if (!pickCamp(brood.id, &rit->second, hold, &camp, &loc)) return;
    if (std::ranges::count_if(hiveCaptives_, [&](const HiveCaptive& h) { return h.location == loc; }) >= 4) return;  // the pens are full
    std::vector<PersonId> pool;
    for (PersonId id : sortedIds(people_)) {  // id order: a loaded world walks it the same (world.h)
        const auto& p = people_.at(id);
        if (p.active() && p.civilized() && !untouchable(p) && !p.nemesis && p.lastSeenHold == hold && p.outfit != brood.id && p.tier != Tier::Leader && p.tier != Tier::Captain)
            pool.push_back(id);
    }
    std::ranges::sort(pool);
    Person* p = nullptr;
    if (!pool.empty() && rng_.chance(0.5f)) p = person(pool[static_cast<std::size_t>(rng_.range(0, static_cast<int>(pool.size()) - 1))]);
    if (!p) {
        static constexpr Race kTown[]{ Race::Nord, Race::Nord, Race::Nord, Race::Imperial, Race::Breton, Race::Redguard, Race::Dunmer, Race::Altmer, Race::Bosmer, Race::Argonian };
        p = &createPerson(kTown[rng_.range(0, 9)], rng_.chance(0.5f), kNoOutfit, Tier::None, hold);
    }
    p->captive = true;
    p->lastSeenHold = hold;
    hiveCaptives_.push_back({ p->id, brood.id, camp, loc, now_ });
    log(EventKind::Battle, std::format("{} of {} was among those dragged below to {}.", p->displayName(), town, camp), { p->id }, brood.id, kNoOutfit, hold);
}

void World::hiveDaily() {
    const std::int64_t limit = std::int64_t{ data_.defeat.hiveCaptiveDays } * kHoursPerDay;
    for (auto it = hiveCaptives_.begin(); it != hiveCaptives_.end();) {
        Person* p = person(it->who);
        if (p && p->alive && now_ - it->since < limit) {
            ++it;
            continue;
        }
        if (p && p->alive) {
            p->captive = false;
            log(EventKind::Death, std::format("{} never came back from {}.", p->displayName(), it->hive), { p->id }, it->captor, kNoOutfit, p->lastSeenHold);
            recordDeath(p->id, false, p->lastSeenHold);
        }
        it = hiveCaptives_.erase(it);
    }
}

std::vector<PersonId> World::freeCaptivesAt(const std::string& location, bool withPlayer) {
    std::vector<PersonId> freed;
    std::string hive;
    OutfitId captor = kNoOutfit;
    for (auto it = hiveCaptives_.begin(); it != hiveCaptives_.end();) {
        if (it->location != location) {
            ++it;
            continue;
        }
        hive = it->hive;
        captor = it->captor;
        if (Person* p = person(it->who); p && p->alive) {
            p->captive = false;
            p->metPlayer = true;
            p->grudge = std::max(0.0f, p->grudge + rules::kHiveFreedGrudge);
            p->memories.push_back({ now_, "The player freed me from " + it->hive, 3.0f });
            updateHate(*p);
            freed.push_back(p->id);
            if (renownHooks_.rescued) renownHooks_.rescued(p->id);
        }
        it = hiveCaptives_.erase(it);
    }
    if (!freed.empty()) {
        AlignContext ac;  // reputation: they tell everyone who got them out
        ac.witnesses = static_cast<int>(freed.size());
        ac.scale = static_cast<float>(std::min<std::size_t>(freed.size(), 4));
        alignmentDeed("freed_captives", ac);
    }
    if (!freed.empty())
        log(EventKind::PlayerDeed,
            withPlayer ? std::format("{} got out of {} with you.", names(*this, freed), hive) : std::format("You found {} alive in {} and set them free.", names(*this, freed), hive),
            freed, captor, kNoOutfit, {}, true);
    return freed;
}

// ---- persistence: inside the "defeat" block ----------------------------------------------------------------------------

void World::titleToJson(json& block) const {
    block["renown"] = { { "dragonborn", playerRenown_.dragonborn }, { "greybeards", playerRenown_.greybeards }, { "stats", playerRenown_.stats }, { "quests", playerRenown_.questsDone }, { "standing", standingFor_ },
                         { "gates", playerRenown_.openGates } };
    json fame = json::array();
    for (const auto& [id, f] : fame_) fame.push_back({ id, f });
    block["fame"] = fame;
    const TitleState& t = title_;
    block["title"] = { { "holder", t.holder }, { "epithet", t.epithet }, { "former", t.formerEpithet }, { "since", t.since }, { "lastDeed", t.lastDeed },
                       { "passes", t.passes }, { "knownIn", t.knownIn }, { "admirers", t.admirers }, { "band", t.band }, { "leaderRival", t.leaderRival } };
    // The champion's alliances are saved with the rest (root "alliances", world_alliances.cpp).
    json hive = json::array();
    for (const auto& h : hiveCaptives_) {
        const Outfit* c = outfit(h.captor);
        hive.push_back({ { "who", h.who }, { "captor", c ? c->key : std::string{} }, { "hive", h.hive }, { "location", h.location }, { "since", h.since } });
    }
    block["hive"] = hive;
}

void World::titleFromJson(const json& j, const std::vector<OutfitId>& remap) {
    (void)remap;  // alliances and captives name outfits by key
    if (auto r = j.find("renown"); r != j.end() && r->is_object()) {
        playerRenown_.dragonborn = r->value("dragonborn", false);
        playerRenown_.greybeards = r->value("greybeards", false);
        playerRenown_.stats = r->value("stats", std::map<std::string, int>{});
        playerRenown_.questsDone = r->value("quests", std::vector<std::string>{});
        standingFor_ = r->value("standing", std::vector<std::string>{});
        playerRenown_.openGates = r->value("gates", std::vector<std::string>{});
    }
    for (const auto& f : j.value("fame", json::array())) fame_[f[0].get<PersonId>()] = f[1].get<float>();
    if (auto t = j.find("title"); t != j.end() && t->is_object()) {
        title_.holder = t->value("holder", kNoPerson);
        title_.epithet = t->value("epithet", "");
        title_.formerEpithet = t->value("former", "");
        title_.since = t->value("since", std::int64_t{ 0 });
        title_.lastDeed = t->value("lastDeed", std::int64_t{ 0 });
        title_.passes = t->value("passes", 0);
        title_.knownIn = t->value("knownIn", std::vector<std::string>{});
        title_.admirers = t->value("admirers", std::vector<PersonId>{});
        title_.band = t->value("band", false);
        title_.leaderRival = t->value("leaderRival", false);
        if (!person(title_.holder)) title_.holder = kNoPerson;
    }
    for (const auto& a : j.value("alliances", json::array())) {  // a save from before the champion's alliances joined the rest
        const Outfit* x = outfitByKey(a.value("of", ""));
        const Outfit* y = outfitByKey(a.value("with", ""));
        if (!x || !y || allied(x->id, y->id)) continue;
        alliances_.push_back({ x->id, y->id, a.value("by", kNoPerson), a.value("delta", 0.0f), a.value("since", std::int64_t{ 0 }), a.value("tied", false) });
        alliances_.back().origin = AllianceOrigin::Champion;
        alliances_.back().strength = allianceTarget(alliances_.back());
    }
    for (const auto& h : j.value("hive", json::array())) {
        Person* p = person(h.value("who", kNoPerson));
        if (!p) continue;
        const Outfit* c = outfitByKey(h.value("captor", ""));
        p->captive = true;
        hiveCaptives_.push_back({ p->id, c ? c->id : kNoOutfit, h.value("hive", ""), h.value("location", ""), h.value("since", std::int64_t{ 0 }) });
    }
}

}  // namespace gb
