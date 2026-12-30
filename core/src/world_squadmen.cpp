// The men of A-Life's squads (docs/DESIGN.md "A-Life: the same men"): each keeps his name, his face, his kills and what
// he carries for as long as he lives. The winners of a fight strip the dead and sell what they took in town; kill them
// first and it is yours. A camp that changes hands shows its new owners.
//
// Who a man is and what he had on him come from his own number, not from A-Life's rolls (alifeRng_), so naming someone
// never changes what happens next. His gear is his outfit's (data/gear.json, world_gear.cpp).
#include "gb/world.h"

#include "gb/calendar.h"
#include "gb/names.h"
#include "rules_alife.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <format>

namespace gb {

namespace A = rules::alife;

namespace {

float dist2d(const GraphPoint& a, const GraphPoint& b) { return std::hypot(a.x - b.x, a.y - b.y); }

bool isTown(const GraphSite& s) { return s.kind == "city" || s.kind == "town" || s.kind == "settlement"; }

std::string cap(std::string s) {
    if (!s.empty()) s[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(s[0])));
    return s;
}

// Septims a piece of this rank (data/gear.json) is worth.
int worthOf(int rank) { return 15 + std::max(0, rank) * std::max(0, rank) * 12; }

}  // namespace

bool World::squadPeople(const Squad& s) const {
    const SquadKind* k = data_.alife.kind(s.kind);
    return k && !k->beast && k->role != SquadRole::Dragons;
}

void World::squadNameMan(const Squad& s, SquadMember& m) const {
    (void)s;
    Rng rng(seed_ ^ (0x6d616eULL + m.id * 0x9E3779B97F4A7C15ULL));
    const GeneratedName n = generateName(rng, data_, m.race, m.female);
    m.name = n.last.empty() ? n.first : n.first + " " + n.last;
}

// A number and a name for whoever has none yet: his outfit's people, or anyone who takes to the roads.
void World::squadMen(Squad& s) {
    if (!settings_.alife.members || !squadPeople(s)) return;
    const Outfit* o = outfit(s.outfit);
    static constexpr std::array kRoad{ Race::Nord, Race::Nord, Race::Nord, Race::Nord, Race::Imperial, Race::Imperial, Race::Breton, Race::Redguard, Race::Dunmer, Race::Orsimer, Race::Bosmer, Race::Khajiit };
    for (auto& m : s.members) {
        if (m.id) continue;
        m.id = nextMan_++;
        Rng rng(seed_ ^ (0x66616365ULL + m.id * 0xD1B54A32D192ED03ULL));
        m.race = o && !o->races.empty() ? rng.pick(o->races) : kRoad[static_cast<std::size_t>(rng.range(0, static_cast<int>(kRoad.size()) - 1))];
        m.female = rng.chance(0.3f);
        m.gold = rng.range(5, 45);
        squadNameMan(s, m);
    }
}

std::string World::squadManName(SquadId id, int member) const {
    const Squad* s = squad(id);
    return s && settings_.alife.members && member >= 0 && static_cast<std::size_t>(member) < s->members.size() ? s->members[static_cast<std::size_t>(member)].name : std::string{};
}

std::string World::squadManName(std::uint32_t man) const {
    if (man && settings_.alife.members)
        for (const auto& s : squads_)
            for (const auto& m : s.members)
                if (m.id == man) return m.name;
    return {};
}

// Alive, or dead and not found yet: his body is still wanted.
bool World::squadManAlive(std::uint32_t man) const {
    if (!man) return false;
    for (const auto& s : squads_)
        for (const auto& m : s.members)
            if (m.id == man) return m.health > 0;
    const auto his = [&](const SquadMember& m) { return m.id == man; };
    return std::ranges::any_of(battles_, [&](const SquadBattle& f) { return std::ranges::any_of(f.aFell, his) || std::ranges::any_of(f.bFell, his); }) ||
           std::ranges::any_of(remains_, [&](const Remains& r) { return !r.laid && std::ranges::find(r.men, man) != r.men.end(); });
}

