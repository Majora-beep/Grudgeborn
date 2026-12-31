// The life of the street (gb/street.h, data/street.json, docs/DESIGN.md "What happens around you"). Two halves: what goes
// on in a town from day to day (its fears and good days, market and festivals, loans, copycats, the poor the player was
// kind to), on dice of its own made from the world's seed, the town and the day; and what people do about it in front of
// the player (streetAct, asked by mindsTick), on dice that belong to the moment and are not saved.
#include "gb/calendar.h"
#include "gb/world.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <format>
#include <fstream>

namespace gb {

using nlohmann::json;

namespace {

constexpr float kUnits = 70.0f;                       // the game's units in a metre
constexpr float kSeen = 30.0f, kBodyNear = 25.0f;     // metres
constexpr float kFearFades = 60.0f, kCheerFades = 30.0f;  // hours to a third
constexpr std::size_t kShocksKept = 60, kDebtsKept = 60, kCopiesMax = 3, kKindMax = 40;
constexpr int kOnlookers = 4;                         // this many come to look at one body
constexpr double kGap = 5, kMoodGap = 45;             // real seconds
constexpr const char* kMead = "Skyrim.esm:034C5D";

const char* him(const Person& p) { return p.female ? "her" : "him"; }
const char* his(const Person& p) { return p.female ? "her" : "his"; }
const char* he(const Person& p) { return p.female ? "she" : "he"; }
bool violent(const Person& p) { return p.temper == Temper::Hothead || p.traits.violence > 0.3f; }
std::string cap(std::string s) {
    if (!s.empty()) s[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(s[0])));
    return s;
}

std::uint64_t mix(std::uint64_t x) {
    x ^= x >> 30;
    x *= 0xbf58476d1ce4e5b9ULL;
    x ^= x >> 27;
    x *= 0x94d049bb133111ebULL;
    return x ^ (x >> 31);
}

Rng streetRng(std::uint64_t seed, const std::string& town, std::int64_t day) {
    std::uint64_t h = 0xcbf29ce484222325ULL;
    for (const char c : town) h = (h ^ static_cast<unsigned char>(c)) * 0x100000001b3ULL;
    return Rng(mix(seed ^ h ^ (static_cast<std::uint64_t>(day) * 0x9E3779B97F4A7C15ULL)), h ^ 0x73747265ULL);
}

int spotWith(const TownDef& t, std::initializer_list<std::string_view> tags) {
    for (const auto tag : tags)
        for (std::size_t i = 0; i < t.spots.size(); ++i)
            if (std::ranges::find(t.spots[i].tags, tag) != t.spots[i].tags.end()) return static_cast<int>(i);
    return 0;
}

float apart(const MindSeen& a, float x, float y) { return std::hypot(a.x - x, a.y - y) / kUnits; }

}  // namespace

StreetData loadStreetData(const std::filesystem::path& folder) {
    StreetData d;
    const auto file = folder / "street.json";
    std::ifstream in(file, std::ios::binary);
    if (!in) return d;
    json j;
    try {
        j = json::parse(in, nullptr, true, /*ignore_comments*/ true);
    } catch (const std::exception& e) {
        throw std::runtime_error(file.string() + ": " + e.what());
    }
    for (const auto& h : j.at("holidays")) {
        Holiday x{ h.at("name"), h.at("month"), h.at("day"), h.value("what", ""), h.value("solemn", false), h.value("towns", std::vector<std::string>{}) };
        if (x.month < 0 || x.month > 11 || x.day < 1 || x.day > 31) throw std::runtime_error("street.json: " + x.name + " falls on no day of the year");
        d.holidays.push_back(std::move(x));
    }
    d.marketDay = j.value("marketDay", std::map<std::string, int>{});
    d.looks = j.value("looks", std::map<std::string, std::vector<std::string>>{});
    d.stalls = j.value("stalls", std::map<std::string, std::vector<std::string>>{});
    d.wares = j.value("wares", std::vector<std::string>{});
    d.onlookers = j.value("onlookers", std::vector<std::string>{});
    d.loaded = true;
    return d;
}

// ---- the mood of a town ----------------------------------------------------------------------------------------------

const Holiday* World::holidayOn(std::int64_t hour, const std::string& town) const {
    const Date d = dateOf(hour);
    for (const auto& h : data_.street.holidays)
        if (h.month == d.month && h.day == d.day && (h.towns.empty() || std::ranges::find(h.towns, town) != h.towns.end())) return &h;
    return nullptr;
}

void World::townShock(const std::string& town, const std::string& what, float weight) {
    if (!streetOn() || town.empty() || !data_.townsfolk.town(town)) return;
    for (auto& s : shocks_)
        if (s.town == town && s.what == what && now_ - s.at < kHoursPerDay) return;  // told twice
    shocks_.push_back({ town, what, now_, weight });
    if (shocks_.size() > kShocksKept) shocks_.erase(shocks_.begin());
}

TownStreet World::townStreet(const std::string& town, std::int64_t hour) const {
    TownStreet t;
    const TownDef* def = data_.townsfolk.town(town);
    if (!streetOn() || !def) return t;
    float worst = 0;
    if (settings_.street.moods)
        for (const auto& s : shocks_) {
            if (s.town != town || s.at > hour) continue;
            const float w = s.weight * std::exp(-static_cast<float>(hour - s.at) / (s.weight > 0 ? kFearFades : kCheerFades));
            (w > 0 ? t.fear : t.cheer) += std::abs(w);
            if (w > worst) worst = w, t.why = s.what;
        }
    if (settings_.street.markets) {
        const int h = static_cast<int>(hour % kHoursPerDay);
        if (const Holiday* f = holidayOn(hour, town); f && h >= 8 && t.fear < 0.8f) {
            t.festival = f->name;
            t.festivalWhat = f->what;
            t.solemn = f->solemn;
            t.cheer += 0.6f;
        }
        const auto m = data_.street.marketDay.find(town);
        if (m != data_.street.marketDay.end() && dateOf(hour).weekday == m->second && h >= 8 && h < 18 && t.fear < 0.6f) {
            t.market = true;
            t.cheer += 0.2f;
        }
        t.crowd = t.market || (!t.festival.empty() && h < 23);
        if (settings_.street.stalls && h >= 8 && h < 19) t.stalls = t.market ? (def->city ? 3 : 1) : !t.festival.empty() && !t.solemn ? (def->city ? 2 : 1) : 0;
    }
    t.fear = std::min(1.0f, t.fear);
    t.cheer = std::min(1.0f, t.cheer);
    if (t.fear >= 0.25f) t.watch = std::clamp(static_cast<int>(std::lround(t.fear * (def->city ? 4.0f : 2.0f))), 1, def->city ? 4 : 2);
    return t;
}

// ---- debts -----------------------------------------------------------------------------------------------------------

void World::lend(Person& lender, Person& debtor, int gold, std::int64_t due) {
    lender.townlife.coin = std::max(0, lender.townlife.coin - gold);
    debtor.townlife.coin = std::max(0, debtor.townlife.coin) + gold;
    TownDebt d;
    d.id = nextDebt_++;
    d.town = lender.townlife.town;
    d.lender = lender.id;
    d.debtor = debtor.id;
    d.gold = gold;
    d.made = now_;
    d.due = due;
    debts_.push_back(std::move(d));
    if (debts_.size() > kDebtsKept) debts_.erase(debts_.begin());
}

void World::debtsDaily(const TownDef& t, const std::vector<PersonId>& ids, Rng& r) {
    if (!settings_.street.debts) return;
    // What falls due.
    for (auto& d : debts_) {
        if (d.town != t.town || d.stage != DebtStage::Running) continue;
        Person *l = person(d.lender), *b = person(d.debtor);
        if (!l || !b || !l->active() || !b->active() || l->outfit != kNoOutfit || b->outfit != kNoOutfit || l->townlife.town != t.town || b->townlife.town != t.town) {
            d.stage = DebtStage::Over;
            continue;
        }
        if (now_ < d.due) continue;
        if (b->townlife.coin >= d.gold + 2 && !(b->hasQuirk(QGambler) && r.chance(0.4f))) {
            b->townlife.coin -= d.gold;
            l->townlife.coin += d.gold;
            befell(*b, std::format("Paid {} back the {} septims {} owed.", l->displayName(), d.gold, he(*b)));
            growClose(*l, *b, 6, {});
            d.stage = DebtStage::Over;
            continue;
        }
        if (howClose(l->id, b->id) > 45 && r.chance(0.7f)) {  // a friend waits
            befell(*b, std::format("Could not pay {}, who will wait.", l->displayName()));
            d.due = now_ + r.range(3, 6) * std::int64_t{ kHoursPerDay };
            continue;
        }
        // He comes himself, or sends someone with fists.
        d.collector = l->id;
        if (l->temper == Temper::Coward || l->trade == "gentry" || !violent(*l)) {
            std::vector<PersonId> arms;
            for (PersonId id : ids) {
                const Person& p = people_.at(id);
                if (id != l->id && id != b->id && p.active() && violent(p) && p.age(dateOf(now_).year) >= 18 && howClose(id, b->id) < 30) arms.push_back(id);
            }
            if (!arms.empty()) d.collector = r.pick(arms);
        }
        d.stage = DebtStage::Collecting;
        d.played = false;
        d.due = (now_ / kHoursPerDay) * kHoursPerDay + r.range(10, 18);
        if (d.due <= now_ + 1) d.due += kHoursPerDay;
        d.spot = r.range(0, static_cast<int>(t.spots.size()) - 1);
        befell(*b, std::format("Owes {} {} septims, and has not got them.", l->displayName(), d.gold));
    }
    // Someone who has plenty lends to someone who has not.
    if (ids.size() < 3 || !r.chance(t.city ? 0.14f : 0.05f)) return;
    std::vector<PersonId> rich, poor;
    for (PersonId id : ids) {
        const Person& p = people_.at(id);
        if (!p.active() || p.townlife.wanders || std::ranges::any_of(debts_, [&](const TownDebt& d) { return d.stage != DebtStage::Over && (d.debtor == id || d.lender == id); })) continue;
        if (p.townlife.coin >= 60) rich.push_back(id);
        else if (p.townlife.coin >= 0 && p.townlife.coin < 15) poor.push_back(id);
    }
    if (rich.empty() || poor.empty()) return;
    Person &l = people_.at(r.pick(rich)), &b = people_.at(r.pick(poor));
    if (howClose(l.id, b.id) < -20) return;
    const int n = std::min(l.townlife.coin / 2, r.range(15, b.hasQuirk(QGambler) ? 70 : 45));
    lend(l, b, n, now_ + r.range(5, 14) * std::int64_t{ kHoursPerDay });
    befell(b, std::format("Borrowed {} septims from {}.", n, l.displayName()));
    befell(l, std::format("Lent {} {} septims.", b.displayName(), n));
}

