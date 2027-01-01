// Raids between outfits (gb/raids.h, data/raids.json, rules_raids.h). Each raid is a planned event of kind "raid" on the
// shared model (gb/planned.h, world_planned.cpp): the place, the window and the raiders are the event's; what is only a
// raid's (the target outfit, the motive, what the player knows and did) is kept here and saved under "raids".
// The generic poll never stages a raid (stageable: false): raidStage places both sides, and raidEnded settles it.
#include "gb/calendar.h"
#include "gb/world.h"
#include "rules.h"
#include "rules_alife.h"
#include "rules_gear.h"
#include "rules_raids.h"

#include <algorithm>
#include <format>
#include <nlohmann/json.hpp>

namespace gb {

using json = nlohmann::json;
namespace R = rules::raids;

namespace {

std::string cap(std::string s) {
    if (!s.empty()) s[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(s[0])));
    return s;
}

bool pending(const Raid& r) { return r.end == RaidEnd::Pending; }

// The hours a kind of outfit likes to strike: outlaws by night, armies and orders at dawn, families of an evening.
bool goodHour(const Outfit& o, int hour) {
    switch (o.kind) {
    case OutfitKind::Army:
    case OutfitKind::Order: return hour >= 4 && hour <= 6;
    case OutfitKind::Family:
    case OutfitKind::Guild: return hour >= 19 && hour <= 22;
    default: return hour >= 22 || hour <= 2;
    }
}

SpotKind spotFor(RaidTarget k) {
    switch (k) {
    case RaidTarget::Caravan: return SpotKind::Road;
    case RaidTarget::Home: return SpotKind::Home;
    case RaidTarget::Mine:
    case RaidTarget::Farm: return SpotKind::Farm;
    case RaidTarget::Stores: return SpotKind::Shop;
    default: return SpotKind::Keep;
    }
}

std::string whenText(std::int64_t now, std::int64_t from) {
    const std::int64_t ahead = from - now;
    const int h = dateOf(from).hour;
    const char* part = h >= 20 || h < 4 ? "night" : h < 8 ? "dawn" : h < 17 ? "day" : "evening";
    if (ahead <= 0) return "now";
    if (ahead < 18) return std::format("this {}", part);
    if (ahead < 42) return std::format("tomorrow {}", h >= 20 || h < 4 ? "night" : part);
    return std::format("in {} days, by {}", (ahead + 12) / kHoursPerDay, part);
}

}  // namespace

// ---- registration and lookups ----------------------------------------------------------------------------------------

bool World::raidsOn() const { return settings_.raids.enabled; }

void World::registerRaids() {
    PlannedHandler h;
    h.resolve = [this](PlannedEvent& e, const PlannedReport* r) { resolveRaid(e, r); };
    h.still = [this](const PlannedEvent& e) { return raidStill(e); };
    h.stageable = [](const PlannedEvent&) { return false; };  // raidStage places both sides; the generic poll never does
    addPlannedHandler("raid", std::move(h));
}

Raid* World::raidOf(PlannedId id) {
    for (auto& r : raids_)
        if (r.event == id) return &r;
    return nullptr;
}
const Raid* World::raid(PlannedId id) const {
    for (const auto& r : raids_)
        if (r.event == id) return &r;
    return nullptr;
}

bool World::raidMember(OutfitId o) const { return raidHooks_.member && o != kNoOutfit && raidHooks_.member(o); }

std::vector<OutfitId> World::raidAllies(OutfitId o) const {
    if (raidHooks_.allies) return raidHooks_.allies(o);
    std::vector<OutfitId> out;
    for (const auto& x : outfits_)
        if (x.id != o && x.present() && relationValue(o, x.id) >= 50.0f) out.push_back(x.id);
    return out;
}

bool World::mayRaid(const Outfit& o) const {
    if (!o.present() || o.lastStand() || o.kind == OutfitKind::Brood || o.kind == OutfitKind::Horde) return false;
    if (std::ranges::find(data_.raids.never, o.key) != data_.raids.never.end()) return false;
    if (o.supplies < R::kMinSupplies || strength(o) < 4) return false;
    if (auto it = raidCooldown_.find(o.id); it != raidCooldown_.end() && it->second > now_) return false;
    return std::ranges::none_of(raids_, [&](const Raid& r) { return pending(r) && r.raiders == o.id; });
}

bool World::mayBeRaided(const Outfit& raiders, const Outfit& target) const {
    if (!target.present() || target.id == raiders.id) return false;
    if (!raiders.storyWar.empty() && raiders.storyWar == target.storyWar) return false;  // story wars: only the quests (and jobs)
    return !atPeaceAlways(raiders, target);
}

float World::raidStanding(OutfitId o) const {
    const Outfit* x = outfit(o);
    return x ? standing(o, Party::player()) - x->playerHeat * 0.5f : 0.0f;
}

bool World::playerMayJoin(const Raid& r) const {
    const Outfit* a = outfit(r.raiders);
    if (!a) return false;
    if (raidMember(r.raiders)) return true;
    return raidStanding(r.raiders) >= R::kJoinStanding && a->playerHeat < R::kJoinHeatMax;
}

// ---- planning ------------------------------------------------------------------------------------------------------------

// Where and on what: fills the raid's index fields and the spot. false = nothing of that kind to raid.
bool World::pickRaidTarget(Raid& r, RaidTarget kind, int index, Spot& spot, std::string& place) {
    const Outfit& t = outfits_[r.target];
    const Outfit& a = outfits_[r.raiders];
    auto cooled = [&](const std::string& key) { auto it = raidPlaceCooldown_.find(key); return it == raidPlaceCooldown_.end() || it->second <= now_; };
    auto campOk = [&](int i) {
        const Camp& c = camps_[static_cast<std::size_t>(i)];
        if (c.holder != t.id || c.clearedUntil > now_ || !c.gateQuest.empty() || c.hold.empty()) return false;  // a quest seals it: never
        if (c.dark == "hive" && !dweller(a.id)) return false;  // no one storms a hive
        return cooled(c.name);
    };
    auto useCamp = [&](int i) {
        const Camp& c = camps_[static_cast<std::size_t>(i)];
        r.camp = i;
        spot = { SpotKind::Keep, c.name, c.hold, {}, c.location, c.form };
        place = c.name;
    };
    auto pickCamp = [&](std::vector<int> cands) {
        if (cands.empty()) return false;
        // Nearer is likelier: camps on the raiders' own ground first.
        std::vector<float> w;
        for (int i : cands) w.push_back(std::ranges::find(a.holds, camps_[static_cast<std::size_t>(i)].hold) != a.holds.end() ? 3.0f : 1.0f);
        useCamp(cands[raidRng_.weighted(w)]);
        return true;
    };
    r.kind = kind;
    switch (kind) {
    case RaidTarget::Camp: {
        if (index >= 0) {
            if (index >= static_cast<int>(camps_.size())) return false;
            const Camp& c = camps_[static_cast<std::size_t>(index)];
            if (c.holder != t.id || !c.gateQuest.empty() || c.hold.empty()) return false;  // a quest seals it, even for a job
            useCamp(index);
            return true;
        }
        std::vector<int> c;
        for (int i = 0; i < static_cast<int>(camps_.size()); ++i)
            if (campOk(i)) c.push_back(i);
        return pickCamp(std::move(c));
    }
    case RaidTarget::Leader: {
        const Person* l = person(t.leader);
        if (!l || !l->active()) return false;
        int at = treasuryCamp(t.id);
        if (at < 0 || !campOk(at)) {
            at = -1;
            for (int i = 0; i < static_cast<int>(camps_.size()) && at < 0; ++i)
                if (campOk(i)) at = i;
        }
        if (at < 0) return false;
        useCamp(at);
        r.leader = l->id;
        place = std::format("{}'s hall at {}", l->displayName(), camps_[static_cast<std::size_t>(at)].name);
        return true;
    }
    case RaidTarget::Caravan: {
        for (const auto& k : caravans_) {
            if (k.outfit != t.id || k.state != Caravan::State::Underway || k.encountered || (index > 0 && k.id != static_cast<std::uint32_t>(index))) continue;
            if (k.arrives - std::max(now_ + 2, k.departs + 1) < 4) continue;  // no time left to set an ambush
            if (std::ranges::any_of(raids_, [&](const Raid& x) { return pending(x) && x.caravan == k.id; })) continue;
            r.caravan = k.id;
            spot = { SpotKind::Road, std::format("the road to {}", k.to), k.toHold.empty() ? k.fromHold : k.toHold, {}, {}, {} };
            place = std::format("a supply caravan of {} bound for {}", t.name, k.to);
            return true;
        }
        return false;
    }
    case RaidTarget::Stores: {
        // A place of theirs that is a store (a meadery, an office), else the camp where they keep their supplies.
        std::vector<int> places;
        for (int i = 0; i < static_cast<int>(data_.raids.places.size()); ++i) {
            const RaidPlace& p = data_.raids.places[static_cast<std::size_t>(i)];
            if (p.owner == t.key && p.kind == RaidTarget::Stores && cooled(p.name) && (index < 0 || index == i)) places.push_back(i);
        }
        if (!places.empty()) {
            const int i = places[static_cast<std::size_t>(raidRng_.range(0, static_cast<int>(places.size()) - 1))];
            const RaidPlace& p = data_.raids.places[static_cast<std::size_t>(i)];
            r.place = i;
            spot = { SpotKind::Shop, p.name, p.hold, p.town, p.location, p.form };
            place = p.name;
            return true;
        }
        const int s = suppliesCamp(t.id);
        if (s < 0 || !campOk(s)) return false;
        useCamp(s);
        place = std::format("{}'s stores at {}", t.name, camps_[static_cast<std::size_t>(s)].name);
        return true;
    }
    default: {
        std::vector<int> places;
        for (int i = 0; i < static_cast<int>(data_.raids.places.size()); ++i) {
            const RaidPlace& p = data_.raids.places[static_cast<std::size_t>(i)];
            if (p.owner == t.key && p.kind == kind && cooled(p.name) && (index < 0 || index == i)) places.push_back(i);
        }
        if (places.empty()) return false;
        const int i = places[static_cast<std::size_t>(raidRng_.range(0, static_cast<int>(places.size()) - 1))];
        const RaidPlace& p = data_.raids.places[static_cast<std::size_t>(i)];
        r.place = i;
        spot = { spotFor(kind), p.name, p.hold, p.town, p.location, p.form };
        place = p.name;
        return true;
    }
    }
}

