// What the player's character knows of A-Life's squads, for the squad map and the rankings in the menu (docs/DESIGN.md
// "A-Life: the squad map"). Nothing is shown that he could not know: what he saw with his own eyes, what his own people
// and their allies report, what a prisoner gives up (or lies about), what guards, travellers and innkeepers say. Each is
// kept as it was when he learned it and fades from there; news grows old, and may be wrong by now.
//
// Nothing here rolls A-Life's dice: what is told, and how vaguely, comes from the squad and the hour.
#include "gb/world.h"

#include "gb/calendar.h"
#include "gb/news.h"
#include "rules_alife.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <format>
#include <set>

namespace gb {

using json = nlohmann::json;
namespace A = rules::alife;

namespace {

float dist2d(const GraphPoint& a, const GraphPoint& b) { return std::hypot(a.x - b.x, a.y - b.y); }

std::string cap(std::string s) {
    if (!s.empty()) s[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(s[0])));
    return s;
}

std::uint32_t mix(std::uint32_t a, std::uint32_t b) {
    std::uint32_t h = (a + 0x9E3779B9u) * 2654435761u ^ (b + 0x7F4A7C15u) * 2246822519u;
    h ^= h >> 15;
    h *= 3266489917u;
    return h ^ (h >> 13);
}

int keepsFor(SquadSource s) {
    switch (s) {
    case SquadSource::Seen: return A::kSeenHours;
    case SquadSource::Own:
    case SquadSource::Ally:
    case SquadSource::Prisoner: return A::kToldHours;
    default: return A::kRumourHours;
    }
}

std::string worldName(const WorldGraph& g) { return g.key == "tamriel" ? "Skyrim" : cap(g.key); }

}  // namespace

std::string_view toString(SquadSource s) {
    switch (s) {
    case SquadSource::Seen: return "seen by you";
    case SquadSource::Own: return "word from your own people";
    case SquadSource::Ally: return "word from allies";
    case SquadSource::Prisoner: return "given up by a prisoner";
    case SquadSource::Guard: return "told by a guard";
    case SquadSource::Traveller: return "told by a traveller";
    case SquadSource::Rumour: return "tavern talk";
    default: return "?";
    }
}

// ---- learning -----------------------------------------------------------------------------------------------------

int World::playerPlaceIn(OutfitId id) const {
    if (const int r = memberRank(id); r >= 0) return r;
    const Outfit* o = outfit(id);
    if (!o) return -1;
    for (const auto& f : o->gameFactions)  // he joined them in the game's own quests
        if (std::ranges::find(playerRenown_.factions, f) != playerRenown_.factions.end()) return 1;
    return -1;
}

std::string World::squadDoing(const Squad& s) const {
    const WorldGraph& g = data_.alife.graphs[s.world];
    const std::string to = s.target >= 0 ? g.sites[static_cast<std::size_t>(s.target)].name : std::string{};
    if (s.battle) return "in a fight";
    switch (s.goal) {
    case SquadGoal::Hold:
        if (s.raid && !alifeAtHome(s) && !to.empty()) return "camped outside " + to;
        return s.home >= 0 && alifeAtHome(s) ? "at " + g.sites[static_cast<std::size_t>(s.home)].name : "resting";
    case SquadGoal::Patrol: return to.empty() ? "on patrol" : "on patrol to " + to;
    case SquadGoal::Travel: return to.empty() ? "on the road" : "on the road to " + to;
    case SquadGoal::Roam:
        if (command_ && command_->squad == s.id) return "keeping the roads";
        return "roaming";
    case SquadGoal::Watch: return "watching the road";
    case SquadGoal::Take: return to.empty() ? "looking for a camp" : "moving to " + to;
    case SquadGoal::Clear: return to.empty() ? "out for a fight" : "marching on " + to;
    case SquadGoal::Hunt: return "hunting";
    case SquadGoal::Return: return to.empty() ? "going home" : "going back to " + to;
    case SquadGoal::March: return to.empty() ? "marching to a raid" : "marching on " + to;
    case SquadGoal::Sell: return "off to sell what they took";
    case SquadGoal::Help: return "hurrying to a fight";
    case SquadGoal::Scavenge: return "drawn by the dead";
    case SquadGoal::Gather:
        if (s.target < 0) return "out for pelts and herbs";
        return (g.sites[static_cast<std::size_t>(s.target)].kind == "mine" ? "after ore at " : "after what lies in ") + to;
    case SquadGoal::Follow: return s.path.empty() ? "with you" : "on their way to you";
    default: return "roaming";
    }
}

