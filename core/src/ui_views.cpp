// Grudgeborn's UI views (gb/ui.h): what the name card, the title card and the menu show, read from the World.
// Nothing here changes the world; every function takes it const.
#include "ui_views.h"

#include "gb/calendar.h"
#include "gb/news.h"
#include "rules.h"

#include <algorithm>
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

std::string rankOf(const Person& p) {
    switch (p.tier) {
    case Tier::Leader: return "Leader";
    case Tier::Captain: return "Captain";
    case Tier::Lieutenant: return "Lieutenant";
    default: return {};
    }
}

// The stars on his card, 1..5: how dangerous he is to the player. Rank sets the floor; what his fights with
// the player made of him (might), the scars he carries from them and being a nemesis raise it.
int threatOf(const Person& p) {
    int t = p.tier == Tier::Leader ? 3 : p.tier == Tier::Captain ? 2 : p.tier == Tier::Lieutenant ? 2 : 1;
    t += std::max(0, p.might) / 2 + (p.scars >= 2 ? 1 : 0) + (p.nemesis ? 1 : 0);
    if (p.might <= -2 || p.crippled) --t;
    return std::clamp(t, 1, 5);
}

// Known by sight: someone the player has met, or a famous lore leader (Ulfric, the jarls) whom everyone knows.
bool knownBySight(const World& w, const Person& p) {
    if (p.metPlayer) return true;
    const Outfit* o = w.outfit(p.outfit);
    return o && o->loreLeaderFamous && !o->loreLeader.empty() && p.first == o->loreLeader;
}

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
    if (p.debt == Debt::Sworn) return "owes you his life";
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

std::optional<NameCard> nameCard(const World& w, std::uint32_t gameRef) {
    const Person* p = gameRef ? w.personByGameRefConst(gameRef) : nullptr;
    if (!p || !p->alive) return std::nullopt;
    NameCard c;
    c.name = p->displayName();
    c.outfit = outfitName(w, p->outfit);
    c.nemesis = p->nemesis;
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
    if (c.line.empty()) return std::nullopt;  // a stranger, or someone who doesn't care: the game's own name is enough
    return c;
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
    return t;
}

std::vector<NemesisRow> nemesisList(const World& w) {
    std::vector<NemesisRow> out;
    for (const auto& [id, p] : w.people()) {
        const bool holds = p.metPlayer && p.resolve != Resolve::Devoted && (p.nemesis || p.hate != Hate::None || p.grudge >= 10);
        if (holds && (p.alive || p.nemesis)) {
            NemesisRow r;
            r.person = id;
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
            r.name = p.displayName();
            r.outfit = outfitName(w, p.outfit);
            r.rank = rankOf(p);
            r.hate = std::string(toString(g.hate));
            r.grudge = std::clamp(g.grudge / 100.0f, 0.0f, 1.0f);
            r.lastSeen = holdName(p.lastSeenHold);
            r.nemesis = g.nemesis;
            r.met = p.metPlayer;
            r.known = knownBySight(w, p);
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

std::optional<PersonPage> personPage(const World& w, PersonId id) {
    const Person* p = w.person(id);
    if (!p) return std::nullopt;
    PersonPage pg;
    pg.person = id;
    pg.name = p->displayName();
    pg.epithet = p->epithet;
    pg.outfit = outfitName(w, p->outfit);
    pg.rank = rankOf(*p);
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
    for (const auto& e : p->story) pg.story.push_back(std::format("4E {}: {}", e.year, e.text));
    for (const auto& b : p->bonds) {
        const Person* q = w.person(b.other);
        if (!q) continue;
        static constexpr std::string_view kKin[][2]{ { "brother", "sister" }, { "father", "mother" }, { "son", "daughter" }, { "cousin", "cousin" },
                                                    { "husband", "wife" },    { "friend", "friend" }, { "rival", "rival" } };
        const auto& word = kKin[static_cast<int>(b.kind)][q->female ? 1 : 0];
        pg.kin.push_back(std::format("{} {}{}", word, q->displayName(), q->alive ? "" : " (dead)"));
    }
    pg.encounters = p->encounters;
    pg.defeats = p->defeats;
    pg.mercies = p->mercies;
    pg.scars = static_cast<int>(p->scars);
    pg.threat = threatOf(*p);
    pg.grudge = grudgeShare(*p);
    pg.nemesis = p->nemesis;
    pg.alive = p->alive;
    pg.met = p->metPlayer;
    pg.known = knownBySight(w, *p);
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
            c.person = static_cast<std::uint32_t>(id);
            c.name = p.displayName();
            c.fullName = p.fullName();
            c.epithet = p.epithet;
            c.rank = rankOf(p);
            c.met = p.metPlayer;
            c.known = knownBySight(w, p);
            c.nemesis = p.nemesis;
            c.owes = p.debt != Debt::None;
            c.threat = threatOf(p);
            if (p.metPlayer) {
                c.hate = hateWord(p);
                c.line = why(w, p);
            }
            c.state = !c.hate.empty() ? c.hate : c.owes ? std::string("Owes you") : p.crippled ? std::string("Crippled")
                    : p.metPlayer ? std::string("Knows you") : std::string("Stranger");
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
                                                        .known = o.loreLeaderFamous });
    tier(Tier::Captain, "Captain", o.seatCaptains);
    tier(Tier::Lieutenant, "Lieutenant", o.seatLieutenants);
    tier(Tier::Soldier, "", 0);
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
        if (o.playerHeat < 1 && r.owesYou <= 0 && r.youOwe <= 0 && r.members == 0) continue;  // they don't know you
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

std::vector<ChronicleRow> chronicleRows(const World& w, std::size_t max) {
    std::vector<ChronicleRow> out;
    std::set<OutfitId> known;  // outfits that know the player: their news reaches him wherever it happened
    for (const auto& o : w.outfits())
        if (o.playerHeat >= 10) known.insert(o.id);
    const auto& ch = w.chronicle();
    for (auto it = ch.rbegin(); it != ch.rend() && out.size() < max; ++it) {
        const ChronicleEntry& e = *it;
        const bool global = e.hold.empty() && (e.kind == EventKind::WarDeclared || e.kind == EventKind::Peace || e.kind == EventKind::Truce ||
                                               known.contains(e.a) || known.contains(e.b));
        if (!e.player && !global && !isHoldVisited(w, e.hold)) continue;
        out.push_back({ e.hour, formatDate(e.hour), std::string(toString(e.kind)), e.text, holdName(e.hold), e.player });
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
        if (const Person* n = w.person(f.nemesis); n && n->alive) r.nemesis = n->displayName();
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

PlayerPage playerPage(const World& w) {
    PlayerPage pg;
    pg.titles = w.playerTitles();
    for (const auto& t : w.earnedTitles())  // the wipe-out titles join the list of what he is called
        if (std::ranges::find(pg.titles, t.title) == pg.titles.end()) pg.titles.push_back(t.title);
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
    return pg;
}

}  // namespace gb::ui
