// Wrongs and good turns between townsfolk (gb/feuds.h). All of it runs on its own random numbers, made from the world's
// seed, the town and the day: the rest of the world rolls the same with or without it.
#include "gb/calendar.h"
#include "gb/world.h"
#include "rules.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <format>

namespace gb {
namespace {

constexpr std::size_t kAffairsKept = 80, kTalkKept = 80;
constexpr int kSecretDays = 12;

Rng dayRng(std::uint64_t seed, const std::string& town, std::int64_t day) {
    std::uint64_t h = 0xcbf29ce484222325ULL;
    for (const char c : town) h = (h ^ static_cast<unsigned char>(c)) * 0x100000001b3ULL;
    return Rng(seed ^ h ^ (static_cast<std::uint64_t>(day) * 0x9E3779B97F4A7C15ULL), h | 1);
}

bool crime(Wrong w) { return w == Wrong::Theft || w == Wrong::Beating || w == Wrong::Damage || w == Wrong::Murder; }
float sting(Wrong w) {
    static constexpr float n[]{ 16, 24, 22, 34, 32, 40, 28, 100 };
    return n[static_cast<int>(w)];
}
// The guard keeps hours: tomorrow, by day.
std::int64_t guardHour(std::int64_t now, Rng& r) { return (now / kHoursPerDay + 1) * kHoursPerDay + r.range(10, 18); }
const char* him(const Person& p) { return p.female ? "her" : "him"; }
const char* his(const Person& p) { return p.female ? "her" : "his"; }
const char* he(const Person& p) { return p.female ? "she" : "he"; }
std::string cap(std::string s) {
    if (!s.empty()) s[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(s[0])));
    return s;
}
bool violent(const Person& p) { return p.temper == Temper::Hothead || p.traits.violence > 0.3f; }

}  // namespace

std::string_view toString(Wrong w) {
    static constexpr std::string_view n[]{ "insult", "lies", "cards", "theft", "flirt", "beating", "damage", "murder" };
    return w < Wrong::Count ? n[static_cast<int>(w)] : "?";
}

// "stole 12 septims from Hrolf", "spread lies about Hrolf"
std::string World::wrongWords(const TownAffair& a) const {
    const Person* v = person(a.victim);
    const std::string who = v ? v->displayName() : "someone";
    switch (a.wrong) {
    case Wrong::Insult: return "insulted " + who + " in front of everyone";
    case Wrong::Lies: return "spread lies about " + who;
    case Wrong::Cards: return std::format("cheated {} at cards", who);
    case Wrong::Theft: return a.coin > 0 ? std::format("stole {} septims from {}", a.coin, who) : "stole from " + who;
    case Wrong::Flirt: return std::format("made eyes at the one {} loves", who);
    case Wrong::Beating: return "beat " + who + " bloody";
    case Wrong::Damage: return std::format("smashed up what belongs to {}", who);
    default: return "murdered " + who;
    }
}

void World::townSays(const std::string& town, const std::string& text) {
    townTalk_.push_back({ now_, town, text });
    if (townTalk_.size() > kTalkKept) townTalk_.erase(townTalk_.begin());
}

const TownAffair* World::openFight(PersonId p) const {
    for (const auto& a : affairs_)
        if (a.stage == AffairStage::Fight && (a.doer == p || a.victim == p)) return &a;
    return nullptr;
}

