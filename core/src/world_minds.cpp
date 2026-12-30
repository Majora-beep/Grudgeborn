// World: everyone the player meets has a mind (gb/minds.h, docs/DESIGN.md "Everyone you meet has a mind").
//
// A mind is small and stands apart from the world's people: the world does not see it (no roster, no deaths, no rolls
// from its stream), so a crowd met in a market weighs nothing. One who comes to matter (a friend by talk, or someone
// who hates the player) is made a Person with the same nature, name and opinion, and lives on in the world.
#include "gb/calendar.h"
#include "gb/names.h"
#include "gb/world.h"
#include "rules.h"

#include <nlohmann/json.hpp>

#include <array>
#include <cmath>
#include <format>
#include <fstream>

namespace gb {

using nlohmann::json;

namespace {

constexpr std::size_t kMindMemories = 8, kMindsMax = 500, kSaidKept = 24;
constexpr float kMetWithin = 12.0f, kSpeaksWithin = 7.0f, kHeardWithin = 9.0f, kBackAwayWithin = 5.0f, kSeesWithin = 35.0f;
constexpr std::int64_t kNewVisit = 4, kSpeaksAgain = 8;           // game hours
constexpr float kFriend = 60, kLikes = 30, kWarm = 12;            // opinion
constexpr float kTerrified = 60, kAfraid = 35;                    // fear
constexpr double kActGap = 14, kQuietAfter = 90, kTalkedOut = 240, kUrgentGap = 20, kTitleGap = 45, kHearsayGap = 300; // real seconds
constexpr std::uint32_t kMadeWhilePlaying = 0xFF000000u;

struct SawRule {
    std::string_view key;
    float regard, fear, weight;
    std::string_view saw, heard;        // "saw you kill {who}"; "heard from Hrolf that you killed {who}"
};
constexpr std::array<SawRule, static_cast<std::size_t>(Saw::Count)> kSaw{ {
    { "met", 0, 0, 0.2f, "met you", "met you" },
    { "talked", 2, -2, 0.35f, "spoke with you", "spoke with someone" },
    { "blade", -3, 8, 0.5f, "saw you go about with a drawn blade", "went about with a drawn blade" },
    { "beast", -40, 70, 3.0f, "saw you turn into a beast", "turned into a beast" },
    { "sneak", -3, 2, 0.4f, "saw you creeping about", "were creeping about" },
    { "hurt", 1, 0, 0.45f, "saw you badly hurt", "were badly hurt" },
    { "killed_foe", 12, 6, 1.5f, "saw you cut down {who}", "cut down {who}" },
    { "killed_innocent", -45, 45, 3.0f, "saw you murder {who}", "murdered {who}" },
    { "killed_friend", -70, 35, 4.0f, "saw you kill {who}, who was close to {him}", "killed {who}" },
    { "dragon", 30, 6, 3.0f, "saw you bring down a dragon", "brought down a dragon" },
    { "struck", -12, 14, 1.0f, "saw you attack {who}", "attacked {who}" },
    { "struck_me", -35, 25, 2.0f, "was attacked by you", "attacked {who}" },
    { "stole", -14, 2, 1.0f, "saw you steal", "are a thief" },
    { "threat", -20, 35, 1.5f, "was threatened by you", "threatened {who}" },
    { "bribe", 4, 0, 0.6f, "took your bribe", "paid {who} off" },
    { "coin", 8, 0, 0.9f, "had coin from you", "gave {who} coin" },
    { "gift", 12, 0, 0.9f, "had a gift from you", "gave {who} a gift" },
    { "drink", 10, 0, 0.9f, "drank at your expense", "stood {who} a drink" },
    { "healed", 25, -5, 1.6f, "had {his} wounds healed by you", "healed {who}" },
    { "rescue", 50, -10, 3.0f, "was saved by you", "saved {who}" },
    { "alms", 6, 0, 0.8f, "saw you give to a beggar", "gave to a beggar" },
    { "looted", -6, 2, 0.5f, "saw you go through a dead man's pockets", "robbed the dead" },
    { "spared", 15, 5, 1.6f, "was beaten by you, and spared", "beat {who} and let {who} live" },
} };
const SawRule& rule(Saw s) { return kSaw[static_cast<std::size_t>(s)]; }

bool toldOf(Saw s) {  // worth telling someone else
    switch (s) {
    case Saw::Beast: case Saw::KilledFoe: case Saw::KilledInnocent: case Saw::KilledFriend: case Saw::Dragon: case Saw::Struck: case Saw::StruckMe:
    case Saw::Stole: case Saw::Threat: case Saw::Healed: case Saw::Rescue: case Saw::Alms: return true;
    default: return false;
    }
}

void replaceAll(std::string& s, std::string_view what, std::string_view with) {
    for (auto at = s.find(what); at != std::string::npos; at = s.find(what, at + with.size())) s.replace(at, what.size(), with);
}

// A mind of his own from his reference: the same man has the same one, forgotten or not.
Rng natureRng(std::uint64_t seed, std::uint32_t ref) { return Rng(seed ^ (std::uint64_t{ ref } * 0x9E3779B97F4A7C15ULL), 0x6d696e64ULL ^ (std::uint64_t{ ref } << 1)); }

// "in Whiterun", "in the Rift": town or hold, as people say it.
std::string placeWord(const std::string& p) { return p == "Pale" || p == "Rift" || p == "Reach" ? "the " + p : p; }

// What the game calls someone, in the middle of a sentence: "Bandit Marauder" -> "a bandit marauder", "Whiterun Guard" ->
// "a Whiterun guard".
std::string commonName(const std::string& role) {
    static constexpr std::string_view kProper[]{ "Whiterun", "Windhelm", "Solitude", "Riften", "Markarth", "Falkreath", "Morthal", "Dawnstar", "Winterhold", "Riverwood", "Rorikstead",
        "Ivarstead", "Dragon", "Karthwasten", "Haafingar", "Hjaalmarch", "Eastmarch", "Skaal", "Redoran", "Raven", "Imperial", "Stormcloak", "Thalmor", "Forsworn", "Falmer", "Vigilant", "Penitus",
        "Dawnguard", "Volkihar", "Nord", "Breton", "Redguard", "Orc", "Khajiit", "Argonian", "Dunmer", "Altmer", "Bosmer", "Alik'r", "Greybeard", "Companion", "Reaver" };
    std::string out;
    for (std::size_t at = 0; at < role.size();) {
        const std::size_t end = std::min(role.find(' ', at), role.size());
        std::string word = role.substr(at, end - at);
        if (!word.empty() && std::ranges::find(kProper, word) == std::end(kProper)) word[0] = static_cast<char>(std::tolower(static_cast<unsigned char>(word[0])));
        out += (out.empty() ? "" : " ") + word;
        at = end + 1;
    }
    if (out.empty()) return "someone";
    const bool vowel = std::string_view("aeiouAEIOU").find(out[0]) != std::string_view::npos;
    return (vowel ? "an " : "a ") + out;
}

float courageOf(Temper t) {
    switch (t) {
    case Temper::Coward: return 0.12f;
    case Temper::Hothead: return 0.9f;
    case Temper::Proud: return 0.8f;
    case Temper::Cold: return 0.7f;
    case Temper::Loyal: return 0.6f;
    default: return 0.42f;
    }
}

}  // namespace

std::string_view toString(Saw s) { return s < Saw::Count ? rule(s).key : std::string_view{ "?" }; }

std::string mindClause(const Mind& m, const MindMemory& x) {
    std::string s = x.from.empty() ? std::string(rule(x.what).saw)
                                   : std::format("heard from {} that you {}", x.from, rule(x.what).heard);
    replaceAll(s, "{who}", x.who.empty() ? "someone" : x.who);
    replaceAll(s, "{his}", m.female ? "her" : "his");
    replaceAll(s, "{him}", m.female ? "her" : "him");
    if (x.count > 2) s += std::format(", {} times over", x.count);
    else if (x.count == 2) s += ", twice";
    if (!x.place.empty() && x.what != Saw::Talked) s += " in " + placeWord(x.place);
    return s;
}

MindData loadMindData(const std::filesystem::path& folder) {
    MindData d;
    const auto file = folder / "minds.json";
    std::ifstream in(file, std::ios::binary);
    if (!in) return d;
    try {
        const json j = json::parse(in, nullptr, true, /*ignore_comments*/ true);
        for (const auto& [key, l] : j.at("lines").items()) d.lines[key] = l.get<std::vector<std::string>>();
        for (const auto& [key, g] : j.at("gestures").items()) d.gestures[key] = { g.at("idle").get<std::string>(), g.value("seconds", 3.0f) };
        d.villains = j.value("villains", std::vector<std::string>{});
        for (const auto& [key, v] : j.value("jobs", json::object()).items()) d.jobs[key] = v.get<std::string>();
    } catch (const std::exception& e) {
        throw std::runtime_error(file.string() + ": " + e.what());
    }
    d.loaded = true;
    return d;
}

// ---- finding and making them ---------------------------------------------------------------------------------------

Mind* World::mindFor(std::uint32_t ref) {
    const auto it = mindRefs_.find(ref);
    if (it == mindRefs_.end()) return nullptr;
    const auto m = minds_.find(it->second);
    return m == minds_.end() ? nullptr : &m->second;
}
const Mind* World::mindByRef(std::uint32_t ref) const { return const_cast<World*>(this)->mindFor(ref); }
const Mind* World::mind(MindId id) const {
    const auto it = minds_.find(id);
    return it == minds_.end() ? nullptr : &it->second;
}

// The game's own friendships and feuds (a favour done, a marriage, a rival made) are part of what a named one makes of the
// player: an old friend forgives a good deal, but not everything.
float bondOpinion(int rank) {
    static constexpr float kBond[]{ -90, -60, -40, -20, 0, 35, 60, 75, 90 };  // archnemesis .. lover
    return kBond[std::clamp(rank, -4, 4) + 4];
}

float World::mindOpinion(const Mind& m) const {
    float v = m.regard + bondOpinion(m.bond);
    if (const Person* p = person(m.person)) v += p->regard - (p->nemesis ? 100.0f : p->grudge);
    return std::clamp(v, -100.0f, 100.0f);
}

Mind& World::meetMind(const MindSeen& s) {
    if (Mind* m = mindFor(s.ref)) {
        // A reference made while playing is used again for someone else once its owner is gone. A name we gave him is his.
        const bool same = m->base == s.base || s.ref < kMadeWhilePlaying;
        if (same) {
            if (m->named) mindIsNow(m->id, s.name, s.bond.value_or(m->bond));
            return *m;
        }
        mindGone(s.ref);
    }
    Mind m;
    m.id = nextMind_++;
    m.ref = s.ref;
    m.base = s.base;
    m.role = s.name.empty() ? "Someone" : s.name;
    m.named = s.named;
    m.female = s.female;
    m.guard = s.guard;
    m.child = s.child;
    m.race = s.race;
    m.outfit = s.outfit;
    m.firstMet = m.lastSeen = m.thought = now_;
    m.ties = s.ties;
    if (m.named) m.bond = std::clamp(s.bond.value_or(0), -4, 4);
    for (const auto& f : s.factions)
        if (const auto job = data_.minds.jobs.find(f); job != data_.minds.jobs.end()) {
            m.work = job->second;
            break;
        }
    Rng r = natureRng(seed_, s.ref);
    const Outfit* o = m.outfit.empty() ? nullptr : outfitByKey(m.outfit);
    if (const Person* p = personByGameRef(s.ref)) {  // the world knows him already
        m.person = p->id;
        m.temper = p->temper;
        m.traits = p->traits;
        m.quirks = p->quirks;
        m.needs = p->needs;
        m.stress = p->stress;
        m.name = m.named ? std::string{} : p->displayName();
        m.meetings = p->metPlayer ? 1 : 0;
        const Nature n = natureOf(*p);
        m.moral = n.moral;
        m.courage = n.courage;
        // The game shows the name we gave him; what he is, his outfit says.
        if (!m.named && m.role == m.name) m.role = o ? std::string(toString(p->tier)) + " of " + o->name : p->trade.empty() ? std::string("Stranger") : p->trade;
    } else {
        m.temper = rules::rollTemper(r, o ? o->kind : OutfitKind::Family, Tier::Soldier);
        m.traits = { r.signedUnit() * 0.7f, r.signedUnit() * 0.7f, r.signedUnit() * 0.7f, r.signedUnit() * 0.7f };
        for (const auto [q, odds] : { std::pair{ QDrunk, 0.18f }, { QGambler, 0.12f }, { QBraggart, 0.12f }, { QHonest, 0.1f }, { QSuperstitious, 0.1f }, { QFamily, 0.2f } })
            if (r.chance(odds)) m.quirks |= q;
        // The game says how brave and how honest he is: his temper must not belie it.
        if (s.courage < 0.2f) m.temper = Temper::Coward;
        else if (s.courage > 0.6f && m.temper == Temper::Coward) m.temper = Temper::Loyal;
        if (s.moral < -0.5f && m.temper == Temper::Loyal) m.temper = r.chance(0.5f) ? Temper::Greedy : Temper::Cold;
        m.courage = std::clamp(0.5f * s.courage + 0.5f * courageOf(m.temper) + 0.1f * m.traits.violence, 0.0f, 1.0f);
        m.moral = s.moral + 0.15f * m.traits.warmth - 0.15f * m.traits.violence;
        if (o) m.moral = 0.5f * m.moral + 0.5f * leaningOf(o->id);
        m.moral = std::clamp(m.moral, -1.0f, 1.0f);
        m.needs = { r.unit() * 0.9f, r.unit() * 0.9f, m.traits.piety > 0.1f ? r.unit() * 0.9f : 0.0f, r.unit() * 0.9f, r.unit() * 0.6f };
        m.stress = r.unit() * 0.4f;
    }
    if (m.child) m.courage = std::min(m.courage, 0.4f);
    mindRefs_[m.ref] = m.id;
    return minds_[m.id] = std::move(m);
}

void World::mindGone(std::uint32_t ref) {
    const auto it = mindRefs_.find(ref);
    if (it == mindRefs_.end()) return;
    const MindId id = it->second;
    std::erase_if(mindNear_, [&](const MindNear& n) { return n.id == id; });
    std::erase_if(mindUrgent_, [&](const MindAct& a) { return a.ref == ref || a.other == ref; });
    mindQuiet_.erase(id);
    minds_.erase(id);
    mindRefs_.erase(it);
}

// The same man, now one of the world's people.
void World::adoptMind(Person& p) {
    Mind* m = mindFor(p.gameRef);
    if (!m) return;
    p.temper = m->temper;
    p.traits = m->traits;
    p.quirks = m->quirks;
    p.needs = m->needs;
    p.stress = m->stress;
    if (!m->name.empty()) {
        const auto n = splitName(m->name);
        p.first = n.first, p.last = n.last, p.epithet = n.epithet;
    } else {
        m->name = p.displayName();
    }
    p.regard = std::max(p.regard, std::max(0.0f, m->regard));
    p.grudge += std::max(0.0f, -m->regard) * 0.2f;
    m->regard = 0;
    m->person = p.id;
    p.story.push_back({ dateOf(m->firstMet).year, std::format("First set eyes on you{}.", m->place.empty() ? "" : " in " + placeWord(m->place)), m->firstMet });
}

Person* World::mindMatters(Mind& m) {
    if (m.named || m.child || m.person != kNoPerson || !m.ref) return nullptr;
    const Outfit* o = m.outfit.empty() ? nullptr : outfitByKey(m.outfit);
    const std::uint32_t ref = m.ref;
    if (m.name.empty() && nameGiven) m.name = nameGiven(ref);  // adoptMind passes it on
    Person& p = meetStranger(m.race, m.female, o && o->alive ? o->id : kNoOutfit, m.hold, ref, m.base);
    return &p;
}

// ---- thinking and feeling ------------------------------------------------------------------------------------------

void World::think(Mind& m) {
    const float days = static_cast<float>(now_ - m.thought) / static_cast<float>(kHoursPerDay);
    if (days <= 0) return;
    m.thought = now_;
    if (days > 0.5f) {  // his life went on: some of it was seen to
        for (float* n : { &m.needs.drink, &m.needs.company, &m.needs.worship, &m.needs.coin, &m.needs.violence }) *n = mindRng_.chance(0.5f) ? *n : mindRng_.unit() * 0.9f;
        if (m.traits.piety <= 0.1f) m.needs.worship = 0;
        m.needs.violence *= 0.6f;
        m.stress *= 0.7f;
    }
    const auto rise = [&](float& need, float perDay) { need = std::min(1.0f, need + perDay * days); };
    rise(m.needs.drink, m.quirks & QDrunk ? 1.2f : 0.3f);
    rise(m.needs.company, m.traits.warmth > 0 ? 0.6f : 0.2f);
    rise(m.needs.worship, m.traits.piety > 0.3f ? 0.5f : 0.0f);
    rise(m.needs.coin, m.temper == Temper::Greedy ? 0.5f : 0.15f);
    rise(m.needs.violence, m.temper == Temper::Hothead ? 0.4f : 0.05f);
}

void World::feel(Mind& m, Saw what, const std::string& who, const std::string& from, float share) {
    const SawRule& r = rule(what);
    float dr = r.regard * share, df = r.fear * share;
    if (dr < 0) dr *= m.moral < -0.3f ? 0.25f : 0.6f + 0.5f * std::max(0.0f, m.moral);   // the wicked shrug at it
    else dr *= 1.0f + 0.3f * m.traits.warmth;
    if (what == Saw::KilledFriend || what == Saw::StruckMe) dr = std::min(dr, r.regard * 0.6f * share);  // his own hurt is his own, wicked or not
    if (df > 0) df *= 1.7f - 1.4f * m.courage;
    if (m.quirks & QSuperstitious && what == Saw::Beast) df *= 1.3f;
    float weight = r.weight * share;
    // The same again within the day is the same story, told louder.
    MindMemory* known = nullptr;
    for (auto& x : m.memories)
        if (x.what == what && x.from.empty() == from.empty() && now_ - x.hour < kHoursPerDay) known = &x;
    if (known) {
        ++known->count;
        known->weight = std::min(known->weight + weight * 0.3f, r.weight * 2);
        known->hour = now_;
        if (!who.empty() && known->who != who) known->who = who;
        dr *= 0.4f;
        df *= 0.4f;
    } else {
        m.memories.push_back({ what, now_, weight, 1, mindPlace_.empty() ? m.place : mindPlace_, who, from });
        if (m.memories.size() > kMindMemories) m.memories.erase(std::ranges::min_element(m.memories, {}, &MindMemory::weight));
    }
    const Person* p = person(m.person);
    // What was done to a Person himself the world has already weighed (grudge, regard).
    const bool weighed = p && (what == Saw::StruckMe || (what >= Saw::Coin && what <= Saw::Rescue) || what == Saw::Spared);
    if (!weighed) m.regard = std::clamp(m.regard + dr, -100.0f, 100.0f);
    m.fear = std::clamp(m.fear + df, 0.0f, 100.0f);
    if (df > 5) m.stress = std::min(1.0f, m.stress + df * 0.006f);
    if (from.empty()) helpedPoor(m, what);  // world_street.cpp: he will remember it
}

// A naming mod may have shown "Female Nord" until the player was introduced: once the game shows her name, it is hers.
void World::mindIsNow(MindId id, const std::string& name, int bond) {
    const auto it = minds_.find(id);
    if (it == minds_.end() || !it->second.named) return;
    Mind& m = it->second;
    m.bond = std::clamp(bond, -4, 4);
    if (name.empty() || name == m.role) return;
    m.role = name;
    for (auto& [other, o] : minds_)
        for (auto& t : o.ties)
            if (t.ref && t.ref == m.ref) t.name = name;
}

std::string World::mindTalked(const MindSeen& s) {
    if (!settings_.minds.enabled || !data_.minds.loaded || !s.ref) return {};
    Mind& m = meetMind(s);
    think(m);
    m.lastSeen = now_;
    if (!s.hold.empty()) m.hold = s.hold;
    const std::int64_t last = m.spoke;
    ++m.talks;
    m.needs.company = 0;
    m.spoke = now_;
    mindQuiet_[m.id] = mindSeconds_ + kQuietAfter;
    if (now_ - last >= kNewVisit || m.talks == 1) feel(m, Saw::Talked);  // not by opening the same talk ten times
    if (m.meetings == 0) m.meetings = 1;
    std::string given;
    if (nameGiven && !m.named && !m.child && m.name.empty()) given = m.name = nameGiven(m.ref);  // another mod named him: the game shows it already
    if (settings_.minds.names && !m.named && !m.child && m.name.empty() && mindOpinion(m) > -kLikes) {
        Rng r = natureRng(seed_ ^ 0x6e616d65ULL, m.ref);
        const auto n = generateName(r, data_, m.race, m.female, {}, { Tier::Soldier, m.temper });
        m.name = n.last.empty() ? n.first : n.first + " " + n.last;
        given = m.name;
    }
    // Someone the player keeps coming back to is a friend: he has a life in the world from now on.
    if (m.talks >= 3 && mindOpinion(m) >= kWarm) mindMatters(m);
    return given;
}

void World::mindFelt(std::uint32_t ref, Saw what) {
    if (Mind* m = mindFor(ref)) {
        think(*m);
        feel(*m, what);
    }
}

void World::mindsSaw(Saw what, std::uint32_t except, std::uint32_t only) {
    for (const auto& n : mindNear_) {
        const auto it = minds_.find(n.id);
        if (it == minds_.end() || it->second.ref == except || (only && it->second.ref != only) || !n.sees || n.metres > kSeesWithin) continue;
        if (what == Saw::Looted && it->second.moral < 0) continue;
        feel(it->second, what);
        if (what == Saw::Stole && n.free && n.metres <= kHeardWithin && settings_.minds.greetings && mindUrgent_.empty())
            if (auto line = mindLine("shock.stole", it->second); !line.empty())
                mindUrgent_.push_back({ .ref = it->second.ref, .who = it->second.displayName(), .line = line, .gesture = "point", .urgent = true });
    }
}

void World::mindsWitness(const MindSeen& victim, const std::string& name, bool ownName, bool killed, bool faceSeen) {
    if (!settings_.minds.enabled || mindNear_.empty()) return;
    const std::uint32_t ref = victim.ref;
    const bool foe = std::ranges::find(mindFoes_, ref) != mindFoes_.end();
    if (!killed && !foe) mindStruck_.insert(ref);
    const bool began = mindStruck_.contains(ref), dragon = victim.race == Race::Dragon;
    bool villain = std::ranges::any_of(victim.factions, [&](const std::string& f) { return std::ranges::find(data_.minds.villains, f) != data_.minds.villains.end(); });
    const Outfit* vo = victim.outfit.empty() ? nullptr : outfitByKey(victim.outfit);
    if (vo && leaningOf(vo->id) <= -0.4f) villain = true;
    const bool law = vo && vo->kind == OutfitKind::Army;
    const std::string who = dragon ? std::string("a dragon") : name.empty() ? std::string("someone") : ownName ? name : commonName(name);
    int cried = 0;
    for (const auto& n : std::vector<MindNear>(mindNear_)) {
        const auto it = minds_.find(n.id);
        if (it == minds_.end() || it->second.ref == ref || !n.sees || n.metres > kSeesWithin) continue;
        Mind& m = it->second;
        const Outfit* mo = m.outfit.empty() ? nullptr : outfitByKey(m.outfit);
        const bool enemy = mo && vo && mo != vo && (warBetween(mo->id, vo->id) || relation(mo->id, vo->id).value <= -40);
        const float tie = dragon ? 0.0f : mindTie(m, ref, victim.base);
        const bool own = (mo && vo && mo == vo && tie > -30) || tie >= 30;
        Saw what;
        if (dragon) what = killed ? Saw::Dragon : Saw::Count;
        else if (own) what = killed ? Saw::KilledFriend : Saw::Struck;
        else if (villain || enemy || tie <= -30 || (foe && !began && !law)) what = killed ? Saw::KilledFoe : Saw::Count;
        else what = killed ? Saw::KilledInnocent : Saw::Struck;
        if (what == Saw::Count) continue;
        if (faceSeen) {
            feel(m, what, who);
            if (killed && tie >= 30) mindAvenges(m, tie, who);
        } else {  // a masked man did it: it frightens him, but he can't say who it was
            m.stress = std::min(1.0f, m.stress + 0.15f);
        }
        // ...and it shows at once, in the nearest few.
        const auto still = minds_.find(n.id);
        if (still == minds_.end() || !killed || !n.free || cried >= 3 || n.metres > kHeardWithin * 1.8f) continue;
        const bool good = what == Saw::KilledFoe || what == Saw::Dragon;
        const bool brave = m.courage >= 0.5f && !m.child;
        MindAct a{ .ref = m.ref, .who = m.displayName(), .urgent = true };
        if (good) a.gesture = brave ? (mindRng_.chance(0.5f) ? "applaud" : "salute") : "nervous";
        else if (brave) a.gesture = "point";
        else if (n.movable && settings_.minds.behaviour) a.kind = MindActKind::Hurry;
        else a.gesture = "cower";
        if (settings_.minds.greetings && (cried == 0 || tie >= 50)) {  // one of them finds words; and whoever loved him
            const MindMemory about{ .what = what, .who = who };
            a.line = mindLine(tie >= 50 && !good ? std::string("shock.friend") : std::string(good ? "shock.good" : "shock.bad") + (brave ? ".brave" : ".afraid"), m, &about);
        }
        mindUrgent_.push_back(std::move(a));
        ++cried;
    }
    if (killed) mindStruck_.erase(ref);
}

// ---- whom they are close to ------------------------------------------------------------------------------------------

float World::mindTie(const Mind& m, std::uint32_t ref, std::uint32_t base) const {
    if (m.person != kNoPerson)
        if (const Person* v = ref ? personByGameRefConst(ref) : nullptr)
            if (const float c = howClose(m.person, v->id); c != 0) return c;
    for (const auto& t : m.ties)
        if ((t.ref && t.ref == ref) || (t.base && t.base == base)) return t.value;
    return 0;
}

// They have talked. Two of the world's people: world_lives.cpp keeps how they get on.
void World::mindsGrow(Mind& a, Mind& b) {
    Person *p = person(a.person), *q = person(b.person);
    if (p && q) {
        growClose(*p, *q, getAlong(*p, *q) * 6.0f + mindRng_.signedUnit() * 2.0f, {});
        return;
    }
    float v = 0.3f + 0.5f * (a.traits.warmth + b.traits.warmth);
    if (a.temper == b.temper) v += a.temper == Temper::Hothead || a.temper == Temper::Proud ? -0.6f : 0.2f;
    if (a.temper == Temper::Hothead || b.temper == Temper::Hothead) v -= 0.25f;
    Rng pair(seed_ ^ (std::uint64_t{ std::min(a.ref, b.ref) } << 32 | std::max(a.ref, b.ref)), 0x746965ULL);  // some just do, or don't
    v = std::clamp(v + pair.signedUnit(), -1.0f, 1.0f);
    const float delta = v * 7.0f + mindRng_.signedUnit() * 2.0f;
    for (auto [x, y] : { std::pair{ &a, &b }, { &b, &a } }) {
        auto t = std::ranges::find_if(x->ties, [&](const MindTie& e) { return (e.ref && e.ref == y->ref) || (y->named && e.base && e.base == y->base); });
        if (t == x->ties.end()) {
            if (x->ties.size() >= 12) continue;
            x->ties.push_back({ y->ref, y->named ? y->base : 0, 0, {}, y->displayName() });
            t = x->ties.end() - 1;
        }
        t->ref = y->ref;
        t->value = std::clamp(t->value + delta, -100.0f, 100.0f);
        t->name = y->displayName();
        if (t->word.empty() || t->word == "friend" || t->word == "rival") t->word = t->value >= 40 ? "friend" : t->value <= -40 ? "rival" : "";
    }
}

// Someone he was close to is dead by the player's hand, and he knows it. The nameless take it up themselves; the game's
// named people keep their own lives, but some of them pay for blood.
void World::mindAvenges(Mind& m, float tie, const std::string& name) {
    if (!settings_.minds.avenge || m.child || tie < 50) return;
    const std::string who = m.displayName();
    if (!m.named) {
        Person* p = person(m.person);
        if (!p) p = mindMatters(m);
        if (!p || !p->active()) return;
        p->metPlayer = true;
        p->memories.push_back({ now_, "KilledFriend", 2.0f });
        p->grudge = std::min(200.0f, p->grudge + rules::offenseWeight(Offense::KilledFriend) * settings_.grudgeScale * rules::temperGrudgeScale(p->temper, Offense::KilledFriend) * std::min(1.0f, tie / 70.0f));
        log(EventKind::Grudge, std::format("{} knows it was you who killed {}, and will not let it rest.", p->displayName(), name), { p->id }, p->outfit, kNoOutfit, m.hold, true);
        updateHate(*p);
        return;
    }
    if (m.avenged) return;
    m.avenged = true;
    if (tie < 60 || !mindRng_.chance(m.moral > 0.5f ? 0.25f : 0.6f)) {
        log(EventKind::Grudge, std::format("{} knows it was you who killed {}.", who, name), {}, kNoOutfit, kNoOutfit, m.hold, true);
        return;
    }
    std::vector<Outfit*> hire;
    for (auto& o : outfits_)
        if (o.present() && !o.provokedOnly && (o.kind == OutfitKind::Gang || o.kind == OutfitKind::Covert || o.kind == OutfitKind::Clan)) hire.push_back(&o);
    if (hire.empty()) return;
    Outfit& o = *hire[static_cast<std::size_t>(mindRng_.range(0, static_cast<int>(hire.size()) - 1))];
    o.playerHeat = std::min(100.0f, o.playerHeat + mindRng_.range(rules::kSchemeHeatMin, rules::kSchemeHeatMax));
    log(EventKind::Grudge, std::format("{} knows it was you who killed {}, and paid {} to see you dead.", who, name, o.name), {}, o.id, kNoOutfit, m.hold, true);
}

void World::mindHears(Mind& ear, const MindMemory& told, const std::string& from) {
    Saw what = told.what;
    float tie = 0;
    if ((what == Saw::KilledFriend || what == Saw::KilledInnocent || what == Saw::KilledFoe) && !told.who.empty()) {
        for (const auto& t : ear.ties)
            if (t.name == told.who) tie = t.value;
        what = tie >= 30 ? Saw::KilledFriend : tie <= -30 ? Saw::KilledFoe : what == Saw::KilledFriend ? Saw::KilledInnocent : what;
    }
    feel(ear, what, told.who.empty() && what == Saw::StruckMe ? from : told.who, from, what == Saw::KilledFriend ? 1.0f : 0.5f);
    if (what == Saw::KilledFriend && ear.person == kNoPerson) mindAvenges(ear, tie, told.who);  // the world's own hear it from the case
}

void World::mindsKilled(const MindSeen& v, const std::string& name, bool witnessed) {
    if (std::ranges::none_of(v.factions, [&](const std::string& f) { return std::ranges::find(data_.minds.villains, f) != data_.minds.villains.end(); }))
        townShock(mindPlace_, std::format("{} was killed", name), v.guard ? 0.45f : v.named ? 0.7f : 0.5f);  // world_street.cpp: outside the towns it does nothing
    if (!settings_.minds.enabled || !settings_.minds.avenge) return;
    if (std::ranges::none_of(minds_, [&](const auto& e) { return std::abs(mindTie(e.second, v.ref, v.base)) >= 30; })) return;
    MindDeath d{ v.ref, v.base, name, mindPlace_.empty() ? v.hold : mindPlace_, {}, now_, 0 };
    if (witnessed) d.knownAt = now_ + mindRng_.range(3, 24);                                                      // whoever saw it talks
    else if (mindRng_.chance(0.25f)) d.knownAt = now_ + mindRng_.range(3, 14) * std::int64_t{ kHoursPerDay };     // someone puts two and two together
    for (auto& [id, m] : minds_)
        if (mindTie(m, v.ref, v.base) >= 30) m.stress = std::min(1.0f, m.stress + 0.4f);  // that he is dead they hear at once
    if (d.knownAt) mindDeaths_.push_back(std::move(d));
}

void World::mindDeathsHourly() {
    for (std::size_t i = 0; i < mindDeaths_.size();) {
        if (now_ < mindDeaths_[i].knownAt) {
            ++i;
            continue;
        }
        const MindDeath d = mindDeaths_[i];
        mindDeaths_.erase(mindDeaths_.begin() + static_cast<std::ptrdiff_t>(i));
        mindsLearn(d.ref, d.base, d.name, d.place, d.from);
    }
}

void World::mindsLearn(std::uint32_t ref, std::uint32_t base, const std::string& name, const std::string& place, const std::string& from) {
    if (!settings_.minds.enabled || !settings_.minds.avenge || (!ref && !base)) return;
    std::vector<MindId> ids;
    for (const auto& [id, m] : minds_) ids.push_back(id);
    for (const MindId id : ids) {
        const auto it = minds_.find(id);
        if (it == minds_.end()) continue;
        Mind& m = it->second;
        const float tie = mindTie(m, ref, base);
        if (std::abs(tie) < 30 || m.ref == ref) continue;
        const Saw what = tie > 0 ? Saw::KilledFriend : Saw::KilledFoe;
        if (std::ranges::any_of(m.memories, [&](const MindMemory& x) { return x.what == what && x.who == name; })) continue;  // he saw it himself
        const std::string was = std::exchange(mindPlace_, place);
        feel(m, what, name, from.empty() ? "the guard" : from, tie > 0 ? 1.0f : 0.7f);
        mindPlace_ = was;
        m.spoke = std::min(m.spoke, now_ - kSpeaksAgain);  // he has something to say about it, next time
        // The world's own people have it from the case itself (kinHearOfDeath), if they were bound to each other there.
        const Person *p = person(m.person), *v = ref ? personByGameRefConst(ref) : nullptr;
        if (tie > 0 && !(p && v && (p->kinOf(v->id) || p->friendOf(v->id)))) mindAvenges(m, tie, name);
    }
}

// ---- words ---------------------------------------------------------------------------------------------------------

std::string World::mindLine(const std::string& key, const Mind& m, const MindMemory* about) {
    const auto& all = data_.minds.lines;
    std::vector<std::string> pool;
    const auto add = [&](const std::string& k) {
        if (auto it = all.find(k); it != all.end()) pool.insert(pool.end(), it->second.begin(), it->second.end());
    };
    if (m.child) add(key + ".child");
    else {
        add(key + "." + std::string(toString(m.temper)));
        if (m.guard) add(key + ".guard");
        add(key);
    }
    return mindSay(std::move(pool), about);
}

std::string World::mindSay(std::vector<std::string> pool, const MindMemory* about) {
    std::erase_if(pool, [&](const std::string& l) {
        return (l.find("{place}") != std::string::npos && (!about || about->place.empty())) || (l.find("{from}") != std::string::npos && (!about || about->from.empty())) ||
               (l.find("{who}") != std::string::npos && (!about || about->who.empty() || (about->who == about->from && l.find("{from}") != std::string::npos)));
    });
    std::vector<std::string> fresh;
    for (const auto& l : pool)
        if (std::ranges::find(mindSaid_, l) == mindSaid_.end()) fresh.push_back(l);
    if (fresh.empty()) fresh = pool;
    if (fresh.empty()) return {};
    std::string line = mindRng_.pick(fresh);
    mindSaid_.push_back(line);
    if (mindSaid_.size() > kSaidKept) mindSaid_.erase(mindSaid_.begin());
    if (about) {
        replaceAll(line, "{place}", placeWord(about->place));
        replaceAll(line, "{who}", about->who);
        replaceAll(line, "{from}", about->from);
    }
    if (!line.empty()) line[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(line[0])));
    return line;
}