// Nobody came between them.
void World::settleDebt(TownDebt& d, Rng& r) {
    d.stage = DebtStage::Over;
    Person *l = person(d.lender), *b = person(d.debtor), *c = person(d.collector);
    if (!l || !b || !b->active()) return;
    if (!c || !c->active()) c = l;
    const std::string bn = b->displayName(), cn = c->displayName();
    if (b->townlife.coin >= d.gold) {  // he had it after all
        b->townlife.coin -= d.gold;
        l->townlife.coin += d.gold;
        befell(*b, std::format("Paid what {} owed, when {} came to the door.", he(*b), cn));
        return;
    }
    // What is still owed, they come back for; until he has nothing left to lose and is gone one morning.
    const auto again = [&](int left) {
        if (left < 5) return;
        if (d.calls >= 2) {
            TownDebt runs = d;
            runs.id = nextDebt_++;
            runs.gold = left;
            runs.collector = kNoPerson;
            runs.made = now_;
            runs.calls = d.calls + 1;
            runs.hired = false;
            if (goHiding(runs, r)) {
                befell(*b, std::format("Slipped out of town at night, owing {} septims, and camps in the wilds.", left));
                townSays(d.town, std::format("{} is gone, and {} is asking everybody where to. There was money owed. They say there's a camp out in the wilds.", bn, cn));
                debts_.push_back(std::move(runs));
                return;
            }
        }
        if (d.calls >= 2 && data_.townsfolk.towns.size() > 1) {
            b->townlife.wanders = true;
            b->townlife.movesAt = now_ + kHoursPerDay;
            befell(*b, std::format("Slipped out of town owing {} septims.", left));
            townSays(d.town, std::format("{} is gone, and {} is asking everybody where to. There was money owed.", bn, cn));
            return;
        }
        TownDebt rest = d;
        rest.id = nextDebt_++;
        rest.gold = left;
        rest.stage = DebtStage::Running;
        rest.collector = kNoPerson;
        rest.played = false;
        rest.calls = d.calls + 1;
        rest.made = now_;
        rest.due = now_ + r.range(3, 7) * std::int64_t{ kHoursPerDay };
        debts_.push_back(std::move(rest));  // (d is gone from here on)
    };
    const int has = std::max(0, b->townlife.coin);
    b->townlife.coin = 0;
    l->townlife.coin = std::max(0, l->townlife.coin) + has;
    if (violent(*c) && r.chance(0.65f)) {
        befell(*b, std::format("Was beaten by {} over {} septims.", cn, d.gold));
        befell(*c, std::format("Taught {} to pay what {} owes.", bn, he(*b)));
        b->stress = std::min(1.0f, b->stress + 0.2f);
        growClose(*b, *c, -45, {});
        if (c != l) growClose(*b, *l, -25, {});
        townSays(d.town, std::format("{} took a beating over {} septims. {} did it.", bn, d.gold, cn));
        again(d.gold - has);
    } else if (r.chance(0.5f)) {
        befell(*b, std::format("Gave {} everything {} had, and still owes.", cn, he(*b)));
        growClose(*b, *c, -15, {});
        again(d.gold - has);
    } else {
        befell(*b, std::format("Was let off by {}, this once.", cn));
        growClose(*b, *c, 5, {});
    }
}

void World::debtsHourly() {
    if (!streetOn() || !townsfolkOn()) return;
    for (std::size_t i = 0; i < debts_.size(); ++i) {
        const TownDebt& d = debts_[i];
        if (d.stage != DebtStage::Collecting || now_ < d.due + (d.played ? 2 : 1)) continue;
        Rng r = streetRng(seed_ ^ d.id, d.town, d.due);
        settleDebt(debts_[i], r);
    }
}

// ---- whom they look up to ---------------------------------------------------------------------------------------------

std::string World::copyLook(PersonId id) const {
    for (const auto& c : copies_)
        if (c.who == id) return c.look;
    return {};
}

std::optional<PersonId> World::idolOf(PersonId id) const {
    for (const auto& c : copies_)
        if (c.who == id) return c.idol;
    return std::nullopt;
}

void World::copiesDaily(const TownDef& t, const std::vector<PersonId>& ids, Rng& r) {
    if (!settings_.street.copycats) return;
    const int year = dateOf(now_).year;
    const auto lookOf = [&](const std::string& key) -> std::string {
        const auto it = data_.street.looks.find(key);
        return it == data_.street.looks.end() || it->second.empty() ? std::string{} : r.pick(it->second);
    };
    // How it goes for those who do.
    for (std::size_t i = 0; i < copies_.size();) {
        const Copy c = copies_[i];
        Person* p = person(c.who);
        const Person* idol = person(c.idol);
        const bool theirs = c.idol != kNoPerson;
        if (!p || !p->active() || p->outfit != kNoOutfit || (theirs && (!idol || !idol->active()))) {
            copies_.erase(copies_.begin() + static_cast<std::ptrdiff_t>(i));
            continue;
        }
        if (p->townlife.town != t.town || now_ - c.since < 12 * kHoursPerDay || !r.chance(0.07f)) {
            ++i;
            continue;
        }
        copies_.erase(copies_.begin() + static_cast<std::ptrdiff_t>(i));
        const std::string n = p->displayName();
        if (theirs && idol->outfit != kNoOutfit && r.chance(0.45f) && !remnantFull(outfits_[idol->outfit])) {
            const Outfit* o = outfit(idol->outfit);
            befell(*p, std::format("Left {} to ride with {}.", t.town, idol->displayName()));
            p->story.push_back({ year, std::format("Ran off from {} to join {}.", t.town, idol->displayName()), now_ });
            townSays(t.town, std::format("{} has run off to join {}. Dressed like {} for weeks, the young fool.", n, idol->displayName(), him(*idol)));
            log(EventKind::Joined, std::format("{} of {} ran off to join {}.", n, t.town, idol->displayName()), { p->id, idol->id }, o ? o->id : kNoOutfit, kNoOutfit, t.hold);
            p->outfit = idol->outfit;
            p->tier = Tier::Soldier;
            p->townlife = Townlife{};
            p->gameRef = 0;
        } else if (r.chance(0.5f)) {
            p->stress = std::min(1.0f, p->stress + 0.2f);
            befell(*p, theirs ? std::format("Picked a fight to be like {}, and lost it.", idol->displayName()) : "Went out to be a hero, and was carried home.");
            townSays(t.town, theirs ? std::format("{} went looking for trouble, to be like {}, and found it.", n, idol->displayName())
                                    : std::format("{} went out hunting bandits, like you know who. Came back on somebody's shoulders.", n));
        } else if (!theirs && r.chance(0.5f) && data_.townsfolk.towns.size() > 1) {
            p->townlife.wanders = true;
            p->townlife.movesAt = now_ + 2 * kHoursPerDay;
            befell(*p, std::format("Packed a bag, and means to see the world."));
            p->story.push_back({ year, std::format("Left {} to live as you do.", t.town), now_ });
            townSays(t.town, std::format("{} is leaving. Wants to see the world, like some people we know.", n));
        } else {
            befell(*p, "Put the old clothes back on.");
        }
    }
    // A new one.
    if (copies_.size() >= kCopiesMax || !r.chance(t.city ? 0.05f : 0.02f) || std::ranges::any_of(copies_, [&](const Copy& c) { const Person* p = person(c.who); return p && p->townlife.town == t.town; })) return;
    std::vector<PersonId> young;
    for (PersonId id : ids) {
        const Person& p = people_.at(id);
        if (p.active() && !p.townlife.wanders && p.age(year) >= 16 && p.age(year) <= 26 && p.trade != "gentry" && p.temper != Temper::Cold) young.push_back(id);
    }
    if (young.empty()) return;
    Person& p = people_.at(r.pick(young));
    Copy c{ .who = p.id, .since = now_ };
    const float yours = renown(t.hold) + p.regard - p.grudge + (alignmentOn() ? believedIn(t.hold) * 0.04f : 0.0f);
    const Person* them = nullptr;  // the best known of the player's enemies
    for (PersonId id : sortedIds(people_)) {
        const Person& q = people_.at(id);
        if (q.nemesis && q.active() && q.outfit != kNoOutfit && !q.lore && (!them || q.might > them->might)) them = &q;
    }
    const bool wild = p.temper == Temper::Hothead || p.traits.violence > 0.3f || p.temper == Temper::Greedy;
    if (them && (yours < 15 || (wild && r.chance(0.5f)))) {
        c.idol = them->id;
        c.idolName = them->displayName();
        c.look = lookOf("dark");
        befell(p, std::format("Can't stop talking of {}.", c.idolName));
    } else if (yours >= 15) {
        c.look = lookOf(dress_.empty() ? "light" : dress_);
        befell(p, "Has started dressing like you.");
    } else {
        return;
    }
    if (c.look.empty()) return;
    p.gameRef = 0;  // he changes his clothes at home: the game dresses him afresh
    copies_.push_back(std::move(c));
}