// One does another wrong; and the other, if he knows who, makes up his mind what to do about it.
void World::doWrong(Person& doer, Person& victim, Wrong w, int spot, Rng& r) {
    TownAffair a;
    a.id = nextAffair_++;
    a.town = doer.townlife.town;
    a.wrong = w;
    a.doer = doer.id;
    a.victim = victim.id;
    a.at = now_;
    a.spot = spot;
    if (w == Wrong::Theft || w == Wrong::Cards) {
        a.coin = std::min(std::max(0, victim.townlife.coin), r.range(4, w == Wrong::Theft ? 40 : 15));
        victim.townlife.coin = std::max(0, victim.townlife.coin - a.coin);
        doer.townlife.coin = std::max(0, doer.townlife.coin) + a.coin;
    }
    const bool open = w == Wrong::Insult || w == Wrong::Beating || w == Wrong::Flirt;
    a.seen = r.chance(open ? 0.8f : w == Wrong::Murder ? 0.5f : 0.4f);
    const bool knows = open || a.seen || r.chance(0.25f);
    victim.stress = std::min(1.0f, victim.stress + 0.1f);
    befell(doer, cap(wrongWords(a)) + ".");
    if (w == Wrong::Murder) {  // rare, and the end of it for one of them
        a.stage = a.seen ? AffairStage::Reported : AffairStage::Over;
        a.due = guardHour(now_, r);
        const std::string dead = victim.displayName(), town = a.town;
        for (const auto& b : std::vector<Bond>(victim.bonds))
            if (Person* q = person(b.other); a.seen && q && q->active() && q->id != doer.id && b.kind != BondKind::Rival) growClose(*q, doer, -80, {});
        log(EventKind::Death, a.seen ? std::format("{} murdered {} in {}.", doer.displayName(), dead, town) : std::format("{} was found murdered in {}. Nobody knows who did it.", dead, town),
            a.seen ? std::vector<PersonId>{ doer.id, victim.id } : std::vector<PersonId>{ victim.id }, kNoOutfit, kNoOutfit, victim.lastSeenHold);
        townSays(town, a.seen ? std::format("{} murdered {}. In cold blood.", doer.displayName(), dead) : std::format("{} was found dead. Murdered, they say, and nobody saw a thing.", dead));
        affairs_.push_back(a);
        recordDeath(victim.id, false, victim.lastSeenHold);
        return;
    }
    if (!knows) {
        befell(victim, w == Wrong::Theft ? std::format("Someone stole {} septims from {}.", a.coin, him(victim)) : w == Wrong::Lies ? std::format("Someone is spreading lies about {}.", him(victim))
                       : w == Wrong::Cards ? std::format("Lost {} septims at cards, and thinks {} was cheated.", a.coin, he(victim)) : std::format("Someone smashed up what is {}.", victim.female ? "hers" : "his"));
        a.stage = AffairStage::Secret;
        a.due = now_ + kSecretDays * kHoursPerDay;
        affairs_.push_back(a);
        return;
    }
    if (a.seen) townSays(a.town, std::format("{} {}.", doer.displayName(), wrongWords(a)));
    affairs_.push_back(a);
    answerWrong(affairs_.back(), r);
}

