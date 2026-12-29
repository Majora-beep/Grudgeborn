// What people at large know of the player (docs/DESIGN.md "What people know of you"): the arms and skills others have
// watched him use, the crafts whose work gets about, the deeds and crimes that came out, who he stands with, where he
// is wanted. Only what somebody could know: a fight no one saw, or fought behind a mask, tells them nothing.
#include "gb/data.h"
#include "gb/news.h"
#include "gb/world.h"

#include <algorithm>
#include <cmath>
#include <format>
#include <nlohmann/json.hpp>

namespace gb {

namespace {

// What an X-ray entry's weapon is called here, and the skill behind it (saves from before people kept count).
std::pair<const char*, const char*> armOf(xray::WeaponClass w) {
    using W = xray::WeaponClass;
    switch (w) {
    case W::Arrow: return { "bow", "Archery" };
    case W::Bolt: return { "crossbow", "Archery" };
    case W::Sword: return { "sword", "OneHanded" };
    case W::Dagger: return { "dagger", "OneHanded" };
    case W::Axe: return { "axe", "OneHanded" };
    case W::Mace: return { "mace", "OneHanded" };
    case W::Greatsword: return { "greatsword", "TwoHanded" };
    case W::Battleaxe: return { "battleaxe", "TwoHanded" };
    case W::Warhammer: return { "warhammer", "TwoHanded" };
    case W::Fist: return { "fists", "" };
    case W::Fire: return { "fire", "Destruction" };
    case W::Frost: return { "frost", "Destruction" };
    case W::Shock: return { "shock", "Destruction" };
    default: return { "", "" };
    }
}

float total(const std::map<std::string, PublicArm>& arms) {
    float n = 0;
    for (const auto& [k, a] : arms) n += a.seen;
    return n;
}

std::string lower(std::string s) {
    for (auto& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

}  // namespace

void World::publicCount(const PublicSight& s, float weight) {
    const PublicRules& r = data_.align.known;
    if (!s.kind.empty() && r.arms.contains(s.kind)) {
        PublicArm& a = public_.arms[s.kind];
        a.seen += weight;
        if (!s.name.empty()) {
            a.names[s.name] += weight;
            if (a.names.size() > 12) a.names.erase(std::ranges::min_element(a.names, {}, [&](const auto& n) { return n.first == s.name ? 1e9f : n.second; }));
        }
    }
    for (const std::string& k : { s.skill, s.armour })
        if (!k.empty()) public_.skills[k] += weight;
    if (s.voice) public_.voice += weight;
    // What he does now outweighs what he did long ago: past `memory` sights every count is halved.
    if (total(public_.arms) > r.memory) {
        for (auto& [k, a] : public_.arms) {
            a.seen *= 0.5f;
            for (auto& [n, v] : a.names) v *= 0.5f;
        }
        for (auto& [k, v] : public_.skills) v *= 0.5f;
    }
}

void World::playerSeenFighting(const PublicSight& s) {
    if (!alignmentOn() || s.witnesses <= 0 || s.masked) return;
    publicCount(s, 1.0f);
}

// A crime that came out counts toward what they call him.
void World::publicCrime(const AlignDeed& d, float times) {
    if (public_.caughtUp && !d.hidden) public_.crimes[d.key] += std::max(1, static_cast<int>(std::lround(times)));
}

// Once, for a world from before people kept count: the deeds already known, and his latest fights in the X-ray log,
// taken for as widely told as he is famous.
void World::publicCatchUp() {
    if (public_.caughtUp || !alignmentOn()) return;
    public_.caughtUp = true;
    for (const auto& d : align_.deeds) {
        const auto t = data_.align.deeds.find(d.key);
        const float w = t == data_.align.deeds.end() ? 0 : std::abs(t->second.weight);
        publicCrime(d, w > 0 ? std::abs(d.delta) / w : 1.0f);
    }
    int blows = 0;
    for (const auto& e : xray_.entries) blows += e.byPlayer && !e.animal && *armOf(e.weapon).first;
    if (!blows) return;
    const float weight = std::min(1.0f, data_.align.known.catchUp / static_cast<float>(blows)) * alignFame();
    for (const auto& e : xray_.entries) {
        const auto [kind, skill] = armOf(e.weapon);
        if (!e.byPlayer || e.animal || !*kind) continue;
        PublicSight s;
        s.kind = kind;
        s.skill = skill;
        s.name = std::string_view(skill) == "Destruction" ? std::string{} : e.weaponName.substr(0, e.weaponName.find(", "));
        publicCount(s, weight);
    }
}

PublicView World::publicKnowledge() const {
    PublicView v;
    if (!alignmentOn()) return v;
    const PublicRules& r = data_.align.known;
    const auto crimes = [&](const std::vector<std::string>& keys) {
        int n = 0;
        for (const auto& k : keys)
            if (const auto it = public_.crimes.find(k); it != public_.crimes.end()) n += it->second;
        return n;
    };

    // The arms he is known for: the one most seen, and a second used at least half as often.
    std::vector<std::pair<std::string, const PublicArm*>> arms;
    for (const auto& [k, a] : public_.arms)
        if (a.seen >= r.seenNeeded && r.arms.contains(k)) arms.push_back({ k, &a });
    std::ranges::stable_sort(arms, [](const auto& a, const auto& b) { return a.second->seen > b.second->seen; });
    for (std::size_t i = 0; i < arms.size() && i < 2; ++i) {
        const PublicArm& a = *arms[i].second;
        if (i && a.seen < 0.5f * arms[0].second->seen) break;
        PublicView::Arm out{ arms[i].first, r.arms.at(arms[i].first), {} };
        if (!a.names.empty()) {  // a weapon known by name: most of what they saw of that kind
            const auto top = std::ranges::max_element(a.names, {}, [](const auto& n) { return n.second; });
            if (top->second >= r.seenNeeded && top->second >= 0.4f * a.seen) out.name = top->first;
        }
        v.arms.push_back(std::move(out));
    }

    // Skills: a fighting art once enough have watched it, a craft once the work is good enough to be talked about, a
    // thief's once he is known for a thief. How good: his own skill, in words.
    const bool thief = crimes(r.thiefCrimes) >= r.thiefMin;
    for (const auto& s : r.skills) {
        const auto it = profile_.skills.find(s.key);
        if (it == profile_.skills.end()) continue;
        const auto seen = public_.skills.find(s.key);
        if (s.how == PublicSkill::How::Seen && (seen == public_.skills.end() || seen->second < r.seenNeeded)) continue;
        if (s.how == PublicSkill::How::Trade && it->second < r.tradeMin) continue;
        if (s.how == PublicSkill::How::Thief && !thief) continue;
        for (const auto& [min, word] : r.words)  // highest first
            if (it->second >= min) {
                v.skills.push_back({ s.key, s.what, word, it->second });
                break;
            }
    }
    std::ranges::stable_sort(v.skills, std::ranges::greater{}, &PublicView::Skill::level);
    if (v.skills.size() > r.maxSkills) v.skills.resize(r.maxSkills);

    // Deeds everyone tells, the greatest first (the data's order), then the crimes that came out.
    for (const auto& [key, what] : r.deeds)
        if (v.deeds.size() < r.maxDeeds && std::ranges::find(playerRenown_.questsDone, key) != playerRenown_.questsDone.end()) v.deeds.push_back(what);
    for (const auto& c : r.crimes)
        if (crimes(c.keys) >= c.min) v.crimes.push_back(c.what);

    // Who he openly stands with: no secret guild, coven or cult, no hold's own guard.
    for (const auto& key : profile_.inFactions) {
        const auto o = std::ranges::find(outfits_, key, &Outfit::key);
        if (o == outfits_.end() || key.starts_with("hold_")) continue;
        if (o->kind == OutfitKind::Army || o->kind == OutfitKind::Order || o->kind == OutfitKind::Guild || o->kind == OutfitKind::Clan) v.standsWith.push_back(o->name);
    }
    for (const auto& [hold, gold] : profile_.bounties)
        if (gold > 0) {
            const auto h = std::ranges::find_if(data_.holds, [&](const std::string& x) { return lower(x) == lower(hold); });
            v.wanted.push_back({ h == data_.holds.end() ? hold : holdTitle(*h), gold });
        }
    std::ranges::stable_sort(v.wanted, std::ranges::greater{}, &std::pair<std::string, int>::second);

    v.dragonborn = playerRenown_.dragonborn;
    v.voice = v.dragonborn || public_.voice >= r.seenNeeded;
    v.heard = v.dragonborn || !public_.arms.empty() || !v.deeds.empty() || !v.crimes.empty() || !v.wanted.empty() || !v.standsWith.empty() ||
              std::ranges::any_of(data_.holds, [&](const std::string& h) { return heardOfIn(h); });
    if (v.heard && profile_.known) {
        const std::string race = profile_.race == Race::Orsimer ? "Orc" : std::string(toString(profile_.race));
        v.who = std::format("{} {} {}", race.find_first_of("AEIOU") == 0 ? "An" : "A", race, profile_.female ? "woman" : "man");
        if (profile_.blood == BloodKind::Vampire && crimes({ "feed" }) > 0) v.who += ", and a vampire";
    }
    return v;
}

// ---- saves ----------------------------------------------------------------------------------------------------------

void World::publicToJson(void* rootPtr) const {
    auto& root = *static_cast<nlohmann::json*>(rootPtr);
    nlohmann::json arms = nlohmann::json::object();
    for (const auto& [k, a] : public_.arms) arms[k] = { { "seen", a.seen }, { "names", a.names } };
    root["publicKnowledge"] = { { "arms", arms }, { "skills", public_.skills }, { "crimes", public_.crimes }, { "voice", public_.voice }, { "caughtUp", public_.caughtUp } };
}

void World::publicFromJson(const void* rootPtr) {
    const auto& root = *static_cast<const nlohmann::json*>(rootPtr);
    public_ = {};
    const auto it = root.find("publicKnowledge");
    if (it == root.end()) return;  // an older save: publicCatchUp once the game reports him
    for (const auto& [k, a] : it->value("arms", nlohmann::json::object()).items())
        public_.arms[k] = { a.value("seen", 0.0f), a.value("names", std::map<std::string, float>{}) };
    public_.skills = it->value("skills", std::map<std::string, float>{});
    public_.crimes = it->value("crimes", std::map<std::string, int>{});
    public_.voice = it->value("voice", 0.0f);
    public_.caughtUp = it->value("caughtUp", false);
}

}  // namespace gb
