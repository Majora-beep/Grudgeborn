// What the player knows of people he has never met. One clue gives a name (the menu shows it, his figure stays black);
// two, and the player would know him anywhere. Clues come from a spared man who gives up the man above him (if his
// temper, his ties to the outfit and his fear of it let him), from papers in a cleared camp or a robbed strongbox, and
// from rumours and broadsheets. Famous lore leaders (Ulfric, the jarls) are known by sight from the start.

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

// "the Forsworn's captain Hrolf the Red", "Hrolf the Red and Ulla Stone-Fist"
std::string listOf(const std::vector<std::string>& names) {
    std::string s;
    for (std::size_t i = 0; i < names.size(); ++i) {
        if (i) s += i + 1 == names.size() ? " and " : ", ";
        s += names[i];
    }
    return s;
}

}  // namespace

Known World::known(const Person& p) const {
    if (p.metPlayer) return Known::BySight;
    if (const Outfit* o = outfit(p.outfit); o && o->loreLeaderFamous && !o->loreLeader.empty() && p.first == o->loreLeader) return Known::BySight;
    if (p.clues >= rules::kCluesBySight) return Known::BySight;
    return p.clues > 0 ? Known::Named : Known::No;
}

bool World::learnOf(PersonId id, int clues, const std::string& how) {
    Person* p = person(id);
    if (!p || clues <= 0) return false;
    const Known before = known(*p);
    if (before == Known::BySight) return false;
    p->clues = static_cast<std::uint8_t>(std::min(255, p->clues + clues));
    if (std::ranges::find(p->leads, how) == p->leads.end()) {
        p->leads.push_back(how);
        if (p->leads.size() > 4) p->leads.erase(p->leads.begin());
    }
    return known(*p) != before;
}

// How likely a beaten, spared man is to name the man above him. His temper sets it; how the mercy landed moves it;
// fear of his own (a hard leader, a secretive outfit) and the people he has in the outfit hold him back; an outfit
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
// Never his own kin or friend; for a betrayal, one the player doesn't know by sight yet if there is one.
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
            if (known(*q) != Known::BySight) fresh.push_back(id);
        }
        const auto& pick = forBetrayal && !fresh.empty() ? fresh : all;
        if (forBetrayal && fresh.empty()) continue;  // everyone at this rank is known: try higher up
        if (!pick.empty()) return pick[static_cast<std::size_t>(rng_.range(0, static_cast<int>(pick.size()) - 1))];
    }
    return kNoPerson;
}

std::string World::betrayal(Person& p, MercyOutcome out) {
    const PersonId sup = superiorOf(p);
    Person* s = person(sup);
    if (!s) return {};
    const Outfit* o = outfit(p.outfit);
    const bool hardLeader = [&] {
        const Person* l = o ? person(o->leader) : nullptr;
        return l && l->id != p.id && (l->temper == Temper::Cold || l->temper == Temper::Hothead) && !o->lastStand();
    }();
    if (!rng_.chance(talkChance(p, out))) {
        // Kept quiet. A coward says why, which tells the player something about the outfit too.
        if (p.temper == Temper::Coward && hardLeader && out != MercyOutcome::Humiliated && out != MercyOutcome::Enraged)
            return std::format(" {} wouldn't say who {} answers to: {} fears them more than you.", He(p), he(p), he(p));
        return {};
    }
    const bool scared = p.temper == Temper::Coward && hardLeader;
    const int clues = scared ? rules::kCluesSparedScared : rules::kCluesSpared;
    const std::string how = std::format("{} gave {} up, spared", p.displayName(), him(*s));
    learnOf(s->id, clues, how);
    p.story.push_back({ dateOf(now_).year, std::format("Spared by the player, he gave up {} of {}.", s->displayName(), o ? o->name : std::string("his own")) });
    if (scared)
        return std::format(" Shaking, {} whispered a name: {}, {} {}.", he(p), s->displayName(), o ? o->name + "'s" : std::string("his"), rankWord(s->tier));
    return std::format(" {} gave up who {} answers to: {}, {} {}, and told you enough to know {} on sight.", He(p), he(p), s->displayName(),
                       o ? o->name + "'s" : std::string("the"), rankWord(s->tier), him(*s));
}

// Orders in a cleared camp name the officers who ran it; a strongbox's ledger names the leader and whoever keeps it.
void World::papersFound(int camp, bool strongbox) {
    if (camp < 0 || camp >= static_cast<int>(camps_.size())) return;
    const Camp& c = camps_[static_cast<std::size_t>(camp)];
    const Outfit* o = outfit(c.holder != kNoOutfit ? c.holder : c.formerHolder);
    if (!o || o->kind == OutfitKind::Power) return;
    std::vector<PersonId> named;
    for (PersonId id : c.knowers)
        if (const Person* q = person(id); q && q->alive && q->outfit == o->id && named.size() < 2) named.push_back(id);
    if (strongbox && o->leader != kNoPerson) named.insert(named.begin(), o->leader);
    if (named.empty()) {  // no officer kept it: the orders still come from somewhere
        std::vector<PersonId> officers;
        for (PersonId id : roster(o->id))
            if (const Person* q = person(id); q && q->tier != Tier::Leader && officer(*q)) officers.push_back(id);
        if (!officers.empty()) named.push_back(officers[static_cast<std::size_t>(rng_.range(0, static_cast<int>(officers.size()) - 1))]);
    }
    const std::string how = strongbox ? std::format("the ledger in the strongbox at {}", c.name) : std::format("orders found at {}", c.name);
    std::vector<std::string> names;
    for (PersonId id : named) {
        const Person* q = person(id);
        if (q && learnOf(id, rules::kCluesPapers, how)) names.push_back(std::format("{} {}", rankWord(q->tier), q->displayName()));
    }
    if (names.empty()) return;
    log(EventKind::History,
        strongbox ? std::format("The ledger in {}'s strongbox at {} names {}.", o->name, c.name, listOf(names))
                  : std::format("Among the papers at {}: orders from {}'s {}.", c.name, o->name, listOf(names)),
        named, o->id, kNoOutfit, c.hold, true);
}

void World::heardOf(const std::vector<PersonId>& people, const std::string& how, const std::string& source) {
    std::vector<std::string> named, bySight;
    std::vector<PersonId> who;
    for (PersonId id : people) {
        const Person* q = person(id);
        if (!q || !q->alive || !officer(*q) || q->outfit == kNoOutfit) continue;
        if (!learnOf(id, rules::kCluesRumour, how)) continue;
        const Outfit* o = outfit(q->outfit);
        const std::string label = std::format("{}{} {}", o ? o->name + "'s " : std::string(), rankWord(q->tier), q->displayName());
        (known(*q) == Known::BySight ? bySight : named).push_back(label);
        who.push_back(id);
    }
    if (who.empty()) return;
    std::string text = source + ": ";
    if (!bySight.empty()) text += std::format("you've heard enough of {} to know {} on sight", listOf(bySight), bySight.size() > 1 ? "them" : "him");
    if (!bySight.empty() && !named.empty()) text += "; ";
    if (!named.empty()) text += std::format("{} {} a name to you now", listOf(named), named.size() > 1 ? "are" : "is");
    log(EventKind::History, text + ".", who, kNoOutfit, kNoOutfit, {}, true);
}

}  // namespace gb
