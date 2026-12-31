// Squads that make war (docs/DESIGN.md "A-Life: squads that react"): war bands march on camps and take them, land won or
// lost brings an outfit men or costs it some, friends hurry to a fight, wolves and robbers come to the dead.
//
// A march is a planned raid (world_raids.cpp) whose raiders are a real squad on the road: the raid's place, window, live
// fight and help offers are the raids' own; here is only who goes where, and what becomes of the band.
// All rolls are A-Life's own (alifeRng_).
#include "gb/world.h"

#include "gb/calendar.h"
#include "rules_alife.h"
#include "rules_raids.h"

#include <algorithm>
#include <cmath>
#include <format>

namespace gb {

namespace A = rules::alife;
namespace R = rules::raids;

namespace {

float dist2d(const GraphPoint& a, const GraphPoint& b) { return std::hypot(a.x - b.x, a.y - b.y); }

std::string cap(std::string s) {
    if (!s.empty()) s[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(s[0])));
    return s;
}

}  // namespace

// ---- land ---------------------------------------------------------------------------------------------------------------

// The data names a camp's first holder by key, apart from the camp (WorldData::campHolders).
OutfitId World::campFirst(const std::string& location) const {
    for (std::size_t i = 0; i < data_.camps.size() && i < data_.campHolders.size(); ++i)
        if (data_.camps[i].location == location)
            for (const auto& o : outfits_)
                if (o.key == data_.campHolders[i]) return o.id;
    return kNoOutfit;
}

int World::landStart(OutfitId id) const {
    const Outfit* o = outfit(id);
    return o ? static_cast<int>(std::ranges::count(data_.campHolders, o->key)) : 0;
}

int World::landNow(OutfitId id) const {
    int n = 0;
    for (const auto& c : camps_) n += c.holder == id;
    for (const auto& [key, sh] : siteHolds_) {
        if (!sh.taken || !sh.squad) continue;
        const Squad* s = squad(sh.squad);
        if (!s || s->outfit != id) continue;
        const std::string& loc = data_.alife.graphs[key.first].sites[static_cast<std::size_t>(key.second)].location;
        n += std::ranges::none_of(camps_, [&](const Camp& c) { return c.location == loc && c.holder == id; });
    }
    return n;
}

// More ground than it began with brings an outfit men; less costs it some. Both within limits, so nobody swallows Skyrim.
void World::landDaily() {
    if (!settings_.alife.landMatters) return;
    for (auto& o : outfits_) {
        if (!o.present() || o.power() || o.lastStand() || o.menCap <= 0) continue;
        const int start = landStart(o.id);
        if (start <= 0) continue;
        const int won = landNow(o.id) - start;
        if (won == 0) continue;
        bool told = false;
        if (won > 0) {
            const int most = o.menCap + std::min(A::kLandMenMax, won * A::kLandMenPer);
            if (o.men < most && o.money >= A::kLandCost && alifeRng_.chance(std::min(A::kLandRecruitMax, A::kLandRecruit * static_cast<float>(won)))) {
                o.money -= A::kLandCost;
                ++o.men;
                told = true;
            }
        } else {
            const int least = std::max(o.wipe.floorMen, static_cast<int>(static_cast<float>(o.menCap) * A::kLandKeep));
            if (o.men > least && alifeRng_.chance(std::min(A::kLandLeaveMax, A::kLandLeave * static_cast<float>(-won)))) {
                --o.men;
                told = true;
            }
        }
        if (!told) continue;
        auto [it, first] = landTold_.try_emplace(o.key, now_);
        if (!first && now_ - it->second < std::int64_t{ A::kLandNewsDays } * kHoursPerDay) continue;
        it->second = now_;
        const std::string hold = o.holds.empty() ? std::string{} : o.holds.front();
        const int n = std::abs(won);
        alifeNotable(won > 0 ? std::format("Men are joining {}: they hold {} more than they began with.", o.name, n == 1 ? "a camp" : std::format("{} camps", n))
                             : std::format("Men are leaving {}: they have lost {}.", o.name, n == 1 ? "a camp" : std::format("{} camps", n)),
                     o.id, hold);
    }
}