// Something of a squad learned: where (as it is now, or as it was some hours ago), how surely, how many, what they are at.
void World::squadHeard(const Squad& s, SquadSource source, float radius, bool count, bool doing, const std::string& from, bool old) {
    if (s.members.empty()) return;
    // Seen or told of: he has heard of them (world_discovery.cpp).
    discoverOutfit(s.outfit, source == SquadSource::Seen ? std::string("you saw their people on the road") : source == SquadSource::Rumour || from.empty() ? std::string("you heard talk of them on the road") : "you heard of them from " + from);
    SquadSighting n;
    n.squad = s.id;
    n.kind = s.kind;
    n.name = squadName(s);
    n.outfit = s.outfit;
    n.world = s.world;
    const bool was = old && s.wasAt >= 0;
    n.p = was ? s.was : squadPos(s);
    n.hour = was ? s.wasAt : now_;
    if (Rival* r = rivalOf(s.id)) r->known = true;  // others after the player's work (world_squadmeet.cpp)
    n.radius = radius;
    if (radius > 0) {  // they are somewhere in the circle, not in its middle
        const std::uint32_t h = mix(s.id, static_cast<std::uint32_t>(n.hour));
        const float turn = static_cast<float>(h & 0xFFFF) / 65536.0f * 6.2831853f, off = static_cast<float>(h >> 16) / 65536.0f * radius * 0.7f;
        n.p.x += std::sin(turn) * off;
        n.p.y += std::cos(turn) * off;
    }
    if (count) n.count = static_cast<int>(std::ranges::count_if(s.members, [](const SquadMember& m) { return m.health > 0; }));
    if (doing) n.doing = squadDoing(s);
    n.source = source;
    n.from = from;
    const auto it = sightings_.find(s.id);
    if (it != sightings_.end()) {
        const SquadSighting& g = it->second;
        if (n.hour < g.hour) return;                                       // he knows better
        if (n.radius > g.radius && n.hour - g.hour < A::kAskAgainHours / 4) return;  // vaguer, and hardly newer
        if (!n.count) n.count = g.count;
    }
    sightings_[s.id] = std::move(n);
}

// What he sees: the squads in the game he has in sight, where they are, how many still stand.
void World::squadSightings(const AlifeContext& ctx) {
    if (!settings_.alife.map) return;
    for (const auto& l : ctx.live) {
        if (!l.seen) continue;
        Squad* s = squadMut(l.squad);
        if (!s) continue;
        if (l.standing <= 0) {  // all of them lie dead before him
            sightings_.erase(l.squad);
            continue;
        }
        for (auto& m : s->members) m.known |= m.id != 0;
        squadHeard(*s, SquadSource::Seen, 0, true, false, {});
        SquadSighting& g = sightings_[s->id];
        g.p = { l.x, l.y, l.z };
        g.count = l.standing;
        g.radius = 0;
        g.source = SquadSource::Seen;
        g.from.clear();
        g.doing = s->battle ? "in a fight" : "";
    }
}