void World::mindShapes(std::uint32_t ref, RemarkKind kind, Reaction& r) {
    Mind* m = mindFor(ref);
    if (!m || !settings_.minds.enabled) return;
    const float o = mindOpinion(*m);
    r.price = std::clamp(r.price * (1.0f - 0.08f * o / 100.0f), 0.6f, 1.5f);
    if (const TownStreet t = townStreet(m->place); t.fear > 0 || t.cheer > 0) {  // a frightened town, a market day (world_street.cpp)
        r.price = std::clamp(r.price * (1.0f + 0.06f * t.fear - (t.market ? 0.08f : 0.0f) - (t.festival.empty() ? 0.0f : 0.04f)), 0.6f, 1.5f);
        r.persuade -= 5.0f * t.fear;
    }
    r.persuade += o * 0.12f;
    r.intimidate += m->fear * 0.15f;
    if (kind != RemarkKind::Greet || !r.remark.empty() || !settings_.minds.greetings) return;
    // He brings up what he remembers best of the player, as they start to talk.
    const MindMemory* best = nullptr;
    for (const auto& x : m->memories)
        if (x.what != Saw::Met && x.what != Saw::Talked && x.weight >= 0.4f && (!best || x.weight > best->weight)) best = &x;
    if (!best || now_ - m->spoke < kSpeaksAgain) return;
    r.remark = mindLine((best->from.empty() ? "saw." : "heard.") + std::string(toString(best->what)), *m, best);
    if (!r.remark.empty()) r.strength = std::max(r.strength, 0.5f);
}

