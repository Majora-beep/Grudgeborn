// Interrogation and leads: a man at the player's mercy made to talk, and what he gives up becoming a quest with a
// place and a deadline (gb/intel.h, numbers in rules_intel.h).
//
// The plans are the sim's own scheduled things, read where they live: contracts his outfit carries out (world_jobs.cpp,
// resolved at their due hour), supply caravans and the rivals waiting for them (world_camps.cpp), the camp that keeps the
// outfit's coin or stores, the leader's bed for the next nights, and any planned event of gb/planned.h (its own kind of lead). A
// lead never changes when a plan happens: miss the window and the sim resolves it as it would have. Stop it in time and
// the plan fails there and then.
#include "gb/world.h"

#include "gb/calendar.h"
#include "rules_intel.h"

#include <algorithm>
#include <cmath>
#include <format>
#include <limits>
#include <nlohmann/json.hpp>

namespace gb {
namespace {

namespace R = rules::intel;
using json = nlohmann::json;

std::size_t ti(Temper t) { return std::min<std::size_t>(static_cast<std::size_t>(t), 6); }
const char* He(const Person& p) { return p.female ? "She" : "He"; }
const char* he(const Person& p) { return p.female ? "she" : "he"; }
const char* him(const Person& p) { return p.female ? "her" : "him"; }
const char* his(const Person& p) { return p.female ? "her" : "his"; }

std::string capital(std::string s) {
    if (!s.empty() && s[0] >= 'a' && s[0] <= 'z') s[0] = static_cast<char>(s[0] - 'a' + 'A');
    return s;
}

std::string ordinal(int n) {
    const int t = n % 100;
    const char* suf = (t >= 11 && t <= 13) ? "th" : n % 10 == 1 ? "st" : n % 10 == 2 ? "nd" : n % 10 == 3 ? "rd" : "th";
    return std::format("{}{}", n, suf);
}

std::string fillTarget(std::string brief, const std::string& target) {
    const auto at = brief.find("{target}");
    if (at != std::string::npos) brief.replace(at, 8, target);
    return brief;
}

// The hour a contract due at `due` is resolved: the first daily round at or after it (World::advanceTo).
std::int64_t resolvedAt(std::int64_t due) { return (due + kHoursPerDay - 1) / kHoursPerDay * kHoursPerDay; }

std::uint32_t mix(std::uint32_t a, std::uint32_t b) {
    std::uint32_t h = a * 2654435761u ^ (b + 0x9E3779B9u + (a << 6) + (a >> 2));
    h ^= h >> 15;
    h *= 2246822519u;
    h ^= h >> 13;
    return h;
}

bool hasKin(const Person& p, const std::unordered_map<PersonId, Person>& people) {
    for (const auto& b : p.bonds) {
        if (b.kind == BondKind::Friend || b.kind == BondKind::Rival) continue;
        auto it = people.find(b.other);
        if (it != people.end() && it->second.alive) return true;
    }
    return false;
}

// What he says, by temper. Talked and Lied read alike: the player can't tell a lie by the words.
constexpr std::string_view kTalkLines[7][2]{
    { "Damn you! All right, all right!", "Enough! I'll tell you." },
    { "...Fine. Take it, and choke on it.", "You want it? Have it. It changes nothing." },
    { "Spare me and I'll tell you something worth knowing.", "Very well. Listen carefully, I'll say it once." },
    { "Stop! I'll tell you, I'll tell you everything!", "Please! I'll talk, just don't hurt me!" },
    { "My life for what I know. A fair trade.", "All right. It was never worth dying for." },
    { "Forgive me, brothers...", "Gods forgive me. Here it is." },
    { "It's not worth dying for. Listen.", "Fine, fine. I owe them nothing." },
};
constexpr std::string_view kRefuseLines[7][2]{
    { "Go to Oblivion!", "I'll see you dead first!" },
    { "You'll get nothing from me.", "Do what you like. I won't talk." },
    { "No.", "You're wasting your time." },
    { "I can't! They'll kill me!", "Please, I don't know anything!" },
    { "Not for that price.", "My life isn't worth what they'd do to me." },
    { "I'll never betray them.", "My brothers would die for me. I'll do the same." },
    { "I don't know anything, I swear!", "Leave me be!" },
};
constexpr std::string_view kSpitLines[7]{
    "*spits* That's all you'll ever get from me.", "*spits* Kill me and be done.", "Do your worst. I've had worse.", "...",
    "Nothing you can pay or do will make me talk.", "*spits* I die with my brothers' secrets.", "Kill me, then. I'm done talking.",
};
constexpr std::string_view kNothingLine = "I'm nobody! They tell me nothing, I swear it!";

}  // namespace

std::string_view toString(PlanKind k) {
    static constexpr std::string_view n[]{ "Contract", "Caravan", "CaravanAmbush", "Treasury", "Supplies", "Leader", "Event" };
    return k < PlanKind::Count ? n[static_cast<int>(k)] : "?";
}
std::string_view toString(Pressure p) {
    static constexpr std::string_view n[]{ "Spare", "Threaten", "Hurt", "Kin" };
    return p < Pressure::Count ? n[static_cast<int>(p)] : "?";
}
std::string_view toString(TalkOutcome o) {
    static constexpr std::string_view n[]{ "Talked", "Lied", "Refused", "Spat", "Nothing" };
    return o < TalkOutcome::Count ? n[static_cast<int>(o)] : "?";
}
std::string_view toString(LeadState s) {
    static constexpr std::string_view n[]{ "Active", "Foiled", "Missed", "Empty", "Ambushed", "Moved", "Void" };
    return s < LeadState::Count ? n[static_cast<int>(s)] : "?";
}

// ---- who talks --------------------------------------------------------------------------------------------------

bool World::interrogable(const Person& p) const {
    if (!settings_.intel.enabled || !p.alive || p.quit || p.captive || !p.civilized() || untouchable(p)) return false;
    // Most of the land's bandits are in no outfit (data/outfits.json has only the gangs with a name): they can be asked too.
    if (const Outfit* o = outfit(p.outfit); o && (!o->alive || o->power())) return false;
    auto it = pressed_.find(p.id);
    return it == pressed_.end() || it->second.defeats != p.defeats || (!it->second.done && it->second.presses < R::kMaxPresses);
}

float World::talkChance(const Person& p, const InterrogationContext& ctx, int press) const {
    const std::size_t t = ti(p.temper);
    float c = R::kTalkBase[t];
    // How he is pressed.
    const auto how = static_cast<std::size_t>(std::min(ctx.how, Pressure::Kin));
    if (ctx.how == Pressure::Kin) {
        if (hasKin(p, people_)) c += R::kPressure[how][t] + (p.hasQuirk(QFamily) ? R::kKinFamilyMan : 0.0f);
        else c += R::kKinNone;
    } else {
        c += R::kPressure[how][t];
    }
    if (ctx.how == Pressure::Hurt && p.temper != Temper::Proud) c += R::kPressAgain * static_cast<float>(press);
    // Rank and loyalty.
    if (p.tier != Tier::None) c += R::kTier[std::min<std::size_t>(static_cast<std::size_t>(p.tier), 3)];
    if (p.hasQuirk(QTraitor)) c += R::kTraitor;
    if (const Outfit* o = outfit(p.outfit)) {
        if (o->leader != kNoPerson && o->leader != p.id) {
            if (p.kinOf(o->leader)) c += R::kLeaderKin;
            else if (p.friendOf(o->leader)) c += R::kLeaderFriend;
        }
        if (o->lastStand()) c += R::kLastStand;
    } else {
        c += R::kNobodysMan;
    }
    c += R::kStress * std::clamp(p.stress, 0.0f, 1.0f);
    {
        const float spite = R::kHate[std::min<std::size_t>(static_cast<std::size_t>(p.hate), 3)];
        c += p.temper == Temper::Coward ? spite * 0.5f : spite;
    }
    // Fear of the player: what the place says of him, his renown, what he did to this man, who stands over him.
    const std::string& place = ctx.place.empty() ? ctx.hold : ctx.place;
    if (auto it = player_.places.find(place); it != player_.places.end()) c += std::min(R::kFearPlaceCap, it->second.fear * R::kFearPerPlace);
    c += std::min(R::kFearRenownCap, std::max(0.0f, renownFactor() - 1.0f) * R::kFearRenown);
    c += std::min(R::kFearDefeatCap, R::kFearDefeat * static_cast<float>(std::max(0, p.defeats - 1)));
    if (p.temper == Temper::Proud) c += R::kProudStrike * static_cast<float>(std::min(ctx.strikes, 5));
    else c += std::min(R::kFearStrikeCap, R::kFearStrike * static_cast<float>(ctx.strikes));
    c += std::min(R::kFearFollowerCap, R::kFearFollower * static_cast<float>(ctx.followers));
    if (p.debt == Debt::Sworn) c += R::kSwornDebt;
    else if (p.mercies > 0) c += R::kSparedBefore;
    return std::clamp(c * std::max(0.0f, settings_.intel.talkScale), R::kTalkMin, R::kTalkMax);
}

float World::lieChance(const Person& p, const InterrogationContext& ctx) const {
    float c = R::kLieBase + R::kLieTemper[ti(p.temper)];
    if (const Outfit* o = outfit(p.outfit); o && (jobsOf(o->id).spies || o->kind == OutfitKind::Covert)) c += R::kLieTrained;
    if (p.hasQuirk(QHonest)) c += R::kLieHonest;
    if (p.hasQuirk(QTraitor)) c += R::kLieTraitor;
    c += R::kLieWits * std::clamp(p.traits.wits, -1.0f, 1.0f);
    if (ctx.how == Pressure::Kin && hasKin(p, people_)) c += R::kLieKin;
    if (ctx.how == Pressure::Hurt) c += p.temper == Temper::Cold ? R::kLieHurtCold : R::kLieHurt;
    if (p.hate >= Hate::Vengeful) c += R::kLieHate;
    return std::clamp(c * std::max(0.0f, settings_.intel.lieScale), 0.0f, R::kLieMax);
}

// ---- the plans ----------------------------------------------------------------------------------------------------

std::vector<Plan> World::plansOf(OutfitId oid) const {
    std::vector<Plan> out;
    const Outfit* o = outfit(oid);
    if (!o || !o->present()) return out;
    const float ws = std::max(0.1f, settings_.intel.windowScale);
    auto seatTown = [&](const std::string& hold) {
        auto it = data_.holdTowns.find(hold);
        return it != data_.holdTowns.end() && !it->second.empty() ? it->second.front() : hold;
    };
    auto atCamp = [&](Plan& pl, int camp) {
        const Camp& c = camps_[static_cast<std::size_t>(camp)];
        pl.place = c.name;
        pl.hold = c.hold;
        pl.location = c.location;
        pl.form = c.form;
    };
    // Planned events carrying out a contract: the event is the lead, not the job behind it.
    const auto events = upcomingPlanned(oid);
    auto byEvent = [&](std::uint32_t job) { return std::ranges::any_of(events, [&](const PlannedEvent* e) { return e->contract == job; }); };
    // Contracts his outfit is carrying out.
    for (const auto& c : contracts_) {
        if (c.state != JobState::Active || c.againstPlayer || c.worker != oid || c.due <= now_ || byEvent(c.id)) continue;
        const JobType* t = data_.jobs.type(c.type);
        if (!t) continue;
        Plan pl;
        pl.kind = PlanKind::Contract;
        pl.source = c.id;
        pl.outfit = oid;
        pl.against = c.targetOutfit;
        pl.target = c.targetPerson;
        pl.party = c.agents;
        pl.verb = fillTarget(t->brief, jobTargetName(c));
        pl.until = resolvedAt(c.due);
        pl.from = std::max(c.started, pl.until - static_cast<std::int64_t>(std::lround(R::kContractWindowHours * ws)));
        if (c.targetCamp >= 0 && c.targetCamp < static_cast<int>(camps_.size())) {
            atCamp(pl, c.targetCamp);
        } else if (c.targetPlace >= 0 && c.targetPlace < static_cast<int>(data_.jobs.places.size())) {
            const JobPlace& jp = data_.jobs.places[static_cast<std::size_t>(c.targetPlace)];
            pl.place = jp.name;
            pl.hold = jp.hold;
            pl.location = jp.location;
            pl.form = jp.form;
        } else if (const Person* tp = person(c.targetPerson)) {
            pl.hold = tp->lastSeenHold.empty() ? tp->homeHold : tp->lastSeenHold;
            pl.place = seatTown(pl.hold);
        } else if (const Outfit* to = outfit(c.targetOutfit)) {
            const int tc = t->target == JobTarget::Treasury ? treasuryCamp(to->id) : -1;
            if (tc >= 0) {
                atCamp(pl, tc);
            } else {
                for (std::size_t k = 0; k < camps_.size(); ++k)
                    if (camps_[k].holder == to->id) { atCamp(pl, static_cast<int>(k)); break; }
                if (pl.place.empty()) {
                    pl.hold = to->holds.empty() ? std::string{} : to->holds.front();
                    pl.place = seatTown(pl.hold);
                }
            }
        } else {
            pl.hold = o->holds.empty() ? std::string{} : o->holds.front();
            pl.place = seatTown(pl.hold);
        }
        if (pl.hold.empty()) continue;
        out.push_back(std::move(pl));
    }
    // Caravans: his outfit's own, and the ones it means to fall on.
    for (const auto& k : caravans_) {
        if (k.state != Caravan::State::Underway || now_ >= k.arrives - 1) continue;
        const bool own = k.outfit == oid && !k.encountered;
        const bool ambush = k.ambusher == oid && !k.encountered;
        if (!own && !ambush) continue;
        Plan pl;
        pl.kind = own ? PlanKind::Caravan : PlanKind::CaravanAmbush;
        pl.source = k.id;
        pl.outfit = oid;
        pl.against = own ? kNoOutfit : k.outfit;
        if (own) pl.party = k.guards;
        else pl.unnamed = 3;
        pl.verb = own ? std::format("move supplies to {}", k.to) : std::format("fall on a supply caravan of {} bound for {}", outfits_[k.outfit].name, k.to);
        pl.place = std::format("the road to {}", k.to);
        pl.hold = k.toHold;
        pl.road = true;
        if (const int dc = campIndex(k.to); dc >= 0) {
            pl.location = camps_[static_cast<std::size_t>(dc)].location;
            pl.form = camps_[static_cast<std::size_t>(dc)].form;
        }
        pl.from = k.departs + 1;
        pl.until = k.arrives - 1;
        out.push_back(std::move(pl));
    }
    const auto factUntil = now_ + static_cast<std::int64_t>(std::lround(settings_.intel.factDays * kHoursPerDay));
    // Where the coin and the stores are kept.
    if (const int tc = treasuryCamp(oid); tc >= 0) {
        Plan pl;
        pl.kind = PlanKind::Treasury;
        pl.source = static_cast<std::uint32_t>(tc);
        pl.outfit = oid;
        pl.verb = "keep their coin";
        atCamp(pl, tc);
        pl.from = now_;
        pl.until = factUntil;
        out.push_back(std::move(pl));
    }
    if (const int sc = suppliesCamp(oid); sc >= 0 && !suppliesBurned(oid)) {
        Plan pl;
        pl.kind = PlanKind::Supplies;
        pl.source = static_cast<std::uint32_t>(sc);
        pl.outfit = oid;
        pl.verb = "keep their stores";
        atCamp(pl, sc);
        pl.from = now_;
        pl.until = factUntil;
        out.push_back(std::move(pl));
    }
    // Where the leader beds down: one of the outfit's camps, in his own hold if he has one there.
    if (const Person* l = person(o->leader); l && l->active() && !untouchable(*l) && l->civilized()) {
        int camp = -1;
        for (std::size_t k = 0; k < camps_.size(); ++k) {
            if (camps_[k].holder != oid || camps_[k].clearedUntil > now_) continue;
            if (camp < 0 || camps_[k].hold == l->lastSeenHold) camp = static_cast<int>(k);
            if (camps_[k].hold == l->lastSeenHold) break;
        }
        if (camp >= 0) {
            Plan pl;
            pl.kind = PlanKind::Leader;
            pl.source = l->id;
            pl.outfit = oid;
            pl.target = l->id;
            pl.party.push_back(l->id);
            for (PersonId id : roster(oid)) {
                if (static_cast<int>(pl.party.size()) > R::kLeaderGuards) break;
                const Person& q = people_.at(id);
                if (id != l->id && !untouchable(q) && !q.crippled && (q.tier == Tier::Lieutenant || q.tier == Tier::Soldier)) pl.party.push_back(id);
            }
            pl.verb = std::format("{} beds down", l->displayName());
            atCamp(pl, camp);
            pl.from = now_;
            pl.until = factUntil;
            out.push_back(std::move(pl));
        }
    }
    // Planned events (gb/planned.h): their place and window are the event's own (windowScale does not touch them).
    for (const PlannedEvent* e : events) {
        if (e->spot.hold.empty() || e->verb.empty()) continue;
        Plan pl;
        pl.kind = PlanKind::Event;
        pl.source = e->id;
        pl.provider = e->kind;
        pl.outfit = oid;
        pl.against = e->against;
        pl.target = e->target;
        pl.party = e->actors;
        pl.unnamed = e->unnamed;
        pl.verb = e->verb;
        pl.place = e->spot.name.empty() ? (e->spot.town.empty() ? std::format("the roads of {}", e->spot.hold) : e->spot.town) : e->spot.name;
        pl.hold = e->spot.hold;
        pl.location = e->spot.location.substr(0, e->spot.location.find('|'));  // "a|b": the first marks the place
        pl.form = e->spot.form;
        pl.road = e->spot.kind == SpotKind::Road || e->spot.kind == SpotKind::Field;
        pl.from = e->from;
        pl.until = e->until;
        out.push_back(std::move(pl));
    }
    return out;
}

bool World::planPending(const Plan& pl) const {
    switch (pl.kind) {
    case PlanKind::Contract:
        for (const auto& c : contracts_)
            if (c.id == pl.source) return c.state == JobState::Active;
        return false;
    case PlanKind::Caravan:
    case PlanKind::CaravanAmbush:
        for (const auto& k : caravans_)
            if (k.id == pl.source) return k.state == Caravan::State::Underway && (pl.kind == PlanKind::Caravan || k.ambusher == pl.outfit);
        return false;
    case PlanKind::Treasury: return treasuryCamp(pl.outfit) == static_cast<int>(pl.source);
    case PlanKind::Supplies: return suppliesCamp(pl.outfit) == static_cast<int>(pl.source) && !suppliesBurned(pl.outfit);
    case PlanKind::Leader: {
        const Outfit* o = outfit(pl.outfit);
        const Person* l = person(pl.target);
        return o && l && l->active() && o->leader == l->id;
    }
    case PlanKind::Event: {
        const PlannedEvent* e = plannedEvent(pl.source);
        return e && (e->state == PlannedState::Planned || e->state == PlannedState::Live);
    }
    default: return false;
    }
}

bool World::planTold(const Plan& pl) const {
    if (pl.until <= now_ + R::kMinHoursLeft || pl.from > now_ + std::int64_t{ R::kPlanHorizonDays } * kHoursPerDay) return true;
    return std::ranges::any_of(leads_, [&](const Lead& l) {  // the player knows that one already
        return l.state == LeadState::Active && l.real && l.plan.kind == pl.kind && l.plan.source == pl.source && l.plan.provider == pl.provider;
    });
}

namespace {
// The best lead first.
int planRank(PlanKind k) {
    switch (k) {
    case PlanKind::Contract:
    case PlanKind::Event: return 0;
    case PlanKind::CaravanAmbush: return 1;
    case PlanKind::Caravan: return 2;
    case PlanKind::Leader: return 3;
    case PlanKind::Treasury: return 4;
    default: return 5;
    }
}
void bestFirst(std::vector<Plan>& v) {
    std::ranges::stable_sort(v, [](const Plan& a, const Plan& b) { return planRank(a.kind) != planRank(b.kind) ? planRank(a.kind) < planRank(b.kind) : a.until < b.until; });
}
}  // namespace

std::vector<Plan> World::plansHeardBy(const Person& p, const std::string& hold) const {
    std::vector<Plan> out, hideouts;
    if (hold.empty()) return out;
    for (const Outfit& o : outfits_) {
        if (!o.present()) continue;
        for (Plan& pl : plansOf(o.id)) {
            if (pl.hold != hold || pl.target == p.id || planTold(pl)) continue;
            const bool hideout = pl.kind == PlanKind::Treasury || pl.kind == PlanKind::Supplies || pl.kind == PlanKind::Leader;
            const float roll = static_cast<float>(mix(p.id, pl.source * 31u + static_cast<std::uint32_t>(pl.kind) + o.id * 977u) % 10000) / 10000.0f;
            float c = hideout ? R::kHeardHideout : pl.kind == PlanKind::Caravan || pl.kind == PlanKind::CaravanAmbush ? R::kHeardCaravan : R::kHeardScheme;
            if (o.kind == OutfitKind::Covert) c *= R::kHeardCovert;
            if (roll < c) out.push_back(std::move(pl));
            else if (hideout && outlaw(o.id)) hideouts.push_back(std::move(pl));
        }
    }
    bestFirst(out);
    if (out.empty() && !hideouts.empty() && static_cast<float>(mix(p.id, 7919u) % 10000) / 10000.0f < R::kHeardAnyHideout)
        out.push_back(std::move(hideouts[mix(p.id, 104729u) % hideouts.size()]));
    return out;
}

std::vector<Plan> World::plansKnownBy(const Person& p) const {
    std::vector<Plan> out;
    if (p.outfit == kNoOutfit) return out;
    const std::size_t tier = p.tier == Tier::None ? 3 : std::min<std::size_t>(static_cast<std::size_t>(p.tier), 3);
    for (Plan& pl : plansOf(p.outfit)) {
        if (planTold(pl)) continue;
        const bool inIt = std::ranges::find(pl.party, p.id) != pl.party.end();
        bool knows = inIt;
        if (!knows) {
            const float roll = static_cast<float>(mix(p.id, pl.source * 31u + static_cast<std::uint32_t>(pl.kind)) % 10000) / 10000.0f;
            switch (pl.kind) {
            case PlanKind::Treasury: {
                const Camp& c = camps_[pl.source];
                knows = std::ranges::find(c.knowers, p.id) != c.knowers.end() || tier <= 1;
                break;
            }
            case PlanKind::Supplies: knows = roll < R::kKnows[tier] && tier <= 2; break;
            case PlanKind::Leader:
                knows = pl.target != p.id && (tier <= 1 || p.kinOf(pl.target) || p.friendOf(pl.target) || (tier == 2 && roll < 0.3f));
                break;
            default: knows = roll < R::kKnows[tier]; break;
            }
        }
        if (knows) out.push_back(std::move(pl));
    }
    bestFirst(out);
    return out;
}

std::string World::deadlineText(std::int64_t until) const {
    const Date d = dateOf(until);
    const Date day = d.hour == 0 ? dateOf(until - 1) : d;
    const char* when = d.hour == 0 ? "before midnight" : d.hour <= 6 ? "before dawn" : d.hour <= 12 ? "before noon" : d.hour <= 19 ? "before dusk" : "before midnight";
    return std::format("{} on {}, the {} of {}", when, weekdayName(day.weekday), ordinal(day.day), monthName(day.month));
}

std::string World::planText(const Plan& pl) const {
    const Outfit* o = outfit(pl.outfit);
    const std::string who = o ? capital(o->name) : std::string("They");
    const std::string by = deadlineText(pl.until);
    switch (pl.kind) {
    case PlanKind::Contract:
    case PlanKind::Event: return std::format("{} mean to {} at {}, {}.", who, pl.verb, pl.place, by);
    case PlanKind::Caravan: return std::format("A supply caravan of {} is on {} in {}, {}.", o ? o->name : "theirs", pl.place, pl.hold, by);
    case PlanKind::CaravanAmbush: return std::format("{} mean to {} on {} in {}, {}.", who, pl.verb, pl.place, pl.hold, by);
    case PlanKind::Treasury: return std::format("{} keep their coin at {} in {}.", who, pl.place, pl.hold);
    case PlanKind::Supplies: return std::format("{} keep their stores at {} in {}.", who, pl.place, pl.hold);
    case PlanKind::Leader: return std::format("{} at {} in {} for the next few nights.", capital(pl.verb), pl.place, pl.hold);
    default: return {};
    }
}

std::string World::leadTitle(const Lead& l) const {
    const Plan& pl = l.plan;
    const Outfit* o = outfit(pl.outfit);
    const std::string who = o ? capital(o->name) : std::string("Them");
    switch (pl.kind) {
    case PlanKind::Contract:
    case PlanKind::Event: return std::format("{} at {}", who, pl.place);
    case PlanKind::Caravan: return std::format("A Caravan for {}", pl.place.starts_with("the road to ") ? pl.place.substr(12) : pl.place);
    case PlanKind::CaravanAmbush: return std::format("An Ambush on {}", capital(pl.place));
    case PlanKind::Treasury: return std::format("The Coin of {}", who);
    case PlanKind::Supplies: return std::format("The Stores of {}", who);
    case PlanKind::Leader: {
        const Person* t = person(pl.target);
        return std::format("Where {} Sleeps", t ? t->displayName() : std::string("Their Leader"));
    }
    default: return "A Lead";
    }
}

// ---- interrogation ------------------------------------------------------------------------------------------------

InterrogationResult World::interrogate(PersonId who, const InterrogationContext& ctx) {
    InterrogationResult res;
    Person* p = person(who);
    if (!p || !interrogable(*p)) {
        res.outcome = TalkOutcome::Refused;
        res.text = p ? std::format("{} has nothing more to say.", p->displayName()) : std::string{};
        return res;
    }
    auto& pr = pressed_[who];
    if (pr.defeats != p->defeats) pr = Pressing{ p->defeats, 0, false };
    const std::size_t t = ti(p->temper);
    const std::uint32_t h = mix(p->id, static_cast<std::uint32_t>(now_) + static_cast<std::uint32_t>(pr.presses));
    res.chance = talkChance(*p, ctx, pr.presses);
    ++pr.presses;
    const std::string place = ctx.place.empty() ? ctx.hold : ctx.place;

    // The cruelty is done whatever comes of it; the place hears how the player gets his answers.
    if (!place.empty()) {
        Standing& st = standing(place);
        if (ctx.how == Pressure::Hurt) st.fear += R::kHurtFear, st.infamy += R::kHurtInfamy;
        else if (ctx.how == Pressure::Kin) st.fear += R::kKinFear, st.infamy += R::kKinInfamy;
        else if (ctx.how == Pressure::Threaten) st.fear += R::kThreatFear;
    }

    if (!rng_.chance(res.chance)) {
        const bool spat = pr.presses >= R::kMaxPresses || rng_.chance(R::kSpit[t]);
        res.outcome = spat ? TalkOutcome::Spat : TalkOutcome::Refused;
        res.line = spat ? std::string(kSpitLines[t]) : std::string(kRefuseLines[t][h % 2]);
        res.text = spat ? std::format("{} will not talk, whatever you do to {}.", p->displayName(), him(*p)) : std::format("{} won't talk. Not yet.", p->displayName());
        res.again = !spat;
        pr.done = spat;
        talkCost(*p, ctx, res.outcome);
        return res;
    }

    pr.done = true;
    res.line = std::string(kTalkLines[t][h % 2]);
    res.lieChance = lieChance(*p, ctx);
    // Of no outfit: he tells what he heard around here, or makes up something about one of the outlaws of these parts.
    const bool nobodys = p->outfit == kNoOutfit;
    OutfitId about = p->outfit;
    std::vector<Plan> plans;
    if (nobodys) {
        const std::string near = !ctx.hold.empty() ? ctx.hold : !trail_.empty() ? trail_.back().hold : p->lastSeenHold;  // under the earth the game names no hold
        plans = plansHeardBy(*p, near);
        std::vector<OutfitId> here, any;
        for (const Outfit& x : outfits_)
            if (x.present() && outlaw(x.id) && !dweller(x.id)) (std::ranges::find(x.holds, near) != x.holds.end() ? here : any).push_back(x.id);
        const auto& from = here.empty() ? any : here;
        if (!from.empty()) about = from[h % from.size()];
    } else {
        plans = plansKnownBy(*p);
    }
    if (about != kNoOutfit && rng_.chance(res.lieChance)) {
        const Outfit& o = outfits_[about];
        float ambush = R::kAmbushBase + (p->temper == Temper::Cold || p->temper == Temper::Proud ? R::kAmbushHard : 0.0f) +
                       (jobsOf(o.id).spies || o.kind == OutfitKind::Covert ? R::kAmbushTrained : 0.0f) + (p->hate >= Hate::Vengeful ? R::kAmbushHate : 0.0f);
        if (nobodys || !armed(o) || o.men + static_cast<int>(roster(o.id).size()) < R::kAmbushMinMen) ambush = 0;  // nobody's man has no friends waiting
        Lead& l = newLead(falsePlan(*p, about), p->id, false, rng_.chance(ambush));
        res.outcome = TalkOutcome::Lied;
        res.lead = l.id;
        res.text = std::format("{} talked. {}", p->displayName(), planText(l.plan)) + squadsBetrayed(p->outfit, p->displayName(), true);
    } else if (!plans.empty()) {
        Lead& l = newLead(std::move(plans.front()), p->id, true, false);
        res.outcome = TalkOutcome::Talked;
        res.lead = l.id;
        res.text = std::format("{} talked. {}", p->displayName(), planText(l.plan)) + squadsBetrayed(p->outfit, p->displayName(), false);
        if (intelHooks_.learned) {
            const char* fact = l.plan.kind == PlanKind::Treasury ? "treasury" : l.plan.kind == PlanKind::Supplies ? "supplies" : l.plan.kind == PlanKind::Leader ? "haunt" : "plan";
            intelHooks_.learned(p->id, l.plan.kind == PlanKind::Leader ? l.plan.target : outfits_[l.plan.outfit].leader, fact);
        }
    } else {
        res.outcome = TalkOutcome::Nothing;
        res.line = std::string(kNothingLine);
        res.text = std::format("{} would tell you anything, but knows nothing worth hearing.", p->displayName());
    }
    talkCost(*p, ctx, res.outcome);
    if (res.lead) {
        ++talked_[p->id];
        if (!nobodys) leadInformants_.push_back({ p->id, p->outfit, res.lead, now_, ctx.witnessed, 0, false });  // else: nobody to make him pay for it
        const std::string deed = ctx.how == Pressure::Hurt  ? std::format("beat {} until {} talked", p->displayName(), he(*p))
                               : ctx.how == Pressure::Kin   ? std::format("threatened the family of {} until {} talked", p->displayName(), he(*p))
                               : ctx.how == Pressure::Spare ? std::format("traded {} life for what {} knew", p->displayName(), he(*p))
                                                            : std::format("made {} talk", p->displayName());
        log(EventKind::PlayerDeed, std::format("You {}.", deed), { p->id }, p->outfit, kNoOutfit, ctx.hold, true);
    }
    return res;
}

// What talking (or not) costs him: humiliation, a broken spirit, a grudge.
void World::talkCost(Person& p, const InterrogationContext& ctx, TalkOutcome out) {
    const std::size_t t = ti(p.temper);
    const int year = dateOf(now_).year;
    const float scale = settings_.grudgeScale;
    switch (out) {
    case TalkOutcome::Talked:
    case TalkOutcome::Nothing: {
        p.grudge = std::clamp(p.grudge + R::kTalkGrudge[t] * scale, 0.0f, 200.0f);
        p.stress = std::min(1.0f, p.stress + R::kTalkStress[t]);
        p.memories.push_back({ now_, ctx.how == Pressure::Kin ? "made to talk by the player, who threatened his family" : "made to talk by the player", 2.0f });
        if (out == TalkOutcome::Talked) p.story.push_back({ year, p.outfit == kNoOutfit ? "Made to tell the player what he had heard." : "Made to give up his own people's secrets by the player." });
        const bool brittle = p.temper == Temper::Coward || p.temper == Temper::Drifter;
        if (brittle && rng_.chance(R::kBrokenMight)) {
            p.might = std::max(-3, p.might - 1);
            p.story.push_back({ year, "Has never been the same since he talked." });
        }
        if (p.temper == Temper::Coward && out == TalkOutcome::Talked && p.outfit != kNoOutfit && !keptByQuestline(p) && rng_.chance(R::kBrokenQuit)) {
            p.quit = true;  // can't face his own again (his outfit may still learn of it)
            p.nemesis = false;
            p.story.push_back({ year, "Couldn't face his own after he talked, and left the life." });
        }
        break;
    }
    case TalkOutcome::Lied:
        p.grudge = std::clamp(p.grudge + R::kLieGrudge * scale, 0.0f, 200.0f);
        p.memories.push_back({ now_, "lied to the player's face", 1.0f });
        break;
    case TalkOutcome::Refused:
    case TalkOutcome::Spat:
        if (ctx.how == Pressure::Hurt || ctx.how == Pressure::Kin)
            if (p.temper == Temper::Proud || p.temper == Temper::Hothead || p.temper == Temper::Loyal) p.grudge = std::clamp(p.grudge + R::kRefuseGrudge * scale, 0.0f, 200.0f);
        if (out == TalkOutcome::Spat) p.story.push_back({ year, p.outfit == kNoOutfit ? "Would tell the player nothing, whatever was done to him." : "Would not betray his own, whatever the player did to him." });
        break;
    default: break;
    }
    if (ctx.how == Pressure::Kin && out != TalkOutcome::Nothing) {
        // His kin hear of it.
        for (const auto& b : p.bonds) {
            if (b.kind == BondKind::Friend || b.kind == BondKind::Rival) continue;
            if (Person* k = person(b.other); k && k->alive) {
                k->grudge = std::clamp(k->grudge + 6.0f * scale, 0.0f, 200.0f);
                k->memories.push_back({ now_, std::format("the player threatened {} family to break {}", his(p), p.displayName()), 1.0f });
            }
        }
    }
    updateHate(p);
}

// A lie: somewhere his outfit could plausibly be, soon. Sometimes his friends will be waiting.
Plan World::falsePlan(const Person& p, OutfitId of) {
    Plan pl;
    pl.kind = PlanKind::Contract;
    pl.source = 0;
    pl.outfit = of;
    const Outfit& o = outfits_[of];
    std::vector<int> camps;
    for (std::size_t k = 0; k < camps_.size(); ++k)
        if (!camps_[k].hold.empty() && camps_[k].dark != "hive" && std::ranges::find(o.holds, camps_[k].hold) != o.holds.end()) camps.push_back(static_cast<int>(k));
    if (camps.empty())
        for (std::size_t k = 0; k < camps_.size(); ++k)
            if (camps_[k].holder == o.id) camps.push_back(static_cast<int>(k));
    if (!camps.empty()) {
        const Camp& c = camps_[static_cast<std::size_t>(camps[static_cast<std::size_t>(rng_.range(0, static_cast<int>(camps.size()) - 1))])];
        pl.place = c.name;
        pl.hold = c.hold;
        pl.location = c.location;
        pl.form = c.form;
    } else {
        pl.hold = o.holds.empty() ? (p.lastSeenHold.empty() ? p.homeHold : p.lastSeenHold) : rng_.pick(o.holds);
        auto it = data_.holdTowns.find(pl.hold);
        pl.place = it != data_.holdTowns.end() && !it->second.empty() ? rng_.pick(it->second) : pl.hold;
    }
    static constexpr std::string_view kOutlaw[]{ "meet a buyer for stolen goods", "take a traveller's purse", "settle a score", "move their coin",
                                                 "wait for a courier" };
    static constexpr std::string_view kLawful[]{ "meet an informant", "take a man in for questioning", "move their coin", "hold a council" };
    const bool lawfulOne = lawfulOutfit(o.id);
    pl.verb = std::string(lawfulOne ? kLawful[static_cast<std::size_t>(rng_.range(0, 3))] : kOutlaw[static_cast<std::size_t>(rng_.range(0, 4))]);
    pl.from = now_ + rng_.range(R::kFalseLeadMinHours, R::kFalseLeadMaxHours);
    pl.until = pl.from + rng_.range(R::kFalseLeadSpanMin, R::kFalseLeadSpanMax);
    return pl;
}

Lead& World::newLead(Plan plan, PersonId informant, bool real, bool ambush) {
    Lead l;
    l.id = nextLead_++;
    l.plan = std::move(plan);
    l.informant = informant;
    l.real = real;
    l.ambush = ambush;
    l.learned = now_;
    l.title = leadTitle(l);
    const Plan& pl = l.plan;
    const Outfit* o = outfit(pl.outfit);
    const std::string who = o ? o->name : std::string("them");
    const std::string by = deadlineText(pl.until);
    switch (pl.kind) {
    case PlanKind::Contract:
    case PlanKind::Event: l.objective = std::format("Stop {} at {} in {} before they {}: they strike {}.", who, pl.place, pl.hold, pl.verb, by); break;
    case PlanKind::Caravan: l.objective = std::format("Waylay the supply caravan of {} on {} in {}, {}.", who, pl.place, pl.hold, by); break;
    case PlanKind::CaravanAmbush:
        l.objective = std::format("{} mean to {}. Meet the caravan on {} in {} {}.", capital(who), pl.verb, pl.place, pl.hold, by);
        break;
    case PlanKind::Treasury: l.objective = std::format("Rob the strongbox of {} at {} in {}, {}, before they move it.", who, pl.place, pl.hold, by); break;
    case PlanKind::Supplies: l.objective = std::format("Burn or empty the stores of {} at {} in {}, {}.", who, pl.place, pl.hold, by); break;
    case PlanKind::Leader: {
        const Person* t = person(pl.target);
        l.objective = std::format("Find {} of {} at {} in {} {}.", t ? t->displayName() : std::string("their leader"), who, pl.place, pl.hold, by);
        break;
    }
    default: break;
    }
    // A journal quest: the lowest slot no active lead holds (an ended lead's slot is reused, oldest first).
    const int slots = std::max(0, settings_.intel.slots);
    std::vector<int> owner(static_cast<std::size_t>(slots), -1);
    for (std::size_t i = 0; i < leads_.size(); ++i)
        if (leads_[i].slot >= 0 && leads_[i].slot < slots) owner[static_cast<std::size_t>(leads_[i].slot)] = static_cast<int>(i);
    int free = -1;
    for (int s = 0; s < slots && free < 0; ++s)
        if (owner[static_cast<std::size_t>(s)] < 0) free = s;
    if (free < 0) {
        std::int64_t oldest = std::numeric_limits<std::int64_t>::max();
        for (int s = 0; s < slots; ++s) {
            const Lead& o2 = leads_[static_cast<std::size_t>(owner[static_cast<std::size_t>(s)])];
            if (o2.state != LeadState::Active && o2.ended < oldest) oldest = o2.ended, free = s;
        }
        if (free >= 0) leads_[static_cast<std::size_t>(owner[static_cast<std::size_t>(free)])].slot = -1;
    }
    l.slot = free;
    leads_.push_back(std::move(l));
    // Keep the record short.
    while (leads_.size() > 60) {
        auto it = std::ranges::find_if(leads_, [](const Lead& x) { return x.state != LeadState::Active && x.slot < 0; });
        if (it == leads_.end()) break;
        leads_.erase(it);
    }
    return *std::ranges::find_if(leads_, [&](const Lead& x) { return x.id == nextLead_ - 1; });
}

const Lead* World::lead(LeadId id) const {
    auto it = std::ranges::find_if(leads_, [&](const Lead& l) { return l.id == id; });
    return it == leads_.end() ? nullptr : &*it;
}

std::vector<LeadView> World::leadViews() const {
    std::vector<LeadView> out;
    for (const auto& l : leads_) {
        if (l.slot < 0) continue;
        LeadView v;
        v.id = l.id;
        v.slot = l.slot;
        v.state = l.state;
        v.kind = l.plan.kind;
        v.title = l.title;
        v.objective = l.objective;
        v.outcome = l.outcome;
        v.place = l.plan.place;
        v.hold = l.plan.hold;
        v.location = l.plan.location;
        v.form = l.plan.form;
        v.road = l.plan.road;
        v.from = l.plan.from;
        v.until = l.plan.until;
        v.deadline = deadlineText(l.plan.until);
        if ((l.plan.kind == PlanKind::Contract || l.plan.kind == PlanKind::Event) && l.plan.location.empty() && !l.plan.road)
            if (const Person* t = person(l.plan.target); t && t->alive) v.targetRef = t->gameRef;
        out.push_back(std::move(v));
    }
    return out;
}

// ---- in the field --------------------------------------------------------------------------------------------------

std::optional<EncounterRequest> World::reachLead(LeadId id) {
    auto it = std::ranges::find_if(leads_, [&](const Lead& l) { return l.id == id; });
    if (it == leads_.end() || it->state != LeadState::Active || now_ < it->plan.from || now_ > it->plan.until || it->reached) return std::nullopt;
    Lead& l = *it;
    l.reached = true;
    const Outfit* o = outfit(l.plan.outfit);
    const Person* liar = person(l.informant);
    if (!l.real) {
        if (!l.ambush || !o || !o->present()) return std::nullopt;  // nobody here: the window will close on nothing
        EncounterRequest req{};
        req.kind = EncounterKind::LeadAmbush;
        req.outfit = o->id;
        for (Tier tier : { Tier::Lieutenant, Tier::Captain, Tier::Soldier })
            for (PersonId pid : roster(o->id)) {
                const Person& q = people_.at(pid);
                if (req.lead || pid == l.informant || untouchable(q) || q.crippled || q.tier != tier) continue;
                req.lead = pid;
            }
        for (PersonId pid : roster(o->id)) {
            const Person& q = people_.at(pid);
            if (static_cast<int>(req.crew.size()) >= rng_.range(2, 3) || pid == req.lead || pid == l.informant || untouchable(q) || q.crippled || q.tier != Tier::Soldier) continue;
            req.crew.push_back(pid);
        }
        if (!req.lead) return std::nullopt;
        l.fought.push_back(req.lead);
        l.fought.insert(l.fought.end(), req.crew.begin(), req.crew.end());
        req.reason = std::format("{} waiting at {}: {} sent you into a trap", o->name, l.plan.place, liar ? liar->displayName() : std::string("he"));
        endLead(l, LeadState::Ambushed,
                std::format("It was a trap. {} sent you to {} and {} were waiting for you.", liar ? liar->displayName() : std::string("Your informant"), l.plan.place, o->name));
        if (Outfit* oo = outfit(o->id)) oo->playerHeat = std::min(100.0f, oo->playerHeat + R::kTrapHeat);
        return req;
    }
    if (l.plan.kind != PlanKind::Contract && l.plan.kind != PlanKind::Event && l.plan.kind != PlanKind::Leader) return std::nullopt;  // the camps' own encounters
    // A planned event is staged by the event model itself (pollPlanned, its men and its scene) when the player is at its
    // spot; only one the game could not stage falls back to putting its men in front of him here.
    if (l.plan.kind == PlanKind::Event)
        if (const PlannedEvent* e = plannedEvent(l.plan.source); !e || !e->unstageable) return std::nullopt;
    if (!o || !o->present()) return std::nullopt;
    EncounterRequest req{};
    req.kind = EncounterKind::Intercept;
    req.outfit = o->id;
    std::vector<PersonId> men;
    for (PersonId pid : l.plan.party)
        if (const Person* q = person(pid); q && q->active() && !untouchable(*q)) men.push_back(pid);
    if (men.empty())  // nobody named on it (an external event's unnamed men): some of the outfit's soldiers stand in
        for (PersonId pid : roster(o->id)) {
            const Person& q = people_.at(pid);
            if (static_cast<int>(men.size()) >= std::max(1, std::min(3, l.plan.unnamed)) || untouchable(q) || q.crippled || q.tier == Tier::Leader || pid == l.informant) continue;
            men.push_back(pid);
        }
    if (men.empty()) return std::nullopt;
    req.lead = men.front();
    req.crew.assign(men.begin() + 1, men.end());
    l.fought = men;
    req.reason = l.plan.kind == PlanKind::Leader ? std::format("{} at {}, as {} said", l.title, l.plan.place, liar ? liar->displayName() : std::string("you were told"))
                                                 : std::format("{} at {}, to {}", o->name, l.plan.place, l.plan.verb);
    return req;
}

void World::leadFightOver(LeadId id, bool playerWon) {
    auto it = std::ranges::find_if(leads_, [&](const Lead& l) { return l.id == id; });
    if (it == leads_.end() || it->state != LeadState::Active || !it->reached || !it->real || !playerWon) return;
    foilLead(*it);
}

void World::leadsOnDown(PersonId who) {
    for (auto& l : leads_) {
        if (l.state != LeadState::Active || !l.real || std::ranges::find(l.fought, who) == l.fought.end()) continue;
        if (std::ranges::find(l.down, who) == l.down.end()) l.down.push_back(who);
        const bool leaderDown = l.plan.kind == PlanKind::Leader && who == l.plan.target;
        if (leaderDown || l.down.size() >= l.fought.size()) foilLead(l);
    }
}

void World::leadsOnCaravan(const Caravan& k, bool arrived) {
    for (auto& l : leads_) {
        if (l.state != LeadState::Active || !l.real || l.plan.source != k.id) continue;
        if (l.plan.kind == PlanKind::Caravan && !arrived && k.raidedByPlayer) foilLead(l);
        else if (l.plan.kind == PlanKind::CaravanAmbush && arrived && k.encountered && now_ <= l.plan.until + 2) foilLead(l);
    }
}

void World::leadsOnCamp(int camp, PlanKind kind) {
    for (auto& l : leads_)
        if (l.state == LeadState::Active && l.real && l.plan.kind == kind && static_cast<int>(l.plan.source) == camp && now_ <= l.plan.until) foilLead(l);
}

void World::foilLead(Lead& l) {
    Outfit* o = outfit(l.plan.outfit);
    const std::string who = o ? o->name : std::string("they");
    const std::string where = l.plan.place;
    std::string text;
    bool protective = false;  // the player stood between the plan and its victim
    switch (l.plan.kind) {
    case PlanKind::Contract:
        for (auto& c : contracts_) {
            if (c.id != l.plan.source || c.state != JobState::Active) continue;
            c.state = JobState::Failed;
            const JobType* t = data_.jobs.type(c.type);
            log(EventKind::JobFailed, std::format("{} never did the {}: someone was waiting for them at {}.", capital(who), t ? t->name : std::string("job"), where), {},
                c.worker, c.employer, l.plan.hold);
        }
        text = std::format("You were waiting for {} at {}. They will not {}.", who, where, l.plan.verb);
        protective = true;
        break;
    case PlanKind::Event:
        text = std::format("You stopped {} at {}. They will not {}.", who, where, l.plan.verb);
        foilPlanned(l.plan.source, text);  // already Foiled when it played live: nothing changes
        protective = true;
        break;
    case PlanKind::Caravan: text = std::format("You fell on the supply caravan of {} on {}.", who, where); break;
    case PlanKind::CaravanAmbush:
        text = std::format("You met the caravan on {}, and {} never dared fall on it.", where, who);
        protective = true;
        break;
    case PlanKind::Treasury: text = std::format("You robbed the strongbox of {} at {}.", who, where); break;
    case PlanKind::Supplies: text = std::format("You destroyed the stores of {} at {}.", who, where); break;
    case PlanKind::Leader: {
        const Person* t = person(l.plan.target);
        text = std::format("You found {} at {}, where you were told {} would be.", t ? t->displayName() : std::string("their leader"), where, t ? he(*t) : "he");
        break;
    }
    default: break;
    }
    if (o) o->playerHeat = std::min(100.0f, o->playerHeat + R::kFoilHeat);
    if (protective) {
        standing(l.plan.place).renown += R::kFoilRenown;
        if (Person* t = person(l.plan.target); t && t->alive && t->outfit != l.plan.outfit) {
            owe(Party::person(t->id), Party::player(), FavourKind::Life, R::kFoilLifeFavour, std::format("you stopped {} at {}", who, where));
        } else if (Outfit* a = outfit(l.plan.against); a && a->present()) {
            owe(Party::outfit(a->id), Party::player(), FavourKind::Service, R::kFoilOutfitFavour, std::format("you stopped {} at {}", who, where));
            if (lawful(*a)) {
                const int purse = rng_.range(R::kFoilPurseMin, R::kFoilPurseMax);
                payouts_.push_back({ 0, purse, {}, std::format("{} sends {} septims for what you did at {}.", capital(a->name), purse, where), 1 });
            }
        }
    }
    log(EventKind::PlayerDeed, text, l.plan.party, l.plan.outfit, l.plan.against, l.plan.hold, true);
    endLead(l, LeadState::Foiled, text);
}

void World::endLead(Lead& l, LeadState state, std::string outcome) {
    if (l.state != LeadState::Active) return;
    l.state = state;
    l.ended = now_;
    l.outcome = std::move(outcome);
}

void World::moveLead(Lead& l, const Person& informant) {
    Outfit* o = outfit(l.plan.outfit);
    switch (l.plan.kind) {
    case PlanKind::Contract:
        for (auto& c : contracts_)
            if (c.id == l.plan.source && c.state == JobState::Active) c.due += rng_.range(R::kMoveHoursMin, R::kMoveHoursMax);
        break;
    case PlanKind::Caravan:
        for (auto& k : caravans_)
            if (k.id == l.plan.source) {  // it takes another road
                k.encountered = true;
                k.path.clear();
            }
        break;
    case PlanKind::Treasury: {
        // Only to another camp of theirs: with none, the strongbox stays where it is under a closer guard (a treasury
        // "on the road" is put back at the next load, world_camps.cpp ensureCampDuties).
        const bool elsewhere = o && std::ranges::any_of(camps_, [&](const Camp& c) { return c.holder == o->id && &c != &camps_[l.plan.source]; });
        if (elsewhere) moveTreasury(*o, static_cast<int>(l.plan.source), false);
        break;
    }
    case PlanKind::Event: callOffPlanned(l.plan.source, std::format("{} called it off: word came that {} had talked.", o ? capital(o->name) : std::string("They"), informant.displayName())); break;
    default: break;
    }
    endLead(l, LeadState::Moved,
            std::format("Word reached {} that {} talked. They have changed their plans.", o ? o->name : std::string("them"), informant.displayName()));
}

// Hourly: windows closing, plans that came to nothing, men at a lead's place who fell to someone else.
void World::leadsHourly() {
    for (auto& l : leads_) {
        if (l.state != LeadState::Active) continue;
        const Person* inf = person(l.informant);
        const std::string liar = inf ? inf->displayName() : std::string("your informant");
        if (!l.real) {
            if (now_ > l.plan.until)
                endLead(l, LeadState::Empty,
                        l.reached ? std::format("Nobody came to {}. {} lied to you.", l.plan.place, liar)
                                  : std::format("Whatever was at {}, it is over. You never learned whether {} told the truth.", l.plan.place, liar));
            continue;
        }
        for (PersonId pid : l.fought)
            if (const Person* q = person(pid); q && !q->alive && std::ranges::find(l.down, pid) == l.down.end()) {
                leadsOnDown(pid);
                if (l.state != LeadState::Active) break;
            }
        if (l.state != LeadState::Active) continue;
        const Outfit* o = outfit(l.plan.outfit);
        const std::string who = o ? o->name : std::string("they");
        const bool pending = planPending(l.plan);
        if (pending) {
            if (now_ > l.plan.until + (l.plan.kind == PlanKind::Contract || l.plan.kind == PlanKind::Event ? R::kEndGraceHours : 0)) {
                switch (l.plan.kind) {
                case PlanKind::Treasury: endLead(l, LeadState::Missed, std::format("You never came for the coin at {}. They will have moved it by now.", l.plan.place)); break;
                case PlanKind::Supplies: endLead(l, LeadState::Missed, std::format("The stores at {} have gone where they were needed.", l.plan.place)); break;
                case PlanKind::Leader: endLead(l, LeadState::Missed, std::format("{} has moved on from {}.", l.title.substr(std::min<std::size_t>(6, l.title.size())), l.plan.place)); break;
                default: endLead(l, LeadState::Missed, std::format("You were too late: whatever {} meant to do at {}, it is done.", who, l.plan.place)); break;
                }
            }
            continue;
        }
        // The plan is no longer pending: did it happen in its window, or fall through before?
        const bool inTime = now_ >= l.plan.until;
        switch (l.plan.kind) {
        case PlanKind::Contract: {
            const Contract* c = nullptr;
            for (const auto& k : contracts_)
                if (k.id == l.plan.source) c = &k;
            if (!c) {
                endLead(l, LeadState::Void, std::format("Whatever {} meant to do at {}, it came to nothing.", who, l.plan.place));
                break;
            }
            const std::string verb = l.plan.verb;
            switch (c->state) {
            case JobState::Done: endLead(l, LeadState::Missed, std::format("You were too late. {} did it: they went to {}.", capital(who), verb)); break;
            case JobState::Betrayed: endLead(l, LeadState::Missed, std::format("You were too late, and it didn't matter: {} sold the job to its target.", who)); break;
            case JobState::Failed:
                endLead(l, inTime ? LeadState::Missed : LeadState::Void,
                        inTime ? std::format("You never came. {} tried to {}, and failed on their own.", capital(who), verb)
                               : std::format("{} gave up on it before the day came.", capital(who)));
                break;
            default: endLead(l, LeadState::Void, std::format("Someone got there first: {} never had to {}.", who, verb)); break;
            }
            break;
        }
        case PlanKind::Caravan:
        case PlanKind::CaravanAmbush: {
            const Caravan* k = nullptr;
            for (const auto& c : caravans_)
                if (c.id == l.plan.source) k = &c;
            if (!k) {
                endLead(l, LeadState::Void, "The caravan never came.");
            } else if (l.plan.kind == PlanKind::Caravan) {
                if (k->state == Caravan::State::Arrived) endLead(l, LeadState::Missed, std::format("The caravan reached {} safely.", k->to));
                else endLead(l, LeadState::Void, std::format("Someone else fell on the caravan bound for {} before you.", k->to));
            } else {
                if (k->state == Caravan::State::Raided && !k->raidedByPlayer) endLead(l, LeadState::Missed, std::format("You weren't there. {} fell on the caravan bound for {}.", capital(who), k->to));
                else endLead(l, LeadState::Void, std::format("The caravan bound for {} came through without {}.", k->to, who));
            }
            break;
        }
        case PlanKind::Treasury: endLead(l, LeadState::Moved, std::format("{} moved their coin from {} before you came.", capital(who), l.plan.place)); break;
        case PlanKind::Supplies: endLead(l, LeadState::Void, std::format("The stores at {} are gone already.", l.plan.place)); break;
        case PlanKind::Leader: {
            const Person* t = person(l.plan.target);
            endLead(l, LeadState::Void, t && !t->alive ? std::format("{} is dead; someone found {} before you.", t->displayName(), him(*t)) : std::format("{} no longer leads {}.", t ? t->displayName() : "He", who));
            break;
        }
        case PlanKind::Event: {
            const PlannedEvent* e = plannedEvent(l.plan.source);
            const std::string how = e && !e->outcome.empty() ? " " + e->outcome : std::string{};
            if (!e) endLead(l, LeadState::Void, std::format("Whatever {} meant to do at {}, it came to nothing.", who, l.plan.place));
            else if (e->state == PlannedState::Done) endLead(l, LeadState::Missed, std::format("You were too late: {} went to {} at {}.{}", who, l.plan.verb, l.plan.place, how));
            else if (e->state == PlannedState::Foiled && (e->foiledByPlayer || e->live)) foilLead(l);  // stopped in front of him
            else if (e->state == PlannedState::Foiled) endLead(l, LeadState::Void, std::format("Someone stopped {} at {} before you could.{}", who, l.plan.place, how));
            else endLead(l, LeadState::Void, std::format("{} never went to {}: it came to nothing.{}", capital(who), l.plan.verb, how));
            break;
        }
        default: break;
        }
    }
}

// Daily: does his outfit learn that he talked? If so, the plan may move, and he pays for it.
void World::leadInformantsDaily() {
    for (auto& inf : leadInformants_) {
        if (inf.done) continue;
        Person* p = person(inf.who);
        Outfit* o = outfit(inf.outfit);
        if (!p || !o || !o->present() || inf.checks >= R::kLearnChecks) {
            inf.done = true;
            continue;
        }
        const bool silent = !p->alive || p->captive;  // the secret died with him (or went below with him)
        ++inf.checks;
        float c = R::kLearnBase + (jobsOf(o->id).spies ? R::kLearnSpies : 0.0f);
        if (inf.checks == 1 && inf.witnessed) c += R::kLearnWitnessed;
        if (silent && !inf.witnessed) c = 0;
        if (!silent && p->outfit == inf.outfit) c += R::kLearnHome * static_cast<float>(inf.checks);
        c *= std::max(0.0f, settings_.intel.learnScale);
        if (!rng_.chance(c)) {
            if (silent && !inf.witnessed) inf.done = true;
            continue;
        }
        inf.done = true;
        if (auto it = std::ranges::find_if(leads_, [&](const Lead& l) { return l.id == inf.lead; }); it != leads_.end() && it->state == LeadState::Active && it->real &&
                                                                                                         rng_.chance(R::kMoveChance))
            moveLead(*it, *p);
        if (p->alive && !p->quit && p->outfit == inf.outfit) punishInformant(inf);
    }
    std::erase_if(leadInformants_, [&](const Informant& i) { return i.done && now_ - i.at > std::int64_t{ 30 } * kHoursPerDay; });
}

void World::punishInformant(Informant& inf) {
    Person& p = people_.at(inf.who);
    Outfit& o = outfits_[inf.outfit];
    const Person* l = person(o.leader);
    const bool hard = o.kind == OutfitKind::Covert || o.kind == OutfitKind::Cult ||
                      (l && (l->temper == Temper::Hothead || l->temper == Temper::Proud || l->temper == Temper::Cold));
    const auto& w = hard ? R::kPunishHard : R::kPunishSoft;
    const float forgive = std::max(0.0f, 1.0f - w[0] - w[1] - w[2]);
    std::array<float, 4> weights{ w[0], w[1], w[2], forgive };
    if (shieldedFromSim(p) || p.tier == Tier::Leader) weights[0] = weights[1] = 0;  // the sim never kills or drives out its last seats
    if (std::ranges::none_of(weights, [](float x) { return x > 0; })) weights[3] = 1;
    const int year = dateOf(now_).year;
    switch (rng_.weighted(weights)) {
    case 0:
        p.story.push_back({ year, std::format("Killed by {} own for talking to the player.", his(p)) });
        log(EventKind::Betrayal, std::format("{} learned that {} talked. {} was found with {} throat cut.", capital(o.name), p.displayName(), He(p), his(p)), { p.id }, o.id,
            kNoOutfit, p.lastSeenHold, true);
        recordDeath(p.id, false, p.lastSeenHold);
        break;
    case 1: {
        if (o.leader == p.id) o.leader = kNoPerson;
        p.outfit = kNoOutfit;
        p.tier = Tier::None;
        p.nemesis = p.nemesis && p.grudge > 0;
        p.memories.push_back({ now_, std::format("hunted as a traitor by {}", o.name), 3.0f });
        p.story.push_back({ year, std::format("Hunted as a traitor by {} after he talked to the player.", o.name) });
        log(EventKind::Betrayal, std::format("{} learned that {} talked. {} is hunted as a traitor now, and on the run.", capital(o.name), p.displayName(), He(p)), { p.id }, o.id,
            kNoOutfit, p.lastSeenHold, true);
        break;
    }
    case 2:
        if (p.tier != Tier::Soldier && p.tier != Tier::None && p.tier != Tier::Leader) p.tier = Tier::Soldier;
        p.might = std::max(-3, p.might - 1);
        p.stress = std::min(1.0f, p.stress + 0.2f);
        p.story.push_back({ year, "Beaten and broken in rank by his own for talking to the player." });
        log(EventKind::Betrayal, std::format("{} learned that {} talked. {} was beaten and broken in rank.", capital(o.name), p.displayName(), He(p)), { p.id }, o.id, kNoOutfit,
            p.lastSeenHold, true);
        break;
    default:
        p.story.push_back({ year, "Forgiven by his own for talking to the player, but not trusted again." });
        break;
    }
}

// ---- persistence --------------------------------------------------------------------------------------------------

namespace {
json planToJson(const Plan& p) {
    return json{ { "kind", static_cast<int>(p.kind) }, { "source", p.source }, { "provider", p.provider }, { "outfit", p.outfit }, { "against", p.against },
                 { "target", p.target }, { "party", p.party }, { "unnamed", p.unnamed }, { "verb", p.verb }, { "place", p.place }, { "hold", p.hold },
                 { "location", p.location }, { "form", p.form }, { "road", p.road }, { "from", p.from }, { "until", p.until } };
}
Plan planFromJson(const json& j, const std::vector<OutfitId>& remap) {
    auto re = [&](OutfitId id) { return id < remap.size() ? remap[id] : kNoOutfit; };
    Plan p;
    p.kind = static_cast<PlanKind>(j.value("kind", 0));
    p.source = j.value("source", 0u);
    p.provider = j.value("provider", std::string{});
    p.outfit = re(j.value("outfit", kNoOutfit));
    p.against = re(j.value("against", kNoOutfit));
    p.target = j.value("target", kNoPerson);
    p.party = j.value("party", std::vector<PersonId>{});
    p.unnamed = j.value("unnamed", 0);
    p.verb = j.value("verb", std::string{});
    p.place = j.value("place", std::string{});
    p.hold = j.value("hold", std::string{});
    p.location = j.value("location", std::string{});
    p.form = j.value("form", std::string{});
    p.road = j.value("road", false);
    p.from = j.value("from", std::int64_t{ 0 });
    p.until = j.value("until", std::int64_t{ 0 });
    return p;
}
}  // namespace

void World::intelToJson(json& root) const {
    json leads = json::array();
    for (const auto& l : leads_)
        leads.push_back({ { "id", l.id }, { "plan", planToJson(l.plan) }, { "informant", l.informant }, { "real", l.real }, { "ambush", l.ambush },
                          { "state", static_cast<int>(l.state) }, { "learned", l.learned }, { "ended", l.ended }, { "reached", l.reached }, { "fought", l.fought },
                          { "down", l.down }, { "slot", l.slot }, { "title", l.title }, { "objective", l.objective }, { "outcome", l.outcome } });
    json infs = json::array();
    for (const auto& i : leadInformants_)
        infs.push_back({ { "who", i.who }, { "outfit", i.outfit }, { "lead", i.lead }, { "at", i.at }, { "witnessed", i.witnessed }, { "checks", i.checks }, { "done", i.done } });
    json talked = json::array();
    for (const auto& [id, n] : talked_) talked.push_back({ id, n });
    root["intel"] = { { "nextLead", nextLead_ }, { "leads", leads }, { "informants", infs }, { "talked", talked } };
}

void World::intelFromJson(const json& root, const std::vector<OutfitId>& remap) {
    auto it = root.find("intel");
    if (it == root.end()) return;
    const json& j = *it;
    auto re = [&](OutfitId id) { return id < remap.size() ? remap[id] : kNoOutfit; };
    nextLead_ = j.value("nextLead", 1u);
    for (const auto& lj : j.value("leads", json::array())) {
        Lead l;
        l.id = lj.value("id", 0u);
        l.plan = planFromJson(lj.at("plan"), remap);
        l.informant = lj.value("informant", kNoPerson);
        l.real = lj.value("real", true);
        l.ambush = lj.value("ambush", false);
        l.state = static_cast<LeadState>(lj.value("state", 0));
        l.learned = lj.value("learned", std::int64_t{ 0 });
        l.ended = lj.value("ended", std::int64_t{ 0 });
        l.reached = lj.value("reached", false);
        l.fought = lj.value("fought", std::vector<PersonId>{});
        l.down = lj.value("down", std::vector<PersonId>{});
        l.slot = lj.value("slot", -1);
        l.title = lj.value("title", std::string{});
        l.objective = lj.value("objective", std::string{});
        l.outcome = lj.value("outcome", std::string{});
        leads_.push_back(std::move(l));
    }
    for (const auto& ij : j.value("informants", json::array())) {
        Informant i;
        i.who = ij.value("who", kNoPerson);
        i.outfit = re(ij.value("outfit", kNoOutfit));
        i.lead = ij.value("lead", 0u);
        i.at = ij.value("at", std::int64_t{ 0 });
        i.witnessed = ij.value("witnessed", false);
        i.checks = ij.value("checks", 0);
        i.done = ij.value("done", false);
        leadInformants_.push_back(i);
    }
    for (const auto& t : j.value("talked", json::array()))
        if (t.is_array() && t.size() == 2) talked_[t[0].get<PersonId>()] = t[1].get<int>();
}

}  // namespace gb
