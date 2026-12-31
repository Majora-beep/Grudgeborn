// A-Life (docs/DESIGN.md "A-Life: squads on a road graph"): squads on a graph of Skyrim's roads and wilds. They travel
// (A*), pick goals by weighted utility, fight each other by numbers when they meet offline, die, hold and lose bandit
// camps, and turn into real actors near the player (the game layer places them; alifePoll / alifeReport).
//
// What A-Life owns: its squads, the bandit camps of camp_proposals.json (no outfit held them), dens, remains of its
// fights. What it only follows: outfit camps (world_camps.cpp and the wars decide who holds them), raids
// (world_raids.cpp plans and settles them; a raid party only marches on the graph and can be cut down on the way).
#include "gb/world.h"

#include "gb/calendar.h"
#include "rules.h"
#include "rules_alife.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <format>
#include <map>
#include <queue>
#include <set>
#include <tuple>
#include <unordered_map>

namespace gb {

using json = nlohmann::json;
namespace A = rules::alife;

namespace {

float factorOf(EdgeKind k) {
    switch (k) {
    case EdgeKind::Road: return A::kRoadFactor;
    case EdgeKind::Gap: return A::kGapFactor;
    case EdgeKind::Link: return A::kLinkFactor;
    default: return A::kWildFactor;
    }
}

float dist2d(const GraphPoint& a, const GraphPoint& b) {
    return std::hypot(a.x - b.x, a.y - b.y);
}

std::string lower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

bool isTown(const GraphSite& s) {
    return s.kind == "city" || s.kind == "town" || s.kind == "settlement";
}

// [base, health] for a beast or one nobody has looked at; the whole man otherwise.
json manToJson(const SquadMember& m) {
    json j{ m.base, m.health };
    if (!m.id) return j;
    json items = json::array();
    for (const auto& it : m.items) items.push_back({ it.form, it.count, it.value, it.loot });
    for (json v : { json(m.id), json(m.name), json(static_cast<int>(m.race)), json(m.female), json(m.seen), json(m.known), json(m.kills), json(m.gold), items })
        j.push_back(std::move(v));
    return j;
}

SquadMember manFromJson(const json& j) {
    SquadMember m;
    m.base = j.at(0).get<std::uint8_t>();
    m.health = j.at(1).get<float>();
    if (j.size() < 11) return m;
    m.id = j[2].get<std::uint32_t>();
    m.name = j[3].get<std::string>();
    m.race = static_cast<Race>(std::clamp(j[4].get<int>(), 0, static_cast<int>(Race::Count) - 1));
    m.female = j[5].get<bool>();
    m.seen = j[6].get<bool>();
    m.known = j[7].get<bool>();
    m.kills = j[8].get<int>();
    m.gold = j[9].get<int>();
    for (const auto& it : j[10])
        if (it.size() == 4) m.items.push_back({ it[0].get<std::string>(), it[1].get<int>(), it[2].get<int>(), it[3].get<bool>() });
    return m;
}

}  // namespace

// ---- basics -----------------------------------------------------------------------------------------------------

bool World::alifeOn() const {
    return settings_.alife.enabled && data_.alife.loaded;
}

bool World::alifeRoleOn(SquadRole r) const {
    const AlifeRules& a = settings_.alife;
    switch (r) {
    case SquadRole::Bandits: return a.bandits;
    case SquadRole::Patrol: return a.patrols;
    case SquadRole::WarBand: return a.warBands;
    case SquadRole::Travellers: return a.travellers;
    case SquadRole::Hunters: return a.rivals;
    case SquadRole::Traders: return a.campTraders;
    case SquadRole::Predators: return a.wildlife;
    case SquadRole::RaidParty: return a.raidParties && raidsOn();
    case SquadRole::Dragons: return a.dragons;
    default: return false;
    }
}

const Squad* World::squad(SquadId id) const {
    for (const auto& s : squads_)
        if (s.id == id) return &s;
    return nullptr;
}

Squad* World::squadMut(SquadId id) {
    for (auto& s : squads_)
        if (s.id == id) return &s;
    return nullptr;
}

GraphPoint World::squadPos(const Squad& s) const {
    const WorldGraph& g = data_.alife.graphs[s.world];
    if (s.edge == kNoNode) return g.nodes[s.at].p;
    return g.at(s.edge, s.at, s.along);
}

float World::squadStrength(const Squad& s) const {
    const SquadKind* k = data_.alife.kind(s.kind);
    float sum = 0;
    for (const auto& m : s.members) sum += std::max(0.0f, m.health);
    return sum * (k ? k->power : 1.0f) + static_cast<float>(squadAnimals(s).size()) * A::kAnimalPower;
}

std::string World::squadName(const Squad& s) const {
    const SquadKind* k = data_.alife.kind(s.kind);
    if (k && k->role == SquadRole::Patrol) {
        const std::string& hold = data_.alife.graphs[s.world].holdOf(s.at);
        return std::format("the guards of {}{}", hold == "Rift" || hold == "Reach" || hold == "Pale" ? "the " : "", hold.empty() ? "the hold" : hold);
    }
    if (const Outfit* o = outfit(s.outfit); o && (!k || k->name.empty())) return o->name;
    if (!k) return "someone";
    if (k->name == "bandits") return s.members.size() == 1 ? "a bandit" : "bandits";
    if (k->name == "travellers") return s.members.size() == 1 ? "a traveller" : "travellers";
    return k->name;
}

// The nearest named place within reach ("near Riverwood"), else the hold.
std::string World::squadPlace(std::uint8_t world, const GraphPoint& p) const {
    const WorldGraph& g = data_.alife.graphs[world];
    const GraphSite* best = nullptr;
    float bestD = 20000.0f;
    for (const auto& s : g.sites) {
        if (s.name.empty()) continue;
        const float d = dist2d(g.nodes[s.node].p, p);
        if (d < bestD) {
            bestD = d;
            best = &s;
        }
    }
    if (best) return std::format("near {}", best->name);
    const std::uint32_t n = g.nearest(p.x, p.y);
    return n == kNoNode ? std::string("in the wilds") : std::format("in {}", g.holdOf(n));
}

// ---- the road: A*, paths, moving ----------------------------------------------------------------------------------

bool World::alifePath(std::uint8_t world, std::uint32_t from, std::uint32_t to, std::vector<std::uint32_t>& out, float* cost) const {
    out.clear();
    const WorldGraph& g = data_.alife.graphs[world];
    if (from >= g.nodes.size() || to >= g.nodes.size()) return false;
    if (from == to) {
        if (cost) *cost = 0;
        return true;
    }
    const GraphPoint goal = g.nodes[to].p;
    auto h = [&](std::uint32_t n) { return dist2d(g.nodes[n].p, goal) / A::kRoadFactor; };
    if (astarCost_.size() < g.nodes.size()) {
        astarCost_.resize(g.nodes.size());
        astarPrev_.resize(g.nodes.size());
        astarStamp_.assign(g.nodes.size(), 0);
        astarGen_ = 0;
    }
    if (++astarGen_ == 0) {  // wrapped: every stamp is stale again
        std::ranges::fill(astarStamp_, 0);
        astarGen_ = 1;
    }
    const std::uint32_t gen = astarGen_;
    auto seen = [&](std::uint32_t n) { return astarStamp_[n] == gen; };
    using Item = std::pair<float, std::uint32_t>;
    std::vector<Item> heap;
    heap.reserve(256);
    auto push = [&](Item it) {
        heap.push_back(it);
        std::ranges::push_heap(heap, std::greater<>{});
    };
    astarCost_[from] = 0;
    astarStamp_[from] = gen;
    push({ h(from), from });
    int expanded = 0;
    while (!heap.empty()) {
        std::ranges::pop_heap(heap, std::greater<>{});
        const auto [f, n] = heap.back();
        heap.pop_back();
        const float gn = astarCost_[n];
        if (f > gn + h(n) + 0.01f) continue;  // a stale entry
        if (n == to) break;
        if (++expanded > A::kPathCacheMax) return false;
        for (std::uint32_t e : g.adj[n]) {
            const GraphEdge& ed = g.edges[e];
            const std::uint32_t m = ed.a == n ? ed.b : ed.a;
            const float c = gn + ed.length / factorOf(ed.kind);
            if (!seen(m) || c < astarCost_[m]) {
                astarStamp_[m] = gen;
                astarCost_[m] = c;
                astarPrev_[m] = n;
                push({ c + h(m), m });
            }
        }
    }
    if (!seen(to)) return false;
    if (cost) *cost = astarCost_[to];
    for (std::uint32_t n = to; n != from; n = astarPrev_[n]) out.push_back(n);
    std::ranges::reverse(out);
    return true;
}

// Plans the squad's way to `node` from where it stands (on an edge: from whichever end is better).
bool World::alifeGoTo(Squad& s, std::uint32_t node) {
    s.arrived = false;
    s.path.clear();
    if (s.edge == kNoNode) {
        if (s.at == node) {
            s.arrived = true;
            return true;
        }
        return alifePath(s.world, s.at, node, s.path);
    }
    const WorldGraph& g = data_.alife.graphs[s.world];
    const GraphEdge& e = g.edges[s.edge];
    const std::uint32_t ahead = e.a == s.at ? e.b : e.a;
    const float f = factorOf(e.kind);
    std::vector<std::uint32_t> viaAhead, viaBack;
    float cAhead = 0, cBack = 0;
    const bool okA = alifePath(s.world, ahead, node, viaAhead, &cAhead);
    const bool okB = alifePath(s.world, s.at, node, viaBack, &cBack);
    cAhead += (e.length - s.along) / f;
    cBack += s.along / f;
    if (okA && (!okB || cAhead <= cBack)) {
        s.path.push_back(ahead);
        s.path.insert(s.path.end(), viaAhead.begin(), viaAhead.end());
        return true;
    }
    if (!okB) return false;
    // Turn round on the edge: measure from the other end, walk back to `at` first.
    const std::uint32_t back = s.at;
    s.at = ahead;
    s.along = e.length - s.along;
    s.path.push_back(back);
    s.path.insert(s.path.end(), viaBack.begin(), viaBack.end());
    return true;
}

float World::alifeSpeed(const Squad& s) const {
    const SquadKind* k = data_.alife.kind(s.kind);
    return A::kWalkUnitsPerSecond * alifeSecPerHour_ * (k ? k->speed : 1.0f) * (s.goal == SquadGoal::Follow ? A::kFollowSpeed : 1.0f) * (squadRides(s) ? A::kRideSpeed : 1.0f);
}

void World::alifeMove(Squad& s, double toHour) {
    if (toHour <= s.movedAt) return;
    double hours = toHour - s.movedAt;
    s.movedAt = toHour;
    if (s.online || s.battle) return;  // its actors walk and the game reports where they are; or they are fighting where they stand
    const WorldGraph& g = data_.alife.graphs[s.world];
    const float speed = alifeSpeed(s);
    while (hours > 1e-6) {
        if (s.edge == kNoNode) {
            if (s.path.empty()) {
                s.arrived = true;
                return;
            }
            const std::uint32_t next = s.path.front();
            const std::uint32_t e = g.edgeBetween(s.at, next);
            if (e == kNoNode) {  // the plan went stale: stop here, the goal is picked again
                s.path.clear();
                s.arrived = true;
                return;
            }
            s.edge = e;
            s.along = 0;
        }
        const GraphEdge& ed = g.edges[s.edge];
        const float v = speed * factorOf(ed.kind);
        const float left = ed.length - s.along;
        const double need = left / v;
        if (need <= hours) {
            hours -= need;
            s.at = ed.a == s.at ? ed.b : ed.a;
            s.edge = kNoNode;
            s.along = 0;
            if (!s.path.empty() && s.path.front() == s.at) s.path.erase(s.path.begin());
            if (s.path.empty()) {
                s.arrived = true;
                return;
            }
        } else {
            s.along += static_cast<float>(hours * v);
            hours = 0;
        }
    }
}

// ---- who fights whom ----------------------------------------------------------------------------------------------

bool World::alifeHostile(const Squad& a, const Squad& b) const {
    const SquadKind* ka = data_.alife.kind(a.kind);
    const SquadKind* kb = data_.alife.kind(b.kind);
    if (!ka || !kb || a.id == b.id) return false;
    const SquadRole ra = ka->role, rb = kb->role;
    if (ra == SquadRole::Travellers || ra == SquadRole::Traders) return false;  // they only defend themselves
    if (rb == SquadRole::Traders && (ra != SquadRole::Bandits || traderHosts(b) == &a)) return ra == SquadRole::Predators;
    if (lostOf(a.id) || lostOf(b.id)) return false;  // he lies low until he is found (world_squadlife.cpp)
    if (ra == SquadRole::Hunters) return rb == SquadRole::Predators;
    if (ra == SquadRole::Dragons) return rb != SquadRole::Dragons;  // everything on the ground is prey
    if (rb == SquadRole::Dragons) return ra == SquadRole::Patrol || ra == SquadRole::WarBand;  // the armed shoot back at one they could bring down
    // Predators of different kinds are rivals (a bear drives off wolves, a sabre cat a bear); a kind shares with its own.
    if (ra == SquadRole::Predators) return rb != SquadRole::Predators || a.kind != b.kind;
    const bool folk = rb == SquadRole::Travellers || rb == SquadRole::Hunters || rb == SquadRole::Traders;
    if (rb == SquadRole::Predators) return ra == SquadRole::Patrol || ra == SquadRole::WarBand;  // the armed clear the roads of beasts
    auto lawfulSquad = [&](const Squad& s, SquadRole r) {
        if (r == SquadRole::Patrol) return true;
        if (r == SquadRole::Bandits) return false;
        const Outfit* o = outfit(s.outfit);
        return o && lawful(*o) && !outlaw(o->id);
    };
    const bool la = lawfulSquad(a, ra), lb = lawfulSquad(b, rb);
    if (ra == SquadRole::Bandits) return folk || lb;  // bandits rob travellers and fight the law
    if (rb == SquadRole::Bandits) return la;
    if (folk) return !la;  // outlaw bands prey on travellers
    if (a.outfit != kNoOutfit && b.outfit != kNoOutfit) {
        if (a.outfit == b.outfit) return false;
        // The sides of a story war are left to the game's quests (as raids do): they never fight off-screen here.
        const Outfit* oa = outfit(a.outfit);
        const Outfit* ob = outfit(b.outfit);
        if (oa && ob && !oa->storyWar.empty() && oa->storyWar == ob->storyWar) return false;
        for (const auto& w : wars_)
            if (w.running() && ((w.attacker == a.outfit && w.defender == b.outfit) || (w.attacker == b.outfit && w.defender == a.outfit))) return true;
        if (relationValue(a.outfit, b.outfit) <= A::kHostileRelation) return true;
    }
    return la != lb;  // outlaws and the law
}

float World::alifeDamage(Squad& s, float amount, std::vector<SquadMember>& dead) {
    if (const SquadKind* k = data_.alife.kind(s.kind)) amount /= k->toughness;
    float dealt = 0;
    while (amount > 0.01f && !s.members.empty()) {
        auto& m = s.members[static_cast<std::size_t>(alifeRng_.range(0, static_cast<int>(s.members.size()) - 1))];
        const float chunk = std::min(amount, alifeRng_.range(0.3f, 0.8f));
        m.health -= chunk;
        amount -= chunk;
        dealt += chunk;
        if (m.health <= 0.05f) {
            m.health = 0;
            dead.push_back(m);
            std::erase_if(s.members, [](const SquadMember& x) { return x.health <= 0; });
        }
    }
    return dealt;
}

void World::alifeDeaths(Squad& s, int n) {
    if (n <= 0 || s.outfit == kNoOutfit) return;
    Outfit* o = outfit(s.outfit);
    if (!o) return;
    // Men out of its own roster: the sim never takes an outfit below its floor (world_wipeout.cpp's rule).
    if (o->men > o->wipe.floorMen) o->men = std::max(o->wipe.floorMen, o->men - n);
}

// A fight at one go (guards at a bandit camp, or bMidFight=0).
void World::alifeFight(Squad& a, Squad& b) {
    SquadBattle f = alifeBattleBegin(a, b);
    while (alifeBattleRound(f, a, b)) {}
    alifeBattleEnd(f, a, b);
}

SquadBattle World::alifeBattleBegin(Squad& a, Squad& b) {
    squadMen(a);
    squadMen(b);
    const GraphPoint pa = squadPos(a), pb = squadPos(b);
    SquadBattle f;
    f.id = nextBattle_++;
    f.a = a.id;
    f.b = b.id;
    f.world = a.world;
    f.p = { (pa.x + pb.x) / 2, (pa.y + pb.y) / 2, (pa.z + pb.z) / 2 };
    f.aName = squadName(a);
    f.bName = squadName(b);
    f.aStart = squadStrength(a);
    f.bStart = squadStrength(b);
    f.at = now_;
    a.lastFight = b.lastFight = now_;
    return f;
}

bool World::alifeBattleRound(SquadBattle& f, Squad& a, Squad& b) {
    if (battleMen(f, true) == 0 || battleMen(f, false) == 0 || f.round >= A::kRounds + f.extra) return false;
    ++f.round;
    const std::size_t a0 = a.members.size(), b0 = b.members.size();
    const float hitB = battleStrength(f, true) * A::kDamage * alifeRng_.range(0.6f, 1.2f);
    const float hitA = battleStrength(f, false) * A::kDamage * alifeRng_.range(0.6f, 1.2f);
    // Whoever came to help takes his share of the blows.
    const float menA = static_cast<float>(battleMen(f, true)), menB = static_cast<float>(battleMen(f, false));
    const float shareA = static_cast<float>(a0) / menA, shareB = static_cast<float>(b0) / menB;
    for (auto& h : f.helpers) {
        Squad* s = squadMut(h.squad);
        if (!s || s->members.empty()) continue;
        const std::size_t was = s->members.size();
        alifeDamage(*s, (h.forA ? hitA / menA : hitB / menB) * static_cast<float>(was), h.fell);
        (h.forA ? f.aDead : f.bDead) += static_cast<int>(was - s->members.size());
    }
    alifeDamage(b, hitB * shareB, f.bFell);
    alifeDamage(a, hitA * shareA, f.aFell);
    const int fellA = static_cast<int>(a0 - a.members.size()), fellB = static_cast<int>(b0 - b.members.size());
    f.aDead += fellA;
    f.bDead += fellB;
    squadCredit(a, b, fellB, f.id * 8u + static_cast<std::uint32_t>(f.round));
    squadCredit(b, a, fellA, f.id * 8u + static_cast<std::uint32_t>(f.round) + 4u);
    const int leftA = battleMen(f, true), leftB = battleMen(f, false);
    f.aRout = leftA > 0 && battleStrength(f, true) < A::kRoutShare * f.aStart;
    f.bRout = leftB > 0 && battleStrength(f, false) < A::kRoutShare * f.bStart;
    return !f.aRout && !f.bRout && leftA > 0 && leftB > 0 && f.round < A::kRounds + f.extra;
}

SquadBattle* World::alifeBattleOf(std::uint32_t id) {
    for (auto& f : battles_)
        if (id && f.id == id) return &f;
    return nullptr;
}

void World::alifeBattleClose(std::uint32_t id) {
    const auto it = std::ranges::find_if(battles_, [&](const SquadBattle& f) { return f.id == id; });
    if (it == battles_.end()) return;
    SquadBattle f = std::move(*it);
    battles_.erase(it);
    Squad* a = squadMut(f.a);
    Squad* b = squadMut(f.b);
    if (a) a->battle = 0;
    if (b) b->battle = 0;
    for (const auto& h : f.helpers)
        if (Squad* s = squadMut(h.squad)) s->battle = 0;
    if (a && b) alifeBattleEnd(f, *a, *b);
}

// Every fight under way, up to this hour: a round each time one is due. Near the player they are drawn out, so that he
// can still walk into them.
void World::alifeBattles(double hour) {
    std::vector<std::uint32_t> done;
    alifeJoinFights();
    const int pw = alifeHavePlayer_ ? data_.alife.graphIndex(alifePlayer_.world) : -1;
    for (auto& f : battles_) {
        Squad* a = squadMut(f.a);
        Squad* b = squadMut(f.b);
        if (!a || !b || (!a->online && battleMen(f, true) == 0) || (!b->online && battleMen(f, false) == 0)) {  // one of them broke up meanwhile (its outfit is gone)
            done.push_back(f.id);
            continue;
        }
        if (a->online || b->online) continue;  // the game's now
        if (f.met) {
            done.push_back(f.id);
            continue;
        }
        const bool close = pw == f.world && dist2d(f.p, { alifePlayer_.x, alifePlayer_.y, 0 }) < A::kBattleNear;
        bool more = true;
        while (more && f.next <= hour + 1e-9) {
            more = alifeBattleRound(f, *a, *b);
            f.next += close ? A::kRoundHoursNear : A::kRoundHours;
        }
        if (!more) done.push_back(f.id);
    }
    for (const auto id : done) alifeBattleClose(id);
}

void World::alifeBattleEnd(SquadBattle& f, Squad& a, Squad& b) {
    std::vector<Squad*> both{ &a, &b };
    for (const auto& h : f.helpers)
        if (Squad* s = squadMut(h.squad)) both.push_back(s);
    for (Squad* s : both)
        if (!s->online) std::erase_if(s->members, [](const SquadMember& m) { return m.health <= 0; });  // fell in the game
    for (Squad* s : both) s->lastFight = now_;
    const std::size_t nb0 = b.members.size() + static_cast<std::size_t>(f.bDead);
    const float sideA = battleStrength(f, true), sideB = battleStrength(f, false);
    auto loses = [&](Squad& s, bool rout) {
        if (s.members.empty()) return;
        if (const bool forA = battleForA(f, s.id); rout || (forA ? sideA < sideB : sideB < sideA)) {
            s.morale = std::max(0.0f, s.morale - A::kMoraleLoss);
            alifeSetGoal(s, SquadGoal::Return);
        }
    };
    loses(a, f.aRout);
    loses(b, f.bRout);
    for (const auto& h : f.helpers)
        if (Squad* s = squadMut(h.squad)) loses(*s, h.forA ? f.aRout : f.bRout);
    // Bandits that beat travellers take what they carried.
    const SquadKind* ka = data_.alife.kind(a.kind);
    const SquadKind* kb = data_.alife.kind(b.kind);
    if (ka && kb && ka->role == SquadRole::Bandits && kb->role == SquadRole::Travellers && !a.members.empty() && (b.members.empty() || f.bRout))
        a.members.front().gold += alifeRng_.range(20, 80) * static_cast<int>(nb0);
    // Whoever keeps the field strips the dead, theirs and his own.
    auto standing = [&](bool forA) -> Squad* {
        if (Squad& s = forA ? a : b; !s.members.empty()) return &s;
        for (const auto& h : f.helpers)
            if (Squad* s = h.forA == forA ? squadMut(h.squad) : nullptr; s && !s->members.empty()) return s;
        return nullptr;
    };
    const int leftA = battleMen(f, true), leftB = battleMen(f, false);
    Squad* field = leftA == 0 || f.aRout ? standing(false) : leftB == 0 || f.bRout ? standing(true) : nullptr;
    if (field && settings_.alife.looting && settings_.alife.members) {
        squadLoot(*field, a, f.aFell);
        squadLoot(*field, b, f.bFell);
        for (const auto& h : f.helpers)
            if (const Squad* s = squad(h.squad)) squadLoot(*field, *s, h.fell);
    }
    f.stripped = field && settings_.alife.looting && settings_.alife.members && squadPeople(*field);
    alifeBattleLay(f, a, b);
    if (f.promised) callOver(f, f.forA ? leftA > 0 && !f.aRout : leftB > 0 && !f.bRout);  // the player was called to it (world_squadmeet.cpp)
    const int dead = f.aDead + f.bDead;
    if (dead == 0) return;
    const std::string place = squadPlace(a.world, f.p);
    const WorldGraph& g = data_.alife.graphs[a.world];
    const std::string hold = g.holdOf(g.nearest(f.p.x, f.p.y));
    std::string text;
    auto cap = [](std::string s) {
        if (!s.empty()) s[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(s[0])));
        return s;
    };
    if (f.dragonDown) {  // a dragon brought down: the ones who did it, and what it cost them
        const bool aDragon = ka && ka->role == SquadRole::Dragons;
        const int lost = aDragon ? f.bDead : f.aDead;
        const std::string& killers = aDragon ? f.bName : f.aName;
        const std::string& beast = aDragon ? f.aName : f.bName;
        text = lost ? std::format("{} brought down {} {}, and lost {} doing it.", cap(killers), beast, place, lost)
                    : std::format("{} brought down {} {}.", cap(killers), beast, place);
    } else if (leftB == 0)
        text = std::format("{} fell on {} {}. None of them lived.", cap(f.aName), f.bName, place);
    else if (leftA == 0)
        text = std::format("{} fell on {} {} and were cut down to the last.", cap(f.aName), f.bName, place);
    else
        text = std::format("{} fell on {} {}: {} dead, {} on their side and {} on the other.", cap(f.aName), f.bName, place, dead, f.aDead, f.bDead);
    if (!f.named.empty()) {
        std::string names;
        for (std::size_t i = 0; i < f.named.size(); ++i)
            names += (i == 0 ? "" : i + 1 == f.named.size() ? " and " : ", ") + people_.at(f.named[i]).displayName();
        text.pop_back();  // the full stop
        text += std::format(" ({} among the dead).", names);
    }
    for (const bool forA : { true, false }) {
        std::string who;
        for (const auto& h : f.helpers)
            if (h.forA == forA && who.find(h.name) == std::string::npos) who += (who.empty() ? "" : " and ") + h.name;
        if (!who.empty()) text += std::format(" {} came to help {}.", cap(who), forA ? f.aName : f.bName);
    }
    if (f.dragonDown) text += " Its bones lie where it fell.";
    if (f.met) text += " You were there.";
    alifeNews(text, a.outfit, b.outfit, hold, f.named, f.dragonDown || f.met);
}

