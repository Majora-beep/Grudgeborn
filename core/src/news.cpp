// Innkeepers' rumours and the regional broadsheets, told from the chronicle (see gb/news.h).
#include "gb/news.h"

#include "gb/calendar.h"
#include "gb/names.h"
#include "gb/world.h"
#include "news_json.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <deque>
#include <format>
#include <map>
#include <set>

namespace gb {
namespace {

// ---- seeds -----------------------------------------------------------------------------------

std::uint64_t mix64(std::uint64_t x) {
    x += 0x9e3779b97f4a7c15ULL;
    x = (x ^ (x >> 30)) * 0xbf58476d1ce4e5b9ULL;
    x = (x ^ (x >> 27)) * 0x94d049bb133111ebULL;
    return x ^ (x >> 31);
}
std::uint64_t hashStr(std::string_view s) {
    std::uint64_t h = 1469598103934665603ULL;
    for (unsigned char c : s) h = (h ^ c) * 1099511628211ULL;
    return h;
}
// Never the world's own Rng: asking for news must not change how the world unfolds.
Rng newsRng(const World& w, std::uint64_t a, std::uint64_t b) { return Rng(mix64(w.seed() ^ mix64(a) ^ mix64(b * 0x2545F4914F6CDD1DULL + 7))); }

template <std::size_t N>
const char* pickOf(Rng& r, const std::array<const char*, N>& a) { return a[static_cast<std::size_t>(r.range(0, static_cast<int>(N) - 1))]; }

std::string cap(std::string s) {
    if (!s.empty() && s[0] >= 'a' && s[0] <= 'z') s[0] = static_cast<char>(s[0] - 'a' + 'A');
    return s;
}
// Every sentence of a printed text starts with a capital, whatever name was put there ("... is over. the Legion ...").
std::string sentences(std::string s) {
    s = cap(std::move(s));
    for (std::size_t i = 2; i < s.size(); ++i) {
        if (s[i] < 'a' || s[i] > 'z' || s[i - 1] != ' ') continue;
        const char end = s[i - 2];
        if ((end == '.' && (i < 3 || s[i - 3] != '.')) || end == '!' || end == '?') s[i] = static_cast<char>(s[i] - 'a' + 'A');
    }
    return s;
}
std::string upper(std::string s) {
    for (auto& c : s)
        if (c >= 'a' && c <= 'z') c = static_cast<char>(c - 'a' + 'A');
    return s;
}
std::string ordinal(int d) {
    const char* suf = (d % 100 >= 11 && d % 100 <= 13) ? "th" : d % 10 == 1 ? "st" : d % 10 == 2 ? "nd" : d % 10 == 3 ? "rd" : "th";
    return std::format("{}{}", d, suf);
}
std::string dayMonth(std::int64_t hour) {
    const Date d = dateOf(hour);
    return std::format("{} of {}", ordinal(d.day), monthName(d.month));
}
std::string dayLong(std::int64_t hour) {
    const Date d = dateOf(hour);
    return std::format("{}, the {} of {}", weekdayName(d.weekday), ordinal(d.day), monthName(d.month));
}

// ---- the land ------------------------------------------------------------------------------------

// Holds that share a border or a main road. Solstheim reaches the mainland by the Windhelm ship.
const std::map<std::string, std::vector<std::string>>& roads() {
    static const std::map<std::string, std::vector<std::string>> r{
        { "Haafingar", { "Hjaalmarch", "Reach" } },
        { "Hjaalmarch", { "Haafingar", "Reach", "Whiterun", "Pale" } },
        { "Pale", { "Hjaalmarch", "Whiterun", "Eastmarch", "Winterhold" } },
        { "Winterhold", { "Pale", "Eastmarch" } },
        { "Eastmarch", { "Winterhold", "Pale", "Whiterun", "Rift", "Solstheim" } },
        { "Rift", { "Eastmarch", "Whiterun", "Falkreath" } },
        { "Falkreath", { "Reach", "Whiterun", "Rift" } },
        { "Whiterun", { "Hjaalmarch", "Pale", "Eastmarch", "Rift", "Falkreath", "Reach" } },
        { "Reach", { "Haafingar", "Hjaalmarch", "Whiterun", "Falkreath" } },
        { "Solstheim", { "Eastmarch" } },
    };
    return r;
}

struct Hall {
    const char* hold;
    const char* town;
    const char* name;
};
// Where each hold buries its dead. Every hall but Solstheim's is a real Location in Skyrim.esm (the plugin
// matches it). Hjaalmarch, the Pale and Winterhold have no hall of their own and send their dead to the nearest.
constexpr std::array<Hall, 10> kHalls{ {
    { "Haafingar", "Solitude", "the Hall of the Dead in Solitude" },
    { "Hjaalmarch", "Solitude", "the Hall of the Dead in Solitude" },
    { "Reach", "Markarth", "the Hall of the Dead in Markarth" },
    { "Whiterun", "Whiterun", "the Hall of the Dead in Whiterun" },
    { "Falkreath", "Falkreath", "the Hall of the Dead in Falkreath" },
    { "Eastmarch", "Windhelm", "the Hall of the Dead in Windhelm" },
    { "Winterhold", "Windhelm", "the Hall of the Dead in Windhelm" },
    { "Pale", "Windhelm", "the Hall of the Dead in Windhelm" },
    { "Rift", "Riften", "the Hall of the Dead in Riften" },
    { "Solstheim", "Raven Rock", "the ancestral tombs outside Raven Rock" },
} };
// The Companions burn theirs on the Skyforge, at night, wherever they fell.
constexpr Hall kSkyforge{ "Whiterun", kSkyforgeTown, "the Skyforge in Whiterun" };
bool burnsAtSkyforge(const World& w, const Person& p) {
    const Outfit* o = w.outfit(p.outfit);
    return o && o->key == "companions" && w.streetOn() && w.settings().street.pyre;
}
const Hall* hallFor(const std::string& hold) {
    for (const auto& h : kHalls)
        if (hold == h.hold) return &h;
    return nullptr;
}

// Where an entry happened: its own hold, else where its first person was last seen or lives, else the outfit's ground.
std::string placeOf(const World& w, const ChronicleEntry& e) {
    if (!e.hold.empty()) return e.hold;
    if (!e.people.empty())
        if (const Person* p = w.person(e.people[0])) {
            if (!p->lastSeenHold.empty()) return p->lastSeenHold;
            if (!p->homeHold.empty()) return p->homeHold;
        }
    if (const Outfit* o = w.outfit(e.a); o && !o->holds.empty()) return o->holds[0];
    return {};
}

float closeness(int dist) {
    switch (dist) {
    case 0: return 1.0f;
    case 1: return 0.55f;
    case 2: return 0.22f;
    case 9: return 0.3f;  // unknown place: could be anywhere
    default: return 0.08f;
    }
}

// How much folk talk about each kind of event (0 = they don't).
float notability(EventKind k) {
    switch (k) {
    case EventKind::Killed: return 1.0f;
    case EventKind::WarDeclared: return 1.0f;
    case EventKind::Battle: return 0.9f;
    case EventKind::Nemesis: return 0.85f;
    case EventKind::Duel: return 0.8f;
    case EventKind::NewLeader: return 0.8f;
    case EventKind::CampTaken: return 0.8f;
    case EventKind::PlayerDeed: return 0.75f;
    case EventKind::Robbery: return 0.7f;
    case EventKind::Death: return 0.55f;
    case EventKind::Truce: case EventKind::Peace: case EventKind::Flashpoint: return 0.6f;
    case EventKind::Alliance: return 0.55f;
    case EventKind::AllianceBroken: return 0.65f;
    case EventKind::Feud: case EventKind::Grudge: return 0.5f;
    case EventKind::Jailed: return 0.45f;
    case EventKind::Beast:  return 0.7f;     // only the sightings are talked of (clause says which)
    case EventKind::Deserted: return 0.55f;
    case EventKind::Joined: return 0.35f;
    case EventKind::Forgiven: return 0.4f;
    case EventKind::Drunk: case EventKind::Sick: return 0.35f;
    case EventKind::Marriage: case EventKind::QuitLife: case EventKind::Funeral: case EventKind::Promotion: return 0.3f;
    // faction politics (world_politics.cpp)
    case EventKind::Execution: return 0.8f;
    case EventKind::Challenge: return 0.7f;
    case EventKind::Ambush: case EventKind::Sabotage: return 0.6f;
    case EventKind::Roads: return 0.5f;  // world_alife.cpp: squads fighting on the roads, bandit camps held and cleared
    case EventKind::Song: return 0.55f;
    case EventKind::Unrest: return 0.45f;
    case EventKind::Brawl: return 0.4f;
    case EventKind::Gear: return 0.3f;  // a trophy of the player's is talked about more (aboutPlayer); none from nowhere (rumourScore)
    case EventKind::Drained: return 0.95f;  // vampire hunger (world_vampires.cpp)
    case EventKind::Turned: return 0.85f;
    case EventKind::Dread: return 0.7f;
    case EventKind::Fed: return 0.5f;
    case EventKind::Cured: return 0.4f;
    case EventKind::Raised: return 0.85f;  // planned hunts and raids (world_hunts.cpp)
    case EventKind::Raid: return 0.75f;
    case EventKind::Hunt: return 0.65f;
    case EventKind::Checkpoint: return 0.6f;
    case EventKind::Kidnapped: return 0.8f;  // world_kidnap.cpp: only the taking itself is talked of (clause)  // roadblocks go up, come down, catch folk, get burned
    default: return 0.0f;  // History, Birth, Shakeup
    }
}

float tierBonus(const World& w, const ChronicleEntry& e) {
    float best = 0;
    for (std::size_t i = 0; i < e.people.size() && i < 3; ++i)
        if (const Person* p = w.person(e.people[i])) {
            const Outfit* o = w.outfit(p->outfit);
            if (o && o->leader == p->id) best = std::max(best, 0.35f);
            else if (p->tier == Tier::Captain) best = std::max(best, 0.15f);
            if (p->nemesis) best = std::max(best, 0.25f);
        }
    return best;
}

bool inSkyrim(const World& w, const Person& p) {
    const Outfit* o = w.outfit(p.outfit);
    return !o || !o->away();
}

std::uint64_t entryKey(const ChronicleEntry& e) {
    return mix64(static_cast<std::uint64_t>(e.hour) * 64 + static_cast<std::uint64_t>(e.kind)) ^ (e.people.empty() ? 0 : mix64(e.people[0]));
}

// ---- telling ---------------------------------------------------------------------------------------

// Phrases one event. Gossip is how an innkeeper says it; the press reuses it as an article's lead.
// A piece of honest work the player finished (world_jobs.cpp): what it was and for whom. Crimes, and work for outlaws, are not
// for the paper.
std::optional<std::pair<std::string, std::string>> workDone(const World& w, const ChronicleEntry& e) {
    constexpr std::string_view kDone = "You finished the ";
    if (e.kind != EventKind::PlayerDeed || !e.text.starts_with(kDone)) return std::nullopt;
    if (const Outfit* o = w.outfit(e.a); o && std::ranges::find(w.data().outlaws, o->key) != w.data().outlaws.end()) return std::nullopt;
    const std::string_view rest = std::string_view(e.text).substr(kDone.size());
    for (const auto& [key, t] : w.data().jobs.types) {
        if (t.outlaw || !rest.starts_with(t.name + " for ")) continue;
        const auto boss = rest.substr(t.name.size() + 5);
        return std::pair{ t.name, std::string(boss.substr(0, boss.find(": "))) };
    }
    return std::nullopt;
}

struct Teller {
    const World& w;
    Rng& rng;
    std::int64_t now;
    float nameChance;  // chance the player is named outright
    bool aboutPlayer = false;
    bool named = false;
    std::set<std::string>* used = nullptr;  // phrasings already used in this issue: vary them

    // A variant index, avoiding ones this issue already used for the same tag.
    int variant(int n, const char* tag) {
        int v = rng.range(0, n - 1);
        if (!used) return v;
        for (int tries = 0; tries < n && used->contains(std::format("{}{}", tag, v)); ++tries) v = (v + 1) % n;
        used->insert(std::format("{}{}", tag, v));
        return v;
    }