// ---- marches ------------------------------------------------------------------------------------------------------------

const Squad* World::marchSquad(std::uint32_t raid) const {
    if (!raid) return nullptr;
    for (const auto& s : squads_) {
        const SquadKind* k = data_.alife.kind(s.kind);
        if (s.raid == raid && k && k->role == SquadRole::WarBand) return &s;
    }
    return nullptr;
}

// From the hour of the attack on the fight is the raid's own (raidStage places both sides).
bool World::marchHidden(const Squad& s) const {
    if (!s.raid) return false;
    const SquadKind* k = data_.alife.kind(s.kind);
    if (!k || k->role != SquadRole::WarBand) return true;  // a raid party: a record only
    const PlannedEvent* e = plannedEvent(s.raid);
    return !e || e->state != PlannedState::Planned || now_ >= e->from;
}

void World::marchesDaily() {
    if (!settings_.alife.marches || !alifeRoleOn(SquadRole::WarBand) || !raidsOn()) return;
    if (!alifeRng_.chance(std::min(1.0f, A::kMarchChance * settings_.raids.rate))) return;
    struct Pick {
        SquadId squad;
        int camp, home, site;
        float weight;
    };
    std::vector<Pick> picks;
    std::set<std::uint8_t> busy;  // a world with a march under way
    for (const auto& s : squads_)
        if (s.raid && marchSquad(s.raid) == &s) busy.insert(s.world);
    for (const auto& s : squads_) {
        const SquadKind* k = data_.alife.kind(s.kind);
        if (!k || k->role != SquadRole::WarBand || !k->marches || s.online || s.battle || s.raid || busy.contains(s.world) || !alifeAtHome(s)) continue;
        if (static_cast<int>(s.members.size()) < A::kMarchMenMin || s.morale < 0.7f) continue;
        float health = 0;
        for (const auto& m : s.members) health += m.health;
        if (health < 0.7f * static_cast<float>(s.members.size())) continue;
        const Outfit* a = outfit(s.outfit);
        if (!a || !mayRaid(*a)) continue;
        const int start = landStart(a->id), mine = landNow(a->id);
        if (mine >= start + A::kLandOver) continue;
        const WorldGraph& g = data_.alife.graphs[s.world];
        const GraphPoint from = squadPos(s);
        for (std::size_t i = 0; i < camps_.size(); ++i) {
            const Camp& c = camps_[i];
            const Outfit* t = outfit(c.holder);
            // Never the last ground of anyone (world_squadlife.cpp marchMay), never the seat of one it is not at war with.
            if (!t || !marchMay(*a, static_cast<int>(i))) continue;
            const int theirs = landStart(t->id), left = landNow(t->id) - 1;
            if (treasuryCamp(t->id) == static_cast<int>(i) && !warBetween(a->id, t->id)) continue;
            const auto it = g.siteOf.find(c.location);
            if (it == g.siteOf.end() || g.sites[static_cast<std::size_t>(it->second)].location != c.location || alifeSiteBusy(s.world, it->second)) continue;
            if (std::ranges::any_of(playerJobs_, [&](const PlayerJob& j) { return j.state == JobState::Active && j.location == c.location; })) continue;
            const float d = dist2d(g.nodes[g.sites[static_cast<std::size_t>(it->second)].node].p, from);
            if (d < A::kMarchMin || d > A::kMarchRange) continue;
            float w = 40000.0f / (20000.0f + d);
            if (campFirst(c.location) == a->id) w *= 3.0f;  // it was theirs
            if (mine < start) w *= 1.5f;
            if (mine > start) w *= 0.6f;
            if (left + 1 > theirs) w *= 1.5f;  // whoever grew too big makes enemies
            if (warBetween(a->id, t->id)) w *= 1.5f;
            picks.push_back({ s.id, static_cast<int>(i), s.home, it->second, w });
        }
    }
    if (picks.empty()) return;
    std::vector<float> w;
    for (const auto& p : picks) w.push_back(p.weight);
    const Pick p = picks[alifeRng_.weighted(w)];
    marchSend(*squadMut(p.squad), p.camp, p.site);
}

