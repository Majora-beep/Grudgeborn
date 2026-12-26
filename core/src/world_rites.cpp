// Funerals in the Halls of the Dead (docs/DESIGN.md "Funerals in the Halls of the Dead"): which rites are under way where the
// player stands, who has come, and what is said over the coffin, word for word. The plugin's rites.cpp plays it out. The notices
// themselves, and who is asked to come, are news.cpp's; the Companions' pyre is World::pyreTonight.
#include "gb/news.h"
#include "gb/world.h"

#include <algorithm>
#include <format>
#include <map>

namespace gb {

namespace {

constexpr int kMostWords = 8;       // speeches at one funeral, so that it stays under two minutes
constexpr std::size_t kMostRounds = 2;

// What the mourner was to the dead, in a word; the bond stands in the dead one's list, as what the other is to him.
std::string bondName(BondKind k, bool female) {
    switch (k) {
    case BondKind::Sibling: return female ? "sister" : "brother";
    case BondKind::Parent: return female ? "mother" : "father";
    case BondKind::Child: return female ? "daughter" : "son";
    case BondKind::Cousin: return "cousin";
    case BondKind::Spouse: return female ? "wife" : "husband";
    case BondKind::Friend: return "friend";
    case BondKind::Sworn: return female ? "shield-sister" : "shield-brother";
    default: return {};
    }
}
// Those with words of their own in data/minds.json: "rites.kin.<tie>".
std::string tieOf(BondKind k) {
    switch (k) {
    case BondKind::Sibling: return "sibling";
    case BondKind::Parent: return "parent";
    case BondKind::Child: return "child";
    case BondKind::Spouse: return "spouse";
    default: return {};
    }
}
bool isKin(BondKind k) { return k == BondKind::Cousin || !tieOf(k).empty(); }

std::uint32_t mix(std::uint32_t seed, const std::string& s) {  // FNV-1a: the same ceremony reads the same on every machine
    std::uint32_t h = 2166136261u ^ (seed * 2654435761u);
    for (const unsigned char c : s) h = (h ^ c) * 16777619u;
    return h ^ (h >> 15);
}

void fill(std::string& line, const std::string& key, const std::string& with) {
    for (auto at = line.find(key); at != std::string::npos; at = line.find(key, at + with.size())) line.replace(at, key.size(), with);
}

}  // namespace

std::vector<RiteView> World::ritesAt(const std::string& hallTown) const {
    std::vector<RiteView> out;
    if (!settings_.street.funerals || hallTown.empty() || hallTown == kSkyforgeTown) return out;
    for (const PersonId id : news_.funeralsHeld) {  // in the order he walked in on them
        const FuneralNotice* f = nullptr;
        for (const auto& is : news_.issues)
            for (const auto& n : is.funerals)
                if (n.dead == id && n.hallTown == hallTown && now_ >= n.hour && now_ < n.hour + (kFuneralToHour - kFuneralFromHour)) f = &n;
        const Person* p = f ? person(id) : nullptr;
        if (!p || p->alive || std::ranges::any_of(out, [&](const RiteView& v) { return v.dead == id; })) continue;
        RiteView v{ .dead = id, .name = f->name, .first = p->first.empty() ? f->name : p->first, .female = p->female, .byPlayer = f->killedByPlayer };
        if (const Outfit* o = outfit(p->outfit)) v.outfitKey = o->key;
        for (const PersonId who : f->mourners) {
            const Person* m = person(who);
            if (!m || !m->active() || !m->gameRef) continue;
            if (m->hate >= Hate::Murderous) continue;  // he hasn't come to talk
            RiteMourner r{ .who = who, .ref = m->gameRef, .hate = static_cast<int>(m->hate) };
            for (const auto& b : p->bonds)
                if (b.other == who && b.kind != BondKind::Rival && (r.bond.empty() || (!r.kin && isKin(b.kind)))) {
                    r.bond = bondName(b.kind, m->female);
                    r.tie = tieOf(b.kind);
                    r.kin = isKin(b.kind);
                }
            v.mourners.push_back(std::move(r));
        }
        out.push_back(std::move(v));
    }
    return out;
}

std::vector<RiteStep> World::riteSteps(const RiteView& v, const std::vector<PersonId>& there, bool priest) const {
    std::vector<RiteStep> out;
    std::vector<const RiteMourner*> men;
    for (const auto& m : v.mourners)
        if (std::ranges::find(there, m.who) != there.end()) men.push_back(&m);
    if (men.empty() && !priest) return out;

    // A line of the pool, each once: where a ceremony starts in it hangs on who is buried, and it goes on from there.
    std::map<std::string, std::uint32_t> used;
    const auto line = [&](const std::string& key) {
        const auto it = data_.minds.lines.find(key);
        if (it == data_.minds.lines.end()) return std::string{};
        const auto n = static_cast<std::uint32_t>(it->second.size());
        auto& turn = used[key];
        if (turn >= n) return std::string{};
        std::string s = it->second[(mix(v.dead, key) % n + turn++) % n];
        const bool full = key.starts_with("rites.open") || key == "rites.alone";  // named in full once, then as those who knew him did
        fill(s, "{who}", full ? v.name : v.first);
        fill(s, "{name}", v.name);
        fill(s, "{first}", v.first);
        return s;
    };
    const auto say = [&](PersonId who, std::string text, const char* gesture, bool toPlayer = false) {
        if (text.empty()) return false;
        const float seconds = std::clamp(4.0f + 0.07f * static_cast<float>(text.size()), 6.5f, 10.0f);
        out.push_back({ .who = who, .line = std::move(text), .gesture = gesture, .toPlayer = toPlayer, .seconds = seconds });
        return true;
    };

    // The opening: the priest's, or that of whoever stands nearest to doing it without falling apart.
    if (priest) {
        say(kNoPerson, line("rites.open"), "pray");
        say(kNoPerson, men.empty() ? line("rites.alone") : line("rites.prayer"), men.empty() ? "" : "pray");
    } else {
        const auto calm = std::ranges::find_if(men, [](const RiteMourner* m) { return !m->kin; });
        say((calm == men.end() ? men.front() : *calm)->who, line("rites.open.friend"), "salute");
    }

    // Whoever put him there stands among them, and it is known: one of them says it to his face, the bitterest or the nearest.
    const RiteMourner* accuser = nullptr;
    if (v.byPlayer)
        for (const auto* m : men)
            if (!accuser || m->hate > accuser->hate || (m->hate == accuser->hate && m->kin && !accuser->kin)) accuser = m;

    // Each in turn, two rounds at most.
    const std::size_t most = std::min(men.size() * kMostRounds, std::max<std::size_t>(men.size(), kMostWords));
    for (std::size_t i = 0; i < most; ++i) {
        const auto& m = *men[i % men.size()];
        if (&m == accuser && i < men.size()) {
            say(m.who, line("rites.killer"), "point", true);
            continue;
        }
        std::string words;
        if (m.kin) {
            if (i < men.size() && !m.tie.empty()) words = line("rites.kin." + m.tie);
            if (words.empty()) words = line("rites.kin");
        } else {
            words = line("rites.words");
        }
        say(m.who, std::move(words), m.kin ? "mourn" : i % 2 ? "salute" : "pray");
    }

    // Silence, then the last words.
    out.push_back({ .who = kNoPerson, .all = true, .gesture = "mourn", .seconds = men.empty() ? 6.0f : 10.0f });
    if (priest) say(kNoPerson, line("rites.close"), "pray");
    else say(men.front()->who, line("rites.close.friend"), "salute");
    return out;
}

}  // namespace gb