// ---- kindness ---------------------------------------------------------------------------------------------------------

void World::helpedPoor(const Mind& m, Saw what) {
    if (!streetOn() || !settings_.street.kindness) return;
    if (what != Saw::Coin && what != Saw::Gift && what != Saw::Drink && what != Saw::Healed && what != Saw::Rescue) return;
    const Person* p = person(m.person);
    const bool poor = p ? p->trade == "beggar" || p->trade == "out of work" || (p->townlife.resident() && p->townlife.coin >= 0 && p->townlife.coin < 10) : m.work == "begs";
    if (!poor && what != Saw::Rescue) return;
    for (const auto& k : kindness_)
        if ((p && k.person == p->id) || (!p && k.mind == m.id)) return;
    kindness_.push_back({ p ? p->id : kNoPerson, m.id, now_, 0 });
    if (kindness_.size() > kKindMax) kindness_.erase(kindness_.begin());
}

void World::kindnessDaily() {
    streetRng_ = streetRng(seed_, "street", now_ / kHoursPerDay);  // each playthrough and each day its own dice (streetFromJson too: not the same ones every session)
    Rng r = streetRng(seed_, "kindness", now_ / kHoursPerDay);
    std::erase_if(kindness_, [&](const Kindness& k) {
        const Person* p = person(k.person);
        return (k.person != kNoPerson ? !p || !p->active() : !minds_.contains(k.mind)) || now_ - k.at > 90 * kHoursPerDay;
    });
    for (auto& k : kindness_) {
        if (k.stage != 0 || now_ - k.at < 2 * kHoursPerDay || !r.chance(0.2f)) continue;
        k.stage = 1;
        Person* p = person(k.person);
        if (!p || p->outfit != kNoOutfit || !p->townlife.resident() || (p->trade != "beggar" && p->trade != "out of work")) continue;
        const TownDef* t = data_.townsfolk.town(p->townlife.town);
        const TradeDef* got = t ? pickTrade(*t, p->female, mix(seed_ ^ p->id ^ static_cast<std::uint64_t>(now_))) : nullptr;
        if (!got || !got->home || got->from == got->to || got->key == "gentry") continue;
        p->trade = got->key;
        p->townlife.wanders = false;
        p->townlife.odd = 0;
        p->townlife.look = got->outfits.empty() ? 0 : static_cast<std::uint8_t>(r.range(0, static_cast<int>(got->outfits.size()) - 1));
        p->gameRef = 0;
        befell(*p, std::format("Found steady work as a {}, and has you to thank for it.", p->trade));
        p->story.push_back({ dateOf(now_).year, std::format("Got back on {} feet in {}, as a {}. It began with your kindness.", his(*p), t->town, p->trade), now_ });
    }
}

// ---- a day of it ------------------------------------------------------------------------------------------------------

void World::streetDaily() {
    if (!streetOn() || !townsfolkOn()) return;
    std::erase_if(shocks_, [&](const TownShock& s) { return now_ - s.at > 20 * kHoursPerDay; });
    std::erase_if(streetDid_, [&](const auto& e) { return e.second <= now_; });
    std::erase_if(debts_, [&](const TownDebt& d) { return d.stage == DebtStage::Over && now_ - d.due > 5 * kHoursPerDay; });
    for (const auto& t : data_.townsfolk.towns) {
        const auto ids = townsfolkOf(t.town);
        Rng r = streetRng(seed_, t.town, now_ / kHoursPerDay);
        debtsDaily(t, ids, r);
        copiesDaily(t, ids, r);
        if (const Holiday* h = settings_.street.markets ? holidayOn(now_ + 12, t.town) : nullptr) townSays(t.town, std::format("It's {} today: {}.", h->name, h->what));
    }
    hidingDaily();
    kindnessDaily();
}

// ---- what they ask of him ----------------------------------------------------------------------------------------------

std::string World::streetLine(const std::string& key, const Mind& m, const std::string& who, const std::string& place) {
    if (!settings_.minds.greetings) return {};
    const MindMemory about{ .place = place, .who = who };
    return mindLine(key, m, &about);
}

std::optional<JobId> World::acceptPlea(PleaKind kind, PersonId client, PersonId target, std::uint32_t affair) {
    static constexpr const char* kTypes[]{ "", "plea_stand", "plea_find", "plea_scare", "plea_peace", "plea_collect" };
    const std::string type = kTypes[static_cast<int>(kind)];
    const JobType* t = data_.jobs.type(type);
    const Person* c = person(client);
    if (!t || !c) return std::nullopt;
    PlayerJob j;
    j.id = nextJobId_++;
    j.type = j.personal = type;
    j.client = j.giver = client;
    j.targetPerson = kind == PleaKind::FindOut ? kNoPerson : target;
    j.plea = affair;
    j.hold = !c->lastSeenHold.empty() ? c->lastSeenHold : c->homeHold;
    const float name = kind == PleaKind::Collect ? 1.0f : jobPayScale(kNoOutfit, c, *t);
    j.reward = static_cast<int>(static_cast<float>(streetRng_.range(t->payMin, std::max(t->payMin, t->payMax))) * name);
    j.payPct = static_cast<int>(std::lround(100.0f * name)) - 100;
    j.offered = now_;
    j.inPerson = true;
    const JobId id = j.id;
    playerJobs_.push_back(std::move(j));
    answerJob(id, true);
    for (auto& k : playerJobs_)
        if (k.id == id) {
            k.deadline = now_ + (kind == PleaKind::FindOut ? 6 : 4) * std::int64_t{ kHoursPerDay };
            if (kind == PleaKind::Collect) {
                k.deadline = now_ + 7 * std::int64_t{ kHoursPerDay };
                for (auto& d : debts_)
                    if (d.id == affair) {
                        if (d.stage == DebtStage::Running) d.due = k.deadline + kHoursPerDay;  // nobody else calls on him meanwhile
                        if (const TownDef* t = data_.townsfolk.town(d.town)) k.hold = t->hold;
                    }
            }
            for (const auto& a : affairs_)
                if (a.id == affair && kind == PleaKind::StandBy) k.deadline = a.due + 2;
        }
    return id;
}

// Someone who may know something, talked to while the player is asking around.
void World::pleaClue(PersonId who) {
    const Person* p = person(who);
    if (!p || !p->townlife.resident()) return;
    for (auto& j : playerJobs_) {
        if (j.state != JobState::Active || j.type != "plea_find") continue;
        if (j.stage == 1) continue;  // he knows: World::jobMet has the rest
        const auto a = std::ranges::find(affairs_, j.plea, &TownAffair::id);
        const Person* client = person(j.client);
        if (a == affairs_.end() || !client || client->townlife.town != p->townlife.town || who == j.client) continue;
        const Person* doer = person(a->doer);
        if (!doer) continue;
        auto& asked = clues_[j.id];
        if (std::ranges::find(asked, who) != asked.end()) continue;
        asked.push_back(who);
        // The doer keeps his mouth shut, and so do his friends; the rest may have seen something.
        const float knows = who == a->doer ? 0.1f : howClose(who, a->doer) > 40 ? 0.1f : howClose(who, a->doer) < -30 ? 0.7f : 0.35f;
        if (asked.size() >= 5 || streetRng_.chance(knows)) {
            j.stage = 1;
            j.targetPerson = doer->id;
            streetNotes_.push_back(who == a->doer ? std::format("{} lets something slip. It was {}. Tell {}.", p->displayName(), he(*p), client->displayName())
                                                  : std::format("{} saw it: it was {}. Tell {}.", p->displayName(), doer->displayName(), client->displayName()));
            clues_.erase(j.id);
        } else {
            streetNotes_.push_back(who == a->doer ? std::format("{} does not want to talk about it.", p->displayName()) : std::format("{} saw nothing, but others may have.", p->displayName()));
        }
        return;
    }
}