// A raid of the band's own for that camp, at the first dark hour it can be there.
bool World::marchSend(Squad& band, int camp, int site) {
    Squad* s = &band;
    const WorldGraph& g = data_.alife.graphs[s->world];
    std::vector<std::uint32_t> path;
    float cost = 0;
    if (!alifePath(s->world, s->at, g.sites[static_cast<std::size_t>(site)].node, path, &cost)) return false;
    std::int64_t lead = static_cast<std::int64_t>(std::ceil(cost / alifeSpeed(*s))) + A::kMarchSpare;
    for (int i = 0; i < kHoursPerDay; ++i, ++lead)  // they strike between dusk and dawn
        if (const int h = dateOf(now_ + lead).hour; h >= 21 || h <= 5) break;
    const OutfitId target = camps_[static_cast<std::size_t>(camp)].holder;
    const auto id = planRaid(s->outfit, target, RaidMotive::Ground, RaidTarget::Camp, camp, lead);
    if (!id) return false;
    alifeRaidsSent_.insert(*id);  // no second party for it
    s->raid = *id;
    s->startSize = static_cast<int>(s->members.size());
    if (PlannedEvent* e = plannedEvent(*id)) e->unnamed = static_cast<int>(s->members.size());
    if (raidMember(s->outfit)) learnRaid(*id, RaidSource::Scouts);  // his own people tell him
    marchGoal(*s);
    return true;
}

// Home until it is time to go, then to a spot short of the camp, then there until the hour.
bool World::marchGoal(Squad& s) {
    const PlannedEvent* e = plannedEvent(s.raid);
    if (!e || e->state != PlannedState::Planned) {
        s.raid = 0;
        return false;
    }
    const WorldGraph& g = data_.alife.graphs[s.world];
    const auto it = g.siteOf.find(e->spot.location);
    if (it == g.siteOf.end()) {
        s.raid = 0;
        return false;
    }
    const std::uint32_t end = g.sites[static_cast<std::size_t>(it->second)].node;
    const GraphPoint camp = g.nodes[end].p;
    if (dist2d(squadPos(s), camp) < A::kMarchGather * 1.8f) {  // there: they wait for the hour
        alifeSetGoal(s, SquadGoal::Hold, -1, kNoNode, static_cast<int>(std::max<std::int64_t>(1, e->until - now_)));
        s.target = it->second;
        return true;
    }
    std::vector<std::uint32_t> path;
    float cost = 0;
    if (!alifePath(s.world, s.at, end, path, &cost)) return false;
    const double hours = cost / alifeSpeed(s);
    const std::int64_t wait = e->from - now_ - static_cast<std::int64_t>(std::ceil(hours)) - A::kMarchSpare;
    if (wait > 0 && alifeAtHome(s)) {
        alifeSetGoal(s, SquadGoal::Hold, -1, kNoNode, static_cast<int>(wait));
        return true;
    }
    std::uint32_t gather = path.empty() ? s.at : path.front();
    for (std::uint32_t n : path) {
        if (dist2d(g.nodes[n].p, camp) < A::kMarchGather) break;
        gather = n;
    }
    alifeSetGoal(s, SquadGoal::March, -1, gather);
    s.target = it->second;
    return true;
}

