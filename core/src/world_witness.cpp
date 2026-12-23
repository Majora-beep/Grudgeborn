// Witnesses and investigations: who saw a kill, the man who never came home, the search party that goes looking for
// him, and what they make of the body when they find it (docs/DESIGN.md "Witnesses and investigations").
#include "gb/calendar.h"
#include "gb/world.h"
#include "rules.h"
#include "rules_witness.h"

#include <algorithm>
#include <cmath>
#include <format>
#include <nlohmann/json.hpp>

namespace gb {

namespace W = rules::witness;

std::string_view toString(KillState s) {
    static constexpr std::array<std::string_view, 6> n{ "reported", "missing", "searching", "known", "unsolved", "lost" };
    return n[static_cast<std::size_t>(s) % n.size()];
}

namespace {

bool settled(const KillCase& c) { return c.state == KillState::Known || c.state == KillState::Unsolved || c.state == KillState::Lost; }
bool has(const std::vector<std::string>& v, const std::string& s) { return !s.empty() && std::ranges::find(v, s) != v.end(); }
void addUnique(std::vector<std::string>& to, const std::vector<std::string>& from) {
    for (const auto& s : from)
        if (!s.empty() && !has(to, s)) to.push_back(s);
}
const char* him(const Person& p) { return p.female ? "her" : "him"; }

}  // namespace

// ---- lookups --------------------------------------------------------------------------------------

KillCase* World::caseById(KillCaseId id) {
    for (auto& c : cases_)
        if (c.id == id) return &c;
    return nullptr;
}
const KillCase* World::killCase(KillCaseId id) const {
    for (const auto& c : cases_)
        if (c.id == id) return &c;
    return nullptr;
}
const KillCase* World::caseOf(PersonId victim) const {
    for (auto it = cases_.rbegin(); it != cases_.rend(); ++it)
        if (it->victim == victim) return &*it;
    return nullptr;
}
bool World::talkedOf(const ChronicleEntry& e) const {
    if (e.kind != EventKind::Killed || e.people.empty()) return true;
    const KillCase* c = caseOf(e.people[0]);
    return !c || c->townKnows || (c->state == KillState::Known && c->blamedPlayer);
}
bool World::bodyFound(PersonId victim) const {
    const KillCase* c = caseOf(victim);
    return !c || c->state == KillState::Known || c->state == KillState::Unsolved;
}
int World::weaponFame(const std::string& form) const {
    auto it = weaponFame_.find(form);
    return it == weaponFame_.end() ? 0 : it->second;
}

// ---- timing ----------------------------------------------------------------------------------------

// Hours from an outfit's nearest ground to a hold (0 on its own ground, or with no ground at all).
std::int64_t World::hoursToReach(OutfitId id, const std::string& hold) {
    const Outfit* o = outfit(id);
    if (!o || hold.empty() || o->holds.empty() || has(o->holds, hold)) return 0;
    std::int64_t best = -1;
    for (const auto& h : o->holds) {
        const std::int64_t t = courierHours(h, hold);
        if (best < 0 || t < best) best = t;
    }
    return std::max<std::int64_t>(0, best);
}

// How long before his people miss him: a chief at once, a soldier after days; longer when he died far from home.
std::int64_t World::missDelay(const KillCase& c) {
    const Person* v = person(c.victim);
    const std::size_t tier = !v || v->tier == Tier::None || c.outfit == kNoOutfit ? 4 : std::min<std::size_t>(3, static_cast<std::size_t>(v->tier));
    std::int64_t h = rng_.range(W::kMissHours[tier][0], W::kMissHours[tier][1]);
    h += static_cast<std::int64_t>(static_cast<float>(hoursToReach(c.outfit, c.hold)) * W::kAwayShare);
    return h;
}

// ---- the kill ----------------------------------------------------------------------------------------

KillCase& World::openCase(Person& p, const Blame& truth, const std::string& hold, const KillSight& sight, bool nemesisKill, bool kinTold) {
    KillCase c;
    c.id = nextCase_++;
    c.victim = p.id;
    c.outfit = p.outfit;
    c.truth = truth;
    c.hold = hold.empty() ? p.lastSeenHold : hold;
    c.killed = now_;
    c.clues = sight.clues;
    c.nemesisKill = nemesisKill;
    c.kinTold = kinTold;
    cases_.push_back(std::move(c));
    const KillCaseId id = cases_.back().id;

    if (!sight.scanned) {  // the game didn't look: the world knows, as it always did
        settle(cases_.back(), true, kNoOutfit, 1.0f, {});
        return *caseById(id);
    }

    bool anyReport = false;
    for (const auto& w : sight.witnesses) {
        if (w.person == p.id) continue;
        KillCase& k = *caseById(id);
        if (!w.sawKill) {  // saw the player about, not the blow
            ++k.sightings;
            continue;
        }
        Witness wi{ w.person, w.gameRef, w.name, w.temper };
        if (Person* q = person(w.person)) {
            if (!q->active()) continue;
            wi.temper = q->temper;
            wi.name = q->displayName();
            if (w.sawFace) q->metPlayer = true;
            q->memories.push_back({ now_, std::format("saw {} killed", p.displayName()), 0.6f });
        }
        if (!w.sawFace) {
            k.facelessSeen = true;
            addUnique(k.disguise, w.wore);
            addUnique(k.disguiseKeywords, w.woreKeywords);
        }
        const bool comrade = k.outfit != kNoOutfit && w.outfit == k.outfit;
        std::int64_t due = 0;
        if (comrade) {
            due = now_ + W::kComradeHours;  // as soon as the fight is over, if he lives through it
        } else {
            // A bystander. Glad to see him dead? Then he saw nothing.
            if (w.outfit != kNoOutfit && k.outfit != kNoOutfit) {
                const War* war = warBetween(w.outfit, k.outfit);
                if ((war && war->running()) || relationValue(w.outfit, k.outfit) < W::kHatesVictimRelation) continue;
            }
            const WitnessReaction r = rollWitness(wi, Crime::Murder);
            if (r == WitnessReaction::Fear) {
                standing(k.hold).fear += 1;
                continue;
            }
            if (r == WitnessReaction::Quiet) continue;
            due = now_ + rng_.range(W::kBystanderHoursMin, W::kBystanderHoursMax) +
                  static_cast<std::int64_t>(static_cast<float>(hoursToReach(k.outfit, k.hold)) * W::kBystanderTravelShare);
        }
        PendingReport r{ wi, Crime::Murder, k.hold, k.hold, due, false };
        r.killCase = id;
        r.comrade = comrade;
        r.sawFace = w.sawFace;
        reports_.push_back(std::move(r));
        anyReport = true;
    }
    KillCase& k = *caseById(id);
    if (anyReport) {
        k.state = KillState::Reported;
    } else {
        k.state = KillState::Missing;
        k.searchAt = now_ + missDelay(k);
    }
    return k;
}

void World::witnessDied(std::uint32_t gameRef) {
    if (!gameRef) return;
    for (auto& r : reports_)
        if (!r.silenced && r.witness.person == kNoPerson && r.witness.gameRef == gameRef) r.silenced = true;
    for (auto& u : unnamed_) std::erase(u.witnessRefs, gameRef);
}

// ---- unnamed men ------------------------------------------------------------------------------------

void World::recordUnnamedKill(OutfitId oid, const std::string& hold, const KillSight& sight) {
    if (!sight.scanned) return recordUnnamedKill(oid, hold);  // no look at it: known at once, as before
    const Outfit* o = outfit(oid);
    if (!o || !o->alive || o->away()) return;
    UnnamedLoss u;
    u.outfit = oid;
    u.hold = hold;
    for (const auto& w : sight.witnesses) {
        if (!w.sawKill || !w.sawFace || w.outfit != oid) continue;  // only his comrades count for a nameless man
        if (w.person != kNoPerson) u.witnessPersons.push_back(w.person);
        else if (w.gameRef) u.witnessRefs.push_back(w.gameRef);
    }
    u.seen = !u.witnessPersons.empty() || !u.witnessRefs.empty();
    u.due = u.seen ? now_ + W::kComradeHours
                   : now_ + rng_.range(W::kMissHours[3][0], W::kMissHours[3][1]) +
                         static_cast<std::int64_t>(static_cast<float>(hoursToReach(oid, hold)) * W::kAwayShare);
    unnamed_.push_back(std::move(u));
}

void World::unnamedHourly() {
    if (unnamed_.empty()) return;
    std::vector<UnnamedLoss> due;
    std::erase_if(unnamed_, [&](UnnamedLoss& u) {
        if (now_ < u.due) return false;
        due.push_back(std::move(u));
        return true;
    });
    for (const auto& u : due) {
        Outfit* o = outfit(u.outfit);
        if (!o) continue;
        const bool told = u.seen && (!u.witnessRefs.empty() || std::ranges::any_of(u.witnessPersons, [&](PersonId id) {
                                         const Person* q = person(id);
                                         return q && q->active();
                                     }));
        if (told) {
            recordUnnamedKill(u.outfit, u.hold);  // heat, a man fewer, the wipe-out count
        } else {
            const float keep = o->playerHeat;   // missed, not blamed: the loss counts, the heat doesn't
            recordUnnamedKill(u.outfit, u.hold);
            o->playerHeat = keep;
        }
    }
}

void World::countLoss(const KillCase& c) {
    if (!c.truth.player) return;  // the wipe-out rules count the player's own kills
    if (Outfit* o = outfit(c.outfit)) playerLoss(*o, 1);
}

// A witness reached the dead man's people (or, for outlaws, only the town: nobody walks into a bandit camp to tell).
void World::killReported(const PendingReport& r) {
    KillCase* c = caseById(r.killCase);
    Person* v = c ? person(c->victim) : nullptr;
    if (!c || !v || settled(*c)) return;
    const Outfit* o = outfit(c->outfit);
    const bool toTown = !r.comrade && o && (outlaw(o->id) || rules::outlaw(o->kind));
    if (toTown) {
        if (r.sawFace && !c->townKnows && c->truth.follower == kNoFollower) {
            playerKilled(*v, c->hold, 1.0f);
            c->townKnows = true;
            log(EventKind::PlayerDeed, std::format("{} told {} that you killed {}.", r.witness.name.empty() ? std::string("A witness") : r.witness.name, c->hold, v->displayName()),
                { v->id }, c->outfit, kNoOutfit, c->hold, true);
        }
        return;
    }
    if (r.sawFace) {
        settle(*c, true, kNoOutfit, r.comrade ? 1.0f : W::kWitnessConfidence,
               r.comrade ? std::string("his comrades saw it") : std::format("{} saw it and told them", r.witness.name.empty() ? std::string("a witness") : r.witness.name));
        return;
    }
    // A figure, not a face: they know he is dead and where. They go and read the scene.
    c->facelessSeen = true;
    investigate(*c);
}

// What the plugin saw happen to a body before anyone came for it.
void World::corpseLooted(PersonId victim, bool ammo) {
    for (auto& c : cases_)
        if (c.victim == victim && !settled(c)) c.marks |= KLooted | (ammo ? KAmmoTaken : 0u);
}
void World::corpsePlanted(PersonId victim, const std::string& form, const std::vector<std::string>& keywords) {
    for (auto& c : cases_)
        if (c.victim == victim && !settled(c)) {
            addUnique(c.planted, { form });
            addUnique(c.plantedKeywords, keywords);
        }
}
void World::corpseMoved(PersonId victim) {
    for (auto& c : cases_)
        if (c.victim == victim && !settled(c)) c.marks |= KHidden;
}
void World::corpseGone(PersonId victim) {
    for (auto& c : cases_)
        if (c.victim == victim && !settled(c)) c.marks |= KGone;
}
void World::playerSeenIn(const std::string& hold) {
    if (!hold.empty()) playerSeen_[hold] = now_;
}

// ---- hourly: reports that came to nothing, men missed, search parties --------------------------------

void World::casesHourly() {
    unnamedHourly();
    for (std::size_t i = 0; i < cases_.size(); ++i) {
        KillCase& c = cases_[i];
        switch (c.state) {
        case KillState::Reported: {
            const bool waiting = std::ranges::any_of(reports_, [&](const PendingReport& r) { return r.killCase == c.id && !r.silenced; });
            if (!waiting) {  // every witness was silenced, died, or only told the town
                c.state = KillState::Missing;
                c.searchAt = std::max(now_, c.killed + missDelay(c));
            }
            break;
        }
        case KillState::Missing:
            if (now_ >= c.searchAt) sendSearch(cases_[i]);
            break;
        case KillState::Searching:
            if (now_ >= c.foundAt + (c.inGame ? W::kInGameGrace : 0)) searchStep(cases_[i]);
            break;
        default: break;
        }
    }
    std::erase_if(cases_, [&](const KillCase& c) { return settled(c) && now_ - c.resolved > W::kForgetDays * kHoursPerDay; });
}

void World::sendSearch(KillCase& c) {
    Person* v = person(c.victim);
    Outfit* o = outfit(c.outfit);
    if (!v) return;
    auto lose = [&](bool quiet) {
        c.state = KillState::Lost;
        c.resolved = now_;
        if (!quiet && !c.kinTold) kinHearOfDeath(*v, false);
        countLoss(c);
        for (const auto& h : killHooks_) h(c);
    };
    std::int64_t travel = 0;
    c.searchers.clear();
    if (o) {
        if (!o->alive || o->power() || o->kind == OutfitKind::Brood) return lose(true);  // dragons don't look for their dead
        if (o->away()) {
            c.searchAt = now_ + W::kAwayRetryHours;
            return;
        }
        std::vector<PersonId> bonded, rest;
        for (PersonId id : roster(o->id)) {
            const Person& q = people_.at(id);
            if (id == o->leader || untouchable(q) || q.crippled) continue;
            (v->kinOf(id) || v->friendOf(id) ? bonded : rest).push_back(id);
        }
        int n = rng_.range(W::kPartyMin, W::kPartyMax);
        for (PersonId id : bonded)
            if (n > 0) c.searchers.push_back(id), --n;
        while (n-- > 0 && !rest.empty()) {
            const auto at = static_cast<std::size_t>(rng_.range(0, static_cast<int>(rest.size()) - 1));
            c.searchers.push_back(rest[at]);
            rest.erase(rest.begin() + static_cast<std::ptrdiff_t>(at));
        }
        if (c.searchers.empty()) return lose(true);  // nobody left to look
        const std::int64_t far = hoursToReach(o->id, c.hold);
        travel = far == 0 ? rng_.range(W::kNearTravelMin, W::kNearTravelMax) : static_cast<std::int64_t>(static_cast<float>(far) * W::kTravelShare);
    } else {
        for (const auto& b : v->bonds)
            if (const Person* q = person(b.other); q && q->active() && b.kind != BondKind::Rival && c.searchers.size() < 2) c.searchers.push_back(q->id);
        travel = rng_.range(W::kNearTravelMin, W::kNearTravelMax);
    }
    c.foundAt = now_ + travel + rng_.range(W::kSearchHoursMin, W::kSearchHoursMax);
    c.state = KillState::Searching;
    // Others of theirs lost in the same place (a camp cleared, a patrol gone): one party looks for them all.
    std::vector<KillCase*> group{ &c };
    if (o)
        for (auto& other : cases_)
            if (&other != &c && other.state == KillState::Missing && other.outfit == c.outfit && other.hold == c.hold &&
                other.searchAt <= now_ + W::kGroupHours) {
                other.state = KillState::Searching;
                other.searchers = c.searchers;
                other.foundAt = c.foundAt;
                group.push_back(&other);
            }
    for (KillCase* g : group)
        if (const Person* gv = person(g->victim))
            for (const auto& b : gv->bonds)
                if (Person* q = person(b.other); q && q->active() && b.kind != BondKind::Rival) {
                    q->memories.push_back({ now_, std::format("{} went missing", gv->displayName()), 0.8f });
                    q->stress = std::min(1.0f, q->stress + 0.08f);
                }
    const std::string where = c.hold.empty() ? std::string("the wilds") : c.hold;
    if (o && group.size() > 1)
        log(EventKind::History,
            std::format("{} and {} others of {} have not come back. {} men are sent to look for them in {}.", v->displayName(), group.size() - 1, o->name,
                        c.searchers.size(), where),
            c.searchers, o->id, kNoOutfit, c.hold, true);
    else if (o)
        log(EventKind::History,
            std::format("{} of {} has not come back. {} men are sent to look for {} in {}.", v->displayName(), o->name, c.searchers.size(), him(*v), where),
            c.searchers, o->id, kNoOutfit, c.hold, true);
    else
        log(EventKind::History, std::format("{} has not come home. {} kin go looking for {} in {}.", v->displayName(), v->female ? "Her" : "His", him(*v), where),
            c.searchers, kNoOutfit, kNoOutfit, c.hold, true);
}

void World::searchStep(KillCase& c) {
    Person* v = person(c.victim);
    if (!v) return;
    if (!(c.marks & KGone) && !(c.marks & KEaten) && !c.clues.inTown && !c.clues.interior) {
        const float days = static_cast<float>(now_ - c.killed) / kHoursPerDay;
        if (rng_.chance(1.0f - std::pow(1.0f - W::kEatenPerDay, days))) c.marks |= KEaten;
    }
    float find = c.outfit == kNoOutfit ? W::kFindKin : c.clues.inTown ? W::kFindTown : c.clues.interior ? W::kFindInterior : W::kFind;
    if (c.marks & KHidden) find *= W::kFindHidden;
    if (c.marks & KGone) find = 0;
    if (rng_.chance(find)) {
        investigate(c);
        return;
    }
    if (++c.tries < W::kMaxTries) {
        c.foundAt = now_ + rng_.range(W::kRetryHoursMin, W::kRetryHoursMax);
        return;
    }
    // Never found.
    c.state = KillState::Lost;
    c.resolved = now_;
    for (const auto& b : v->bonds)
        if (Person* q = person(b.other); q && q->active() && b.kind != BondKind::Rival) {
            q->memories.push_back({ now_, std::format("{} never came home", v->displayName()), 1.2f });
            q->stress = std::min(1.0f, q->stress + 0.15f);
        }
    const Outfit* o = outfit(c.outfit);
    std::string text = std::format("They gave up looking for {}{}. {} is missing still.", v->displayName(), o ? std::format(" of {}", o->name) : "", v->female ? "She" : "He");
    // ...and some blame whoever they hate nearby, on nothing at all.
    if (o && rng_.chance(W::kLostBlame)) {
        const Outfit* suspect = nullptr;
        float worst = W::kHostileFrom;
        for (const auto& other : outfits_) {
            if (other.id == o->id || !other.present() || !has(other.holds, c.hold)) continue;
            const float rel = relationValue(o->id, other.id);
            if (rel < worst) worst = rel, suspect = &other;
        }
        if (suspect) {
            Relation& r = relation(o->id, suspect->id);
            r.value -= W::kBlameRelation * 0.5f;
            r.grievance += W::kBlameGrievance * 0.5f;
            c.blamedOutfit = suspect->id;
            text += std::format(" {} say {} took {}.", o->name, suspect->name, him(*v));
        }
    }
    log(EventKind::History, text, { v->id }, c.outfit, c.blamedOutfit, c.hold, true);
    countLoss(c);
    for (const auto& h : killHooks_) h(c);
}

// ---- the game's search party ----------------------------------------------------------------------

std::vector<SearchView> World::searchParties(const std::string& hold) const {
    std::vector<SearchView> out;
    for (const auto& c : cases_) {
        if (c.state != KillState::Searching || (c.marks & KGone) || (!hold.empty() && c.hold != hold)) continue;
        const Person* v = person(c.victim);
        if (!v || !v->gameRef) continue;
        SearchView s;
        s.caseId = c.id;
        s.victim = c.victim;
        s.bodyRef = v->gameRef;
        const Outfit* o = outfit(c.outfit);
        s.outfitKey = o ? o->key : std::string{};
        s.victimName = v->displayName();
        s.hold = c.hold;
        s.foundAt = c.foundAt;
        for (PersonId id : c.searchers)
            if (const Person* q = person(id); q && q->active()) s.men.push_back(id);
        out.push_back(std::move(s));
    }
    return out;
}

void World::searchInGame(KillCaseId id) {
    if (KillCase* c = caseById(id); c && c->state == KillState::Searching) c->inGame = true;
}

std::string World::searchArrived(KillCaseId id, bool playerAtBody) {
    KillCase* c = caseById(id);
    if (!c || c->state != KillState::Searching) return {};
    if (playerAtBody) c->marks |= KPlayerSeenThere;
    if (c->marks & KGone) {
        c->tries = W::kMaxTries;
        c->foundAt = now_;
        searchStep(*c);  // nothing to find: missing for good
    } else {
        investigate(*c);
    }
    const Person* v = person(c->victim);
    const Outfit* o = outfit(c->outfit);
    const std::string them = o ? o->name : std::string("His kin");
    const std::string name = v ? v->displayName() : std::string("their man");
    if (c->state == KillState::Lost) return std::format("{} found nothing of {}.", them, name);
    if (c->blamedPlayer) return std::format("{} found {}. They blame you ({}).", them, name, c->how);
    if (const Outfit* b = outfit(c->blamedOutfit)) return std::format("{} found {}. They blame {} ({}).", them, name, b->name, c->how);
    return std::format("{} found {}, and cannot tell who did it.", them, name);
}

// ---- the investigation ----------------------------------------------------------------------------

void World::investigate(KillCase& c) {
    Person* v = person(c.victim);
    if (!v) return;
    const Outfit* o = outfit(c.outfit);
    const bool eaten = (c.marks & KEaten) != 0;

    // The investigators: the sharpest of the search party (spies read a scene best).
    float wits = 0;
    bool anyone = false;
    for (PersonId id : c.searchers)
        if (const Person* q = person(id)) wits = anyone ? std::max(wits, q->traits.wits) : q->traits.wits, anyone = true;
    const bool covert = o && o->kind == OutfitKind::Covert;
    const float sharp = std::max(0.2f, 1.0f + wits * W::kWitsScale + (covert ? W::kCovert : 0.0f));

    std::vector<CaseClue> found;
    float wp = W::kPlayerBase, wu = W::kUnknown + (eaten ? W::kUnknownEaten : 0.0f);
    std::map<OutfitId, float> wo, frame;
    std::map<OutfitId, std::string> frameText;
    auto toPlayer = [&](float w, std::string text, bool clue = true) {
        if (clue) w *= sharp;
        if (w <= 0) return;
        wp += w;
        found.push_back({ std::move(text), kNoOutfit, true, w });
    };
    auto toOutfit = [&](OutfitId id, float w, std::string text, bool clue = true) {
        if (clue) w *= sharp;
        if (w <= 0 || id == c.outfit) return;
        wo[id] += w;
        found.push_back({ std::move(text), id, false, w });
    };

    // Did they hear of the player? (He is a name to them, or to the town.)
    auto pl = player_.places.find(c.hold);
    const bool heard = (o && o->playerHeat >= W::kStyleKnownHeat) || (pl != player_.places.end() && !pl->second.empty());

    // The wound, from the X-ray log: was it an arrow, a spell?
    bool ranged = c.clues.ranged, magic = c.clues.spell && !c.clues.shout;
    std::string wound;
    for (auto it = xray_.entries.rbegin(); it != xray_.entries.rend(); ++it) {
        if (it->person != c.victim) continue;
        ranged |= xray::piercing(it->weapon);
        magic |= xray::attackKind(it->weapon) == xray::AttackKind::Magic;
        wound = it->desc.wound;
        break;
    }

    // ---- clues on and around the body (data/witness.json) ----
    std::vector<std::string> weaponForms{ c.clues.weaponForm };
    if (!(c.marks & KAmmoTaken)) weaponForms.push_back(c.clues.ammoForm);
    const float weaponRead = (eaten ? W::kEatenWeapon : 1.0f) * ((c.marks & KAmmoTaken) && ranged ? W::kAmmoTakenWeapon : 1.0f);
    for (const auto& s : data_.witness.signatures) {
        auto matchItems = [&](const std::vector<std::string>& forms, const std::vector<std::string>& kws) {
            for (const auto& f : s.forms)
                if (has(forms, f)) return true;
            return !s.keyword.empty() && has(kws, s.keyword);
        };
        float best = 0;
        if (s.onWeapon) {
            bool m = !s.clue.empty() ? (s.clue == "shout" && c.clues.shout) || (s.clue == "spell" && c.clues.spell) || (s.clue == "werewolf" && c.clues.werewolf) ||
                                           (s.clue == "vampirelord" && c.clues.vampireLord) || (s.clue == "unarmed" && c.clues.unarmed)
                                     : matchItems(weaponForms, c.clues.keywords);
            if (m) best = std::max(best, s.clue == "shout" ? 1.0f : weaponRead);  // a shout leaves its mark on everything
        }
        if (s.onArmour && c.facelessSeen && s.clue.empty() && matchItems(c.disguise, c.disguiseKeywords)) best = std::max(best, 1.0f);
        if (s.onPlanted && s.clue.empty() && matchItems(c.planted, c.plantedKeywords)) best = std::max(best, 1.0f);
        if (best <= 0) continue;
        if (s.player) {
            toPlayer(s.weight * best, s.text);
            continue;
        }
        const Outfit* so = outfitByKey(s.outfit);
        if (!so || !so->present() || so->id == c.outfit) continue;
        const float w = s.weight * best * (has(so->holds, c.hold) ? 1.0f : W::kNoGroundFrame);
        toOutfit(so->id, w, s.text);
        frame[so->id] += w * sharp;
        if (!frameText.contains(so->id)) frameText[so->id] = s.text;
    }

    // A weapon the player is known to carry.
    const bool common = std::ranges::any_of(c.clues.keywords, [&](const std::string& k) { return has(data_.witness.common, k); });
    if (heard && !common && !c.clues.weaponForm.empty() && !eaten)
        if (const int fame = weaponFame(c.clues.weaponForm); fame > 0)
            toPlayer(std::min(W::kFameCap, static_cast<float>(fame)) * W::kFameStep,
                     std::format("{}, the weapon the stranger is known to carry", c.clues.weaponName.empty() ? std::string("the same weapon") : c.clues.weaponName));

    // How the player is known to fight.
    if (heard && (ranged || magic)) {
        int n = 0, bows = 0, spells = 0;
        for (auto it = xray_.entries.rbegin(); it != xray_.entries.rend() && n < 60; ++it) {
            if (!it->byPlayer || it->animal) continue;
            ++n;
            bows += xray::piercing(it->weapon);
            spells += xray::attackKind(it->weapon) == xray::AttackKind::Magic;
        }
        if (n > 0 && ranged) toPlayer(W::kStyle * static_cast<float>(bows) / n, "an arrow, and the stranger is known for his bow");
        if (n > 0 && magic) toPlayer(W::kStyle * static_cast<float>(spells) / n, "burned by magic, and the stranger is known to cast");
    }

    // ---- what they already knew ----
    if (v->nemesis || v->grudge >= W::kFeudGrudge) toPlayer(W::kFeudNemesis, std::format("{} had sworn to kill the stranger", v->displayName()), false);
    if (o && o->playerHeat >= 60) toPlayer(W::kHeatHigh, "they are at war with the stranger already", false);
    else if (o && o->playerHeat >= 30) toPlayer(W::kHeatSome, "they have a quarrel with the stranger", false);
    if (c.sightings > 0) toPlayer(W::kSighting * static_cast<float>(std::min(c.sightings, W::kSightingCap)), "the stranger was seen near there", false);
    if (auto it = playerSeen_.find(c.hold); it != playerSeen_.end() && std::abs(it->second - c.killed) <= W::kTownWindow)
        toPlayer(W::kTownVisit, std::format("the stranger was in {} then", c.hold), false);
    if (c.marks & KPlayerSeenThere) toPlayer(W::kSeenAtBody, "they found the stranger standing over him", false);
    if (c.facelessSeen) toPlayer(W::kFaceless, "a hooded stranger was seen", false);

    // ---- other outfits: bad blood, ground, a robbed body ----
    for (const auto& other : outfits_) {
        if (!o || other.id == c.outfit || !other.present() || other.kind == OutfitKind::Brood) continue;
        float w = 0;
        std::string why;
        if (const War* war = warBetween(o->id, other.id); war && war->running()) w += W::kWar, why = std::format("{} are at war with them", other.name);
        const float rel = relationValue(o->id, other.id);
        if (rel < W::kHostileFrom) {
            w += (-rel + W::kHostileFrom) / W::kHostileDiv;
            if (why.empty()) why = std::format("there is bad blood with {}", other.name);
        }
        if (auto it = relations_.find({ std::min(o->id, other.id), std::max(o->id, other.id) }); it != relations_.end()) w += it->second.grievance / W::kGrievanceDiv;
        const bool ground = has(other.holds, c.hold);
        if ((c.marks & KLooted) && rules::outlaw(other.kind) && ground) {
            w += W::kLootedOutlaws;
            if (why.empty()) why = std::format("his purse was gone, and {} rob travellers there", other.name);
        }
        if (w > 0 && ground) w += W::kGround;
        if (magic && other.kind != OutfitKind::Cult && other.kind != OutfitKind::Covert && other.kind != OutfitKind::Order) w *= W::kMagicNonMage;
        if (w > 0) toOutfit(other.id, w, why.empty() ? std::format("old grievances with {}", other.name) : why, false);
    }

    // ---- a frame that falls apart: a signature names an outfit with no ground here and no quarrel ----
    for (auto& [id, f] : frame) {
        const Outfit* fo = outfit(id);
        if (!fo || !o || has(fo->holds, c.hold)) continue;
        const War* war = warBetween(o->id, id);
        if ((war && war->running()) || relationValue(o->id, id) < -20) continue;
        if ((wits < W::kSeeThroughWits && !covert) || !rng_.chance(W::kSeeThrough)) continue;
        wo[id] = std::max(0.0f, wo[id] - f);
        toPlayer(f * W::kSeeThroughToPlayer, std::format("{} was too plain to be true: someone wants {} blamed", frameText[id], fo->name), false);
    }

    // ---- the verdict ----
    std::vector<std::pair<OutfitId, float>> suspects;
    float others = 0;
    for (auto [id, w] : wo)
        if (w >= W::kMinSuspect) suspects.push_back({ id, w }), others += w;
    std::ranges::sort(found, [](const CaseClue& a, const CaseClue& b) { return a.weight > b.weight; });
    c.found = found;
    if (!wound.empty() && !eaten) c.found.push_back({ wound, kNoOutfit, false, 0 });

    const float total = wp + others + wu;
    float roll = rng_.range(0.0f, total);
    auto topFor = [&](bool player, OutfitId id) {
        for (const auto& k : found)
            if (k.player == player && (player || k.outfit == id)) return k.text;
        return std::string{};
    };
    if ((roll -= wp) < 0) {
        const float conf = std::clamp(wp / (wp + others + 0.5f * wu), W::kConfidenceMin, 1.0f);
        std::string how = topFor(true, kNoOutfit);
        settle(c, true, kNoOutfit, conf, how.empty() ? std::string("the signs pointed at the stranger") : how);
        return;
    }
    for (auto [id, w] : suspects)
        if ((roll -= w) < 0) {
            settle(c, false, id, std::clamp(w / (wp + others + 0.5f * wu), W::kConfidenceMin, 1.0f), topFor(false, id));
            return;
        }
    settle(c, false, kNoOutfit, 0, eaten ? "the beasts left too little to tell" : "nothing on him said who");
}

// ---- the verdict lands ------------------------------------------------------------------------------

void World::settle(KillCase& c, bool player, OutfitId other, float confidence, std::string how) {
    c.resolved = now_;
    c.how = std::move(how);
    c.confidence = confidence;
    Person* v = person(c.victim);
    const Outfit* o = outfit(c.outfit);
    const std::string them = o ? o->name : v ? std::format("The kin of {}", v->displayName()) : std::string("His kin");
    const std::string name = v ? v->displayName() : std::string("their man");
    if (player) {
        c.state = KillState::Known;
        c.blamedPlayer = true;
        applyKnown(c);
        if (!c.how.empty() && v) {
            const std::string who = c.truth.follower != kNoFollower && !c.truth.player
                                        ? (followerById(c.truth.follower) ? followerById(c.truth.follower)->displayName() : std::string("your follower"))
                                        : std::string("you");
            log(EventKind::Grudge, std::format("{} know {} killed {} ({}){}.", them, who, name, c.how, confidence < 0.6f ? " - or think they do" : ""), { v->id },
                c.outfit, kNoOutfit, c.hold, true);
        }
        // A kill this sure makes the weapon known.
        const bool common = std::ranges::any_of(c.clues.keywords, [&](const std::string& k) { return has(data_.witness.common, k); });
        if (confidence >= W::kFameConfidence && c.truth.player && !c.clues.weaponForm.empty() && !common) ++weaponFame_[c.clues.weaponForm];
    } else if (Outfit* blamed = outfit(other)) {
        c.state = KillState::Known;
        c.blamedOutfit = other;
        if (v && !c.kinTold) kinHearOfDeath(*v, false);
        if (o) {
            Relation& r = relation(o->id, blamed->id);
            r.value -= W::kBlameRelation * (0.5f + confidence);
            r.grievance += W::kBlameGrievance * (0.5f + confidence);
            const War* war = warBetween(o->id, blamed->id);
            if (r.value < W::kBlameWarBelow && !(war && war->running()) && rng_.chance(W::kBlameWarChance)) {
                log(EventKind::Feud, std::format("{} will not let the death of {} go unanswered.", o->name, name), { c.victim }, o->id, blamed->id, c.hold, true);
                startWar(o->id, blamed->id, c.hold);
            }
        }
        if (v)
            log(EventKind::Feud, std::format("{} put the death of {} down to {} ({}).", them, name, blamed->name, c.how.empty() ? "bad blood" : c.how), { v->id },
                c.outfit, blamed->id, c.hold, true);
    } else {
        c.state = KillState::Unsolved;
        if (v) {
            if (!c.kinTold) kinHearOfDeath(*v, false);
            log(EventKind::Funeral, std::format("{} found {} dead, and cannot say who did it ({}).", them, name, c.how.empty() ? "no sign" : c.how), { v->id }, c.outfit,
                kNoOutfit, c.hold, true);
        }
    }
    countLoss(c);  // they know he is gone, whoever they blame
    for (const auto& h : killHooks_) h(c);
}

// Everything that waited on "they know it was the player" (or his follower), scaled by how sure they are.
void World::applyKnown(KillCase& c) {
    if (c.applied) return;
    c.applied = true;
    Person* v = person(c.victim);
    if (!v) return;
    if (c.truth.follower == kNoFollower) {
        if (!c.townKnows) playerKilled(*v, c.hold, c.confidence);  // world_reputation.cpp
        if (Outfit* o = outfit(c.outfit)) {
            // A turncoat who attacked the player while his comrades helped him: they hardly hold it against him.
            const bool traitor = v->turnedOn && c.killed - v->turnedOn <= rules::kTurncoatWindowHours;
            const float heatBefore = o->playerHeat;
            o->playerHeat = std::min(100.0f, o->playerHeat + rules::killHeat(v->tier) * (traitor ? rules::kTurncoatHeatShare : 1.0f) * c.confidence);
            alliesHearOfPlayer(o->id, o->playerHeat - heatBefore);  // world_alliances.cpp
            notePlayerHit(o->id);
            if (v->tier == Tier::Leader) alliesMournLeader(*v, *o);  // allies may swear an avenger
        }
        if (!c.kinTold) kinHearOfDeath(*v, true, c.confidence);
        if (c.confidence >= 0.5f) mindsLearn(v->gameRef, 0, v->displayName(), v->townlife.town.empty() ? c.hold : v->townlife.town, {});  // world_minds.cpp
    } else {
        followerKillKnown(*v, c.truth, c.hold, c.nemesisKill, c.confidence);  // world_followers.cpp
    }
    c.townKnows = true;
}

// ---- save --------------------------------------------------------------------------------------

void World::witnessToJson(nlohmann::json& root) const {
    using nlohmann::json;
    if (cases_.empty() && weaponFame_.empty() && playerSeen_.empty() && unnamed_.empty() && nextCase_ == 1) return;  // older saves have none
    json cs = json::array();
    for (const auto& c : cases_) {
        const auto& k = c.clues;
        const int flags = (k.shout ? 1 : 0) | (k.spell ? 2 : 0) | (k.ranged ? 4 : 0) | (k.unarmed ? 8 : 0) | (k.werewolf ? 16 : 0) | (k.vampireLord ? 32 : 0) |
                          (k.inTown ? 64 : 0) | (k.interior ? 128 : 0);
        json found = json::array();
        for (const auto& f : c.found) found.push_back({ f.text, f.outfit, f.player, f.weight });
        cs.push_back({ { "id", c.id }, { "v", c.victim }, { "o", c.outfit }, { "tp", c.truth.player }, { "tf", c.truth.follower }, { "h", c.hold },
                       { "k", c.killed }, { "st", static_cast<int>(c.state) }, { "m", c.marks },
                       { "cl", { k.weaponForm, k.ammoForm, k.keywords, k.weaponName, flags } }, { "pl", c.planted }, { "plk", c.plantedKeywords },
                       { "dg", c.disguise }, { "dgk", c.disguiseKeywords }, { "si", c.sightings }, { "fs", c.facelessSeen }, { "sa", c.searchAt },
                       { "fa", c.foundAt }, { "tr", c.tries }, { "se", c.searchers }, { "ig", c.inGame }, { "r", c.resolved }, { "bp", c.blamedPlayer },
                       { "bo", c.blamedOutfit }, { "c", c.confidence }, { "how", c.how }, { "fd", found }, { "ap", c.applied }, { "tk", c.townKnows },
                       { "nk", c.nemesisKill } });
        if (c.kinTold) cs.back()["kt"] = true;
    }
    json un = json::array();
    for (const auto& u : unnamed_) un.push_back({ u.outfit, u.hold, u.due, u.seen, u.witnessPersons, u.witnessRefs });
    root["witness"] = { { "next", nextCase_ }, { "cases", cs }, { "fame", weaponFame_ }, { "seen", playerSeen_ }, { "unnamed", un } };
}

void World::witnessFromJson(const nlohmann::json& root, const std::vector<OutfitId>& remap) {
    auto wj = root.find("witness");
    if (wj == root.end()) return;
    auto map = [&](OutfitId old) { return old < remap.size() ? remap[old] : kNoOutfit; };
    nextCase_ = wj->value("next", KillCaseId{ 1 });
    weaponFame_ = wj->value("fame", std::map<std::string, int>{});
    playerSeen_ = wj->value("seen", std::map<std::string, std::int64_t>{});
    for (const auto& u : wj->value("unnamed", nlohmann::json::array())) {
        UnnamedLoss l;
        l.outfit = map(u[0].get<OutfitId>());
        l.hold = u[1];
        l.due = u[2];
        l.seen = u[3];
        l.witnessPersons = u[4].get<std::vector<PersonId>>();
        l.witnessRefs = u[5].get<std::vector<std::uint32_t>>();
        if (l.outfit != kNoOutfit) unnamed_.push_back(std::move(l));
    }
    for (const auto& j : wj->value("cases", nlohmann::json::array())) {
        KillCase c;
        c.id = j.at("id");
        c.victim = j.at("v");
        c.outfit = map(j.value("o", kNoOutfit));
        c.truth.player = j.value("tp", true);
        c.truth.follower = j.value("tf", kNoFollower);
        c.hold = j.value("h", "");
        c.killed = j.value("k", std::int64_t{ 0 });
        c.state = static_cast<KillState>(j.value("st", 0));
        c.marks = j.value("m", 0u);
        if (auto cl = j.find("cl"); cl != j.end() && cl->size() == 5) {
            c.clues.weaponForm = (*cl)[0];
            c.clues.ammoForm = (*cl)[1];
            c.clues.keywords = (*cl)[2].get<std::vector<std::string>>();
            c.clues.weaponName = (*cl)[3];
            const int f = (*cl)[4];
            c.clues.shout = f & 1, c.clues.spell = f & 2, c.clues.ranged = f & 4, c.clues.unarmed = f & 8;
            c.clues.werewolf = f & 16, c.clues.vampireLord = f & 32, c.clues.inTown = f & 64, c.clues.interior = f & 128;
        }
        c.planted = j.value("pl", std::vector<std::string>{});
        c.plantedKeywords = j.value("plk", std::vector<std::string>{});
        c.disguise = j.value("dg", std::vector<std::string>{});
        c.disguiseKeywords = j.value("dgk", std::vector<std::string>{});
        c.sightings = j.value("si", 0);
        c.facelessSeen = j.value("fs", false);
        c.searchAt = j.value("sa", std::int64_t{ 0 });
        c.foundAt = j.value("fa", std::int64_t{ 0 });
        c.tries = j.value("tr", 0);
        c.searchers = j.value("se", std::vector<PersonId>{});
        c.inGame = j.value("ig", false);
        c.resolved = j.value("r", std::int64_t{ 0 });
        c.blamedPlayer = j.value("bp", false);
        c.blamedOutfit = map(j.value("bo", kNoOutfit));
        c.confidence = j.value("c", 0.0f);
        c.how = j.value("how", "");
        for (const auto& f : j.value("fd", nlohmann::json::array())) c.found.push_back({ f[0], map(f[1].get<OutfitId>()), f[2], f[3] });
        c.applied = j.value("ap", false);
        c.townKnows = j.value("tk", false);
        c.nemesisKill = j.value("nk", false);
        c.kinTold = j.value("kt", false);
        cases_.push_back(std::move(c));
    }
}

}  // namespace gb
