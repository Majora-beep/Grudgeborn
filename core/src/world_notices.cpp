// Work offered in the papers, and jobs with a course of their own (JobType::plan): what each is about is worked out here,
// how hard it is and what it is therefore worth, the notice printed for it, and what happens on the way: a contact met who
// hands over a letter, a parcel collected, a captive freed, a pack hunted down, a raid joined. Tuning: rules_jobs.h, and
// data/jobs.json (types, creatures, wares). docs/DESIGN.md "Work in the papers".
#include "gb/calendar.h"
#include "gb/news.h"
#include "gb/world.h"

#include "rules.h"
#include "rules_jobs.h"

#include <algorithm>
#include <cmath>
#include <format>
#include <nlohmann/json.hpp>

namespace gb {

namespace J = rules::jobs;

namespace {

std::uint64_t mix(std::uint64_t x) {
    x += 0x9e3779b97f4a7c15ULL;
    x = (x ^ (x >> 30)) * 0xbf58476d1ce4e5b9ULL;
    x = (x ^ (x >> 27)) * 0x94d049bb133111ebULL;
    return x ^ (x >> 31);
}

std::uint64_t hashOf(std::string_view s) {
    std::uint64_t h = 0xcbf29ce484222325ULL;
    for (const char c : s) h = (h ^ static_cast<unsigned char>(c)) * 0x100000001b3ULL;
    return h;
}

std::string cap(std::string s) {
    if (!s.empty()) s[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(s[0])));
    return s;
}

std::string number(int n) {
    static constexpr const char* w[]{ "no", "one", "two", "three", "four", "five", "six", "seven", "eight", "nine", "ten", "eleven", "twelve" };
    return n >= 0 && n < static_cast<int>(std::size(w)) ? w[n] : std::to_string(n);
}

float dist2d(const GraphPoint& a, const GraphPoint& b) { return std::hypot(a.x - b.x, a.y - b.y); }

// What a trade has to do with the things people send for (data/jobs.json "wares": who).
bool sellsTo(const std::string& trade, std::string_view who) {
    const auto has = [&](std::string_view s) { return trade.find(s) != std::string::npos; };
    if (who == "market") return has("stall") || has("merchant") || has("trader") || has("butcher") || has("tailor") || has("shop");
    if (who == "inn") return has("cook") || has("serving") || has("inn") || has("bar") || has("butcher");
    if (who == "smithy") return has("smith") || has("fletcher") || has("tanner");
    if (who == "scholar") return has("scholar") || has("mage") || has("wizard") || has("alchem") || has("priest");
    if (who == "temple") return has("priest") || has("pilgrim") || has("monk") || has("heal") || has("scholar");
    if (who == "hunter") return has("hunter") || has("trapper") || has("fletcher");
    return false;
}

float tierWeight(Tier t) { return t == Tier::Leader ? 0.35f : t == Tier::Captain ? 0.25f : t == Tier::Lieutenant ? 0.12f : 0.0f; }

}  // namespace

// ---- who ---------------------------------------------------------------------------------------------------------------

// Can the game put him in front of the player: it knows his body, he lives in a town's streets, or his outfit has actors.
bool World::jobPlaceable(const Person& p) const {
    if (!jobsNeedPlaceable || p.gameBase != 0 || (p.townlife.resident() && p.outfit == kNoOutfit)) return true;
    const Outfit* o = outfit(p.outfit);
    return o && data_.jobs.spawnable.contains(o->key);
}

bool World::jobUses(PersonId id) const {
    return std::ranges::any_of(playerJobs_, [&](const PlayerJob& k) {
        return (k.state == JobState::Active || k.state == JobState::Offered || (printing_ && k.state == JobState::Posted)) &&
               (k.targetPerson == id || k.escortee == id || k.client == id || k.giver == id);
    });
}

// Held somewhere, or walking with the player: not to be seen about his own town meanwhile (world_townsfolk.cpp).
bool World::jobKeeps(PersonId id) const {
    return std::ranges::any_of(playerJobs_, [&](const PlayerJob& k) {
        return k.state == JobState::Active && k.escortee == id && !(k.stage < 0 && k.giver == id);
    });
}

// Whoever the player has to find in a town's streets for a job: let out there before the others.
bool World::jobSeeks(PersonId id) const {
    return std::ranges::any_of(playerJobs_, [&](const PlayerJob& k) {
        return k.state == JobState::Active && ((k.stage != 0 && k.giver == id) || (k.stage == 0 && k.targetPerson == id));
    });
}
bool World::jobReturnsTo(PersonId id) const {
    return std::ranges::any_of(playerJobs_, [&](const PlayerJob& k) { return k.state == JobState::Active && k.stage != 0 && k.giver == id; });
}

// The one the job is waiting for now, if he has to be put in the player's path (townsfolk are about their own streets).
PersonId World::jobAwaited(const PlayerJob& j) const {
    const JobType* t = data_.jobs.type(j.type);
    if (!t || j.state != JobState::Active || j.type.starts_with("plea_")) return kNoPerson;
    PersonId who = kNoPerson;
    if (j.stage < 0) {
        if (t->plan == JobPlan::Assassinate || t->plan == JobPlan::Parcel || t->plan == JobPlan::Bodyguard) who = j.giver;
    } else if (j.stage == 0) {
        switch (t->objective) {
        case JobObjective::Kill:
        case JobObjective::Meet:
        case JobObjective::Deliver:
        case JobObjective::Plant: who = j.targetPerson; break;
        case JobObjective::Fetch: who = j.ready ? j.targetPerson : kNoPerson; break;  // no use in meeting him with empty hands
        default: break;
        }
    }
    const Person* p = person(who);
    if (p && t->plan != JobPlan::None && p->outfit == kNoOutfit && p->townlife.resident() && townsfolkOn()) return kNoPerson;
    return who;
}

const std::string& World::jobHold(const PlayerJob& j) const { return j.stage < 0 && !j.meetHold.empty() ? j.meetHold : j.hold; }

// ---- how hard, and what it pays -----------------------------------------------------------------------------------------

float World::weighPerson(const Person& p) const {
    const float level = static_cast<float>(std::max(1, levelOf(p)));
    return std::clamp(0.12f + level / 70.0f + tierWeight(p.tier) + 0.05f * static_cast<float>(threatStars(p)) + (p.race == Race::Dragon ? 0.6f : 0.0f), 0.05f, 1.0f);
}

float World::weighOutfit(OutfitId id) const {
    const Outfit* o = outfit(id);
    return o ? std::clamp(0.3f + static_cast<float>(o->men) / 120.0f + (o->kind == OutfitKind::Cult || o->kind == OutfitKind::Army ? 0.12f : 0.0f), 0.2f, 0.95f) : 0.4f;
}

// Work the plans don't weigh for themselves: the kind of work, and whom or what it is against.
float World::weighJob(const PlayerJob& j, const JobType& t) {
    float d = t.difficulty;
    if (const Person* p = person(j.targetPerson); p && t.objective == JobObjective::Kill) d = 0.4f * d + 0.6f * weighPerson(*p);
    else if (j.targetCamp >= 0) d = 0.5f * d + 0.5f * weighOutfit(j.targetOutfit);
    else if (t.objective == JobObjective::Escort && !j.dest.empty()) d = 0.7f * d + 0.08f * static_cast<float>(std::min(5, holdDistance(jobHold(j), j.dest)));
    else if (t.objective == JobObjective::Deliver || t.objective == JobObjective::Meet) {
        const std::string from = outfit(j.employer) && !outfit(j.employer)->holds.empty() ? outfit(j.employer)->holds.front() : j.hold;
        d = 0.8f * d + 0.05f * static_cast<float>(std::min(5, holdDistance(from, j.hold)));
    }
    return std::clamp(d + rng_.range(-0.07f, 0.07f), 0.05f, 1.0f);
}

