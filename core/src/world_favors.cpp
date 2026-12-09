// Favours and debts: the player, people and outfits owe each other. A rescue earns favour (a life saved, a debt); a debt
// is paid back in kind when the moment comes (a room at the inn, a warning, a sword in an ambush, a word with the guards,
// a purse, a hand pulling you out of a lost fight). The player's own debts run on the creditor's patience. Every number
// is in rules.h (the favours section).
#include "gb/world.h"

#include "gb/calendar.h"
#include "rules.h"

#include <algorithm>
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

void World::recordRescue(Party rescuer, Party rescued, std::optional<Party> attacker, bool lifeSaved, const std::string& hold) {
    using namespace rules;
    if (rescuer == rescued) return;
    Person* rp = rescued.kind == PartyKind::Person ? person(rescued.id) : nullptr;
    Person* sp = rescuer.kind == PartyKind::Person ? person(rescuer.id) : nullptr;
    if ((rescued.kind == PartyKind::Person && (!rp || !rp->alive)) || (rescuer.kind == PartyKind::Person && (!sp || !sp->alive))) return;
    const std::string from = attacker ? partyName(*attacker) : std::string("an attacker");
    const std::string where = hold.empty() ? std::string{} : " in " + hold;
    float worth = lifeSaved ? kLifeFavour : kRescueFavour;
    if (rp) worth *= kGratitude[ti(rp->temper)];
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
    // The player helping his creditor's crew pays a share of what he owes the creditor.
    if (rescuer.isPlayer() && rp && rp->outfit != kNoOutfit) {
        for (auto& e : ledger_) {
            if (!e.debtor.isPlayer() || e.favour <= 0) continue;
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
                                                                rescuer.isPlayer() ? std::string("the player") : partyName(rescuer), from, where) });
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
    p->story.push_back({ dateOf(now_).year, "Had his enemy at his feet, and let him live." });
    log(EventKind::Favour, std::format("{} had you beaten and let you live. You owe {} your life.", p->displayName(), p->female ? "her" : "him"), { p->id },
        p->outfit, kNoOutfit, p->lastSeenHold, true);
}

// ---- paying back -------------------------------------------------------------------------------------------------

bool World::repays(const Person& d, Repayment how, const MomentInfo* m, std::string_view hold) const {
    if (!d.alive || !d.active() || d.presumedDead || !d.civilized()) return false;
    const Outfit* o = outfit(d.outfit);
    const bool present = m && d.gameRef && std::ranges::find(m->nearby, d.gameRef) != m->nearby.end();
    const bool mending = d.restUntil > 0 && now_ < d.restUntil;
    switch (how) {
    case Repayment::Hospitality: return present && m->kind == Moment::Inn;
    case Repayment::Influence:
        return m && m->kind == Moment::Arrest && o && o->alive && holds(*o, m->hold) &&
               (o->key.starts_with("hold_") || o->kind == OutfitKind::Family || o->kind == OutfitKind::Guild || d.tier <= Tier::Captain);
    case Repayment::Life: return present && m->kind == Moment::NearDeath && d.temper != Temper::Coward && !mending;
    case Repayment::Muscle: return d.temper != Temper::Coward && !mending && !hold.empty() && d.lastSeenHold == hold;
    case Repayment::Information:
        return (o && (o->kind == OutfitKind::Covert || o->kind == OutfitKind::Gang || o->kind == OutfitKind::Guild)) || d.temper == Temper::Greedy ||
               d.temper == Temper::Drifter;
    case Repayment::Coin:
        return d.tier <= Tier::Lieutenant || (o && (o->money >= 1000 || o->kind == OutfitKind::Family || o->kind == OutfitKind::Guild));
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
        d->story.push_back({ dateOf(now_).year, "Paid his debt to the one who spared him, and is free to hunt him again." });
        text += std::format(" \"Now we're even. Next time we meet, it's with swords.\"");
        updateHate(*d);
    } else {
        if (e.kind == FavourKind::Life && d->debt == Debt::Sworn) d->debt = Debt::None;
        text += " \"We're even.\"";
    }
}