// ---- around the player ---------------------------------------------------------------------------------------------

std::vector<MindAct> World::mindsTick(const MindScene& scene) {
    std::vector<MindAct> out;
    if (!settings_.minds.enabled || !data_.minds.loaded) return out;
    if (scene.seconds < mindSeconds_) {  // a new session's clock
        mindQuiet_.clear();
        mindNext_ = mindTitleNext_ = mindHearNext_ = 0;
    }
    mindSeconds_ = scene.seconds;
    mindPlace_ = scene.place;
    mindFoes_ = scene.foes;
    if (mindStruck_.size() > 64) mindStruck_.clear();
    mindNear_.clear();
    const auto once = [&](Mind& m, Saw what) {  // seen again and again on one visit: once
        for (const auto& x : m.memories)
            if (x.what == what && x.from.empty() && now_ - x.hour < kHoursPerDay) return false;
        feel(m, what);
        return true;
    };
    struct Now { Mind* m; const MindSeen* s; std::string at; };
    std::vector<Now> now;
    for (const auto& s : scene.around) {
        if (!s.ref) continue;
        Mind* m = mindFor(s.ref);
        if (!m && !(s.sees && s.metres <= kMetWithin) && !(s.sees && scene.combat && s.metres <= kSeesWithin)) continue;
        m = &meetMind(s);
        if (m->meetings == 0 || now_ - m->lastSeen >= kNewVisit) {
            if (s.sees && s.metres <= kMetWithin) {
                if (m->meetings++ == 0) feel(*m, Saw::Met);
            }
        }
        think(*m);
        m->lastSeen = now_;
        if (!s.hold.empty()) m->hold = s.hold;
        if (!scene.place.empty()) m->place = scene.place;
        mindNear_.push_back({ m->id, s.metres, s.sees, s.free, s.movable, s.sitting });
        std::string at;
        if (s.sees) {
            if (scene.beast && s.metres <= kSeesWithin && !scene.faceHidden && once(*m, Saw::Beast)) at = "now.beast";
            else if (scene.blade && !scene.combat && scene.settled && s.metres <= kSpeaksWithin && once(*m, Saw::Blade)) at = "now.blade";
            else if (scene.sneaking && !scene.combat && s.metres <= kSpeaksWithin && once(*m, Saw::Sneak)) at = "now.sneak";
            else if (scene.health < 0.4f && !scene.combat && s.metres <= kSpeaksWithin && once(*m, Saw::Hurt)) at = "now.hurt";
        }
        now.push_back({ m, &s, at });
    }
    const auto quiet = [&](const Mind& m) { return mindQuiet_.contains(m.id) && mindQuiet_[m.id] > scene.seconds; };
    const auto rest = [&](const Mind& m, double secs) { mindQuiet_[m.id] = scene.seconds + secs; };
    const bool speaks = settings_.minds.greetings, moves = settings_.minds.behaviour;

    // Something just happened in front of them.
    for (auto& a : std::exchange(mindUrgent_, {})) {
        const Mind* m = mindByRef(a.ref);
        if (!m) continue;
        rest(*m, kUrgentGap);
        if (!moves) a.gesture.clear();
        out.push_back(std::move(a));
    }
    if (!out.empty()) {
        mindNext_ = scene.seconds + 6;
        return out;
    }
    if (auto a = streetAct(scene)) {  // world_street.cpp: the dead, the hurt, a debt called in, someone with a favour to ask
        mindNext_ = std::max(mindNext_, scene.seconds + 5);
        out.push_back(std::move(*a));
        return out;
    }
    if (scene.combat || scene.talking || scene.seconds < mindNext_) return out;

    // One of them at a time does something: whoever has the best reason.
    struct Pick { float want; const Now* n; std::string why; };
    std::vector<Pick> picks;
    // The title the player wears, while they can see whose face it is (world_titles.cpp).
    const auto worn = settings_.minds.titles && speaks && !scene.faceHidden && scene.seconds >= mindTitleNext_ ? wornTitle() : std::nullopt;
    const std::string mood = worn && data_.titles.kinds.contains(worn->kind) ? data_.titles.kinds.at(worn->kind).mood : std::string{};
    const auto agrees = [&](float o) { return mood == "feared" || mood == "scorned" ? o < kWarm : o > -kWarm; };  // no friend cowers, no enemy waves
    // The ones he has and does not wear are talked of behind his back, to his face: nobody here knows it is him.
    std::vector<PlayerTitle> unworn;
    if (settings_.minds.titles && speaks && scene.settled && scene.seconds >= mindHearNext_) {
        unworn = ownTitles();
        std::erase_if(unworn, [&](const PlayerTitle& t) { return t.shown() == wornTitle_; });
    }
    const auto beside = [&](const Now& a) -> const Now* {  // to whom: whoever stands next to him and doesn't know either
        const Now* best = nullptr;
        float near = 4.0f;
        for (const auto& b : now) {
            if (b.m == a.m || !b.s->free || quiet(*b.m) || (b.m->named && !b.m->child) || (a.m->child && !b.m->child) || knowsPlayer(*b.m)) continue;
            if (const float d = std::hypot(a.s->x - b.s->x, a.s->y - b.s->y) / 70.0f; d < near) best = &b, near = d;
        }
        return best;
    };
    for (const auto& n : now) {
        const Mind& m = *n.m;
        const MindSeen& s = *n.s;
        if (!s.free || quiet(m)) continue;
        const float o = mindOpinion(m);
        if (!unworn.empty() && s.metres <= kHeardWithin && (!m.named || m.child) && now_ - m.spoke >= kSpeaksAgain && !knowsPlayer(m))
            if (const Now* to = beside(n); std::ranges::any_of(unworn, [&](const PlayerTitle& t) { return !hearsay(t, m, scene.place, s.hold, to && to->m->child).empty(); }))
                picks.push_back({ m.child ? 14.0f : 10.0f, &n, "hearsay" });
        const bool near = s.sees && s.metres <= kSpeaksWithin;
        const bool maySpeak = speaks && near && now_ - m.spoke >= kSpeaksAgain;
        if (!n.at.empty() && near) picks.push_back({ n.at == "now.beast" ? 100.0f : 40.0f, &n, n.at });
        if (s.sees && m.fear >= kAfraid && s.metres <= kBackAwayWithin) picks.push_back({ 30.0f + m.fear * 0.4f, &n, "fear" });
        if (maySpeak) {
            const MindMemory* best = nullptr;
            for (const auto& x : m.memories)
                if (x.what != Saw::Met && x.what != Saw::Talked && x.weight >= 0.4f && (!best || x.weight > best->weight)) best = &x;
            if (worn && agrees(o) && !titleWords(*worn, m, scene.place, s.hold).empty()) picks.push_back({ 11.0f, &n, "title" });
            if (best) picks.push_back({ 14.0f + best->weight * 6, &n, "memory" });
            else if (!m.named) picks.push_back({ m.meetings > 1 || std::abs(o) >= kWarm ? 9.0f : 5.0f + 3.0f * m.traits.warmth, &n, "greet" });
            if (o >= kFriend && now_ - m.gaveAt >= 5 * kHoursPerDay && !m.child) picks.push_back({ 18.0f, &n, "gift" });
        }
        // What he lacks shows, to whoever is by. The game's named people keep theirs to themselves.
        if (!m.named && !m.child && s.metres <= kHeardWithin * 1.5f) {
            const std::pair<std::string_view, float> needs[]{ { "drink", m.needs.drink }, { "company", m.needs.company }, { "worship", m.needs.worship },
                                                              { "coin", m.needs.coin }, { "violence", m.needs.violence }, { "stress", m.stress } };
            const auto top = std::ranges::max_element(needs, {}, &std::pair<std::string_view, float>::second);
            if (top->second >= 0.65f) picks.push_back({ 6.0f * top->second, &n, "need." + std::string(top->first) });
        }
        // What he is about (world_lives.cpp), and what the town talks of.
        if (const Person* self = !m.named && !m.child && s.metres <= kHeardWithin * 1.8f ? person(m.person) : nullptr; self && self->townlife.resident())
            if (const auto stop = stopNow(*self)) {
                const bool matters = stop->with != kNoPerson;
                picks.push_back({ stop->doing == Doing::Fight ? 25.0f : matters ? 11.0f : 6.0f, &n, "life." + std::string(toString(stop->doing)) });
                if (settings_.minds.gossip && s.movable && std::ranges::any_of(townTalk_, [&](const TownTalk& t) { return t.town == self->townlife.town && now_ - t.hour < 4 * kHoursPerDay; }))
                    picks.push_back({ 7.0f, &n, "town" });
            }
        // A word with someone, for no reason at all.
        if (!m.named && !m.child && s.movable && moves && now.size() > 1) picks.push_back({ 3.0f + 3.0f * m.needs.company, &n, "need.company" });
        // What he saw is worth telling: he looks for an ear.
        if (settings_.minds.gossip && !m.child && s.movable && moves && std::ranges::any_of(m.memories, [](const MindMemory& x) { return toldOf(x.what) && x.from.empty() && x.weight >= 0.8f; }))
            picks.push_back({ 8.0f, &n, "gossip" });
    }
    if (picks.empty()) return out;
    std::vector<float> w;
    for (const auto& p : picks) w.push_back(std::max(0.1f, p.want * p.want));  // the strong reasons usually win
    const Pick& p = picks[mindRng_.weighted(w)];
    const float chatter = std::clamp(settings_.minds.chatter, 0.05f, 10.0f);
    mindNext_ = scene.seconds + kActGap * (0.7 + 0.8 * mindRng_.unit()) / chatter;
    Mind& m = *p.n->m;
    const MindSeen& s = *p.n->s;
    rest(m, kQuietAfter);
    MindAct a{ .ref = m.ref, .who = m.displayName() };
    const float o = mindOpinion(m);
    const auto speak = [&](const std::string& key, const MindMemory* about = nullptr) {
        if (!speaks || s.metres > kHeardWithin) return;
        a.line = mindLine(key, m, about);
        if (!a.line.empty()) m.spoke = now_;
    };
    const auto someoneNear = [&]() -> const Now* {  // someone to talk with: whom he likes, before whoever is nearest
        const Now* best = nullptr;
        float score = -1e9f;
        for (const auto& n : now) {
            if (n.m == &m || !n.s->free || n.m->child || quiet(*n.m)) continue;
            const float v = mindTie(m, n.m->ref, n.m->base) - n.s->metres * 2 + (n.s->movable ? 10.0f : 0.0f);
            if (v > score) best = &n, score = v;
        }
        return best;
    };
    // To each other: what they talk of, and how it goes between them.
    const auto visit = [&](const Now& other, const std::string& key, const std::string& reply) {
        a.kind = MindActKind::Visit;
        a.other = other.m->ref;
        a.otherWho = other.m->displayName();
        a.atPlayer = false;
        rest(*other.m, kQuietAfter);
        m.needs.company = other.m->needs.company = 0;
        if (speaks) {
            a.line = mindLine(key, m);
            a.reply = mindLine(reply, *other.m);
        }
    };
    const auto nearby = [&](PersonId id) -> const Now* {
        const Person* q = person(id);
        for (const auto& n : now)
            if (q && n.m != &m && n.m->person == q->id && n.s->free) return &n;
        return nullptr;
    };

    if (p.why.starts_with("now.")) {
        speak(p.why);
        if (p.why == "now.beast") {
            if (s.movable && moves) a.kind = MindActKind::Hurry;
            else a.gesture = "cower";
        } else if (m.fear >= kAfraid && s.movable && moves) a.kind = MindActKind::BackAway;
        else if (p.why != "now.hurt") a.gesture = "nervous";
    } else if (p.why == "fear") {
        speak(m.fear >= kTerrified ? "fear.terrified" : "fear.afraid");
        if (s.movable && moves) a.kind = m.fear >= kTerrified ? MindActKind::Hurry : MindActKind::BackAway;
        else a.gesture = m.fear >= kTerrified && !s.sitting ? "cower" : "nervous";
        rest(m, kQuietAfter * 0.5);
    } else if (p.why == "memory") {
        const MindMemory* best = nullptr;
        for (const auto& x : m.memories)
            if (x.what != Saw::Met && x.what != Saw::Talked && (!best || x.weight > best->weight)) best = &x;
        speak((best->from.empty() ? "saw." : "heard.") + std::string(toString(best->what)), best);
        if (o >= kLikes) a.gesture = "wave";
        else if (o <= -kLikes && m.courage > 0.5f) a.gesture = "point";
        if (o >= kFriend && s.movable && moves) a.kind = MindActKind::Approach;
    } else if (p.why == "greet") {
        speak(o >= kFriend ? "greet.friend" : o >= kWarm ? "greet.warm" : o <= -kLikes ? "greet.hate" : o <= -kWarm ? "greet.wary" : m.meetings > 1 ? "greet.again" : "greet.new");
        if (o >= kWarm) a.gesture = m.guard && mindRng_.chance(0.5f) ? "salute" : "wave";
        if (o >= kFriend && s.movable && moves) a.kind = MindActKind::Approach;
    } else if (p.why == "title") {
        a.line = mindSay(titleWords(*worn, m, scene.place, s.hold));
        m.spoke = now_;
        mindTitleNext_ = scene.seconds + kTitleGap / chatter;
        titleMood(*worn, m, s.movable && moves, a);
    } else if (p.why == "hearsay") {
        const Now* to = beside(*p.n);
        const auto t = hearsayTitle(m, scene.place, s.hold, to && to->m->child);
        if (!t) return out;
        a.atPlayer = false;
        a.line = mindSay(hearsay(*t, m, scene.place, s.hold, to && to->m->child));
        replaceAll(a.line, "{title}", t->title);
        if (!a.line.empty()) a.line[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(a.line[0])));
        if (to) {
            a.other = to->m->ref;
            a.otherWho = to->m->displayName();
            a.reply = hearsayReply(*t, *to->m);
            to->m->spoke = now_;
            rest(*to->m, kQuietAfter);
        }
        m.spoke = now_;
        mindHearNext_ = scene.seconds + kHearsayGap / chatter;
    } else if (p.why == "gift") {
        speak("gift");
        if (a.line.empty()) return out;
        m.gaveAt = now_;
        a.gold = 5 * mindRng_.range(1, m.temper == Temper::Greedy ? 2 : 6);
        a.gesture = "give";
        if (s.movable && moves) a.kind = MindActKind::Approach;
    } else if (p.why == "gossip" || p.why == "need.company") {
        const Now* other = someoneNear();
        if (other && (s.movable && moves)) {
            a.kind = MindActKind::Visit;
            a.other = other->m->ref;
            a.otherWho = other->m->displayName();
            a.atPlayer = false;
            m.needs.company = other->m->needs.company = 0;
            rest(m, kTalkedOut);
            rest(*other->m, kTalkedOut);
            const MindMemory* tell = nullptr;
            for (const auto& x : m.memories)
                if (toldOf(x.what) && x.weight >= 0.5f && (!tell || x.weight > tell->weight)) tell = &x;
            if (tell && settings_.minds.gossip) {
                const MindMemory told = *tell;
                const bool new_ = std::ranges::none_of(other->m->memories, [&](const MindMemory& x) { return x.what == told.what && now_ - x.hour < 3 * kHoursPerDay; });
                if (speaks) {
                    a.line = mindLine("tell." + std::string(toString(told.what)), m, &told);
                    a.reply = mindLine(rule(told.what).regard > 0 ? "tell.reply.good" : "tell.reply.bad", *other->m);
                }
                if (new_) mindHears(*other->m, told, m.displayName());
            } else if (speaks) {
                const float tie = mindTie(m, other->m->ref, other->m->base);
                const std::string how = tie <= -40 ? "quarrel" : tie >= 40 ? "friends" : "chat";
                a.line = mindLine(how, m);
                a.reply = mindLine(how + ".reply", *other->m);
                if (tie <= -40) a.gesture = "point";
            }
            mindsGrow(m, *other->m);
        } else if (p.why == "need.company") {
            speak("need.company");
            m.needs.company = 0.4f;
        } else {
            return out;
        }
    } else if (p.why == "town") {  // what the town says, to whoever is by
        std::vector<const TownTalk*> news;
        for (const auto& t : townTalk_)
            if (t.town == (person(m.person) ? person(m.person)->townlife.town : m.place) && now_ - t.hour < 4 * kHoursPerDay) news.push_back(&t);
        const Now* other = someoneNear();
        if (news.empty() || !other) return out;
        const std::string text = mindRng_.pick(news)->text;
        if (text.find(m.displayName()) != std::string::npos || text.find(other->m->displayName()) != std::string::npos) return out;  // not of himself, nor to the one it is about
        visit(*other, "town", "town.reply");
        if (!a.line.empty()) a.line += " " + text;
        if (!s.movable || !moves) a.kind = MindActKind::Speak;
        mindsGrow(m, *other->m);
    } else if (p.why.starts_with("life.")) {
        const Person* self = person(m.person);
        const auto stop = self ? stopNow(*self) : std::nullopt;
        if (!stop) return out;
        a.atPlayer = false;
        const Now* other = stop->with != kNoPerson ? nearby(stop->with) : nullptr;
        if (other && s.movable && moves && stop->doing != Doing::Fight && stop->doing != Doing::Report && stop->doing != Doing::Errand) {
            visit(*other, p.why, p.why + ".reply");  // "Got any work?" / "Carry these across town."
            if (stop->doing == Doing::Paid) a.gesture = "nervous";
        } else {
            speak(stop->with != kNoPerson && stop->doing != Doing::Fight ? p.why + ".alone" : p.why);
            if (stop->doing == Doing::Work) a.gesture = "weary";
            else if (stop->doing == Doing::Tavern) a.gesture = "drink";
            else if (stop->doing == Doing::Temple) a.gesture = "pray";
            else if (stop->doing == Doing::Fight) a.gesture = "restless";
        }
    } else {  // a need
        const std::string need = p.why.substr(5);
        speak(p.why);
        a.atPlayer = need == "coin";
        if (need == "drink") a.gesture = "drink", m.needs.drink = 0;
        else if (need == "worship") a.gesture = "pray", m.needs.worship = 0;
        else if (need == "coin") m.needs.coin = 0.3f;
        else if (need == "violence") a.gesture = "restless", m.needs.violence = 0.2f;
        else a.gesture = "weary", m.stress = std::max(0.0f, m.stress - 0.3f);
    }
    if (s.sitting) a.gesture.clear();
    if (!moves) a.gesture.clear();
    if (a.kind == MindActKind::Speak && a.line.empty() && a.gesture.empty()) return out;
    // Someone who has come to hate him is one of the world's people now, with a grudge.
    if (o <= -kFriend) mindMatters(m);
    out.push_back(std::move(a));
    return out;
}