// His own people tell him where their squads are, more of it the higher he stands with them; so do their allies.
void World::squadReportsHourly() {
    if (!settings_.alife.map) return;
    std::erase_if(sightings_, [&](const auto& x) { return now_ - x.second.hour > keepsFor(x.second.source) || x.second.world >= data_.alife.graphs.size(); });
    std::erase_if(squadAsked_, [&](const auto& x) { return now_ - x.second > A::kAskAgainHours; });
    if (now_ - factionPlaceAt_ >= 7 * kHoursPerDay || factionPlace_.empty()) {
        factionPlaceWas_ = std::move(factionPlace_);
        factionPlace_.clear();
        int place = 0;
        for (const auto& [score, id] : factionScores()) factionPlace_[outfits_[id].key] = ++place;
        factionPlaceAt_ = now_;
    }
    const int hour = static_cast<int>(now_ % kHoursPerDay);
    std::map<OutfitId, int> mine, allied;
    for (const auto& o : outfits_)
        if (const int r = o.alive ? playerPlaceIn(o.id) : -1; r >= 0) {
            mine[o.id] = r;
            if (r >= 1)
                for (const OutfitId a : alliesOf(o.id)) allied.try_emplace(a, r);
        }
    if (mine.empty()) return;
    std::string here;
    if (alifeHavePlayer_)
        if (const int wi = data_.alife.graphIndex(alifePlayer_.world); wi >= 0) {
            const WorldGraph& g = data_.alife.graphs[static_cast<std::size_t>(wi)];
            if (const auto n = g.nearest(alifePlayer_.x, alifePlayer_.y); n != kNoNode) here = g.holdOf(n);
        }
    for (const auto& s : squads_) {
        if (s.members.empty() || s.outfit == kNoOutfit) continue;
        if (const auto m = mine.find(s.outfit); m != mine.end()) {
            if (m->second >= 2 ? hour % 2 == 0 : hour % 6 == 0) {
                if (m->second == 0 && data_.alife.graphs[s.world].holdOf(s.at) != here) continue;  // a new man hears of his own ground only
                squadHeard(s, SquadSource::Own, m->second >= 2 ? 0.0f : m->second == 1 ? 2500.0f : 5000.0f, true, m->second >= 1, outfits_[s.outfit].name);
            }
        } else if (allied.contains(s.outfit) && hour % 12 == 0) {
            squadHeard(s, SquadSource::Ally, A::kGuardRadius, false, false, outfits_[s.outfit].name);
        }
    }
    // His own side knows whom it has lost.
    std::erase_if(sightings_, [&](const auto& x) { return mine.contains(x.second.outfit) && !squad(x.first); });
}

std::string World::squadWhen(std::int64_t hour) const {
    const std::int64_t ago = std::max<std::int64_t>(0, now_ - hour);
    if (ago < 1) return "just now";
    if (ago == 1) return "an hour ago";
    if (ago < 24) return std::format("{} hours ago", ago);
    return ago < 48 ? "yesterday" : std::format("{} days ago", ago / 24);
}

// "bandits, five of them, near Riverwood, 6 hours ago"
std::string World::squadSaid(const SquadSighting& g) const {
    std::string s = g.name;
    if (g.count > 1) s += std::format(", {} of them", g.count);
    s += ", " + squadPlace(g.world, g.p);
    return s + ", " + squadWhen(g.hour);
}

// An innkeeper's talk of the roads: one band the player has not heard of lately, where someone saw them hours ago.
std::string World::squadRumour(const std::string& hold) {
    if (!alifeOn() || !settings_.alife.map) return {};
    const Squad* best = nullptr;
    std::uint32_t bestH = 0;
    for (const auto& s : squads_) {
        const SquadKind* k = data_.alife.kind(s.kind);
        if (!k || s.members.empty() || s.wasAt < 0 || k->role == SquadRole::Travellers || k->role == SquadRole::Patrol) continue;
        const WorldGraph& g = data_.alife.graphs[s.world];
        const auto n = g.nearest(s.was.x, s.was.y);
        if (n == kNoNode || g.holdOf(n) != hold) continue;
        if (const auto it = sightings_.find(s.id); it != sightings_.end() && it->second.hour >= s.wasAt) continue;
        const bool beast = k->beast || k->role == SquadRole::Dragons;  // armed men are the better story
        const std::uint32_t h = (mix(s.id, static_cast<std::uint32_t>(now_ / kHoursPerDay)) >> 1) | (beast ? 0u : 0x80000000u);
        if (!best || h > bestH) best = &s, bestH = h;
    }
    if (!best) return {};
    squadHeard(*best, SquadSource::Rumour, A::kRumourRadius, false, false, "an innkeeper", true);
    const SquadSighting& g = sightings_[best->id];
    static constexpr const char* kWho[]{ "a hunter", "a carter", "a farmhand", "one of the regulars" };
    return std::format("Mind the roads: {} saw {} {}, {}.", kWho[bestH % 4], best->members.size() == 1 && g.name.starts_with("bandits") ? "a bandit" : g.name, squadPlace(g.world, best->was), squadWhen(g.hour));
}