std::optional<RepayAction> World::repayAt(const MomentInfo& m) {
    using namespace rules;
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
    switch (how) {
    case Repayment::Hospitality:
        a.gold = kRoomPrice + kDrinkPrice;
        a.text = std::format("{} sees you come in and pays for your room and a drink.", a.debtorName);
        break;
    case Repayment::Influence: a.text = std::format("{} has a word with the guards. Your bounty in {} is paid.", a.debtorName, m.hold); break;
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
            if ((in || repays(*d, Repayment::Information, nullptr, hold)) && (!best || in || e.favour > best->favour) && !(insider && !in))
                best = &e, by = d, how = Repayment::Information, insider = in;
            else if (!insider && repays(*d, Repayment::Muscle, nullptr, hold) && e.favour >= kRepayCost[static_cast<std::size_t>(Repayment::Muscle)] &&
                     (!best || e.favour > best->favour))
                best = &e, by = d, how = Repayment::Muscle;
        };
        if (e.debtor.kind == PartyKind::Person) consider(e.debtor.id);
        else if (e.debtor.kind == PartyKind::Outfit)
            for (PersonId id : roster(e.debtor.id)) consider(id);
    }
    if (!best || !by || !rng_.chance(insider ? 0.9f : kAmbushHelp)) return std::nullopt;
    RepayAction a;
    a.kind = how;
    a.debtor = by->id;
    a.debtorRef = by->gameRef;
    a.debtorName = by->displayName();
    const std::string who = lead ? lead->displayName() : sender ? sender->name : std::string("someone");
    if (how == Repayment::Information) {
        a.cancelAmbush = rng_.chance(insider ? 0.8f : kAmbushCancel);
        a.text = a.cancelAmbush ? std::format("{} sends word: {} {} waiting for you on the road ahead. You take another way.", a.debtorName,
                                              sender ? sender->name : who, sender ? "are" : "is")
                                : std::format("{} sends word: the ones coming for you were sent by {}.", a.debtorName, who);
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
            if (e.debtor != me || e.creditor != him || e.favour <= 0 || pay <= 0) continue;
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
                p.story.push_back({ dateOf(now_).year, "Wronged by the one he owed. He owes nothing now." });
                log(EventKind::Grudge, std::format("You wronged {}, who owed you. {} owes you nothing now.", p.displayName(), He(p)), { p.id }, p.outfit, kNoOutfit,
                    p.lastSeenHold, true);
            } else if (e.debtor == me && e.creditor == him) {
                p.grudge = std::min(200.0f, p.grudge + e.favour * kWrongedCreditorScale * settings_.grudgeScale);
                e.favour = 0;
                p.story.push_back({ dateOf(now_).year, "Wronged by the very one he once helped." });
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
    std::erase_if(ledger_, [&](const LedgerEntry& e) { return gone(e.debtor) || gone(e.creditor); });

    for (auto& e : ledger_) {
        Person* d = e.debtor.kind == PartyKind::Person ? person(e.debtor.id) : nullptr;
        // Fading: the loyal remember, the greedy forget. The player's debts don't fade; patience runs out instead.
        if (!e.debtor.isPlayer()) {
            float fade = d ? kFavourFade[ti(d->temper)] : kOutfitFavourFade;
            if (e.kind == FavourKind::Life) fade *= kLifeFadeScale;
            e.favour -= fade;
            if (e.favour <= 0) continue;
        }
        // Ingrates: the player never paid it back.
        if (e.debtor.isPlayer() && e.creditor.kind == PartyKind::Person && e.repaid == 0) {
            Person* c = person(e.creditor.id);
            if (c && static_cast<float>(now_ - e.made) / kHoursPerDay > kIngratePatienceDays[ti(c->temper)]) {
                c->metPlayer = true;
                c->grudge = std::min(200.0f, c->grudge + e.favour * kIngrateScale[ti(c->temper)] * settings_.grudgeScale);
                c->story.push_back({ dateOf(now_).year, "Helped the player once, and never saw a thing for it." });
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
                    d->story.push_back({ dateOf(now_).year, std::format("Left {} rather than break his oath.", o->name) });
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
                    d->story.push_back({ dateOf(now_).year, std::format("Broke his oath to the one who spared him, under pressure from {}.", o->name) });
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
                if (!ally || !ally->alive || ally->id == enemy || relationValue(ally->id, enemy) >= 30 || !rng_.chance(kAllyChance)) continue;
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

    // Debtors far away pay in coin or in word.
    std::vector<const Person*> nemeses;
    for (const auto& [id, q] : people_)
        if (q.nemesis && q.active() && !q.lastSeenHold.empty()) nemeses.push_back(&q);
    for (auto& e : ledger_) {
        if (!e.creditor.isPlayer() || e.debtor.kind != PartyKind::Person || e.resented || e.favour <= 0) continue;
        Person* d = person(e.debtor.id);
        if (!d) continue;
        if (repays(*d, Repayment::Coin, nullptr, {}) && rng_.chance(kDailyGift)) {
            RepayAction a;
            a.kind = Repayment::Coin;
            a.debtor = d->id;
            a.debtorRef = d->gameRef;
            a.debtorName = d->displayName();
            a.gold = static_cast<int>(std::clamp(e.favour * kCoinPerFavour, kCoinMin, kCoinMax));
            a.text = std::format("A courier brings you a purse of {} septims from {}.", a.gold, a.debtorName);
            spend(e, static_cast<float>(a.gold) / kGoldPerFavourSpent, a.text);
            log(EventKind::Favour, a.text, { d->id }, d->outfit, kNoOutfit, {}, true);
            favourActions_.push_back(std::move(a));
        } else if (!nemeses.empty() && repays(*d, Repayment::Information, nullptr, {}) && rng_.chance(kDailyTip)) {
            const Person* n = nemeses[static_cast<std::size_t>(rng_.range(0, static_cast<int>(nemeses.size()) - 1))];
            if (n->id == d->id) continue;
            RepayAction a;
            a.kind = Repayment::Information;
            a.debtor = d->id;
            a.debtorRef = d->gameRef;
            a.debtorName = d->displayName();
            a.text = std::format("{} sends word: {} was last seen in {}.", a.debtorName, n->displayName(), n->lastSeenHold);
            spend(e, kRepayCost[static_cast<std::size_t>(Repayment::Information)], a.text);
            log(EventKind::Favour, a.text, { d->id, n->id }, d->outfit, kNoOutfit, {}, true);
            favourActions_.push_back(std::move(a));
        }
    }
    std::erase_if(ledger_, [](const LedgerEntry& e) { return e.favour <= 0; });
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
                            { "o", e.origin }, { "made", e.made }, { "paidAt", e.lastRepaid }, { "paid", e.repaid }, { "res", e.resented } });
    }
    json heat = json::array();
    for (const auto& [id, h] : heatSeen_)
        if (const Outfit* o = outfit(id)) heat.push_back({ o->key, h });
    root["favours"] = { { "next", nextEntry_ }, { "ledger", entries }, { "titles", titles_ }, { "heatSeen", heat } };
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
        ledger_.push_back(std::move(e));
    }
    titles_ = f.value("titles", std::vector<std::string>{});
    for (const auto& h : f.value("heatSeen", json::array()))
        if (const Outfit* o = outfitByKey(h.at(0).get<std::string>())) heatSeen_[o->id] = h.at(1).get<float>();
}

}  // namespace gb