// The dead so far: their outfits lose them, and they lie there for the player to find.
void World::alifeBattleLay(SquadBattle& f, Squad& a, Squad& b) {
    const WorldGraph& g = data_.alife.graphs[f.world];
    const std::string fightHold = g.holdOf(g.nearest(f.p.x, f.p.y));
    std::vector<SquadMember> deadA = std::move(f.aFell), deadB = std::move(f.bFell);
    f.aFell.clear();
    f.bFell.clear();
    const GraphPoint mid = f.p;
    std::vector<std::uint32_t> laid;
    std::vector<PersonId> namedA, namedB;  // the outfits' named men among the dead
    alifeDeaths(a, alifeNamedDeaths(a, static_cast<int>(deadA.size()), fightHold, namedA));
    alifeDeaths(b, alifeNamedDeaths(b, static_cast<int>(deadB.size()), fightHold, namedB));
    f.named.insert(f.named.end(), namedA.begin(), namedA.end());
    f.named.insert(f.named.end(), namedB.begin(), namedB.end());
    struct Lost {
        const std::vector<SquadMember>* dead;
        const Squad *who, *other;
        const std::vector<PersonId>* named;
    };
    std::vector<Lost> lost{ { &deadA, &a, &b, &namedA }, { &deadB, &b, &a, &namedB } };
    std::vector<std::vector<PersonId>> namedH(f.helpers.size());
    for (std::size_t i = 0; i < f.helpers.size(); ++i) {
        auto& h = f.helpers[i];
        Squad* s = squadMut(h.squad);
        if (!s || h.fell.empty()) continue;
        alifeDeaths(*s, alifeNamedDeaths(*s, static_cast<int>(h.fell.size()), fightHold, namedH[i]));
        f.named.insert(f.named.end(), namedH[i].begin(), namedH[i].end());
        lost.push_back({ &h.fell, s, h.forA ? &b : &a, &namedH[i] });
    }
    if (settings_.alife.remains) {
        const bool after = settings_.alife.aftermath;
        for (const auto& [side, whoP, otherP, namedP] : lost) {
            if (side->empty()) continue;
            const Squad &who = *whoP, &other = *otherP;
            const SquadKind* kw = data_.alife.kind(who.kind);
            const SquadKind* ko = data_.alife.kind(other.kind);
            const bool bones = after && kw && kw->role == SquadRole::Dragons;
            if (kw && !kw->remains && !bones) continue;
            Remains rm;
            rm.id = nextRemains_++;
            rm.world = a.world;
            rm.p = mid;
            rm.kind = who.kind;
            rm.outfit = who.outfit;
            rm.at = now_;
            rm.until = now_ + std::int64_t{ bones ? A::kBonesDays : A::kRemainsDays } * kHoursPerDay;
            if (bones) {
                rm.bones = f.dragonDown = true;
            } else {
                for (const auto& m : *side) {
                    rm.bases.push_back(m.base);
                    rm.men.push_back(m.id);
                }
                if (std::ranges::all_of(rm.men, [](std::uint32_t id) { return id == 0; })) rm.men.clear();
                rm.stripped = f.stripped && kw && !kw->beast;
                rm.named = *namedP;
                rm.scorched = after && ko && ko->role == SquadRole::Dragons;  // burnt where the dragon caught them
                // The fresh dead of men draw the hold's scavengers.
                if (after && kw && !kw->beast && alifeRng_.chance(A::kScavengerChance)) {
                    const std::string& wk = data_.alife.graphs[a.world].key;
                    for (const auto& k : data_.alife.kinds)
                        if (k.scavenges && (k.worlds.empty() || std::ranges::find(k.worlds, wk) != k.worlds.end())) {
                            rm.scavenger = k.key;
                            rm.scavengers = static_cast<std::uint8_t>(alifeRng_.range(1, A::kScavengersMax));
                            break;
                        }
                }
            }
            laid.push_back(rm.id);
            remains_.push_back(std::move(rm));
        }
    }
    for (auto& h : f.helpers) h.fell.clear();
    if (!f.met)
        for (const auto id : laid) alifeCarrion(id);  // wolves and robbers (world_squadwar.cpp)
}