std::optional<PlannedId> World::planRaid(OutfitId raiders, OutfitId target, RaidMotive motive, std::optional<RaidTarget> kind, int index,
                                         std::int64_t leadHours) {
    Outfit* a = outfit(raiders);
    Outfit* t = outfit(target);
    if (!a || !t || !mayBeRaided(*a, *t)) return std::nullopt;
    if (!a->present() || a->power() || a->kind == OutfitKind::Brood || a->kind == OutfitKind::Horde) return std::nullopt;
    Raid r;
    r.raiders = raiders;
    r.target = target;
    r.motive = motive;
    Spot spot;
    std::string place;
    bool found = false;
    if (kind) {
        found = pickRaidTarget(r, *kind, index, spot, place);
    } else {
        // What a motive goes for: war hits camps, stores, caravans and leaders; loot goes for coin; revenge for what hurts.
        std::vector<RaidTarget> order;
        switch (motive) {
        case RaidMotive::War:
        case RaidMotive::Ally: order = { RaidTarget::Camp, RaidTarget::Stores, RaidTarget::Caravan, RaidTarget::Leader, RaidTarget::Mine }; break;
        case RaidMotive::Revenge: order = { RaidTarget::Home, RaidTarget::Leader, RaidTarget::Camp, RaidTarget::Stores, RaidTarget::Farm }; break;
        default: order = { RaidTarget::Caravan, RaidTarget::Mine, RaidTarget::Farm, RaidTarget::Stores, RaidTarget::Camp }; break;
        }
        // Shuffle lightly: the first fitting kind is likeliest, but not certain.
        for (std::size_t i = 0; i + 1 < order.size(); ++i)
            if (raidRng_.chance(0.35f)) std::swap(order[i], order[i + 1]);
        for (RaidTarget k : order)
            if ((found = pickRaidTarget(r, k, -1, spot, place))) break;
    }
    if (!found || spot.hold.empty()) return std::nullopt;

    // When: a few days out, at the hour such men strike.
    std::int64_t from = now_ + (leadHours >= 0 ? leadHours : raidRng_.range(R::kLeadMin, R::kLeadMax));
    if (leadHours < 0)
        for (int i = 0; i < kHoursPerDay && !goodHour(*a, dateOf(from).hour); ++i) ++from;
    std::int64_t until = from + raidRng_.range(R::kWindowMin, R::kWindowMax);
    if (r.kind == RaidTarget::Caravan) {
        for (const auto& k : caravans_)
            if (k.id == r.caravan) {
                from = std::clamp<std::int64_t>(from, std::max(now_ + 2, k.departs + 1), k.arrives - 3);
                until = std::min(k.arrives - 1, from + R::kWindowMax);
            }
    }

    // Who: a lead and a few named men, and a share of the men.
    PlannedEvent e;
    e.kind = "raid";
    e.outfit = raiders;
    e.against = target;
    e.target = r.leader;
    e.targetWho = t->name;
    e.spot = spot;
    e.from = from;
    e.until = until;
    std::vector<PersonId> pool = roster(raiders);
    const bool small = pool.size() <= 4;
    std::erase_if(pool, [&](PersonId id) {
        const Person& p = people_.at(id);
        return untouchable(p) || (p.tier == Tier::Leader && !small) || p.crippled;
    });
    std::ranges::stable_sort(pool, [&](PersonId x, PersonId y) { return people_.at(x).tier < people_.at(y).tier; });
    if (pool.size() > static_cast<std::size_t>(R::kNamedMax)) {
        // The highest-ranking man leads; the rest are drawn.
        std::vector<PersonId> crew{ pool.front() };
        std::vector<PersonId> rest(pool.begin() + 1, pool.end());
        while (crew.size() < static_cast<std::size_t>(R::kNamedMax) && !rest.empty()) {
            const std::size_t i = static_cast<std::size_t>(raidRng_.range(0, static_cast<int>(rest.size()) - 1));
            crew.push_back(rest[i]);
            rest.erase(rest.begin() + static_cast<std::ptrdiff_t>(i));
        }
        pool = std::move(crew);
    }
    e.actors = pool;
    e.unnamed = std::min(a->men, std::clamp(static_cast<int>(static_cast<float>(a->men) * R::kMenShare), R::kMenMin, R::kMenMax));
    if (e.actors.empty() && e.unnamed <= 0) return std::nullopt;
    static constexpr std::string_view kVerb[]{ "raid {}", "fall on {}", "raid {}", "raid {}", "burn {}", "sack {}", "burn {}", "go for {}", "fight on {}" };
    static_assert(std::size(kVerb) == static_cast<std::size_t>(RaidTarget::Count));
    e.verb = std::vformat(kVerb[static_cast<int>(r.kind)], std::make_format_args(place));

    // An ally at war may send men along.
    if (motive == RaidMotive::War || motive == RaidMotive::Revenge || motive == RaidMotive::Ally)
        for (OutfitId al : raidAllies(raiders)) {
            const Outfit* x = outfit(al);
            if (!x || al == target || !x->present() || !raidRng_.chance(0.3f) || relationValue(al, target) > 0) continue;
            r.raiderAllies.push_back(al);
            r.allyMen += raidRng_.range(R::kAllyMenMin, R::kAllyMenMax);
            break;
        }
    r.suppliesAtPlan = !suppliesBurned(raiders);
    r.event = planEvent(std::move(e)).id;
    raids_.push_back(std::move(r));
    return raids_.back().event;
}

// The law's purge of an outlaw camp (camps-hideouts' lawful raids), as a raid: planned, then fought or missed.
void World::lawfulRaidPlans() {
    for (std::size_t i = 0; i < camps_.size(); ++i) {
        const Camp& c = camps_[i];
        if (c.holder == kNoOutfit || !outlaw(c.holder) || c.hold.empty() || c.dark == "hive" || !c.gateQuest.empty()) continue;
        const Outfit& holder = outfits_[c.holder];
        if (!holder.present()) continue;
        for (const auto& law : outfits_) {
            if (!law.present() || !rules::raidsOutlaws(law.kind) || outlaw(law.id) || !mayRaid(law)) continue;
            if (std::ranges::find(law.holds, c.hold) == law.holds.end()) continue;
            const float hate = relationValue(law.id, holder.id) < -40 ? 1.5f : 1.0f;
            if (!raidRng_.chance(rules::kLawfulRaidChance * hate * (1.0f + static_cast<float>(law.men) / 40.0f) * settings_.raids.rate)) continue;
            if (planRaid(law.id, holder.id, RaidMotive::Purge, RaidTarget::Camp, static_cast<int>(i))) return;  // one a day across Skyrim at most
        }
    }
}

// Raid jobs (raid_fort, raid_settlers...) on a camp become raids: the job's effect is the jobs system's, the fighting ours.
void World::linkRaidContracts() {
    for (auto& c : contracts_) {
        if (c.state != JobState::Active || !c.type.starts_with("raid") || c.targetCamp < 0 || c.due - now_ < 14) continue;
        if (std::ranges::any_of(raids_, [&](const Raid& r) { return r.contract == c.id; })) continue;
        const Outfit* w = outfit(c.worker);
        const OutfitId tgt = c.targetOutfit != kNoOutfit ? c.targetOutfit : camps_[static_cast<std::size_t>(c.targetCamp)].holder;
        if (!w || !w->present() || tgt == kNoOutfit) continue;
        const std::int64_t lead = raidRng_.range(6, static_cast<int>(std::max<std::int64_t>(7, c.due - now_ - 8)));
        // Story-war forts are raided through jobs only: a contract is allowed across a story war (never cleared, see jobs).
        Outfit* a = outfit(c.worker);
        Outfit* t = outfit(tgt);
        if (!a || !t || t->id == a->id || !t->present()) continue;
        const std::string war = a->storyWar;
        a->storyWar.clear();  // let planRaid past the story-war check for this one job
        auto id = planRaid(c.worker, tgt, RaidMotive::Contract, RaidTarget::Camp, c.targetCamp, lead);
        a->storyWar = war;
        if (!id) continue;
        Raid* r = raidOf(*id);
        r->contract = c.id;
        if (const PlannedEvent* e = plannedEvent(*id); e && e->until >= c.due) c.due = e->until + 1;
    }
}