// The easiest work of its kind pays the least of its range and the deadliest the most; what things cost comes on top. Then
// the player's name moves it as it moves every job's pay (jobPayScale). False: the employer has not got it.
bool World::priceJob(PlayerJob& j, const JobType& t, int extra) {
    const float at = std::clamp(j.difficulty + rng_.range(-0.06f, 0.06f), 0.0f, 1.0f);
    int fee = t.payMin + static_cast<int>(std::lround(static_cast<float>(t.payMax - t.payMin) * at)) + extra;
    if (fee > 200) fee = (fee + 5) / 10 * 10;
    const float scale = jobPayScale(j.employer, person(j.client), t);
    int reward = std::max(10, static_cast<int>(static_cast<float>(fee) * scale));
    if (const Outfit* e = outfit(j.employer)) {
        if (e->money < std::min(fee, reward)) return false;
        reward = std::min(reward, e->money);  // a name is worth what they have
    }
    j.reward = reward;
    j.payPct = fee > 0 ? static_cast<int>(std::lround(100.0f * static_cast<float>(reward) / static_cast<float>(fee))) - 100 : 0;
    return true;
}

// ---- working a job out --------------------------------------------------------------------------------------------------

// A lair of the hold, or a pack out in its wilds, near somewhere people live.
bool World::planHunt(PlayerJob& j, const std::string& hold) {
    const auto& jd = data_.jobs;
    const auto clime = jd.climes.contains(hold) ? jd.climes.at(hold) : std::string{};
    const auto taken = [&](const std::string& loc) {
        return std::ranges::any_of(playerJobs_, [&](const PlayerJob& k) { return (k.state == JobState::Active || k.state == JobState::Offered || (printing_ && k.state == JobState::Posted)) && k.location == loc; });
    };
    std::vector<int> lairs;
    for (int i = 0; i < static_cast<int>(jd.places.size()); ++i) {
        const JobPlace& p = jd.places[static_cast<std::size_t>(i)];
        if (p.kind.starts_with("lair:") && p.hold == hold && !taken(p.location) && !(jobHooks_.cleared && jobHooks_.cleared(p.form))) lairs.push_back(i);
    }
    std::vector<const CreatureKind*> kinds;
    std::vector<float> weight;
    for (const auto& c : jd.creatures) {
        if (!c.wilds) continue;
        const bool here = std::ranges::find(c.climes, clime) != c.climes.end();
        if (!c.climes.empty() && !here) continue;
        kinds.push_back(&c);
        weight.push_back(1.0f);
    }
    // A list full of new beasts does not drown the game's own, nor the other way about: about half and half.
    const auto modded = static_cast<float>(std::ranges::count_if(kinds, [](const CreatureKind* c) { return c->modded; }));
    const float own = static_cast<float>(kinds.size()) - modded;
    for (std::size_t i = 0; i < kinds.size(); ++i)
        if (modded > 0 && own > 0) weight[i] = kinds[i]->modded ? std::min(1.5f, own / modded) : 1.0f;

    if (!lairs.empty() && (kinds.empty() || rng_.chance(J::kLairShare))) {
        const JobPlace& p = jd.places[static_cast<std::size_t>(j.targetPlace = rng_.pick(lairs))];
        const CreatureKind* c = jd.creature(p.creature);
        for (const auto& k : jd.creatures)
            if (!c && k.lair == p.kind) c = &k;
        if (!c) { j.targetPlace = -1; return false; }
        j.creature = c->key;
        j.location = p.location;
        j.hold = p.hold;
        j.pack = j.packLeft = 0;
        j.difficulty = std::clamp(0.1f + static_cast<float>(c->level) / 45.0f + 0.12f, 0.1f, 1.0f);
        return true;
    }
    // Out in the wilds: a point a little way off from a place with a name, and well away from every other.
    if (kinds.empty()) return false;
    const auto worldKey = hold == "Solstheim" ? "solstheim" : "tamriel";
    const int wi = data_.alife.graphIndex(worldKey);
    if (wi < 0) return false;
    const WorldGraph& g = data_.alife.graphs[static_cast<std::size_t>(wi)];
    std::vector<const GraphSite*> sites;
    for (const auto& s : g.sites)
        if (s.hold == hold && !s.name.empty() && (s.kind == "town" || s.kind == "settlement" || s.kind == "city" || s.kind == "mine" || s.kind == "stronghold")) sites.push_back(&s);
    for (int tries = 0; tries < 6 && !sites.empty(); ++tries) {
        const GraphSite& s = *rng_.pick(sites);
        const GraphPoint at = g.nodes[s.node].p;
        std::vector<std::uint32_t> pool;
        for (std::uint32_t n = 0; n < g.nodes.size(); ++n) {
            const GraphNode& node = g.nodes[n];
            if (node.kind != NodeKind::Wild) continue;
            const float d = dist2d(node.p, at);
            if (d < 7000.0f || d > 16000.0f) continue;
            if (std::ranges::any_of(g.sites, [&](const GraphSite& o) { return dist2d(g.nodes[o.node].p, node.p) < 5500.0f; })) continue;
            pool.push_back(n);
        }
        if (pool.empty()) continue;
        const GraphPoint p = g.nodes[rng_.pick(pool)].p;
        const CreatureKind& c = *kinds[rng_.weighted(weight)];
        j.creature = c.key;
        j.hold = hold;
        j.pack = j.packLeft = rng_.range(c.packMin, c.packMax);
        j.world = g.key;
        j.nearTown = std::format("near {}", s.name);
        j.x = p.x;
        j.y = p.y;
        j.z = p.z;
        j.difficulty = std::clamp(static_cast<float>(c.level) / 45.0f + 0.06f * static_cast<float>(j.pack), 0.06f, 1.0f);
        return true;
    }
    return false;
}

// Where someone is held, or lives under another name: a camp of people who are no friends of whoever asks.
int World::enemyCamp(OutfitId employer, const std::string& nearHold, bool amongMen) {
    std::vector<int> pool;
    std::vector<float> weight;
    for (int i = 0; i < static_cast<int>(camps_.size()); ++i) {
        const Camp& c = camps_[static_cast<std::size_t>(i)];
        const Outfit* h = outfit(c.holder);
        if (!h || !h->present() || h->id == employer || c.location.empty() || c.hold.empty() || !c.dark.empty() || !c.gateQuest.empty() || campEmpty(c) || fortNotTheirs(c)) continue;
        if ((c.hold == "Solstheim") != (nearHold == "Solstheim")) continue;
        if (h->kind == OutfitKind::Brood || h->kind == OutfitKind::Horde || h->power()) continue;
        const bool foe = outlawOutfit(h->id) || (employer != kNoOutfit && jobFeeling(employer, h->id) <= J::kEnemyRelation);
        if (!foe) continue;
        if (amongMen && (h->kind == OutfitKind::Clan || h->key == "vampires")) continue;  // nobody passes for one of those
        if (std::ranges::any_of(playerJobs_, [&](const PlayerJob& k) {
                return (k.state == JobState::Active || k.state == JobState::Offered || (printing_ && k.state == JobState::Posted)) && k.targetCamp == i;
            }))
            continue;
        pool.push_back(i);
        weight.push_back(1.0f / static_cast<float>(1 + 2 * holdDistance(nearHold, c.hold)));
    }
    return pool.empty() ? -1 : pool[rng_.weighted(weight)];
}

// Someone to be the job's own: placeable, nobody's quest, not already on another job.
PersonId World::jobPerson(const std::function<bool(const Person&)>& fits) {
    std::vector<PersonId> pool;
    for (PersonId id : sortedIds(people_)) {
        const Person& p = people_.at(id);
        if (!p.active() || !p.civilized() || p.crippled || p.lore || untouchable(p) || p.nemesis || !jobPlaceable(p) || jobUses(id) || !fits(p)) continue;
        if (const Outfit* o = outfit(p.outfit); o && !o->loreLeader.empty() && o->leader == id) continue;
        pool.push_back(id);
    }
    return pool.empty() ? kNoPerson : rng_.pick(pool);
}