void World::mindsDaily() {
    if (minds_.empty()) return;
    std::map<std::string, std::vector<Mind*>> places;
    std::vector<std::uint32_t> gone;
    for (auto& [id, m] : minds_) {
        const Person* p = person(m.person);
        if (m.person != kNoPerson && (!p || !p->alive)) {
            gone.push_back(m.ref);
            continue;
        }
        m.regard *= 0.985f;
        m.fear *= 0.95f;
        for (auto& x : m.memories) x.weight *= x.weight > 2 ? 0.995f : 0.97f;
        std::erase_if(m.memories, [](const MindMemory& x) { return x.weight < 0.08f; });
        if (!m.child && !m.place.empty()) places[m.place].push_back(&m);
    }
    // What was seen in a town goes round it, by the week.
    if (settings_.minds.gossip)
        for (auto& [place, there] : places) {
            if (there.size() < 2) continue;
            const auto worth = [](const Mind& x) {
                const MindMemory* best = nullptr;
                for (const auto& y : x.memories)
                    if (toldOf(y.what) && y.weight >= 0.5f && (!best || y.weight > best->weight)) best = &y;
                return best;
            };
            std::vector<Mind*> can;  // who has something to tell
            for (Mind* x : there)
                if (worth(*x)) can.push_back(x);
            if (can.empty()) continue;
            Mind& teller = *can[static_cast<std::size_t>(mindRng_.range(0, static_cast<int>(can.size()) - 1))];
            const MindMemory* tell = worth(teller);
            const MindMemory told = *tell;
            for (int i = 0; i < 2; ++i) {
                Mind& ear = *there[static_cast<std::size_t>(mindRng_.range(0, static_cast<int>(there.size()) - 1))];
                if (&ear == &teller || std::ranges::any_of(ear.memories, [&](const MindMemory& x) { return x.what == told.what; })) continue;
                mindPlace_ = told.place;
                mindHears(ear, told, teller.displayName());
                mindPlace_.clear();
            }
        }
    // The rest are forgotten: soon if nothing came of it, late if much did.
    const auto matters = [&](const Mind& m) {
        float v = std::abs(mindOpinion(m)) / 20.0f + m.fear / 25.0f + 0.7f * static_cast<float>(std::min(m.talks, 5));
        for (const auto& x : m.memories) v = std::max(v, x.weight);
        return v;
    };
    for (const auto& [id, m] : minds_) {
        const float days = static_cast<float>(now_ - m.lastSeen) / static_cast<float>(kHoursPerDay);
        const bool made = m.ref >= kMadeWhilePlaying && m.person == kNoPerson;
        if (days > (made ? 3.0f : 10.0f + 20.0f * matters(m))) gone.push_back(m.ref);
    }
    for (const auto ref : gone) mindGone(ref);
    if (minds_.size() > kMindsMax) {
        std::vector<std::pair<float, std::uint32_t>> order;
        for (const auto& [id, m] : minds_) order.push_back({ matters(m) - static_cast<float>(now_ - m.lastSeen) / (30.0f * kHoursPerDay), m.ref });
        std::ranges::sort(order);
        for (std::size_t i = 0; i < order.size() && minds_.size() > kMindsMax; ++i) mindGone(order[i].second);
    }
}

