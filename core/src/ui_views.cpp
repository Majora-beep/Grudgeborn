// Grudgeborn's UI views (gb/ui.h): what the name card, the title card and the menu show, read from the World.
// Nothing here changes the world; every function takes it const.
#include "ui_views.h"

#include "gb/calendar.h"
#include "gb/news.h"
#include "rules.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <format>
#include <map>
#include <set>
#include <tuple>

namespace gb::ui {
namespace {

const char* him(const Person& p) { return p.female ? "her" : "him"; }
const char* his(const Person& p) { return p.female ? "her" : "his"; }
const char* he(const Person& p) { return p.female ? "she" : "he"; }

std::string fill(std::string s, const Person& p, const std::string& subject) {
    auto rep = [&](std::string_view key, std::string_view by) {
        for (auto at = s.find(key); at != std::string::npos; at = s.find(key, at + by.size())) s.replace(at, key.size(), by);
    };
    rep("{S}", subject);
    rep("{him}", him(p));
    rep("{his}", his(p));
    rep("{he}", he(p));
    return s;
}

std::string capitalize(std::string s) {
    if (!s.empty() && s[0] >= 'a' && s[0] <= 'z') s[0] = static_cast<char>(s[0] - 'a' + 'A');
    return s;
}

// The offense names (toString(Offense)) as clauses; kindnesses too, for his page.
struct Phrase {
    std::string_view key, text;
    bool kind;  // a kindness, not a grievance
};
constexpr Phrase kPhrases[]{
    { "Insult", "{S} insulted {him}", false },
    { "Brawl", "{S} brawled with {him}", false },
    { "Assault", "{S} attacked {him}", false },
    { "ShotAt", "{S} shot at {him}", false },
    { "Robbery", "{S} robbed {him}", false },
    { "Theft", "{S} stole from {him}", false },
    { "Pickpocket", "{S} picked {his} pocket", false },
    { "Intimidate", "{S} threatened {him}", false },
    { "HorseAttacked", "{S} attacked {his} horse", false },
    { "HorseStolen", "{S} stole {his} horse", false },
    { "KilledFriend", "{S} killed {his} friend", false },
    { "KilledKin", "{S} killed {his} kin", false },
    { "KilledComrade", "{S} killed {his} comrade", false },
    { "Spared", "{S} beat {him} and let {him} live", false },
    { "KickedWhileDown", "{S} kicked {him} while {he} was down", false },
    { "LootedWhileDown", "{S} robbed {him} as {he} lay beaten", false },
    { "Greeting", "{S} greeted {him}", true },
    { "Gift", "{S} gave {him} a gift", true },
    { "Help", "{S} helped {him}", true },
    { "Defused", "{S} talked {him} down", true },
    { "Mercy", "{S} showed {him} mercy", true },
    { "Healed", "{S} healed {him}", true },
    { "Drink", "{S} bought {him} a drink", true },
    { "Coin", "{S} gave {him} coin", true },
};

const Phrase* phraseFor(std::string_view key) {
    for (const auto& ph : kPhrases)
        if (ph.key == key) return &ph;
    return nullptr;
}

// A memory that is a kindness (it softens a grudge rather than explaining it).
bool kindMemory(const std::string& what) {
    std::string_view key = what;
    if (const auto paren = key.find(" ("); paren != std::string_view::npos) key = key.substr(0, paren);
    const Phrase* ph = phraseFor(key);
    return ph && ph->kind;
}

std::string holdName(const std::string& hold) { return hold.empty() ? std::string{} : holdTitle(hold); }

std::string outfitName(const World& w, OutfitId id);

// ---- the facts on his page (World::knowsFact): written from the world as it is, so they are always true ----------

std::string capFirst(std::string s) {
    if (!s.empty() && s[0] >= 'a' && s[0] <= 'z') s[0] = static_cast<char>(s[0] - 'a' + 'A');
    return s;
}

std::string joinWords(const std::vector<std::string>& v, const char* last = " and ") {
    std::string s;
    for (std::size_t i = 0; i < v.size(); ++i) {
        if (i) s += i + 1 == v.size() ? last : ", ";
        s += v[i];
    }
    return s;
}

std::string armWords(Arm a) {
    switch (a) {
    case Arm::Sword: return "sword";
    case Arm::WarAxe: return "war axe";
    case Arm::Mace: return "mace";
    case Arm::Dagger: return "dagger";
    case Arm::Greatsword: return "greatsword";
    case Arm::Battleaxe: return "battleaxe";
    case Arm::Warhammer: return "warhammer";
    case Arm::Bow: return "bow";
    default: return "weapon";
    }
}

// The lines about a person are written of a man; of a woman every "he", "him" and "his" in them is said right.
std::string ofHer(const std::string& text) {
    static constexpr std::pair<std::string_view, std::string_view> kWords[]{ { "he", "she" }, { "He", "She" }, { "him", "her" }, { "Him", "Her" }, { "his", "her" }, { "His", "Her" } };
    const auto letter = [](char c) { return std::isalpha(static_cast<unsigned char>(c)) != 0; };
    std::string out;
    for (std::size_t i = 0; i < text.size();) {
        std::size_t e = i;
        while (e < text.size() && letter(text[e])) ++e;
        if (e == i) {
            out += text[i++];
            continue;
        }
        const std::string_view word = std::string_view(text).substr(i, e - i);
        const auto it = std::ranges::find(kWords, word, &std::pair<std::string_view, std::string_view>::first);
        out += it != std::end(kWords) ? it->second : word;
        i = e;
    }
    return out;
}

std::vector<FactRow> factsOf(const World& w, const Person& p) {
    std::vector<FactRow> out;
    const int year = dateOf(w.now()).year;
    auto add = [&](Fact f, const char* key, const char* label, std::string text, int tone = 0) {
        FactRow r{ key, p.female ? ofHer(label) : std::string(label), {}, w.knowsFact(p, f), tone };
        if (r.known) r.text = p.female ? ofHer(text) : std::move(text);
        else r.tone = 0;
        out.push_back(std::move(r));
    };
    // Look: what he is, his age, the marks anyone would see.
    {
        std::vector<std::string> marks;
        if (p.injuries & IOneEye) marks.emplace_back("one eye");
        if (p.injuries & IScarredFace) marks.emplace_back("a scar across the face");
        if (p.injuries & IBrokenJaw) marks.emplace_back("a jaw that healed crooked");
        if (p.injuries & IBurned) marks.emplace_back("old burns");
        if (p.injuries & ILimp) marks.emplace_back("walks with a limp");
        if (p.injuries & IMaimedHand) marks.emplace_back("a maimed hand");
        const std::string race(toString(p.race));
        const bool vowel = !race.empty() && std::string("AEIOU").find(race[0]) != std::string::npos;
        std::string t = std::format("{} {} {}, {}", vowel ? "An" : "A", race, p.female ? "woman" : "man",
                                    p.alive ? std::format("about {}", (p.age(year) + 2) / 5 * 5) : std::string("dead now"));
        if (!marks.empty()) t += ": " + joinWords(marks);
        add(Fact::Look, "look", "Look", t + ".");
    }
    // Wounds: what the player's fights left him with, and what it costs him.
    {
        std::vector<std::string> v;
        int tone = 0;
        if (p.injuries & ILimp) v.emplace_back("slow on his feet (a limp)"), tone = -1;
        if (p.injuries & IMaimedHand) v.emplace_back("weaker with a blade (a maimed hand)"), tone = -1;
        if (p.injuries & IOneEye) v.emplace_back("a poor shot (one eye)"), tone = -1;
        if (p.injuries & IScarredFace) v.emplace_back("a scar across the face");
        if (p.injuries & IBrokenJaw) v.emplace_back("a jaw that healed crooked");
        if (p.injuries & IBurned) v.emplace_back("old burns");
        if (p.might < 0) v.emplace_back("lost his nerve: weaker than he was"), tone = -1;
        if (p.might > 0) v.emplace_back(std::format("stronger for his fights with you ({:+})", p.might));
        if (p.scars > 0) v.emplace_back(p.scars == 1 ? std::string("carries a scar from you") : std::format("carries {} scars from you", p.scars));
        add(Fact::Wounds, "wounds", "Old wounds", v.empty() ? std::string("No old wounds to speak of.") : capFirst(joinWords(v)) + ".", tone);
    }
    // Resist: what his blood gives him (Skyrim's own racial powers).
    {
        static constexpr std::pair<Race, const char*> kRace[]{
            { Race::Nord, "Half proof against frost." }, { Race::Dunmer, "Half proof against fire." },
            { Race::Breton, "A quarter proof against magic." }, { Race::Redguard, "Half proof against poison." },
            { Race::Argonian, "Half proof against disease; breathes under water." }, { Race::Bosmer, "Half proof against poison and disease." },
            { Race::Altmer, "Born to magic: deep reserves of magicka." }, { Race::Khajiit, "Sees in the dark; claws that cut." },
            { Race::Orsimer, "Flies into a berserk rage when hard pressed." }, { Race::Imperial, "A voice that can calm a fight." } };
        std::string t = "Nothing his blood gives him.";
        for (const auto& [r, text] : kRace)
            if (r == p.race) t = text;
        for (const auto& c : w.combatTraits(p)) t += " " + c.text;  // what his life made of him (world_traits.cpp)
        add(Fact::Resist, "resist", "His blood", t, 1);
    }
    // Temper and vices.
    {
        static constexpr std::pair<Quirk, const char*> kVice[]{ { QDrunk, "drinks hard" }, { QGambler, "gambles" }, { QBraggart, "brags" },
                                                               { QTraitor, "would sell out his own" }, { QHonest, "keeps his word" },
                                                               { QSuperstitious, "superstitious" }, { QSadist, "cruel" }, { QFamily, "lives for the family" },
                                                               { QSkoomaFiend, "takes skooma" } };
        static constexpr const char* kTemper[]{ "A hothead", "Proud", "Cold", "A coward", "Greedy", "Loyal", "A drifter" };
        std::vector<std::string> v;
        for (const auto& [q, text] : kVice)
            if (p.hasQuirk(q)) v.emplace_back(text);
        std::string t = kTemper[static_cast<int>(p.temper)];
        if (!v.empty()) t += "; " + joinWords(v);
        add(Fact::Temper, "temper", "Temper", t + ".", p.temper == Temper::Coward || p.hasQuirk(QTraitor) ? -1 : 0);
    }
    // Faith, and a Power's favour.
    {
        std::string t = p.faith.empty() || p.faith == "none" ? std::string("Keeps no gods") : "Prays to " + p.faith;
        int tone = 0;
        if (p.patron != kNoOutfit && p.patronFavour > 30) {
            t += std::format("; {} favours {}: expect help when he calls", outfitName(w, p.patron), him(p));
            tone = 1;
        }
        add(Fact::Faith, "faith", "Faith", t + ".", tone);
    }
    // Where he is found, and what he keeps.
    std::string knowerOf;
    for (const auto& c : w.camps())
        if (c.treasury && std::ranges::find(c.knowers, p.id) != c.knowers.end()) knowerOf = c.name;
    {
        std::string t = p.lastSeenHold.empty() ? std::string("No one can say where he is.") : std::format("Last seen in {}.", holdName(p.lastSeenHold));
        if (!knowerOf.empty()) t += std::format(" Keeps to {}.", knowerOf);
        if (p.jailed) t = "In a jarl's cells.";
        add(Fact::Haunt, "haunt", "Where he is found", t);
    }
    {
        std::vector<std::string> v;
        int tone = 0;
        if (!knowerOf.empty()) v.push_back(std::format("knows where {}'s strongbox is kept, at {}", outfitName(w, p.outfit), knowerOf)), tone = -1;
        if (p.debt == Debt::Sworn) v.push_back(std::format("owes you {} life", his(p)));
        if (p.resolve == Resolve::Schemer) v.emplace_back("pays others to come for you");
        add(Fact::Secrets, "secrets", "Secrets", v.empty() ? std::string("Nothing worth the asking.") : capFirst(joinWords(v)) + ".", tone);
    }
    {
        std::vector<std::string> v;
        static constexpr std::string_view kKin[][2]{ { "brother", "sister" }, { "father", "mother" }, { "son", "daughter" }, { "cousin", "cousin" },
                                                    { "husband", "wife" },    { "friend", "friend" }, { "rival", "rival" }, { "shield-brother", "shield-sister" } };
        for (const auto& b : p.bonds)
            if (const Person* q = w.person(b.other); q && b.kind != BondKind::Rival)
                v.push_back(std::format("{} {}{}{}", kKin[static_cast<int>(b.kind)][q->female ? 1 : 0], q->displayName(),
                                        q->outfit == p.outfit && q->outfit != kNoOutfit ? " (rides with him)" : "", q->alive ? "" : " (dead)"));
        add(Fact::Kin, "kin", "Kin", v.empty() ? std::string("No kin anyone knows of.") : capFirst(joinWords(v)) + ".");
    }
    // How he fights, his heirloom, his routine (world_kit.cpp).
    {
        std::string t;
        switch (p.style) {
        case Style::OneHandShield: t = std::format("A {} and a shield.", armWords(p.arm)); break;
        case Style::TwoHanded: t = std::format("A {}, two-handed.", armWords(p.arm)); break;
        case Style::DualWield: t = std::format("A {} in each hand.", armWords(p.arm)); break;
        case Style::Archer: t = "A bow, from a distance."; break;
        case Style::Mage:
            t = p.arm == Arm::Fire ? "Magic: fire." : p.arm == Arm::Frost ? "Magic: frost." : p.arm == Arm::Shock ? "Magic: lightning." : "Magic: he raises the dead and calls atronachs.";
            break;
        default: t = "Fights with whatever is to hand."; break;
        }
        add(Fact::Style, "style", "How he fights", t);
    }
    {
        const Heirloom& h = p.heirloom;
        std::string t = "Carries no weapon of note.";
        int tone = 0;
        if (!h.name.empty()) {
            t = std::format("{}, an enchanted {}{}.", h.name, armWords(h.arm), h.effect.empty() ? std::string{} : " that " + h.effect);
            if (h.lost) t += " You took it from him.";
            else tone = 1;
        }
        add(Fact::Heirloom, "heirloom", "Heirloom", t, tone);
    }
    {
        std::string t = "Keeps no habits anyone has noticed.";
        int tone = 0;
        if (const Inn* inn = w.innOf(p)) {
            t = std::format("Drinks at {} in {} on {} evenings, from {} until {}.", inn->name, inn->town, weekdayName(p.routine.weekday),
                            p.routine.from > 12 ? std::format("{} in the evening", p.routine.from - 12) : std::to_string(p.routine.from),
                            p.routine.to >= 24 ? std::string("midnight") : std::format("{}", p.routine.to - 12));
            tone = -1;  // you can find him there
        }
        add(Fact::Routine, "routine", "Routine", t, tone);
    }
    // What he fears: a weakness to use, and the player himself once he has beaten him often enough.
    {
        static constexpr const char* kFear[]{ "", "fire", "frost", "lightning", "the walking dead", "daedra", "wild beasts", "dragons", "spiders", "deep water" };
        std::string t = p.fear == Fear::Unset ? std::string("Nothing anyone has seen.") : capFirst(kFear[static_cast<int>(p.fear)]);
        if (p.fear == Fear::Fire && (p.injuries & IBurned)) t += ", since he was burned";
        if (p.fear != Fear::Unset) t += ".";
        if (p.defeats >= 3 && p.hate < Hate::Murderous) t += std::format(" And you: you have beaten {} {} times.", him(p), p.defeats);
        add(Fact::Fear, "fear", "What he fears", t, -1);
    }
    return out;
}

std::string rankOf(const Person& p) {
    switch (p.tier) {
    case Tier::Leader: return "Leader";
    case Tier::Captain: return "Captain";
    case Tier::Lieutenant: return "Lieutenant";
    default: return {};
    }
}

// The stars on his card, 1..5 (world_traits.cpp: his second wind reads them too).
int threatOf(const Person& p) { return threatStars(p); }

float grudgeShare(const Person& p) {
    const float worst = rules::breakingPoint(p.temper) + 60.0f;  // Murderous from here (World::updateHate)
    return std::clamp(p.grudge / std::max(1.0f, worst), 0.0f, 1.0f);
}

std::string statusOf(const World& w, const Person& p) {
    if (!p.alive) return "dead";
    if (p.presumedDead) return "presumed dead";
    if (p.jailed) return "in jail";
    if (p.quit) return "left the life";
    switch (p.resolve) {
    case Resolve::GaveUp: return "gave up on you";
    case Resolve::Devoted: return "in awe of you";
    case Resolve::Schemer: return "pays others to hunt you";
    default: break;
    }
    if (p.debt == Debt::Sworn) return p.female ? "owes you her life" : "owes you his life";
    if (p.debt == Debt::Resented && p.debtUntil > w.now()) return "honour-bound";
    if (p.restUntil > w.now()) return "mending";
    if (p.nemesis) return "hunting you";
    if (p.hate != Hate::None) return "hates you";
    return "holds a grudge";
}

std::string hateWord(const Person& p) { return p.hate != Hate::None ? std::string(toString(p.hate)) : p.grudge > 0 ? "Grudge" : std::string{}; }

std::string outfitName(const World& w, OutfitId id) {
    const Outfit* o = w.outfit(id);
    return o ? o->name : std::string{};
}

std::string ordinal(int n) {
    static constexpr const char* kWords[]{ "", "First", "Second", "Third", "Fourth", "Fifth", "Sixth", "Seventh", "Eighth", "Ninth", "Tenth" };
    if (n >= 1 && n <= 10) return kWords[n];
    const int t = n % 100;
    const char* suf = (t >= 11 && t <= 13) ? "th" : n % 10 == 1 ? "st" : n % 10 == 2 ? "nd" : n % 10 == 3 ? "rd" : "th";
    return std::format("{}{}", n, suf);
}

std::string partyName(const World& w, const Party& p) {
    switch (p.kind) {
    case PartyKind::Player: return "you";
    case PartyKind::Person: {
        const Person* q = w.person(p.id);
        return q ? q->displayName() : std::string("someone");
    }
    case PartyKind::Outfit: return outfitName(w, static_cast<OutfitId>(p.id));
    case PartyKind::Follower: {
        const Follower* f = w.followerById(p.id);
        return f ? f->displayName() : std::string("a companion");
    }
    }
    return {};
}

bool isHoldVisited(const World& w, const std::string& place) {
    const auto& v = w.player().visited;
    if (place.empty()) return false;
    if (std::ranges::find(v, place) != v.end()) return true;
    for (const auto& [hold, towns] : w.data().holdTowns)  // a town: its hold
        if (std::ranges::find(towns, place) != towns.end()) return std::ranges::find(v, hold) != v.end();
    return false;
}

}  // namespace

std::string memoryClause(const Person& p, const std::string& what) {
    // "Robbery (Lydia)": a companion did it.
    std::string key = what, subject = "you";
    if (const auto paren = what.find(" ("); paren != std::string::npos && what.ends_with(')')) {
        key = what.substr(0, paren);
        subject = what.substr(paren + 2, what.size() - paren - 3);
    }
    if (const Phrase* ph = phraseFor(key)) return fill(std::string(ph->text), p, subject);
    if (what == "Beat the player") return "beating you";
    if (what == "you let me down") return fill("how you let {him} down", p, subject);
    if (what == "you framed me") return fill("how you framed {him}", p, subject);
    if (what == "lied to the player's face") return "lying to your face";
    if (what.starts_with("The player freed me from ")) return fill("how you freed {him} from ", p, subject) + what.substr(25);
    if (what.starts_with("The player killed ")) return "how you killed " + what.substr(18);
    if (what == "beaten by the player") return fill("you beat {him}", p, subject);
    if (what == "spared by the player") return fill("you beat {him} and let {him} live", p, subject);
    if (what.starts_with("spared by the player, who ")) return fill("you beat {him}, ", p, subject) + what.substr(26) + ", and let " + him(p) + " live";
    if (what.starts_with("saw the player's ")) {
        const std::string crime = what.substr(17);
        static constexpr std::pair<std::string_view, std::string_view> kCrimes[]{
            { "Assault", "seeing you attack someone" }, { "Murder", "seeing you kill" }, { "Theft", "seeing you steal" },
            { "Pickpocket", "seeing you pick a pocket" }, { "Trespass", "seeing you trespass" }, { "HorseTheft", "seeing you steal a horse" },
        };
        for (const auto& [k, v] : kCrimes)
            if (crime == k) return std::string(v);
        return "seeing your crime";
    }
    if (what == "Threat") return "your threatening letter";
    if (what == "Letter") return "your letter";
    if (what == "Stood up") return "the meeting you never came to";
    if (what == "suspected over the lost treasury") return "being blamed for the treasury you robbed";
    if (what.starts_with("turned on the player")) return fill("the day {he} turned on you", p, subject);
    if (what.starts_with("wounded: ")) return fill("the wound you gave {him}: ", p, subject) + what.substr(9);
    if (what.ends_with(" died")) return "the death of " + what.substr(0, what.size() - 5);
    if (!what.empty() && what[0] >= 'A' && what[0] <= 'Z' && what.find(' ') != std::string::npos) {
        std::string s = what;  // a story line ("Took an arrow in the knee from the Dragonborn")
        s[0] = static_cast<char>(s[0] - 'A' + 'a');
        return s;
    }
    return what;
}

std::string why(const World& w, const Person& p) {
    (void)w;
    const Memory* best = nullptr;
    for (const auto& m : p.memories)
        if (!kindMemory(m.what) && (!best || m.weight > best->weight)) best = &m;
    return best ? memoryClause(p, best->what) : std::string{};
}

namespace {

// What he makes of the player, and its colour in the menu.
std::pair<std::string, std::string> mindFeeling(const World& w, const Mind& m) {
    const float o = w.mindOpinion(m);
    if (m.fear >= 60) return { "is terrified of you", "fear" };
    if (o <= -60) return { "hates you", "bad" };
    if (m.fear >= 35) return { "is afraid of you", "fear" };
    if (o <= -30) return { "dislikes you", "bad" };
    if (o <= -12) return { "is wary of you", "bad" };
    if (o >= 60 && m.bond == 4) return { "loves you", "good" };
    if (o >= 60) return { "is your friend", "good" };
    if (o >= 30) return { "likes you", "good" };
    if (o >= 12) return { "is warming to you", "good" };
    return { m.talks ? "has no strong opinion of you" : "knows you by sight", "" };
}

}  // namespace

std::optional<NameCard> nameCard(const World& w, std::uint32_t gameRef) {
    const Person* p = gameRef ? w.personByGameRefConst(gameRef) : nullptr;
    if (!p) {  // someone he only met: his name once he gave it, and what he makes of the player
        const Mind* m = gameRef ? w.mindByRef(gameRef) : nullptr;
        if (!m || (m->name.empty() && !m->named)) return std::nullopt;
        const auto [feeling, tone] = mindFeeling(w, *m);
        if (m->named && tone.empty()) return std::nullopt;
        NameCard c;
        c.name = m->displayName();
        if (!m->named) c.rank = m->role;
        if (!tone.empty()) c.line = feeling;
        return c;
    }
    if (!p->alive) return std::nullopt;
    NameCard c;
    c.name = p->displayName();
    c.outfit = outfitName(w, p->outfit);
    c.rank = rankOf(*p);
    c.nemesis = p->nemesis;
    c.level = w.levelOf(*p);
    const bool grudge = p->nemesis || p->hate != Hate::None || p->grudge >= 10;
    if (grudge) {
        c.hate = hateWord(*p);
        const std::string reason = why(w, *p);
        c.line = reason.empty() ? std::string("holds a grudge against you") : "remembers " + reason;
        return c;
    }
    if (p->debt == Debt::Sworn) c.line = std::format("owes you {} life", his(*p));
    else if (p->debt == Debt::Resented) c.line = std::format("owes you {} life, and hates you for it", his(*p));
    else
        for (const auto& [fid, g] : p->followerGrudges)
            if (g.hate != Hate::None || g.nemesis)
                if (const Follower* f = w.followerById(fid)) {
                    c.line = std::format("wants {} dead", f->displayName());
                    c.hate = std::string(toString(g.hate));
                    break;
                }
    if (c.line.empty() && p->regard >= 30) c.line = "thinks well of you";
    return c;  // anyone the world knows: his name and place, and what is between him and the player if anything (user, 2026-12-13)
}

std::optional<TitleCard> titleCard(const World& w, std::uint32_t gameRef) {
    const Person* p = gameRef ? w.personByGameRefConst(gameRef) : nullptr;
    if (!p || !p->alive || !p->nemesis) return std::nullopt;
    TitleCard t;
    t.name = p->fullName();
    t.epithet = p->epithet;
    t.display = p->displayName();
    const std::string rank = rankOf(*p), outfit = outfitName(w, p->outfit);
    t.subtitle = "Nemesis";
    if (!outfit.empty()) t.subtitle += rank.empty() ? " - " + outfit : std::format(" - {} of {}", rank, outfit);
    const std::string reason = why(w, *p);
    t.line = reason.empty() ? std::string("He has not forgotten you.") : capitalize(reason) + ".";
    if (p->female && reason.empty()) t.line = "She has not forgotten you.";
    if (p->encounters > 0) t.line += std::format(" {} meeting.", ordinal(p->encounters + 1));
    if (p->defeats > 0) t.line += p->defeats == 1 ? " You have beaten him once." : std::format(" You have beaten him {} times.", p->defeats);
    if (p->female) {
        for (auto at = t.line.find(" him"); at != std::string::npos; at = t.line.find(" him", at + 4)) t.line.replace(at, 4, " her");
    }
    t.taunt = w.taunt(p->id, TauntMoment::Intro);
    t.join = w.taunt(p->id, TauntMoment::Join);
    if (t.join.empty()) t.join = t.taunt;
    t.person = p->id;
    t.temper = std::string(toString(p->temper));
    t.rival = p->hate == Hate::Murderous || p->encounters >= 4 || p->tier == Tier::Leader || w.title().holder == p->id;
    return t;
}

std::vector<NemesisRow> nemesisList(const World& w) {
    std::vector<NemesisRow> out;
    for (const auto& [id, p] : w.people()) {
        const bool holds = p.metPlayer && p.resolve != Resolve::Devoted && (p.nemesis || p.hate != Hate::None || p.grudge >= 10);
        if (holds && (p.alive || p.nemesis)) {
            NemesisRow r;
            r.person = id;
            r.female = p.female;
            r.name = p.displayName();
            r.outfit = outfitName(w, p.outfit);
            r.rank = rankOf(p);
            r.hate = hateWord(p);
            r.grudge = grudgeShare(p);
            r.why = why(w, p);
            r.lastSeen = holdName(p.lastSeenHold);
            r.status = statusOf(w, p);
            r.nemesis = p.nemesis;
            r.alive = p.alive;
            r.met = true;
            r.known = true;
            r.threat = threatOf(p);
            r.encounters = p.encounters;
            r.defeats = p.defeats;
            r.mercies = p.mercies;
            r.scars = static_cast<int>(p.scars);
            out.push_back(std::move(r));
        }
        if (!p.alive) continue;
        for (const auto& [fid, g] : p.followerGrudges) {  // the companions' enemies
            if (g.hate == Hate::None && !g.nemesis) continue;
            const Follower* f = w.followerById(fid);
            if (!f) continue;
            NemesisRow r;
            r.person = id;
            r.female = p.female;
            r.name = p.displayName();
            r.outfit = outfitName(w, p.outfit);
            r.rank = rankOf(p);
            r.hate = std::string(toString(g.hate));
            r.grudge = std::clamp(g.grudge / 100.0f, 0.0f, 1.0f);
            r.lastSeen = holdName(p.lastSeenHold);
            r.nemesis = g.nemesis;
            r.met = p.metPlayer;
            r.known = w.known(p) == Known::BySight;
            r.named = w.known(p) != Known::No;
            r.facts = w.factsKnown(p);
            r.factsTotal = static_cast<int>(Fact::Count);
            r.threat = threatOf(p);
            r.encounters = g.encounters;
            r.against = f->displayName();
            r.status = g.nemesis ? "hunting " + f->name : "hates " + f->name;
            for (const auto& m : p.memories)  // what the companion did to him
                if (m.what.ends_with("(" + f->name + ")") && !kindMemory(m.what)) r.why = memoryClause(p, m.what);
            out.push_back(std::move(r));
        }
    }
    std::ranges::sort(out, [](const NemesisRow& a, const NemesisRow& b) {
        auto key = [](const NemesisRow& r) { return std::tuple(r.against.empty(), r.alive, r.nemesis, r.grudge); };
        if (key(a) != key(b)) return key(a) > key(b);
        return a.person < b.person;
    });
    return out;
}

// "Steward of the Broken Tusk", "smith in Whiterun", "" when he is nobody in particular.
std::string roleLine(const World& w, const Person& p) {
    if (p.outfit != kNoOutfit) {
        const std::string rank = rankOf(p);
        return rank.empty() ? outfitName(w, p.outfit) : std::format("{} of {}", rank, outfitName(w, p.outfit));
    }
    if (p.townlife.resident()) return p.trade.empty() ? "of " + p.townlife.town : std::format("{} in {}", p.trade, p.townlife.town);
    return p.trade;
}

// What the player knows about a job he took: only what he was told, has seen, or learned of the one it is about.
std::vector<std::string> jobNotes(const World& w, const PlayerJob& j, const Person* mark) {
    std::vector<std::string> out;
    const auto up = [](std::string s) { if (!s.empty()) s[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(s[0]))); return s; };
    if (mark) {
        const std::string name = mark->displayName(), He = mark->female ? "She" : "He", him = mark->female ? "her" : "him";
        const Known k = w.known(*mark);
        if (!mark->alive) out.push_back(std::format("{} is dead.", name));
        else if (mark->metPlayer) out.push_back(std::format("You have met {}.", him));
        else out.push_back(k == Known::BySight ? std::format("You have never spoken, but you would know {} on sight.", him) : std::format("You have never met {}.", him));
        // Where he is, and what is to be done when he is found: he has no place of his own to stand in (World::markComes).
        const JobType* t = w.data().jobs.type(j.type);
        if (mark->alive && t && !j.hold.empty() && w.markComes(j) && w.jobAwaited(j) == mark->id) {
            const std::string he = mark->female ? "she" : "he";
            out.push_back(std::format("{} is somewhere in {}. Stay out of doors there for a couple of hours{} and {} will cross your path.", He, holdName(j.hold),
                                      t->objective == JobObjective::Kill ? ", away from the towns," : "", he));
            if (t->objective == JobObjective::Meet) out.push_back(std::format("Speaking to {} is enough. Dead, {} earns you nothing.", him, he));
            if (t->objective == JobObjective::Deliver) out.push_back(std::format("Speak to {} to hand it over.", him));
        }
        const TownDebt* owed = nullptr;
        for (const auto& d : w.townDebts())
            if (j.type == "plea_collect" && d.id == j.plea) owed = &d;
        if (owed) {
            out.push_back(std::format("{} owes {} septims.", He, owed->gold));
            if (owed->stage == DebtStage::Hiding) out.push_back(std::format("{} slipped out of {} and camps somewhere in the wilds nearby.", He, owed->town));
        }
        if (mark->alive && mark->townlife.resident() && !(owed && owed->stage == DebtStage::Hiding)) out.push_back(std::format("{} lives in {}.", He, mark->townlife.town));
        int n = 0;
        for (const auto& f : factsOf(w, *mark))
            if (f.known && !f.text.empty() && n < 5) out.push_back(std::format("{}: {}", f.label, f.text)), ++n;
        for (const auto& l : mark->leads)
            if (n < 6) out.push_back(up(l) + (l.ends_with('.') ? "" : ".")), ++n;
    }
    for (auto& line : w.plannedNotes(j)) out.push_back(std::move(line));  // world_notices.cpp
    if (std::string pay = w.jobPayNote(j); !pay.empty()) out.push_back(std::move(pay));
    if (j.type == "plea_find" && j.stage == 0) {
        std::vector<std::string> names;
        for (PersonId id : w.askedAbout(j.id))
            if (const Person* p = w.person(id)) names.push_back(p->displayName());
        out.push_back(names.empty() ? "Nobody has been asked yet. Someone in town may have seen it." : std::format("You asked {}. No name yet.", joinWords(names)));
    }
    if (j.targetCamp >= 0 && j.targetCamp < static_cast<int>(w.camps().size())) {
        const Camp& c = w.camps()[static_cast<std::size_t>(j.targetCamp)];
        out.push_back(c.holder != kNoOutfit ? std::format("{} is held by {}.", up(c.name), outfitName(w, c.holder)) : std::format("{} stands empty, they say.", up(c.name)));
    }
    if (j.ambushes > 0) out.push_back(j.ambushes == 1 ? std::string("They have come for your charge once already.") : std::format("They have come for your charge {} times.", j.ambushes));
    if (j.purse > 0) out.push_back(std::format("You have a purse of {} septims that is not yours.", j.purse));
    if (j.targetOutfit != kNoOutfit && j.targetOutfit != j.employer && !(j.stage < 0 && j.type == "assassination")) out.push_back(std::format("{} will not forgive it, if they learn it was you.", up(outfitName(w, j.targetOutfit))));
    return out;
}