bool World::planJob(PlayerJob& j, const JobType& t, const std::string& hold, int& extra) {
    const Outfit* e = outfit(j.employer);
    const Person* client = person(j.client);
    const bool isle = hold == "Solstheim";
    const auto sameLand = [&](const std::string& h) { return !h.empty() && (h == "Solstheim") == isle; };
    const auto townOf = [&](const Person& p) { return p.townlife.resident() && p.outfit == kNoOutfit; };
    switch (t.plan) {
    case JobPlan::Assassinate: {
        PersonId who = kNoPerson;
        if (client)
            for (const auto& b : client->bonds)
                if (const Person* r = person(b.other); b.kind == BondKind::Rival && r && r->active() && r->civilized() && !untouchable(*r) && !r->lore && jobPlaceable(*r) && !jobUses(r->id) && !townOf(*r) && sameLand(personHold(*r))) who = r->id;
        if (who == kNoPerson) {
            Contract probe;
            probe.type = j.type;
            probe.employer = j.employer;
            if (e) {
                if (!pickTarget(probe, t, true)) return false;
                who = probe.targetPerson;
            } else {
                who = jobPerson([&](const Person& p) {
                    const Outfit* o = outfit(p.outfit);
                    return p.id != j.client && o && o->storyWar.empty() && !townOf(p) && sameLand(personHold(p)) && !(client && client->outfit == p.outfit);
                });
            }
        }
        const Person* p = person(who);
        if (!p) return false;
        j.targetPerson = who;
        j.targetOutfit = p->outfit;
        j.hold = personHold(*p);
        if (client) {
            j.stage = -1;
            j.meetHold = personHold(*client);
        }
        j.difficulty = std::clamp(weighPerson(*p) + 0.1f, 0.1f, 1.0f);
        return !j.hold.empty();
    }
    case JobPlan::Hunt: return planHunt(j, hold);
    case JobPlan::Defend:
    case JobPlan::Assault: {
        if (!e || !raidsOn()) return false;
        const bool defend = t.plan == JobPlan::Defend;
        std::vector<std::pair<int, OutfitId>> pool;
        std::vector<float> weight;
        for (int i = 0; i < static_cast<int>(camps_.size()); ++i) {
            const Camp& c = camps_[static_cast<std::size_t>(i)];
            if (c.hold.empty() || !c.gateQuest.empty() || !c.dark.empty() || campEmpty(c) || fortNotTheirs(c) || c.location.empty() || !sameLand(c.hold)) continue;
            const Outfit* h = outfit(c.holder);
            if (!h || !h->present() || h->power() || h->kind == OutfitKind::Brood || h->kind == OutfitKind::Horde) continue;
            if (defend != (h->id == e->id)) continue;
            if (!defend && !c.clears) continue;  // a guild's hall, a jarl's keep, a home: its people are the game's own, and its quests need them
            if (std::ranges::any_of(raids_, [&](const Raid& r) { return r.end == RaidEnd::Pending && r.camp == i; })) continue;
            const float near = 1.0f / static_cast<float>(1 + 2 * holdDistance(hold, c.hold));
            if (!defend) {
                if (!mayBeRaided(*e, *h) || !(outlawOutfit(h->id) || jobFeeling(e->id, h->id) <= J::kEnemyRelation)) continue;
                pool.push_back({ i, h->id });
                weight.push_back(near);
                continue;
            }
            for (const auto& x : outfits_) {
                if (!mayRaid(x) || !mayBeRaided(x, *e) || x.power() || jobFeeling(x.id, e->id) > J::kRivalRelation) continue;
                if (!x.holds.empty() && std::ranges::find(x.holds, c.hold) == x.holds.end()) continue;
                pool.push_back({ i, x.id });
                weight.push_back(near);
            }
        }
        if (pool.empty()) return false;
        const auto [camp, foe] = pool[rng_.weighted(weight)];
        j.targetCamp = camp;
        j.foe = foe;
        j.targetOutfit = foe;
        j.hold = camps_[static_cast<std::size_t>(camp)].hold;
        j.location = camps_[static_cast<std::size_t>(camp)].location;
        j.difficulty = std::clamp(weighOutfit(foe) + (defend ? 0.0f : 0.08f) + rng_.range(-0.05f, 0.05f), 0.1f, 1.0f);
        return true;
    }
    case JobPlan::Rescue:
    case JobPlan::Extract: {
        const bool agent = t.plan == JobPlan::Extract;
        const int camp = enemyCamp(j.employer, hold, agent);
        if (camp < 0) return false;
        const Camp& c = camps_[static_cast<std::size_t>(camp)];
        PersonId who = kNoPerson;
        if (client && !agent)
            for (const auto& b : client->bonds)
                if (const Person* k = person(b.other); b.kind != BondKind::Rival && k && k->active() && k->civilized() && !k->lore && !untouchable(*k) && jobPlaceable(*k) && !jobUses(k->id)) who = k->id;
        if (who == kNoPerson)
            who = jobPerson([&](const Person& p) {
                if (p.id == j.client || p.id == j.giver || p.tier == Tier::Leader) return false;
                if (e && (agent || e->kind != OutfitKind::Army || !e->key.starts_with("hold_"))) return p.outfit == e->id;
                return townOf(p) && !p.townlife.wanders && personHold(p) == hold;
            });
        const Person* p = person(who);
        if (!p) return false;
        j.escortee = who;
        j.targetCamp = camp;
        j.location = c.location;
        j.hold = c.hold;
        j.targetOutfit = agent ? c.holder : kNoOutfit;
        j.foe = c.holder;
        j.dest = hold;
        j.townOnly = true;
        j.stage = -1;
        j.difficulty = std::clamp(weighOutfit(c.holder) + 0.04f * static_cast<float>(holdDistance(hold, c.hold)) + (agent ? 0.05f : 0.0f) + rng_.range(-0.05f, 0.05f), 0.1f, 1.0f);
        return !hold.empty();
    }
    case JobPlan::Bodyguard: {
        PersonId who = j.client;
        if (e)
            who = jobPerson([&](const Person& p) { return p.outfit == e->id && p.id != j.giver && (p.tier == Tier::Captain || p.tier == Tier::Lieutenant) && sameLand(personHold(p)); });
        const Person* p = person(who);
        if (!p) return false;
        const std::string from = personHold(*p);
        std::vector<std::string> dests;
        for (const auto& pa : papers())
            for (const auto& h : pa.holds)
                if (h != from && sameLand(h)) dests.push_back(h);
        if (dests.empty() || !sameLand(from)) return false;
        j.escortee = who;
        j.hold = from;
        j.dest = rng_.pick(dests);
        j.townOnly = true;
        if (client) {
            j.stage = -1;
            j.meetHold = from;
        }
        // Whoever would gladly see him dead: an outfit his own is at odds with, else the bandits of the road.
        if (e) {
            std::vector<OutfitId> foes;
            for (const auto& x : outfits_)
                if (x.present() && !x.power() && x.kind != OutfitKind::Brood && x.kind != OutfitKind::Horde && !jobsOf(x.id).isolated && jobFeeling(e->id, x.id) <= J::kEnemyRelation) foes.push_back(x.id);
            if (!foes.empty()) j.foe = rng_.pick(foes);
        }
        j.difficulty = std::clamp(0.12f + 0.09f * static_cast<float>(holdDistance(from, j.dest)) + tierWeight(p->tier) + (j.foe != kNoOutfit ? 0.12f : 0.0f) + rng_.range(-0.05f, 0.05f), 0.08f, 1.0f);
        return true;
    }
    case JobPlan::Fetch:
    case JobPlan::Parts: {
        std::vector<const JobWare*> pool;
        for (const auto& w : t.plan == JobPlan::Fetch ? data_.jobs.supplies : data_.jobs.parts)
            if (w.who.empty() || std::ranges::any_of(w.who, [&](const std::string& who) {
                    if (client) return sellsTo(client->trade, who);
                    return who == "outfit" || (e && e->key == "college" && who == "scholar");
                }))
                pool.push_back(&w);
        if (pool.empty()) return false;
        const JobWare& w = *rng_.pick(pool);
        j.goods = w.item;
        j.goodsCount = rng_.range(w.min, w.max);
        j.goodsName = j.goodsCount == 1 ? std::format("a{} {}", std::string_view("aeiou").find(w.one.front()) != std::string_view::npos ? "n" : "", w.one)
                                        : std::format("{} {}", number(j.goodsCount), w.many);
        j.targetPerson = j.giver;
        const Person* p = person(j.giver);
        if (!p) return false;
        j.hold = personHold(*p);
        const float share = w.max > w.min ? static_cast<float>(j.goodsCount - w.min) / static_cast<float>(w.max - w.min) : 0.5f;
        j.difficulty = std::clamp(w.hard + 0.15f * (share - 0.3f), 0.03f, 1.0f);
        extra = w.worth * j.goodsCount;
        return !j.hold.empty();
    }
    case JobPlan::Parcel: {
        const std::string from = client ? personHold(*client) : hold;
        std::vector<OutfitId> friends;
        if (e)
            for (const auto& x : outfits_)
                if (x.present() && !x.power() && !jobsOf(x.id).isolated && (x.id == e->id || jobFeeling(e->id, x.id) >= 0)) friends.push_back(x.id);
        const PersonId who = jobPerson([&](const Person& p) {
            const std::string h = personHold(p);
            if (p.id == j.giver || p.id == j.client || h == from || !sameLand(h)) return false;
            if (townOf(p)) return !p.townlife.wanders && !e;
            return e && p.tier != Tier::Soldier && std::ranges::find(friends, p.outfit) != friends.end();
        });
        const Person* p = person(who);
        if (!p || data_.jobs.parcels.empty()) return false;
        const JobWare& w = rng_.pick(data_.jobs.parcels);
        j.goods = w.item;
        j.goodsCount = 1;
        j.goodsName = w.one;
        j.targetPerson = who;
        j.targetOutfit = p->outfit;
        j.hold = personHold(*p);
        if (client) {
            j.stage = -1;
            j.meetHold = from;
        }
        j.difficulty = std::clamp(w.hard * 0.6f + 0.1f * static_cast<float>(holdDistance(from, j.hold)) + rng_.range(-0.04f, 0.04f), 0.05f, 1.0f);
        return true;
    }
    default: return false;
    }
}