// ---- saves ---------------------------------------------------------------------------------------------------------

void World::mindsToJson(json& root) const {
    if (minds_.empty() && mindDeaths_.empty()) return;
    json list = json::array();
    for (const auto& [id, m] : minds_) {
        json mem = json::array();
        for (const auto& x : m.memories) mem.push_back({ static_cast<int>(x.what), x.hour, x.weight, x.count, x.place, x.who, x.from });
        list.push_back({ { "id", m.id }, { "ref", m.ref }, { "base", m.base }, { "role", m.role }, { "name", m.name }, { "outfit", m.outfit }, { "hold", m.hold }, { "place", m.place },
                         { "is", { m.named, m.female, m.guard, m.child, static_cast<int>(m.race), static_cast<int>(m.temper), m.quirks } },
                         { "in", { m.traits.warmth, m.traits.violence, m.traits.wits, m.traits.piety, m.needs.drink, m.needs.company, m.needs.worship, m.needs.coin,
                                   m.needs.violence, m.stress, m.moral, m.courage, m.regard, m.fear } },
                         { "at", { m.firstMet, m.lastSeen, m.thought, m.spoke, m.gaveAt, m.meetings, m.talks } }, { "person", m.person }, { "mem", std::move(mem) } });
        if (!m.work.empty()) list.back()["work"] = m.work;
        if (m.avenged) list.back()["av"] = true;
        if (m.bond) list.back()["bond"] = m.bond;
        if (!m.ties.empty()) {
            json ties = json::array();
            for (const auto& t : m.ties) ties.push_back({ t.ref, t.base, t.value, t.word, t.name });
            list.back()["ties"] = std::move(ties);
        }
    }
    json deaths = json::array();
    for (const auto& d : mindDeaths_) deaths.push_back({ d.ref, d.base, d.name, d.place, d.from, d.hour, d.knownAt });
    root["minds"] = { { "deaths", std::move(deaths) }, { "list", std::move(list) }, { "mended", 1 }, { "next", nextMind_ }, { "rng", { mindRng_.state(), mindRng_.inc() } } };
}