void World::answerWrong(TownAffair& a, Rng& r) {
    Person *v = person(a.victim), *d = person(a.doer);
    if (!v || !d || !v->active() || !d->active()) {
        a.stage = AffairStage::Over;
        return;
    }
    const float before = howClose(v->id, d->id);
    growClose(*v, *d, -sting(a.wrong) * (v->temper == Temper::Hothead || v->temper == Temper::Proud ? 1.3f : 1.0f) * (1.0f - 0.3f * v->traits.warmth), {});
    if (a.wrong == Wrong::Flirt) {  // and things go wrong at home
        for (const auto& b : std::vector<Bond>(v->bonds))
            if (Person* s = person(b.other); b.kind == BondKind::Spouse && s && s->active()) growClose(*v, *s, -8, {});
        if (Person* s = person(v->townlife.sweet)) growClose(*v, *s, -12, {});
    }
    const float now = howClose(v->id, d->id);
    const bool coward = v->temper == Temper::Coward, hot = v->temper == Temper::Hothead, proud = v->temper == Temper::Proud;
    const int year = dateOf(now_).year;
    const bool canFight = v->age(year) >= 17 && v->age(year) <= 65 && d->age(year) >= 17 && d->age(year) <= 65 && !openFight(v->id) && !openFight(d->id);
    const float w[]{
        std::max(0.0f, 0.4f + v->traits.warmth + 0.4f * v->traits.piety + before / 80.0f),                                                              // forgives
        coward ? 1.2f : 0.35f,                                                                                                                           // swallows it
        coward ? 0.3f : v->temper == Temper::Cold ? 1.5f : v->temper == Temper::Greedy ? 0.8f : hot ? 0.6f : 0.25f,                                       // pays it back
        !canFight || coward ? 0.0f : (hot ? 2.2f : proud ? 1.6f : 0.35f) + std::max(0.0f, v->traits.violence) * 1.2f + (now < -50 ? 0.8f : 0.0f),        // calls him out
        !crime(a.wrong) ? 0.0f : (v->temper == Temper::Loyal ? 2.0f : coward ? 1.3f : proud ? 1.0f : hot ? 0.4f : 0.9f) + (a.seen ? 0.6f : 0.0f),        // the guard
    };
    const std::string dn = d->displayName(), vn = v->displayName();
    const std::string what = wrongWords(a);
    switch (r.weighted(w)) {
    case 0:
        befell(*v, std::format("Forgave {}, who {}.", dn, a.wrong == Wrong::Flirt ? std::string("could not keep away") : "had wronged " + std::string(him(*v))));
        growClose(*v, *d, sting(a.wrong) * 0.6f, {});
        a.stage = AffairStage::Over;
        break;
    case 1:
        befell(*v, std::format("{} did {} wrong, and {} said nothing.", dn, him(*v), he(*v)));
        a.stage = AffairStage::Over;
        break;
    case 2:
        befell(*v, std::format("Swore to pay {} back.", dn));
        a.stage = AffairStage::PayBack;
        a.due = now_ + r.range(1, 4) * kHoursPerDay;
        break;
    case 3: {
        a.stage = AffairStage::Fight;
        a.blades = now <= -70 && violent(*v) && r.chance(0.7f);
        const TownDef* t = data_.townsfolk.town(a.town);
        std::vector<int> open;
        for (int i = 0; t && i < static_cast<int>(t->spots.size()); ++i)
            for (const auto& tag : t->spots[static_cast<std::size_t>(i)].tags)
                if (tag == "square" || tag == "market" || tag == "gate") {
                    open.push_back(i);
                    break;
                }
        a.spot = open.empty() ? 0 : r.pick(open);
        a.due = (now_ / kHoursPerDay) * kHoursPerDay + r.range(11, 19);
        if (a.due <= now_ + 2) a.due += kHoursPerDay;
        befell(*v, std::format("Called {} out to {}.", dn, a.blades ? "a duel" : "a fist fight"));
        befell(*d, std::format("Was called out by {} to {}.", vn, a.blades ? "a duel" : "a fist fight"));
        townSays(a.town, std::format("{} has called {} out. {} by {}, about {} o'clock.", vn, dn, a.blades ? "Blades" : "Fists", t ? t->spots[static_cast<std::size_t>(a.spot)].name : a.town,
                                     (a.due % 24) > 12 ? (a.due % 24) - 12 : a.due % 24));
        break;
    }
    default:
        a.stage = AffairStage::Reported;
        a.due = guardHour(now_, r);
        befell(*v, std::format("Went to the guard about {}.", dn));
        break;
    }
}

