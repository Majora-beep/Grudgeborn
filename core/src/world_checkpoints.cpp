// World: checkpoints and roadblocks. An outfit at war (only those data/checkpoints.json names: the holds, the armies, the
// Thalmor in Haafingar, the Forsworn in the Reach, strongholds on their approaches) posts men on the roads around its
// ground: nothing in the war's first days or while it runs cool, a post at the gate as it heats up, then the roads into
// the hold, then its junctions and bridges. Lifted as the war cools or ends, abandoned for want of men or ground, overrun
// by the enemy. Off-screen they slow and seize caravans, delay couriers and travellers, catch the enemy's men and hurt
// the smugglers; the enemy plans raids on them. In game the plugin stands real soldiers there (plugin/src/checkpoints.cpp).
#include "gb/calendar.h"
#include "gb/world.h"
#include "rules_checkpoints.h"

#include <algorithm>
#include <format>
#include <functional>
#include <nlohmann/json.hpp>

namespace gb {

namespace R = rules::checkpoints;
using json = nlohmann::json;

namespace {

int postsFor(float sev) {
    int level = 0;
    for (float l : R::kLevels)
        if (sev >= l) ++level;
    return R::kPostsAt[level];
}

// Lower is more important: the gate (or a stronghold's approach) first, then the roads into the hold, the towns,
// the junctions, the bridges.
float siteRank(const CheckpointSite& s) {
    float r = s.kind == "gate" || s.kind == "approach" ? 0.0f : s.kind == "town" ? 2.0f : s.kind == "junction" ? 2.5f : 3.0f;
    if (s.kind != "gate" && s.kind != "approach" && s.border <= 4) r -= 1.2f - static_cast<float>(s.border) * 0.1f;  // a road into the hold
    if (!s.roads.empty()) r -= 0.2f;
    return r;
}

bool has(const std::vector<std::string>& v, std::string_view x) { return std::ranges::find(v, x) != v.end(); }

// FNV-1a: the same on every machine (a hold's name in saved caravan keys).
std::uint32_t fnv(std::string_view s) {
    std::uint32_t h = 2166136261u;
    for (unsigned char c : s) h = (h ^ c) * 16777619u;
    return h;
}

const Outfit* outfitByKeyConst(const World& w, std::string_view key) {
    for (const auto& o : w.outfits())
        if (o.key == key) return &o;
    return nullptr;
}

}  // namespace

// ---- lookups --------------------------------------------------------------------------------------------------------

const CheckpointRule* World::checkpointRule(OutfitId o) const {
    if (o >= outfits_.size()) return nullptr;
    auto it = data_.checkpoints.rules.find(outfits_[o].key);
    return it == data_.checkpoints.rules.end() ? nullptr : &it->second;
}

const CheckpointPost* World::post(std::uint32_t id) const {
    for (const auto& p : posts_)
        if (p.id == id) return &p;
    return nullptr;
}

std::vector<const CheckpointPost*> World::postsIn(const std::string& hold) const {
    std::vector<const CheckpointPost*> out;
    for (const auto& p : posts_)
        if (p.manned() && p.hold == hold) out.push_back(&p);
    return out;
}

float World::severity(OutfitId o, const std::string& hold) const {
    for (const auto& s : severity_)
        if (s.outfit == o && s.hold == hold) return s.value;
    return 0;
}

float World::computeSeverity(const Outfit& o, const std::string& hold, WarId* driver, const std::vector<std::pair<OutfitId, std::string>>& nemeses) const {
    float best = 0;
    for (const auto& w : wars_) {
        if (!w.running() || (w.attacker != o.id && w.defender != o.id)) continue;
        const float days = static_cast<float>(now_ - w.started) / static_cast<float>(kHoursPerDay);
        if (days < static_cast<float>(R::kQuietDays)) continue;
        const Outfit& enemy = outfits_[w.attacker == o.id ? w.defender : w.attacker];
        if (!enemy.present()) continue;
        const bool contested = hold == w.hold;
        const float weight = contested ? R::kContestedWeight : has(enemy.holds, hold) ? R::kEnemyGroundWeight : R::kHomeWeight;
        float v = w.heat * weight;
        if (auto it = warWatch_.find(w.id); it != warWatch_.end())
            v += std::min(R::kBattleCap, it->second.second * R::kBattleWeight) * (contested ? 1.0f : 0.5f);
        v += std::min(R::kDeadCap, static_cast<float>(w.attacker == o.id ? w.deadAttacker : w.deadDefender) * R::kDeadWeight);
        if (std::ranges::any_of(camps_, [&](const Camp& c) { return c.holder == enemy.id && c.hold == hold; })) v += R::kEnemyCampThreat;
        if (std::ranges::find(nemeses, std::pair<OutfitId, std::string>{ enemy.id, hold }) != nemeses.end()) v += R::kNemesisThreat;
        v *= std::clamp((days - static_cast<float>(R::kQuietDays) + 1.0f) / static_cast<float>(R::kRampDays), 0.0f, 1.0f);
        if (v > best) {
            best = v;
            if (driver) *driver = w.id;
        }
    }
    return std::clamp(best, 0.0f, 100.0f);
}

float World::checkpointDelay(OutfitId traveller, const std::string& hold, bool* stopped) const {
    float delay = 0;
    bool enemy = false;
    for (const auto& p : posts_) {
        if (!p.manned() || p.hold != hold) continue;
        if (traveller != kNoOutfit && traveller != p.outfit && std::ranges::any_of(wars_, [&](const War& w) {
                return w.running() && ((w.attacker == traveller && w.defender == p.outfit) || (w.defender == traveller && w.attacker == p.outfit));
            })) {
            enemy = true;
            delay += R::kEnemyDelay;
        } else if (traveller != p.outfit) {
            delay += R::kDelayPerPost;
        }
    }
    if (stopped) *stopped = enemy;
    return enemy ? delay : std::min(delay, R::kDelayCap);
}

// ---- the daily round ------------------------------------------------------------------------------------------------

void World::checkpointsGenesis() {
    cpRng_ = Rng(seed_ ^ 0x63686B70ULL, 0x5851F42D4C957F2DULL);
    checkpointsDaily();
}

void World::endPost(CheckpointPost& p, PostState how, const std::string& why) {
    if (!p.manned()) return;
    p.state = how;
    p.ended = now_;
    if (p.raid) callOffPlanned(p.raid, "The roadblock was gone before they came.");
    p.raid = 0;
    const Outfit& o = outfits_[p.outfit];
    const CheckpointSite* s = data_.checkpoints.site(p.site);
    const std::string where = s ? s->name : p.site;
    switch (how) {
    case PostState::Lifted: log(EventKind::Checkpoint, std::format("{} lifted their roadblock at {}{}.", o.name, where, why), p.garrison, o.id, kNoOutfit, p.hold); break;
    case PostState::Abandoned: log(EventKind::Checkpoint, std::format("{} left their post at {}: {}.", o.name, where, why), p.garrison, o.id, kNoOutfit, p.hold); break;
    default: break;  // overrun: the caller tells it
    }
}

void World::checkpointsDaily() {
    if (!data_.checkpoints.loaded || historyMode_) return;
    // Battles since yesterday (recent battles fade), per running war.
    for (const auto& w : wars_) {
        if (!w.running()) continue;
        auto& [seen, recent] = warWatch_[w.id];
        recent = recent * R::kBattleDecay + static_cast<float>(std::max(0, w.battles - seen));
        seen = w.battles;
    }
    std::erase_if(warWatch_, [&](const auto& kv) { return std::ranges::none_of(wars_, [&](const War& w) { return w.id == kv.first && w.running(); }); });

    std::vector<std::pair<OutfitId, std::string>> nemeses;
    for (const auto& [id, p] : people_)
        if (p.nemesis && p.active() && p.outfit != kNoOutfit && !p.lastSeenHold.empty()) nemeses.emplace_back(p.outfit, p.lastSeenHold);

    severity_.clear();
    std::vector<PersonId> standing;  // named men already at a post
    for (const auto& p : posts_)
        if (p.manned()) standing.insert(standing.end(), p.garrison.begin(), p.garrison.end());

    for (auto& o : outfits_) {
        const CheckpointRule* rule = checkpointRule(o.id);
        if (!rule) continue;
        auto mine = [&](const std::string& hold) {
            std::vector<CheckpointPost*> v;
            for (auto& p : posts_)
                if (p.manned() && p.outfit == o.id && (hold.empty() || p.hold == hold)) v.push_back(&p);
            std::ranges::sort(v, [&](const CheckpointPost* a, const CheckpointPost* b) {  // least important last
                const auto* sa = data_.checkpoints.site(a->site);
                const auto* sb = data_.checkpoints.site(b->site);
                return (sa ? siteRank(*sa) : 9.0f) < (sb ? siteRank(*sb) : 9.0f);
            });
            return v;
        };
        // Gone, gone to ground, or switched off: everything comes down.
        if (!o.present() || o.lastStand() || !settings_.checkpointsEnabled) {
            for (auto* p : mine({})) endPost(*p, PostState::Abandoned, settings_.checkpointsEnabled ? std::string("their men are needed elsewhere") : "orders");
            continue;
        }
        // Ground lost: posts in holds no longer theirs are abandoned.
        // Ground lost: posts in holds no longer theirs fall to the enemy who took it, or are left.
        for (auto* p : mine({})) {
            if (has(o.holds, p->hold)) continue;
            OutfitId taker = kNoOutfit;
            for (const auto& w : wars_)
                if (w.running() && (w.attacker == o.id || w.defender == o.id)) {
                    const OutfitId e = w.attacker == o.id ? w.defender : w.attacker;
                    if (outfits_[e].present() && has(outfits_[e].holds, p->hold)) taker = e;
                }
            if (taker == kNoOutfit) {
                endPost(*p, PostState::Abandoned, std::format("they no longer hold {}", p->hold));
                continue;
            }
            const CheckpointSite* s = data_.checkpoints.site(p->site);
            const std::vector<PersonId> men = p->garrison;
            endPost(*p, PostState::Overrun, {});
            log(EventKind::Checkpoint, std::format("{} overran {}'s roadblock at {} as {} fell to them.", outfits_[taker].name, o.name, s ? s->name : p->site, p->hold),
                men, taker, o.id, p->hold);
        }

        std::vector<std::string> turf;
        for (const auto& h : o.holds)
            if (rule->holds.empty() || has(rule->holds, h)) turf.push_back(h);
        std::vector<std::string> ownCamps;
        for (const auto& c : camps_)
            if (c.holder == o.id) ownCamps.push_back(c.name);

        int added = 0, lifted = 0;
        std::vector<std::pair<float, std::string>> bySeverity;
        for (const auto& h : turf) {
            WarId driver = 0;
            const float sev = computeSeverity(o, h, &driver, nemeses);
            severity_.push_back({ o.id, h, sev, driver, postsFor(sev) });
            bySeverity.emplace_back(sev, h);
        }
        std::ranges::sort(bySeverity, std::greater<>{});
        const int capacity = static_cast<int>(static_cast<float>(o.men) * (1.0f - R::kReserve));
        auto committed = [&] {
            int n = 0;
            for (auto* p : mine({})) n += p->men;
            return n;
        };
        for (const auto& [sev, hold] : bySeverity) {
            auto here = mine(hold);
            const int want = postsFor(sev), keep = postsFor(sev + R::kHysteresis);
            if (static_cast<int>(here.size()) > keep) {
                for (int i = static_cast<int>(here.size()) - 1; i >= keep && lifted < R::kMaxLiftPerDay; --i, ++lifted)
                    endPost(*here[static_cast<std::size_t>(i)], PostState::Lifted, sev <= 0 ? std::string{} : ": the fighting has eased");
                continue;
            }
            if (static_cast<int>(here.size()) >= want) continue;
            // Candidate sites: on this ground, free, and (strongholds) near their own camps.
            std::vector<const CheckpointSite*> sites;
            for (const auto& s : data_.checkpoints.sites) {
                if (s.hold != hold) continue;
                if (rule->nearCamps ? std::ranges::none_of(s.camps, [&](const std::string& c) { return has(ownCamps, c); }) : s.kind == "approach") continue;
                // City gates and town streets are kept by armies (the holds' guards, the Legion, the Sons), never by a clan in the hills.
                if ((s.kind == "gate" || s.kind == "town") && o.kind != OutfitKind::Army) continue;
                if (std::ranges::any_of(posts_, [&](const CheckpointPost& p) { return p.manned() && p.site == s.key; })) continue;
                sites.push_back(&s);
            }
            std::ranges::stable_sort(sites, [](const CheckpointSite* a, const CheckpointSite* b) { return siteRank(*a) < siteRank(*b); });
            WarId driver = 0;
            for (const auto& s : severity_)
                if (s.outfit == o.id && s.hold == hold) driver = s.war;
            for (const CheckpointSite* s : sites) {
                if (static_cast<int>(mine(hold).size()) >= want || added >= R::kMaxNewPerDay) break;
                const int men = s->kind == "gate" ? R::kMenPerGate : R::kMenPerPost;
                if (committed() + men > capacity) break;
                CheckpointPost p;
                p.id = nextPostId_++;
                p.outfit = o.id;
                p.war = driver;
                p.site = s->key;
                p.hold = hold;
                p.men = men;
                p.since = now_;
                p.strictness = std::clamp(rule->strictness * settings_.checkpointStrictness + sev / 400.0f, 0.0f, 1.0f);
                for (PersonId id : roster(o.id)) {
                    const Person& m = people_.at(id);
                    if (static_cast<int>(p.garrison.size()) >= R::kGarrisonNamed) break;
                    if ((m.tier != Tier::Lieutenant && m.tier != Tier::Soldier) || untouchable(m) || m.crippled || std::ranges::find(standing, id) != standing.end()) continue;
                    if (m.tier == Tier::Lieutenant && std::ranges::any_of(p.garrison, [&](PersonId g) { return people_.at(g).tier == Tier::Lieutenant; })) continue;
                    p.garrison.push_back(id);
                    standing.push_back(id);
                }
                log(EventKind::Checkpoint,
                    std::format("{} {} at {} in {}{}.", o.name, s->kind == "gate" ? "put a guard post" : "set up a roadblock", s->name, hold,
                                s->kind == "gate" ? ", stopping all who come and go" : s->kind == "bridge" ? ", searching all who cross" : ""),
                    p.garrison, o.id, kNoOutfit, hold);
                posts_.push_back(std::move(p));
                ++added;
            }
        }
        // Too few men for what they hold: the least important posts are left.
        for (auto all = mine({}); committed() > capacity && !all.empty(); all.pop_back())
            endPost(*all.back(), PostState::Abandoned, "too few men to hold it");
    }

    // Each manned post: enemies caught on the road, smugglers squeezed, raids planned.
    std::map<std::string, int> postsInHold;
    for (auto& p : posts_) {
        if (!p.manned()) continue;
        ++postsInHold[p.hold];
        Outfit& o = outfits_[p.outfit];
        const CheckpointSite* s = data_.checkpoints.site(p.site);
        const std::string where = s ? s->name : p.site;
        const War* war = nullptr;
        for (const auto& w : wars_)
            if (w.id == p.war && w.running()) war = &w;
        if (!war) continue;
        const OutfitId enemyId = war->attacker == o.id ? war->defender : war->attacker;
        Outfit& enemy = outfits_[enemyId];
        // A scout, a messenger, a soldier of the enemy's on this road: taken.
        if (cpRng_.chance(R::kCatchPerDay * p.strictness)) {
            std::vector<PersonId> about;
            for (PersonId id : roster(enemyId)) {
                const Person& m = people_.at(id);
                if (m.lastSeenHold == p.hold && !untouchable(m) && !shieldedFromSim(m) && m.tier != Tier::Leader) about.push_back(id);
            }
            if (!about.empty()) {
                Person& caught = people_.at(about[static_cast<std::size_t>(cpRng_.range(0, static_cast<int>(about.size()) - 1))]);
                caught.jailed = true;
                ++p.caught;
                caught.story.push_back({ dateOf(now_).year, std::format("Taken at {}'s roadblock at {} while the war was on.", o.name, where) });
                log(EventKind::Checkpoint, std::format("{}'s men at {} caught {} of {} on the road and took {} in chains.", o.name, where, caught.displayName(), enemy.name,
                                                       caught.female ? "her" : "him"),
                    { caught.id }, o.id, enemyId, p.hold);
            }
        }
        // The enemy plans to fall on it.
        if (p.raid == 0 && enemy.present() && strength(enemy) >= 8 && cpRng_.chance(R::kRaidChance + severity(o.id, p.hold) / 1000.0f)) {
            PlannedEvent e;
            e.kind = "checkpoint_raid";
            e.outfit = enemyId;
            e.against = o.id;
            e.unnamed = cpRng_.range(3, 8);
            for (PersonId id : roster(enemyId)) {
                const Person& m = people_.at(id);
                if (e.actors.size() >= 2) break;
                if ((m.tier == Tier::Lieutenant || m.tier == Tier::Soldier) && !untouchable(m) && !m.crippled) e.actors.push_back(id);
            }
            e.spot.kind = SpotKind::Road;
            e.spot.name = where;
            e.spot.hold = p.hold;
            e.from = now_ + cpRng_.range(R::kRaidLeadMinHours, R::kRaidLeadMaxHours);
            e.until = e.from + R::kRaidWindowHours;
            e.verb = std::format("fall on {}'s roadblock at {}", o.name, where);
            e.targetWho = std::format("{}'s roadblock", o.name);
            p.raid = planEvent(std::move(e)).id;
        }
    }
    // Smugglers lose trade on the watched roads; folk grumble now and then.
    for (const auto& [hold, n] : postsInHold) {
        for (auto& o : outfits_) {
            if (!o.present() || (o.kind != OutfitKind::Covert && o.kind != OutfitKind::Gang) || !has(o.holds, hold) || lawful(o) || checkpointRule(o.id)) continue;
            if (std::ranges::any_of(posts_, [&](const CheckpointPost& p) { return p.manned() && p.hold == hold && p.outfit == o.id; })) continue;
            o.money = std::max(0, o.money - R::kSmugglerLoss * n);
            if (cpRng_.chance(0.05f))
                log(EventKind::Checkpoint, std::format("The roadblocks in {} are hard on {}: their goods sit unsold and their runners go the long way round.", hold, o.name), {},
                    o.id, kNoOutfit, hold);
        }
    }
    // Keep the record short: every manned post and the last 40 ended.
    int ended = 0;
    for (auto it = posts_.rbegin(); it != posts_.rend(); ++it) ended += !it->manned();
    while (ended > 40) {
        auto it = std::ranges::find_if(posts_, [](const CheckpointPost& p) { return !p.manned(); });
        posts_.erase(it);
        --ended;
    }
}

// ---- hour by hour ---------------------------------------------------------------------------------------------------

void World::checkpointsHourly() {
    if (!data_.checkpoints.loaded) return;

    // Caravans through a hold with posts: each meets each post once.
    for (auto& k : caravans_) {
        if (k.state != Caravan::State::Underway || k.encountered || now_ < k.departs) continue;
        for (auto& p : posts_) {
            if (!p.manned() || (p.hold != k.fromHold && p.hold != k.toHold) || p.outfit == k.outfit) continue;
            const std::uint64_t key = (static_cast<std::uint64_t>(k.id) << 32) | p.id;
            if (std::ranges::find(caravanChecked_, key) != caravanChecked_.end()) continue;
            caravanChecked_.push_back(key);
            Outfit& owner = outfits_[p.outfit];
            Outfit& co = outfits_[k.outfit];
            const CheckpointRule* rule = checkpointRule(p.outfit);
            const CheckpointSite* s = data_.checkpoints.site(p.site);
            const std::string where = s ? s->name : p.site;
            ++p.stopped;
            const bool enemy = warBetween(k.outfit, p.outfit) != nullptr || (lawful(owner) && outlaw(k.outfit));
            if (enemy && cpRng_.chance(R::kSeizeBase + p.strictness * R::kSeizeStrict)) {
                k.state = Caravan::State::Raided;
                owner.money += k.coin + k.cargo * 4;
                ++p.seized;
                Relation& r = relation(owner.id, co.id);
                r.value -= 4;
                r.grievance += 3;
                log(EventKind::Checkpoint, std::format("{}'s men at {} seized a supply caravan of {} bound for {}.", owner.name, where, co.name, k.to), k.guards, owner.id, co.id,
                    p.hold);
                break;
            }
            // Questioned, searched, tolled: it goes on, late (an enemy one that got away, the long way round).
            // Not the enemy's: waved on with a word, an hour lost at most in each hold however many posts it passes, and a
            // toll only once a hold, on a strict road. (Key: the caravan, high bit set, the hold's name hashed.)
            const std::uint64_t holdKey = (static_cast<std::uint64_t>(k.id) << 32) | 0x80000000u | (fnv(p.hold) & 0x7FFFFFFFu);
            const bool firstInHold = enemy || std::ranges::find(caravanChecked_, holdKey) == caravanChecked_.end();
            if (!enemy && firstInHold) caravanChecked_.push_back(holdKey);
            if (!firstInHold) continue;
            k.arrives += enemy ? cpRng_.range(3, 6) : cpRng_.range(0, 1);
            const int toll = rule && (enemy || p.strictness >= 0.7f) ? std::min(rule->toll, co.money) : 0;
            co.money -= toll;
            owner.money += toll;
            p.tolls += toll;
        }
    }
    std::erase_if(caravanChecked_, [&](std::uint64_t key) {
        const auto id = static_cast<std::uint32_t>(key >> 32);
        return std::ranges::none_of(caravans_, [&](const Caravan& k) { return k.id == id && k.state == Caravan::State::Underway; });
    });
}

// A raid on a post, settled by the planned-event model (world_planned.cpp): report is nullptr when its window passed with
// the player elsewhere (strength decides it), else the game played it at the post and says whether the raiders took it.
void World::resolveCheckpointRaid(PlannedEvent& e, const PlannedReport* report) {
    CheckpointPost* p = nullptr;
    for (auto& q : posts_)
        if (q.raid == e.id && q.manned()) p = &q;
    if (!p || e.outfit >= outfits_.size()) {
        e.state = PlannedState::Void;
        e.outcome = "The roadblock was gone before they came.";
        return;
    }
    Outfit& o = outfits_[p->outfit];
    Outfit& enemy = outfits_[e.outfit];
    const CheckpointSite* s = data_.checkpoints.site(p->site);
    const std::string where = s ? s->name : p->site;
    bool held;
    if (report) {
        held = !report->completed;
    } else {
        std::size_t leaders = 0;
        for (PersonId id : e.actors)
            if (const Person* m = person(id); m && m->active()) ++leaders;
        const float attack = (static_cast<float>(e.unnamed) + static_cast<float>(leaders) * 2.5f) * cpRng_.range(0.7f, 1.3f);
        const float defence = (static_cast<float>(p->men) + static_cast<float>(postGarrison(p->id).size()) * 2.5f) * R::kBarricade * cpRng_.range(0.7f, 1.3f);
        held = defence >= attack || !enemy.present();
    }
    p->raid = 0;
    Relation& r = relation(o.id, enemy.id);
    r.value -= 3;
    r.grievance += 2;
    const bool live = report != nullptr;
    if (held) {
        std::vector<PersonId> fallen;
        if (enemy.present() && !live) killMembers(enemy.id, cpRng_.range(1, 3), nullptr, &fallen);
        e.state = PlannedState::Foiled;
        e.foiledByPlayer = report && report->byPlayer;
        e.result |= RCaught;
        e.outcome = std::format("{} fell on {}'s roadblock at {} and were driven off.", enemy.name, o.name, where);
        log(EventKind::Checkpoint, e.outcome, fallen, enemy.id, o.id, p->hold, live);
        return;
    }
    std::vector<PersonId> fallen;
    if (!live) killMembers(o.id, cpRng_.range(1, std::max(1, p->men / 2 + 1)), nullptr, &fallen);
    endPost(*p, PostState::Overrun, {});
    e.state = PlannedState::Done;
    e.outcome = std::format("{} overran {}'s roadblock at {} and burned the barricade.", enemy.name, o.name, where);
    log(EventKind::Checkpoint, e.outcome, fallen, enemy.id, o.id, p->hold, live);
    Evidence ev;
    ev.event = e.id;
    ev.kind = EvidenceKind::Scorch;
    ev.spot = e.spot;
    ev.text = std::format("At {} the barricade is burned black and {}'s men lie where they fell.", where, o.name);
    leaveEvidence(std::move(ev));
}

void World::checkpointsRegister() {
    PlannedHandler h;
    h.resolve = [this](PlannedEvent& e, const PlannedReport* report) { resolveCheckpointRaid(e, report); };
    // Still on: the post stands and the raiders are still about.
    h.still = [this](const PlannedEvent& e) {
        const Outfit* by = outfit(e.outfit);
        return by && by->present() && std::ranges::any_of(posts_, [&](const CheckpointPost& p) { return p.raid == e.id && p.manned(); });
    };
    // A Road spot is the whole hold: pollPlanned never stages it. The checkpoint plugin plays it at the post itself
    // (CheckpointView::raidLive, CheckpointEvent RaidLive / RaidEnded).
    h.stageable = [](const PlannedEvent&) { return false; };
    h.hint = [this](const PlannedEvent& e) {
        const Outfit* by = outfit(e.outfit);
        return by ? std::format("They say {} are gathering in the hills to {}.", by->name, e.verb) : std::string{};
    };
    addPlannedHandler("checkpoint_raid", std::move(h));
}

void World::checkpointsAfterBattle(const War& w, bool attackerWins) {
    if (!data_.checkpoints.loaded) return;
    const OutfitId loser = attackerWins ? w.defender : w.attacker, winner = attackerWins ? w.attacker : w.defender;
    for (auto& p : posts_) {
        if (!p.manned() || p.outfit != loser || p.hold != w.hold || !cpRng_.chance(R::kOverrunAfterBattle)) continue;
        std::vector<PersonId> fallen;
        killMembers(loser, cpRng_.range(1, std::max(1, p.men / 2)), nullptr, &fallen);
        endPost(p, PostState::Overrun, {});
        const CheckpointSite* s = data_.checkpoints.site(p.site);
        log(EventKind::Checkpoint, std::format("After the fighting, {} overran {}'s roadblock at {}.", outfits_[winner].name, outfits_[loser].name, s ? s->name : p.site),
            fallen, winner, loser, p.hold);
    }
}

// ---- the player at a post -------------------------------------------------------------------------------------------

CheckpointOffer World::checkpointStop(std::uint32_t id, const CheckpointFacts& f) {
    CheckpointOffer offer;
    offer.post = id;
    CheckpointPost* p = nullptr;
    for (auto& q : posts_)
        if (q.id == id && q.manned()) p = &q;
    const CheckpointRule* rule = p ? checkpointRule(p->outfit) : nullptr;
    if (!p || !rule) {
        offer.options = { CheckpointOption::Pass };
        return offer;
    }
    ++p->stopped;
    const Outfit& o = outfits_[p->outfit];
    auto atWarWith = [&](std::string_view key) {
        for (const auto& w : wars_) {
            if (!w.running() || (w.attacker != o.id && w.defender != o.id)) continue;
            if (outfits_[w.attacker == o.id ? w.defender : w.attacker].key == key) return true;
        }
        return false;
    };
    const bool enemyMember = std::ranges::any_of(f.member, atWarWith);
    const bool enemyColours = !f.wearing.empty() && atWarWith(f.wearing);
    const bool disguise = f.wearing == o.key && o.playerHeat < R::kKnownFace;
    bool friendly = has(f.member, o.key) || o.regard >= R::kFriendRegard || perks(o.id).guardsLookAway || (rule->law && f.thane);
    for (const auto& m : f.member)
        if (const Outfit* mo = outfitByKey(m); mo && mo->id != o.id && relationValue(mo->id, o.id) >= R::kFriendRelation) friendly = true;
    const bool noBribe = p->strictness >= R::kNoBribe;
    const int bribe = 30 + static_cast<int>(p->strictness * 150.0f) + rule->toll * 2;
    offer.toll = rule->toll;
    offer.bribe = noBribe ? 0 : bribe;
    offer.persuade = 15 + static_cast<int>(p->strictness * 60.0f);
    std::string halt = rule->halt.empty() ? std::string("Halt.") : rule->halt;

    // Who he is to them decides it. The enemy (its men, or anyone in its colours) and those the outfit already hates are
    // fought; the wanted are arrested by the hold's own guard; everyone else is no business of theirs, waved through but
    // for the odd stop, likelier the worse they think of him and the more he looks like he carries what they look for.
    const bool hated = o.playerHeat >= R::kHostileHeat || o.regard <= R::kHostileRegard;
    if (!disguise && (hated || enemyMember || enemyColours)) {
        offer.demand = CheckpointDemand::Attack;
        offer.line = enemyColours ? "Those are the enemy's colours! At them!" : enemyMember ? "One of theirs! At them!" : "It's you. Take them!";
        offer.options = { CheckpointOption::Refuse, CheckpointOption::TurnBack };
    } else if (rule->law && f.bounty > 0 && rule->seeksAny("wanted") && !disguise && !friendly) {
        offer.demand = CheckpointDemand::Arrest;
        offer.bounty = f.bounty;
        offer.line = std::format("{} Wait, I know you. You've a bounty of {} on your head in this hold.", halt, f.bounty);
        if (f.gold >= f.bounty) offer.options.push_back(CheckpointOption::PayBounty);
        if (!noBribe && f.bounty <= 500) {
            offer.bribe = f.bounty / 2 + bribe;
            if (f.gold >= offer.bribe) offer.options.push_back(CheckpointOption::Bribe);
        }
        offer.options.insert(offer.options.end(), { CheckpointOption::Jail, CheckpointOption::Refuse });
    } else if (friendly || disguise) {
        offer.demand = CheckpointDemand::Wave;
        offer.line = disguise ? "Carry on, soldier." : f.thane && rule->law ? "My Thane. Go on through." : "You're known here. Go on through.";
        offer.options = { CheckpointOption::Pass };
    } else {
        const bool carrying = (rule->seeksAny("skooma") && f.skooma) || (rule->seeksAny("stolen") && f.stolen > 0) || (rule->seeksAny("talos") && f.talos);
        const float suspicion = std::clamp(std::max(0.0f, -o.regard) / 100.0f + o.playerHeat / 100.0f, 0.0f, 1.0f);
        const float stopOdds = std::clamp(R::kStopBase * p->strictness + suspicion * R::kStopSuspicion + (carrying ? R::kSearchContrabandNerves * p->strictness : 0.0f),
                                          0.0f, 0.9f);
        const bool seeksGoods = rule->seeksAny("skooma") || rule->seeksAny("stolen") || rule->seeksAny("talos");
        if (!cpRng_.chance(stopOdds)) {
            offer.demand = CheckpointDemand::Wave;
            offer.line = "Move along.";
            offer.options = { CheckpointOption::Pass };
        } else if (seeksGoods && (carrying || rule->toll <= 0 || cpRng_.chance(0.5f))) {
            offer.demand = CheckpointDemand::Search;
            offer.line = std::format("{} Open your pack. We're searching everyone on this road.", halt);
            offer.options.push_back(CheckpointOption::Submit);
        } else if (rule->toll > 0) {
            offer.demand = CheckpointDemand::Toll;
            offer.line = std::format("{} {} septims to pass. There's a war on.", halt, rule->toll);
            if (f.gold >= rule->toll) offer.options.push_back(CheckpointOption::Pay);
        } else {
            offer.demand = CheckpointDemand::Wave;
            offer.line = std::format("{} ...Fine. On your way, and keep off the roads after dark.", halt);
            offer.options = { CheckpointOption::Pass };
        }
        if (offer.demand != CheckpointDemand::Wave) {
            if (!noBribe && f.gold >= bribe) offer.options.push_back(CheckpointOption::Bribe);
            offer.options.insert(offer.options.end(), { CheckpointOption::Persuade, CheckpointOption::TurnBack, CheckpointOption::Refuse });
        }
    }
    offers_[id] = offer;
    return offer;
}

CheckpointOutcome World::checkpointChoice(std::uint32_t id, CheckpointOption choice, const CheckpointFacts& f) {
    CheckpointOutcome out;
    CheckpointPost* p = nullptr;
    for (auto& q : posts_)
        if (q.id == id && q.manned()) p = &q;
    const CheckpointRule* rule = p ? checkpointRule(p->outfit) : nullptr;
    const auto it = offers_.find(id);
    if (!p || !rule || it == offers_.end()) {
        out.pass = true;
        return out;
    }
    const CheckpointOffer offer = it->second;
    offers_.erase(it);
    Outfit& o = outfits_[p->outfit];
    const CheckpointSite* s = data_.checkpoints.site(p->site);
    const std::string where = s ? s->name : p->site;
    auto fight = [&](const std::string& text) {
        out.hostile = true;
        out.text = text;
        o.playerHeat = std::min(100.0f, o.playerHeat + R::kRefuseHeat);
        log(EventKind::PlayerDeed, std::format("You fought {}'s men at {}.", o.name, where), p->garrison, o.id, kNoOutfit, p->hold, true);
    };
    switch (choice) {
    case CheckpointOption::Pass:
        out.pass = offer.demand == CheckpointDemand::Wave;
        if (!out.pass) out.turnedBack = true;
        break;
    case CheckpointOption::Pay:
        out.pass = true;
        out.goldTaken = std::min(f.gold, offer.toll);
        o.money += out.goldTaken;
        p->tolls += out.goldTaken;
        out.text = "You pay the toll and they wave you through.";
        break;
    case CheckpointOption::Bribe:
        if (offer.bribe <= 0) {
            fight("They don't take coin. They take you.");
            break;
        }
        out.pass = true;
        out.goldTaken = std::min(f.gold, offer.bribe);
        o.money += out.goldTaken;
        out.text = offer.demand == CheckpointDemand::Arrest ? "The guard pockets the coin and finds he has never seen you." : "The coin disappears. So does their interest in you.";
        break;
    case CheckpointOption::Persuade: {
        const float odds = std::clamp(0.5f + (f.speech - static_cast<float>(offer.persuade)) / 60.0f, 0.1f, 0.95f);
        if (cpRng_.chance(odds)) {
            out.pass = true;
            out.text = "You talk your way through.";
        } else {
            out.turnedBack = true;
            ++p->turnedBack;
            out.text = "Nice try. Turn around.";
        }
        break;
    }
    case CheckpointOption::Submit: {
        ++p->searched;
        int fine = 0;
        if (rule->seeksAny("skooma") && f.skooma) out.confiscate.push_back("skooma"), fine += 50;
        if (rule->seeksAny("stolen") && f.stolen > 0) out.confiscate.push_back("stolen"), fine += 10 * std::min(f.stolen, 20);
        if (rule->seeksAny("talos") && f.talos) out.confiscate.push_back("talos"), fine += 200;
        if (rule->seeksAny("enemy") && !f.wearing.empty() && f.wearing != o.key) {
            bool enemyKit = false;
            for (const auto& w : wars_)
                enemyKit |= w.running() && (w.attacker == o.id || w.defender == o.id) && outfits_[w.attacker == o.id ? w.defender : w.attacker].key == f.wearing;
            if (enemyKit) {
                fight("They find the enemy's colours on you.");
                break;
            }
        }
        out.goldTaken = std::min(f.gold, fine);
        o.money += out.goldTaken;
        out.pass = true;
        if (fine > 0) {
            ++p->seized;
            out.text = std::format("They take what they find and fine you {} septims.", out.goldTaken);
            log(EventKind::PlayerDeed, std::format("{}'s men searched you at {} and took your {}.", o.name, where, out.confiscate.front()), {}, o.id, kNoOutfit, p->hold, true);
        } else {
            out.text = "They find nothing and let you pass.";
        }
        break;
    }
    case CheckpointOption::PayBounty:
        out.pass = true;
        out.payBounty = true;
        out.text = "You pay what you owe the hold.";
        break;
    case CheckpointOption::Jail:
        out.jail = true;
        ++p->arrested;
        out.text = "You go quietly.";
        break;
    case CheckpointOption::TurnBack:
        out.turnedBack = true;
        ++p->turnedBack;
        out.text = "You turn back the way you came.";
        break;
    case CheckpointOption::Refuse:
        if ((offer.demand == CheckpointDemand::Toll || offer.demand == CheckpointDemand::Search) && p->strictness < 0.5f) {
            out.turnedBack = true;
            ++p->turnedBack;
            out.text = "Then you don't pass. Go back the way you came.";
        } else {
            fight(offer.demand == CheckpointDemand::Arrest ? "You resist arrest." : "You refuse, and steel comes out.");
        }
        break;
    }
    return out;
}

void World::checkpointEvent(const CheckpointEvent& ev) {
    CheckpointPost* p = nullptr;
    for (auto& q : posts_)
        if (q.id == ev.post && q.manned()) p = &q;
    if (!p) return;
    Outfit& o = outfits_[p->outfit];
    const CheckpointSite* s = data_.checkpoints.site(p->site);
    const std::string where = s ? s->name : p->site;
    switch (ev.kind) {
    case CheckpointEvent::Kind::Overrun:
        endPost(*p, PostState::Overrun, {});
        if (ev.byPlayer) {
            o.playerHeat = std::min(100.0f, o.playerHeat + R::kOverrunHeat);
            for (const auto& w : wars_)  // their enemies think the better of the player for it
                if (w.running() && (w.attacker == o.id || w.defender == o.id)) {
                    Outfit& e = outfits_[w.attacker == o.id ? w.defender : w.attacker];
                    e.regard = std::min(100.0f, e.regard + 5.0f);
                }
            log(EventKind::PlayerDeed, std::format("You broke {}'s roadblock at {}.", o.name, where), p->garrison, o.id, kNoOutfit, p->hold, true);
        } else {
            log(EventKind::Checkpoint, std::format("{}'s roadblock at {} was overrun.", o.name, where), p->garrison, o.id, kNoOutfit, p->hold);
        }
        break;
    case CheckpointEvent::Kind::RaidLive:
        if (PlannedEvent* e = plannedEvent(p->raid); e && e->state == PlannedState::Planned) {
            e->state = PlannedState::Live;
            e->live = true;
        }
        break;
    case CheckpointEvent::Kind::RaidEnded:
        if (PlannedEvent* e = plannedEvent(p->raid); e && e->state == PlannedState::Live) {
            PlannedReport r;
            r.completed = !ev.held;
            r.interrupted = ev.held;
            r.byPlayer = ev.held && ev.byPlayer;
            plannedEnded(e->id, r);
        }
        break;
    case CheckpointEvent::Kind::Sneaked:
        break;
    }
}

std::vector<PersonId> World::postGarrison(std::uint32_t id) const {
    std::vector<PersonId> out;
    if (const CheckpointPost* p = post(id))
        for (PersonId g : p->garrison)
            if (const Person* m = person(g); m && m->active() && m->outfit == p->outfit) out.push_back(g);
    return out;
}

std::vector<PersonId> World::raidLeaders(std::uint32_t id) const {
    std::vector<PersonId> out;
    if (const CheckpointPost* p = post(id))
        if (const PlannedEvent* e = plannedEvent(p->raid))
            for (PersonId g : e->actors)
            if (const Person* m = person(g); m && m->active()) out.push_back(g);
    return out;
}

std::string World::guardOf(const CheckpointRule& rule, const std::string& hold) const {
    const Outfit* sons = outfitByKeyConst(*this, "stormcloaks");
    const Outfit* legion = outfitByKeyConst(*this, "legion");
    const bool stormcloak = sons && sons->present() && has(sons->holds, hold) && !(legion && legion->present() && has(legion->holds, hold));
    const auto pick = rule.soldiers.find(stormcloak ? "sons" : "imperial");
    return pick != rule.soldiers.end() ? pick->second : std::string{};
}

// The guard of a hold wherever one is needed (a cart's men, a camp's): the same who stands at its checkpoints.
std::string World::guardBase(const std::string& outfitKey) const {
    const Outfit* o = outfitKey.starts_with("hold_") ? outfitByKeyConst(*this, outfitKey) : nullptr;
    const CheckpointRule* rule = o ? checkpointRule(o->id) : nullptr;
    return rule && !o->holds.empty() ? guardOf(*rule, o->holds.front()) : std::string{};
}

std::vector<CheckpointView> World::checkpointViews() const {
    std::vector<CheckpointView> out;
    for (const auto& p : posts_) {
        if (!p.manned()) continue;
        const CheckpointSite* s = data_.checkpoints.site(p.site);
        const CheckpointRule* rule = checkpointRule(p.outfit);
        if (!s || !rule) continue;
        const Outfit& o = outfits_[p.outfit];
        CheckpointView v;
        v.id = p.id;
        v.outfitKey = o.key;
        v.outfitName = o.name;
        v.site = *s;
        v.strictness = p.strictness;
        v.toll = rule->toll;
        v.men = p.men;
        // A hold's guard wears the colours of whoever holds the hold in the civil war: the Sons' where only the
        // Stormcloaks hold it, else the Empire's (Whiterun's guard is the Jarl's own until the war takes it).
        if (auto it = rule->soldiers.find("any"); it != rule->soldiers.end()) {
            v.soldier = it->second;
        } else {
            v.soldier = guardOf(*rule, p.hold);
        }
        v.hostile = o.playerHeat >= R::kHostileHeat;
        if (const PlannedEvent* e = plannedEvent(p.raid); e && (e->state == PlannedState::Planned || e->state == PlannedState::Live)) {
            v.raidLive = now_ >= e->from && now_ < e->until;
            if (const Outfit* by = outfit(e->outfit)) v.raiderKey = by->key;
            v.raiders = e->unnamed;
        }
        out.push_back(std::move(v));
    }
    return out;
}

// ---- saves ----------------------------------------------------------------------------------------------------------

void World::checkpointsToJson(json& root) const {
    json posts = json::array();
    for (const auto& p : posts_) {
        posts.push_back({ { "id", p.id }, { "outfit", p.outfit }, { "war", p.war }, { "site", p.site }, { "hold", p.hold }, { "men", p.men }, { "garrison", p.garrison },
                          { "state", static_cast<int>(p.state) }, { "since", p.since }, { "ended", p.ended }, { "strictness", p.strictness }, { "raid", p.raid },
                          { "stats", { p.stopped, p.searched, p.turnedBack, p.arrested, p.seized, p.caught, p.tolls } } });
    }
    json watch = json::array();
    for (const auto& [war, w] : warWatch_) watch.push_back({ war, w.first, w.second });
    // The last daily round's severity: the hours until the next round (a post's raid chance) read it, so a loaded world
    // must have it as the saved one did.
    json sev = json::array();
    for (const auto& s : severity_) sev.push_back({ s.outfit, s.hold, s.value, s.war, s.wanted });
    root["checkpoints"] = { { "posts", posts }, { "nextPost", nextPostId_ }, { "watch", watch }, { "severity", sev }, { "caravans", caravanChecked_ },
                            { "rng", { cpRng_.state(), cpRng_.inc() } } };
}

void World::checkpointsFromJson(const json& root, const std::vector<OutfitId>& remap) {
    auto map = [&](OutfitId old) { return old < remap.size() ? remap[old] : kNoOutfit; };
    const auto c = root.find("checkpoints");
    if (c == root.end()) {
        cpRng_ = Rng(seed_ ^ 0x63686B70ULL, 0x5851F42D4C957F2DULL);
        return;
    }
    nextPostId_ = c->value("nextPost", 1u);
    for (const auto& pj : c->value("posts", json::array())) {
        CheckpointPost p;
        p.id = pj.value("id", 0u);
        p.outfit = map(pj.value("outfit", kNoOutfit));
        p.war = pj.value("war", WarId{ 0 });
        p.site = pj.value("site", "");
        p.hold = pj.value("hold", "");
        p.men = pj.value("men", 0);
        p.garrison = pj.value("garrison", std::vector<PersonId>{});
        p.state = static_cast<PostState>(pj.value("state", 0));
        p.since = pj.value("since", std::int64_t{ 0 });
        p.ended = pj.value("ended", std::int64_t{ 0 });
        p.strictness = pj.value("strictness", 0.5f);
        if (const auto r = pj.find("raid"); r != pj.end() && r->is_number_unsigned()) p.raid = r->get<std::uint32_t>();
        if (const auto& st = pj.value("stats", json::array()); st.size() == 7) {
            p.stopped = st[0];
            p.searched = st[1];
            p.turnedBack = st[2];
            p.arrested = st[3];
            p.seized = st[4];
            p.caught = st[5];
            p.tolls = st[6];
        }
        // An outfit or a site gone from this load order: the post goes with it.
        if (p.outfit == kNoOutfit || !data_.checkpoints.site(p.site)) continue;
        posts_.push_back(std::move(p));
    }
    for (const auto& w : c->value("watch", json::array()))
        if (w.size() == 3) warWatch_[w[0].get<WarId>()] = { w[1].get<int>(), w[2].get<float>() };
    for (const auto& s : c->value("severity", json::array()))  // older saves: empty until the next daily round, as before
        if (s.size() == 5 && map(s[0].get<OutfitId>()) != kNoOutfit)
            severity_.push_back({ map(s[0].get<OutfitId>()), s[1].get<std::string>(), s[2].get<float>(), s[3].get<WarId>(), s[4].get<int>() });
    caravanChecked_ = c->value("caravans", std::vector<std::uint64_t>{});
    if (const auto& r = c->value("rng", json::array()); r.size() == 2) cpRng_.restore(r[0], r[1]);
}

}  // namespace gb
