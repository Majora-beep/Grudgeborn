// Letters and the courier: the player writes, the world answers, pen pals send news, nemeses write first.
// Tuning: rules_letters.h. Types: gb/letters.h.
//
// Effects of an answer (a grudge bought down, a coward frightened out of the life, a meeting agreed) are carried on
// the reply and take hold when the reply reaches the player's mailbox, so nothing in the chronicle gives the answer
// away before the courier does.
#include "gb/world.h"

#include "gb/calendar.h"
#include "rules.h"
#include "letter_address.h"
#include "rules_letters.h"

#include <algorithm>
#include <cmath>
#include <format>
#include <nlohmann/json.hpp>

namespace gb {

using nlohmann::json;
namespace L = rules::letters;

const char* toString(LetterKind k) {
    static constexpr const char* n[]{ "Peace offer", "Threat", "Pay-off", "Letter", "Reply", "News", "Taunt", "Summons", "Debt", "Ransom note" };
    return n[static_cast<int>(k)];
}

const char* toString(LetterOutcome o) {
    static constexpr const char* n[]{ "unanswered", "accepted", "refused", "insulted", "meeting", "backed off", "angered", "quit the life", "warmed", "cold", "silent" };
    return n[static_cast<int>(o)];
}

namespace {

const char* he(const Person& p) { return p.female ? "she" : "he"; }
const char* him(const Person& p) { return p.female ? "her" : "him"; }

int ti(Temper t) { return static_cast<int>(t); }
int hi(Hate h) { return std::clamp(static_cast<int>(h), 0, 3); }

bool forgivingFaith(const std::string& faith) { return faith == "Mara" || faith == "Stendarr" || faith == "Arkay"; }

// What he holds against the player, in his words, from his weightiest memory.
std::string grievance(const Person& p) {
    const Memory* worst = nullptr;
    for (const auto& m : p.memories)
        if (!worst || m.weight > worst->weight) worst = &m;
    if (!worst) return "what you did";
    static const std::map<std::string, std::string, std::less<>> phrase{
        { "Insult", "your insults" }, { "Brawl", "that brawl" }, { "Assault", "the beating you gave me" }, { "ShotAt", "the arrow you loosed at me" },
        { "Robbery", "what you took from me" }, { "Theft", "what you stole" }, { "Pickpocket", "your hand in my purse" }, { "Intimidate", "your threats" },
        { "HorseAttacked", "what you did to my horse" }, { "HorseStolen", "my horse" }, { "KilledFriend", "my friend's death" },
        { "KilledKin", "my kin's blood on your hands" }, { "KilledComrade", "the comrades you cut down" }, { "Spared", "the shame of being spared by you" },
        { "Threat", "your threats" },
    };
    if (auto it = phrase.find(worst->what); it != phrase.end()) return it->second;
    if (worst->what.ends_with(" died")) return worst->what.substr(0, worst->what.size() - 5) + "'s death";
    return "what you did";
}

std::string relationWord(BondKind k, const Person& other) {
    switch (k) {
    case BondKind::Sibling: return other.female ? "sister" : "brother";
    case BondKind::Parent: return other.female ? "mother" : "father";
    case BondKind::Child: return other.female ? "daughter" : "son";
    case BondKind::Cousin: return "cousin";
    case BondKind::Spouse: return other.female ? "wife" : "husband";
    case BondKind::Friend: return "friend";
    case BondKind::Sworn: return other.female ? "shield-sister" : "shield-brother";
    default: return "old rival";
    }
}

std::string deity(const Person& p) { return p.faith.empty() || p.faith == "none" ? std::string("the Divines") : p.faith; }

}  // namespace

// ---- places and the road ---------------------------------------------------------------------------

std::string World::personHold(const Person& p) const {
    if (!p.lastSeenHold.empty()) return p.lastSeenHold;
    if (!p.homeHold.empty()) return p.homeHold;
    return data_.holds.empty() ? std::string{} : data_.holds.front();
}

std::int64_t World::courierHours(const std::string& from, const std::string& to) const {
    auto a = data_.holdMap.find(from), b = data_.holdMap.find(to);
    float hours = L::kUnknownHoldHours;
    if (a != data_.holdMap.end() && b != data_.holdMap.end()) {
        const float dx = a->second.first - b->second.first, dy = a->second.second - b->second.second;
        hours = L::kCourierBaseHours + std::sqrt(dx * dx + dy * dy) * L::kCourierHoursPerUnit;
    }
    auto island = [&](const std::string& h) { return std::ranges::find(data_.islandHolds, h) != data_.islandHolds.end(); };
    if (island(from) != island(to)) hours += L::kSeaCrossingHours;
    hours += checkpointDelay(kNoOutfit, from) + (to != from ? checkpointDelay(kNoOutfit, to) : 0.0f);  // roadblocks on the way
    return static_cast<std::int64_t>(std::ceil(hours));
}

Letter* World::letter(LetterId id) {
    for (auto& l : letters_)
        if (l.id == id) return &l;
    return nullptr;
}

const Letter* World::letter(LetterId id) const {
    for (const auto& l : letters_)
        if (l.id == id) return &l;
    return nullptr;
}

void World::markRead(LetterId id) {
    if (Letter* l = letter(id)) l->read = true;
}

bool World::penPal(PersonId id) const {
    auto it = penPals_.find(id);
    return it != penPals_.end() && it->second.regard >= L::kPenPalRegard;
}

std::vector<PersonId> World::correspondents() const {
    std::vector<PersonId> out;
    for (const auto& [id, p] : people_)
        if (p.metPlayer && p.alive && p.civilized()) out.push_back(id);
    // Nemeses first, then pen pals, then everyone else by name.
    std::ranges::sort(out, [&](PersonId a, PersonId b) {
        const Person &x = people_.at(a), &y = people_.at(b);
        auto rank = [&](const Person& p) { return p.nemesis ? 0 : penPal(p.id) ? 1 : 2; };
        if (rank(x) != rank(y)) return rank(x) < rank(y);
        return x.displayName() < y.displayName();
    });
    return out;
}

// ---- the player writes -----------------------------------------------------------------------------

World::SendResult World::sendLetter(LetterKind kind, PersonId to, int gold, const std::string& fromHold) {
    SendResult r;
    if (kind != LetterKind::Peace && kind != LetterKind::Threat && kind != LetterKind::PayOff && kind != LetterKind::Note) {
        r.why = "the courier only carries the player's own letters";
        return r;
    }
    const Person* p = person(to);
    if (!p || !p->alive) {
        r.why = "no one to deliver it to";
        return r;
    }
    if (!p->metPlayer) {
        r.why = std::format("you have never met {}", p->displayName());
        return r;
    }
    if (gold < 0 || (kind == LetterKind::Threat && gold > 0)) {
        r.why = "a threat carries no gold";
        return r;
    }
    if (kind == LetterKind::PayOff && gold <= 0) {
        r.why = "a pay-off needs gold";
        return r;
    }
    Letter l;
    l.id = nextLetterId_++;
    l.kind = kind;
    l.fromPlayer = true;
    l.person = to;
    l.gold = gold;
    l.fromHold = fromHold;
    l.toHold = personHold(*p);
    l.sent = now_;
    l.arrives = now_ + courierHours(fromHold, l.toHold);
    l.read = true;
    l.subject = std::format("{} to {}", toString(kind), p->displayName());
    l.body = gold > 0 ? std::format("Sent from {} with {} septims.", fromHold.empty() ? std::string("the road") : fromHold, gold)
                      : std::format("Sent from {}.", fromHold.empty() ? std::string("the road") : fromHold);
    letters_.push_back(std::move(l));
    if (auto it = penPals_.find(to); it != penPals_.end()) it->second.lastLetter = now_;
    r.ok = true;
    r.id = letters_.back().id;
    r.arrives = letters_.back().arrives;
    return r;
}

Letter& World::post(LetterKind kind, PersonId writer, const std::string& subject, std::string body, LetterId replyTo, int gold, OutfitId outfit) {
    Letter l;
    l.id = nextLetterId_++;
    l.kind = kind;
    l.person = writer;
    l.outfit = outfit;
    l.gold = gold;
    l.replyTo = replyTo;
    const Person* p = person(writer);
    l.fromHold = p ? personHold(*p) : std::string{};
    // Addressed to wherever the player last wrote from (the courier finds him from there), else the writer's hold.
    std::string to = l.fromHold;
    for (auto it = letters_.rbegin(); it != letters_.rend(); ++it)
        if (it->fromPlayer && !it->fromHold.empty()) {
            to = it->fromHold;
            break;
        }
    l.toHold = to;
    l.sent = now_;
    l.arrives = now_ + courierHours(l.fromHold, l.toHold);
    // Always to him by name, never "the Dragonborn", whatever line of the world the letter quotes (letter_address.h).
    l.subject = letters::byName(subject, playerName_);
    l.body = letters::byName(std::move(body), playerName_);
    letters_.push_back(std::move(l));
    return letters_.back();
}

// ---- the courier's rounds ----------------------------------------------------------------------------

void World::lettersHourly() {
    for (std::size_t i = 0; i < letters_.size(); ++i) {  // answer() appends: index, not iterators
        if (letters_[i].arrived || letters_[i].arrives > now_) continue;
        letters_[i].arrived = true;
        if (letters_[i].fromPlayer) {
            answer(letters_[i]);
            continue;
        }
        // A world letter reached the player's mailbox: what the answer meant takes hold now.
        Letter& l = letters_[i];
        if (const Person* w = person(l.person)) discoverOutfit(w->outfit, "a letter came from one of them");  // world_discovery.cpp
        discoverOutfit(l.outfit, "a letter came from them");
        if (l.kind != LetterKind::Reply || !l.effect.pending) continue;
        l.effect.pending = false;
        if (Letter* asked = letter(l.replyTo)) asked->outcome = l.effect.outcome;
        Person* p = person(l.person);
        if (!p) continue;
        const LetterEffect& e = l.effect;
        if (e.grudge != 0) {
            p->grudge = std::clamp(p->grudge + e.grudge * settings_.grudgeScale, 0.0f, 200.0f);
            p->memories.push_back({ now_, e.grudge > 0 ? "Threat" : "Letter", std::abs(e.grudge) / 40.0f });
        }
        if (e.regard != 0) {
            PenPal& pp = penPals_[p->id];
            pp.person = p->id;
            const bool was = pp.regard >= L::kPenPalRegard;
            pp.regard = std::clamp(pp.regard + e.regard, 0.0f, 100.0f);
            pp.lastLetter = now_;
            if (!was && pp.regard >= L::kPenPalRegard) {
                pp.lastNews = now_;
                p->story.push_back({ dateOf(now_).year, "Began writing letters to the player.", now_ });
            }
        }
        if (e.outfitHeat != 0)
            if (Outfit* o = outfit(p->outfit)) o->playerHeat = std::clamp(o->playerHeat + e.outfitHeat, 0.0f, 100.0f);
        if (e.quitLife && !p->quit && !keptByQuestline(*p)) {
            p->quit = true;
            p->goal = {};
            p->grudge = std::min(p->grudge, rules::breakingPoint(p->temper) * 0.3f);
            p->story.push_back({ dateOf(now_).year, "Frightened out of the life by a letter from the player.", now_ });
            log(EventKind::QuitLife, std::format("{} left {} and went home.", p->displayName(), outfit(p->outfit) ? outfit(p->outfit)->name : "the life"),
                { p->id }, p->outfit, kNoOutfit, p->homeHold, true);
        }
        if (e.meeting) meetings_.push_back({ p->id, e.meetHold, e.meetTown, now_ + std::int64_t{ L::kMeetWaitDays } * kHoursPerDay, e.trap, false });
        updateHate(*p);
        // A threat that angered him, or that a proud man or a hothead shrugged off: a death threat (world_threats.cpp).
        if (const Letter* asked = letter(l.replyTo); asked && asked->kind == LetterKind::Threat &&
            (e.outcome == LetterOutcome::Angered || (e.outcome == LetterOutcome::Refused && (p->temper == Temper::Proud || p->temper == Temper::Hothead))))
            takeThreat(*p);
    }
}

std::vector<LetterId> World::mailWaiting() const {
    std::vector<LetterId> out;
    for (const auto& l : letters_)
        if (!l.fromPlayer && l.arrived && !l.collected) out.push_back(l.id);
    return out;
}

World::Mail World::collectMail() {
    Mail m;
    for (auto& l : letters_) {
        if (l.fromPlayer || !l.arrived || l.collected) continue;
        l.collected = true;
        m.letters.push_back(l.id);
        if (l.kind == LetterKind::Ransom) kidnapLetterRead(l.id);  // world_kidnap.cpp: the deadline runs from now
        m.gold += l.gold;
        // A letter tells something of its writer: his temper in how he writes, where he is in where it came from;
        // a pen pal who likes writing lets slip more (his kin, his gods, what he fears).
        if (Person* w = person(l.person); w && l.kind != LetterKind::Reply) {
            const std::string how = std::format("a letter from {}", w->displayName());
            learn(w->id, Fact::Temper, how);
            if (!l.fromHold.empty() && w->lastSeenHold == l.fromHold) learn(w->id, Fact::Haunt, how);
            if (penPal(w->id)) {
                static constexpr Fact kPal[]{ Fact::Kin, Fact::Faith, Fact::Fear };
                learnSome(w->id, kPal, 1, how);
            }
        } else if (Person* r = person(l.person); r && l.kind == LetterKind::Reply) {
            learn(r->id, Fact::Temper, std::format("{}'s answer to your letter", r->displayName()));
        }
    }
    if (!m.letters.empty()) lastHeardFrom_ = now_;
    return m;
}

// ---- answering the player's letters ----------------------------------------------------------------

void World::answer(Letter& asked) {
    Person* pp = person(asked.person);
    const LetterId askedId = asked.id;
    const int gold = asked.gold;
    const LetterKind kind = asked.kind;
    const std::string askedHold = asked.toHold;  // post() may move the letters: copy what's needed first
    // Nobody left to read it: the courier brings it back, gold and all.
    if (!pp || !pp->alive) {
        const std::string who = pp ? pp->displayName() : std::string("the one you wrote to");
        Letter& back = post(LetterKind::Reply, kNoPerson, std::format("Returned: your letter to {}", who),
                            std::format("Your letter could not be delivered. {} is dead.{}", who, gold > 0 ? std::format(" Your {} septims are returned.", gold) : ""),
                            askedId, gold);
        back.fromHold = askedHold;
        back.arrives = now_ + courierHours(askedHold, back.toHold);
        back.effect.outcome = LetterOutcome::Silent;
        return;
    }
    Person& p = *pp;
    const int t = ti(p.temper), h = hi(p.hate);
    const float brk = rules::breakingPoint(p.temper);
    const std::string me = p.displayName();
    const std::string what = grievance(p);
    const std::string you = playerName_;
    const Outfit* o = outfit(p.outfit);
    const std::string theirs = o ? o->name : std::string("my people");
    const std::string hold = personHold(p);
    auto towns = data_.holdTowns.find(hold);
    const std::string town = towns != data_.holdTowns.end() && !towns->second.empty() ? rng_.pick(towns->second) : hold;
    const bool hostile = p.nemesis || p.grudge >= brk * 0.5f;

    LetterEffect e;
    e.pending = true;
    int refund = 0;
    std::string body;
    auto pick = [&](std::initializer_list<std::string> v) { return std::vector<std::string>(v)[static_cast<std::size_t>(rng_.range(0, static_cast<int>(v.size()) - 1))]; };

    // Earlier peace offers to him lately make another one worth less.
    int repeats = 0;
    for (const auto& l : letters_)
        if (l.fromPlayer && l.person == p.id && l.id != askedId && l.kind == LetterKind::Peace && now_ - l.sent < std::int64_t{ L::kRepeatDays } * kHoursPerDay) ++repeats;

    switch (kind) {
    case LetterKind::Peace: {
        if (p.grudge < 5 && !p.nemesis) {
            e.outcome = LetterOutcome::Warmed;
            e.regard = L::kNoteRegard[t] * 0.5f + (gold > 0 ? 5.0f : 0.0f);
            body = pick({ std::format("Forgive you? For what? You've done me no wrong that I know of. Still, it was kind of you to write.{}",
                                      gold > 0 ? std::format(" I'll drink your {} septims to your health.", gold) : ""),
                          std::format("I don't recall any quarrel between us, {}, but I'll take an apology over a blade any day.", you) });
            break;
        }
        if (p.hate == Hate::Murderous) {
            if (rng_.chance(L::kMurderousMeetChance[t])) {
                e.outcome = LetterOutcome::Meeting;
                e.meeting = true;
                e.trap = rng_.chance(L::kTrapChance[t][h]);
                e.meetHold = hold;
                e.meetTown = town;
                refund = gold;  // he wants no coin from you, only you
                body = pick({ std::format("Words. Come to {} and say them to my face. I'll be waiting.", town),
                              std::format("If you mean it, come to {} within three days and we'll end this, one way or another.", town) });
            } else {
                e.outcome = LetterOutcome::Refused;
                refund = gold;
                body = pick({ std::format("There will be no peace between us. Not over {}. Not while you draw breath.", what),
                              std::format("I burned your apology. I'd burn you with it if you stood close enough.{}", gold > 0 ? " Here is your filthy coin." : ""),
                              std::format("You think ink can wash out {}? Keep your letters. I'll come for my answer in person.", what) });
            }
            break;
        }
        if (p.temper == Temper::Proud && gold > 0) {
            e.outcome = LetterOutcome::Insulted;
            e.grudge = L::kInsultGrudge;
            refund = gold;
            body = pick({ std::format("You think I can be bought? Here is your gold back, every coin of it. I'll take what's owed me for {} another way.", what),
                          std::format("{} septims. Is that what my honour is worth to you? Take it back, and know that you've only made this worse.", gold) });
            break;
        }
        float chance = L::kPeaceBase[t][h] + L::kPeaceGoldPer100[t] * static_cast<float>(gold) / 100.0f + L::kPeaceWarmthBonus * p.traits.warmth -
                       L::kPeaceRepeatPenalty * static_cast<float>(repeats);
        if (forgivingFaith(p.faith)) chance += L::kPeacePietyBonus * std::max(0.0f, p.traits.piety);
        if (rng_.chance(std::clamp(chance, 0.0f, 0.98f))) {
            e.outcome = LetterOutcome::Accepted;
            e.grudge = -(L::kPeaceCut[t] + L::kPeaceCutPer100[t] * static_cast<float>(gold) / 100.0f);
            switch (p.temper) {
            case Temper::Greedy:
                body = gold > 0 ? std::format("Coin speaks plainer than apologies, and {} septims says a great deal. Consider the matter of {} closed.", gold, what)
                                : std::format("An apology doesn't fill a purse. But fine. I'll let {} lie.", what);
                break;
            case Temper::Cold: body = std::format("I have read your letter. Very well: I'll not come looking for you over {}. Don't mistake this for friendship.", what); break;
            case Temper::Coward: body = std::format("Thank the Nine. I accept, gladly. Let's never speak of {} again.", what); break;
            case Temper::Loyal: body = std::format("An honest apology is worth something. I'll hold you to your word, {}, as you can hold me to mine.", you); break;
            case Temper::Hothead: body = std::format("Fine. FINE. We're square over {}. Don't make me regret it.", what); break;
            case Temper::Proud: body = "You had the decency to put it in writing. I accept, this once."; break;
            default: body = std::format("Life's too short and the roads too long for old grudges. As far as {} goes, it's done.", what); break;
            }
            if (forgivingFaith(p.faith) && p.traits.piety > 0.3f) body += std::format(" {} teaches forgiveness. I'm trying.", p.faith);
            break;
        }
        if (rng_.chance(L::kMeetChance[t])) {
            e.outcome = LetterOutcome::Meeting;
            e.meeting = true;
            e.trap = rng_.chance(L::kTrapChance[t][h]);
            e.meetHold = hold;
            e.meetTown = town;
            body = pick({ std::format("Words on paper are cheap. Come to {} within three days and say it to my face. Then we'll see.", town),
                          std::format("If you mean it, come to {}. Alone. We'll settle this like honest folk.", town),
                          std::format("I'll hear you out, but not like this. I'll be in {} for three days.", town) });
            if (gold > 0) body += std::format(" I'll hold on to your {} septims until then.", gold);
            break;
        }
        e.outcome = LetterOutcome::Refused;
        refund = gold;
        body = pick({ std::format("Keep your words{}. {} isn't something a letter mends.", gold > 0 ? " and your coin" : "", what),
                      std::format("I read it twice. It changes nothing.{}", gold > 0 ? " Your gold is returned." : ""),
                      std::format("Sorry, are you? Not as sorry as you'll be. Don't write to me again.{}", gold > 0 ? " Take your money." : "") });
        break;
    }
    case LetterKind::Threat: {
        const float fear = o ? o->playerHeat * L::kThreatFearPerHeat : 0.0f;
        const float back = std::clamp(L::kThreatBackOff[t] + fear, 0.0f, 0.95f);
        const float anger = L::kThreatAnger[t];
        const float roll = rng_.range(0.0f, 1.0f);
        if (roll < back) {
            e.outcome = LetterOutcome::BackedOff;
            e.grudge = -L::kThreatCut[t];
            const float quit = L::kThreatQuitChance * (p.stress > L::kThreatQuitStress ? 2.0f : 1.0f);
            if (p.temper == Temper::Coward && p.outfit != kNoOutfit && rng_.chance(quit)) {
                e.outcome = LetterOutcome::QuitLife;
                e.quitLife = true;
                body = std::format("You win. I'm done with all of it: the sword, {}, everything. I'm going home to {}. You'll not see me again.", theirs,
                                   p.homeHold.empty() ? std::string("my family") : p.homeHold);
            } else if (p.temper == Temper::Coward) {
                body = pick({ "I want no trouble. You won't see me again, I swear it on my mother's grave.", "Please. Whatever I did, it's forgotten. Just leave me be." });
            } else if (p.temper == Temper::Greedy) {
                body = "No grudge is worth my neck, and you're not worth what it would cost me. We're done.";
            } else {
                body = pick({ "Noted. I have better uses for my time than you.", "Fine. Have it your way. I'm finished with you." });
            }
        } else if (roll < back + anger) {
            e.outcome = LetterOutcome::Angered;
            e.grudge = L::kThreatGrudge[t];
            if (p.temper == Temper::Loyal && o) {
                e.outcome = LetterOutcome::Angered;
                e.outfitHeat = L::kThreatLoyalHeat;
                body = std::format("I've shown your letter to my captain. {} will remember it, and so will I.", theirs);
            } else if (p.temper == Temper::Proud) {
                body = pick({ "No one threatens me and lives to boast of it.", std::format("You've made a mistake, {}. A big one.", you) });
            } else {
                body = pick({ "You dare threaten me? Come find me, then, and we'll see who bleeds.", std::format("Big words from someone hiding behind a courier. I'm in {}. Come and say them.", town),
                              "I'll nail your letter to my door, so I remember why I'm coming for you." });
            }
        } else {
            e.outcome = LetterOutcome::Refused;
            body = pick({ "Is that meant to frighten me?", "I've been threatened by better. Try harder.", "I used your letter to light my fire. Thank you for the warmth." });
        }
        break;
    }
    case LetterKind::PayOff: {
        const float perPoint = L::kSeptimsPerPoint[t];
        if (perPoint <= 0) {  // the proud
            e.outcome = LetterOutcome::Insulted;
            e.grudge = L::kInsultGrudge;
            refund = gold;
            body = std::format("You think {} can be paid for? Here's your gold. Every coin. I'll collect what you really owe me in person.", what);
            break;
        }
        if (p.grudge < 5 && !p.nemesis) {
            e.outcome = LetterOutcome::Warmed;
            e.regard = 6;
            body = p.temper == Temper::Greedy ? std::format("I don't know what this is for, but {} septims is {} septims. Thank you kindly.", gold, gold)
                                              : std::format("You owe me nothing, {}. I've kept the coin for the temple, unless you want it back. You don't? Then thank you.", you);
            break;
        }
        float cut = static_cast<float>(gold) / perPoint;
        if (p.hate == Hate::Murderous) {
            if (p.temper != Temper::Greedy) {
                e.outcome = LetterOutcome::Refused;
                refund = gold;
                body = std::format("There isn't gold enough in all of Skyrim to pay for {}. Take it back.", what);
                break;
            }
            cut *= L::kPayOffMurderousScale;
        }
        if (cut < p.grudge * L::kPayOffMinCutShare) {
            e.outcome = LetterOutcome::Refused;
            refund = gold;
            body = pick({ std::format("Is this what you think {} is worth? Here's your pittance back.", what),
                          std::format("{} septims? I've spent more than that on ale since you wronged me. Try again, with real money.", gold) });
            break;
        }
        e.outcome = LetterOutcome::Accepted;
        e.grudge = -std::min(cut, p.grudge);
        const bool all = cut >= p.grudge - brk * 0.3f;
        body = all ? pick({ "Paid in full. As far as I'm concerned, we never met.", std::format("{} septims. That's fair. We're quits, {}.", gold, you) })
                   : pick({ std::format("{} septims buys you some peace, but not all of it. Don't cross me again.", gold),
                            std::format("I'll take your gold. Don't think it pays for all of {}.", what) });
        break;
    }
    case LetterKind::Note:
    default: {
        if (hostile) {
            e.outcome = p.temper == Temper::Cold || rng_.chance(0.4f) ? LetterOutcome::Silent : LetterOutcome::Cold;
            refund = gold;
            if (e.outcome == LetterOutcome::Silent) break;  // no answer at all; gold comes back by courier below
            body = pick({ "I don't know why you'd write to me. Leave me be.", std::format("After {}, you write to me as if we were friends? Don't.", what) });
            break;
        }
        e.outcome = LetterOutcome::Warmed;
        e.regard = L::kNoteRegard[t] + L::kNoteWarmthRegard * p.traits.warmth + (gold > 0 ? std::min(15.0f, static_cast<float>(gold) / 20.0f) : 0.0f);
        if (p.grudge > 0) e.grudge = -std::min(p.grudge, L::kNoteGrudgeCut + (gold > 0 ? static_cast<float>(gold) / 25.0f : 0.0f));
        std::string talk;
        if (!p.trade.empty()) talk = std::format("The {} trade keeps me busy, as ever.", p.trade);
        if (o) talk += std::format("{}Things with {} are much the same.", talk.empty() ? "" : " ", theirs);
        body = pick({ std::format("It was good to hear from you, {}. Things are quiet in {}. {}", you, town, talk),
                      std::format("Your letter found me in {}. {} May {} keep you on the road.", town, talk, deity(p)),
                      std::format("Well met, by letter at least! {} Write again, if the roads allow.", talk) });
        if (gold > 0) body += std::format(" And thank you for the {} septims. You didn't have to.", gold);
        break;
    }
    }

    if (e.outcome == LetterOutcome::Silent && body.empty()) {
        // No answer. Gold, if any, comes back with the courier's note.
        if (refund > 0) {
            Letter& back = post(LetterKind::Reply, kNoPerson, std::format("Returned: your letter to {}", me),
                                std::format("{} would not take your letter. Your {} septims are returned.", me, refund), askedId, refund);
            back.arrives += rng_.range(L::kReplyDelayMin, L::kReplyDelayMax);
            back.effect = e;
        } else if (Letter* a = letter(askedId)) {
            a->outcome = LetterOutcome::Silent;
        }
        return;
    }

    const bool warm = !hostile && e.outcome != LetterOutcome::Angered && e.outcome != LetterOutcome::Insulted;
    const std::string greet = warm ? pick({ std::format("{},", you), std::format("Friend {},", you), std::format("To {}, greetings.", you) })
                                   : pick({ std::format("{}.", you), std::format("To the one called {},", you), "You." });
    const std::string close = warm ? (body.find("keep you") == std::string::npos && rng_.chance(0.4f) ? std::format("May {} keep you.", deity(p))
                                                                                                      : pick({ "Your friend,", "Safe roads,", "With warm regards," }))
                                   : pick({ "", "Remember it.", "Don't write again." });
    const std::string sign = std::format("{}{}", me, o && p.tier != Tier::None ? std::format(", {} of {}", toString(p.tier), o->name) : std::string{});
    std::string full = std::format("{}\n\n{}\n\n{}{}{}\nWritten at {}, {}", greet, body, close, close.empty() ? "" : "\n", sign, town, formatDate(now_));
    if (refund > 0 && full.find("septims") == std::string::npos) full += std::format("\n\n(Your {} septims are enclosed.)", refund);
    Letter& reply = post(LetterKind::Reply, p.id, std::format("Re: your {} to {}", std::string(toString(kind)), me), std::move(full), askedId, refund);
    reply.arrives += rng_.range(L::kReplyDelayMin, L::kReplyDelayMax);
    reply.effect = e;
}

// ---- the world writes first ------------------------------------------------------------------------

void World::lettersDaily() {
    const std::int64_t day = kHoursPerDay;
    // Meetings nobody kept.
    for (auto& m : meetings_) {
        if (m.done || now_ <= m.until) continue;
        m.done = true;
        if (Person* p = person(m.person); p && p->alive && !m.trap) {
            p->grudge = std::min(200.0f, p->grudge + L::kMeetStoodUpGrudge * settings_.grudgeScale);
            p->memories.push_back({ now_, "Stood up", 0.3f });
            updateHate(*p);
        }
    }
    std::erase_if(meetings_, [&](const LetterMeeting& m) { return m.done && now_ - m.until > 30 * day; });

    // Pen pals drift away when nobody writes, and write their news when there is some.
    for (auto& [id, pp] : penPals_) {
        Person* p = person(id);
        if (!p || !p->alive) continue;
        if (now_ - pp.lastLetter > 14 * day) pp.regard = std::max(0.0f, pp.regard - L::kRegardFadePerDay);
        if (pp.regard < L::kPenPalRegard || now_ - pp.lastLetter < std::int64_t{ L::kNewsMinDays } * day || !rng_.chance(L::kNewsChancePerDay)) continue;
        // News: the newest chronicle entry about him, his kin and friends, or his outfit's wars, since he last wrote.
        const ChronicleEntry* news = nullptr;
        std::string line;
        for (auto it = chronicle_.rbegin(); it != chronicle_.rend() && it->hour > pp.lastNews; ++it) {
            const auto& e = *it;
            const bool aboutHim = std::ranges::find(e.people, id) != e.people.end();
            const Bond* bond = nullptr;
            for (const auto& b : p->bonds)
                if (std::ranges::find(e.people, b.other) != e.people.end()) bond = &b;
            const bool aboutOutfit = p->outfit != kNoOutfit && (e.a == p->outfit || e.b == p->outfit) &&
                                     (e.kind == EventKind::WarDeclared || e.kind == EventKind::Peace || e.kind == EventKind::NewLeader || e.kind == EventKind::CampTaken);
            if (e.player || (!aboutHim && !bond && !aboutOutfit)) continue;
            const Person* other = bond ? person(bond->other) : nullptr;
            const std::string rel = other ? std::format("my {} {}", relationWord(bond->kind, *other), other->displayName()) : std::string{};
            switch (e.kind) {
            case EventKind::Marriage: line = aboutHim ? "I've married! The priests of Mara bound us proper, and there was mead enough for half the hold." : std::format("{} has married. Mara bless them both.", rel); break;
            case EventKind::Promotion: line = aboutHim ? std::format("Big news: I've been made {} in {}. Me!", toString(p->tier), outfit(p->outfit) ? outfit(p->outfit)->name : "the outfit") : std::format("{} has risen in the world: {}", rel, e.text); break;
            case EventKind::Death:
            case EventKind::Killed: if (aboutHim) continue; line = std::format("I have sad news. {} is dead. {} I light a candle for {} at the shrine of Arkay.", rel.empty() ? "A friend" : rel, e.text, other ? him(*other) : "them"); break;
            case EventKind::Sick: line = aboutHim ? "I've been laid low with a sickness. The priests say I'll mend. I hope they're right." : std::format("{} has fallen sick. Pray for them.", rel); break;
            case EventKind::WarDeclared: line = std::format("There's war. {} I'd keep off the roads near {} if I were you.", e.text, e.hold.empty() ? "us" : e.hold); break;
            case EventKind::Peace: line = std::format("Good news for once: {}", e.text); break;
            case EventKind::NewLeader: line = std::format("We have new masters: {}", e.text); break;
            case EventKind::CampTaken: line = std::format("Word from the fighting: {}", e.text); break;
            case EventKind::Jailed: if (!aboutHim) continue; line = "I spent some days in the cells. Don't ask. I'm out now, and wiser for it."; break;
            default: if (!aboutHim && !bond) continue; line = std::format("You'll have heard, maybe: {}", e.text); break;
            }
            news = &e;
            break;
        }
        const auto towns = data_.holdTowns.find(personHold(*p));
        const std::string town = towns != data_.holdTowns.end() && !towns->second.empty() ? rng_.pick(towns->second) : personHold(*p);
        if (!news) {
            if (!rng_.chance(0.35f)) continue;  // nothing to tell: most of the time he doesn't write
            line = std::format("Nothing much to tell. {} is as cold as ever{}. I only thought I'd write.", town, p->trade.empty() ? "" : std::format(", and {} work keeps me busy", p->trade));
        } else {
            pp.lastNews = news->hour;
        }
        pp.lastLetter = now_;
        pp.regard = std::min(100.0f, pp.regard + L::kNewsRegard);
        post(LetterKind::News, id, std::format("News from {}", p->displayName()),
             std::format("{},\n\n{}\n\nWrite back when you can.\n{}\nWritten at {}, {}", playerName_, line, p->displayName(), town, formatDate(now_)));
    }

    // A nemesis writes first, now and then.
    if (now_ - lastTaunt_ >= std::int64_t{ L::kTauntMinDays } * day) {
        for (PersonId id : sortedIds(people_)) {  // id order: a loaded world walks it the same (world.h)
            auto& p = people_.at(id);
            if (!p.nemesis || !p.active() || p.hate < Hate::Vengeful || !p.civilized() || !rng_.chance(L::kTauntChancePerDay)) continue;
            const std::string what = grievance(p);
            std::string What = what;  // at the head of a sentence
            if (!What.empty() && What[0] >= 'a' && What[0] <= 'z') What[0] = static_cast<char>(What[0] - 'a' + 'A');
            const auto towns = data_.holdTowns.find(personHold(p));
            const std::string town = towns != data_.holdTowns.end() && !towns->second.empty() ? rng_.pick(towns->second) : personHold(p);
            static const std::array<const char*, 4> lines{
                "I haven't forgotten {0}. Every morning I wake and think of you. Sleep lightly.",
                "They tell me you've been seen on the roads. Good. Keep travelling. I'm not far behind. {1} will be paid for.",
                "I'm told I should let {0} go. I tried. I can't. So I'm coming instead.",
                "You'll know me when you see me. I'll be the last face you see. For {0}.",
            };
            const std::string body = std::vformat(lines[static_cast<std::size_t>(rng_.range(0, 3))], std::make_format_args(what, What));
            post(LetterKind::Taunt, id, std::format("A letter from {}", p.displayName()),
                 std::format("{}.\n\n{}\n\n{}\nWritten at {}, {}", playerName_, body, p.displayName(), town, formatDate(now_)));
            lastTaunt_ = now_;
            break;
        }
    }

    // Outfits that think well of the player ask for him (standing comes from whoever provides it).
    if (letterHooks_.standing) {
        for (const auto& o : outfits_) {
            if (!o.present() || o.kind == OutfitKind::Brood || o.kind == OutfitKind::Horde) continue;
            if (letterHooks_.standing(o.id) < L::kSummonsStanding) continue;
            if (auto it = lastSummons_.find(o.id); it != lastSummons_.end() && now_ - it->second < std::int64_t{ L::kSummonsMinDays } * day) continue;
            if (!rng_.chance(L::kSummonsChancePerDay)) continue;
            const Person* lead = person(o.leader);
            std::string camp;
            for (const auto& c : camps_)
                if (c.holder == o.id) camp = c.name;
            lastSummons_[o.id] = now_;
            post(LetterKind::Summons, lead ? lead->id : kNoPerson, std::format("A summons from {}", o.name),
                 std::format("{},\n\n{} has need of a friend like you. Come to {} when the roads allow, and ask for me.\n\n{}{}", playerName_, o.name,
                             camp.empty() ? std::string("us") : camp, lead ? lead->displayName() : o.name, lead ? std::format(", for {}", o.name) : std::string{}),
                 0, 0, o.id);
        }
    }

    // What the player owes (favours, loans): reminders from whoever is owed.
    if (letterHooks_.debtsOwed) {
        for (const auto& d : letterHooks_.debtsOwed()) {
            const Person* c = person(d.creditor);
            if (!c || !c->alive) continue;
            if (auto it = lastDebtReminder_.find(d.creditor); it != lastDebtReminder_.end() && now_ - it->second < std::int64_t{ L::kDebtReminderDays } * day) continue;
            lastDebtReminder_[d.creditor] = now_;
            post(LetterKind::Debt, d.creditor, std::format("A reminder from {}", c->displayName()),
                 std::format("{},\n\nYou still owe me for {}{}. I'm a patient {}, but not endlessly so.\n\n{}", playerName_, d.what,
                             d.amount > 0 ? std::format(": {} septims", d.amount) : std::string{}, c->female ? "woman" : "man", c->displayName()));
        }
    }

    // Keep the archive bounded: drop the oldest letters that are done with.
    while (static_cast<int>(letters_.size()) > L::kMaxLetters) {
        auto it = std::ranges::find_if(letters_, [](const Letter& l) { return l.arrived && (l.fromPlayer || l.collected) && !l.effect.pending; });
        if (it == letters_.end()) break;
        letters_.erase(it);
    }
}

// ---- meetings agreed by letter -------------------------------------------------------------------

std::optional<EncounterRequest> World::meetingEncounter(const PlayerContext& ctx) {
    for (auto& m : meetings_) {
        if (m.done || now_ > m.until || ctx.hold != m.hold || !ctx.inTown) continue;
        Person* p = person(m.person);
        m.done = true;
        if (!p || !p->active()) continue;
        EncounterRequest req{};
        req.lead = p->id;
        req.outfit = p->outfit;
        if (m.trap) {
            req.kind = EncounterKind::TownGrudge;
            for (PersonId id : roster(p->outfit))
                if (id != p->id && req.crew.size() < 3 && !untouchable(people_.at(id))) req.crew.push_back(id);
            req.reason = std::format("{} kept the meeting in {}, and brought friends", p->displayName(), m.town);
        } else {
            req.kind = EncounterKind::Meeting;
            req.reason = std::format("{} meets you in {} as agreed", p->displayName(), m.town);
            p->grudge = std::max(0.0f, p->grudge - L::kMeetHonestCut * settings_.grudgeScale);
            p->story.push_back({ dateOf(now_).year, std::format("Met the player in {} to settle their quarrel.", m.town), now_ });
            updateHate(*p);
        }
        return req;
    }
    return std::nullopt;
}

// ---- saving ------------------------------------------------------------------------------------------

void World::lettersToJson(json& root) const {
    json ls = json::array();
    for (const auto& l : letters_) {
        json j{ { "id", l.id }, { "k", static_cast<int>(l.kind) }, { "pl", l.fromPlayer }, { "p", l.person }, { "o", l.outfit }, { "g", l.gold },
                { "fh", l.fromHold }, { "th", l.toHold }, { "s", l.sent }, { "a", l.arrives }, { "ar", l.arrived }, { "c", l.collected },
                { "r", l.read }, { "re", l.replyTo }, { "out", static_cast<int>(l.outcome) }, { "sub", l.subject }, { "body", l.body } };
        if (!l.signer.empty()) j["sg"] = l.signer;
        if (l.effect.pending)
            j["fx"] = { { "out", static_cast<int>(l.effect.outcome) }, { "g", l.effect.grudge }, { "r", l.effect.regard }, { "h", l.effect.outfitHeat },
                        { "q", l.effect.quitLife }, { "m", l.effect.meeting }, { "t", l.effect.trap }, { "mh", l.effect.meetHold }, { "mt", l.effect.meetTown } };
        ls.push_back(std::move(j));
    }
    json ms = json::array();
    for (const auto& m : meetings_) ms.push_back({ { "p", m.person }, { "h", m.hold }, { "t", m.town }, { "u", m.until }, { "trap", m.trap }, { "done", m.done } });
    json pps = json::array();
    for (const auto& [id, pp] : penPals_) pps.push_back({ { "p", id }, { "r", pp.regard }, { "l", pp.lastLetter }, { "n", pp.lastNews } });
    json sum = json::array();
    for (const auto& [o, h] : lastSummons_) sum.push_back({ o, h });
    json debt = json::array();
    for (const auto& [p, h] : lastDebtReminder_) debt.push_back({ p, h });
    root["letters"] = { { "next", nextLetterId_ }, { "list", ls }, { "meetings", ms }, { "penPals", pps }, { "taunt", lastTaunt_ }, { "summons", sum },
                        { "debts", debt }, { "heard", lastHeardFrom_ } };
}

void World::lettersFromJson(const json& root) {
    if (!root.contains("letters")) return;  // a save from before letters
    const json& lj = root["letters"];
    nextLetterId_ = lj.value("next", LetterId{ 1 });
    for (const auto& j : lj.value("list", json::array())) {
        Letter l;
        l.id = j.at("id");
        l.kind = static_cast<LetterKind>(j.at("k").get<int>());
        l.fromPlayer = j.value("pl", false);
        l.person = j.value("p", kNoPerson);
        l.outfit = j.value("o", kNoOutfit);
        l.gold = j.value("g", 0);
        l.fromHold = j.value("fh", "");
        l.toHold = j.value("th", "");
        l.sent = j.value("s", std::int64_t{ 0 });
        l.arrives = j.value("a", std::int64_t{ 0 });
        l.arrived = j.value("ar", false);
        l.collected = j.value("c", false);
        l.read = j.value("r", false);
        l.replyTo = j.value("re", LetterId{ 0 });
        l.outcome = static_cast<LetterOutcome>(j.value("out", 0));
        l.subject = j.value("sub", "");
        l.body = j.value("body", "");
        l.signer = j.value("sg", "");
        if (j.contains("fx")) {
            const json& f = j["fx"];
            l.effect.pending = true;
            l.effect.outcome = static_cast<LetterOutcome>(f.value("out", 0));
            l.effect.grudge = f.value("g", 0.0f);
            l.effect.regard = f.value("r", 0.0f);
            l.effect.outfitHeat = f.value("h", 0.0f);
            l.effect.quitLife = f.value("q", false);
            l.effect.meeting = f.value("m", false);
            l.effect.trap = f.value("t", false);
            l.effect.meetHold = f.value("mh", "");
            l.effect.meetTown = f.value("mt", "");
        }
        letters_.push_back(std::move(l));
    }
    for (const auto& j : lj.value("meetings", json::array()))
        meetings_.push_back({ j.at("p"), j.value("h", ""), j.value("t", ""), j.value("u", std::int64_t{ 0 }), j.value("trap", false), j.value("done", false) });
    for (const auto& j : lj.value("penPals", json::array())) {
        PenPal pp;
        pp.person = j.at("p");
        pp.regard = j.value("r", 0.0f);
        pp.lastLetter = j.value("l", std::int64_t{ 0 });
        pp.lastNews = j.value("n", std::int64_t{ 0 });
        penPals_[pp.person] = pp;
    }
    lastTaunt_ = lj.value("taunt", std::int64_t{ 0 });
    for (const auto& j : lj.value("summons", json::array())) lastSummons_[j.at(0).get<OutfitId>()] = j.at(1).get<std::int64_t>();
    for (const auto& j : lj.value("debts", json::array())) lastDebtReminder_[j.at(0).get<PersonId>()] = j.at(1).get<std::int64_t>();
    lastHeardFrom_ = lj.value("heard", std::int64_t{ 0 });
}

}  // namespace gb