std::string World::squadManOfRef(std::uint32_t ref) const {
    const auto it = squadRefs_.find(ref);
    return it == squadRefs_.end() ? std::string{} : squadManName(it->second.second);
}

// The player spoke with someone who knows the roads: a hold's guard, or one of the travellers. "" = nothing new.
std::string World::squadTalkedTo(std::uint32_t ref, OutfitId who, const std::string& hold) {
    if (const auto it = squadRefs_.find(ref); alifeOn() && it != squadRefs_.end())
        if (Squad* s = squadMut(it->second.first)) squadTalk(*s);  // what he may ask of them (world_squadlife.cpp)
    if (!alifeOn() || !settings_.alife.map) return {};
    const Squad* road = nullptr;
    if (const auto it = squadRefs_.find(ref); it != squadRefs_.end()) {
        if (Squad* s = squadMut(it->second.first)) {
            for (auto& m : s->members) m.known |= m.id == it->second.second;
            const SquadKind* k = data_.alife.kind(s->kind);
            if (k && k->role == SquadRole::Travellers) road = s;
        }
    }
    const Outfit* o = outfit(who);
    const bool guard = !road && o && o->key.starts_with("hold_");
    if ((!road && !guard) || squadAsked_.contains(ref)) return {};
    squadAsked_[ref] = now_;
    struct Found {
        std::pair<bool, float> d;  // beasts last, then the nearest
        const Squad* s;
    };
    std::vector<Found> found;
    const GraphPoint here = road ? squadPos(*road) : GraphPoint{ alifePlayer_.x, alifePlayer_.y, alifePlayer_.z };
    int told = 0;
    for (const auto& s : squads_) {
        const SquadKind* k = data_.alife.kind(s.kind);
        if (!k || s.members.empty() || s.wasAt < 0 || (road && (s.id == road->id || s.world != road->world))) continue;
        const WorldGraph& g = data_.alife.graphs[s.world];
        const float d = dist2d(s.was, here);
        if (guard) {
            const auto n = g.nearest(s.was.x, s.was.y);
            if (n == kNoNode || g.holdOf(n) != hold) continue;
            if (s.outfit == who) {  // his own patrols
                squadHeard(s, SquadSource::Guard, 3000.0f, true, true, "a guard of " + holdTitle(hold));
                ++told;
                continue;
            }
        } else if (d > A::kTravellerRange) {
            continue;
        }
        if (k->role != SquadRole::Travellers) found.push_back({ { k->beast || k->role == SquadRole::Dragons, d }, &s });
    }
    std::ranges::stable_sort(found, {}, &Found::d);
    std::string said;
    int n = 0;
    for (const auto& f : found) {
        if (const auto it = sightings_.find(f.s->id); it != sightings_.end() && it->second.hour >= f.s->wasAt) continue;
        squadHeard(*f.s, road ? SquadSource::Traveller : SquadSource::Guard, A::kGuardRadius, true, false, road ? "a traveller" : "a guard of " + holdTitle(hold), true);
        const auto it = sightings_.find(f.s->id);
        if (it != sightings_.end() && said.empty()) said = squadSaid(it->second);
        if (++n == 3) break;
    }
    if (said.empty()) return told ? std::format("The guard tells you where the patrols of {} are.", holdTitle(hold)) : std::string{};
    return std::format("{} warns you of {}.{}", road ? "The traveller" : "The guard", said, n > 1 ? " There is more on your squad map." : "");
}

// A prisoner gives up where his people are; a liar sends the player where they are not.
std::string World::squadsBetrayed(OutfitId of, const std::string& by, bool lie) {
    if (!alifeOn() || !settings_.alife.map || of == kNoOutfit) return {};
    int n = 0;
    for (const auto& s : squads_) {
        if (s.outfit != of || s.members.empty()) continue;
        squadHeard(s, SquadSource::Prisoner, 1500.0f, true, true, by);
        if (lie)
            if (auto it = sightings_.find(s.id); it != sightings_.end() && it->second.source == SquadSource::Prisoner) {
                const WorldGraph& g = data_.alife.graphs[s.world];
                const auto& nd = g.nodes[mix(s.id, static_cast<std::uint32_t>(now_)) % g.nodes.size()];
                it->second.p = nd.p;
                it->second.doing.clear();
            }
        if (++n == 4) break;
    }
    return n ? std::format(" Where {} out on the roads {} is on your squad map now.", n == 1 ? "their band" : "their bands", n == 1 ? "is" : "are") : std::string{};
}