void World::marchHourly(Squad& s) {
    Raid* r = raidOf(s.raid);
    PlannedEvent* e = plannedEvent(s.raid);
    if (!r || !e || r->end != RaidEnd::Pending || e->state != PlannedState::Planned) {
        if (e && e->state == PlannedState::Live) return;  // the game has it
        s.raid = 0;                                        // called off, or its leader is dead: home
        if (!s.battle) alifeSetGoal(s, SquadGoal::Return);
        return;
    }
    e->unnamed = static_cast<int>(std::ranges::count_if(s.members, [](const SquadMember& m) { return m.health > 0; }));
    const bool broken = static_cast<float>(e->unnamed) < A::kMarchBroken * static_cast<float>(std::max(1, s.startSize)) || s.morale < A::kReturnMorale;
    bool late = false;
    if (now_ >= e->from && !broken) {
        const WorldGraph& g = data_.alife.graphs[s.world];
        const auto it = g.siteOf.find(e->spot.location);
        late = it != g.siteOf.end() && dist2d(squadPos(s), g.nodes[g.sites[static_cast<std::size_t>(it->second)].node].p) > A::kMarchNear;
        if (late && now_ + 1 < e->until) return;  // still coming
    }
    if (!broken && !late) return;
    const bool his = r->playerKills > 0;
    foilPlanned(s.raid, broken ? "They were cut down on the road and never reached it." : "They never got there.");
    finishRaid(*r, *e, RaidEnd::Foiled, his);
    const std::string who = outfits_[r->raiders].name, hold = e->spot.hold;
    if (his) {
        raidStandingMove(r->target, r->raiders, R::kAmbushFavour, R::kFoilLoss, std::format("stopped {} on the way to {}", who, e->spot.name));
        log(EventKind::PlayerDeed, std::format("You broke {} on the road. They were on their way to take {}.", who, e->spot.name), {}, r->raiders, r->target, hold, true);
        raidNews_.push_back(std::format("{} turn back: they will not take {} now.", cap(who), e->spot.name));
    } else {
        alifeNotable(broken ? std::format("{} set out to take {} and were broken on the road.", cap(who), e->spot.name)
                            : std::format("{} set out to take {} and never got there.", cap(who), e->spot.name),
                     r->raiders, hold);
    }
    s.raid = 0;
    if (!s.members.empty() && !s.battle) alifeSetGoal(s, SquadGoal::Return);
}

// After resolveRaid: the band's losses, and the way home for those who were beaten off.
void World::marchOver(Raid& r, bool won, bool live) {
    const Squad* cs = marchSquad(r.event);
    if (!cs) return;
    Squad& s = *squadMut(cs->id);
    s.raid = 0;
    s.lastFight = now_;
    int dead = 0;
    if (live) {
        const PlannedEvent* e = plannedEvent(r.event);
        dead = std::max(0, r.lastReport.raidersKilled - (e ? static_cast<int>(e->actors.size()) : 0));
    } else {
        dead = alifeRng_.range(won ? 0 : 1, won ? 1 : 3);
    }
    dead = std::min(dead, static_cast<int>(s.members.size()));
    for (int i = 0; i < dead; ++i) s.members.erase(s.members.begin() + alifeRng_.range(0, static_cast<int>(s.members.size()) - 1));
    for (auto& m : s.members) m.health = std::min(m.health, alifeRng_.range(won ? 0.6f : 0.35f, 1.0f));
    squadWorth(s);
    if (won || s.members.empty()) return;
    s.morale = std::max(0.0f, s.morale - A::kMoraleLoss);
    alifeSetGoal(s, SquadGoal::Return);
}

// ---- fights draw others in --------------------------------------------------------------------------------------------------

bool World::battleForA(const SquadBattle& f, SquadId s) const {
    if (f.a == s) return true;
    for (const auto& h : f.helpers)
        if (h.squad == s) return h.forA;
    return false;
}