// "a bandit", "a guard of Whiterun", "one of the Forsworn"
std::string World::squadManTitle(const Squad& s) const {
    const SquadKind* k = data_.alife.kind(s.kind);
    if (!k) return "a stranger";
    if (k->role == SquadRole::Bandits) return "a bandit";
    if (k->role == SquadRole::Travellers || k->role == SquadRole::Hunters) return "a hunter";
    if (k->role == SquadRole::Traders) return "a trader";
    if (k->role == SquadRole::Patrol) {
        const WorldGraph& g = data_.alife.graphs[s.world];
        const std::string hold = s.home >= 0 ? g.sites[static_cast<std::size_t>(s.home)].hold : g.holdOf(s.at);
        return hold.empty() ? "a guard" : std::format("a guard of {}", hold);
    }
    const Outfit* o = outfit(s.outfit);
    return o ? std::format("one of {}", o->name) : "a stranger";
}

// ---- kills --------------------------------------------------------------------------------------------------------

void World::squadKill(Squad& s, std::size_t man) {
    if (man >= s.members.size() || !s.members[man].id) return;
    SquadMember& m = s.members[man];
    if (++m.kills % A::kFameKills != 0) return;
    m.known = true;  // from now on people tell of him
    const WorldGraph& g = data_.alife.graphs[s.world];
    const GraphPoint p = squadPos(s);
    alifeNotable(std::format("{}, {}, is making a name on the roads: {} dead by {} hand, the last of them {}.", m.name, squadManTitle(s), m.kills, m.female ? "her" : "his",
                          squadPlace(s.world, p)),
                 s.outfit, g.holdOf(g.nearest(p.x, p.y)));
}

// Off-screen kills: whose they were.
void World::squadCredit(Squad& winners, const Squad& losers, int kills, std::uint32_t salt) {
    if (kills <= 0 || winners.members.empty() || !squadPeople(winners)) return;
    (void)losers;
    Rng rng(seed_ ^ (0x6b696c6cULL + salt * 0x9E3779B97F4A7C15ULL));
    for (int i = 0; i < kills; ++i) squadKill(winners, static_cast<std::size_t>(rng.range(0, static_cast<int>(winners.members.size()) - 1)));
}

// ---- loot ---------------------------------------------------------------------------------------------------------

// What a dead man leaves worth taking: what the game saw on him, else a piece or two of his outfit's own kit.
std::vector<SquadItem> World::squadGear(const Squad& s, const SquadMember& m) const {
    if (!m.items.empty() || !m.id) return m.items;
    std::vector<SquadItem> out;
    Person p;  // the gear rules ask for a person: a plain soldier of that outfit
    p.outfit = s.outfit;
    p.race = m.race;
    const GearLine* line = gearLine(p);
    const int tier = gearTier(p);
    if (!line || tier < 0 || static_cast<std::size_t>(tier) >= line->tiers.size()) return out;
    const GearTier& t = line->tiers[static_cast<std::size_t>(tier)];
    const auto own = t.byRace.find(m.race);
    const auto& pieces = own != t.byRace.end() ? own->second : t.items;
    if (pieces.empty()) return out;
    Rng rng(seed_ ^ (0x67656172ULL + m.id * 0x9E3779B97F4A7C15ULL));
    const int n = rng.range(1, 2), first = rng.range(0, static_cast<int>(pieces.size()) - 1);
    for (int i = 0; i < n && i < static_cast<int>(pieces.size()); ++i) {
        const std::string& any = pieces[static_cast<std::size_t>(first + i) % pieces.size()];
        std::string item = any.substr(0, any.find('|'));
        if (const auto f = data_.gear.forms.find(item); f != data_.gear.forms.end()) item = f->second;
        if (item.find(':') == std::string::npos) continue;
        out.push_back({ item, 1, worthOf(t.rank), true });
    }
    return out;
}

void World::squadWorth(Squad& s) const {
    s.loot = 0;
    for (const auto& m : s.members)
        for (const auto& it : m.items)
            if (it.loot) s.loot += it.count * it.value;
}