std::optional<PersonPage> personPage(const World& w, PersonId id) {
    const Person* p = w.person(id);
    if (!p) return std::nullopt;
    PersonPage pg;
    pg.person = id;
    pg.name = p->displayName();
    pg.epithet = p->epithet;
    pg.outfit = outfitName(w, p->outfit);
    pg.rank = rankOf(*p);
    pg.female = p->female;
    pg.race = std::string(toString(p->race));
    pg.temper = std::string(toString(p->temper));
    pg.trade = p->trade;
    pg.faith = p->faith == "none" ? std::string{} : p->faith;
    pg.patron = p->patron != kNoOutfit ? outfitName(w, p->patron) : std::string{};
    pg.home = holdName(p->homeHold);
    pg.age = p->alive ? std::to_string(p->age(dateOf(w.now()).year)) : std::string{};
    pg.hate = hateWord(*p);
    pg.status = p->metPlayer ? statusOf(w, *p) : (p->alive ? "never met you" : "dead");
    if (p->debt == Debt::Sworn) pg.debt = std::format("owes you {} life", his(*p));
    else if (p->debt == Debt::Resented) pg.debt = std::format("owes you {} life, and hates you for it", his(*p));
    static constexpr std::pair<Injury, std::string_view> kMarks[]{ { IScarredFace, "a scarred face" }, { IOneEye, "one eye" }, { ILimp, "a limp" },
                                                                   { IMaimedHand, "a maimed hand" }, { IBrokenJaw, "a broken jaw" }, { IBurned, "burn scars" } };
    for (const auto& [bit, text] : kMarks)
        if (p->injuries & bit) pg.marks.emplace_back(text);
    if (p->scars > 0) pg.marks.push_back(p->scars == 1 ? std::string("a scar from you") : std::format("{} scars from you", p->scars));
    if (p->crippled) pg.marks.emplace_back("crippled");
    // What he remembers, weightiest first, each once.
    std::vector<const Memory*> mem;
    for (const auto& m : p->memories) mem.push_back(&m);
    std::ranges::stable_sort(mem, [](const Memory* a, const Memory* b) { return a->weight > b->weight; });
    for (const Memory* m : mem) {
        std::string line = memoryClause(*p, m->what);
        if (line.empty() || std::ranges::find(pg.remembers, line) != pg.remembers.end()) continue;
        pg.remembers.push_back(std::move(line));
        if (pg.remembers.size() >= 8) break;
    }
    for (const auto& e : p->story) {
        const bool another = e.text.starts_with("Swore over ") || e.text.starts_with("Tracked down ");  // the "him" of these is someone else
        pg.story.push_back(std::format("4E {}: {}", e.year, p->female && !another ? ofHer(e.text) : e.text));
    }
    for (const auto& b : p->bonds) {
        const Person* q = w.person(b.other);
        if (!q) continue;
        static constexpr std::string_view kKin[][2]{ { "brother", "sister" }, { "father", "mother" }, { "son", "daughter" }, { "cousin", "cousin" },
                                                    { "husband", "wife" },    { "friend", "friend" }, { "rival", "rival" }, { "shield-brother", "shield-sister" } };
        const auto& word = kKin[static_cast<int>(b.kind)][q->female ? 1 : 0];
        pg.kin.push_back(std::format("{} {}{}", word, q->displayName(), q->alive ? "" : " (dead)"));
    }
    pg.encounters = p->encounters;
    pg.defeats = p->defeats;
    pg.mercies = p->mercies;
    pg.scars = static_cast<int>(p->scars);
    pg.threat = threatOf(*p);
    {
        const LevelView lv = w.levelView(*p);
        pg.level = lv.level;
        pg.levelGained = lv.gained;
        pg.levelProgress = lv.progress;
        pg.skills = lv.skills;
        pg.trains = lv.trains;
    }
    pg.grudge = grudgeShare(*p);
    pg.nemesis = p->nemesis;
    pg.alive = p->alive;
    pg.met = p->metPlayer;
    pg.known = w.known(*p) == Known::BySight;
    pg.named = w.known(*p) != Known::No;
    pg.leads = p->leads;
    pg.facts = factsOf(w, *p);
    pg.beatPlayer = p->beatPlayer;
    for (const auto& it : p->held) pg.took.push_back(it.count > 1 ? std::format("{} ({})", it.name, it.count) : it.name);
    if (w.title().holder == p->id) pg.title = w.title().epithet.empty() ? std::string("the one who beat the Dragonborn") : w.title().epithet;
    pg.fame = static_cast<int>(std::lround(w.fameOf(p->id)));
    pg.factsKnown = w.factsKnown(*p);
    // What the page shows elsewhere follows what he knows: a stranger's race, temper, faith and kin are facts to learn.
    if (!w.knowsFact(*p, Fact::Look)) pg.race.clear(), pg.age.clear(), pg.marks.clear();
    if (!w.knowsFact(*p, Fact::Temper)) pg.temper.clear();
    if (!w.knowsFact(*p, Fact::Faith)) pg.faith.clear(), pg.patron.clear();
    if (!w.knowsFact(*p, Fact::Kin)) pg.kin.clear();
    if (pg.met || pg.known) {  // one of the townsfolk: how he lives, and what befell him lately
        pg.life = w.lifeWords(*p);
        for (auto it = p->townlife.diary.rbegin(); it != p->townlife.diary.rend(); ++it) pg.diary.emplace_back(formatDay(it->first), it->second);
    }
    if (!w.knowsFact(*p, Fact::Haunt)) pg.home.clear();
    if (p->metPlayer) pg.why = why(w, *p);
    return pg;
}