// The player did what he was asked to (completePlayerJob).
void World::pleaDone(PlayerJob& j) {
    if (!j.type.starts_with("plea_")) return;
    const auto a = std::ranges::find(affairs_, j.plea, &TownAffair::id);
    Person *c = person(j.client), *t = person(j.targetPerson);
    if (!c) return;
    c->regard = std::min(100.0f, c->regard + 15);
    Rng r = streetRng(seed_ ^ j.id, "plea", now_);
    if (j.type == "plea_collect" && t) {
        c->townlife.coin = std::max(0, c->townlife.coin) + j.purse - j.reward;
        befell(*c, std::format("Got {} septims back from {}, thanks to you.", j.purse, t->displayName()));
        townSays(c->townlife.town, std::format("{} sent someone after {}, and got the money. Best not to owe anybody just now.", c->displayName(), t->displayName()));
        j.purse = 0;
    } else if (j.type == "plea_find" && a != affairs_.end() && a->stage == AffairStage::Secret) {
        a->seen = true;
        befell(*c, std::format("Learned from you that it was {}.", t ? t->displayName() : "a neighbour"));
        answerWrong(*a, r);
    } else if (j.type == "plea_scare" && t) {
        if (a != affairs_.end()) a->stage = AffairStage::Over;
        befell(*t, std::format("Was warned off {} by you.", c->displayName()));
        befell(*c, std::format("Asked you to have a word with {}, and had no more trouble.", t->displayName()));
        t->stress = std::min(1.0f, t->stress + 0.15f);
        t->regard = std::max(-100.0f, t->regard - (t->temper == Temper::Coward ? 4.0f : 12.0f));
        if (Mind* m = mindFor(t->gameRef)) m->fear = std::min(100.0f, m->fear + (t->temper == Temper::Coward ? 45.0f : 20.0f));
        townSays(c->townlife.town, std::format("{} has gone very quiet since somebody had a word with {}.", t->displayName(), him(*t)));
    } else if (j.type == "plea_peace" && t) {
        const float warm = 0.45f + 0.3f * t->traits.warmth + 0.15f * t->traits.piety + 0.004f * t->regard - (t->temper == Temper::Proud || t->temper == Temper::Hothead ? 0.15f : 0.0f);
        if (r.chance(std::clamp(warm, 0.15f, 0.95f))) {
            growClose(*c, *t, 75, {});
            for (auto& x : affairs_)
                if (x.stage != AffairStage::Over && x.stage != AffairStage::Reported && ((x.doer == c->id && x.victim == t->id) || (x.doer == t->id && x.victim == c->id))) x.stage = AffairStage::Over;
            befell(*t, std::format("Made peace with {}. You talked {} into it.", c->displayName(), him(*t)));
            townSays(c->townlife.town, std::format("{} and {} have made it up. Who'd have thought it?", c->displayName(), t->displayName()));
            streetNotes_.push_back(std::format("{} agrees to bury the quarrel with {}.", t->displayName(), c->displayName()));
        } else {
            growClose(*c, *t, 20, {});
            befell(*t, std::format("Would not make peace with {}, but thought about it.", c->displayName()));
            streetNotes_.push_back(std::format("{} won't shake hands with {}, but will leave it alone for now.", t->displayName(), c->displayName()));
        }
    }
}

// The player came to stand by one of two who are about to fight. The other may think better of it.
bool World::standDown(std::uint32_t fight, bool playerThere) {
    for (auto& j : playerJobs_) {
        if (j.state != JobState::Active || j.type != "plea_stand" || j.plea != fight || !playerThere) continue;
        const auto a = std::ranges::find(affairs_, fight, &TownAffair::id);
        Person *c = person(j.client), *t = person(j.targetPerson);
        if (a == affairs_.end() || a->stage != AffairStage::Fight || !c || !t) return false;
        Rng r = streetRng(seed_ ^ j.id, "stand", a->due);
        const Mind* m = t->gameRef ? mindByRef(t->gameRef) : nullptr;
        const float nerve = (t->temper == Temper::Coward ? 0.9f : t->temper == Temper::Hothead || t->temper == Temper::Proud ? 0.2f : 0.45f) + (m ? m->fear * 0.005f : 0.0f);
        const bool yields = r.chance(std::min(0.95f, nerve));
        if (yields) {
            a->stage = AffairStage::Over;
            befell(*t, std::format("Backed down from {}, with you standing there.", c->displayName()));
            befell(*c, std::format("Faced {} with you at {} side, and there was no fight.", t->displayName(), his(*c)));
            t->shame += 4;
            townSays(a->town, std::format("{} took one look at who was standing with {}, and went home.", t->displayName(), c->displayName()));
            streetNotes_.push_back(std::format("{} sees you beside {}, and backs down.", t->displayName(), c->displayName()));
        }
        completePlayerJob(j);  // he was there: that is what was asked
        return yields;
    }
    return false;
}

StreetAnswer World::brawlWith(StreetAskState s, std::uint32_t ref) {
    StreetAnswer a;
    a.brawl = nextAsk_++;
    a.foes = { ref };
    brawls_[a.brawl] = std::move(s);
    return a;
}

StreetAnswer World::streetAnswer(std::uint32_t id, int choice) {
    StreetAnswer out;
    const auto it = asks_.find(id);
    if (it == asks_.end()) return out;
    const StreetAskState s = it->second;
    asks_.erase(it);
    const int does = choice >= 0 && choice < static_cast<int>(s.does.size()) ? s.does[static_cast<std::size_t>(choice)] : -1;
    Mind* m = mindFor(s.ref);
    Mind* o = s.other ? mindFor(s.other) : nullptr;
    Person *a = person(s.a), *b = person(s.b);
    out.speaker = s.ref;
    out.other = s.other;
    using K = StreetAskState::Kind;
    switch (s.kind) {
    case K::Debt: {
        const auto d = std::ranges::find(debts_, s.about, &TownDebt::id);  // a: the debtor; b: who came for it
        if (d == debts_.end() || d->stage != DebtStage::Collecting || !a || !b) return out;
        if (does == 1) {
            d->stage = DebtStage::Over;
            out.gold = -s.gold;
            if (Person* l = person(d->lender)) l->townlife.coin = std::max(0, l->townlife.coin) + s.gold;
            befell(*a, std::format("You paid {} debt of {} septims.", his(*a), s.gold));
            a->regard = std::min(100.0f, a->regard + 25);
            if (m) out.line = streetLine("debt.thanks", *m), helpedPoor(*m, Saw::Coin);
            if (o) out.reply = streetLine("debt.paid", *o);
            townSays(d->town, std::format("Somebody paid what {} owed. A stranger, just like that.", a->displayName()));
        } else if (does == 2) {
            const float nerve = o ? o->courage - o->fear * 0.008f : 0.5f;
            if (streetRng_.unit() > nerve + 0.15f) {  // he would rather not
                d->stage = DebtStage::Running;
                d->due = now_ + 4 * kHoursPerDay;
                d->played = false;
                befell(*b, std::format("Went to collect from {}, and met you instead.", a->displayName()));
                a->regard = std::min(100.0f, a->regard + 15);
                if (o) out.reply = streetLine("debt.leaves", *o), o->fear = std::min(100.0f, o->fear + 15);
                if (m) out.line = streetLine("debt.thanks", *m);
                out.runs = s.other;
            } else {
                StreetAnswer f = brawlWith(s, s.other);
                f.speaker = s.ref;
                f.other = s.other;
                if (o) f.reply = streetLine("debt.tough", *o);
                return f;
            }
        } else {  // none of his business
            Rng r = streetRng(seed_ ^ d->id, d->town, d->due);
            if (o) out.reply = streetLine("debt.beats", *o);
            a->regard = std::max(-100.0f, a->regard - 3);
            settleDebt(*d, r);
        }
        break;
    }
    case K::Plea: {
        if (!a || does != 1) {
            if (m) out.line = streetLine("plea.no", *m);
            break;
        }
        if (!acceptPlea(s.plea, s.a, s.b, s.about)) break;
        if (m) out.line = streetLine("plea.yes", *m);
        break;
    }
    case K::Owing: return owingAnswer(s, does);
    case K::Contest: {
        if (!m) break;
        if (does != 1) {
            out.line = streetLine("contest.no", *m);
            break;
        }
        const bool won = streetRng_.chance(m->quirks & QDrunk ? 0.4f : 0.55f);
        out.gold = won ? s.gold : -s.gold;
        out.line = streetLine(won ? "contest.lost" : "contest.won", *m);
        out.notice = won ? std::format("You drink {} under the table, and win {} septims.", m->displayName(), s.gold)
                         : std::format("The room goes round. {} wins, and takes your {} septims.", m->displayName(), s.gold);
        m->regard = std::min(100.0f, m->regard + (won ? 4 : 8));
        break;
    }
    case K::Fight: {
        if (!m) break;
        if (does == 1) {
            StreetAnswer f = brawlWith(s, s.ref);
            f.speaker = s.ref;
            f.line = streetLine("brawl.on", *m);
            return f;
        }
        if (does == 2) {
            out.gold = -s.gold;
            out.line = streetLine("brawl.drink", *m);
            m->regard = std::min(100.0f, m->regard + 18);
        } else {
            out.line = streetLine("brawl.walked", *m);
            if (a) befell(*a, "Called you out in the taproom, and you walked away.");
        }
        break;
    }
    case K::Thief: {
        if (!m) break;
        if (does == 1) {
            out.line = streetLine("thief.guard", *m);
            out.notice = std::format("The guard takes {} away.", m->displayName());
            out.runs = s.ref;
            m->regard = std::max(-100.0f, m->regard - 20);
            if (a) {
                a->jailed = true;
                a->townlife.cell = now_ + 3 * kHoursPerDay;
                befell(*a, "Was caught with a hand in your purse, and spent three days in the cells.");
                townSays(a->townlife.town, std::format("{} tried to rob the wrong purse. The guard has {} now.", a->displayName(), him(*a)));
            }
        } else if (does == 2) {
            out.gold = -s.gold;
            out.line = streetLine("thief.kept", *m);
            m->regard = std::min(100.0f, m->regard + 25);
            helpedPoor(*m, Saw::Coin);
            if (a) a->townlife.coin = std::max(0, a->townlife.coin) + s.gold, befell(*a, std::format("Was caught robbing you, and you let {} keep it.", him(*a)));
        } else {
            out.line = streetLine("thief.go", *m);
            out.runs = s.ref;
            m->fear = std::min(100.0f, m->fear + 10);
        }
        break;
    }
    }
    return out;
}