// ---- for the menu -------------------------------------------------------------------------------------------------

std::string World::squadSide(const Squad& s) const {
    const SquadKind* k = data_.alife.kind(s.kind);
    if (!k) return "neutral";
    if (k->beast || k->role == SquadRole::Dragons) return "foe";
    if (command_ && command_->squad == s.id) return "friend";
    if (k->role == SquadRole::Travellers || k->role == SquadRole::Hunters || k->role == SquadRole::Traders) return "neutral";
    if (k->role == SquadRole::Bandits) {
        const Membership* m = membership("bandits");
        return m && (m->state == MemberState::Member || m->state == MemberState::Leader) ? "friend" : "foe";
    }
    const Outfit* o = outfit(s.outfit);
    if (!o) return "neutral";
    if (playerPlaceIn(o->id) >= 0) return "friend";
    if (o->playerHeat >= 40) return "foe";
    for (const auto& x : outfits_)
        if (x.alive && playerPlaceIn(x.id) >= 0 && allianceBetween(x.id, o->id)) return "friend";
    if (outlaw(o->id)) return "foe";
    return "neutral";
}

std::vector<SquadMap> World::squadMaps() const {
    std::vector<SquadMap> out;
    if (!alifeOn() || !settings_.alife.map) return out;
    const int here = alifeHavePlayer_ && alifePlayer_.outdoors ? data_.alife.graphIndex(alifePlayer_.world) : -1;
    for (std::size_t wi = 0; wi < data_.alife.graphs.size(); ++wi) {
        SquadMap m;
        m.world = data_.alife.graphs[wi].key;
        m.name = worldName(data_.alife.graphs[wi]);
        m.here = here == static_cast<int>(wi);
        m.x = alifePlayer_.x;
        m.y = alifePlayer_.y;
        for (const auto& [id, g] : sightings_) {
            if (g.world != wi) continue;
            SquadMark k;
            k.squad = id;
            k.name = cap(g.name);
            Squad as;  // as he remembers them, whatever became of them
            as.kind = g.kind;
            as.outfit = g.outfit;
            as.world = g.world;
            as.id = id;
            if ((k.own = command_ && command_->squad == id)) k.name = "Your men";
            k.side = squadSide(as);
            const SquadKind* kind = data_.alife.kind(g.kind);
            if (const Outfit* o = outfit(g.outfit)) k.outfit = o->name;
            k.icon = !kind ? "bandits" : kind->role == SquadRole::Dragons ? "dragon" : kind->beast ? "beast" : kind->role == SquadRole::Patrol ? "guards" : kind->role == SquadRole::WarBand ? "warband"
                     : kind->role == SquadRole::Travellers || kind->role == SquadRole::Hunters || kind->role == SquadRole::Traders ? "travellers" : kind->role == SquadRole::RaidParty ? "warband" : "bandits";
            k.place = squadPlace(g.world, g.p);
            const bool beast = k.beast = kind && (kind->beast || kind->role == SquadRole::Dragons);
            k.count = g.count > 0 ? (beast ? std::to_string(g.count) : g.count == 1 ? "one of them" : std::format("{} of them", g.count)) : "no one said how many";
            k.doing = g.doing;
            k.when = squadWhen(g.hour);
            k.hours = static_cast<int>(std::max<std::int64_t>(0, now_ - g.hour));
            k.source = std::string(toString(g.source));
            if (g.source == SquadSource::Guard || g.source == SquadSource::Prisoner || g.source == SquadSource::Own || g.source == SquadSource::Ally)
                if (!g.from.empty()) k.source = g.source == SquadSource::Prisoner ? std::format("given up by {}", g.from) : g.source == SquadSource::Guard ? std::format("told by {}", g.from) : std::format("word from {}", g.from);
            k.x = g.p.x;
            k.y = g.p.y;
            k.radius = g.radius;
            k.fresh = std::clamp(1.0f - static_cast<float>(now_ - g.hour) / static_cast<float>(keepsFor(g.source) + 1), 0.0f, 1.0f);
            const Squad* s = squad(id);
            k.now = s && s->online && std::ranges::any_of(alifePlayer_.live, [&](const AlifeContext::Live& l) { return l.squad == id && l.seen; });
            m.marks.push_back(std::move(k));
        }
        std::ranges::stable_sort(m.marks, {}, &SquadMark::fresh);
        if (find_ && find_->known && find_->world == wi) {
            const WorldGraph& fg = data_.alife.graphs[wi];
            const GraphPoint p = fg.nodes[fg.sites[static_cast<std::size_t>(find_->site)].node].p;
            m.find = find_->name;
            m.findPlace = findPlace();
            m.findX = p.x;
            m.findY = p.y;
        }
        out.push_back(std::move(m));
    }
    return out;
}