    const Person* at(const ChronicleEntry& e, std::size_t i) const { return i < e.people.size() ? w.person(e.people[i]) : nullptr; }
    static std::string name(const Person* p) { return p ? p->displayName() : std::string("someone"); }
    std::string of(const Person* p) const {
        const Outfit* o = p ? w.outfit(p->outfit) : nullptr;
        return o ? " of " + o->name : std::string{};
    }
    std::string outfit(OutfitId id) const {
        const Outfit* o = w.outfit(id);
        return o ? o->name : std::string("some band");
    }
    static const char* he(const Person* p) { return p && p->female ? "she" : "he"; }
    static const char* him(const Person* p) { return p && p->female ? "her" : "him"; }
    static const char* his(const Person* p) { return p && p->female ? "her" : "his"; }
    // One town per hold for everything said in one telling, so a headline and its story agree.
    std::map<std::string, std::string> towns;
    std::string town(const std::string& hold) {
        if (auto c = towns.find(hold); c != towns.end()) return c->second;
        auto it = w.data().holdTowns.find(hold);
        std::string t = (it == w.data().holdTowns.end() || it->second.empty()) ? (hold.empty() ? std::string("the road") : holdTitle(hold)) : rng.pick(it->second);
        towns[hold] = t;
        return t;
    }
    // Where the teller heard it: another town of the hold, else one down the road.
    std::string source(const std::string& hold) {
        const std::string told = town(hold);
        std::vector<std::string> opts;
        const auto& ht = w.data().holdTowns;
        if (auto it = ht.find(hold); it != ht.end())
            for (const auto& t : it->second)
                if (t != told) opts.push_back(t);
        if (opts.empty() && roads().contains(hold))
            for (const auto& n : roads().at(hold))
                if (auto it = ht.find(n); it != ht.end()) opts.insert(opts.end(), it->second.begin(), it->second.end());
        return opts.empty() ? std::string("the next valley") : rng.pick(opts);
    }
    std::string when(std::int64_t hour) const {
        const std::int64_t days = now / kHoursPerDay - hour / kHoursPerDay;
        if (days <= 0) return "today";
        if (days == 1) return "yesterday";
        if (days == 2) return "two days back";
        if (days == 3) return "three days back";
        if (days <= 6) return std::format("last {}", weekdayName(dateOf(hour).weekday));
        if (days <= 13) return "last week";
        return "a while back";
    }
    // The player, as folk would say it: rarely by name.
    std::string player() {
        aboutPlayer = true;
        if (!w.news().playerName.empty() && rng.chance(nameChance)) {
            named = true;
            return w.news().playerName;
        }
        static constexpr std::array<const char*, 8> desc{ "a stranger", "a lone traveller", "an outlander nobody could put a name to",
                                                          "some sellsword passing through", "a hooded wanderer", "a newcomer with hard eyes",
                                                          "a traveller nobody knew", "some adventurer" };
        return desc[static_cast<std::size_t>(variant(static_cast<int>(desc.size()), "pl"))];
    }

    // A clause (no closing full stop) or nothing if this kind isn't talked about.
    std::optional<std::string> clause(const ChronicleEntry& e) {
        const Person* p = at(e, 0);
        const Person* q = at(e, 1);
        const std::string place = placeOf(w, e);
        const std::string t = town(place);
        const std::string wn = when(e.hour);
        const std::string A = outfit(e.a), B = outfit(e.b);
        switch (e.kind) {
        case EventKind::Killed: {
            if (!p) return std::nullopt;
            const std::string pl = player();
            switch (variant(3, "kill")) {
            case 0: return std::format("{} cut down {}{} near {} {}", pl, name(p), of(p), t, wn);
            case 1: return std::format("{}{} met a blade near {} {}, and {} left {} where {} fell", name(p), of(p), t, wn, pl, him(p), he(p));
            default: return std::format("{} won't be drinking here again; {} saw to that {}", name(p), pl, wn);
            }
        }
        case EventKind::Death: {
            if (!p) return std::nullopt;
            const Outfit* o = w.outfit(p->outfit);
            if (o && o->leader == p->id) return std::format("{}, who led {}, is dead", name(p), o->name);
            switch (variant(3, "death")) {
            case 0: return std::format("{}{} is dead, {}", name(p), of(p), wn);
            case 1: return std::format("they're lighting candles for {}{} in {}", name(p), of(p), hallFor(place) ? hallFor(place)->name : "the Hall of the Dead");
            default: return std::format("{}{} breathed {} last {}", name(p), of(p), his(p), wn);
            }
        }
        case EventKind::Kidnapped: {
            // The taking (logged with player=false) is the talk of the road; how it ends is the player's own business.
            if (!p || e.player) return std::nullopt;
            const std::string pl = player();
            switch (variant(3, "kidnap")) {
            case 0: return std::format("{}{} carried off one of {}'s companions near {} {}", name(p), of(p), pl, t, wn);
            case 1: return std::format("somebody who rides with {} was dragged off near {} {}; folk say {}{} has them", pl, t, wn, name(p), of(p));
            default: return std::format("{}{} is holding a companion of {}'s for ransom, they say", name(p), of(p), pl);
            }
        }
        case EventKind::Duel:
            if (!p || !q) return std::nullopt;
            if (rng.chance(0.5f)) return std::format("{} and {} fell out over a game of cards {}, and only {} walked away", name(p), name(q), wn, p->first);
            return std::format("{} called {} a cheat at cards; steel came out, and {} is in the ground for it", name(q), name(p), q->first);
        case EventKind::Robbery:
            if (!p) return std::nullopt;
            switch (variant(3, "rob")) {
            case 0: return std::format("{}{} stopped a carriage near {} {} and emptied every purse in it", name(p), of(p), t, wn);
            case 1: return std::format("a carriage out of {} was robbed {}; the driver swears it was {}{}", t, wn, name(p), of(p));
            default: return std::format("{} have been working the roads round {}; {} took a whole strongbox {}", cap(A), t, name(p), wn);
            }
        case EventKind::Battle: {
            const Outfit* oa = w.outfit(e.a);
            std::string fallen;
            for (std::size_t i = 0; i < e.people.size() && i < 2; ++i)
                if (const Person* f = at(e, i)) fallen += (fallen.empty() ? "" : " and ") + f->displayName();
            if (oa && oa->kind == OutfitKind::Brood)
                return std::format("a dragon came down on {} {}{}", t, wn, fallen.empty() ? "" : std::format("; {} died on the walls", fallen));
            if (oa && oa->kind == OutfitKind::Horde)
                return std::format("{} crept out of the dark near {} {} and dragged folk below", A, t, wn);
            if (rng.chance(0.5f)) return std::format("{} and {} came to blows in {} {}{}", A, B, holdTitle(place), wn,
                                                     fallen.empty() ? "" : std::format("; {} among the dead", fallen));
            return std::format("there's been fighting in {} between {} and {}, and the crows are fat for it", holdTitle(place), A, B);
        }
        case EventKind::WarDeclared:
            if (rng.chance(0.5f)) return std::format("{} and {} are at open war over {}", A, B, holdTitle(place));
            return std::format("blood's up between {} and {}; it's war in {} now", A, B, holdTitle(place));
        case EventKind::Truce: return std::format("{} and {} have shaken hands on a truce, for now", A, B);
        case EventKind::Peace:
            if (e.b == kNoOutfit) return std::format("{} are finished, scattered or dead", A);
            return std::format("the fighting between {} and {} is over", A, B);
        case EventKind::CampTaken: return std::format("{} drove {} out of their camp in {} {}", A, B, holdTitle(place), wn);
        case EventKind::Flashpoint: return std::format("there was blood between {} and {} in {} {}, and it won't be the last", A, B, holdTitle(place), wn);
        case EventKind::NewLeader:
            if (!p) return std::nullopt;
            if (rng.chance(0.5f)) return std::format("{} leads {} now", name(p), outfit(p->outfit));
            return std::format("{} have a new chief, {}, and they say {}'s harder than the last", cap(outfit(p->outfit)), name(p), he(p));
        case EventKind::Joined:
            if (!p) return std::nullopt;
            if (e.a == kNoOutfit) {
                if (rng.chance(0.5f)) return std::format("{} has gone to the bandits {}; hard times will do that to a man", name(p), wn);
                return std::format("{} couldn't pay {} debts and took to the roads with an axe", name(p), his(p));
            }
            if (e.b != kNoOutfit) return std::format("{} has left {} for {}, and {} won't forget it", name(p), B, A, B);
            if (rng.chance(0.5f)) return std::format("{} has taken up with {} {}", name(p), A, wn);
            return std::format("{} joined {}; {}'ll be wearing their colours now", name(p), A, he(p));
        case EventKind::Deserted:
            if (!p) return std::nullopt;
            if (e.text.find("hanged") != std::string::npos) return std::format("{} caught {} and hanged {} for a deserter", A, name(p), him(p));
            if (e.text.find("dragged") != std::string::npos) return std::format("{} dragged {} back in chains; that's what running gets you", A, name(p));
            return std::format("{} has run out on {}, and they're looking for {}", name(p), A, him(p));
        case EventKind::Beast:
            // The blood is a secret; only what folk saw is talked about.
            if (!p || e.text.find("swear they saw") == std::string::npos) return std::nullopt;
            if (rng.chance(0.5f)) return std::format("folk near {} swear they saw {} turn into a beast {}", t, name(p), wn);
            return std::format("there's talk {} is not what {} seems; a hunter near {} saw something and won't speak of it", name(p), he(p), t);
        case EventKind::Promotion:
            if (!p) return std::nullopt;
            return std::format("{} has risen in {}; watch that one", name(p), outfit(p->outfit));
        case EventKind::Feud:
            if (p && q) return std::format("{} and {} nearly came to knives over cards {}", name(p), name(q), wn);
            if (!p) return std::nullopt;
            return std::format("{}{} snapped in camp and beat a man half to death", name(p), of(p));
        case EventKind::Drunk:
            if (!p) return std::nullopt;
            return std::format("{}{} drank a tavern in {} dry and broke three chairs and a nose", name(p), of(p), t);
        case EventKind::Jailed:
            if (!p) return std::nullopt;
            if (e.text.find("walked out") != std::string::npos) return std::format("{} walked out of the cells {}, and nobody's sure who paid", name(p), wn);
            if (e.text.find("Justiciars") != std::string::npos) return std::format("Thalmor Justiciars took {}{} from {} bed {}; nobody expects to see {} again", name(p), of(p), his(p), wn, him(p));
            return std::format("the guard finally threw {}{} in the cells", name(p), of(p));
        case EventKind::Marriage:
            if (!p) return std::nullopt;
            if (rng.chance(0.5f)) return std::format("{} was wed at the Temple of Mara {}, poor soul", name(p), wn);
            return std::format("{}{} got married, of all things", name(p), of(p));
        case EventKind::Sick:
            if (!p) return std::nullopt;
            if (e.text.find(" died of ") != std::string::npos) return std::format("{} took sick and died {}", name(p), wn);
            return std::format("{}{} caught something foul; keep clear of {}", name(p), of(p), him(p));
        case EventKind::QuitLife:
            if (!p) return std::nullopt;
            return std::format("{} has quit {} and the whole life with it", name(p), outfit(p->outfit));
        case EventKind::Funeral:
            if (e.player && q) return std::format("{} stood among the mourners at {}'s rites, bold as you like", player(), name(q));
            if (!p || !q) return std::nullopt;
            return std::format("{} has been seen weeping at {}'s grave", name(p), name(q));
        case EventKind::Nemesis: {
            if (!p) return std::nullopt;
            const std::string pl = player();
            if (rng.chance(0.5f)) return std::format("{}{} has been asking after {}, and not to buy a drink", name(p), of(p), pl);
            return std::format("{} swears {}'ll see {} dead", name(p), he(p), pl);
        }
        case EventKind::Grudge:
            if (!p) return std::nullopt;
            return std::format("{}'s grudge against {} has turned black", name(p), player());
        case EventKind::Forgiven:
            if (!p) return std::nullopt;
            return std::format("{} has let go of an old grudge against {}; wonders never cease", name(p), player());
        case EventKind::Unrest: case EventKind::Ambush: case EventKind::Execution: case EventKind::Sabotage: case EventKind::Brawl:
        case EventKind::Challenge: case EventKind::Song: case EventKind::Roads: {
            // Faction politics write whole sentences: told as they stand, lower-cased into the teller's frame.
            std::string c = e.text;
            while (!c.empty() && (c.back() == '.' || c.back() == ' ')) c.pop_back();
            if (c.empty()) return std::nullopt;
            if (c.size() > 1 && c[0] >= 'A' && c[0] <= 'Z' && c.compare(0, 4, "The ") == 0) c[0] = static_cast<char>(c[0] - 'A' + 'a');
            return c;
        }
        case EventKind::Gear: {
            if (!p) {  // an outfit re-armed or gone short
                if (e.a == kNoOutfit) return std::nullopt;
                if (e.text.find("buying arms") != std::string::npos)
                    return rng.chance(0.5f) ? std::format("{} have been buying arms; their men are better kitted than last season", cap(A))
                                            : std::format("the smiths can't keep up with what {} are paying for steel", A);
                return std::format("{} can't keep their men in kit; half of them are making do", A);
            }
            if (e.player) {  // the player's own thing, worn as a trophy
                const HeldItem* worn = nullptr;
                for (const auto& h : p->held)
                    if (h.worn) worn = &h;
                if (!worn) return std::nullopt;
                const std::string pl = player();
                if (rng.chance(0.5f)) return std::format("{}{} is walking about in {}'s own {}, and makes sure everyone sees it", name(p), of(p), pl, worn->name);
                return std::format("{} wears a {} taken off {}; says {}'ll give it back when {} comes for it", name(p), worn->name, pl, he(p), pl);
            }
            if (e.text.find("off the body") != std::string::npos && !p->gear.spoils.empty())
                return std::format("{}{} wears {} taken off a dead man, and doesn't care who knows", name(p), of(p), p->gear.spoils.back().look);
            if (e.text.find(" is down to ") != std::string::npos) return std::format("{}{} has come down in the world; robbed bare, they say", name(p), of(p));
            return std::format("{}{} has been seen in new armour {}; someone's been paid well", name(p), of(p), wn);
        }
        case EventKind::Fed: case EventKind::Drained: case EventKind::Turned: case EventKind::Cured: case EventKind::Dread: {
            // Vampire hunger: the chronicle line already reads the way folk tell it ("A farmhand was found bled white at...").
            if (e.player) {
                if (e.kind != EventKind::Dread) return std::nullopt;  // a follower's business is the player's own
                return std::format("{} drove off a pale thing that was feeding in the night {}, they say", player(), wn);
            }
            std::string s = e.text;
            if (!s.empty() && s.back() == '.') s.pop_back();
            if (s.starts_with("A ") || s.starts_with("An ") || s.starts_with("The ") || s.starts_with("Fear ") || s.starts_with("Someone ")) s[0] = static_cast<char>(s[0] - 'A' + 'a');
            return s;
        }
        case EventKind::Checkpoint: {
            if (e.a == kNoOutfit) return std::nullopt;
            const std::string& x = e.text;
            if (x.find("caught") != std::string::npos && p)
                return std::format("{}'s men took {}{} at their roadblock near {} {}, in chains", cap(A), name(p), of(p), t, wn);
            if (x.find("seized") != std::string::npos)
                return rng.chance(0.5f) ? std::format("{} seized a whole caravan of {}'s on the road near {}", cap(A), B, t)
                                        : std::format("{} lost a caravan to {}'s roadblock near {}; not a crate came through", cap(B), A, t);
            if (x.find("overran") != std::string::npos)
                return std::format("{} burned {}'s barricade near {} {}; the road's open again, for now", cap(A), B, t, wn);
            if (x.find("driven off") != std::string::npos) return std::format("{} tried {}'s roadblock near {} and got a bloody nose for it", cap(A), B, t);
            if (x.find("lifted") != std::string::npos || x.find("left their post") != std::string::npos)
                return std::format("{} have taken their men off the road near {}; you can travel easy again", cap(A), t);
            if (x.find("hard on") != std::string::npos) return std::format("{} are feeling the roadblocks near {}; their trade's dried up", cap(A), t);
            if (x.find("guard post") != std::string::npos)
                return std::format("{} have put men on the gate at {}; everyone coming in gets a look", cap(A), t);
            return rng.chance(0.5f) ? std::format("{} have put a barricade across the road near {}; they're stopping folk", cap(A), t)
                                    : std::format("mind the roads near {}: {} are stopping travellers there", t, A);
        }
        case EventKind::PlayerDeed: {
            if (const auto job = workDone(w, e)) return std::format("{} finished the {} for {}", player(), job->first, job->second);
            if (!p) return std::nullopt;
            const std::string pl = player();
            if (e.text.find("walk right") != std::string::npos) return std::format("{} will limp the rest of {} days, thanks to {}", name(p), his(p), pl);
            return std::format("{} crawled away from a fight with {} {}, scarred for life", name(p), pl, wn);
        }
        // Alliance lines cover making one, calling on one and refusing: the chronicle's own wording tells them apart.
        case EventKind::Alliance: {
            if (e.b == kNoOutfit) return std::nullopt;
            if (e.text.find("turned away") != std::string::npos) return std::format("{} sent envoys to {} {}, and got the door for their trouble", A, B, wn);
            if (e.text.find("would not") != std::string::npos) return std::format("{} begged {} for men and got nothing; that friendship won't last", B, A);
            if (e.text.find(" men to ") != std::string::npos)
                return std::format("{} have sent men to stand with {}; friends in need, they say", A, B);
            if (e.text.find("swore to avenge") != std::string::npos && p) return std::format("{}{} has sworn to avenge {}'s chief, and means it", name(p), of(p), B);
            if (e.player) return std::format("{} and {} have been trading word about {}", A, B, player());
            switch (variant(3, "ally")) {
            case 0: return std::format("{} and {} are hand in glove these days", A, B);
            case 1: return std::format("{} have been seen drinking with {}; something's afoot between them", cap(A), B);
            default: return std::format("word is {} and {} have made common cause", A, B);
            }
        }
        case EventKind::AllianceBroken:
            if (e.b == kNoOutfit) return std::nullopt;
            if (e.text.find("sold out") != std::string::npos || e.text.find("betrayed") != std::string::npos)
                return std::format("{} sold out their own friends {}; never trust a smiling ally", A, B);
            if (e.text.find("civil war resumes") != std::string::npos) return "the truce is dead with the dragon; it's Legion against Stormcloak again";
            if (e.text.find("enemies now") != std::string::npos) return std::format("{} and {} were allies a season ago, and now they'd kill each other on sight", A, B);
            if (rng.chance(0.5f)) return std::format("{} and {} have fallen out, and it was ugly", A, B);
            return std::format("whatever was between {} and {} is finished", A, B);
        case EventKind::Hunt: case EventKind::Raid: case EventKind::Raised: {
            // world_hunts.cpp writes these as whole sentences told the way folk tell them.
            if (e.player || e.text.empty()) return std::nullopt;  // what the player did himself is told elsewhere
            std::string s = e.text;
            while (!s.empty() && (s.back() == '.' || s.back() == ' ')) s.pop_back();
            if (const auto dot = s.find(". "); dot != std::string::npos) s.resize(dot);  // the first sentence only
            return s;
        }
        default: return std::nullopt;
        }
    }