// A rival waiting on a caravan's road (camps-hideouts decides it when the cart sets out) becomes a raid.
void World::linkRaidCaravans() {
    for (auto& k : caravans_) {
        if (k.state != Caravan::State::Underway || k.trade || k.ambusher == kNoOutfit || k.encountered) continue;  // a trade cart is held up, not raided in force
        const Outfit& amb = outfits_[k.ambusher];
        if (!amb.present() || amb.kind == OutfitKind::Brood || amb.kind == OutfitKind::Horde) continue;
        if (k.arrives - std::max(now_ + 2, k.departs + 1) < 4) continue;  // too late: camps-hideouts settles it as before
        if (planRaid(k.ambusher, k.outfit, RaidMotive::Loot, RaidTarget::Caravan, static_cast<int>(k.id), 0)) k.ambusher = kNoOutfit;
    }
}

void World::raidsDaily() {
    if (!raidsOn() || historyMode_) return;
    const float rate = settings_.raids.rate;
    linkRaidContracts();
    linkRaidCaravans();
    auto planned = [&] { return static_cast<int>(std::ranges::count_if(raids_, pending)); };

    // Wars: both sides raid.
    for (const auto& w : wars_) {
        if (!w.running() || planned() >= R::kMaxPlanned) continue;
        for (OutfitId side : { w.attacker, w.defender }) {
            const OutfitId other = side == w.attacker ? w.defender : w.attacker;
            if (!mayRaid(outfits_[side]) || !raidRng_.chance(R::kWarChance * rate)) continue;
            // Now and then the raiders ask an ally to strike instead.
            if (raidRng_.chance(R::kAllyAsk))
                for (OutfitId al : raidAllies(side))
                    if (al != other && mayRaid(outfits_[al]) && relationValue(al, other) < 0 && planRaid(al, other, RaidMotive::Ally)) goto nextSide;
            planRaid(side, other, RaidMotive::War);
        nextSide:;
        }
    }
    // Old grievances on shared ground.
    for (std::size_t i = 0; i < outfits_.size() && planned() < R::kMaxPlanned; ++i)
        for (std::size_t j = 0; j < outfits_.size(); ++j) {
            if (i == j) continue;
            const Outfit& a = outfits_[i];
            const Outfit& b = outfits_[j];
            if (!mayBeRaided(a, b) || b.power() || warBetween(a.id, b.id)) continue;
            const Relation* rel = nullptr;
            if (auto it = relations_.find({ std::min(a.id, b.id), std::max(a.id, b.id) }); it != relations_.end()) rel = &it->second;
            if (!rel || rel->value > R::kRevengeRelation || rel->grievance < R::kRevengeGrievance || rel->truceUntil > now_) continue;
            // mayRaid counts the whole roster, so it comes last: first, it was most of the day's work.
            if (!sharesGround(a, b, nullptr) || !mayRaid(a) || !raidRng_.chance(R::kRevengeChance * rate * surgeOf(a.id, &Surge::raids))) continue;
            planRaid(a.id, b.id, RaidMotive::Revenge);
        }
    // Lore preying.
    for (const auto& p : data_.raids.preys) {
        if (planned() >= R::kMaxPlanned) break;
        const Outfit* a = outfitByKey(p.raider);
        const Outfit* t = outfitByKey(p.target);
        if (!a || !t || !mayRaid(*a) || !raidRng_.chance(R::kPreyChance * p.weight * rate * surgeOf(a->id, &Surge::raids))) continue;
        const RaidTarget k = p.on[static_cast<std::size_t>(raidRng_.range(0, static_cast<int>(p.on.size()) - 1))];
        planRaid(a->id, t->id, RaidMotive::Loot, k);
    }
    if (settings_.raids.lawful) lawfulRaidPlans();
    raidsLearnDaily();
    // Old ones go.
    std::erase_if(raids_, [&](const Raid& r) { return !pending(r) && now_ - r.ended > std::int64_t{ R::kKeepEndedDays } * kHoursPerDay; });
    std::erase_if(raidPlaceCooldown_, [&](const auto& kv) { return kv.second <= now_; });
}

// ---- finding out ---------------------------------------------------------------------------------------------------------

void World::raidsLearnDaily() {
    for (auto& r : raids_) {
        PlannedEvent* e = plannedEvent(r.event);
        if (!pending(r) || !e || e->state != PlannedState::Planned) continue;
        const Outfit& a = outfits_[r.raiders];
        const Outfit& t = outfits_[r.target];
        // The target's own eyes: it prepares, calls on its allies, and may ask the player.
        if (!r.prepared && raidRng_.chance(R::kTargetLearns * (jobsOf(t.id).spies ? 2.0f : 1.0f))) {
            r.prepared = true;
            for (OutfitId al : raidAllies(t.id))
                if (al != r.raiders && outfits_[al].present() && r.targetAllies.size() < 2 && raidRng_.chance(0.5f)) r.targetAllies.push_back(al);
            const float s = raidStanding(t.id);
            const bool friendly = s >= R::kAskStanding || (lawfulOutfit(t.id) && t.playerHeat < R::kAskNeutralHeat) || raidMember(t.id);
            if (settings_.raids.askHelp && friendly && r.side != RaidSide::Raid && !r.askedPlayer) {
                r.askedPlayer = true;
                r.helpOffered = true;
            }
        }
        // One of the raiders who owes the player sends word.
        if (r.known == RaidSource::None && settings_.raids.signs)
            for (auto& le : ledger_) {
                if (le.creditor != Party::player() || le.debtor.kind != PartyKind::Person || le.favour < R::kDebtorOwed || le.gold > 0) continue;
                const Person* d = person(le.debtor.id);
                if (!d || !d->active() || d->outfit != r.raiders || !raidRng_.chance(R::kDebtorTip)) continue;
                learnRaid(r.event, RaidSource::Debtor);
                le.favour = std::max(0.0f, le.favour - 15.0f);
                le.lastRepaid = now_;
                ++le.repaid;
                raidNews_.push_back(std::format("{} of {}, who owes you, sends word: they mean to {} {}.", d->displayName(), a.name, e->verb,
                                                whenText(now_, e->from)));
                break;
            }
    }
}

bool World::learnRaid(PlannedId id, RaidSource how) {
    Raid* r = raidOf(id);
    if (!r || !pending(*r) || r->known != RaidSource::None) return false;
    r->known = how;
    r->knownAt = now_;
    return true;
}

std::optional<RaidSign> World::raidSign(const PlanContext& ctx) {
    if (!raidsOn() || !settings_.raids.signs || ctx.inQuestScene) return std::nullopt;
    const bool roll = now_ != lastRaidSignRoll_;  // the chances are per game hour
    lastRaidSignRoll_ = now_;
    for (auto& r : raids_) {
        PlannedEvent* e = plannedEvent(r.event);
        if (!pending(r) || !e || e->state != PlannedState::Planned || now_ >= e->from) continue;
        const Outfit& a = outfits_[r.raiders];
        const Outfit& t = outfits_[r.target];
        const std::string when = whenText(now_, e->from);
        auto sign = [&](RaidSource s, std::string text) {
            RaidSign out;
            out.id = r.event;
            out.source = s;
            out.text = std::move(text);
            if (s != RaidSource::Courier) learnRaid(r.event, s);
            return out;
        };
        if (r.camp >= 0 && fortNotTheirs(camps_[static_cast<std::size_t>(r.camp)])) continue;
        const bool atPlace = atSpot(e->spot, ctx) || (!e->spot.town.empty() && ctx.town == e->spot.town);
        if (r.kind != RaidTarget::Field && r.prepared && !r.frightened && atPlace) {
            r.frightened = true;
            return sign(RaidSource::Frightened, std::format("{} at {} are barring the doors: word is {} are coming, {}.", t.name, e->spot.name, a.name, when));
        }
        if (r.known != RaidSource::None) continue;
        if (r.kind != RaidTarget::Field && !r.scouted && now_ >= e->from - R::kScoutHours && atPlace) {
            r.scouted = true;
            return sign(RaidSource::Scouts, std::format("Scouts of {} are watching {}. They mean to {} {}.", a.name, e->spot.name, e->verb, when));
        }
        if (!roll) continue;
        const bool inRaidersTown = !ctx.town.empty() && std::ranges::find(a.holds, ctx.hold) != a.holds.end();
        bool inRaidersCamp = false;
        for (const auto& c : camps_)
            if (c.holder == a.id && !c.location.empty() && std::ranges::find(ctx.locations, c.location) != ctx.locations.end()) inRaidersCamp = true;
        if (!r.overheard && (inRaidersCamp || inRaidersTown) && raidRng_.chance(R::kOverheardPerHour * (inRaidersCamp ? 3.0f : 1.0f))) {
            r.overheard = true;
            return sign(RaidSource::Overheard, std::format("You overhear men of {}: they mean to {} {}.", a.name, e->verb, when));
        }
        if (!r.rumoured && !ctx.town.empty() && (ctx.hold == e->spot.hold || inRaidersTown) && raidRng_.chance(R::kRumourPerHour)) {
            r.rumoured = true;
            return sign(RaidSource::Rumour, std::format("In {} they whisper that {} mean to {} {}.", ctx.town, a.name, e->verb, when));
        }
        if (!r.courierSent && ctx.outdoors && ctx.town.empty() && std::ranges::find(a.holds, ctx.hold) != a.holds.end() && now_ < e->from - 2 &&
            raidRng_.chance(R::kCourierChance)) {
            r.courierSent = true;
            RaidSign s = sign(RaidSource::Courier, std::format("A rider of {} comes up the road in a hurry.", a.name));
            s.outfitKey = a.key;
            for (PersonId id : roster(a.id))
                if (const Person& p = people_.at(id); p.tier >= Tier::Soldier && p.gameBase && !untouchable(p) &&
                                                      std::ranges::find(e->actors, id) == e->actors.end()) {
                    s.courier = id;
                    break;
                }
            return s;
        }
    }
    return std::nullopt;
}