// The chain of command, top down: the leader, every captain, every lieutenant (empty seats shown, so a
// shake-up's gaps are visible), then the named soldiers.
std::vector<ChainLink> chainOf(const World& w, const Outfit& o) {
    std::vector<ChainLink> out;
    const auto roster = w.roster(o.id);
    const auto tier = [&](Tier t, const char* rank, int seats) {
        int n = 0;
        for (PersonId id : roster) {
            const Person& p = *w.person(id);
            if (p.tier != t && !(t == Tier::Soldier && p.tier == Tier::None)) continue;
            ChainLink c;
            c.female = p.female;
            c.person = static_cast<std::uint32_t>(id);
            c.name = p.displayName();
            c.fullName = p.fullName();
            c.epithet = p.epithet;
            c.rank = rankOf(p);
            c.met = p.metPlayer;
            c.known = w.known(p) == Known::BySight;
            c.named = w.known(p) != Known::No;
            c.facts = w.factsKnown(p);
            c.factsTotal = static_cast<int>(Fact::Count);
            c.nemesis = p.nemesis;
            c.owes = p.debt != Debt::None;
            c.threat = threatOf(p);
            if (p.metPlayer) {
                c.hate = hateWord(p);
                c.line = why(w, p);
            }
            c.state = !c.hate.empty() ? c.hate : c.owes ? std::string("Owes you") : p.crippled ? std::string("Crippled")
                    : p.metPlayer ? std::string("Knows you") : std::string("Stranger");
            c.under = static_cast<std::uint32_t>(p.under);
            c.guardOf = static_cast<std::uint32_t>(p.guardOf);
            c.sworn = static_cast<std::uint32_t>(w.swornOf(id));
            if (p.lore && !p.loreRole.empty()) c.role = p.loreRole;  // the game's own officer: his place in the game
            else if (const Person* m = w.person(p.guardOf); m && m->active()) c.role = "Bodyguard of " + m->displayName();
            else if (const Person* b = w.person(p.under); b && b->active() && p.tier != Tier::Captain) c.role = "Answers to " + b->displayName();
            if (const Person* s = w.person(w.swornOf(id))) c.role += (c.role.empty() ? "" : ". ") + std::string(p.female ? "Shield-sister of " : "Shield-brother of ") + s->displayName();
            out.push_back(std::move(c));
            ++n;
        }
        for (; n < seats; ++n) out.push_back(ChainLink{ .rank = rank, .vacant = true });
        return n;
    };
    const std::size_t before = out.size();
    tier(Tier::Leader, "Leader", 0);
    if (out.size() == before)  // no leader the sim plays: the lore leader by name, or the seat empty
        out.push_back(o.loreLeader.empty() ? ChainLink{ .rank = "Leader", .vacant = true }
                                           : ChainLink{ .name = o.loreLeader, .rank = "Leader", .fullName = o.loreLeader, .threat = 3,
                                                        .known = o.loreLeaderFamous, .named = true });
    tier(Tier::Captain, "Captain", o.seatCaptains);
    tier(Tier::Lieutenant, "Lieutenant", o.seatLieutenants);
    tier(Tier::Soldier, "", 0);
    // Each rank's cards in the order of the men they answer to, so a captain's lieutenants sit together under him
    // (vacant seats last in their rank).
    std::map<std::uint32_t, std::size_t> at;
    for (std::size_t i = 0; i < out.size(); ++i)
        if (out[i].person) at[out[i].person] = i;
    const auto order = [&](const ChainLink& c) {
        if (c.vacant) return out.size() + 1;
        const std::uint32_t boss = c.guardOf ? c.guardOf : c.under;
        const auto it = at.find(boss);
        return it == at.end() ? out.size() : it->second;
    };
    for (const char* rank : { "Lieutenant", "" }) {
        auto first = std::ranges::find_if(out, [&](const ChainLink& c) { return c.rank == rank; });
        auto last = std::find_if(first, out.end(), [&](const ChainLink& c) { return c.rank != rank; });
        std::stable_sort(first, last, [&](const ChainLink& a, const ChainLink& b) { return order(a) < order(b); });
    }
    return out;
}