StreetAnswer World::brawlEnded(std::uint32_t id, bool won) {
    StreetAnswer out;
    const auto it = brawls_.find(id);
    if (it == brawls_.end()) return out;
    const StreetAskState s = it->second;
    brawls_.erase(it);
    Person *a = person(s.a), *b = person(s.b);
    if (s.kind == StreetAskState::Kind::Debt) {
        const auto d = std::ranges::find(debts_, s.about, &TownDebt::id);
        out.speaker = s.ref;
        out.other = s.other;
        Mind *m = mindFor(s.ref), *o = mindFor(s.other);
        if (d == debts_.end() || !a || !b) return out;
        if (won) {
            d->stage = DebtStage::Over;
            befell(*b, std::format("Went to collect from {}, and you knocked {} down.", a->displayName(), him(*b)));
            befell(*a, std::format("You stood between {} and {}.", him(*a), b->displayName()));
            a->regard = std::min(100.0f, a->regard + 30);
            b->regard = std::max(-100.0f, b->regard - 15);
            townSays(d->town, std::format("{} came to collect from {}, and went home with a broken nose.", b->displayName(), a->displayName()));
            if (m) out.line = streetLine("debt.thanks", *m);
        } else {
            a->regard = std::min(100.0f, a->regard + 12);  // he tried
            Rng r = streetRng(seed_ ^ d->id, d->town, d->due);
            if (o) out.reply = streetLine("brawl.won", *o);
            settleDebt(*d, r);
        }
        return out;
    }
    if (s.kind == StreetAskState::Kind::Owing) return owingBrawl(s, won);
    out.speaker = s.ref;
    if (Mind* m = mindFor(s.ref)) {
        out.line = streetLine(won ? "brawl.lost" : "brawl.won", *m);
        m->regard = std::clamp(m->regard + (won ? (m->temper == Temper::Proud ? -5.0f : 12.0f) : 10.0f), -100.0f, 100.0f);  // he has it out of his system
        if (a) {
            befell(*a, won ? "Picked a fight with you, and lost it." : "Picked a fight with you, and won it.");
            townSays(a->townlife.town, won ? std::format("{} picked a fight in the taproom with the wrong one.", a->displayName())
                                           : std::format("{} laid out that famous stranger, right there in the taproom.", a->displayName()));
        }
        out.notice = won ? std::format("{} has had enough.", m->displayName()) : std::format("{} has beaten you.", m->displayName());
    }
    return out;
}

// ---- in front of the player ---------------------------------------------------------------------------------------------

std::optional<MindAct> World::streetAct(const MindScene& scene) {
    if (!streetOn()) return std::nullopt;
    if (!scene.dress.empty()) dress_ = scene.dress;
    if (scene.seconds < streetNext_ - 600) {  // a new session's clock
        streetNext_ = 0;
        streetQueue_.clear();
        bodies_.clear();
        asks_.clear();
        brawls_.clear();
        tended_.clear();
    }
    const bool came = scene.inn && !wasInInn_;
    wasInInn_ = scene.inn;
    if (scene.combat || scene.talking) return std::nullopt;
    for (auto it = streetQueue_.begin(); it != streetQueue_.end(); ++it) {
        if (scene.seconds < it->at) continue;
        MindAct a = std::move(it->act);
        streetQueue_.erase(it);
        const bool there = std::ranges::any_of(scene.around, [&](const MindSeen& s) { return s.ref == a.ref; });
        if (!there) {
            asks_.erase(a.ask.id);
            return std::nullopt;
        }
        streetNext_ = scene.seconds + kGap;
        return a;
    }
    if (came) streetNext_ = scene.seconds + 3;  // he is let through the door first
    if (scene.seconds < streetNext_) return std::nullopt;
    std::vector<StreetNow> now;
    const auto owes = [&](std::uint32_t ref) {  // someone the player was sent after, or found hiding
        const Person* p = personByGameRefConst(ref);
        return p && std::ranges::any_of(debts_, [&](const TownDebt& d) { return d.debtor == p->id && d.stage != DebtStage::Over && (d.stage == DebtStage::Hiding || collectJob(d.id)); });
    };
    for (const auto& s : scene.around) {
        Mind* m = mindFor(s.ref);
        if (!m && s.sees && s.metres <= kSeen && (scene.inn || !scene.bodies.empty() || owes(s.ref))) m = &meetMind(s);  // everyone in the room, or at the body
        if (m && s.free) now.push_back({ m, &s });
    }
    std::optional<MindAct> a;
    using Part = std::optional<MindAct> (World::*)(const MindScene&, const std::vector<StreetNow>&);
    static constexpr Part kParts[]{ &World::atInn, &World::atBodies, &World::atOwing, &World::atWounded, &World::atDebt, &World::atHire, &World::atKindness, &World::atPlea, &World::atFair, &World::atMood };
    for (const Part part : kParts)
        if ((a = (this->*part)(scene, now))) break;
    if (!a) return a;
    streetNext_ = scene.seconds + kGap * (0.8 + 0.8 * streetRng_.unit());
    if (!settings_.minds.behaviour) a->gesture.clear();
    mindQuiet_[mindFor(a->ref) ? mindFor(a->ref)->id : 0] = scene.seconds + 60;
    return a;
}

// The dead: whoever is by comes to look, his friends weep, the greedy go through his pockets, the guard has him carried off.
std::optional<MindAct> World::atBodies(const MindScene& scene, const std::vector<StreetNow>& now) {
    if (!settings_.street.aftermath || !settings_.minds.behaviour || scene.bodies.empty()) return std::nullopt;
    if (bodies_.size() > 60) bodies_.clear();
    for (const auto& b : scene.bodies) {
        if (b.metres > kSeen) continue;
        BodyLog& log = bodies_[b.ref];
        if (log.seen == 0) log.seen = scene.seconds;
        const double age = scene.seconds - log.seen;
        if (age < 4) continue;
        struct Way { float w; const StreetNow* n; int what; };  // 0 looks, 1 mourns, 2 prays, 3 robs, 4 carries off, 5 dares not
        std::vector<Way> ways;
        const bool law = std::ranges::any_of(now, [&](const StreetNow& n) { return n.m->guard && apart(*n.s, b.x, b.y) < 18; });
        for (const auto& n : now) {
            const Mind& m = *n.m;
            const float d = apart(*n.s, b.x, b.y);
            if (d > kBodyNear || n.s->sitting || (m.fear >= 60 && !m.guard)) continue;
            const float tie = mindTie(m, b.ref, b.base);
            if (m.guard) {
                if (n.s->movable && scene.settled && b.mayGo && (age > 40 || log.visits >= 2)) ways.push_back({ 40, &n, 4 });
                else if (n.s->movable && !log.been.contains(m.id)) ways.push_back({ 10, &n, 0 });
                continue;
            }
            if (log.been.contains(m.id)) continue;
            if (tie >= 30 && (n.s->movable || d < 9)) ways.push_back({ 50, &n, 1 });
            else if (m.child) ways.push_back({ 8, &n, 5 });
            else if (!n.s->movable) continue;
            else if (m.work == "serves in a temple" || (m.traits.piety > 0.5f && !b.villain)) ways.push_back({ 12, &n, 2 });
            else if (!log.robbed && b.coin > 0 && !law && m.moral < 0.3f && (m.temper == Temper::Greedy || m.needs.coin > 0.6f || m.work == "begs") && age > 15) ways.push_back({ 14, &n, 3 });
            else if (m.courage < 0.3f && !b.villain) ways.push_back({ 5, &n, 5 });
            else if (log.visits < kOnlookers) ways.push_back({ 6.0f + 4.0f / (1.0f + d), &n, 0 });
        }
        if (ways.empty()) continue;
        std::vector<float> w;
        for (const auto& x : ways) w.push_back(x.w * x.w);
        const Way& x = ways[streetRng_.weighted(w)];
        Mind& m = *x.n->m;
        log.been.insert(m.id);
        MindAct a{ .ref = m.ref, .other = b.ref, .kind = MindActKind::Attend, .who = m.displayName(), .atPlayer = false };
        const std::string who = b.name.empty() ? "someone" : b.name;
        switch (x.what) {
        case 1:
            a.line = streetLine("after.mourn", m, who);
            a.gesture = streetRng_.chance(0.6f) ? "mourn" : "cower";
            a.seconds = 14;
            m.stress = std::min(1.0f, m.stress + 0.2f);
            if (!x.n->s->movable) a.kind = MindActKind::Speak;
            break;
        case 2:
            a.line = streetLine("after.pray", m, who);
            a.gesture = "pray";
            a.seconds = 10;
            break;
        case 3:
            a.kind = MindActKind::Rob;
            a.line = streetLine("after.rob", m, who);
            a.gesture = "search";
            a.seconds = 6;
            log.robbed = true;
            if (Person* p = person(m.person)) p->townlife.coin = std::max(0, p->townlife.coin) + b.coin, befell(*p, "Went through a dead one's pockets.");
            break;
        case 4:
            a.kind = MindActKind::Carry;
            a.line = streetLine("after.carry", m, who);
            a.gesture = "kneel";
            a.seconds = 7;
            break;
        case 5:
            a.kind = m.child && x.n->s->metres < 25 ? MindActKind::Hurry : MindActKind::Speak;
            a.other = 0;
            a.line = streetLine("after.afraid", m, who);
            a.gesture = "nervous";
            m.stress = std::min(1.0f, m.stress + 0.1f);
            break;
        default:
            ++log.visits;
            a.line = streetLine(m.guard ? "after.look.guard" : b.villain ? "after.villain" : "after.look", m, who);
            a.gesture = streetRng_.chance(0.5f) ? "kneel" : m.courage > 0.5f ? "point" : "nervous";
            a.seconds = 7;
            break;
        }
        return a;
    }
    return std::nullopt;
}

