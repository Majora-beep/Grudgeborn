// A-Life's data: the graph (data/alife_graph.json, tools/bake_graph.py) and the squad kinds (data/alife.json).
#include "gb/alife.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <fstream>
#include <stdexcept>

namespace gb {

using json = nlohmann::json;

namespace {

constexpr float kBucket = 8192.0f;

std::pair<int, int> bucketOf(float x, float y) {
    return { static_cast<int>(std::floor(x / kBucket)), static_cast<int>(std::floor(y / kBucket)) };
}

json readJson(const std::filesystem::path& file, bool* found) {
    std::ifstream in(file, std::ios::binary);
    *found = static_cast<bool>(in);
    if (!in) return {};
    try {
        return json::parse(in, nullptr, true, /*ignore_comments*/ true);
    } catch (const std::exception& e) {
        throw std::runtime_error(file.string() + ": " + e.what());
    }
}

SquadRole roleFrom(const std::string& s) {
    if (s == "bandits") return SquadRole::Bandits;
    if (s == "patrol") return SquadRole::Patrol;
    if (s == "warband") return SquadRole::WarBand;
    if (s == "travellers") return SquadRole::Travellers;
    if (s == "predators") return SquadRole::Predators;
    if (s == "raidparty") return SquadRole::RaidParty;
    if (s == "dragons") return SquadRole::Dragons;
    if (s == "hunters") return SquadRole::Hunters;
    if (s == "traders") return SquadRole::Traders;
    throw std::runtime_error("alife.json: unknown role \"" + s + "\"");
}

GraphPoint pointFrom(const json& j) {
    return { j.at(0).get<float>(), j.at(1).get<float>(), j.at(2).get<float>() };
}

}  // namespace

std::string_view toString(SquadRole r) {
    switch (r) {
    case SquadRole::Bandits: return "bandits";
    case SquadRole::Patrol: return "patrol";
    case SquadRole::WarBand: return "warband";
    case SquadRole::Travellers: return "travellers";
    case SquadRole::Predators: return "predators";
    case SquadRole::RaidParty: return "raidparty";
    case SquadRole::Dragons: return "dragons";
    case SquadRole::Hunters: return "hunters";
    case SquadRole::Traders: return "traders";
    default: return "?";
    }
}

std::string_view toString(SquadGoal g) {
    switch (g) {
    case SquadGoal::Hold: return "hold";
    case SquadGoal::Patrol: return "patrol";
    case SquadGoal::Travel: return "travel";
    case SquadGoal::Watch: return "watch the road";
    case SquadGoal::Take: return "take a camp";
    case SquadGoal::Clear: return "clear a camp";
    case SquadGoal::Hunt: return "hunt";
    case SquadGoal::Return: return "return home";
    case SquadGoal::March: return "march to a raid";
    case SquadGoal::Roam: return "roam";
    case SquadGoal::Sell: return "sell their loot";
    case SquadGoal::Help: return "help in a fight";
    case SquadGoal::Scavenge: return "go to the dead";
    case SquadGoal::Gather: return "gather";
    case SquadGoal::Follow: return "follow the player";
    default: return "?";
    }
}

GraphPoint WorldGraph::at(std::uint32_t edge, std::uint32_t from, float along) const {
    const GraphEdge& e = edges[edge];
    const bool forward = e.a == from;
    float s = std::clamp(forward ? along : e.length - along, 0.0f, e.length);
    const GraphPoint& pa = nodes[e.a].p;
    const GraphPoint& pb = nodes[e.b].p;
    auto lerp = [](const GraphPoint& u, const GraphPoint& v, float f) {
        return GraphPoint{ u.x + (v.x - u.x) * f, u.y + (v.y - u.y) * f, u.z + (v.z - u.z) * f };
    };
    if (e.poly.size() < 2) return e.length > 0 ? lerp(pa, pb, s / e.length) : pa;
    // The stored length is the polyline's own, so walking it by segment lands on the road.
    for (std::size_t i = 0; i + 1 < e.poly.size(); ++i) {
        const GraphPoint& u = e.poly[i];
        const GraphPoint& v = e.poly[i + 1];
        const float seg = std::sqrt((v.x - u.x) * (v.x - u.x) + (v.y - u.y) * (v.y - u.y) + (v.z - u.z) * (v.z - u.z));
        if (s <= seg || i + 2 == e.poly.size()) return seg > 0 ? lerp(u, v, std::min(1.0f, s / seg)) : u;
        s -= seg;
    }
    return pb;
}

std::uint32_t WorldGraph::nearest(float x, float y, float maxDist) const {
    const auto [bx, by] = bucketOf(x, y);
    std::uint32_t best = kNoNode;
    float bestD = maxDist * maxDist;
    const int reach = std::max(1, static_cast<int>(std::ceil(std::min(maxDist, 65536.0f) / kBucket)));
    for (int r = 0; r <= reach; ++r) {
        for (int gx = bx - r; gx <= bx + r; ++gx)
            for (int gy = by - r; gy <= by + r; ++gy) {
                if (std::max(std::abs(gx - bx), std::abs(gy - by)) != r) continue;  // this ring only
                auto it = buckets.find({ gx, gy });
                if (it == buckets.end()) continue;
                for (std::uint32_t n : it->second) {
                    const float dx = nodes[n].p.x - x, dy = nodes[n].p.y - y;
                    const float d = dx * dx + dy * dy;
                    if (d < bestD) {
                        bestD = d;
                        best = n;
                    }
                }
            }
        // Anything in a further ring is at least r * bucket away.
        if (best != kNoNode && std::sqrt(bestD) <= static_cast<float>(r) * kBucket) break;
    }
    return best;
}

std::uint32_t WorldGraph::edgeBetween(std::uint32_t a, std::uint32_t b) const {
    std::uint32_t best = kNoNode;
    for (std::uint32_t e : adj[a]) {
        const GraphEdge& g = edges[e];
        if ((g.a == a && g.b == b) || (g.b == a && g.a == b))
            if (best == kNoNode || g.length < edges[best].length) best = e;
    }
    return best;
}

const SquadKind* AlifeData::kind(std::string_view key) const {
    for (const auto& k : kinds)
        if (k.key == key) return &k;
    return nullptr;
}

int AlifeData::graphIndex(std::string_view key) const {
    for (std::size_t i = 0; i < graphs.size(); ++i)
        if (graphs[i].key == key) return static_cast<int>(i);
    return -1;
}

AlifeData loadAlifeData(const std::filesystem::path& folder) {
    AlifeData d;
    bool haveKinds = false, haveGraph = false;
    const json kinds = readJson(folder / "alife.json", &haveKinds);
    const json graph = readJson(folder / "alife_graph.json", &haveGraph);
    if (!haveKinds || !haveGraph) return d;
    try {
        d.holdSide = kinds.value("holdSide", std::map<std::string, std::string>{});
        d.warbandOutfits = kinds.value("warbandOutfits", std::vector<std::string>{});
        for (const auto& gj : kinds.value("goods", json::array())) {
            SquadGood g;
            g.form = gj.at("form").get<std::string>();
            g.one = gj.at("one").get<std::string>();
            g.many = gj.value("many", g.one);
            g.from = gj.at("from").get<std::string>();
            g.value = gj.at("value").get<int>();
            if (gj.contains("count")) g.min = std::max(1, gj["count"].at(0).get<int>()), g.max = std::max(g.min, gj["count"].at(1).get<int>());
            d.goods.push_back(std::move(g));
        }
        for (const auto& kj : kinds.at("kinds")) {
            SquadKind k;
            k.key = kj.at("key").get<std::string>();
            k.role = roleFrom(kj.at("role").get<std::string>());
            k.name = kj.value("name", "");
            k.outfit = kj.value("outfit", "");
            k.worlds = kj.value("worlds", std::vector<std::string>{});
            k.bases = kj.value("bases", std::vector<std::string>{});
            k.leaderBase = kj.value("leaderBase", "");
            k.basesBySide = kj.value("basesBySide", std::map<std::string, std::vector<std::string>>{});
            k.homes = kj.value("homes", std::vector<std::string>{});
            if (kj.contains("size")) {
                k.sizeMin = std::max(1, kj["size"].at(0).get<int>());
                k.sizeMax = std::max(k.sizeMin, kj["size"].at(1).get<int>());
            }
            k.power = kj.value("power", 1.0f);
            k.toughness = std::max(0.1f, kj.value("toughness", 1.0f));
            k.speed = kj.value("speed", 1.0f);
            k.perHold = kj.value("perHold", 1.0f);
            k.daily = kj.value("daily", 0.5f);
            k.beast = kj.value("beast", false);
            k.worldMax = kj.value("worldMax", 0);
            k.hibernates = kj.value("hibernates", false);
            k.ownAi = kj.value("ownAi", false);
            k.remains = kj.value("remains", true);
            k.scavenges = kj.value("scavenges", false);
            k.gate = kj.value("gate", "");
            k.outfits = kj.value("outfits", std::vector<std::string>{});
            k.marches = kj.value("marches", true);
            if (!k.gate.empty() && k.gate != "dragonborn") throw std::runtime_error("alife.json: kind \"" + k.key + "\": unknown gate \"" + k.gate + "\"");
            if (d.kind(k.key)) throw std::runtime_error("alife.json: kind \"" + k.key + "\" twice");
            d.kinds.push_back(std::move(k));
        }
        const auto gate = [](const json& j) {
            QuestGate g{ j.at("quest").get<std::string>(), j.at("stages").get<std::vector<int>>(), j.value("exact", false) };
            if (g.empty()) throw std::runtime_error("alife.json: a quest gate without a quest or a stage");
            return g;
        };
        for (const auto& sj : kinds.value("surges", json::array())) {
            Surge s;
            s.key = sj.at("key").get<std::string>();
            s.outfits = sj.at("outfits").get<std::vector<std::string>>();
            for (const auto& o : s.outfits)
                if (o == "dragons") throw std::runtime_error("alife.json: no quest brings more dragons");  // the user's rule
            for (const auto& g : sj.at("from")) s.from.push_back(gate(g));
            for (const auto& g : sj.value("until", json::array())) s.until.push_back(gate(g));
            s.days = sj.value("days", 0);
            s.squads = std::clamp(sj.value("squads", 1.0f), 1.0f, 3.0f);
            s.raids = std::clamp(sj.value("raids", 1.0f), 1.0f, 3.0f);
            s.hunts = std::clamp(sj.value("hunts", 1.0f), 1.0f, 2.0f);
            s.text = sj.value("text", "");
            s.endText = sj.value("endText", "");
            if (s.from.empty() || (s.until.empty() && s.days <= 0)) throw std::runtime_error("alife.json: surge \"" + s.key + "\" never begins or never ends");
            d.surges.push_back(std::move(s));
        }
        for (const auto& aj : kinds.value("animals", json::array())) {
            SquadAnimal a;
            a.base = aj.at("base").get<std::string>();
            a.with = aj.at("with").get<std::vector<std::string>>();
            if (aj.contains("needs")) a.needs = gate(aj["needs"]);
            a.chance = aj.value("chance", 0.0f);
            if (aj.contains("count")) a.min = aj["count"].at(0).get<int>(), a.max = std::max(a.min, aj["count"].at(1).get<int>());
            d.animals.push_back(std::move(a));
        }
        d.riders = kinds.value("riders", std::map<std::string, float>{});
    } catch (const nlohmann::json::exception& e) {
        throw std::runtime_error((folder / "alife.json").string() + ": " + e.what());
    }
    try {
        if (graph.value("format", 0) != 1) throw std::runtime_error("unknown format");
        for (const auto& wj : graph.at("worlds")) {
            WorldGraph g;
            g.key = wj.at("key").get<std::string>();
            g.form = wj.value("form", "");
            std::map<std::string, std::uint16_t> holdIx;
            for (const auto& nj : wj.at("nodes")) {
                GraphNode n;
                n.p = pointFrom(nj);
                const std::string hold = nj.at(3).get<std::string>();
                auto [it, fresh] = holdIx.try_emplace(hold, static_cast<std::uint16_t>(g.holds.size()));
                if (fresh) g.holds.push_back(hold);
                n.hold = it->second;
                const std::string kind = nj.at(4).get<std::string>();
                n.kind = kind == "r" ? NodeKind::Road : kind == "s" ? NodeKind::Site : NodeKind::Wild;
                g.nodes.push_back(n);
            }
            g.adj.resize(g.nodes.size());
            for (const auto& ej : wj.at("edges")) {
                GraphEdge e;
                e.a = ej.at(0).get<std::uint32_t>();
                e.b = ej.at(1).get<std::uint32_t>();
                if (e.a >= g.nodes.size() || e.b >= g.nodes.size()) throw std::runtime_error("an edge past the nodes");
                e.length = std::max(1.0f, ej.at(2).get<float>());
                const std::string kind = ej.at(3).get<std::string>();
                e.kind = kind == "road" ? EdgeKind::Road : kind == "gap" ? EdgeKind::Gap : kind == "link" ? EdgeKind::Link : EdgeKind::Wild;
                if (ej.size() > 4 && ej[4].is_array())
                    for (const auto& pj : ej[4]) e.poly.push_back(pointFrom(pj));
                const auto id = static_cast<std::uint32_t>(g.edges.size());
                g.adj[e.a].push_back(id);
                g.adj[e.b].push_back(id);
                g.edges.push_back(std::move(e));
            }
            for (const auto& sj : wj.at("sites")) {
                GraphSite s;
                s.node = sj.at("node").get<std::uint32_t>();
                if (s.node >= g.nodes.size()) throw std::runtime_error("a site past the nodes");
                s.location = sj.value("location", "");
                s.form = sj.value("form", "");
                s.kind = sj.value("kind", "");
                s.name = sj.value("name", "");
                s.hold = sj.value("hold", "");
                if (!s.location.empty()) g.siteOf[s.location] = static_cast<int>(g.sites.size());
                g.sites.push_back(std::move(s));
            }
            for (const auto& [loc, at] : wj.value("aliases", std::map<std::string, std::string>{}))
                if (auto it = g.siteOf.find(at); it != g.siteOf.end()) g.siteOf.try_emplace(loc, it->second);
            for (std::uint32_t n = 0; n < g.nodes.size(); ++n) g.buckets[bucketOf(g.nodes[n].p.x, g.nodes[n].p.y)].push_back(n);
            d.graphs.push_back(std::move(g));
        }
    } catch (const std::exception& e) {
        throw std::runtime_error((folder / "alife_graph.json").string() + ": " + e.what());
    }
    d.loaded = !d.graphs.empty() && !d.kinds.empty();
    return d;
}

}  // namespace gb