std::vector<SquadGround> World::squadGround() const {
    std::vector<SquadGround> out;
    if (!data_.alife.loaded) return out;
    for (const auto& g : data_.alife.graphs) {
        SquadGround m;
        m.world = g.key;
        m.name = worldName(g);
        m.x0 = m.y0 = 1e9f;
        m.x1 = m.y1 = -1e9f;
        float low = 1e9f, high = -1e9f;
        for (const auto& n : g.nodes) {
            m.x0 = std::min(m.x0, n.p.x), m.x1 = std::max(m.x1, n.p.x);
            m.y0 = std::min(m.y0, n.p.y), m.y1 = std::max(m.y1, n.p.y);
            low = std::min(low, n.p.z), high = std::max(high, n.p.z);
        }
        m.land.resize(3);
        std::map<std::uint16_t, std::tuple<double, double, int>> middle;
        for (std::size_t i = 0; i < g.nodes.size(); ++i) {
            const GraphNode& n = g.nodes[i];
            auto& [sx, sy, c] = middle[n.hold];
            sx += n.p.x, sy += n.p.y, ++c;
            if (n.kind != NodeKind::Wild) continue;
            if (g.nodes.size() > 3000 && i % 3) continue;
            const float h = (n.p.z - low) / std::max(1.0f, high - low);
            m.land[h > 0.62f ? 2 : h > 0.4f ? 1 : 0].push_back(n.p);
        }
        for (const auto& [hold, at] : middle)
            if (!g.holds[hold].empty() && g.holds.size() > 1) m.holds.push_back({ holdTitle(g.holds[hold]), "hold", static_cast<float>(std::get<0>(at) / std::get<2>(at)), static_cast<float>(std::get<1>(at) / std::get<2>(at)) });
        for (const auto& e : g.edges) {
            if (e.kind != EdgeKind::Road && e.kind != EdgeKind::Gap) continue;
            std::vector<GraphPoint> line{ g.nodes[e.a].p };
            for (const auto& p : e.poly)
                if (dist2d(p, line.back()) > 1800.0f) line.push_back(p);
            line.push_back(g.nodes[e.b].p);
            m.roads.push_back(std::move(line));
        }
        for (const auto& s : g.sites)
            // Only what any traveller could find: no hidden sanctuary, nobody's private house.
            if ((s.kind == "city" || s.kind == "town" || s.kind == "settlement") && !s.name.empty() && s.name.find("Sanctuary") == std::string::npos && s.name.find("Manor") == std::string::npos && s.name != "Heljarchen Hall") m.towns.push_back({ s.name, s.kind, g.nodes[s.node].p.x, g.nodes[s.node].p.y });
        out.push_back(std::move(m));
    }
    return out;
}

// ---- the rankings ---------------------------------------------------------------------------------------------------

std::vector<std::pair<float, OutfitId>> World::factionScores() const {
    std::vector<std::pair<float, OutfitId>> out;
    std::map<OutfitId, int> camps;
    for (const auto& c : camps_)
        if (c.holder != kNoOutfit) ++camps[c.holder];
    for (const auto& o : outfits_) {
        if (!o.present() || o.power() || o.key.starts_with("hold_")) continue;  // the holds' guards are no faction of their own
        out.emplace_back(static_cast<float>(strength(o)) + 4.0f * static_cast<float>(camps[o.id]) + static_cast<float>(std::clamp(o.money, 0, 8000)) / 400.0f, o.id);
    }
    std::ranges::stable_sort(out, [](const auto& a, const auto& b) { return a.first > b.first; });
    return out;
}