std::vector<FactionRow> factionList(const World& w) {
    std::vector<FactionRow> out;
    std::map<OutfitId, int> met;
    for (const auto& [id, p] : w.people())
        if (p.metPlayer && p.outfit != kNoOutfit) ++met[p.outfit];
    std::set<PersonId> killedByPlayer;
    for (const auto& e : w.chronicle())
        if (e.player && e.kind == EventKind::Killed && !e.people.empty()) killedByPlayer.insert(e.people.front());
    for (const auto& o : w.outfits()) {
        if (!o.alive) continue;
        FactionRow r;
        r.key = o.key;
        r.name = o.name;
        r.kind = std::string(toString(o.kind));
        r.power = o.power();
        if (r.power) {
            if (!o.awake) continue;  // a Power that hasn't stirred doesn't know the player yet
            r.standing = o.favour >= 50 ? "high favour" : o.favour >= 15 ? "favour" : o.favour <= -50 ? "wrath" : o.favour <= -15 ? "displeasure" : "watching";
            r.heat = o.favour;
            out.push_back(std::move(r));
            continue;
        }
        r.owesYou = w.standing(o.id, Party::player());
        r.youOwe = w.owed(Party::player(), Party::outfit(o.id));
        r.members = met.contains(o.id) ? met[o.id] : 0;
        // Known to the player (world_discovery.cpp), or as before: they know him, a debt, one of them met. Not fame
        // alone: even the armies and the holds wait until he talks with or encounters one of them (the user, 2026-12-19).
        if (!o.known && o.playerHeat < 1 && r.owesYou <= 0 && r.youOwe <= 0 && r.members == 0) continue;
        r.known = o.known;
        r.standing = std::string(toString(o.notoriety()));
        r.heat = o.playerHeat;
        if (r.owesYou > r.youOwe) r.favour = std::format("they owe you ({:.0f})", r.owesYou - r.youOwe);
        else if (r.youOwe > r.owesYou) r.favour = std::format("you owe them ({:.0f})", r.youOwe - r.owesYou);
        if (const Person* l = w.person(o.leader); l && l->active()) r.leader = l->displayName();
        else r.leader = o.loreLeader;
        r.named = static_cast<int>(w.roster(o.id).size());
        r.chain = chainOf(w, o);
        {  // the strength bars
            const OutfitDef* def = o.id < w.data().outfits.size() ? &w.data().outfits[o.id] : nullptr;
            const int start = def ? def->startMen + def->officers + def->soldiers + 1 : 20;
            r.strength = std::clamp(static_cast<float>(w.strength(o)) / static_cast<float>(std::max(1, start)), 0.0f, 1.0f);
            r.strengthWord = o.lastStand() ? "Broken" : r.strength >= 0.85f ? "Strong" : r.strength >= 0.6f ? "Holding" : r.strength >= 0.35f ? "Weakened" : "Weak";
            int camps = 0;
            for (const auto& c : w.camps()) camps += c.holder == o.id;
            const std::size_t startHolds = def ? std::max<std::size_t>(1, def->outfit.holds.size()) : std::max<std::size_t>(1, o.holds.size());
            r.ground = std::clamp((static_cast<float>(o.holds.size()) + 0.25f * static_cast<float>(camps)) / (static_cast<float>(startHolds) + 0.75f), 0.0f, 1.0f);
            r.menShare = std::clamp(static_cast<float>(o.men) / static_cast<float>(std::max(1, o.menCap)), 0.0f, 1.0f);
            r.money = std::clamp(static_cast<float>(o.money) / 3000.0f, 0.0f, 1.0f);
            r.supplyShare = std::clamp(static_cast<float>(o.supplies) / 100.0f, 0.0f, 1.0f);
        }
        for (const auto& [pid, p] : w.people()) {  // the fallen, newest first
            if (p.outfit != o.id || p.alive) continue;
            ++r.fallenCount;
            r.fallen.push_back(FallenLink{ .person = static_cast<std::uint32_t>(pid), .name = p.fullName(), .epithet = p.epithet, .rank = rankOf(p),
                                           .byPlayer = killedByPlayer.contains(pid), .hour = p.deathHour });
        }
        std::ranges::sort(r.fallen, [](const FallenLink& a, const FallenLink& b) { return a.hour > b.hour; });
        if (r.fallen.size() > 24) r.fallen.resize(24);
        r.men = o.men;
        for (const auto& h : o.holds) r.holds += (r.holds.empty() ? "" : ", ") + holdName(h);
        for (const auto& war : w.wars()) {
            if (!war.running() || (war.attacker != o.id && war.defender != o.id)) continue;
            const OutfitId other = war.attacker == o.id ? war.defender : war.attacker;
            r.wars.push_back(std::format("at war with {} over {}", outfitName(w, other), holdName(war.hold)));
        }
        for (const auto& c : w.camps())
            if (c.holder == o.id) r.camps.push_back(std::format("{} ({})", c.name, holdName(c.hold)));
        const StandingPerks pk = w.perks(o.id);
        if (pk.safeHaven) r.perks.emplace_back("safe haven in their camps");
        if (pk.guardsLookAway) r.perks.push_back(std::format("their guards forget crimes under {} septims", pk.minorCrimeGold));
        if (pk.discount > 0) r.perks.push_back(std::format("{:.0f}% off at their merchants", pk.discount * 100));
        if (o.away()) r.away = o.awayUntil < 0 ? std::string("gone from Skyrim for good") : "gone to " + (o.awayTo.empty() ? std::string("foreign parts") : o.awayTo);
        r.wealth = o.money >= 2000 ? "rich" : o.money >= 500 ? "getting by" : "poor";
        r.supplies = w.suppliesBurned(o.id) ? "supplies burned" : o.supplies >= 60 ? "well supplied" : o.supplies >= 25 ? "short of supplies" : "starving";
        if (o.lastStand()) {  // gone to ground (world_wipeout.cpp)
            const std::string at = o.fate.lastCamp.empty() ? std::string{} : " at " + o.fate.lastCamp;
            r.lastStand = o.fate.cornered ? "cornered" + at + ": only their base is left" : "gone to ground" + at;
        }
        out.push_back(std::move(r));
    }
    std::ranges::stable_sort(out, [](const FactionRow& a, const FactionRow& b) {
        if (a.power != b.power) return !a.power;
        const float ka = a.heat + a.owesYou + a.youOwe, kb = b.heat + b.owesYou + b.youOwe;
        return ka > kb;
    });
    return out;
}