// Of a squad's dead, some are its outfit's named men, as in a war battle (world_wars.cpp killMembers): one of its
// people from the hold the fight was in, free to be out on the road (not its leader, not away after the player, not
// the player's nemesis: he is the player's to settle, and never a locked lore officer or a wipeable outfit's last
// seats). Some are only wounded, some spared by their patron. Returns how many of the dead were men the sim does not
// name (taken off the outfit's count by alifeDeaths).
int World::alifeNamedDeaths(const Squad& s, int dead, const std::string& hold, std::vector<PersonId>& fallen) {
    const SquadKind* k = data_.alife.kind(s.kind);
    const Outfit* o = outfit(s.outfit);
    if (dead <= 0 || !settings_.alife.namedDeaths || !o || hold.empty() || !k || k->role == SquadRole::Dragons) return dead;
    const PersonId leader = o->leader;
    const std::string outfitName = o->name;
    // A hold's guards are few and known by name: rarely one of them, and not again for days.
    const bool guards = k->role == SquadRole::Patrol;
    int unnamed = 0;
    for (int i = 0; i < dead; ++i) {
        if (guards && alifeGuardFell_.contains(o->key) && now_ - alifeGuardFell_[o->key] < std::int64_t{ A::kNamedGuardDays } * kHoursPerDay) {
            ++unnamed;
            continue;
        }
        if (!alifeRng_.chance(guards ? A::kNamedGuardChance : A::kNamedDeathChance)) {
            ++unnamed;
            continue;
        }
        std::vector<PersonId> r = roster(s.outfit);
        std::erase_if(r, [&](PersonId id) {
            const Person& p = people_.at(id);
            return id == leader || p.lastSeenHold != hold || p.nemesis || shieldedFromSim(p) || onJourney(id) ||
                   std::ranges::find(fallen, id) != fallen.end();
        });
        if (r.empty()) {
            ++unnamed;
            continue;
        }
        Person& v = people_.at(r[static_cast<std::size_t>(alifeRng_.range(0, static_cast<int>(r.size()) - 1))]);
        if (guards) alifeGuardFell_[o->key] = now_;  // wounded or dead, the hold has lost a man it knows for now
        if (alifeRng_.chance(rules::kBattleWounded)) {  // carried off alive, marked for life
            static constexpr BeatenBy kRoad[]{ BeatenBy::Blade, BeatenBy::Blade, BeatenBy::Blunt, BeatenBy::Arrow };
            if (const int inj = injure(v, kRoad[alifeRng_.range(0, 3)]); inj >= 0)
                v.story.push_back({ dateOf(now_).year, std::format("Wounded fighting for {} on the roads of {}; carries {} since.", outfitName, hold,
                                                                   rules::kInjuryWhat[inj]), now_ });
            continue;
        }
        if (patronSaves(v)) continue;
        fallen.push_back(v.id);
        recordDeath(v.id, false, hold);
    }
    return unnamed;
}

void World::alifeNews(const std::string& text, OutfitId a, OutfitId b, const std::string& hold, const std::vector<PersonId>& people, bool always) {
    const std::int64_t day = now_ / kHoursPerDay;
    if (day != alifeNewsDay_) {
        alifeNewsDay_ = day;
        alifeNewsToday_ = alifeNotableToday_ = 0;
    }
    if (alifeNewsToday_ >= A::kChroniclePerDay && people.empty() && !always) return;  // a named man's death, a dragon down: always told
    ++alifeNewsToday_;
    log(EventKind::Roads, text, people, a, b, hold, false);
}

// Not one more fight: a sale, a man of fame, a camp taken. A few a day are told even when the fights filled the day.
void World::alifeNotable(const std::string& text, OutfitId of, const std::string& hold) {
    if (now_ / kHoursPerDay != alifeNewsDay_) alifeNotableToday_ = 0;
    const bool room = alifeNotableToday_ < A::kNotablePerDay;
    const int told = alifeNewsToday_;
    alifeNews(text, of, kNoOutfit, hold, {}, room);
    if (!room) return;
    ++alifeNotableToday_;
    if (alifeNewsToday_ > told) alifeNewsToday_ = told;  // not off the fights' share
    else alifeNewsToday_ = 0;                            // a new day began with it
}

// Hostile squads near each other fight, if one of them wants to.
void World::alifeEncounters(double hour) {
    std::map<std::tuple<int, int, int>, std::vector<std::size_t>> near;
    constexpr float kCell = A::kFightRange;
    for (std::size_t i = 0; i < squads_.size(); ++i) {
        const Squad& s = squads_[i];
        if (s.online || s.battle || s.members.empty()) continue;
        const GraphPoint p = squadPos(s);
        near[{ s.world, static_cast<int>(std::floor(p.x / kCell)), static_cast<int>(std::floor(p.y / kCell)) }].push_back(i);
    }
    std::vector<std::pair<std::size_t, std::size_t>> pairs;
    for (const auto& [key, list] : near) {
        const auto [w, cx, cy] = key;
        for (int dx = -1; dx <= 1; ++dx)
            for (int dy = -1; dy <= 1; ++dy) {
                auto it = near.find({ w, cx + dx, cy + dy });
                if (it == near.end()) continue;
                for (std::size_t i : list)
                    for (std::size_t j : it->second)
                        if (i < j) pairs.emplace_back(i, j);
            }
    }
    std::ranges::sort(pairs);
    pairs.erase(std::unique(pairs.begin(), pairs.end()), pairs.end());
    for (const auto& [i, j] : pairs) {
        Squad& a = squads_[i];
        Squad& b = squads_[j];
        if (a.members.empty() || b.members.empty() || a.online || b.online || a.battle || b.battle) continue;
        if (now_ - a.lastFight < A::kFightCooldown || now_ - b.lastFight < A::kFightCooldown) continue;
        if (dist2d(squadPos(a), squadPos(b)) > A::kFightRange) continue;
        auto wants = [&](const Squad& x, const Squad& y) {
            if (!alifeHostile(x, y)) return false;
            const SquadKind* k = data_.alife.kind(x.kind);
            const float ratio = k && k->role == SquadRole::Predators ? A::kPredatorRatio : A::kAttackRatio;
            if (x.morale < A::kReturnMorale) return false;
            return squadStrength(x) >= ratio * squadStrength(y);
        };
        const bool ab = wants(a, b), ba = wants(b, a);
        if (!ab && !ba) continue;
        Squad& att = ab ? a : b;
        Squad& def = ab ? b : a;
        const SquadKind* kd = data_.alife.kind(def.kind);
        if (kd && kd->role == SquadRole::Travellers && alifeRng_.chance(A::kEscapeChance)) {
            att.lastFight = def.lastFight = now_;  // they got away this time
            continue;
        }
        if (!settings_.alife.midFight) {
            alifeFight(att, def);
            continue;
        }
        SquadBattle f = alifeBattleBegin(att, def);
        f.next = hour;
        att.battle = def.battle = f.id;
        battles_.push_back(std::move(f));
        alifeCallFriends(battles_.back());
    }
}

// ---- goals --------------------------------------------------------------------------------------------------------

void World::alifeSetGoal(Squad& s, SquadGoal goal, int target, std::uint32_t node, int hours) {
    s.goal = goal;
    s.target = target;
    s.until = hours > 0 ? now_ + hours : 0;
    const WorldGraph& g = data_.alife.graphs[s.world];
    std::uint32_t to = node;
    if (to == kNoNode && target >= 0) to = g.sites[static_cast<std::size_t>(target)].node;
    if (goal == SquadGoal::Return) {
        to = s.lair != kNoNode ? s.lair : s.home >= 0 ? g.sites[static_cast<std::size_t>(s.home)].node : kNoNode;
        s.target = s.home;
    }
    if (to == kNoNode) {
        s.path.clear();
        s.arrived = true;
        return;
    }
    if (!alifeGoTo(s, to)) {
        s.path.clear();
        s.arrived = true;
        s.goal = SquadGoal::Hold;
        s.until = now_ + 2;
    }
}

bool World::alifeAtHome(const Squad& s) const {
    if (s.edge != kNoNode) return false;
    if (s.lair != kNoNode) return s.at == s.lair;
    return s.home >= 0 && data_.alife.graphs[s.world].sites[static_cast<std::size_t>(s.home)].node == s.at;
}

// A random node of a kind within `range` of `from` (and in `hold` when given).
std::uint32_t World::alifePickNode(std::uint8_t world, const GraphPoint& from, float range, NodeKind kind, const std::string& hold) {
    const WorldGraph& g = data_.alife.graphs[world];
    std::vector<std::uint32_t> cands;
    const int reach = static_cast<int>(std::ceil(range / 8192.0f));
    const int bx = static_cast<int>(std::floor(from.x / 8192.0f)), by = static_cast<int>(std::floor(from.y / 8192.0f));
    for (int gx = bx - reach; gx <= bx + reach; ++gx)
        for (int gy = by - reach; gy <= by + reach; ++gy) {
            auto it = g.buckets.find({ gx, gy });
            if (it == g.buckets.end()) continue;
            for (std::uint32_t n : it->second) {
                if (g.nodes[n].kind != kind) continue;
                if (!hold.empty() && g.holdOf(n) != hold) continue;
                const float d = dist2d(g.nodes[n].p, from);
                if (d <= range && d > range * 0.2f) cands.push_back(n);
            }
        }
    if (cands.empty()) return kNoNode;
    return cands[static_cast<std::size_t>(alifeRng_.range(0, static_cast<int>(cands.size()) - 1))];
}

