// Favours and debts: the player, people and outfits owe each other. A rescue earns favour (a life saved, a debt); a debt
// is paid back in kind when the moment comes (a room at the inn, a warning, a sword in an ambush, a word with the guards,
// a purse, a hand pulling you out of a lost fight). The player's own debts run on the creditor's patience. Every number
// is in rules.h (the favours section).
#include "gb/world.h"

#include "gb/calendar.h"
#include "rules.h"

#include <algorithm>
#include <cmath>
#include <format>
#include <nlohmann/json.hpp>

namespace gb {
namespace {

using json = nlohmann::json;

const char* he(const Person& p) { return p.female ? "she" : "he"; }
const char* He(const Person& p) { return p.female ? "She" : "He"; }
const char* his(const Person& p) { return p.female ? "her" : "his"; }

bool holds(const Outfit& o, std::string_view hold) { return !hold.empty() && std::ranges::find(o.holds, hold) != o.holds.end(); }

}  // namespace

std::string_view toString(FavourKind k) {
    static constexpr std::string_view n[]{ "Life", "Rescue", "Bail", "Gift", "Healing", "Service" };
    return k < FavourKind::Count ? n[static_cast<int>(k)] : "?";
}
std::string_view toString(Repayment r) {
    static constexpr std::string_view n[]{ "Hospitality", "Information", "Muscle", "Influence", "Coin", "Life" };
    return r < Repayment::Count ? n[static_cast<int>(r)] : "?";
}

std::string World::partyName(Party p) const {
    switch (p.kind) {
    case PartyKind::Player: return "you";
    case PartyKind::Person: {
        const Person* q = person(p.id);
        return q ? q->displayName() : "someone";
    }
    case PartyKind::Outfit: {
        const Outfit* o = outfit(p.id);
        return o ? o->name : "someone";
    }
    default: return "a companion";
    }
}

LedgerEntry& World::owe(Party debtor, Party creditor, FavourKind kind, float favour, std::string origin, bool resented) {
    for (auto& e : ledger_) {
        if (e.debtor == debtor && e.creditor == creditor && e.kind == kind) {
            e.favour = std::min(200.0f, e.favour + favour);
            e.origin = std::move(origin);
            e.resented |= resented;
            return e;
        }
    }
    LedgerEntry e;
    e.id = nextEntry_++;
    e.debtor = debtor;
    e.creditor = creditor;
    e.kind = kind;
    e.favour = std::min(200.0f, favour);
    e.origin = std::move(origin);
    e.made = now_;
    e.resented = resented;
    ledger_.push_back(std::move(e));
    return ledger_.back();
}

float World::owed(Party debtor, Party creditor) const {
    float sum = 0;
    for (const auto& e : ledger_)
        if (e.debtor == debtor && e.creditor == creditor) sum += e.favour;
    return sum;
}

float World::standing(OutfitId o, Party creditor) const {
    float sum = owed(Party::outfit(o), creditor);
    for (PersonId m : roster(o)) sum += owed(Party::person(m), creditor);
    return sum;
}

// ---- rescues ----------------------------------------------------------------------------------------------------

void World::recordRescue(Party rescuer, Party rescued, std::optional<Party> attacker, bool lifeSaved, const std::string& hold, bool witnessed) {
    using namespace rules;
    if (rescuer == rescued) return;
    Person* rp = rescued.kind == PartyKind::Person ? person(rescued.id) : nullptr;
    Person* sp = rescuer.kind == PartyKind::Person ? person(rescuer.id) : nullptr;
    if ((rescued.kind == PartyKind::Person && (!rp || !rp->alive)) || (rescuer.kind == PartyKind::Person && (!sp || !sp->alive))) return;
    const std::string from = attacker ? partyName(*attacker) : std::string("an attacker");
    const std::string where = hold.empty() ? std::string{} : " in " + hold;
    float worth = lifeSaved ? kLifeFavour : kRescueFavour;
    if (rp) worth *= kGratitude[ti(rp->temper)];
    const float full = worth;
    std::string said;

    // A debtor saving his creditor pays his debt instead of making a new one.
    for (auto& e : ledger_) {
        if (worth <= 0 || e.debtor != rescuer || e.creditor != rescued || e.favour <= 0) continue;
        const float pay = std::min(e.favour, worth);
        worth -= pay;
        std::string text = std::format("{} saved {} from {}{}, paying back what {} owed.", partyName(rescuer), partyName(rescued), from, where,
                                       rescuer.isPlayer() ? "you" : (sp && sp->female ? "she" : "he"));
        if (e.resented) {  // a resented debt clears in one go: a life for a life, nothing left over either way
            e.favour = pay;
            worth = 0;
        }
        spend(e, pay, text);
        said = text;
    }
    // The player helping his creditor's crew pays a share of what he owes the creditor (not coin: loans want coin).
    if (rescuer.isPlayer() && rp && rp->outfit != kNoOutfit) {
        for (auto& e : ledger_) {
            if (!e.debtor.isPlayer() || e.favour <= 0 || e.kind == FavourKind::Loan) continue;
            const bool crew = (e.creditor.kind == PartyKind::Outfit && e.creditor.id == rp->outfit) ||
                              (e.creditor.kind == PartyKind::Person && person(e.creditor.id) && person(e.creditor.id)->outfit == rp->outfit &&
                               e.creditor.id != rp->id);
            if (!crew) continue;
            const float pay = std::min(e.favour, worth * 0.5f);
            e.favour -= pay;
            ++e.repaid;
            e.lastRepaid = now_;
            log(EventKind::Favour, std::format("Saving one of {}'s people pays back some of what you owe.", partyName(e.creditor)), {}, rp->outfit, kNoOutfit,
                hold, true);
        }
    }

    // What's left is a new debt.
    if (worth > 0.5f) {
        bool resented = false;
        if (rp && rescuer.isPlayer() && rp->hate != Hate::None) {
            // Saved by the one he hates.
            if (rp->temper == Temper::Proud || rp->temper == Temper::Hothead) {
                resented = true;
                rp->debt = Debt::Resented;
                rp->debtUntil = now_ + static_cast<std::int64_t>(kResentedDebtDays * kHoursPerDay);
            } else {
                rp->grudge = std::max(0.0f, rp->grudge - kRescueSoftens * kGratitude[ti(rp->temper)] * settings_.grudgeScale);
            }
            updateHate(*rp);
        }
        const std::string origin = rescued.isPlayer() ? std::format("{} saved your life from {}{}", partyName(rescuer), from, where)
                                                      : std::format("saved by {} from {}{}", partyName(rescuer), from, where);
        owe(rescued, rescuer, lifeSaved ? FavourKind::Life : FavourKind::Rescue, worth, origin, resented);
        if (rp) {
            rp->story.push_back({ dateOf(now_).year, std::format("{} by {} from {}{}.", lifeSaved ? "Saved from death" : "Rescued",
                                                                rescuer.isPlayer() ? std::string("the player") : partyName(rescuer), from, where), now_ });
            if (rp->outfit != kNoOutfit && !(sp && sp->outfit == rp->outfit))
                owe(Party::outfit(rp->outfit), rescuer, FavourKind::Rescue, worth * kOutfitShare, std::format("{} saved one of theirs", partyName(rescuer)));
        }
        if (said.empty()) {
            if (rescuer.isPlayer())
                said = std::format("You saved {} from {}{}. {} owes you{}.", partyName(rescued), from, where, rp ? He(*rp) : "They",
                                   lifeSaved ? (rp ? std::format(" {} life", his(*rp)) : std::string(" a life")) : std::string{});
            else if (rescued.isPlayer())
                said = std::format("{} saved you from {}{}. You owe {}.", partyName(rescuer), from, where, sp ? (sp->female ? "her" : "him") : "them");
            else
                said = std::format("{} saved {} from {}{}.", partyName(rescuer), partyName(rescued), from, where);
        }
    }

    // Word spreads: seen saving someone, the player's name goes up in the hold and with the rescued's people.
    if (witnessed && rescuer.isPlayer() && !rescued.isPlayer()) {
        if (!hold.empty()) renown_[hold] = std::min(kRenownMax, renown_[hold] + kRenownRescue * (lifeSaved ? kRenownLifeScale : 1.0f));
        if (Outfit* ro = rp ? outfit(rp->outfit) : rescued.kind == PartyKind::Outfit ? outfit(rescued.id) : nullptr) {
            ro->playerHeat = std::max(0.0f, ro->playerHeat - kWitnessedHeatDrop);
            owe(Party::outfit(ro->id), rescuer, FavourKind::Rescue, full * kWitnessedOutfitShare, "word of how you saved one of theirs");
        }
        tales_.push_back({ hold, std::format("In the taverns{} they tell how you saved {} from {}.", hold.empty() ? std::string{} : " of " + hold,
                                             partyName(rescued), from) });
    }

    // The attacker's side holds it against the rescuer.
    if (attacker) {
        Outfit* ao = attacker->kind == PartyKind::Outfit ? outfit(attacker->id)
                     : attacker->kind == PartyKind::Person && person(attacker->id) ? outfit(person(attacker->id)->outfit)
                                                                                   : nullptr;
        if (ao && rescuer.isPlayer()) ao->playerHeat = std::min(100.0f, ao->playerHeat + kRescueHeat);
        if (ao && sp && sp->outfit != kNoOutfit && sp->outfit != ao->id) {
            Relation& r = relation(ao->id, sp->outfit);
            r.value -= 5;
            r.grievance += 3;
        }
        if (Person* ap = attacker->kind == PartyKind::Person ? person(attacker->id) : nullptr; ap && ap->alive && rescuer.isPlayer()) {
            ap->metPlayer = true;
            ap->grudge = std::min(200.0f, ap->grudge + 8 * settings_.grudgeScale);
            updateHate(*ap);
        }
    }
    if (!said.empty()) {
        std::vector<PersonId> who;
        if (rp) who.push_back(rp->id);
        if (sp) who.push_back(sp->id);
        log(EventKind::Rescue, said, who, rp ? rp->outfit : kNoOutfit, sp ? sp->outfit : kNoOutfit, hold, rescuer.isPlayer() || rescued.isPlayer());
    }
    std::erase_if(ledger_, [](const LedgerEntry& e) { return e.favour <= 0; });
}

void World::recordSparedPlayer(PersonId enemy) {
    Person* p = person(enemy);
    if (!p || !p->alive) return;
    owe(Party::player(), Party::person(enemy), FavourKind::Life, rules::kSparedPlayerFavour, std::format("{} spared you when you lay beaten", p->displayName()));
    p->story.push_back({ dateOf(now_).year, "Had his enemy at his feet, and let him live.", now_ });
    log(EventKind::Favour, std::format("{} had you beaten and let you live. You owe {} your life.", p->displayName(), p->female ? "her" : "him"), { p->id },
        p->outfit, kNoOutfit, p->lastSeenHold, true);
}

// ---- paying back -------------------------------------------------------------------------------------------------

bool World::present(const Person& d, const MomentInfo& m, bool sameCellOnly) const {
    if (!d.gameRef) return false;
    for (const auto& seen : m.nearby)
        if (seen.ref == d.gameRef) return sameCellOnly ? seen.sameCell : (seen.sameCell || seen.metres <= rules::kRepayRange);
    return false;
}

// Repaid in person only: here (within kRepayRange, or the same interior cell), or last seen in the player's hold so the
// game can bring him into the scene (inHold). Hospitality needs the same inn; Life and Coin need him right there.
bool World::repays(const Person& d, Repayment how, const MomentInfo* m, std::string_view hold) const {
    if (!d.alive || !d.active() || d.presumedDead || !d.civilized()) return false;
    if (rules::repayWeight(d.temper, how) <= 0) return false;  // timing by temper: hotheads fight, cowards stay safe
    const Outfit* o = outfit(d.outfit);
    const bool here = m && present(d, *m);
    const bool inHold = !hold.empty() && d.lastSeenHold == hold;
    const bool mending = d.restUntil > 0 && now_ < d.restUntil;
    switch (how) {
    case Repayment::Hospitality: return m && m->kind == Moment::Inn && present(d, *m, true);
    case Repayment::Influence:
        return m && m->kind == Moment::Arrest && (here || inHold) && o && o->alive && holds(*o, m->hold) &&
               (o->key.starts_with("hold_") || o->kind == OutfitKind::Family || o->kind == OutfitKind::Guild || d.tier <= Tier::Captain);
    case Repayment::Life: return m && m->kind == Moment::NearDeath && here && !mending;
    case Repayment::Muscle: return !mending && (here || inHold);
    case Repayment::Information: return here || inHold;
    case Repayment::Coin:
        return here && (d.tier <= Tier::Lieutenant || (o && (o->money >= 1000 || o->kind == OutfitKind::Family || o->kind == OutfitKind::Guild)));
    default: return false;
    }
}

void World::spend(LedgerEntry& e, float cost, std::string& text) {
    e.favour -= cost;
    ++e.repaid;
    e.lastRepaid = now_;
    if (e.favour > 0.5f) return;
    e.favour = 0;
    Person* d = e.debtor.kind == PartyKind::Person ? person(e.debtor.id) : nullptr;
    if (!d) {
        if (e.debtor.isPlayer() && e.creditor.kind == PartyKind::Person) text += " You're even.";
        else text += " \"We're even.\"";
        return;
    }
    if (e.resented) {
        // The proud man's debt is paid: he owes you nothing, and he is free to hate you openly again.
        d->debt = Debt::None;
        d->debtUntil = 0;
        d->restUntil = 0;
        d->story.push_back({ dateOf(now_).year, "Paid his debt to the one who spared him, and is free to hunt him again.", now_ });
        text += std::format(" \"Now we're even. Next time we meet, it's with swords.\"");
        updateHate(*d);
    } else {
        if (e.kind == FavourKind::Life && d->debt == Debt::Sworn) d->debt = Debt::None;
        text += " \"We're even.\"";
    }
}

std::optional<RepayAction> World::repayAt(const MomentInfo& m) {
    using namespace rules;
    if (m.kind == Moment::Crossing) return crossing(m);
    if (m.kind == Moment::Town) return std::nullopt;
    const Repayment how = m.kind == Moment::Inn ? Repayment::Hospitality : m.kind == Moment::Arrest ? Repayment::Influence : Repayment::Life;
    const float cost = how == Repayment::Influence ? std::clamp(static_cast<float>(m.bounty) * kInfluencePerBounty, kInfluenceMin, kInfluenceMax)
                                                   : kRepayCost[static_cast<std::size_t>(how)];
    LedgerEntry* best = nullptr;
    Person* by = nullptr;
    for (auto& e : ledger_) {
        if (!e.creditor.isPlayer() || e.favour <= 0) continue;
        if (e.resented && how != Repayment::Life) continue;  // he won't buy you a drink, but he'll save you once
        if (how == Repayment::Life && e.favour < kLifeRepayMin) continue;
        if (how == Repayment::Influence && e.favour < cost * 0.5f) continue;
        auto consider = [&](PersonId id) {
            Person* d = person(id);
            if (!d || !repays(*d, how, &m, m.hold)) return;
            const bool better = !best || e.favour > best->favour || (how == Repayment::Life && e.kind == FavourKind::Life && best->kind != FavourKind::Life);
            if (better) best = &e, by = d;
        };
        if (e.debtor.kind == PartyKind::Person) consider(e.debtor.id);
        else if (e.debtor.kind == PartyKind::Outfit)
            for (PersonId id : roster(e.debtor.id)) consider(id);
    }
    if (!best || !by) return std::nullopt;
    RepayAction a;
    a.kind = how;
    a.debtor = by->id;
    a.debtorRef = by->gameRef;
    a.debtorName = by->displayName();
    a.bringIn = !present(*by, m);
    switch (how) {
    case Repayment::Hospitality:
        a.gold = kRoomPrice + kDrinkPrice;
        a.text = std::format("{} sees you come in and pays for your room and a drink.", a.debtorName);
        break;
    case Repayment::Influence:
        a.text = std::format("{} {}has a word with the guards. Your bounty in {} is paid.", a.debtorName, a.bringIn ? "turns up and " : "", m.hold);
        break;
    default: a.text = std::format("{} drags you out of the fight.", a.debtorName); break;
    }
    if (best->resented) best->favour = cost;  // saving you once clears a resented debt
    spend(*best, cost, a.text);
    log(EventKind::Favour, a.text, { by->id }, by->outfit, kNoOutfit, m.hold, true);
    std::erase_if(ledger_, [](const LedgerEntry& e) { return e.favour <= 0; });
    return a;
}

std::optional<RepayAction> World::ambushFavour(const EncounterRequest& req, const std::string& hold) {
    using namespace rules;
    const Outfit* sender = outfit(req.outfit);
    const Person* lead = person(req.lead);
    LedgerEntry* best = nullptr;
    Person* by = nullptr;
    Repayment how = Repayment::Information;
    bool insider = false;
    for (auto& e : ledger_) {
        if (!e.creditor.isPlayer() || e.favour <= 0) continue;
        auto consider = [&](PersonId id) {
            Person* d = person(id);
            if (!d || d->id == req.lead || std::ranges::find(req.crew, d->id) != req.crew.end()) return;
            const bool in = sender && d->outfit == sender->id;  // one of their own: he knows the plan
            if (e.resented) {
                if (!repays(*d, Repayment::Muscle, nullptr, hold) || e.favour <= 0) return;
                if (!best || e.favour > best->favour) best = &e, by = d, how = Repayment::Muscle, insider = false;
                return;
            }
            const Outfit* od = outfit(d->outfit);
            const bool connected = in || (od && (od->kind == OutfitKind::Covert || od->kind == OutfitKind::Gang || od->kind == OutfitKind::Guild)) ||
                                   d->temper == Temper::Greedy || d->temper == Temper::Drifter;
            if (connected && repays(*d, Repayment::Information, nullptr, hold) && (!best || in || e.favour > best->favour) && !(insider && !in))
                best = &e, by = d, how = Repayment::Information, insider = in;
            else if (!insider && repays(*d, Repayment::Muscle, nullptr, hold) && e.favour >= kRepayCost[static_cast<std::size_t>(Repayment::Muscle)] &&
                     (!best || e.favour > best->favour))
                best = &e, by = d, how = Repayment::Muscle;
        };
        if (e.debtor.kind == PartyKind::Person) consider(e.debtor.id);
        else if (e.debtor.kind == PartyKind::Outfit)
            for (PersonId id : roster(e.debtor.id)) consider(id);
    }
    if (!best || !by || !rng_.chance(insider ? 0.9f : std::min(1.0f, kAmbushHelp * repayWeight(by->temper, how)))) return std::nullopt;
    RepayAction a;
    a.kind = how;
    a.debtor = by->id;
    a.debtorRef = by->gameRef;
    a.debtorName = by->displayName();
    a.bringIn = true;  // he finds the player on the road
    const std::string who = lead ? lead->displayName() : sender ? sender->name : std::string("someone");
    if (how == Repayment::Information) {
        a.cancelAmbush = rng_.chance(insider ? 0.8f : kAmbushCancel);
        a.text = a.cancelAmbush ? std::format("{} catches up with you: \"{} {} waiting for you on the road ahead.\" You take another way.", a.debtorName,
                                              sender ? sender->name : who, sender ? "are" : "is")
                                : std::format("{} catches up with you: \"The ones coming for you were sent by {}.\"", a.debtorName, who);
    } else {
        a.text = std::format("{} was nearby, and comes to your aid.", a.debtorName);
    }
    const float cost = best->resented ? best->favour : kRepayCost[static_cast<std::size_t>(how)];
    spend(*best, cost, a.text);
    log(EventKind::Favour, a.text, { by->id }, by->outfit, req.outfit, hold, true);
    std::erase_if(ledger_, [](const LedgerEntry& e) { return e.favour <= 0; });
    return a;
}

std::vector<RepayAction> World::takeFavourActions() { return std::exchange(favourActions_, {}); }

// Paths crossed: a debtor right there may repay in person: word of a nemesis, or a purse. The cold never do it in
// passing; the proud do it first chance they get. Each debtor weighs it once a day.
std::optional<RepayAction> World::crossing(const MomentInfo& m) {
    using namespace rules;
    std::vector<const Person*> nemeses;
    for (PersonId id : sortedIds(people_)) {  // id order: a loaded world walks it the same (world.h)
        const auto& q = people_.at(id);
        if (q.nemesis && q.active() && !q.lastSeenHold.empty()) nemeses.push_back(&q);
    }
    for (auto& e : ledger_) {
        if (!e.creditor.isPlayer() || e.debtor.kind != PartyKind::Person || e.resented || e.favour <= 0 || e.kind == FavourKind::Loan) continue;
        Person* d = person(e.debtor.id);
        if (!d || !present(*d, m)) continue;
        auto& weighed = crossWeighed_[e.id];
        if (weighed > 0 && now_ - weighed < kHoursPerDay) continue;
        weighed = now_;
        if (!rng_.chance(std::min(1.0f, kCrossingRepay * kRepayHaste[ti(d->temper)]))) continue;
        const Person* tip = nullptr;
        for (const Person* n : nemeses)
            if (n->id != d->id) tip = n;
        std::array<float, 2> w{ tip && repays(*d, Repayment::Information, &m, m.hold) ? repayWeight(d->temper, Repayment::Information) : 0.0f,
                                repays(*d, Repayment::Coin, &m, m.hold) ? repayWeight(d->temper, Repayment::Coin) : 0.0f };
        if (w[0] + w[1] <= 0) continue;
        RepayAction a;
        a.debtor = d->id;
        a.debtorRef = d->gameRef;
        a.debtorName = d->displayName();
        float cost = 0;
        if (rng_.weighted(w) == 0) {
            a.kind = Repayment::Information;
            a.text = std::format("{} stops you: \"{} was seen in {}. Thought you'd want to know.\"", a.debtorName, tip->displayName(), tip->lastSeenHold);
            cost = kRepayCost[static_cast<std::size_t>(Repayment::Information)];
        } else {
            a.kind = Repayment::Coin;
            a.gold = static_cast<int>(std::clamp(e.favour * kCoinPerFavour, kCoinMin, kCoinMax));
            a.text = std::format("{} stops you and presses {} septims into your hand: \"I owe you that much.\"", a.debtorName, a.gold);
            cost = static_cast<float>(a.gold) / kGoldPerFavourSpent;
        }
        spend(e, cost, a.text);
        log(EventKind::Favour, a.text, { d->id }, d->outfit, kNoOutfit, m.hold, true);
        std::erase_if(ledger_, [](const LedgerEntry& x) { return x.favour <= 0; });
        return a;
    }
    return std::nullopt;
}

float World::renown(std::string_view hold) const {
    auto it = renown_.find(std::string(hold));
    return it != renown_.end() ? it->second : 0.0f;
}

// ---- loans -----------------------------------------------------------------------------------------------------

bool World::lends(Party p) const {
    using namespace rules;
    if (p.kind == PartyKind::Outfit) {
        const Outfit* o = outfit(p.id);
        return o && o->alive && std::ranges::find(kLenderOutfits, std::string_view(o->key)) != kLenderOutfits.end();
    }
    if (p.kind != PartyKind::Person) return false;
    const Person* d = person(p.id);
    if (!d || !d->active()) return false;
    if (d->outfit != kNoOutfit && lends(Party::outfit(d->outfit))) return true;  // he lends the house's coin
    const Outfit* o = outfit(d->outfit);
    return d->temper == Temper::Greedy && (d->tier <= Tier::Lieutenant || (o && o->money >= 500));
}

LedgerEntry* World::borrow(Party lender, int gold) {
    using namespace rules;
    if (gold <= 0 || !lends(lender)) return nullptr;
    const Person* d = lender.kind == PartyKind::Person ? person(lender.id) : nullptr;
    Outfit* house = lender.kind == PartyKind::Outfit ? outfit(lender.id) : d && lends(Party::outfit(d->outfit)) ? outfit(d->outfit) : nullptr;
    int already = 0;
    for (const auto& e : ledger_)
        if (e.debtor.isPlayer() && e.creditor == lender && e.kind == FavourKind::Loan) already += e.gold;
    const int cap = house ? std::min(kLoanMax, house->money / 2) : kPersonLoanMax;
    gold = std::min(gold, cap - already);
    if (gold <= 0) return nullptr;
    if (house) house->money -= gold;
    LedgerEntry& e = owe(Party::player(), lender, FavourKind::Loan, static_cast<float>(gold) / kGoldPerFavour, std::format("lent you {} septims", gold));
    e.gold += gold;
    e.rate = house ? kLoanRatePerDay : kGreedyLoanRatePerDay;
    if (!e.due) e.due = now_ + static_cast<std::int64_t>(kLoanDays * kHoursPerDay);
    log(EventKind::Favour, std::format("{} lends you {} septims at {:.0f}% a day. Pay it back within {:.0f} days.", partyName(lender), gold, e.rate * 100, kLoanDays),
        d ? std::vector<PersonId>{ d->id } : std::vector<PersonId>{}, house ? house->id : kNoOutfit, kNoOutfit, {}, true);
    return &e;
}

int World::payDebt(Party creditor, int gold) {
    using namespace rules;
    int used = 0;
    for (auto& e : ledger_) {
        if (!e.debtor.isPlayer() || e.creditor != creditor || used >= gold || e.favour <= 0) continue;
        if (e.kind == FavourKind::Loan) {
            const int pay = std::min(e.gold, gold - used);
            e.gold -= pay;
            used += pay;
            e.favour = std::min(200.0f, static_cast<float>(e.gold) / kGoldPerFavour);
            if (e.gold > 0) continue;
            e.favour = 0;
            // Paid in full: standing with them rises (less if late).
            const bool late = now_ > e.due;
            const Person* c = creditor.kind == PartyKind::Person ? person(creditor.id) : nullptr;
            const Party house = c && lends(Party::outfit(c->outfit)) ? Party::outfit(c->outfit) : creditor;
            if (!e.sold) owe(house, Party::player(), FavourKind::Service, kLoanRepaidFavour * (late ? kLoanRepaidLateScale : 1.0f), "you paid back a loan");
            if (Outfit* o = house.kind == PartyKind::Outfit ? outfit(house.id) : nullptr) o->playerHeat = std::max(0.0f, o->playerHeat - (late ? 0.0f : 5.0f));
            log(EventKind::Favour, std::format("You've paid {} back in full{}.", partyName(creditor), e.sold ? ", and the collectors leave you be" : late ? ", late" : ""),
                {}, house.kind == PartyKind::Outfit ? house.id : kNoOutfit, kNoOutfit, {}, true);
        } else {
            const float pay = std::min(e.favour, static_cast<float>(gold - used) / kGoldPerFavour);
            std::string text = std::format("You paid {} what you owed.", partyName(creditor));
            used += static_cast<int>(pay * kGoldPerFavour);
            spend(e, pay, text);
        }
    }
    std::erase_if(ledger_, [](const LedgerEntry& e) { return e.favour <= 0; });
    return used;
}

std::optional<EncounterRequest> World::pollCollectors(const std::string& hold) {
    using namespace rules;
    for (auto& e : ledger_) {
        if (!e.debtor.isPlayer() || e.kind != FavourKind::Loan || e.gold <= 0 || now_ < e.due) continue;
        if (e.lastCollect && now_ - e.lastCollect < static_cast<std::int64_t>(kCollectEveryDays * kHoursPerDay)) continue;
        const Person* c = e.creditor.kind == PartyKind::Person ? person(e.creditor.id) : nullptr;
        OutfitId from = e.creditor.kind == PartyKind::Outfit ? e.creditor.id : c ? c->outfit : kNoOutfit;
        if (from == kNoOutfit && c) {  // a lone lender hires a gang where he lives
            for (const auto& o : outfits_)
                if (o.alive && o.kind == OutfitKind::Gang && holds(o, c->lastSeenHold)) from = o.id;
        }
        auto men = roster(from);
        if (men.size() < 2) continue;
        e.lastCollect = now_;
        EncounterRequest r{ EncounterKind::BountyHunters, men.back(), {}, from,
                            std::format("collectors from {} for the {} septims you owe {}", outfits_[from].name, e.gold, partyName(e.creditor)) };
        for (std::size_t i = men.size() - 2; i > 0 && r.crew.size() < 2; --i) r.crew.push_back(men[i]);
        if (e.sold) outfits_[from].playerHeat = std::min(100.0f, outfits_[from].playerHeat + 5);
        log(EventKind::Favour, std::format("{} send men to collect the {} septims you owe{}.", outfits_[from].name, e.gold,
                                           e.creditor.kind == PartyKind::Person ? " " + partyName(e.creditor) : std::string{}),
            {}, from, kNoOutfit, hold, true);
        return r;
    }
    return std::nullopt;
}

// ---- standing unlocks --------------------------------------------------------------------------------------------

StandingPerks World::perks(OutfitId id) const {
    using namespace rules;
    StandingPerks p;
    p.minorCrimeGold = kMinorCrimeGold;
    const Outfit* o = outfit(id);
    if (!o || !o->alive) return p;
    const float s = standing(id, Party::player()) - o->playerHeat * 0.5f + memberStanding(id);  // a member's rank counts (world_membership.cpp)
    p.safeHaven = s >= kHavenStanding;
    p.discount = s >= kDiscountStanding ? std::min(kDiscountMax, s * kDiscountPerStanding) : 0.0f;
    p.guardsLookAway = (o->key.starts_with("hold_") || o->kind == OutfitKind::Family) && s >= kLookAwayStanding;
    return p;
}

StandingPerks World::holdPerks(std::string_view hold) const {
    using namespace rules;
    StandingPerks best;
    best.minorCrimeGold = kMinorCrimeGold;
    for (const auto& o : outfits_) {
        if (!o.alive || !holds(o, hold) || !(o.key.starts_with("hold_") || o.kind == OutfitKind::Family)) continue;
        const float s = standing(o.id, Party::player()) - o.playerHeat * 0.5f + renown(hold);
        best.guardsLookAway |= s >= kLookAwayStanding;
        best.safeHaven |= s >= kHavenStanding;
        if (s >= kDiscountStanding) best.discount = std::max(best.discount, std::min(kDiscountMax, s * kDiscountPerStanding));
    }
    return best;
}

// ---- patrol aid ----------------------------------------------------------------------------------------------------

bool World::lawful(const Outfit& o) { return o.key.starts_with("hold_") || o.kind == OutfitKind::Army || o.kind == OutfitKind::Order; }

bool World::armed(const Outfit& o) {
    return o.kind != OutfitKind::Family && std::ranges::find(rules::kUnarmedOutfits, std::string_view(o.key)) == rules::kUnarmedOutfits.end();
}

float World::aidStanding(OutfitId id, std::string_view hold) const {
    const Outfit* o = outfit(id);
    if (!o) return 0;
    return standing(id, Party::player()) - o->playerHeat * 0.5f + (holds(*o, hold) ? renown(hold) : 0.0f) + memberStanding(id);
}

AidLevel World::aidLevel(OutfitId id, std::string_view hold) const {
    using namespace rules;
    const float s = aidStanding(id, hold);
    return s >= kAidSworn ? AidLevel::Sworn : s >= kAidAllied ? AidLevel::Allied : s >= kAidFriendly ? AidLevel::Friendly : AidLevel::None;
}

AidVerdict World::aid(OutfitId patrol, OutfitId attacker, const AidFacts& f) const {
    using namespace rules;
    AidVerdict v;
    const Outfit* o = outfit(patrol);
    if (!settings_.aidEnabled || !o || !o->alive || !armed(*o)) return v;
    v.outfitKey = o->key;
    v.outfitName = o->name;
    v.level = aidLevel(patrol, f.hold);
    if (v.level == AidLevel::None) return v;
    if (alignAidRefused(patrol)) return v;  // light and dark: a good outfit won't fight beside a monster (nor the wicked beside a saint)
    const float scale = settings_.aidRangeMetres > 0 ? settings_.aidRangeMetres / kAidRange[2] : 1.0f;
    v.rangeMetres = kAidRange[static_cast<std::size_t>(v.level)] * scale;
    v.callsOthers = v.level == AidLevel::Sworn;
    v.callRangeMetres = v.callsOthers ? kAidCallRange * scale : 0.0f;
    const Outfit* a = attacker != kNoOutfit ? outfit(attacker) : nullptr;
    // Never against their own, their allies, or the law of their own hold when the player is the criminal.
    if (a && (a->id == o->id || relationValue(o->id, a->id) >= kAidAllyRelation)) return v;
    if (f.attackerIsLaw && f.playerWanted && (lawful(*o) || holds(*o, f.hold))) return v;
    // Lawful men don't help the player commit a crime: only when he's the one attacked. Others need to be sworn to
    // follow him into a fight he started.
    if (f.playerStarted && (lawful(*o) || v.level != AidLevel::Sworn)) return v;
    if (v.level == AidLevel::Friendly) {
        bool enemy = f.attackerCreature;
        if (a) {
            enemy |= relationValue(o->id, a->id) <= kAidEnemyRelation;
            for (const auto& w : wars_)
                enemy |= w.running() && ((w.attacker == o->id && w.defender == a->id) || (w.attacker == a->id && w.defender == o->id));
            const bool outlaw = a->kind == OutfitKind::Gang || a->kind == OutfitKind::Cult || a->kind == OutfitKind::Horde || a->kind == OutfitKind::Brood;
            enemy |= outlaw && lawful(*o);
        }
        if (!enemy) return v;
    }
    v.join = true;
    return v;
}

void World::patrolHelped(OutfitId id, const PatrolReport& r) {
    using namespace rules;
    Outfit* o = outfit(id);
    if (!o || r.helpers <= 0) return;
    // They stood with him: a bond, with the outfit and with the named men who were there.
    o->playerHeat = std::max(0.0f, o->playerHeat - kAidBondHeat);
    std::vector<PersonId> there;
    for (std::uint32_t ref : r.helperRefs)
        if (Person* p = personByGameRef(ref); p && p->alive) {
            p->grudge = std::max(0.0f, p->grudge - kAidBondGrudge);
            there.push_back(p->id);
        }
    o->men = std::max(0, o->men - r.unnamedDeaths);
    const bool reckless = r.deaths > 0 && (r.playerStarted || r.deaths * 2 >= r.helpers);
    if (reckless) {
        o->playerHeat = std::min(100.0f, o->playerHeat + kAidLossHeat * static_cast<float>(r.deaths));
        log(EventKind::Favour, std::format("{} lost {} {} in a fight that wasn't theirs. They'll remember who led them into it.", o->name, r.deaths,
                                           r.deaths == 1 ? "man" : "men"), there, o->id, kNoOutfit, r.hold, true);
    } else {
        log(EventKind::Favour, std::format("{} stood with you{}.", o->name, r.hold.empty() ? std::string{} : " in " + r.hold), there, o->id, kNoOutfit, r.hold,
            true);
    }
}

// ---- turncoats -----------------------------------------------------------------------------------------------------

float World::turnChance(const Person& p, const TurnFacts& f) const {
    using namespace rules;
    if (!p.alive || p.quit || owed(Party::person(p.id), Party::player()) > 0) return 0;  // liked: he owes the player
    const Outfit* o = outfit(p.outfit);
    const AidLevel level = o ? aidLevel(o->id, p.lastSeenHold) : AidLevel::None;
    const float share = p.grudge / std::max(1.0f, breakingPoint(p.temper));
    float c = 0;
    if (p.nemesis) c = kTurnNemesis;
    else if (share >= kTurnMinGrudge || p.hate != Hate::None) c = kTurnChance[ti(p.temper)] * std::clamp(share, 0.25f, 1.5f);
    if (c <= 0) return 0;
    const bool few = f.comrades <= 1, busy = f.comrades > 0 && f.comradesBusy * 2 >= f.comrades;
    const bool hurt = f.playerHealth < 0.5f, losing = f.playerHealth < 0.25f;
    if (!p.nemesis && p.temper == Temper::Cold && !((few || busy) && (f.playerAlone || hurt))) return 0;  // only when safe
    if (!p.nemesis && p.temper == Temper::Coward && f.playerHealth >= kTurnCowardHealth) return 0;         // only a losing fight
    if (few) c *= kTurnFewComrades;
    if (busy) c *= kTurnBusyComrades;
    if (f.playerAlone) c *= kTurnAlone;
    if (losing) c *= kTurnLosing;
    else if (hurt) c *= kTurnHurt;
    if (level == AidLevel::Sworn) c *= kTurnHeldBack;
    return std::min(kTurnMax, c);
}

bool World::turnsOnPlayer(const Person& p, const TurnFacts& f) {
    const float c = turnChance(p, f);
    return c > 0 && rng_.chance(c);
}

bool World::turncoat(PersonId id, const std::string& hold) {
    using namespace rules;
    Person* p = person(id);
    if (!p || !p->alive) return false;
    p->turnedOn = now_;
    p->metPlayer = true;
    p->memories.push_back({ now_, "turned on the player while his comrades fought for him", 1.0f });
    const Outfit* o = outfit(p->outfit);
    const std::string of = o ? " of " + o->name : std::string{};
    log(EventKind::Favour, std::format("{}{} turned {} blade on you while {} comrades fought at your side.", p->displayName(), of, his(*p), his(*p)), { p->id },
        p->outfit, kNoOutfit, hold, true);
    tales_.push_back({ hold, std::format("In the taverns{} they tell how {}{} turned {} blade on the one {} comrades were saving.",
                                         hold.empty() ? std::string{} : " of " + hold, p->displayName(), of, his(*p), his(*p)) });
    const AidLevel level = o ? aidLevel(o->id, hold) : AidLevel::None;
    return rng_.chance(kTurnSubdued[static_cast<std::size_t>(level)]);
}

bool World::turncoatSurvived(PersonId id) {
    using namespace rules;
    Person* p = person(id);
    if (!p || !p->alive || p->nemesis) return false;
    if (rng_.chance(kTurncoatNemesis[ti(p->temper)])) p->grudge = std::max(p->grudge, breakingPoint(p->temper));
    else p->grudge = std::min(200.0f, p->grudge + kTurncoatGrudge);
    updateHate(*p);
    if (p->nemesis)
        log(EventKind::Favour, std::format("{} lived through the fight {} turned. Shamed before {} own, {} blames you for it.", p->displayName(), He(*p), his(*p),
                                           p->female ? "she" : "he"),
            { p->id }, p->outfit, kNoOutfit, p->lastSeenHold, true);
    return p->nemesis;
}

std::optional<PatrolArrival> World::patrolArrives(std::string_view hold, bool onRoad, OutfitId attacker, const AidFacts& f) {
    using namespace rules;
    const float chance = settings_.patrolChance >= 0 ? settings_.patrolChance : kPatrolChance;
    if (!onRoad || hold.empty() || chance <= 0 || now_ - lastPatrol_ < static_cast<std::int64_t>(kPatrolCooldownHours)) return std::nullopt;
    // Who patrols this road: outfits holding the hold, armed, with men to spare, who would join this fight.
    std::vector<std::pair<const Outfit*, AidVerdict>> who;
    std::vector<float> w;
    for (const auto& o : outfits_) {
        if (!o.alive || !armed(o) || !holds(o, hold) || o.men < kPatrolMin) continue;
        AidVerdict v = aid(o.id, attacker, f);
        if (!v.join) continue;
        // Someone must be known by sight to spawn from (the plugin has no actor table per outfit yet).
        bool known = false;
        for (PersonId m : roster(o.id))
            if (const Person* p = person(m); p && p->gameBase && (p->tier == Tier::Lieutenant || p->tier == Tier::Soldier)) known = true;
        if (!known) continue;
        who.push_back({ &o, v });
        w.push_back(static_cast<float>(v.level) * std::sqrt(static_cast<float>(o.men)));
    }
    if (who.empty() || !rng_.chance(chance)) return std::nullopt;
    const auto& [o, v] = who[rng_.weighted(w)];
    lastPatrol_ = now_;
    PatrolArrival a;
    a.outfit = o->id;
    a.level = v.level;
    const int size = std::min(o->men, rng_.range(kPatrolMin, kPatrolMax) + (v.level == AidLevel::Sworn ? 1 : 0));
    for (PersonId m : roster(o->id)) {
        const Person* p = person(m);
        if (p && p->gameBase && (p->tier == Tier::Lieutenant || p->tier == Tier::Soldier) && static_cast<int>(a.members.size()) < size) a.members.push_back(m);
    }
    a.extra = size - static_cast<int>(a.members.size());
    a.text = std::format("A patrol of {} comes up the road{}.", o->name, v.level == AidLevel::Sworn ? " at a run" : "");
    log(EventKind::Favour, a.text, a.members, o->id, kNoOutfit, std::string(hold), true);
    return a;
}

// ---- the player's deeds toward someone in the ledger ---------------------------------------------------------------

void World::onPlayerDeed(Person& p, Offense what) {
    using namespace rules;
    const float weight = offenseWeight(what);
    const Party me = Party::player(), him = Party::person(p.id);
    if (weight < 0) {
        // A kindness pays back what the player owes him; with nothing owed, he owes the player a little.
        float pay = -weight * kGiftRepays;
        bool paidAny = false;
        for (auto& e : ledger_) {
            if (e.debtor != me || e.creditor != him || e.favour <= 0 || pay <= 0 || e.kind == FavourKind::Loan) continue;
            const float part = std::min(e.favour, pay);
            pay -= part;
            std::string text = std::format("You did {} a good turn.", p.displayName());
            spend(e, part, text);
            log(EventKind::Favour, text, { p.id }, p.outfit, kNoOutfit, p.lastSeenHold, true);
            paidAny = true;
        }
        if (!paidAny && (what == Offense::Gift || what == Offense::Help)) owe(him, me, FavourKind::Gift, -weight * 0.5f, "a kindness from you");
    } else {
        // A wrong voids what he owed the player, and makes the player an ingrate if it was the other way round.
        for (auto& e : ledger_) {
            if (e.favour <= 0) continue;
            if (e.debtor == him && e.creditor == me) {
                if (e.kind == FavourKind::Life && p.debt == Debt::Sworn) p.grudge = std::min(200.0f, p.grudge + 15 * settings_.grudgeScale);
                p.debt = Debt::None;
                p.debtUntil = 0;
                e.favour = 0;
                p.story.push_back({ dateOf(now_).year, "Wronged by the one he owed. He owes nothing now.", now_ });
                log(EventKind::Grudge, std::format("You wronged {}, who owed you. {} owes you nothing now.", p.displayName(), He(p)), { p.id }, p.outfit, kNoOutfit,
                    p.lastSeenHold, true);
            } else if (e.debtor == me && e.creditor == him && e.kind != FavourKind::Loan) {
                p.grudge = std::min(200.0f, p.grudge + e.favour * kWrongedCreditorScale * settings_.grudgeScale);
                e.favour = 0;
                p.story.push_back({ dateOf(now_).year, "Wronged by the very one he once helped.", now_ });
                log(EventKind::Grudge, std::format("You wronged {}, after all {} did for you. {} won't forget the ingratitude.", p.displayName(), he(p), He(p)),
                    { p.id }, p.outfit, kNoOutfit, p.lastSeenHold, true);
            }
        }
    }
    std::erase_if(ledger_, [](const LedgerEntry& e) { return e.favour <= 0; });
}

void World::onKilledByPlayer(Person& p) {
    bool owedLife = false;
    for (const auto& e : ledger_) owedLife |= e.debtor.isPlayer() && e.creditor == Party::person(p.id) && e.kind == FavourKind::Life && e.favour > 0;
    if (!owedLife) return;
    if (std::ranges::find(titles_, "Oathbreaker") == titles_.end()) titles_.push_back("Oathbreaker");
    // Word spreads: the loyal and the proud think less of what they owe you.
    for (auto& e : ledger_) {
        const Person* d = e.debtor.kind == PartyKind::Person ? person(e.debtor.id) : nullptr;
        if (d && e.creditor.isPlayer() && (d->temper == Temper::Loyal || d->temper == Temper::Proud)) e.favour *= 0.5f;
    }
    if (Outfit* o = outfit(p.outfit)) o->playerHeat = std::min(100.0f, o->playerHeat + 20);
    log(EventKind::Grudge, std::format("You killed {}, who once spared your life. Word spreads: Oathbreaker.", p.displayName()), { p.id }, p.outfit, kNoOutfit,
        p.lastSeenHold, true);
}

void World::dropDebts(PersonId id) {
    std::erase_if(ledger_, [&](const LedgerEntry& e) { return e.debtor == Party::person(id) || e.creditor == Party::person(id); });
}

// ---- the daily round ---------------------------------------------------------------------------------------------

void World::favoursDaily() {
    using namespace rules;
    // The dead and the departed take their debts with them.
    auto gone = [&](Party p) {
        if (p.kind == PartyKind::Person) {
            const Person* q = person(p.id);
            return !q || (!q->alive && !q->presumedDead) || q->quit;
        }
        if (p.kind == PartyKind::Outfit) {
            const Outfit* o = outfit(p.id);
            return !o || !o->alive;
        }
        return false;
    };
    inheritDebts();  // kin take up the claims of the dead, and the honourable their debts
    std::erase_if(ledger_, [&](const LedgerEntry& e) { return gone(e.debtor) || gone(e.creditor); });
    for (auto& [hold, r] : renown_) r = std::max(0.0f, r - kRenownFade);
    for (auto& [hold, text] : tales_) log(EventKind::Favour, text, {}, kNoOutfit, kNoOutfit, hold, true);
    tales_.clear();

    for (auto& e : ledger_) {
        Person* d = e.debtor.kind == PartyKind::Person ? person(e.debtor.id) : nullptr;
        // Fading: the loyal remember, the greedy forget. The player's debts don't fade; patience runs out instead.
        if (!e.debtor.isPlayer()) {
            float fade = d ? kFavourFade[ti(d->temper)] : kOutfitFavourFade;
            if (e.kind == FavourKind::Life) fade *= kLifeFadeScale;
            e.favour -= fade;
            if (e.favour <= 0) continue;
        }
        // Loans grow by the day.
        if (e.kind == FavourKind::Loan) {
            e.gold = static_cast<int>(std::ceil(static_cast<float>(e.gold) * (1.0f + e.rate)));
            e.favour = std::min(200.0f, static_cast<float>(e.gold) / kGoldPerFavour);
        }
        // A creditor short of coin sells what the player owes him to a gang.
        if (e.debtor.isPlayer() && e.creditor.kind == PartyKind::Person && !e.sold) {
            Person* c = person(e.creditor.id);
            const Outfit* co = c ? outfit(c->outfit) : nullptr;
            if (c && (c->temper == Temper::Greedy || (co && co->money < kPoorOutfit)) && rng_.chance(kSellDebt)) {
                const Outfit* gang = nullptr;
                for (const auto& o : outfits_)
                    if (o.alive && o.kind == OutfitKind::Gang && holds(o, c->lastSeenHold) && roster(o.id).size() >= 2) gang = &o;
                if (gang) {
                    e.gold = std::max(e.gold, static_cast<int>(e.favour * kGoldPerFavour));
                    e.kind = FavourKind::Loan;
                    e.rate = kSoldRatePerDay;
                    e.due = now_ + static_cast<std::int64_t>(kSoldDays * kHoursPerDay);
                    e.sold = true;
                    e.creditor = Party::outfit(gang->id);
                    log(EventKind::Favour, std::format("{} needed coin, and sold what you owe {} to {}. They want {} septims, and they'll collect it their own way.",
                                                       c->displayName(), c->female ? "her" : "him", gang->name, e.gold),
                        { c->id }, gang->id, kNoOutfit, c->lastSeenHold, true);
                    continue;
                }
            }
        }
        // Debts between people are repaid when they're in the same place (off-screen: last seen in the same hold).
        if (d && e.creditor.kind == PartyKind::Person) {
            const Person* c = person(e.creditor.id);
            if (c && c->active() && !d->lastSeenHold.empty() && d->lastSeenHold == c->lastSeenHold &&
                rng_.chance(kNpcRepay * kRepayHaste[ti(d->temper)])) {
                e.favour -= kNpcRepayCost;
                ++e.repaid;
                e.lastRepaid = now_;
                if (e.favour <= 0) continue;
            }
        }
        // Outfits repay on shared ground: coin sent over.
        if (e.debtor.kind == PartyKind::Outfit && e.creditor.kind == PartyKind::Outfit && e.debtor.id != e.creditor.id) {
            Outfit* a = outfit(e.debtor.id);
            Outfit* b = outfit(e.creditor.id);
            if (a && b && a->alive && b->alive && sharesGround(*a, *b, nullptr) && rng_.chance(kOutfitRepay)) {
                const int coin = std::min(kOutfitRepayGold, a->money);
                a->money -= coin;
                b->money += coin;
                e.favour -= kOutfitRepayCost;
                ++e.repaid;
                e.lastRepaid = now_;
                if (e.favour <= 0) continue;
            }
        }
        // Ingrates: the player never paid it back (loans get collectors instead).
        if (e.debtor.isPlayer() && e.creditor.kind == PartyKind::Person && e.repaid == 0 && e.kind != FavourKind::Loan) {
            Person* c = person(e.creditor.id);
            if (c && static_cast<float>(now_ - e.made) / kHoursPerDay > kIngratePatienceDays[ti(c->temper)]) {
                c->metPlayer = true;
                c->grudge = std::min(200.0f, c->grudge + e.favour * kIngrateScale[ti(c->temper)] * settings_.grudgeScale);
                c->story.push_back({ dateOf(now_).year, "Helped the player once, and never saw a thing for it.", now_ });
                log(EventKind::Grudge, std::format("{} hasn't forgotten what {} did for you, or that you never paid it back. {} calls you an ingrate.", c->displayName(),
                                                   he(*c), He(*c)),
                    { c->id }, c->outfit, kNoOutfit, c->lastSeenHold, true);
                e.favour = 0;
                updateHate(*c);
                continue;
            }
        }
        // Oaths under pressure from his own outfit.
        if (d && e.creditor.isPlayer() && e.kind == FavourKind::Life && !e.resented && d->debt == Debt::Sworn) {
            Outfit* o = outfit(d->outfit);
            if (o && o->alive && o->playerHeat >= kOathPressureHeat && rng_.chance(kOathPressure[ti(d->temper)] * o->playerHeat / 100.0f)) {
                if (d->temper == Temper::Loyal) {
                    log(EventKind::QuitLife, std::format("{} left {} rather than break {} word to you.", d->displayName(), o->name, his(*d)), { d->id }, o->id,
                        kNoOutfit, d->lastSeenHold, true);
                    d->story.push_back({ dateOf(now_).year, std::format("Left {} rather than break his oath.", o->name), now_ });
                    if (o->leader == d->id) o->leader = kNoPerson;
                    d->outfit = kNoOutfit;
                    d->tier = Tier::None;
                } else {
                    e.favour = 0;
                    d->debt = Debt::None;
                    d->restUntil = 0;
                    d->resolve = Resolve::Hunts;
                    if (d->epithet.empty()) d->epithet = "Oathbreaker";
                    d->grudge = std::max(d->grudge, breakingPoint(d->temper) + 10);
                    d->story.push_back({ dateOf(now_).year, std::format("Broke his oath to the one who spared him, under pressure from {}.", o->name), now_ });
                    log(EventKind::Nemesis, std::format("Pressed by {}, {} broke {} oath to you. {} comes for you again, in shame.", o->name, d->displayName(), his(*d),
                                                        He(*d)),
                        { d->id }, o->id, kNoOutfit, d->lastSeenHold, true);
                    updateHate(*d);
                }
            }
        }
    }
    std::erase_if(ledger_, [](const LedgerEntry& e) { return e.favour <= 0; });

    // Indebted officers soften their outfit's heat; an indebted leader keeps it from hunting you unprovoked.
    for (auto& o : outfits_) {
        if (!o.alive) continue;
        int officers = 0;
        bool leaderOwesLife = false;
        for (PersonId m : roster(o.id)) {
            const Person& q = people_.at(m);
            const float f = owed(Party::person(m), Party::player());
            if (f <= 0) continue;
            if (q.tier == Tier::Captain || q.tier == Tier::Lieutenant) ++officers;
            if (m == o.leader)
                for (const auto& e : ledger_) leaderOwesLife |= e.debtor == Party::person(m) && e.creditor.isPlayer() && e.kind == FavourKind::Life;
        }
        o.playerHeat = std::max(0.0f, o.playerHeat - kOfficerSoften * static_cast<float>(officers));
        auto seen = heatSeen_.find(o.id);
        const float before = seen != heatSeen_.end() ? seen->second : o.playerHeat;
        if (leaderOwesLife && o.playerHeat - before < kProvoked) o.playerHeat = std::min(o.playerHeat, kLeaderOwesCap);
        heatSeen_[o.id] = o.playerHeat;
    }

    // Debts feed relations.
    for (const auto& e : ledger_) {
        if (e.debtor.kind == PartyKind::Outfit && e.creditor.kind == PartyKind::Outfit && e.debtor.id != e.creditor.id) {
            Relation& r = relation(e.debtor.id, e.creditor.id);
            r.value = std::min(100.0f, r.value + e.favour * kOutfitDebtRelation);
        } else if (e.debtor.kind == PartyKind::Person && e.creditor.kind == PartyKind::Person) {
            const Person* a = person(e.debtor.id);
            const Person* b = person(e.creditor.id);
            if (a && b && a->outfit != kNoOutfit && b->outfit != kNoOutfit && a->outfit != b->outfit) {
                Relation& r = relation(a->outfit, b->outfit);
                r.value = std::min(100.0f, r.value + e.favour * kPersonDebtRelation);
            }
        }
    }

    // Wars: an outfit deep in a side's debt sends men; comrades save each other; a third outfit relieves the hard-pressed.
    for (auto& w : wars_) {
        if (!w.running()) continue;
        for (OutfitId side : { w.attacker, w.defender }) {
            const OutfitId enemy = side == w.attacker ? w.defender : w.attacker;
            for (auto& e : ledger_) {
                if (e.debtor.kind != PartyKind::Outfit || e.creditor != Party::outfit(side) || e.favour < kAllyThreshold) continue;
                Outfit* ally = outfit(e.debtor.id);
                // Only an outfit with ground in the contested hold can come to its creditor's side.
                if (!ally || !ally->alive || ally->id == enemy || !holds(*ally, w.hold) || relationValue(ally->id, enemy) >= 30 || !rng_.chance(kAllyChance))
                    continue;
                const int men = std::clamp(ally->men / 4, 0, 6);
                if (men < 2) continue;
                ally->men -= men;
                outfits_[side].men += men;
                Relation& r = relation(ally->id, enemy);
                r.value -= kAllyEnemyRelation;
                r.grievance += 5;
                std::string text = std::format("{} honour their debt to {} and send {} men against {}.", ally->name, outfits_[side].name, men, outfits_[enemy].name);
                spend(e, kAllyCost, text);
                log(EventKind::Favour, text, {}, ally->id, side, w.hold);
            }
        }
        if (rng_.chance(kWarRescue)) {
            const OutfitId side = rng_.chance(0.5f) ? w.attacker : w.defender;
            const OutfitId enemy = side == w.attacker ? w.defender : w.attacker;
            auto r = roster(side);
            if (r.size() >= 2) {
                const std::size_t i = static_cast<std::size_t>(rng_.range(0, static_cast<int>(r.size()) - 1));
                std::size_t j = static_cast<std::size_t>(rng_.range(0, static_cast<int>(r.size()) - 2));
                if (j >= i) ++j;
                recordRescue(Party::person(r[i]), Party::person(r[j]), Party::outfit(enemy), rng_.chance(kWarRescueLife), w.hold);
            }
        }
        if (rng_.chance(kWarRelief)) {
            const OutfitId pressed = w.defender;
            for (auto& third : outfits_) {
                if (!third.alive || third.id == w.attacker || third.id == w.defender || relationValue(third.id, pressed) < 20 || !holds(third, w.hold)) continue;
                owe(Party::outfit(pressed), Party::outfit(third.id), FavourKind::Service, kReliefFavour, std::format("{} relieved them in {}", third.name, w.hold));
                relation(third.id, pressed).value += kReliefRelation;
                log(EventKind::Favour, std::format("{} came to the relief of {} in {}. {} owe them for it.", third.name, outfits_[pressed].name, w.hold,
                                                   outfits_[pressed].name),
                    {}, third.id, pressed, w.hold);
                break;
            }
        }
    }

    // No repaying from afar: a debt whose parties never meet only fades.
    std::erase_if(ledger_, [](const LedgerEntry& e) { return e.favour <= 0; });
}

// Debts outlive people. A dead creditor's claim passes to his nearest kin ("my father saved your life"); a dead debtor's
// kin may honour what he owed, by temper (the loyal mostly do, the greedy never).
void World::inheritDebts() {
    using namespace rules;
    for (auto& e : ledger_) {
        for (const bool creditorSide : { true, false }) {
            Party& side = creditorSide ? e.creditor : e.debtor;
            if (side.kind != PartyKind::Person) continue;
            const Person* dead = person(side.id);
            if (!dead || dead->alive || dead->presumedDead) continue;
            Person* heir = nullptr;
            for (const auto& bond : dead->bonds) {
                if (bond.kind == BondKind::Friend || bond.kind == BondKind::Rival) continue;
                Person* q = person(bond.other);
                if (q && q->active()) {
                    heir = q;
                    break;
                }
            }
            const Party other = creditorSide ? e.debtor : e.creditor;
            if (!heir || other == Party::person(heir->id)) continue;  // no kin: the debt dies with him
            if (!creditorSide && !rng_.chance(kHonourInherited[ti(heir->temper)])) continue;
            side = Party::person(heir->id);
            e.favour *= kInheritedScale;
            e.heirOf = dead->displayName();
            if (creditorSide && e.debtor.isPlayer()) {
                e.made = now_;  // his patience starts anew
                e.repaid = 0;
                log(EventKind::Favour, std::format("{}, kin of the late {}, says you owe the family: \"{} {}.\"", heir->displayName(), dead->displayName(),
                                                   dead->first, e.kind == FavourKind::Life ? "saved your life" : e.kind == FavourKind::Loan ? "lent you coin" : "helped you"),
                    { heir->id, dead->id }, heir->outfit, kNoOutfit, heir->lastSeenHold, true);
            } else if (!creditorSide && e.creditor.isPlayer()) {
                log(EventKind::Favour, std::format("{} means to honour what {} owed you.", heir->displayName(), dead->displayName()), { heir->id, dead->id },
                    heir->outfit, kNoOutfit, heir->lastSeenHold, true);
            }
        }
    }
}

// ---- persistence (outfits by key: their ids are remapped on load) ---------------------------------------------------

void World::favoursToJson(void* rootPtr) const {
    json& root = *static_cast<json*>(rootPtr);
    auto party = [&](Party p) -> json {
        if (p.kind == PartyKind::Outfit) return json{ static_cast<int>(p.kind), outfit(p.id) ? outfit(p.id)->key : std::string{} };
        return json{ static_cast<int>(p.kind), p.id };
    };
    json entries = json::array();
    for (const auto& e : ledger_) {
        entries.push_back({ { "id", e.id }, { "d", party(e.debtor) }, { "c", party(e.creditor) }, { "k", static_cast<int>(e.kind) }, { "f", e.favour },
                            { "o", e.origin }, { "made", e.made }, { "paidAt", e.lastRepaid }, { "paid", e.repaid }, { "res", e.resented },
                            { "g", e.gold }, { "r", e.rate }, { "due", e.due }, { "col", e.lastCollect }, { "sold", e.sold }, { "heir", e.heirOf } });
    }
    json heat = json::array();
    for (const auto& [id, h] : heatSeen_)
        if (const Outfit* o = outfit(id)) heat.push_back({ o->key, h });
    json renown = json::object();
    for (const auto& [hold, r] : renown_) renown[hold] = r;
    json tales = json::array();
    for (const auto& [hold, text] : tales_) tales.push_back({ hold, text });
    root["favours"] = { { "next", nextEntry_ }, { "ledger", entries }, { "titles", titles_ }, { "heatSeen", heat }, { "renown", renown }, { "tales", tales } };
}

void World::favoursFromJson(const void* rootPtr) {
    const json& root = *static_cast<const json*>(rootPtr);
    if (!root.contains("favours")) {
        // A save from before the ledger: the mercy debts become entries.
        for (const auto& [id, p] : people_) {
            if (!p.alive || p.debt == Debt::None) continue;
            const bool resented = p.debt == Debt::Resented;
            owe(Party::person(id), Party::player(), FavourKind::Life, resented ? rules::kResentedLifeFavour : rules::kSwornLifeFavour, "spared by you", resented);
        }
        return;
    }
    const json& f = root["favours"];
    nextEntry_ = f.value("next", 1u);
    auto party = [&](const json& j, bool& ok) -> Party {
        const auto kind = static_cast<PartyKind>(j.at(0).get<int>());
        if (kind == PartyKind::Outfit) {
            const Outfit* o = outfitByKey(j.at(1).get<std::string>());
            ok &= o != nullptr;
            return o ? Party::outfit(o->id) : Party{};
        }
        return { kind, j.at(1).get<std::uint32_t>() };
    };
    for (const auto& ej : f.value("ledger", json::array())) {
        bool ok = true;
        LedgerEntry e;
        e.id = ej.value("id", 0u);
        e.debtor = party(ej.at("d"), ok);
        e.creditor = party(ej.at("c"), ok);
        if (!ok) continue;  // an outfit no longer in the data
        e.kind = static_cast<FavourKind>(ej.value("k", 0));
        e.favour = ej.value("f", 0.0f);
        e.origin = ej.value("o", "");
        e.made = ej.value("made", std::int64_t{ 0 });
        e.lastRepaid = ej.value("paidAt", std::int64_t{ 0 });
        e.repaid = ej.value("paid", 0);
        e.resented = ej.value("res", false);
        e.gold = ej.value("g", 0);
        e.rate = ej.value("r", 0.0f);
        e.due = ej.value("due", std::int64_t{ 0 });
        e.lastCollect = ej.value("col", std::int64_t{ 0 });
        e.sold = ej.value("sold", false);
        e.heirOf = ej.value("heir", "");
        ledger_.push_back(std::move(e));
    }
    titles_ = f.value("titles", std::vector<std::string>{});
    for (const auto& h : f.value("heatSeen", json::array()))
        if (const Outfit* o = outfitByKey(h.at(0).get<std::string>())) heatSeen_[o->id] = h.at(1).get<float>();
    for (const auto& [hold, r] : f.value("renown", json::object()).items()) renown_[hold] = r.get<float>();
    for (const auto& t : f.value("tales", json::array())) tales_.push_back({ t.at(0).get<std::string>(), t.at(1).get<std::string>() });
}

}  // namespace gb
