// What the player knows of people he has never met: facts learned one at a time (Person::intel). His look (which shows
// his figure in the menu), his old wounds, what his race shrugs off, his temper and vices, his faith, where he is found,
// his secrets, his kin, how he fights, the heirloom he carries, the evening he keeps at an inn. They come from a spared
// man who gives up who he answers to (if his temper, his ties to the outfit and his fear of it let him: how much he
// tells, and what he can tell, depend on how freely he talks and how close he is to the man), from papers in a cleared
// camp or a robbed strongbox, and from rumours and broadsheets. Famous lore leaders are known by sight from the start.

#include "gb/world.h"

#include "gb/calendar.h"
#include "rules.h"

#include <algorithm>
#include <format>

namespace gb {
namespace {

const char* he(const Person& p) { return p.female ? "she" : "he"; }
const char* He(const Person& p) { return p.female ? "She" : "He"; }
const char* him(const Person& p) { return p.female ? "her" : "him"; }

int rankOrder(Tier t) {
    switch (t) {
    case Tier::Leader: return 0;
    case Tier::Captain: return 1;
    case Tier::Lieutenant: return 2;
    default: return 3;
    }
}

const char* rankWord(Tier t) {
    switch (t) {
    case Tier::Leader: return "leader";
    case Tier::Captain: return "captain";
    case Tier::Lieutenant: return "lieutenant";
    default: return "sworn man";
    }
}

bool officer(const Person& p) { return p.tier == Tier::Leader || p.tier == Tier::Captain || p.tier == Tier::Lieutenant; }

std::string listOf(const std::vector<std::string>& names) {
    std::string s;
    for (std::size_t i = 0; i < names.size(); ++i) {
        if (i) s += i + 1 == names.size() ? " and " : ", ";
        s += names[i];
    }
    return s;
}

// What learning a fact sounds like in a line: "his look and how he fights".
const char* factWord(Fact f) {
    switch (f) {
    case Fact::Look: return "his look";
    case Fact::Wounds: return "his old wounds";
    case Fact::Resist: return "what his blood shrugs off";
    case Fact::Temper: return "his temper and vices";
    case Fact::Faith: return "his gods";
    case Fact::Haunt: return "where he is found";
    case Fact::Secrets: return "what he knows";
    case Fact::Kin: return "his kin";
    case Fact::Style: return "how he fights";
    case Fact::Heirloom: return "the weapon he carries";
    case Fact::Routine: return "where he drinks, and when";
    case Fact::Fear: return "what he fears";
    default: return "something";
    }
}

std::string factsWords(const std::vector<Fact>& fs, const Person& about) {
    std::vector<std::string> w;
    for (Fact f : fs) {
        std::string s = factWord(f);
        if (about.female) {  // "his" -> "her" in the phrase
            for (std::size_t at; (at = s.find("his ")) != std::string::npos;) s.replace(at, 4, "her ");
            for (std::size_t at; (at = s.find(" he ")) != std::string::npos;) s.replace(at, 4, " she ");
        }
        w.push_back(s);
    }
    return listOf(w);
}

}  // namespace

bool World::knowsFact(const Person& p, Fact f) const {
    if (p.knows(f)) return true;
    // He has stood before him: his face, how he fights, what he is, how he took it, the marks the player left.
    if (p.metPlayer && (f == Fact::Look || f == Fact::Style || f == Fact::Resist || f == Fact::Temper || f == Fact::Wounds)) return true;
    if (f == Fact::Resist && known(p) == Known::BySight) return true;  // you can see what he is
    if (const Outfit* o = outfit(p.outfit); f == Fact::Look && o && o->loreLeaderFamous && !o->loreLeader.empty() && p.first == o->loreLeader) return true;
    return false;
}

Known World::known(const Person& p) const {
    if (p.metPlayer || p.knows(Fact::Look)) return Known::BySight;
    if (const Outfit* o = outfit(p.outfit); o && o->loreLeaderFamous && !o->loreLeader.empty() && p.first == o->loreLeader) return Known::BySight;
    return p.intel ? Known::Named : Known::No;
}

int World::factsKnown(const Person& p) const {
    int n = 0;
    for (int f = 0; f < static_cast<int>(Fact::Count); ++f) n += knowsFact(p, static_cast<Fact>(f));
    return n;
}

bool World::learn(PersonId id, Fact f, const std::string& how) {
    Person* p = person(id);
    if (!p || knowsFact(*p, f)) return false;
    p->intel |= 1u << static_cast<int>(f);
    if (std::ranges::find(p->leads, how) == p->leads.end()) {
        p->leads.push_back(how);
        if (p->leads.size() > 6) p->leads.erase(p->leads.begin());
    }
    return true;
}

std::vector<Fact> World::learnSome(PersonId id, std::span<const Fact> pool, int n, const std::string& how) {
    std::vector<Fact> out;
    const Person* p = person(id);
    if (!p) return out;
    std::vector<Fact> open;
    for (Fact f : pool)
        if (!knowsFact(*p, f)) open.push_back(f);
    while (n-- > 0 && !open.empty()) {
        const std::size_t i = static_cast<std::size_t>(rng_.range(0, static_cast<int>(open.size()) - 1));
        if (learn(id, open[i], how)) out.push_back(open[i]);
        open.erase(open.begin() + static_cast<std::ptrdiff_t>(i));
    }
    return out;
}

// How likely a beaten, spared man is to talk about the man above him. His temper sets it; how the mercy landed moves
// it; fear of his own (a hard leader, a secretive outfit) and the people he has in the outfit hold him back; an outfit
// in its last stand has no one left to punish him.
float World::talkChance(const Person& p, MercyOutcome out) const {
    using namespace rules;
    float c = kTalkBase[static_cast<std::size_t>(p.temper)];
    switch (out) {
    case MercyOutcome::Softened:
    case MercyOutcome::Forgiven: c *= kTalkSoftened; break;
    case MercyOutcome::LifeDebt: c *= kTalkLifeDebt; break;
    case MercyOutcome::Broken: c *= kTalkBroken; break;
    case MercyOutcome::Rested:
    case MercyOutcome::GaveUp: c *= kTalkRested; break;
    case MercyOutcome::ResentedDebt: c *= kTalkResented; break;
    default: return 0.0f;  // humiliated, enraged, devoted to you or scheming: he tells you nothing
    }
    const Outfit* o = outfit(p.outfit);
    if (!o) return 0.0f;
    if (o->lastStand()) {
        c *= kTalkLastStand;
    } else {
        if (const Person* l = person(o->leader); l && l->id != p.id && (l->temper == Temper::Cold || l->temper == Temper::Hothead))
            c *= p.temper == Temper::Coward ? kTalkHardLeaderCoward : kTalkHardLeader;
        if (o->kind == OutfitKind::Cult || o->kind == OutfitKind::Covert) c *= kTalkSecretive;
    }
    for (const Bond& b : p.bonds) {
        if (b.kind == BondKind::Rival) continue;
        if (const Person* q = person(b.other); q && q->alive && q->outfit == p.outfit) c *= kTalkPerTie;
    }
    if (p.quirks & QTraitor) c *= kTalkTraitor;
    if (p.quirks & QBraggart) c *= kTalkBraggart;
    return std::clamp(c, 0.0f, kTalkMax);
}

// The man above him: a sworn man's lieutenant (or captain), a lieutenant's captain (or leader), a captain's leader.
// Never his own kin or friend; for a betrayal, the next rank up with someone the player still has things to learn about.
PersonId World::superiorOf(const Person& p, bool forBetrayal) {
    const Outfit* o = outfit(p.outfit);
    if (!o || p.tier == Tier::Leader) return kNoPerson;
    const int mine = rankOrder(p.tier);
    const auto close = [&](PersonId q) {
        return std::ranges::any_of(p.bonds, [&](const Bond& b) { return b.other == q && b.kind != BondKind::Rival; });
    };
    for (int r = mine - 1; r >= 0; --r) {
        std::vector<PersonId> fresh, all;
        for (PersonId id : roster(o->id)) {
            const Person* q = person(id);
            if (!q || q->id == p.id || rankOrder(q->tier) != r || close(id)) continue;
            all.push_back(id);
            if (factsKnown(*q) < static_cast<int>(Fact::Count)) fresh.push_back(id);
        }
        if (forBetrayal && fresh.empty()) continue;  // everything about this rank is known: try higher up
        const auto& pick = forBetrayal ? fresh : all;
        if (!pick.empty()) return pick[static_cast<std::size_t>(rng_.range(0, static_cast<int>(pick.size()) - 1))];
    }
    return kNoPerson;
}

std::string World::betrayal(Person& p, MercyOutcome out) {
    using namespace rules;
    Person* s = person(superiorOf(p));
    if (!s) return {};
    const Outfit* o = outfit(p.outfit);
    const bool hardLeader = [&] {
        const Person* l = o ? person(o->leader) : nullptr;
        return l && l->id != p.id && (l->temper == Temper::Cold || l->temper == Temper::Hothead) && !o->lastStand();
    }();
    if (!rng_.chance(talkChance(p, out))) {
        // Kept quiet. A coward says why, which tells the player something about the outfit too.
        if (p.temper == Temper::Coward && hardLeader) return std::format(" {} wouldn't say who {} answers to: {} fears them more than you.", He(p), he(p), he(p));
        return {};
    }
    // How much: a frightened coward gives one thing; gratitude, a traitor's nature or a braggart's mouth give more.
    const bool scared = p.temper == Temper::Coward && hardLeader;
    int n = scared ? 1 : kTalkFacts + rng_.range(0, 1);
    if (out == MercyOutcome::LifeDebt || out == MercyOutcome::Broken) ++n;
    if (p.quirks & QTraitor) n += 2;
    if (p.quirks & QBraggart) ++n;
    n = std::min(n, kTalkFactsMax);
    // What: the man directly above him he knows well (his habits, his kin, his old wounds); one further up he knows
    // by what the men say of him.
    static constexpr Fact kClose[]{ Fact::Look, Fact::Style, Fact::Temper, Fact::Haunt, Fact::Routine, Fact::Kin, Fact::Heirloom, Fact::Wounds, Fact::Faith, Fact::Fear };
    static constexpr Fact kFar[]{ Fact::Look, Fact::Style, Fact::Heirloom, Fact::Temper, Fact::Haunt };
    const bool near = rankOrder(p.tier) - rankOrder(s->tier) <= 1;
    const std::string how = std::format("{}, spared, talked", p.displayName());
    const auto got = near ? learnSome(s->id, kClose, n, how) : learnSome(s->id, kFar, n, how);
    if (got.empty()) return {};
    p.story.push_back({ dateOf(now_).year, std::format("Spared by the player, he talked about {} of {}.", s->displayName(), o ? o->name : std::string("his own")) });
    const std::string who = std::format("{}, {} {}", s->displayName(), o ? o->name + "'s" : std::string("the"), rankWord(s->tier));
    if (scared) return std::format(" Shaking, {} whispered about {}: {}.", he(p), who, factsWords(got, *s));
    return std::format(" {} talked about who {} answers to, {}: {}.", He(p), he(p), who, factsWords(got, *s));
}

std::string World::tellAbove(Person& p, float chance, int n, const std::string& how, const std::string& lead) {
    Person* s = person(superiorOf(p));
    if (!s || !rng_.chance(std::clamp(chance, 0.0f, rules::kTalkMax))) return {};
    static constexpr Fact kWhat[]{ Fact::Look, Fact::Haunt, Fact::Routine, Fact::Temper, Fact::Style, Fact::Fear };
    const auto got = learnSome(s->id, kWhat, n, how);
    if (got.empty()) return {};
    const Outfit* o = outfit(p.outfit);
    const std::string line = std::format("{} {} told you of {}, {}: {}.", lead, p.displayName(), s->displayName(),
                                         o ? o->name + "'s " + rankWord(s->tier) : std::string(rankWord(s->tier)), factsWords(got, *s));
    log(EventKind::History, line, { p.id, s->id }, p.outfit, kNoOutfit, p.lastSeenHold, true);
    return line;
}

// Orders in a cleared camp tell where its officers are found and what they keep; a strongbox's ledger gives up the
// leader's whereabouts, his secrets and the evenings he meets his people.
void World::papersFound(int camp, bool strongbox) {
    if (camp < 0 || camp >= static_cast<int>(camps_.size())) return;
    const Camp& c = camps_[static_cast<std::size_t>(camp)];
    const Outfit* o = outfit(c.holder != kNoOutfit ? c.holder : c.formerHolder);
    if (!o || o->kind == OutfitKind::Power) return;
    std::vector<PersonId> named;
    for (PersonId id : c.knowers)
        if (const Person* q = person(id); q && q->alive && q->outfit == o->id && named.size() < 2) named.push_back(id);
    if (named.empty()) {  // no officer kept it: the orders still come from somewhere
        std::vector<PersonId> officers;
        for (PersonId id : roster(o->id))
            if (const Person* q = person(id); q && q->tier != Tier::Leader && officer(*q)) officers.push_back(id);
        if (!officers.empty()) named.push_back(officers[static_cast<std::size_t>(rng_.range(0, static_cast<int>(officers.size()) - 1))]);
    }
    const std::string how = strongbox ? std::format("the ledger in the strongbox at {}", c.name) : std::format("orders found at {}", c.name);
    static constexpr Fact kOrders[]{ Fact::Haunt, Fact::Secrets, Fact::Routine };
    std::vector<std::string> told;
    std::vector<PersonId> who;
    auto take = [&](PersonId id, int n) {
        const Person* q = person(id);
        if (!q) return;
        if (const auto got = learnSome(id, kOrders, n, how); !got.empty()) {
            told.push_back(std::format("{} {} ({})", rankWord(q->tier), q->displayName(), factsWords(got, *q)));
            who.push_back(id);
        }
    };
    if (strongbox && o->leader != kNoPerson) take(o->leader, 2);
    for (PersonId id : named) take(id, 1);
    if (told.empty()) return;
    log(EventKind::History,
        strongbox ? std::format("The ledger in {}'s strongbox at {} tells you of {}.", o->name, c.name, listOf(told))
                  : std::format("Among the papers at {}: orders that tell you of {}'s {}.", c.name, o->name, listOf(told)),
        who, o->id, kNoOutfit, c.hold, true);
}

void World::heardOf(const std::vector<PersonId>& people, std::span<const Fact> pool, int n, const std::string& how, const std::string& source) {
    std::vector<std::string> told;
    std::vector<PersonId> who;
    for (PersonId id : people) {
        const Person* q = person(id);
        if (!q || !q->alive || !(officer(*q) || q->nemesis) || std::ranges::find(who, id) != who.end()) continue;
        const auto got = learnSome(id, pool, n, how);
        if (got.empty()) continue;
        const Outfit* o = outfit(q->outfit);
        told.push_back(std::format("{}{} {} ({})", o ? o->name + "'s " : std::string(), rankWord(q->tier), q->displayName(), factsWords(got, *q)));
        who.push_back(id);
    }
    if (who.empty()) return;
    log(EventKind::History, std::format("{}, you learn of {}.", source, listOf(told)), who, kNoOutfit, kNoOutfit, {}, true);
}

}  // namespace gb