void World::alifePickGoal(Squad& s) {
    const SquadKind* k = data_.alife.kind(s.kind);
    if (!k) return;
    if (s.goal != SquadGoal::Help) s.helps = 0;
    s.carrion = 0;
    if (k->role == SquadRole::Hunters) return rivalGoal(s);  // world_squadmeet.cpp
    if (s.raid && k->role == SquadRole::WarBand && marchGoal(s)) return;  // on a march (world_squadwar.cpp)
    if (k->role == SquadRole::Traders) return traderGoal(s);  // world_squadlife.cpp
    if (command_ && command_->squad == s.id) return commandGoal(s);
    if (lostOf(s.id)) return alifeSetGoal(s, SquadGoal::Hold, -1, kNoNode, 24);
    const WorldGraph& g = data_.alife.graphs[s.world];
    const GraphPoint here = squadPos(s);
    float health = 0;
    for (const auto& m : s.members) health += m.health;
    health /= std::max<std::size_t>(1, s.members.size());
    const bool home = alifeAtHome(s);
    if (!home && (health < A::kReturnHealth || s.morale < A::kReturnMorale) && k->role != SquadRole::Travellers &&
        k->role != SquadRole::RaidParty) {
        alifeSetGoal(s, SquadGoal::Return);
        return;
    }
    const std::string hold = g.holdOf(s.at);
    const GraphPoint homeP = s.lair != kNoNode ? g.nodes[s.lair].p : s.home >= 0 ? g.nodes[g.sites[static_cast<std::size_t>(s.home)].node].p : here;
    struct Option {
        SquadGoal goal;
        float weight;
        int target = -1;
        std::uint32_t node = kNoNode;
        int hours = 0;
    };
    std::vector<Option> opts;
    auto hold_ = [&](float w) { opts.push_back({ home ? SquadGoal::Hold : SquadGoal::Return, w, -1, kNoNode, alifeRng_.range(A::kHoldHoursMin, A::kHoldHoursMax) }); };
    // The new owners of a captured camp keep it.
    if (s.home >= 0 && (k->role == SquadRole::Bandits || k->role == SquadRole::WarBand))
        if (const auto held = siteHolds_.find({ s.world, s.home }); held != siteHolds_.end() && held->second.taken && held->second.squad == s.id) {
            if (home) alifeSetGoal(s, SquadGoal::Hold, -1, kNoNode, A::kHoldHoursMax);
            else alifeSetGoal(s, SquadGoal::Return);
            return;
        }
    // What they took off the dead goes to a fence outside the nearest town.
    if ((k->role == SquadRole::Bandits || k->role == SquadRole::WarBand) && s.loot >= A::kSellWorth)
        if (const std::uint32_t fence = squadFence(s); fence != kNoNode && fence != s.at) opts.push_back({ SquadGoal::Sell, A::kSell, -1, fence });
    // Pelts, ore, a ruin: what the country has to give (world_squadlife.cpp).
    if (k->role == SquadRole::Bandits || k->role == SquadRole::WarBand || (k->role == SquadRole::Travellers && (s.target < 0 || s.arrived)))
        if (int site = -1; alifeRng_.chance(0.5f)) {
            std::uint32_t node = kNoNode;
            if (gatherPick(s, site, node)) opts.push_back({ SquadGoal::Gather, A::kGather * (find_ && site >= 0 && site == find_->site && s.world == find_->world ? 4.0f : 1.0f), site, node });
        }
    switch (k->role) {
    case SquadRole::Bandits: {
        hold_(A::kHold);
        const std::uint32_t road = alifePickNode(s.world, homeP, A::kWatchRange, NodeKind::Road, {});
        const int hour = dateOf(now_).hour;
        if (road != kNoNode) opts.push_back({ SquadGoal::Watch, A::kWatch * (hour >= 6 && hour < 22 ? 1.0f : 0.6f), -1, road,
                                              alifeRng_.range(A::kWatchHoursMin, A::kWatchHoursMax) });
        break;
    }
    case SquadRole::Patrol: {
        // Another town, fort or camp of the hold (never the one it stands at).
        std::vector<int> stops;
        for (std::size_t i = 0; i < g.sites.size(); ++i) {
            const GraphSite& st = g.sites[i];
            if (st.hold != hold || g.sites[i].node == s.at) continue;
            if (std::ranges::find(k->homes, st.kind) == k->homes.end()) continue;
            stops.push_back(static_cast<int>(i));
        }
        if (!stops.empty()) opts.push_back({ SquadGoal::Patrol, A::kPatrol, stops[static_cast<std::size_t>(alifeRng_.range(0, static_cast<int>(stops.size()) - 1))] });
        if (!home) opts.push_back({ SquadGoal::Return, A::kHold * 0.5f });
        else hold_(A::kHold * 0.4f);
        // A bandit camp near the roads of the hold, held by fewer than they are.
        for (const auto& [key, sh] : siteHolds_) {
            if (key.first != s.world || sh.squad == 0) continue;
            const GraphSite& st = g.sites[static_cast<std::size_t>(key.second)];
            if (st.kind != "bandit_camp" || st.hold != hold || dist2d(g.nodes[st.node].p, homeP) > A::kClearRange) continue;
            if (alifeSiteBusy(s.world, key.second)) continue;
            const Squad* gar = squad(sh.squad);
            if (gar && squadStrength(*gar) * A::kClearOdds > squadStrength(s)) continue;
            opts.push_back({ SquadGoal::Clear, A::kClear, key.second });
        }
        break;
    }
    case SquadRole::WarBand: {
        hold_(A::kHold);
        const std::uint32_t road = alifePickNode(s.world, homeP, A::kRoamRange, NodeKind::Road, {});
        if (road != kNoNode) opts.push_back({ SquadGoal::Roam, A::kRoam, -1, road, alifeRng_.range(A::kRoamHoursMin, A::kRoamHoursMax) });
        // A bandit camp worth having, held by fewer than they are: theirs from then on.
        if (settings_.alife.campOwners)
            for (const auto& [key, sh] : siteHolds_) {
                if (key.first != s.world || sh.squad == 0 || sh.squad == s.id) continue;
                const GraphSite& st = g.sites[static_cast<std::size_t>(key.second)];
                if (st.kind != "bandit_camp" || dist2d(g.nodes[st.node].p, homeP) > A::kClearRange || alifeSiteBusy(s.world, key.second)) continue;
                const Squad* gar = squad(sh.squad);
                if (!gar || gar->outfit == s.outfit || gar->online || squadStrength(*gar) * A::kClearOdds > squadStrength(s)) continue;
                opts.push_back({ SquadGoal::Clear, A::kCapture, key.second });
                break;
            }
        break;
    }
    case SquadRole::Travellers: {
        if (s.target >= 0 && !s.arrived) return;  // still on the way
        std::vector<int> towns;
        for (std::size_t i = 0; i < g.sites.size(); ++i)
            if (isTown(g.sites[i]) && g.sites[i].node != s.at && dist2d(g.nodes[g.sites[i].node].p, here) <= A::kTravelMax) towns.push_back(static_cast<int>(i));
        if (!towns.empty()) opts.push_back({ SquadGoal::Travel, 1.0f, towns[static_cast<std::size_t>(alifeRng_.range(0, static_cast<int>(towns.size()) - 1))] });
        break;
    }
    case SquadRole::Predators: {
        const int month = dateOf(now_).month;
        if (k->hibernates && (month >= A::kHibernateFirstMonth || month <= A::kHibernateLastMonth)) {
            // Winter: back to the den and asleep there (no roaming, no hunting).
            if (home) alifeSetGoal(s, SquadGoal::Hold, -1, kNoNode, A::kHibernateHours);
            else alifeSetGoal(s, SquadGoal::Return);
            return;
        }
        hold_(A::kHold * 0.7f);
        const std::uint32_t wild = alifePickNode(s.world, homeP, A::kLairRange, NodeKind::Wild, {});
        if (wild != kNoNode) opts.push_back({ SquadGoal::Roam, A::kRoam, -1, wild, alifeRng_.range(A::kRoamHoursMin, A::kRoamHoursMax) });
        // Weaker squads nearby are prey.
        const float mine = squadStrength(s);
        for (const auto& o : squads_) {
            if (o.world != s.world || o.members.empty() || o.online || !alifeHostile(s, o)) continue;
            if (mine < A::kPredatorRatio * squadStrength(o)) continue;
            if (dist2d(squadPos(o), here) > A::kHuntRange) continue;
            Option opt{ SquadGoal::Hunt, A::kHunt, -1, kNoNode, 3 };
            opt.node = o.edge == kNoNode ? o.at : (data_.alife.graphs[o.world].edges[o.edge].a == o.at ? data_.alife.graphs[o.world].edges[o.edge].b : o.at);
            opts.push_back(opt);
            s.prey = o.id;
            break;
        }
        break;
    }
    case SquadRole::Dragons: {
        if (!home) {  // one flight, then back to its lair to rest
            alifeSetGoal(s, SquadGoal::Return);
            return;
        }
        opts.push_back({ SquadGoal::Hold, A::kHold, -1, kNoNode, alifeRng_.range(A::kDragonRestHoursMin, A::kDragonRestHoursMax) });
        if (alifeRng_.chance(A::kDragonTownShare)) {
            std::vector<int> towns;
            for (std::size_t i = 0; i < g.sites.size(); ++i)
                if (isTown(g.sites[i]) && dist2d(g.nodes[g.sites[i].node].p, homeP) <= A::kDragonRoamRange) towns.push_back(static_cast<int>(i));
            if (!towns.empty())
                opts.push_back({ SquadGoal::Roam, A::kRoam, towns[static_cast<std::size_t>(alifeRng_.range(0, static_cast<int>(towns.size()) - 1))], kNoNode, 2 });
        } else if (const std::uint32_t road = alifePickNode(s.world, homeP, A::kDragonRoamRange, NodeKind::Road, {}); road != kNoNode) {
            opts.push_back({ SquadGoal::Roam, A::kRoam, -1, road, 2 });
        }
        const float mine = squadStrength(s);
        for (const auto& o : squads_) {
            if (o.world != s.world || o.members.empty() || o.online || o.id == s.id || !alifeHostile(s, o)) continue;
            if (mine < A::kPredatorRatio * squadStrength(o) || dist2d(squadPos(o), here) > A::kDragonHuntRange) continue;
            Option opt{ SquadGoal::Hunt, A::kDragonHunt, -1, o.at, 4 };
            opts.push_back(opt);
            s.prey = o.id;
            break;
        }
        break;
    }
    case SquadRole::RaidParty:
        return;  // it marches until it arrives (alifeRaidParties)
    default: break;
    }
    if (opts.empty()) {
        alifeSetGoal(s, SquadGoal::Hold, -1, kNoNode, 3);
        return;
    }
    std::vector<float> w;
    for (const auto& o : opts) w.push_back(o.weight);
    const Option& pick = opts[alifeRng_.weighted(w)];
    alifeSetGoal(s, pick.goal, pick.target, pick.node, pick.hours);
}

// The squad got where it was going: what that means.
void World::alifeArrive(Squad& s) {
    const SquadKind* k = data_.alife.kind(s.kind);
    if (!k) return;
    const WorldGraph& g = data_.alife.graphs[s.world];
    s.arrived = false;
    if (tag_ && tag_->squad == s.id) tagOver(&s, TagEnd::There);
    if (k->role == SquadRole::Hunters) return rivalArrive(s);
    if (k->role == SquadRole::Traders) return traderGoal(s);
    if (command_ && command_->squad == s.id && !s.raid && commandArrive(s)) return;
    switch (s.goal) {
    case SquadGoal::Travel:  // in town: a night or a day there (never brought online inside it), then the next town
        s.home = s.target;
        if (s.target >= 0) squadSell(s, g.sites[static_cast<std::size_t>(s.target)].name, g.sites[static_cast<std::size_t>(s.target)].hold);
        alifeSetGoal(s, SquadGoal::Hold, -1, kNoNode, alifeRng_.range(A::kTravellerStayMin, A::kTravellerStayMax));
        return;
    case SquadGoal::Patrol:
        if (s.target >= 0)
            if (const GraphSite& st = g.sites[static_cast<std::size_t>(s.target)]; isTown(st)) squadSell(s, st.name, st.hold);
        break;
    case SquadGoal::Sell: {
        const GraphSite* town = nullptr;
        for (const auto& st : g.sites)
            if (isTown(st) && (!town || dist2d(g.nodes[st.node].p, squadPos(s)) < dist2d(g.nodes[town->node].p, squadPos(s)))) town = &st;
        if (town) squadSell(s, town->name, town->hold);
        alifeSetGoal(s, SquadGoal::Return);
        return;
    }
    case SquadGoal::Gather:
        if (!s.until) s.until = now_ + alifeRng_.range(A::kGatherHoursMin, A::kGatherHoursMax);
        if (now_ < s.until) {  // at it
            s.arrived = true;
            return;
        }
        squadGather(s);
        break;
    case SquadGoal::Help:
        if (s.helps) {  // it stands near and will be in it (alifeJoinFights)
            alifeSetGoal(s, SquadGoal::Help, -1, s.at, 1);
            return;
        }
        break;
    case SquadGoal::March:
        if (k->role == SquadRole::WarBand) break;  // short of the camp: the hour is not come
        s.members.clear();  // at the raid: the raid settles itself (world_raids.cpp); the party is off the roads
        return;
    case SquadGoal::Take: {
        if (s.target < 0) break;
        SiteHold& sh = siteHolds_[{ s.world, s.target }];
        if (sh.squad == 0 && sh.emptyUntil <= now_) {
            alifeMoveIn(s.world, s.target, s);
            s.home = s.target;
            const GraphSite& st = g.sites[static_cast<std::size_t>(s.target)];
            alifeNews(std::format("{} moved into {}.", squadName(s) == "bandits" ? "Bandits" : squadName(s), st.name), s.outfit, kNoOutfit, st.hold);
        }
        break;
    }
    case SquadGoal::Clear: {
        if (s.target < 0) break;
        SiteHold& sh = siteHolds_[{ s.world, s.target }];
        const GraphSite& st = g.sites[static_cast<std::size_t>(s.target)];
        Squad* gar = sh.squad ? squadMut(sh.squad) : nullptr;
        const SquadKind* garK = gar ? data_.alife.kind(gar->kind) : nullptr;
        const std::string holders = gar && garK && garK->role != SquadRole::Bandits ? squadName(*gar) : "the bandits";
        if (gar && gar->battle) alifeBattleClose(gar->battle);
        if (gar && !gar->members.empty() && !gar->online) {
            const std::size_t before = remains_.size();
            const std::string garKind = gar->kind;
            alifeFight(s, *gar);
            // The garrison's dead are the camp's own occupants, laid dead by the game when the player comes
            // (alifeClearedCamps): no bodies of their own beside them.
            if (settings_.alife.aftermath && !st.location.empty() && !sh.taken)  // new owners are bodies like any others
                remains_.erase(std::remove_if(remains_.begin() + static_cast<std::ptrdiff_t>(before), remains_.end(),
                                              [&](const Remains& r) { return r.kind == garKind; }),
                               remains_.end());
        }
        gar = sh.squad ? squadMut(sh.squad) : nullptr;
        if (!gar || gar->members.empty() || gar->goal == SquadGoal::Return || !alifeAtHome(*gar)) {
            if (gar && !gar->members.empty()) {  // broken: they scatter
                gar->home = -1;
                gar->members.clear();
            }
            const bool shown = sh.taken;  // whoever lay there was not the game's own: those died before
            sh.squad = 0;
            sh.emptyUntil = now_ + std::int64_t{ alifeRng_.range(A::kEmptyDaysMin, A::kEmptyDaysMax) } * kHoursPerDay;
            sh.taken = false;
            if (!shown) {
                sh.byGuards = settings_.alife.aftermath && !s.members.empty() && !st.location.empty();
                sh.settled = false;
            }
            if (!s.members.empty() && k->role == SquadRole::WarBand) {  // theirs now
                alifeMoveIn(s.world, s.target, s);
                s.home = s.target;
                std::string who = squadName(s);
                who[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(who[0])));
                alifeNotable(std::format("{} took {} from {} and hold it now.", who, st.name, holders), s.outfit, st.hold);
            } else if (!s.members.empty())
                alifeNews(std::format("The guards of {} cleared {} out of {}.", st.hold, holders, st.name), s.outfit, kNoOutfit, st.hold);
        }
        break;
    }
    default: break;
    }
    if (!s.members.empty()) alifePickGoal(s);
}

// ---- spawning ------------------------------------------------------------------------------------------------------

std::vector<std::string> World::alifeBases(const Squad& s) const {
    std::vector<std::string> out;
    const SquadKind* k = data_.alife.kind(s.kind);
    if (!k) return out;
    if (!k->leaderBase.empty()) out.push_back(k->leaderBase);
    if (!k->bases.empty()) {
        out.insert(out.end(), k->bases.begin(), k->bases.end());
    } else if (!k->basesBySide.empty()) {
        const WorldGraph& g = data_.alife.graphs[s.world];
        const std::string hold = s.home >= 0 ? g.sites[static_cast<std::size_t>(s.home)].hold : g.holdOf(s.at);
        auto side = data_.alife.holdSide.find(hold);
        auto it = side != data_.alife.holdSide.end() ? k->basesBySide.find(side->second) : k->basesBySide.end();
        if (it == k->basesBySide.end()) it = k->basesBySide.begin();
        out.insert(out.end(), it->second.begin(), it->second.end());
    }
    return out;
}

Squad* World::alifeSpawn(const SquadKind& k, std::uint8_t world, int home, std::uint32_t lair, OutfitId outfit, int size) {
    if (squads_.size() >= static_cast<std::size_t>(A::kMaxSquads)) return nullptr;
    const WorldGraph& g = data_.alife.graphs[world];
    const std::uint32_t node = lair != kNoNode ? lair : g.sites[static_cast<std::size_t>(home)].node;
    // Never in front of the player: not inside the online radius.
    if (alifeHavePlayer_ && data_.alife.graphIndex(alifePlayer_.world) == world &&
        dist2d(g.nodes[node].p, { alifePlayer_.x, alifePlayer_.y, alifePlayer_.z }) < alifeOfflineRadius())
        return nullptr;
    Squad s;
    s.id = nextSquad_++;
    s.kind = k.key;
    s.outfit = outfit;
    s.world = world;
    s.at = node;
    s.home = home;
    s.lair = lair;
    s.born = now_;
    s.movedAt = static_cast<double>(now_);
    const int n = size > 0 ? size : alifeRng_.range(k.sizeMin, k.sizeMax);
    const std::size_t nb = alifeBases(s).size();
    for (int i = 0; i < n; ++i) {
        SquadMember m;
        if (!k.leaderBase.empty() && i == 0) m.base = 0;
        else if (nb > 0) m.base = static_cast<std::uint8_t>(k.leaderBase.empty() ? alifeRng_.range(0, static_cast<int>(nb) - 1)
                                                                                 : alifeRng_.range(1, static_cast<int>(std::max<std::size_t>(1, nb - 1))));
        s.members.push_back(m);
    }
    s.startSize = n;
    squadMen(s);
    squads_.push_back(std::move(s));
    Squad& out = squads_.back();
    alifePickGoal(out);
    return &squads_.back();
}

float World::alifeOfflineRadius() const {
    const float on = settings_.alife.onlineRadius > 0 ? settings_.alife.onlineRadius : A::kOnlineRadius;
    return on * (A::kOfflineRadius / A::kOnlineRadius);
}

bool World::alifeSiteBusy(std::uint8_t world, int site) const {
    if (site < 0) return false;
    const GraphSite& st = data_.alife.graphs[world].sites[static_cast<std::size_t>(site)];
    return std::ranges::find(alifePlayer_.busy, st.location) != alifePlayer_.busy.end();
}