Rankings World::rankings() const {
    Rankings r;
    if (!alifeOn() || !settings_.alife.map) return r;
    std::set<OutfitId> met;
    for (const auto& [id, p] : people_)
        if (p.metPlayer && p.outfit != kNoOutfit) met.insert(p.outfit);
    for (const auto& [id, g] : sightings_)  // those he saw or was told of
        if (g.outfit != kNoOutfit) met.insert(g.outfit);
    // Nobody is known from the start, not even the famous (user, 2026-12-19; world_discovery.cpp).
    const auto knownOutfit = [&](const Outfit& o) { return o.known || o.playerHeat >= 1 || met.contains(o.id) || playerPlaceIn(o.id) >= 0; };
    const auto scores = factionScores();
    for (const auto& [score, id] : scores) {
        const Outfit& o = outfits_[id];
        FactionStanding f;
        f.place = static_cast<int>(r.factions.size()) + 1;
        f.known = knownOutfit(o);
        if (f.known) {
            f.id = id;
            f.key = o.key;
            f.name = o.name;
            if (const Person* l = person(o.leader); l && l->active() && known(*l) != Known::No) f.leader = l->id, f.leaderName = l->displayName();
            for (const auto& war : wars_)
                if (war.running() && (war.attacker == id || war.defender == id))
                    if (const Outfit* e = outfit(war.attacker == id ? war.defender : war.attacker)) f.foes.emplace_back(e->key, e->name);
            if (!o.storyWar.empty())  // the game's own war (atWar's rule)
                for (const auto& e : outfits_)
                    if (e.id != id && e.present() && !e.key.starts_with("hold_") && e.storyWar == o.storyWar && relationValue(id, e.id) < -40 && std::ranges::none_of(f.foes, [&](const auto& x) { return x.first == e.key; }))
                        f.foes.emplace_back(e.key, e.name);
            for (const OutfitId a : alliesOf(id)) {
                const Alliance* pact = allianceBetween(id, a);
                if (const Outfit* e = outfit(a); e && pact && (!pact->secret || pact->revealed)) f.friends.emplace_back(e->key, e->name);
            }
            f.side = playerPlaceIn(id) >= 0 ? "friend" : o.playerHeat >= 40 || outlaw(id) ? "foe" : "neutral";
            f.share = scores.front().first > 0 ? score / scores.front().first : 0.0f;
            f.men = strength(o);
            for (const auto& c : camps_) f.camps += c.holder == id;
            f.word = o.lastStand() ? "Broken" : f.share >= 0.66f ? "Strong" : f.share >= 0.33f ? "Holding" : "Weak";
            if (const auto was = factionPlaceWas_.find(o.key); was != factionPlaceWas_.end()) f.moved = was->second - f.place;
        }
        r.factions.push_back(std::move(f));
    }

    std::vector<FighterStanding> all;
    for (const auto& [id, p] : people_) {
        if (!p.active() || !p.civilized() || !levelsOn(p)) continue;
        const Outfit* o = outfit(p.outfit);
        if (o && (o->power() || !o->present())) continue;
        if (o && p.tier == Tier::Leader && o->key.starts_with("hold_")) continue;  // a jarl has others fight for him
        const int seat = p.tier == Tier::Leader ? 3 : p.tier == Tier::Captain ? 2 : p.tier == Tier::Lieutenant ? 1 : 0;
        FighterStanding f;
        f.score = skillsOf(p).level + seat + 2 * p.might + 3 * p.beatPlayer;
        f.known = known(p) != Known::No && (!o || knownOutfit(*o) || p.metPlayer);
        if (f.known) {
            f.person = id;
            f.bySight = known(p) == Known::BySight;
            f.threat = threatStars(p);
            f.nemesis = p.nemesis;
            f.met = p.encounters;
            f.beaten = p.defeats;
            f.beatYou = p.beatPlayer;
            if (o) f.outfitKey = o->key;
            f.name = p.displayName();
            f.title = !o ? "answers to no one" : p.tier == Tier::Leader ? "leader" : p.tier == Tier::Captain ? "captain" : p.tier == Tier::Lieutenant ? "lieutenant" : "fighter";
            if (o) f.outfit = o->name;
            if (!p.lastSeenHold.empty()) f.where = "in " + holdTitle(p.lastSeenHold);
        }
        all.push_back(std::move(f));
    }
    for (const auto& s : squads_)
        for (const auto& m : s.members) {
            if (!m.id || m.kills < 2 || m.health <= 0) continue;
            FighterStanding f;
            f.score = 8 + 3 * m.kills;
            f.kills = m.kills;
            f.known = m.known;
            if (f.known) {
                f.name = m.name;
                f.title = squadManTitle(s);
                f.threat = std::clamp(1 + m.kills / 3, 1, 5);
                if (const Outfit* o = outfit(s.outfit)) f.outfitKey = o->key;
                if (const auto g = sightings_.find(s.id); g != sightings_.end()) f.where = squadPlace(g->second.world, g->second.p);
            }
            all.push_back(std::move(f));
        }
    FighterStanding you;
    you.known = you.player = true;
    you.name = playerName();
    you.kills = banditKills_;
    for (const auto& [o, n] : playerKillsOf_) you.kills += n;
    you.score = std::max(1, profile_.level) + std::min(25, you.kills / 4);
    you.title = "you";
    all.push_back(std::move(you));
    std::ranges::stable_sort(all, [](const auto& a, const auto& b) { return a.score > b.score; });
    for (std::size_t i = 0; i < all.size(); ++i) {
        all[i].place = static_cast<int>(i) + 1;
        if (i < 20 || all[i].player) r.fighters.push_back(all[i]);  // the twenty best, and the player wherever he stands
    }
    return r;
}