// ---- the words ----------------------------------------------------------------------------------------------------------

std::string World::creatureText(const PlayerJob& j) const {
    const CreatureKind* c = data_.jobs.creature(j.creature);
    if (!c) return "the beasts";
    if (j.pack > 0) return j.pack == 1 ? std::format("the {} seen {}", c->name, j.nearTown) : std::format("the {} {} seen {}", number(j.pack), c->plural, j.nearTown);
    const std::string at = j.targetPlace >= 0 && j.targetPlace < static_cast<int>(data_.jobs.places.size()) ? data_.jobs.places[static_cast<std::size_t>(j.targetPlace)].name : holdTitle(j.hold);
    return c->packMax == 1 ? std::format("the {} at {}", c->name, at) : std::format("the {} at {}", c->plural, at);
}

std::string World::plannedText(const PlayerJob& j, const JobType& t) const {
    const auto name = [&](PersonId id) { const Person* p = person(id); return p ? p->displayName() : std::string("them"); };
    std::string s = t.brief;
    if (j.stage < 0 && !t.first.empty()) s = t.first;
    else if (j.stage < 0 && t.plan == JobPlan::Bodyguard) s = "meet {target}, and see {them} safely to {dest}";
    else if (j.stage == 0 && (t.plan == JobPlan::Rescue || t.plan == JobPlan::Extract)) s = "bring {target} safely to {dest}";
    const auto put = [&](std::string_view key, const std::string& value) {
        for (auto at = s.find(key); at != std::string::npos; at = s.find(key, at + value.size())) s.replace(at, key.size(), value);
    };
    const Outfit* foe = outfit(j.foe);
    const std::string camp = j.targetCamp >= 0 && j.targetCamp < static_cast<int>(camps_.size()) ? camps_[static_cast<std::size_t>(j.targetCamp)].name : std::string{};
    const PersonId about = j.escortee != kNoPerson ? j.escortee : j.targetPerson;
    std::string target;
    switch (t.plan) {
    case JobPlan::Hunt: target = creatureText(j); break;
    case JobPlan::Defend:
    case JobPlan::Assault: target = camp; break;
    case JobPlan::Assassinate:
    case JobPlan::Parcel: {
        const Person* p = person(about);
        const Outfit* o = p ? outfit(p->outfit) : nullptr;
        target = o ? std::format("{} of {}", name(about), o->name) : name(about);
        break;
    }
    default: target = name(about);
    }
    const Person* p = person(about);
    put("{target}", target);
    put("{them}", p ? (p->female ? "her" : "him") : "them");
    put("{foe}", foe ? foe->name : std::string("their enemies"));
    put("{place}", camp.empty() ? holdTitle(j.hold) : camp);
    put("{item}", j.goodsName);
    put("{dest}", holdTitle(j.dest));
    put("{giver}", name(j.client != kNoPerson ? j.client : j.giver));
    return s;
}

// ---- the papers ---------------------------------------------------------------------------------------------------------

