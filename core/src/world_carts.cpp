// World: carts on the roads (docs/DESIGN.md "Carts on the roads", gb/carts.h, data/carts.json). Every outfit that hauls
// goods sends a cart every day: supplies for its own camp when it runs short, else goods for a market. A cart has a real
// road on A-Life's graph and a timetable, so it is somewhere on that road at every hour; near the player the game puts
// it there (plugin/src/carts.cpp) and walks it on from that spot. A rival or bandits may wait for it: they strike in
// front of him when he is near, and otherwise leave its wreck on the road where they did.
#include "gb/calendar.h"
#include "gb/carts.h"
#include "gb/world.h"
#include "rules.h"
#include "rules_alife.h"
#include "rules_gear.h"
#include "rules_raids.h"

#include <algorithm>
#include <cmath>
#include <format>
#include <fstream>
#include <nlohmann/json.hpp>
#include <stdexcept>

namespace gb {

using nlohmann::json;
namespace A = rules::alife;

namespace {

float dist2d(const GraphPoint& a, const GraphPoint& b) { return std::hypot(a.x - b.x, a.y - b.y); }

std::vector<CartGood> goodsFrom(const json& j) {
    std::vector<CartGood> out;
    for (const auto& g : j) {
        CartGood c{ g.at(0).get<std::string>(), g.at(1).get<int>(), g.at(2).get<int>() };
        if (c.min < 0 || c.max < c.min) throw std::runtime_error("carts.json: a wrong count for " + c.form);
        out.push_back(std::move(c));
    }
    return out;
}

std::vector<ItemCount> rollItems(const std::vector<CartGood>& goods, Rng& r, float share) {
    std::vector<ItemCount> out;
    for (const auto& g : goods)
        if (const int n = static_cast<int>(std::lround(static_cast<float>(r.range(g.min, g.max)) * share)); n > 0) out.push_back({ g.form, n });
    return out;
}

}  // namespace

CartData loadCartData(const std::filesystem::path& folder) {
    CartData d;
    const auto file = folder / "carts.json";
    std::ifstream in(file, std::ios::binary);
    if (!in) return d;
    json j;
    try {
        j = json::parse(in, nullptr, true, /*ignore_comments*/ true);
    } catch (const std::exception& e) {
        throw std::runtime_error(file.string() + ": " + e.what());
    }
    for (const auto& [key, g] : j.at("goods").items()) d.goods[key] = { g.at("name").get<std::string>(), goodsFrom(g.at("items")) };
    for (const auto& [key, o] : j.at("outfits").items()) {
        CartRule r{ o.at("goods").get<std::string>(), o.value("from", std::vector<std::string>{}) };
        if (!d.goods.contains(r.goods)) throw std::runtime_error("carts.json: " + key + " carries unknown goods \"" + r.goods + "\"");
        d.outfits[key] = std::move(r);
    }
    d.bandits = j.value("bandits", std::vector<std::string>{});
    d.leftovers = goodsFrom(j.value("leftovers", json::array()));
    d.loaded = true;
    return d;
}

Caravan* World::cart(std::uint32_t id) {
    for (auto& k : caravans_)
        if (k.id == id) return &k;
    return nullptr;
}

// ---- its road ------------------------------------------------------------------------------------------------------

World::CartStop World::cartStopAt(const std::string& name, const std::string& hold) const {
    CartStop s{ {}, name, hold };
    for (std::size_t w = 0; w < data_.alife.graphs.size(); ++w)
        for (const auto& site : data_.alife.graphs[w].sites)
            if (site.name == name && (site.kind == "city" || site.kind == "town" || site.kind == "settlement")) {
                s.world = static_cast<int>(w);
                s.node = site.node;
                if (!site.hold.empty()) s.hold = site.hold;
                return s;
            }
    return s;
}

World::CartStop World::cartStopAt(const Camp& c) const {
    CartStop s{ c.name, {}, c.hold };
    for (std::size_t w = 0; w < data_.alife.graphs.size(); ++w) {
        const WorldGraph& g = data_.alife.graphs[w];
        if (auto it = g.siteOf.find(c.location); it != g.siteOf.end()) {
            s.world = static_cast<int>(w);
            s.node = g.sites[static_cast<std::size_t>(it->second)].node;
            return s;
        }
    }
    // A house or a cellar in a town: the cart goes to the town.
    if (auto t = data_.holdTowns.find(c.hold); t != data_.holdTowns.end() && !t->second.empty()) {
        const CartStop town = cartStopAt(t->second.front(), c.hold);
        s.world = town.world;
        s.node = town.node;
    }
    return s;
}

void World::cartRoute(Caravan& k, const CartStop& a, const CartStop& b) {
    k.path.clear();
    k.length = 0;
    if (a.world < 0 || a.world != b.world || a.node == kNoNode || b.node == kNoNode || a.node == b.node) return;
    const WorldGraph& g = data_.alife.graphs[static_cast<std::size_t>(a.world)];
    auto [it, fresh] = cartRoads_.try_emplace({ a.world, a.node, b.node });
    if (fresh) {
        std::vector<std::uint32_t> path;
        if (alifePath(static_cast<std::uint8_t>(a.world), a.node, b.node, path)) {
            if (path.empty() || path.front() != a.node) path.insert(path.begin(), a.node);
            it->second = std::move(path);
        }
    }
    if (it->second.size() < 2) return;
    float length = 0;
    for (std::size_t i = 1; i < it->second.size(); ++i) {
        const std::uint32_t e = g.edgeBetween(it->second[i - 1], it->second[i]);
        if (e == kNoNode) return;
        length += g.edges[e].length;
    }
    k.world = static_cast<std::uint8_t>(a.world);
    k.path = it->second;
    k.length = length;
}

GraphPoint World::cartAt(const Caravan& k, float along, float* heading) const {
    const WorldGraph& g = data_.alife.graphs[k.world];
    along = std::clamp(along, 0.0f, k.length);
    float left = along;
    GraphPoint p = g.nodes[k.path.front()].p;
    for (std::size_t i = 1; i < k.path.size(); ++i) {
        const std::uint32_t e = g.edgeBetween(k.path[i - 1], k.path[i]);
        if (e == kNoNode) break;
        const float len = g.edges[e].length;
        if (left <= len || i + 1 == k.path.size()) {
            p = g.at(e, k.path[i - 1], std::min(left, len));
            break;
        }
        left -= len;
    }
    if (heading) {
        const float ahead = std::min(k.length, along + 300.0f), behind = std::max(0.0f, ahead - 600.0f);
        const GraphPoint f = cartAt(k, ahead), b = cartAt(k, behind);
        *heading = std::atan2(f.x - b.x, f.y - b.y);
    }
    return p;
}

// Where its timetable has it at that hour. Held up (a checkpoint puts its arrival back), it slows for the rest of the way.
float World::cartAlong(const Caravan& k, double hours) const {
    const double from = std::max(k.alongAt, static_cast<double>(k.departs));
    if (hours <= from) return k.along;
    const double left = static_cast<double>(k.arrives) - from;
    if (left <= 0) return k.length;
    return k.along + (k.length - k.along) * static_cast<float>(std::min(1.0, (hours - from) / left));
}

// ---- setting out ---------------------------------------------------------------------------------------------------

void World::caravansDaily() {
    if (historyMode_) return;  // the back-story's days have no hours: nothing would ever arrive
    for (auto& o : outfits_) {
        if (!o.present() || o.power()) continue;
        const auto rule = data_.carts.outfits.find(o.key);
        if (rule != data_.carts.outfits.end()) {
            if (std::ranges::none_of(caravans_, [&](const Caravan& k) { return k.outfit == o.id && k.state == Caravan::State::Underway && k.arrives > now_ + 12; })) sendCart(o, rule->second);
            continue;
        }
        // The others haul nothing: they live off the land and other people's carts, at the pace their own used to bring it.
        if (!rules::runsCaravans(o.kind) || o.supplies >= 75 || o.money < rules::kCaravanCost + 20 || suppliesCamp(o.id) < 0) continue;
        if (!cartRng_.chance(rules::kCaravanChancePerDay)) continue;
        o.money -= rules::kCaravanCost;
        o.supplies = std::min(suppliesBurned(o.id) ? rules::kBurnedSupplyCap : 100, o.supplies + cartRng_.range(12, 20));
        if (o.gear.armoury >= 0) o.gear.armoury += rules::kCaravanArrived * settings_.gearPace;
    }
    // Keep the record short: the last few per outfit are enough.
    std::erase_if(caravans_, [&](const Caravan& k) { return k.state != Caravan::State::Underway && now_ - k.arrives > std::int64_t{ 20 } * kHoursPerDay; });
}

void World::sendCart(Outfit& o, const CartRule& rule) {
    // Short of supplies: a load for their own camp, now and then. Any other day: goods for a market.
    const int home = suppliesCamp(o.id);
    const bool supply = home >= 0 && o.supplies < 75 && o.money >= rules::kCaravanCost + 20 && cartRng_.chance(rules::kCaravanChancePerDay);
    std::vector<const Camp*> camps;
    for (const auto& c : camps_)
        if (c.holder == o.id && c.clearedUntil <= now_) camps.push_back(&c);
    auto town = [&](const std::string& hold) {
        auto t = data_.holdTowns.find(hold);
        return t == data_.holdTowns.end() || t->second.empty() ? CartStop{} : cartStopAt(cartRng_.pick(t->second), hold);
    };
    auto known = [](const CartStop& s) { return !s.camp.empty() || !s.town.empty(); };

    CartStop from, to;
    if (supply) {
        to = cartStopAt(camps_[static_cast<std::size_t>(home)]);
        std::erase_if(camps, [&](const Camp* c) { return c == &camps_[static_cast<std::size_t>(home)]; });
        std::ranges::stable_partition(camps, [&](const Camp* c) { return c->hold != to.hold; });
        if (!camps.empty() && cartRng_.chance(0.7f)) from = cartStopAt(*camps[static_cast<std::size_t>(cartRng_.range(0, std::min(1, static_cast<int>(camps.size()) - 1)))]);
        else from = town(o.holds.empty() ? to.hold : cartRng_.pick(o.holds));
    } else {
        if (!rule.from.empty()) from = cartStopAt(cartRng_.pick(rule.from), {});
        else if (!camps.empty()) from = cartStopAt(*cartRng_.pick(camps));
        else from = town(o.holds.empty() ? std::string{} : cartRng_.pick(o.holds));
        // To a market the same land has, not next door (unless next door is all there is: Solstheim).
        std::vector<CartStop> markets, near;
        for (const auto& hold : data_.holds) {
            const auto t = data_.holdTowns.find(hold);
            if (t == data_.holdTowns.end()) continue;
            for (const auto& name : t->second) {
                const CartStop m = cartStopAt(name, hold);
                if (name == from.town || m.world != from.world || (m.world >= 0 && m.node == from.node)) continue;
                const bool close = m.world >= 0 && dist2d(data_.alife.graphs[static_cast<std::size_t>(m.world)].nodes[from.node].p,
                                                          data_.alife.graphs[static_cast<std::size_t>(m.world)].nodes[m.node].p) <= 20000.0f;
                (close ? near : markets).push_back(m);
            }
        }
        if (markets.empty()) markets = std::move(near);
        if (!markets.empty()) to = cartRng_.pick(markets);
    }
    if (!known(from) || !known(to)) return;

    Caravan k;
    k.id = nextCaravanId_++;
    k.outfit = o.id;
    k.trade = !supply;
    k.goods = rule.goods;
    k.from = from.camp;
    k.fromTown = from.town;
    k.fromHold = from.hold;
    k.to = to.camp.empty() ? to.town : to.camp;
    k.toHold = to.hold;
    k.departs = now_ + cartRng_.range(rules::kCartDepartMin, rules::kCartDepartMax);
    cartRoute(k, from, to);
    if (!k.path.empty()) k.arrives = k.departs + std::max(2, static_cast<int>(std::ceil(k.length / (A::kWalkUnitsPerSecond * alifeSecPerHour_))) + 1);
    else k.arrives = k.departs + (k.fromHold == k.toHold ? cartRng_.range(8, 16) : cartRng_.range(18, 40));
    k.alongAt = static_cast<double>(k.departs);
    k.ambushAt = cartRng_.range(0.25f, 0.8f);
    k.cargo = cartRng_.range(12, 20);
    k.coin = cartRng_.range(30, 120);
    if (supply) o.money -= rules::kCaravanCost;
    // A lieutenant and a few soldiers ride with it.
    for (PersonId id : roster(o.id)) {
        const Person& p = people_.at(id);
        if (untouchable(p) || p.crippled) continue;
        if (p.tier == Tier::Lieutenant && std::ranges::none_of(k.guards, [&](PersonId g) { return people_.at(g).tier == Tier::Lieutenant; })) k.guards.push_back(id);
        else if (p.tier == Tier::Soldier && static_cast<int>(k.guards.size()) < 4) k.guards.push_back(id);
    }
    // A rival who shares that road may be waiting for it; else, now and then, bandits.
    const float odds = supply ? rules::kCaravanAmbushChance : rules::kTradeAmbushChance;
    for (const auto& r : outfits_) {
        if (r.id == o.id || relationValue(r.id, o.id) > -40 || !mayRaid(r) || !mayBeRaided(r, o)) continue;  // the raids' own rules (world_raids.cpp)
        const bool onRoad = std::ranges::find(r.holds, k.fromHold) != r.holds.end() || std::ranges::find(r.holds, k.toHold) != r.holds.end();
        if (onRoad && cartRng_.chance(odds)) { k.ambusher = r.id; break; }
    }
    if (k.ambusher == kNoOutfit && !k.path.empty() && data_.alife.graphs[k.world].key == "tamriel") k.bandits = cartRng_.chance(rules::kCartBanditChance);
    caravans_.push_back(std::move(k));
}

// ---- on the way ----------------------------------------------------------------------------------------------------

void World::caravansHourly() {
    for (auto& k : caravans_) {
        if (k.state != Caravan::State::Underway || k.live) continue;
        const double hours = static_cast<double>(now_);
        const bool waited = (k.bandits || (k.ambusher != kNoOutfit && outfits_[k.ambusher].present())) && !k.encountered;
        if (waited && (k.path.empty() ? now_ >= k.arrives : now_ > k.departs && cartAlong(k, hours) >= k.ambushAt * k.length)) {
            // The player is close: they wait, for him to see it. (He passes by: it falls to the sim after all.)
            const bool near = !k.path.empty() && now_ < k.arrives && alifeHavePlayer_ && alifePlayer_.outdoors && alifePlayer_.world == data_.alife.graphs[k.world].key &&
                              dist2d(cartAt(k, cartAlong(k, hours)), { alifePlayer_.x, alifePlayer_.y, alifePlayer_.z }) < rules::kCartOnline * 2;
            if (!near) {
                cartRobbed(k, false);
                continue;
            }
        }
        if (now_ >= k.arrives) cartArrive(k);
    }
}

void World::cartArrive(Caravan& k) {
    Outfit& o = outfits_[k.outfit];
    k.state = Caravan::State::Arrived;
    k.live = false;
    k.along = k.length;
    k.alongAt = static_cast<double>(now_);
    if (k.trade) {
        o.money += static_cast<int>(static_cast<float>(k.cargo) * (1.0f - k.taken));  // what is left of the price once the goods are paid for
    } else {
        o.supplies = std::min(suppliesBurned(o.id) ? rules::kBurnedSupplyCap : 100, o.supplies + static_cast<int>(static_cast<float>(k.cargo) * (1.0f - k.taken)));
        if (o.gear.armoury >= 0) o.gear.armoury += rules::kCaravanArrived * settings_.gearPace;  // arms came with the food (capped daily)
    }
    leadsOnCaravan(k, true);  // world_intel.cpp: met on the road, its ambushers never struck
}

void World::cartRobbed(Caravan& k, bool inGame) {
    Outfit& o = outfits_[k.outfit];
    Outfit* r = k.ambusher != kNoOutfit ? outfit(k.ambusher) : nullptr;
    k.state = Caravan::State::Raided;
    k.struck = true;
    const float left = 1.0f - k.taken;
    if (r) {
        r->money += static_cast<int>(static_cast<float>(k.coin + k.cargo * 5) * left);
        if (!data_.carts.outfits.contains(r->key)) r->supplies = std::min(suppliesBurned(r->id) ? rules::kBurnedSupplyCap : 100, r->supplies + k.cargo / 2);
        Relation& rel = relation(r->id, o.id);
        rel.value -= k.trade ? 3 : 8;  // a load of goods is a loss; an outfit's own bread is an insult
        rel.grievance += k.trade ? 2 : 6;
    }
    if (k.trade) o.money = std::max(0, o.money - k.cargo * 5);
    std::vector<PersonId> fallen;
    if (!inGame) killMembers(o.id, cartRng_.range(0, k.trade ? 1 : 2), nullptr, &fallen);  // in the game its dead are told one by one
    std::string where, hold = k.toHold;
    if (!k.path.empty()) {
        k.along = cartAlong(k, static_cast<double>(now_));
        k.alongAt = static_cast<double>(now_);
        float heading = 0;
        const GraphPoint p = cartAt(k, k.along, &heading);
        where = ", " + squadPlace(k.world, p);
        if (const std::uint32_t n = data_.alife.graphs[k.world].nearest(p.x, p.y); n != kNoNode && !data_.alife.graphs[k.world].holdOf(n).empty()) hold = data_.alife.graphs[k.world].holdOf(n);
        if (!inGame) cartWreck(k, k.ambusher, p, heading, cartRng_.range(1, 3), fallen);
    }
    log(EventKind::Robbery, std::format("{} fell on a {} of {} on the road to {}{}.", r ? r->name : std::string("Bandits"), k.trade ? "trade cart" : "supply caravan", o.name, k.to, where),
        fallen, r ? r->id : kNoOutfit, o.id, hold);
}

// What the robbers left: the cart, its chest broken open, the dead beside it (A-Life's remains, laid out when he comes by).
void World::cartWreck(const Caravan& k, OutfitId robbers, const GraphPoint& p, float heading, int bodies, const std::vector<PersonId>& named) {
    (void)robbers;
    if (!data_.alife.loaded) return;
    Remains rm;
    rm.id = nextRemains_++;
    rm.world = k.world;
    rm.p = p;
    rm.kind = "warband";  // bodies from the outfit's own spawn bases
    rm.outfit = k.outfit;
    for (PersonId id : named)
        if (const Person* d = person(id); d && !d->alive) rm.named.push_back(id);
    rm.bases.assign(static_cast<std::size_t>(std::max(bodies, static_cast<int>(rm.named.size()))), 0);
    rm.at = now_;
    rm.until = now_ + std::int64_t{ rules::kWreckDays } * kHoursPerDay;
    rm.wagon = true;
    rm.heading = heading;
    remains_.push_back(std::move(rm));
}

void World::raidCaravan(std::uint32_t id, bool byPlayer) {
    Caravan* k = cart(id);
    if (!k || k->state != Caravan::State::Underway) return;
    k->state = Caravan::State::Raided;
    k->raidedByPlayer = byPlayer;
    leadsOnCaravan(*k, false);  // world_intel.cpp
    Outfit& o = outfits_[k->outfit];
    if (byPlayer) o.playerHeat = std::min(100.0f, o.playerHeat + rules::kCaravanRaidedHeat);
    if (k->trade) o.money = std::max(0, o.money - k->cargo * 5);
    else gearArmouryLoss(o, rules::kCaravanRaided, " since a caravan of theirs was raided");
    const char* what = k->trade ? "trade cart" : "supply caravan";
    log(EventKind::PlayerDeed,
        byPlayer ? std::format("You raided a {} of {} bound for {}.", what, o.name, k->to) : std::format("A {} of {} never reached {}.", what, o.name, k->to),
        k->guards, o.id, kNoOutfit, k->toHold, byPlayer);
}

// ---- in front of the player ----------------------------------------------------------------------------------------

std::optional<CartOffer> World::cartPoll(const AlifeContext& ctx) {
    const int wi = data_.alife.graphIndex(ctx.world);
    if (wi < 0 || !ctx.outdoors || ctx.hours < cartNext_) return std::nullopt;
    if (std::ranges::any_of(caravans_, [](const Caravan& k) { return k.live; })) return std::nullopt;
    const GraphPoint me{ ctx.x, ctx.y, ctx.z };
    Caravan* best = nullptr;
    float bestScore = 1e12f;
    std::vector<std::pair<float, CartSpot>> spots;
    for (auto& k : caravans_) {
        if (k.state != Caravan::State::Underway || k.path.empty() || k.world != wi || k.retryAt > ctx.hours) continue;
        if (ctx.hours < static_cast<double>(k.departs) || ctx.hours > static_cast<double>(k.arrives)) continue;
        const float cur = cartAlong(k, ctx.hours);
        // One he was told of keeps the appointment wherever on its road he waits; any other may be a little early or late.
        const bool told = std::ranges::any_of(leads_, [&](const Lead& l) {
            return l.state == LeadState::Active && l.real && l.plan.source == k.id && (l.plan.kind == PlanKind::Caravan || l.plan.kind == PlanKind::CaravanAmbush);
        });
        const float slack = told ? k.length : rules::kCartSlackHours * A::kWalkUnitsPerSecond * std::max(30.0f, ctx.secondsPerHour);
        if (!told && dist2d(cartAt(k, cur), me) > slack + rules::kCartOnline) continue;  // nowhere near
        const float lo = std::max(900.0f, cur - slack), hi = std::min(k.length - 2500.0f, cur + slack);
        std::vector<std::pair<float, CartSpot>> here;
        for (float s = lo; s <= hi; s += 600.0f) {
            const GraphPoint p = cartAt(k, s);
            const float d = dist2d(p, me);
            if (d > rules::kCartOnline || d < rules::kCartMinSpawn) continue;
            const bool toward = dist2d(cartAt(k, s + 600.0f), me) < d;  // coming his way, not leaving
            here.push_back({ std::abs(s - cur) + (toward ? 0.0f : 30000.0f), { p, 0, s } });
        }
        if (here.empty()) continue;
        std::ranges::sort(here, {}, [](const auto& x) { return x.first; });
        if (here.front().first < bestScore) {
            bestScore = here.front().first;
            best = &k;
            spots = std::move(here);
        }
    }
    if (!best) return std::nullopt;
    best->retryAt = ctx.hours + 0.05;  // all in his view: another try in a few minutes
    CartOffer o;
    o.caravan = best->id;
    if (spots.size() > 10) spots.resize(10);
    for (auto& [score, s] : spots) {
        cartAt(*best, s.along, &s.heading);
        o.spots.push_back(s);
    }
    return o;
}

const Caravan* World::cartPlace(std::uint32_t id, float along, double hours, bool attacks) {
    Caravan* k = cart(id);
    if (!k || k->state != Caravan::State::Underway || k->path.empty()) return nullptr;
    k->live = true;
    k->encountered = true;
    k->along = std::clamp(along, 0.0f, k->length);
    k->alongAt = hours;
    // A raid planned on this very cart: it falls here and now.
    for (Raid& r : raids_)
        if (r.caravan == id && r.end == RaidEnd::Pending)
            if (PlannedEvent* e = plannedEvent(r.event); e && e->state == PlannedState::Planned) {
                if (attacks) k->ambusher = r.raiders;
                e->state = PlannedState::Done;
                e->outcome = "They fell on it where the player could see.";
                finishRaid(r, *e, RaidEnd::CalledOff, false);
                break;
            }
    if (!attacks) {
        k->ambusher = kNoOutfit;
        k->bandits = false;
    } else if (k->ambusher == kNoOutfit && !k->bandits && !k->struck && cartRng_.chance(rules::kCartLiveAmbush)) {
        // Nobody had planned it, but it passes someone's ground: whoever hates them there, or bandits.
        const WorldGraph& g = data_.alife.graphs[k->world];
        const GraphPoint p = cartAt(*k, k->along);
        const std::uint32_t n = g.nearest(p.x, p.y);
        const std::string hold = n == kNoNode ? std::string{} : g.holdOf(n);
        std::vector<OutfitId> who;
        for (const auto& r : outfits_) {
            if (r.id == k->outfit || !mayRaid(r) || !mayBeRaided(r, outfits_[k->outfit])) continue;
            if (std::ranges::find(r.holds, hold) == r.holds.end()) continue;
            if (relationValue(r.id, k->outfit) <= -40 || warBetween(r.id, k->outfit)) who.push_back(r.id);
        }
        if (!who.empty() && cartRng_.chance(0.6f)) k->ambusher = cartRng_.pick(who);
        else if (g.key == "tamriel") k->bandits = true;
    }
    if (!k->struck && k->length > 0) k->ambushAt = std::min(0.95f, (k->along + cartRng_.range(700.0f, 2500.0f)) / k->length);
    return k;
}

CartStep World::cartStep(std::uint32_t id, const GraphPoint& at, double hours) {
    CartStep st;
    Caravan* k = cart(id);
    if (!k || k->state != Caravan::State::Underway || k->path.empty()) return st;
    st.known = true;
    k->live = true;  // (again, after a load)
    float best = 1e12f, s0 = k->along;
    for (float s = std::max(0.0f, k->along - 1500.0f); s <= std::min(k->length, k->along + 4000.0f); s += 100.0f)
        if (const float d = dist2d(cartAt(*k, s), at); d < best) {
            best = d;
            s0 = s;
        }
    k->along = s0;
    k->alongAt = hours;
    const float speed = A::kWalkUnitsPerSecond * std::max(30.0f, alifeSecPerHour_);
    k->arrives = static_cast<std::int64_t>(std::ceil(hours + static_cast<double>((k->length - s0) / speed))) + 1;
    st.goal = cartAt(*k, s0 + rules::kCartAhead);
    if (!k->struck && (k->bandits || k->ambusher != kNoOutfit) && s0 >= k->ambushAt * k->length) {
        k->struck = true;
        st.ambush = true;
    }
    if (k->length - s0 < 700.0f) {
        cartArrive(*k);
        st.arrived = true;
    }
    return st;
}

std::optional<CartAttack> World::cartAttack(std::uint32_t id) {
    Caravan* k = cart(id);
    if (!k || (!k->bandits && k->ambusher == kNoOutfit)) return std::nullopt;
    CartAttack a;
    const int men = cartRng_.range(rules::kCartAttackMin, rules::kCartAttackMax);
    if (const Outfit* r = outfit(k->ambusher)) {
        a.outfitKey = r->key;
        a.name = r->name;
        a.outlaw = outlaw(r->id);
        a.bases.assign(static_cast<std::size_t>(std::clamp(men, 1, std::max(1, r->men))), std::string{});
    } else {
        if (data_.carts.bandits.empty()) return std::nullopt;
        a.name = "bandits";
        a.outlaw = true;
        for (int i = 0; i < men; ++i) a.bases.push_back(data_.carts.bandits[static_cast<std::size_t>(i) % data_.carts.bandits.size()]);
    }
    return a;
}

void World::cartEvent(const CartEvent& ev) {
    Caravan* k = cart(ev.caravan);
    if (!k) return;
    switch (ev.kind) {
    case CartEvent::Kind::Robbed:
        if (k->state == Caravan::State::Underway) cartRobbed(*k, true);
        break;
    case CartEvent::Kind::Saved: {
        if (k->state != Caravan::State::Underway) break;
        const OutfitId r = k->ambusher;
        k->ambusher = kNoOutfit;
        k->bandits = false;
        if (!ev.byPlayer) break;
        const Outfit& o = outfits_[k->outfit];
        const std::string who = r == kNoOutfit ? std::string("bandits") : outfits_[r].name;
        raidStandingMove(o.id, r, rules::raids::kHelpFavour, r == kNoOutfit ? 0.0f : rules::raids::kFoilLoss, std::format("fought {} off their cart", who));
        log(EventKind::PlayerDeed, std::format("You fought {} off a cart of {} bound for {}.", who, o.name, k->to), {}, o.id, r, k->toHold, true);
        break;
    }
    case CartEvent::Kind::Pilfered:
        if (k->state == Caravan::State::Underway) k->taken = std::clamp(k->taken + ev.share, 0.0f, 1.0f);
        break;
    case CartEvent::Kind::Gone:
        k->live = false;
        cartNext_ = ev.hours + rules::kCartPause;
        if (k->state == Caravan::State::Underway && !k->path.empty()) {
            k->retryAt = cartNext_;
            // He turned his back on a fight that wasn't over.
            if (k->struck && (k->bandits || k->ambusher != kNoOutfit)) {
                if (cartRng_.chance(0.5f)) cartRobbed(*k, false);
                else {
                    k->bandits = false;
                    k->ambusher = kNoOutfit;
                }
            }
        } else if (k->state == Caravan::State::Raided && !k->path.empty()) {
            cartWreck(*k, k->ambusher, ev.p, ev.heading, ev.bodies, {});  // it stays where it was robbed
        }
        break;
    }
}

std::vector<ItemCount> World::cartItems(const Caravan& k) const {
    const auto g = data_.carts.goods.find(k.goods);
    if (g == data_.carts.goods.end()) return {};
    Rng r(0x63617274ULL + k.id * 7919ULL);
    return rollItems(g->second.items, r, 1.0f - k.taken);
}

std::vector<CartView> World::cartViews(double hours) const {
    std::vector<CartView> out;
    for (const auto& k : caravans_) {
        if (k.state != Caravan::State::Underway) continue;
        CartView v{ k.id, outfits_[k.outfit].key, k.from.empty() ? k.fromTown : k.from, k.to, k.goods };
        v.trade = k.trade;
        v.live = k.live;
        if (!k.path.empty()) {
            v.world = data_.alife.graphs[k.world].key;
            v.length = k.length;
            v.along = cartAlong(k, hours);
            v.p = cartAt(k, v.along);
        }
        out.push_back(std::move(v));
    }
    return out;
}

}  // namespace gb