void World::raidCourierKilled(PlannedId id) {
    Raid* r = raidOf(id);
    const PlannedEvent* e = plannedEvent(id);
    if (!r || !e || !pending(*r)) return;
    if (learnRaid(id, RaidSource::Courier))
        raidNews_.push_back(std::format("Orders on the courier's body: {} will {} {}.", outfits_[r->raiders].name, e->verb, whenText(now_, e->from)));
}

std::vector<std::string> World::takeRaidNews() { return std::exchange(raidNews_, {}); }

std::optional<RaidOffer> World::raidOffer() {
    if (!raidsOn()) return std::nullopt;
    for (auto& r : raids_) {
        const PlannedEvent* e = plannedEvent(r.event);
        if (!pending(r) || !r.helpOffered || !e || e->state != PlannedState::Planned || now_ >= e->until) continue;
        r.helpOffered = false;
        if (r.camp >= 0 && fortNotTheirs(camps_[static_cast<std::size_t>(r.camp)])) continue;  // he would find somebody else there
        learnRaid(r.event, RaidSource::Asked);
        const Outfit& t = outfits_[r.target];
        RaidOffer o;
        o.id = r.event;
        o.from = t.name;
        o.fromKey = t.key;
        o.opens = e->from;
        o.until = e->until;
        o.text = std::format("{} ask your help: {} mean to {} {}. Will you stand with them?", t.name, outfits_[r.raiders].name, e->verb,
                             whenText(now_, e->from));
        return o;
    }
    return std::nullopt;
}

// ---- the player's part ------------------------------------------------------------------------------------------------

// The outfit owes the player less: what it owed him goes first, then it holds the rest against him (heat counts half).
void World::standingLoss(OutfitId o, float amount, const std::string& why) {
    Outfit* x = outfit(o);
    if (!x || amount <= 0) return;
    for (auto& le : ledger_) {
        if (amount <= 0) break;
        if (le.creditor != Party::player() || le.debtor != Party::outfit(o) || le.gold > 0) continue;
        const float take = std::min(le.favour, amount);
        le.favour -= take;
        amount -= take;
    }
    std::erase_if(ledger_, [](const LedgerEntry& le) { return le.favour <= 0.01f && le.gold <= 0; });
    if (amount > 0) x->playerHeat = std::min(100.0f, x->playerHeat + amount * 2.0f);
    (void)why;
}

// The player helped `gainer` against `loser`. A member of the side he wronged counts it twice.
void World::raidStandingMove(OutfitId gainer, OutfitId loser, float favour, float loss, const std::string& why) {
    if (favour > 0 && outfit(gainer)) owe(Party::outfit(gainer), Party::player(), FavourKind::Service, favour, why);
    if (loss > 0) standingLoss(loser, loss * (raidMember(loser) ? R::kBetrayal : 1.0f), why);
}

// The raiders were foiled by the player: the lead holds a grudge, a hot-blooded chief may send men after him.
void World::raidersHoldGrudge(const Raid& r, const PlannedEvent& e) {
    if (!e.actors.empty())
        if (Person* lead = person(e.actors.front()); lead && lead->active()) {
            lead->metPlayer = true;
            lead->grudge += R::kGrudge * settings_.grudgeScale;
            lead->memories.push_back({ now_, std::format("the raid on {} foiled by the stranger", e.spot.name), 1.5f });
            updateHate(*lead);
        }
    Outfit& a = outfits_[r.raiders];
    if (const Person* chief = person(a.leader);
        chief && (chief->temper == Temper::Hothead || chief->temper == Temper::Proud) && a.playerHeat >= 30 && raidRng_.chance(R::kHuntChance)) {
        a.agenda = Agenda::HuntPlayer;
        log(EventKind::Grudge, std::format("{} swore to make the stranger pay for the raid on {}.", chief->displayName(), e.spot.name), { chief->id }, a.id,
            kNoOutfit, e.spot.hold, true);
    }
}

bool World::raidAct(PlannedId id, RaidAct act) {
    Raid* r = raidOf(id);
    PlannedEvent* e = plannedEvent(id);
    if (!r || !e || !pending(*r) || e->state != PlannedState::Planned) return false;
    const Outfit& a = outfits_[r->raiders];
    const Outfit& t = outfits_[r->target];
    switch (act) {
    case RaidAct::Warn: {
        if (r->known == RaidSource::None || r->warned || r->side == RaidSide::Raid) return false;
        r->warned = true;
        r->prepared = true;
        r->side = RaidSide::Defend;
        raidStandingMove(t.id, kNoOutfit, R::kWarnFavour, 0, std::format("warned them that {} meant to {}", a.name, e->verb));
        log(EventKind::PlayerDeed, std::format("You warned {} that {} meant to {}.", t.name, a.name, e->verb), {}, t.id, a.id, e->spot.hold, true);
        if (raidRng_.chance(R::kWarnCallOff)) {
            callOffPlanned(id, std::format("{} called it off: they had been given away.", a.name));
            finishRaid(*r, *e, RaidEnd::CalledOff, true);
            raidStandingMove(t.id, a.id, R::kWarnFavour, raidRng_.chance(0.5f) ? R::kFoilLoss * 0.5f : 0.0f, std::format("spoiled {}'s raid", a.name));
            log(EventKind::PlayerDeed, std::format("{} called off their raid on {}: they had been given away.", a.name, e->spot.name), {}, a.id, t.id,
                e->spot.hold, true);
        }
        return true;
    }
    case RaidAct::Join:
        if (r->known == RaidSource::None || r->side != RaidSide::None || !playerMayJoin(*r)) return false;
        r->side = RaidSide::Raid;
        return true;
    case RaidAct::AcceptHelp:
        if (!r->askedPlayer || r->side == RaidSide::Raid) return false;
        r->helpAccepted = true;
        r->side = RaidSide::Defend;
        learnRaid(id, RaidSource::Asked);
        return true;
    case RaidAct::RefuseHelp:
        if (!r->askedPlayer || r->helpAccepted) return false;
        standingLoss(t.id, R::kRefuseLoss, "turned down their call for help");
        return true;
    }
    return false;
}

void World::raidsOnDeath(PersonId victim, bool byPlayer) {
    for (auto& r : raids_) {
        PlannedEvent* e = plannedEvent(r.event);
        if (!pending(r) || !e || e->state != PlannedState::Planned) continue;
        const auto at = std::ranges::find(e->actors, victim);
        if (at == e->actors.end()) continue;
        if (byPlayer) ++r.playerKills;
        if (at != e->actors.begin()) continue;
        // The raid's lead is dead before it set out.
        if (byPlayer) {
            foilPlanned(r.event, "Its leader was killed before they set out.");
            finishRaid(r, *e, RaidEnd::Foiled, true);
            if (r.known != RaidSource::None)
                raidStandingMove(r.target, r.raiders, R::kLeaderFavour, R::kFoilLoss, std::format("killed the man who was to lead {}'s raid", outfits_[r.raiders].name));
            log(EventKind::PlayerDeed, std::format("With their leader dead at your hand, {} gave up the raid on {}.", outfits_[r.raiders].name, e->spot.name), {},
                r.raiders, r.target, e->spot.hold, true);
        } else if (e->actors.size() > 1) {
            e->actors.erase(at);  // the next man takes it on
        }
    }
}

void World::raidsHourly() {
    if (!raidsOn()) return;
    for (auto& r : raids_) {
        PlannedEvent* e = plannedEvent(r.event);
        if (!pending(r)) continue;
        if (!e) {  // pruned from under us
            r.end = RaidEnd::CalledOff;
            r.ended = now_;
            continue;
        }
        // The planned model voided it (its people gone): the raid is off.
        if (e->state == PlannedState::Void || e->state == PlannedState::Foiled) {
            finishRaid(r, *e, e->state == PlannedState::Foiled ? RaidEnd::Foiled : RaidEnd::CalledOff, e->foiledByPlayer);
            continue;
        }
        // Their supplies burned since they planned it (only the player burns supplies): it falls through.
        if (e->state == PlannedState::Planned && r.suppliesAtPlan && suppliesBurned(r.raiders) && now_ < e->from) {
            foilPlanned(r.event, "Their supplies were burned before they could set out.");
            finishRaid(r, *e, RaidEnd::Foiled, true);
            if (r.known != RaidSource::None)
                raidStandingMove(r.target, r.raiders, R::kSabotageFavour, R::kFoilLoss * 0.5f, std::format("burned {}'s supplies before their raid", outfits_[r.raiders].name));
            log(EventKind::PlayerDeed, std::format("{} had to give up the raid on {}: their supplies were burned.", outfits_[r.raiders].name, e->spot.name), {},
                r.raiders, r.target, e->spot.hold, true);
        }
    }
}