// The guard has looked into it.
void World::guardDecides(TownAffair& a, Rng& r) {
    a.stage = AffairStage::Over;
    Person *d = person(a.doer), *v = person(a.victim);
    if (!d || !d->active()) return;
    const std::string dn = d->displayName(), vn = v ? v->displayName() : "someone";
    const int year = dateOf(now_).year;
    if (!r.chance(a.seen ? 0.9f : 0.35f)) {
        befell(*d, "Was questioned by the guard, and let go.");
        if (v && v->alive) {
            befell(*v, std::format("The guard found no proof against {}.", dn));
            growClose(*v, *d, -15, {});  // and now he knows who talked
        }
        townSays(a.town, std::format("The guard had {} in for questions, but found no proof.", dn));
        return;
    }
    const bool fine = a.wrong != Wrong::Murder && a.wrong != Wrong::Beating && d->townlife.coin >= 25 && r.chance(0.6f);
    if (fine) {
        const int pay = std::min(d->townlife.coin, 15 + a.coin);
        d->townlife.coin -= pay;
        if (v && v->alive) v->townlife.coin = std::max(0, v->townlife.coin) + a.coin;
        befell(*d, std::format("Paid a fine of {} septims.", pay));
        townSays(a.town, std::format("{} {}, and paid {} septims for it.", dn, wrongWords(a), pay));
    } else {
        const int days = a.wrong == Wrong::Murder ? r.range(200, 400) : a.wrong == Wrong::Beating ? r.range(4, 9) : r.range(2, 5);
        d->jailed = true;
        d->townlife.cell = now_ + days * kHoursPerDay;
        d->townlife.coin = std::max(0, d->townlife.coin - a.coin);
        if (v && v->alive) v->townlife.coin = std::max(0, v->townlife.coin) + a.coin;
        befell(*d, std::format("Was thrown in the cells for {} days.", days));
        if (d->tier != Tier::None || a.wrong == Wrong::Murder) log(EventKind::Jailed, std::format("{} was thrown in the cells in {}.", dn, a.town), { d->id }, kNoOutfit, kNoOutfit, d->lastSeenHold);
        d->story.push_back({ year, std::format("Went to the cells in {}: {}.", a.town, wrongWords(a)), now_ });
        townSays(a.town, std::format("{} {}. The guard has {} now.", dn, wrongWords(a), him(*d)));
    }
    if (v && v->alive) {
        befell(*v, std::format("The guard took {} side against {}.", his(*v), dn));
        growClose(*d, *v, d->traits.warmth > 0.2f ? 5.0f : -20.0f, {});  // he is sorry, or he is not
    }
}

// The fight they called: won by skill, strength and luck; or as the game saw it.
void World::settleFight(TownAffair& a, PersonId winner, bool killed, Rng& r) {
    a.stage = AffairStage::Over;
    a.live = false;
    Person *v = person(a.victim), *d = person(a.doer);
    if (!v || !d || (winner == kNoPerson && (!v->active() || !d->active()))) return;  // the game may have told of the death already
    const std::string vn = v->displayName(), dn = d->displayName();
    if (winner == kNoPerson) {
        if (d->temper == Temper::Coward && r.chance(0.6f)) {
            befell(*d, std::format("Did not dare to meet {}.", vn));
            befell(*v, std::format("Waited for {}, who never came.", dn));
            d->shame += 5;
            townSays(a.town, std::format("{} never showed up. {} stood there waiting, and everybody saw.", dn, vn));
            growClose(*v, *d, 10, {});
            return;
        }
        const float edge = 0.5f + 0.01f * static_cast<float>(fightingSkill(*v) - fightingSkill(*d)) + 0.05f * static_cast<float>(v->might - d->might) +
                           0.15f * (v->traits.violence - d->traits.violence);
        winner = r.chance(std::clamp(edge, 0.1f, 0.9f)) ? v->id : d->id;
        killed = a.blades && r.chance(0.15f);
    }
    Person &w = winner == v->id ? *v : *d, &l = winner == v->id ? *d : *v;
    const std::string fight = a.blades ? "duel" : "fist fight";
    if (killed && (!l.alive || !untouchable(l))) {
        befell(w, std::format("Killed {} in a duel.", l.displayName()));
        w.story.push_back({ dateOf(now_).year, std::format("Killed {} in a duel in {}.", l.displayName(), a.town), now_ });
        log(EventKind::Duel, std::format("{} killed {} in a duel in {}.", w.displayName(), l.displayName(), a.town), { w.id, l.id }, kNoOutfit, kNoOutfit, l.lastSeenHold);
        townSays(a.town, std::format("{} killed {}. It was a fair fight, they say.", w.displayName(), l.displayName()));
        for (const auto& b : std::vector<Bond>(l.bonds))
            if (Person* q = person(b.other); q && q->active() && q->id != w.id && b.kind != BondKind::Rival) growClose(*q, w, -60, {});
        if (l.alive) recordDeath(l.id, false, l.lastSeenHold);
        return;
    }
    befell(w, std::format("Beat {} in a {}.", l.displayName(), fight));
    befell(l, std::format("Lost a {} to {}.", fight, w.displayName()));
    // Some shake hands over it. Some never will.
    const bool hands = r.chance(a.blades ? 0.3f : 0.5f) && l.temper != Temper::Proud;
    growClose(w, l, hands ? 45.0f : -8.0f, {});
    townSays(a.town, std::format("{} beat {} in a {}{}.", w.displayName(), l.displayName(), fight, hands ? ", and they shook hands after" : ""));
}