    std::string sighting(const Person& n) {
        const std::string t = town(n.lastSeenHold);
        const std::string pl = player();
        if (rng.chance(0.5f)) return std::format("{}{} was seen near {}, asking questions about {}", name(&n), of(&n), t, pl);
        return std::format("{} has been drinking alone near {}, sharpening a blade and asking after {}", name(&n), t, pl);
    }
};

float nameChanceFor(const World& w, std::int64_t now) {
    if (w.news().playerName.empty()) return 0.0f;
    int kills = 0;
    const auto& ch = w.chronicle();
    for (auto it = ch.rbegin(); it != ch.rend() && it->hour > now - 30 * kHoursPerDay; ++it) kills += it->player && it->kind == EventKind::Killed && w.talkedOf(*it);
    return std::min(0.25f, 0.08f + 0.03f * static_cast<float>(kills));
}

std::string gossip(Rng& rng, const std::string& clause, const std::string& town) {
    static constexpr std::array<const char*, 10> open{ "They say {}.", "Word from {1} is that {0}.", "A carter in from {1} swears {0}.",
                                                       "Don't spread it about, but {}.", "The talk round the hearth is that {}.",
                                                       "Heard it from a Khajiit caravan: {}.", "Some guard was boasting that {}.",
                                                       "A courier came through with news: {}.", "Folk in {1} can't stop talking. Seems {0}.",
                                                       "By Ysmir, you'll not believe it: {}." };
    static constexpr std::array<const char*, 10> close{ "", "", "", " Make of that what you will.", " Gods keep us.", " I'd keep off that road, if I were you.",
                                                        " Shor's bones, what a world.", " Mara's mercy on them all.", " But you didn't hear it from me.", "" };
    std::string s = std::vformat(pickOf(rng, open), std::make_format_args(clause, town));
    return cap(s) + pickOf(rng, close);
}

}  // namespace

// ---- the land --------------------------------------------------------------------------------------

int holdDistance(const std::string& a, const std::string& b) {
    if (a.empty() || b.empty()) return 9;
    if (a == b) return 0;
    const auto& r = roads();
    if (!r.contains(a) || !r.contains(b)) return 9;
    std::map<std::string, int> seen{ { a, 0 } };
    std::deque<std::string> q{ a };
    while (!q.empty()) {
        const std::string h = q.front();
        q.pop_front();
        for (const auto& n : r.at(h)) {
            if (seen.contains(n)) continue;
            seen[n] = seen[h] + 1;
            if (n == b) return seen[n];
            q.push_back(n);
        }
    }
    return 9;
}

std::string holdTitle(const std::string& hold) {
    if (hold == "Pale" || hold == "Rift" || hold == "Reach") return "the " + hold;
    if (hold == "Whiterun" || hold == "Falkreath") return hold + " Hold";
    return hold.empty() ? std::string("Skyrim") : hold;
}

// ---- the papers -----------------------------------------------------------------------------------

// One for each hold, named for it: with four regional papers, Riften sold "The Windhelm Bellman" and it read like a mistake
// (Nexus, 2026-12-26). The first of each old region keeps its key, so what a save holds stays that paper's.
const std::vector<Paper>& papers() {
    static const std::vector<Paper> p{
        { "crier", "The Haafingar Crier", "Solitude", "Cried from the Blue Palace steps to every hearth in Haafingar", { "Haafingar" } },
        { "hjaalmarch", "The Hjaalmarch Crier", "Morthal", "Cried across the marsh, to the last lantern", { "Hjaalmarch" } },
        { "reach", "The Reach Crier", "Markarth", "Cried from the stone stairs of Markarth to every hill of the Reach", { "Reach" } },
        { "dispatch", "The Whiterun Dispatch", "Whiterun", "Carried from Dragonsreach across the plains", { "Whiterun" } },
        { "falkreath", "The Falkreath Dispatch", "Falkreath", "Carried through the pines, by daylight if it can be helped", { "Falkreath" } },
        { "bellman", "The Eastmarch Bellman", "Windhelm", "Rung in the Stone Quarter for all of Eastmarch", { "Eastmarch" } },
        { "pale", "The Pale Bellman", "Dawnstar", "Rung over the harbour at Dawnstar", { "Pale" } },
        { "winterhold", "The Winterhold Bellman", "Winterhold", "Rung at the edge of the ice for those who stayed", { "Winterhold" } },
        { "rift", "The Rift Bellman", "Riften", "Rung along the canal at Riften for all of the Rift", { "Rift" } },
        { "ashsheet", "The Solstheim Ash-Sheet", "Raven Rock", "Set down under the eye of the Redoran Guard", { "Solstheim" } },
    };
    return p;
}

const Paper& paperFor(const std::string& hold) {
    for (const auto& p : papers())
        if (std::ranges::find(p.holds, hold) != p.holds.end()) return p;
    return *std::ranges::find(papers(), std::string_view("dispatch"), [](const Paper& p) { return std::string_view(p.key); });
}

namespace {
bool inRegion(const Paper& paper, const std::string& hold) { return std::ranges::find(paper.holds, hold) != paper.holds.end(); }

// The presses have run every few days since 4E 190; an issue comes off at the sixth hour.
std::int64_t pressEpoch() { return hourOf(190, 0, 1, 0) + 6; }
}  // namespace
int issueNumber(std::int64_t hour) {
    const std::int64_t since = hour - pressEpoch();
    return since < 0 ? 0 : static_cast<int>(since / (kDaysPerIssue * kHoursPerDay)) + 1;
}
std::int64_t issueHour(int number) { return pressEpoch() + static_cast<std::int64_t>(number - 1) * kDaysPerIssue * kHoursPerDay; }

bool NewsDesk::owns(const std::string& paper, int number) const {
    return std::ranges::find(bought, std::format("{}:{}", paper, number)) != bought.end();
}

// ---- rumours ---------------------------------------------------------------------------------------

float rumourScore(const World& w, const ChronicleEntry& e, const std::string& hold, std::int64_t now) {
    if (!w.talkedOf(e)) return 0;  // a kill nobody knows about yet (world_witness.cpp)
    const float notable = notability(e.kind);
    if (notable <= 0) return 0;
    const float ageDays = std::max(0.0f, static_cast<float>(now - e.hour) / kHoursPerDay);
    if (ageDays > 30 || e.hour > now) return 0;
    const float recency = std::exp(-ageDays / 6.0f);
    const int dist = holdDistance(placeOf(w, e), hold);
    if (e.kind == EventKind::Gear && !e.player && dist >= 9) return 0;  // who wears what is talked of where he's seen, not anywhere
    const float near = closeness(dist);
    return notable * (1.0f + tierBonus(w, e)) * recency * near * (e.player ? 1.3f : 1.0f);
}

std::vector<Rumour> rumourCandidates(const World& w, const std::string& hold, std::int64_t now) {
    std::vector<Rumour> out;
    const auto& ch = w.chronicle();
    for (std::size_t i = ch.size(); i-- > 0;) {
        const auto& e = ch[i];
        if (e.hour < now - 30 * kHoursPerDay) break;
        const float s = rumourScore(w, e, hold, now);
        if (s <= 0.001f) continue;
        Rumour r;
        r.kind = e.kind;
        r.hour = e.hour;
        r.hold = placeOf(w, e);
        r.score = s;
        r.aboutPlayer = e.player;
        r.entry = i;
        out.push_back(std::move(r));
    }
    // A nemesis about: folk notice a hard-faced stranger asking after someone.
    for (const auto& [id, p] : w.people()) {
        if (!p.nemesis || !p.active() || p.crippled || !inSkyrim(w, p)) continue;
        const int d = holdDistance(p.lastSeenHold, hold);
        if (d > 1) continue;
        Rumour r;
        r.kind = EventKind::Nemesis;
        r.hour = now;
        r.hold = p.lastSeenHold;
        r.score = 0.45f * closeness(d) * (1.0f + static_cast<float>(p.hate) * 0.15f);
        r.aboutPlayer = true;
        r.sighting = true;
        r.person = id;
        out.push_back(std::move(r));
    }
    std::ranges::sort(out, [](const Rumour& a, const Rumour& b) {
        if (a.score != b.score) return a.score > b.score;
        if (a.hour != b.hour) return a.hour > b.hour;
        return a.person < b.person;  // sightings tie-break by id, not by unordered_map order
    });
    return out;
}

std::optional<Rumour> tellRumour(World& w, const std::string& hold) {
    NewsDesk& desk = w.news();
    const std::int64_t now = w.now();
    auto cands = rumourCandidates(w, hold, now);
    auto keyOf = [&](const Rumour& r) { return r.sighting ? mix64(r.person * 977ULL + static_cast<std::uint64_t>(now / kHoursPerDay)) : entryKey(w.chronicle()[r.entry]); };
    std::erase_if(cands, [&](const Rumour& r) { return std::ranges::find(desk.toldRecently, keyOf(r)) != desk.toldRecently.end(); });
    if (cands.size() > 12) cands.resize(12);
    Rng rng = newsRng(w, hashStr(hold) ^ static_cast<std::uint64_t>(now), desk.told);
    const float nameChance = nameChanceFor(w, now);
    while (!cands.empty()) {
        std::vector<float> weights;
        for (const auto& c : cands) weights.push_back(c.score);
        const std::size_t i = rng.weighted(weights);
        Rumour r = cands[i];
        Teller t{ w, rng, now, nameChance };
        std::optional<std::string> clause;
        std::string where;
        if (r.sighting) {
            if (const Person* p = w.person(r.person)) clause = t.sighting(*p);
        } else {
            clause = t.clause(w.chronicle()[r.entry]);
        }
        where = t.source(r.hold);
        if (!clause) {
            cands.erase(cands.begin() + static_cast<std::ptrdiff_t>(i));
            continue;
        }
        r.text = gossip(rng, *clause, where);
        r.aboutPlayer = t.aboutPlayer;
        r.namesPlayer = t.named;
        desk.toldRecently.push_back(keyOf(r));
        if (desk.toldRecently.size() > 16) desk.toldRecently.erase(desk.toldRecently.begin());
        ++desk.told;
        return r;
    }
    ++desk.told;
    return std::nullopt;
}

void learnFromRumour(World& w, const Rumour& r, const std::string& hold) {
    std::vector<PersonId> people;
    if (r.sighting) people.push_back(r.person);
    else if (r.entry < w.chronicle().size()) people = w.chronicle()[r.entry].people;
    // The outfits it speaks of are known now (world_discovery.cpp).
    const std::string heard = std::format("you heard a rumour in {}", holdTitle(hold));
    if (r.entry < w.chronicle().size()) {
        w.discoverOutfit(w.chronicle()[r.entry].a, heard);
        w.discoverOutfit(w.chronicle()[r.entry].b, heard);
    }
    for (PersonId id : people)
        if (const Person* p = w.person(id)) w.discoverOutfit(p->outfit, heard);
    static constexpr Fact kTold[]{ Fact::Temper, Fact::Look, Fact::Heirloom, Fact::Style, Fact::Faith };
    w.heardOf(people, kTold, 1, std::format("a rumour in {}", holdTitle(hold)), std::format("From a rumour in {}", holdTitle(hold)));
}

// ---- the broadsheet --------------------------------------------------------------------------------

namespace {

std::string headlineFor(Rng& rng, const World& w, const ChronicleEntry& e, const Teller& t, const std::string& town, bool aboutPlayerNamed) {
    const Person* p = t.at(e, 0);
    const Person* q = t.at(e, 1);
    const std::string A = t.outfit(e.a), B = t.outfit(e.b);
    const std::string place = holdTitle(placeOf(w, e));
    switch (e.kind) {
    case EventKind::Killed:
        if (aboutPlayerNamed) return std::format("{} slays {} near {}", w.news().playerName, Teller::name(p), town);
        return rng.chance(0.5f) ? std::format("Stranger slays {} near {}", Teller::name(p), town) : std::format("Death on the {} road", town);
    case EventKind::Death: return std::format("{} is dead", Teller::name(p));
    case EventKind::Duel: return rng.chance(0.5f) ? std::string("Card game ends in a killing") : std::format("Duel in {}: {} falls", town, q ? q->first : "a man");
    case EventKind::Robbery: return rng.chance(0.5f) ? std::format("Carriage robbed on the {} road", town) : std::format("{} strike the roads again", cap(A));
    case EventKind::Battle: {
        const Outfit* oa = w.outfit(e.a);
        if (oa && oa->kind == OutfitKind::Brood) return std::format("Dragon falls on {}", town);
        if (oa && oa->kind == OutfitKind::Horde) return std::format("Folk taken from {} in the night", town);
        return std::format("Blood in {}: {} and {} clash", place, A, B);
    }
    case EventKind::WarDeclared: return std::format("War in {}! {} and {} take up arms", place, A, B);
    case EventKind::CampTaken: return std::format("{} seize a camp from {}", cap(A), B);
    case EventKind::NewLeader: return std::format("A new chief for {}", p ? t.outfit(p->outfit) : A);
    case EventKind::Truce: return std::format("Truce between {} and {}", A, B);
    case EventKind::Peace: return e.b == kNoOutfit ? std::format("The end of {}", A) : std::format("Peace at last in {}", place);
    case EventKind::Flashpoint: return std::format("Bad blood in {}", place);
    case EventKind::Nemesis: return "A grudge is sworn";
    case EventKind::PlayerDeed:
        if (const auto job = workDone(w, e)) return std::format("Work well done for {}", job->second);
        return "A fight on the road, and a man who will not forget it";
    case EventKind::Grudge: return "An old grudge turns black";
    case EventKind::Forgiven: return "A grudge laid to rest";
    case EventKind::Funeral: return "A stranger among the mourners";
    case EventKind::Alliance:
        if (e.text.find("High Hrothgar") != std::string::npos) return "TRUCE AT HIGH HROTHGAR";
        return std::format("{} and {} join hands", cap(A), B);
    case EventKind::AllianceBroken:
        if (e.text.find("civil war resumes") != std::string::npos) return "THE TRUCE IS OVER: WAR RETURNS TO SKYRIM";
        if (e.text.find("enemies now") != std::string::npos) return std::format("{} and {}: from allies to enemies", cap(A), B);
        return e.text.find("sold out") != std::string::npos ? std::format("Betrayal! {} sell out {}", cap(A), B) : std::format("{} and {} part ways", cap(A), B);
    case EventKind::Drained: return rng.chance(0.5f) ? std::format("Bled white at {}", town) : std::format("Another found drained near {}", town);
    case EventKind::Turned: return std::format("One of {}'s own walks with the dead", town);
    case EventKind::Dread: return std::format("Fear in {}", town);
    case EventKind::Fed: return "Two marks on the neck";
    case EventKind::Cured: return "Saved from the blood";
    case EventKind::Execution: return std::format("Execution at Castle Dour: {} goes to the block", p ? Teller::name(p) : "a rebel");
    case EventKind::Ambush: return std::format("Imperial courier waylaid on the {} road", town);
    case EventKind::Roads:
        if (e.text.find("cleared") != std::string::npos) return std::format("Guards clear a bandit nest near {}", town);
        if (e.text.find("moved into") != std::string::npos) return std::format("Bandits back in the hills near {}", town);
        return rng.chance(0.5f) ? std::format("Blood on the road near {}", town) : std::format("The {} roads are not safe", town);
    case EventKind::Sabotage: return rng.chance(0.5f) ? std::format("Foul play in {}", town) : std::format("Fire and ruin near {}", town);
    case EventKind::Challenge: return std::format("Blood in the stronghold: {} challenged", p ? Teller::name(p) : "a chief");
    case EventKind::Unrest: return std::format("Trouble in {}", town);
    case EventKind::Brawl: return "Fists fly at the Bannered Mare";
    case EventKind::Song: return "A new song from the Bards College";
    case EventKind::Joined: return e.a == kNoOutfit ? std::format("Another farmer turns bandit near {}", town) : std::format("{} swell their ranks", cap(A));
    case EventKind::Deserted: return std::format("A deserter from {}", A);
    case EventKind::Beast: return std::format("Beast seen near {}", town);
    default: return "News from the holds";
    }
}

std::string codaFor(Rng& rng, const World& w, const ChronicleEntry& e, bool named) {
    const Outfit* oa = w.outfit(e.a);
    switch (e.kind) {
    case EventKind::Killed:
        return named ? "The guard have taken no action, there being witnesses who swear it was a fair fight."
                     : "The guard ask anyone who saw the stranger's face to come forward.";
    case EventKind::Battle:
        if (oa && oa->kind == OutfitKind::Brood) return "The Jarl has doubled the watch on the walls.";
        if (oa && oa->kind == OutfitKind::Horde) return "Families near the old Dwemer ruins are bolting their doors at dusk.";
        return "Travellers are warned to keep clear of the fighting.";
    case EventKind::WarDeclared: return "Every sellsword in the hold has found work, and every farmer has found a reason to stay home.";
    case EventKind::CampTaken: return "The losers are said to be licking their wounds in the hills.";
    case EventKind::NewLeader: return "What this means for the roads, only the Nine can say.";
    case EventKind::Duel: return "The innkeeper has since banned dice.";
    case EventKind::Robbery: return rng.chance(0.5f) ? "The carriage drivers have raised their fares." : "A reward is promised for the strongbox's return.";
    case EventKind::Truce: return "Few expect it to hold past the thaw.";
    case EventKind::Peace: return "The roads are quieter for it.";
    case EventKind::Death: return "Rites will be held at the Hall of the Dead.";
    case EventKind::Flashpoint: return "Both sides deny starting it.";
    case EventKind::Nemesis: case EventKind::Grudge: return "Innkeepers are asked to send word to the guard if a hard-faced man asks after a traveller.";
    case EventKind::PlayerDeed:
        if (workDone(w, e)) return "The pay was counted out on the spot.";
        return named ? "Neither party would speak to this paper." : "The traveller's name is not known to this paper.";
    case EventKind::Alliance: return "Their rivals are said to be counting their swords.";
    case EventKind::AllianceBroken: return "Old friends make the worst enemies.";
    case EventKind::Drained: return "The guard ask folk to keep indoors after dark and to report any pale stranger.";
    case EventKind::Turned: return "The temples urge anyone bitten in the night to seek a cure at once.";
    case EventKind::Dread: return "The Vigilants of Stendarr have been seen at the gates.";
    case EventKind::Joined: return "Recruiters have been seen in every tavern this month.";
    case EventKind::Deserted: return "Anyone sheltering the man is warned they will share his fate.";
    case EventKind::Beast: return "The Jarl's steward urges calm, and silver.";
    default: return "";
    }
}

std::string witnessQuote(Rng& rng, const World& w, const ChronicleEntry& e, const std::string& town, const Paper& paper, bool named, std::set<std::string>& used) {
    const Outfit* oa = w.outfit(e.a);
    const char* line = "I'll say no more, for my own sake";
    switch (e.kind) {
    case EventKind::Battle:
        if (oa && oa->kind == OutfitKind::Brood) line = "The sky went black and then the roofs were burning";
        else if (oa && oa->kind == OutfitKind::Horde) line = "We heard them in the walls before we saw them";
        else line = rng.chance(0.5f) ? "I've never seen so much blood on the snow" : "They fought till the light went, and then by torchlight";
        break;
    case EventKind::Robbery: line = rng.chance(0.5f) ? "They had us out of the carriage before the horses stopped" : "Took my mother's ring and laughed about it"; break;
    case EventKind::Killed:
        if (named) line = rng.chance(0.5f) ? "Never seen steel move so fast" : "It was over before anyone thought to call the guard";
        else line = rng.chance(0.5f) ? "Whoever it was, they didn't stop to talk" : "Quick as a snake, and gone before the guard came";
        break;
    case EventKind::WarDeclared: line = "Every man with a sword is choosing a side"; break;
    case EventKind::Duel: line = "He swore the dice were loaded. Then the steel came out"; break;
    case EventKind::NewLeader: line = "The new one's harder than the old, mark me"; break;
    case EventKind::CampTaken: line = "You could see the smoke from the road"; break;
    case EventKind::Truce: case EventKind::Peace: line = "I'll believe it when the roads are safe"; break;
    case EventKind::Death: line = "Arkay keep the poor soul"; break;
    case EventKind::Nemesis: case EventKind::Grudge: line = "Eyes like a frozen lake, and asking about a stranger"; break;
    case EventKind::PlayerDeed: line = workDone(w, e) ? "Said it would be done, and it was done" : "Never seen a man so angry to be alive"; break;
    case EventKind::Alliance: line = "Saw their captains shake hands in the inn, bold as you like"; break;
    case EventKind::AllianceBroken: line = "Friends last week, knives out this week"; break;
    default: break;
    }
    static constexpr std::array<const char*, 5> spare{ "I'll say no more, for my own sake", "Mara keep us, it's not safe to sleep",
                                                       "I told my husband, and he didn't believe me either", "You can still see the marks on the road",
                                                       "The Jarl ought to do something, and he won't" };
    for (std::size_t i = 0; used.contains(line) && i < spare.size(); ++i) line = spare[(static_cast<std::size_t>(rng.range(0, 4)) + i) % spare.size()];
    used.insert(line);
    // Who saw it: folk of the paper's own country.
    static constexpr std::array<const char*, 12> trades{ "carter", "fishwife", "miller", "stablehand", "hunter", "farmer", "fletcher",
                                                         "blacksmith's apprentice", "priestess of Arkay", "bard", "beggar", "dockhand" };
    Race race = Race::Nord;
    const float roll = rng.unit();
    if (std::string_view(paper.key) == "ashsheet") race = roll < 0.75f ? Race::Dunmer : Race::Nord;
    else if (roll < 0.15f) race = Race::Imperial;
    else if (roll < 0.25f) race = inRegion(paper, "Haafingar") || inRegion(paper, "Hjaalmarch") || inRegion(paper, "Reach") ? Race::Breton : Race::Dunmer;
    else if (roll < 0.30f) race = Race::Redguard;
    if (!w.data().names.contains(race)) race = Race::Nord;
    const bool female = rng.chance(0.45f);
    std::string witness = "a passer-by";
    if (w.data().names.contains(race)) {
        const GeneratedName n = generateName(rng, w.data(), race, female);
        witness = n.last.empty() ? n.first : n.first + " " + n.last;
    }
    return std::format("\"{},\" says {}, a {} of {}.", line, witness, pickOf(rng, trades), town);
}

Article makeArticle(Rng& rng, const World& w, const ChronicleEntry& e, const Paper& paper, std::int64_t pub, float nameChance, bool withQuote,
                    std::set<std::string>& used) {
    Teller t{ w, rng, pub, nameChance };
    t.used = &used;
    Article a;
    a.kind = e.kind;
    a.hour = e.hour;
    a.hold = placeOf(w, e);
    const std::string town = t.town(a.hold);
    auto clause = t.clause(e);
    a.body = sentences(clause ? *clause + "." : e.text);
    a.aboutPlayer = t.aboutPlayer;
    a.namesPlayer = t.named;
    a.people = e.people;
    a.headline = cap(headlineFor(rng, w, e, t, town, t.named));
    const std::string coda = codaFor(rng, w, e, t.named);
    if (!coda.empty()) a.body += " " + coda;
    a.dateline = std::format("{}, {}", upper(town), dayMonth(e.hour));
    if (withQuote) a.quote = witnessQuote(rng, w, e, town, paper, t.named, used);
    return a;
}

const char* bondWord(BondKind k, bool female) {
    switch (k) {
    case BondKind::Sibling: return female ? "sister" : "brother";
    case BondKind::Parent: return female ? "mother" : "father";
    case BondKind::Child: return female ? "daughter" : "son";
    case BondKind::Cousin: return "cousin";
    case BondKind::Spouse: return female ? "wife" : "husband";
    case BondKind::Friend: return "friend";
    case BondKind::Sworn: return female ? "shield-sister" : "shield-brother";
    default: return "acquaintance";
    }
}

bool isHeadlineKind(EventKind k) {
    switch (k) {
    case EventKind::Killed: case EventKind::Battle: case EventKind::WarDeclared: case EventKind::CampTaken: case EventKind::NewLeader:
    case EventKind::Duel: case EventKind::Robbery: case EventKind::Truce: case EventKind::Peace: case EventKind::Death: case EventKind::Flashpoint:
    case EventKind::Alliance: case EventKind::AllianceBroken:
    case EventKind::Drained: case EventKind::Turned: case EventKind::Dread:
    case EventKind::Execution: case EventKind::Ambush: case EventKind::Sabotage: case EventKind::Challenge: case EventKind::Roads:
        return true;
    default: return false;
    }
}
bool isDeedKind(EventKind k) {
    return k == EventKind::Killed || k == EventKind::PlayerDeed || k == EventKind::Nemesis || k == EventKind::Grudge || k == EventKind::Forgiven ||
           k == EventKind::Funeral;
}
bool isGossipKind(EventKind k) {
    switch (k) {
    case EventKind::Marriage: case EventKind::Drunk: case EventKind::Feud: case EventKind::Jailed: case EventKind::Sick: case EventKind::QuitLife:
    case EventKind::Promotion: case EventKind::Funeral: case EventKind::Fed: case EventKind::Cured: case EventKind::Unrest: case EventKind::Brawl: case EventKind::Song:
        return true;
    default: return false;
    }
}

// The notice of one of the dead: where, when, and who will be there. Empty hall: his hold buries nobody.
FuneralNotice noticeOf(const World& w, const ChronicleEntry& e, const Person& p) {
    FuneralNotice f;
    const bool pyre = burnsAtSkyforge(w, p);
    const Hall* hall = pyre ? &kSkyforge : hallFor(!e.hold.empty() ? e.hold : !p.homeHold.empty() ? p.homeHold : p.lastSeenHold);
    f.dead = p.id;
    f.name = p.displayName();
    f.outfit = w.outfit(p.outfit) ? w.outfit(p.outfit)->name : "";
    if (hall) {
        f.hall = hall->name;
        f.hallTown = hall->town;
    }
    // Two days after, but no sooner than the day after the next paper, so that whoever reads it can still come.
    const std::int64_t day = std::max(e.hour / kHoursPerDay + 2, issueHour(issueNumber(e.hour) + 1) / kHoursPerDay + 1);
    f.hour = day * kHoursPerDay + (pyre ? kPyreFromHour : kFuneralFromHour);
    f.killedByPlayer = e.kind == EventKind::Killed && w.talkedOf(e);
    f.killed = e.kind == EventKind::Killed;
    f.died = e.hour;
    for (const auto& b : p.bonds) {
        if (b.kind == BondKind::Rival) continue;
        if (const Person* m = w.person(b.other); m && m->active()) f.mourners.push_back(m->id);
    }
    if (pyre)  // the Companions stand together for one of theirs; Aela, Farkas and the others the game has stand at Jorrvaskr's door already
        for (PersonId id : w.roster(p.outfit)) {
            const Person* m = w.person(id);
            if (f.mourners.size() >= 6) break;
            if (m && !m->lore && std::ranges::find(f.mourners, id) == f.mourners.end()) f.mourners.push_back(id);
        }
    else if (hall)  // in a hall, some of their own band come beside kin and friends: four to six in all, if there are so many
        for (PersonId id : w.roster(p.outfit)) {
            const Person* m = w.person(id);
            if (f.mourners.size() >= 4 + p.id % 3) break;
            if (!m || !m->active() || m->lore || m->nemesis || id == p.id || std::ranges::find(f.mourners, id) != f.mourners.end()) continue;
            if (std::ranges::any_of(p.bonds, [&](const Bond& b) { return b.kind == BondKind::Rival && b.other == id; })) continue;
            f.mourners.push_back(id);
        }
    return f;
}

// What someone was seen doing: worth a line of its own beside his face.
bool isSightingKind(const ChronicleEntry& e) {
    switch (e.kind) {
    case EventKind::Robbery: case EventKind::Duel: case EventKind::Jailed: case EventKind::Ambush: case EventKind::Sabotage: case EventKind::Brawl:
    case EventKind::Challenge: case EventKind::Unrest: case EventKind::Rescue:
        return true;
    case EventKind::Drunk: return e.text.find("brawl") != std::string::npos;
    default: return false;
    }
}
// Bandits robbed a cart and nobody knows which: whom the driver swears to. A known outlaw who is in that hold, best one the
// player has met; the same one however often the paper is asked.
const Person* swornTo(const World& w, const ChronicleEntry& e, const std::string& hold) {
    const Person* best = nullptr;
    std::uint64_t bestRank = 0;
    for (const auto& [id, p] : w.people()) {
        const Outfit* o = p.active() && p.civilized() && !p.lore ? w.outfit(p.outfit) : nullptr;
        if (!o || o->kind != OutfitKind::Gang || (e.a != kNoOutfit && e.a != p.outfit && e.b != p.outfit) || p.lastSeenHold != hold) continue;
        const std::uint64_t rank = (static_cast<std::uint64_t>(p.nemesis) << 62) | (static_cast<std::uint64_t>(p.metPlayer) << 61) |
                                   (hashStr(std::format("{}:{}", id, e.hour)) >> 4);
        if (!best || rank > bestRank) best = &p, bestRank = rank;
    }
    return best;
}
Article sighting(Rng& rng, const World& w, const ChronicleEntry& e, const Person& p) {
    Article a;
    a.kind = e.kind;
    a.hour = e.hour;
    a.hold = placeOf(w, e);
    a.people = { p.id };
    a.headline = p.displayName();
    a.dateline = std::format("{}, {}", upper(holdTitle(a.hold)), dayMonth(e.hour));
    const Outfit* o = w.outfit(p.outfit);
    const std::string who = p.displayName() + (o ? " of " + o->name : std::string{}), on = dayMonth(e.hour);
    if (e.kind == EventKind::Robbery && e.people.empty()) {
        std::string s = e.text;
        while (!s.empty() && (s.back() == '.' || s.back() == ' ')) s.pop_back();
        a.body = rng.chance(0.5f) ? std::format("{}. The driver swears one of them was {}.", s, who) : std::format("{}. {} was seen among them, plain as day.", s, who);
        return a;
    }
    if (e.kind == EventKind::Robbery) {
        const auto at = e.text.find(" outside "), end = e.text.find(" and got away");
        const std::string where = at == std::string::npos || end == std::string::npos || end < at ? " in " + holdTitle(a.hold) : e.text.substr(at, end - at);
        switch (rng.range(0, 2)) {
        case 0: a.body = std::format("{} was seen robbing travellers{} on the {}. Keep your coin out of sight.", who, where, on); break;
        case 1: a.body = std::format("{} was seen stopping a carriage{} on the {}. The passengers lost every purse they had.", who, where, on); break;
        default: a.body = std::format("The driver of a carriage robbed{} on the {} swears it was {}.", where, on, who); break;
        }
        return a;
    }
    std::string s = e.text;
    while (!s.empty() && (s.back() == '.' || s.back() == ' ')) s.pop_back();
    a.body = s + ".";  // the dateline has the day
    return a;
}

}  // namespace

Issue makeIssue(const World& w, const Paper& paper, int number) {
    Issue is;
    is.paper = paper.key;
    is.number = number;
    is.hour = issueHour(number);
    const std::int64_t pub = is.hour;
    Rng rng = newsRng(w, hashStr(paper.key), static_cast<std::uint64_t>(number));
    const float nameChance = nameChanceFor(w, pub) * 0.5f;  // the press is more careful with names than the taverns
    is.masthead = upper(paper.name);
    static constexpr std::array<const char*, 11> words{ "No", "One", "Two", "Three", "Four", "Five", "Six", "Seven", "Eight", "Nine", "Ten" };
    const std::string price = kBroadsheetPrice >= 0 && kBroadsheetPrice <= 10 ? words[kBroadsheetPrice] : std::to_string(kBroadsheetPrice);
    is.edition = std::format("No. {}. {}. {} septims.", number, formatDate(pub), price);

    // What the press knew: the week before it came off.
    struct Item {
        std::size_t index;
        float score;
        int dist;  // from the paper's hold: 0 in it, 1 next door
    };
    std::map<std::string, int> far;
    const auto distance = [&](const std::string& place) {
        const auto [it, fresh] = far.try_emplace(place, 0);
        if (fresh) it->second = inRegion(paper, place) ? 0 : holdDistance(place, paper.holds[0]);
        return it->second;
    };
    const auto& ch = w.chronicle();
    std::vector<Item> items;
    for (std::size_t i = ch.size(); i-- > 0;) {
        const auto& e = ch[i];
        if (e.hour > pub) continue;
        if (e.hour <= pub - 7 * kHoursPerDay) break;
        const std::string place = placeOf(w, e);
        const int dist = distance(place);
        const float age = static_cast<float>(pub - e.hour) / kHoursPerDay;
        const float s = w.talkedOf(e) ? notability(e.kind) * (1.0f + tierBonus(w, e)) * std::exp(-age / 4.0f) * (dist == 0 ? 1.0f : 0.35f) : 0.0f;
        if (s > 0) items.push_back({ i, s, dist });
    }
    std::ranges::stable_sort(items, [](const Item& a, const Item& b) { return a.score > b.score; });
    std::set<std::size_t> used;
    std::set<std::string> phrasings;  // keeps one issue from telling two stories the same way
    constexpr int kHere = 0, kNextDoor = 1, kAnywhere = 99;
    auto take = [&](auto pred, std::size_t max, int reach, float maxAgeDays) {
        std::vector<std::size_t> out;
        for (const auto& it : items) {
            if (out.size() >= max) break;
            const auto& e = ch[it.index];
            if (used.contains(it.index) || it.dist > reach || !pred(e)) continue;
            if (static_cast<float>(pub - e.hour) / kHoursPerDay > maxAgeDays) continue;
            used.insert(it.index);
            out.push_back(it.index);
        }
        return out;
    };

    // What the game's own quests did since the last paper, first of all: once, while it is news (data/player_story.json "news").
    std::vector<std::pair<const StoryRule*, std::int64_t>> quests;
    for (const HistoryEntry& h : w.questNews()) {
        if (!h.dated || h.hour > pub || h.hour <= issueHour(number - 1)) continue;
        const auto rule = std::ranges::find(w.data().story.rules, h.key, &StoryRule::key);
        if (rule != w.data().story.rules.end() && (rule->newsEverywhere || inRegion(paper, rule->newsHold))) quests.push_back({ &*rule, h.hour });
    }
    std::ranges::stable_sort(quests, [](const auto& a, const auto& b) { return a.first->newsEverywhere != b.first->newsEverywhere ? a.first->newsEverywhere : a.second > b.second; });
    if (quests.size() > 3) quests.resize(3);
    for (const auto& [rule, hour] : quests) {
        Article a;
        a.kind = EventKind::History;
        a.hour = hour;
        a.hold = rule->newsHold;
        a.headline = rule->newsTitle;
        a.dateline = std::format("{}, {}", upper(holdTitle(rule->newsHold)), dayMonth(hour));
        a.body = rule->newsText;
        is.headlines.push_back(std::move(a));
    }

    // The front page: the hold's biggest news of the last four days, topped up from its neighbours, then from across Skyrim.
    const std::size_t room = 3 - is.headlines.size();
    auto front = take([](const ChronicleEntry& e) { return isHeadlineKind(e.kind) && !(e.kind == EventKind::Death && e.people.empty()); }, room, kHere, 4);
    for (const int reach : { kNextDoor, kAnywhere })
        if (front.size() < room) {
            auto more = take([](const ChronicleEntry& e) { return isHeadlineKind(e.kind); }, room - front.size(), reach, 4);
            front.insert(front.end(), more.begin(), more.end());
        }
    for (std::size_t i : front) {
        Article a = makeArticle(rng, w, ch[i], paper, pub, nameChance, true, phrasings);
        if (std::ranges::find(is.headlines, a.headline, &Article::headline) == is.headlines.end()) is.headlines.push_back(std::move(a));  // the same fight two days running: once
    }
    if (is.headlines.empty()) {
        Article quiet;
        quiet.kind = EventKind::History;
        quiet.hour = pub;
        quiet.hold = paper.holds[0];
        quiet.headline = std::format("All quiet on the roads of {}", holdTitle(paper.holds[0]));
        quiet.dateline = std::format("{}, {}", upper(paper.town), dayMonth(pub));
        quiet.body = "The guard report nothing worse than a stolen sweetroll and a goat loose on the road. Readers are reminded that quiet never lasts in Skyrim.";
        is.headlines.push_back(std::move(quiet));
    }

    // The stranger on the roads: the player's doings, wherever they were.
    for (std::size_t i : take([&](const ChronicleEntry& e) {
             // Of his own doings only what reads as news: one he left alive, and honest work done.
             return e.player && isDeedKind(e.kind) &&
                    (e.kind != EventKind::PlayerDeed || workDone(w, e) || (!e.people.empty() && (e.text.find("walk right") != std::string::npos || e.text.find("survived you") != std::string::npos)));
         }, 2, kAnywhere, 7))
        is.deeds.push_back(makeArticle(rng, w, ch[i], paper, pub, nameChance, rng.chance(0.5f), phrasings));

    // Seen and reported: who did what in the hold, or else next door, by name; those the player has met first (the paper can show their faces).
    {
        struct Seen {
            std::size_t index;
            PersonId who;
            float score;
        };
        std::vector<Seen> seen;
        for (std::size_t i = ch.size(); i-- > 0;) {
            const auto& e = ch[i];
            if (e.hour > pub) continue;
            if (e.hour <= pub - 6 * kHoursPerDay) break;
            if (e.player || used.contains(i) || !isSightingKind(e)) continue;
            const int dist = distance(placeOf(w, e));
            if (dist > kNextDoor) continue;
            const bool sworn = e.kind == EventKind::Robbery && e.people.empty();
            const Person* p = sworn ? swornTo(w, e, placeOf(w, e)) : e.people.empty() ? nullptr : w.person(e.people[0]);
            if (!p || !p->alive || !p->civilized() || (!sworn && e.text.find(p->first) == std::string::npos)) continue;
            seen.push_back({ i, p->id, notability(e.kind) * (1.0f + tierBonus(w, e)) + (p->metPlayer ? 1.0f : 0.0f) + (p->nemesis ? 1.0f : 0.0f) - (dist ? 10.0f : 0.0f) });
        }
        std::ranges::stable_sort(seen, [](const Seen& a, const Seen& b) { return a.score > b.score; });
        std::set<PersonId> shown;
        std::set<EventKind> kindsTold;  // three different things, not three rescues
        for (const auto& s : seen) {
            if (is.seen.size() >= 3) break;
            const Person& p = *w.person(s.who);
            if (kindsTold.contains(ch[s.index].kind) || !shown.insert(p.id).second) continue;
            kindsTold.insert(ch[s.index].kind);
            used.insert(s.index);
            is.seen.push_back(sighting(rng, w, ch[s.index], p));
        }
        // Between Helgen and Alduin's end, now and then somebody sees him go over.
        auto told = [&](const char* key) { return std::ranges::any_of(w.canonHistory(), [&](const HistoryEntry& h) { return h.key == key && h.hour <= pub; }); };
        const std::uint64_t sky = hashStr(std::format("sky:{}:{}", paper.key, number)) >> 8;
        if (told("helgen") && !told("alduin") && paper.holds[0] != "Solstheim" && sky % 3 == 0) {
            static constexpr std::array<const char*, 4> kSky{
                "A black dragon was seen flying over {} at dusk. It did not come down.",
                "Farmers in {} say a black dragon passed over their fields, high up and in no hurry. They have slept in the cellar since.",
                "The night watch in {} heard wings, and then saw something black go across the moons. Nobody shot at it.",
                "Two carters swear a black dragon circled an old burial mound in {} and spoke to it. They did not stay to hear an answer."
            };
            Article a;
            a.kind = EventKind::History;
            a.hour = pub - 24;
            a.hold = paper.holds[0];
            const std::string where = holdTitle(a.hold);
            a.headline = "A black dragon";
            a.dateline = std::format("{}, {}", upper(holdTitle(a.hold)), dayMonth(a.hour));
            a.body = std::vformat(kSky[sky / 3 % kSky.size()], std::make_format_args(where));
            is.seen.push_back(std::move(a));
        }
    }

    // From the fronts: running wars, the region's first, then truces and peace of the week.
    std::vector<const War*> wars;
    for (const auto& war : w.wars())
        if (war.running() && war.started <= pub) wars.push_back(&war);
    std::ranges::stable_sort(wars, [&](const War* a, const War* b) { return inRegion(paper, a->hold) > inRegion(paper, b->hold); });
    for (const War* war : wars) {
        if (is.war.size() >= 3) break;
        const std::string A = w.outfit(war->attacker) ? w.outfit(war->attacker)->name : "?";
        const std::string D = w.outfit(war->defender) ? w.outfit(war->defender)->name : "?";
        Article a;
        a.kind = EventKind::WarDeclared;
        a.hour = war->started;
        a.hold = war->hold;
        a.headline = std::format("{} against {}", cap(A), D);
        a.dateline = std::format("{}, {}", upper(holdTitle(war->hold)), dayMonth(pub));
        const auto days = (pub - war->started) / kHoursPerDay;
        a.body = std::format("The war over {} {}. {} been fought; {} have buried {} and {} {}.", holdTitle(war->hold),
                             days < 1 ? std::string("broke out today") : days == 1 ? std::string("is a day old") : std::format("is {} days old", days),
                             war->battles == 0 ? std::string("No battles have") : war->battles == 1 ? std::string("One battle has") : std::format("{} battles have", war->battles), A,
                             war->deadAttacker, D, war->deadDefender);
        a.body += war->heat > 60 ? " Neither side shows any sign of tiring." : war->heat < 25 ? " Both sides are said to be weary of it." : "";
        is.war.push_back(std::move(a));
    }
    for (std::size_t i : take([](const ChronicleEntry& e) { return e.kind == EventKind::Truce || e.kind == EventKind::Peace; }, 3 - std::min<std::size_t>(3, is.war.size()), kAnywhere, 7))
        is.war.push_back(makeArticle(rng, w, ch[i], paper, pub, nameChance, false, phrasings));

    // Overheard in the taverns.
    const auto idle = [](const ChronicleEntry& e) { return !e.player && isGossipKind(e.kind); };
    auto talk = take(idle, 3, kHere, 6);
    for (std::size_t i : take(idle, 3 - talk.size(), kNextDoor, 6)) talk.push_back(i);  // a quiet hold talks of its neighbours
    for (std::size_t i : talk) {
        Teller t{ w, rng, pub, nameChance };
        t.used = &phrasings;
        const auto& e = ch[i];
        auto clause = t.clause(e);
        if (!clause) continue;
        Article a;
        a.kind = e.kind;
        a.hour = e.hour;
        a.hold = placeOf(w, e);
        a.body = gossip(rng, *clause, t.source(a.hold));
        is.gossip.push_back(std::move(a));
    }

    // Wanted: the player's nemeses (posted by the Jarls for "threats against travellers"), then outlaw chiefs of the region.
    std::vector<const Person*> nemeses;
    for (const auto& [id, p] : w.people())
        if (p.nemesis && p.active() && inSkyrim(w, p)) nemeses.push_back(&p);
    std::ranges::sort(nemeses, [](const Person* a, const Person* b) {
        if (a->hate != b->hate) return a->hate > b->hate;
        if (a->grudge != b->grudge) return a->grudge > b->grudge;
        return a->id < b->id;
    });
    auto crimesOf = [&](const Person& p) {
        int robberies = 0, killings = 0, brawls = 0;
        for (const auto& e : ch) {
            if (e.people.empty() || e.people[0] != p.id || e.hour > pub) continue;
            robberies += e.kind == EventKind::Robbery;
            killings += e.kind == EventKind::Duel;
            brawls += e.kind == EventKind::Feud || e.kind == EventKind::Drunk;
        }
        std::vector<std::string> c;
        if (robberies) c.push_back(robberies == 1 ? "robbery on the roads" : std::format("{} robberies on the roads", robberies));
        if (killings) c.push_back(killings == 1 ? "a killing over cards" : std::format("{} killings", killings));
        if (brawls) c.push_back("brawling and assault");
        return c;
    };
    auto join = [](const std::vector<std::string>& v) {
        std::string s;
        for (std::size_t i = 0; i < v.size(); ++i) s += (i == 0 ? "" : i + 1 == v.size() ? " and " : ", ") + v[i];
        return s;
    };
    auto seenAt = [&](const Person& p) {
        if (!p.lastSeenHold.empty()) return p.lastSeenHold;
        if (const Outfit* o = w.outfit(p.outfit); o && !o->holds.empty()) return o->holds[0];
        return p.homeHold;
    };
    for (const Person* p : nemeses) {
        if (is.wanted.size() >= 3) break;
        WantedNotice n;
        n.person = p->id;
        n.nemesis = true;
        n.name = p->displayName();
        n.outfit = w.outfit(p->outfit) ? w.outfit(p->outfit)->name : "";
        auto c = crimesOf(*p);
        c.insert(c.begin(), "threats against travellers on the roads");
        n.deeds = join(c);
        const std::string hold = seenAt(*p);
        n.lastSeen = hold.empty() ? "unknown" : holdTitle(hold);
        n.postedBy = std::format("the Jarl of {}", hold.empty() ? holdTitle(paper.holds[0]) : holdTitle(hold));
        n.reward = 100 + 150 * static_cast<int>(p->hate) + 50 * p->encounters + static_cast<int>(p->grudge / 10.0f) * 10;
        is.wanted.push_back(std::move(n));
    }
    std::vector<const Outfit*> outlaws;
    for (const auto& o : w.outfits()) {
        if (!o.present() || (o.kind != OutfitKind::Gang && o.kind != OutfitKind::Cult && o.kind != OutfitKind::Clan)) continue;
        if (std::ranges::none_of(o.holds, [&](const std::string& h) { return inRegion(paper, h); })) continue;
        outlaws.push_back(&o);
    }
    std::ranges::stable_sort(outlaws, [](const Outfit* a, const Outfit* b) { return a->men + a->playerHeat > b->men + b->playerHeat; });
    for (const Outfit* o : outlaws) {
        if (is.wanted.size() >= 4) break;
        const Person* l = w.person(o->leader);
        if (!l || !l->active() || w.untouchable(*l) || l->nemesis) continue;
        WantedNotice n;
        n.person = l->id;
        n.name = l->displayName();
        n.outfit = o->name;
        auto c = crimesOf(*l);
        c.insert(c.begin(), std::format("leading {}", o->name));
        n.deeds = join(c);
        const std::string hold = seenAt(*l);
        n.lastSeen = hold.empty() ? "unknown" : holdTitle(hold);
        n.postedBy = std::format("the Jarl of {}", hold.empty() ? holdTitle(paper.holds[0]) : holdTitle(hold));
        n.reward = std::min(2000, 300 + o->men * 10 + static_cast<int>(o->playerHeat) * 5);
        is.wanted.push_back(std::move(n));
    }

    // Notices of the dead: everyone the last days took whose body was found. Rites at the hold's Hall of the Dead (noticeOf):
    // the first paper after a death always comes before them; the next may tell that they were held.
    std::set<PersonId> buried;
    for (std::size_t i = ch.size(); i-- > 0;) {
        const auto& e = ch[i];
        if (e.hour > pub) continue;
        if (e.hour <= pub - 5 * kHoursPerDay) break;
        if ((e.kind != EventKind::Death && e.kind != EventKind::Killed) || e.people.empty()) continue;
        const Person* p = w.person(e.people[0]);
        if (!p || p->alive || !p->civilized() || buried.contains(p->id)) continue;
        if (!w.bodyFound(p->id)) continue;  // missing: no rites without a body (world_witness.cpp)
        const FuneralNotice f = noticeOf(w, e, *p);
        const bool pyre = f.hallTown == kSkyforgeTown;
        // In the paper of the hold he fell in, and of the one that buries him (the Pale's dead lie in Windhelm).
        if (f.hallTown != paper.town && !inRegion(paper, pyre ? std::string(kSkyforge.hold) : !e.hold.empty() ? e.hold : !p->homeHold.empty() ? p->homeHold : p->lastSeenHold)) continue;
        buried.insert(p->id);
        is.funerals.push_back(f);
    }
    // The player's own dead first (those are the funerals that matter to him), then rites still to come, those he had met
    // (the paper can show their faces), the killed, and the best attended.
    const auto toCome = [&](const FuneralNotice& f) { return !f.hall.empty() && f.hour + (kFuneralToHour - kFuneralFromHour) > pub; };
    const auto met = [&](const FuneralNotice& f) { return w.person(f.dead)->metPlayer; };
    std::ranges::stable_sort(is.funerals, [&](const FuneralNotice& a, const FuneralNotice& b) {
        if (a.killedByPlayer != b.killedByPlayer) return a.killedByPlayer;
        if (toCome(a) != toCome(b)) return toCome(a);
        if (met(a) != met(b)) return met(a);
        if (a.killed != b.killed) return a.killed;
        return a.mourners.size() > b.mourners.size();
    });
    if (is.funerals.size() > 5) is.funerals.resize(5);
    return is;
}

const Issue* findIssue(const World& w, const std::string& paper, int number) {
    for (const auto& i : w.news().issues)
        if (i.paper == paper && i.number == number) return &i;
    return nullptr;
}

void learnFromIssue(World& w, const Issue& issue) {
    std::vector<PersonId> people, wanted;
    for (const auto* list : { &issue.headlines, &issue.war, &issue.gossip })
        for (const auto& a : *list) people.insert(people.end(), a.people.begin(), a.people.end());
    for (const auto& n : issue.wanted) wanted.push_back(n.person);
    std::string name = issue.paper;
    for (const auto& p : papers())
        if (issue.paper == p.key) name = p.name;
    static constexpr Fact kPosted[]{ Fact::Look, Fact::Haunt };  // a Wanted notice: his description, where he was last seen
    static constexpr Fact kStory[]{ Fact::Temper, Fact::Style, Fact::Heirloom };
    w.heardOf(wanted, kPosted, 2, "a Wanted notice in " + name, "From a Wanted notice in " + name);
    std::vector<PersonId> seen;
    for (const auto& a : issue.seen) seen.insert(seen.end(), a.people.begin(), a.people.end());
    w.heardOf(seen, kPosted, 1, "a report in " + name, "From a report in " + name);
    w.heardOf(people, kStory, 1, "the pages of " + name, "From " + name);
    for (PersonId id : people)  // the outfits in its pages are known now (world_discovery.cpp)
        if (const Person* p = w.person(id)) w.discoverOutfit(p->outfit, "you read of them in " + name);
}

const Issue& currentIssue(World& w, const std::string& hold) {
    const Paper& paper = paperFor(hold);
    const int number = issueNumber(w.now());
    if (const Issue* i = findIssue(w, paper.key, number)) return *i;
    auto& issues = w.news().issues;
    int last = 0;
    for (const auto& i : issues)
        if (i.paper == paper.key) last = std::max(last, i.number);
    for (int n = last > 0 ? std::max(last + 1, number - kIssuesKept + 1) : number; n <= number; ++n) {
        issues.push_back(makeIssue(w, paper, n));
        if (n == number) {  // nobody answers a back number
            Issue is = std::move(issues.back());
            w.postNotices(is);
            issues.back() = std::move(is);
        }
    }
    std::map<std::string, int> kept;
    for (auto it = issues.rbegin(); it != issues.rend(); ++it) ++kept[it->paper];
    for (auto it = issues.begin(); it != issues.end();) {
        if (kept[it->paper] > kIssuesKept) {
            --kept[it->paper];
            it = issues.erase(it);
        } else {
            ++it;
        }
    }
    return issues.back();
}

bool printDuePaper(World& w) {
    const int number = issueNumber(w.now());
    for (const Paper& p : papers())
        if (!findIssue(w, p.key, number)) return currentIssue(w, p.holds[0]), true;
    return false;
}

namespace {
const Paper* paperByKey(const std::string& key) {
    for (const auto& p : papers())
        if (key == p.key) return &p;
    return nullptr;
}

// The words of one wanted notice and one notice of the dead: the book and the page print the same.
std::string wantedLine(const WantedNotice& n, const World& w) {
    return std::format("For {}. Last seen in {}. {} septims for word that brings {} to justice, by order of {}.", n.deeds, n.lastSeen, n.reward,
                       w.person(n.person) && w.person(n.person)->female ? "her" : "him", n.postedBy);
}

std::string funeralLine(const FuneralNotice& f, const Issue& is, const World& w) {
    const Person* p = w.person(f.dead);
    std::string mourned;
    for (std::size_t i = 0; i < f.mourners.size() && i < 3; ++i) {
        const Person* m = w.person(f.mourners[i]);
        if (!m || !p) continue;
        const BondKind k = [&] {
            for (const auto& bd : p->bonds)
                if (bd.other == m->id) return bd.kind;
            return BondKind::Friend;
        }();
        mourned += std::format("{}{} {} {}", mourned.empty() ? "" : ", ", p->female ? "her" : "his", bondWord(k, m->female), m->displayName());
    }
    if (f.hallTown == kSkyforgeTown)
        return std::format("{}, of {}{}. To be burned on {} on {}, at nightfall, as the Companions have burned their dead since Ysgramor.{}", f.name, f.outfit,
                           p ? std::format(", {} winters", p->age(dateOf(p->deathHour >= 0 ? p->deathHour : is.hour).year)) : "", f.hall, dayLong(f.hour),
                           mourned.empty() ? " Any who would see them off are welcome." : " Mourned by " + mourned + ".");
    const std::string who = std::format("{}{}{}", f.name, f.outfit.empty() ? "" : ", of " + f.outfit,
                                        p ? std::format(", {} winters", p->age(dateOf(p->deathHour >= 0 ? p->deathHour : is.hour).year)) : "");
    const std::string end = f.died ? std::format(" {} on the {}.", f.killed ? "Killed" : "Died", dayMonth(f.died)) : std::string{};
    const std::string by = mourned.empty() ? std::string{} : " Mourned by " + mourned + ".";
    if (f.hall.empty()) return std::format("{}.{}{}", who, end, by);  // Solstheim has no hall
    if (f.hour + (kFuneralToHour - kFuneralFromHour) <= is.hour) return std::format("{}.{} Laid to rest at {} on {}.{}", who, end, f.hall, dayLong(f.hour), by);
    return std::format("{}.{} Rites at {} on {}, from midday until dusk.{}", who, end, f.hall, dayLong(f.hour), by.empty() ? " Any who knew the departed are welcome." : by);
}

std::string imprintLine(const Paper* paper) {
    return paper ? std::format("Printed in {} and carried by the couriers to every inn of {}.", paper->town, paper->holds.size() > 1 ? "the region" : holdTitle(paper->holds[0]))
                 : "Carried by the couriers.";
}
}  // namespace

BookText renderIssue(const Issue& is, const World& w) {
    const Paper* paper = paperByKey(is.paper);
    BookText b;
    b.title(is.masthead);
    if (paper) b.center(paper->motto);
    b.fine(is.edition);
    b.rule();
    for (const auto& a : is.headlines) {
        b.heading(upper(a.headline));
        b.fine(a.dateline + ".");
        b.para(a.body);
        if (!a.quote.empty()) b.quote(a.quote);
    }
    if (!is.deeds.empty()) {
        b.rule().heading("THE STRANGER ON THE ROADS");
        for (const auto& a : is.deeds) {
            b.fine(a.dateline + ".");
            b.para(a.body);
            if (!a.quote.empty()) b.quote(a.quote);
        }
    }
    if (!is.seen.empty()) {
        b.rule().heading("SEEN AND REPORTED");
        for (const auto& a : is.seen) b.para(a.body);
    }
    if (!is.war.empty()) {
        b.rule().heading("FROM THE FRONTS");
        for (const auto& a : is.war) {
            b.fine(upper(a.headline) + ". " + a.dateline + ".");
            b.para(a.body);
        }
    }
    if (!is.gossip.empty()) {
        b.rule().heading("OVERHEARD IN THE TAVERNS");
        for (const auto& a : is.gossip) b.para(a.body);
    }
    if (!is.wanted.empty()) {
        b.pageBreak().heading("WANTED");
        for (const auto& n : is.wanted) {
            b.center(upper(n.name));
            if (!n.outfit.empty()) b.center(n.outfit);
            b.para(wantedLine(n, w));
        }
    }
    if (!is.funerals.empty()) {
        b.rule().heading("NOTICES OF THE DEAD");
        for (const auto& f : is.funerals) b.para(funeralLine(f, is, w));
    }
    if (!is.notices.empty()) {
        b.rule().heading("WORK OFFERED");
        for (const auto& n : is.notices) {
            b.center(upper(n.heading));
            b.para(n.body);
            b.fine(std::format("{} septims. {}.", n.reward, n.discreet ? "Terms in person" : std::format("The work is {}", difficultyWord(n.difficulty))));
        }
    }
    b.rule().fine(imprintLine(paper));
    return b;
}

namespace {
// The work offered, each with where it stands now: open, taken by the player, done, or gone.
nlohmann::json noticesJson(const Issue& is, const World& w) {
    auto out = nlohmann::json::array();
    for (const auto& n : is.notices)
        out.push_back({ { "job", n.job }, { "heading", n.heading }, { "body", n.body }, { "reward", n.reward }, { "difficulty", difficultyWord(n.difficulty) },
                        { "beast", n.creature }, { "beastName", n.creatureName }, { "discreet", n.discreet }, { "state", w.postedState(n.job) } });
    return out;
}
}  // namespace

std::string issueJson(const Issue& is, const World& w) {
    using nlohmann::json;
    const Paper* paper = paperByKey(is.paper);
    // A story that names someone can carry his face: the first of its people whose name is in it.
    auto story = [&](const Article& a) {
        json j{ { "headline", a.headline }, { "dateline", a.dateline }, { "body", a.body }, { "quote", a.quote } };
        for (PersonId id : a.people)
            if (const Person* p = w.person(id); p && p->civilized() && (a.headline + " " + a.body).find(p->displayName()) != std::string::npos) {
                j["person"] = id;
                j["scaly"] = p->race == Race::Argonian;
                break;
            }
        return j;
    };
    auto stories = [&](const std::vector<Article>& v) {
        json a = json::array();
        for (const auto& x : v) a.push_back(story(x));
        return a;
    };
    // The page has each face drawn from his portrait (docs/DESIGN.md "Faces in the papers"); scales need a hand of their own.
    auto scaly = [&](PersonId id) { const Person* p = w.person(id); return p && p->race == Race::Argonian; };
    json wanted = json::array();
    for (const auto& n : is.wanted)
        wanted.push_back({ { "person", n.person }, { "name", n.name }, { "outfit", n.outfit }, { "reward", n.reward }, { "nemesis", n.nemesis }, { "scaly", scaly(n.person) }, { "text", wantedLine(n, w) } });
    json dead = json::array();
    for (const auto& f : is.funerals) dead.push_back({ { "person", f.dead }, { "name", f.name }, { "byPlayer", f.killedByPlayer }, { "scaly", scaly(f.dead) }, { "text", funeralLine(f, is, w) },
                                                         { "rites", !f.hall.empty() && f.hour + (kFuneralToHour - kFuneralFromHour) > is.hour
                                                                        ? std::format("Funeral on {}, {}", weekdayName(dateOf(f.hour).weekday), f.hallTown == kSkyforgeTown ? "at nightfall" : "midday to dusk")
                                                                        : std::string{} } });
    const json j{ { "paper", is.paper },
                  { "name", paper ? paper->name : is.masthead },
                  { "number", is.number },
                  { "masthead", is.masthead },
                  { "motto", paper ? paper->motto : "" },
                  { "edition", is.edition },
                  { "date", formatDate(is.hour) },  // the edition's parts, for the dateline bar
                  { "price", kBroadsheetPrice },
                  { "town", paper ? paper->town : "" },
                  { "headlines", stories(is.headlines) },
                  { "deeds", stories(is.deeds) },
                  { "seen", stories(is.seen) },
                  { "war", stories(is.war) },
                  { "gossip", stories(is.gossip) },
                  { "wanted", wanted },
                  { "funerals", dead },
                  { "notices", noticesJson(is, w) },
                  { "imprint", imprintLine(paper) } };
    return j.dump(-1, ' ', false, json::error_handler_t::replace);
}

// ---- funerals ---------------------------------------------------------------------------------------

std::optional<FuneralNotice> skyforgeRites(const World& w) {
    const std::int64_t now = w.now();
    const auto& ch = w.chronicle();
    for (std::size_t i = ch.size(); i-- > 0;) {
        const auto& e = ch[i];
        if (e.hour <= now - 7 * kHoursPerDay) break;
        if ((e.kind != EventKind::Death && e.kind != EventKind::Killed) || e.people.empty()) continue;
        const Person* p = w.person(e.people[0]);
        if (!p || p->alive || !burnsAtSkyforge(w, *p) || !w.bodyFound(p->id)) continue;
        FuneralNotice f = noticeOf(w, e, *p);
        if (now >= f.hour && now < f.hour + (kFuneralToHour - kFuneralFromHour)) return f;
    }
    return std::nullopt;
}

std::optional<PyreView> World::pyreTonight() const {
    const auto f = skyforgeRites(*this);
    if (!f) return std::nullopt;
    const Person* p = person(f->dead);
    if (!p) return std::nullopt;
    PyreView v{ .dead = p->id, .name = f->name, .gameBase = p->gameBase, .race = p->race, .female = p->female, .byPlayer = f->killedByPlayer };
    if (const Outfit* o = outfit(p->outfit)) v.outfitKey = o->key;
    for (PersonId id : f->mourners)
        if (const Person* m = person(id); m && m->active() && m->gameRef) v.mourners.push_back(m->gameRef);
    return v;
}

std::optional<FuneralGathering> attendFuneral(World& w, const std::string& hallTown) {
    NewsDesk& desk = w.news();
    const std::int64_t now = w.now();
    const FuneralNotice* found = nullptr;
    for (const auto& is : desk.issues)
        for (const auto& f : is.funerals) {
            if (f.hallTown != hallTown || now < f.hour || now >= f.hour + (kFuneralToHour - kFuneralFromHour)) continue;
            if (std::ranges::find(desk.funeralsHeld, f.dead) != desk.funeralsHeld.end()) continue;
            found = &f;
        }
    const auto pyre = !found && hallTown == kSkyforgeTown ? skyforgeRites(w) : std::nullopt;  // no paper need say so: the smoke is seen all over Whiterun
    if (pyre && std::ranges::find(desk.funeralsHeld, pyre->dead) == desk.funeralsHeld.end()) found = &*pyre;
    if (!found) return std::nullopt;
    FuneralGathering g;
    g.notice = *found;  // copy: logging below may not touch issues, but be safe
    desk.funeralsHeld.push_back(g.notice.dead);
    if (desk.funeralsHeld.size() > 64) desk.funeralsHeld.erase(desk.funeralsHeld.begin());
    std::string hold = hallTown == kSkyforgeTown ? kSkyforge.hold : "";
    for (const auto& h : kHalls)
        if (hallTown == h.town) { hold = h.hold; break; }
    for (PersonId id : g.notice.mourners) {
        const Person* m = w.person(id);
        if (!m || !m->active() || !inSkyrim(w, *m)) continue;
        g.mourners.push_back(id);
        if (m->nemesis && m->hate >= Hate::Vengeful) {
            const Person* cur = w.person(g.nemesis);
            if (!cur || m->hate > cur->hate) g.nemesis = id;
        }
    }
    // Paying respects eases a grudge, unless it has gone too deep to be reached at a graveside.
    for (PersonId id : g.mourners) {
        const Person* m = w.person(id);
        if (id == g.nemesis || !m || m->grudge <= 0) continue;
        OffenseContext ctx;
        ctx.hold = hold;
        w.recordOffense(id, Offense::Defused, ctx);
        g.softened.push_back(id);
    }
    std::vector<PersonId> who{ g.notice.mourners.empty() ? kNoPerson : g.notice.mourners[0], g.notice.dead };
    if (who[0] == kNoPerson) who.erase(who.begin());
    w.log(EventKind::Funeral, std::format("You stood among the mourners at {}'s rites in {}.", g.notice.name, g.notice.hall), who, kNoOutfit, kNoOutfit, hold, true);
    return g;
}

// ---- saving -------------------------------------------------------------------------------------------

namespace {
using nlohmann::json;
json articleJson(const Article& a) {
    return { { "k", static_cast<int>(a.kind) }, { "hl", a.headline }, { "dl", a.dateline }, { "b", a.body }, { "q", a.quote },
             { "h", a.hour }, { "hold", a.hold }, { "pl", a.aboutPlayer }, { "np", a.namesPlayer }, { "pp", a.people } };
}
Article articleFrom(const json& j) {
    Article a;
    a.kind = static_cast<EventKind>(j.value("k", 0));
    a.headline = j.value("hl", "");
    a.dateline = j.value("dl", "");
    a.body = j.value("b", "");
    a.quote = j.value("q", "");
    a.hour = j.value("h", std::int64_t{ 0 });
    a.hold = j.value("hold", "");
    a.aboutPlayer = j.value("pl", false);
    a.namesPlayer = j.value("np", false);
    a.people = j.value("pp", std::vector<PersonId>{});
    return a;
}
json articlesJson(const std::vector<Article>& v) {
    json a = json::array();
    for (const auto& x : v) a.push_back(articleJson(x));
    return a;
}
std::vector<Article> articlesFrom(const json& j, const char* key) {
    std::vector<Article> v;
    for (const auto& x : j.value(key, json::array())) v.push_back(articleFrom(x));
    return v;
}
}  // namespace

json newsToJson(const NewsDesk& d) {
    json issues = json::array();
    for (const auto& is : d.issues) {
        json wanted = json::array();
        for (const auto& n : is.wanted)
            wanted.push_back({ { "p", n.person }, { "n", n.name }, { "o", n.outfit }, { "d", n.deeds }, { "s", n.lastSeen }, { "by", n.postedBy },
                               { "r", n.reward }, { "nem", n.nemesis } });
        json funerals = json::array();
        for (const auto& f : is.funerals)
            funerals.push_back({ { "p", f.dead }, { "n", f.name }, { "o", f.outfit }, { "hall", f.hall }, { "town", f.hallTown }, { "h", f.hour },
                                 { "m", f.mourners }, { "pk", f.killedByPlayer }, { "k", f.killed }, { "d", f.died } });
        issues.push_back({ { "paper", is.paper }, { "no", is.number }, { "h", is.hour }, { "mast", is.masthead }, { "ed", is.edition },
                           { "head", articlesJson(is.headlines) }, { "deeds", articlesJson(is.deeds) }, { "seen", articlesJson(is.seen) }, { "war", articlesJson(is.war) },
                           { "gossip", articlesJson(is.gossip) }, { "wanted", wanted }, { "funerals", funerals } });
        for (const auto& n : is.notices)
            issues.back()["work"].push_back({ { "j", n.job }, { "t", n.type }, { "hl", n.heading }, { "b", n.body }, { "r", n.reward }, { "d", n.difficulty }, { "c", n.creature }, { "cn", n.creatureName }, { "q", n.discreet } });
    }
    return { { "issues", issues }, { "bought", d.bought }, { "held", d.funeralsHeld }, { "recent", d.toldRecently }, { "told", d.told } };
}

void newsFromJson(const json& j, NewsDesk& d) {
    d.bought = j.value("bought", std::vector<std::string>{});
    d.funeralsHeld = j.value("held", std::vector<PersonId>{});
    d.toldRecently = j.value("recent", std::vector<std::uint64_t>{});
    d.told = j.value("told", 0u);
    d.issues.clear();
    for (const auto& ij : j.value("issues", json::array())) {
        Issue is;
        is.paper = ij.value("paper", "");
        is.number = ij.value("no", 0);
        is.hour = ij.value("h", std::int64_t{ 0 });
        is.masthead = ij.value("mast", "");
        if (const Paper* p = paperByKey(is.paper)) is.masthead = upper(p->name);  // printed before every hold had a paper of its own
        is.edition = ij.value("ed", "");
        is.headlines = articlesFrom(ij, "head");
        is.deeds = articlesFrom(ij, "deeds");
        is.seen = articlesFrom(ij, "seen");
        is.war = articlesFrom(ij, "war");
        is.gossip = articlesFrom(ij, "gossip");
        for (const auto& n : ij.value("wanted", json::array()))
            is.wanted.push_back({ n.value("p", kNoPerson), n.value("n", ""), n.value("o", ""), n.value("d", ""), n.value("s", ""), n.value("by", ""),
                                  n.value("r", 0), n.value("nem", false) });
        for (const auto& f : ij.value("funerals", json::array()))
            is.funerals.push_back({ f.value("p", kNoPerson), f.value("n", ""), f.value("o", ""), f.value("hall", ""), f.value("town", ""),
                                    f.value("h", std::int64_t{ 0 }), f.value("m", std::vector<PersonId>{}), f.value("pk", false), f.value("k", false), f.value("d", std::int64_t{ 0 }) });
        for (const auto& n : ij.value("work", json::array()))
            is.notices.push_back({ n.value("j", JobId{ 0 }), n.value("t", ""), n.value("hl", ""), n.value("b", ""), n.value("r", 0), n.value("d", 0.0f), n.value("c", ""), n.value("cn", ""), n.value("q", false) });
        d.issues.push_back(std::move(is));
    }
}

}  // namespace gb