namespace {

std::string dayOf(std::int64_t hour) {
    const std::string d = formatDay(hour);  // "17th of Last Seed, 4E 201"
    return d.substr(0, d.find(' '));
}
std::string monthOf(std::int64_t hour) {
    const Date d = dateOf(hour);
    return std::format("{}, 4E {}", monthName(d.month), d.year);
}
int monthKey(std::int64_t hour) {
    const Date d = dateOf(hour);
    return d.year * 12 + d.month;
}

// The hold a chronicle place belongs to: a hold's own key, or the hold a town is in ("" = all Skyrim).
std::string holdKeyOf(const World& w, const std::string& place) {
    if (place.empty() || w.data().holdTowns.contains(place)) return place;
    for (const auto& [hold, towns] : w.data().holdTowns)
        if (std::ranges::find(towns, place) != towns.end()) return hold;
    return place;
}

// The small line drawing a row carries (icons.js), by what kind of news it is.
const char* chronicleIcon(EventKind k) {
    switch (k) {
    case EventKind::Death: case EventKind::Execution: case EventKind::Funeral: return "skull";
    case EventKind::Killed: return "dagger";
    case EventKind::Fed: case EventKind::Drained: case EventKind::Turned: case EventKind::Cured: case EventKind::Dread:
    case EventKind::Beast: case EventKind::Hunt: return "fang";
    case EventKind::Flashpoint: case EventKind::Battle: case EventKind::Ambush: case EventKind::Brawl: case EventKind::Feud:
    case EventKind::Duel: case EventKind::Challenge: case EventKind::Raid: case EventKind::Sabotage: case EventKind::Roads: return "sword";
    case EventKind::Joined: case EventKind::Deserted: case EventKind::Betrayal: case EventKind::QuitLife: return "defect";
    case EventKind::WarDeclared: case EventKind::LastStand: case EventKind::WipedOut: return "flag";
    case EventKind::Truce: case EventKind::Peace: case EventKind::Alliance: case EventKind::AllianceBroken: return "scales";
    case EventKind::CampTaken: case EventKind::CampCleared: case EventKind::Checkpoint: return "tower";
    case EventKind::NewLeader: case EventKind::Promotion: case EventKind::Shakeup: case EventKind::Title: case EventKind::Raised: return "crown";
    case EventKind::Grudge: case EventKind::Nemesis: case EventKind::PlayerDefeated: return "brand";
    case EventKind::Forgiven: case EventKind::Favour: return "hands";
    case EventKind::PlayerDeed: case EventKind::Rescue: case EventKind::JobDone: return "star";
    case EventKind::Hired: case EventKind::JobFailed: return "scroll";
    case EventKind::Robbery: case EventKind::Gear: return "coin";
    case EventKind::Level: return "sword";
    case EventKind::Kidnapped: return "brand";
    case EventKind::Jailed: return "cross";
    case EventKind::Song: return "quill";
    case EventKind::Omen: return "eye";
    case EventKind::Drunk: return "glass";
    case EventKind::Unrest: return "ear";
    default: return "mark";
    }
}

// Only the rows that matter are coloured: the player's own (tan), news that changes who holds what (gold), and the
// deaths of people who mattered (red). Everything else is plain.
std::string chronicleMark(const World& w, const ChronicleEntry& e) {
    if (e.player) return "tan";
    switch (e.kind) {
    case EventKind::WarDeclared: case EventKind::Peace: case EventKind::Truce: case EventKind::WipedOut: case EventKind::LastStand:
    case EventKind::NewLeader: case EventKind::CampTaken:
        return "gold";
    case EventKind::Death: case EventKind::Drained: case EventKind::Turned: case EventKind::Execution: case EventKind::Nemesis: {
        const Person* p = e.people.empty() ? nullptr : w.person(e.people.front());
        return p && (p->nemesis || p->tier <= Tier::Captain || p->metPlayer) ? "red" : "";
    }
    default:
        return "";
    }
}

std::string sentence(std::string s) {
    if (s.empty()) return s;
    s = capFirst(s);
    if (s.back() != '.' && s.back() != '!' && s.back() != '?') s += '.';
    return s;
}

// Small news that comes in numbers (an outfit re-arming, a brawl, a stronghold's quarrel): three or more of one kind in
// one hold in one month are one row, under this heading, with the incidents under it.
const char* pileOf(EventKind k) {
    switch (k) {
    case EventKind::Gear: return "Arms and armour change hands";
    case EventKind::Brawl: return "Brawls and scuffles";
    case EventKind::Challenge: return "News from the strongholds";
    case EventKind::Unrest: return "Unrest";
    case EventKind::Hired: return "Work hired out";
    case EventKind::JobDone: return "Work done";
    case EventKind::JobFailed: return "Work gone wrong";
    case EventKind::Hunt: return "Hunters at work";
    case EventKind::Robbery: return "Robberies";
    case EventKind::Ambush: return "Ambushes on the roads";
    case EventKind::Roads: return "Blood on the roads";
    case EventKind::Raid: return "Raids";
    case EventKind::Sabotage: return "Sabotage";
    case EventKind::Jailed: return "In and out of the cells";
    case EventKind::Marriage: return "Weddings";
    case EventKind::Sick: return "Sickness";
    case EventKind::Drunk: return "Drink";
    case EventKind::Feud: return "Feuds";
    case EventKind::Joined: return "New blood";
    case EventKind::Deserted: return "Deserters";
    case EventKind::Promotion: case EventKind::Shakeup: return "New ranks";
    case EventKind::Fed: return "Pale and weak with marks on the neck";
    default: return nullptr;
    }
}

}  // namespace

