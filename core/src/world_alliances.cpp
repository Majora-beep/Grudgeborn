// World: alliances between outfits. Who could stand together comes from what they stand for (data/alliances.json
// causes), whom they hate, which Power they serve and whom they recruit; whether they do comes from envoys, wars,
// shared defeats and the player. Allies pass word of the player, ride out together, send men to each other's wars and
// last stands, open their strongboxes, swear avengers; and alliances end in drift, refusals, betrayal, new leaders, the
// player's gold, or one side's fall. See docs/DESIGN.md "Alliances".
#include "gb/calendar.h"
#include "gb/world.h"
#include "rules.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cmath>
#include <format>
#include <optional>
#include <nlohmann/json.hpp>

namespace gb {

namespace {
using json = nlohmann::json;
constexpr std::int64_t days(int n) { return std::int64_t{ n } * kHoursPerDay; }
std::string cap(std::string s) {
    if (!s.empty() && s[0] >= 'a' && s[0] <= 'z') s[0] = static_cast<char>(s[0] - 'a' + 'A');
    return s;
}
int tierIndex(AllianceTier t) { return static_cast<int>(t); }

// The peoples an outfit draws on: every race that is at least a third of its recruits, and its main one (two in five).
struct Peoples {
    std::vector<Race> many;
    std::optional<Race> main;
};
Peoples peoplesOf(const Outfit& o) {
    Peoples p;
    if (o.races.empty()) return p;
    std::map<Race, int> n;
    for (Race r : o.races) ++n[r];
    const float total = static_cast<float>(o.races.size());
    int best = 0;
    for (const auto& [r, c] : n) {
        if (c / total >= 0.33f) p.many.push_back(r);
        if (c > best && c / total >= 0.4f) {
            best = c;
            p.main = r;
        }
    }
    return p;
}

bool pairIs(const std::pair<std::string, std::string>& p, const std::string& a, const std::string& b) {
    return (p.first == a && p.second == b) || (p.first == b && p.second == a);
}

// How a leader's temper colours his dealings. talks: sending or hearing envoys; sends: men for an ally's fight.
float temperTalks(const Person* l) {
    if (!l) return 1.0f;
    switch (l->temper) {
    case Temper::Loyal: return 1.3f;
    case Temper::Cold: return 1.1f;
    case Temper::Coward: return 1.3f;  // safety in numbers
    case Temper::Greedy: return 1.0f;
    case Temper::Proud: return 0.6f;
    case Temper::Hothead: return 0.6f;
    case Temper::Drifter: return 0.8f;
    default: return 1.0f;
    }
}
float temperSends(const Person* l) {
    if (!l) return 1.0f;
    switch (l->temper) {
    case Temper::Loyal: return 1.3f;
    case Temper::Hothead: return 1.15f;
    case Temper::Proud: return 1.0f;
    case Temper::Cold: return 0.9f;
    case Temper::Greedy: return 0.75f;
    case Temper::Drifter: return 0.6f;
    case Temper::Coward: return 0.45f;
    default: return 1.0f;
    }
}
float temperBetrays(const Person* l) {
    if (!l) return 1.0f;
    float t = 1.0f;
    switch (l->temper) {
    case Temper::Greedy: t = 4.0f; break;
    case Temper::Drifter: t = 2.5f; break;
    case Temper::Cold: t = 1.5f; break;
    case Temper::Coward: t = 1.5f; break;
    case Temper::Proud: t = 0.3f; break;
    case Temper::Loyal: t = 0.1f; break;
    default: break;
    }
    if (l->quirks & QTraitor) t *= 3.0f;
    if (l->quirks & QHonest) t *= 0.3f;
    return t;
}
}  // namespace

// ---- who could stand together ------------------------------------------------------------------------------------------

int World::maxAllies(const Outfit& o) const {
    if (o.kind == OutfitKind::Power || o.kind == OutfitKind::Brood || o.kind == OutfitKind::Horde) return 0;
    const AllianceData& d = data_.alliances;
    int n = 0;
    if (auto it = d.outfits.find(o.key); it != d.outfits.end() && it->second.maxAllies >= 0) n = it->second.maxAllies;
    else if (auto k = d.rules.maxAllies.find(o.kind); k != d.rules.maxAllies.end()) n = k->second;
    if (settings_.allianceMaxAllies > 0) n = std::min(n, settings_.allianceMaxAllies);
    return n;
}

// The half of affinity that never changes (causes, lore bonds, Powers, peoples, vetoes), worked out once per pair.
const Affinity& World::staticAffinity(OutfitId aId, OutfitId bId) const {
    const std::size_t n = outfits_.size();
    if (affinityCache_.size() != n * n) {
        affinityCache_.assign(n * n, {});
        affinityKnown_.assign(n * n, false);
    }
    const std::size_t at = static_cast<std::size_t>(std::min(aId, bId)) * n + std::max(aId, bId);
    if (affinityKnown_[at]) return affinityCache_[at];
    affinityKnown_[at] = true;
    Affinity& f = affinityCache_[at];
    const Outfit* pa = outfit(aId);
    const Outfit* pb = outfit(bId);
    if (!pa || !pb || aId == bId) {
        f.veto = "no such pair";
        return f;
    }
    const Outfit& a = *pa;
    const Outfit& b = *pb;
    const AllianceData& d = data_.alliances;
    const AllianceRules& R = d.rules;
    if (maxAllies(a) == 0 || maxAllies(b) == 0) f.veto = "they deal with no one";
    for (const auto& pair : d.never)
        if (pairIs(pair, a.key, b.key)) f.veto = "never";
    if (atPeaceAlways(a, b)) f.veto = "never";  // no pact with an army either

    // Causes: stances multiply. Both for or both against binds; opposite sides divide, and far enough apart is a veto.
    static const OutfitStance kNone{};
    auto sa = d.outfits.find(a.key);
    auto sb = d.outfits.find(b.key);
    const OutfitStance& A = sa != d.outfits.end() ? sa->second : kNone;
    const OutfitStance& B = sb != d.outfits.end() ? sb->second : kNone;
    float best = 0;
    for (const auto& [key, x] : A.causes) {
        auto it = B.causes.find(key);
        if (it == B.causes.end() || x == 0 || it->second == 0) continue;
        const int prod = x * it->second;
        auto c = d.causes.find(key);
        const float w = c != d.causes.end() ? c->second.weight : 20.0f;
        const float v = w * static_cast<float>(prod) / 9.0f;
        f.causes += v;
        if (prod <= -6 && f.veto.empty()) f.veto = std::format("opposite sides of {}", key);
        if (prod < 0) f.uneasy = true;
        if (v > best) {
            best = v;
            f.bestCause = key;
        }
    }
    for (const auto& bond : d.bonds)
        if ((bond.a == a.key && bond.b == b.key) || (bond.a == b.key && bond.b == a.key)) f.bonds += bond.affinity;

    // The Powers they serve (a Power's "followers" in outfits.json).
    std::vector<const Outfit*> powersA, powersB;
    for (const auto& p : outfits_) {
        if (!p.power()) continue;
        if (std::ranges::find(p.followers, a.key) != p.followers.end()) powersA.push_back(&p);
        if (std::ranges::find(p.followers, b.key) != p.followers.end()) powersB.push_back(&p);
    }
    for (const Outfit* p : powersA) {
        if (std::ranges::find(powersB, p) != powersB.end()) f.powers += R.samePowerBonus;
        for (const Outfit* q : powersB)
            for (const auto& rp : d.rivalPowers)
                if (pairIs(rp, p->key, q->key)) f.powers -= R.powerClash;
    }

    // Peoples: a shared main people warms; a hated one among the other's recruits is a veto.
    const Peoples pa2 = peoplesOf(a), pb2 = peoplesOf(b);
    if (pa2.main && pb2.main && *pa2.main == *pb2.main) f.race += R.sameRaceBonus;
    auto hates = [&](const OutfitStance& s, const Peoples& other) {
        return std::ranges::any_of(s.hatesRaces, [&](const std::string& r) {
            auto race = raceFromString(r);
            return race && std::ranges::find(other.many, *race) != other.many.end();
        });
    };
    if (hates(A, pb2) || hates(B, pa2)) {
        f.race -= R.raceHate;
        if (f.veto.empty()) f.veto = "blood hatred";
    }
    return f;
}

Affinity World::affinity(OutfitId aId, OutfitId bId) const {
    const Outfit* pa = outfit(aId);
    const Outfit* pb = outfit(bId);
    if (!pa || !pb || aId == bId) {
        Affinity none;
        none.veto = "no such pair";
        return none;
    }
    Affinity f = staticAffinity(aId, bId);
    const Outfit& a = *pa;
    const Outfit& b = *pb;
    const AllianceRules& R = data_.alliances.rules;

    // The enemy of my enemy; the friend of my enemy.
    float shared = 0, mixed = 0;
    std::vector<OutfitId> warsA, warsB;  // whom each is fighting now (one pass over the wars, which keep their history)
    for (const auto& w : wars_) {
        if (!w.running()) continue;
        if (w.attacker == a.id) warsA.push_back(w.defender);
        if (w.defender == a.id) warsA.push_back(w.attacker);
        if (w.attacker == b.id) warsB.push_back(w.defender);
        if (w.defender == b.id) warsB.push_back(w.attacker);
    }
    for (OutfitId x : warsA)
        if (std::ranges::find(warsB, x) != warsB.end()) shared += R.sharedEnemyBonus;
    for (const auto& x : outfits_) {
        if (x.id == a.id || x.id == b.id || !x.present()) continue;
        const float ra = relationValue(a.id, x.id), rb = relationValue(b.id, x.id);
        if (ra <= -50 && rb <= -50) shared += R.sharedEnemyBonus;
        if ((ra >= 40 && rb <= -50) || (rb >= 40 && ra <= -50)) mixed += R.friendOfEnemyMalus;
    }
    f.enemies = std::min(shared, R.sharedEnemyCap) - std::min(mixed, R.friendOfEnemyCap);

    // Today's feeling, and the wrongs remembered. An alliance's own warmth doesn't count toward keeping it.
    const auto rit = relations_.find({ std::min(a.id, b.id), std::max(a.id, b.id) });
    float rel = rit != relations_.end() ? rit->second.value : 0;
    const float griev = rit != relations_.end() ? rit->second.grievance : 0;
    if (const Alliance* al = allianceBetween(a.id, b.id)) rel -= al->delta;
    f.relation = rel * R.relationShare - griev * R.grievanceShare;

    f.total = f.causes + f.bonds + f.powers + f.race + f.enemies + f.relation;
    return f;
}

std::string World::allianceBlock(OutfitId aId, OutfitId bId, float relief) const {
    const Outfit* a = outfit(aId);
    const Outfit* b = outfit(bId);
    if (!a || !b || aId == bId) return "no such pair";
    if (!a->present() || !b->present()) return "not in Skyrim";
    if (a->lastStand() || b->lastStand()) return "gone to ground";
    if (allied(aId, bId)) return "already allied";
    if (const_cast<World*>(this)->warBetween(aId, bId)) return "at war";
    const AllianceRules& R = data_.alliances.rules;
    for (const auto& br : allianceBreaks_)
        if (((br.a == aId && br.b == bId) || (br.a == bId && br.b == aId)) && br.until > now_) return "too soon";
    auto full = [&](const Outfit& o) { return static_cast<int>(alliesOf(o.id).size()) >= maxAllies(o); };
    if (full(*a) || full(*b)) return "no room";
    const auto rit = relations_.find({ std::min(aId, bId), std::max(aId, bId) });
    if (rit != relations_.end()) {
        if (rit->second.value < R.minRelation - relief) return "bad blood";
        if (rit->second.grievance > R.maxGrievance + relief) return "old wrongs";
    }
    const Affinity f = affinity(aId, bId);
    if (!f.veto.empty()) return f.veto;
    if (f.total < R.threshold - relief) return "too little in common";
    return {};
}

const Alliance* World::allianceBetween(OutfitId a, OutfitId b) const {
    for (const auto& al : alliances_)
        if ((al.of == a && al.with == b) || (al.of == b && al.with == a)) return &al;
    return nullptr;
}
Alliance* World::allianceBetween(OutfitId a, OutfitId b) {
    return const_cast<Alliance*>(static_cast<const World*>(this)->allianceBetween(a, b));
}

std::vector<OutfitId> World::alliesOf(OutfitId o) const {
    std::vector<OutfitId> out;
    for (const auto& al : alliances_)
        if (al.involves(o)) out.push_back(al.other(o));
    return out;
}

// ---- making and breaking -----------------------------------------------------------------------------------------------

void World::revealAlliance(Alliance& a) {
    if (!a.secret || a.revealed) return;
    a.revealed = true;
    log(EventKind::Alliance, cap(std::format("It's out: {} and {} have been in league all along.", outfits_[a.of].name, outfits_[a.with].name)), {}, a.of, a.with,
        {}, !historyMode_);
}

Alliance* World::formAlliance(OutfitId of, OutfitId with, const AllianceTerms& t) {
    if (!t.force && !allianceBlock(of, with, t.relief).empty()) return nullptr;
    if (!outfit(of) || !outfit(with) || of == with || allied(of, with)) return nullptr;
    const AllianceRules& R = data_.alliances.rules;
    Outfit& a = outfits_[of];
    Outfit& b = outfits_[with];
    Alliance al;
    al.of = of;
    al.with = with;
    al.by = t.by != kNoPerson ? t.by : a.leader;
    al.since = now_;
    al.tier = t.tier;
    al.origin = t.origin;
    al.cause = t.cause;
    al.against = t.against;
    al.againstPlayer = t.againstPlayer;
    al.secret = t.secret;
    al.outfitTied = t.origin != AllianceOrigin::Champion;
    al.trust = t.tier == AllianceTier::Sworn ? 80.0f : t.tier == AllianceTier::Alliance ? 60.0f : 40.0f;
    al.leaderOf = a.leader;
    al.leaderWith = b.leader;
    al.quest = t.quest;
    al.held = t.held;
    const Affinity f0 = affinity(of, with);
    al.uneasy = t.uneasy || f0.uneasy || !f0.veto.empty() || f0.total < R.threshold || t.origin == AllianceOrigin::Necessity ||
                t.origin == AllianceOrigin::Quest;
    Relation& r = relation(of, with);
    const float before = r.value;
    // Blood is a relation well below where they started, or below where any pact could be made at all.
    al.feudBelow = std::min(R.minRelation - R.commonEnemyRelief - 10, before - 15);
    r.value = std::min(100.0f, r.value + R.relationGain[tierIndex(t.tier)]);
    al.delta = r.value - before;
    if (before < 0) r.truceUntil = std::max(r.truceUntil, now_ + days(30));
    alliances_.push_back(al);
    Alliance& made = alliances_.back();
    made.strength = t.strength >= 0 ? std::clamp(t.strength, 0.0f, 100.0f) : allianceTarget(made);

    if (t.secret) return &made;  // nobody is told
    std::string text = t.text;
    if (text.empty()) {
        // What binds them, in a few words.
        std::string purpose;
        if (t.againstPlayer) purpose = "against you";
        else if (const Outfit* x = outfit(t.against)) purpose = std::format("against {}", x->name);
        else if (auto c = data_.alliances.causes.find(t.cause); c != data_.alliances.causes.end()) {
            auto sa = data_.alliances.outfits.find(a.key);
            const int stance = sa != data_.alliances.outfits.end() && sa->second.causes.contains(t.cause) ? sa->second.causes.at(t.cause) : 1;
            purpose = std::format("bound by {}", stance < 0 ? c->second.againstText : c->second.forText);
        }
        const std::string what = t.tier == AllianceTier::Pact ? "have made an uneasy pact" : t.tier == AllianceTier::Sworn ? "have sworn to stand together" : "are allies now";
        const std::string tail = purpose.empty() ? std::string{ "." } : std::format(", {}.", purpose);
        auto st = data_.alliances.outfits.find(b.key);
        const std::string seat = st != data_.alliances.outfits.end() ? st->second.seat : std::string{};
        switch (t.origin) {
        case AllianceOrigin::Envoys:
            text = seat.empty() ? std::format("Envoys of {} were well received by {}: they {}{}", a.name, b.name, what, tail)
                                : std::format("Envoys of {} rode to {}: {} and {} {}{}", a.name, seat, a.name, b.name, what, tail);
            break;
        case AllianceOrigin::CommonEnemy: {
            const Outfit* x = outfit(t.against);
            text = std::format("With {} at their throat, {} sought out {}: they {}{}", x ? x->name : "enemies", a.name, b.name, what, tail);
            break;
        }
        case AllianceOrigin::SharedDefeat: {
            const Outfit* x = outfit(t.against);
            text = std::format("Both bloodied by {}, {} and {} {}{}", x ? x->name : "the same hand", a.name, b.name, what, tail);
            break;
        }
        case AllianceOrigin::PlayerThreat: text = std::format("Bound by a common hatred of you, {} and {} {}: they will hunt you together.", a.name, b.name, what); break;
        case AllianceOrigin::Champion: text = std::format("{} and {} {}{}", a.name, b.name, what, tail); break;
        case AllianceOrigin::Lore: text = std::format("{} and {} stand together{}", a.name, b.name, tail); break;
        case AllianceOrigin::Necessity: {
            const Outfit* x = outfit(t.against);
            text = std::format("{} and {} have no love for each other, but {} is a worse enemy: they have made an uneasy pact against {}.", a.name, b.name,
                               x ? x->name : "something", x ? x->name : "it");
            break;
        }
        case AllianceOrigin::Quest: text = std::format("{} and {} have made an uneasy pact{}", a.name, b.name, tail); break;
        }
    }
    log(EventKind::Alliance, cap(text), {}, of, with, a.holds.empty() ? std::string{} : a.holds.front(),
        (t.againstPlayer || t.origin == AllianceOrigin::Quest) && !historyMode_);
    return &made;
}

// ---- strength: how firmly it holds -------------------------------------------------------------------------------------

// The threat it was made against is still there: at war with one of them, or hated by both (or the player still hunted).
bool World::allianceBound(const Alliance& al) const {
    if (al.againstPlayer) return outfits_[al.of].playerHeat >= 30 || outfits_[al.with].playerHeat >= 30;
    const Outfit* x = outfit(al.against);
    if (!x || !x->present()) return false;
    for (const auto& w : wars_)
        if (w.running() && ((w.attacker == x->id && al.involves(w.defender)) || (w.defender == x->id && al.involves(w.attacker)))) return true;
    return relationValue(al.of, x->id) <= -40 && relationValue(al.with, x->id) <= -40;
}

float World::allianceTarget(const Alliance& al) const {
    const AllianceRules& R = data_.alliances.rules;
    const Affinity f = affinity(al.of, al.with);
    float s = al.trust * R.strengthTrust + std::clamp(f.veto.empty() ? f.total : 0.0f, 0.0f, 100.0f) * R.strengthAffinity + R.tierStrength[tierIndex(al.tier)];
    if (allianceBound(al)) s += R.bindStrength;
    if (al.origin == AllianceOrigin::Lore) s += R.loreStrength;
    const float years = static_cast<float>(std::max<std::int64_t>(0, now_ - al.since)) / static_cast<float>(days(365));
    s += std::min(R.ageStrength, years * R.ageStrength / 2.5f);
    if (al.uneasy) s -= R.uneasyStrength;
    return std::clamp(s, 0.0f, 100.0f);
}

void World::breakAlliance(std::size_t index, AllianceEnd why, OutfitId culprit, std::string text, bool player, float turn, std::string turnText) {
    if (index >= alliances_.size()) return;
    const Alliance al = alliances_[index];
    alliances_.erase(alliances_.begin() + static_cast<std::ptrdiff_t>(index));
    const AllianceRules& R = data_.alliances.rules;
    const Outfit* a = outfit(al.of);
    const Outfit* b = outfit(al.with);
    if (!a || !b) return;
    Relation& r = relation(al.of, al.with);
    r.value = std::clamp(r.value - al.delta, -100.0f, 100.0f);
    int cool = R.cooldownDays;
    switch (why) {
    case AllianceEnd::Betrayal:
        r.value = std::min(r.value, -70.0f);
        r.grievance += 50;
        cool = R.betrayalCooldownDays;
        break;
    case AllianceEnd::Refused: r.value -= 10; r.grievance += 10; break;
    case AllianceEnd::Turned: r.value -= 15; r.grievance += 10; break;
    case AllianceEnd::NewLeader: r.value -= 5; break;
    case AllianceEnd::Feud: r.grievance += 5; break;
    case AllianceEnd::Fell:
    case AllianceEnd::Faded: cool = 0; break;
    default: break;
    }
    r.value = std::clamp(r.value, -100.0f, 100.0f);
    if (cool > 0) allianceBreaks_.push_back({ al.of, al.with, now_ + days(cool), why });
    const bool quiet = al.secret && !al.revealed && why != AllianceEnd::Betrayal;
    if (why == AllianceEnd::Fell) return;  // a fallen ally is mourned elsewhere
    if (quiet) {
        if (!historyMode_ || why != AllianceEnd::Drift) turnOnEachOther(al, why, culprit, true, turn);
        return;
    }
    if (text.empty()) {
        const Outfit* c = outfit(culprit);
        const Outfit* v = c == a ? b : a;
        switch (why) {
        case AllianceEnd::Drift: text = std::format("{} and {} have drifted apart; whatever bound them is gone.", a->name, b->name); break;
        case AllianceEnd::Refused:
            text = c ? std::format("{} broke with {}, who would not come when they were needed.", v->name, c->name)
                     : std::format("{} and {} have parted in bitterness.", a->name, b->name);
            break;
        case AllianceEnd::Betrayal: text = std::format("{} betrayed their allies, {}.", c ? c->name : a->name, c ? v->name : b->name); break;
        case AllianceEnd::NewLeader: text = std::format("{} have a new chief, and the pact with {} died with the old one.", c ? c->name : a->name, c ? v->name : b->name); break;
        case AllianceEnd::Turned: text = std::format("{} have broken with {}.", c ? c->name : a->name, c ? v->name : b->name); break;
        case AllianceEnd::Feud: text = std::format("Blood between {} and {}: their alliance is over.", a->name, b->name); break;
        case AllianceEnd::Faded: text = std::format("The alliance between {} and {} has lapsed.", a->name, b->name); break;
        case AllianceEnd::Spent: {
            const Outfit* x = outfit(al.against);
            text = al.againstPlayer ? std::format("{} and {} have stopped hunting you together; the pact has no more use.", a->name, b->name)
                                    : std::format("With {} no longer a threat, {} and {} have no more use for each other.", x ? x->name : "their enemy", a->name, b->name);
            break;
        }
        case AllianceEnd::FallingOut: text = std::format("The pact between {} and {} has fallen apart.", a->name, b->name); break;
        default: break;
        }
    }
    log(EventKind::AllianceBroken, cap(text), {}, al.of, al.with, {}, player && !historyMode_);
    turnOnEachOther(al, why, culprit, false, turn, turnText);
}

// A weak pact that breaks may leave them worse than before they made it: old hatreds return, sometimes as a war.
void World::turnOnEachOther(const Alliance& al, AllianceEnd why, OutfitId culprit, bool quiet, float chance, const std::string& text) {
    const AllianceRules& R = data_.alliances.rules;
    const std::size_t e = static_cast<std::size_t>(why);
    Outfit* a = outfit(al.of);
    Outfit* b = outfit(al.with);
    if (!a || !b || !a->present() || !b->present()) return;
    float p = chance;
    if (p < 0) {
        if (e >= std::size(R.turnOn) || R.turnOn[e] <= 0) return;
        p = std::min(0.95f, R.turnOn[e] * (1.0f - std::clamp(al.strength - al.strain, 0.0f, 100.0f) / 100.0f) * (al.uneasy ? R.turnUneasy : R.turnEasy));
    }
    if (p <= 0 || (p < 1 && !allyRng_.chance(p))) return;
    Relation& r = relation(al.of, al.with);
    r.value = std::max(-100.0f, std::min(r.value - 25.0f, -55.0f));
    r.grievance += 25;
    r.truceUntil = 0;
    for (auto& br : allianceBreaks_)
        if ((br.a == al.of && br.b == al.with) || (br.a == al.with && br.b == al.of)) br.until = std::max(br.until, now_ + days(R.betrayalCooldownDays));
    const Outfit* x = outfit(al.against);
    if (!quiet && !text.empty()) log(EventKind::AllianceBroken, cap(text), {}, a->id, b->id, {}, !historyMode_);
    else if (!quiet)
        log(EventKind::AllianceBroken,
            cap(x && why == AllianceEnd::Spent ? std::format("With {} gone, the old hatred between {} and {} is back, and worse: they are enemies now.", x->name, a->name, b->name)
                                               : std::format("{} and {} are enemies now: whatever they shared is poisoned.", a->name, b->name)),
            {}, a->id, b->id);
    // To war, where the sim may make one: shared ground, supplies, not a war the game's quests own, not gone to ground.
    std::string hold;
    const bool locked = !a->storyWar.empty() && a->storyWar == b->storyWar;
    if (locked || a->lastStand() || b->lastStand() || warBetween(a->id, b->id) || !sharesGround(*a, *b, &hold)) return;
    if (al.origin == AllianceOrigin::Lore) return;  // a broken treaty (the Concordat) sours them; the lore's own wars are the quests'
    if (a->kind == OutfitKind::Power || b->kind == OutfitKind::Power || !allyRng_.chance(R.turnWarChance)) return;
    Outfit* att = culprit == b->id ? a : culprit == a->id ? b : (strength(*a) >= strength(*b) ? a : b);  // the wronged side strikes
    Outfit* def = att == a ? b : a;
    if (att->supplies < 25 || !allyRng_.chance(warWeariness(att->id))) return;  // fresh from a war, a grudge waits
    startWar(att->id, def->id, hold);
}

// ---- the daily round ---------------------------------------------------------------------------------------------------

void World::seedAlliances() {
    if (!data_.alliances.loaded || !settings_.alliancesEnabled) return;
    for (const auto& p : data_.alliances.pacts) {
        Outfit* a = outfitByKey(p.a);
        Outfit* b = outfitByKey(p.b);
        if (!a || !b || allied(a->id, b->id) || !a->present() || !b->present()) continue;
        AllianceTerms t;
        t.origin = AllianceOrigin::Lore;
        t.tier = p.tier;
        t.secret = p.secret;
        t.cause = affinity(a->id, b->id).bestCause;
        t.force = true;  // the lore says so, whatever the numbers
        if (!p.why.empty()) t.text = std::format("{}: {} and {} stand together.", p.why, a->name, b->name);
        formAlliance(a->id, b->id, t);
    }
}

void World::alliancesDaily() {
    if (!data_.alliances.loaded || !settings_.alliancesEnabled) return;
    std::erase_if(allianceBreaks_, [&](const AllianceBreak& b) { return b.until <= now_; });
    std::erase_if(outfitDefeats_, [&](const OutfitDefeat& d) { return now_ - d.hour > days(120); });
    for (auto it = playerHits_.begin(); it != playerHits_.end();)
        it = now_ - it->second.second > days(30) ? playerHits_.erase(it) : std::next(it);
    allianceUpkeep();
    allianceStrains();
    allianceEnvoys();
    allianceCommonEnemies();
    allianceSharedDefeats();
    alliancePlayerThreat();
    if (settings_.allianceWarAid) allianceWarAid();
    allianceStandAid();
}

void World::allianceUpkeep() {
    const AllianceRules& R = data_.alliances.rules;
    for (std::size_t i = alliances_.size(); i-- > 0;) {
        Alliance& al = alliances_[i];
        Outfit& a = outfits_[al.of];
        Outfit& b = outfits_[al.with];
        if (!a.alive || !b.alive) { breakAlliance(i, AllianceEnd::Fell); continue; }
        if (a.awayUntil < 0 || b.awayUntil < 0) { breakAlliance(i, AllianceEnd::Faded); continue; }
        if (a.away() || b.away()) continue;  // abroad for a while: the pact sleeps
        // The lore's pacts are what 4E 201 finds standing: in the years before the player, only a war or a fall ends them.
        const bool canon = historyMode_ && al.origin == AllianceOrigin::Lore;
        // Blood between them since: a war, or a relation fallen well below where any pact could be made (not a canon
        // pact's: the Thalmor, their named the game's own and few men beside them, refuse every call for help).
        if (warBetween(a.id, b.id) || (!canon && relation(a.id, b.id).value < al.feudBelow)) {
            breakAlliance(i, AllianceEnd::Feud);
            continue;
        }

        // A new chief weighs his predecessor's word.
        bool renounced = false;
        for (int side = 0; side < 2 && !renounced; ++side) {
            Outfit& o = side ? b : a;
            PersonId& known = side ? al.leaderWith : al.leaderOf;
            if (o.leader == kNoPerson || o.leader == known) continue;
            const Person* nl = person(o.leader);
            const Person* old = person(known);
            const Affinity f = affinity(a.id, b.id);
            float p = R.renounceChance;
            if (nl && (nl->temper == Temper::Proud || nl->temper == Temper::Hothead)) p += 0.2f;
            if (nl && nl->temper == Temper::Loyal) p -= 0.2f;
            if (f.total < R.allianceAt) p += 0.2f;
            if (al.tier == AllianceTier::Sworn) p -= 0.15f;
            if (al.origin == AllianceOrigin::Lore) p *= 0.5f;  // a treaty outlives the men who signed it, mostly
            if (al.held || canon) p = 0;                       // the quest holds it, whoever leads
            known = o.leader;
            if (old && allyRng_.chance(std::clamp(p, 0.05f, 0.9f))) {
                const Outfit& other = side ? a : b;
                breakAlliance(i, AllianceEnd::NewLeader, o.id,
                              std::format("{}, who leads {} now, will not hold to the pact {} made with {}.", nl ? nl->displayName() : "The new chief", o.name,
                                          old->displayName(), other.name));
                renounced = true;
            }
        }
        if (renounced) continue;

        // Interests drift: trust grows while they still have much in common, and wears away when they don't. A pact
        // that necessity or a quest holds doesn't wear away while the threat lasts: the threat is the point.
        const Affinity f = affinity(a.id, b.id);
        const bool bound = allianceBound(al);
        const bool heldByNeed = al.held || (bound && (al.origin == AllianceOrigin::Necessity || al.origin == AllianceOrigin::CommonEnemy ||
                                                      al.origin == AllianceOrigin::SharedDefeat || al.origin == AllianceOrigin::PlayerThreat ||
                                                      al.origin == AllianceOrigin::Quest));
        if ((f.total < R.breakBelow || !f.veto.empty()) && !heldByNeed && al.origin != AllianceOrigin::Lore) al.trust -= 1.0f;
        else if (f.total >= R.allianceAt) al.trust = std::min(100.0f, al.trust + 0.25f);
        // Strength follows trust, affinity, tier, the threat and age, slowly; incidents' strain comes off it and fades.
        al.strain *= R.strainFade;
        if (al.strain < 0.5f) al.strain = 0;
        al.strength = std::clamp(al.strength + (allianceTarget(al) - al.strain - al.strength) * R.strengthPull, 0.0f, 100.0f);
        // The player turns one: an outfit that thinks well of the player cools on an ally that hunts him.
        for (int side = 0; side < 2; ++side) {
            const Outfit& fond = side ? b : a;
            const Outfit& hunter = side ? a : b;
            if (fond.regard >= 40 && hunter.playerHeat >= 60 && !al.againstPlayer) al.trust -= 1.5f;
        }
        if (al.held || canon) al.trust = std::max(al.trust, 1.0f);
        if (al.trust <= 0) {
            const bool turned = (a.regard >= 40 && b.playerHeat >= 60) || (b.regard >= 40 && a.playerHeat >= 60);
            if (turned) {
                const Outfit& fond = a.regard >= 40 && b.playerHeat >= 60 ? a : b;
                const Outfit& hunter = &fond == &a ? b : a;
                breakAlliance(i, AllianceEnd::Turned, fond.id, std::format("{} broke with {}: they will not ride with those who hunt you.", fond.name, hunter.name),
                              true);
            } else {
                breakAlliance(i, AllianceEnd::Drift);
            }
            continue;
        }

        // An alliance that held grows firmer: a pact into an alliance, an alliance into blood.
        const std::int64_t held = now_ - al.since;
        if (al.tier == AllianceTier::Pact && held >= days(120) && al.trust >= 75 && f.total >= R.allianceAt && !f.uneasy && !al.uneasy) {
            al.tier = AllianceTier::Alliance;
            Relation& r = relation(a.id, b.id);
            const float before = r.value;
            r.value = std::min(100.0f, r.value + R.relationGain[1] - R.relationGain[0]);
            al.delta += r.value - before;
            if (!al.secret || al.revealed) log(EventKind::Alliance, cap(std::format("The pact between {} and {} has become a true alliance.", a.name, b.name)), {}, a.id, b.id);
        } else if (al.tier == AllianceTier::Alliance && held >= days(R.sworeDays) && al.trust >= 85 && f.total >= R.swornAt) {
            al.tier = AllianceTier::Sworn;
            Relation& r = relation(a.id, b.id);
            const float before = r.value;
            r.value = std::min(100.0f, r.value + R.relationGain[2] - R.relationGain[1]);
            al.delta += r.value - before;
            if (!al.secret || al.revealed) log(EventKind::Alliance, cap(std::format("{} and {} have sworn blood oaths to one another.", a.name, b.name)), {}, a.id, b.id);
        }

        // Betrayal: a greedy or treacherous chief sells a weak ally to its enemies.
        for (int side = 0; side < 2 && !canon; ++side) {
            Outfit& traitor = side ? b : a;
            Outfit& victim = side ? a : b;
            float p = R.betrayalChance * temperBetrays(person(traitor.leader));
            if (al.tier == AllianceTier::Pact) p *= 2.0f;
            if (al.tier == AllianceTier::Sworn) p *= 0.4f;
            const float roll = allyRng_.unit();
            if (roll >= p * 3.0f) continue;  // can't happen even against a weak ally: skip counting heads
            if (victim.lastStand() || strength(victim) < 15) p *= 3.0f;
            if (roll >= p) continue;
            Outfit* buyer = nullptr;
            for (auto& e : outfits_) {
                if (e.id == traitor.id || e.id == victim.id || !e.present() || e.money < 600) continue;
                if (relationValue(e.id, victim.id) > -50 || relationValue(e.id, traitor.id) < -20) continue;
                if (!buyer || e.money > buyer->money) buyer = &e;
            }
            if (!buyer) continue;
            const int pay = std::min(800, buyer->money / 3);
            buyer->money -= pay;
            traitor.money += pay;
            std::vector<PersonId> fallen;
            killMembers(victim.id, allyRng_.range(2, 5), nullptr, &fallen);
            victim.supplies = std::max(0, victim.supplies - 10);
            relation(traitor.id, buyer->id).value = std::min(100.0f, relationValue(traitor.id, buyer->id) + 15);
            std::string names;
            for (std::size_t k = 0; k < fallen.size() && k < 2; ++k)
                if (const Person* p2 = person(fallen[k])) names += (names.empty() ? "" : " and ") + p2->displayName();
            const std::string text = std::format("{} sold out their allies {} to {} for {} septims; {}'s men were led into a trap{}.", traitor.name, victim.name,
                                                 buyer->name, pay, victim.name, names.empty() ? "" : std::format(" ({} among the dead)", names));
            breakAlliance(i, AllianceEnd::Betrayal, traitor.id, cap(text));
            if (!chronicle_.empty()) chronicle_.back().people = fallen;
            break;
        }
    }
}

// Incidents between allies' men, worst in weak and uneasy pacts; and pacts whose reason is gone.
void World::allianceStrains() {
    const AllianceRules& R = data_.alliances.rules;
    for (std::size_t i = alliances_.size(); i-- > 0;) {
        Alliance& al = alliances_[i];
        Outfit& a = outfits_[al.of];
        Outfit& b = outfits_[al.with];
        if (!a.present() || !b.present()) continue;
        if (historyMode_ && al.origin == AllianceOrigin::Lore) continue;  // canon until the player arrives
        const float firm = std::clamp(al.strength - al.strain, 0.0f, 100.0f);
        // Spent: made against a threat that is no longer there. A quest-held pact waits for its quest.
        const bool againstSomething = al.againstPlayer || al.against != kNoOutfit;
        if (againstSomething && !al.held && al.origin != AllianceOrigin::Lore && !allianceBound(al) &&
            allyRng_.chance(R.spentChance * (2.0f - firm / 100.0f))) {
            breakAlliance(i, AllianceEnd::Spent);
            continue;
        }
        // An incident: a brawl, a killing, an insult. What divides them makes it likelier: an uneasy pact, old wrongs,
        // the same ground.
        const Relation& rel = relation(al.of, al.with);
        std::string hold;
        const bool sameGround = sharesGround(a, b, &hold);
        const float divides = (al.uneasy ? 1.0f : 0.0f) + std::min(2.0f, rel.grievance / 50.0f) + (sameGround ? 0.5f : 0.0f);
        const float weak = 1.0f - firm / 100.0f;
        if (!allyRng_.chance(R.incidentChance * weak * weak * (1.0f + divides) * settings_.allianceChanceScale)) continue;
        al.strain += allyRng_.range(R.incidentStrain[0], R.incidentStrain[1]);
        Relation& r = relation(al.of, al.with);
        r.value = std::max(-100.0f, r.value - 4.0f);
        r.grievance += 3;
        if (hold.empty() && !a.holds.empty()) hold = a.holds.front();
        static const char* kSparks[]{ "a brawl over a woman", "a man knifed over dice", "an insult to a banner", "a dispute over spoils", "a sentry shot in the dark" };
        const std::string spark = kSparks[allyRng_.range(0, static_cast<int>(std::size(kSparks)) - 1)];
        const float left = al.strength - al.strain;
        const bool known = !al.secret || al.revealed;
        if (!al.held && left < R.fragileBelow && allyRng_.chance(1.0f - std::max(0.0f, left) / R.fragileBelow)) {
            breakAlliance(i, AllianceEnd::FallingOut, kNoOutfit,
                          known ? cap(std::format("{} between men of {} and {}{}: the pact between them is broken.", cap(spark), a.name, b.name,
                                                  hold.empty() ? std::string{} : " in " + hold))
                                : std::string{});
            continue;
        }
        if (known && allyRng_.chance(historyMode_ ? 0.2f : 0.5f))
            log(EventKind::Feud,
                cap(std::format("{} between men of {} and {}{}. Their {} holds, for now.", cap(spark), a.name, b.name, hold.empty() ? std::string{} : " in " + hold,
                                al.origin == AllianceOrigin::Quest ? "truce" : "pact")),
                {}, a.id, b.id, hold);
    }
}

// A game quest's stage (alliances.json questEvents), once each.
void World::allianceQuestStage(const std::string& quest, int stage) {
    if (!data_.alliances.loaded || !settings_.alliancesEnabled) return;
    for (const auto& e : data_.alliances.questEvents) {
        if (e.quest != quest || (e.orLater ? stage < e.stage : stage != e.stage)) continue;
        const std::string tag = std::format("{}:{}", e.quest, e.stage);
        if (std::ranges::find(allianceQuestsDone_, tag) != allianceQuestsDone_.end()) continue;
        allianceQuestsDone_.push_back(tag);
        Outfit* a = outfitByKey(e.a);
        Outfit* b = outfitByKey(e.b);
        Outfit* x = outfitByKey(e.against);
        auto matches = [&](const Alliance& al) {
            if (a && b) return al.involves(a->id) && al.involves(b->id);
            if (a) return al.involves(a->id);
            return x && al.against == x->id;
        };
        switch (e.effect) {
        case AllianceQuestEvent::Effect::Pact: {
            if (!a || !b || !a->present() || !b->present()) break;
            if (Alliance* al = allianceBetween(a->id, b->id)) {  // already allied: the quest binds them tighter
                al->strength = std::min(100.0f, al->strength + e.strength / 2);
                al->held = al->held || e.holds;
                break;
            }
            for (auto& w : wars_)
                if (w.running() && ((w.attacker == a->id && w.defender == b->id) || (w.attacker == b->id && w.defender == a->id))) endWar(w, e.text.empty() ? tag : e.text);
            std::erase_if(allianceBreaks_, [&](const AllianceBreak& br) { return (br.a == a->id && br.b == b->id) || (br.a == b->id && br.b == a->id); });
            AllianceTerms t;
            t.origin = AllianceOrigin::Quest;
            t.tier = e.tier;
            t.force = e.force;
            t.against = x ? x->id : kNoOutfit;
            t.cause = affinity(a->id, b->id).bestCause;
            t.strength = e.strength;
            t.uneasy = true;
            t.held = e.holds;
            t.quest = tag;
            t.text = e.text;
            formAlliance(a->id, b->id, t);
            break;
        }
        case AllianceQuestEvent::Effect::End: {
            bool first = true;
            for (std::size_t i = alliances_.size(); i-- > 0;) {
                if (!matches(alliances_[i])) continue;
                const Alliance& al = alliances_[i];
                // Both lore leaders alive: the war this pact paused isn't decided, and it starts again.
                bool undecided = true;
                if (e.whileLoreLeaders)
                    for (OutfitId o : { al.of, al.with }) {
                        const Outfit& side = outfits_[o];
                        const Person* l = person(side.leader);
                        if (side.loreLeader.empty() || !side.present() || !l || !l->alive || l->first != side.loreLeader) undecided = false;
                    }
                const std::string text = first ? (undecided || e.elseText.empty() ? e.text : e.elseText) : std::string{};
                const float turn = !undecided ? 0.0f : e.turn;
                breakAlliance(i, AllianceEnd::Spent, kNoOutfit, text, true, turn, undecided ? e.turnText : std::string{});
                first = false;
            }
            break;
        }
        case AllianceQuestEvent::Effect::Strain:
        case AllianceQuestEvent::Effect::Firm: {
            const float sign = e.effect == AllianceQuestEvent::Effect::Strain ? 1.0f : -1.0f;
            bool told = false;
            for (auto& al : alliances_) {
                if (!matches(al)) continue;
                if (sign > 0) al.strain += e.strength;
                else {
                    al.strength = std::min(100.0f, al.strength + e.strength);
                    al.trust = std::min(100.0f, al.trust + e.strength / 2);
                }
                if (!told && !e.text.empty()) log(EventKind::Alliance, e.text, {}, al.of, al.with, {}, true);
                told = true;
            }
            break;
        }
        }
    }
}

void World::allianceEnvoys() {
    const AllianceData& d = data_.alliances;
    const AllianceRules& R = d.rules;
    for (auto& o : outfits_) {
        if (!o.present() || o.lastStand() || maxAllies(o) == 0) continue;
        if (static_cast<int>(alliesOf(o.id).size()) >= maxAllies(o)) continue;
        auto st = d.outfits.find(o.key);
        const float diplomacy = st != d.outfits.end() ? st->second.diplomacy : 1.0f;
        if (!allyRng_.chance(R.envoyChance * diplomacy * temperTalks(person(o.leader)) * settings_.allianceChanceScale)) continue;
        std::vector<OutfitId> pool;
        std::vector<float> weight;
        std::vector<Affinity> why;
        for (const auto& x : outfits_) {
            if (x.id == o.id || !allianceBlock(o.id, x.id).empty()) continue;
            const Affinity f = affinity(o.id, x.id);
            pool.push_back(x.id);
            weight.push_back(std::max(1.0f, f.total - R.threshold + 5.0f));
            why.push_back(f);
        }
        if (pool.empty()) continue;
        const std::size_t k = allyRng_.weighted(weight);
        Outfit& x = outfits_[pool[k]];
        const Affinity& f = why[k];
        auto sx = d.outfits.find(x.key);
        const float theirs = sx != d.outfits.end() ? sx->second.diplomacy : 1.0f;
        const float yes = std::clamp((f.total - R.threshold) / R.acceptScale, 0.15f, 0.9f) * temperTalks(person(x.leader)) * std::sqrt(std::max(0.1f, theirs));
        if (!allyRng_.chance(std::min(0.95f, yes))) {
            allianceBreaks_.push_back({ o.id, x.id, now_ + days(R.refusedCooldownDays), AllianceEnd::Refused });
            if (!historyMode_ && allyRng_.chance(0.35f))
                log(EventKind::Alliance, cap(std::format("{} sent envoys to {}, and were turned away.", o.name, x.name)), {}, o.id, x.id);
            continue;
        }
        AllianceTerms t;
        t.origin = AllianceOrigin::Envoys;
        t.tier = f.total >= R.allianceAt && !f.uneasy ? AllianceTier::Alliance : AllianceTier::Pact;
        t.cause = f.bestCause;
        formAlliance(o.id, x.id, t);
    }
}

void World::allianceCommonEnemies() {
    const AllianceRules& R = data_.alliances.rules;
    // Who threatens whom: an attacker at war, or a rising power (expanding, strong, on three holds or more).
    std::vector<std::pair<OutfitId, OutfitId>> threats;  // (threat, threatened)
    for (const auto& w : wars_)
        if (w.running()) threats.emplace_back(w.attacker, w.defender);
    for (const auto& x : outfits_) {
        if (!x.present() || x.agenda != Agenda::Expand || x.holds.size() < 3 || x.men < 35) continue;
        for (const auto& d : outfits_)
            if (d.id != x.id && d.present() && relationValue(d.id, x.id) <= -40 && sharesGround(d, x, nullptr)) threats.emplace_back(x.id, d.id);
    }
    for (const auto& [xId, dId] : threats) {
        if (!allyRng_.chance(0.03f * settings_.allianceChanceScale)) continue;
        const Outfit& x = outfits_[xId];
        Outfit& d = outfits_[dId];
        if (!d.present() || d.lastStand() || maxAllies(d) == 0) continue;
        // A dire threat (a foe half again as strong) makes stranger bedfellows still: necessity, not friendship.
        const bool dire = static_cast<float>(strength(x)) >= R.direRatio * static_cast<float>(std::max(1, strength(d)));
        const float relief = dire ? R.necessityRelief : R.commonEnemyRelief;
        std::vector<OutfitId> pool;
        for (const auto& b : outfits_) {
            if (b.id == xId || b.id == dId || relationValue(b.id, xId) > -40) continue;
            if (allianceBlock(dId, b.id, relief).empty()) pool.push_back(b.id);
        }
        if (pool.empty()) continue;
        const OutfitId bId = allyRng_.pick(pool);
        const Affinity f = affinity(dId, bId);
        AllianceTerms t;
        t.origin = dire && f.total < R.threshold ? AllianceOrigin::Necessity : AllianceOrigin::CommonEnemy;
        t.tier = f.total >= R.allianceAt && !f.uneasy && t.origin != AllianceOrigin::Necessity ? AllianceTier::Alliance : AllianceTier::Pact;
        t.cause = f.bestCause;
        t.against = x.id;
        t.relief = relief;
        formAlliance(dId, bId, t);
    }
}

void World::noteDefeat(OutfitId loser, OutfitId winner) {
    if (loser == kNoOutfit || loser == winner) return;
    outfitDefeats_.push_back({ loser, winner, now_ });
    if (outfitDefeats_.size() > 64) outfitDefeats_.erase(outfitDefeats_.begin());
}

void World::allianceSharedDefeats() {
    const AllianceRules& R = data_.alliances.rules;
    // Each victor's distinct victims (a dragon raiding the same hold ten times is one defeat for this).
    std::map<OutfitId, std::vector<OutfitId>> beaten;
    for (const OutfitDefeat& d : outfitDefeats_) {
        if (d.winner == kNoOutfit) continue;
        auto& v = beaten[d.winner];
        if (std::ranges::find(v, d.loser) == v.end()) v.push_back(d.loser);
    }
    for (const auto& [winner, losers] : beaten) {
        const Outfit* w = outfit(winner);
        const bool raiders = w && (w->kind == OutfitKind::Brood || w->kind == OutfitKind::Horde);  // dragons: a dire threat
        const float relief = raiders ? R.necessityRelief : R.commonEnemyRelief;
        for (std::size_t i = 0; i < losers.size(); ++i)
            for (std::size_t j = i + 1; j < losers.size(); ++j) {
                if (!allyRng_.chance(0.05f * settings_.allianceChanceScale)) continue;
                if (!allianceBlock(losers[i], losers[j], relief).empty()) continue;
                const Affinity f = affinity(losers[i], losers[j]);
                AllianceTerms t;
                t.origin = raiders && f.total < R.threshold ? AllianceOrigin::Necessity : AllianceOrigin::SharedDefeat;
                t.tier = f.total >= R.allianceAt && !f.uneasy && t.origin != AllianceOrigin::Necessity ? AllianceTier::Alliance : AllianceTier::Pact;
                t.cause = f.bestCause;
                t.against = winner;
                t.relief = relief;
                formAlliance(losers[j], losers[i], t);
            }
    }
}

void World::notePlayerHit(OutfitId o) {
    if (o == kNoOutfit) return;
    auto& [count, last] = playerHits_[o];
    ++count;
    last = now_;
}

void World::alliancePlayerThreat() {
    if (historyMode_) return;  // the player isn't here yet
    const AllianceRules& R = data_.alliances.rules;
    std::vector<OutfitId> hit;
    for (const auto& [o, h] : playerHits_)
        if (h.first >= 3 && outfits_[o].present() && outfits_[o].playerHeat >= 35) hit.push_back(o);
    for (std::size_t i = 0; i < hit.size(); ++i)
        for (std::size_t j = i + 1; j < hit.size(); ++j) {
            if (!allyRng_.chance(0.06f * settings_.allianceChanceScale)) continue;
            if (!allianceBlock(hit[i], hit[j], R.playerThreatRelief).empty()) continue;
            const Affinity f = affinity(hit[i], hit[j]);
            AllianceTerms t;
            t.origin = AllianceOrigin::PlayerThreat;
            t.tier = f.total >= R.allianceAt && !f.uneasy ? AllianceTier::Alliance : AllianceTier::Pact;
            t.cause = f.bestCause;
            t.againstPlayer = true;
            t.relief = R.playerThreatRelief;
            const OutfitId asker = outfits_[hit[i]].playerHeat >= outfits_[hit[j]].playerHeat ? hit[i] : hit[j];
            formAlliance(asker, asker == hit[i] ? hit[j] : hit[i], t);
        }
}

// ---- what allies do for each other -------------------------------------------------------------------------------------

void World::allianceWarAid() {
    const AllianceData& d = data_.alliances;
    const AllianceRules& R = d.rules;
    auto stance = [&](const Outfit& o, const std::string& cause) {
        auto it = d.outfits.find(o.key);
        if (it == d.outfits.end()) return 0;
        auto c = it->second.causes.find(cause);
        return c == it->second.causes.end() ? 0 : c->second;
    };
    for (std::size_t wi = 0; wi < wars_.size(); ++wi) {
        if (!wars_[wi].running()) continue;
        const WarId wid = wars_[wi].id;
        for (int side = 0; side < 2; ++side) {
            const OutfitId sId = side ? wars_[wi].defender : wars_[wi].attacker;
            const OutfitId eId = side ? wars_[wi].attacker : wars_[wi].defender;
            for (std::size_t i = alliances_.size(); i-- > 0;) {
                if (i >= alliances_.size()) continue;
                Alliance& al = alliances_[i];
                if (!al.involves(sId) || al.askedWar == wid || !allyRng_.chance(R.askChance)) continue;
                Outfit& s = outfits_[sId];
                Outfit& e = outfits_[eId];
                Outfit& y = outfits_[al.other(sId)];
                if (!y.present() || y.id == eId) continue;
                al.askedWar = wid;
                if (warBetween(y.id, eId)) continue;  // already fighting them
                // An uneasy pact is about one enemy: it doesn't stretch to every fight.
                if (al.tier == AllianceTier::Pact) {
                    const bool theirFight = al.against == eId || (!al.cause.empty() && stance(e, al.cause) * stance(s, al.cause) < 0);
                    if (!theirFight) continue;
                }
                float yes = R.willing[tierIndex(al.tier)] * temperSends(person(y.leader));
                if (relationValue(y.id, eId) > 20) yes *= 0.25f;
                if (y.supplies < 25) yes *= 0.5f;
                if (y.lastStand()) yes = 0;
                if (y.men < 6) yes *= 0.3f;
                const std::string hold = wars_[wi].hold;
                if (allyRng_.chance(yes)) {
                    const int men = std::clamp(y.men / 5, 1, 8);
                    y.men -= men;
                    s.men += men;
                    Relation& ye = relation(y.id, eId);
                    ye.value = std::max(-100.0f, ye.value - 12);
                    ye.grievance += 4;
                    al.trust = std::min(100.0f, al.trust + 8);
                    (al.of == y.id ? al.aidOf : al.aidWith) += 1;
                    revealAlliance(al);
                    log(EventKind::Alliance, cap(std::format("{} sent {} men to fight beside their allies {} against {} in {}.", y.name, men, s.name, e.name, hold)), {},
                        y.id, sId, hold);
                    const bool locked = !y.storyWar.empty() && y.storyWar == e.storyWar;
                    if (al.tier == AllianceTier::Sworn && !locked && ye.value <= -40 && y.supplies >= 25 && allyRng_.chance(R.joinWarChance * warWeariness(y.id))) {
                        startWar(y.id, eId, hold);
                        log(EventKind::Alliance, cap(std::format("{} are at war with {} now too: an oath is an oath.", y.name, e.name)), {}, y.id, eId, hold);
                    }
                } else {
                    al.trust -= al.tier == AllianceTier::Sworn ? 35.0f : 22.0f;
                    relation(sId, y.id).value -= 8;
                    if (historyMode_ && al.origin == AllianceOrigin::Lore) al.trust = std::max(al.trust, 1.0f);  // canon until the player arrives
                    if (al.trust <= 0) {
                        breakAlliance(i, AllianceEnd::Refused, y.id);  // the break is the chronicle line
                    } else if ((!al.secret || al.revealed) && allyRng_.chance(historyMode_ ? 0.25f : 0.6f)) {
                        log(EventKind::Alliance, cap(std::format("{} would not send a man to help {} against {}.", y.name, s.name, e.name)), {}, y.id, sId, hold);
                    }
                }
            }
        }
    }
}

void World::allianceStandAid() {
    const AllianceRules& R = data_.alliances.rules;
    for (std::size_t i = alliances_.size(); i-- > 0;) {
        Alliance& al = alliances_[i];
        for (int side = 0; side < 2; ++side) {
            Outfit& s = outfits_[side ? al.with : al.of];
            Outfit& y = outfits_[side ? al.of : al.with];
            if (!y.present() || y.lastStand() || !s.alive) continue;
            // Cornered: allies send men to the last stand (an uneasy pact doesn't stretch that far).
            if (s.lastStand() && al.aidedStand != s.fate.since) {
                if (al.tier == AllianceTier::Pact) {
                    al.aidedStand = s.fate.since;
                    al.trust -= 10;
                    continue;
                }
                if (!allyRng_.chance(R.standAidChance)) continue;
                al.aidedStand = s.fate.since;
                const int men = std::clamp(y.men / 6, 2, 6);
                const int coin = std::min(400, y.money / 5);
                y.men = std::max(0, y.men - men);
                s.men += men;
                y.money -= coin;
                s.money += coin;
                (al.of == y.id ? al.aidOf : al.aidWith) += 1;
                al.trust = std::min(100.0f, al.trust + 10);
                revealAlliance(al);
                const std::string where = s.fate.lastCamp.empty() ? std::string{ "gone to ground" } : std::format("cornered at {}", s.fate.lastCamp);
                log(EventKind::Alliance,
                    cap(std::format("{} sent {} men to {}, {}. Whoever means to finish {} will have to go through them too.", y.name, men, s.name, where, s.name)), {}, y.id,
                    s.id, s.holds.empty() ? std::string{} : s.holds.front(), true);
                continue;
            }
            if (al.tier == AllianceTier::Pact) continue;
            // An empty strongbox: a rich ally opens its own.
            if (s.money < 150 && y.money > 900 && now_ - al.lastCoin >= days(20) && allyRng_.chance(R.coinAidChance)) {
                const int coin = std::min(400, y.money / 4);
                y.money -= coin;
                s.money += coin;
                if (y.supplies > 50 && s.supplies < 40) {
                    y.supplies -= 10;
                    s.supplies += 10;
                }
                al.lastCoin = now_;
                al.trust = std::min(100.0f, al.trust + 4);
                (al.of == y.id ? al.aidOf : al.aidWith) += 1;
                if (!al.secret) log(EventKind::Alliance, cap(std::format("{} opened their strongbox to {}: {} septims.", y.name, s.name, coin)), {}, y.id, s.id);
                continue;
            }
            // No camp left: a sworn ally gives one of its own (never its strongbox or its stores).
            if (al.tier == AllianceTier::Sworn && allyRng_.chance(R.campShareChance)) {
                int mine = 0, theirs = 0;
                for (const auto& c : camps_) {
                    mine += c.holder == s.id;
                    theirs += c.holder == y.id;
                }
                if (mine > 0 || theirs < 2) continue;
                for (auto& c : camps_) {
                    if (c.holder != y.id || c.treasury || c.supplies || c.clearedUntil > now_ || !canHold(s.id, c)) continue;
                    c.formerHolder = y.id;
                    c.holder = s.id;
                    c.knowers.clear();
                    if (!c.hold.empty() && std::ranges::find(s.holds, c.hold) == s.holds.end()) s.holds.push_back(c.hold);
                    ensureCampDuties();
                    al.trust = std::min(100.0f, al.trust + 5);
                    log(EventKind::Alliance, cap(std::format("{} gave {} to their sworn allies {}, who had nowhere left.", y.name, c.name, s.name)), {}, y.id, s.id, c.hold);
                    break;
                }
            }
        }
    }
}

// ---- the player and the allies -----------------------------------------------------------------------------------------

void World::alliesHearOfPlayer(OutfitId victim, float heat) {
    if (heat <= 0 || !settings_.alliancesEnabled) return;
    const AllianceRules& R = data_.alliances.rules;
    for (auto& al : alliances_) {
        if (!al.involves(victim)) continue;
        Outfit& y = outfits_[al.other(victim)];
        if (!y.present()) continue;
        const float share = R.heatShare[tierIndex(al.tier)] * settings_.allianceHeatScale * (al.againstPlayer ? 1.5f : 1.0f);
        const float add = heat * share;
        y.playerHeat = std::min(100.0f, y.playerHeat + add);
        if (!historyMode_ && add >= 1.0f && now_ - al.lastWord >= days(5) && (!al.secret || al.revealed)) {
            al.lastWord = now_;
            log(EventKind::Alliance, cap(std::format("{} passed word of you to their allies, {}.", outfits_[victim].name, y.name)), {}, victim, y.id, {}, true);
        }
    }
}

void World::shapeAlliedEncounter(EncounterRequest& req) {
    if (!settings_.alliancesEnabled || !settings_.allianceJointCrews || alliances_.empty()) return;
    switch (req.kind) {
    case EncounterKind::RoadAmbush: case EncounterKind::Tailing: case EncounterKind::CampByRoad: case EncounterKind::Sniper:
    case EncounterKind::TownGrudge: case EncounterKind::Warband: case EncounterKind::BountyHunters: break;
    default: return;
    }
    if (req.targetFollower != kNoFollower || req.outfit == kNoOutfit) return;
    const AllianceRules& R = data_.alliances.rules;
    auto taken = [&](PersonId id) { return id == req.lead || std::ranges::find(req.crew, id) != req.crew.end(); };
    Person* lead = person(req.lead);
    // A nemesis rides out: one from an allied outfit who hates the player as much may ride with him.
    if (lead && lead->nemesis) {
        std::vector<PersonId> pool;
        std::vector<float> weight;
        for (auto& al : alliances_) {
            if (!al.involves(req.outfit)) continue;
            const OutfitId other = al.other(req.outfit);
            if (!outfits_[other].present()) continue;
            for (PersonId id : sortedIds(people_)) {  // id order: a loaded world walks it the same (world.h)
                const auto& p = people_.at(id);
                if (p.outfit != other || !p.nemesis || !p.active() || p.crippled || p.hate < Hate::Vengeful || taken(id) || untouchable(p)) continue;
                pool.push_back(id);
                weight.push_back((1.0f + static_cast<float>(p.hate)) * (al.tier == AllianceTier::Sworn ? 1.5f : 1.0f));
            }
        }
        if (!pool.empty() && allyRng_.chance(R.jointNemesisChance)) {
            Person& m = people_.at(pool[allyRng_.weighted(weight)]);
            req.crew.insert(req.crew.begin(), m.id);
            ++m.encounters;
            if (Alliance* al = allianceBetween(req.outfit, m.outfit)) revealAlliance(*al);
            req.reason += std::format(", and {} of {} rides with him", m.displayName(), outfits_[m.outfit].name);
            log(EventKind::Alliance,
                cap(std::format("{} of {} and {} of {} ride together: their outfits are allies, and both want you dead.", lead->displayName(), outfits_[req.outfit].name,
                                m.displayName(), outfits_[m.outfit].name)),
                { lead->id, m.id }, req.outfit, m.outfit, {}, true);
            return;
        }
    }
    // A warband: an ally that also wants the player sends a few of its own.
    if (req.kind != EncounterKind::Warband || !allyRng_.chance(R.jointCrewChance)) return;
    for (auto& al : alliances_) {
        if (!al.involves(req.outfit)) continue;
        Outfit& y = outfits_[al.other(req.outfit)];
        if (!y.present() || y.playerHeat < 30 || y.kind == OutfitKind::Brood) continue;
        int sent = 0;
        const int want = al.tier == AllianceTier::Pact ? 1 : 2;
        for (PersonId id : roster(y.id)) {
            if (sent >= want || req.crew.size() >= 8) break;
            const Person& p = people_.at(id);
            if (p.tier != Tier::Soldier || taken(id)) continue;
            req.crew.push_back(id);
            ++sent;
        }
        if (sent == 0) continue;
        revealAlliance(al);
        req.reason += std::format(", with men of {}", y.name);
        log(EventKind::Alliance, cap(std::format("{} rode out with men of {}, their allies.", outfits_[req.outfit].name, y.name)), {}, req.outfit, y.id, {}, true);
        return;
    }
}

void World::alliesMournLeader(const Person& dead, const Outfit& o) {
    if (!settings_.alliancesEnabled) return;
    const AllianceRules& R = data_.alliances.rules;
    for (auto& al : alliances_) {
        if (!al.involves(o.id) || al.tier == AllianceTier::Pact) continue;
        Outfit& y = outfits_[al.other(o.id)];
        if (!y.present() || y.lastStand()) continue;
        y.playerHeat = std::min(100.0f, y.playerHeat + 15);
        if (!allyRng_.chance(R.avengerChance * (al.tier == AllianceTier::Sworn ? 1.3f : 1.0f))) continue;
        std::vector<PersonId> pool;
        for (PersonId id : roster(y.id))
            if (id != y.leader && !untouchable(people_.at(id))) pool.push_back(id);
        if (pool.empty()) continue;
        std::ranges::sort(pool, [&](PersonId a, PersonId b) {
            auto score = [&](const Person& p) {
                return (p.temper == Temper::Hothead || p.temper == Temper::Proud || p.temper == Temper::Loyal ? 10 : 0) + (p.temper == Temper::Coward ? -10 : 0) -
                       static_cast<int>(p.tier);
            };
            return score(people_.at(a)) > score(people_.at(b));
        });
        Person& av = people_.at(pool.front());
        av.metPlayer = true;
        av.grudge = std::max(av.grudge, rules::breakingPoint(av.temper) + 40);
        av.story.push_back({ dateOf(now_).year, std::format("Swore to avenge {} of {}, sworn friend of {}.", dead.displayName(), o.name, y.name) });
        updateHate(av);
        revealAlliance(al);
        log(EventKind::Alliance, cap(std::format("{} of {} swore to avenge {}, who led their allies {}.", av.displayName(), y.name, dead.displayName(), o.name)),
            { av.id, dead.id }, y.id, o.id, {}, true);
    }
}

void World::alliesAvengeWipeout(Outfit& o, const std::vector<PersonId>& survivors, bool fled) {
    if (!settings_.alliancesEnabled) return;
    for (std::size_t i = alliances_.size(); i-- > 0;) {
        Alliance& al = alliances_[i];
        if (!al.involves(o.id)) continue;
        Outfit& y = outfits_[al.other(o.id)];
        if (!y.present()) {
            breakAlliance(i, AllianceEnd::Fell);
            continue;
        }
        const int t = tierIndex(al.tier);
        y.playerHeat = std::min(100.0f, y.playerHeat + 20.0f + 10.0f * static_cast<float>(t));
        y.regard = std::max(-100.0f, y.regard - 15.0f);
        // One of theirs swears vengeance; the firmer the alliance, the likelier.
        std::string avengerName;
        static constexpr float kSwear[]{ 0.2f, 0.55f, 0.85f };
        if (allyRng_.chance(kSwear[t])) {
            std::vector<PersonId> pool;
            for (PersonId id : roster(y.id))
                if (id != y.leader && !untouchable(people_.at(id))) pool.push_back(id);
            if (!pool.empty()) {
                Person& av = people_.at(pickAvenger(pool));
                av.metPlayer = true;
                av.grudge = std::max(av.grudge, rules::breakingPoint(av.temper) + 45);
                av.story.push_back({ dateOf(now_).year, std::format("Swore vengeance for {}, allies of {}, on the one who {} them.", o.name, y.name, fled ? "drove out" : "wiped out") });
                updateHate(av);
                avengerName = av.displayName();
            }
        }
        // Survivors who quit find refuge with a true ally.
        int taken = 0;
        if (!fled && al.tier != AllianceTier::Pact) {
            for (PersonId id : survivors) {
                if (taken >= 2) break;
                Person& p = people_.at(id);
                if (!p.alive || !p.quit) continue;
                p.quit = false;
                p.outfit = y.id;
                p.tier = Tier::Soldier;
                p.metPlayer = true;
                p.grudge = std::max(p.grudge, rules::breakingPoint(p.temper) + 10);
                p.story.push_back({ dateOf(now_).year, std::format("Found refuge with {} after the fall of {}.", y.name, o.name) });
                updateHate(p);
                ++taken;
            }
        }
        revealAlliance(al);
        std::string text = std::format("{} mourn their allies, {}.", y.name, o.name);
        if (!avengerName.empty()) text += std::format(" {} has sworn to make you pay.", avengerName);
        if (taken > 0) text += std::format(" {} of {}'s survivors found refuge with them.", taken == 1 ? "One" : "Two", o.name);
        log(EventKind::Alliance, cap(text), {}, y.id, o.id, {}, true);
        breakAlliance(i, AllianceEnd::Fell);
    }
}

World::TurnResult World::turnAlly(OutfitId targetId, OutfitId allyId, int gold) {
    TurnResult res;
    Alliance* al = allianceBetween(targetId, allyId);
    Outfit* target = outfit(targetId);
    Outfit* ally = outfit(allyId);
    if (!al || !target || !ally || gold <= 0) {
        res.refund = std::max(0, gold);
        res.text = "There is no such alliance to break.";
        return res;
    }
    const Person* l = person(target->leader);
    const Temper temper = l ? l->temper : Temper::Cold;
    // The proud and the loyal don't sell a sworn word.
    if (al->tier == AllianceTier::Sworn && (temper == Temper::Proud || temper == Temper::Loyal)) {
        res.insulted = true;
        res.refund = gold;
        target->playerHeat = std::min(100.0f, target->playerHeat + 5);
        res.text = std::format("{} sent your gold back with a curse: their word to {} is not for sale.", cap(target->name), ally->name);
        log(EventKind::Alliance, res.text, {}, targetId, allyId, {}, true);
        return res;
    }
    // A weak, uneasy pact comes cheap; a firm alliance costs a fortune.
    float price = 600.0f * static_cast<float>(tierIndex(al->tier) + 1) * (0.5f + std::clamp(al->strength - al->strain, 0.0f, 100.0f) / 100.0f);
    switch (temper) {
    case Temper::Greedy: price *= 0.5f; break;
    case Temper::Drifter: price *= 0.7f; break;
    case Temper::Loyal: price *= 2.5f; break;
    case Temper::Proud: price *= 2.0f; break;
    default: break;
    }
    price = std::max(150.0f, price - target->regard * 5.0f);
    if (static_cast<float>(gold) >= price) {
        target->money += gold;
        target->regard = std::min(100.0f, target->regard + 10);
        res.broke = true;
        const std::size_t idx = static_cast<std::size_t>(al - alliances_.data());
        res.text = std::format("{} took your gold and broke with {}.", cap(target->name), ally->name);
        breakAlliance(idx, AllianceEnd::Turned, targetId, res.text, true);
        return res;
    }
    if (static_cast<float>(gold) >= price * 0.5f) {
        target->money += gold;
        al->trust -= 30.0f * static_cast<float>(gold) / price;
        res.text = std::format("{} kept your gold and gave no answer. Their friendship with {} is not what it was.", cap(target->name), ally->name);
        if (al->trust <= 0) {
            res.broke = true;
            breakAlliance(static_cast<std::size_t>(al - alliances_.data()), AllianceEnd::Turned, targetId, std::format("{} have broken with {}.", cap(target->name), ally->name), true);
        }
        return res;
    }
    res.refund = gold;
    res.text = std::format("{} sent your gold back. It would take a great deal more than that.", cap(target->name));
    return res;
}

// ---- saves -------------------------------------------------------------------------------------------------------------

void World::alliancesToJson(json& root) const {
    json list = json::array();
    for (const auto& a : alliances_) {
        const Outfit* x = outfit(a.of);
        const Outfit* y = outfit(a.with);
        const Outfit* vs = outfit(a.against);
        if (!x || !y) continue;
        list.push_back({ { "of", x->key }, { "with", y->key }, { "by", a.by }, { "delta", a.delta }, { "since", a.since }, { "tied", a.outfitTied },
                         { "tier", static_cast<int>(a.tier) }, { "origin", static_cast<int>(a.origin) }, { "cause", a.cause }, { "against", vs ? vs->key : std::string{} },
                         { "vsPlayer", a.againstPlayer }, { "secret", a.secret }, { "revealed", a.revealed }, { "trust", a.trust }, { "lOf", a.leaderOf },
                         { "lWith", a.leaderWith }, { "aidOf", a.aidOf }, { "aidWith", a.aidWith }, { "war", a.askedWar }, { "stand", a.aidedStand },
                         { "coin", a.lastCoin }, { "word", a.lastWord }, { "strength", a.strength }, { "strain", a.strain }, { "uneasy", a.uneasy },
                         { "feudBelow", a.feudBelow }, { "quest", a.quest }, { "held", a.held } });
    }
    json breaks = json::array();
    for (const auto& b : allianceBreaks_) {
        const Outfit* x = outfit(b.a);
        const Outfit* y = outfit(b.b);
        if (x && y) breaks.push_back({ x->key, y->key, b.until, static_cast<int>(b.why) });
    }
    json defeats = json::array();
    for (const auto& d : outfitDefeats_) {
        const Outfit* x = outfit(d.loser);
        const Outfit* y = outfit(d.winner);
        if (x) defeats.push_back({ x->key, y ? y->key : std::string{}, d.hour });
    }
    json hits = json::array();
    for (const auto& [o, h] : playerHits_)
        if (const Outfit* x = outfit(o)) hits.push_back({ x->key, h.first, h.second });
    root["alliances"] = { { "list", list }, { "breaks", breaks }, { "defeats", defeats }, { "hits", hits }, { "rng", { allyRng_.state(), allyRng_.inc() } },
                           { "questsDone", allianceQuestsDone_ } };
}

void World::alliancesFromJson(const json& root) {
    alliances_.clear();
    allianceBreaks_.clear();
    outfitDefeats_.clear();
    playerHits_.clear();
    allianceQuestsDone_.clear();
    auto it = root.find("alliances");
    if (it == root.end() || !it->is_object()) {
        seedAlliances();  // a save from before alliances: the lore's pacts stand
        return;
    }
    const json& j = *it;
    if (auto r = j.find("rng"); r != j.end() && r->is_array() && r->size() == 2) allyRng_.restore((*r)[0].get<std::uint64_t>(), (*r)[1].get<std::uint64_t>());
    auto id = [&](const json& v) {
        const Outfit* o = v.is_string() ? outfitByKey(v.get<std::string>()) : nullptr;
        return o ? o->id : kNoOutfit;
    };
    for (const auto& a : j.value("list", json::array())) {
        Alliance al;
        al.of = id(a.value("of", json{}));
        al.with = id(a.value("with", json{}));
        if (al.of == kNoOutfit || al.with == kNoOutfit || al.of == al.with || allied(al.of, al.with)) continue;
        al.by = a.value("by", kNoPerson);
        al.delta = a.value("delta", 0.0f);
        al.since = a.value("since", std::int64_t{ 0 });
        al.outfitTied = a.value("tied", true);
        al.tier = static_cast<AllianceTier>(std::clamp(a.value("tier", 0), 0, 2));
        al.origin = static_cast<AllianceOrigin>(std::clamp(a.value("origin", 0), 0, static_cast<int>(AllianceOrigin::Quest)));
        al.cause = a.value("cause", "");
        al.against = id(a.value("against", json{}));
        al.againstPlayer = a.value("vsPlayer", false);
        al.secret = a.value("secret", false);
        al.revealed = a.value("revealed", false);
        al.trust = a.value("trust", 50.0f);
        al.leaderOf = a.value("lOf", kNoPerson);
        al.leaderWith = a.value("lWith", kNoPerson);
        al.aidOf = a.value("aidOf", 0);
        al.aidWith = a.value("aidWith", 0);
        al.askedWar = a.value("war", WarId{ 0 });
        al.aidedStand = a.value("stand", Alliance::kNever);
        al.lastCoin = a.value("coin", Alliance::kNever);
        al.lastWord = a.value("word", Alliance::kNever);
        al.strength = a.value("strength", al.trust);
        al.strain = a.value("strain", 0.0f);
        al.uneasy = a.value("uneasy", false);
        al.feudBelow = a.value("feudBelow", -45.0f);
        al.quest = a.value("quest", "");
        al.held = a.value("held", false);
        alliances_.push_back(std::move(al));
    }
    for (const auto& b : j.value("breaks", json::array())) {
        const OutfitId x = id(b.at(0)), y = id(b.at(1));
        if (x != kNoOutfit && y != kNoOutfit) allianceBreaks_.push_back({ x, y, b.at(2).get<std::int64_t>(), static_cast<AllianceEnd>(std::clamp(b.at(3).get<int>(), 0, static_cast<int>(AllianceEnd::FallingOut))) });
    }
    for (const auto& d : j.value("defeats", json::array())) {
        const OutfitId x = id(d.at(0));
        if (x != kNoOutfit) outfitDefeats_.push_back({ x, id(d.at(1)), d.at(2).get<std::int64_t>() });
    }
    for (const auto& h : j.value("hits", json::array())) {
        const OutfitId x = id(h.at(0));
        if (x != kNoOutfit) playerHits_[x] = { h.at(1).get<int>(), h.at(2).get<std::int64_t>() };
    }
    allianceQuestsDone_ = j.value("questsDone", std::vector<std::string>{});
}

}  // namespace gb