bool World::raidStill(const PlannedEvent& e) {
    const Raid* r = raid(e.id);
    if (!r || !pending(*r)) return false;
    const Outfit& a = outfits_[r->raiders];
    const Outfit& t = outfits_[r->target];
    if (!a.present() || !t.present() || a.lastStand()) return false;
    if (r->kind == RaidTarget::Leader) {
        const Person* l = person(r->leader);
        if (!l || !l->active()) return false;
    }
    if (r->kind == RaidTarget::Caravan) {
        bool on = false;
        for (const auto& k : caravans_) on |= k.id == r->caravan && k.state == Caravan::State::Underway;
        if (!on) return false;
    }
    if (r->camp >= 0 && camps_[static_cast<std::size_t>(r->camp)].holder != r->target) return false;  // the camp changed hands
    if (r->kind == RaidTarget::Field) {  // crowd-engine-compat: a war's battle needs its war, and someone on the other side
        const War* w = warBetween(r->raiders, r->target);
        if (!w || !w->running() || (r->defMen <= 0 && std::ranges::none_of(r->defNamed, [&](PersonId id) { const Person* p = person(id); return p && p->active(); })))
            return false;
    }
    const bool anyone = e.unnamed > 0 || std::ranges::any_of(e.actors, [&](PersonId id) { const Person* p = person(id); return p && p->active(); });
    return anyone;
}

// ---- live ---------------------------------------------------------------------------------------------------------------

std::optional<RaidStage> World::raidStage(const PlanContext& ctx, std::vector<PersonId>* raiders, std::vector<PersonId>* defenders) {
    if (!raidsOn() || !settings_.raids.live || ctx.inQuestScene || ctx.inCombat) return std::nullopt;
    fieldSkirmish(ctx);  // crowd-engine-compat: patrols at war may clash here (world_battles.cpp)
    for (auto& r : raids_) {
        PlannedEvent* e = plannedEvent(r.event);
        if (!pending(r) || !e || e->state != PlannedState::Planned || e->unstageable) continue;
        if (!e->spot.location.empty() && std::ranges::find(ctx.busy, e->spot.location) != ctx.busy.end()) continue;
        if (r.side == RaidSide::None && r.camp >= 0 && fortNotTheirs(camps_[static_cast<std::size_t>(r.camp)])) continue;  // out of his sight
        const Outfit& a = outfits_[r.raiders];
        const Outfit& t = outfits_[r.target];
        RaidStage st;
        st.id = r.event;
        st.raidersKey = a.key;
        st.targetKey = t.key;
        st.place = e->spot.name;
        st.hold = e->spot.hold;
        st.location = e->spot.location;
        st.kind = r.kind;
        for (OutfitId al : r.raiderAllies) st.raiderAllyKeys.push_back(outfits_[al].key);
        const bool known = r.known != RaidSource::None;
        if (now_ >= e->from && now_ < e->until && atSpot(e->spot, ctx)) {
            e->state = PlannedState::Live;
            e->live = true;
            if (r.kind == RaidTarget::Field) {  // crowd-engine-compat: both warbands take the field
                st.unnamedRaiders = e->unnamed + r.allyMen;
                st.extraDefenders = r.defMen;
                for (OutfitId al : r.targetAllies) st.defenderAllyKeys.push_back(outfits_[al].key);
                st.raidersHostile = r.side == RaidSide::Defend || a.playerHeat >= 40;
                st.defendersHostile = r.side == RaidSide::Raid;  // he rides with the attackers (the plugin makes them his side)
                st.withDefenders = r.side == RaidSide::Defend;
                st.progress = std::clamp(static_cast<float>(now_ - e->from) / static_cast<float>(std::max<std::int64_t>(1, e->until - e->from)), 0.0f, 1.0f);
                st.minutes = r.skirmish ? 20.0f : 60.0f;
                st.text = r.skirmish ? std::format("Men of {} and {} are fighting nearby!", a.name, t.name)
                                     : std::format("{} and {} meet in battle on {}!", a.name, t.name, e->spot.name);
                if (raiders)
                    for (PersonId id : e->actors)
                        if (const Person* p = person(id); p && p->active()) raiders->push_back(id);
                if (defenders)
                    for (PersonId id : r.defNamed)
                        if (const Person* p = person(id); p && p->active()) defenders->push_back(id);
                return st;
            }
            st.unnamedRaiders = e->unnamed + r.allyMen;
            if (r.prepared) {
                st.extraDefenders = 3 + 3 * static_cast<int>(r.targetAllies.size());
                for (OutfitId al : r.targetAllies) st.defenderAllyKeys.push_back(outfits_[al].key);
            }
            // Whoever hired him, or asked for his help, stands there with him: about one of theirs to two raiders. (A player's
            // log, 2026-12-30: 13 raiders, 0 defenders.)
            st.withDefenders = r.side == RaidSide::Defend;
            if (st.withDefenders) st.extraDefenders = std::max(st.extraDefenders, std::clamp((st.unnamedRaiders + static_cast<int>(e->actors.size())) / 2, R::kHiredGuardMin, R::kHiredGuardMax));
            // Somebody comes out to meet them, wherever the place keeps its people (a player's log, 2026-12-31: the Legion at
            // Ansilvund, 13 raiders, 0 defenders, all of them down in the ruin, and it was over in half a second).
            st.minDefenders = std::clamp((st.unnamedRaiders + static_cast<int>(e->actors.size())) * (r.side == RaidSide::Raid ? 2 : 1) / 3, R::kGarrisonMin, R::kGarrisonMax);
            st.raidersHostile = r.side == RaidSide::Defend || a.playerHeat >= 40;
            st.defendersHostile = r.side == RaidSide::Raid;
            st.progress = std::clamp(static_cast<float>(now_ - e->from) / static_cast<float>(std::max<std::int64_t>(1, e->until - e->from)), 0.0f, 1.0f);
            st.minutes = 45;
            st.text = std::format("{} are falling on {}!", a.name, e->spot.name);
            if (raiders)
                for (PersonId id : e->actors)
                    if (const Person* p = person(id); p && p->active()) raiders->push_back(id);
            if (defenders && (r.prepared || st.withDefenders)) {
                std::vector<PersonId> d = r.camp >= 0 ? campGarrison(r.camp, 2) : std::vector<PersonId>{};
                if (d.empty())
                    for (PersonId id : roster(t.id))
                        if (const Person& p = people_.at(id); p.tier >= Tier::Lieutenant && !untouchable(p) && d.size() < 2) d.push_back(id);
                *defenders = std::move(d);
            }
            return st;
        }
        // On the march: the player, who knows, waits on the road into the target's hold.
        if (r.kind != RaidTarget::Field && !marchSquad(r.event) && known && r.side != RaidSide::Raid && !r.marchMet && now_ >= e->from - R::kMarchHours && now_ < e->from && ctx.outdoors && ctx.town.empty() &&
            ctx.hold == e->spot.hold && !atSpot(e->spot, ctx)) {
            r.marchMet = true;
            st.march = true;
            st.unnamedRaiders = e->unnamed + r.allyMen;
            st.raidersHostile = a.playerHeat >= 40 || r.side == RaidSide::Defend;
            st.minutes = 20;
            st.text = std::format("Men of {} on the march, bound for {}.", a.name, e->spot.name);
            if (raiders)
                for (PersonId id : e->actors)
                    if (const Person* p = person(id); p && p->active()) raiders->push_back(id);
            return st;
        }
    }
    return std::nullopt;
}

void World::raidEnded(PlannedId id, const RaidReport& rep) {
    Raid* r = raidOf(id);
    PlannedEvent* e = plannedEvent(id);
    if (!r || !e || !pending(*r)) return;
    r->playerKills += rep.raidersKilledByPlayer;
    r->playerKillsDefenders += rep.defendersKilledByPlayer;
    if (rep.march) {
        if (!rep.staged) return;  // nothing placed: they march on unseen
        const int unnamedDead = std::max(0, rep.raidersKilled - static_cast<int>(e->actors.size()));
        e->unnamed = std::max(0, e->unnamed - unnamedDead);
        const int placed = std::max(1, rep.raidersPlaced);
        if (rep.raidersKilledByPlayer > 0 && (rep.leaderKilledByPlayer || rep.raidersKilledByPlayer * 2 >= placed)) {
            foilPlanned(id, "They were ambushed on the road and never reached it.");
            finishRaid(*r, *e, RaidEnd::Foiled, true);
            raidStandingMove(r->target, r->raiders, R::kAmbushFavour, R::kFoilLoss, std::format("ambushed {} on their way to raid {}", outfits_[r->raiders].name, e->spot.name));
            raidersHoldGrudge(*r, *e);
            log(EventKind::PlayerDeed, std::format("You ambushed {} on the road; their raid on {} never came.", outfits_[r->raiders].name, e->spot.name), {},
                r->raiders, r->target, e->spot.hold, true);
        }
        return;
    }
    if (e->state != PlannedState::Live) return;
    r->lastReport = rep;
    r->reported = true;
    PlannedReport pr;
    pr.staged = rep.staged;
    pr.playerLeft = rep.playerLeft;
    pr.completed = rep.timeUp;
    pr.interrupted = rep.raidersKilledByPlayer > 0 || rep.defendersKilledByPlayer > 0;
    pr.byPlayer = pr.interrupted;
    pr.actorsKilled = rep.raidersKilled;
    pr.actorsKilledByPlayer = rep.raidersKilledByPlayer;
    plannedEnded(id, pr);  // -> resolveRaid (or back to waiting when nothing could be placed)
    if (!rep.staged) r->reported = false;
}