// One town's day: something ill, something kind, and what was left hanging from before.
void World::feudsDaily(const TownDef& t, const std::vector<PersonId>& ids) {
    if (!settings_.townsfolk.feuds) return;
    Rng r = dayRng(seed_, t.town, now_ / kHoursPerDay);
    // Secrets come out, and scores are paid. By index: doWrong adds to the list.
    for (std::size_t i = 0; i < affairs_.size(); ++i) {
        if (affairs_[i].town != t.town) continue;
        if (affairs_[i].stage == AffairStage::Secret) {
            if (now_ >= affairs_[i].due) affairs_[i].stage = AffairStage::Over;
            else if (r.chance(0.08f)) {
                Person *v = person(affairs_[i].victim), *d = person(affairs_[i].doer);
                if (v && d && v->active() && d->active()) befell(*v, std::format("Found out that it was {}.", d->displayName()));
                answerWrong(affairs_[i], r);
            }
        } else if (affairs_[i].stage == AffairStage::PayBack && now_ >= affairs_[i].due) {
            affairs_[i].stage = AffairStage::Over;
            Person *v = person(affairs_[i].victim), *d = person(affairs_[i].doer);
            if (!v || !d || !v->active() || !d->active() || v->townlife.town != d->townlife.town) continue;
            const Wrong back = violent(*v) ? (r.chance(0.6f) ? Wrong::Beating : Wrong::Damage) : v->temper == Temper::Cold || v->temper == Temper::Coward ? (r.chance(0.6f) ? Wrong::Lies : Wrong::Damage) : Wrong::Theft;
            const int spot = affairs_[i].spot;
            doWrong(*v, *d, back, spot, r);
        }
    }
    if (ids.size() < 2) return;
    const auto active = [&](PersonId id) { const Person* p = person(id); return p && p->active() && p->outfit == kNoOutfit; };
    // A wrong. Who does it, by his nature and his purse; to whom, by whom he dislikes.
    if (r.chance((t.city ? 0.35f : 0.12f) * std::min(1.0f, static_cast<float>(ids.size()) / 8.0f))) {
        std::vector<float> w;
        for (PersonId id : ids) {
            const Person& p = people_.at(id);
            float m = 0.25f + std::max(0.0f, p.traits.violence) * 0.6f - p.traits.warmth * 0.3f + p.stress * 0.4f;
            if (p.temper == Temper::Hothead) m += 0.6f;
            if (p.temper == Temper::Greedy || p.temper == Temper::Cold) m += 0.35f;
            if (p.hasQuirk(QDrunk) || p.hasQuirk(QGambler)) m += 0.3f;
            if (p.hasQuirk(QHonest)) m *= 0.3f;
            if (p.townlife.coin >= 0 && p.townlife.coin < 5) m += 0.3f;
            w.push_back(std::max(0.02f, m));
        }
        Person& d = people_.at(ids[r.weighted(w)]);
        w.clear();
        for (PersonId id : ids) {
            const float c = howClose(d.id, id);
            w.push_back(id == d.id ? 0.0f : c <= -50 ? 6.0f : c < -15 ? 3.0f : c > 50 ? 0.15f : 1.0f);
        }
        Person& v = people_.at(ids[r.weighted(w)]);
        const float c = howClose(d.id, v.id);
        const bool loved = v.townlife.sweet != kNoPerson || std::ranges::any_of(v.bonds, [](const Bond& b) { return b.kind == BondKind::Spouse; });
        const bool greedy = d.temper == Temper::Greedy, poor = d.townlife.coin >= 0 && d.townlife.coin < 8, honest = d.hasQuirk(QHonest);
        const float kinds[]{
            1.0f + (d.temper == Temper::Hothead ? 1.5f : 0.0f) + (d.temper == Temper::Proud ? 0.8f : 0.0f),
            honest ? 0.0f : 0.5f + (d.temper == Temper::Cold || d.temper == Temper::Coward ? 0.9f : 0.0f),
            honest ? 0.0f : d.hasQuirk(QGambler) || greedy ? 1.2f : 0.2f,
            honest ? 0.0f : 0.2f + (greedy ? 1.3f : 0.0f) + (poor ? 1.2f : 0.0f),
            loved && !d.hasQuirk(QFamily) && d.age(dateOf(now_).year) >= 18 ? 0.6f : 0.0f,
            violent(d) ? (c <= -50 ? 2.0f : 0.5f) : 0.0f,
            c <= -30 ? 0.8f : 0.1f,
            c <= -85 && d.traits.violence > 0.4f && d.temper != Temper::Coward && !untouchable(v) ? 0.12f : 0.0f,
        };
        const auto kind = static_cast<Wrong>(r.weighted(kinds));
        doWrong(d, v, kind, r.range(0, static_cast<int>(t.spots.size()) - 1), r);
    }
    // A good turn.
    if (r.chance((t.city ? 0.35f : 0.15f))) {
        std::vector<float> w;
        for (PersonId id : ids) w.push_back(active(id) ? std::max(0.05f, 0.4f + people_.at(id).traits.warmth) : 0.0f);
        if (std::ranges::any_of(w, [](float x) { return x > 0; })) {
            Person& g = people_.at(ids[r.weighted(w)]);
            std::vector<PersonId> to;
            for (PersonId id : ids)
                if (id != g.id && active(id) && howClose(g.id, id) > -20) to.push_back(id);
            if (!to.empty() && g.active()) {
                Person& p = people_.at(r.pick(to));
                const std::string gn = g.displayName(), pn = p.displayName();
                const bool lends = p.townlife.coin >= 0 && p.townlife.coin < 10 && g.townlife.coin >= 20;
                if (lends) {
                    const int n = r.range(5, 15);
                    g.townlife.coin -= n;
                    p.townlife.coin += n;
                    befell(p, std::format("{} lent {} {} septims.", gn, him(p), n));
                    befell(g, std::format("Lent {} {} septims.", pn, n));
                } else if (r.chance(0.5f)) {
                    befell(p, std::format("{} stood up for {}.", gn, him(p)));
                    befell(g, std::format("Stood up for {}.", pn));
                } else {
                    befell(p, std::format("Was down with a fever, and {} brought soup.", gn));
                    befell(g, std::format("Looked after {}, who had a fever.", pn));
                    townSays(t.town, std::format("{} has been looking after {}. There's kindness in the world yet.", gn, pn));
                }
                p.stress = std::max(0.0f, p.stress - 0.1f);
                growClose(g, p, static_cast<float>(r.range(10, 20)), {});
            }
        }
    }
}

