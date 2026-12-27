// Lives of their own (docs/DESIGN.md): how each of the townsfolk spends his days (steady work, odd jobs for others, or
// none; the tavern, the temple or home of an evening), and what comes of it: pay, work found and lost, friends and
// enemies. How he lives comes from hashes of the world's seed, as in world_townsfolk.cpp: nothing here draws on the
// world's Rng.
#include "gb/calendar.h"
#include "gb/world.h"

#include <algorithm>
#include <format>
#include <set>

namespace gb {
namespace {

std::uint64_t mix(std::uint64_t x) {
    x ^= x >> 30;
    x *= 0xbf58476d1ce4e5b9ULL;
    x ^= x >> 27;
    x *= 0x94d049bb133111ebULL;
    return x ^ (x >> 31);
}
bool chance(std::uint64_t h, int percent) { return static_cast<int>(mix(h) % 100) < percent; }
int range(std::uint64_t h, int lo, int hi) { return lo + static_cast<int>(mix(h) % static_cast<std::uint64_t>(hi - lo + 1)); }
bool hasTag(const TownSpot& s, std::string_view tag) { return std::ranges::find(s.tags, tag) != s.tags.end(); }

constexpr int kDiary = 6, kHiredAfter = 10;
constexpr int kLastOrders = 23;
constexpr float kFriendly = 50, kHostile = -50;  // closeness at which it is a bond

int spotWith(const TownDef& t, std::string_view tag, std::uint64_t h, bool notInn = false) {
    std::vector<int> fit;
    for (int i = 0; i < static_cast<int>(t.spots.size()); ++i)
        if (hasTag(t.spots[static_cast<std::size_t>(i)], tag) && !(notInn && hasTag(t.spots[static_cast<std::size_t>(i)], "inn"))) fit.push_back(i);
    return fit.empty() ? -1 : fit[mix(h) % fit.size()];
}

const Bond* spouseBond(const Person& p) {
    for (const auto& b : p.bonds)
        if (b.kind == BondKind::Spouse) return &b;
    return nullptr;
}

const char* his(const Person& p) { return p.female ? "her" : "his"; }
bool violent(const Person& p) { return p.temper == Temper::Hothead || p.traits.violence > 0.3f; }

}  // namespace

std::string_view toString(Doing d) {
    static constexpr std::string_view n[]{ "home", "work", "break", "tavern", "temple", "stroll", "hang", "ask_work", "errand", "paid", "meet", "travel", "fight", "report", "market", "collect", "mourn" };
    return d < Doing::Count ? n[static_cast<int>(d)] : "?";
}

void World::befell(Person& p, const std::string& text) {
    auto& d = p.townlife.diary;
    d.emplace_back(now_, text);
    if (d.size() > kDiary) d.erase(d.begin());
}

// ---- how he lives ----------------------------------------------------------------------------------------------------

Life World::lifeOf(const Person& p, const TownDef& t) const {
    Life l;
    const TradeDef* tr = data_.townsfolk.trade(p.trade);
    const std::uint64_t h = mix(seed_ ^ mix(0x11feULL + p.id));
    const bool works = tr && tr->home && tr->from != tr->to;
    if (!tr || !tr->home) l.work = Livelihood::Road;
    else if (works) l.work = Livelihood::Job;
    // The out of work take what they can get, but for the proud and a few who won't be bothered; beggars and gentry don't.
    else if (p.trade == "out of work" && p.temper != Temper::Proud && !chance(h ^ 1, 20)) l.work = Livelihood::OddJobs;
    else l.work = Livelihood::Idle;
    l.inn = spotWith(t, "inn", h ^ 2);
    l.temple = spotWith(t, "temple", h ^ 3, true);
    if (works) {
        for (const auto& tag : tr->tags) {
            l.workSpot = spotWith(t, tag, h ^ 4, !tr->indoors);
            if (l.workSpot >= 0 && !chance(h ^ mix(static_cast<std::uint64_t>(tag.size()) + 5), 25)) break;  // mostly where his trade is at home
        }
        if (l.workSpot < 0) l.workSpot = tr->tags.empty() ? 0 : std::max(0, spotWith(t, tr->tags.front(), h ^ 4));  // a village: all of it is at the inn's door
        l.from = tr->from;
        l.to = tr->to;
    }
    static constexpr std::string_view kHaunts[]{ "market", "square", "gate", "docks" };
    l.haunt = -1;
    for (std::uint64_t i = 0; i < 4 && l.haunt < 0; ++i) l.haunt = spotWith(t, tr && !works && !tr->tags.empty() && i == 0 ? std::string_view(tr->tags.front()) : kHaunts[(h + i) % 4], h ^ 6, true);
    if (l.haunt < 0) l.haunt = static_cast<int>(h % t.spots.size());
    // After work: by what he is like.
    if (p.hasQuirk(QDrunk) || p.hasQuirk(QGambler)) l.evening = Evening::Tavern;
    else if (spouseBond(p) || p.hasQuirk(QFamily)) l.evening = Evening::Home;
    else if (p.traits.piety > 0.4f && l.temple >= 0) l.evening = Evening::Temple;
    else {
        const int r = static_cast<int>(mix(h ^ 7) % 100) + (p.traits.warmth > 0.2f ? -15 : p.traits.warmth < -0.2f ? 15 : 0);
        l.evening = r < 45 ? Evening::Tavern : r < 70 ? Evening::Stroll : Evening::Home;
    }
    // Some are like clockwork, some you never know about.
    l.whim = 0.08f + 0.25f * static_cast<float>(mix(h ^ 8) % 100) / 100.0f;
    if (p.temper == Temper::Drifter || p.temper == Temper::Hothead || p.mad) l.whim += 0.3f;
    if (p.hasQuirk(QDrunk)) l.whim += 0.1f;
    if (p.temper == Temper::Loyal || p.temper == Temper::Cold) l.whim *= 0.5f;
    return l;
}

// Nobody stands at his work all day: after `stay` hours there (data/townsfolk.json) he is off for one, at the inn or about
// town, and back again. Each at his own hours, so a street is never emptied or filled all at once.
bool World::awayFromWork(const Person& p, int hour) const {
    const TradeDef* tr = data_.townsfolk.trade(p.trade);
    if (tr && tr->indoors) return false;  // cooks and serving girls stay inside with theirs
    const int turn = data_.townsfolk.stay + 1;
    return (hour + static_cast<int>(mix(seed_ ^ mix(0xa3a7ULL + p.id)) % static_cast<std::uint64_t>(turn))) % turn == 0;
}

// Who does what for whom today: each of those who live by odd jobs asks at a workplace or two, and most get something.
std::vector<TownErrand> World::errandsOn(const TownDef& t, std::int64_t day) const {
    std::vector<TownErrand> out;
    const auto& kinds = data_.townsfolk.errands;
    if (kinds.empty() || t.spots.size() < 2) return out;
    std::vector<std::pair<const Person*, Life>> takers, givers;
    for (PersonId id : townsfolkOf(t.town)) {
        const Person& p = people_.at(id);
        const Life l = lifeOf(p, t);
        if (l.work == Livelihood::OddJobs) takers.emplace_back(&p, l);
        else if (l.work == Livelihood::Job && l.workSpot >= 0) givers.emplace_back(&p, l);
    }
    if (givers.empty()) return out;
    for (const auto& [p, l] : takers) {
        const std::uint64_t h = mix(seed_ ^ mix(0xe44aULL + p->id) ^ mix(static_cast<std::uint64_t>(day)));
        if (chance(h ^ 1, static_cast<int>(15 + 40 * l.whim))) continue;  // not today
        int hour = range(h ^ 2, 8, 10);
        const int jobs = chance(h ^ 3, 40) ? 2 : 1;
        for (int i = 0; i < jobs && hour < 16; ++i) {
            const std::uint64_t k = mix(h ^ (0x40ULL + static_cast<std::uint64_t>(i)));
            const auto& [g, gl] = givers[k % givers.size()];
            if (hour < gl.from || hour + 2 >= gl.to || howClose(p->id, g->id) <= kHostile) {  // he starts late, or won't have him
                hour += 2;
                continue;
            }
            for (int wait = 0; wait < 3 && hour + 3 < gl.to && (awayFromWork(*g, hour) || awayFromWork(*g, hour + 2)); ++wait) ++hour;  // when he is there, to ask and to pay
            TownErrand e;
            e.taker = p->id;
            e.giver = g->id;
            e.what = kinds[mix(k ^ 5) % kinds.size()];
            e.at = gl.workSpot;
            e.to = static_cast<int>(mix(k ^ 6) % t.spots.size());
            if (e.to == e.at) e.to = (e.to + 1) % static_cast<int>(t.spots.size());
            e.hour = hour;
            e.pay = range(k ^ 7, 4, 15);
            e.cheated = chance(k ^ 8, g->temper == Temper::Greedy ? 22 : g->hasQuirk(QHonest) ? 0 : 5);
            out.push_back(std::move(e));
            hour += 4;
        }
    }
    return out;
}

// A person's stops on one day (hours of the day, in order). Wanderers, pilgrims and beggars go where the day takes them.
// The one of the same town he is closest to, of those who are his friends.
PersonId World::closestFriend(const Person& p) const {
    PersonId best = kNoPerson;
    float most = kFriendly;
    for (const auto& b : p.bonds) {
        if (b.kind != BondKind::Friend) continue;
        const Person* q = person(b.other);
        if (!q || !q->active() || q->outfit != kNoOutfit || q->townlife.town != p.townlife.town) continue;
        if (const float c = howClose(p.id, q->id); c >= most) {
            most = c;
            best = q->id;
        }
    }
    return best;
}

std::vector<World::TownStop> World::stopsFor(const Person& p, const TownDef& t, std::int64_t day) const {
    std::vector<TownStop> out;
    if (hidingFrom(p.id)) return out;  // world_collect.cpp: he is out in the wilds
    const TradeDef* trade = data_.townsfolk.trade(p.trade);
    const Life l = lifeOf(p, t);
    const std::uint64_t h = mix(seed_ ^ mix(0x5709ULL + p.id) ^ mix(static_cast<std::uint64_t>(day)));
    const int n = static_cast<int>(t.spots.size());
    const bool odd = chance(h ^ 0x0ddULL, static_cast<int>(100 * l.whim));  // today he does as he pleases
    int hour = 0;
    const auto stop = [&](int spot, int from, int to, Doing d, PersonId with = kNoPerson) {
        from = std::max(from, hour);
        if (spot < 0 || spot >= n || to <= from) return;
        out.push_back({ spot, from, to, d, with });
        hour = to;
    };
    const auto anywhere = [&](std::uint64_t k) { return static_cast<int>(mix(h ^ k) % static_cast<std::uint64_t>(n)); };

    if (l.work == Livelihood::Road) {
        const Doing d = p.trade == "beggar" ? Doing::Hang : Doing::Travel;
        const int stops = range(h ^ 1, 2, 4);
        int at = range(h ^ 2, 7, 10);
        for (int i = 0; i < stops && at < 20; ++i) {
            const int len = range(h ^ (0x100ULL + static_cast<std::uint64_t>(i)), 1, 3);
            int spot = -1;
            if (trade && !trade->tags.empty() && !chance(h ^ (0x200ULL + static_cast<std::uint64_t>(i)), 33))
                spot = spotWith(t, trade->tags[static_cast<std::size_t>(i) % trade->tags.size()], h ^ static_cast<std::uint64_t>(i));
            if (spot < 0) spot = anywhere(0x300ULL + static_cast<std::uint64_t>(i));
            if (!out.empty() && out.back().spot == spot) spot = (spot + 1) % n;
            stop(spot, at, at + len, d);
            at += len;
        }
    } else if (l.work == Livelihood::Job && h % 7 != 0 && !(odd && chance(h ^ 3, 25))) {  // one day in seven is his own; some skip more
        const int from = l.from + (odd ? range(h ^ 4, 0, 2) : 0), to = l.to - (odd ? range(h ^ 5, 0, 2) : 0);
        const int noon = std::max(from + 3, (from + to) / 2);
        const bool out_ = chance(h ^ 6, odd ? 80 : 60) && to - from >= 6;  // a bite somewhere, or he eats at his work
        if (out_) {
            stop(l.workSpot, from, noon, Doing::Work);
            const int where = l.inn >= 0 && l.inn != l.workSpot && chance(h ^ 7, 55) ? l.inn : l.haunt;
            stop(where, noon, noon + 1, Doing::Break);
            stop(l.workSpot, noon + 1, to, Doing::Work);
        } else {
            stop(l.workSpot, from, to, Doing::Work);
        }
    } else {
        // His own time: up late, his haunt, a look at the market, and back.
        bool busy = false;
        if (l.work == Livelihood::OddJobs)
            for (const auto& e : errandsOn(t, day)) {
                if (e.taker != p.id) continue;
                if (!busy) stop(l.haunt, 7, e.hour, Doing::Hang);
                busy = true;
                if (hour < e.hour) stop(l.haunt, hour, e.hour, Doing::Hang);
                stop(e.at, e.hour, e.hour + 1, Doing::AskWork, e.giver);
                stop(e.to, e.hour + 1, e.hour + 2, Doing::Errand, e.giver);
                stop(e.at, e.hour + 2, e.hour + 3, Doing::Paid, e.giver);
            }
        const bool day_off = l.work == Livelihood::Job;
        const int up = busy ? hour : range(h ^ 8, 8, 11);
        const int mid = std::min(18, up + range(h ^ 9, 1, 3));
        stop(l.haunt, up, mid, day_off ? Doing::Stroll : Doing::Hang);
        if (mid < 16) {
            const int other = odd ? anywhere(10) : day_off && l.temple >= 0 && chance(h ^ 11, 40) ? l.temple : anywhere(12);
            const int till = mid + range(h ^ 13, 1, 3);
            stop(other, mid, till, other == l.temple ? Doing::Temple : Doing::Stroll);
            if (!day_off || odd) stop(l.haunt, till, 17, Doing::Hang);
        }
    }

    // The evening.
    if (l.work != Livelihood::Road) {
        const int free = std::max(hour, l.work == Livelihood::Job ? std::min(l.to, 20) : 17);
        PersonId with = closestFriend(p);  // whom he spends the evening with: his closest friend, if he is that friend's too
        int meet = -1;
        if (const Person* q = person(with); q && closestFriend(*q) != p.id) with = kNoPerson;
        if (const Person* q = person(with); q && q->active() && q->townlife.town == p.townlife.town && q->outfit == kNoOutfit) {
            const std::uint64_t both = mix(seed_ ^ mix(std::min(p.id, q->id)) ^ mix(0x3e3eULL + std::max(p.id, q->id)) ^ mix(static_cast<std::uint64_t>(day)));
            if (chance(both, 45)) meet = static_cast<int>(mix(both ^ 1) % static_cast<std::uint64_t>(n));
        }
        if (meet >= 0) {
            stop(meet, std::max(free, 18), 20, Doing::Meet, with);
        } else {
            Evening e = l.evening;
            if (odd) e = static_cast<Evening>(mix(h ^ 14) % static_cast<std::uint64_t>(Evening::Count));
            const int coin = p.townlife.coin;
            if (e == Evening::Tavern && coin >= 0 && coin < 3 && !p.hasQuirk(QDrunk)) e = Evening::Stroll;  // nothing left to drink with
            if (e == Evening::Temple && l.temple < 0) e = Evening::Home;
            if (e == Evening::Tavern && l.inn >= 0 && free < kLastOrders - 1) {
                int inn = l.inn;
                if (odd) inn = std::max(0, spotWith(t, "inn", h ^ 15));
                stop(inn, free + (chance(h ^ 16, 40) ? 1 : 0), std::min(kLastOrders, free + range(h ^ 17, 2, p.hasQuirk(QDrunk) ? 6 : 4)), Doing::Tavern);
            } else if (e == Evening::Temple && free < 20) {
                stop(l.temple, free, free + 1 + (free < 19 ? 1 : 0), Doing::Temple);
            } else if (e == Evening::Stroll && free < 20) {
                stop(odd ? anywhere(18) : l.haunt, free, std::min(21, free + 2), Doing::Stroll);
            }
        }
    }
    if (trade && trade->night && hour <= 21 && chance(h ^ 19, 30)) {
        const int at = std::max(0, spotWith(t, chance(h ^ 20, 50) ? "inn" : "market", h ^ 21));
        stop(at, 21 + static_cast<int>(mix(h ^ 22) % 2), 24, Doing::Travel);
    }
    // Nobody stands about one place for long: after an hour or two (data/townsfolk.json "stay") on to the inn or another
    // part of town, and a working man back again after it. What he has with another (an errand, a friend, his evening's
    // drink) keeps its hours.
    if (n > 1) {
        const int stay = data_.townsfolk.stay;
        std::vector<TownStop> moving;
        const auto on = [&](int spot, int from, int to, Doing d, PersonId with) {
            if (!moving.empty() && moving.back().to == from && moving.back().spot == spot && moving.back().doing == d) moving.back().to = to;
            else moving.push_back({ spot, from, to, d, with });
        };
        const auto elsewhere = [&](int from, int to, int not_) {  // into the inn, or about town
            const std::uint64_t k = mix(h ^ (0x90a1ULL + static_cast<std::uint64_t>(from)));
            if (l.inn >= 0 && l.inn != not_ && chance(k ^ 1, 35)) return on(l.inn, from, to, Doing::Break, kNoPerson);
            int spot = static_cast<int>(mix(k ^ 2) % static_cast<std::uint64_t>(n));
            if (spot == not_) spot = (spot + 1) % n;
            on(spot, from, to, Doing::Stroll, kNoPerson);
        };
        for (const auto& s : out) {
            if (s.doing == Doing::Work && !(trade && trade->indoors)) {
                for (int t0 = s.from; t0 < s.to; ++t0)
                    if (awayFromWork(p, t0)) elsewhere(t0, t0 + 1, s.spot);
                    else on(s.spot, t0, t0 + 1, s.doing, s.with);
            } else if (s.doing == Doing::Hang || s.doing == Doing::Stroll || s.doing == Doing::Travel) {
                int t0 = s.from;
                for (int leg = 0; t0 < s.to; ++leg) {
                    const int until = std::min(s.to, t0 + range(h ^ (0x57a7ULL + static_cast<std::uint64_t>(t0)), 1, stay));
                    const int last = moving.empty() ? -1 : moving.back().spot;
                    if (leg % 2 == 0 && last != s.spot) on(s.spot, t0, until, s.doing, s.with);
                    else elsewhere(t0, until, last);
                    t0 = until;
                }
            } else {
                on(s.spot, s.from, s.to, s.doing, s.with);
            }
        }
        out = std::move(moving);
    }
    // A market day or a festival draws him to the stalls; and where people were murdered nobody stays out after dark
    // (world_street.cpp).
    if (streetOn()) {
        const TownStreet noon = townStreet(t.town, day * kHoursPerDay + 13), dusk = townStreet(t.town, day * kHoursPerDay + 18);
        if (noon.crowd) {
            const auto fairAt = [&](int from) {  // not all at the same stall
                const std::uint64_t k = mix(h ^ (0xfa12ULL + static_cast<std::uint64_t>(from)));
                if (noon.solemn && !noon.market) return std::max(0, spotWith(t, "temple", k));
                const int m = spotWith(t, "market", k);
                return std::max(0, m >= 0 ? m : spotWith(t, "square", k));
            };
            const bool feast = !noon.festival.empty();
            for (auto& s : out)
                if (s.from >= 9 && s.to <= 19 && (s.doing == Doing::Hang || s.doing == Doing::Stroll || s.doing == Doing::Travel || s.doing == Doing::Break || (feast && s.doing == Doing::Work)) &&
                    chance(h ^ (0x3a7ULL + static_cast<std::uint64_t>(s.from)), feast ? 80 : 60)) {
                    s.spot = fairAt(s.from);
                    s.doing = noon.solemn && !noon.market ? Doing::Temple : Doing::Market;
                }
        }
        if (dusk.fear >= 0.3f && !p.hasQuirk(QDrunk) && !violent(p) && chance(h ^ 0xfea2ULL, static_cast<int>(dusk.fear * 120))) {
            std::erase_if(out, [](const TownStop& s) { return s.from >= 18; });
            for (auto& s : out) s.to = std::min(s.to, 19);
        }
    }
    // What he can't put off: a fight he was called to, a word with the guard, someone at the door for his money, a friend's
    // rites. The rest of his day makes room.
    const auto instead = [&](int spot, int at, Doing d, PersonId with) {
        std::vector<TownStop> cut;
        for (const auto& s : out) {
            if (s.from < at) cut.push_back({ s.spot, s.from, std::min(s.to, at), s.doing, s.with });
            if (s.to > at + 1) cut.push_back({ s.spot, std::max(s.from, at + 1), s.to, s.doing, s.with });
        }
        cut.push_back({ spot, at, at + 1, d, with });
        std::ranges::sort(cut, {}, &TownStop::from);
        out = std::move(cut);
    };
    for (const auto& a : affairs_) {
        if (a.town != t.town) continue;
        if (a.stage == AffairStage::Fight && a.due / kHoursPerDay == day && (a.doer == p.id || a.victim == p.id))
            instead(a.spot, static_cast<int>(a.due % kHoursPerDay), Doing::Fight, a.doer == p.id ? a.victim : a.doer);
        else if (a.stage == AffairStage::Reported && a.victim == p.id && (a.due - 1) / kHoursPerDay == day)
            instead(std::max(0, spotWith(t, "keep", 1) >= 0 ? spotWith(t, "keep", 1) : spotWith(t, "gate", 1)), static_cast<int>((a.due - 1) % kHoursPerDay), Doing::Report, a.doer);
    }
    if (streetOn()) {
        for (const auto& d : debts_)
            if (d.town == t.town && d.stage == DebtStage::Collecting && d.due / kHoursPerDay == day && (d.debtor == p.id || d.collector == p.id))
                instead(std::min(d.spot, n - 1), static_cast<int>(d.due % kHoursPerDay), Doing::Collect, d.debtor == p.id ? d.collector : d.debtor);
        for (const auto& b : p.bonds) {
            const Person* q = person(b.other);
            if (b.kind == BondKind::Rival || !q || q->alive || q->deathHour < 0 || q->deathHour / kHoursPerDay + 2 != day || q->lastSeenHold != t.hold) continue;
            instead(std::max(0, spotWith(t, "temple", 1)), 12, Doing::Mourn, q->id);
            break;
        }
    }
    return out;
}

std::optional<World::TownStop> World::stopNow(const Person& p) const {
    if (!townsfolkOn() || !p.townlife.resident() || p.outfit != kNoOutfit || !p.active()) return std::nullopt;
    const TownDef* t = data_.townsfolk.town(p.townlife.town);
    if (!t) return std::nullopt;
    const int hour = static_cast<int>(now_ % kHoursPerDay);
    for (const auto& s : stopsFor(p, *t, now_ / kHoursPerDay))
        if (hour >= s.from && hour < s.to) return s;
    return std::nullopt;
}

// ---- whom he keeps with ----------------------------------------------------------------------------------------------

float World::howClose(PersonId a, PersonId b) const {
    if (const auto it = closeness_.find(std::minmax(a, b)); it != closeness_.end()) return it->second;
    const Person* p = person(a);
    if (!p) return 0;
    for (const auto& bond : p->bonds)
        if (bond.other == b) return bond.kind == BondKind::Rival ? -60.0f : bond.kind == BondKind::Friend ? 60.0f : bond.kind == BondKind::Spouse || bond.kind == BondKind::Sworn ? 85.0f : 65.0f;
    return 0;
}

// Two of the world's people get on, or don't. What grows far enough becomes a bond: friends mourn and avenge each other
// (world_sim.cpp kinHearOfDeath, once it is known who did it), rivals are glad. Bonds made here can also end here.
void World::growClose(Person& a, Person& b, float delta, const std::string& where) {
    if (a.id == b.id || delta == 0) return;
    const auto key = std::minmax(a.id, b.id);
    const float before = howClose(a.id, b.id);
    const float after = std::clamp(before + delta, -100.0f, 100.0f);
    closeness_[key] = after;
    const auto bond = [](const Person& p, PersonId o) -> const Bond* {
        for (const auto& x : p.bonds)
            if (x.other == o) return &x;
        return nullptr;
    };
    const auto drop = [&](BondKind k) {
        std::erase_if(a.bonds, [&](const Bond& x) { return x.kind == k && x.other == b.id; });
        std::erase_if(b.bonds, [&](const Bond& x) { return x.kind == k && x.other == a.id; });
    };
    const auto both = [&](const std::string& aSays, const std::string& bSays) {
        for (auto [p, text] : { std::pair{ &a, &aSays }, { &b, &bSays } }) befell(*p, *text);
    };
    const std::string at = where.empty() ? std::string{} : " at " + where;
    const Bond* has = bond(a, b.id);
    if (!has && after >= kFriendly && before < kFriendly) {
        a.bonds.push_back({ BondKind::Friend, b.id });
        b.bonds.push_back({ BondKind::Friend, a.id });
        both(std::format("Made a friend of {}.", b.displayName()), std::format("Made a friend of {}.", a.displayName()));
    } else if (!has && after <= kHostile && before > kHostile) {
        a.bonds.push_back({ BondKind::Rival, b.id });
        b.bonds.push_back({ BondKind::Rival, a.id });
        both(std::format("Came to blows with {}{}.", b.displayName(), at), std::format("Came to blows with {}{}.", a.displayName(), at));
    } else if (has && has->kind == BondKind::Friend && after < 15 && before >= 15) {
        drop(BondKind::Friend);
        both(std::format("Fell out with {}.", b.displayName()), std::format("Fell out with {}.", a.displayName()));
    } else if (has && has->kind == BondKind::Rival && after > -15 && before <= -15) {
        drop(BondKind::Rival);
        both(std::format("Made it up with {}.", b.displayName()), std::format("Made it up with {}.", a.displayName()));
    }
}

// How well two natures sit together: about -1..1.
float World::getAlong(const Person& a, const Person& b) const {
    float v = 0.35f + 0.5f * (a.traits.warmth + b.traits.warmth) * 0.5f;
    v -= 0.25f * std::abs(a.traits.piety - b.traits.piety);
    if (a.temper == b.temper) v += a.temper == Temper::Hothead || a.temper == Temper::Proud ? -0.5f : 0.15f;
    if ((a.temper == Temper::Hothead) != (b.temper == Temper::Hothead)) v -= 0.15f;
    if (a.temper == Temper::Greedy || b.temper == Temper::Greedy) v -= 0.1f;
    if ((a.quirks & b.quirks) & (QDrunk | QGambler)) v += 0.2f;
    const std::uint64_t h = mix(seed_ ^ mix(std::min(a.id, b.id)) ^ mix(0xc4e3ULL + std::max(a.id, b.id)));  // and some just do, or don't
    v += static_cast<float>(h % 200) / 100.0f - 1.0f;
    return std::clamp(v, -1.0f, 1.0f);
}

// ---- a day of it -----------------------------------------------------------------------------------------------------

void World::livesDaily() {
    if (!townsfolkOn() || historyMode_) return;
    const std::int64_t day = now_ / kHoursPerDay - 1;  // the day that is over
    const int year = dateOf(now_).year;
    cellsDaily();
    for (const auto& t : data_.townsfolk.towns) {
        const auto ids = townsfolkOf(t.town);
        if (ids.empty()) continue;
        std::map<PersonId, std::vector<TownStop>> days;
        for (PersonId id : ids) {
            Person& p = people_.at(id);
            Townlife& life = p.townlife;
            if (life.coin < 0) life.coin = p.trade == "gentry" ? range(mix(seed_ ^ id), 200, 900) : p.trade == "beggar" ? range(mix(seed_ ^ id), 0, 4) : range(mix(seed_ ^ id), 5, 60);
            days[id] = stopsFor(p, t, day);
        }
        // Pay, for steady work and for odd jobs; and those who won't pay.
        for (const auto& e : errandsOn(t, day)) {
            Person &p = people_.at(e.taker), &g = people_.at(e.giver);
            ++p.townlife.odd;
            if (e.cheated) {
                befell(p, std::format("{} had {} {}, and never paid.", g.displayName(), p.female ? "her" : "him", e.what));
                growClose(p, g, -30, t.spots[static_cast<std::size_t>(e.at)].name);
            } else {
                p.townlife.coin += e.pay;
                g.townlife.coin = std::max(0, g.townlife.coin - e.pay);
                befell(p, std::format("Was paid {} septims by {} to {}.", e.pay, g.displayName(), e.what));
                growClose(p, g, 4, {});
            }
        }
        for (PersonId id : ids) {
            Person& p = people_.at(id);
            Townlife& life = p.townlife;
            const std::uint64_t h = mix(seed_ ^ mix(0x9a1dULL + id) ^ mix(static_cast<std::uint64_t>(day)));
            if (std::ranges::any_of(days[id], [](const TownStop& s) { return s.doing == Doing::Work; })) life.coin += range(h ^ 1, 5, 9);  // a day's pay
            for (const auto& s : days[id]) {
                if (s.doing == Doing::Tavern) life.coin = std::max(0, life.coin - range(h ^ 2, 2, p.hasQuirk(QDrunk) ? 9 : 5));
            }
            const Livelihood by = lifeOf(p, t).work;
            if (p.trade == "gentry") life.coin += range(h ^ 7, 4, 10);  // rents
            else if (by == Livelihood::Road || by == Livelihood::Idle) life.coin += range(h ^ 7, 1, 6);  // alms, a relative's purse, something sold
            else if (by == Livelihood::OddJobs) life.coin += range(h ^ 7, 0, 2);
            life.coin = std::max(0, life.coin - 3);  // bread and a bed
            if (life.coin > 5000) life.coin = 5000;
            // Work lost, and work found.
            const TradeDef* tr = data_.townsfolk.trade(p.trade);
            const Life l = lifeOf(p, t);
            if (l.work == Livelihood::Job && !life.wanders && mix(h ^ 3) % 1000 < (p.hasQuirk(QDrunk) ? 6u : p.temper == Temper::Hothead ? 4u : 1u)) {
                befell(p, std::format("Lost {} work as a {}.", his(p), p.trade));
                p.story.push_back({ year, std::format("Lost {} work in {}.", his(p), t.town), now_ });
                p.trade = "out of work";
                life.odd = 0;
            } else if (l.work == Livelihood::OddJobs && life.odd >= kHiredAfter && chance(h ^ 4, 12)) {
                if (const TradeDef* got = pickTrade(t, p.female, mix(h ^ 5)); got && got->home && got->from != got->to && got->key != "gentry") {
                    p.trade = got->key;
                    life.odd = 0;
                    life.look = got->outfits.empty() ? 0 : static_cast<std::uint8_t>(mix(h ^ 6) % got->outfits.size());
                    befell(p, std::format("Found steady work as a {}.", p.trade));
                    p.story.push_back({ year, std::format("Found steady work in {} as a {}.", t.town, p.trade), now_ });
                }
            }
            (void)tr;
        }
        // Whom they spent it with: those in the same place at the same hours.
        for (std::size_t i = 0; i < ids.size(); ++i)
            for (std::size_t j = i + 1; j < ids.size(); ++j) {
                Person &a = people_.at(ids[i]), &b = people_.at(ids[j]);
                int hours = 0;
                std::string where;
                for (const auto& x : days[a.id])
                    for (const auto& y : days[b.id])
                        if (const int same = std::min(x.to, y.to) - std::max(x.from, y.from); x.spot == y.spot && same > 0) {
                            hours += (x.doing == Doing::Tavern && y.doing == Doing::Tavern) || x.doing == Doing::Meet ? same * 2 : same;
                            where = t.spots[static_cast<std::size_t>(x.spot)].name;
                        }
                const std::uint64_t h = mix(seed_ ^ mix(0xb03dULL + a.id) ^ mix(b.id) ^ mix(static_cast<std::uint64_t>(day)));
                if (hours <= 0 || !chance(h, 25)) continue;  // most evenings are only evenings
                const float day_ = (static_cast<float>(mix(h ^ 1) % 100) / 100.0f - 0.45f) * 6.0f;
                growClose(a, b, getAlong(a, b) * (3.0f + static_cast<float>(std::min(hours, 6))) + day_, where);
            }
        feudsDaily(t, ids);
    }
    // What is not kept up fades; the dead are let go.
    for (auto it = closeness_.begin(); it != closeness_.end();) {
        const Person *a = person(it->first.first), *b = person(it->first.second);
        const bool gone = !a || !b || !a->alive || !b->alive;
        const bool bonded = !gone && std::ranges::any_of(a->bonds, [&](const Bond& x) { return x.other == b->id; });
        if (!bonded) it->second *= 0.985f;
        else if (it->second < 0 && std::ranges::any_of(a->bonds, [&](const Bond& x) { return x.other == b->id && x.kind == BondKind::Rival; }))
            growClose(people_.at(it->first.first), people_.at(it->first.second), -0.018f * it->second, {});  // a quarrel nobody feeds is forgotten in a season
        if (gone || (!bonded && std::abs(it->second) < 1.0f)) it = closeness_.erase(it);
        else ++it;
    }
}

// ---- in words --------------------------------------------------------------------------------------------------------

std::vector<std::string> World::lifeWords(const Person& p) const {
    std::vector<std::string> out;
    const TownDef* t = p.townlife.resident() && p.outfit == kNoOutfit ? data_.townsfolk.town(p.townlife.town) : nullptr;
    if (!t || !p.alive) return out;
    const Life l = lifeOf(p, *t);
    const std::string He = p.female ? "She" : "He";
    const auto spot = [&](int i) { return t->spots[static_cast<std::size_t>(std::clamp(i, 0, static_cast<int>(t->spots.size()) - 1))].name; };
    const auto clock = [](int h) { return h == 12 ? std::string("noon") : h == 24 ? std::string("midnight") : h < 12 ? std::format("{} in the morning", h) : std::format("{} in the {}", h - 12, h < 18 ? "afternoon" : "evening"); };
    switch (l.work) {
    case Livelihood::Job: out.push_back(std::format("Works as a {} by {}, from {} to {}.", p.trade, spot(l.workSpot), clock(l.from), clock(l.to))); break;
    case Livelihood::OddJobs: out.push_back(std::format("Has no steady work. Asks around for odd jobs, and otherwise hangs about {}.", spot(l.haunt))); break;
    case Livelihood::Idle:
        out.push_back(p.trade == "gentry" ? std::format("Has no need to work. Is mostly seen about {}.", spot(l.haunt))
                      : p.trade == "beggar" ? std::format("Begs by {}.", spot(l.haunt)) : std::format("Has no work and isn't looking for any. Hangs about {}.", spot(l.haunt)));
        break;
    default: out.push_back(std::format("Goes from town to town; in {} for now.", t->town)); break;
    }
    if (l.work != Livelihood::Road) {
        const std::string mostly = l.whim > 0.45f ? "you never quite know" : l.whim > 0.2f ? "most days" : "without fail";
        switch (l.evening) {
        case Evening::Tavern: out.push_back(l.inn >= 0 ? std::format("Of an evening {} drinks at {}, {}.", p.female ? "she" : "he", spot(l.inn), mostly) : std::string("Drinks at home of an evening.")); break;
        case Evening::Temple: out.push_back(std::format("Of an evening {} prays at {}, {}.", p.female ? "she" : "he", spot(l.temple), mostly)); break;
        case Evening::Stroll: out.push_back(std::format("Of an evening {} walks about {}, {}.", p.female ? "she" : "he", spot(l.haunt), mostly)); break;
        default: out.push_back(std::format("Goes straight home of an evening, {}.", mostly)); break;
        }
    }
    if (const Person* q = person(closestFriend(p))) out.push_back(std::format("{} closest friend is {}.", p.female ? "Her" : "His", q->displayName()));
    if (p.townlife.coin >= 0)
        out.push_back(p.townlife.coin < 5 ? "Hasn't a septim to spare." : p.townlife.coin < 60 ? "Gets by." : p.townlife.coin < 300 ? "Has a little put by." : "Is comfortably off.");
    if (const auto s = stopNow(p)) {
        const Person* w = person(s->with);
        const std::string who = w ? w->displayName() : std::string("someone"), at = spot(s->spot);
        std::string now;
        switch (s->doing) {
        case Doing::Work: now = "at work by " + at; break;
        case Doing::Break: now = "having a bite by " + at; break;
        case Doing::Tavern: now = "drinking at " + at; break;
        case Doing::Temple: now = "at " + at; break;
        case Doing::AskWork: now = std::format("asking {} for work by {}", who, at); break;
        case Doing::Errand: now = std::format("on an errand for {}, to {}", who, at); break;
        case Doing::Paid: now = std::format("by {}, to be paid by {}", at, who); break;
        case Doing::Meet: now = std::format("with {} by {}", who, at); break;
        case Doing::Fight: now = std::format("meeting {} by {} to settle it", who, at); break;
        case Doing::Report: now = std::format("telling the guard about {}", who); break;
        case Doing::Hang: now = "hanging about by " + at; break;
        default: now = "about by " + at; break;
        }
        out.push_back("Just now: " + now + ".");
    } else if (l.work != Livelihood::Road) {
        out.push_back("Just now: at home.");
    }
    return out;
}

}  // namespace gb