// The notice as it stands in the paper. A crime is never named in print: the wording gives nothing away but where to go.
JobNotice World::noticeFor(const PlayerJob& j, const JobType& t) {
    JobNotice n;
    n.job = j.id;
    n.type = j.type;
    n.reward = j.reward;
    n.difficulty = j.difficulty;
    n.creature = j.creature;
    const CreatureKind* beast = data_.jobs.creature(j.creature);
    if (beast) n.creatureName = beast->name;
    const Outfit* e = outfit(j.employer);
    const Person* giver = person(j.giver);
    const Person* about = person(j.escortee != kNoPerson ? j.escortee : j.targetPerson);
    const Outfit* foe = outfit(j.foe);
    const std::string by = e ? e->name : giver ? giver->displayName() : std::string("a private person");
    const std::string camp = j.targetCamp >= 0 ? camps_[static_cast<std::size_t>(j.targetCamp)].name : std::string{};
    const std::string name = about ? about->displayName() : std::string{};
    const char* them = about && about->female ? "her" : "him";
    const char* they = about && about->female ? "she" : "he";
    const auto pick = [&](std::initializer_list<std::string> v) { return *(v.begin() + rng_.range(0, static_cast<int>(v.size()) - 1)); };
    switch (t.plan) {
    case JobPlan::Assassinate:
        n.heading = pick({ "A Private Matter", "Discretion Required", "Steady Nerves Sought" });
        n.body = pick({ "Wanted, one person of quiet habits, for an errand that will not be discussed in print. Those who ask questions need not apply.",
                        "A person of means has a difficulty, and would see it ended. Generous terms to anyone who can keep a confidence.",
                        "Work for one who sleeps soundly. No references wanted, and none will be given." }) +
                 std::format(" You will be met in {}.", holdTitle(j.meetHold));
        n.discreet = true;
        break;
    case JobPlan::Hunt: {
        const std::string what = beast ? beast->name : std::string("beast");
        n.heading = j.pack == 1 || (beast && beast->packMax == 1) ? std::format("{} to Be Slain", cap(what)) : std::format("{} to Be Slain", cap(beast ? beast->plural : what));
        const std::string where = j.pack > 0 ? j.nearTown : std::format("at {}", data_.jobs.places[static_cast<std::size_t>(j.targetPlace)].name);
        const std::string count = j.pack > 1 ? std::format("{} {}", cap(number(j.pack)), beast ? beast->plural : what)
                                  : j.pack == 1 || (beast && beast->packMax == 1) ? std::format("{} {}", std::string_view("aeiou").find(what.front()) != std::string_view::npos ? "An" : "A", what)
                                                                                  : cap(beast ? beast->plural : what);
        const bool one = j.pack == 1 || (j.pack == 0 && beast && beast->packMax == 1);
        n.body = std::format("{} {} been {} {}. ", count, one ? "has" : "have", j.pack > 0 ? "seen" : "living", where) +
                 pick({ "Livestock is lost, and the roads thereabouts are not safe.", "Travellers are warned to go another way until it is dealt with.", "Two have been hurt already, and the next may not be so lucky." }) +
                 std::format(" {} will pay whoever puts an end to it.", cap(by));
        break;
    }
    case JobPlan::Defend:
        n.heading = "Swords Wanted at " + camp;
        n.body = std::format("{} expect an attack on {} by {} and want every steady arm they can hire. The hour will be told to those who sign.", cap(by), camp, foe ? foe->name : "their enemies");
        break;
    case JobPlan::Assault:
        n.heading = "Volunteers Wanted";
        n.body = std::format("{} mean to drive {} out of {}. Good pay for those who go in with the first rank. The hour will be told to those who sign.", cap(by), foe ? foe->name : "their enemies", camp);
        break;
    case JobPlan::Rescue:
        n.heading = pick({ "Carried Off: " + name, "Bring " + std::string(about && about->female ? "Her" : "Him") + " Home" });
        n.body = std::format("{} was carried off by {} and is held at {} in {}. {} will pay whoever brings {} home alive.", name, foe ? foe->name : "outlaws", camp, holdTitle(j.hold), cap(by), them);
        break;
    case JobPlan::Bodyguard:
        n.heading = "Bodyguard Wanted";
        n.body = std::format("{}{} travels to {} and asks for a strong arm on the road. {} has reason to think {} may not be let go in peace.", name,
                             e ? ", of " + e->name + "," : std::string{}, holdTitle(j.dest), cap(they), they);
        break;
    case JobPlan::Fetch:
    case JobPlan::Parts: {
        std::string why;
        for (const auto* list : { &data_.jobs.supplies, &data_.jobs.parts })
            for (const auto& w : *list)
                if (w.item == j.goods) why = w.why;
        n.heading = t.plan == JobPlan::Fetch ? "Supplies Wanted" : pick({ "Hunters and Trappers", "Wanted, and Well Paid For" });
        n.body = std::format("{}{} in {} will buy {}: {}. Payment on delivery.", giver ? giver->displayName() : by, e ? ", for " + e->name + "," : std::string{}, holdTitle(j.hold), j.goodsName, why);
        break;
    }
    case JobPlan::Parcel:
        n.heading = "Carrier Wanted";
        n.body = std::format("{} in {} has {} for {} in {}. It must arrive unopened.", by, holdTitle(j.meetHold.empty() ? j.hold : j.meetHold), j.goodsName, name, holdTitle(j.hold));
        break;
    default:
        n.heading = cap(t.name);
        n.body = std::format("{} pay whoever will {}.", cap(by), jobText(j));
        if (t.objective == JobObjective::Clear) {
            n.heading = "Roads to Be Cleared";
            n.body = std::format("{} offer a reward for the clearing of {} in {}.", cap(by), camp, holdTitle(j.hold));
        } else if (t.objective == JobObjective::Kill) {
            n.heading = "Bounty";
            n.body = std::format("{} offer a bounty on {}, last heard of in {}.", cap(by), name, holdTitle(j.hold));
        }
    }
    return n;
}

// Two or three pieces of work for the back of an issue. Drawn from the issue's own dice, so that printing a paper never
// changes how the rest of the world unfolds.
void World::postNotices(Issue& is) {
    if (!data_.jobs.loaded || historyMode_ || data_.jobs.types.empty()) return;
    const Paper* paper = nullptr;
    for (const auto& p : papers())
        if (is.paper == p.key) paper = &p;
    if (!paper || paper->holds.empty()) return;
    const std::string hold = paper->holds.front();
    const Rng kept = rng_;
    printing_ = true;
    rng_ = Rng(mix(seed_ ^ hashOf(is.paper) ^ mix(static_cast<std::uint64_t>(is.number))), 0x6e6f7469636573ULL);

    OutfitId guard = kNoOutfit;  // the hold's own people
    for (const auto& o : outfits_)
        if (o.present() && o.key.starts_with("hold_") && !o.holds.empty() && o.holds.front() == hold) guard = o.id;
    if (guard == kNoOutfit && hold == "Solstheim")
        if (const Outfit* o = outfitByKey("redoran"); o && o->present()) guard = o->id;

    const auto post = [&](PlayerJob j, const JobType& t, int extra) {
        if (j.difficulty <= 0) j.difficulty = weighJob(j, t);
        if (j.reward <= 0 && !priceJob(j, t, extra)) return false;
        j.state = JobState::Posted;
        j.fromPaper = true;
        j.paper = paper->name;
        j.offered = is.hour;
        j.presented = true;
        j.id = nextNoticeId_++;
        is.notices.push_back(noticeFor(j, t));
        playerJobs_.push_back(std::move(j));
        return true;
    };
    // Whoever of the hold's own people would put this in the paper.
    const auto asker = [&](JobPlan plan) {
        return jobPerson([&](const Person& p) {
            if (personHold(p) != hold || !askable(p) || p.outfit != kNoOutfit) return false;
            if (std::ranges::any_of(playerJobs_, [&](const PlayerJob& k) { return k.client == p.id && (k.state == JobState::Active || k.state == JobState::Offered || k.state == JobState::Posted); })) return false;
            if (jobsNeedPlaceable && !(p.townlife.resident() && !p.townlife.wanders) && p.gameBase == 0) return false;
            switch (plan) {
            case JobPlan::Hunt: return p.trade.find("labour") != std::string::npos || p.trade.find("farm") != std::string::npos || p.trade.find("miner") != std::string::npos || sellsTo(p.trade, "market") || sellsTo(p.trade, "hunter");
            case JobPlan::Bodyguard: return p.trade == "gentry" || p.trade == "scholar" || sellsTo(p.trade, "market");
            case JobPlan::Parts: return sellsTo(p.trade, "market") || sellsTo(p.trade, "inn") || sellsTo(p.trade, "scholar") || sellsTo(p.trade, "hunter") || sellsTo(p.trade, "temple");
            case JobPlan::Fetch: return sellsTo(p.trade, "market") || sellsTo(p.trade, "inn") || sellsTo(p.trade, "smithy") || sellsTo(p.trade, "temple") || sellsTo(p.trade, "hunter");
            case JobPlan::Parcel: return sellsTo(p.trade, "market") || sellsTo(p.trade, "smithy") || p.trade == "gentry" || p.trade == "scholar";
            case JobPlan::Assassinate: return p.trade != "beggar" && p.trade != "pilgrim" && p.temper != Temper::Loyal;
            default: return true;
            }
        });
    };
    const auto tryOne = [&](const std::string& key) {
        const JobType* t = data_.jobs.type(key);
        if (!t) return false;
        PlayerJob j;
        j.type = key;
        int extra = 0;
        if (t->plan == JobPlan::None) {  // the hold's old kinds of work: bounties, camps
            if (guard == kNoOutfit) return false;
            auto made = makeOutfitJob(guard, key);
            return made && post(std::move(*made), *t, 0);
        }
        // Who asks: the hold (or, for a camp, whoever holds one), or one of its people.
        bool people = false;
        switch (t->plan) {
        case JobPlan::Assassinate:
        case JobPlan::Parts:
        case JobPlan::Parcel: people = true; break;
        case JobPlan::Hunt: people = guard == kNoOutfit || rng_.chance(0.4f); break;
        case JobPlan::Fetch:
        case JobPlan::Bodyguard:
        case JobPlan::Rescue: people = guard == kNoOutfit || rng_.chance(0.5f); break;
        default: break;
        }
        if (people) {
            j.client = j.giver = asker(t->plan);
            if (j.client == kNoPerson) return false;
        } else if (t->plan == JobPlan::Defend || t->plan == JobPlan::Assault) {
            std::vector<OutfitId> who;
            for (const auto& o : outfits_)
                if (o.present() && !outlawOutfit(o.id) && lawfulOutfit(o.id) && jobsOf(o.id).playerOffers.contains(key) &&
                    (o.id == guard || o.holds.empty() || std::ranges::find(o.holds, hold) != o.holds.end()))
                    who.push_back(o.id);
            if (who.empty()) return false;
            j.employer = rng_.pick(who);
        } else {
            j.employer = guard;
        }
        if (j.employer != kNoOutfit) j.giver = jobGiver(j.employer);
        if (!planJob(j, *t, hold, extra)) return false;
        return post(std::move(j), *t, extra);
    };

    std::vector<std::pair<std::string, float>> bag{ { "creature_hunt", 3.0f }, { "creature_parts", 1.4f }, { "supply_fetch", 1.4f }, { "parcel", 1.4f }, { "hostage_rescue", 1.3f },
                                                    { "bodyguard", 1.2f },     { "defend_camp", 1.0f },    { "assault_camp", 0.7f },   { "assassination", 0.8f }, { "bounty", 0.9f }, { "clear_camp", 0.9f } };
    const int want = rng_.range(J::kNoticesMin, J::kNoticesMax);
    while (static_cast<int>(is.notices.size()) < want && !bag.empty()) {
        std::vector<float> w;
        for (const auto& b : bag) w.push_back(b.second);
        const std::size_t i = rng_.weighted(w);
        const std::string key = bag[i].first;
        bag.erase(bag.begin() + static_cast<std::ptrdiff_t>(i));
        tryOne(key);
    }
    rng_ = kept;
    printing_ = false;
}