// One round of population: each kind, each hold, under its cap, by its daily rate (seeding fills a share at once).
void World::alifePopulate(bool seeding) {
    const float scale = settings_.alife.spawnScale;
    std::map<std::tuple<std::string, int, std::string, OutfitId>, int> count;  // (kind, world, hold, outfit) -> squads
    for (const auto& s : squads_) {
        if (s.members.empty()) continue;
        const WorldGraph& g = data_.alife.graphs[s.world];
        const std::string hold = s.home >= 0 ? g.sites[static_cast<std::size_t>(s.home)].hold : g.holdOf(s.lair != kNoNode ? s.lair : s.at);
        ++count[{ s.kind, s.world, hold, s.outfit }];
    }
    std::set<std::uint32_t> lairsTaken;
    for (const auto& s : squads_)
        if (s.lair != kNoNode) lairsTaken.insert(s.lair);
    for (const SquadKind& k : data_.alife.kinds) {
        if (!alifeRoleOn(k.role) || k.role == SquadRole::RaidParty || k.perHold <= 0) continue;
        if (k.gate == "dragonborn" && !playerRenown_.dragonborn) continue;  // the dragons are not back yet
        for (std::size_t wi = 0; wi < data_.alife.graphs.size(); ++wi) {
            const WorldGraph& g = data_.alife.graphs[wi];
            if (!k.worlds.empty() && std::ranges::find(k.worlds, g.key) == k.worlds.end()) continue;
            const auto w = static_cast<std::uint8_t>(wi);
            int inWorld = 0;
            for (const auto& s : squads_) inWorld += s.world == w && s.kind == k.key && !s.members.empty();
            // Who fields squads of this kind: nobody (bandits, beasts, travellers), the hold's guard outfit, or each war-band outfit.
            for (const std::string& hold : g.holds) {
                if (hold.empty()) continue;
                std::vector<OutfitId> sides;
                if (k.role == SquadRole::Patrol) {
                    std::string key = k.outfit;
                    if (auto at = key.find("{hold}"); at != std::string::npos) key.replace(at, 6, lower(hold));
                    const Outfit* o = outfitByKey(key);
                    if (!o || !o->present()) continue;
                    sides.push_back(o->id);
                } else if (k.role == SquadRole::WarBand) {
                    for (const std::string& key : k.outfits.empty() ? data_.alife.warbandOutfits : k.outfits)
                        if (const Outfit* o = outfitByKey(key); o && o->present() && !o->lastStand()) sides.push_back(o->id);
                } else if (!k.outfit.empty()) {  // dragons: Alduin's brood, while it walks Skyrim
                    const Outfit* o = outfitByKey(k.outfit);
                    if (!o || !o->present()) continue;
                    sides.push_back(o->id);
                } else {
                    sides.push_back(kNoOutfit);
                }
                for (OutfitId side : sides) {
                    const float surge = surgeOf(side, &Surge::squads);  // a quest stirs them up (world_surges.cpp)
                    const int cap = static_cast<int>(std::lround(k.perHold * surge));
                    int& have = count[{ k.key, static_cast<int>(w), hold, side }];
                    int want = seeding ? static_cast<int>(std::lround(cap * A::kSeedShare)) : (alifeRng_.chance(std::min(1.0f, k.daily * scale * surge)) ? 1 : 0);
                    if (k.role == SquadRole::Bandits && seeding) want = cap;  // the camps are held from the start
                    for (int i = 0; i < want && have < cap && (k.worldMax <= 0 || inWorld < k.worldMax); ++i) {
                        // Where it lives.
                        int home = -1;
                        std::uint32_t lair = kNoNode;
                        std::vector<int> homes;
                        for (std::size_t si = 0; si < g.sites.size(); ++si) {
                            const GraphSite& st = g.sites[si];
                            if (st.hold != hold) continue;
                            if (k.role == SquadRole::WarBand) {
                                // One of its own camps here (by Location).
                                bool own = false;
                                for (const auto& c : camps_)
                                    own |= c.holder == side && c.location == st.location && c.gateQuest.empty() && c.dark.empty();
                                if (own) homes.push_back(static_cast<int>(si));
                                continue;
                            }
                            if (std::ranges::find(k.homes, st.kind) == k.homes.end()) continue;
                            if (k.role == SquadRole::Bandits) {
                                const SiteHold& sh = siteHolds_[{ w, static_cast<int>(si) }];
                                if (sh.squad != 0 || sh.emptyUntil > now_) continue;  // held, or cleared lately
                                // A camp world_camps.cpp gives an outfit is theirs, not plain bandits'.
                                bool outfitCamp = false;
                                for (const auto& c : camps_) outfitCamp |= c.location == st.location && c.holder != kNoOutfit;
                                if (outfitCamp) continue;
                            }
                            if ((k.role == SquadRole::Predators || k.role == SquadRole::Dragons) && lairsTaken.contains(st.node)) continue;
                            homes.push_back(static_cast<int>(si));
                        }
                        if (k.role == SquadRole::Predators && homes.empty()) {
                            // No den free in this hold: a lair out in the wilds, away from the towns.
                            for (int tries = 0; tries < 8 && lair == kNoNode; ++tries) {
                                const auto& nd = g.nodes[static_cast<std::size_t>(alifeRng_.range(0, static_cast<int>(g.nodes.size()) - 1))];
                                const auto n = static_cast<std::uint32_t>(&nd - g.nodes.data());
                                if (nd.kind != NodeKind::Wild || g.holdOf(n) != hold) continue;
                                bool nearTown = false;
                                for (const auto& st : g.sites) nearTown |= isTown(st) && dist2d(g.nodes[st.node].p, nd.p) < 12000.0f;
                                if (!nearTown && !lairsTaken.contains(n)) lair = n;
                            }
                        } else if (!homes.empty()) {
                            home = homes[static_cast<std::size_t>(alifeRng_.range(0, static_cast<int>(homes.size()) - 1))];
                            if (k.role == SquadRole::Predators || k.role == SquadRole::Dragons) {
                                lair = g.sites[static_cast<std::size_t>(home)].node;
                                home = -1;
                            }
                        }
                        if (home < 0 && lair == kNoNode) break;
                        int size = 0;
                        if (side != kNoOutfit && k.role != SquadRole::Dragons) {  // an outfit's men: never more than it has to spare
                            // (dragons come from the leveled lists, not the brood's own few named ones)
                            const Outfit* o = outfit(side);
                            const int spare = o ? o->men - o->wipe.floorMen : 0;
                            if (spare < k.sizeMin) break;
                            size = std::min(spare, alifeRng_.range(k.sizeMin, k.sizeMax));
                        }
                        Squad* s = alifeSpawn(k, w, home, lair, side, size);
                        if (!s) break;
                        ++have;
                        ++inWorld;
                        if (lair != kNoNode) lairsTaken.insert(lair);
                        if (k.role == SquadRole::Bandits) alifeMoveIn(w, home, *s);
                    }
                }
            }
        }
    }
}

// ---- raid parties: world_raids.cpp's planned raids, marched on the graph -----------------------------------------

void World::alifeRaidParties() {
    if (!alifeRoleOn(SquadRole::RaidParty)) return;
    const SquadKind* k = nullptr;
    for (const auto& kk : data_.alife.kinds)
        if (kk.role == SquadRole::RaidParty) k = &kk;
    if (!k) return;
    for (Raid& r : raids_) {
        if (r.end != RaidEnd::Pending) continue;
        PlannedEvent* e = plannedEvent(r.event);
        if (!e || e->state != PlannedState::Planned || now_ >= e->from) continue;
        // No rank and file, no column on the roads: a few named men ride quietly and the raid settles as it always has.
        if (e->unnamed <= 0) continue;
        bool marching = false;
        for (const auto& s : squads_) marching |= s.raid == r.event;
        if (marching || alifeRaidsSent_.contains(r.event)) continue;
        if (r.motive == RaidMotive::Ground) continue;  // a band marches for it, or nobody
        // Where it falls, and the raiders' camp nearest to it on the same graph.
        int world = -1, target = -1;
        for (std::size_t wi = 0; wi < data_.alife.graphs.size() && target < 0; ++wi) {
            auto it = data_.alife.graphs[wi].siteOf.find(e->spot.location);
            if (it != data_.alife.graphs[wi].siteOf.end()) {
                world = static_cast<int>(wi);
                target = it->second;
            }
        }
        if (target < 0) continue;
        const WorldGraph& g = data_.alife.graphs[static_cast<std::size_t>(world)];
        const GraphPoint tp = g.nodes[g.sites[static_cast<std::size_t>(target)].node].p;
        int from = -1;
        float best = 1e12f;
        for (const auto& c : camps_) {
            if (c.holder != r.raiders) continue;
            auto it = g.siteOf.find(c.location);
            if (it == g.siteOf.end() || it->second == target) continue;
            const float d = dist2d(g.nodes[g.sites[static_cast<std::size_t>(it->second)].node].p, tp);
            if (d < best) {
                best = d;
                from = it->second;
            }
        }
        if (from < 0) continue;
        std::vector<std::uint32_t> path;
        float cost = 0;
        if (!alifePath(static_cast<std::uint8_t>(world), g.sites[static_cast<std::size_t>(from)].node, g.sites[static_cast<std::size_t>(target)].node, path, &cost))
            continue;
        const double hoursOnRoad = cost / (A::kWalkUnitsPerSecond * alifeSecPerHour_ * k->speed);
        if (static_cast<double>(now_) < static_cast<double>(e->from) - hoursOnRoad - A::kRaidLeadHours) continue;  // not yet
        const int men = std::clamp(static_cast<int>(e->actors.size()) + e->unnamed, 2, A::kRaidPartyMax);
        // Placed even in sight of the player: it is offline only (the raids plugin owns the live march).
        Squad s;
        s.id = nextSquad_++;
        s.kind = k->key;
        s.outfit = r.raiders;
        s.world = static_cast<std::uint8_t>(world);
        s.at = g.sites[static_cast<std::size_t>(from)].node;
        s.home = from;
        s.born = now_;
        s.movedAt = static_cast<double>(now_);
        s.raid = r.event;
        for (int i = 0; i < men; ++i) s.members.push_back({});
        s.startSize = men;
        squads_.push_back(std::move(s));
        alifeSetGoal(squads_.back(), SquadGoal::March, target);
        alifeRaidsSent_.insert(r.event);
    }
    // A party cut down on the road: the raid falls through (not the player's doing; his own ambush is world_raids.cpp's).
    for (auto& s : squads_) {
        if (!s.raid) continue;
        if (const SquadKind* sk = data_.alife.kind(s.kind); sk && sk->role == SquadRole::WarBand) {
            marchHourly(s);
            continue;
        }
        Raid* r = nullptr;
        for (auto& rr : raids_)
            if (rr.event == s.raid) r = &rr;
        PlannedEvent* e = plannedEvent(s.raid);
        if (!r || !e || r->end != RaidEnd::Pending || e->state != PlannedState::Planned) {
            if (!e || e->state != PlannedState::Planned) s.members.clear();  // the raid is over (or began): the party is gone
            continue;
        }
        if (static_cast<float>(s.members.size()) < A::kRaidBrokenShare * static_cast<float>(std::max(1, s.startSize))) {
            foilPlanned(s.raid, "They were cut down on the road and never reached it.");
            finishRaid(*r, *e, RaidEnd::Foiled, false);
            alifeNews(std::format("{}'s raid on {} never came: they were cut down on the road.", outfits_[r->raiders].name, e->spot.name), r->raiders,
                      r->target, e->spot.hold);
            s.raid = 0;
            alifeSetGoal(s, SquadGoal::Return);
        }
    }
}

// ---- the rounds ---------------------------------------------------------------------------------------------------

void World::alifeHourly() {
    if (!alifeOn() || historyMode_) return;
    if (!alifeSeeded_) {
        alifeSeeded_ = true;
        alifePopulate(true);
    }
    // Move in steps, fights between them.
    const double end = static_cast<double>(now_);
    for (double t = end - 1.0 + A::kStepHours; t <= end + 1e-9; t += A::kStepHours) {
        for (auto& s : squads_) alifeMove(s, t);
        alifeBattles(t);
        alifeEncounters(t);
    }
    for (std::size_t i = 0; i < battles_.size(); ++i) alifeCallFriends(battles_[i]);
    alifeRaidParties();
    rivalsHourly();
    lostHourly();
    commandHourly();
    for (std::size_t i = 0; i < squads_.size(); ++i) {
        Squad& s = squads_[i];
        if (s.members.empty()) continue;
        squadMen(s);
        if (s.wasAt < 0 || now_ - s.wasAt >= A::kWasHours) {
            s.was = squadPos(s);
            s.wasAt = now_;
        }
        if (s.battle) continue;  // it is fighting
        if (alifeAtHome(s)) s.morale = std::min(1.0f, s.morale + A::kMoraleRegain);
        if (s.goal == SquadGoal::Hunt) {  // keep after the prey, or give it up
            const Squad* p = squad(s.prey);
            if (!p || p->members.empty() || p->online || now_ >= s.until) alifePickGoal(s);
            else if (!s.online && s.path.empty()) alifeGoTo(s, p->at);
            continue;
        }
        if (s.arrived && s.path.empty()) {
            if (s.goal == SquadGoal::Roam && s.target >= 0) {  // a dragon over a town: everyone saw it
                const SquadKind* k = data_.alife.kind(s.kind);
                const GraphSite& st = data_.alife.graphs[s.world].sites[static_cast<std::size_t>(s.target)];
                if (k && k->role == SquadRole::Dragons)
                    alifeNews(std::format("A dragon was seen circling over {}.", st.name), s.outfit, kNoOutfit, st.hold);
                s.target = -1;
            }
            if (s.goal == SquadGoal::Scavenge && s.carrion) alifeScavenge(s);
            if (s.goal == SquadGoal::Hold || s.goal == SquadGoal::Watch || s.goal == SquadGoal::Roam || s.goal == SquadGoal::Scavenge) {
                if (s.until && now_ < s.until) continue;  // staying put a while
                alifePickGoal(s);
            } else {
                alifeArrive(s);
            }
        } else if (s.until && now_ >= s.until && (s.goal == SquadGoal::Hold || s.goal == SquadGoal::Watch || s.goal == SquadGoal::Roam)) {
            alifePickGoal(s);
        }
    }
    alifePrune();
    squadReportsHourly();
}

// Squads with nobody left are gone; their camps empty.
void World::alifePrune() {
    for (auto it = squads_.begin(); it != squads_.end();) {
        if (!it->members.empty() || it->online) {
            ++it;
            continue;
        }
        for (auto& [key, sh] : siteHolds_)
            if (sh.squad == it->id) {
                sh.squad = 0;
                if (sh.taken) sh.emptyUntil = std::max(sh.emptyUntil, now_ + std::int64_t{ A::kEmptyDaysMin } * kHoursPerDay);
                sh.taken = false;
            }
        it = squads_.erase(it);
    }
}