// The Chronicle tab: what has happened since the player came to Skyrim, in the holds he has been to (and anything the
// outfits that know him do anywhere). The simulation's back-story before his arrival is left out: it is the world's
// memory, not history. A death is one row with the line that told how it happened; two outfits clashing again and again
// in one hold in one month are one row; so is small news that comes in numbers (pileOf).
std::vector<StandingNews> newsOf(const World& w, OutfitId outfit, PersonId person, const std::string& name, std::size_t max) {
    std::vector<StandingNews> out;
    const auto& ch = w.chronicle();
    for (auto it = ch.rbegin(); it != ch.rend() && out.size() < max && it->hour >= w.arrived(); ++it) {
        const bool his = outfit != kNoOutfit ? it->a == outfit || it->b == outfit
                                             : (person != kNoPerson && std::ranges::find(it->people, person) != it->people.end()) || (!name.empty() && it->text.find(name) != std::string::npos);
        const bool everywhere = it->hold.empty() && (it->kind == EventKind::WarDeclared || it->kind == EventKind::Peace || it->kind == EventKind::Truce);
        if (!his || it->kind == EventKind::Discovered || (!it->player && !everywhere && !isHoldVisited(w, it->hold))) continue;
        std::string month = monthOf(it->hour);
        month = month.substr(0, month.find(','));
        std::string text = sentence(it->text);
        if (out.empty() || out.back().text != text) out.push_back({ std::format("{} of {}", dayOf(it->hour), month), std::move(text) });
    }
    return out;
}

std::vector<ChronicleRow> chronicleRows(const World& w, std::size_t max) {
    std::set<OutfitId> known;  // outfits that know the player: their news reaches him wherever it happened
    for (const auto& o : w.outfits())
        if (o.playerHeat >= 10) known.insert(o.id);
    struct Line {
        const ChronicleEntry* e;
        ChronicleRow r;
        bool gone = false;
    };
    std::vector<Line> lines;
    const auto& ch = w.chronicle();
    for (auto it = ch.rbegin(); it != ch.rend() && lines.size() < max * 4; ++it) {
        const ChronicleEntry& e = *it;
        if (e.hour < w.arrived()) break;  // the years before the player: the world's back-story
        const bool global = e.hold.empty() && (e.kind == EventKind::WarDeclared || e.kind == EventKind::Peace || e.kind == EventKind::Truce ||
                                               known.contains(e.a) || known.contains(e.b));
        if (!e.player && !global && !isHoldVisited(w, e.hold)) continue;
        const std::string hk = holdKeyOf(w, e.hold);
        ChronicleRow r;
        r.hour = e.hour;
        r.date = formatDate(e.hour);
        r.day = dayOf(e.hour);
        r.month = monthOf(e.hour);
        r.kind = std::string(toString(e.kind));
        r.icon = chronicleIcon(e.kind);
        r.mark = chronicleMark(w, e);
        r.text = sentence(e.text);
        r.hold = hk.empty() ? std::string("Skyrim") : holdName(hk);
        r.holdKey = hk;
        r.player = e.player;
        if (e.kind == EventKind::Flashpoint && e.a != kNoOutfit && e.b != kNoOutfit) {
            // "Blood between A and B in Falkreath: a killing in a tavern." -> "A and B clash." + "A killing in a tavern."
            const auto colon = e.text.rfind(": ");
            r.detail = colon == std::string::npos ? std::string{} : sentence(e.text.substr(colon + 2));
            r.text = sentence(std::format("{} and {} clash", outfitName(w, e.a), outfitName(w, e.b)));
        }
        lines.push_back({ &e, std::move(r) });
    }
    // A death and the line that told how it happened, logged the same hour: one row, the telling's words, the death's mark.
    for (std::size_t i = 0; i < lines.size(); ++i) {
        const ChronicleEntry& d = *lines[i].e;
        if (d.kind != EventKind::Death || d.people.empty()) continue;
        const Person* p = w.person(d.people.front());
        if (!p || d.text != std::format("{} is dead.", p->displayName())) continue;  // only the bare "X is dead." gives way
        for (std::size_t j = 0; j < lines.size() && lines[j].e->hour >= d.hour; ++j) {  // newest first: stop past this hour
            if (j == i || lines[j].gone || lines[j].e->hour != d.hour) continue;
            const ChronicleEntry& t = *lines[j].e;
            const bool names = std::ranges::find(t.people, d.people.front()) != t.people.end() ||
                               t.text.find(p->displayName()) != std::string::npos || t.text.find(p->fullName()) != std::string::npos;
            if (!names) continue;
            ChronicleRow& r = lines[j].r;
            if (lines[i].r.mark == "red" && r.mark.empty()) r.mark = "red";
            if (r.icon != "sword" && r.icon != "dagger") r.icon = "skull";
            lines[i].gone = true;
            break;
        }
    }
    // Collapse: clashes between the same two outfits (2 or more), small news of one kind (3 or more); per hold and month.
    std::map<std::tuple<int, std::string, std::string>, std::vector<std::size_t>> piles;
    for (std::size_t i = 0; i < lines.size(); ++i) {
        const Line& l = lines[i];
        if (l.gone || l.e->player) continue;
        const ChronicleEntry& e = *l.e;
        const bool clash = (e.kind == EventKind::Flashpoint || e.kind == EventKind::Battle) && e.a != kNoOutfit && e.b != kNoOutfit;
        std::string what;
        if (clash) what = std::format("clash:{}:{}", std::min(e.a, e.b), std::max(e.a, e.b));
        else if (pileOf(e.kind)) what = std::string("pile:") + std::string(toString(e.kind));
        else continue;
        piles[{ monthKey(e.hour), l.r.holdKey, what }].push_back(i);
    }
    for (auto& [key, at] : piles) {
        const bool clash = std::get<2>(key).starts_with("clash:");
        if (at.size() < (clash ? 2u : 3u)) continue;
        Line& head = lines[at.front()];  // the newest
        for (std::size_t i : at) {
            const ChronicleRow& r = lines[i].r;
            head.r.items.push_back({ r.day, r.detail.empty() || lines[i].e->kind != EventKind::Flashpoint ? r.text : r.detail });
            if (lines[i].r.mark == "red") head.r.mark = "red";
            if (i != at.front()) lines[i].gone = true;
        }
        const ChronicleEntry& e = *head.e;
        head.r.text = clash ? sentence(std::format("{} and {} clash", outfitName(w, e.a), outfitName(w, e.b))) : sentence(pileOf(e.kind));
        if (clash) head.r.icon = "sword";
        head.r.detail.clear();
    }
    std::vector<ChronicleRow> out;
    for (auto& l : lines) {
        if (l.gone) continue;
        if (out.size() >= max) break;
        out.push_back(std::move(l.r));
    }
    return out;
}

// The World log: every line the simulation has written since the player came to Skyrim, everywhere, newest first, as
// written: nothing merged, nothing collapsed, no hold he has not seen left out. For following what the world is doing.
std::vector<ChronicleRow> logRows(const World& w, std::size_t max) {
    std::vector<ChronicleRow> out;
    const auto& ch = w.chronicle();
    for (auto it = ch.rbegin(); it != ch.rend() && out.size() < max; ++it) {
        const ChronicleEntry& e = *it;
        if (e.hour < w.arrived()) break;
        const std::string hk = holdKeyOf(w, e.hold);
        const int h = dateOf(e.hour).hour;
        ChronicleRow r;
        r.hour = e.hour;
        r.date = formatDate(e.hour);
        r.day = std::format("{}, {} {}", dayOf(e.hour), h % 12 == 0 ? 12 : h % 12, h < 12 ? "am" : "pm");
        r.month = monthOf(e.hour);
        r.kind = std::string(toString(e.kind));
        r.icon = chronicleIcon(e.kind);
        r.mark = e.player ? "tan" : "";
        r.text = sentence(e.text);
        r.hold = hk.empty() ? std::string("Skyrim") : holdName(hk);
        r.holdKey = hk;
        r.player = e.player;
        out.push_back(std::move(r));
    }
    return out;
}

std::vector<HistoryRow> historyRows(const World& w) {
    std::vector<HistoryRow> out;
    for (const LoreEvent& l : w.data().story.lore) {
        HistoryRow r;
        r.date = l.date;
        r.title = l.title;
        r.text = l.text;
        r.lore = true;
        out.push_back(std::move(r));
    }
    for (const HistoryEntry& h : w.canonHistory()) {
        const auto rule = std::ranges::find(w.data().story.rules, h.key, &StoryRule::key);
        if (rule == w.data().story.rules.end() || !rule->history()) continue;  // gone from the data since
        HistoryRow r;
        r.hour = h.hour;
        r.date = h.dated ? formatDay(h.hour) : "by " + formatDay(h.hour);
        r.day = h.dated ? dayOf(h.hour) : "by " + dayOf(h.hour);
        r.month = monthOf(h.hour);
        r.title = rule->historyTitle;
        r.text = rule->historyText;
        r.holdKey = rule->historyHold;
        r.hold = rule->historyHold.empty() ? std::string("Skyrim") : holdName(rule->historyHold);
        out.push_back(std::move(r));
    }
    return out;
}

std::vector<LedgerRow> ledgerRows(const World& w) {
    std::vector<LedgerRow> out;
    for (const auto& e : w.ledger()) {
        if (!e.debtor.isPlayer() && !e.creditor.isPlayer()) continue;
        if (e.favour <= 0 && e.gold <= 0) continue;
        LedgerRow r;
        r.debtor = partyName(w, e.debtor);
        r.creditor = partyName(w, e.creditor);
        r.kind = std::string(toString(e.kind));
        r.origin = e.origin;
        r.made = formatDate(e.made);
        r.favour = e.favour;
        r.gold = e.gold;
        if (e.gold > 0 && e.due > 0) r.due = formatDate(e.due);
        r.playerOwes = e.debtor.isPlayer();
        r.resented = e.resented;
        out.push_back(std::move(r));
    }
    std::ranges::stable_sort(out, [](const LedgerRow& a, const LedgerRow& b) { return a.playerOwes != b.playerOwes ? a.playerOwes : a.favour > b.favour; });
    return out;
}

