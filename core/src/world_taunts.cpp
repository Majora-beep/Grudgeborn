// What a nemesis says to the player's face (docs/DESIGN.md "The meeting"). The lines are data (data/taunts.json);
// this file gives each person his tags from his record and fills the chosen line in.
//
// Placeholders: {player} {name} (first name) {full} (with epithet) {epithet} {outfit} {leader} {rank} {meeting}
// ("third") {defeats} / {wins} (how often the player beat him / he beat the player, in words) {scar} (his worst mark
// for life) {kin} (kin of his the player killed) {item} (something he took from the player) {hold} {god}.
// A line whose placeholder has nothing to say is skipped.
#include "gb/taunts.h"
#include "gb/world.h"

#include "rules.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>
#include <format>
#include <fstream>
#include <stdexcept>

namespace gb {
namespace {

using json = nlohmann::json;

constexpr std::string_view kMoments[]{ "intro", "join", "hurt", "yield", "lastWords", "rally", "won" };

std::string lower(std::string_view s) {
    std::string out;
    for (char c : s)
        if (c != ' ' && c != '\'' && c != '-') out += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return out;
}

const char* ordinalWord(int n) {
    static constexpr const char* w[]{ "first", "second", "third", "fourth", "fifth", "sixth", "seventh", "eighth", "ninth", "tenth" };
    return n >= 1 && n <= 10 ? w[n - 1] : "umpteenth";
}

const char* timesWord(int n) {
    static constexpr const char* w[]{ "never", "once", "twice", "three times", "four times", "five times" };
    return n >= 0 && n <= 5 ? w[n] : "more times than I can count";
}

// A memory the player himself left (not a companion: those carry "(Name)").
bool rememberedOfPlayer(const Person& p, std::string_view key) {
    return std::ranges::any_of(p.memories, [&](const Memory& m) { return m.what == key; });
}

bool cameBack(const Person& p) {
    return std::ranges::any_of(p.story, [](const LifeEvent& e) { return e.text.starts_with("Left for dead by the player"); });
}

// The worst of his marks for life, as words ("a scar across the face").
std::string worstMark(const Person& p) {
    static constexpr int order[]{ 1, 5, 4, 3, 0, 2 };  // one eye, burns, jaw, hand, face, limp
    for (int i : order)
        if (p.injuries & (1u << i)) return rules::kInjuryWhat[i];
    return p.scars > 0 ? "these scars" : "";
}

// Kin or a friend of his who is dead, when he remembers the player killing kin or friend.
std::string deadKin(const World& w, const Person& p) {
    if (!rememberedOfPlayer(p, "KilledKin") && !rememberedOfPlayer(p, "KilledFriend") && !rememberedOfPlayer(p, "KilledComrade")) return {};
    for (auto it = p.bonds.rbegin(); it != p.bonds.rend(); ++it) {
        if (it->kind == BondKind::Rival) continue;
        if (const Person* q = w.person(it->other); q && !q->alive) return q->first;
    }
    return {};
}

// What happened between him and the player counts three times what he is (temper, race, faith, outfit...).
int tagWeight(std::string_view tag) {
    static constexpr std::string_view kWho[]{ "first", "again", "often", "male", "female", "hothead", "proud", "cold", "coward", "greedy", "loyal",
                                              "drifter", "nord", "imperial", "breton", "redguard", "dunmer", "altmer", "bosmer", "orsimer", "khajiit",
                                              "argonian", "resentful", "vengeful", "murderous", "leader", "captain", "lieutenant", "soldier", "drunk",
                                              "gambler", "braggart", "traitor", "honest", "superstitious", "sadist", "family", "skooma", "bodyguard", "sworn" };
    if (tag.starts_with('!')) return 0;
    if (tag == "worn") return 1;
    if (tag.starts_with("fallen:")) return 9;  // the name his dead outfit has for the player
    if (tag.starts_with("faith:") || tag.starts_with("outfit:") || tag.starts_with("kind:")) return 1;
    return std::ranges::find(kWho, tag) != std::end(kWho) ? 1 : 3;
}

std::uint64_t mix(std::uint64_t h) {
    h ^= h >> 33;
    h *= 0xff51afd7ed558ccdULL;
    h ^= h >> 33;
    h *= 0xc4ceb9fe1a85ec53ULL;
    return h ^ (h >> 33);
}

}  // namespace

std::string_view toString(TauntMoment m) { return m < TauntMoment::Count ? kMoments[static_cast<int>(m)] : "?"; }

std::optional<TauntMoment> tauntMomentFromString(std::string_view s) {
    for (int i = 0; i < static_cast<int>(TauntMoment::Count); ++i)
        if (kMoments[i] == s) return static_cast<TauntMoment>(i);
    return std::nullopt;
}

TauntData loadTauntData(const std::filesystem::path& file) {
    TauntData d;
    std::ifstream in(file, std::ios::binary);
    if (!in) return d;
    json root;
    try {
        root = json::parse(in, nullptr, true, /*ignore_comments*/ true);
    } catch (const std::exception& e) {
        throw std::runtime_error(file.string() + ": " + e.what());
    }
    for (auto& [moment, lines] : root.at("lines").items()) {
        const auto m = tauntMomentFromString(moment);
        if (!m) throw std::runtime_error(std::format("taunts.json: unknown moment '{}'", moment));
        for (const auto& lj : lines) {
            TauntLine l;
            l.moment = *m;
            if (lj.is_string()) {
                l.text = lj.get<std::string>();
            } else {
                l.text = lj.at("text").get<std::string>();
                l.when = lj.value("when", std::vector<std::string>{});
                l.weight = lj.value("weight", 1.0f);
            }
            if (l.text.empty()) throw std::runtime_error(std::format("taunts.json: {}: an empty line", moment));
            if (lj.is_object() && lj.value("join", false)) {
                TauntLine j = l;
                j.moment = TauntMoment::Join;
                d.lines.push_back(std::move(j));
            }
            d.lines.push_back(std::move(l));
        }
    }
    return d;
}

std::vector<std::string> World::tauntTags(const Person& p) const {
    std::vector<std::string> t;
    auto add = [&](bool on, std::string tag) {
        if (on) t.push_back(std::move(tag));
    };
    // pollEncounter counts the meeting as it sends him, so by the time he speaks this one is already counted.
    add(p.encounters <= 1, "first");
    add(p.encounters >= 2, "again");
    add(p.encounters >= 4, "often");
    add(p.beatPlayer > 0, "beatPlayer");
    add(p.beatPlayer >= 2, "beatPlayerOften");
    add(p.defeats > 0, "beaten");
    add(p.defeats >= 2, "beatenOften");
    add(p.mercies > 0, "spared");
    add(rememberedOfPlayer(p, "Robbery") || rememberedOfPlayer(p, "Theft") || rememberedOfPlayer(p, "LootedWhileDown"), "robbed");
    add(rememberedOfPlayer(p, "KickedWhileDown"), "kicked");
    add(rememberedOfPlayer(p, "Insult"), "insulted");
    add(rememberedOfPlayer(p, "ShotAt"), "shotAt");
    add(rememberedOfPlayer(p, "HorseStolen"), "horse");
    add(!deadKin(*this, p).empty(), "kinKilled");
    static constexpr const char* kMarks[kInjuryKinds]{ "scarredFace", "oneEye", "limp", "maimedHand", "brokenJaw", "burned" };
    for (int i = 0; i < kInjuryKinds; ++i) add((p.injuries & (1u << i)) != 0, kMarks[i]);
    add(p.injuries != 0 || p.scars > 0, "scarred");
    add(cameBack(p), "cameBack");
    add(!p.returnedAs.empty(), "returned:" + p.returnedAs);
    add(p.returns >= 2, "cameBackOften");
    add(threatened(p), "threatened");
    add(p.mad, "mad");
    add(std::ranges::any_of(p.story, [](const LifeEvent& e) { return e.text.starts_with("Lost his place") || e.text.starts_with("Lost her place"); }), "shamed");
    add(title_.holder == p.id, "title");
    add(!p.held.empty(), "holds");
    add(p.debt == Debt::Resented, "resentedDebt");
    add(p.guardOf != kNoPerson && person(p.guardOf) && person(p.guardOf)->active(), "bodyguard");
    add(swornOf(p.id) != kNoPerson, "sworn");
    if (const auto worn = wornTitle()) {  // world_titles.cpp
        t.push_back("worn");
        t.push_back("worn:" + worn->kind);
        if (!worn->key.empty() && worn->key != worn->kind) t.push_back("worn:" + worn->key);
    }
    for (const auto& w : wipeouts_)
        add(!w.fled && std::ranges::any_of(p.story, [&](const LifeEvent& e) { return e.text.starts_with("Was one of " + w.name + " until"); }), "fallen:" + w.key);
    add(isVampire(p), "vampire");
    add(std::ranges::find(data_.princes, p.faith) != data_.princes.end(), "servesPrince");
    add(p.female, "female");
    add(!p.female, "male");
    t.push_back(lower(toString(p.temper)));
    t.push_back(lower(toString(p.race)));
    if (p.hate != Hate::None) t.push_back(lower(toString(p.hate)));
    if (p.tier != Tier::None) t.push_back(lower(toString(p.tier)));
    static constexpr std::pair<Quirk, const char*> kQuirks[]{ { QDrunk, "drunk" },     { QGambler, "gambler" }, { QBraggart, "braggart" },
                                                              { QTraitor, "traitor" }, { QHonest, "honest" },   { QSuperstitious, "superstitious" },
                                                              { QSadist, "sadist" },   { QFamily, "family" },   { QSkoomaFiend, "skooma" } };
    for (const auto& [q, tag] : kQuirks) add(p.hasQuirk(q), tag);
    if (!p.faith.empty() && p.faith != "none") t.push_back("faith:" + lower(p.faith));
    if (const Outfit* o = outfit(p.outfit)) {
        t.push_back("outfit:" + o->key);
        t.push_back("kind:" + lower(toString(o->kind)));
    }
    return t;
}

std::string World::taunt(PersonId id, TauntMoment m) const {
    const Person* p = person(id);
    if (!p || data_.taunts.empty()) return {};
    const std::vector<std::string> tags = tauntTags(*p);
    const auto has = [&](const std::string& tag) { return std::ranges::find(tags, tag) != tags.end(); };

    const Outfit* o = outfit(p->outfit);
    const Person* leader = o && o->leader != p->id ? person(o->leader) : nullptr;
    const std::string rank = p->tier == Tier::None || p->tier == Tier::Soldier ? std::string{} : lower(toString(p->tier));
    const std::pair<std::string_view, std::string> fills[]{
        { "{player}", playerName_ },
        { "{name}", p->first },
        { "{full}", p->displayName() },
        { "{epithet}", p->epithet },
        { "{master}", p->guardOf != kNoPerson && person(p->guardOf) ? person(p->guardOf)->displayName() : std::string{} },
        { "{brother}", swornOf(p->id) != kNoPerson ? person(swornOf(p->id))->first : std::string{} },
        { "{outfit}", o ? o->name : std::string{} },
        { "{leader}", leader ? leader->displayName() : std::string{} },
        { "{rank}", rank },
        { "{meeting}", ordinalWord(std::max(1, p->encounters)) },
        { "{defeats}", p->defeats > 0 ? timesWord(p->defeats) : "" },
        { "{wins}", p->beatPlayer > 0 ? timesWord(p->beatPlayer) : "" },
        { "{scar}", worstMark(*p) },
        { "{kin}", deadKin(*this, *p) },
        { "{item}", p->held.empty() ? std::string{} : p->held.front().name },
        { "{hold}", p->lastSeenHold },
        { "{god}", p->faith == "none" ? std::string{} : p->faith },
    };
    const auto fill = [&](std::string text) -> std::optional<std::string> {
        for (const auto& [key, value] : fills)
            for (auto at = text.find(key); at != std::string::npos; at = text.find(key, at + value.size())) {
                if (value.empty()) return std::nullopt;
                text.replace(at, key.size(), value);
            }
        return text;
    };

    struct Pick {
        std::string text;
        std::size_t need;  // how specific: 3 per tag about their history, 1 per tag about who he is
        float weight;
    };
    std::vector<Pick> picks;
    std::size_t most = 0;
    // The title the player wears: thrown at him at about half their meetings, and then instead of everything else.
    const auto ofTitle = [](const TauntLine& l) { return std::ranges::any_of(l.when, [](const std::string& c) { return c.starts_with("worn"); }); };
    const bool titled = has("worn") && (m == TauntMoment::Won || mix(seed_ ^ 0x7171 ^ (std::uint64_t{ id } << 20) ^ static_cast<std::uint64_t>(p->encounters)) % 2 == 0);
    bool ofIt = false;
    for (const TauntLine& l : data_.taunts.lines) {
        if (l.moment != m || (ofTitle(l) && !titled)) continue;
        const bool ok = std::ranges::all_of(l.when, [&](const std::string& c) { return c.starts_with('!') ? !has(c.substr(1)) : has(c); });
        if (!ok) continue;
        auto text = fill(l.text);
        if (!text) continue;
        std::size_t need = 0;
        for (const std::string& c : l.when) need += static_cast<std::size_t>(tagWeight(c));
        if (ofTitle(l) && !ofIt) {
            ofIt = true;
            picks.clear();
        } else if (ofIt && !ofTitle(l)) {
            continue;
        }
        most = std::max(most, need);
        picks.push_back({ std::move(*text), need, l.weight });
    }
    if (picks.empty()) return {};
    // Lines about what happened between them beat lines about his temper or race: only the most specific tier, or the
    // two top tiers when the top one has a single line (some variety between meetings).
    const auto top = std::ranges::count_if(picks, [&](const Pick& k) { return k.need == most; });
    const std::size_t cut = ofIt ? 0 : top >= 2 || most == 0 ? most : most - 1;
    std::erase_if(picks, [&](const Pick& k) { return k.need < cut; });
    float total = 0;
    for (auto& k : picks) total += (k.weight *= ofIt ? static_cast<float>(k.need) : k.need == most ? 3.0f : 1.0f);
    const std::uint64_t h = mix(seed_ ^ (std::uint64_t{ id } << 20) ^ (std::uint64_t(p->encounters) << 8) ^ static_cast<std::uint64_t>(m));
    float roll = static_cast<float>(h % 100000) / 100000.0f * total;
    for (const auto& k : picks) {
        if (roll < k.weight) return k.text;
        roll -= k.weight;
    }
    return picks.back().text;
}

}  // namespace gb