void World::alifeDaily() {
    if (!alifeOn() || historyMode_) return;  // the years before the player: no squads (they would walk years at once)
    const WorldGraph* g0 = data_.alife.graphs.empty() ? nullptr : &data_.alife.graphs[0];
    (void)g0;
    for (auto& s : squads_) {
        const SquadKind* k = data_.alife.kind(s.kind);
        if (!k) {
            s.members.clear();
            continue;
        }
        if (alifeAtHome(s))
            for (auto& m : s.members) m.health = std::min(1.0f, m.health + A::kHealPerDay);
        // Travellers who never got there break up; a war band's camp lost to another outfit: home to another, or gone.
        if (k->role == SquadRole::Travellers && now_ - s.born > std::int64_t{ A::kTravellerDays } * kHoursPerDay && !s.online) s.members.clear();
        if (k->role == SquadRole::WarBand && s.home >= 0) {
            const WorldGraph& g = data_.alife.graphs[s.world];
            const std::string& loc = g.sites[static_cast<std::size_t>(s.home)].location;
            bool still = false;
            for (const auto& c : camps_) still |= c.location == loc && c.holder == s.outfit;
            if (const auto held = siteHolds_.find({ s.world, s.home }); held != siteHolds_.end() && held->second.squad == s.id && std::ranges::none_of(camps_, [&](const Camp& c) { return c.location == loc && c.holder != kNoOutfit; }))
                still = true;  // a bandit camp it took for its own
            if (!still) {
                int other = -1;
                for (const auto& c : camps_) {
                    if (c.holder != s.outfit) continue;
                    if (auto it = g.siteOf.find(c.location); it != g.siteOf.end()) other = it->second;
                }
                if (other < 0) {
                    if (!s.online) s.members.clear();
                } else {
                    s.home = other;
                    alifeSetGoal(s, SquadGoal::Return);
                }
            }
        }
        // A squad whose outfit is gone (wiped out, left Skyrim) breaks up.
        if (s.outfit != kNoOutfit) {
            const Outfit* o = outfit(s.outfit);
            if ((!o || !o->present()) && !s.online) s.members.clear();
        }
    }
    // Bandits split off to take an empty camp near theirs (four or more men, at home).
    for (std::size_t i = 0; i < squads_.size(); ++i) {
        Squad& s = squads_[i];
        const SquadKind* k = data_.alife.kind(s.kind);
        if (!k || k->role != SquadRole::Bandits || s.online || s.battle || s.members.size() < 4 || !alifeAtHome(s) || !alifeRoleOn(SquadRole::Bandits)) continue;
        const WorldGraph& g = data_.alife.graphs[s.world];
        int empty = -1;
        for (std::size_t si = 0; si < g.sites.size(); ++si) {
            if (g.sites[si].kind != "bandit_camp") continue;
            const SiteHold& sh = siteHolds_[{ s.world, static_cast<int>(si) }];
            if (sh.squad || sh.emptyUntil > now_ || alifeSiteBusy(s.world, static_cast<int>(si))) continue;
            bool outfitCamp = false;
            for (const auto& c : camps_) outfitCamp |= c.location == g.sites[si].location && c.holder != kNoOutfit;
            if (outfitCamp || dist2d(g.nodes[g.sites[si].node].p, squadPos(s)) > A::kTakeRange) continue;
            empty = static_cast<int>(si);
            break;
        }
        if (empty < 0 || !alifeRng_.chance(A::kTake)) continue;
        Squad split;
        split.id = nextSquad_++;
        split.kind = s.kind;
        split.world = s.world;
        split.at = s.at;
        split.home = s.home;
        split.born = now_;
        split.movedAt = static_cast<double>(now_);
        for (int m = 0; m < 2; ++m) {
            split.members.push_back(s.members.back());
            s.members.pop_back();
        }
        split.startSize = 2;
        squadWorth(split);
        squadWorth(s);
        squads_.push_back(std::move(split));
        alifeSetGoal(squads_.back(), SquadGoal::Take, empty);
    }
    // The game's own respawn fills a camp it was cleared out of again: bandits need no stand-ins then, others clear it anew.
    for (auto& [key, sh] : siteHolds_) {
        if (!sh.settled || now_ - sh.settledAt < std::int64_t{ A::kRespawnDays } * kHoursPerDay) continue;
        sh.settled = false;
        const Squad* gar = sh.squad ? squad(sh.squad) : nullptr;
        const SquadKind* gk = gar ? data_.alife.kind(gar->kind) : nullptr;
        if (!sh.taken || (gk && gk->role == SquadRole::Bandits && !gar->online)) sh.taken = sh.byGuards = false;
    }
    // A camp won in a war whose garrison is gone (or could not move in yet): its owners send others.
    for (std::size_t i = 0; i < camps_.size(); ++i) {
        const Camp& c = camps_[i];
        const Outfit* o = outfit(c.holder);
        if (!o || o->men - o->wipe.floorMen < A::kGarrison) continue;
        if (const OutfitId first = campFirst(c.location); first == c.holder || first == kNoOutfit) continue;
        bool held = false;
        for (const auto& [key, sh] : siteHolds_)
            held |= data_.alife.graphs[key.first].sites[static_cast<std::size_t>(key.second)].location == c.location && (sh.squad != 0 || sh.emptyUntil > now_);
        if (!held) alifeCampCaptured(static_cast<int>(i), c.holder);
    }
    landDaily();
    marchesDaily();
    rivalsDaily();
    findsDaily();
    tradersDaily();
    std::erase_if(smokes_, [&](const Smoke& s) { return s.until <= now_; });
    alifePopulate(false);
    std::erase_if(remains_, [&](const Remains& r) { return r.until <= now_; });
    alifePrune();
}

// The player cleared a Location (the game's cleared flag): a bandit camp's garrison, or a den's beasts, are dead.
void World::alifeLocationCleared(const std::string& location) {
    if (!alifeOn()) return;
    for (std::size_t wi = 0; wi < data_.alife.graphs.size(); ++wi) {
        const WorldGraph& g = data_.alife.graphs[wi];
        auto it = g.siteOf.find(location);
        if (it == g.siteOf.end() || g.sites[static_cast<std::size_t>(it->second)].location != location) continue;
        const int site = it->second;
        SiteHold& sh = siteHolds_[{ static_cast<std::uint8_t>(wi), site }];
        if (Squad* s = sh.squad ? squadMut(sh.squad) : nullptr; s && !s->online) s->members.clear();
        sh.squad = 0;
        sh.byGuards = sh.taken = false;  // the player's work: the game's occupants are already dead
        sh.settled = true;
        sh.settledAt = now_;
        sh.emptyUntil = now_ + std::int64_t{ alifeRng_.range(A::kEmptyDaysMin, A::kEmptyDaysMax) } * kHoursPerDay;
        for (auto& s : squads_)
            if (s.world == wi && s.lair == g.sites[static_cast<std::size_t>(site)].node && !s.online) s.members.clear();
    }
    alifePrune();
}

// ---- online and offline (the game asks every poll) ----------------------------------------------------------------

std::vector<SquadOrder> World::alifePoll(const AlifeContext& ctx) {
    std::vector<SquadOrder> out;
    alifePlayer_ = ctx;
    alifeHavePlayer_ = true;
    if (ctx.secondsPerHour > 1.0f) alifeSecPerHour_ = ctx.secondsPerHour;
    const bool on = alifeOn() && settings_.alife.online;
    const int wi = data_.alife.graphIndex(ctx.world);
    const GraphPoint player{ ctx.x, ctx.y, ctx.z };
    const float rOn = settings_.alife.onlineRadius > 0 ? settings_.alife.onlineRadius : A::kOnlineRadius;
    const float rOff = alifeOfflineRadius();
    // Offline squads walk on to this moment (the hourly round moves them in steps; this keeps them exact near the player).
    if (alifeOn() && ctx.hours > static_cast<double>(now_) - 1.0)
        for (auto& s : squads_)
            if (!s.online) alifeMove(s, ctx.hours);
    auto liveOf = [&](SquadId id) -> const AlifeContext::Live* {
        for (const auto& l : ctx.live)
            if (l.squad == id) return &l;
        return nullptr;
    };
    int liveSquads = 0, liveActors = 0;
    for (auto& s : squads_) {
        if (!s.online) continue;
        const AlifeContext::Live* l = liveOf(s.id);
        const WorldGraph& g = data_.alife.graphs[s.world];
        GraphPoint lp = squadPos(s);
        if (l && l->valid) {
            lp = { l->x, l->y, l->z };
            // The record follows the leader: the next point of its path once he is close to it.
            while (!s.path.empty() && dist2d(g.nodes[s.path.front()].p, lp) < 1500.0f) {
                s.at = s.path.front();
                s.edge = kNoNode;
                s.along = 0;
                s.path.erase(s.path.begin());
                if (s.path.empty()) s.arrived = true;
            }
        }
        const bool leave = !on || marchHidden(s) || wi != s.world || !ctx.outdoors || (l && !l->valid) || s.members.empty() || dist2d(lp, player) > rOff;
        SquadOrder o;
        o.squad = s.id;
        o.kindKey = s.kind;
        if (leave) {
            o.kind = SquadOrder::Kind::Despawn;
            out.push_back(std::move(o));
            continue;
        }
        ++liveSquads;
        liveActors += squadBodies(s);
        o.kind = SquadOrder::Kind::Move;
        alifeAim(s, lp, o);
        if (const SquadBattle* f = alifeBattleOf(s.helps); f && f->met && dist2d(lp, f->p) < A::kHelpJoin * 1.5f) o.foe = s.helpsA ? f->b : f->a;
        o.truce = underTruce(s.id);
        if (o.truce && standoff_ && (s.id == standoff_->a || s.id == standoff_->b)) o.sandbox = false;  // they stand where they are
        out.push_back(std::move(o));
    }
    squadSightings(ctx);
    if (on) roadsPoll(ctx);
    if (!on || wi < 0 || !ctx.outdoors) return out;
    // Who comes online: offline squads inside the radius, nearest first, within the caps.
    std::vector<std::pair<float, std::size_t>> cands;
    std::set<SquadId> fighting;  // a fight he walks into: both sides or neither, before anyone else
    int fightMen = 0;
    for (const auto& f : battles_) {
        if (f.met || f.world != wi || dist2d(f.p, player) > rOn) continue;
        const Squad* a = squad(f.a);
        const Squad* b = squad(f.b);
        if (!a || !b || a->online || b->online || marchHidden(*a) || marchHidden(*b) || a->members.empty() || b->members.empty() || a->retryAt > now_ || b->retryAt > now_) continue;
        const SquadKind *ka = data_.alife.kind(a->kind), *kb = data_.alife.kind(b->kind);
        if (!ka || !kb || ka->role == SquadRole::RaidParty || kb->role == SquadRole::RaidParty) continue;
        const int men = squadBodies(*a) + squadBodies(*b);
        if (liveSquads + static_cast<int>(fighting.size()) + 2 > settings_.alife.maxSquads || liveActors + fightMen + men > settings_.alife.maxActors) continue;
        fighting.insert(a->id);
        fighting.insert(b->id);
        fightMen += men;
        for (const auto& h : f.helpers) {  // and those who came to help, while there is room
            const Squad* s = squad(h.squad);
            if (!s || s->online || s->members.empty() || s->retryAt > now_ || liveSquads + static_cast<int>(fighting.size()) + 1 > settings_.alife.maxSquads ||
                liveActors + fightMen + squadBodies(*s) > settings_.alife.maxActors)
                continue;
            fighting.insert(s->id);
            fightMen += squadBodies(*s);
        }
    }
    for (std::size_t i = 0; i < squads_.size(); ++i) {
        const Squad& s = squads_[i];
        if (s.online || s.members.empty() || s.world != wi || s.retryAt > now_ || marchHidden(s)) continue;
        const SquadKind* k = data_.alife.kind(s.kind);
        if (!k || k->role == SquadRole::RaidParty) continue;
        if (s.battle && !fighting.contains(s.id)) continue;
        const Squad* hosts = k->role == SquadRole::Traders ? traderHosts(s) : nullptr;
        if (!s.battle && alifeAtHome(s) && !(hosts ? alifeCampShown(*hosts) : alifeCampShown(s))) continue;  // at its own camp, den or town the game's own people already stand for it
        const GraphPoint p = squadPos(s);
        const float d = dist2d(p, player);
        if (d > rOn) continue;
        // Not inside a place a running quest owns.
        bool busy = false;
        const WorldGraph& g = data_.alife.graphs[s.world];
        for (const auto& loc : ctx.busy) {
            auto it = g.siteOf.find(loc);
            if (it != g.siteOf.end() && dist2d(g.nodes[g.sites[static_cast<std::size_t>(it->second)].node].p, p) < 6000.0f) busy = true;
        }
        if (!busy) cands.emplace_back(s.battle ? d - 1e6f : d, i);
        else if (s.battle)  // not here, then: neither side
            if (const SquadBattle* f = alifeBattleOf(s.battle)) {
                if (s.id == f->a || s.id == f->b) {
                    fighting.erase(f->a);
                    fighting.erase(f->b);
                    for (const auto& h : f->helpers) fighting.erase(h.squad);
                } else {
                    fighting.erase(s.id);
                }
            }
    }
    std::erase_if(cands, [&](const auto& c) { return squads_[c.second].battle && !fighting.contains(squads_[c.second].id); });
    std::ranges::sort(cands);
    for (const auto& [d, i] : cands) {
        Squad& s = squads_[i];
        if (liveSquads >= settings_.alife.maxSquads) break;
        if (liveActors + squadBodies(s) > settings_.alife.maxActors) continue;
        const SquadKind* k = data_.alife.kind(s.kind);
        SquadOrder o;
        o.kind = SquadOrder::Kind::Spawn;
        o.squad = s.id;
        o.kindKey = s.kind;
        o.beast = k->beast;
        if (const Outfit* of = outfit(s.outfit)) {
            o.outfitKey = of->key;
            o.outlaw = outlaw(of->id);
        }
        o.name = squadName(s);
        o.hostileToPlayer = k->role == SquadRole::Bandits || k->role == SquadRole::Predators || k->role == SquadRole::Dragons ||
                            (o.outlaw && k->role == SquadRole::WarBand);
        if (command_ && command_->squad == s.id) o.hostileToPlayer = false;
        if (const Squad* with = k->role == SquadRole::Traders && alifeAtHome(s) ? traderHosts(s) : nullptr)  // one of theirs to look at, or they would kill him
            if (const Outfit* of = outfit(with->outfit)) o.outfitKey = of->key, o.outlaw = outlaw(of->id);
        o.ownAi = k->ownAi;
        const std::vector<std::string> bases = alifeBases(s);
        for (std::size_t m = 0; m < s.members.size(); ++m) {
            SquadMemberOrder mo;
            mo.index = static_cast<int>(m);
            mo.base = s.members[m].base < bases.size() ? bases[s.members[m].base] : std::string{};
            mo.health = s.members[m].health;
            if (settings_.alife.members) {
                mo.man = s.members[m].id;
                mo.name = s.members[m].name;
                mo.gold = s.members[m].gold;
                for (const auto& it : s.members[m].items)
                    if (it.loot) mo.loot.push_back(it);
            }
            o.members.push_back(std::move(mo));
        }
        o.camp = !s.battle && alifeAtHome(s);
        if (!s.battle && !o.camp) o.horse = squadHorse(s);
        o.animals = squadAnimals(s);
        o.at = squadPos(s);
        alifeAim(s, o.at, o);
        o.heading = std::atan2(o.goal.x - o.at.x, o.goal.y - o.at.y);  // Skyrim: clockwise from north (+y)
        o.truce = underTruce(s.id);
        if (standoff_ && (s.id == standoff_->a || s.id == standoff_->b)) {  // face to face
            const GraphPoint &me = s.id == standoff_->a ? standoff_->pa : standoff_->pb, &them = s.id == standoff_->a ? standoff_->pb : standoff_->pa;
            o.heading = std::atan2(them.x - me.x, them.y - me.y);
            o.hostileToPlayer = o.sandbox = false;
        }
        if (SquadBattle* f = alifeBattleOf(s.battle)) {  // in the thick of it: the fallen lie there, the rest fight on
            o.foe = battleForA(*f, s.id) ? f->b : f->a;
            if (const Squad* them = squad(o.foe)) o.goal = squadPos(*them);
            o.heading = std::atan2(f->p.x - o.at.x, f->p.y - o.at.y);
            o.sandbox = false;
            if (!f->met) {
                f->met = true;
                if (Squad *fa = squadMut(f->a), *fb = squadMut(f->b); fa && fb) alifeBattleLay(*f, *fa, *fb);
            }
        }
        if (const SquadBattle* f = alifeBattleOf(s.helps); f && f->met) o.foe = s.helpsA ? f->b : f->a;  // comes running into it
        s.online = true;  // until the game says otherwise (Refused)
        ++liveSquads;
        liveActors += squadBodies(s);
        out.push_back(std::move(o));
    }
    return out;
}