// ---- taking it on -------------------------------------------------------------------------------------------------------

// Accepted, however it came to him: the clock runs, what he needs is in his hands, and a raid has its hour. False (with
// what to tell him): it can't be done any more.
bool World::startJob(PlayerJob& j, std::string* why) {
    const JobType* t = data_.jobs.type(j.type);
    if (!t) return false;
    const auto no = [&](std::string text) {
        if (why) *why = std::move(text);
        j.state = JobState::Expired;
        return false;
    };
    const std::string boss = jobBoss(j);
    for (PersonId id : { j.targetPerson, j.escortee, j.client })
        if (const Person* p = person(id); id != kNoPerson && (!p || !p->active())) return no("Word is you are too late: there is nothing left to be done about it.");
    j.deadline = now_ + std::int64_t{ J::kJobDeadlineDays } * kHoursPerDay;
    if (t->plan == JobPlan::Hunt && j.pack == 0 && j.targetPlace >= 0 && jobHooks_.cleared && jobHooks_.cleared(data_.jobs.places[static_cast<std::size_t>(j.targetPlace)].form))
        return no("Somebody has been there before you. The place is empty.");
    if (t->objective == JobObjective::Clear && t->plan == JobPlan::None && jobHooks_.cleared) {
        const std::string form = j.targetCamp >= 0 ? camps_[static_cast<std::size_t>(j.targetCamp)].form : j.targetPlace >= 0 ? data_.jobs.places[static_cast<std::size_t>(j.targetPlace)].form : std::string{};
        if (!form.empty() && jobHooks_.cleared(form)) return no("Somebody has been there before you. The place is empty.");
    }
    if (t->plan == JobPlan::Defend || t->plan == JobPlan::Assault) {
        const bool defend = t->plan == JobPlan::Defend;
        const Outfit* e = outfit(j.employer);
        const Camp& c = camps_[static_cast<std::size_t>(std::max(0, j.targetCamp))];
        if (!e || j.targetCamp < 0 || c.holder != (defend ? e->id : j.foe) || (!defend && !c.clears) || c.clearedUntil > now_ || fortNotTheirs(c)) return no("The camp has changed hands since. They no longer need you.");
        // The evening of the day after tomorrow, or the one after: time to get there.
        const int hour = static_cast<int>(now_ % kHoursPerDay);
        const std::int64_t lead = std::int64_t{ rng_.range(2, 3) } * kHoursPerDay + (19 - hour);
        const auto id = planRaid(defend ? j.foe : e->id, defend ? e->id : j.foe, RaidMotive::War, RaidTarget::Camp, j.targetCamp, lead);
        Raid* r = id ? raidOf(*id) : nullptr;
        if (!r) return no("The attack has been put off. They no longer need you.");
        j.raid = *id;
        r->askedPlayer = true;
        r->side = defend ? RaidSide::Defend : RaidSide::Raid;
        learnRaid(*id, RaidSource::Asked);
        if (const PlannedEvent* ev = plannedEvent(*id)) j.deadline = ev->until + 3;
    }
    j.state = JobState::Active;
    j.presented = true;
    if (j.stage >= 0) {
        if (!j.goods.empty() && t->objective == JobObjective::Deliver) payouts_.push_back({ j.id, 0, j.goods, std::format("{} hands you {}.", cap(boss), j.goodsName), j.goodsCount });
        else if (!t->carry.empty()) payouts_.push_back({ j.id, 0, t->carry, std::format("{} hands you {}.", cap(boss), t->carryName), t->carryCount });  // what he is to deliver or plant
        if (t->plan == JobPlan::Assassinate) jobLetter(j);
        if (j.escortee != kNoPerson && j.escortee == j.client) j.markPlaced = std::max<std::int64_t>(1, now_);  // he is right here
    }
    return true;
}

PostedAnswer World::takePostedJob(JobId id) {
    PostedAnswer a;
    int busy = 0;
    for (const auto& j : playerJobs_) busy += j.state == JobState::Active && j.fromPaper;
    for (auto& j : playerJobs_) {
        if (j.id != id) continue;
        if (j.state != JobState::Posted) {
            a.text = j.state == JobState::Active ? "You have already taken this on." : "This work is no longer to be had.";
            return a;
        }
        if (busy >= J::kMaxPaperJobs) {
            a.text = std::format("You already have {} pieces of work from the papers. Finish one first.", number(busy));
            return a;
        }
        // Since it was printed the player may have been given the same lair, camp or person by somebody else.
        if (std::ranges::any_of(playerJobs_, [&](const PlayerJob& k) {
                return k.id != j.id && k.state == JobState::Active &&
                       ((j.targetPerson != kNoPerson && k.targetPerson == j.targetPerson) || (j.escortee != kNoPerson && k.escortee == j.escortee) ||
                        (j.targetCamp >= 0 && k.targetCamp == j.targetCamp) || (j.targetPlace >= 0 && k.targetPlace == j.targetPlace));
            })) {
            j.state = JobState::Expired;
            a.text = "You are about this already, for somebody else.";
            return a;
        }
        if (!startJob(j, &a.text)) {
            if (a.text.empty()) a.text = "This work is no longer to be had.";
            return a;
        }
        const JobType& t = *data_.jobs.type(j.type);
        a.ok = true;
        if (j.client != kNoPerson) personalCooldown_[j.client] = now_ + std::int64_t{ J::kPersonalCooldownDays } * kHoursPerDay;
        const JobView v = [&] { JobView x = viewOf(j); dressJob(j, x); return x; }();
        a.text = std::format("Added to your jobs. {}", v.objectiveText);
        // A crime is kept out of the book: nobody saw what he answered.
        log(EventKind::PlayerDeed, t.outlaw ? std::string("You answered a notice in the paper.") : std::format("You answered a notice in {}: {}, for {} septims.", j.paper.empty() ? "the paper" : j.paper, jobText(j), j.reward),
            { t.outlaw ? kNoPerson : j.giver }, j.employer, kNoOutfit, jobHold(j), true);
        return a;
    }
    a.text = "This work is no longer to be had.";
    return a;
}

