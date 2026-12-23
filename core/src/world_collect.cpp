// Debts run from (gb/street.h TownDebt, docs/DESIGN.md "What happens around you"): someone who has been called on too often
// slips out of town and camps in the wilds nearby. Whoever he owes can send the player after him, or after someone who is
// still in town: the job "plea_collect". The player finds him, and takes it, beats it out of him, pays it himself, or
// lets him go. The coin travels in a purse of the job's own (PlayerJob::purse), not among the player's septims, until it is
// handed over; whoever never hands it over has it, and a name for it.
#include "gb/calendar.h"
#include "gb/world.h"

#include <algorithm>
#include <cmath>
#include <format>

namespace gb {
namespace {

constexpr float kFrom = 5500, kTo = 15000, kAlone = 3600, kOffRoad = 1300;  // the camp: from the town, from any other place, from a road
constexpr int kHidesDays = 20;
constexpr float kShare = 0.3f, kShareMost = 0.6f;                                             // of what he brings back
constexpr int kDays = 6;

const char* him(const Person& p) { return p.female ? "her" : "him"; }
const char* he(const Person& p) { return p.female ? "she" : "he"; }
const char* his(const Person& p) { return p.female ? "her" : "his"; }
bool violent(const Person& p) { return p.temper == Temper::Hothead || p.traits.violence > 0.3f; }
float away(const GraphPoint& a, const GraphPoint& b) { return std::hypot(a.x - b.x, a.y - b.y); }

}  // namespace

const TownDebt* World::hidingFrom(PersonId id) const {
    for (const auto& d : debts_)
        if (d.stage == DebtStage::Hiding && d.debtor == id) return &d;
    return nullptr;
}

// Out into the wilds near his town: false if the map has no place for him.
bool World::goHiding(TownDebt& d, Rng& r) {
    const TownDef* t = data_.townsfolk.town(d.town);
    Person* p = person(d.debtor);
    if (!t || !p) return false;
    for (const auto& g : data_.alife.graphs) {
        const auto site = std::ranges::find(g.sites, d.town, &GraphSite::name);
        if (site == g.sites.end()) continue;
        const GraphPoint home = g.nodes[site->node].p;
        std::vector<std::uint32_t> wild;
        for (std::uint32_t n = 0; n < g.nodes.size(); ++n) {
            const GraphNode& x = g.nodes[n];
            const float far = away(x.p, home);
            if (x.kind != NodeKind::Wild || far < kFrom || far > kTo) continue;
            if (std::ranges::any_of(g.sites, [&](const GraphSite& s) { return away(g.nodes[s.node].p, x.p) < kAlone; })) continue;
            if (std::ranges::any_of(g.nodes, [&](const GraphNode& o) { return o.kind == NodeKind::Road && away(o.p, x.p) < kOffRoad; })) continue;
            if (std::ranges::any_of(debts_, [&](const TownDebt& o) { return o.stage == DebtStage::Hiding && o.world == g.key && std::hypot(o.x - x.p.x, o.y - x.p.y) < 2000; })) continue;
            wild.push_back(n);
        }
        if (wild.empty()) return false;
        const GraphPoint at = g.nodes[r.pick(wild)].p;
        d.stage = DebtStage::Hiding;
        d.world = g.key;
        d.x = at.x;
        d.y = at.y;
        d.z = at.z;
        d.due = now_ + kHidesDays * std::int64_t{ kHoursPerDay };
        d.played = false;
        p->gameRef = 0;
        p->townlife.wanders = false;
        return true;
    }
    return false;
}

// It is over, one way or the other: he goes home, or is never seen in that town again.
void World::outOfHiding(TownDebt& d, bool home) {
    Person* p = person(d.debtor);
    const bool hid = d.stage == DebtStage::Hiding;
    d.stage = DebtStage::Over;
    d.due = now_;
    if (!p || !p->active() || home) return;
    if (hid || data_.townsfolk.towns.size() > 1) {
        p->townlife.wanders = true;
        p->townlife.movesAt = now_ + 1;
    }
}

void World::hidingDaily() {
    Rng r = Rng(seed_ ^ static_cast<std::uint64_t>(now_) * 0x9E3779B97F4A7C15ULL, 0x68696465ULL);
    for (auto& d : debts_) {
        if (d.stage != DebtStage::Hiding) continue;
        Person *b = person(d.debtor), *l = person(d.lender);
        if (!b || !b->active() || b->outfit != kNoOutfit) {
            d.stage = DebtStage::Over;
            continue;
        }
        const bool sought = std::ranges::any_of(playerJobs_, [&](const PlayerJob& j) { return j.state == JobState::Active && j.type == "plea_collect" && j.plea == d.id; });
        if (sought) continue;  // it is the player's now
        if (!l || !l->active()) {
            befell(*b, "Came home. Nobody is left to ask for the money.");
            outOfHiding(d, true);
        } else if (now_ >= d.due) {
            befell(*b, std::format("Never went back to {}.", d.town));
            townSays(d.town, std::format("Nobody has seen {} for weeks. {} has written the money off.", b->displayName(), l->displayName()));
            outOfHiding(d, false);
        } else if (r.chance(0.05f)) {
            befell(*b, std::format("Was found in the wilds by {} men, and paid for it.", l->displayName() + "'s"));
            townSays(d.town, std::format("They found {} camping in the wilds. {} is home again, with a limp.", b->displayName(), b->female ? "She" : "He"));
            b->stress = std::min(1.0f, b->stress + 0.2f);
            growClose(*b, *l, -30, {});
            outOfHiding(d, true);
        }
    }
}

std::vector<Hideout> World::hideouts() const {
    std::vector<Hideout> out;
    if (!streetOn() || !townsfolkOn()) return out;
    for (const auto& d : debts_) {
        const Person* p = person(d.debtor);
        const TownDef* t = data_.townsfolk.town(d.town);
        if (d.stage != DebtStage::Hiding || !p || !p->active() || !t) continue;
        Hideout h;
        h.debt = d.id;
        h.world = d.world;
        h.x = d.x;
        h.y = d.y;
        h.z = d.z;
        h.who.person = p->id;
        h.who.name = p->displayName();
        h.who.race = p->race;
        h.who.female = p->female;
        if (const TradeDef* tr = data_.townsfolk.trade(p->trade); tr && !tr->outfits.empty()) h.who.outfit = tr->outfits[p->townlife.look % tr->outfits.size()];
        h.who.hold = t->hold;
        h.who.gameRef = p->gameRef;
        h.sought = std::ranges::any_of(playerJobs_, [&](const PlayerJob& j) { return j.state == JobState::Active && j.type == "plea_collect" && j.stage == 0 && j.plea == d.id; });
        out.push_back(std::move(h));
    }
    return out;
}

// Whoever is owed looks for someone to fetch it.
std::optional<MindAct> World::atHire(const MindScene& scene, const std::vector<StreetNow>& now) {
    if (!settings_.street.debts || scene.beast || scene.blade || !data_.jobs.type("plea_collect")) return std::nullopt;
    auto& again = streetDid_["hire"];
    if (again > now_ || std::ranges::any_of(playerJobs_, [](const PlayerJob& j) { return j.state == JobState::Active && j.type == "plea_collect"; })) return std::nullopt;
    for (auto& d : debts_) {
        const bool hid = d.stage == DebtStage::Hiding;
        if (d.hired || !(hid || (d.stage == DebtStage::Running && d.calls >= 1)) || d.town != scene.place) continue;
        const auto n = std::ranges::find_if(now, [&](const StreetNow& x) { return x.m->person == d.lender || (x.m->person == d.collector && x.m->person != kNoPerson); });
        const Person *l = person(d.lender), *b = person(d.debtor);
        if (n == now.end() || !l || !b || !b->active() || !n->s->movable || !n->s->sees || n->s->metres > 14 || mindOpinion(*n->m) < -15 || n->m->fear > 45) continue;
        const Person* asks = person(n->m->person);
        again = now_ + 16;
        d.hired = true;
        const std::string bn = b->displayName();
        MindAct a{ .ref = n->m->ref, .kind = MindActKind::Approach, .who = asks->displayName(), .line = streetLine(hid ? "hire.hid" : "hire.town", *n->m, bn), .gesture = "point" };
        a.ask.text = std::format("{} owes {} {} septims{}. Bring it back, and {} septims of it are yours.", bn, asks->id == l->id ? (l->female ? "her" : "him") : l->displayName(), d.gold,
                                 hid ? ", and has run off to hide in the wilds near " + d.town : ", and will not pay", std::max(5, static_cast<int>(static_cast<float>(d.gold) * std::min(kShareMost, kShare * jobPayScale(kNoOutfit, l, *data_.jobs.type("plea_collect"))))));
        a.ask.text = std::format("{} wants a debt called in. ", asks->displayName()) + a.ask.text;
        a.ask.buttons = { "I'll get it.", "Do your own dirty work." };
        a.ask.id = newAsk({ .kind = StreetAskState::Kind::Plea, .ref = n->m->ref, .a = l->id, .b = b->id, .about = d.id, .plea = PleaKind::Collect, .does = { 1, 0 } });
        return a;
    }
    return std::nullopt;
}

// The one who owes it, found: in his camp, or in the street with the player sent to him.
std::optional<MindAct> World::atOwing(const MindScene& scene, const std::vector<StreetNow>& now) {
    if (!settings_.street.debts || scene.beast) return std::nullopt;
    for (auto& d : debts_) {
        const PlayerJob* job = nullptr;
        for (const auto& j : playerJobs_)
            if (j.state == JobState::Active && j.type == "plea_collect" && j.stage == 0 && j.plea == d.id) job = &j;
        if (d.stage == DebtStage::Over || (!job && (d.stage != DebtStage::Hiding || d.played))) continue;
        const auto n = std::ranges::find_if(now, [&](const StreetNow& x) { return x.m->person == d.debtor; });
        const Person *b = person(d.debtor), *l = person(d.lender);
        if (n == now.end() || !b || !l || n->s->metres > (d.stage == DebtStage::Hiding ? 12.0f : 7.0f)) continue;
        auto& again = streetDid_[std::format("owing:{}", d.id)];
        if (again > now_) continue;
        again = now_ + 2;
        d.played = true;
        const std::string bn = b->displayName(), ln = l->displayName();
        MindAct a{ .ref = n->m->ref, .kind = MindActKind::Approach, .who = bn, .line = streetLine(job ? "owing.sent" : "owing.found", *n->m, ln), .gesture = "nervous" };
        StreetAskState s{ .kind = StreetAskState::Kind::Owing, .ref = n->m->ref, .a = b->id, .b = l->id, .about = d.id, .gold = d.gold };
        const auto option = [&](std::string text, int does) { a.ask.buttons.push_back(std::move(text)), s.does.push_back(does); };
        if (job) {
            a.ask.text = std::format("{} owes {} {} septims. You were sent to get it.", bn, ln, d.gold);
            option("Hand over what you owe.", 1);
            option("Beat it out of " + std::string(him(*b)) + ".", 2);
        } else {
            a.ask.text = std::format("{} is hiding out here from {}, over {} septims.", bn, ln, d.gold);
        }
        if (scene.gold >= d.gold) option(std::format("I'll pay it for you. ({} septims)", d.gold), 3);
        option(job ? "Go. I never found you." : "I never saw you.", 0);
        if (!job) a.ask.buttons.insert(a.ask.buttons.begin() + static_cast<std::ptrdiff_t>(a.ask.buttons.size() - 1), std::format("{} will hear of this.", ln)), s.does.insert(s.does.end() - 1, 4);
        a.ask.id = newAsk(std::move(s));
        return a;
    }
    return std::nullopt;
}

PlayerJob* World::collectJob(std::uint32_t debt) {
    for (auto& j : playerJobs_)
        if (j.state == JobState::Active && j.type == "plea_collect" && j.stage == 0 && j.plea == debt) return &j;
    return nullptr;
}

// The coin is in the player's hands: back with it to whoever is owed.
void World::purseTaken(PlayerJob& j, TownDebt& d, int coin, StreetAnswer& out) {
    const Person *b = person(d.debtor), *l = person(d.lender);
    j.stage = 1;
    j.purse = coin;
    j.reward = std::max(5, static_cast<int>(static_cast<float>(coin) * std::min(kShareMost, kShare * jobPayScale(kNoOutfit, l, *data_.jobs.type("plea_collect")))));
    j.payPct = static_cast<int>(std::lround(100.0f * std::min(kShareMost / kShare, jobPayScale(kNoOutfit, l, *data_.jobs.type("plea_collect"))))) - 100;
    out.notice = std::format("You take a purse of {} septims from {}. Bring it to {}.", coin, b ? b->displayName() : "the debtor", l ? l->displayName() : "whoever is owed");
}

StreetAnswer World::owingAnswer(const StreetAskState& s, int does) {
    StreetAnswer out;
    out.speaker = s.ref;
    const auto d = std::ranges::find(debts_, s.about, &TownDebt::id);
    Person *b = person(s.a), *l = person(s.b);
    Mind* m = mindFor(s.ref);
    if (d == debts_.end() || d->stage == DebtStage::Over || !b || !l) return out;
    PlayerJob* job = collectJob(d->id);
    if (does == 3) {
        out.gold = -d->gold;
        b->regard = std::min(100.0f, b->regard + 35);
        befell(*b, std::format("You paid the {} septims {} owed {}.", d->gold, he(*b), l->displayName()));
        if (m) out.line = streetLine("debt.thanks", *m);
        if (job) {
            purseTaken(*job, *d, d->gold, out);
            out.notice = std::format("You put {} septims of your own in a purse for {}.", d->gold, l->displayName());
        } else {
            l->townlife.coin = std::max(0, l->townlife.coin) + d->gold;
            townSays(d->town, std::format("Somebody paid off {}. {} is home again.", b->displayName(), b->female ? "She" : "He"));
        }
        outOfHiding(*d, true);
    } else if (does == 4) {  // told on
        if (m) out.line = streetLine("owing.told", *m), m->regard = std::max(-100.0f, m->regard - 30);
        b->regard = std::max(-100.0f, b->regard - 20);
        l->regard = std::min(100.0f, l->regard + 10);
        befell(*b, std::format("You told {} where to look. They came the next night.", l->displayName()));
        growClose(*b, *l, -30, {});
        out.runs = s.ref;
        outOfHiding(*d, true);
    } else if (does == 0) {
        b->regard = std::min(100.0f, b->regard + 20);
        if (m) out.line = streetLine("owing.free", *m), m->regard = std::min(100.0f, m->regard + 20);
        befell(*b, "You found " + std::string(him(*b)) + ", and let " + him(*b) + " go.");
        if (job) {
            job->state = JobState::Failed;
            l->regard = std::max(-100.0f, l->regard - 8);
            log(EventKind::JobFailed, std::format("You told {} that {} was nowhere to be found.", l->displayName(), b->displayName()), { l->id }, kNoOutfit, kNoOutfit, job->hold, true);
            outOfHiding(*d, false);
        }
    } else if (does == 1 && job) {
        const float fear = m ? m->fear * 0.006f : 0.0f;
        const float yields = 0.4f + fear + (b->temper == Temper::Coward ? 0.35f : b->temper == Temper::Loyal ? 0.15f : b->temper == Temper::Hothead ? -0.25f : 0.0f) + std::min(0.2f, renown(job->hold) * 0.003f);
        if (streetRng_.unit() < yields) {
            const int coin = streetRng_.chance(0.6f) ? d->gold : std::max(4, d->gold / 2);
            purseTaken(*job, *d, coin, out);
            if (m) out.line = streetLine(coin == d->gold ? "owing.pays" : "owing.half", *m), m->regard = std::max(-100.0f, m->regard - 10);
            befell(*b, std::format("You came for what {} owed {}, and {} paid.", he(*b), l->displayName(), he(*b)));
            outOfHiding(*d, true);
        } else if (violent(*b) || streetRng_.chance(0.35f)) {
            StreetAnswer f = brawlWith(s, s.ref);
            f.speaker = s.ref;
            if (m) f.line = streetLine("owing.fights", *m);
            return f;
        } else {  // on his knees: ask again, or make him, or let him be
            if (m) out.line = streetLine("owing.begs", *m);
            out.notice = std::format("{} swears {} has nothing.", b->displayName(), he(*b));
            streetDid_[std::format("owing:{}", d->id)] = now_;
        }
    } else if (does == 2 && job) {
        StreetAnswer f = brawlWith(s, s.ref);
        f.speaker = s.ref;
        if (m) f.line = streetLine("owing.fights", *m);
        b->regard = std::max(-100.0f, b->regard - 15);
        return f;
    }
    return out;
}

StreetAnswer World::owingBrawl(const StreetAskState& s, bool won) {
    StreetAnswer out;
    out.speaker = s.ref;
    const auto d = std::ranges::find(debts_, s.about, &TownDebt::id);
    Person *b = person(s.a), *l = person(s.b);
    Mind* m = mindFor(s.ref);
    if (d == debts_.end() || !b || !l) return out;
    PlayerJob* job = collectJob(d->id);
    if (!job) return out;
    if (won) {
        purseTaken(*job, *d, std::max(4, streetRng_.chance(0.7f) ? d->gold : d->gold * 2 / 3), out);
        if (m) out.line = streetLine("owing.pays", *m), m->fear = std::min(100.0f, m->fear + 30);
        b->grudge += 8;
        befell(*b, std::format("You beat {} for what {} owed.", him(*b), he(*b)));
        townSays(d->town, std::format("{} came home with a black eye and an empty purse.", b->displayName()));
        outOfHiding(*d, true);
    } else {
        job->state = JobState::Failed;
        if (m) out.line = streetLine("brawl.won", *m);
        out.notice = std::format("{} gets away from you, with {} money.", b->displayName(), his(*b));
        befell(*b, std::format("You came for what {} owed, and went away with a split lip.", he(*b)));
        log(EventKind::JobFailed, std::format("{} got the better of you, and is gone with the money.", b->displayName()), { b->id, l->id }, kNoOutfit, kNoOutfit, job->hold, true);
        out.runs = s.ref;
        outOfHiding(*d, false);
    }
    return out;
}

// The time ran out with the purse in the player's hands: it is his now.
void World::purseKept(PlayerJob& j) {
    if (j.type != "plea_collect" || j.stage != 1 || j.purse <= 0) return;
    Person *l = person(j.client);
    payouts_.push_back({ j.id, j.purse, {}, std::format("You kept the {} septims that were meant for {}.", j.purse, l ? l->displayName() : "someone else") });
    if (l) {
        l->grudge += 12;
        l->regard = std::max(-100.0f, l->regard - 40);
        befell(*l, std::format("Sent you for {} septims, and never saw them.", j.purse));
        townSays(l->townlife.town, std::format("{} trusted a stranger with a purse. Guess who hasn't been back.", l->displayName()));
    }
    j.purse = 0;
}

}  // namespace gb