namespace {

// A chronicle line that speaks of him: his name as a whole word ("Lydia", not "Lydiana").
bool speaksOf(const std::string& text, const std::string& name) {
    if (name.empty()) return false;
    const auto letter = [](char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '-' || static_cast<unsigned char>(c) >= 0x80; };
    for (std::size_t at = text.find(name); at != std::string::npos; at = text.find(name, at + 1)) {
        const std::size_t end = at + name.size();
        if ((at == 0 || !letter(text[at - 1])) && (end == text.size() || !letter(text[end]))) return true;
    }
    return false;
}

// His last time apart from the player and what is on record of it: the chronicle's lines about him, and his own deeds
// where the chronicle has none for the hour. His other deeds are his story.
void followerAway(const World& w, const Follower& f, FollowerRow& r) {
    // A save from before 0.1.6 has no parting hour: he was last seen when he was left.
    const std::int64_t from = f.leftAt ? f.leftAt : f.withPlayer ? 0 : f.lastSeen;
    const std::int64_t to = f.withPlayer ? f.backAt : w.now();
    const bool apart = from > 0 && to >= from;
    std::vector<std::pair<std::int64_t, std::string>> away;
    if (apart) {
        r.awaySince = formatDay(from);
        if (f.withPlayer) r.awayUntil = formatDay(to);
        r.awayDays = static_cast<int>((to - from) / kHoursPerDay);
        for (const auto& c : w.chronicle())
            if (c.hour >= from && c.hour <= to && speaksOf(c.text, f.name)) away.push_back({ c.hour, c.text });
    }
    std::set<std::int64_t> told;
    for (const auto& [hour, text] : away) told.insert(hour);
    for (auto it = f.deeds.rbegin(); it != f.deeds.rend(); ++it) {
        if (apart && it->hour >= from && it->hour <= to) {
            if (!told.contains(it->hour)) away.push_back({ it->hour, it->text });
        } else if (r.story.size() < 20) {
            r.story.push_back({ lifeDate(it->year, it->hour), it->text });
        }
    }
    std::ranges::stable_sort(away, [](const auto& a, const auto& b) { return a.first > b.first; });
    for (std::size_t i = 0; i < away.size() && i < 20; ++i) r.away.push_back({ formatDay(away[i].first), away[i].second });
}

}  // namespace

std::vector<FollowerRow> followerRows(const World& w) {
    std::vector<FollowerRow> out;
    for (const auto& [id, f] : w.followers()) {
        FollowerRow r;
        r.name = f.name;
        r.title = f.title;
        r.display = f.displayName();
        r.withPlayer = f.withPlayer;
        r.home = holdName(f.home);
        r.standing = std::string(describe(Standing{ f.renown, f.infamy, 0 }));
        if (const Person* n = w.person(f.nemesis); n && n->alive) r.nemesis = n->displayName(), r.nemesisPerson = n->id;
        const Person* self = f.gameRef ? w.personByGameRefConst(f.gameRef) : nullptr;
        r.figure = self && self->alive ? self->id : kFollowerFigure | id;
        r.female = f.female;
        if (const Kidnapping* k = w.kidnapping(); k && k->follower == id)
            r.held = std::format("held by {}{}", w.kidnapCaptorName(*k), k->place.empty() ? std::string() : " at " + k->place);
        if (f.woundedUntil > w.now()) r.wounded = formatDay(f.woundedUntil);
        r.rattled = f.rattledUntil > w.now();
        r.dragonKills = f.dragonKills;
        r.nemesisKills = f.nemesisKills;
        r.mercies = f.mercies;
        r.robberies = f.robberies;
        r.kidnapped = f.kidnapped;
        for (const auto& [place, s] : f.places) r.places.push_back({ holdName(place), std::string(describe(s)) });
        for (const auto& [pid, p] : w.people()) {
            const auto g = p.followerGrudges.find(id);
            if (!p.alive || g == p.followerGrudges.end() || !g->second.nemesis) continue;
            const Outfit* o = w.outfit(p.outfit);
            r.hunters.push_back({ pid, p.displayName(), o ? o->name : std::string(), std::string(toString(g->second.hate)) });
        }
        std::ranges::sort(r.hunters, {}, &FollowerRow::Foe::person);  // people() has no order of its own
        followerAway(w, f, r);
        r.kills = f.kills;
        r.namedKills = f.namedKills;
        r.scars = f.scars;
        r.days = f.daysWithPlayer;
        r.downs = f.downs;
        out.push_back(std::move(r));
    }
    std::ranges::stable_sort(out, [](const FollowerRow& a, const FollowerRow& b) { return a.withPlayer != b.withPlayer ? a.withPlayer : a.days > b.days; });
    return out;
}

std::vector<TalkRow> talkRows(const World& w) {
    std::vector<TalkRow> out;
    for (auto it = w.townTalk().rbegin(); it != w.townTalk().rend(); ++it) out.push_back({ formatDay(it->hour), it->town, it->text });
    return out;
}

std::vector<MetRow> metRows(const World& w) {
    static constexpr const char* kTemper[]{ "hot-headed", "proud", "cold", "timid", "greedy", "loyal", "restless" };
    std::vector<std::pair<float, MetRow>> rows;
    for (const auto& [id, m] : w.minds()) {
        if (m.meetings == 0) continue;
        const Person* p = w.person(m.person);
        MetRow r;
        r.person = p ? p->id : 0;
        r.figure = p ? p->id : kMindFigure | id;
        r.name = p ? p->displayName() : m.displayName();
        if (!m.named && r.name != m.role) r.role = m.role;
        r.place = holdName(m.place.empty() ? m.hold : m.place);
        r.seen = formatDay(m.lastSeen);
        std::tie(r.feeling, r.tone) = mindFeeling(w, m);
        r.temper = kTemper[static_cast<int>(m.temper)];
        const std::pair<float, const char*> moods[]{ { m.needs.drink, "wants a drink" }, { m.needs.company, "is lonely" }, { m.needs.worship, "has prayers owing" },
                                                     { m.needs.coin, "is short of coin" }, { m.needs.violence, "is itching for a fight" }, { m.stress, "is on edge" } };
        const auto top = *std::ranges::max_element(moods, {}, &std::pair<float, const char*>::first);
        r.mood = top.first >= 0.65f ? top.second : "is content";
        static constexpr const char* kBond[]{ "Archnemesis", "Enemy", "Foe", "Rival", "", "Friend", "Confidant", "Ally", "Lover" };  // the game's words
        r.bond = kBond[std::clamp(m.bond, -4, 4) + 4];
        r.opinion = static_cast<int>(std::lround(w.mindOpinion(m)));
        r.fear = static_cast<int>(std::lround(m.fear));
        r.meetings = m.meetings;
        r.talks = m.talks;
        r.female = m.female;
        r.named = m.named;
        auto mem = m.memories;
        std::ranges::stable_sort(mem, std::ranges::greater{}, &MindMemory::weight);
        for (const auto& x : mem)
            if (x.what != Saw::Met) r.memories.push_back({ formatDay(x.hour), mindClause(m, x) });
        if (!m.work.empty()) r.life.push_back(std::format("{} {}.", m.female ? "She" : "He", m.work));
        if (p) {
            for (auto& l : w.lifeWords(*p)) r.life.push_back(std::move(l));
            for (auto it = p->townlife.diary.rbegin(); it != p->townlife.diary.rend(); ++it) r.diary.push_back({ formatDay(it->first), it->second });
            for (const auto& b : p->bonds)
                if (const Person* q = w.person(b.other)) {
                    static constexpr const char* kWord[][2]{ { "brother", "sister" }, { "father", "mother" }, { "son", "daughter" }, { "cousin", "cousin" }, { "husband", "wife" },
                                                             { "friend", "friend" }, { "can't stand", "can't stand" }, { "shield-brother", "shield-sister" } };
                    r.ties.push_back({ kWord[static_cast<int>(b.kind)][q->female ? 1 : 0], q->displayName() + (q->alive ? "" : " (dead)") });
                }
        }
        for (const auto& t : m.ties)
            if (std::abs(t.value) >= 40 && !t.name.empty() && std::ranges::none_of(r.ties, [&](const MetRow::Note& n) { return n.text.starts_with(t.name); }))
                r.ties.push_back({ t.value < 0 ? "can't stand" : t.word.empty() ? "friend" : t.word, t.name });
        const float days = static_cast<float>(w.now() - m.lastSeen) / static_cast<float>(kHoursPerDay);
        rows.push_back({ static_cast<float>(std::abs(r.opinion) + r.fear + 6 * std::min(m.talks, 5)) - days, std::move(r) });
    }
    std::ranges::stable_sort(rows, std::ranges::greater{}, &std::pair<float, MetRow>::first);
    std::vector<MetRow> out;
    for (std::size_t i = 0; i < rows.size() && i < 120; ++i) out.push_back(std::move(rows[i].second));
    return out;
}