bool World::trackJob(JobId id, bool on) {
    int shown = 0;
    for (const auto& j : playerJobs_) shown += j.id != id && j.state == JobState::Active && j.tracked;
    if (on && shown >= J::kJournalSlots) return false;  // every quest of the mod's shows a running job
    for (auto& j : playerJobs_)
        if (j.id == id && j.state == JobState::Active) {
            j.tracked = on;
            return true;
        }
    return false;
}

std::string World::postedState(JobId id) const {
    for (const auto& j : playerJobs_)
        if (j.id == id) return j.state == JobState::Posted ? "open" : j.state == JobState::Active ? "taken" : j.state == JobState::Done ? "done" : "gone";
    return "gone";
}

// Old notices come down: the work is done by someone else, or nobody.
void World::noticesDaily() {
    for (auto& j : playerJobs_)  // the mod that brought the beast is gone: nothing left to hunt, and nobody to blame
        if (j.state == JobState::Active && !j.creature.empty() && !data_.jobs.creature(j.creature)) j.state = JobState::Expired;
    std::erase_if(playerJobs_, [&](const PlayerJob& j) { return j.fromPaper && (j.state == JobState::Expired || (j.state == JobState::Posted && now_ - j.offered > std::int64_t{ J::kNoticeDays } * kHoursPerDay)) && !j.deadline; });
}

// ---- on the way ---------------------------------------------------------------------------------------------------------

// The one who placed the notice says nothing aloud that could be repeated: he hands over a letter with the name in it.
void World::jobLetter(const PlayerJob& j) {
    const Person* p = person(j.targetPerson);
    if (!p) return;
    const Outfit* o = outfit(p->outfit);
    const std::string body = std::format(
        "The name is {}.\n\nA {} {}{}, {}. You will find {} in {}.\n\nI do not care how it is done, so long as it is done {}, and so long as my name is never joined to it. {} septims when I hear the bell. Burn this.\n",
        p->displayName(), std::string(toString(p->race)), p->female ? "woman" : "man", o ? std::format(", of {}", o->name) : std::string{},
        std::format("{} winters old", p->age(dateOf(now_).year)), p->female ? "her" : "him", holdTitle(j.hold), deadlineText(j.deadline), j.reward);
    Letter& l = post(LetterKind::Note, j.giver, "A letter, handed to you unsigned", body);
    l.arrives = now_;
    l.arrived = l.collected = true;
}

// Spoken with, where a job was waiting for just that. True: it was used.
bool World::jobFirstMet(PlayerJob& j, const JobType& t, PersonId who) {
    if (t.plan == JobPlan::Rescue || t.plan == JobPlan::Extract) {
        if (j.escortee != who) return false;
        j.stage = 0;
        j.markPlaced = std::max<std::int64_t>(1, now_);
        const Person* p = person(who);
        log(EventKind::PlayerDeed, std::format("You found {} at {}.", p ? p->displayName() : std::string("the captive"), camps_[static_cast<std::size_t>(j.targetCamp)].name), { who }, j.employer, j.foe, j.hold, true);
        payouts_.push_back({ j.id, 0, {}, std::format("{} is with you now. Bring {} to a town in {}.", p ? p->displayName() : std::string("The captive"), p && p->female ? "her" : "him", holdTitle(j.dest)), 0 });
        return true;
    }
    if (j.giver != who) return false;
    j.stage = 0;
    j.markPlaced = 0;
    const Person* g = person(who);
    const std::string name = g ? g->displayName() : std::string("Your contact");
    if (t.plan == JobPlan::Assassinate) {
        jobLetter(j);
        payouts_.push_back({ j.id, 0, {}, std::format("{} hands you a letter without a word. It is with your letters.", name), 0 });
    } else if (t.plan == JobPlan::Parcel) {
        payouts_.push_back({ j.id, 0, j.goods, std::format("{} hands you {}.", name, j.goodsName), j.goodsCount });
    } else if (t.plan == JobPlan::Bodyguard) {
        j.markPlaced = std::max<std::int64_t>(1, now_);
        payouts_.push_back({ j.id, 0, {}, std::format("{} will follow you. Keep {} alive as far as {}.", name, g && g->female ? "her" : "him", holdTitle(j.dest)), 0 });
    }
    return true;
}

std::vector<HuntPack> World::huntPacks() const {
    std::vector<HuntPack> out;
    for (const auto& j : playerJobs_) {
        if (j.state != JobState::Active || j.pack <= 0 || j.packLeft <= 0) continue;
        const CreatureKind* c = data_.jobs.creature(j.creature);
        if (c) out.push_back({ j.id, c->form, c->name, j.pack, j.packLeft, j.world, j.x, j.y, j.z });
    }
    return out;
}

void World::packCounted(JobId id, int left) {
    for (auto& j : playerJobs_) {
        if (j.id != id || j.state != JobState::Active || j.pack <= 0 || left >= j.packLeft) continue;
        j.packLeft = std::max(0, left);
        if (j.packLeft == 0) playerObjectiveDone(j);
        return;
    }
}

void World::jobGoods(JobId id, bool ready) {
    for (auto& j : playerJobs_)
        if (j.id == id) j.ready = ready;
}

std::vector<JobCaptive> World::jobCaptives(const std::string& location) const {
    std::vector<JobCaptive> out;
    for (const auto& j : playerJobs_) {
        if (j.state != JobState::Active || j.stage >= 0 || j.location != location) continue;
        const JobType* t = data_.jobs.type(j.type);
        if (!t || (t->plan != JobPlan::Rescue && t->plan != JobPlan::Extract)) continue;
        const Outfit* h = outfit(j.foe);
        out.push_back({ j.id, j.escortee, t->plan == JobPlan::Extract, h ? h->key : std::string{} });
    }
    return out;
}

// The player struck the one he came for. A slip is forgiven twice; the third time he is nobody to follow.
std::string World::escortStruck(PersonId who) {
    for (auto& j : playerJobs_) {
        if (j.state != JobState::Active || j.escortee != who) continue;
        const JobType* t = data_.jobs.type(j.type);
        const Person* p = person(who);
        if (!t || !p || (t->plan != JobPlan::Extract && t->plan != JobPlan::Rescue && t->plan != JobPlan::Bodyguard)) continue;
        if (++j.hurt < J::kEscortHits) return std::format("Careful! That was {}. {} will not take much more of it from you.", p->displayName(), p->female ? "She" : "He");
        j.state = JobState::Failed;
        jobLetDown(j);
        log(EventKind::JobFailed, std::format("{} would not go another step with you, after what you did, and the {} for {} came to nothing.", p->displayName(), t->name, jobBoss(j)), { who }, j.employer, kNoOutfit, j.hold, true);
        return std::format("{} has had enough of you. The {} has failed.", p->displayName(), t->name);
    }
    return {};
}