float World::battleStrength(const SquadBattle& f, bool a) const {
    float n = 0;
    if (const Squad* s = squad(a ? f.a : f.b)) n += squadStrength(*s);
    for (const auto& h : f.helpers)
        if (const Squad* s = h.forA == a ? squad(h.squad) : nullptr) n += squadStrength(*s);
    return n;
}

int World::battleMen(const SquadBattle& f, bool a) const {
    std::size_t n = 0;
    if (const Squad* s = squad(a ? f.a : f.b)) n += s->members.size();
    for (const auto& h : f.helpers)
        if (const Squad* s = h.forA == a ? squad(h.squad) : nullptr) n += s->members.size();
    return static_cast<int>(n);
}

bool World::alifeFriends(const Squad& a, const Squad& b) const {
    const SquadKind *ka = data_.alife.kind(a.kind), *kb = data_.alife.kind(b.kind);
    if (!ka || !kb || ka->beast || ka->role == SquadRole::Dragons || kb->role == SquadRole::Dragons || kb->beast) return false;
    if (alifeHostile(a, b) || alifeHostile(b, a)) return false;
    if (ka->role == SquadRole::Bandits || kb->role == SquadRole::Bandits) return ka->role == kb->role;
    if (a.outfit != kNoOutfit && (a.outfit == b.outfit || allianceBetween(a.outfit, b.outfit))) return true;
    return ka->role == SquadRole::Patrol && (kb->role == SquadRole::Travellers || kb->role == SquadRole::Hunters || kb->role == SquadRole::Patrol);  // the guards' duty
}

// Friends within earshot of a fight that can still get there drop what they are at.
void World::alifeCallFriends(SquadBattle& f) {
    if (!settings_.alife.reinforce || f.met) return;
    const Squad *a = squad(f.a), *b = squad(f.b);
    if (!a || !b) return;
    const bool close = alifeHavePlayer_ && data_.alife.graphIndex(alifePlayer_.world) == f.world && dist2d(f.p, { alifePlayer_.x, alifePlayer_.y, 0 }) < A::kBattleNear;
    const float range = close ? A::kHelpRangeNear : A::kHelpRange;
    const double left = (A::kRounds + f.extra - f.round) * (close ? A::kRoundHoursNear : A::kRoundHours) + std::max(0.0, f.next - static_cast<double>(now_));
    const std::uint32_t node = data_.alife.graphs[f.world].nearest(f.p.x, f.p.y, 8000.0f);
    if (node == kNoNode) return;
    int coming[2]{};
    for (const auto& h : f.helpers) ++coming[h.forA];
    for (const auto& s : squads_)
        if (s.helps == f.id) ++coming[s.helpsA];
    for (auto& s : squads_) {
        if (s.world != f.world || s.online || s.battle || s.raid || s.helps || s.members.empty() || s.id == f.a || s.id == f.b || underTruce(s.id)) continue;
        const SquadKind* k = data_.alife.kind(s.kind);
        if (!k || k->beast || (k->role != SquadRole::Patrol && k->role != SquadRole::WarBand && k->role != SquadRole::Bandits)) continue;
        if (s.morale < A::kReturnMorale || now_ - s.lastFight < A::kFightCooldown) continue;
        const float d = dist2d(squadPos(s), f.p);
        if (d > range || d / (alifeSpeed(s) * A::kLinkFactor) > left) continue;
        const bool withA = alifeFriends(s, *a) && alifeHostile(s, *b), withB = alifeFriends(s, *b) && alifeHostile(s, *a);
        if (withA == withB || coming[withA] >= A::kHelpMost || !alifeRng_.chance(A::kHelpChance)) continue;
        alifeSetGoal(s, SquadGoal::Help, -1, node, 4);
        if (s.goal != SquadGoal::Help) continue;  // no way there
        s.helps = f.id;
        s.helpsA = withA;
        ++coming[withA];
    }
}