// ---- outcomes ------------------------------------------------------------------------------------------------------------

// Men lost off-screen, with the raids' own rolls. Named men may fall unless the place is a quest's.
int World::raidLosses(OutfitId oid, int count, bool namedMayDie, const std::string& hold, std::vector<PersonId>* fallen) {
    Outfit& o = outfits_[oid];
    int lost = 0;
    for (int k = 0; k < count; ++k) {
        if (namedMayDie && raidRng_.chance(0.18f)) {
            auto ros = roster(oid);
            std::erase_if(ros, [&](PersonId id) { return shieldedFromSim(people_.at(id)) || untouchable(people_.at(id)); });
            if (!ros.empty()) {
                Person& v = people_.at(ros[static_cast<std::size_t>(raidRng_.range(0, static_cast<int>(ros.size()) - 1))]);
                if (raidRng_.chance(rules::kBattleWounded)) {
                    if (const int i = injure(v, BeatenBy::Blade); i >= 0)
                        v.story.push_back({ dateOf(now_).year, std::format("Wounded in a raid in {}; carries {} since.", hold, rules::kInjuryWhat[i]) });
                } else if (!patronSaves(v)) {
                    if (fallen) fallen->push_back(v.id);
                    recordDeath(v.id, false, hold);
                    if (o.leader == v.id && !v.alive) o.leader = kNoPerson;
                }
                ++lost;
                continue;
            }
        }
        const int floor = o.wipeable ? std::min(o.men, o.wipe.floorMen) : 0;
        if (o.men > floor) {
            --o.men;
            ++lost;
        }
    }
    return lost;
}

float World::raidDefence(const Raid& r) const {
    const Outfit& t = outfits_[r.target];
    float g = 3.0f;
    switch (r.kind) {
    case RaidTarget::Camp:
    case RaidTarget::Stores:
        if (r.place >= 0) g = static_cast<float>(data_.raids.places[static_cast<std::size_t>(r.place)].guards + 1) * R::kNamedWeight;
        else {
            int camps = 0;
            for (const auto& c : camps_) camps += c.holder == t.id;
            g = R::kCampGuardBase + static_cast<float>(t.men) * R::kCampGuardShare / static_cast<float>(std::max(1, camps));
        }
        break;
    case RaidTarget::Leader: g = R::kLeaderGuard + static_cast<float>(t.men) * 0.1f; break;
    case RaidTarget::Caravan:
        for (const auto& k : caravans_)
            if (k.id == r.caravan) g = R::kCaravanGuard + static_cast<float>(k.guards.size()) * R::kNamedWeight;
        break;
    default:
        if (r.place >= 0) g = static_cast<float>(data_.raids.places[static_cast<std::size_t>(r.place)].guards) * R::kNamedWeight + static_cast<float>(t.men) * 0.05f;
        break;
    }
    if (r.motive == RaidMotive::Ground) g *= rules::alife::kMarchGuard;
    if (r.prepared) g *= R::kPreparedGuard;
    g += static_cast<float>(r.targetAllies.size()) * R::kAllyGuard * (r.prepared ? 1.0f : 0.0f);
    return g * R::kHomeGround * (0.6f + static_cast<float>(t.supplies) / 200.0f);
}

float World::raidForce(const Raid& r, const PlannedEvent& e) const {
    const Outfit& a = outfits_[r.raiders];
    float named = 0;
    for (PersonId id : e.actors)
        if (const Person* p = person(id); p && p->active()) named += R::kNamedWeight + static_cast<float>(p->might) * 0.3f;
    float f = (static_cast<float>(e.unnamed + r.allyMen) + named) * (0.5f + static_cast<float>(a.supplies) / 100.0f);
    if (r.suppliesAtPlan && suppliesBurned(a.id)) f *= 0.6f;
    return f;
}