// A raid the player was hired for is over.
void World::jobRaidOver(const Raid& r, const PlannedEvent& e, RaidEnd how, bool byPlayer) {
    for (auto& j : playerJobs_) {
        if (j.raid != r.event || !j.raid || j.state != JobState::Active) continue;
        const JobType* t = data_.jobs.type(j.type);
        if (!t) continue;
        const bool defend = t->plan == JobPlan::Defend;
        const bool fought = byPlayer || r.playerKills > 0 || r.playerKillsDefenders > 0 ||
                            (r.reported && !r.lastReport.playerLeft) ||  // he stood there to the end of it, whoever struck the blows
                            (r.reported && (defend ? r.lastReport.raidersKilledByPlayer : r.lastReport.defendersKilledByPlayer) > 0);
        const bool won = defend ? how == RaidEnd::Repelled || (how != RaidEnd::Success && byPlayer) : how == RaidEnd::Success;
        const std::string boss = jobBoss(j);
        if (won && fought) {
            playerObjectiveDone(j);
        } else if (how == RaidEnd::Foiled || how == RaidEnd::CalledOff) {
            j.state = JobState::Expired;
            log(EventKind::PlayerDeed, std::format("The attack on {} never came, and {} had no more need of you.", e.spot.name, boss), {}, j.employer, j.foe, j.hold, true);
        } else {
            j.state = JobState::Failed;
            if (!fought) jobLetDown(j);  // he was not there; a fight lost at their side is held against nobody
            log(EventKind::JobFailed, fought ? std::format("You fought beside {} at {}, and lost.", boss, e.spot.name) : std::format("{} looked for you at {}, and you were not there.", cap(boss), e.spot.name), {},
                j.employer, j.foe, j.hold, true);
        }
        return;
    }
}

// He took the work and let them down: standing with an outfit, a grudge with a person.
void World::jobLetDown(PlayerJob& j) {
    if (Outfit* e = outfit(j.employer)) {
        if (jobHooks_.standingDelta) jobHooks_.standingDelta(e->id, J::kFailStanding);
        else e->playerHeat = std::min(100.0f, e->playerHeat + J::kFailHeat);
    } else if (Person* c = person(j.client); c && c->active()) {
        c->grudge += J::kPersonalFailGrudge * settings_.grudgeScale;
        c->memories.push_back({ now_, "you let me down", 0.5f });
        updateHate(*c);
    }
}

// What the player should know of the job's course, beside what the objective says.
std::vector<std::string> World::plannedNotes(const PlayerJob& j) const {
    std::vector<std::string> out;
    const JobType* t = data_.jobs.type(j.type);
    if (!t || j.state != JobState::Active) return out;
    if (j.fromPaper && !j.paper.empty()) out.push_back(std::format("From a notice in {}.", j.paper));
    if (!j.from.empty()) out.push_back(std::format("Asked of you on the road by {}.", j.from));
    if (const Lost* l = lostFor(j.id)) out.push_back(std::format("{} went missing there. Alive, he is worth all of the pay.", l->name));
    if (const Rival* r = rivalFor(j.id); r && r->known)
        out.push_back(r->shared ? std::format("You share this work with {}.", r->name) : r->sawProof ? std::format("{} have done it already, and are on their way to be paid.", r->name) : std::format("{} are after this work too.", r->name));
    // Who has to be found, and where he lives: whoever is not the one the card is about.
    const auto where = [&](PersonId id) {
        const Person* p = person(id);
        if (!p) return;
        const char* he = p->female ? "She" : "He";
        if (p->outfit == kNoOutfit && p->townlife.resident()) out.push_back(std::format("{} is {}{} in {}. Look for {} in the streets by day, or at the inn in the evening.", p->displayName(), p->trade.starts_with("out of") || p->trade == "gentry" ? "" : p->trade.find_first_of("aeiou") == 0 ? "an " : "a ", p->trade, p->townlife.town, p->female ? "her" : "him"));
        else if (jobAwaited(j) == id) out.push_back(std::format("{} is somewhere in {}. Stay out of doors there for a couple of hours and {} will cross your path.", p->displayName(), holdTitle(jobHold(j)), p->female ? "she" : "he"));
        else if (!j.goods.empty() && t->objective == JobObjective::Fetch) out.push_back(std::format("{} will find you in {} once you have it all.", he, holdTitle(j.hold)));
    };
    switch (t->plan) {
    case JobPlan::Hunt:
        if (j.pack > 0) out.push_back(j.packLeft < j.pack ? std::format("{} of {} are left.", cap(number(j.packLeft)), number(j.pack)) : j.pack == 1 ? std::string("It was seen alone.") : std::format("{} were counted.", cap(number(j.pack))));
        break;
    case JobPlan::Assassinate:
        if (j.stage < 0) where(j.giver);
        else out.push_back("The name is in the letter you were given. It is with your letters.");
        out.push_back(j.stage < 0 ? "Nobody hides an honest errand. If it is a crime and known for your work, people will think the less of you."
                                  : "This is murder. If it is known for your work, people will think the less of you.");
        break;
    case JobPlan::Rescue:
        if (j.stage < 0) out.push_back("Deal with the guards first. No one can be led out in the middle of a fight.");
        break;
    case JobPlan::Extract:
        if (j.stage < 0) out.push_back("Your contact is dressed as one of them and will not raise a hand to you. Watch where you strike.");
        else if (j.hurt > 0) out.push_back("You have struck your contact already. It will not be forgiven again and again.");
        break;
    case JobPlan::Bodyguard:
        if (j.stage < 0) where(j.giver);
        break;
    case JobPlan::Fetch:
    case JobPlan::Parts:
        out.push_back(j.ready ? std::format("You have {}.", j.goodsName) : std::format("You do not have {} yet.", j.goodsName));
        where(j.targetPerson);
        break;
    case JobPlan::Parcel: where(j.stage < 0 ? j.giver : j.targetPerson); break;
    default: break;
    }
    return out;
}

void World::plannedToJson(const PlayerJob& j, nlohmann::json& o) const {
    if (j.tracked) o["trk"] = true;
    if (j.difficulty > 0) o["dif"] = std::round(j.difficulty * 1000.0f) / 1000.0f;
    if (j.fromPaper) o["paper"] = j.paper;
    if (!j.from.empty()) o["from"] = { j.from, j.place, j.fromSquad };
    if (!j.meetHold.empty()) o["meet"] = j.meetHold;
    if (!j.creature.empty()) o["beast"] = j.creature;
    if (j.pack) o["pack"] = { j.pack, j.packLeft, j.world, j.nearTown, j.x, j.y, j.z };
    if (!j.goods.empty()) o["goods"] = { j.goods, j.goodsName, j.goodsCount };
    if (j.raid) o["raid"] = j.raid;
    if (j.foe != kNoOutfit) o["foe"] = j.foe;
    if (j.townOnly) o["town"] = true;
    if (j.itemGiven) o["given"] = true;
    if (j.hurt) o["hurt"] = j.hurt;
}

void World::plannedFromJson(PlayerJob& j, const nlohmann::json& o, const std::function<OutfitId(OutfitId)>& map) const {
    j.tracked = o.value("trk", j.slot >= 0);  // before this was the player's to choose, every job was in the quest log
    j.difficulty = o.value("dif", 0.0f);
    j.fromPaper = o.contains("paper");
    j.paper = o.value("paper", "");
    if (const auto it = o.find("from"); it != o.end()) j.from = it->at(0).get<std::string>(), j.place = it->at(1).get<std::string>(), j.fromSquad = it->at(2).get<std::uint32_t>();
    j.meetHold = o.value("meet", "");
    j.creature = o.value("beast", "");
    if (auto it = o.find("pack"); it != o.end() && it->is_array() && it->size() == 7) {
        j.pack = (*it)[0];
        j.packLeft = (*it)[1];
        j.world = (*it)[2];
        j.nearTown = (*it)[3];
        j.x = (*it)[4];
        j.y = (*it)[5];
        j.z = (*it)[6];
    }
    if (auto it = o.find("goods"); it != o.end() && it->is_array() && it->size() == 3) {
        j.goods = (*it)[0];
        j.goodsName = (*it)[1];
        j.goodsCount = (*it)[2];
    }
    j.raid = o.value("raid", 0u);
    j.foe = map(o.value("foe", kNoOutfit));
    j.townOnly = o.value("town", false);
    j.itemGiven = o.value("given", false);
    j.hurt = o.value("hurt", 0);
}

}  // namespace gb