void World::feudsHourly() {
    if (!townsfolkOn() || historyMode_) return;
    for (std::size_t i = 0; i < affairs_.size(); ++i) {
        TownAffair& a = affairs_[i];
        // The hour of a fight is the game's, if the player is there; then it is settled here.
        const bool fight = a.stage == AffairStage::Fight && now_ >= a.due + (a.live ? 3 : 1);
        const bool verdict = a.stage == AffairStage::Reported && now_ >= a.due;
        if (!fight && !verdict) continue;
        Rng r = dayRng(seed_ ^ a.id, a.town, a.due);
        if (fight) settleFight(a, kNoPerson, false, r);
        else guardDecides(a, r);
    }
    while (affairs_.size() > kAffairsKept) {
        const auto old = std::ranges::find_if(affairs_, [](const TownAffair& a) { return a.stage == AffairStage::Over; });
        if (old == affairs_.end()) break;
        affairs_.erase(old);
    }
}

// Out of the cells when their time is up, and not the better for it.
void World::cellsDaily() {
    for (PersonId id : sortedIds(people_)) {
        Person& p = people_.at(id);
        if (!p.townlife.cell) continue;
        if (!p.jailed || !p.alive) {
            p.townlife.cell = 0;
            continue;
        }
        if (now_ < p.townlife.cell) continue;
        p.townlife.cell = 0;
        p.jailed = false;
        befell(p, "Was let out of the cells.");
        townSays(p.townlife.town, std::format("{} is out of the cells.", p.displayName()));
        Rng r = dayRng(seed_ ^ id, p.townlife.town, now_);
        const TradeDef* tr = data_.townsfolk.trade(p.trade);
        if (tr && tr->from != tr->to && r.chance(0.35f)) {  // nobody kept his place
            befell(p, std::format("Lost {} work as a {}.", his(p), p.trade));
            p.trade = "out of work";
            p.townlife.odd = 0;
        }
    }
}