void World::resolveRaid(PlannedEvent& e, const PlannedReport* rep) {
    Raid* rp = raidOf(e.id);
    if (!rp || !pending(*rp)) {
        e.state = PlannedState::Void;
        return;
    }
    Raid& r = *rp;
    if (r.kind == RaidTarget::Field) return resolveFieldBattle(r, e, rep);  // crowd-engine-compat (world_battles.cpp)
    Outfit& a = outfits_[r.raiders];
    Outfit& t = outfits_[r.target];
    const std::string& hold = e.spot.hold;
    bool success = false;
    bool playerDefended = false, playerRaided = false;

    if (rep && r.reported && !r.lastReport.playerLeft) {
        // It played in front of the player.
        const RaidReport& lr = r.lastReport;
        const int unnamedDead = std::max(0, lr.raidersKilled - static_cast<int>(e.actors.size()));
        if (unnamedDead > 0) a.men = std::max(0, a.men - std::min(unnamedDead, e.unnamed));
        const int raidersLeft = lr.raidersPlaced - lr.raidersKilled;
        const int defendersLeft = lr.defendersPlaced - lr.defendersKilled;
        playerDefended = lr.raidersKilledByPlayer > 0 && lr.defendersKilledByPlayer == 0;
        playerRaided = lr.defendersKilledByPlayer > 0 && lr.raidersKilledByPlayer == 0;
        if (playerDefended) success = raidersLeft * 2 > lr.raidersPlaced && lr.timeUp;
        else if (playerRaided || (r.side == RaidSide::Raid && lr.defendersPlaced > 0 && defendersLeft <= 0)) success = raidersLeft > 0;  // he rode with them and nobody is left against them
        else success = raidersLeft * 2 >= std::max(1, lr.raidersPlaced) && (lr.timeUp || defendersLeft <= 0);
    } else {
        // Missed (or the player walked away): the sim weighs it.
        float force = raidForce(r, e) * raidRng_.range(0.75f, 1.25f);
        const float def = raidDefence(r) * raidRng_.range(0.75f, 1.25f);
        if (rep && r.reported) {  // he left part-way: what he did there still counts
            const RaidReport& lr = r.lastReport;
            if (lr.raidersKilledByPlayer > 0 && lr.defendersKilledByPlayer == 0) force *= 0.6f;
            if (lr.defendersKilledByPlayer > 0 && lr.raidersKilledByPlayer == 0) force *= 1.3f;
        }
        success = force > def * R::kSuccessEdge;
    }
    e.state = PlannedState::Done;

    std::vector<PersonId> fallen;
    const RaidPlace* pl = r.place >= 0 ? &data_.raids.places[static_cast<std::size_t>(r.place)] : nullptr;
    const bool quest = pl && pl->quest;
    auto evidence = [&](EvidenceKind k, std::string text, PersonId who = kNoPerson) {
        Evidence ev;
        ev.event = e.id;
        ev.kind = k;
        ev.spot = e.spot;
        ev.text = std::move(text);
        ev.person = who;
        if (const Person* p = person(who)) {
            ev.race = p->race;
            ev.female = p->female;
            ev.gameBase = p->gameBase;
        }
        ev.until = now_ + 4 * kHoursPerDay;
        leaveEvidence(std::move(ev));
    };
    Contract* contract = nullptr;
    if (r.contract)
        for (auto& c : contracts_)
            if (c.id == r.contract) contract = &c;

    if (success) {
        int loot = 0;
        if (contract) {
            // The job's own effect follows when the jobs round settles it (now due); the fighting is told here.
            contract->due = std::min(contract->due, now_);
            raidLosses(t.id, raidRng_.range(1, 2), false, hold, &fallen);
        } else {
            loot = std::min(t.money, raidRng_.range(R::kLootMin, R::kLootMax));
            const int dead = raidRng_.range(1, 3) + (r.kind == RaidTarget::Camp || r.kind == RaidTarget::Temple ? 1 : 0);
            raidLosses(t.id, dead, !quest && r.kind != RaidTarget::Home, hold, &fallen);
            switch (r.kind) {
            case RaidTarget::Camp: {
                t.supplies = std::max(0, t.supplies - raidRng_.range(R::kSupplyLossMin, R::kSupplyLossMax));
                Camp& c = camps_[static_cast<std::size_t>(r.camp)];
                if (c.treasury) loot = std::min(1500, std::max(loot, static_cast<int>(static_cast<float>(t.money) * R::kTreasuryLoot)));
                evidence(EvidenceKind::Scorch, std::format("{} and fresh graves at {}: {} were here.", c.open ? "Burned tents" : "Scorched walls", c.name, a.name));
                if (c.open) smokeAt(c.location, rules::alife::kSmokeStackHours);  // seen from afar (world_squadmeet.cpp)
                if (r.motive == RaidMotive::Purge) {
                    t.money -= std::min(t.money, loot);
                    a.money += loot;
                    loot = 0;
                    log(EventKind::Battle, std::format("{} stormed {} and drove {} out.", a.name, c.name, t.name), fallen, a.id, t.id, c.hold);
                    campCleared(r.camp, false);
                    e.result |= RCaught;
                } else if (r.motive == RaidMotive::Ground) {  // they came to stay (world_squadwar.cpp)
                    const Squad* band = marchSquad(e.id);
                    marchTaking_ = band ? band->id : 0;
                    campTaken(c, t.id, a.id);
                    marchTaking_ = 0;
                    c.holder = a.id;
                    log(EventKind::CampTaken, std::format("{} marched on {} and took it from {}.", cap(a.name), c.name, t.name), {}, a.id, t.id, c.hold);
                    ensureCampDuties();
                } else if (const War* w = warBetween(a.id, t.id); w && (w->goal == WarGoal::TakeCamp || w->goal == WarGoal::WinGround) && canHold(a.id, c) &&
                                                                      raidRng_.chance(R::kTakeCamp)) {
                    campTaken(c, t.id, a.id);
                    c.holder = a.id;
                    log(EventKind::CampTaken, std::format("{} took {} from {} in a raid.", a.name, c.name, t.name), {}, a.id, t.id, c.hold);
                    ensureCampDuties();
                }
                break;
            }
            case RaidTarget::Caravan:
                for (auto& k : caravans_)
                    if (k.id == r.caravan && k.state == Caravan::State::Underway) {
                        k.state = Caravan::State::Raided;
                        if (!k.path.empty()) {
                            float heading = 0;
                            const GraphPoint p = cartAt(k, cartAlong(k, static_cast<double>(now_)), &heading);
                            cartWreck(k, a.id, p, heading, 2, {});
                        }
                        loot = k.coin + k.cargo * 5;
                        a.money += loot;
                        loot = 0;  // the cargo is theirs, not the target's coin
                        evidence(EvidenceKind::Scorch, std::format("A burned cart on {}, and the riders of {} left where they fell.", e.spot.name, t.name));
                    }
                break;
            case RaidTarget::Home:
                evidence(EvidenceKind::Burgled, std::format("Smashed doors and broken windows at {}: {} came in the night.", e.spot.name, a.name));
                if (!quest)
                    for (PersonId id : roster(t.id))
                        if (Person& p = people_.at(id); !untouchable(p) && !shieldedFromSim(p) && raidRng_.chance(0.3f)) {
                            if (const int i = injure(p, BeatenBy::Blunt); i >= 0)
                                p.story.push_back({ dateOf(now_).year, std::format("Beaten when {} raided {}; carries {} since.", a.name, e.spot.name, rules::kInjuryWhat[i]) });
                            break;
                        }
                break;
            case RaidTarget::Mine:
            case RaidTarget::Farm:
                t.supplies = std::max(0, t.supplies - 5);
                evidence(EvidenceKind::Scorch, std::format("{} is burned black: {} hit it in the night.", e.spot.name, a.name));
                break;
            case RaidTarget::Temple:
                evidence(EvidenceKind::Scorch, std::format("Scorched walls and the dead of {} at {}.", t.name, e.spot.name));
                break;
            case RaidTarget::Stores:
                t.supplies = std::max(0, t.supplies - raidRng_.range(R::kStoresLossMin, R::kStoresLossMax));
                burnedUntil_[t.id] = std::max(burnedUntil_[t.id], now_ + std::int64_t{ raidRng_.range(rules::kBurnedDaysMin, rules::kBurnedDaysMax) } * kHoursPerDay);
                t.supplies = std::min(t.supplies, rules::kBurnedSupplyCap);
                gearArmouryLoss(t, rules::kSuppliesBurned * 0.5f, std::format(" since {} burned their stores", a.name));
                for (auto& x : raids_)  // their own raids go ahead, short of supplies: this burning was no work of the player's
                    if (pending(x) && x.raiders == t.id) x.suppliesAtPlan = false;
                evidence(EvidenceKind::Scorch, std::format("{}'s stores at {} are ash.", t.name, e.spot.name));
                break;
            case RaidTarget::Leader:
                if (Person* l = person(r.leader); l && l->active()) {
                    if (!untouchable(*l) && !shieldedFromSim(*l) && raidRng_.chance(R::kLeaderDies) && !patronSaves(*l)) {
                        fallen.push_back(l->id);
                        evidence(EvidenceKind::Body, std::format("{} lies dead in his hall at {}.", l->displayName(), e.spot.name), l->id);
                        recordDeath(l->id, false, hold);
                        if (t.leader == l->id && !l->alive) t.leader = kNoPerson;
                        e.result |= RKilled;
                    } else {
                        if (const int i = injure(*l, BeatenBy::Blade); i >= 0)
                            l->story.push_back({ dateOf(now_).year, std::format("Fought off {}'s raid on his hall; carries {} since.", a.name, rules::kInjuryWhat[i]) });
                        e.result |= RHurt;
                        evidence(EvidenceKind::Fear, std::format("Blood on the floor of {}: {} went for {} and he lived.", e.spot.name, a.name, l->displayName()));
                    }
                }
                break;
            default: break;
            }
            t.money -= std::min(t.money, loot);
            a.money += loot;
            e.loot = loot;
        }
        raidLosses(a.id, raidRng_.range(0, 2), !quest, hold, &fallen);
        e.result |= RStolen;
        std::string dead;
        for (std::size_t i = 0; i < fallen.size() && i < 3; ++i)
            if (const Person* p = person(fallen[i])) dead += (dead.empty() ? "" : ", ") + p->displayName();
        if (r.motive != RaidMotive::Purge)
            log(e.loot > 0 && fallen.empty() ? EventKind::Robbery : EventKind::Battle,
                std::format("{} raided {} ({}){}{}.", a.name, e.spot.name, toString(r.motive), e.loot > 0 ? std::format(" and got away with {} septims", e.loot) : "",
                            dead.empty() ? "" : std::format("; {} among the dead", dead)),
                fallen, a.id, t.id, hold, playerRaided);
        e.outcome = std::format("{} raided {}.", a.name, e.spot.name);
    } else {
        raidLosses(a.id, raidRng_.range(2, 4), !quest, hold, &fallen);  // at a quest's place only the nameless fall
        raidLosses(t.id, raidRng_.range(0, 1), !quest, hold, &fallen);
        if (!e.actors.empty())
            if (Person* lead = person(e.actors.front()); lead && lead->active() && !quest && lawfulOutfit(t.id) && !untouchable(*lead) && raidRng_.chance(0.25f)) {
                lead->jailed = true;
                e.result |= RCaught;
                log(EventKind::Jailed, std::format("{} was taken alive in the raid on {} and thrown in the cells.", lead->displayName(), e.spot.name), { lead->id },
                    a.id, t.id, hold);
            }
        evidence(EvidenceKind::Body, std::format("Dead raiders of {} outside {}: {} beat them off.", a.name, e.spot.name, t.name),
                 fallen.empty() ? kNoPerson : fallen.front());
        if (contract) {
            contract->state = JobState::Failed;
            log(EventKind::JobFailed, std::format("{} never finished the raid on {}.", a.name, e.spot.name), {}, a.id, contract->employer, hold);
        }
        log(EventKind::Battle, std::format("{} beat off a raid by {} on {}.", t.name, a.name, e.spot.name), fallen, t.id, a.id, hold, playerDefended);
        e.outcome = std::format("{} beat {} off.", t.name, a.name);
        if (contract && contract->state == JobState::Failed) contract->due = now_;
    }

    if (r.motive == RaidMotive::Ground) marchOver(r, success, rep && r.reported);

    // The bad blood it leaves.
    {
        Relation& rel = relation(a.id, t.id);
        rel.value = std::max(-100.0f, rel.value - raidRng_.range(6.0f, 12.0f));
        rel.grievance += raidRng_.range(4.0f, 10.0f);
        if (War* w = warBetween(a.id, t.id)) w->heat = std::min(100.0f, w->heat + R::kWarHeat);
        else if (rel.value <= -55 && (a.storyWar.empty() || a.storyWar != t.storyWar) && r.motive != RaidMotive::Purge && r.motive != RaidMotive::Contract &&
                 t.supplies >= 25 && raidRng_.chance(R::kWarFromRaid))  // as world_wars.cpp: no war without supplies
            startWar(t.id, a.id, hold);
    }

    // The player's part.
    if (playerDefended && !success) {
        e.foiledByPlayer = true;
        e.state = PlannedState::Foiled;
        finishRaid(r, e, RaidEnd::Repelled, true);
        raidStandingMove(t.id, a.id, R::kHelpFavour, R::kFoilLoss, std::format("stood with them against {}'s raid on {}", a.name, e.spot.name));
        raidersHoldGrudge(r, e);
        log(EventKind::PlayerDeed, std::format("You fought beside {} and beat off {}'s raid on {}.", t.name, a.name, e.spot.name), {}, t.id, a.id, hold, true);
        return;
    }
    if (playerRaided && success) {
        finishRaid(r, e, RaidEnd::Success, true);
        raidStandingMove(a.id, t.id, R::kJoinFavour, R::kJoinLoss, std::format("rode with {} against {}", a.name, t.name));
        log(EventKind::PlayerDeed, std::format("You rode with {} when they raided {}.", a.name, e.spot.name), {}, a.id, t.id, hold, true);
        return;
    }
    if (r.warned && !success) raidStandingMove(t.id, kNoOutfit, R::kWarnFavour, 0, std::format("the warning that saved {}", e.spot.name));
    if (r.helpAccepted && !e.live && success) standingLoss(t.id, R::kAcceptedNoShow, "promised help and never came");
    finishRaid(r, e, success ? RaidEnd::Success : RaidEnd::Repelled, false);
}