void World::alifeJoinFights() {
    for (auto& s : squads_) {
        if (!s.helps) continue;
        SquadBattle* f = alifeBattleOf(s.helps);
        const bool side = s.helpsA;
        if (!f || s.battle || s.members.empty()) {  // too late
            s.helps = 0;
            if (s.goal == SquadGoal::Help && !s.battle) s.arrived = true, s.path.clear();
            continue;
        }
        if (s.online || f->met || dist2d(squadPos(s), f->p) > A::kHelpJoin) continue;
        squadMen(s);
        f->helpers.push_back({ s.id, side, squadName(s), {} });
        (side ? f->aStart : f->bStart) += squadStrength(s);
        f->extra = A::kHelpRounds;
        s.helps = 0;
        s.battle = f->id;
        s.lastFight = now_;
    }
}

// ---- the dead ---------------------------------------------------------------------------------------------------------------

void World::alifeCarrion(std::uint32_t id) {
    if (!settings_.alife.reinforce) return;
    const auto rm = std::ranges::find(remains_, id, &Remains::id);
    if (rm == remains_.end() || rm->bones) return;
    const SquadKind* dead = data_.alife.kind(rm->kind);
    if (!dead || dead->beast) return;
    const std::uint32_t node = data_.alife.graphs[rm->world].nearest(rm->p.x, rm->p.y, 8000.0f);
    if (node == kNoNode) return;
    Squad* best = nullptr;
    float bestD = A::kCarrionRange;
    for (auto& s : squads_) {
        const SquadKind* k = data_.alife.kind(s.kind);
        if (!k || s.world != rm->world || s.online || s.battle || s.raid || s.helps || s.carrion || s.members.empty() || s.lastFight == now_) continue;
        const bool robber = k->role == SquadRole::Bandits && settings_.alife.looting && settings_.alife.members && !rm->stripped;
        if (!k->scavenges && !robber) continue;
        if (s.goal != SquadGoal::Hold && s.goal != SquadGoal::Watch && s.goal != SquadGoal::Roam) continue;
        if (const float d = dist2d(squadPos(s), rm->p); d < bestD) best = &s, bestD = d;
    }
    if (!best || !alifeRng_.chance(A::kCarrionChance)) return;
    alifeSetGoal(*best, SquadGoal::Scavenge, -1, node, A::kCarrionHoursMax + 6);
    if (best->goal != SquadGoal::Scavenge) return;
    best->carrion = id;
    if (data_.alife.kind(best->kind)->scavenges) rm->scavenger.clear(), rm->scavengers = 0;  // real ones instead
}

void World::alifeScavenge(Squad& s) {
    const auto rm = std::ranges::find(remains_, s.carrion, &Remains::id);
    const SquadKind* k = data_.alife.kind(s.kind);
    s.carrion = 0;
    if (rm == remains_.end() || !k) return;
    s.until = now_ + alifeRng_.range(A::kCarrionHoursMin, A::kCarrionHoursMax);  // they stay a while
    if (k->beast || rm->stripped || rm->laid) return;                                 // what the player saw lie there stays his
    Squad dead;
    dead.kind = rm->kind;
    dead.outfit = rm->outfit;
    dead.world = rm->world;
    dead.at = s.at;
    for (std::size_t i = 0; i < rm->bases.size(); ++i) {
        SquadMember m;
        m.base = rm->bases[i];
        m.id = i < rm->men.size() ? rm->men[i] : 0;
        m.health = 0;
        dead.members.push_back(std::move(m));
    }
    if (dead.members.empty()) return;
    squadMen(s);
    const int before = s.loot;
    squadLoot(s, dead, dead.members);
    rm->stripped = true;
    if (s.loot > before) {
        const WorldGraph& g = data_.alife.graphs[s.world];
        alifeNews(std::format("{} went through the pockets of the dead {}.", cap(squadName(s)), squadPlace(s.world, rm->p)), s.outfit, kNoOutfit, g.holdOf(s.at));
    }
}

}  // namespace gb