// The hurt: whoever is warm, holy or fond of them sees to it. The player too.
std::optional<MindAct> World::atWounded(const MindScene& scene, const std::vector<StreetNow>& now) {
    if (!settings_.street.aftermath || !settings_.minds.behaviour) return std::nullopt;
    const auto healer = [&](const Mind& m) { return m.work == "serves in a temple" || m.work == "is an apothecary"; };
    const auto fresh = [&](std::uint32_t ref) { return !tended_.contains(ref) || scene.seconds - tended_[ref] > 240; };
    if (scene.health < 0.35f && fresh(0)) {
        const StreetNow* best = nullptr;
        for (const auto& n : now)
            if (n.s->movable && n.s->sees && !n.m->child && n.s->metres < 20 && (mindOpinion(*n.m) >= 12 || (healer(*n.m) && mindOpinion(*n.m) > -10)) && (!best || mindOpinion(*n.m) > mindOpinion(*best->m))) best = &n;
        if (best) {
            tended_[0] = scene.seconds;
            MindAct a{ .ref = best->m->ref, .kind = MindActKind::Tend, .who = best->m->displayName(), .line = streetLine("after.tend.you", *best->m), .gesture = "give" };
            a.seconds = 5;
            return a;
        }
    }
    if (tended_.size() > 40) tended_.clear();
    for (const auto& h : scene.around) {
        if (h.health > 0.55f || h.metres > 22 || !fresh(h.ref)) continue;
        const Mind* hm = mindFor(h.ref);
        if (std::ranges::none_of(now, [&](const StreetNow& n) { return n.s->ref == h.ref; })) continue;  // he is fighting still, or can't be reached
        const StreetNow* best = nullptr;
        float most = 0.15f;
        for (const auto& n : now) {
            if (n.s->ref == h.ref || !n.s->movable || n.m->child || apart(*n.s, h.x, h.y) > 22) continue;
            const float v = (healer(*n.m) ? 1.0f : 0.0f) + n.m->traits.warmth + 0.4f * n.m->moral + mindTie(*n.m, h.ref, h.base) * 0.01f;
            if (v > most) most = v, best = &n;
        }
        if (!best) continue;
        tended_[h.ref] = scene.seconds;
        MindAct a{ .ref = best->m->ref, .other = h.ref, .kind = MindActKind::Tend, .who = best->m->displayName(), .line = streetLine("after.tend", *best->m), .gesture = "kneel" };
        a.atPlayer = false;
        a.seconds = 7;
        if (hm) {
            a.otherWho = hm->displayName();
            a.reply = streetLine("after.tend.reply", *hm);
        }
        if (Person *p = person(best->m->person), *q = hm ? person(hm->person) : nullptr; p && q) {
            growClose(*p, *q, 12, {});
            befell(*p, std::format("Bandaged {} after a fight.", q->displayName()));
        }
        return a;
    }
    return std::nullopt;
}

// He walks into a taproom, and they have heard of him.
std::optional<MindAct> World::atInn(const MindScene& scene, const std::vector<StreetNow>& now) {
    if (!settings_.street.inns || !scene.inn || scene.beast || scene.faceHidden) return std::nullopt;
    auto& again = streetDid_["inn:" + scene.place];
    if (again > now_ || now.size() < 3) return std::nullopt;
    again = now_ + 10;
    const std::string hold = !scene.around.empty() ? scene.around.front().hold : std::string{};
    float likes = 0, fear = 0;
    const StreetNow *friendly = nullptr, *hostile = nullptr;
    for (const auto& n : now) {
        const float o = mindOpinion(*n.m);
        likes += o;
        fear += n.m->fear;
        if (n.m->child) continue;
        if (n.s->movable && (!friendly || o > mindOpinion(*friendly->m))) friendly = &n;
        if (n.s->movable && !n.m->guard && n.m->courage > 0.5f && (!hostile || o < mindOpinion(*hostile->m))) hostile = &n;
    }
    likes = likes / static_cast<float>(now.size()) + std::min(20.0f, renown(hold) * 0.4f) + (alignmentOn() ? believedIn(hold) * 0.05f : 0.0f);
    fear /= static_cast<float>(now.size());
    const auto calledOut = [&](const StreetNow& n) {
        StreetAskState s{ .kind = StreetAskState::Kind::Fight, .ref = n.m->ref, .a = n.m->person, .gold = 5 };
        MindAct a{ .ref = n.m->ref, .kind = MindActKind::Approach, .who = n.m->displayName(), .line = streetLine("inn.fight", *n.m), .gesture = "point" };
        a.ask.text = std::format("{} wants to fight you. Fists, nothing else.", n.m->displayName());
        a.ask.buttons.push_back("Come on, then.");
        s.does.push_back(1);
        if (scene.gold >= s.gold) a.ask.buttons.push_back(std::format("Sit down, I'll buy you a drink. ({} septims)", s.gold)), s.does.push_back(2);
        a.ask.buttons.push_back("Turn your back.");
        s.does.push_back(0);
        a.ask.id = newAsk(std::move(s));
        return a;
    };
    if (likes <= -18 || fear >= 25) {  // the talk stops
        const auto it = std::ranges::min_element(now, {}, [&](const StreetNow& n) { return n.m->child ? 1e9f : n.s->metres; });
        MindAct a{ .ref = it->m->ref, .kind = MindActKind::Room, .who = it->m->displayName(), .line = streetLine("inn.hush", *it->m) };
        for (const auto& n : now) a.also.push_back(n.m->ref);
        if (hostile && mindOpinion(*hostile->m) < 5 && streetRng_.chance(0.45f)) streetQueue_.push_back({ scene.seconds + 11, calledOut(*hostile) });
        return a;
    }
    if (likes >= 12 && friendly) {
        if (streetRng_.chance(0.6f)) {
            MindAct a{ .ref = friendly->m->ref, .kind = MindActKind::Approach, .who = friendly->m->displayName(), .line = streetLine("inn.drink", *friendly->m), .gesture = "give" };
            a.item = kMead;
            a.itemName = "a bottle of mead";
            friendly->m->gaveAt = now_;
            return a;
        }
        MindAct a{ .ref = friendly->m->ref, .kind = MindActKind::Room, .who = friendly->m->displayName(), .line = streetLine("inn.cheer", *friendly->m), .gesture = "cheer" };
        for (const auto& n : now) a.also.push_back(n.m->ref);
        return a;
    }
    if (hostile && (hostile->m->temper == Temper::Hothead || hostile->m->quirks & QDrunk || hostile->m->temper == Temper::Proud) && streetRng_.chance(0.15f)) return calledOut(*hostile);
    return std::nullopt;
}

