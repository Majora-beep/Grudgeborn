// Standoffs (docs/DESIGN.md "What happens around you", INI [Street] bStandoffs): two rival bands of the roads meet and stop. They
// size each other up and trade insults; one of them backs down, or it comes to blows. The player can take a side, send
// them all home, or keep out of it. They are A-Life's own squads (world_alife.cpp), put down facing each other somewhere
// on a road ahead of the player, under a truce (SquadOrder::truce) until it is decided; where the player never comes by,
// it is decided without him, and may leave its dead on the road. Not saved: after a load the two are only squads again.
#include "gb/calendar.h"
#include "gb/world.h"
#include "rules_alife.h"

#include <algorithm>
#include <cmath>
#include <format>

namespace gb {
namespace A = rules::alife;
namespace {

constexpr float kFrom = 4500, kTo = 14000;          // from the player to the spot
constexpr float kApart = 270;                       // each band stands this far from the middle
constexpr float kRivals = -4, kSworn = -96;         // relations between which they still talk first
constexpr float kChancePerHour = 0.12f;
constexpr int kStands = 3, kAgain = 30, kTruceAfter = 3;  // hours
constexpr float kPlays = 45, kAsks = 14;            // metres from the player
constexpr double kBetween = 4.5;                    // real seconds between two insults

float away(const GraphPoint& a, const GraphPoint& b) { return std::hypot(a.x - b.x, a.y - b.y); }

}  // namespace

std::string World::standoffLine(const std::string& key, const Squad& says, const Squad& to) {
    const Outfit *o = outfit(says.outfit), *t = outfit(to.outfit);
    std::vector<std::string> pool;
    for (const auto& k : { key + "." + (o ? o->key : std::string{}), key })
        if (const auto it = data_.minds.lines.find(k); it != data_.minds.lines.end()) pool.insert(pool.end(), it->second.begin(), it->second.end());
    if (pool.empty()) return {};
    std::string line = streetRng_.pick(pool);
    for (int i = 0; i < 4 && line == standoff_->said; ++i) line = streetRng_.pick(pool);
    standoff_->said = line;
    if (const auto at = line.find("{who}"); at != std::string::npos) line.replace(at, 5, t ? t->name : "you");
    line[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(line[0])));
    return line;
}

void World::standoffsHourly() {
    if (!streetOn() || !alifeOn()) return;
    std::erase_if(truces_, [&](const auto& t) { return t.second <= now_; });
    if (standoff_) {
        const Squad *a = squad(standoff_->a), *b = squad(standoff_->b);
        if (!a || !b || a->members.empty() || b->members.empty()) standoff_.reset();
        else if (now_ >= standoff_->until && !a->online && !b->online) standoffOffscreen();
        else if (now_ >= standoff_->until + 6) standoff_.reset();
        return;
    }
    if (!settings_.street.standoffs || !settings_.alife.online || !settings_.alife.warBands || settings_.alife.maxSquads < 2 || settings_.alife.maxActors < 6 || !alifeHavePlayer_ || !alifePlayer_.outdoors) return;
    const int hour = static_cast<int>(now_ % kHoursPerDay);
    auto& again = streetDid_["standoff"];
    if (hour < 7 || hour > 20 || now_ < again) return;
    if (!streetRng_.chance(kChancePerHour)) return;
    if (standoffArrange()) again = now_ + kAgain;
}