// The winners go through the pockets of the dead: the best pieces first, to whoever carries least.
void World::squadLoot(Squad& winners, const Squad& losers, const std::vector<SquadMember>& dead) {
    if (dead.empty() || winners.members.empty() || !squadPeople(winners) || !squadPeople(losers)) return;
    std::vector<SquadItem> pile;
    int coin = 0;
    for (const auto& m : dead) {
        coin += m.gold;
        for (auto it : squadGear(losers, m)) {
            it.loot = true;
            pile.push_back(std::move(it));
        }
    }
    std::ranges::stable_sort(pile, [](const SquadItem& a, const SquadItem& b) { return a.value > b.value; });
    const auto carried = [](const SquadMember& m) { return std::ranges::count_if(m.items, [](const SquadItem& i) { return i.loot; }); };
    for (auto& it : pile) {
        auto to = std::ranges::min_element(winners.members, {}, carried);
        if (carried(*to) >= A::kLootPerMan) break;
        to->items.push_back(std::move(it));
    }
    const int each = coin / static_cast<int>(winners.members.size());
    for (auto& m : winners.members) m.gold += each;
    winners.members.front().gold += coin % static_cast<int>(winners.members.size());
    squadWorth(winners);
}

// In town (or at a fence outside it): what they took becomes coin, a share of it their outfit's.
void World::squadSell(Squad& s, const std::string& town, const std::string& hold) {
    squadWorth(s);
    if (s.loot <= 0 || s.members.empty()) return;
    const int worth = s.loot;
    const std::string cargo = squadCargo(s);
    int took = 0;
    for (auto& m : s.members) {
        int mine = 0;
        for (const auto& it : m.items)
            if (it.loot) mine += it.count * it.value;
        std::erase_if(m.items, [](const SquadItem& it) { return it.loot; });
        const int coin = static_cast<int>(static_cast<float>(mine) * A::kSellShare);
        took += coin;
        m.gold += s.outfit != kNoOutfit ? coin / 2 : coin;
    }
    s.loot = 0;
    if (Outfit* o = outfit(s.outfit)) o->money += took / 2;
    if (worth < A::kSellNews) return;
    const SquadKind* k = data_.alife.kind(s.kind);
    const bool law = k && (k->role == SquadRole::Patrol || k->role == SquadRole::Travellers);
    alifeNotable(std::format("{} sold {} {} {}, for {} septims.", cap(squadName(s)), cargo, law ? "in" : "on the road outside", town, took), s.outfit, hold);
}

// A road node a fair way outside the nearest town: outlaws don't walk in at the gate.
std::uint32_t World::squadFence(const Squad& s) const {
    const WorldGraph& g = data_.alife.graphs[s.world];
    const GraphPoint here = squadPos(s);
    const GraphSite* town = nullptr;
    for (const auto& st : g.sites)
        if (isTown(st) && (!town || dist2d(g.nodes[st.node].p, here) < dist2d(g.nodes[town->node].p, here))) town = &st;
    if (!town) return kNoNode;
    const GraphPoint at = g.nodes[town->node].p;
    std::uint32_t best = kNoNode;
    float bestD = 1e12f;
    const int reach = static_cast<int>(std::ceil(A::kFenceMax / 8192.0f));
    const int bx = static_cast<int>(std::floor(at.x / 8192.0f)), by = static_cast<int>(std::floor(at.y / 8192.0f));
    for (int gx = bx - reach; gx <= bx + reach; ++gx)
        for (int gy = by - reach; gy <= by + reach; ++gy) {
            const auto it = g.buckets.find({ gx, gy });
            if (it == g.buckets.end()) continue;
            for (const std::uint32_t n : it->second) {
                const float d = dist2d(g.nodes[n].p, at);
                if (g.nodes[n].kind != NodeKind::Road || d < A::kFenceMin || d > A::kFenceMax) continue;
                if (std::ranges::any_of(g.sites, [&](const GraphSite& o) { return isTown(o) && dist2d(g.nodes[o.node].p, g.nodes[n].p) < A::kFenceMin; })) continue;
                if (const float h = dist2d(g.nodes[n].p, here); h < bestD) {
                    bestD = h;
                    best = n;
                }
            }
        }
    return best;
}