// A debt called in, in the street.
std::optional<MindAct> World::atDebt(const MindScene& scene, const std::vector<StreetNow>& now) {
    if (!settings_.street.debts || scene.indoors) return std::nullopt;
    for (auto& d : debts_) {
        if (d.stage != DebtStage::Collecting || d.played || d.town != scene.place || now_ < d.due || now_ > d.due) continue;
        const StreetNow *deb = nullptr, *col = nullptr;
        for (const auto& n : now) {
            if (n.m->person == d.debtor) deb = &n;
            if (n.m->person == d.collector) col = &n;
        }
        if (!deb || !col || !deb->s->movable || !col->s->movable || deb->s->metres > 18 || apart(*deb->s, col->s->x, col->s->y) > 15) continue;
        d.played = true;
        const Person &b = people_.at(d.debtor), &c = people_.at(d.collector);
        const Person* l = person(d.lender);
        MindAct a{ .ref = col->m->ref, .other = deb->m->ref, .kind = MindActKind::Visit, .who = c.displayName(), .line = streetLine("debt.collect", *col->m), .gesture = "point",
                   .otherWho = b.displayName(), .reply = streetLine("debt.plead", *deb->m), .atPlayer = false };
        StreetAskState s{ .kind = StreetAskState::Kind::Debt, .ref = deb->m->ref, .other = col->m->ref, .a = b.id, .b = c.id, .about = d.id, .gold = d.gold };
        MindAct q{ .ref = deb->m->ref, .kind = MindActKind::Approach, .who = b.displayName(), .line = streetLine("debt.help", *deb->m), .gesture = "nervous" };
        q.ask.text = d.collector == d.lender || !l ? std::format("{} owes {} {} septims, and hasn't got them.", b.displayName(), c.displayName(), d.gold)
                                                   : std::format("{} owes {} {} septims, and hasn't got them. {} has come to collect.", b.displayName(), l->displayName(), d.gold, c.displayName());
        if (scene.gold >= d.gold) q.ask.buttons.push_back(std::format("Pay the {} septims.", d.gold)), s.does.push_back(1);
        q.ask.buttons.push_back(std::format("Tell {} to leave.", c.displayName()));
        s.does.push_back(2);
        q.ask.buttons.push_back("This is none of my business.");
        s.does.push_back(0);
        q.ask.id = newAsk(std::move(s));
        streetQueue_.push_back({ scene.seconds + 13, std::move(q) });
        return a;
    }
    return std::nullopt;
}

// Someone with a trouble of his own comes to the player with it.
std::optional<MindAct> World::atPlea(const MindScene& scene, const std::vector<StreetNow>& now) {
    if (!settings_.street.pleas || scene.beast || scene.blade || !data_.jobs.type("plea_stand")) return std::nullopt;
    auto& again = streetDid_["plea"];
    if (again > now_) return std::nullopt;
    if (std::ranges::any_of(playerJobs_, [](const PlayerJob& j) { return j.state == JobState::Active && j.type.starts_with("plea_"); })) return std::nullopt;
    for (const auto& n : now) {
        const Person* p = person(n.m->person);
        if (!p || !p->townlife.resident() || p->outfit != kNoOutfit || !n.s->movable || !n.s->sees || n.s->metres > 14 || mindOpinion(*n.m) < -5 || n.m->fear > 35) continue;
        PleaKind kind = PleaKind::None;
        PersonId other = kNoPerson;
        TownAffair* about = nullptr;
        for (auto& a : affairs_) {
            if (a.asked || a.live || (a.victim != p->id && a.doer != p->id)) continue;
            const bool wronged = a.victim == p->id;
            if (a.stage == AffairStage::Fight && a.due > now_ + 1 && a.due - now_ < 40) {
                const Person* q = person(wronged ? a.doer : a.victim);
                if (!q || !q->active() || (fightingSkill(*p) > fightingSkill(*q) + 10 && p->temper != Temper::Coward)) continue;  // he can see to it himself
                kind = PleaKind::StandBy;
                other = q->id;
            } else if (wronged && a.stage == AffairStage::Secret && a.due > now_ + 2 * kHoursPerDay) {
                kind = PleaKind::FindOut;
                other = a.doer;
            } else if (wronged && a.stage == AffairStage::PayBack && !violent(*p) && a.due > now_ + 4) {
                kind = PleaKind::ScareOff;
                other = a.doer;
            } else {
                continue;
            }
            about = &a;
            break;
        }
        if (kind == PleaKind::None && (p->traits.warmth > 0.1f || p->traits.piety > 0.3f || p->temper == Temper::Loyal))
            for (const auto& b : p->bonds)
                if (const Person* q = person(b.other); b.kind == BondKind::Rival && q && q->active() && q->outfit == kNoOutfit && q->townlife.town == p->townlife.town && !openFight(p->id)) {
                    kind = PleaKind::Peace;
                    other = q->id;
                    break;
                }
        const Person* q = person(other);
        if (kind == PleaKind::None || !q || !q->active()) continue;
        again = now_ + 20;
        if (about) about->asked = true;
        static constexpr const char* kKeys[]{ "", "plea.stand", "plea.find", "plea.scare", "plea.peace" };
        const TownDef* t = data_.townsfolk.town(p->townlife.town);
        MindAct a{ .ref = n.m->ref, .kind = MindActKind::Approach, .who = p->displayName(), .gesture = "nervous" };
        a.line = streetLine(kKeys[static_cast<int>(kind)], *n.m, kind == PleaKind::FindOut ? "someone" : q->displayName());
        const std::string pn = p->displayName(), qn = q->displayName();
        switch (kind) {
        case PleaKind::StandBy: {
            const int h = static_cast<int>(about->due % kHoursPerDay);
            a.ask.text = std::format("{} is to fight {} by {}, {} at {}. {} asks you to be there.", pn, qn, t ? t->spots[static_cast<std::size_t>(about->spot)].name : p->townlife.town,
                                     about->due / kHoursPerDay == now_ / kHoursPerDay ? "today" : "tomorrow", h == 12 ? std::string("noon") : std::format("{} o'clock", h > 12 ? h - 12 : h), cap(he(*p)));
            break;
        }
        case PleaKind::FindOut:
            a.ask.text = std::format("{} {}, and {} doesn't know who did it. {} asks you to ask around town.", pn,
                                     about->wrong == Wrong::Theft ? std::format("was robbed of {} septims", about->coin) : about->wrong == Wrong::Lies ? "is being talked about behind " + std::string(his(*p)) + " back"
                                     : about->wrong == Wrong::Cards ? "was cheated at cards" : "had " + std::string(his(*p)) + " things smashed", he(*p), cap(he(*p)));
            break;
        case PleaKind::ScareOff: a.ask.text = std::format("{} has wronged {}, and will do it again. {} asks you to have a word with {}.", qn, pn, cap(he(*p)), him(*q)); break;
        default: a.ask.text = std::format("{} and {} have not had a kind word for each other in a long time. {} would end it, and asks you to speak to {}.", pn, qn, cap(he(*p)), him(*q)); break;
        }
        a.ask.buttons = { kind == PleaKind::StandBy ? "I'll be there." : kind == PleaKind::FindOut ? "I'll ask around." : "I'll talk to " + std::string(him(*q)) + ".", "It's not my quarrel." };
        a.ask.id = newAsk({ .kind = StreetAskState::Kind::Plea, .ref = n.m->ref, .a = p->id, .b = q->id, .about = about ? about->id : 0, .plea = kind, .does = { 1, 0 } });
        return a;
    }
    return std::nullopt;
}

// Someone the player was good to, when he had nothing.
std::optional<MindAct> World::atKindness(const MindScene& scene, const std::vector<StreetNow>& now) {
    if (!settings_.street.kindness || scene.beast || scene.faceHidden) return std::nullopt;
    for (std::size_t i = 0; i < kindness_.size(); ++i) {
        if (kindness_[i].stage != 1) continue;
        const Kindness k = kindness_[i];
        const auto n = std::ranges::find_if(now, [&](const StreetNow& x) { return k.person != kNoPerson ? x.m->person == k.person : x.m->id == k.mind; });
        if (n == now.end() || !n->s->sees || n->s->metres > 12 || mindOpinion(*n->m) < 0) continue;
        kindness_.erase(kindness_.begin() + static_cast<std::ptrdiff_t>(i));
        const Person* p = person(k.person);
        MindAct a{ .ref = n->m->ref, .kind = n->s->movable ? MindActKind::Approach : MindActKind::Speak, .who = n->m->displayName() };
        // He keeps his ears open: what one of the player's enemies has in mind.
        std::vector<Plan> plans;
        OutfitId whose = kNoOutfit;
        for (const auto& o : outfits_) {
            if (!o.present() || o.playerHeat < 20) continue;
            auto ps = plansOf(o.id);
            std::erase_if(ps, [&](const Plan& pl) { return pl.until <= now_ + 6 || std::ranges::any_of(leads_, [&](const Lead& l) { return l.plan.kind == pl.kind && l.plan.source == pl.source; }); });
            if (!ps.empty() && (plans.empty() || streetRng_.chance(0.4f))) plans = std::move(ps), whose = o.id;
        }
        const bool works = p && p->trade != "beggar" && p->trade != "out of work";
        if (!plans.empty() && (!works || streetRng_.chance(0.5f))) {
            const std::string about = outfits_[whose].name;
            a.line = streetLine("kind.warn", *n->m, about);
            a.gesture = "nervous";
            newLead(streetRng_.pick(plans), p ? p->id : kNoPerson, true, false);
            streetNotes_.push_back(std::format("{} has not forgotten what you did, and tells you what {} have in mind.", a.who, about));
        } else {
            a.line = streetLine(works ? "kind.work" : "kind.thanks", *n->m, works ? p->trade : std::string{});
            a.gesture = "give";
            a.gold = works ? streetRng_.range(10, 30) : 0;
            if (!works) a.item = kMead, a.itemName = "a bottle of mead";
        }
        n->m->regard = std::min(100.0f, n->m->regard + 10);
        n->m->gaveAt = now_;
        return a;
    }
    return std::nullopt;
}