// Where an online squad's leader should walk now, and whether to loiter there.
void World::alifeAim(const Squad& s, const GraphPoint& from, SquadOrder& o) const {
    const WorldGraph& g = data_.alife.graphs[s.world];
    o.sandbox = s.path.empty() && (s.goal == SquadGoal::Hold || s.goal == SquadGoal::Watch || s.goal == SquadGoal::Roam || s.goal == SquadGoal::Scavenge || s.goal == SquadGoal::Gather);
    if (s.goal == SquadGoal::Follow && !s.battle && data_.alife.graphIndex(alifePlayer_.world) == s.world) {  // his own men: to him
        o.goal = { alifePlayer_.x, alifePlayer_.y, alifePlayer_.z };
        const float d = dist2d(o.goal, from);
        o.sandbox = d < A::kFollowNear;
        o.run = d > A::kFollowRun;
        return;
    }
    if (s.goal == SquadGoal::Hunt) {
        if (const Squad* p = squad(s.prey); p && !p->members.empty()) {
            o.goal = squadPos(*p);
            return;
        }
    }
    if (s.battle) {
        o.sandbox = false;
        o.goal = squadPos(s);
        return;
    }
    if (s.path.empty()) {
        o.goal = squadPos(s);
        return;
    }
    // A point on the path at least kWaypointAhead away (or its end).
    for (std::uint32_t n : s.path) {
        o.goal = g.nodes[n].p;
        if (dist2d(o.goal, from) >= A::kWaypointAhead) break;
    }
}

void World::alifeReport(const SquadReport& r) {
    Squad* s = squadMut(r.squad);
    if (!s) return;
    switch (r.kind) {
    case SquadReport::Kind::Spawned:
        s->online = true;
        for (std::size_t i = 0; i < s->members.size() && i < r.men.size(); ++i) {  // who the game made of them: his race and sex are his
            SquadMember& m = s->members[i];
            const auto& g = r.men[i];
            if (g.valid && g.ref && m.id) squadRefs_[g.ref] = { s->id, m.id };
            if (!g.valid || !m.id || m.seen) continue;
            const bool other = m.race != g.race || m.female != g.female;
            m.seen = true;
            m.race = g.race;
            m.female = g.female;
            if (!g.name.empty() && !m.known) m.name = g.name;  // another mod named him first
            else if (other && !m.known) squadNameMan(*s, m);
        }
        break;
    case SquadReport::Kind::Refused:
        s->online = false;
        s->retryAt = now_ + A::kRefuseRetryHours;
        s->movedAt = std::max(s->movedAt, static_cast<double>(now_));
        if (const SquadBattle* f = alifeBattleOf(s->battle); f && (f->a == s->id || f->b == s->id)) alifeBattleClose(s->battle);  // one side has no room there: it is over as it stands
        break;
    case SquadReport::Kind::AnimalDied: ++s->animalsLost; break;
    case SquadReport::Kind::Died:
        // Counted for its outfit by the game's own Killed event (world_wipeout.cpp); here only the squad loses him.
        if (r.member >= 0 && static_cast<std::size_t>(r.member) < s->members.size() && s->members[static_cast<std::size_t>(r.member)].health > 0) {
            s->members[static_cast<std::size_t>(r.member)].health = 0;
            if (SquadBattle* f = alifeBattleOf(s->battle)) ++(battleForA(*f, s->id) ? f->aDead : f->bDead);
            if (Raid* mr = r.byPlayer && s->raid ? raidOf(s->raid) : nullptr) ++mr->playerKills;
            if (Squad* by = r.killer ? squadMut(r.killer) : nullptr; by && by != s && r.killerMember >= 0) squadKill(*by, static_cast<std::size_t>(r.killerMember));
            if (std::ranges::all_of(s->members, [](const SquadMember& m) { return m.health <= 0; })) rivalFell(*s, r.byPlayer);
        }
        break;
    case SquadReport::Kind::Offline: {
        s->online = false;
        std::erase_if(squadRefs_, [&](const auto& x) { return x.second.first == r.squad; });
        for (std::size_t i = 0; i < s->members.size() && i < r.health.size(); ++i) s->members[i].health = std::clamp(r.health[i], 0.0f, 1.0f);
        for (std::size_t i = 0; i < s->members.size() && i < r.men.size(); ++i)
            if (r.men[i].valid) {
                s->members[i].gold = std::max(0, r.men[i].gold);
                s->members[i].items = r.men[i].items;
            }
        std::erase_if(s->members, [](const SquadMember& m) { return m.health <= 0.02f; });
        squadWorth(*s);
        s->movedAt = std::max(s->movedAt, alifePlayer_.hours);
        if (r.valid) {
            const WorldGraph& g = data_.alife.graphs[s->world];
            const std::uint32_t n = g.nearest(r.p.x, r.p.y, 8000.0f);
            if (n != kNoNode) {
                s->at = n;
                s->edge = kNoNode;
                s->along = 0;
                // Its way on from here to wherever it was going.
                const std::uint32_t to = s->path.empty() ? kNoNode : s->path.back();
                if (to != kNoNode && !alifeGoTo(*s, to)) s->path.clear();
            }
        }
        if (const SquadBattle* f = alifeBattleOf(s->battle); f && (f->a == s->id || f->b == s->id)) {  // the fight the player walked into is over for him
            const Squad* them = squad(f->a == s->id ? f->b : f->a);
            if (s->members.empty() || !them || !them->online) alifeBattleClose(s->battle);
        }
        if (s->members.empty()) alifePrune();
        break;
    }
    }
}

std::vector<RemainsView> World::alifeRemains(const AlifeContext& ctx) const {
    std::vector<RemainsView> out;
    const int wi = data_.alife.graphIndex(ctx.world);
    if (!alifeOn() || !settings_.alife.remains || wi < 0 || !ctx.outdoors) return out;
    const float rOn = settings_.alife.onlineRadius > 0 ? settings_.alife.onlineRadius : A::kOnlineRadius;
    for (const auto& r : remains_) {
        if (r.laid || r.world != wi || r.until <= now_ || dist2d(r.p, { ctx.x, ctx.y, ctx.z }) > rOn) continue;
        RemainsView v;
        v.id = r.id;
        v.p = r.p;
        v.kind = r.kind;
        const SquadKind* k = data_.alife.kind(r.kind);
        v.beast = k && k->beast;
        if (const Outfit* o = outfit(r.outfit)) v.outfitKey = o->key;
        Squad probe;
        probe.kind = r.kind;
        probe.world = r.world;
        probe.at = data_.alife.graphs[r.world].nearest(r.p.x, r.p.y);
        if (probe.at == kNoNode) continue;
        const std::vector<std::string> bases = alifeBases(probe);
        // The named dead are laid as themselves; the rest of the bodies are the kind's men.
        std::size_t skip = 0;
        for (PersonId id : r.named) {
            const Person* p = person(id);
            if (!p || p->alive) continue;
            v.named.push_back({ id, p->gameBase, p->displayName(), p->race, p->female });
            ++skip;
        }
        for (std::size_t i = skip; i < r.bases.size(); ++i) {
            const std::uint8_t b = r.bases[i];
            v.bases.push_back(b < bases.size() ? bases[b] : std::string{});
            v.men.push_back(settings_.alife.members && i < r.men.size() ? r.men[i] : 0);
        }
        v.stripped = r.stripped;
        v.scorched = r.scorched;
        v.smoke = r.scorched && now_ - r.at < A::kSmokeHours;
        v.bones = r.bones;
        v.wagon = r.wagon;
        v.heading = r.heading;
        if (r.wagon) {
            Rng left(0x77726563ULL + r.id * 31ULL);  // the same every time it is asked
            for (const auto& g : data_.carts.leftovers)
                if (const int n = left.range(g.min, g.max); n > 0) v.leftovers.push_back({ g.form, n });
        }
        if (r.bones) {
            v.bases.clear();
            v.men.clear();
            v.named.clear();
        }
        if (!r.scavenger.empty() && r.scavengers > 0 && now_ - r.at < A::kScavengerHours) {
            Squad beast;
            beast.kind = r.scavenger;
            beast.world = r.world;
            beast.at = probe.at;
            const std::vector<std::string> sb = alifeBases(beast);
            for (int i = 0; i < r.scavengers && !sb.empty(); ++i) v.scavengers.push_back(sb[static_cast<std::size_t>(i) % sb.size()]);
        }
        out.push_back(std::move(v));
    }
    return out;
}

void World::alifeRemainsLaid(std::uint32_t id) {
    for (auto& r : remains_)
        if (r.id == id) r.laid = true;
}

// Bandit camps the guards cleared off-screen, near the player: the game's own occupants still stand there until the
// game lays them dead. Never a camp a running quest or one of the player's jobs sends him to: that one is his.
std::vector<ClearedCampView> World::alifeClearedCamps(const AlifeContext& ctx) const {
    std::vector<ClearedCampView> out;
    const int wi = data_.alife.graphIndex(ctx.world);
    if (!alifeOn() || !settings_.alife.aftermath || wi < 0 || !ctx.outdoors) return out;
    const float rOn = settings_.alife.onlineRadius > 0 ? settings_.alife.onlineRadius : A::kOnlineRadius;
    const WorldGraph& g = data_.alife.graphs[static_cast<std::size_t>(wi)];
    for (const auto& [key, sh] : siteHolds_) {
        if (key.first != wi || !sh.byGuards || sh.settled) continue;
        if (sh.squad == 0 ? sh.emptyUntil <= now_ : !sh.taken) continue;  // empty since, or in new hands
        const GraphSite& st = g.sites[static_cast<std::size_t>(key.second)];
        if (st.location.empty() || dist2d(g.nodes[st.node].p, { ctx.x, ctx.y, ctx.z }) > rOn) continue;
        if (std::ranges::find(ctx.busy, st.location) != ctx.busy.end()) continue;
        const bool hisJob = std::ranges::any_of(playerJobs_, [&](const PlayerJob& j) {
            const Rival* others = rivalFor(j.id);  // done by others: their dead lie there
            return j.state == JobState::Active && j.location == st.location && !(others && others->state == 3);
        });
        if (hisJob) continue;
        out.push_back({ st.location, g.nodes[st.node].p });
    }
    return out;
}

void World::alifeCampSettled(const std::string& location) {
    for (auto& [key, sh] : siteHolds_)
        if (sh.byGuards && data_.alife.graphs[key.first].sites[static_cast<std::size_t>(key.second)].location == location) {
            sh.settled = true;
            sh.settledAt = now_;
        }
}

std::vector<SquadView> World::alifeSquads() const {
    std::vector<SquadView> out;
    for (const auto& s : squads_) {
        if (s.members.empty()) continue;
        const WorldGraph& g = data_.alife.graphs[s.world];
        SquadView v;
        v.id = s.id;
        v.kind = s.kind;
        if (const Outfit* o = outfit(s.outfit)) v.outfit = o->key;
        v.world = g.key;
        v.hold = g.holdOf(s.at);
        v.goal = std::string(toString(s.goal));
        const GraphPoint p = squadPos(s);
        v.place = squadPlace(s.world, p);
        v.members = static_cast<int>(s.members.size());
        v.strength = squadStrength(s);
        v.x = p.x;
        v.y = p.y;
        v.online = s.online;
        out.push_back(std::move(v));
    }
    return out;
}

std::vector<std::pair<std::string, SquadId>> World::alifeCamps() const {
    std::vector<std::pair<std::string, SquadId>> out;
    for (std::size_t wi = 0; wi < data_.alife.graphs.size(); ++wi) {
        const WorldGraph& g = data_.alife.graphs[wi];
        for (std::size_t si = 0; si < g.sites.size(); ++si) {
            if (g.sites[si].kind != "bandit_camp") continue;
            auto it = siteHolds_.find({ static_cast<std::uint8_t>(wi), static_cast<int>(si) });
            out.emplace_back(g.sites[si].name, it == siteHolds_.end() ? 0 : it->second.squad);
        }
    }
    return out;
}

// ---- saves --------------------------------------------------------------------------------------------------------