// ---- captured camps -----------------------------------------------------------------------------------------------

// Bandits in a bandit camp whose own occupants still stand there are those occupants. Anyone else (or bandits come after
// the game's own were laid dead) has to be placed there himself.
void World::alifeMoveIn(std::uint8_t world, int site, const Squad& s) {
    SiteHold& sh = siteHolds_[{ world, site }];
    const SquadKind* k = data_.alife.kind(s.kind);
    sh.squad = s.id;
    const bool same = k && k->role == SquadRole::Bandits && !sh.settled;
    if (same || !settings_.alife.campOwners || !settings_.alife.aftermath) {
        sh.taken = sh.byGuards = false;
        return;
    }
    sh.taken = true;
    sh.emptyUntil = 0;
    if (!sh.settled) sh.byGuards = !data_.alife.graphs[world].sites[static_cast<std::size_t>(site)].location.empty();
}

// At home in a camp the game still fills with somebody else, once those are out of the way: placed there like any squad.
bool World::alifeCampShown(const Squad& s) const {
    if (!settings_.alife.campOwners || s.home < 0) return false;
    const auto it = siteHolds_.find({ s.world, s.home });
    if (it == siteHolds_.end() || !it->second.taken || it->second.squad != s.id || !it->second.settled) return false;
    if (alifeSiteBusy(s.world, s.home)) return false;
    const std::string& loc = data_.alife.graphs[s.world].sites[static_cast<std::size_t>(s.home)].location;
    return std::ranges::none_of(playerJobs_, [&](const PlayerJob& j) { return j.state == JobState::Active && j.location == loc; });
}

// A war or a raid won an outfit's camp: some of the winners stay in it. Back in its first owners' hands, the game's own
// occupants will do.
void World::alifeCampCaptured(int camp, OutfitId to) {
    if (!alifeOn() || historyMode_ || !alifeSeeded_ || !settings_.alife.campOwners || camp < 0 || static_cast<std::size_t>(camp) >= camps_.size()) return;
    const Camp& c = camps_[static_cast<std::size_t>(camp)];
    const Outfit* o = outfit(to);
    Squad* band = marchTaking_ ? squadMut(marchTaking_) : nullptr;  // they marched here to stay (world_squadwar.cpp)
    if (!o || c.location.empty() || !c.gateQuest.empty() || !c.dark.empty()) return;
    for (std::size_t wi = 0; wi < data_.alife.graphs.size(); ++wi) {
        const WorldGraph& g = data_.alife.graphs[wi];
        const auto it = g.siteOf.find(c.location);
        if (it == g.siteOf.end() || g.sites[static_cast<std::size_t>(it->second)].location != c.location) continue;
        const auto key = std::pair{ static_cast<std::uint8_t>(wi), it->second };
        if (band && band->world == key.first) {
            band->home = key.second;
            band->at = g.sites[static_cast<std::size_t>(key.second)].node;
            band->edge = kNoNode;
            band->along = 0;
        }
        if (campFirst(c.location) == to) {
            if (band) alifeSetGoal(*band, SquadGoal::Hold, -1, kNoNode, A::kHoldHoursMax);
            if (auto held = siteHolds_.find(key); held != siteHolds_.end()) held->second.squad = 0, held->second.taken = held->second.byGuards = false;
            return;
        }
        const SquadKind* k = data_.alife.kind("warband");
        if (!k || std::ranges::find(data_.alife.warbandOutfits, o->key) == data_.alife.warbandOutfits.end()) return;  // no bases of their own to show
        if (band && band->world == key.first) {
            alifeMoveIn(key.first, key.second, *band);
            alifeSetGoal(*band, SquadGoal::Hold, -1, kNoNode, A::kHoldHoursMax);
            return;
        }
        if (Squad* s = alifeSpawn(*k, key.first, key.second, kNoNode, to, A::kGarrison)) {
            alifeMoveIn(key.first, key.second, *s);
            alifeSetGoal(*s, SquadGoal::Hold, -1, kNoNode, A::kHoldHoursMax);
        }
        return;
    }
}

}  // namespace gb