// Two bands and a place for them, or nothing.
bool World::standoffArrange() {
    const int wi = data_.alife.graphIndex(alifePlayer_.world);
    const SquadKind* kind = data_.alife.kind("warband");
    if (wi < 0 || !kind || squads_.size() + 2 > static_cast<std::size_t>(A::kMaxSquads)) return false;
    if (std::ranges::count_if(squads_, [](const Squad& s) { return s.online; }) + 2 > settings_.alife.maxSquads) return false;
    const WorldGraph& g = data_.alife.graphs[static_cast<std::size_t>(wi)];
    if (!kind->worlds.empty() && std::ranges::find(kind->worlds, g.key) == kind->worlds.end()) return false;
    const GraphPoint me{ alifePlayer_.x, alifePlayer_.y, alifePlayer_.z };
    // A place on a road where nobody lives.
    std::vector<std::uint32_t> spots;
    for (std::uint32_t n = 0; n < g.nodes.size(); ++n) {
        if (g.nodes[n].kind != NodeKind::Road) continue;
        const float d = away(g.nodes[n].p, me);
        if (d < kFrom || d > kTo) continue;
        const bool lived = std::ranges::any_of(g.sites, [&](const GraphSite& s) { return away(g.nodes[s.node].p, g.nodes[n].p) < 4500; });
        const bool wide = std::ranges::any_of(g.adj[n], [&](std::uint32_t e) { return g.edges[e].kind == EdgeKind::Road && g.edges[e].length > kApart * 2.2f; });
        if (!lived && wide) spots.push_back(n);
    }
    if (spots.empty()) return false;
    const std::uint32_t at = streetRng_.pick(spots);
    const std::string hold = g.holdOf(at);
    // Who: two outfits of this ground that can't stand each other, but have not sworn each other's deaths in a war the
    // game's own quests tell.
    std::vector<OutfitId> who;
    for (const auto& key : data_.alife.warbandOutfits)
        if (const Outfit* o = outfitByKey(key); o && key != "rieklings" && o->present() && o->kind != OutfitKind::Horde && (o->holds.empty() || std::ranges::find(o->holds, hold) != o->holds.end())) who.push_back(o->id);
    std::vector<std::pair<OutfitId, OutfitId>> pairs;
    std::vector<float> w;
    for (std::size_t i = 0; i < who.size(); ++i)
        for (std::size_t j = i + 1; j < who.size(); ++j) {
            const Outfit &x = *outfit(who[i]), &y = *outfit(who[j]);
            if (!x.storyWar.empty() && x.storyWar == y.storyWar) continue;
            const float v = relation(x.id, y.id).value;
            if (v > kRivals || v < kSworn) continue;
            pairs.emplace_back(x.id, y.id);
            w.push_back(v > -70 ? 1.0f : 0.5f);
        }
    if (pairs.empty()) return false;
    auto [oa, ob] = pairs[streetRng_.weighted(w)];
    if (streetRng_.chance(0.5f)) std::swap(oa, ob);
    // Along the road, one band on each side of the spot.
    std::uint32_t ea = kNoNode, eb = kNoNode;
    for (const std::uint32_t e : g.adj[at])
        if (g.edges[e].kind == EdgeKind::Road && g.edges[e].length > kApart * 2.2f) (ea == kNoNode ? ea : eb) = e;
    Standoff s;
    s.id = nextAsk_++;
    s.until = now_ + kStands;
    const int most = std::clamp((settings_.alife.maxActors - 2) / 2, 2, 4);
    const auto put = [&](OutfitId o, std::uint32_t edge, float along) {
        Squad q;
        q.id = nextSquad_++;
        q.kind = kind->key;
        q.outfit = o;
        q.world = static_cast<std::uint8_t>(wi);
        q.at = at;
        q.edge = edge;
        q.along = along;
        q.born = q.lastFight = now_;
        q.movedAt = static_cast<double>(now_);
        q.goal = SquadGoal::Hold;
        q.until = s.until;
        q.arrived = true;
        for (std::size_t i = 0; i < data_.alife.graphs[static_cast<std::size_t>(wi)].sites.size() && q.home < 0; ++i)
            if (const auto& st = data_.alife.graphs[static_cast<std::size_t>(wi)].sites[i]; std::ranges::any_of(camps_, [&](const Camp& c) { return c.location == st.location && c.holder == o; })) q.home = static_cast<int>(i);
        const std::size_t nb = std::max<std::size_t>(1, alifeBases(q).size());
        const int n = streetRng_.range(2, most);
        for (int i = 0; i < n; ++i) {
            SquadMember m;
            m.base = static_cast<std::uint8_t>(streetRng_.range(0, static_cast<int>(nb) - 1));
            q.members.push_back(m);
        }
        q.startSize = n;
        squads_.push_back(std::move(q));
        return squads_.back().id;
    };
    s.a = put(oa, ea, kApart);
    s.b = eb != kNoNode ? put(ob, eb, kApart) : put(ob, ea, kApart * 0.02f);  // a road's end: one of them stands at the spot
    s.pa = squadPos(*squad(s.a));
    s.pb = squadPos(*squad(s.b));
    truces_[s.a] = truces_[s.b] = s.until + kTruceAfter;
    standoff_ = std::move(s);
    if (standoffLog) standoffLog(std::format("standoff: {} and {} will meet near ({:.0f}, {:.0f}), {:.0f} m from the player", outfit(oa)->name, outfit(ob)->name, g.nodes[at].p.x, g.nodes[at].p.y, away(g.nodes[at].p, me) / 70));
    return true;
}