void World::mindsFromJson(const json& root) {
    const auto it = root.find("minds");
    if (it == root.end()) return;
    nextMind_ = it->value("next", MindId{ 1 });
    if (auto r = it->find("rng"); r != it->end()) mindRng_.restore((*r)[0].get<std::uint64_t>(), (*r)[1].get<std::uint64_t>());
    for (const auto& d : it->value("deaths", json::array())) mindDeaths_.push_back({ d[0], d[1], d[2], d[3], d[4], d[5], d[6] });
    for (const auto& j : it->value("list", json::array())) {
        Mind m;
        m.id = j.at("id");
        m.ref = j.at("ref");
        m.base = j.value("base", 0u);
        m.role = j.value("role", "");
        m.name = j.value("name", "");
        m.outfit = j.value("outfit", "");
        m.hold = j.value("hold", "");
        m.place = j.value("place", "");
        const auto& is = j.at("is");
        m.named = is[0]; m.female = is[1]; m.guard = is[2]; m.child = is[3];
        m.race = static_cast<Race>(is[4].get<int>());
        m.temper = static_cast<Temper>(is[5].get<int>());
        m.quirks = is[6];
        const auto& in = j.at("in");
        m.traits = { in[0], in[1], in[2], in[3] };
        m.needs = { in[4], in[5], in[6], in[7], in[8] };
        m.stress = in[9]; m.moral = in[10]; m.courage = in[11]; m.regard = in[12]; m.fear = in[13];
        const auto& at = j.at("at");
        m.firstMet = at[0]; m.lastSeen = at[1]; m.thought = at[2]; m.spoke = at[3]; m.gaveAt = at[4]; m.meetings = at[5]; m.talks = at[6];
        m.person = j.value("person", kNoPerson);
        m.work = j.value("work", "");
        m.avenged = j.value("av", false);
        m.bond = std::clamp(j.value("bond", 0), -4, 4);
        for (const auto& t : j.value("ties", json::array())) m.ties.push_back({ t[0], t[1], t[2], t[3], t[4] });
        for (const auto& x : j.value("mem", json::array())) {
            const int what = x[0];
            if (what < 0 || what >= static_cast<int>(Saw::Count)) continue;
            m.memories.push_back({ static_cast<Saw>(what), x[1], x[2], x[3], x[4], x[5], x[6] });
        }
        // Up to 0.1.9.1 the shout the Greybeards ask for was held against the player: Arngeir, Wulfgar, Einarth, Borri let it go, once.
        static constexpr std::uint32_t kGreybeards[]{ 0x02C6C7, 0x02C6CA, 0x02C6CC, 0x02C6CE };
        if (it->value("mended", 0) < 1 && std::ranges::find(kGreybeards, m.base) != std::end(kGreybeards) &&
            std::erase_if(m.memories, [](const MindMemory& x) { return x.what == Saw::StruckMe || x.what == Saw::Struck; })) {
            m.regard = std::max(m.regard, 0.0f);
            m.fear = 0;
        }
        mindRefs_[m.ref] = m.id;
        minds_.emplace(m.id, std::move(m));
    }
}

}  // namespace gb