// Market days, festivals and long evenings: a purse cut, a wager.
std::optional<MindAct> World::atFair(const MindScene& scene, const std::vector<StreetNow>& now) {
    if (!settings_.street.markets || scene.beast) return std::nullopt;
    const TownStreet t = townStreet(scene.place);
    const int hour = static_cast<int>(now_ % kHoursPerDay);
    if (scene.inn && hour >= 18 && scene.gold >= 10) {
        if (auto& again = streetDid_["contest:" + scene.place]; again <= now_)
            for (const auto& n : now) {
                if (!n.s->movable || n.m->child || n.m->guard || n.s->metres > 10 || !n.s->sees || mindOpinion(*n.m) < -10 || !(n.m->quirks & QDrunk || n.m->temper == Temper::Hothead || n.m->temper == Temper::Drifter || n.m->needs.drink > 0.5f)) continue;
                again = now_ + 20;
                if (!streetRng_.chance(!t.festival.empty() && !t.solemn ? 0.95f : 0.3f)) return std::nullopt;
                MindAct a{ .ref = n.m->ref, .kind = MindActKind::Approach, .who = n.m->displayName(), .line = streetLine("contest.ask", *n.m), .gesture = "drink" };
                a.ask.text = std::format("{} says you can't keep up with {}. Whoever is still standing takes ten septims.", a.who, n.m->female ? "her" : "him");
                a.ask.buttons = { "Pour.", "Not tonight." };
                a.ask.id = newAsk({ .kind = StreetAskState::Kind::Contest, .ref = n.m->ref, .a = n.m->person, .gold = 10, .does = { 1, 0 } });
                return a;
            }
        return std::nullopt;
    }
    if (!t.crowd || scene.indoors || scene.gold < 25) return std::nullopt;
    if (auto& again = streetDid_["purse:" + scene.place]; again <= now_)
        for (const auto& n : now) {
            const Person* p = person(n.m->person);
            if (!p || !p->townlife.resident() || p->hasQuirk(QHonest) || !n.s->movable || n.m->guard || n.s->metres > 9 || mindOpinion(*n.m) > 25) continue;
            if (!(p->temper == Temper::Greedy || p->trade == "beggar" || p->trade == "out of work" || p->hasQuirk(QGambler) || (p->townlife.coin >= 0 && p->townlife.coin < 8))) continue;
            again = now_ + 9;
            if (!streetRng_.chance(0.45f)) return std::nullopt;
            const int take = std::clamp(scene.gold / 20, 5, 40);
            if (streetRng_.chance(0.5f)) {  // and gets away with it
                MindAct a{ .ref = n.m->ref, .kind = MindActKind::Pick, .who = n.m->displayName() };
                a.gold = take;
                people_.at(p->id).townlife.coin = std::max(0, p->townlife.coin) + take;
                befell(people_.at(p->id), std::format("Lifted {} septims from your purse.", take));
                return a;
            }
            MindAct a{ .ref = n.m->ref, .kind = MindActKind::Approach, .who = n.m->displayName(), .line = streetLine("thief.caught", *n.m), .gesture = "cower" };
            a.ask.text = std::format("You catch {} with a hand in your purse.", a.who);
            a.ask.buttons = { "Call the guard.", std::format("Keep it. You need it more than I do. ({} septims)", take), "Go. Don't let me see it again." };
            a.ask.id = newAsk({ .kind = StreetAskState::Kind::Thief, .ref = n.m->ref, .a = n.m->person, .gold = take, .does = { 1, 2, 0 } });
            return a;
        }
    return std::nullopt;
}

// What hangs over the town, and the young who play at being someone else.
std::optional<MindAct> World::atMood(const MindScene& scene, const std::vector<StreetNow>& now) {
    static constexpr const char* kSlot = "mood";
    if (!scene.settled || !settings_.minds.greetings) return std::nullopt;
    if (const auto it = tended_.find(0xFFFFFFFFu); it != tended_.end() && scene.seconds - it->second < kMoodGap / std::clamp(settings_.minds.chatter, 0.05f, 10.0f)) return std::nullopt;
    (void)kSlot;
    const TownStreet t = townStreet(scene.place);
    for (const auto& n : now) {
        const Mind& m = *n.m;
        if (n.s->metres > 7 || !n.s->sees || (m.named && !m.guard) || now_ - m.spoke < 8) continue;
        MindAct a{ .ref = m.ref, .kind = MindActKind::Speak, .who = m.displayName() };
        const auto copy = std::ranges::find_if(copies_, [&](const Copy& c) { return m.person != kNoPerson && c.who == m.person; });
        if (copy != copies_.end()) {
            a.line = streetLine(copy->idol == kNoPerson ? "copy.you" : "copy.them", m, copy->idolName);
            a.gesture = "salute";
        } else if (m.child && t.festival.empty()) {
            continue;
        } else if (t.fear >= 0.3f && streetRng_.chance(0.4f + 0.4f * t.fear)) {
            const bool stranger = mindOpinion(m) < 12 && m.talks < 2;
            a.line = streetLine(m.guard ? "mood.fear.watch" : stranger && streetRng_.chance(0.5f) ? "mood.suspect" : "mood.fear", m, t.why);
            a.gesture = m.guard ? "point" : "nervous";
        } else if (!t.festival.empty() && streetRng_.chance(0.7f)) {
            a.line = streetLine(t.solemn ? "mood.solemn" : "mood.festival", m, t.festival);
            a.gesture = t.solemn ? "" : "wave";
        } else if (t.market && streetRng_.chance(0.6f)) {
            a.line = streetLine("mood.market", m);
        } else {
            continue;
        }
        if (a.line.empty()) continue;
        tended_[0xFFFFFFFFu] = scene.seconds;
        n.m->spoke = now_;
        return a;
    }
    return std::nullopt;
}

// ---- saves -------------------------------------------------------------------------------------------------------------

void World::streetToJson(json& root) const {
    if (shocks_.empty() && debts_.empty() && kindness_.empty() && copies_.empty() && streetDid_.empty() && clues_.empty()) return;
    json shocks = json::array(), debts = json::array(), kind = json::array(), copies = json::array(), clues = json::array();
    for (const auto& s : shocks_) shocks.push_back({ s.town, s.what, s.at, s.weight });
    for (const auto& d : debts_) debts.push_back({ d.id, d.town, d.debtor, d.lender, d.collector, d.gold, d.made, d.due, d.spot, static_cast<int>(d.stage), d.played, d.calls, d.world, d.x, d.y, d.z, d.hired });
    for (const auto& k : kindness_) kind.push_back({ k.person, k.mind, k.at, k.stage });
    for (const auto& c : copies_) copies.push_back({ c.who, c.idol, c.since, c.look, c.idolName });
    for (const auto& [id, who] : clues_) clues.push_back({ id, who });
    root["street"] = { { "shocks", shocks }, { "debts", debts }, { "next", nextDebt_ }, { "kind", kind }, { "copies", copies }, { "did", streetDid_ }, { "clues", clues }, { "dress", dress_ } };
}

void World::streetFromJson(const json& root) {
    streetRng_ = streetRng(seed_, "street", now_);
    const auto it = root.find("street");
    if (it == root.end()) return;
    for (const auto& s : it->value("shocks", json::array())) shocks_.push_back({ s[0], s[1], s[2], s[3] });
    for (const auto& j : it->value("debts", json::array())) {
        TownDebt d;
        d.id = j[0]; d.town = j[1]; d.debtor = j[2]; d.lender = j[3]; d.collector = j[4]; d.gold = j[5]; d.made = j[6]; d.due = j[7]; d.spot = j[8];
        d.stage = static_cast<DebtStage>(std::clamp(j[9].get<int>(), 0, 3));
        d.played = j[10];
        if (j.size() > 11) d.calls = j[11];
        if (j.size() > 16) d.world = j[12], d.x = j[13], d.y = j[14], d.z = j[15], d.hired = j[16];
        debts_.push_back(std::move(d));
    }
    nextDebt_ = it->value("next", 1u);
    for (const auto& k : it->value("kind", json::array())) kindness_.push_back({ k[0], k[1], k[2], k[3] });
    for (const auto& c : it->value("copies", json::array())) copies_.push_back({ c[0], c[1], c[2], c[3], c[4] });
    streetDid_ = it->value("did", std::map<std::string, std::int64_t>{});
    for (const auto& c : it->value("clues", json::array())) clues_[c[0].get<JobId>()] = c[1].get<std::vector<PersonId>>();
    dress_ = it->value("dress", "");
}

}  // namespace gb