void World::finishRaid(Raid& r, const PlannedEvent& e, RaidEnd how, bool byPlayer) {
    if (!pending(r)) return;
    r.end = how;
    r.byPlayer = byPlayer;
    r.ended = now_;
    raidCooldown_[r.raiders] = now_ + std::int64_t{ R::kOutfitCooldownDays } * kHoursPerDay;
    if (how == RaidEnd::Success || how == RaidEnd::Repelled)
        raidPlaceCooldown_[e.spot.name] = now_ + std::int64_t{ R::kTargetCooldownDays } * kHoursPerDay;
    if (how == RaidEnd::Foiled || how == RaidEnd::CalledOff)
        if (Contract* c = [&]() -> Contract* {
                for (auto& k : contracts_)
                    if (k.id == r.contract) return &k;
                return nullptr;
            }();
            c && c->state == JobState::Active) {
            c->state = JobState::Failed;
            c->due = now_;
            log(EventKind::JobFailed, std::format("{} never carried out the raid on {}.", outfits_[r.raiders].name, e.spot.name), {}, r.raiders, c->employer, e.spot.hold);
        }
    jobRaidOver(r, e, how, byPlayer);  // world_notices.cpp: the player was hired for it
}

// ---- views ---------------------------------------------------------------------------------------------------------------

RaidView World::raidView(const Raid& r) const {
    RaidView v;
    v.id = r.event;
    const Outfit& a = outfits_[r.raiders];
    const Outfit& t = outfits_[r.target];
    v.raiders = a.name;
    v.raidersKey = a.key;
    v.target = t.name;
    v.targetKey = t.key;
    v.motive = std::string(toString(r.motive));
    v.kind = std::string(toString(r.kind));
    if (const PlannedEvent* e = plannedEvent(r.event)) {
        v.place = e->spot.name;
        v.hold = e->spot.hold;
        v.verb = e->verb;
        v.outcome = e->outcome;
        v.from = e->from;
        v.until = e->until;
        v.raiderCount = static_cast<int>(e->actors.size()) + e->unnamed + r.allyMen;
    }
    v.known = r.known != RaidSource::None;
    v.source = std::string(toString(r.known));
    v.prepared = r.prepared;
    v.askedPlayer = r.askedPlayer;
    v.helpOffered = r.helpOffered;
    v.warned = r.warned;
    v.side = r.side == RaidSide::Defend ? "defend" : r.side == RaidSide::Raid ? "raid" : "";
    v.end = std::string(toString(r.end));
    const PlannedEvent* e = plannedEvent(r.event);
    const bool open = pending(r) && e && e->state == PlannedState::Planned;
    v.canWarn = open && v.known && !r.warned && r.side != RaidSide::Raid;
    v.canJoin = open && v.known && r.side == RaidSide::None && playerMayJoin(r);
    return v;
}

std::vector<RaidView> World::raidViews(bool knownOnly) const {
    std::vector<RaidView> out;
    for (const auto& r : raids_)
        if (!knownOnly || r.known != RaidSource::None) out.push_back(raidView(r));
    std::ranges::sort(out, [](const RaidView& a, const RaidView& b) { return a.from != b.from ? a.from < b.from : a.id < b.id; });
    return out;
}

// ---- saves ---------------------------------------------------------------------------------------------------------------

void World::raidsToJson(json& root) const {
    json list = json::array();
    for (const auto& r : raids_) {
        std::uint32_t fl = (r.prepared ? 1u : 0u) | (r.askedPlayer ? 2u : 0u) | (r.helpAccepted ? 4u : 0u) | (r.helpOffered ? 8u : 0u) | (r.warned ? 16u : 0u) |
                           (r.marchMet ? 32u : 0u) | (r.courierSent ? 64u : 0u) | (r.scouted ? 128u : 0u) | (r.overheard ? 256u : 0u) |
                           (r.rumoured ? 512u : 0u) | (r.frightened ? 1024u : 0u) | (r.suppliesAtPlan ? 2048u : 0u) | (r.byPlayer ? 4096u : 0u) | (r.skirmish ? 8192u : 0u);
        list.push_back({ { "e", r.event }, { "a", r.raiders }, { "t", r.target }, { "k", static_cast<int>(r.kind) }, { "m", static_cast<int>(r.motive) },
                         { "camp", r.camp }, { "car", r.caravan }, { "pl", r.place }, { "ld", r.leader }, { "job", r.contract }, { "ra", r.raiderAllies },
                         { "ta", r.targetAllies }, { "am", r.allyMen }, { "kn", static_cast<int>(r.known) }, { "kat", r.knownAt },
                         { "sd", static_cast<int>(r.side) }, { "pk", r.playerKills }, { "pkd", r.playerKillsDefenders }, { "end", static_cast<int>(r.end) },
                         { "ended", r.ended }, { "fl", fl }, { "dm", r.defMen }, { "dn", r.defNamed } });
    }
    json cool = json::array();
    for (const auto& [o, h] : raidCooldown_) cool.push_back({ o, h });
    root["raids"] = { { "list", std::move(list) }, { "cool", std::move(cool) }, { "places", raidPlaceCooldown_ },
                      { "rng", { raidRng_.state(), raidRng_.inc() } } };
}

void World::raidsFromJson(const json& root, const std::vector<OutfitId>& remap) {
    auto it = root.find("raids");
    if (it == root.end()) return;  // a save from before raids
    auto map = [&](OutfitId old) { return old < remap.size() ? remap[old] : kNoOutfit; };
    auto maps = [&](const std::vector<OutfitId>& v) {
        std::vector<OutfitId> out;
        for (OutfitId o : v)
            if (map(o) != kNoOutfit) out.push_back(map(o));
        return out;
    };
    for (const auto& j : it->value("list", json::array())) {
        Raid r;
        r.event = j.value("e", PlannedId{ 0 });
        r.raiders = map(j.value("a", kNoOutfit));
        r.target = map(j.value("t", kNoOutfit));
        r.kind = static_cast<RaidTarget>(std::clamp(j.value("k", 0), 0, static_cast<int>(RaidTarget::Count) - 1));
        r.motive = static_cast<RaidMotive>(std::clamp(j.value("m", 0), 0, static_cast<int>(RaidMotive::Count) - 1));
        r.camp = j.value("camp", -1);
        if (r.camp >= static_cast<int>(camps_.size())) r.camp = -1;
        r.caravan = j.value("car", std::uint32_t{ 0 });
        r.place = j.value("pl", -1);
        if (r.place >= static_cast<int>(data_.raids.places.size())) r.place = -1;
        r.leader = j.value("ld", kNoPerson);
        r.contract = j.value("job", std::uint32_t{ 0 });
        r.raiderAllies = maps(j.value("ra", std::vector<OutfitId>{}));
        r.targetAllies = maps(j.value("ta", std::vector<OutfitId>{}));
        r.allyMen = j.value("am", 0);
        r.known = static_cast<RaidSource>(std::clamp(j.value("kn", 0), 0, static_cast<int>(RaidSource::Count) - 1));
        r.knownAt = j.value("kat", std::int64_t{ 0 });
        r.side = static_cast<RaidSide>(std::clamp(j.value("sd", 0), 0, 2));
        r.playerKills = j.value("pk", 0);
        r.playerKillsDefenders = j.value("pkd", 0);
        r.end = static_cast<RaidEnd>(std::clamp(j.value("end", 0), 0, static_cast<int>(RaidEnd::Count) - 1));
        r.ended = j.value("ended", std::int64_t{ 0 });
        const std::uint32_t fl = j.value("fl", std::uint32_t{ 0 });
        r.prepared = fl & 1u;
        r.askedPlayer = fl & 2u;
        r.helpAccepted = fl & 4u;
        r.helpOffered = fl & 8u;
        r.warned = fl & 16u;
        r.marchMet = fl & 32u;
        r.courierSent = fl & 64u;
        r.scouted = fl & 128u;
        r.overheard = fl & 256u;
        r.rumoured = fl & 512u;
        r.frightened = fl & 1024u;
        r.suppliesAtPlan = fl & 2048u;
        r.byPlayer = fl & 4096u;
        r.skirmish = fl & 8192u;
        r.defMen = j.value("dm", 0);
        r.defNamed = j.value("dn", std::vector<PersonId>{});
        if (r.event && r.raiders != kNoOutfit && r.target != kNoOutfit) raids_.push_back(std::move(r));
    }
    for (const auto& c : it->value("cool", json::array()))
        if (const OutfitId o = map(c[0].get<OutfitId>()); o != kNoOutfit) raidCooldown_[o] = c[1].get<std::int64_t>();
    raidPlaceCooldown_ = it->value("places", std::map<std::string, std::int64_t>{});
    if (auto rng = it->find("rng"); rng != it->end() && rng->is_array() && rng->size() == 2) raidRng_.restore((*rng)[0].get<std::uint64_t>(), (*rng)[1].get<std::uint64_t>());
}

}  // namespace gb