std::vector<TownFight> World::townFights(const std::string& town) const {
    std::vector<TownFight> out;
    if (!townsfolkOn()) return out;
    for (const auto& a : affairs_) {
        if (a.stage != AffairStage::Fight || a.town != town || a.live || now_ < a.due || now_ > a.due) continue;
        const Person *v = person(a.victim), *d = person(a.doer);
        if (!v || !d || !v->active() || !d->active() || !v->gameRef || !d->gameRef) continue;
        out.push_back({ a.id, v->gameRef, d->gameRef, v->displayName(), d->displayName(), {}, {}, a.blades });
    }
    return out;
}

std::string World::townFightLine(bool first, bool blades) {
    const auto it = data_.minds.lines.find(std::string(first ? "fight.call" : "fight.answer") + (blades ? ".blades" : ""));
    return it == data_.minds.lines.end() || it->second.empty() ? std::string{} : mindRng_.pick(it->second);
}

void World::townFightBegan(std::uint32_t id) {
    for (auto& a : affairs_)
        if (a.id == id && a.stage == AffairStage::Fight) a.live = true;
}

void World::townFightEnded(std::uint32_t id, std::uint32_t winnerRef, bool killed) {
    for (auto& a : affairs_) {
        if (a.id != id || a.stage != AffairStage::Fight) continue;
        const Person* w = winnerRef ? personByGameRefConst(winnerRef) : nullptr;
        Rng r = dayRng(seed_ ^ a.id, a.town, a.due);
        settleFight(a, w && (w->id == a.doer || w->id == a.victim) ? w->id : kNoPerson, killed, r);
        return;
    }
}

// ---- saves -----------------------------------------------------------------------------------------------------------

void World::livesToJson(nlohmann::json& root) const {
    using nlohmann::json;
    if (affairs_.empty() && closeness_.empty() && townTalk_.empty()) return;
    json close = json::array(), affairs = json::array(), talk = json::array();
    for (const auto& [k, v] : closeness_) close.push_back({ k.first, k.second, v });
    for (const auto& a : affairs_)
        affairs.push_back({ a.id, a.town, static_cast<int>(a.wrong), a.doer, a.victim, a.at, a.due, static_cast<int>(a.stage), a.spot, a.coin, a.seen, a.blades });
    for (const auto& t : townTalk_) talk.push_back({ t.hour, t.town, t.text });
    root["lives"] = { { "close", close }, { "affairs", affairs }, { "next", nextAffair_ }, { "talk", talk } };
}

void World::livesFromJson(const nlohmann::json& root) {
    const auto it = root.find("lives");
    if (it == root.end()) return;
    for (const auto& c : it->at("close")) closeness_[{ c[0].get<PersonId>(), c[1].get<PersonId>() }] = c[2].get<float>();
    for (const auto& j : it->at("affairs")) {
        TownAffair a;
        a.id = j[0]; a.town = j[1]; a.wrong = static_cast<Wrong>(j[2].get<int>()); a.doer = j[3]; a.victim = j[4]; a.at = j[5]; a.due = j[6];
        a.stage = static_cast<AffairStage>(j[7].get<int>()); a.spot = j[8]; a.coin = j[9]; a.seen = j[10]; a.blades = j[11];
        affairs_.push_back(std::move(a));
    }
    nextAffair_ = it->value("next", 1u);
    for (const auto& t : it->at("talk")) townTalk_.push_back({ t[0].get<std::int64_t>(), t[1].get<std::string>(), t[2].get<std::string>() });
}

}  // namespace gb