// ---- saves --------------------------------------------------------------------------------------------------------

void World::squadMapToJson(json& a) const {
    json known = json::array();
    for (const auto& [id, g] : sightings_) {
        json j{ { "id", id }, { "k", g.kind }, { "n", g.name }, { "w", data_.alife.graphs[g.world].key }, { "p", { g.p.x, g.p.y, g.p.z } }, { "r", g.radius },
                { "h", g.hour }, { "c", g.count }, { "d", g.doing }, { "s", static_cast<int>(g.source) }, { "f", g.from } };
        if (const Outfit* o = outfit(g.outfit)) j["o"] = o->key;
        known.push_back(std::move(j));
    }
    a["known"] = known;
    a["places"] = { { "now", factionPlace_ }, { "was", factionPlaceWas_ }, { "at", factionPlaceAt_ } };
}

void World::squadMapFromJson(const json& a) {
    for (const auto& j : a.value("known", json::array())) {
        const int wi = data_.alife.graphIndex(j.value("w", ""));
        if (wi < 0) continue;
        SquadSighting g;
        g.squad = j.value("id", 0u);
        g.kind = j.value("k", "");
        g.name = j.value("n", "");
        g.world = static_cast<std::uint8_t>(wi);
        const auto p = j.value("p", std::vector<float>{});
        if (p.size() == 3) g.p = { p[0], p[1], p[2] };
        g.radius = j.value("r", 0.0f);
        g.hour = j.value("h", std::int64_t{ 0 });
        g.count = j.value("c", 0);
        g.doing = j.value("d", "");
        g.source = static_cast<SquadSource>(std::clamp(j.value("s", 0), 0, static_cast<int>(SquadSource::Count) - 1));
        g.from = j.value("f", "");
        if (j.contains("o"))
            if (const Outfit* o = outfitByKey(j["o"].get<std::string>())) g.outfit = o->id;
        sightings_[g.squad] = std::move(g);
    }
    if (const auto it = a.find("places"); it != a.end()) {
        factionPlace_ = it->value("now", std::map<std::string, int>{});
        factionPlaceWas_ = it->value("was", std::map<std::string, int>{});
        factionPlaceAt_ = it->value("at", std::int64_t{ 0 });
    }
}

}  // namespace gb