float World::standoffOdds() const {  // that it comes to blows
    const Squad *a = squad(standoff_->a), *b = squad(standoff_->b);
    const Outfit *x = outfit(a->outfit), *y = outfit(b->outfit);
    float v = -30;
    if (x && y)
        if (const auto it = relations_.find(std::minmax(x->id, y->id)); it != relations_.end()) v = it->second.value;
    return std::clamp(0.3f - v * 0.005f, 0.15f, 0.85f);
}

void World::standoffDone(bool fight, SquadId left) {
    Squad *a = squadMut(standoff_->a), *b = squadMut(standoff_->b);
    if (a && b) {
        const std::string hold = data_.alife.graphs[a->world].holdOf(a->at);
        const Outfit *x = outfit(a->outfit), *y = outfit(b->outfit);
        if (x && y) {
            Relation& r = relation(x->id, y->id);
            r.value = std::max(-100.0f, r.value - (fight ? 4.0f : 1.0f));
            if (fight) r.grievance += 2;
            const Outfit* gone = left == standoff_->a ? x : left == standoff_->b ? y : nullptr;
            const std::string where = squadPlace(a->world, standoff_->pa);
            alifeNews(fight ? std::format("{} and {} came to blows on the road{}.", x->name, y->name, where.empty() ? "" : " " + where)
                      : gone ? std::format("{} faced {} on the road{}, and backed down.", gone->name, (gone == x ? y : x)->name, where.empty() ? "" : " " + where)
                             : std::format("{} and {} met on the road{}, and both went home.", x->name, y->name, where.empty() ? "" : " " + where),
                      x->id, y->id, hold);
        }
        for (Squad* s : { a, b }) {
            s->lastFight = now_;
            if (fight) {
                truces_.erase(s->id);
                s->until = now_ + 1;
                continue;
            }
            truces_[s->id] = now_ + kTruceAfter;  // no second thoughts on the way home
            s->arrived = false;
            if (left == s->id || left == 0) alifeSetGoal(*s, SquadGoal::Return);
            else alifePickGoal(*s);
        }
    }
    standoff_.reset();
}

void World::standoffOffscreen() {
    Squad *a = squadMut(standoff_->a), *b = squadMut(standoff_->b);
    const bool fight = streetRng_.chance(standoffOdds());
    const SquadId weaker = squadStrength(*a) < squadStrength(*b) ? a->id : b->id;
    if (fight) {
        const SquadId ia = a->id, ib = b->id;
        standoffDone(true, 0);
        Squad *x = squadMut(ia), *y = squadMut(ib);
        if (x && y) alifeFight(*x, *y);
        return;
    }
    standoffDone(false, weaker);
}

std::optional<StandoffView> World::standoff() const {
    if (!standoff_) return std::nullopt;
    const Squad *a = squad(standoff_->a), *b = squad(standoff_->b);
    if (!a || !b || !a->online || !b->online) return std::nullopt;
    StandoffView v{ standoff_->id, a->id, b->id, {}, {}, { (standoff_->pa.x + standoff_->pb.x) / 2, (standoff_->pa.y + standoff_->pb.y) / 2, (standoff_->pa.z + standoff_->pb.z) / 2 } };
    if (const Outfit* o = outfit(a->outfit)) v.aName = o->name;
    if (const Outfit* o = outfit(b->outfit)) v.bName = o->name;
    return v;
}

bool World::underTruce(SquadId id) const {
    const auto it = truces_.find(id);
    return it != truces_.end() && it->second > now_;
}

