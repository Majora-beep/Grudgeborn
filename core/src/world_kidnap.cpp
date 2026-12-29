// Kidnappings (docs/DESIGN.md "Kidnappings", gb/kidnap.h): a follower the player left behind is taken by someone who
// hates the player, held at the captor's camp, and the captor writes. Ransom (plain bandits), bait (a nemesis stronger
// than the follower) and ultimatum (an outfit hostile to the player). Missed deadlines are staged: hurt, moved or sold
// on, then (hardcore only) killed. A rescued follower is rattled, closer to the player, and hates the captor.
//
// Every roll here comes from kidnapRng_, never the world's own stream: a world where nobody is ever taken runs exactly
// as it did before this file existed. The game (plugin/src/kidnap.cpp) vets who can be taken, moves and binds him, keeps
// the journal and asks the player; everything it needs is in KidnapOrder and KidnapView.
#include "gb/calendar.h"
#include "gb/world.h"

#include <algorithm>
#include <cmath>
#include <format>
#include <nlohmann/json.hpp>

namespace gb {

using nlohmann::json;

const char* toString(KidnapKind k) {
    static constexpr const char* n[]{ "ransom", "bait", "ultimatum" };
    return k < KidnapKind::Count ? n[static_cast<int>(k)] : "?";
}
const char* toString(KidnapState s) {
    static constexpr const char* n[]{ "taking", "held", "freed", "released", "escaped", "killed", "void" };
    return s < KidnapState::Count ? n[static_cast<int>(s)] : "?";
}
const char* toString(DemandKind d) {
    static constexpr const char* n[]{ "gold", "item", "camp", "meet", "deed" };
    return d < DemandKind::Count ? n[static_cast<int>(d)] : "?";
}
const char* toString(KidnapAct a) {
    static constexpr const char* n[]{ "pay", "haggle", "give item", "yield camp", "free" };
    return a < KidnapAct::Count ? n[static_cast<int>(a)] : "?";
}

namespace {

constexpr std::size_t kKeep = 20;          // kidnappings kept in the save
constexpr float kRattledHate = 60.0f;      // how much a freed follower hates his captor (more if he was hurt)
constexpr int kBondPerRescue = 10;

const char* she(bool female) { return female ? "she" : "he"; }
const char* her(bool female) { return female ? "her" : "him"; }
const char* hers(bool female) { return female ? "her" : "his"; }
std::string cap(std::string s) {
    if (!s.empty() && s[0] >= 'a' && s[0] <= 'z') s[0] = static_cast<char>(s[0] - 'a' + 'A');
    return s;
}
int round25(float v) { return std::max(25, static_cast<int>(std::lround(v / 25.0f)) * 25); }

// How strong a man is, for "stronger than the follower": his level when levels are on, else his rank.
int powerOf(const World& w, const Person& p) {
    int lv = w.levelOf(p);
    if (lv <= 0) lv = p.tier == Tier::Leader ? 40 : p.tier == Tier::Captain ? 30 : p.tier == Tier::Lieutenant ? 22 : p.tier == Tier::Soldier ? 14 : 10;
    return lv + 2 * p.might;
}

bool open(const KidnapContext& ctx, int camp) { return std::ranges::find(ctx.openCamps, camp) != ctx.openCamps.end(); }

}  // namespace

// ---- who could be taken ----------------------------------------------------------------------------------------

std::vector<std::uint32_t> World::kidnapWatch() const {
    std::vector<std::uint32_t> out;
    if (!settings_.kidnap.enabled) return out;
    for (const auto& [id, f] : followers_)
        if (!f.withPlayer && f.gameRef && !followerHeld(id)) out.push_back(f.gameRef);
    return out;
}

const Kidnapping* World::kidnapping() const {
    for (const auto& k : kidnaps_)
        if (k.state == KidnapState::Taking || k.state == KidnapState::Held) return &k;
    return nullptr;
}

bool World::followerHeld(FollowerId id) const {
    const Kidnapping* k = kidnapping();
    return k && k->follower == id;
}

std::string World::kidnapCaptorName(const Kidnapping& k) const {
    if (k.kind == KidnapKind::Ransom && !k.gang.empty()) return k.gang;
    if (k.kind == KidnapKind::Ultimatum)
        if (const Outfit* o = outfit(k.outfit)) return o->name;
    if (const Person* p = person(k.captor)) return p->displayName();
    return k.gang.empty() ? std::string("his captors") : k.gang;
}

// ---- the daily chance ------------------------------------------------------------------------------------------

std::optional<KidnapOrder> World::pollKidnap(const KidnapContext& ctx) {
    const KidnapRules& R = settings_.kidnap;
    if (!R.enabled || !(R.ransom || R.bait || R.ultimatum)) return std::nullopt;
    if (kidnapping() || ctx.busy || ctx.daysPlayed < static_cast<float>(R.minDaysPlayed) || now_ < kidnapNext_) return std::nullopt;

    // Followers the world knows, left behind (the game vetted the rest: unloaded, far off, no quest needs them).
    std::vector<const KidnapCandidate*> cands;
    std::vector<float> weights;
    auto mult = [&](Shelter s) { return s == Shelter::Safehouse ? R.safehouseMult : s == Shelter::Town ? R.townMult : R.wildsMult; };
    for (const auto& c : ctx.candidates) {
        const Follower* f = followerByRef(c.gameRef);
        if (!f || f->withPlayer || mult(c.shelter) <= 0) continue;
        cands.push_back(&c);
        weights.push_back(mult(c.shelter));
    }
    if (cands.empty()) return std::nullopt;
    const std::int64_t day = now_ / kHoursPerDay;
    if (day == kidnapRollDay_) return std::nullopt;  // one roll a game day
    kidnapRollDay_ = day;
    const KidnapCandidate& cand = *cands[kidnapRng_.weighted(weights)];
    if (!kidnapRng_.chance(std::min(1.0f, R.dailyChance * mult(cand.shelter)))) return std::nullopt;
    Follower& f = *followerByRef(cand.gameRef);

    // Who could take him: one option per captor, each with its place.
    struct Option {
        KidnapKind kind;
        PersonId captor = kNoPerson;
        OutfitId outfit = kNoOutfit;
        int camp = -1;
        const KidnapLair* lair = nullptr;
        float weight = 1;
    };
    std::vector<Option> opts;
    const auto& lairs = data_.kidnap.lairs;
    auto lairNear = [&](const std::string& hold) -> const KidnapLair* {
        std::vector<const KidnapLair*> here, any;
        for (const auto& l : lairs) (l.hold == hold ? here : any).push_back(&l);
        auto& pool = here.empty() ? any : here;
        return pool.empty() ? nullptr : pool[static_cast<std::size_t>(kidnapRng_.range(0, static_cast<int>(pool.size()) - 1))];
    };
    auto campOf = [&](OutfitId o, const std::string& prefer) {
        int best = -1;
        for (std::size_t i = 0; i < camps_.size(); ++i) {
            const Camp& c = camps_[i];
            if (c.holder != o || !c.dark.empty() || !open(ctx, static_cast<int>(i))) continue;
            if (best < 0 || (c.hold == prefer && camps_[static_cast<std::size_t>(best)].hold != prefer)) best = static_cast<int>(i);
        }
        return best;
    };
    auto takesNoOne = [](const Outfit& o) { return !o.present() || o.kind == OutfitKind::Brood || o.kind == OutfitKind::Horde || o.kind == OutfitKind::Power; };
    auto memberOf = [&](OutfitId o) {
        for (const auto& [key, m] : memberships_)
            if ((m.state == MemberState::Member || m.state == MemberState::Leader) && membershipOutfit(key) == o) return true;
        return false;
    };

    if (R.bait)
        for (PersonId id : sortedIds(people_)) {  // id order: a loaded world walks it the same
            const Person& p = people_.at(id);
            if (!p.active() || p.crippled || p.lore || onJourney(id)) continue;
            const FollowerGrudge* g = grudgeAgainst(p, f.id);
            if (!p.nemesis && !(g && g->nemesis)) continue;
            if (powerOf(*this, p) <= cand.level) continue;  // only one stronger than the follower dares
            Option o{ KidnapKind::Bait, id, p.outfit };
            if (const Outfit* x = outfit(p.outfit)) {
                if (takesNoOne(*x) || memberOf(x->id)) continue;
                o.camp = campOf(x->id, p.lastSeenHold.empty() ? p.homeHold : p.lastSeenHold);
            }
            if (o.camp < 0 && (p.outfit == kNoOutfit || p.calling.outlaw)) o.lair = lairNear(p.lastSeenHold.empty() ? cand.hold : p.lastSeenHold);
            if (o.camp < 0 && !o.lair) continue;
            o.weight = 1.0f + static_cast<float>(std::max(p.hate, g ? g->hate : Hate::None));
            opts.push_back(o);
        }
    if (R.ultimatum)
        for (const auto& x : outfits_) {
            if (takesNoOne(x) || memberOf(x.id)) continue;
            const bool wanted = x.playerHeat >= 30;  // Wanted or worse
            const bool loathes = alignmentOn() && leaningOf(x.id) * outfitBelief(x.id) / kAlignMax <= -0.25f;
            if (!wanted && !loathes) continue;
            const int camp = campOf(x.id, cand.hold);
            if (camp < 0) continue;
            Option o{ KidnapKind::Ultimatum, x.leader, x.id, camp };
            if (const Person* l = person(x.leader); !l || !l->active()) {
                o.captor = kNoPerson;
                for (PersonId id : roster(x.id))
                    if (people_.at(id).tier == Tier::Captain || people_.at(id).tier == Tier::Lieutenant) {
                        o.captor = id;
                        break;
                    }
            }
            o.weight = 1.0f + x.playerHeat / 30.0f + (loathes ? 1.0f : 0.0f);
            opts.push_back(o);
        }
    if (R.ransom && !lairs.empty()) {
        std::vector<PersonId> chiefs, near;
        for (PersonId id : sortedIds(people_)) {
            const Person& p = people_.at(id);
            if (!p.active() || p.lore || p.outfit != kNoOutfit || !p.calling.outlaw || onJourney(id)) continue;
            chiefs.push_back(id);
            if (p.lastSeenHold == cand.hold || p.homeHold == cand.hold) near.push_back(id);
        }
        auto& pool = near.empty() ? chiefs : near;
        if (!pool.empty()) {
            Option o{ KidnapKind::Ransom, pool[static_cast<std::size_t>(kidnapRng_.range(0, static_cast<int>(pool.size()) - 1))] };
            o.lair = lairNear(cand.hold);
            o.weight = 2.0f;  // plain bandits are the likeliest
            if (o.lair) opts.push_back(o);
        }
    }
    if (opts.empty()) return std::nullopt;
    std::vector<float> ow;
    for (const auto& o : opts) ow.push_back(o.weight);
    const Option& pick = opts[kidnapRng_.weighted(ow)];

    Kidnapping k;
    k.id = nextKidnap_++;
    k.kind = pick.kind;
    k.follower = f.id;
    k.followerRef = f.gameRef;
    k.followerName = f.name;
    k.female = f.female;
    k.followerLevel = cand.level;
    k.takenNear = f.home.empty() ? cand.hold : f.home;
    if (k.takenNear.empty()) k.takenNear = "the road";
    k.captor = pick.captor;
    k.outfit = pick.outfit;
    k.camp = pick.camp;
    if (pick.camp >= 0) {
        const Camp& c = camps_[static_cast<std::size_t>(pick.camp)];
        k.place = c.name;
        k.location = c.location;
        k.form = c.form;
        k.hold = c.hold;
    } else {
        k.place = pick.lair->name;
        k.location = pick.lair->location;
        k.form = pick.lair->form;
        k.hold = pick.lair->hold;
    }
    k.usedPlaces.push_back(k.place);
    if (k.kind == KidnapKind::Ransom || (k.kind == KidnapKind::Bait && k.outfit == kNoOutfit)) {
        const auto& names = data_.kidnap.gangNames;
        k.gang = names.empty() ? std::string("the bandits of ") + k.place : names[static_cast<std::size_t>(kidnapRng_.range(0, static_cast<int>(names.size()) - 1))];
    }
    // What is asked.
    const Person* cp = person(k.captor);
    const float wealth = 150.0f + 0.2f * static_cast<float>(std::max(0, ctx.playerGold)) + 12.0f * static_cast<float>(cand.level);
    switch (k.kind) {
    case KidnapKind::Ransom:
        k.demand = DemandKind::Gold;
        k.gold = round25(std::clamp(wealth, 100.0f, 6000.0f) * R.ransomScale * (cp && cp->temper == Temper::Greedy ? 1.25f : 1.0f));
        break;
    case KidnapKind::Bait: {
        k.demand = DemandKind::Meet;
        const bool fierce = cp && (cp->temper == Temper::Proud || cp->temper == Temper::Hothead || cp->temper == Temper::Cold);
        k.alone = R.comeAlone && kidnapRng_.chance(fierce ? 0.6f : 0.25f);
        break;
    }
    case KidnapKind::Ultimatum: {
        const Outfit& o = outfits_[k.outfit];
        // A camp of an outfit the player belongs to (he can make them give it up), an item they want, or gold.
        std::vector<int> theirs;
        for (std::size_t i = 0; i < camps_.size(); ++i)
            if (camps_[i].holder != kNoOutfit && camps_[i].holder != k.outfit && memberOf(camps_[i].holder) && camps_[i].dark.empty()) theirs.push_back(static_cast<int>(i));
        std::vector<const KidnapItem*> items;
        for (const auto& it : data_.kidnap.items) {
            const bool byKey = std::ranges::find(it.outfits, o.key) != it.outfits.end();
            const bool byKind = std::ranges::find(it.kinds, std::string(toString(o.kind))) != it.kinds.end();
            if (byKey || byKind || (it.outfits.empty() && it.kinds.empty())) items.push_back(&it);
        }
        const float r = kidnapRng_.unit();
        if (!theirs.empty() && r < 0.35f) {
            k.demand = DemandKind::Camp;
            k.yieldCamp = theirs[static_cast<std::size_t>(kidnapRng_.range(0, static_cast<int>(theirs.size()) - 1))];
        } else if (r < 0.6f && R.deeds && (k.deedJob = kidnapDeed(k)) != 0) {
            k.demand = DemandKind::Deed;  // a job of their own trade, done for them
        } else if (!items.empty() && r < 0.8f) {
            const KidnapItem& it = *items[static_cast<std::size_t>(kidnapRng_.range(0, static_cast<int>(items.size()) - 1))];
            k.demand = DemandKind::Item;
            k.itemForm = it.form;
            k.itemName = it.name;
            k.itemCount = it.count;
        } else {
            k.demand = DemandKind::Gold;
            k.gold = round25(std::clamp(wealth * 1.3f, 200.0f, 8000.0f) * R.ransomScale);
        }
        break;
    }
    default: break;
    }
    kidnaps_.push_back(k);

    KidnapOrder order;
    order.id = k.id;
    order.followerRef = k.followerRef;
    order.followerName = k.followerName;
    order.place = k.place;
    order.location = k.location;
    order.form = k.form;
    order.hold = k.hold;
    order.kind = k.kind;
    order.captorFactions = kidnapViewOf(k).captorFactions;
    return order;
}

// The deed an outfit asks for a follower's life: one of the jobs it offers the player (data/jobs.json "playerOffers"),
// aimed by the job table's own target rules (its enemies and rivals, camps it wants cleared), made an Active job with no
// pay. Everything drawn here comes from kidnapRng_: pickTarget draws from rng_, so the two are swapped around the call
// and the world's own stream is left as it was.
std::uint32_t World::kidnapDeed(const Kidnapping& k) {
    const Outfit* o = outfit(k.outfit);
    if (!o || !data_.jobs.loaded) return 0;
    const auto& je = jobsOf(o->id);
    if (je.isolated) return 0;
    std::vector<std::string> types;
    for (const auto& [type, why] : je.playerOffers) {
        const JobType* t = data_.jobs.type(type);
        if (!t || t->objective == JobObjective::None || t->againstPlayer) continue;
        if (t->objective == JobObjective::Escort && t->target == JobTarget::None) continue;  // asked by people, not outfits
        if (!t->carry.empty()) continue;  // nothing is handed over with a ransom letter
        types.push_back(type);
    }
    while (!types.empty()) {
        const auto pick = static_cast<std::size_t>(kidnapRng_.range(0, static_cast<int>(types.size()) - 1));
        const std::string type = types[pick];
        types.erase(types.begin() + static_cast<std::ptrdiff_t>(pick));
        const JobType& t = *data_.jobs.type(type);
        Contract probe;
        probe.type = type;
        probe.employer = o->id;
        std::swap(rng_, kidnapRng_);
        const bool found = pickTarget(probe, t, true);
        std::swap(rng_, kidnapRng_);
        if (!found || (probe.targetPerson == kNoPerson && probe.targetCamp < 0 && probe.targetPlace < 0)) continue;
        PlayerJob j;
        j.type = type;
        j.employer = o->id;
        j.targetPerson = probe.targetPerson;
        j.targetOutfit = probe.targetOutfit;
        j.targetCamp = probe.targetCamp;
        j.targetPlace = probe.targetPlace;
        if (const Person* p = person(j.targetPerson)) {
            j.hold = !p->lastSeenHold.empty() ? p->lastSeenHold : p->homeHold;
        } else if (j.targetCamp >= 0) {
            const Camp& camp = camps_[static_cast<std::size_t>(j.targetCamp)];
            j.hold = camp.hold;
            j.location = camp.location;
            for (const auto& pl : data_.jobs.places)
                if (j.location.empty() && pl.kind.empty() && pl.name == camp.name) j.location = pl.location;
        } else if (j.targetPlace >= 0) {
            j.hold = data_.jobs.places[static_cast<std::size_t>(j.targetPlace)].hold;
            j.location = data_.jobs.places[static_cast<std::size_t>(j.targetPlace)].location;
        }
        if (t.objective == JobObjective::Escort) {
            j.escortee = j.targetPerson;
            j.dest = o->holds.empty() ? std::string{} : o->holds.front();
            if (j.dest.empty() || j.hold.empty() || j.hold == j.dest) continue;
        }
        for (PersonId id : roster(o->id)) {  // who to bring back what was found: an officer
            const Person& p = people_.at(id);
            if (untouchable(p) || p.tier == Tier::Leader) continue;
            if (j.giver == kNoPerson || (p.gameBase != 0 && people_.at(j.giver).gameBase == 0)) j.giver = id;
        }
        if (j.giver == kNoPerson) j.giver = k.captor;
        j.reward = 0;
        j.offered = now_;
        j.presented = true;
        j.byLetter = true;
        j.kidnap = k.id;
        j.state = JobState::Active;
        j.id = nextJobId_++;
        playerJobs_.push_back(std::move(j));
        return playerJobs_.back().id;
    }
    return 0;
}

void World::kidnapPlaced(KidnapId id, bool ok) {
    auto it = std::ranges::find_if(kidnaps_, [&](const Kidnapping& k) { return k.id == id && k.state == KidnapState::Taking; });
    if (it == kidnaps_.end()) return;
    if (!ok) {  // the game could not take him: it never happened; try again another day
        if (it->deedJob) std::erase_if(playerJobs_, [&](const PlayerJob& j) { return j.id == it->deedJob; });
        kidnaps_.erase(it);
        kidnapNext_ = now_ + kHoursPerDay;
        return;
    }
    Kidnapping& k = *it;
    k.state = KidnapState::Held;
    k.takenAt = now_;
    k.pendingDays = k.kind == KidnapKind::Bait ? std::max(2, settings_.kidnap.deadlineDays - 2) : std::max(1, settings_.kidnap.deadlineDays);
    if (Follower* f = followerById(k.follower)) {
        ++f->kidnapped;
        f->deeds.push_back({ dateOf(now_).year, std::format("Taken by {} and held at {}.", kidnapCaptorName(k), k.place), now_ });
        if (f->deeds.size() > 40) f->deeds.erase(f->deeds.begin());
    }
    std::vector<PersonId> who;
    if (k.captor != kNoPerson) who.push_back(k.captor);
    {
        AlignContext ac;
        ac.hold = k.hold;
        ac.witnesses = 1;
        ac.what = std::format("left {} behind to be taken", k.followerName);
        alignmentDeed("left_behind", ac);
    }
    // The world hears of it (rumours, the broadsheet); the player hears of it from the letter.
    log(EventKind::Kidnapped, std::format("{} seized {} near {} and carried {} off.", cap(kidnapCaptorName(k)), k.followerName, k.takenNear, her(k.female)), who,
        k.outfit, kNoOutfit, k.hold, false);
    kidnapWrite(k, 0);
}

// ---- letters ---------------------------------------------------------------------------------------------------

std::string World::kidnapDemandText(const Kidnapping& k) const {
    switch (k.demand) {
    case DemandKind::Gold: return std::format("{} septims", k.gold);
    case DemandKind::Item: return k.itemName;
    case DemandKind::Camp: {
        const Camp* c = k.yieldCamp >= 0 && k.yieldCamp < static_cast<int>(camps_.size()) ? &camps_[static_cast<std::size_t>(k.yieldCamp)] : nullptr;
        const Outfit* o = c ? outfit(c->holder) : nullptr;
        return c ? std::format("{} to give up {}", o ? o->name : std::string("your people"), c->name) : std::string("a camp");
    }
    case DemandKind::Meet: return std::format("come to {}{}", k.place, k.alone ? ", alone" : "");
    case DemandKind::Deed:
        for (const auto& j : playerJobs_)
            if (j.id == k.deedJob) return "you to " + jobText(j);
        return "a deed done for them";
    default: return {};
    }
}

void World::kidnapWrite(Kidnapping& k, int why) {
    const Person* c = person(k.captor);
    const std::string& fn = k.followerName;
    const bool fe = k.female;
    const std::string pl = playerName_;
    const int days = k.pendingDays;
    const std::string within = days > 0 ? std::format("within {} day{} of this reaching you", days, days == 1 ? "" : "s") : std::string{};
    std::string subject, body, sign;
    const std::string captor = kidnapCaptorName(k);
    switch (k.kind) {
    case KidnapKind::Ransom: {
        sign = c ? std::format("{}, for {}", c->displayName(), k.gang) : k.gang;
        const Temper t = c ? c->temper : Temper::Greedy;
        const std::string edgeLine = t == Temper::Greedy    ? std::string("Don't bother haggling. We've heard every sob story there is.")
                                     : t == Temper::Coward  ? std::string("Don't come looking. Just pay, and this ends quietly.")
                                     : t == Temper::Hothead ? std::format("Test me and you get {} back in pieces.", her(fe))
                                                            : std::string("Come with steel instead of coin and we'll know.");
        switch (why) {
        case 0:
            subject = std::format("We have {}", fn);
            body = std::format("{},\n\nWe took {} near {}. {} is alive, and {} stays alive as long as you pay.\n\n{} septims, left at the drop by {}, {}. {}\n\n{}",
                               pl, fn, k.takenNear, cap(she(fe)), she(fe), k.gold, k.place, within, edgeLine, sign);
            break;
        case 1:
            subject = std::format("You were told, about {}", fn);
            body = std::format("{},\n\nThe day came and went and no coin. {} has paid for that in blood. The price is the same: {} septims at {}, {}. "
                               "Next time it's worse.\n\n{}", pl, fn, k.gold, k.place, within, sign);
            break;
        case 2:
            subject = std::format("{} has new owners", fn);
            body = std::format("{},\n\nYou took too long, so we sold {} on. {} has {} now, at {}. They want {} septims, {}. Don't write to us again.\n\n{}",
                               pl, fn, cap(captor), her(fe), k.place, k.gold, within, sign);
            break;
        case 4:
            subject = std::format("Thank you for the coin");
            body = std::format("{},\n\nKind of you. Now the real price: {} septims at {}, {}. You know what happens if it's late.\n\n{}", pl, k.gold, k.place, within, sign);
            break;
        default:
            subject = std::format("Last word about {}", fn);
            body = std::format("{},\n\nNo more letters. {} stays at {} until you come for {}.\n\n{}", pl, fn, k.place, her(fe), sign);
            break;
        }
        break;
    }
    case KidnapKind::Bait: {
        sign = c ? c->displayName() : captor;
        // His history with the player, in his own words.
        std::string past;
        if (c) {
            if (c->beatPlayer > 0) past = std::format("I have put you on the ground {} already. ", c->beatPlayer == 1 ? std::string("once") : std::format("{} times", c->beatPlayer));
            else if (c->defeats > 0) past = std::format("You beat me {}. You should have finished it. ", c->defeats == 1 ? std::string("once") : std::format("{} times", c->defeats));
            else if (c->scars > 0) past = "I still carry the marks you gave me. ";
            else if (c->hate >= Hate::Murderous) past = "Every night since, I have dreamed of your death. ";
            else past = "You have not forgotten me, and I have not forgotten you. ";
            if (!c->epithet.empty() && kidnapRng_.chance(0.5f)) past += std::format("They call me {} now. You will learn why. ", c->epithet);
        }
        const std::string alone = k.alone ? std::format("Come alone. If I see anyone at your back, {} pays for it first.", fn)
                                          : std::string("Bring whoever you like. It will not matter.");
        switch (why) {
        case 0:
            subject = std::format("{} is with me", fn);
            body = std::format("{},\n\n{}{} is with me at {}. Come and take {} back, {}. {}\n\n{}", pl, past, fn, k.place, her(fe), within, alone, sign);
            break;
        case 1:
            subject = std::format("You did not come for {}", fn);
            body = std::format("{},\n\nI waited, and you did not come. {} has bled for your cowardice. I am still at {}. {} more days.\n\n{}", pl, fn, k.place,
                               days, sign);
            break;
        case 2:
            subject = std::format("Not where you think");
            body = std::format("{},\n\nI have moved {} to {}. Come there, {}.\n\n{}", pl, fn, k.place, within, sign);
            break;
        case 3:
            subject = std::format("You ran");
            body = std::format("{},\n\nYou ran from me at {}. {} saw it. {} stays with me, and longer now. Come back when you have found your nerve: "
                               "{}.\n\n{}", pl, k.place, fn, cap(she(fe)), within, sign);
            break;
        default:
            subject = std::format("{} stays with me", fn);
            body = std::format("{},\n\nNo more letters. {} stays at {} until you come for {}, or until I tire of {}.\n\n{}", pl, fn, k.place, her(fe), her(fe), sign);
            break;
        }
        break;
    }
    case KidnapKind::Ultimatum: {
        const Outfit* o = outfit(k.outfit);
        const std::string oname = o ? o->name : captor;
        sign = c ? std::format("{}, for {}", c->displayName(), oname) : cap(oname);
        const std::string terms = k.demand == DemandKind::Camp
                                      ? std::format("{}. Come to {} and swear to it, and {} walks free", kidnapDemandText(k), k.place, fn)
                                  : k.demand == DemandKind::Deed ? std::format("{}. Do it, and {} walks free", kidnapDemandText(k), fn)
                                                                 : std::format("{}, left at {}", kidnapDemandText(k), k.place);
        switch (why) {
        case 0:
            subject = std::format("Our terms for {}", fn);
            body = std::format("To {},\n\n{} holds {}. {} is unharmed, and will stay so while we talk.\n\nOur terms: {}, {}. Or come and try to take {} back, "
                               "if you think you can.\n\n{}", pl, cap(oname), fn, cap(she(fe)), terms, within, her(fe), sign);
            break;
        case 1:
            subject = std::format("Our patience with you");
            body = std::format("To {},\n\nYou let the day pass. {} has been made to answer for it. The terms stand: {}, {}.\n\n{}", pl, fn, terms, within, sign);
            break;
        case 2:
            subject = std::format("{} has been moved", fn);
            body = std::format("To {},\n\n{} is no longer where you left your hopes. We hold {} at {} now. The terms stand: {}, {}.\n\n{}", pl, fn, her(fe), k.place,
                               terms, within, sign);
            break;
        case 4:
            subject = std::format("One more thing, about {}", fn);
            body = std::format("To {},\n\nThe work was well done. We find {} is worth more to us than we thought: {} as well, left at {}, {}.\n\n{}", pl, fn,
                               kidnapDemandText(k), k.place, within, sign);
            break;
        default:
            subject = std::format("No more terms");
            body = std::format("To {},\n\nWe will not write again. {} stays at {} until you come for {}.\n\n{}", pl, fn, k.place, her(fe), sign);
            break;
        }
        break;
    }
    default: break;
    }
    Letter& l = post(LetterKind::Ransom, k.captor, subject, body + "\n", 0, 0, k.kind == KidnapKind::Ultimatum ? k.outfit : kNoOutfit);
    if (k.captor == kNoPerson || k.kind == KidnapKind::Ransom) l.signer = k.kind == KidnapKind::Ransom ? sign : cap(captor);
    if (l.fromHold.empty()) {  // no writer the world places: it comes from where he is held
        l.fromHold = k.hold;
        l.arrives = now_ + 12;
    }
    k.letter = l.id;
    k.letterRead = false;
}

void World::kidnapLetterRead(std::uint32_t letter) {
    for (auto& k : kidnaps_) {
        if (k.letter != letter || k.state != KidnapState::Held) continue;
        const bool first = !k.letterRead && k.deadline == 0 && k.stage == 0 && !k.doubleCrossed && k.losses == 0;
        k.letterRead = true;
        if (k.pendingDays > 0) k.deadline = now_ + std::int64_t{ k.pendingDays } * kHoursPerDay;
        k.pendingDays = 0;
        std::vector<PersonId> who;
        if (k.captor != kNoPerson) who.push_back(k.captor);
        if (first)
            log(EventKind::Kidnapped,
                std::format("{} holds {} at {}: {}{}.", cap(kidnapCaptorName(k)), k.followerName, k.place,
                            k.demand == DemandKind::Meet ? kidnapDemandText(k) : "they want " + kidnapDemandText(k),
                            k.deadline ? std::format(", by {}", formatDay(k.deadline)) : std::string{}),
                who, k.outfit, kNoOutfit, k.hold, true);
    }
}

// ---- the clock -------------------------------------------------------------------------------------------------

void World::kidnapHourly() {
    // Keep the last few that ended (here, where nothing holds a reference into the list).
    std::erase_if(kidnaps_, [](const Kidnapping& x) { return x.state == KidnapState::Void && x.endedAt == 0; });
    while (kidnaps_.size() > kKeep) {
        const auto old = std::ranges::find_if(kidnaps_, [](const Kidnapping& x) { return x.state != KidnapState::Taking && x.state != KidnapState::Held; });
        if (old == kidnaps_.end()) break;
        kidnaps_.erase(old);
    }
    // A captor's deed whose kidnapping is over (or never was) is no one's business any more.
    for (auto& j : playerJobs_) {
        if (!j.kidnap || (j.state != JobState::Active && j.state != JobState::Offered)) continue;
        const bool live = std::ranges::any_of(kidnaps_, [&](const Kidnapping& x) {
            return x.id == j.kidnap && x.deedJob == j.id && x.demand == DemandKind::Deed && (x.state == KidnapState::Held || x.state == KidnapState::Taking);
        });
        if (!live) j.state = JobState::Expired;
    }
    Kidnapping* k = nullptr;
    for (auto& x : kidnaps_)
        if (x.state == KidnapState::Held) k = &x;
    if (!k) return;
    if (k->demand == DemandKind::Deed) {
        const PlayerJob* j = nullptr;
        for (const auto& x : playerJobs_)
            if (x.id == k->deedJob) j = &x;
        if (j && j->state == JobState::Done) {
            const Person* c = person(k->captor);
            const float dc = settings_.kidnap.deedDoubleCross * (c && c->temper == Temper::Greedy ? 1.5f : 1.0f);
            if (!k->doubleCrossed && kidnapRng_.chance(dc)) {  // the work done, they want coin as well
                k->doubleCrossed = true;
                k->demand = DemandKind::Gold;
                k->gold = round25((300.0f + 20.0f * static_cast<float>(k->followerLevel)) * settings_.kidnap.ransomScale);
                k->deadline = 0;
                k->pendingDays = 2;
                std::vector<PersonId> who;
                if (k->captor != kNoPerson) who.push_back(k->captor);
                log(EventKind::Betrayal, std::format("{} took your work and kept {} anyway. Now they want {} septims.", cap(kidnapCaptorName(*k)), k->followerName, k->gold),
                    who, k->outfit, kNoOutfit, k->hold, true);
                kidnapWrite(*k, 4);
                return;
            }
            kidnapEnd(*k, KidnapState::Released, std::format("The deed done, {} let {} go.", kidnapCaptorName(*k), k->followerName));
            return;
        }
        if (!j || j->state != JobState::Active) {  // the job is gone (failed some other way): they want coin instead
            k->demand = DemandKind::Gold;
            k->gold = round25(400.0f * settings_.kidnap.ransomScale);
            k->deedJob = 0;
        }
    }
    Follower* f = followerById(k->follower);
    if (!f) {
        kidnapEnd(*k, KidnapState::Void, "");
        return;
    }
    if (f->withPlayer) {  // back at the player's side however it happened: free
        kidnapEnd(*k, KidnapState::Freed, std::format("{} is back at your side.", k->followerName));
        return;
    }
    const Person* c = person(k->captor);
    const bool captorGone = k->captor != kNoPerson && (!c || !c->alive || !c->active());
    switch (k->kind) {
    case KidnapKind::Bait:
        if (captorGone) {
            kidnapEnd(*k, k->meeting ? KidnapState::Freed : KidnapState::Released,
                      k->meeting ? std::format("{} is beaten. {} is free.", kidnapCaptorName(*k), k->followerName)
                                 : std::format("With {} gone, {} men let {} go.", c ? c->displayName() : std::string("the captor"), c && c->female ? "her" : "his",
                                               k->followerName));
            return;
        }
        break;
    case KidnapKind::Ransom:
        if (captorGone) {
            kidnapEnd(*k, KidnapState::Escaped, std::format("Without their chief {} fell to quarrelling, and {} slipped away.", k->gang, k->followerName));
            return;
        }
        break;
    case KidnapKind::Ultimatum:
        if (const Outfit* o = outfit(k->outfit); !o || !o->alive || o->away()) {
            kidnapEnd(*k, KidnapState::Escaped, std::format("{} is gone from Skyrim, and {} walked free.", o ? cap(o->name) : std::string("The outfit"), k->followerName));
            return;
        }
        if (k->demand == DemandKind::Camp && (k->yieldCamp < 0 || camps_[static_cast<std::size_t>(k->yieldCamp)].holder == k->outfit)) {
            k->demand = DemandKind::Gold;  // they took it anyway: now they want coin
            k->gold = round25(400.0f * settings_.kidnap.ransomScale);
        }
        break;
    default: break;
    }
    if (k->deadline && now_ >= k->deadline && !k->meeting) kidnapMiss(*k);
}

void World::kidnapMiss(Kidnapping& k) {
    const KidnapRules& R = settings_.kidnap;
    k.deadline = 0;
    ++k.stage;
    std::vector<PersonId> who;
    if (k.captor != kNoPerson) who.push_back(k.captor);
    if (R.injure && !k.injured) {
        k.injured = true;
        k.pendingDays = std::max(1, R.graceDays);
        log(EventKind::Kidnapped, std::format("The day passed. {} beat {} for it.", cap(kidnapCaptorName(k)), k.followerName), who, k.outfit, kNoOutfit, k.hold, true);
        kidnapWrite(k, 1);
        return;
    }
    if (R.move && !k.moved) {
        const std::string from = k.place;
        if (kidnapMove(k, k.kind == KidnapKind::Ransom)) {
            k.moved = true;
            k.pendingDays = std::max(1, R.graceDays);
            log(EventKind::Kidnapped, std::format("{} was taken from {} to {}.", k.followerName, from, k.place), who, k.outfit, kNoOutfit, k.hold, true);
            kidnapWrite(k, 2);
            return;
        }
    }
    if (R.hardcore) {
        kidnapEnd(k, KidnapState::Killed, std::format("{} killed {}. You came too late.", cap(kidnapCaptorName(k)), k.followerName));
        return;
    }
    k.pendingDays = 0;  // held until the player comes; nothing more is asked
    kidnapWrite(k, 5);
}

bool World::kidnapMove(Kidnapping& k, bool sold) {
    auto used = [&](const std::string& place) { return std::ranges::find(k.usedPlaces, place) != k.usedPlaces.end(); };
    if (k.outfit != kNoOutfit && !sold) {  // another of their camps (one no questline seals, on the surface)
        std::vector<int> pool;
        for (std::size_t i = 0; i < camps_.size(); ++i) {
            const Camp& c = camps_[i];
            if (c.holder == k.outfit && c.dark.empty() && c.gateQuest.empty() && !used(c.name)) pool.push_back(static_cast<int>(i));
        }
        if (pool.empty()) return false;
        const int i = pool[static_cast<std::size_t>(kidnapRng_.range(0, static_cast<int>(pool.size()) - 1))];
        const Camp& c = camps_[static_cast<std::size_t>(i)];
        k.camp = i;
        k.place = c.name;
        k.location = c.location;
        k.form = c.form;
        k.hold = c.hold;
    } else {  // plain bandits sell him to another gang, at another lair
        std::vector<const KidnapLair*> pool;
        for (const auto& l : data_.kidnap.lairs)
            if (!used(l.name)) pool.push_back(&l);
        if (pool.empty()) return false;
        const KidnapLair& l = *pool[static_cast<std::size_t>(kidnapRng_.range(0, static_cast<int>(pool.size()) - 1))];
        k.camp = -1;
        k.place = l.name;
        k.location = l.location;
        k.form = l.form;
        k.hold = l.hold;
        if (sold) {
            std::vector<PersonId> chiefs;
            for (PersonId id : sortedIds(people_)) {
                const Person& p = people_.at(id);
                if (id != k.captor && p.active() && !p.lore && p.outfit == kNoOutfit && p.calling.outlaw) chiefs.push_back(id);
            }
            if (!chiefs.empty()) k.captor = chiefs[static_cast<std::size_t>(kidnapRng_.range(0, static_cast<int>(chiefs.size()) - 1))];
            const auto& names = data_.kidnap.gangNames;
            if (!names.empty()) {
                std::string g = names[static_cast<std::size_t>(kidnapRng_.range(0, static_cast<int>(names.size()) - 1))];
                if (g == k.gang && names.size() > 1) g = names[(static_cast<std::size_t>(std::ranges::find(names, g) - names.begin()) + 1) % names.size()];
                k.gang = g;
            }
            k.haggled = k.doubleCrossed = false;  // new people, new bargaining
        }
    }
    k.usedPlaces.push_back(k.place);
    ++k.placeSerial;
    return true;
}

void World::kidnapCampLost(int camp, bool byPlayer) {
    for (auto& k : kidnaps_) {
        if (k.state != KidnapState::Held || k.camp != camp || byPlayer) continue;  // the player there: he frees him himself
        const std::string from = k.place;
        std::vector<PersonId> who;
        if (k.captor != kNoPerson) who.push_back(k.captor);
        if (kidnapMove(k, false)) {
            log(EventKind::Kidnapped, std::format("{} lost {}, and dragged {} off to {}.", cap(kidnapCaptorName(k)), from, k.followerName, k.place), who, k.outfit,
                kNoOutfit, k.hold, true);
            const int keep = k.pendingDays;
            if (k.deadline) k.pendingDays = static_cast<int>(std::max<std::int64_t>(1, (k.deadline - now_ + kHoursPerDay - 1) / kHoursPerDay));
            k.deadline = 0;
            kidnapWrite(k, 2);
            if (!k.letterRead && keep > 0) k.pendingDays = std::max(k.pendingDays, keep);
        } else {
            kidnapEnd(k, KidnapState::Escaped, std::format("In the fighting at {}, {} got away.", from, k.followerName));
        }
    }
}

// ---- the end ---------------------------------------------------------------------------------------------------

void World::kidnapEnd(Kidnapping& k, KidnapState how, const std::string& outcome) {
    const KidnapRules& R = settings_.kidnap;
    k.state = how;
    k.endedAt = now_;
    k.outcome = outcome;
    k.deadline = 0;
    k.meeting = false;
    kidnapNext_ = now_ + std::int64_t{ kidnapRng_.range(std::max(0, R.cooldownMin), std::max(R.cooldownMin, R.cooldownMax)) } * kHoursPerDay;
    if (how == KidnapState::Void) return;
    std::vector<PersonId> who;
    if (k.captor != kNoPerson) who.push_back(k.captor);
    Follower* f = followerById(k.follower);
    const bool free = how == KidnapState::Freed || how == KidnapState::Released || how == KidnapState::Escaped;
    if (f && free) {
        f->rattledUntil = now_ + std::int64_t{ std::max(0, R.rattledDays) } * kHoursPerDay;
        if (how == KidnapState::Freed) f->bond += kBondPerRescue;
        // He will not forget who held him: a personal grudge against the captor (his nemesis if it runs deepest).
        if (Person* c = person(k.captor); c && c->alive) {
            float& h = f->hatred[c->id];
            h = std::min(200.0f, h + kRattledHate + (k.injured ? 20.0f : 0.0f));
            const float current = f->nemesis != kNoPerson && f->hatred.contains(f->nemesis) ? f->hatred[f->nemesis] : 0.0f;
            if (h >= 50 && f->nemesis != c->id && h > current) {
                f->nemesis = c->id;
                log(EventKind::Nemesis, std::format("{} will not forget {}. {} wants {} dead.", f->displayName(), c->displayName(), cap(she(f->female)), her(c->female)),
                    { c->id }, c->outfit, kNoOutfit, k.hold, true);
            }
        }
        if (const Outfit* o = outfit(k.outfit)) f->outfitHeat[o->key] = std::min(100.0f, f->outfitHeat[o->key] + 30.0f);
        f->deeds.push_back({ dateOf(now_).year,
                             how == KidnapState::Freed ? std::format("Freed from {} at {} by you.", kidnapCaptorName(k), k.place)
                                                       : std::format("Let go by {} at {}.", kidnapCaptorName(k), k.place),
                             now_ });
        if (f->deeds.size() > 40) f->deeds.erase(f->deeds.begin());
    } else if (f && how == KidnapState::Killed) {
        f->deeds.push_back({ dateOf(now_).year, std::format("Killed by {} at {}.", kidnapCaptorName(k), k.place), now_ });
    }
    if (!outcome.empty()) log(EventKind::Kidnapped, outcome, who, k.outfit, kNoOutfit, k.hold, true);
}

void World::kidnapFollowerDied(KidnapId id) {
    for (auto& k : kidnaps_)
        if (k.id == id && k.state == KidnapState::Held) kidnapEnd(k, KidnapState::Killed, std::format("{} died at {}.", k.followerName, k.place));
}

// ---- what the player does ------------------------------------------------------------------------------------------

KidnapResult World::kidnapAct(KidnapId id, KidnapAct act, const KidnapFacts& fx) {
    KidnapResult r;
    Kidnapping* k = nullptr;
    for (auto& x : kidnaps_)
        if (x.id == id && x.state == KidnapState::Held) k = &x;
    if (!k) {
        r.text = "That is over now.";
        return r;
    }
    const KidnapRules& R = settings_.kidnap;
    Person* c = person(k->captor);
    const std::string captor = kidnapCaptorName(*k);
    const std::string& fn = k->followerName;
    switch (act) {
    case KidnapAct::Pay: {
        if (k->demand != DemandKind::Gold) {
            r.text = std::format("{} did not ask for gold.", cap(captor));
            return r;
        }
        if (fx.gold < k->gold) {
            r.text = std::format("You have {} septims. They want {}.", fx.gold, k->gold);
            return r;
        }
        r.goldTaken = k->gold;
        const float greed = c && c->temper == Temper::Greedy ? 1.6f : c && c->temper == Temper::Coward ? 0.5f : 1.0f;
        if (k->kind == KidnapKind::Ransom && !k->doubleCrossed && kidnapRng_.chance(std::clamp(R.doubleCross * greed, 0.0f, 1.0f))) {
            k->doubleCrossed = true;
            k->haggled = true;  // no bargaining with liars
            k->gold = round25(static_cast<float>(k->gold) * 1.5f);
            k->pendingDays = 2;
            k->deadline = now_ + 2 * kHoursPerDay;  // they say so in the note left in the chest
            r.text = std::format("The gold is gone by morning, and {} is not set free. A note in the chest: \"Kind of you. Now the real price: {} septims, two days.\"",
                                 fn, k->gold);
            kidnapWrite(*k, 4);
            k->pendingDays = 0;
            std::vector<PersonId> who;
            if (k->captor != kNoPerson) who.push_back(k->captor);
            log(EventKind::Betrayal, std::format("{} took your ransom for {} and asked for more.", cap(captor), fn), who, k->outfit, kNoOutfit, k->hold, true);
            return r;
        }
        if (Outfit* o = outfit(k->outfit)) o->money += k->gold;
        r.ok = r.freed = true;
        r.text = std::format("You leave {} septims. Before long {} is let go.", k->gold, fn);
        kidnapEnd(*k, KidnapState::Released, std::format("You paid {} {} septims, and they let {} go.", captor, k->gold, fn));
        return r;
    }
    case KidnapAct::Haggle: {
        if (k->demand != DemandKind::Gold || k->haggled) {
            r.text = k->haggled ? std::string("They will not bargain again.") : std::format("{} is not asking for gold.", cap(captor));
            return r;
        }
        k->haggled = true;
        const Temper t = c ? c->temper : Temper::Greedy;
        const float temperMod = t == Temper::Coward ? 0.2f : t == Temper::Greedy ? -0.15f : t == Temper::Proud || t == Temper::Hothead ? -0.1f : 0.0f;
        const float chance = std::clamp(0.15f + static_cast<float>(fx.speech - 15) / 100.0f + temperMod, 0.05f, 0.9f);
        if (kidnapRng_.chance(chance)) {
            const int before = k->gold;
            k->gold = round25(static_cast<float>(k->gold) * kidnapRng_.range(0.6f, 0.8f));
            r.ok = true;
            r.text = std::format("You talk them down from {} to {} septims.", before, k->gold);
        } else {
            k->gold = round25(static_cast<float>(k->gold) * 1.15f);
            r.text = std::format("They don't like being haggled with. The price is {} septims now.", k->gold);
            if (t == Temper::Hothead && R.injure && !k->injured) {
                k->injured = true;
                r.text += std::format(" And {} pays for your cheek.", fn);
            }
        }
        return r;
    }
    case KidnapAct::GiveItem: {
        if (k->demand != DemandKind::Item) {
            r.text = std::format("{} did not ask for anything but {}.", cap(captor), kidnapDemandText(*k));
            return r;
        }
        if (!fx.hasItem) {
            r.text = std::format("You don't have {}.", k->itemName);
            return r;
        }
        r.ok = r.freed = r.itemTaken = true;
        r.text = std::format("You leave {}. {} is let go.", k->itemName, fn);
        kidnapEnd(*k, KidnapState::Released, std::format("You gave {} {}, and they let {} go.", captor, k->itemName, fn));
        return r;
    }
    case KidnapAct::YieldCamp: {
        if (k->demand != DemandKind::Camp || k->yieldCamp < 0 || k->yieldCamp >= static_cast<int>(camps_.size())) {
            r.text = std::format("{} did not ask for a camp.", cap(captor));
            return r;
        }
        Camp& camp = camps_[static_cast<std::size_t>(k->yieldCamp)];
        const OutfitId from = camp.holder;
        if (from == kNoOutfit || from == k->outfit) {
            r.text = std::format("{} is not yours to give any more.", camp.name);
            return r;
        }
        campTaken(camp, from, k->outfit);
        camp.holder = k->outfit;
        Outfit& gave = outfits_[from];
        gave.regard = std::max(-100.0f, gave.regard - 25.0f);  // they will not soon forget who gave it away
        log(EventKind::CampTaken, std::format("{} gave up {} to {}, on your word, for {}.", cap(gave.name), camp.name, kidnapCaptorName(*k), fn), {}, k->outfit, from,
            camp.hold, true);
        r.ok = r.freed = true;
        r.text = std::format("You swear it. {} is handed over to {}, and {} is let go.", camp.name, kidnapCaptorName(*k), fn);
        kidnapEnd(*k, KidnapState::Released, std::format("You gave up {} for {}.", camp.name, fn));
        return r;
    }
    case KidnapAct::Free: {
        r.ok = r.freed = true;
        const bool sneak = fx.sneaking && !fx.fighting;
        if (Outfit* o = outfit(k->outfit)) o->playerHeat = std::min(100.0f, o->playerHeat + (sneak ? 5.0f : 12.0f));
        if (c) {
            c->metPlayer = true;
            c->grudge = std::min(200.0f, c->grudge + (sneak ? 15.0f : 25.0f));
            updateHate(*c);
        }
        r.text = sneak ? std::format("You cut {} loose and slip out unseen.", fn) : std::format("You cut {} loose.", fn);
        kidnapEnd(*k, KidnapState::Freed,
                  sneak ? std::format("You crept into {} and got {} out from under {}'s nose.", k->place, fn, captor)
                        : std::format("You fought your way into {} and freed {}.", k->place, fn));
        return r;
    }
    default: break;
    }
    return r;
}

// ---- the meeting (bait) --------------------------------------------------------------------------------------------

std::optional<EncounterRequest> World::kidnapAt(KidnapId id, bool present, bool companions) {
    Kidnapping* k = nullptr;
    for (auto& x : kidnaps_)
        if (x.id == id && x.state == KidnapState::Held && x.kind == KidnapKind::Bait) k = &x;
    if (!k) return std::nullopt;
    Person* c = person(k->captor);
    if (!c) return std::nullopt;
    std::vector<PersonId> who{ c->id };
    if (!k->meeting) {
        if (!present || !c->active()) return std::nullopt;
        k->meeting = true;
        k->captorDefeatsAtMeeting = c->defeats;
        k->captorRef = 0;
        EncounterRequest req{};
        req.lead = c->id;
        req.outfit = c->outfit;
        req.kind = EncounterKind::CampByRoad;
        int crew = 1;
        if (k->alone && companions) {  // told to come alone, and he didn't
            k->meetingBroken = true;
            crew = 4;
            if (settings_.kidnap.injure && !k->injured) k->injured = true;
            c->grudge = std::min(200.0f, c->grudge + 10.0f);
            log(EventKind::Kidnapped, std::format("{} saw you were not alone at {}. {} paid for it.", c->displayName(), k->place, k->followerName), who, c->outfit,
                kNoOutfit, k->hold, true);
        }
        if (c->outfit != kNoOutfit)
            for (PersonId m : roster(c->outfit)) {
                if (static_cast<int>(req.crew.size()) >= crew) break;
                const Person& p = people_.at(m);
                if (m != c->id && p.tier == Tier::Soldier && !onJourney(m) && !p.crippled) req.crew.push_back(m);
            }
        req.reason = std::format("{} waits at {} with {}", c->displayName(), k->place, k->followerName);
        return req;
    }
    // Under way: he is dead or beaten (a win), or the player left while he stands (a loss).
    if (!c->alive || !c->active() || c->defeats > k->captorDefeatsAtMeeting) {
        kidnapEnd(*k, KidnapState::Freed, std::format("You beat {} at {}. {} is free.", c->displayName(), k->place, k->followerName));
        return std::nullopt;
    }
    if (!present) {
        k->meeting = false;
        ++k->losses;
        c->might = std::min(5, c->might + 1);
        train(*c, 40.0f, " from the day you ran from him");  // world_levels.cpp
        c->grudge = std::min(200.0f, c->grudge + 5.0f);
        k->pendingDays = std::max(2, settings_.kidnap.deadlineDays) + std::max(1, settings_.kidnap.graceDays);  // and he keeps him longer
        k->deadline = 0;
        log(EventKind::Kidnapped, std::format("You left {} standing at {}. {} keeps {}, and grows bolder.", c->displayName(), k->place, cap(she(c->female)), k->followerName),
            who, c->outfit, kNoOutfit, k->hold, true);
        kidnapWrite(*k, 3);
    }
    return std::nullopt;
}

// ---- views -------------------------------------------------------------------------------------------------------

KidnapView World::kidnapViewOf(const Kidnapping& k) const {
    KidnapView v;
    v.id = k.id;
    v.kind = k.kind;
    v.state = k.state;
    v.active = k.state == KidnapState::Held || k.state == KidnapState::Taking;
    v.followerRef = k.followerRef;
    v.followerName = k.followerName;
    v.female = k.female;
    v.captor = kidnapCaptorName(k);
    v.captorRef = k.captorRef;
    v.place = k.place;
    v.location = k.location;
    v.form = k.form;
    v.hold = k.hold;
    v.placeSerial = k.placeSerial;
    if (const Outfit* o = outfit(k.outfit)) v.captorFactions = o->gameFactions;
    else v.captorFactions = data_.kidnap.banditFactions;
    if (const Person* c = person(k.captor); c && k.kind != KidnapKind::Ultimatum)
        if (const Outfit* o = outfit(c->outfit); o && k.outfit == kNoOutfit) v.captorFactions = o->gameFactions;
    v.demand = k.demand;
    v.gold = k.gold;
    v.itemForm = k.itemForm;
    v.itemName = k.itemName;
    v.itemCount = k.itemCount;
    if (k.yieldCamp >= 0 && k.yieldCamp < static_cast<int>(camps_.size())) v.yieldCamp = camps_[static_cast<std::size_t>(k.yieldCamp)].name;
    v.deedJob = k.deedJob;
    v.demandText = kidnapDemandText(k);
    v.alone = k.alone;
    v.letterRead = k.letterRead;
    v.deadline = k.deadline;
    v.deadlineText = k.deadline ? std::format("by {}", formatDay(k.deadline)) : std::string{};
    v.stage = k.stage;
    v.injured = k.injured;
    v.haggled = k.haggled;
    v.doubleCrossed = k.doubleCrossed;
    v.meeting = k.meeting;
    v.outcome = k.outcome;
    v.endedAt = k.endedAt;
    v.rattledDays = settings_.kidnap.rattledDays;
    switch (k.kind) {
    case KidnapKind::Ransom:
        v.title = std::format("Ransom for {}", k.followerName);
        v.objective = std::format("Pay {} for {} at {}, or free {}", v.demandText, k.followerName, k.place, her(k.female));
        break;
    case KidnapKind::Bait:
        v.title = std::format("{}, held by {}", k.followerName, v.captor);
        v.objective = std::format("Face {} at {}{}", v.captor, k.place, k.alone ? ", alone" : "");
        break;
    case KidnapKind::Ultimatum:
        v.title = std::format("{}'s ultimatum", cap(v.captor));
        v.objective = k.demand == DemandKind::Camp ? std::format("Swear at {} to give up {}, or free {}", k.place, v.yieldCamp, k.followerName)
                      : k.demand == DemandKind::Deed ? std::format("Do what {} ask ({}), or free {} from {}", v.captor, v.demandText.substr(v.demandText.starts_with("you to ") ? 7 : 0), k.followerName, k.place)
                                                     : std::format("Leave {} at {}, or free {}", v.demandText, k.place, k.followerName);
        break;
    default: break;
    }
    if (k.deadline) v.objective += " (" + v.deadlineText + ")";
    return v;
}

std::optional<KidnapView> World::kidnapView() const {
    if (const Kidnapping* k = kidnapping()) return kidnapViewOf(*k);
    for (auto it = kidnaps_.rbegin(); it != kidnaps_.rend(); ++it)
        if (it->state != KidnapState::Void) return kidnapViewOf(*it);
    return std::nullopt;
}

std::vector<KidnapView> World::kidnapHistory() const {
    std::vector<KidnapView> out;
    for (auto it = kidnaps_.rbegin(); it != kidnaps_.rend(); ++it)
        if (it->state != KidnapState::Void) out.push_back(kidnapViewOf(*it));
    return out;
}

// ---- saves -------------------------------------------------------------------------------------------------------

void World::kidnapToJson(json& root) const {
    if (kidnaps_.empty() && nextKidnap_ == 1 && kidnapRollDay_ < 0) return;  // never rolled: older saves stay as they were
    json list = json::array();
    for (const auto& k : kidnaps_) {
        const Outfit* o = outfit(k.outfit);
        list.push_back({ { "id", k.id }, { "kind", static_cast<int>(k.kind) }, { "state", static_cast<int>(k.state) }, { "f", k.follower }, { "fref", k.followerRef },
                         { "fname", k.followerName }, { "near", k.takenNear }, { "female", k.female }, { "flv", k.followerLevel }, { "captor", k.captor },
                         { "outfit", o ? o->key : std::string{} }, { "gang", k.gang }, { "camp", k.camp }, { "place", k.place }, { "loc", k.location },
                         { "form", k.form }, { "hold", k.hold }, { "serial", k.placeSerial }, { "used", k.usedPlaces }, { "demand", static_cast<int>(k.demand) },
                         { "gold", k.gold }, { "item", k.itemForm }, { "itemName", k.itemName }, { "itemCount", k.itemCount }, { "yield", k.yieldCamp }, { "deed", k.deedJob },
                         { "alone", k.alone }, { "taken", k.takenAt }, { "letter", k.letter }, { "read", k.letterRead }, { "deadline", k.deadline },
                         { "pending", k.pendingDays }, { "stage", k.stage }, { "injured", k.injured }, { "moved", k.moved }, { "haggled", k.haggled },
                         { "crossed", k.doubleCrossed }, { "meeting", k.meeting }, { "broken", k.meetingBroken }, { "atDefeats", k.captorDefeatsAtMeeting },
                         { "losses", k.losses }, { "ended", k.endedAt }, { "outcome", k.outcome } });
    }
    root["kidnap"] = { { "list", list }, { "next", nextKidnap_ }, { "allowed", kidnapNext_ }, { "rolled", kidnapRollDay_ },
                       { "rng", { kidnapRng_.state(), kidnapRng_.inc() } } };
}

void World::kidnapFromJson(const json& root, const std::vector<OutfitId>& remap) {
    (void)remap;  // outfits are saved by key
    auto it = root.find("kidnap");
    if (it == root.end()) return;
    const json& kj = *it;
    nextKidnap_ = kj.value("next", KidnapId{ 1 });
    kidnapNext_ = kj.value("allowed", std::int64_t{ 0 });
    kidnapRollDay_ = kj.value("rolled", std::int64_t{ -1 });
    if (auto r = kj.find("rng"); r != kj.end() && r->size() == 2) kidnapRng_.restore((*r)[0].get<std::uint64_t>(), (*r)[1].get<std::uint64_t>());
    auto byKey = [&](const std::string& key) -> OutfitId {
        for (const auto& o : outfits_)
            if (o.key == key) return o.id;
        return kNoOutfit;
    };
    for (const auto& j : kj.value("list", json::array())) {
        Kidnapping k;
        k.id = j.at("id");
        k.kind = static_cast<KidnapKind>(j.value("kind", 0));
        k.state = static_cast<KidnapState>(j.value("state", 0));
        k.follower = j.value("f", FollowerId{ 0 });
        k.followerRef = j.value("fref", 0u);
        k.followerName = j.value("fname", "");
        k.female = j.value("female", false);
        k.takenNear = j.value("near", "");
        k.followerLevel = j.value("flv", 1);
        k.captor = j.value("captor", kNoPerson);
        k.outfit = byKey(j.value("outfit", ""));
        k.gang = j.value("gang", "");
        k.camp = j.value("camp", -1);
        k.place = j.value("place", "");
        k.location = j.value("loc", "");
        k.form = j.value("form", "");
        k.hold = j.value("hold", "");
        k.placeSerial = j.value("serial", 1u);
        k.usedPlaces = j.value("used", std::vector<std::string>{});
        k.demand = static_cast<DemandKind>(j.value("demand", 0));
        k.gold = j.value("gold", 0);
        k.itemForm = j.value("item", "");
        k.itemName = j.value("itemName", "");
        k.itemCount = j.value("itemCount", 0);
        k.yieldCamp = j.value("yield", -1);
        k.deedJob = j.value("deed", 0u);
        k.alone = j.value("alone", false);
        k.takenAt = j.value("taken", std::int64_t{ 0 });
        k.letter = j.value("letter", 0u);
        k.letterRead = j.value("read", false);
        k.deadline = j.value("deadline", std::int64_t{ 0 });
        k.pendingDays = j.value("pending", 0);
        k.stage = j.value("stage", 0);
        k.injured = j.value("injured", false);
        k.moved = j.value("moved", false);
        k.haggled = j.value("haggled", false);
        k.doubleCrossed = j.value("crossed", false);
        k.meeting = j.value("meeting", false);
        k.meetingBroken = j.value("broken", false);
        k.captorDefeatsAtMeeting = j.value("atDefeats", 0);
        k.losses = j.value("losses", 0);
        k.endedAt = j.value("ended", std::int64_t{ 0 });
        k.outcome = j.value("outcome", "");
        // A camp the data no longer has (a mod removed): the camp index is dropped, the place stays by name.
        if (k.camp >= static_cast<int>(camps_.size()) || (k.camp >= 0 && camps_[static_cast<std::size_t>(k.camp)].name != k.place)) k.camp = campIndex(k.place);
        if (k.yieldCamp >= static_cast<int>(camps_.size())) k.yieldCamp = -1;
        if (k.state == KidnapState::Taking) k.state = KidnapState::Void;  // saved while the game was moving him: never happened
        kidnaps_.push_back(std::move(k));
    }
}

}  // namespace gb