void World::alifeToJson(json& root) const {
    if (!data_.alife.loaded) return;
    json squads = json::array();
    auto siteLoc = [&](std::uint8_t w, int site) { return site < 0 ? std::string{} : data_.alife.graphs[w].sites[static_cast<std::size_t>(site)].location; };
    for (const auto& s : squads_) {
        if (s.members.empty()) continue;
        const WorldGraph& g = data_.alife.graphs[s.world];
        json m = json::array();
        for (const auto& mm : s.members) m.push_back(manToJson(mm));
        const GraphPoint p = squadPos(s);
        json j{ { "id", s.id }, { "kind", s.kind }, { "w", g.key }, { "m", m }, { "at", s.at }, { "along", s.along }, { "x", p.x }, { "y", p.y },
                { "goal", static_cast<int>(s.goal) }, { "home", siteLoc(s.world, s.home) }, { "target", siteLoc(s.world, s.target) },
                { "until", s.until }, { "born", s.born }, { "fight", s.lastFight }, { "morale", s.morale }, { "loot", s.loot }, { "start", s.startSize }, { "beasts", s.animalsLost },
                { "moved", s.movedAt } };
        if (s.arrived) j["arr"] = true;
        if (s.settled) j["set"] = true;
        if (s.retryAt) j["retry"] = s.retryAt;
        if (s.edge != kNoNode) j["edge"] = s.edge;
        if (!s.path.empty()) j["path"] = s.path;
        if (const Outfit* o = outfit(s.outfit)) j["outfit"] = o->key;
        if (s.lair != kNoNode) j["lair"] = { g.nodes[s.lair].p.x, g.nodes[s.lair].p.y, s.lair };
        if (s.prey) j["prey"] = s.prey;
        if (s.raid) j["raid"] = s.raid;
        if (s.battle) j["battle"] = s.battle;
        if (s.helps) j["helps"] = { s.helps, s.helpsA };
        if (s.carrion) j["carrion"] = s.carrion;
        if (s.wasAt >= 0) j["was"] = { s.was.x, s.was.y, s.was.z, s.wasAt };
        squads.push_back(std::move(j));
    }
    json remains = json::array();
    for (const auto& r : remains_) {
        json j{ { "id", r.id }, { "w", data_.alife.graphs[r.world].key }, { "p", { r.p.x, r.p.y, r.p.z } }, { "kind", r.kind }, { "b", r.bases },
                { "until", r.until }, { "laid", r.laid } };
        if (const Outfit* o = outfit(r.outfit)) j["outfit"] = o->key;
        if (!r.named.empty()) j["named"] = r.named;
        if (!r.men.empty()) j["men"] = r.men;
        if (r.stripped) j["stripped"] = true;
        if (r.at) j["at"] = r.at;
        if (r.scorched) j["scorched"] = true;
        if (r.bones) j["bones"] = true;
        if (r.wagon) j["wagon"] = r.heading;
        if (!r.scavenger.empty()) j["scav"] = { r.scavenger, r.scavengers };
        remains.push_back(std::move(j));
    }
    json sites = json::array();
    for (const auto& [key, sh] : siteHolds_) {  // every one, even long empty: a loaded world must play on exactly as this one
        json j{ { "w", data_.alife.graphs[key.first].key }, { "loc", siteLoc(key.first, key.second) }, { "squad", sh.squad }, { "empty", sh.emptyUntil } };
        if (sh.byGuards) j["guards"] = true;
        if (sh.settled) j["settled"] = sh.settledAt;
        if (sh.taken) j["taken"] = true;
        if (sh.since) j["since"] = sh.since;
        sites.push_back(std::move(j));
    }
    json nodes = json::object();
    for (const auto& g : data_.alife.graphs) nodes[g.key] = g.nodes.size();
    json sent = json::array();
    for (auto id : alifeRaidsSent_) sent.push_back(id);
    root["alife"] = { { "seeded", alifeSeeded_ }, { "next", nextSquad_ }, { "nextRemains", nextRemains_ }, { "rng", { alifeRng_.state(), alifeRng_.inc() } },
                      { "nodes", nodes }, { "squads", squads }, { "remains", remains }, { "sites", sites }, { "raidsSent", sent },
                      { "newsDay", alifeNewsDay_ }, { "newsToday", alifeNewsToday_ }, { "guardFell", alifeGuardFell_ }, { "notableToday", alifeNotableToday_ },
                      { "nextMan", nextMan_ }, { "nextBattle", nextBattle_ }, { "landTold", landTold_ } };
    json battles = json::array();
    for (const auto& f : battles_) {
        json fa = json::array(), fb = json::array();
        for (const auto& m : f.aFell) fa.push_back(manToJson(m));
        for (const auto& m : f.bFell) fb.push_back(manToJson(m));
        battles.push_back({ { "id", f.id }, { "a", f.a }, { "b", f.b }, { "w", data_.alife.graphs[f.world].key }, { "p", { f.p.x, f.p.y, f.p.z } },
                            { "an", f.aName }, { "bn", f.bName }, { "as", f.aStart }, { "bs", f.bStart }, { "r", f.round }, { "next", f.next },
                            { "at", f.at }, { "ar", f.aRout }, { "br", f.bRout }, { "ad", f.aDead }, { "bd", f.bDead }, { "af", fa }, { "bf", fb },
                            { "named", f.named }, { "met", f.met }, { "dragon", f.dragonDown } });
        json& fj = battles.back();
        for (const auto& h : f.helpers) {
            json fell = json::array();
            for (const auto& m : h.fell) fell.push_back(manToJson(m));
            fj["help"].push_back({ { "s", h.squad }, { "a", h.forA }, { "n", h.name }, { "f", fell } });
        }
        if (f.extra) fj["more"] = f.extra;
        if (f.asked) fj["asked"] = { f.promised, f.forA };
    }
    root["alife"]["battles"] = battles;
    squadMapToJson(root["alife"]);
    squadMeetToJson(root["alife"]);
    surgesToJson(root["alife"]);
}

void World::alifeFromJson(const json& root) {
    auto it = root.find("alife");
    if (it == root.end() || !data_.alife.loaded) return;  // a save from before A-Life: seeded on the next hour
    const json& a = *it;
    alifeSeeded_ = a.value("seeded", false);
    surgesFromJson(a);
    nextSquad_ = a.value("next", 1u);
    nextRemains_ = a.value("nextRemains", 1u);
    if (a.contains("rng")) alifeRng_.restore(a["rng"].at(0).get<std::uint64_t>(), a["rng"].at(1).get<std::uint64_t>());
    alifeNewsDay_ = a.value("newsDay", std::int64_t{ 0 });
    alifeNewsToday_ = a.value("newsToday", 0);
    alifeGuardFell_ = a.value("guardFell", std::map<std::string, std::int64_t>{});
    for (const auto& id : a.value("raidsSent", json::array())) alifeRaidsSent_.insert(id.get<std::uint32_t>());
    const json nodes = a.value("nodes", json::object());
    auto siteIx = [&](const WorldGraph& g, const std::string& loc) {
        if (loc.empty()) return -1;
        auto f = g.siteOf.find(loc);
        return f == g.siteOf.end() || g.sites[static_cast<std::size_t>(f->second)].location != loc ? -1 : f->second;
    };
    for (const auto& j : a.value("squads", json::array())) {
        const int wi = data_.alife.graphIndex(j.value("w", ""));
        const SquadKind* k = data_.alife.kind(j.value("kind", ""));
        if (wi < 0 || !k) continue;  // a worldspace or kind no longer in the data
        const WorldGraph& g = data_.alife.graphs[static_cast<std::size_t>(wi)];
        Squad s;
        s.id = j.value("id", 0u);
        s.kind = k->key;
        s.world = static_cast<std::uint8_t>(wi);
        for (const auto& m : j.value("m", json::array())) s.members.push_back(manFromJson(m));
        if (s.members.empty()) continue;
        if (j.contains("outfit")) {
            const Outfit* o = outfitByKey(j["outfit"].get<std::string>());
            if (!o) continue;  // its outfit is gone from the data
            s.outfit = o->id;
        }
        // The same graph as when it was saved: its exact place. A re-baked graph: the nearest node to where it was.
        const bool same = nodes.value(g.key, std::size_t{ 0 }) == g.nodes.size();
        const float x = j.value("x", 0.0f), y = j.value("y", 0.0f);
        if (same && j.value("at", 0u) < g.nodes.size()) {
            s.at = j.value("at", 0u);
            s.edge = j.value("edge", kNoNode);
            if (s.edge != kNoNode && (s.edge >= g.edges.size() || (g.edges[s.edge].a != s.at && g.edges[s.edge].b != s.at))) s.edge = kNoNode;
            s.along = s.edge == kNoNode ? 0.0f : j.value("along", 0.0f);
            s.path = j.value("path", std::vector<std::uint32_t>{});
            std::erase_if(s.path, [&](std::uint32_t n) { return n >= g.nodes.size(); });
            s.arrived = j.value("arr", false);
            s.settled = j.value("set", false);
            s.movedAt = j.value("moved", static_cast<double>(now_));
        } else {
            s.at = g.nearest(x, y);
            if (s.at == kNoNode) continue;
            s.arrived = true;
        }
        s.goal = static_cast<SquadGoal>(std::clamp(j.value("goal", 0), 0, static_cast<int>(SquadGoal::Count) - 1));
        s.home = siteIx(g, j.value("home", ""));
        s.target = siteIx(g, j.value("target", ""));
        if (j.contains("lair")) {
            const json& l = j["lair"];
            s.lair = same && l.size() > 2 && l.at(2).get<std::uint32_t>() < g.nodes.size() ? l.at(2).get<std::uint32_t>()
                                                                                          : g.nearest(l.at(0).get<float>(), l.at(1).get<float>());
        }
        s.until = j.value("until", std::int64_t{ 0 });
        s.born = j.value("born", std::int64_t{ 0 });
        s.lastFight = j.value("fight", std::int64_t{ -100000 });
        s.morale = j.value("morale", 1.0f);
        s.loot = j.value("loot", 0);
        s.startSize = j.value("start", static_cast<int>(s.members.size()));
        s.animalsLost = j.value("beasts", 0);
        s.prey = j.value("prey", 0u);
        s.raid = j.value("raid", 0u);
        s.retryAt = j.value("retry", std::int64_t{ 0 });
        s.battle = j.value("battle", 0u);
        if (const auto hp = j.find("helps"); hp != j.end()) s.helps = hp->at(0).get<std::uint32_t>(), s.helpsA = hp->at(1).get<bool>();
        s.carrion = j.value("carrion", 0u);
        if (const auto wasAt = j.find("was"); wasAt != j.end() && wasAt->size() == 4) {
            s.was = { wasAt->at(0).get<float>(), wasAt->at(1).get<float>(), wasAt->at(2).get<float>() };
            s.wasAt = wasAt->at(3).get<std::int64_t>();
        }
        if (!same) s.movedAt = static_cast<double>(now_);
        if (!same && s.path.empty() && s.edge == kNoNode) s.arrived = true;
        squads_.push_back(std::move(s));
    }
    for (const auto& j : a.value("remains", json::array())) {
        const int wi = data_.alife.graphIndex(j.value("w", ""));
        if (wi < 0) continue;
        Remains r;
        r.id = j.value("id", 0u);
        r.world = static_cast<std::uint8_t>(wi);
        const auto p = j.value("p", std::vector<float>{ 0, 0, 0 });
        if (p.size() >= 3) r.p = { p[0], p[1], p[2] };
        r.kind = j.value("kind", "");
        if (j.contains("outfit"))
            if (const Outfit* o = outfitByKey(j["outfit"].get<std::string>())) r.outfit = o->id;
        r.bases = j.value("b", std::vector<std::uint8_t>{});
        r.named = j.value("named", std::vector<PersonId>{});
        r.men = j.value("men", std::vector<std::uint32_t>{});
        r.stripped = j.value("stripped", false);
        r.at = j.value("at", std::int64_t{ 0 });
        r.scorched = j.value("scorched", false);
        r.bones = j.value("bones", false);
        if (auto wg = j.find("wagon"); wg != j.end()) {
            r.wagon = true;
            r.heading = wg->get<float>();
        }
        if (const auto sc = j.find("scav"); sc != j.end() && sc->is_array() && sc->size() == 2) {
            r.scavenger = (*sc)[0].get<std::string>();
            r.scavengers = (*sc)[1].get<std::uint8_t>();
        }
        r.until = j.value("until", std::int64_t{ 0 });
        r.laid = j.value("laid", false);
        remains_.push_back(std::move(r));
    }
    for (const auto& j : a.value("sites", json::array())) {
        const int wi = data_.alife.graphIndex(j.value("w", ""));
        if (wi < 0) continue;
        const int si = siteIx(data_.alife.graphs[static_cast<std::size_t>(wi)], j.value("loc", ""));
        if (si < 0) continue;
        SiteHold sh;
        sh.squad = j.value("squad", 0u);
        sh.emptyUntil = j.value("empty", std::int64_t{ 0 });
        sh.byGuards = j.value("guards", false);
        if (const auto set = j.find("settled"); set != j.end()) {  // true in older saves
            sh.settled = true;
            sh.settledAt = set->is_number() ? set->get<std::int64_t>() : now_;
        }
        sh.taken = j.value("taken", false);
        sh.since = j.value("since", std::int64_t{ 0 });
        if (sh.squad && !squad(sh.squad)) sh.squad = 0;
        siteHolds_[{ static_cast<std::uint8_t>(wi), si }] = sh;
    }
    alifeNotableToday_ = a.value("notableToday", 0);
    landTold_ = a.value("landTold", std::map<std::string, std::int64_t>{});
    nextMan_ = a.value("nextMan", 1u);
    nextBattle_ = a.value("nextBattle", 1u);
    for (const auto& j : a.value("battles", json::array())) {
        SquadBattle f;
        f.id = j.value("id", 0u);
        f.a = j.value("a", 0u);
        f.b = j.value("b", 0u);
        const int wi = data_.alife.graphIndex(j.value("w", ""));
        if (wi < 0 || !squad(f.a) || !squad(f.b)) continue;
        f.world = static_cast<std::uint8_t>(wi);
        const auto p = j.value("p", std::vector<float>{});
        if (p.size() == 3) f.p = { p[0], p[1], p[2] };
        f.aName = j.value("an", "");
        f.bName = j.value("bn", "");
        f.aStart = j.value("as", 0.0f);
        f.bStart = j.value("bs", 0.0f);
        f.round = j.value("r", 0);
        f.next = j.value("next", 0.0);
        f.at = j.value("at", std::int64_t{ 0 });
        f.aRout = j.value("ar", false);
        f.bRout = j.value("br", false);
        f.aDead = j.value("ad", 0);
        f.bDead = j.value("bd", 0);
        for (const auto& m : j.value("af", json::array())) f.aFell.push_back(manFromJson(m));
        for (const auto& m : j.value("bf", json::array())) f.bFell.push_back(manFromJson(m));
        f.named = j.value("named", std::vector<PersonId>{});
        f.met = j.value("met", false);
        f.dragonDown = j.value("dragon", false);
        for (const auto& hj : j.value("help", json::array())) {
            if (!squad(hj.value("s", 0u))) continue;
            SquadBattle::Helper h{ hj.value("s", 0u), hj.value("a", false), hj.value("n", ""), {} };
            for (const auto& m : hj.value("f", json::array())) h.fell.push_back(manFromJson(m));
            f.helpers.push_back(std::move(h));
        }
        f.extra = j.value("more", 0);
        if (const auto as = j.find("asked"); as != j.end()) f.asked = true, f.promised = as->at(0).get<bool>(), f.forA = as->at(1).get<bool>();
        battles_.push_back(std::move(f));
    }
    for (auto& s : squads_)
        if (s.battle && !alifeBattleOf(s.battle)) s.battle = 0;
    squadMapFromJson(a);
    squadMeetFromJson(a);
}

}  // namespace gb