PlayerPage playerPage(const World& w) {
    PlayerPage pg;
    // Jobs (world_jobs.cpp): what he was offered and took, then the latest he finished.
    auto row = [&](const PlayerJob& j) {
        JobView v = w.viewOf(j);
        JobRow r;
        r.id = v.id;
        r.state = std::string(toString(j.state));
        for (auto& c : r.state) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        r.kind = v.typeName;
        r.employer = v.employer;
        r.giver = v.giver;
        r.giverPerson = j.giver;
        r.text = v.text;
        r.why = v.why;
        r.hold = holdName(v.hold);
        r.item = v.item;
        r.reward = v.reward;
        r.personal = v.personal;
        r.difficulty = v.difficultyWord;
        r.tracked = j.tracked;
        w.dressJob(j, v);
        r.title = v.title;
        r.objective = j.stage == 1 && !v.returnText.empty() ? v.returnText : v.objectiveText;
        if (const Person* g = w.person(j.giver)) r.giverRole = roleLine(w, *g);
        if (j.state == JobState::Active) {
            const JobType* kind = w.data().jobs.type(j.type);
            const bool secret = kind && kind->plan == JobPlan::Assassinate && j.stage < 0;  // the name is in a letter he has yet to be given
            const Person* m = secret ? nullptr : w.person(j.escortee != kNoPerson ? j.escortee : j.targetPerson);
            if (m && m->id == j.giver) m = nullptr;  // a traveller asking for himself: his face is there already
            if (m) {
                r.mark = m->id;
                r.markName = m->displayName();
                r.markRole = roleLine(w, *m);
                r.markKnown = m->metPlayer || w.known(*m) == Known::BySight;
                r.markDead = !m->alive;
            }
            r.notes = jobNotes(w, j, m);
            if (v.deadline > 0) r.daysLeft = static_cast<int>(std::max<std::int64_t>(0, v.deadline - w.now()) / kHoursPerDay);
        }
        if (j.state == JobState::Offered || j.state == JobState::Active) r.deadline = v.deadline > 0 ? formatDate(v.deadline) : std::string{};
        if (j.state == JobState::Active && v.stage == 1) r.note = "Done: bring back what you found.";
        else if (j.state == JobState::Active && j.stage < 0) r.note.clear();
        else if (j.state == JobState::Active && !v.carryName.empty()) r.note = "You carry " + v.carryName + ".";
        else if (j.state == JobState::Active && !v.dest.empty()) {
            const Person* who = w.person(j.escortee != kNoPerson ? j.escortee : j.targetPerson);
            r.note = std::format("Bring {} to {}.", who && who->female ? "her" : "him", v.dest);
        }
        return r;
    };
    std::vector<const PlayerJob*> finished;
    for (const auto& j : w.playerJobs()) {
        if (j.state == JobState::Offered && !j.presented) continue;  // not put to him yet
        if (j.state == JobState::Offered || j.state == JobState::Active) pg.jobs.push_back(row(j));
        else if (j.state == JobState::Done || j.state == JobState::Failed || j.state == JobState::Betrayed) finished.push_back(&j);
        pg.jobsDone += j.state == JobState::Done;
        pg.jobsFailed += j.state == JobState::Failed || j.state == JobState::Betrayed;
    }
    std::ranges::stable_sort(pg.jobs, [](const JobRow& a, const JobRow& b) { return a.state == "active" && b.state != "active"; });
    std::ranges::sort(finished, [](const PlayerJob* a, const PlayerJob* b) { return a->deadline > b->deadline; });
    for (std::size_t i = 0; i < finished.size() && i < 6; ++i) pg.jobs.push_back(row(*finished[i]));
    for (const auto& c : w.contracts()) {
        if (!c.againstPlayer || c.state != JobState::Active) continue;
        std::string by = c.client != kNoPerson && w.person(c.client) ? "paid by " + w.person(c.client)->displayName()
                       : c.employer != kNoOutfit ? "for " + outfitName(w, c.employer) : std::string("for someone");
        pg.bounties.push_back(std::format("{} has your name, {}{}{}", outfitName(w, c.worker), by, c.fee > 0 ? std::format(" ({} septims)", c.fee) : std::string{},
                                          c.attempts > 0 ? std::format("; {} sent after you so far", c.attempts == 1 ? std::string("one crew") : std::format("{} crews", c.attempts)) : std::string{}));
    }
    // Defeats (world_defeat.cpp), newest first; a captivity under way.
    for (auto it = w.defeats().rbegin(); it != w.defeats().rend(); ++it) {
        if (it->outcome == DefeatOutcome::PassOn) continue;
        ++pg.defeatCount;
        if (pg.defeats.size() >= 8) continue;
        static constexpr const char* kWhat[]{ "died", "robbed and left for dead", "taken captive", "thrown in a cell", "carried to safety", "woke where you fell", "" };
        DefeatRow d{ formatDate(it->hour), kWhat[static_cast<int>(it->outcome)], {}, holdName(it->hold), it->victor };
        if (const Person* v = w.person(it->victor)) d.victor = v->displayName();
        pg.defeats.push_back(std::move(d));
    }
    if (const Captivity& c = w.captivity(); c.active) {
        pg.captive = std::format("Held by {} at {} since {}{}", outfitName(w, c.captor), c.camp.empty() ? std::string("their camp") : c.camp, formatDate(c.since),
                                 c.ransom > 0 ? std::format("; they want {} septims", c.ransom) : std::string{});
        if (c.bound) pg.captive += c.struggling ? std::format(". Your hands are bound; the ropes are {} worked loose", c.loosened >= 0.66f ? "nearly" : c.loosened >= 0.33f ? "half" : "barely")
                                                : ". Your hands are bound";
        if (c.watchedUntil > w.now()) pg.captive += ". They are watching you closely";
        if (c.rescueArrived) pg.captive += ". Help has reached the camp";
        else if (!c.sawIt.empty()) pg.captive += c.sawIt.size() > 1 ? ". Your companions saw them take you" : ". Your companion saw them take you";
        else if (c.rescuer != kNoPerson)
            if (const Person* r = w.person(c.rescuer)) pg.captive += std::format(". {} saw them take you", r->displayName());
    }
    // The title of the one who beat the Dragonborn (world_title.cpp).
    {
        const TitleState& t = w.title();
        pg.title.gateOpen = w.titleGate();
        if (const Person* h = w.person(t.holder)) {
            pg.title.holder = h->id;
            pg.title.name = h->displayName();
            pg.title.female = h->female;
            pg.title.epithet = t.epithet;
            pg.title.outfit = outfitName(w, h->outfit);
            pg.title.since = formatDate(t.since);
            pg.title.fame = static_cast<int>(std::lround(w.fameOf(h->id)));
            pg.title.passes = t.passes;
            pg.title.admirers = static_cast<int>(t.admirers.size());
            pg.title.band = t.band;
            for (const auto& k : t.knownIn) pg.title.knownIn.push_back(holdName(k));
        }
    }
    for (const auto& t : w.ownTitles()) {  // world_titles.cpp
        pg.titles.push_back(t.shown());
        pg.wearable.push_back({ t.shown(), t.how, bareTitle(t.foe) });
    }
    if (const auto t = w.wornTitle()) pg.worn = t->shown();
    const auto& pr = w.player();
    if (pr.mainQuestIndex >= 0 && pr.mainQuestIndex < static_cast<int>(w.data().mainQuest.size()))
        pg.mainQuest = w.data().mainQuest[static_cast<std::size_t>(pr.mainQuestIndex)].title + (pr.mainQuestDone ? " (done)" : "");
    pg.crimesSeen = pr.crimesSeen;
    pg.reported = pr.reported;
    pg.silenced = pr.silenced;
    pg.rescues = pr.rescues;
    pg.charity = pr.charity;
    pg.heals = pr.heals;
    pg.campsCleared = pr.campsCleared;
    pg.kindnesses = pr.kindnesses;
    for (const auto& h : pr.visited) pg.visited.push_back(holdName(h));
    // Wipe-outs (world_wipeout.cpp): titles earned, outfits ended, the ground they left.
    for (const auto& t : w.earnedTitles()) {
        std::string where;
        for (const auto& h : t.holds) where += (where.empty() ? "" : ", ") + holdName(h);
        std::string line = t.title + (where.empty() ? std::string(" (everywhere)") : " (in " + where + ")");
        if (!t.foeTitle.empty() && !t.foes.empty()) {
            std::string foes;
            for (const auto& k : t.foes)
                for (const auto& o : w.outfits())
                    if (o.key == k) foes += (foes.empty() ? "" : ", ") + o.name;
            if (!foes.empty()) line += std::format("; to {} you are {}", foes, t.foeTitle);
        }
        pg.earned.push_back(std::move(line));
    }
    for (const auto& wo : w.wipeouts())
        pg.wipedOut.push_back(std::format("{}, {} {}{}", wo.name, wo.fled ? "driven from Skyrim" : "wiped out", formatDate(wo.hour),
                                          wo.fallen > 0 ? std::format(" ({} fallen)", wo.fallen) : std::string{}));
    for (const auto& v : w.vacancies()) {
        if (v.closed && v.takenBy == kNoOutfit) continue;
        std::string place = v.camp >= 0 && v.camp < static_cast<int>(w.camps().size()) ? w.camps()[static_cast<std::size_t>(v.camp)].name + ", " + holdName(v.hold)
                                                                                      : holdName(v.hold);
        const std::string taker = outfitName(w, v.takenBy);
        pg.openGround.push_back(std::format("{} (left by {}): {}", place, outfitName(w, v.from), taker.empty() ? std::string("still open") : "taken by " + taker));
    }
    pg.align = alignPage(w);
    return pg;
}

// Reputation: the slider, what each hold and outfit believes, and the deeds that moved it.
AlignPage alignPage(const World& w) {
    AlignPage a;
    a.on = w.alignmentOn();
    if (!a.on) return a;
    const float truth = w.alignmentTruth(), overall = w.alignmentOverall();
    a.truth = static_cast<int>(std::lround(truth));
    a.overall = static_cast<int>(std::lround(overall));
    a.rank = w.rankOf(overall).name;
    a.line = w.rankOf(overall).line;
    a.trueRank = w.rankOf(truth).name;
    a.stanceMale = w.rankOf(overall).stanceMale;
    a.stanceFemale = w.rankOf(overall).stanceFemale;
    a.band = w.bandOf(overall);
    for (const auto& r : w.data().align.ranks) {
        a.ranks.push_back(r.name);
        a.rankMins.push_back(static_cast<int>(r.min));
    }
    // What people know of him, fact by fact.
    if (const PublicView v = w.publicKnowledge(); v.heard) {
        const auto line = [&](const char* kind, const std::vector<std::string>& list) {  // one fact: "The Companions, the Bards College"
            std::string all;
            for (const auto& x : list) all += (all.empty() ? "" : ", ") + x;
            if (all.empty()) return;
            all[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(all[0])));
            a.known.push_back({ kind, kind, all, "" });
        };
        if (!v.who.empty() || v.dragonborn) a.known.push_back({ "who", "who", v.who.empty() ? "The Dragonborn" : v.who, !v.who.empty() && v.dragonborn ? "The Dragonborn" : "" });
        a.seenFight = !v.arms.empty();
        for (const auto& x : v.arms) a.known.push_back({ "arm", x.key, x.what, x.name });
        if (v.voice && v.arms.size() < 2) a.known.push_back({ "voice", "voice", "The Voice", "" });
        for (const auto& x : v.skills) a.known.push_back({ "skill", x.key, x.what, x.word });
        line("with", v.standsWith);
        for (const auto& d : v.deeds) a.known.push_back({ "deed", "deed", d, "" });
        line("crime", v.crimes);
        // The highest bounty, then the other one or the rest in one.
        if (!v.wanted.empty()) a.known.push_back({ "wanted", "wanted", v.wanted[0].first, std::format("{} gold", v.wanted[0].second) });
        if (v.wanted.size() == 2) a.known.push_back({ "wanted", "wanted", v.wanted[1].first, std::format("{} gold", v.wanted[1].second) });
        else if (v.wanted.size() > 2) {
            int rest = 0;
            for (std::size_t i = 1; i < v.wanted.size(); ++i) rest += v.wanted[i].second;
            a.known.push_back({ "wanted", "wanted", std::format("{} more holds", v.wanted.size() - 1), std::format("{} gold", rest) });
        }
    }
    a.hereHold = holdName(w.alignHold());
    const float here = w.believedIn(w.alignHold());
    a.here = static_cast<int>(std::lround(here));
    a.hereRank = w.rankOf(here).name;
    a.hereHeard = w.heardOfIn(w.alignHold());
    for (const auto& v : w.alignHolds())
        a.holds.push_back({ holdName(v.name), v.rank, {}, static_cast<int>(std::lround(v.believed)), v.heard, v.name == w.alignHold(),
                            static_cast<int>(std::lround(v.shift)) });
    for (const auto& v : w.alignOutfits()) {
        AlignRow r{ v.name, v.rank, {}, static_cast<int>(std::lround(v.believed)), true, false, static_cast<int>(std::lround(v.shift)) };
        for (const auto& o : w.outfits()) {
            if (o.name != v.name) continue;
            const float l = w.leaningOf(o.id);
            r.favoursBad = l < 0;
            const bool bad = v.believed < 0, strong = std::abs(v.believed) >= 400;
            if (w.alignJobWeight(o.id) <= 0) r.word = o.playerHeat >= 30 ? "hunt you" : "won't hire or help you";
            else if (l < 0 && bad) r.word = strong ? "count you one of their own" : "like what they hear";
            else if (l > 0 && !bad) r.word = strong ? "honour you" : "trust you";
            else if (l < 0 && !bad) r.word = o.playerHeat >= 30 ? "want you gone" : "distrust you";
            else r.word = "don't like what they hear";
            break;
        }
        a.outfits.push_back(std::move(r));
    }
    const auto& rec = w.alignment().recent;
    for (auto it = rec.rbegin(); it != rec.rend(); ++it)
        a.deeds.push_back({ formatDate(it->hour), it->what, holdName(it->hold), static_cast<int>(std::lround(it->delta)), it->known });
    a.titles = w.alignment().titles;
    return a;
}

}  // namespace gb::ui