StandoffStep World::standoffTick(const StandoffNow& n) {
    StandoffStep out;
    if (!standoff()) return out;
    Standoff& s = *standoff_;
    const Squad &a = *squad(s.a), &b = *squad(s.b);
    if (n.fighting) {  // someone lost patience, or the player drew first
        out.kind = StandoffStep::Kind::Fight;
        standoffDone(true, 0);
        return out;
    }
    if (n.metres > kPlays || n.seconds < s.next || s.waits) {
        if (s.waits && (n.seconds > s.next + 40 || n.metres > kPlays)) s.waits = false;  // he never answered
        return out;
    }
    s.next = n.seconds + kBetween;
    const auto say = [&](bool first, const std::string& key, const std::string& gesture) {
        out.kind = StandoffStep::Kind::Say;
        out.first = first;
        out.line = standoffLine(key, first ? a : b, first ? b : a);
        out.gesture = gesture;
    };
    if (s.step >= 2 && !s.asked && n.metres <= kAsks) {
        s.asked = s.waits = true;
        say(true, "standoff.you", "point");
        out.kind = StandoffStep::Kind::Ask;
        const auto v = standoff();
        out.ask.id = s.id;
        out.ask.text = std::format("{} and {} are about to come to blows, and both are looking at you.", v->aName, v->bName);
        out.ask.buttons = { std::format("Stand with {}.", v->aName), std::format("Stand with {}.", v->bName), "Go home, all of you.", "Keep out of it." };
        return out;
    }
    if (s.step < 5) {
        static constexpr const char* kKeys[]{ "standoff.open", "standoff.answer", "standoff.insult", "standoff.insult", "standoff.last" };
        say(s.step % 2 == 0, kKeys[s.step], s.step % 2 == 0 ? "point" : "restless");
        ++s.step;
        return out;
    }
    // Enough said.
    const float sa = squadStrength(a) * static_cast<float>(std::max(1, n.aMen)), sb = squadStrength(b) * static_cast<float>(std::max(1, n.bMen));
    if (streetRng_.chance(standoffOdds())) {
        out.kind = StandoffStep::Kind::Fight;
        out.first = sa >= sb;
        out.line = standoffLine("standoff.fight", out.first ? a : b, out.first ? b : a);
        standoffDone(true, 0);
        return out;
    }
    out.first = sa < sb;
    out.kind = StandoffStep::Kind::Leaves;
    out.line = standoffLine("standoff.back", out.first ? a : b, out.first ? b : a);
    standoffDone(false, out.first ? s.a : s.b);
    return out;
}

StandoffStep World::standoffAnswer(int choice) {
    StandoffStep out;
    if (!standoff()) return out;
    Standoff& s = *standoff_;
    s.waits = false;
    const Squad &a = *squad(s.a), &b = *squad(s.b);
    Outfit *x = outfit(a.outfit), *y = outfit(b.outfit);
    if (choice == 0 || choice == 1) {
        Outfit *with = choice == 0 ? x : y, *against = choice == 0 ? y : x;
        if (with) with->playerHeat = std::max(0.0f, with->playerHeat - 12);
        if (against) against->playerHeat = std::min(100.0f, against->playerHeat + 12);
        out.with = choice == 0 ? s.a : s.b;
        // Three against two is enough for some.
        const Squad &w = choice == 0 ? a : b, &l = choice == 0 ? b : a;
        const float odds = squadStrength(w) + 1.5f, theirs = squadStrength(l);
        out.first = choice != 0;
        if (odds > theirs * 1.6f && streetRng_.chance(0.5f)) {
            out.kind = StandoffStep::Kind::Leaves;
            out.line = standoffLine("standoff.back", l, w);
            if (with && against) out.notice = std::format("{} think better of it. {} will remember where you stood.", against->name, with->name);
            standoffDone(false, l.id);
        } else {
            out.kind = StandoffStep::Kind::Fight;
            out.line = standoffLine("standoff.fight", l, w);
            const SquadId with = w.id;
            standoffDone(true, 0);
            truces_[with] = now_ + kTruceAfter;  // they keep their steel off him
        }
        return out;
    }
    if (choice == 2) {
        // By his name, and by how he looks: a hero or a terror is listened to.
        const std::string hold = data_.alife.graphs[a.world].holdOf(a.at);
        const float weight = 0.25f + std::min(0.4f, renown(hold) * 0.006f) + (alignmentOn() ? std::min(0.25f, std::abs(believedIn(hold)) * 0.0004f) : 0.0f);
        if (streetRng_.chance(weight)) {
            out.kind = StandoffStep::Kind::Leaves;
            out.both = true;
            out.first = true;
            out.line = standoffLine("standoff.heed", a, b);
            out.notice = "They look at you, and at each other, and go.";
            standoffDone(false, 0);
            return out;
        }
        out.kind = StandoffStep::Kind::Say;
        out.first = false;
        out.line = standoffLine("standoff.scorn", b, a);
        s.step = 5;
        return out;
    }
    s.step = std::max(s.step, 4);
    return out;
}

}  // namespace gb
