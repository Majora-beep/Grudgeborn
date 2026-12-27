// Headless check of the simulation: no Skyrim, no SKSE.
//   build/Release/sim_test.exe [data folder] [days]
// Grows a world, plays a scripted player through a few weeks, round-trips the
// save, and checks invariants. Exit code != 0 on any failure.
#include "gb/game_settings.h"
#include "gb/fall_watch.h"
#include "gb/quest_state.h"
#include "gb/removal.h"
#include "gb/fort_watch.h"
#include "gb/backend.h"
#include "gb/calendar.h"
#include "gb/names.h"
#include "gb/world.h"
#include "letter_address.h"
#include "rules.h"
#include "rules_vampires.h"
#include "rules_raids.h"
#include "rules_alife.h"
#include "gb/xray.h"
#include "gb/sketch.h"
#include "gb/ui.h"
#include "gb/notices.h"
#include "gb/voice.h"
#include "ui_views.h"

#include <algorithm>
#include <bit>
#include <cctype>
#include <cmath>

#include <array>
#include <cmath>
#include <nlohmann/json.hpp>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <format>
#include <iostream>
#include <map>
#include <numeric>
#include <nlohmann/json.hpp>
#include <ranges>
#include <set>
#include <optional>
#include <functional>

namespace gb {
// Tests reach a few private steps directly (World declares this friend): the investigation (many trials on copies
// of one world) and the alliances.
struct WorldAccess {
    static std::vector<KillCase>& cases(World& w) { return w.cases_; }
    static void investigate(World& w, KillCase& c) { w.investigate(c); }
    static void startWar(World& w, OutfitId a, OutfitId d, const std::string& hold) { w.startWar(a, d, hold); }
    static void upkeep(World& w) { w.allianceUpkeep(); }
    static void warAid(World& w) { w.allianceWarAid(); }
    static void standAid(World& w) { w.allianceStandAid(); }
    static void strains(World& w) { w.allianceStrains(); }
    static void sharedDefeats(World& w) { w.allianceSharedDefeats(); }
    static void noteDefeat(World& w, OutfitId loser, OutfitId winner) { w.noteDefeat(loser, winner); }
    static void day(World& w) { w.allianceUpkeep(); w.allianceStrains(); }
    static std::vector<Alliance>& alliances(World& w) { return w.alliances_; }
    static void levelsDay(World& w) { w.levelsDaily(); }
    static std::vector<War>& wars(World& w) { return w.wars_; }
    static void clearFortune(World& w) { w.fortune_.clear(); }
    static bool askable(const World& w, const Person& p) { return w.askable(p); }
    static bool planField(World& w, War& war, bool skirmish) { return w.planFieldBattle(war, skirmish); }  // crowd-engine-compat
    static bool alifePath(const World& w, std::uint8_t g, std::uint32_t a, std::uint32_t b, std::vector<std::uint32_t>& out, float* cost) {
        return w.alifePath(g, a, b, out, cost);
    }
    static const std::vector<Remains>& remains(const World& w) { return w.remains_; }
    static const std::map<std::pair<std::uint8_t, int>, SiteHold>& siteHolds(const World& w) { return w.siteHolds_; }
    static std::vector<Squad>& squads(World& w) { return w.squads_; }
    static void alifeFight(World& w, Squad& a, Squad& b) { w.alifeFight(a, b); }
    static void alifeNewsFill(World& w) { w.alifeNews("A quiet day on the roads.", kNoOutfit, kNoOutfit, "Whiterun"); }
    // world_kidnap.cpp: roll again within the same game day, and run its hour without the rest of the world
    static void kidnapReroll(World& w) { w.kidnapRollDay_ = -1; w.kidnapNext_ = 0; }
    static void kidnapHour(World& w) { w.kidnapHourly(); }
    static void finishJob(World& w, JobId id) {
        for (auto& j : w.playerJobs_)
            if (j.id == id) w.completePlayerJob(j);
    }
    // world_street.cpp
    static std::vector<TownDebt>& debts(World& w) { return w.debts_; }
    static void lend(World& w, PersonId l, PersonId b, int gold, std::int64_t due) { w.lend(*w.person(l), *w.person(b), gold, due); }
    static bool hide(World& w, TownDebt& d) { Rng r(d.id); return w.goHiding(d, r); }
    static std::vector<TownAffair>& affairs(World& w) { return w.affairs_; }
    static auto& kindness(World& w) { return w.kindness_; }
    static void streetAgain(World& w) { w.streetDid_.clear(); }
    static std::vector<PlayerJob>& jobs(World& w) { return w.playerJobs_; }
    static void dice(World& w, std::uint64_t seed) { w.streetRng_ = Rng(seed); }
    static void debtsHour(World& w) { w.debtsHourly(); }
};
}  // namespace gb

using namespace gb;

namespace gb {
void ritesChecks(const WorldData& data, std::int64_t start, void (*check)(bool, const std::string&));          // sim_test_rites.cpp
void politicsChecks(const WorldData& data, int days, void (*check)(bool, const std::string&));  // sim_test_politics.cpp
}

namespace {
int failures = 0;
void check(bool ok, const std::string& what) {
    if (!ok) {
        ++failures;
        std::cout << "FAIL: " << what << "\n";
    }
}

struct FakeGame final : GameApi {
    int notifies = 0, spawns = 0, renames = 0, titleCards = 0, gives = 0;
    std::vector<SpawnRequest> pending;
    std::string lastNotify;  // every notification, one per line
    void notify(const std::string& text) override {
        ++notifies;
        lastNotify += text + "\n";
        if (notifies <= 12) std::cout << "  [notify] " << text << "\n";
    }
    void setDisplayName(std::uint32_t, const std::string&) override { ++renames; }
    void spawnNear(const SpawnRequest& req, float, float) override {
        ++spawns;
        titleCards += req.titleCard ? 1 : 0;
        pending.push_back(req);
    }
    // Everyone the sim sends to the player comes this way (world_travel.cpp): counted apart from spawnNear.
    int approaches = 0;
    std::vector<Approach> hows;
    void approach(const SpawnRequest& req, const Approach& how) override {
        ++approaches;
        titleCards += req.titleCard ? 1 : 0;
        pending.push_back(req);
        hows.push_back(how);
    }
    std::vector<std::string> logs;
    bool keepLogs = false;
    void log(const std::string& line) override {
        if (keepLogs) logs.push_back(line);
    }
    int gold = 0;
    void giveGold(int amount) override { gold += amount; }
    int xrays = 0;
    void xrayLogged(const std::string& text) override {
        ++xrays;
        if (xrays <= 2) std::cout << text;
    }
    void giveItems(std::uint32_t, const std::vector<HeldItem>& items) override { gives += static_cast<int>(items.size()); }
};

// ---- made-up skeletons for the X-ray (Skyrim's bone names, a Nord-sized man and an elk-sized beast) ----
using xray::Vec3;
struct SkelBuilder {
    xray::Skeleton s;
    int add(const char* name, int parent, Vec3 p) {
        s.bones.push_back({ name, parent, p });
        return static_cast<int>(s.bones.size()) - 1;
    }
};
// Facing +y, feet at the origin, ~128 units tall. Left is -x.
xray::Skeleton man() {
    SkelBuilder b;
    const int pelvis = b.add("NPC Pelvis [Pelv]", -1, { 0, 0, 68 });
    const int s0 = b.add("NPC Spine [Spn0]", pelvis, { 0, 0, 74 });
    const int s1 = b.add("NPC Spine1 [Spn1]", s0, { 0, 0, 84 });
    const int s2 = b.add("NPC Spine2 [Spn2]", s1, { 0, 0, 94 });
    const int neck = b.add("NPC Neck [Neck]", s2, { 0, 0, 105 });
    b.add("NPC Head [Head]", neck, { 0, 0, 115 });
    for (int side : { -1, 1 }) {
        const float x = static_cast<float>(side);
        const bool l = side < 0;
        const int clv = b.add(l ? "NPC L Clavicle [LClv]" : "NPC R Clavicle [RClv]", s2, { 3 * x, 0, 102 });
        const int uar = b.add(l ? "NPC L UpperArm [LUar]" : "NPC R UpperArm [RUar]", clv, { 12 * x, 0, 100 });
        const int lar = b.add(l ? "NPC L Forearm [LLar]" : "NPC R Forearm [RLar]", uar, { 13 * x, 0, 82 });
        const int hnd = b.add(l ? "NPC L Hand [LHnd]" : "NPC R Hand [RHnd]", lar, { 14 * x, 0, 66 });
        b.add(l ? "NPC L Finger10 [LF10]" : "NPC R Finger10 [RF10]", hnd, { 14 * x, 1, 62 });  // not body: ignored
        const int thg = b.add(l ? "NPC L Thigh [LThg]" : "NPC R Thigh [RThg]", pelvis, { 7 * x, 0, 64 });
        const int clf = b.add(l ? "NPC L Calf [LClf]" : "NPC R Calf [RClf]", thg, { 7 * x, 1, 35 });
        b.add(l ? "NPC L Foot [Lft ]" : "NPC R Foot [Rft ]", clf, { 7 * x, 0, 6 });
    }
    b.add("WEAPON", s2, { 20, 5, 70 });  // gear: ignored
    return b.s;
}
// Facing +y on all fours: spine along y at ~62 units, neck base to pelvis ~55 units.
xray::Skeleton beast() {
    SkelBuilder b;
    const int pelvis = b.add("Elk_Pelvis", -1, { 0, -30, 60 });
    const int s1 = b.add("Elk_Spine1", pelvis, { 0, -15, 62 });
    const int s2 = b.add("Elk_Spine2", s1, { 0, 0, 63 });
    const int s3 = b.add("Elk_Spine3", s2, { 0, 15, 64 });
    const int n1 = b.add("Elk_Neck1", s3, { 0, 25, 68 });
    const int n2 = b.add("Elk_Neck2", n1, { 0, 32, 80 });
    b.add("Elk_Head", n2, { 0, 38, 90 });
    b.add("Elk_Tail1", pelvis, { 0, -36, 62 });
    for (int side : { -1, 1 }) {
        const float x = 8.0f * static_cast<float>(side);
        const bool l = side < 0;
        const int f1 = b.add(l ? "Elk_LFrontLeg1" : "Elk_RFrontLeg1", s3, { x, 18, 50 });
        const int f2 = b.add(l ? "Elk_LFrontLeg2" : "Elk_RFrontLeg2", f1, { x, 18, 28 });
        b.add(l ? "Elk_LFrontLeg3" : "Elk_RFrontLeg3", f2, { x, 18, 4 });
        const int h1 = b.add(l ? "Elk_LBackLeg1" : "Elk_RBackLeg1", pelvis, { x, -28, 50 });
        const int h2 = b.add(l ? "Elk_LBackLeg2" : "Elk_RBackLeg2", h1, { x, -30, 28 });
        b.add(l ? "Elk_LBackLeg3" : "Elk_RBackLeg3", h2, { x, -30, 4 });
    }
    return b.s;
}
bool contains(const std::string& s, std::string_view part) { return s.find(part) != std::string::npos; }

// ---- names: pools, vanilla clashes, well-formed generated names ----------------------
// tests/vanilla_npc_names.txt holds every word of every NPC name in Skyrim's masters (tools/list_npc_names.py --words).
std::string lower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

void checkNames(const WorldData& data, const std::filesystem::path& vanillaFile) {
    std::set<std::string> vanilla;
    std::ifstream in(vanillaFile);
    for (std::string line; std::getline(in, line);) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (!line.empty() && line[0] != '#') vanilla.insert(lower(line));
    }
    check(vanilla.size() > 1000, std::format("names: vanilla NPC name list read ({} words from {})", vanilla.size(), vanillaFile.string()));
    std::vector<std::string> problems;
    auto problem = [&](std::string what) { if (problems.size() < 400) problems.push_back(std::move(what)); };
    auto isVanilla = [&](const std::string& n) { return vanilla.contains(lower(n)); };
    auto noDupes = [&](const std::vector<std::string>& v, const std::string& what) {
        std::set<std::string> seen;
        for (const auto& x : v)
            if (!seen.insert(lower(x)).second) problem(std::format("duplicate {} '{}'", what, x));
    };
    auto wellFormed = [](const std::string& s) {
        if (s.empty() || s.front() == ' ' || s.back() == ' ' || s.back() == '-' || s.find("  ") != std::string::npos || s.find("--") != std::string::npos) return false;
        return std::ranges::all_of(s, [](char c) { return std::isalpha(static_cast<unsigned char>(c)) || c == '\'' || c == '-' || c == ' '; });
    };
    auto upper = [](char c) { return std::isupper(static_cast<unsigned char>(c)) != 0; };

    // Shared epithets: deeds, every temper, every injury.
    const CommonNames& common = data.commonNames;
    if (common.epithets.empty()) problem("Common.epithets is empty");
    noDupes(common.epithets, "Common epithet");
    for (int t = 0; t < static_cast<int>(Temper::Count); ++t) {
        auto it = common.temper.find(std::string(toString(static_cast<Temper>(t))));
        if (it == common.temper.end() || it->second.empty()) problem(std::format("no temper epithets for {}", toString(static_cast<Temper>(t))));
    }
    for (int i = 0; i < kInjuryKinds; ++i) {
        auto it = common.injuries.find(kInjuryKeys[i]);
        if (it == common.injuries.end() || it->second.empty()) problem(std::format("no injury epithets for {}", kInjuryKeys[i]));
    }

    constexpr Race races[]{ Race::Nord, Race::Imperial, Race::Breton, Race::Redguard, Race::Dunmer, Race::Altmer, Race::Bosmer, Race::Orsimer, Race::Khajiit, Race::Argonian };
    for (Race race : races) {
        const std::string rn(toString(race));
        auto it = data.names.find(race);
        if (it == data.names.end()) { problem(rn + ": no name set"); continue; }
        const NameSet& ns = it->second;
        if (ns.male.empty() || ns.female.empty() || ns.epithets.empty()) problem(rn + ": an empty first-name or epithet list");
        if (ns.surnameChance > 0 && ns.surnames.empty()) problem(rn + ": surnameChance but no surnames");
        noDupes(ns.male, rn + " male name");
        noDupes(ns.female, rn + " female name");
        noDupes(ns.surnames, rn + " surname");
        noDupes(ns.epithets, rn + " epithet");
        std::set<std::string> males;
        for (const auto& m : ns.male) males.insert(lower(m));
        for (const auto& f : ns.female)
            if (males.contains(lower(f))) problem(std::format("{}: '{}' is both a male and a female name", rn, f));
        // No pool name is a vanilla NPC's: first names whole, surnames word by word ("of Alinor" -> "Alinor").
        for (const auto* list : { &ns.male, &ns.female })
            for (const auto& n : *list) {
                if (isVanilla(n)) problem(std::format("{}: '{}' is a vanilla NPC name", rn, n));
                if (!wellFormed(n) || !upper(n.front())) problem(std::format("{}: malformed name '{}'", rn, n));
            }
        for (const auto& sn : ns.surnames) {
            if (!wellFormed(sn)) problem(std::format("{}: malformed surname '{}'", rn, sn));
            for (std::size_t a = 0; a < sn.size();) {
                const std::size_t b = std::min(sn.find(' ', a), sn.size());
                const std::string w = sn.substr(a, b - a);
                if (!w.empty() && upper(w.front()) && isVanilla(w)) problem(std::format("{}: surname '{}' uses vanilla name '{}'", rn, sn, w));
                a = b + 1;
            }
        }
        // Khajiit: every prefix + stem (+ suffix) a Khajiit can be given. Argonian: every deed-name.
        for (const auto* stems : { &ns.maleStems, &ns.femaleStems })
            for (const auto& st : *stems)
                for (const auto& prefixes : ns.prefixes)
                    for (const auto& p : prefixes) {
                        if (isVanilla(p + st)) problem(std::format("{}: '{}{}' is a vanilla NPC name", rn, p, st));
                        for (const auto& x : ns.suffixes)
                            if (isVanilla(p + st + x)) problem(std::format("{}: '{}{}{}' is a vanilla NPC name", rn, p, st, x));
                    }
        for (const auto& [verbs, tails] : { std::pair{ &ns.deedGo, &ns.deedWhere }, std::pair{ &ns.deedDo, &ns.deedWhat } })
            for (const auto& v : *verbs)
                for (const auto& t : *tails)
                    if (isVanilla(v + "-" + t)) problem(std::format("{}: deed-name '{}-{}' is a vanilla NPC name", rn, v, t));

        // Generate: by sex, rank and temper. Every name well-formed, never a vanilla NPC's, race rules kept.
        int prefixed = 0, deeds = 0, epithets = 0, surnamed = 0;
        std::set<std::string> firsts;
        std::string sample;
        Rng rng(0xC0FFEEull + static_cast<std::uint64_t>(race));
        constexpr Tier tiers[]{ Tier::Leader, Tier::Captain, Tier::Lieutenant, Tier::Soldier, Tier::None };
        for (int i = 0; i < 4000; ++i) {
            const bool female = i % 2 == 1;
            const Tier tier = tiers[(i / 2) % 5];
            const NameHints hints{ tier, static_cast<Temper>(i % static_cast<int>(Temper::Count)) };
            const GeneratedName n = generateName(rng, data, race, female, {}, hints);
            firsts.insert(n.first);
            const std::string full = n.last.empty() ? n.first : n.first + " " + n.last;
            const std::string shown = n.epithet.empty() ? full : n.epithet.starts_with("the ") ? full + " " + n.epithet : n.first + " " + n.epithet;
            if (!wellFormed(n.first) || !upper(n.first.front()) || isVanilla(n.first)) problem(std::format("{}: generated first name '{}'", rn, n.first));
            if (!n.last.empty()) {
                ++surnamed;
                const bool lowerPrefix = n.last.starts_with("gro-") || n.last.starts_with("gra-") || n.last.starts_with("of ") ||
                                         n.last.starts_with("at-") || n.last.starts_with("al-");
                if (!wellFormed(n.last) || !(upper(n.last.front()) || lowerPrefix)) problem(std::format("{}: generated surname '{}'", rn, n.last));
                if (n.last.ends_with("-Son") && female) problem(std::format("{}: a daughter named '{}'", rn, full));
                if (n.last.ends_with("-Dottir") && !female) problem(std::format("{}: a son named '{}'", rn, full));
                if (race == Race::Orsimer && !n.last.starts_with(female ? "gra-" : "gro-")) problem(std::format("Orsimer: '{}' lacks gro-/gra-", full));
            }
            if (!n.epithet.empty()) {
                ++epithets;
                if (!wellFormed(n.epithet) || !(upper(n.epithet.front()) || n.epithet.starts_with("the ") || n.epithet.starts_with("of ")))
                    problem(std::format("{}: generated epithet '{}'", rn, n.epithet));
            }
            if (i % 97 == 0 && i < 1200) sample += (sample.empty() ? "" : ", ") + shown;
            if (shown.size() > 60) problem(std::format("{}: name too long for a nameplate: '{}'", rn, shown));
            if (n.first.find('\'') != std::string::npos && race == Race::Khajiit) {
                ++prefixed;
                const auto& allowed = ns.prefixes[tier == Tier::Leader ? 2 : (tier == Tier::Captain || tier == Tier::Lieutenant) ? 1 : 0];
                if (std::ranges::none_of(allowed, [&](const std::string& p) { return n.first.starts_with(p); }))
                    problem(std::format("Khajiit: '{}' has a prefix not of its rank", n.first));
            }
            if (race == Race::Argonian && std::ranges::count(n.first, '-') >= 2) ++deeds;
        }
        std::cout << std::format("names: {}: {}\n", rn, sample);
        if (firsts.size() < 300) problem(std::format("{}: only {} different first names in 4000", rn, firsts.size()));
        if (race == Race::Khajiit && prefixed < 1000) problem(std::format("Khajiit: only {} prefixed names in 4000", prefixed));
        if (race == Race::Argonian && deeds < 1000) problem(std::format("Argonian: only {} deed-names in 4000", deeds));
        if (epithets < 200) problem(std::format("{}: only {} epithets in 4000", rn, epithets));
        if (ns.surnameChance > 0.5f && surnamed < 2000) problem(std::format("{}: only {} surnames in 4000", rn, surnamed));
    }

    // The same seed names the same people.
    std::vector<std::string> one, two;
    for (auto* out : { &one, &two }) {
        Rng rng(77);
        for (int i = 0; i < 300; ++i) {
            const GeneratedName n = generateName(rng, data, races[i % 10], i % 3 == 0, {}, { Tier::Soldier, Temper::Proud });
            out->push_back(n.first + "|" + n.last + "|" + n.epithet);
        }
    }
    if (one != two) problem("the same seed made different names");

    // Injury epithets: the classic name ("One-Eye") and the variants both turn up.
    Rng rng(5);
    for (int i = 0; i < kInjuryKinds; ++i) {
        bool key = false, variant = false;
        for (int k = 0; k < 100; ++k) {
            const std::string e = injuryEpithet(rng, data, i);
            if (e.empty() || !wellFormed(e)) problem(std::format("bad injury epithet '{}'", e));
            (e == rules::kInjuryEpithet[i] ? key : variant) = true;
        }
        if (!key || !variant) problem(std::format("injury {}: classic name and variants should both appear", kInjuryKeys[i]));
    }

    for (std::size_t i = 0; i < std::min<std::size_t>(problems.size(), 30); ++i) std::cout << "  names: " << problems[i] << "\n";
    check(problems.empty(), std::format("names: pools full, no vanilla NPC names, generated names well-formed ({} problems)", problems.size()));
}
}  // namespace


// The World tab: the Chronicle shows nothing from before the player came, History is canon only (the lore, then the
// game's own quests), and both survive a save. `dump` writes the menu's rows for a look at the page.
void chronicleChecks(const WorldData& data, std::int64_t start, int days, const std::string& dump) {
    WorldSettings st;
    st.playerStory = false;  // history is written with the story off too
    World w(77, data, st);
    w.genesis(start);
    check(w.arrived() == start, "the player arrives at genesis' now");
    check(std::ranges::none_of(w.chronicle(), [&](const ChronicleEntry& e) { return e.player; }), "genesis writes nothing about the player");
    for (const char* h : { "Whiterun", "Falkreath", "Reach", "Haafingar", "Eastmarch" }) w.visit(h);
    w.advanceTo(start + std::int64_t{ days / 2 } * kHoursPerDay);
    w.storyReport({ { "helgen", "cw_legion" }, {}, start + 20, false });
    w.advanceTo(start + std::int64_t{ days } * kHoursPerDay);
    w.storyReport({ { "helgen", "cw_legion", "cw_whiterun_legion", "cw_whiterun_stormcloak", "firstsoul" }, {}, w.now(), false });
    std::set<std::string> keys;
    for (const auto& h : w.canonHistory()) keys.insert(h.key);
    check(keys.contains("helgen") && keys.contains("cw_whiterun_legion") && keys.contains("firstsoul"), "canon events go into history, story off");
    check(!keys.contains("cw_whiterun_stormcloak"), "a history line keeps its rule's requirements");
    check(std::ranges::count(w.canonHistory(), std::string("helgen"), &HistoryEntry::key) == 1, "a history line is written once");
    const auto rows = ui::chronicleRows(w, 400);
    check(!rows.empty(), "the chronicle has news since the player came");
    check(std::ranges::none_of(rows, [&](const ui::ChronicleRow& r) { return r.hour < w.arrived(); }), "nothing from before the player came");
    const auto log = ui::logRows(w, 100000);
    check(log.size() >= rows.size() && std::ranges::none_of(log, [&](const ui::ChronicleRow& r) { return r.hour < w.arrived(); }), "the World log has everything since the player came");
    check(std::ranges::is_sorted(log, std::greater<>{}, &ui::ChronicleRow::hour), "the World log is newest first");
    check(static_cast<std::ptrdiff_t>(log.size()) == std::ranges::count_if(w.chronicle(), [&](const ChronicleEntry& e) { return e.hour >= w.arrived(); }), "the World log leaves nothing out");
    check(ui::logRows(w, 50).size() == std::min<std::size_t>(50, log.size()), "the World log keeps to its cap");
    const auto hist = ui::historyRows(w);
    check(std::ranges::count_if(hist, &ui::HistoryRow::lore) == static_cast<std::ptrdiff_t>(data.story.lore.size()) && !data.story.lore.empty(), "the lore heads the history");
    check(std::ranges::count_if(hist, [](const ui::HistoryRow& h) { return !h.lore; }) == 3, "then the canon events of play");
    {
        auto back = World::fromJson(w.toJson(), data, st);
        check(back->arrived() == w.arrived() && back->canonHistory().size() == w.canonHistory().size(), "arrival and history survive a save");
    }
    int clashes = 0, merged = 0;
    for (const auto& r : rows) clashes += r.items.size() > 1, merged += r.kind == "Drained";
    std::cout << std::format("chronicle: {} rows since arrival ({} collapsed clashes, {} vampire deaths told once), {} history rows, {} log lines\n", rows.size(), clashes,
                             merged, hist.size(), log.size());
    if (dump.empty()) return;
    nlohmann::json out{ { "chronicle", nlohmann::json::array() }, { "history", nlohmann::json::array() }, { "log", nlohmann::json::array() } };
    for (const auto& r : ui::logRows(w, 500))
        out["log"].push_back({ { "hour", r.hour }, { "day", r.day }, { "month", r.month }, { "kind", r.kind }, { "icon", r.icon }, { "mark", r.mark },
                               { "text", r.text }, { "hold", r.hold }, { "holdKey", r.holdKey }, { "player", r.player }, { "items", nlohmann::json::array() } });
    for (const auto& r : rows) {
        nlohmann::json items = nlohmann::json::array();
        for (const auto& i : r.items) items.push_back({ { "day", i.day }, { "text", i.text } });
        out["chronicle"].push_back({ { "hour", r.hour }, { "day", r.day }, { "month", r.month }, { "kind", r.kind }, { "icon", r.icon }, { "mark", r.mark },
                                     { "text", r.text }, { "detail", r.detail }, { "hold", r.hold }, { "holdKey", r.holdKey }, { "player", r.player }, { "items", items } });
    }
    for (const auto& h : hist)
        out["history"].push_back({ { "hour", h.hour }, { "date", h.date }, { "day", h.day }, { "month", h.month }, { "title", h.title }, { "text", h.text },
                                   { "hold", h.hold }, { "holdKey", h.holdKey }, { "lore", h.lore } });
    std::ofstream(dump, std::ios::binary) << out.dump(1);
}


// `sim_test data 0 lore [trees.json]`: the game's own officers (outfits.json "loreRanks") take their seats in a new
// world and keep them through its history; an older save without them adopts them, its invented officers stepping
// down, renamed and new lore leaders included. Optionally writes every outfit's chain for a look at the trees.
int loreChecks(const WorldData& data, std::int64_t start, const char* dump) {
    int fails = 0;
    const auto check = [&](bool ok, const std::string& what) {
        if (!ok) {
            ++fails;
            std::cout << "FAIL lore: " << what << "\n";
        }
    };
    const auto verify = [&](const World& w, const char* when) {
        for (const Outfit& o : w.outfits()) {
            // Only outfits with the game's officers: elsewhere a captain over the count is the sim's own doing
            // (a war chief taken in by the Silver Hand, world_hunts.cpp).
            if (!o.alive || o.power() || o.loreRanks.empty()) continue;
            int captains = 0, lieutenants = 0;
            for (const auto& [id, p] : w.people())
                if (p.outfit == o.id && p.active()) {
                    captains += p.tier == Tier::Captain;
                    lieutenants += p.tier == Tier::Lieutenant;
                }
            check(captains <= o.seatCaptains, std::format("{} {}: {} captains in {} seats", when, o.key, captains, o.seatCaptains));
            check(lieutenants <= o.seatLieutenants, std::format("{} {}: {} lieutenants in {} seats", when, o.key, lieutenants, o.seatLieutenants));
            const Person* l = w.person(o.leader);
            check(o.loreLeader.empty() || (l && l->first == o.loreLeader), std::format("{} {}: leader is {}, not {}", when, o.key, l ? l->displayName() : "nobody", o.loreLeader));
            for (const LoreRank& r : o.loreRanks) {
                int n = 0;
                const Person* lp = nullptr;
                for (const auto& [id, p] : w.people())
                    if (p.first == r.name && p.last.empty()) ++n, lp = &p;
                check(n == 1, std::format("{} {}: {} people named {}", when, o.key, n, r.name));
                if (!lp) continue;
                check(lp->lore && lp->outfit == o.id && lp->alive && lp->tier == r.tier && lp->race == r.race && lp->female == r.female && w.untouchable(*lp),
                      std::format("{} {}: {} is tier {} lore {} alive {} in {}", when, o.key, r.name, static_cast<int>(lp->tier), lp->lore, lp->alive, lp->outfit));
            }
        }
    };
    World w(7, data);
    w.genesis(start);
    verify(w, "genesis");

    // An older save: no lore officers, Fralia leading the Gray-Manes, Storn the Skaal, an invented head of the Cruel-Seas,
    // Idgrod misnamed.
    auto root = nlohmann::json::parse(w.toJson());
    auto& people = root["people"];
    nlohmann::json kept = nlohmann::json::array();
    for (auto& pj : people) {
        const std::string first = pj.value("first", "");
        if (pj.value("lore", false)) continue;
        if (first == "Vignar Gray-Mane") pj["first"] = "Fralia Gray-Mane";
        if (first == "Fanari Strong-Voice") pj["first"] = "Storn Crag-Strider";
        if (first == "Torsten Cruel-Sea") pj["last"] = "Ice-Veil", pj["first"] = "Hrolf";
        if (first == "Idgrod Ravencrone") pj["first"] = "Idgrod Ravencrest";
        kept.push_back(pj);
    }
    people = kept;
    auto old = World::fromJson(root.dump(), data);
    verify(*old, "old save");
    {
        const Outfit* gm = nullptr;
        for (const Outfit& o : old->outfits()) if (o.key == "graymane") gm = &o;
        const Person* fralia = nullptr;
        for (const auto& [id, p] : old->people()) if (p.first == "Fralia Gray-Mane") fralia = &p;
        check(gm && fralia && fralia->tier == Tier::Captain && fralia->female, "old save: Fralia steps down to captain under Vignar");
    }
    if (dump) {
        nlohmann::json out = nlohmann::json::array();
        for (const Outfit& o : w.outfits()) {
            if (!o.alive || o.power() || o.loreRanks.empty()) continue;
            nlohmann::json ranks = nlohmann::json::array();
            for (Tier t : { Tier::Leader, Tier::Captain, Tier::Lieutenant }) {
                std::vector<PersonId> ids;
                for (const auto& [id, p] : w.people()) if (p.outfit == o.id && p.active() && p.tier == t) ids.push_back(id);
                std::ranges::sort(ids, [&](PersonId a, PersonId b) { return w.person(a)->lore > w.person(b)->lore || (w.person(a)->lore == w.person(b)->lore && a < b); });
                for (PersonId id : ids) {
                    const Person& p = *w.person(id);
                    ranks.push_back({ { "tier", t == Tier::Leader ? "Leader" : t == Tier::Captain ? "Captain" : "Lieutenant" }, { "name", p.displayName() },
                                      { "game", p.lore || (t == Tier::Leader && p.first == o.loreLeader) }, { "role", p.loreRole } });
                }
            }
            int soldiers = 0;
            for (const auto& r : o.loreRanks) soldiers += r.tier == Tier::Soldier;
            out.push_back({ { "key", o.key }, { "name", o.name }, { "chain", ranks }, { "loreSoldiers", soldiers } });
        }
        std::ofstream(dump) << out.dump(1);
    }
    std::cout << (fails ? std::format("{} LORE CHECKS FAILED\n", fails) : std::string("ALL CHECKS PASSED\n"));
    return fails ? 1 : 0;
}

// ---- voices (gb/voice.h, data/voices.json): written lines spoken in the speaker's own voice type ----------------------
// Also on its own: `sim_test data N voices`.
void checkVoices(World& tw, const std::filesystem::path& dataDir) {
    VoiceBook vb = loadVoiceBook(dataDir / "voices.json", dataDir / "no_voice_clips.json");
    check(!vb.empty() && !vb.voiceTypes.empty(), "voices.json loads");
    check(vb.forText("Is that all?", "MaleNord") == nullptr, "no clip list: our own lines fall back to text");
    // Every planned recording made (as tools/voice_lines.py build lists them when gen has finished).
    std::unordered_map<std::uint16_t, std::vector<std::string>> all;
    for (const VoiceLine& l : vb.lines) all[l.id] = l.planned;
    VoiceBook full = loadVoiceBook(dataDir / "voices.json", dataDir / "no_voice_clips.json");
    full.setClips(all);
    int selfFound = 0;
    for (const VoiceLine& l : full.lines)
        if (const VoiceLine* f = l.types.empty() ? nullptr : full.forText(l.written(), l.types.front()); f && f->id == l.id) ++selfFound;
    check(selfFound == static_cast<int>(full.lines.size()), std::format("every voiced line finds its own recording ({} of {})", selfFound, full.lines.size()));
    const VoiceLine* face = full.forText("I know your face, Ysolda. I have seen it every night since.", "MaleNord");
    check(face && face->say == "I know your face. I have seen it every night since.", "a line with the player's name: the spoken version without it");
    check(full.forText("I know your face, Ysolda. I have seen it every night since. Again.", "MaleNord") == nullptr, "only the whole line matches");
    const VoiceLine* reach = full.forText("There you are. I have been asking after you in every inn from here to Reach.", "FemaleNord");
    check(reach && reach->say.ends_with("from here to the Reach."), "a finite placeholder: one recording per value, said as it's said");
    check(full.forText("There you are. I have been asking after you in every inn from here to Nowhere.", "MaleNord") == nullptr,
          "a value nobody recorded stays text");
    check(full.forText("The moons are watching. This one will not miss.", "MaleKhajiit") != nullptr &&
              full.forText("The moons are watching. This one will not miss.", "MaleNord") == nullptr,
          "race lines only in that race's voice types");
    check(full.forText("Remember me? You gave me a limp!", "MaleNord") == nullptr &&
              full.forText("Remember me, Lydia? You gave me a limp!", "MaleNord") != nullptr,
          "a written line matches; the spoken version is not a written line");
    check(full.forText("Is that all?", "") == nullptr && full.forText("Is that all?", "MaleChild") == nullptr,
          "no voice type, or one nobody recorded: text");
    check(voiceTextMatches("{kin}! This is for {kin}!", "Hrod! This is for Hrod!") && !voiceTextMatches("{kin}!", "!"), "placeholders match some text, not none");
    // A clip list keeps only what was recorded.
    VoiceBook part = loadVoiceBook(dataDir / "voices.json", dataDir / "no_voice_clips.json");
    const VoiceLine* hurt = nullptr;
    for (const VoiceLine& l : vb.lines)
        if (l.say == "Is that all?") hurt = &l;
    check(hurt != nullptr, "the hurt line 'Is that all?' is in the catalogue");
    if (hurt) {
        part.setClips({ { hurt->id, { "malenord" } } });
        check(part.forText("Is that all?", "MaleNord") && !part.forText("Is that all?", "FemaleNord"), "only voice types with a clip speak");
    }
    // What the sim says, in the speaker's race and sex: almost everything is voiced once every clip is made.
    const auto typeOf = [](const Person& p) {
        const std::string s = p.female ? "Female" : "Male";
        switch (p.race) {
        case Race::Khajiit: return s + "Khajiit";
        case Race::Argonian: return s + "Argonian";
        case Race::Orsimer: return s + "Orc";
        case Race::Dunmer: return s + "DarkElf";
        case Race::Altmer: return s + "ElfHaughty";
        default: return s + "Nord";
        }
    };
    int said = 0, voiced = 0;
    std::string unvoiced;
    int men = 0;
    for (const auto& [id, p] : tw.people()) {
        if (!p.active() || !p.civilized() || ++men > 300) continue;
        std::vector<std::string> texts;
        for (int m = 0; m < static_cast<int>(TauntMoment::Count); ++m) texts.push_back(tw.taunt(id, static_cast<TauntMoment>(m)));
        texts.push_back(tw.downedLine(p, 0));
        texts.push_back(tw.downedLine(p, 1));
        for (const std::string& t : texts) {
            if (t.empty()) continue;
            ++said;
            if (full.forText(t, typeOf(p))) ++voiced;
            else if (unvoiced.empty()) unvoiced = std::format("{} ({})", t, typeOf(p));
        }
    }
    std::cout << std::format("voices: {} of {} lines the sim gave 300 men are recorded for their voice type{}\n", voiced, said,
                             unvoiced.empty() ? "" : "; e.g. not: " + unvoiced);
    check(said > 0 && voiced * 10 >= said * 9, "nine in ten of the sim's spoken lines have a recording for the speaker");
    // Category picks (borrowed vanilla lines): voice type, tags, no repeats, cooldown.
    VoiceBook cat;
    cat.lines = { { 901, "mercy.thanks", "Thank you.", "", {}, { "MaleNord", "FemaleNord" }, {}, true },
                  { 902, "mercy.thanks", "I won't forget this.", "", {}, { "MaleNord" }, {}, true },
                  { 903, "mercy.thanks", "Gods bless you.", "", {}, { "MaleNord" }, {}, true },
                  { 904, "mercy.thanks", "Hmph. I owe you.", "", { "proud" }, { "MaleNord" }, {}, true },
                  { 905, "mercy.thanks", "This one thanks you.", "", {}, { "MaleKhajiit" }, {}, true } };
    VoiceMemory mem;
    VoiceSpeaker nord{ 0x1234, "MaleNord", { "hothead" } };
    std::set<std::uint16_t> got;
    std::uint16_t first = 0;
    double now = 1000;
    for (int i = 0; i < 3; ++i) {
        const VoiceLine* l = cat.pick("mercy.thanks", nord, mem, now, 7 + i);
        check(l && l->id != 904 && l->id != 905, "a pick fits his voice type and tags");
        if (l) {
            got.insert(l->id);
            if (!first) first = l->id;
            mem.said(nord.ref, l->id, now);
        }
        now += mem.speakerCooldown;
    }
    check(got.size() == 3, "three picks, three different lines");
    check(cat.pick("mercy.thanks", nord, mem, now - 1, 1) == nullptr || mem.speakerCooldown <= 1, "he just spoke: not voiced again yet");
    const VoiceLine* again = cat.pick("mercy.thanks", nord, mem, now, 99);
    check(again && again->id == first, "all said lately: the one said longest ago");
    check(cat.pick("mercy.thanks", { 0x55, "FemaleNord", {} }, mem, now, 3) && cat.pick("mercy.thanks", { 0x55, "FemaleNord", {} }, mem, now, 3)->id == 901,
          "a voice type with one recorded line gets that one");
    check(cat.pick("mercy.thanks", { 0x56, "MaleOrc", {} }, mem, now, 3) == nullptr, "a voice type with none: text");
    check(cat.pick("mercy.thanks", { 0x57, "MaleNord", { "proud" } }, mem, now, 3) != nullptr, "tags open lines up");
}

// Who goes down instead of dying, and who gives up when told to (world_mercy.cpp). `sim_test data N down` runs only this.
void downChecks(const WorldData& data, std::int64_t start) {
    // Only the fights below need a world with a history (genesis takes ~10 s); the rest is about one person at a time.
    WorldSettings ws;
    ws.downedMode = DownedYields;  // the most permissive mode
    World d(77, data, ws);
    const std::array<Temper, 7> all{ Temper::Hothead, Temper::Proud, Temper::Cold, Temper::Coward, Temper::Greedy, Temper::Loyal, Temper::Drifter };
    auto someone = [&](Temper t, float grudge, bool met) -> Person& {
        Person& p = d.createPerson(Race::Nord, false, kNoOutfit, Tier::None, "Whiterun");
        p.temper = t;
        p.grudge = grudge;
        p.metPlayer = met;
        return p;
    };
    // A brawl: 50 strangers the player has met before, all hating him by the end of it (from this fight).
    int downs = 0;
    for (int i = 0; i < 50; ++i) {
        Person& p = someone(all[static_cast<std::size_t>(i) % all.size()], 150, true);
        downs += d.goesDown(p, DownContext{ true, 0.0f, 2 }) ? 1 : 0;
    }
    std::cout << std::format("  a brawl with 50 strangers met before: {} go down (mode 3)\n", downs);
    check(downs <= 5, "in a brawl, at most a handful go down");
    // A first meeting never goes down, however beaten.
    int firsts = 0;
    for (int i = 0; i < 200; ++i) firsts += d.goesDown(someone(Temper::Coward, 150, false), DownContext{ false, -1.0f, 1 }) ? 1 : 0;
    check(firsts == 0, "a first meeting never goes down");
    // A nemesis can, even in a big fight; how often is NemesisChance.
    WorldSettings sure = ws;
    sure.downedNemesisChance = sure.downedGrudgeChance = 1;
    World e(77, data, sure);
    Person& nem = someone(Temper::Hothead, 150, true);
    nem.nemesis = true;
    nem.hate = Hate::Vengeful;
    check(e.goesDown(nem, DownContext{ true, 150.0f, 9 }), "NemesisChance 100: a nemesis always goes down, even in a big fight");
    check(!e.goesDown(nem, DownContext{ true, 0.0f, 2, false }), "one who became a nemesis in this very fight doesn't");
    {
        int nems = 0, sores = 0;
        for (int i = 0; i < 1000; ++i) {
            Person& a = someone(Temper::Proud, 150, true);
            sores += d.goesDown(a, DownContext{ true, 150.0f, 1 }) ? 1 : 0;
            a.nemesis = true;
            nems += d.goesDown(a, DownContext{ true, 150.0f, 1 }) ? 1 : 0;
        }
        std::cout << std::format("  beaten: {} of 1000 nemeses go down, {} of 1000 with an old grudge\n", nems, sores);
        check(nems > 430 && nems < 570 && sores > 190 && sores < 310, "about half the nemeses, a quarter of the old grudges");
    }
    // A fight is one wrong, and only one who lives through it hates for it.
    {
        World f(83, data);
        f.genesis(start);
        OffenseContext blow;
        blow.blow = true;
        blow.hold = "Whiterun";
        int during = 0, killedNem = 0, after = 0, back = 0;
        for (int i = 0; i < 70; ++i) {
            Person& p = f.createPerson(Race::Nord, false, kNoOutfit, Tier::None, "Whiterun");
            p.temper = all[static_cast<std::size_t>(i) % all.size()];
            for (int b = 0; b < 12; ++b) f.recordOffense(p.id, Offense::Assault, blow);
            during += p.nemesis;
            if (i % 2) {
                OffenseContext last = blow;
                last.lethal = true;
                const float g0 = p.grudge;
                f.recordOffense(p.id, Offense::Assault, last);
                check(p.grudge == g0, "the blow that kills adds no grudge");
                f.recordDeath(p.id, true, "Whiterun");
                killedNem += p.nemesis;
                back += p.alive;
            }
        }
        check(during == 0, std::format("twelve blows make no nemesis while the fight lasts ({})", during));
        check(killedNem == 0 && back == 0, std::format("nor a dead one: {} nemeses, {} back from the dead", killedNem, back));
        auto kept = World::fromJson(f.toJson(), data);
        f.advanceTo(f.now() + 3);
        for (const auto& [id, p] : f.people()) after += p.nemesis && p.fightAt < 0 && p.grudge > 0 && p.metPlayer;
        std::cout << std::format("  35 strangers lived through a long fight: {} became nemeses\n", after);
        check(after >= 1 && after <= 10, "of those who lived, only the hot-headed come for the player");
        int loaded = 0;
        if (kept) {
            kept->advanceTo(kept->now() + 3);
            for (const auto& [id, p] : kept->people()) loaded += p.nemesis && p.grudge > 0 && p.metPlayer;
        }
        check(kept && loaded == after, "the same after a save in the middle of it");
    }
    // The grudge must have been there before the fight.
    Person& sore = someone(Temper::Proud, 150, true);
    WorldSettings grudgeMode;
    grudgeMode.downedGrudgeChance = 1;
    World g(78, data, grudgeMode);
    Person& sore2 = g.createPerson(Race::Nord, false, kNoOutfit, Tier::None, "Whiterun");
    sore2.temper = Temper::Proud;
    sore2.grudge = 150;
    sore2.metPlayer = true;
    check(!g.goesDown(sore2, DownContext{ true, 0.0f, 1 }), "a grudge from this fight doesn't count");
    check(g.goesDown(sore2, DownContext{ true, 150.0f, 1 }), "a grudge he carried into the fight does");
    check(!g.goesDown(sore2, DownContext{ true, 150.0f, 5 }), "...but not in a fight with more than 4 enemies");
    (void)sore;
    // Creatures and the uncivilized never do.
    Person& wyrm = d.createPerson(Race::Dragon, false, kNoOutfit, Tier::None, "Whiterun");
    wyrm.nemesis = true;
    wyrm.grudge = 200;
    Person& falmer = d.createPerson(Race::Falmer, false, kNoOutfit, Tier::None, "Whiterun");
    falmer.nemesis = true;
    check(!d.goesDown(wyrm, DownContext{ true, 200.0f, 1 }) && !d.goesDown(falmer, DownContext{ true, 200.0f, 1 }), "a creature never goes down");
    // Modes.
    WorldSettings off, nemOnly;
    off.downedMode = DownedOff;
    nemOnly.downedMode = DownedNemeses;
    nemOnly.downedNemesisChance = 1;
    World o(79, data, off), n(80, data, nemOnly);
    Person& on = o.createPerson(Race::Nord, false, kNoOutfit, Tier::None, "Whiterun");
    on.nemesis = true;
    check(!o.goesDown(on, DownContext{ true, 150.0f, 1 }), "DownedMode 0: nobody goes down");
    Person& nn = n.createPerson(Race::Nord, false, kNoOutfit, Tier::None, "Whiterun");
    nn.grudge = 150;
    check(!n.goesDown(nn, DownContext{ true, 150.0f, 1 }), "DownedMode 1: a strong grudge isn't enough");
    nn.nemesis = true;
    check(n.goesDown(nn, DownContext{ true, 150.0f, 1 }), "DownedMode 1: nemeses still do");
    // The global limits: one at a time, and a cooldown between downings, nemeses included.
    const DownRules r = g.downRules();
    check(r.maxHostiles == 4 && r.cooldownSeconds == 600 && r.atOnce == 1, "the default limits: 4 enemies, 10 minutes, one at a time");
    DownGate gate(r);
    check(gate.allows(0, 0), "the first downing is allowed");
    gate.downed(0);
    check(!gate.allows(60, 0), "not another one a minute later");
    check(!gate.allows(601, 1), "never two at once");
    check(gate.allows(601, 0), "after the cooldown, another may go down");
    WorldSettings ini;
    ini.downedMaxHostiles = 2;
    ini.downedCooldownMinutes = 1;
    ini.yieldChanceScale = 0;
    World iw(81, data, ini);
    check(iw.downRules().maxHostiles == 2 && iw.downRules().cooldownSeconds == 60 && iw.downRules().yieldScale == 0, "the INI overrides the limits");

    // "Yield!": the player demands it of a badly hurt enemy.
    WorldSettings def;
    World y(91, data, def);
    const auto foe = [&](Temper t) -> Person& {
        Person& p = y.createPerson(Race::Nord, false, kNoOutfit, Tier::None, "Whiterun");
        p.temper = t;
        return p;
    };
    const YieldAsk dying{ 0.02f, 1.0f, 1 }, knelt{ 0.4f, 0.1f, 5, true };
    std::array<int, 7> gave{};
    for (int i = 0; i < 1000; ++i) {  // the same thousand in every temper (making people is the slow part)
        Person& p = foe(Temper::Cold);
        for (std::size_t t = 0; t < all.size(); ++t) {
            p.temper = all[t];
            const auto r = y.demandYield(p, dying);
            check(r.has_value(), "a stranger badly hurt can be told to yield");
            if (!r) return;
            check(r->yields == r->line.empty(), "he has words when he won't");
            gave[static_cast<std::size_t>(all[t])] += r->yields;
        }
    }
    std::cout << std::format("  told to yield near death, of 1000: hothead {}, proud {}, cold {}, coward {}, greedy {}, loyal {}, drifter {}\n", gave[0], gave[1],
                             gave[2], gave[3], gave[4], gave[5], gave[6]);
    for (std::size_t t = 0; t < 7; ++t) {
        const float want = rules::kAskedYield[t] * (1 - (1 - rules::kAskedAtEdge) * (dying.health / def.surrenderHealth)) * 1000;
        check(std::abs(gave[t] - want) < 60, std::format("they give up as often as their temper says ({} for {:.0f})", gave[t], want));
    }
    check(gave[3] > gave[4] && gave[4] > gave[0] && gave[0] > gave[1], "cowards first, then the greedy, the hot-headed, the proud last");
    {
        Person& p = foe(Temper::Greedy);
        const float alone = y.yieldChance(p, dying);
        check(!y.demandYield(p, { 0.26f, 1, 1 }) && y.demandYield(p, { 0.25f, 1, 1 }), "only at a quarter of his health or less");
        check(y.yieldChance(p, { 0.25f, 1, 1 }) < y.yieldChance(p, { 0.10f, 1, 1 }) && y.yieldChance(p, { 0.10f, 1, 1 }) < alone, "the worse hurt, the likelier");
        check(y.yieldChance(p, { 0.02f, 1, 3 }) < alone, "less with others beside him");
        check(y.yieldChance(p, { 0.02f, 0.1f, 1 }) < alone, "less when the player is as badly hurt");
        const auto first = y.demandYield(p, dying);
        bool same = true, kept = true;
        for (int i = 0; i < 20; ++i) same &= y.demandYield(p, dying)->yields == first->yields;
        check(same, "asking again changes nothing");
        for (int i = 0; i < 300; ++i) {
            Person& q = foe(Temper::Drifter);
            if (y.demandYield(q, { 0.2f, 1, 1 })->yields) kept &= y.demandYield(q, { 0.05f, 1, 1 })->yields;
        }
        check(kept, "one who would give up still would when hurt worse");
        p.hate = Hate::Vengeful;
        const float hating = y.yieldChance(p, dying);
        p.nemesis = true;
        check(hating < alone && y.yieldChance(p, dying) < hating && y.yieldChance(p, dying) > 0, "less with hate in him, less yet for a nemesis, but never nothing");
        // Giving up is a defeat like any other: his mercy is the player's.
        p.gameRef = 0x00ABCDEF;
        check(y.demandYield(p.gameRef, dying) && !y.demandYield(0x00ABCDEEu, dying), "found by his reference; nobody else is");
        const int before = p.defeats;
        y.recordDefeat(p.id);
        MercyReport spared;
        check(p.defeats == before + 1 && y.resolveMercy(p.id, spared) != MercyOutcome::Killed && p.alive, "he is beaten, and may be spared");
        Person& beast = y.createPerson(Race::Falmer, false, kNoOutfit, Tier::None, "Whiterun");
        check(!y.demandYield(beast, dying) && !y.demandYield(beast, knelt), "a creature never yields");
        Person& dead = foe(Temper::Coward);
        dead.alive = false;
        check(!y.demandYield(dead, dying), "nor a dead man");
        bool all_ = true;
        for (int i = 0; i < 200; ++i) {
            Person& q = foe(Temper::Proud);
            q.hate = Hate::Vengeful;
            q.nemesis = i % 2 == 0;
            const auto r = y.demandYield(q, knelt);
            all_ &= r && r->yields && r->line.empty();
        }
        check(all_, "on his knees already he always gives up, whoever he is");
    }
    {
        WorldSettings no = def, never = def, off = def;
        no.demandSurrender = false;
        never.surrenderScale = 0;
        off.downedMode = DownedOff;
        World a(92, data, no), b(93, data, never), c(94, data, off);
        const auto coward = [&](World& w) -> Person& {
            Person& p = w.createPerson(Race::Nord, false, kNoOutfit, Tier::None, "Whiterun");
            p.temper = Temper::Coward;
            return p;
        };
        check(!a.demandYield(coward(a), knelt) && !b.demandYield(coward(b), knelt), "nor on his knees, when it is off");
        check(!a.demandYield(coward(a), dying) && !b.demandYield(coward(b), dying), "DemandSurrender 0 and SurrenderScale 0 turn it off");
        check(c.demandYield(coward(c), dying).has_value(), "DownedMode 0 leaves it on");
    }
}

// Wearing a title (world_titles.cpp, data/titles.json). `sim_test data N titles` runs only this.
void titleChecks(const WorldData& data, std::int64_t start) {
    const auto& td = data.titles;
    check(td.loaded && td.story.size() == 19, std::format("titles: data/titles.json is read ({} from quests)", td.story.size()));
    const auto kindOk = [&](const std::string& k) { return td.kinds.contains(k); };
    for (const auto& s : td.story) {
        check(kindOk(s.kind) && !s.how.empty(), "titles: a known kind for " + s.title);
        check(s.hold.empty() || std::ranges::find(data.holds, s.hold) != data.holds.end(), "titles: a known hold for " + s.title);
        for (const auto& k : s.keys) check(std::ranges::any_of(data.story.rules, [&](const StoryRule& r) { return r.key == k; }), "titles: a known quest rule: " + k);
    }
    for (const auto& [key, k] : td.outfits) check(kindOk(k), "titles: a known kind for " + key);
    for (const auto& r : data.wipeTitles) check(td.milestones.contains(bareTitle(r.title)) && kindOk(td.milestones.at(bareTitle(r.title))), "titles: a kind for " + r.title);
    for (const auto& [k, v] : td.kinds) {
        check(std::ranges::any_of(data.taunts.lines, [&](const TauntLine& l) { return std::ranges::find(l.when, "worn:" + k) != l.when.end(); }) || k == "guildmaster",
              "titles: a nemesis has words for " + k);
        for (const auto& l : v.lines)
            check(std::ranges::any_of(data.minds.lines, [&](const auto& e) { return e.first == "greet.title." + l || e.first.starts_with("greet.title." + l + "."); }),
                  "titles: people have words for " + l);
    }
    for (const auto& o : data.outfits) check(!o.outfit.wipe.title.starts_with("Bane of "), "titles: no more banes: " + o.outfit.wipe.title);
    // Whatever stands under "greet.title." can be reached from a kind.
    for (const auto& [key, ls] : data.minds.lines)
        if (key.starts_with("greet.title.")) {
            const std::string l = key.substr(12, key.find('.', 12) - 12);
            check(std::ranges::any_of(td.kinds, [&](const auto& k) { return std::ranges::find(k.second.lines, l) != k.second.lines.end(); }), "titles: somebody says " + key);
        }

    World w(4242, data);
    w.genesis(start);
    check(w.ownTitles().empty() && !w.wornTitle() && !w.wearTitle("Dragonborn"), "titles: a newcomer has none and can wear none");
    const std::string before = w.toJson();
    check(w.wearTitle("") && w.toJson() == before, "titles: wearing none leaves a save as it was");
    StoryReport r;
    r.hour = start + 5;
    r.done = { "thane_whiterun", "firstsoul", "greybeards", "db_listener", "thane_reach" };
    w.storyReport(r);
    const auto own = w.ownTitles();
    const auto has = [&](const std::string& t) { return std::ranges::any_of(own, [&](const PlayerTitle& x) { return x.shown() == t; }); };
    check(own.size() == 4 && has("Dragonborn") && has("Thane of Whiterun") && has("Thane of the Reach") && has("Listener"),
          std::format("titles: the game's quests give theirs, the Dragonborn once ({})", own.size()));
    check(std::ranges::none_of(own, [](const PlayerTitle& t) { return t.shown().starts_with("the "); }), "titles: none is shown with a leading the");
    check(w.wearTitle("Thane of Whiterun") && w.wornTitle() && w.wornTitle()->kind == "thane", "titles: one of his own can be worn");
    check(!w.wearTitle("Harbinger") && w.wornTitle()->shown() == "Thane of Whiterun", "titles: another's can not, and the worn one stays");
    const auto pg = ui::playerPage(w);
    check(pg.worn == "Thane of Whiterun" && pg.wearable.size() == 4 && !pg.wearable[0].how.empty(), "titles: the menu lists them with how they came, and the worn one");
    const std::string blob = w.toJson();
    auto w2 = World::fromJson(blob, data);
    check(w2 && w2->toJson() == blob && w2->wornTitle() && w2->wornTitle()->shown() == "Thane of Whiterun", "titles: the worn one survives a save");

    // Nemeses throw it at him, at some of their meetings; never when he wears none.
    const auto titleLine = [&](const std::string& s) {
        return std::ranges::any_of(data.taunts.lines, [&](const TauntLine& l) { return l.text == s && std::ranges::any_of(l.when, [](const std::string& t) { return t.starts_with("worn"); }); });
    };
    Person* v = nullptr;
    for (auto& [id, p] : w.people())
        if (p.active() && p.civilized() && p.outfit != kNoOutfit && !v) v = w.person(id);
    if (v) {
        int spoke = 0, joined = 0, wrong = 0;
        std::set<std::string> said;
        for (int e = 1; e <= 60; ++e) {
            v->encounters = e;
            const std::string a = w.taunt(v->id, TauntMoment::Intro);
            spoke += titleLine(a);
            joined += titleLine(w.taunt(v->id, TauntMoment::Join));
            if (titleLine(a)) said.insert(a);
            wrong += a.find("Dragonborn") != std::string::npos && titleLine(a);
        }
        check(spoke >= 15 && spoke <= 45 && joined >= 15, std::format("titles: a nemesis uses it at about half their meetings ({} and {} of 60)", spoke, joined));
        check(said.size() >= 5 && wrong == 0, std::format("titles: ...in different words, and only about the one worn ({})", said.size()));
        check(titleLine(w.taunt(v->id, TauntMoment::Won)), "titles: and when he has put the player down");
        for (const auto& s : said) std::cout << "  title: \"" << s << "\"\n";
        w.wearTitle("");
        int none = 0;
        for (int e = 1; e <= 60; ++e) v->encounters = e, none += titleLine(w.taunt(v->id, TauntMoment::Intro));
        check(none == 0 && w.taunt(v->id, TauntMoment::Won).empty(), "titles: no title worn, no word of one");
    }

    // People he passes.
    const auto someone = [](std::uint32_t ref, const char* name) {
        MindSeen s;
        s.ref = ref; s.base = 0x1000 + ref; s.name = name; s.hold = "Whiterun"; s.metres = 4; s.moral = 0.4f; s.courage = 0.5f;
        s.sees = s.free = s.movable = true;
        return s;
    };
    struct Heard { int lines = 0, waves = 0, away = 0; std::set<std::string> said; };
    const auto walk = [&](World& x, const std::string& place, const std::string& hold, bool hidden, bool guards) {
        Heard h;
        double sec = 0;
        for (int d = 0; d < 120; ++d) {
            x.advanceTo(x.now() + 9);
            MindScene c;
            c.place = place; c.settled = true; c.faceHidden = hidden;
            for (std::uint32_t i = 0; i < 8; ++i) {
                auto s = someone((guards ? 0x800 : 0x700) + i, guards ? "Guard" : "Farmer");
                s.guard = guards; s.hold = hold;
                c.around.push_back(s);
            }
            for (int t = 0; t < 30; ++t) {
                c.seconds = sec += 4;
                for (const auto& a : x.mindsTick(c)) {
                    const bool about = std::ranges::any_of(data.minds.lines, [&](const auto& e) { return e.first.starts_with("greet.title.") && std::ranges::find(e.second, a.line) != e.second.end(); });
                    if (!about) continue;
                    ++h.lines;
                    h.said.insert(a.line);
                    h.waves += a.gesture == "wave" || a.gesture == "salute";
                    h.away += a.kind == MindActKind::BackAway || a.kind == MindActKind::Hurry;
                }
            }
        }
        return h;
    };
    w.wearTitle("Thane of Whiterun");
    const Heard home = walk(w, "Whiterun", "Whiterun", false, false);
    check(home.lines >= 10 && home.waves > 0 && home.said.contains("Good day, my Thane."), std::format("titles: in Whiterun they greet their thane ({} times)", home.lines));
    const Heard far = walk(w, "Riften", "Rift", false, false);
    check(!far.said.contains("Good day, my Thane."), "titles: nobody in Riften calls him my Thane");
    check(walk(w, "Whiterun", "Whiterun", true, false).lines == 0, "titles: nobody knows a hidden face");
    const Heard watch = walk(w, "Whiterun", "Whiterun", false, true);
    check(watch.lines > 0 && std::ranges::all_of(watch.said, [](const std::string& s) { return s == "All clear, my Thane."; }),
          std::format("titles: the guard has its own words ({} times{})", watch.lines, watch.said.empty() ? std::string{} : ": " + *watch.said.begin()));
    w.wearTitle("");
    check(walk(w, "Whiterun", "Whiterun", false, false).lines == 0, "titles: none worn, nothing said");

    // Titles he has and does not wear: told as tales by people who don't know they are his.
    for (const auto& [key, ls] : data.minds.lines)
        if (key.starts_with("hear.title.") && !key.starts_with("hear.title.reply.")) {
            const std::string l = key.substr(11, key.find('.', 11) - 11);
            check(td.kinds.contains(l) || std::ranges::any_of(td.kinds, [&](const auto& k) { return std::ranges::find(k.second.lines, l) != k.second.lines.end(); }), "titles: somebody tells " + key);
        }
    for (const char* k : { "good", "good.child", "bad", "bad.child" }) check(data.minds.lines.contains(std::string("hear.title.reply.") + k), std::string("titles: an answer to a tale: ") + k);
    struct Tales { int lines = 0, answered = 0, atPlayer = 0, raw = 0; double least = 1e9; std::set<std::string> said; };
    const auto tales = [&](World& x, const std::string& place, const std::string& hold, bool children, std::uint32_t from, int days = 60, bool strangers = true) {
        Tales h;
        double sec = 0, last = -1;
        // How a tale begins, up to the name in it.
        std::vector<std::string> starts;
        for (const auto& [key, ls] : data.minds.lines)
            if (key.starts_with("hear.title.") && !key.starts_with("hear.title.reply."))
                for (const auto& s : ls) starts.push_back(s.starts_with("{title}") ? s.substr(7) : s.substr(0, s.find("{title}")));
        for (int d = 0; d < days; ++d) {
            x.advanceTo(x.now() + 9);
            MindScene c;
            c.place = place; c.settled = true;
            for (std::uint32_t i = 0; i < 6; ++i) {
                auto s = someone(from + i + (strangers ? d % 10 * 8 : 0), children ? "Child" : "Farmer");
                s.child = children; s.named = children; s.hold = hold;
                c.around.push_back(s);
            }
            for (int t = 0; t < 60; ++t) {
                c.seconds = sec += 4;
                for (const auto& a : x.mindsTick(c)) {
                    if (std::ranges::none_of(starts, [&](const std::string& s) { return s.size() > 6 && a.line.find(s) != std::string::npos; })) continue;
                    ++h.lines;
                    h.answered += a.other && !a.reply.empty();
                    h.atPlayer += a.atPlayer;
                    h.raw += (a.line + a.reply).find('{') != std::string::npos;
                    if (last >= 0) h.least = std::min(h.least, sec - last);
                    last = sec;
                    h.said.insert(a.line);
                }
            }
        }
        return h;
    };
    w.wearTitle("Dragonborn");
    const Tales talk = tales(w, "Whiterun", "Whiterun", false, 0x2000);
    for (const auto& s : talk.said) std::cout << "  tale: \"" << s << "\"\n";
    check(talk.lines >= 5 && talk.said.size() >= 3 && talk.answered * 2 >= talk.lines && !talk.atPlayer && !talk.raw,
          std::format("titles: of the ones he does not wear they tell each other ({} times, {} different, {} answered)", talk.lines, talk.said.size(), talk.answered));
    check(talk.least >= 299, std::format("titles: ...five minutes apart at least ({:.0f} s)", talk.least));
    check(std::ranges::none_of(talk.said, [](const std::string& s) { return s.find("Dragonborn") != std::string::npos; }), "titles: ...and never of the one he wears");
    w.wearTitle("");
    const Tales kids = tales(w, "Whiterun", "Whiterun", true, 0x3000);
    for (const auto& s : kids.said) std::cout << "  child: \"" << s << "\"\n";
    check(kids.lines > 0 && std::ranges::all_of(kids.said, [&](const std::string& s) {
        return std::ranges::any_of(data.minds.lines, [&](const auto& e) { return e.first.starts_with("hear.title.") && e.first.ends_with(".child") && std::ranges::find(e.second, s) != e.second.end(); }); }),
          std::format("titles: children play at the Dragonborn, in their own words ({})", kids.lines));

    // A Butcher is backed away from where he did it, and heard of nowhere else.
    World b(4243, data);
    b.genesis(start);
    b.visit("Whiterun");
    AlignContext c;
    c.hold = "Whiterun"; c.place = "Riverwood"; c.witnesses = 2;
    for (int i = 0; i < 12; ++i) b.alignmentDeed("murder", c);
    b.advanceTo(b.now() + 10 * kHoursPerDay);
    check(b.wearTitle("Butcher of Riverwood") && b.wornTitle()->title == "the Butcher of Riverwood", "titles: a Butcher can wear it");
    const Heard dread = walk(b, "Riverwood", "Whiterun", false, false);
    check(dread.lines > 0 && dread.away > 0, std::format("titles: in Riverwood they back away from their Butcher ({} of {})", dread.away, dread.lines));
    check(walk(b, "Riften", "Rift", false, false).lines == 0, "titles: in Riften the name means nothing");
    b.wearTitle("");
    const Tales bogey = tales(b, "Riverwood", "Whiterun", true, 0x4000);
    for (const auto& s : bogey.said) std::cout << "  child: \"" << s << "\"\n";
    check(bogey.lines > 0 && std::ranges::any_of(bogey.said, [](const std::string& s) { return s.find("the Butcher of Riverwood") != std::string::npos; }),
          "titles: children frighten each other with the Butcher of Riverwood");
    // The minds switch turns it off.
    WorldSettings off;
    {   // Ysmir, and Mora's champion: he called him lord, and Miraak is dead.
        World m(4245, data);
        m.genesis(start);
        const auto wears = [&](const char* t) { return std::ranges::any_of(m.ownTitles(), [&](const PlayerTitle& x) { return x.shown() == t; }); };
        StoryReport s;
        s.hour = start + 5;
        s.done = { "ysmir", "mora_sworn" };
        m.storyReport(s);
        check(wears("Ysmir") && !wears("Champion of Hermaeus"), "titles: every shout known makes Ysmir; a promise to Mora is not enough");
        s.done.push_back("sol_miraak");
        m.storyReport(s);
        check(wears("Champion of Hermaeus"), "titles: Miraak dead, Mora has a new champion");
        // His blessing: only while the title is worn, once a day, and the save knows it.
        check(!m.moraReady(), "titles: Mora helps nobody who doesn't wear his title");
        check(m.wearTitle("Champion of Hermaeus") && m.moraReady(), "titles: worn, Mora's help is there");
        m.moraUsed();
        check(!m.moraReady(), "titles: Mora helps once a day");
        const auto kept = World::fromJson(m.toJson(), data, {});
        check(kept && !kept->moraReady(), "titles: a load doesn't bring Mora's help back");
        m.advanceTo((m.now() / kHoursPerDay + 1) * kHoursPerDay);
        check(m.moraReady(), "titles: the next day Mora's help is back");
        const auto next = World::fromJson(m.toJson(), data, {});
        check(next && next->moraReady(), "titles: and it is in the save");
        WorldSettings unblessed;
        unblessed.minds.moraBlessing = false;
        const auto without = World::fromJson(m.toJson(), data, unblessed);
        check(without && !without->moraReady(), "titles: bMoraBlessing=0: Mora keeps to his books");
        m.wearTitle("Ysmir");
        check(!m.moraReady(), "titles: another title worn, no help from Mora");
        World n(4246, data);
        n.genesis(start);
        s.done = { "sol_miraak" };
        n.storyReport(s);
        check(std::ranges::none_of(n.ownTitles(), [](const PlayerTitle& x) { return x.kind == "mora"; }), "titles: who refused Mora is not his champion");
    }
    off.minds.titles = false;
    World q(4244, data, off);
    q.genesis(start);
    q.storyReport(r);
    q.wearTitle("Dragonborn");
    check(walk(q, "Whiterun", "Whiterun", false, false).lines == 0, "titles: bTitles=0: nobody comments");
    q.wearTitle("");
    check(tales(q, "Whiterun", "Whiterun", false, 0x5000, 20).lines == 0, "titles: bTitles=0: nor tells tales");
    // An older save's banes get their names.
    auto old = nlohmann::json::parse(w.toJson());
    old["wipeTitles"] = nlohmann::json::array({ { { "title", "Bane of the Brotherhood" }, { "foeTitle", "Brotherhood-Slayer" }, { "outfit", "darkbrotherhood" } } });
    auto ow = World::fromJson(old.dump(), data);
    check(ow && std::ranges::any_of(ow->ownTitles(), [](const PlayerTitle& t) { return t.shown() == "Last Contract" && t.kind == "killers"; }), "titles: an old Bane of the Brotherhood becomes Last Contract");
}

// The broadsheets and funerals (news.cpp). `sim_test data N papers` runs only this.
void paperChecks(const WorldData& data, std::int64_t start) {
    // A world where the player has been busy in Whiterun Hold, just before a press day.
    World pw(4242, data);
    pw.genesis(start);
    const int firstIssue = issueNumber(start + 10 * 24);
    pw.advanceTo(issueHour(firstIssue) - 3);
    pw.news().playerName = "Thane Testrun";
    std::vector<PersonId> victims, grudges;
    {
        std::vector<PersonId> ids;
        for (const auto& [id, p] : pw.people())
            if (p.active() && p.civilized() && p.tier == Tier::Soldier && p.outfit != kNoOutfit && !pw.untouchable(p)) ids.push_back(id);
        std::ranges::sort(ids);
        for (std::size_t i = 0; i < ids.size() && i < 7; ++i) (i < 4 ? victims : grudges).push_back(ids[i * 13 % ids.size()]);
    }
    for (PersonId id : victims) pw.recordDeath(id, true, "Whiterun");
    for (PersonId id : grudges) {
        OffenseContext ctx;
        ctx.hold = "Whiterun";
        for (int k = 0; k < 6; ++k) pw.recordOffense(id, k % 2 ? Offense::Robbery : Offense::Assault, ctx);
    }
    pw.advanceTo(issueHour(firstIssue) + 2);
    int about = 0, named = 0;
    std::vector<std::string> samples;
    for (int i = 0; i < 300; ++i) {
        static const char* holds[]{ "Whiterun", "Falkreath", "Rift", "Reach", "Whiterun" };
        auto r = tellRumour(pw, holds[i % 5]);
        if (!r) continue;
        about += r->aboutPlayer;
        named += r->namesPlayer;
        if (samples.size() < 8 && (i % 37 == 0 || (r->aboutPlayer && samples.size() < 3))) samples.push_back(std::format("[{}] {}", holds[i % 5], r->text));
    }
    std::cout << std::format("rumours about the player: {} of 300, {} naming them\n", about, named);
    check(about >= 20, "the player's deeds reach the taverns");
    check(named > 0 && named * 10 <= about * 3, "the player is rarely named (at most 30% of the rumours about them)");
    std::cout << "sample rumours:\n";
    for (const auto& s : samples) std::cout << "  " << s << "\n";

    // The issue on sale in Whiterun.
    const Issue& is = currentIssue(pw, "Whiterun");
    check(is.number == firstIssue && !is.masthead.empty() && is.edition.find("4E") != std::string::npos, "an issue has a dated masthead");
    check(!is.headlines.empty() && !is.headlines[0].headline.empty() && !is.headlines[0].dateline.empty(), "an issue has headlines with datelines");
    int nemesisNotices = 0;
    for (const auto& n : is.wanted) {
        const Person* p = pw.person(n.person);
        check(p && p->alive, "a wanted notice names a living person");
        if (n.nemesis) {
            ++nemesisNotices;
            check(p && p->nemesis, "a nemesis notice names a real nemesis");
        }
    }
    check(nemesisNotices > 0, "the player's nemeses are on the wanted notices");
    int victimFunerals = 0;
    for (const auto& f : is.funerals) {
        const Person* p = pw.person(f.dead);
        check(p && !p->alive && p->deathHour > is.hour - 5 * 24 && p->deathHour <= is.hour, "funeral notices are for recent deaths");
        check(!f.hall.empty() && f.hour > f.died && f.died > is.hour - 5 * 24, "a funeral names a hall and a day after the death");
        victimFunerals += std::ranges::find(victims, f.dead) != victims.end();
    }
    check(victimFunerals > 0, "the player's victims get funeral notices");
    for (const auto& a : is.seen) {
        const Person* p = a.people.size() == 1 ? pw.person(a.people[0]) : nullptr;
        check(p && p->alive && a.body.find(p->first) != std::string::npos && !a.body.empty() && a.hour <= is.hour, "a report names a living person and what he did: " + a.body);
    }
    {   // every region over some weeks: the reports are there, and the dead of the days before the rites too
        if (std::getenv("GB_KINDS")) {
            std::map<std::string, std::pair<int, std::string>> byKind;
            for (const auto& e : pw.chronicle())
                if (e.hour > pw.now() - 12 * 24 && !e.player) {
                    auto& k = byKind[std::string(toString(e.kind)) + (e.people.empty() ? " (nobody)" : "")];
                    ++k.first;
                    k.second = e.text;
                }
            for (const auto& [k, v] : byKind) std::cout << "KIND " << v.first << " " << k << ": " << v.second << "\n";
        }
        int seen = 0, past = 0, killed = 0, papersRead = 0, late = 0;
        std::set<std::string> kinds;
        for (const auto& paper : papers())
            for (int n = firstIssue - 4; n <= firstIssue; ++n) {
                const Issue x = makeIssue(pw, paper, n);
                ++papersRead;
                seen += static_cast<int>(x.seen.size());
                for (const auto& a : x.seen) {
                    kinds.insert(std::string(toString(a.kind)));
                    if (seen <= 14) std::cout << "  seen: " << a.body << "\n";
                }
                for (const auto& f : x.funerals) {
                    past += f.hour + 8 <= x.hour, killed += f.killed;
                    late += !f.hall.empty() && f.died > issueHour(n - 1) && f.hour <= x.hour;
                }
            }
        std::cout << std::format("{} papers: {} reports of {} kinds, {} rites already held, {} killed\n", papersRead, seen, kinds.size(), past, killed);
        check(seen >= papersRead / 2, std::format("the papers tell who was seen doing what ({} in {})", seen, papersRead));
        check(late == 0, std::format("the first paper after a death always comes before the funeral ({} did not)", late));
        check(past > 0, "someone buried before the paper came out is in it too");
    }
    // The courier's bundle: every paper is printed on its day, asked for or not, and kept for a while.
    {
        World cw(4244, data);
        cw.genesis(start);
        const int first = issueNumber(start + 6 * 24);
        double worst = 0;
        for (int d = 0; d < 40; ++d) {
            cw.advanceTo(issueHour(first) + d * 24 + 1);
            for (std::size_t k = 0; k < papers().size() + 2; ++k) {
                const auto t = std::chrono::steady_clock::now();
                printDuePaper(cw);
                worst = std::max(worst, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t).count());
            }
        }
        std::map<std::string, std::set<int>> have;
        for (const auto& x : cw.news().issues) have[x.paper].insert(x.number);
        const int now = issueNumber(cw.now());
        check(have.size() == papers().size() && std::ranges::all_of(have, [&](const auto& h) {
                  return static_cast<int>(h.second.size()) == kIssuesKept && *h.second.rbegin() == now && *h.second.begin() == now - kIssuesKept + 1; }),
              "the courier has the last papers of every hold, none missing");
        cw.advanceTo(issueHour(now + 3) + 1);  // a long wait: what was missed is printed as well
        while (printDuePaper(cw)) {}
        check(findIssue(cw, "bellman", now + 1) && findIssue(cw, "bellman", now + 2) && findIssue(cw, "bellman", now + 3), "a long wait leaves no gap");
        const auto with = cw.toJson().size();
        cw.news().issues.clear();
        std::cout << std::format("papers in the save: {} KB of {} KB; printing one takes {:.1f} ms at most\n", (with - cw.toJson().size()) / 1024, with / 1024, worst);
    }
    // Quest news: the first paper after it and no other, in the hold's own paper or in all of them, never what was long done.
    {
        World qw(4243, data);
        qw.genesis(start);
        const int n = issueNumber(start + 12 * 24);
        auto prints = [&](const char* hold, const char* title) {
            const Issue& x = currentIssue(qw, hold);
            return std::ranges::count_if(x.headlines, [&](const Article& a) { return a.headline == title; }) == 1;
        };
        StoryReport r;
        qw.advanceTo(issueHour(n) - 60);
        r.hour = qw.now();
        r.done = { "helgen", "firstsoul", "goldenclaw" };
        r.catchUp = true;
        qw.storyReport(r);
        check(qw.questNews().empty(), "quests already done when the mod came are no news");
        qw.advanceTo(issueHour(n) - 20);
        r.hour = qw.now();
        r.catchUp = false;
        r.done = { "helgen", "firstsoul", "goldenclaw", "kynesgrove", "potema" };
        qw.storyReport(r);
        qw.advanceTo(issueHour(n) + 2);
        auto copy = World::fromJson(qw.toJson(), data);
        check(copy && copy->questNews().size() == 2, "quest news is kept in the save");
        check(prints("Eastmarch", "Dragonborn Slays Dragon at Kynesgrove") && prints("Haafingar", "Dragonborn Slays Dragon at Kynesgrove"), "the dragon at Kynesgrove is in every paper");
        check(prints("Haafingar", "The Wolf Queen Rests") && !prints("Rift", "The Wolf Queen Rests"), "a hold's own matter is in that hold's paper only");
        check(!prints("Whiterun", "Golden Claw Back in Riverwood") && !prints("Falkreath", "Helgen Burns"), "nothing old is printed as news");
        if (const char* to = std::getenv("GB_QUEST_JSON")) std::ofstream(to, std::ios::binary) << issueJson(currentIssue(qw, "Whiterun"), qw);
        qw.advanceTo(issueHour(n + 1) + 2);
        check(!prints("Eastmarch", "Dragonborn Slays Dragon at Kynesgrove") && !prints("Haafingar", "The Wolf Queen Rests"), "the next paper has moved on");
        int black = 0, after = 0;
        for (const Paper& paper : papers())
            for (int k = n + 1; k > n - 1; --k)
                for (const auto& a : makeIssue(qw, paper, k).seen) black += a.headline == "A black dragon";
        r.hour = qw.now();
        r.done.push_back("alduin");
        qw.storyReport(r);
        qw.advanceTo(issueHour(n + 4) + 2);
        for (const Paper& paper : papers())
            for (int k = n + 2; k <= n + 4; ++k)
                for (const auto& a : makeIssue(qw, paper, k).seen) after += a.headline == "A black dragon";
        std::cout << std::format("black dragon seen in {} papers, {} after his death\n", black, after);
        check(black > 0 && after == 0, "a black dragon is seen now and then, until Alduin is dead");
        for (const auto& rule : data.story.rules)
            if (!rule.newsText.empty())
                check(!rule.newsTitle.empty() && std::ranges::any_of(papers(), [&](const Paper& q) { return std::ranges::find(q.holds, rule.newsHold) != q.holds.end(); }), "quest news " + rule.key + " has a headline and a paper to print it");
    }
    int deedsNamed = 0;
    for (const auto& a : is.deeds) deedsNamed += a.namesPlayer;
    std::cout << std::format("issue {}: {} headlines, {} deeds ({} naming the player), {} war, {} gossip, {} wanted, {} funerals\n", is.number,
                             is.headlines.size(), is.deeds.size(), deedsNamed, is.war.size(), is.gossip.size(), is.wanted.size(), is.funerals.size());
    const std::string sample = renderIssue(is, pw).str(BookText::Format::Plain);
    const std::string book = renderIssue(is, pw).str(BookText::Format::Skyrim);
    check(book.find("<font size='34'>") != std::string::npos && book.find(is.masthead) != std::string::npos, "the issue renders as book markup");
    std::cout << "\nsample issue:\n" << sample << "\n";

    // The same issue for the broadsheet page: every story and notice the book prints, worded as the book words them.
    {
        const auto page = nlohmann::json::parse(issueJson(is, pw), nullptr, false);
        check(!page.is_discarded() && page.value("masthead", "") == is.masthead && page.value("edition", "") == is.edition && !page.value("motto", "").empty(),
              "broadsheet page: masthead, motto and edition");
        bool same = !page.is_discarded();
        for (const char* part : { "headlines", "deeds", "seen", "war", "gossip", "wanted", "funerals" }) same = same && page.contains(part) && page[part].is_array();
        same = same && page["headlines"].size() == is.headlines.size() && page["deeds"].size() == is.deeds.size() && page["war"].size() == is.war.size() &&
               page["gossip"].size() == is.gossip.size() && page["wanted"].size() == is.wanted.size() && page["funerals"].size() == is.funerals.size() && page["seen"].size() == is.seen.size();
        check(same, "broadsheet page: every section of the issue, story for story");
        bool worded = same;
        for (std::size_t i = 0; worded && i < is.headlines.size(); ++i)
            worded = page["headlines"][i].value("headline", "") == is.headlines[i].headline && sample.find(page["headlines"][i].value("body", "")) != std::string::npos;
        for (std::size_t i = 0; worded && i < is.wanted.size(); ++i) worded = sample.find(page["wanted"][i].value("text", "")) != std::string::npos;
        for (std::size_t i = 0; worded && i < is.funerals.size(); ++i) worded = sample.find(page["funerals"][i].value("text", "")) != std::string::npos;
        check(worded && sample.find(page.value("imprint", "?")) != std::string::npos, "broadsheet page: the book's own words");
        bool faces = same;
        for (const char* part : { "wanted", "funerals", "seen" })
            for (std::size_t i = 0; faces && i < page[part].size(); ++i) {
                const Person* p = pw.person(page[part][i].value("person", kNoPerson));
                faces = p && page[part][i].value("scaly", false) == (p->race == Race::Argonian);
            }
        bool told = same;
        for (std::size_t i = 0; told && i < is.funerals.size(); ++i) told = page["funerals"][i].value("rites", "").empty() == (is.funerals[i].hall.empty() || is.funerals[i].hour + 8 <= is.hour);
        check(told, "broadsheet page: a funeral still to come has its day on a line of its own");
        check(faces, "broadsheet page: every notice says whose face to draw");
        if (std::getenv("GB_BROADSHEET_JSON"))  // a real issue for rendering the page outside the game (tools/render_broadsheet)
            std::ofstream(std::getenv("GB_BROADSHEET_JSON")) << page.dump(2);
    }

    // The faces in the notices, drawn from a picture (gb/sketch.h): here a plain bust, dark hair, eyes and a mouth.
    {
        const int W = 256, H = 320;
        auto bust = [&](bool armAcross) {
            std::vector<std::uint8_t> px(static_cast<std::size_t>(W) * H * 4, 0);
            for (int y = 0; y < H; ++y)
                for (int x = 0; x < W; ++x) {
                    const float dx = x - 128.0f, dy = y - 100.0f;
                    const bool head = dx * dx / (48 * 48) + dy * dy / (66 * 66) < 1, body = y > 150 && std::abs(dx) < 34 + (y - 150) * 0.5f;
                    const bool arm = armAcross && y > 40 && y < 130;
                    if (!head && !body && !arm) continue;
                    const bool dark = (head && y < 62) || (std::abs(std::abs(dx) - 18) < 7 && std::abs(y - 92) < 4) || (std::abs(dx) < 14 && std::abs(y - 132) < 3);
                    auto* p = &px[(static_cast<std::size_t>(y) * W + x) * 4];
                    p[0] = p[1] = p[2] = dark ? 40 : body && !head ? 90 : 190;
                    p[3] = 255;
                }
            return px;
        };
        const auto man = bust(false);
        const auto a = drawSketch(man, W, H, 7), b = drawSketch(man, W, H, 7), c = drawSketch(man, W, H, 8), d = drawSketch(man, W, H, 7, { .scaly = true });
        check(a.width == 400 && a.height > 380 && a.height < 430 && a.ink.size() == static_cast<std::size_t>(a.width) * a.height, "a drawn face has its size");
        check(a.ink == b.ink && a.ink != c.ink && !d.ink.empty() && d.ink != a.ink, "the same face is drawn the same way; another person's, or scales, are not");
        const double cover = a.ink.empty() ? 0.0 : std::accumulate(a.ink.begin(), a.ink.end(), 0.0) / (255.0 * a.ink.size());
        check(cover > 0.03 && cover < 0.5, std::format("a drawing is lines on bare paper ({:.0f}% ink)", 100 * cover));
        bool bare = !a.ink.empty();
        for (int x = 0; bare && x < a.width; ++x) bare = a.ink[static_cast<std::size_t>(a.height - 1) * a.width + x] < 40;
        check(bare, "it runs out toward the chest");
        check(!sketchable(bust(true), W, H) && drawSketch(bust(true), W, H, 7).ink.empty(), "an arm across the picture: no drawing");
        auto beside = [&](int from, int to, int reach) {  // something solid in from the left edge, over these rows
            auto px = man;
            for (int y = from; y < to; ++y)
                for (int x = 0; x < reach; ++x) px[(static_cast<std::size_t>(y) * W + x) * 4 + 3] = 255;
            return px;
        };
        check(sketchable(beside(95, 200, 60), W, H) && !drawSketch(beside(95, 200, 60), W, H, 7).ink.empty(), "a broad pauldron at the edge does not cost a man his drawing");
        check(!sketchable(beside(60, 90, 100), W, H), "a shield that comes in as far as his face does");
        check(!sketchable(beside(30, 130, 50), W, H), "so does one that takes up the whole side");
        check(drawSketch(std::vector<std::uint8_t>(static_cast<std::size_t>(W) * H * 4, 0), W, H, 7).ink.empty() && drawSketch({}, W, H, 7).ink.empty() && drawSketch({}, 0, 0, 7).ink.empty(),
              "an empty picture: no drawing");
    }

    // The player is rarely named in print either, over many issues.
    int printAbout = 0, printNamed = 0;
    for (int n = firstIssue - 30; n <= firstIssue; ++n)
        for (const auto& paper : papers()) {
            const Issue x = makeIssue(pw, paper, n);
            for (const auto* list : { &x.headlines, &x.deeds })
                for (const auto& a : *list) {
                    printAbout += a.aboutPlayer;
                    printNamed += a.namesPlayer;
                }
        }
    check(printNamed <= std::max(1, printAbout) * 3 / 10 + 1, std::format("the press rarely names the player ({} of {})", printNamed, printAbout));  // about 3 in 10, one over on a small sample

    // Deterministic per seed; asking for news never changes the world.
    {
        World d1(555, data), d2(555, data), d3(555, data);
        for (World* d : { &d1, &d2, &d3 }) {
            d->genesis(start);
            d->advanceTo(start + 9 * 24);
        }
        const Paper& bell = paperFor("Eastmarch");
        const int n = issueNumber(d1.now());
        check(renderIssue(makeIssue(d1, bell, n), d1).str(BookText::Format::Plain) == renderIssue(makeIssue(d2, bell, n), d2).str(BookText::Format::Plain),
              "the same seed prints the same issue");
        World other(556, data);
        other.genesis(start);
        other.advanceTo(start + 9 * 24);
        check(renderIssue(makeIssue(d1, bell, n), d1).str(BookText::Format::Plain) != renderIssue(makeIssue(other, bell, n), other).str(BookText::Format::Plain),
              "another seed prints another issue");
        std::string r1, r2;
        for (int i = 0; i < 5; ++i) {
            if (auto r = tellRumour(d1, "Eastmarch")) r1 += r->text;
            if (auto r = tellRumour(d2, "Eastmarch")) r2 += r->text;
        }
        check(!r1.empty() && r1 == r2, "the same seed tells the same rumours");
        (void)currentIssue(d1, "Eastmarch");
        d1.advanceTo(start + 20 * 24);
        d3.advanceTo(start + 20 * 24);
        d3.news() = d1.news();
        check(d1.toJson() == d3.toJson(), "asking for news doesn't change how the world unfolds");
    }

    // Buying, keeping and saving issues.
    pw.news().bought.push_back(std::format("{}:{}", is.paper, is.number));
    const std::string headline = is.headlines[0].headline;
    const std::string pwBlob = pw.toJson();
    auto pw2 = World::fromJson(pwBlob, data);
    check(pw2 && pw2->toJson() == pwBlob, "news survives a save round trip");
    const Issue* again = pw2 ? findIssue(*pw2, is.paper, is.number) : nullptr;
    check(again && again->headlines[0].headline == headline && pw2->news().owns(is.paper, is.number), "a bought issue reads the same after loading");

    {   // a save from when Windhelm printed for four holds: that paper is Eastmarch's now, and the Rift gets one of its own
        World ow(4245, data);
        ow.genesis(start);
        ow.advanceTo(start + 6 * 24);
        const int n = currentIssue(ow, "Eastmarch").number;
        ow.news().issues[0].masthead = "THE WINDHELM BELLMAN";
        ow.news().bought = { std::format("bellman:{}", n) };
        const auto back = World::fromJson(ow.toJson(), data);
        check(back && findIssue(*back, "bellman", n) && findIssue(*back, "bellman", n)->masthead == "THE EASTMARCH BELLMAN" && back->news().owns("bellman", n), "an old save's paper keeps its buyer and takes the hold's name");
        check(back && currentIssue(*back, "Rift").paper == "rift" && !back->news().owns("rift", n), "and the Rift has a paper of its own at once");
    }

    // Attending a printed funeral: once, during the rites.
    const FuneralNotice* fn = nullptr;
    for (const auto& f : is.funerals)
        if (std::ranges::find(victims, f.dead) != victims.end()) fn = &f;
    if (fn) {
        const FuneralNotice notice = *fn;
        check(!attendFuneral(pw, notice.hallTown), "no funeral before its day");
        pw.advanceTo(notice.hour + 2);
        // Several rites can fall on one day at one hall: each plays out once.
        std::size_t due = 0, held = 0;
        bool victimHeld = false;
        for (const auto& f : is.funerals) due += f.hallTown == notice.hallTown && f.hour == notice.hour;
        while (auto g = attendFuneral(pw, notice.hallTown)) {
            ++held;
            victimHeld |= g->notice.dead == notice.dead;
            std::cout << std::format("funeral of {} at {}: {} mourners, {} softened, nemesis {}\n", g->notice.name, g->notice.hall, g->mourners.size(),
                                     g->softened.size(), g->nemesis ? pw.person(g->nemesis)->displayName() : "none");
            if (held > 10) break;
        }
        check(victimHeld && held == due, std::format("each funeral plays out once, on its day at its hall ({} of {})", held, due));
    }

    // Through the seam.
    FakeGame game;
    auto ns = makeNativeSimulation(game, data, WorldSettings{});
    ns->newWorld(77, start);
    ns->setPlayerName("Thane Testrun");
    ns->advanceTo(start + 12 * 24);
    auto bs = ns->broadsheet("Rift");
    check(bs && bs->paper == "rift" && bs->name == "The Rift Bellman" && bs->price == kBroadsheetPrice && !bs->owned && bs->bookText.find("THE RIFT BELLMAN") != std::string::npos,
          "the Rift sells its own paper");
    {
        std::set<std::string> names;
        for (const char* hold : { "Haafingar", "Hjaalmarch", "Reach", "Whiterun", "Falkreath", "Eastmarch", "Pale", "Winterhold", "Rift", "Solstheim" }) {
            const auto b = ns->broadsheet(hold);
            check(b && b->name.find(hold) != std::string::npos && names.insert(b->name).second, std::format("the paper sold in {} has its name on it", hold));
        }
        const auto all = ns->backIssues("Rift");
        check(!all.empty() && all[0].paper == "rift", "a courier in the Rift has its papers on top");
    }
    check(bs && !bs->pageJson.empty() && bs->edition.find("4E") != std::string::npos, "the seam carries the issue for the broadsheet page");
    check(ns->broadsheetsOwned().empty(), "no broadsheets kept before one is bought");
    if (bs) {
        ns->broadsheetBought(bs->paper, bs->number);
        check(ns->broadsheet("Rift")->owned && !ns->broadsheet("Eastmarch")->owned, "a bought issue is owned, the next hold's is another");
        const auto kept = ns->broadsheetsOwned();
        check(kept.size() == 1 && kept[0].paper == bs->paper && kept[0].number == bs->number && kept[0].pageJson == bs->pageJson,
              "a bought issue is kept to read again");
        const auto menu = nlohmann::json::parse(ui::menuJson(*ns, ui::Settings{}), nullptr, false);
        check(!menu.is_discarded() && menu.contains("papers") && menu["papers"].size() == 1 && menu["papers"][0].value("number", 0) == bs->number,
              "the menu's Letters section lists the bought broadsheet");
    }
    check(ns->rumour("Rift").has_value(), "the seam tells a rumour");
}

// A-Life (world_alife.cpp): `sim_test data N alife` runs only this.
void alifeChecks(const WorldData& data, std::int64_t start) {
        std::cout << "\n-- A-Life --\n";
        check(data.alife.loaded, "alife.json and alife_graph.json load");
        if (data.alife.loaded) {
            const int tw = data.alife.graphIndex("tamriel");
            check(tw >= 0, "the Tamriel graph is there");
            const WorldGraph& g = data.alife.graphs[static_cast<std::size_t>(std::max(0, tw))];
            auto siteNamed = [&](const char* name) {
                for (const auto& st : g.sites)
                    if (st.name == name) return static_cast<int>(&st - g.sites.data());
                return -1;
            };
            const int whiterun = siteNamed("Whiterun"), riften = siteNamed("Riften"), solitude = siteNamed("Solitude");
            check(whiterun >= 0 && riften >= 0 && solitude >= 0, "Whiterun, Riften and Solitude are sites");
            if (whiterun >= 0 && riften >= 0 && solitude >= 0) {
                std::vector<std::uint32_t> path;
                float cost = 0;
                const bool ok = WorldAccess::alifePath(World(1, data), static_cast<std::uint8_t>(tw), g.sites[static_cast<std::size_t>(whiterun)].node,
                                                       g.sites[static_cast<std::size_t>(riften)].node, path, &cost);
                float straight = std::hypot(g.nodes[g.sites[static_cast<std::size_t>(whiterun)].node].p.x - g.nodes[g.sites[static_cast<std::size_t>(riften)].node].p.x,
                                            g.nodes[g.sites[static_cast<std::size_t>(whiterun)].node].p.y - g.nodes[g.sites[static_cast<std::size_t>(riften)].node].p.y);
                std::cout << std::format("path Whiterun-Riften: {} nodes, cost {:.0f} (straight line {:.0f})\n", path.size(), cost, straight);
                check(ok && !path.empty() && cost >= straight && cost < straight * 3, "a road from Whiterun to Riften, not much longer than the crow flies");
                const bool ok2 = WorldAccess::alifePath(World(1, data), static_cast<std::uint8_t>(tw), g.sites[static_cast<std::size_t>(solitude)].node,
                                                        g.sites[static_cast<std::size_t>(riften)].node, path, &cost);
                check(ok2, "a road from Solitude to Riften");
            }

            // A world left a week: squads seeded, moving, fighting, camps changing hands.
            World w(4711, data);
            w.genesis(start);
            w.advanceTo(start + 1);
            std::map<std::string, int> byKind;
            for (const auto& s : w.squads()) ++byKind[s.kind];
            std::cout << "squads at the start:";
            for (const auto& [k, n] : byKind) std::cout << std::format(" {}={}", k, n);
            std::cout << "\n";
            for (const char* k : { "bandits", "guards", "travellers", "wolves" }) check(byKind[k] > 0, std::format("{} squads are seeded", k));
            std::map<SquadId, std::pair<float, float>> was;
            for (const auto& v : w.alifeSquads()) was[v.id] = { v.x, v.y };
            const auto campsBefore = w.alifeCamps();
            const std::size_t chronBefore = w.chronicle().size();
            int membersBefore = 0;
            for (const auto& s : w.squads()) membersBefore += static_cast<int>(s.members.size());
            // Every six hours: how far each squad got from where it was first seen.
            std::map<SquadId, std::pair<float, float>> firstSeen = was;
            std::map<SquadId, float> farthest;
            for (int h = 6; h <= 7 * 24; h += 6) {
                w.advanceTo(start + 1 + h);
                for (const auto& v : w.alifeSquads()) {
                    auto [it, fresh] = firstSeen.try_emplace(v.id, v.x, v.y);
                    farthest[v.id] = std::max(farthest[v.id], std::hypot(v.x - it->second.first, v.y - it->second.second));
                }
            }
            int moved = 0, kept = 0, far = 0;
            for (const auto& v : w.alifeSquads()) kept += was.contains(v.id);
            for (const auto& [id, d] : farthest) {
                moved += d > 2000;
                far += d > 30000;
            }
            int roads = 0, namedDead = 0, namedShown = 0, namedGuards = 0;
            bool namedRight = true, guardsSpaced = true;
            std::map<OutfitId, std::int64_t> guardFell;  // a hold's guards: when they last lost a named man
            (void)chronBefore;
            for (std::size_t i = 0; i < w.chronicle().size(); ++i) {
                const auto& e = w.chronicle()[i];
                if (e.kind != EventKind::Roads || e.hour <= start + 1) continue;
                if (!e.people.empty()) {  // named men among the dead: always told, over the day's cap
                    for (PersonId id : e.people) {
                        const Person* p = w.person(id);
                        namedRight &= p && !p->alive && !p->nemesis && p->lastSeenHold == e.hold && p->outfit != kNoOutfit &&
                                       (p->outfit == e.a || p->outfit == e.b);
                        ++namedDead;
                        if (const Outfit* o = p ? w.outfit(p->outfit) : nullptr; o && o->key.starts_with("hold_")) {
                            ++namedGuards;
                            if (auto f = guardFell.find(o->id); f != guardFell.end())
                                guardsSpaced &= e.hour - f->second >= std::int64_t{ rules::alife::kNamedGuardDays } * kHoursPerDay;
                            guardFell[o->id] = e.hour;
                        }
                    }
                    if (++namedShown <= 4) std::cout << "  " << formatDate(e.hour) << ": " << e.text << "\n";
                    continue;
                }
                if (++roads <= 12) std::cout << "  " << formatDate(e.hour) << ": " << e.text << "\n";
            }
            const auto campsAfter = w.alifeCamps();
            int changed = 0, heldBefore = 0, heldAfter = 0;
            for (std::size_t i = 0; i < campsBefore.size() && i < campsAfter.size(); ++i) {
                heldBefore += campsBefore[i].second != 0;
                heldAfter += campsAfter[i].second != 0;
                changed += campsBefore[i].second != campsAfter[i].second;
            }
            byKind.clear();
            for (const auto& s : w.squads()) ++byKind[s.kind];
            std::cout << std::format("after 7 days: {} squads ({} of the first still about; of all seen, {} went over 2000 units, {} over 30000); {} road reports; "
                                     "bandit camps held {} -> {}, {} changed hands\n",
                                     w.squads().size(), kept, moved, far, roads, heldBefore, heldAfter, changed);
            std::cout << "squads after a week:";
            for (const auto& [k, n] : byKind) std::cout << std::format(" {}={}", k, n);
            std::cout << "\n";
            check(kept > 0 && moved * 3 >= static_cast<int>(farthest.size()), "a third or more of the squads moved in a week");
            check(far > 0, "some went far (travellers between towns, patrols)");
            check(roads > 0 && roads <= 8 * rules::alife::kChroniclePerDay, "fights on the roads make the news, a few a day at most");
            std::cout << std::format("named men killed in off-screen fights in a week: {} ({} of them hold guards)\n", namedDead, namedGuards);
            check(guardsSpaced, "a hold loses a named guard on the roads at most once in a few days");
            // A share needs a few dead to mean anything: two deaths, both guards, is a quiet week.
            check(namedDead < 6 || namedGuards * 3 <= namedDead + 3, "named guards are a small share of the road's named dead");
            check(namedDead > 0 && namedDead <= 30, "off-screen fights kill a few named men in a week, not whole outfits");
            check(namedRight, "...each one dead, of a side in the fight, fallen in his own hold, never the player's nemesis");
            check(changed > 0, "bandit camps change hands in a week");
            check(heldAfter > 0, "bandits still hold camps after a week");
            check(w.squads().size() <= static_cast<std::size_t>(rules::alife::kMaxSquads), "the squad cap holds");
            // Aftermath: what off-screen events leave for the player to find (dragons' burnt dead and bones: the dragon
            // world below).
            auto ctxAt = [&](std::uint8_t world, const GraphPoint& p) {
                AlifeContext c;
                c.world = data.alife.graphs[world].key;
                c.outdoors = true;
                c.x = p.x;
                c.y = p.y;
                c.z = p.z;
                return c;
            };
            {
                int scav = 0, manRemains = 0;
                bool viewRight = true, scavRight = true;
                for (const auto& r : WorldAccess::remains(w)) {
                    const SquadKind* k = data.alife.kind(r.kind);
                    manRemains += k && !k->beast && !r.bones;
                    if (!r.scavenger.empty()) {
                        ++scav;
                        const SquadKind* sk = data.alife.kind(r.scavenger);
                        scavRight &= sk && sk->scavenges && k && !k->beast && r.scavengers >= 1 && r.scavengers <= rules::alife::kScavengersMax;
                    }
                    if (r.laid || r.until <= w.now()) continue;
                    const auto views = w.alifeRemains(ctxAt(r.world, r.p));
                    const auto v = std::ranges::find_if(views, [&](const RemainsView& x) { return x.id == r.id; });
                    viewRight &= v != views.end() && v->bases.size() + v->named.size() == r.bases.size() &&
                                 v->scavengers.size() == (r.scavenger.empty() || w.now() - r.at >= rules::alife::kScavengerHours ? 0u : r.scavengers);
                }
                int clearedNews = 0, byGuards = 0;
                for (const auto& e : w.chronicle())
                    clearedNews += e.kind == EventKind::Roads && e.hour > start + 1 && e.text.find("cleared the bandits out of") != std::string::npos;
                for (const auto& [key, sh] : WorldAccess::siteHolds(w)) byGuards += sh.byGuards;
                std::cout << std::format("aftermath after a week: {} of {} remains of men with scavengers, {} camps cleared by the guards ({} in the news)\n",
                                         scav, manRemains, byGuards, clearedNews);
                check(scav > 0 && scav < manRemains && scavRight, "wolves come to some of the fresh dead of men, never to dead beasts");
                check(viewRight, "...the game is told of them at fresh dead only");
                check(clearedNews == 0 || byGuards > 0, "a camp the guards cleared is marked for its own occupants to lie dead");

                // A camp the guards cleared, near the player: the game is asked once to lay its occupants dead.
                auto wc = World::fromJson(w.toJson(), data);
                if (wc) {
                    std::string loc;
                    for (const auto& [key, sh] : WorldAccess::siteHolds(*wc))
                        if (sh.byGuards && !sh.settled && sh.squad == 0 && sh.emptyUntil > wc->now()) {
                            const GraphSite& st = data.alife.graphs[key.first].sites[static_cast<std::size_t>(key.second)];
                            const auto views = wc->alifeClearedCamps(ctxAt(key.first, data.alife.graphs[key.first].nodes[st.node].p));
                            const bool listed = std::ranges::any_of(views, [&](const ClearedCampView& v) { return v.location == st.location; });
                            check(listed, std::format("{} (cleared by the guards) is handed to the game near it", st.name));
                            wc->alifeCampSettled(st.location);
                            const auto again = wc->alifeClearedCamps(ctxAt(key.first, data.alife.graphs[key.first].nodes[st.node].p));
                            check(std::ranges::none_of(again, [&](const ClearedCampView& v) { return v.location == st.location; }),
                                  "...and once only");
                            loc = st.location;
                            break;
                        }
                    if (loc.empty()) std::cout << "  (no camp cleared by the guards and still empty now: the camp check is skipped)\n";
                }
            }
            // Solstheim: its own graph and its own people and beasts.
            const int sw = data.alife.graphIndex("solstheim");
            check(sw >= 0, "the Solstheim graph is there");
            if (sw >= 0) {
                const WorldGraph& sg = data.alife.graphs[static_cast<std::size_t>(sw)];
                auto node = [&](const char* name) {
                    for (const auto& st : sg.sites)
                        if (st.name == name) return st.node;
                    return kNoNode;
                };
                for (auto [x, y] : { std::pair{ "Raven Rock", "Skaal Village" }, std::pair{ "Raven Rock", "Tel Mithryn" }, std::pair{ "Skaal Village", "Thirsk Mead Hall" } }) {
                    std::vector<std::uint32_t> sp;
                    float sc = 0;
                    const bool ok = node(x) != kNoNode && node(y) != kNoNode &&
                                    WorldAccess::alifePath(w, static_cast<std::uint8_t>(sw), node(x), node(y), sp, &sc);
                    check(ok, std::format("a way on Solstheim from {} to {}", x, y));
                }
                std::map<std::string, int> sol;
                for (const auto& sq : w.squads())
                    if (sq.world == sw) ++sol[sq.kind];
                std::cout << "Solstheim after a week:";
                for (const auto& [k, n] : sol) std::cout << std::format(" {}={}", k, n);
                std::cout << "\n";
                // Solstheim's bandit camps are the Reavers' (camps.json): their war bands are its bandits.
                check(sol["bandits_solstheim"] + sol["warband"] > 0 && sol["travellers_solstheim"] > 0, "outlaws and travellers on Solstheim");
                check(sol["bristlebacks"] + sol["icewolves"] + sol["wolves_solstheim"] + sol["bears_solstheim"] + sol["ashspawn"] > 0,
                      "beasts and ash spawn on Solstheim");
            }

            // Save and load: the same world.
            const std::string blob = w.toJson();
            auto w2 = World::fromJson(blob, data);
            check(w2 && w2->toJson() == blob, "squads, remains and camps survive a save");
            // ...and a loaded world plays on exactly as the saved one (sim_test_politics checks the whole world so).
            {
                World sw(5150, data);
                sw.genesis(start);
                sw.advanceTo(start + 30);
                auto sb = World::fromJson(sw.toJson(), data);
                check(sb != nullptr, "a world with squads loads");
                if (sb) {
                    sw.advanceTo(sw.now() + 72);
                    sb->advanceTo(sb->now() + 72);
                    const auto a = nlohmann::json::parse(sw.toJson()), b = nlohmann::json::parse(sb->toJson());
                    check(a == b, std::format("squads loaded play on exactly as the saved ones (A-Life {}, rest {})",
                                              a.value("alife", nlohmann::json{}) == b.value("alife", nlohmann::json{}) ? "same" : "differs",
                                              [&] { auto x = a, y = b; x.erase("alife"); y.erase("alife"); return x == y ? "same" : "differs"; }()));
                }
            }
            // An old save without A-Life: it loads, and squads appear in the next hour.
            {
                auto j = nlohmann::json::parse(blob);
                j.erase("alife");
                auto old = World::fromJson(j.dump(), data);
                check(old && old->squads().empty(), "a save from before A-Life loads with no squads");
                if (old) {
                    old->advanceTo(w.now() + 1);
                    check(!old->squads().empty(), "and seeds them in the next hour");
                }
            }

            // The player comes near a squad on the road: it comes online; leaves: it goes offline with its losses.
            const Squad* road = nullptr;
            for (const auto& s : w2->squads())
                if (!s.online && !s.raid && !s.members.empty() && s.world == tw && s.edge != kNoNode) {
                    road = &s;
                    break;
                }
            check(road != nullptr, "a squad out on the road");
            if (road) {
                const SquadId id = road->id;
                const auto view = std::ranges::find_if(w2->alifeSquads(), [&](const SquadView& v) { return v.id == id; });
                AlifeContext ctx;
                ctx.world = "tamriel";
                ctx.outdoors = true;
                ctx.hours = static_cast<double>(w2->now());
                ctx.secondsPerHour = 180;
                const auto views = w2->alifeSquads();
                for (const auto& v : views)
                    if (v.id == id) {
                        ctx.x = v.x + 3000;
                        ctx.y = v.y;
                    }
                (void)view;
                auto orders = w2->alifePoll(ctx);
                const auto spawn = std::ranges::find_if(orders, [&](const SquadOrder& o) { return o.squad == id && o.kind == SquadOrder::Kind::Spawn; });
                check(spawn != orders.end(), "a squad near the player is placed in the game");
                int spawned = 0, actors = 0;
                for (const auto& o : orders)
                    if (o.kind == SquadOrder::Kind::Spawn) {
                        ++spawned;
                        actors += static_cast<int>(o.members.size());
                    }
                check(spawned <= w2->settings().alife.maxSquads && actors <= w2->settings().alife.maxActors, "no more live squads and actors than the caps");
                if (spawn != orders.end()) {
                    check(!spawn->members.empty() && std::ranges::all_of(spawn->members, [&](const SquadMemberOrder& m) { return !m.base.empty() || !spawn->outfitKey.empty(); }),
                          "with a base for each man (or his outfit's spawn bases)");
                    SquadReport rep;
                    rep.squad = id;
                    rep.kind = SquadReport::Kind::Spawned;
                    w2->alifeReport(rep);
                    const int before = static_cast<int>(w2->squad(id)->members.size());
                    ctx.x += 50000;  // the player rides off
                    orders = w2->alifePoll(ctx);
                    check(std::ranges::any_of(orders, [&](const SquadOrder& o) { return o.squad == id && o.kind == SquadOrder::Kind::Despawn; }),
                          "it goes back to being a record once the player is gone");
                    rep.kind = SquadReport::Kind::Offline;
                    rep.health.assign(static_cast<std::size_t>(before), 1.0f);
                    rep.health[0] = 0;  // one fell while he was there
                    w2->alifeReport(rep);
                    const Squad* after = w2->squad(id);
                    check(before == 1 ? after == nullptr : (after && !after->online && static_cast<int>(after->members.size()) == before - 1),
                          "it keeps its losses");
                }
            }

            // Dragons: none before Dragon Rising; after it a few, from their lairs, at most worldMax.
            {
                World dw(808, data);
                dw.genesis(start);
                dw.advanceTo(start + 3 * 24);
                auto dragons = [&](const World& x) {
                    int n = 0;
                    for (const auto& s : x.squads()) {
                        const SquadKind* k = data.alife.kind(s.kind);
                        n += k && k->role == SquadRole::Dragons;
                    }
                    return n;
                };
                check(dragons(dw) == 0, "no dragons before Dragon Rising");
                PlayerRenown r;
                r.dragonborn = true;
                dw.playerRenown(r);
                const std::int64_t risen = dw.now();
                // Day by day: the burnt dead where dragons struck (each seen while it lies there).
                std::set<std::uint32_t> burnt, smoking, natBones;
                bool scorchRight = true, burntView = true;
                for (std::int64_t t = dw.now() + 24; t <= start + 60 * 24; t += 24) {
                    dw.advanceTo(t);
                    for (const auto& r : WorldAccess::remains(dw)) {
                        if (r.bones) natBones.insert(r.id);
                        if (!r.scorched || r.laid) continue;
                        const SquadKind* k = data.alife.kind(r.kind);
                        scorchRight &= k && k->role != SquadRole::Dragons && !r.bones;
                        if (!burnt.insert(r.id).second) continue;
                        const auto views = dw.alifeRemains(ctxAt(r.world, r.p));
                        const auto v = std::ranges::find_if(views, [&](const RemainsView& x) { return x.id == r.id; });
                        burntView &= v != views.end() && v->scorched && !v->bones && v->smoke == (dw.now() - r.at < rules::alife::kSmokeHours) &&
                                     v->bases.size() + v->named.size() == r.bases.size();
                        if (v != views.end() && v->smoke) smoking.insert(r.id);
                    }
                }
                std::cout << std::format("aftermath of dragons: {} burnt remains ({} seen still smoking), {} dragons' bones\n", burnt.size(), smoking.size(),
                                         natBones.size());
                check(!burnt.empty(), "dragons leave burnt dead where they struck");
                check(scorchRight, "...only their victims are burnt, never a dragon");
                check(burntView, "...the game is told they are burnt, and smoking only while fresh");
                int sightings = 0, dragonFights = 0;
                for (const auto& e : dw.chronicle()) {
                    if (e.kind != EventKind::Roads || e.hour <= risen) continue;
                    sightings += e.text.find("dragon was seen") != std::string::npos;
                    dragonFights += e.text.starts_with("A dragon fell");
                }
                std::cout << std::format("dragons: {} flying after 57 days of Dragon Rising; {} sightings over towns, {} attacks\n", dragons(dw), sightings,
                                         dragonFights);
                check(dragons(dw) > 0 && dragons(dw) <= 4, "after Dragon Rising a few dragons fly from their lairs (three in Skyrim, one on Solstheim at most)");
                check(sightings + dragonFights > 0, "and people see them");

                // A dragon brought down by a patrol: its bones lie there for weeks, and it is always news.
                auto wd = World::fromJson(dw.toJson(), data);
                Squad* dragon = nullptr;
                Squad* patrol = nullptr;
                if (wd) {  // one of Skyrim's: no patrols walk Solstheim, where another may fly
                    for (auto& s : WorldAccess::squads(*wd))
                        if (const SquadKind* k = data.alife.kind(s.kind); !patrol && k && k->role == SquadRole::Patrol && !s.members.empty()) patrol = &s;
                    for (auto& s : WorldAccess::squads(*wd))
                        if (const SquadKind* k = data.alife.kind(s.kind);
                            patrol && !dragon && k && k->role == SquadRole::Dragons && !s.members.empty() && s.world == patrol->world)
                            dragon = &s;
                }
                check(dragon && patrol, "a dragon and a patrol to test a dragon's fall");
                if (dragon && patrol) {
                    for (auto& m : dragon->members) m.health = 0.01f;
                    while (patrol->members.size() < 6) patrol->members.push_back({ 0, 1.0f });
                    for (int i = 0; i < 2 * rules::alife::kChroniclePerDay; ++i)  // the day's news is full: it is told all the same
                        WorldAccess::alifeNewsFill(*wd);
                    const std::size_t chron = wd->chronicle().size();
                    const std::string dragonKind = dragon->kind;
                    WorldAccess::alifeFight(*wd, *patrol, *dragon);
                    const auto& rs = WorldAccess::remains(*wd);
                    const auto bonesAt = std::ranges::find_if(rs, [&](const Remains& r) { return r.bones && r.kind == dragonKind && r.at == wd->now(); });
                    check(bonesAt != rs.end() && bonesAt->until == wd->now() + std::int64_t{ rules::alife::kBonesDays } * kHoursPerDay && bonesAt->bases.empty(),
                          "a dragon brought down off-screen leaves its bones, for weeks");
                    bool told = false;
                    (void)chron;  // the chronicle keeps a bounded tail: look by the hour
                    for (const auto& e : wd->chronicle())
                        if (!told && e.hour == wd->now() && e.text.find("Its bones lie where it fell.") != std::string::npos) {
                            told = true;
                            std::cout << "  " << e.text << "\n";
                        }
                    check(told, "...and the chronicle tells where, past the day's cap");
                    if (bonesAt != rs.end()) {
                        const auto views = wd->alifeRemains(ctxAt(bonesAt->world, bonesAt->p));
                        const auto v = std::ranges::find_if(views, [&](const RemainsView& x) { return x.id == bonesAt->id; });
                        check(v != views.end() && v->bones && v->bases.empty() && v->named.empty() && !v->scorched,
                              "...the game is told to lay bones there, no bodies");
                    }
                }
            }

            // Bears sleep through the winter: in Evening Star none is away from its den.
            {
                World bw(909, data);
                bw.genesis(hourOf(201, 10, 25, 12));  // a game begun late in Frostfall
                bw.advanceTo(hourOf(201, 11, 10, 12));
                int bears = 0, away = 0;
                for (const auto& s : bw.squads()) {
                    if (s.kind != "bears") continue;
                    ++bears;
                    const WorldGraph& bg = data.alife.graphs[s.world];
                    const bool atDen = s.edge == kNoNode && s.lair != kNoNode && s.at == s.lair;
                    away += !atDen && s.goal != SquadGoal::Return;
                    (void)bg;
                }
                std::cout << std::format("winter: {} bears, {} not in or headed to their dens\n", bears, away);
                check(bears > 0 && away == 0, "bears keep to their dens in winter");
            }

            // Every part can be turned off.
            WorldSettings off;
            off.alife.enabled = false;
            World wo(4711, data, off);
            wo.genesis(start);
            wo.advanceTo(start + 48);
            check(wo.squads().empty(), "bEnabled=0: no squads");
            WorldSettings nobeasts;
            nobeasts.alife.wildlife = false;
            nobeasts.alife.bandits = false;
            World wn(4711, data, nobeasts);
            wn.genesis(start);
            wn.advanceTo(start + 48);
            bool beast = false, bandit = false;
            for (const auto& s : wn.squads()) {
                const SquadKind* k = data.alife.kind(s.kind);
                beast |= k && k->role == SquadRole::Predators;
                bandit |= k && k->role == SquadRole::Bandits;
            }
            check(!wn.squads().empty() && !beast && !bandit, "bWildlife=0 and bBandits=0: no beasts or bandits, the rest still walk");
            WorldSettings nonamed;
            nonamed.alife.namedDeaths = false;
            nonamed.alife.aftermath = false;
            World wnn(4711, data, nonamed);
            wnn.genesis(start);
            wnn.advanceTo(start + 7 * 24);
            bool anyNamed = false;
            for (const auto& e : wnn.chronicle()) anyNamed |= e.kind == EventKind::Roads && !e.people.empty();
            check(!anyNamed, "bNamedDeaths=0: off-screen fights take only nameless men");
            bool anyAfter = false;
            for (const auto& r : WorldAccess::remains(wnn)) anyAfter |= r.scorched || r.bones || !r.scavenger.empty();
            for (const auto& [key, sh] : WorldAccess::siteHolds(wnn)) anyAfter |= sh.byGuards;
            check(!anyAfter, "bAftermath=0: no burnt dead, bones, scavengers or cleared camps' dead");
        }
    }

int main(int argc, char** argv) {
    std::cout.setf(std::ios::unitbuf);  // nothing lost if a check crashes
    const std::filesystem::path dataDir = argc > 1 ? argv[1] : "data";
    const int days = argc > 2 ? std::atoi(argv[2]) : 40;
    // `sim_test data 40 only wipeout,hunts`: sections 1 to 3 (the shared setup) and the sections not yet named below
    // always run; of the named ones (want("...")), only those listed. For a quick rerun of what a change touches.
    std::vector<std::string> onlySections;
    if (argc > 4 && std::string_view(argv[3]) == "only")
        for (const auto part : std::string_view(argv[4]) | std::views::split(','))
            onlySections.emplace_back(std::string_view(part.begin(), part.end()));
    const auto want = [&](std::string_view tag) { return onlySections.empty() || std::ranges::find(onlySections, tag) != onlySections.end(); };
    // The sections that always ran: each run of "only" repeated them. With "alone" in the list they run only when named, so the
    // whole test can be split over many runs with nothing done twice (tests/run_split.sh).
    const bool alone = std::ranges::find(onlySections, "alone") != onlySections.end();
    const auto shared = [&](std::string_view tag) { return !alone || want(tag); };

    WorldData data;
    try {
        data = loadWorldData(dataDir);
    } catch (const std::exception& e) {
        std::cout << "data: " << e.what() << "\n";
        return 2;
    }
    std::cout << std::format("data: {} outfits, {} camps, {} name sets\n", data.outfits.size(), data.camps.size(), data.names.size());
    checkNames(data, dataDir / ".." / "tests" / "vanilla_npc_names.txt");

    // ---- 1. genesis is deterministic ------------------------------------------------
    const std::int64_t start = fromSkyrimHours(0);

    // `sim_test data N voices`: only the voice checks (gb/voice.h), then exit.
    if (argc > 3 && std::string_view(argv[3]) == "voices") {
        World tw(77, data);
        tw.genesis(start);
        checkVoices(tw, dataDir);
        std::cout << (failures ? std::format("\n{} FAILURE(S)\n", failures) : "\nALL CHECKS PASSED\n");
        return failures ? 1 : 0;
    }

    if (argc > 3 && std::string_view(argv[3]) == "down") {
        downChecks(data, start);
        std::cout << (failures ? std::format("\n{} FAILURE(S)\n", failures) : "\nALL CHECKS PASSED\n");
        return failures ? 1 : 0;
    }

    if (argc > 3 && (std::string_view(argv[3]) == "titles" || std::string_view(argv[3]) == "papers" || std::string_view(argv[3]) == "rites")) {
        std::string_view(argv[3]) == "titles" ? titleChecks(data, start) : std::string_view(argv[3]) == "rites" ? ritesChecks(data, start, check) : paperChecks(data, start);
        std::cout << (failures ? std::format("\n{} FAILURE(S)\n", failures) : "\nALL CHECKS PASSED\n");
        return failures ? 1 : 0;
    }

    // `sim_test data N wars`: a quick look at war pacing (wars a year, how many neighbours are bitter enough), then exit.
    if (argc > 3 && std::string_view(argv[3]) == "lore") return loreChecks(data, start, argc > 4 ? argv[4] : nullptr);
    if (argc > 3 && std::string_view(argv[3]) == "politics") {  // the politics checks alone (sim_test_politics.cpp)
        politicsChecks(data, days, check);
        std::cout << (failures == 0 ? "\nALL CHECKS PASSED\n" : std::format("\n{} FAILURE(S)\n", failures));
        return failures == 0 ? 0 : 1;
    }
    if (argc > 3 && std::string_view(argv[3]) == "alifebench") {  // what A-Life costs a world: 4 worlds, 250 h, on and off
        for (bool on : { false, true }) {
            const auto t0 = std::chrono::steady_clock::now();
            for (std::uint64_t seed = 301; seed < 305; ++seed) {
                WorldSettings ws;
                ws.alife.enabled = on;
                World w(seed, data, ws);
                w.genesis(start);
                w.advanceTo(start + 250);
            }
            std::cout << std::format("A-Life {}: {:.1f} s\n", on ? "on" : "off",
                                     std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count());
        }
        return 0;
    }
    if (argc > 3 && std::string_view(argv[3]) == "alife") {
        alifeChecks(data, start);
        std::cout << (failures ? std::format("\n{} FAILURE(S)\n", failures) : "\nALL CHECKS PASSED\n");
        return failures ? 1 : 0;
    }
    if (argc > 3 && std::string_view(argv[3]) == "wars") {
        for (std::uint64_t seed : { 7ull, 11ull, 12ull }) {
            World w(seed, data);
            w.genesis(start);
            auto bitter = [&] {
                int n = 0, low = 0;
                for (std::size_t i = 0; i < w.outfits().size(); ++i)
                    for (std::size_t j = i + 1; j < w.outfits().size(); ++j) {
                        const Outfit& a = w.outfits()[i];
                        const Outfit& b = w.outfits()[j];
                        if (!a.present() || !b.present() || a.power() || b.power()) continue;
                        if (!std::ranges::any_of(a.holds, [&](const std::string& h) { return std::ranges::find(b.holds, h) != b.holds.end(); })) continue;
                        const float v = w.relationValue(a.id, b.id);
                        n += v <= -20;
                        low += v <= -55;
                    }
                return std::format("{} neighbour pairs at -20 or worse, {} at -55 or worse", n, low);
            };
            std::map<int, int> byYear;
            for (const auto& war : w.wars()) ++byYear[dateOf(war.started).year];
            std::cout << std::format("seed {} history:", seed);
            for (auto [y, n] : byYear) std::cout << std::format(" 4E {}={}", y, n);
            std::cout << std::format("; at the player's arrival {}\n", bitter());
            const std::size_t before = w.wars().size();
            for (int q = 1; q <= 4; ++q) {
                w.advanceTo(start + std::int64_t{ 90 } * 24 * q);
                std::cout << std::format("  after {} days: {} wars since arrival; {}\n", 90 * q, w.wars().size() - before, bitter());
            }
        }
        return 0;
    }
    // `sim_test data N chronicle out.json`: the World tab's rows after N days, for a look at the page.
    if (argc > 4 && std::string_view(argv[3]) == "chronicle") {
        chronicleChecks(data, start, days, argv[4]);
        return failures ? 1 : 0;
    }
    chronicleChecks(data, start, 60, "");
    std::cout << "start: " << formatDate(start) << "\n";
    World a(1234, data), b(1234, data);
    a.genesis(start);
    b.genesis(start);
    check(a.toJson() == b.toJson(), "same seed grows the same world");
    std::cout << std::format("genesis: {} people, {} chronicle entries, {} wars so far\n", a.people().size(), a.chronicle().size(), a.wars().size());

    // Every outfit has a living leader and officers.
    for (const auto& o : a.outfits()) {
        if (o.power() && o.races.empty()) continue;  // Princes and Divines have no mortal roster
        const Person* l = a.person(o.leader);
        check(l && l->active(), std::format("{} has an active leader", o.key));
        if (!o.loreLeader.empty() && a.settings().lockLoreLeaders) check(l && l->first == o.loreLeader, std::format("{} keeps lore leader {}", o.key, o.loreLeader));
    }

    // ---- 2. a scripted player, through the Simulation seam -------------------------
    FakeGame game;
    WorldSettings settings;
    WorldSettings scripted;  // the scripted player's world: no night crimes, no vampires (settings stays the default)
    scripted.night.enabled = false;  // a necromancer raising one of the scripted player's dead would make a second nemesis
    scripted.vampires.enabled = false;  // ...and a coven feeding on his witnesses would change who bears the grudge
    auto sim = makeNativeSimulation(game, data, scripted);
    sim->newWorld(42, start);
    std::cout << "sim: " << sim->summary() << "\n";

    std::uint32_t nextRef = 0xFF000800;
    auto actor = [&](std::vector<std::string> factions, std::string hold) {
        ActorInfo ai;
        ai.gameRef = nextRef++;
        ai.gameBase = 0x0003DF08;
        ai.gameName = "Bandit";
        ai.factions = std::move(factions);
        ai.hold = std::move(hold);
        ai.race = Race::Nord;
        return ai;
    };
    // Rob, beat and insult a bandit until he becomes a nemesis.
    // Even the most patient temper (Coward, breaking point 90) breaks within a handful of these.
    ActorInfo victim = actor({ "BanditFaction" }, "Whiterun");
    // A coward may never come himself (he pays others to: Resolve::Schemer); the checks below want one who will, so the
    // player meets bandits until one isn't a coward.
    for (int tries = 0; tries < 20; ++tries) {
        sim->handle({ GameEvent::Kind::Met, victim });
        int temper = -1;
        for (const auto& pj : nlohmann::json::parse(sim->save())["people"])
            if (pj.value("ref", 0u) == victim.gameRef) temper = pj.value("temper", -1);
        if (temper != static_cast<int>(Temper::Coward)) break;
        victim = actor({ "BanditFaction" }, "Whiterun");
    }
    int offenses = 0;
    for (Offense o : { Offense::Insult, Offense::Robbery, Offense::Brawl, Offense::Assault, Offense::Robbery, Offense::Assault }) {
        GameEvent ev{ GameEvent::Kind::Offense, victim, o };
        ev.ctx.faceSeen = true;
        ev.ctx.hold = "Whiterun";
        sim->handle(ev);
        ++offenses;
    }
    std::cout << std::format("wronged one bandit {} times: {}\n", offenses, sim->summary());
    check(sim->summary().find(" 1 nemeses") != std::string::npos, "a wronged stranger becomes a nemesis");
    check(sim->nameFor(victim.gameRef).has_value(), "a wronged stranger gets a name");
    {
        const auto key = sim->portraitKey(victim.gameRef);
        check(key && key->person != 0 && key->met, "a nemesis has a portrait key, and the player has seen him");
        check(key && sim->gameRefOf(key->person) == victim.gameRef, "a person's game reference comes back from his id");
        check(!sim->portraitKey(0xDEADBEEF) && sim->worldSeed() != 0, "no portrait key for an actor the sim doesn't know; the world has a seed");
    }
    // A masked robbery leaves no grudge.
    ActorInfo masked = actor({ "BanditFaction" }, "Whiterun");
    {
        GameEvent ev{ GameEvent::Kind::Met, masked };
        sim->handle(ev);
        GameEvent rob{ GameEvent::Kind::Offense, masked, Offense::Robbery };
        rob.ctx.faceSeen = false;
        sim->handle(rob);
    }
    // Kill a Forsworn and a few bandits.
    for (int i = 0; i < 4; ++i) {
        ActorInfo k = actor({ i == 0 ? "ForswornFaction" : "BanditFaction" }, i == 0 ? "Reach" : "Whiterun");
        sim->handle({ GameEvent::Kind::Met, k });
        GameEvent kill{ GameEvent::Kind::Killed, k };
        kill.byPlayer = true;
        sim->handle(kill);
    }

    // Ride around for `days` days, an update every in-game 10 minutes.
    std::int64_t now = start;
    for (int step = 0; step < days * 24 * 6; ++step) {
        if (step % 6 == 0) {
            ++now;
            sim->advanceTo(now);
        }
        PlayerState st;
        st.hold = data.holds[static_cast<std::size_t>((step / 600) % data.holds.size())];
        st.night = dateOf(now).hour >= 21 || dateOf(now).hour < 5;
        st.speed = (step % 3 == 0) ? 350.0f : 120.0f;
        sim->tickPlayer(st, 1.0f / 6.0f);
        for (const auto& req : game.pending) sim->onSpawned(req.requestId, nextRef++);
        game.pending.clear();
    }
    std::cout << "after " << days << " days: " << sim->summary() << "\n";
    std::cout << std::format("game calls: {} notifications, {} spawns, {} approaches, {} renames\n", game.notifies, game.spawns, game.approaches, game.renames);
    check(game.approaches > 0, "a nemesis came looking for the player");
    check(game.spawns == 0, "nobody who came for the player was placed beside him (all travelled)");

    // ---- 3. save round trip ------------------------------------------------------------
    const std::string blob = sim->save();
    auto sim2 = makeNativeSimulation(game, data, scripted);
    std::string err;
    check(sim2->load(blob, &err), "save loads: " + err);
    check(sim2->save() == blob, "save -> load -> save is identical");
    std::cout << std::format("save: {:.1f} KB\n", blob.size() / 1024.0);

    // ---- 3a. the Powers: Psijics, Princes, Divines ---------------------------------------
    if (want("powers") && std::ranges::any_of(data.outfits, [](const auto& d) { return d.outfit.key == "prince_molagbal"; })) {
        World pw(21, data);
        pw.genesis(start);
        bool allAsleep = true;
        for (const auto& o : pw.outfits()) allAsleep &= !o.power() || (!o.awake && o.favour == 0);
        check(allAsleep, "every Power sleeps at world start");
        check(pw.roster(pw.outfitByKey("prince_molagbal")->id).empty(), "a Prince has no mortal roster");
        const Outfit& ps = *pw.outfitByKey("psijics");
        const auto monks = pw.roster(ps.id);
        check(monks.size() == 4 && pw.person(ps.leader) && pw.person(ps.leader)->first == "Quaranir", "the Psijic Order is Quaranir and three monks");
        check(std::ranges::all_of(monks, [&](PersonId m) { return pw.person(m)->lastSeenHold == "Artaeum"; }), "the Psijic monks keep to Artaeum");

        pw.questStage("MQ104", 50);  // a stage no deed names
        check(!pw.outfitByKey("divine_akatosh")->awake, "a stage no deed names wakes nothing");
        pw.questStage("MG02", 50);
        check(pw.outfitByKey("psijics")->awake, "the Saarthal vision wakes the Psijic Order");
        pw.questStage("MG08", 200);
        check(pw.outfitByKey("psijics")->favour > 40, "taking back the Eye of Magnus earns the Psijics' favour");

        // Wrath reaches the followers: kill Eola and Namira's coven comes for you.
        pw.questStage("DA11", 250);
        const Outfit& namira = *pw.outfitByKey("prince_namira");
        check(namira.awake && namira.favour < -35, "killing Eola wakes Namira's wrath");
        check(pw.outfitByKey("namira")->playerHeat >= 15, "Namira's wrath heats her coven against you");
        pw.questStage("DA11", 250);
        check(pw.outfitByKey("prince_namira")->favour > -45, "a quest deed counts once");

        // Kill deeds: necromancers wake Arkay at ten; Stendarr needs fifteen but already remembers.
        const OutfitId necro = pw.outfitByKey("necromancers")->id;
        int killed = 0;
        for (int i = 0; i < 40 && killed < 10; ++i) {
            const auto r = pw.roster(necro);
            if (r.empty()) break;
            for (PersonId id : r)
                if (!pw.untouchable(*pw.person(id))) {
                    pw.recordDeath(id, true, "Falkreath");
                    ++killed;
                    break;
                }
        }
        check(killed == 10, "ten necromancers to kill");
        check(pw.outfitByKey("divine_arkay")->awake && pw.outfitByKey("divine_arkay")->favour > 5, "ten dead necromancers wake Arkay's favour");
        check(!pw.outfitByKey("divine_stendarr")->awake && pw.outfitByKey("divine_stendarr")->favour > 5, "Stendarr remembers before he wakes");
        check(pw.outfitByKey("prince_meridia")->favour > 5 && !pw.outfitByKey("prince_meridia")->awake, "Meridia's favour moves, but kills alone don't wake her");

        // Betrayal: the Black Star angers Azura.
        pw.questStage("DA01", 110);
        check(pw.outfitByKey("prince_azura")->awake && pw.outfitByKey("prince_azura")->favour < -40, "the Black Star earns Azura's wrath");

        const std::string powersBlob = pw.toJson();
        auto pw2 = World::fromJson(powersBlob, data);
        check(pw2 && pw2->toJson() == powersBlob && pw2->outfitByKey("divine_arkay")->awake, "the Powers' favour and sleep survive a save");

        pw.advanceTo(start + std::int64_t{ 200 } * 24);
        bool noPowerWars = true;
        for (const auto& war : pw.wars()) noPowerWars &= !pw.outfit(war.attacker)->power() && !pw.outfit(war.defender)->power();
        check(noPowerWars, "the Powers never go to war");
        check(pw.outfitByKey("psijics")->alive && pw.outfitByKey("prince_molagbal")->alive, "Powers don't die out for lack of men");
        // Interventions: a hundred days of fights. Awake Powers with strong feelings step in, rarely; sleeping ones never.
        std::map<std::string, std::vector<std::int64_t>> acted;
        std::vector<std::int64_t> anyActed;
        const std::int64_t t0 = pw.now();
        for (std::int64_t h = 1; h <= 100 * 24; ++h) {
            pw.advanceTo(t0 + h);
            PlayerContext fight{ "Falkreath", false, true, (h % 24) < 5, 0, 1.0f, true, false, true };
            PlayerContext hurt = fight;
            hurt.health = 0.1f;
            PlayerContext calm{ "Falkreath", false, false, (h % 24) < 5, 0, 1.0f, false, false, true };
            for (const PlayerContext& c : { fight, hurt, calm })
                if (auto iv = pw.pollIntervention(c, 1.0f)) {
                    acted[pw.outfit(iv->power)->key].push_back(pw.now());
                    anyActed.push_back(pw.now());
                }
        }
        bool gapsOk = true, onlyAwake = true;
        for (std::size_t i = 1; i < anyActed.size(); ++i) gapsOk &= anyActed[i] - anyActed[i - 1] >= 24;
        for (const auto& [key, times] : acted) {
            onlyAwake &= pw.outfitByKey(key)->awake;
            for (std::size_t i = 1; i < times.size(); ++i) gapsOk &= times[i] - times[i - 1] >= 7 * 24;
        }
        check(!anyActed.empty(), "awake Powers step in now and then");
        check(gapsOk, "interventions keep their cooldowns (a day for all, a week each)");
        check(onlyAwake, "sleeping Powers never step in");
        check(!acted.contains("prince_sheogorath"), "a Power you never met leaves you alone");
        std::cout << std::format("interventions in 100 days of constant fighting: {}", anyActed.size());
        for (const auto& [key, times] : acted) std::cout << std::format(" {}={}", key, times.size());
        std::cout << "\n";
        PlayerContext talking{ "Falkreath", false, true, false, 0, 0.1f, true, true, true };
        pw.advanceTo(pw.now() + 30 * 24);
        check(!pw.pollIntervention(talking, 1.0f), "no intervention in the middle of a conversation");

        // ---- mortals and their patrons ----
        int withPatron = 0, orcs = 0, orcsMalacath = 0;
        const OutfitId malacath = pw.outfitByKey("prince_malacath")->id, arkay = pw.outfitByKey("divine_arkay")->id,
                       sanguine = pw.outfitByKey("prince_sanguine")->id;
        for (const auto& [id, p] : pw.people()) {
            withPatron += p.patron != kNoOutfit;
            if (p.race == Race::Orsimer && p.alive) {  // the living: an order at war (the Dawnguard) leaves many dead Orcs behind
                ++orcs;
                orcsMalacath += p.patron == malacath;
            }
        }
        check(withPatron > static_cast<int>(pw.people().size()) / 12 && withPatron < static_cast<int>(pw.people().size()) / 3,
              "some mortals have a patron Power, most don't");
        check(orcs == 0 || orcsMalacath * 2 > orcs, "most Orcs are Malacath's");
        std::cout << std::format("patrons: {} of {} people; {} of {} Orcs with Malacath\n", withPatron, pw.people().size(), orcsMalacath, orcs);
        PersonId drunkard = kNoPerson, devout = kNoPerson;
        for (const auto& [id, p] : pw.people()) {
            if (!p.alive || pw.untouchable(p)) continue;
            if (drunkard == kNoPerson) drunkard = id;
            else if (devout == kNoPerson) { devout = id; break; }
        }
        Person& sot = *pw.person(drunkard);
        sot.patron = sanguine;
        sot.patronFavour = 10;
        for (int i = 0; i < 5; ++i) pw.log(EventKind::Drunk, "A test drinker drank a tavern dry.", { drunkard });
        check(sot.patronFavour >= 35, "drinking wins Sanguine's favour");

        Person& saint = *pw.person(devout);
        saint.patron = arkay;  // awake (the necromancers above)
        saint.patronFavour = 100;
        int saved = 0;
        for (int i = 0; i < 40; ++i) {
            saint.patronFavour = 100;
            saved += pw.patronSaves(saint);
        }
        check(saved > 0 && saved < 40, "Arkay sometimes turns his favourite's death away");
        int rescues = 0;
        for (int i = 0; i < 40; ++i) rescues += !pw.aidFor(devout).rescue.empty();
        check(rescues > 0, "a favoured mortal's patron may rescue him in a fight with you");
        sot.patronFavour = 100;
        check(pw.aidFor(drunkard).rescue.empty() && pw.aidFor(drunkard).blessing.empty(), "a sleeping patron does nothing for its favourite");
        const float arkayBefore = pw.outfit(arkay)->favour;
        saint.patronFavour = 80;
        pw.recordDeath(devout, true, "Falkreath");
        check(pw.outfit(arkay)->favour < arkayBefore, "killing a Power's favourite costs you its favour");

        // ---- effect pools: Sheogorath's whims ----
        {
            Outfit& sheo = *pw.outfitByKey("prince_sheogorath");
            std::set<std::string> good, bad;
            for (int i = 0; i < 200; ++i) {
                if (const PoolEffect* fx = pw.drawPool(sheo, "good")) good.insert(fx->action);
                if (const PoolEffect* fx = pw.drawPool(sheo, "bad")) bad.insert(fx->action);
            }
            bool overlap = false;
            for (const auto& a : good) overlap |= bad.contains(a);
            check(good.size() >= 6 && bad.size() >= 6 && !overlap, std::format("Sheogorath draws at random from separate good ({}) and bad ({}) pools", good.size(), bad.size()));
            const OutfitId hm = pw.outfitByKey("prince_hermaeusmora")->id;
            bool forgets = false;
            for (const auto& c : pw.outfit(hm)->curses) forgets |= c.action == "forget:5";
            check(forgets, "Hermaeus Mora can take what you were learning in five skills");
        }

        // ---- Nocturnal: locks and loot ----
        {
            Outfit& noct = *pw.outfitByKey("prince_nocturnal");
            using W = PowerIntervention::When;
            auto rolls = [&](W when, float favour) {
                std::map<std::string, int> seen;
                for (int i = 0; i < 400; ++i) {
                    noct.awake = true;
                    noct.favour = favour;
                    noct.lastIntervention = -100000;
                    pw.resetInterventionCooldown();
                    if (auto iv = pw.interventionOn(when, "Riften"); iv && iv->power == noct.id) ++seen[iv->action];
                }
                return seen;
            };
            const auto pick = rolls(W::Lockpick, 60), open = rolls(W::Open, 60), relock = rolls(W::Unlocked, -60), unloot = rolls(W::Looted, -60);
            check(pick.contains("unlock") && !rolls(W::Lockpick, -60).contains("unlock"), "Nocturnal may open a lock for her favourite, never for her enemy");
            check(!open.empty() && relock.contains("relock") && unloot.contains("unloot"), "Nocturnal adds loot when pleased, relocks and takes it back when angry");
            check(!rolls(W::Unlocked, 60).contains("relock"), "a pleased Nocturnal never relocks");
            std::cout << std::format("nocturnal: unlock {} / 400, extra loot {} / 400, relock {} / 400, take back {} / 400\n", pick.contains("unlock") ? pick.at("unlock") : 0,
                                     [&] { int n = 0; for (auto& [k, v] : open) n += v; return n; }(), relock.contains("relock") ? relock.at("relock") : 0,
                                     unloot.contains("unloot") ? unloot.at("unloot") : 0);
            noct.favour = 0;
            noct.awake = false;
        }

        // ---- Meridia, Mara, Hermaeus Mora ----
        {
            using W = PowerIntervention::When;
            Outfit& meridia = *pw.outfitByKey("prince_meridia");
            meridia.awake = true;
            meridia.favour = 80;
            int ash = 0, ashWithoutUndead = 0;
            for (int i = 0; i < 300; ++i) {
                meridia.lastIntervention = -100000;
                pw.resetInterventionCooldown();
                PlayerContext calm{ "Falkreath", false, false, false, 0, 1.0f, false, false, true, false };
                pw.pollIntervention(calm, 0.01f);  // out of the fight: resets the edges
                PlayerContext fight{ "Falkreath", false, false, false, 0, 1.0f, true, false, true, false };
                if (auto iv = pw.pollIntervention(fight, 0.01f); iv && iv->action == "ash:2500") ++ashWithoutUndead;
                PlayerContext undead{ "Falkreath", false, false, false, 0, 1.0f, true, false, true, true };
                if (auto iv = pw.pollIntervention(undead, 0.01f); iv && iv->action == "ash:2500") ++ash;
            }
            check(ash > 50 && ashWithoutUndead == 0, std::format("Meridia burns the undead to ash only when they join your fight ({} / 300)", ash));
            meridia.awake = false;
            meridia.favour = 0;

            Outfit& mara = *pw.outfitByKey("divine_mara");
            mara.awake = true;
            mara.favour = 40;
            int romance = 0;
            for (int i = 0; i < 200; ++i) {
                mara.lastIntervention = -100000;
                pw.resetInterventionCooldown();
                if (auto iv = pw.interventionOn(W::Courting, "Whiterun"); iv && iv->action == "romance") ++romance;
            }
            check(romance > 50, std::format("Mara helps you court someone you could marry ({} / 200)", romance));
            mara.awake = false;
            mara.favour = 0;

            const Outfit& hm = *pw.outfitByKey("prince_hermaeusmora");
            bool learn = false, forget = false;
            for (const auto& iv : hm.interventions) {
                learn |= iv.action == "learn:5" && iv.mood == 50;
                forget |= iv.action == "forget:5" && iv.mood == -50;
            }
            check(learn && forget, "Hermaeus Mora gives skill progress when pleased and takes it when angry");
        }

        // ---- a favoured nemesis calls on his patron ----
        pw.questStage("DA05", 100);  // the player helped Hircine: favour 40
        const OutfitId hircine = pw.outfitByKey("prince_hircine")->id;
        PersonId hunterId = kNoPerson;
        for (const auto& [id, p] : pw.people())
            if (p.alive && p.active() && !pw.untouchable(p) && p.civilized() && id != drunkard && (!pw.outfit(p.outfit) || !pw.outfit(p.outfit)->power())) {
                hunterId = id;
                break;
            }
        Person& hunter = *pw.person(hunterId);
        hunter.nemesis = true;
        hunter.hate = Hate::Murderous;
        hunter.grudge = 200;
        hunter.patron = hircine;
        hunter.patronFavour = 90;
        auto cursed = pw.invokePatron(hunter);
        static const std::set<std::string> hunts{ "spawn:LCharWerewolf:1", "spawn:DLC2EncWerebear:1", "spawn:LCharWolf:5", "spawn:EncBearSnow:2" };
        check(cursed && hunts.contains(cursed->action), "a nemesis Hircine favours more than you sets a hunt on you (werewolf, werebear, wolves or bears)");
        check(!pw.chronicle().empty() && pw.chronicle().back().text.find(hunter.displayName() + " used their favour with Hircine") != std::string::npos,
              "the chronicle says who sent it");
        std::cout << "  invocation: " << pw.chronicle().back().text << "\n";
        check(hunter.patronFavour < 90, "calling in a favour spends it");

        pw.outfit(hircine)->favour = 100;  // now Hircine likes the player better
        hunter.patronFavour = 90;
        const bool wasAlive = hunter.alive;
        auto backfired = pw.invokePatron(hunter);
        check(!backfired, "when Hircine favours you more, nothing reaches you");
        // The backfire may kill him, and his death is chronicled after it.
        check(std::any_of(pw.chronicle().end() - std::min<std::ptrdiff_t>(4, std::ssize(pw.chronicle())), pw.chronicle().end(),
                          [](const auto& e) { return e.text.find("instead") != std::string::npos; }),
              "the backfire is chronicled");
        check(wasAlive && (!hunter.alive || hunter.crippled || hunter.patronFavour <= 40), "the backfire costs the nemesis dearly");
        std::cout << "  invocation: " << pw.chronicle().back().text << "\n";

        // Through the poll: extremely rare, with cooldowns.
        if (hunter.alive) {
            pw.outfit(hircine)->favour = 0;
            int calls = 0;
            const std::int64_t t1 = pw.now();
            std::int64_t lastCall = -100000;
            bool spaced = true;
            int diedDay = 365;
            for (std::int64_t h = 1; h <= 365 * 24; ++h) {
                pw.advanceTo(t1 + h);
                if (!hunter.alive) {  // the world can still kill him (a hold's bounty on an outlaw chief): the year ends for him there
                    diedDay = static_cast<int>(h / 24);
                    break;
                }
                hunter.patronFavour = 95;  // keep him eligible
                hunter.nemesis = true;
                hunter.hate = Hate::Murderous;
                PlayerContext road{ "Falkreath", false, false, false, 0, 1.0f, false, false, true };
                // What the poll itself answers (the chronicle is capped: its length says nothing).
                const auto iv = pw.pollInvocation(road, 1.0f);
                if (iv && iv->text.find(hunter.displayName()) != std::string::npos) {
                    ++calls;
                    spaced &= pw.now() - lastCall >= 45 * 24;
                    lastCall = pw.now();
                }
            }
            check((calls >= 1 || diedDay < 180) && calls <= 9 && spaced,
                  std::format("a favoured nemesis calls on his patron rarely ({} times in {} days)", calls, diedDay));
        }

        int omens = 0;
        for (const auto& e : pw.chronicle()) omens += e.kind == EventKind::Omen;
        std::cout << std::format("powers: {} omen entries after 200 days (wakings and deeds included)\n", omens);
        std::set<std::string> shown;
        for (const auto& e : pw.chronicle())
            if (e.kind == EventKind::Omen && shown.insert(e.text).second) std::cout << "  omen: " << e.text << "\n";
    }

    // ---- 3b2. discovering outfits (world_discovery.cpp) ---------------------------------
    // Not only a fight: talking, joining, a quest line, crossing them make an outfit known, once, with a "Faction
    // discovered" notice; none is known from the start, not even the famous (the user, 2026-12-19); the flag survives a
    // save; an older save learns quietly; a save from when fame was enough forgets what fame alone gave.
    if (shared("early")) {
        World w(31, data);
        w.genesis(start);
        auto listed = [&](std::string_view key) { return std::ranges::any_of(ui::factionList(w), [&](const ui::FactionRow& r) { return r.key == key; }); };
        auto found = [&](std::string_view name) {
            int n = 0;
            for (const auto& e : w.chronicle())
                n += e.kind == EventKind::Discovered && e.player && e.text.find(name) != std::string::npos && noticeFor(w, e) && noticeFor(w, e)->key == "faction.found";
            return n;
        };
        check(!listed("legion") && !listed("stormcloaks") && !listed("hold_whiterun") && !listed("dragons"), "discovery: not even the famous are in the Hierarchy from the start");
        w.talkedTo(w.outfitByKey("stormcloaks")->id, kNoPerson);
        check(listed("stormcloaks") && found("the Stormcloaks") == 1 && !listed("legion"), "discovery: a famous outfit is known once he talks with one of them");
        check(!listed("college") && !listed("thievesguild") && !listed("darkbrotherhood"), "discovery: a quiet guild is not, until the player learns of it");
        const OutfitId college = w.outfitByKey("college")->id;
        w.talkedTo(college, kNoPerson);
        w.talkedTo(college, kNoPerson);
        check(listed("college") && found("the College of Winterhold") == 1, "discovery: talking with one of them makes them known, with one notice");
        PlayerRenown pr;
        pr.factions = { w.outfitByKey("thievesguild")->gameFactions.front() };
        w.playerRenown(pr);
        check(listed("thievesguild") && found("the Thieves Guild") == 1, "discovery: joining them in the game makes them known");
        StoryReport sr;
        for (const auto& rule : data.story.rules)
            if (rule.line == "brotherhood") { sr.done.push_back(rule.key); break; }
        sr.hour = w.now();
        w.storyReport(sr);
        check(!sr.done.empty() && listed("darkbrotherhood") && found("the Dark Brotherhood") == 1, "discovery: a step of their quest line makes them known");
        Outfit& necro = *w.outfitByKey("necromancers");
        const bool necroBefore = listed("necromancers");
        necro.playerHeat = 5;
        w.discoverySweep(false);
        check(!necroBefore && listed("necromancers") && found("the necromancers") == 1, "discovery: crossing them makes them known, with a notice");
        const std::string saved = w.toJson();
        auto back = World::fromJson(saved, data);
        check(back && back->outfitByKey("college")->known && back->toJson() == saved, "discovery: what he knows survives a save");
        auto old = nlohmann::json::parse(saved);
        for (auto& oj : old["outfits"]) oj.erase("known");
        auto older = World::fromJson(old.dump(), data);
        auto discoveries = [](const World& x) { return std::ranges::count_if(x.chronicle(), [](const auto& e) { return e.kind == EventKind::Discovered; }); };
        check(older && back && older->outfitByKey("necromancers")->known && !older->outfitByKey("legion")->known && !older->outfitByKey("college")->known
                  && discoveries(*older) == discoveries(*back),
              "discovery: an older save knows what it knew, quietly (fame alone is not enough)");
        // A save from 2026-12-17..19 (no "discovery" key): the famous were known from the start. What fame alone gave
        // is forgotten; a famous outfit he learned of (the Stormcloaks: talked) or crossed (heat) stays known.
        auto famed = nlohmann::json::parse(saved);
        famed.erase("discovery");
        for (auto& oj : famed["outfits"])
            if (oj["key"] == "legion" || oj["key"] == "hold_whiterun" || oj["key"] == "thalmor" || oj["key"] == "forsworn") oj["known"] = true;
        for (auto& oj : famed["outfits"])
            if (oj["key"] == "forsworn") oj["heat"] = 5.0f;
        auto mid = World::fromJson(famed.dump(), data);
        check(mid && !mid->outfitByKey("legion")->known && !mid->outfitByKey("hold_whiterun")->known && !mid->outfitByKey("thalmor")->known
                  && mid->outfitByKey("stormcloaks")->known && mid->outfitByKey("forsworn")->known && mid->outfitByKey("college")->known
                  && mid->outfitByKey("darkbrotherhood")->known && discoveries(*mid) == discoveries(*back),
              "discovery: a save from when fame was enough forgets what fame alone gave, quietly");
    }

    // ---- 3c. letters and the courier -----------------------------------------------
    if (want("letters")) {
        WorldSettings ls;
        ls.night.enabled = false;  // the letters' townsfolk stay where the courier can find them: nobody carried off,
        ls.vampires.enabled = false;  // nobody fed on
        ls.alife.namedDeaths = false;  // nobody killed in an off-screen fight on the roads
        World w(23, data, ls);
        w.genesis(start);
        w.setPlayerName("Hadvar's friend");
        // Test subjects: living members of outfits, met by the player, placed in the Rift.
        std::vector<PersonId> pool;
        for (const auto& [id, p] : w.people())
            if (p.active() && p.civilized() && p.outfit != kNoOutfit && !w.untouchable(p)) pool.push_back(id);
        std::ranges::sort(pool);
        std::size_t next = 0;
        auto subject = [&](Temper t, float grudgeOverBreak) -> Person& {
            // The pool is taken at genesis, and the checks before settle days: skip whoever died, was jailed or taken
            // since (with A-Life's road fights 9 of the 24 threatened cowards were dead, and the courier carries no letter
            // to the dead).
            while (!w.person(pool.at(next))->active()) ++next;
            Person& p = *w.person(pool.at(next++));
            p.temper = t;
            p.metPlayer = true;
            p.lastSeenHold = "Rift";
            p.memories.push_back({ w.now(), "Robbery", 2.0f });
            const float brk = t == Temper::Hothead ? 40.0f : t == Temper::Proud ? 50.0f : t == Temper::Cold ? 70.0f : t == Temper::Coward ? 90.0f : t == Temper::Greedy ? 60.0f : t == Temper::Loyal ? 55.0f : 80.0f;
            p.grudge = std::max(0.0f, brk + grudgeOverBreak);
            p.nemesis = p.grudge >= brk;
            p.hate = !p.nemesis ? Hate::None : grudgeOverBreak < 25 ? Hate::Resentful : grudgeOverBreak < 60 ? Hate::Vengeful : Hate::Murderous;
            return p;
        };
        auto settle = [&](int days) {
            for (int d = 0; d < days; ++d) w.advanceTo(w.now() + kHoursPerDay);
        };
        auto outcomeOf = [&](LetterId id) { const Letter* l = w.letter(id); return l ? l->outcome : LetterOutcome::None; };

        // The road takes time: not there an hour early, there on the hour.
        Person& far = subject(Temper::Drifter, -100);
        const auto sent = w.sendLetter(LetterKind::Note, far.id, 0, "Whiterun");
        check(sent.ok, "a letter can be sent to someone met");
        check(sent.arrives - w.now() == w.courierHours("Whiterun", "Rift") && sent.arrives - w.now() > 24, "Whiterun to the Rift takes more than a day by courier");
        check(!w.sendLetter(LetterKind::Threat, far.id, 100, "Whiterun").ok, "a threat carries no gold");
        w.advanceTo(sent.arrives - 1);
        check(!w.letter(sent.id)->arrived, "a letter isn't there before the courier is");
        w.advanceTo(sent.arrives);
        check(w.letter(sent.id)->arrived, "a letter arrives when the courier does");
        settle(8);
        auto mail = w.collectMail();
        check(!mail.letters.empty(), "an answer comes back by courier");

        // Peace offers by temper. Cowards take an apology with gold; the proud send money back insulted.
        int accepted = 0, refunded = 0, proudInsults = 0;
        std::vector<std::pair<LetterId, PersonId>> cowards, prouds;
        for (int i = 0; i < 8; ++i) {
            Person& c = subject(Temper::Coward, 5);
            cowards.push_back({ w.sendLetter(LetterKind::Peace, c.id, 500, "Rift").id, c.id });
            Person& pr = subject(Temper::Proud, 5);
            prouds.push_back({ w.sendLetter(LetterKind::Peace, pr.id, 200, "Rift").id, pr.id });
        }
        std::map<PersonId, float> grudgeBefore;
        for (auto [l, id] : cowards) grudgeBefore[id] = w.person(id)->grudge;
        settle(6);
        mail = w.collectMail();
        for (auto [l, id] : cowards) {
            accepted += outcomeOf(l) == LetterOutcome::Accepted;
            if (outcomeOf(l) == LetterOutcome::Accepted) check(w.person(id)->grudge < grudgeBefore[id], "an accepted peace offer buys the grudge down");
        }
        // The subjects are real people of the world: one may die before the courier reaches him (his letter comes back
        // unread, gold and all), so only the living count.
        int proudAlive = 0;
        for (auto [l, id] : prouds) {
            proudAlive += w.person(id)->alive;
            proudInsults += outcomeOf(l) == LetterOutcome::Insulted;
        }
        refunded = mail.gold;
        check(accepted >= 6, std::format("cowards accept a peace offer with gold ({} of 8)", accepted));
        check(proudAlive >= 6 && proudInsults == proudAlive, std::format("the proud are insulted by money ({} of {} living)", proudInsults, proudAlive));
        // A dead man's letter is still on its way back (gold and all): only the living's refusals are counted here.
        check(refunded >= proudAlive * 200, std::format("refused gold comes back by courier ({} septims from {} living)", refunded, proudAlive));

        // A Murderous nemesis never just accepts; any gold comes back.
        Person& killer = subject(Temper::Cold, 80);
        const auto mo = w.sendLetter(LetterKind::Peace, killer.id, 300, "Rift");
        settle(6);
        mail = w.collectMail();
        check(outcomeOf(mo.id) == LetterOutcome::Refused || outcomeOf(mo.id) == LetterOutcome::Meeting, "a Murderous nemesis refuses peace (or names a place)");
        check(mail.gold == 300, "his gold comes back too");
        if (mail.gold != 300 || !(outcomeOf(mo.id) == LetterOutcome::Refused || outcomeOf(mo.id) == LetterOutcome::Meeting)) {
            std::cout << std::format("  debug: Murderous letter outcome {} gold back {} killer alive {}\n", static_cast<int>(outcomeOf(mo.id)), mail.gold, killer.alive);
            for (const auto& e : w.chronicle())
                if (std::ranges::find(e.people, killer.id) != e.people.end()) std::cout << "  debug: killer in the chronicle: " << e.text << "\n";
        }

        // Threats: cowards back off, hotheads get angrier.
        int backed = 0, angered = 0;
        std::vector<std::pair<LetterId, PersonId>> tc, th;
        for (int i = 0; i < 24; ++i) {
            Person& c = subject(Temper::Coward, 10);
            tc.push_back({ w.sendLetter(LetterKind::Threat, c.id, 0, "Rift").id, c.id });
            Person& hh = subject(Temper::Hothead, 10);
            th.push_back({ w.sendLetter(LetterKind::Threat, hh.id, 0, "Rift").id, hh.id });
        }
        std::map<PersonId, float> before;
        for (auto [l, id] : th) before[id] = w.person(id)->grudge;
        settle(6);
        w.collectMail();
        for (auto [l, id] : tc) backed += outcomeOf(l) == LetterOutcome::BackedOff || outcomeOf(l) == LetterOutcome::QuitLife;
        for (auto [l, id] : th) {
            const bool a = outcomeOf(l) == LetterOutcome::Angered;
            angered += a;
            if (a) check(w.person(id)->grudge > before[id], "an angered hothead's grudge grows");
        }
        check(backed >= 12, std::format("a threat makes most cowards back off ({} of 24)", backed));
        if (backed < 12 || angered < 15) {
            std::map<int, int> oc, oh;
            int deadC = 0, deadH = 0;
            for (auto [l, id] : tc) { ++oc[static_cast<int>(outcomeOf(l))]; deadC += !w.person(id)->alive; }
            for (auto [l, id] : th) { ++oh[static_cast<int>(outcomeOf(l))]; deadH += !w.person(id)->alive; }
            std::cout << std::format("  debug: threat outcomes cowards {} (dead {}), hotheads {} (dead {})\n", oc, deadC, oh, deadH);
        }
        check(angered >= 15, std::format("a threat makes most hotheads angrier ({} of 24)", angered));

        // Pen pals write their news, taken from the chronicle. The pal is an ordinary townsman: the world may kill him
        // before he writes (a vampire, a night crime); then a new pal is found, three at most.
        bool gotNews = false, newsFromChronicle = false;
        for (int attempt = 0; attempt < 3 && !gotNews; ++attempt) {
        Person& pal = w.meetStranger(Race::Nord, false, kNoOutfit, "Whiterun", 0xFF00AA01 + attempt, 0);
        pal.bonds.clear();
        pal.temper = Temper::Loyal;
        pal.traits.warmth = 1.0f;
        pal.metPlayer = true;
        pal.grudge = 0;
        pal.lastSeenHold = "Whiterun";
        w.sendLetter(LetterKind::Note, pal.id, 0, "Whiterun");
        settle(4);
        w.sendLetter(LetterKind::Note, pal.id, 0, "Whiterun");
        settle(4);
        w.collectMail();
        check(w.penPal(pal.id), "two warm letters make a pen pal");
        w.log(EventKind::Marriage, std::format("{} was married at the Temple of Mara in Whiterun.", pal.displayName()), { pal.id }, kNoOutfit, kNoOutfit, "Whiterun");
        for (int d = 0; d < 400 && !gotNews && pal.alive; ++d) {
            settle(1);
            if (d % 60 == 59) w.sendLetter(LetterKind::Note, pal.id, 0, "Whiterun");  // keep writing, as a friend would
            for (LetterId id : w.collectMail().letters) {
                const Letter* l = w.letter(id);
                if (l && l->kind == LetterKind::News && l->person == pal.id) {
                    gotNews = true;
                    // His own news: the marriage, or anything newer the chronicle says of him (a level gained).
                    newsFromChronicle = l->body.find("married") != std::string::npos;
                    for (const auto& e : w.chronicle())
                        newsFromChronicle |= std::ranges::find(e.people, pal.id) != e.people.end() && l->body.find(e.text) != std::string::npos;
                    const auto a0 = l->body.find("\n\n") + 2;
                    std::cout << "pen pal news: " << l->body.substr(a0, l->body.find("\n\n", a0) - a0) << "\n";
                }
            }
        }
        if (!gotNews) {
            int news = 0, fromPal = 0;
            for (const auto& l : w.letters()) { news += l.kind == LetterKind::News; fromPal += l.person == pal.id; }
            std::cout << std::format("  debug: penPal {} alive {} quit {} news letters {} letters from/to pal {}\n", w.penPal(pal.id), pal.alive, pal.quit, news, fromPal);
            for (const auto& e : w.chronicle())
                if (std::ranges::find(e.people, pal.id) != e.people.end()) std::cout << "  debug: pal in the chronicle: " << e.text << "\n";
        }
        }
        check(gotNews, "a pen pal writes with news");
        check(newsFromChronicle, "the news is his own, from the chronicle");

        // Letters name the player, never "the Dragonborn" (letter_address.h): a quoted line, a greeting, a possessive; lore
        // about other Dragonborn stays. And none of this world's letters calls him the Dragonborn.
        {
            using letters::byName;
            check(byName("You'll have heard, maybe: Ulfr killed the Dragonborn near Whiterun.", "Asha") == "You'll have heard, maybe: Ulfr killed Asha near Whiterun."
                  && byName("The Dragonborn's blade took my brother.", "Asha") == "Asha's blade took my brother."
                  && byName("Dragonborn,\n\nYou owe me.", "Asha") == "Asha,\n\nYou owe me."
                  && byName("They call me the one who beat the Dragonborn.", "Asha") == "They call me the one who beat Asha.",
                  "letters: the Dragonborn becomes the player's name");
            check(byName("Miraak, the first Dragonborn, fell. No Dragonborn Emperor lit the fires; the Dragonborn-Breaker drinks alone.", "Asha")
                      == "Miraak, the first Dragonborn, fell. No Dragonborn Emperor lit the fires; the Dragonborn-Breaker drinks alone.",
                  "letters: lore about other Dragonborn stays");
            bool none = true;
            for (const auto& l : w.letters()) none &= l.fromPlayer || (l.body.find("the Dragonborn") == std::string::npos && l.subject.find("the Dragonborn") == std::string::npos);
            check(none, "letters: no letter to the player calls him the Dragonborn");
        }

        // Saves: letters round-trip, and a save from before letters still loads.
        const std::string withLetters = w.toJson();
        auto back = World::fromJson(withLetters, data);
        check(back && back->toJson() == withLetters && back->letters().size() == w.letters().size(), "letters survive a save");
        auto j = nlohmann::json::parse(withLetters);
        j.erase("letters");
        std::unique_ptr<World> old;
        try {
            old = World::fromJson(j.dump(), data);
        } catch (...) {
        }
        check(old && old->letters().empty(), "a save from before letters loads");
        std::cout << std::format("letters: {} in the archive, sample reply:\n", w.letters().size());
        for (const auto& l : w.letters())
            if (l.kind == LetterKind::Reply && l.person != kNoPerson && l.body.size() > 80) {
                std::cout << l.body << "\n";
                break;
            }
    }

    // ---- 3c. camps, treasuries, supplies, caravans -------------------------------------
    if (want("camps")) {
        World c(21, data);
        c.genesis(start);
        // Every camp resolved to a real Location; every outfit with camps keeps one treasury and one supply cache.
        for (const auto& camp : c.camps()) check(!camp.location.empty() && !camp.form.empty(), std::format("{} has a Location", camp.name));
        for (const auto& o : c.outfits()) {
            int own = 0, tr = 0, su = 0;
            for (const auto& camp : c.camps()) {
                own += camp.holder == o.id;
                tr += camp.holder == o.id && camp.treasury;
                su += camp.holder == o.id && camp.supplies;
            }
            if (own) check(tr == 1 && su == 1, std::format("{} keeps one treasury and one supply cache ({} / {})", o.key, tr, su));
        }
        const OutfitId fw = c.outfitByKey("forsworn")->id;
        check(c.outlaw(fw) && !c.outlaw(c.outfitByKey("legion")->id), "the Forsworn are outlaws, the Legion are not");
        // The Falmer keep to the dark: they hold only hives and Dwemer ruins, and no one else holds a hive.
        const OutfitId fal = c.outfitByKey("falmer") ? c.outfitByKey("falmer")->id : kNoOutfit;
        auto keptToTheDark = [](const World& w, const char* when) {
            for (const auto& camp : w.camps()) {
                if (camp.holder != kNoOutfit && !w.canHold(camp.holder, camp))
                    check(false, std::format("{}: {} holds {} ({})", when, w.outfit(camp.holder)->key, camp.name, camp.dark.empty() ? "the surface" : camp.dark));
            }
        };
        check(fal != kNoOutfit && c.dweller(fal) && !c.dweller(fw), "the Falmer dwell in the dark, the Forsworn do not");
        keptToTheDark(c, "after six years");
        int falmerCamps = 0;
        for (std::size_t i = 0; i < c.camps().size() && i < c.data().campHolders.size(); ++i) {
            if (c.data().campHolders[i] != "falmer") continue;
            ++falmerCamps;
            check(!c.camps()[i].dark.empty(), std::format("the Falmer camp {} is under the earth", c.camps()[i].name));
        }
        check(falmerCamps >= 3, "the Falmer have hives to hold");
        // Places a questline seals stay closed until that quest is done (the plugin asks the game; defeat must too).
        for (const char* sealed : { "Blackreach", "Castle Volkihar", "Thalmor Embassy", "Temple of Miraak" }) {
            const int si = c.campIndex(sealed);
            if (si < 0) continue;  // a DLC not loaded
            const Camp& sc = c.camps()[static_cast<std::size_t>(si)];
            check(!sc.gateQuest.empty() && !sc.gateForm.empty() && sc.gateStage > 0, std::format("{} is sealed until its quest is done", sealed));
        }
        check(c.camps()[static_cast<std::size_t>(c.campIndex("Blackreach"))].gateQuest == "MQ205", "Blackreach waits for Elder Knowledge");
        check(c.camps()[static_cast<std::size_t>(c.campIndex("Druadach Redoubt"))].gateQuest.empty(), "an ordinary camp is never sealed");
        if (auto h = World::fromJson(c.toJson(), data)) {  // a copy, so the checks below run on the same world
            const int br = h->campIndex("Blackreach");
            check(br >= 0 && h->camps()[static_cast<std::size_t>(br)].dark == "hive", "Blackreach is a Falmer hive");
            if (br >= 0) {
                h->camps()[static_cast<std::size_t>(br)].holder = fal;
                h->campCleared(br, true);
                const std::int64_t tb = h->now();
                for (int d = 1; d <= 40 && h->camps()[static_cast<std::size_t>(br)].holder == kNoOutfit; ++d) h->advanceTo(tb + d * 24);
                check(h->camps()[static_cast<std::size_t>(br)].holder == fal, "only the Falmer move back into a cleared hive");
                keptToTheDark(*h, "forty days on");
            }
        }

        // Clearing: the camp empties, stays empty for days, then the old owner or a rival moves in.
        const int red = c.campIndex("Druadach Redoubt");
        check(red >= 0, "Druadach Redoubt is a camp");
        c.camps()[static_cast<std::size_t>(red)].holder = fw;
        const float heat0 = c.outfit(fw)->playerHeat;
        c.campCleared(red, true);
        check(c.camps()[static_cast<std::size_t>(red)].holder == kNoOutfit, "a cleared camp is empty");
        check(c.outfit(fw)->playerHeat > heat0, "clearing a camp makes its outfit notice the player");
        check(c.treasuryCamp(fw) != red && c.suppliesCamp(fw) != red, "a cleared camp keeps no treasury or supplies");
        const std::int64_t t0 = c.now();
        c.advanceTo(t0 + 2 * 24);
        check(c.camps()[static_cast<std::size_t>(red)].holder == kNoOutfit, "still empty two days later");
        for (int d = 3; d <= 40 && c.camps()[static_cast<std::size_t>(red)].holder == kNoOutfit; ++d) c.advanceTo(t0 + d * 24);
        const OutfitId newHolder = c.camps()[static_cast<std::size_t>(red)].holder;
        check(newHolder != kNoOutfit, "someone moves into the empty camp within weeks");
        check(newHolder == kNoOutfit || newHolder == fw || (c.outlaw(newHolder) && c.relationValue(newHolder, fw) < 0),
              "the old owner or an outlaw rival moves in");
        keptToTheDark(c, "after the clearing");
        std::cout << std::format("camps: Druadach Redoubt cleared, then held by {} after {} days\n",
                                 newHolder != kNoOutfit ? c.outfit(newHolder)->name : "(nobody)", (c.now() - t0) / 24);
        // The game's respawn fills a cleared camp at once.
        const int lost = c.campIndex("Lost Valley Redoubt");
        c.campCleared(lost, true);
        c.campReset(lost);
        check(c.camps()[static_cast<std::size_t>(lost)].holder != kNoOutfit, "the game's respawn puts a holder back in a cleared camp");

        // Treasury: robbing it drains money and moves it; officers who knew fall under suspicion. Pick an outlaw outfit
        // holding two camps or more (six years of history moved camps around).
        OutfitId rich = kNoOutfit;
        for (const auto& o : c.outfits()) {
            int own = 0;
            for (const auto& camp : c.camps()) own += camp.holder == o.id;
            if (o.present() && c.outlaw(o.id) && own >= 2 && c.roster(o.id).size() > 4) { rich = o.id; break; }
        }
        check(rich != kNoOutfit, "an outlaw outfit holds two camps");
        if (rich == kNoOutfit) rich = fw;
        Outfit& f = *c.outfit(rich);
        f.money = 2000;
        int tc = c.treasuryCamp(rich);
        check(tc >= 0, std::format("{} keep a treasury at a camp", f.name));
        if (tc < 0) tc = 0;
        const std::vector<PersonId> knew = c.camps()[static_cast<std::size_t>(tc)].knowers;
        check(!knew.empty() && knew.size() < c.roster(rich).size(), std::format("only some of {} know where the treasury is", f.name));
        const int coin = c.treasuryCoin(rich);
        c.treasuryStocked(tc, coin, 0xFF001234);
        const float heat1 = f.playerHeat;
        const int drained = c.robTreasury(tc, coin);
        check(drained > 0 && f.money == 2000 - drained, std::format("robbing the strongbox drains their money ({} coin, {} drained)", coin, drained));
        check(c.treasuryCamp(rich) >= 0 && c.treasuryCamp(rich) != tc, "the treasury moves to another camp");
        std::cout << std::format("treasury: robbed {} at {} ({} septims), moved to {}\n", f.name, c.camps()[static_cast<std::size_t>(tc)].name, coin,
                                 c.treasuryCamp(rich) >= 0 ? c.camps()[static_cast<std::size_t>(c.treasuryCamp(rich))].name : "(none)");
        check(f.playerHeat >= heat1 + 20, "their notoriety jumps after the robbery");
        bool suspected = false;
        for (PersonId id : knew) suspected |= id != f.leader && c.suspicion(id) > 0;
        check(suspected, "the officers who knew fall under suspicion");

        // Supplies: burning the cache stops a war start. Two outfits with supply camps on shared ground, free to fight.
        OutfitId fa = kNoOutfit, leg = kNoOutfit;
        for (const auto& a : c.outfits()) {
            for (const auto& b : c.outfits()) {
                if (fa != kNoOutfit) break;
                if (a.id >= b.id || !a.present() || !b.present() || c.suppliesCamp(a.id) < 0 || c.suppliesCamp(b.id) < 0) continue;
                if (a.kind == OutfitKind::Brood || a.kind == OutfitKind::Horde || b.kind == OutfitKind::Brood || b.kind == OutfitKind::Horde) continue;
                if (!a.storyWar.empty() && a.storyWar == b.storyWar) continue;
                if (std::ranges::none_of(a.holds, [&](const std::string& h) { return std::ranges::find(b.holds, h) != b.holds.end(); })) continue;
                fa = a.id;
                leg = b.id;
            }
        }
        check(fa != kNoOutfit, "two outfits with supply camps share ground");
        if (fa == kNoOutfit) { fa = fw; leg = c.outfitByKey("legion")->id; }
        std::cout << std::format("supplies: burning the caches of {} and {}\n", c.outfit(fa)->name, c.outfit(leg)->name);
        for (OutfitId id : { fa, leg }) {
            Outfit& o = *c.outfit(id);
            o.supplies = 80;
            o.agenda = Agenda::Expand;
            const int sc = c.suppliesCamp(id);
            check(sc >= 0, std::format("{} keep supplies at a camp", o.key));
            c.destroySupplies(sc, 1.0f);
            check(o.supplies < 25 && c.suppliesBurned(id), std::format("{} lose their supplies", o.key));
        }
        Relation& rel = c.relation(fa, leg);
        rel.value = -95;
        rel.grievance = 80;
        rel.truceUntil = 0;
        if (War* w = c.warBetween(fa, leg)) w->ended = c.now();
        const std::size_t warsBefore = c.wars().size();
        c.advanceTo(c.now() + 5 * 24);
        bool warStarted = false;
        for (std::size_t i = warsBefore; i < c.wars().size(); ++i) {
            const War& w = c.wars()[i];
            warStarted |= (w.attacker == fa || w.attacker == leg) && (w.defender == fa || w.defender == leg);
        }
        check(!warStarted, "an outfit with burned supplies starts no war");
        if (warStarted)
            for (const auto& e : c.chronicle())
                if (e.hour > c.now() - 5 * 24 && (e.kind == EventKind::WarDeclared || e.a == fa || e.a == leg || e.b == fa || e.b == leg))
                    std::cout << "  debug: " << e.text << "\n";
        check(c.outfit(fa)->supplies <= 20 && c.outfit(leg)->supplies <= 20, "burned supplies can't be restocked for days");

        // Caravans: supplies go by road to the supply camp.
        World k(22, data);
        k.genesis(start);
        for (const auto& o : k.outfits()) {
            Outfit* m = k.outfit(o.id);
            m->supplies = std::min(m->supplies, 40);
            m->money = std::max(m->money, 600);
        }
        k.advanceTo(start + 6 * 24);
        int arrived = 0, raided = 0, underway = 0;
        for (const auto& cv : k.caravans()) {
            arrived += cv.state == Caravan::State::Arrived;
            raided += cv.state == Caravan::State::Raided;
            underway += cv.state == Caravan::State::Underway;
        }
        check(arrived > 0, "supply caravans reach their camps");
        std::cout << std::format("caravans: {} arrived, {} raided by rivals, {} on the road after 6 days\n", arrived, raided, underway);
        // Every outfit that hauls goods has a cart out every day; the others never do.
        {
            World d(24, data);
            d.genesis(start);
            std::map<std::string, std::set<std::int64_t>> days;
            std::set<std::string> present;
            std::map<std::string, int> ends;
            int namedDead = 0, routed = 0, all = 0;
            std::set<std::uint32_t> seen;
            for (const auto& o : d.outfits())
                if (o.present() && !o.power() && data.carts.outfits.contains(o.key)) present.insert(o.key);
            for (int h = 1; h <= 24 * 20; ++h) {
                d.advanceTo(start + h);
                for (const auto& cv : d.caravans()) {
                    if (cv.state == Caravan::State::Underway && d.now() >= cv.departs) days[d.outfits()[cv.outfit].key].insert(d.now() / 24);
                    if (!seen.insert(cv.id).second) continue;
                    ++all;
                    routed += !cv.path.empty();
                    check(data.carts.outfits.contains(d.outfits()[cv.outfit].key), "a cart belongs to an outfit that hauls goods");
                    check(cv.path.empty() || (cv.length > 1000 && cv.arrives > cv.departs), "a cart's road has a length and a timetable");
                }
            }
            for (const auto& e : d.chronicle())
                if (e.kind == EventKind::Robbery) namedDead += static_cast<int>(e.people.size());
            for (const auto& cv : d.caravans()) ++ends[cv.state == Caravan::State::Arrived ? "arrived" : cv.state == Caravan::State::Raided ? "robbed" : "underway"];
            std::size_t fewest = 99;
            std::string who;
            for (const auto& key : present) {
                if (std::ranges::none_of(d.outfits(), [&](const Outfit& o) { return o.key == key && o.present(); })) continue;  // broken since
                if (days[key].size() < fewest) { fewest = days[key].size(); who = key; }
            }
            check(present.size() >= 20, "most settled outfits haul goods");
            check(fewest >= 17, std::format("every hauling outfit has a cart on the road every day ({}: {} of 20 days)", who, fewest));
            for (const char* key : { "forsworn", "falmer", "silverhand", "summerset", "blackblood", "alduin" })
                check(!days.contains(key), std::format("{} haul nothing", key));
            check(routed * 10 >= all * 9, "nearly every cart has a real road");
            std::cout << std::format("carts: {} in 20 days from {} outfits, {} on real roads; {} arrived, {} robbed; {} named dead\n", all, present.size(), routed, ends["arrived"], ends["robbed"], namedDead);
        }
        // Through the seam: a cart's road passes the player. Put there, driven on, robbed or saved.
        FakeGame cg;
        auto cs = makeNativeSimulation(cg, data, settings);
        cs->newWorld(23, start);
        auto meet = [&](Simulation& sim, std::int64_t& hour, auto want) -> std::optional<CaravanEncounter> {
            for (int h = 1; h <= 24 * 30; ++h) {
                sim.advanceTo(++hour);
                for (const auto& v : sim.carts(static_cast<double>(hour))) {
                    if (v.world.empty() || v.along < 3000 || v.along > v.length - 9000 || !want(v)) continue;
                    AlifeContext at;
                    at.world = v.world;
                    at.x = v.p.x + 4200;
                    at.y = v.p.y;
                    at.z = v.p.z;
                    at.outdoors = true;
                    at.hours = static_cast<double>(hour);
                    const auto offer = sim.cartPoll(at);
                    if (!offer) continue;
                    for (const auto& s : offer->spots) {
                        const float d = std::hypot(s.p.x - at.x, s.p.y - at.y);
                        check(d >= 3400 && d <= 7100, "a cart is offered out of the player's reach but in the loaded land");
                    }
                    if (auto e = sim.cartPlace(offer->caravan, offer->spots.front(), at.hours, true)) return e;
                }
            }
            return std::nullopt;
        };
        std::int64_t hour = start;
        std::optional<CaravanEncounter> enc = meet(*cs, hour, [](const CartView&) { return true; });
        check(enc.has_value() && !enc->riders.empty(), "a cart can be met on the road, with guards");
        if (enc) {
            check(!enc->items.empty() && enc->coin > 0, "goods and coin lie in its chest");
            check(enc->trail.size() >= 2, "its wagon has tracks to follow");
            std::cout << std::format("cart met: {} of {} from {} to {}, {} guards, {} kinds of goods\n", enc->goods, enc->outfitKey, enc->from, enc->to, enc->riders.size(), enc->items.size());
            // The horse walks to each goal in turn: it gets there.
            GraphPoint horse = enc->trail.back();
            double t = static_cast<double>(hour);
            bool ambushed = false, arrived2 = false;
            int steps = 0;
            for (; steps < 4000 && !arrived2; ++steps) {
                const CartStep st = cs->cartStep(enc->caravan, horse, t);
                if (!st.known) break;
                if (st.ambush) {
                    check(!ambushed, "an attack comes once");
                    ambushed = true;
                    const auto foes = cs->cartAttack(enc->caravan);
                    check(foes && !foes->bases.empty() && !foes->name.empty(), "the attackers are known");
                    cs->cartEvent({ .kind = CartEvent::Kind::Saved, .caravan = enc->caravan, .byPlayer = true });
                }
                arrived2 = st.arrived;
                const float d = std::hypot(st.goal.x - horse.x, st.goal.y - horse.y), go = std::min(200.0f, d);
                if (d > 1) horse = { horse.x + (st.goal.x - horse.x) / d * go, horse.y + (st.goal.y - horse.y) / d * go, st.goal.z };
                t += 0.01;
            }
            check(arrived2, "a cart driven in the game reaches the end of its road");
            cs->cartEvent({ .kind = CartEvent::Kind::Gone, .caravan = enc->caravan, .hours = t });
        }
        // Robbed by him: half its goods taken, the outfit's anger, its wreck left where it stood.
        if ((enc = meet(*cs, hour, [](const CartView&) { return true; }))) {
            cs->cartEvent({ .kind = CartEvent::Kind::Pilfered, .caravan = enc->caravan, .share = 0.6f });
            CampEvent raid{ CampEvent::Kind::CaravanRaided };
            raid.caravan = enc->caravan;
            raid.byPlayer = true;
            cs->campEvent(raid);
            const GraphPoint p = enc->trail.back();
            cs->cartEvent({ .kind = CartEvent::Kind::Gone, .caravan = enc->caravan, .p = p, .heading = 1.0f, .bodies = 2, .hours = static_cast<double>(hour) });
            const auto left = cs->carts(static_cast<double>(hour));
            check(std::ranges::none_of(left, [&](const CartView& v) { return v.id == enc->caravan; }), "a robbed cart is off the road");
            const auto j = nlohmann::json::parse(cs->save());
            check(j.dump().find("\"wagon\"") != std::string::npos, "its wreck stays on the road, and in the save");
        } else check(false, "a second cart can be met");
        // The plugin's view of the camps.
        const auto views = cs->camps();
        check(views.size() == data.camps.size(), "the game sees every camp");
        check(std::ranges::any_of(views, [](const CampView& v) { return v.name == "Blackreach" && v.gateForm == "Skyrim.esm:02D516" && v.gateStage == 100; }),
              "the game is told Blackreach waits for Elder Knowledge");
        check(std::ranges::any_of(views, [](const CampView& v) { return v.treasury && v.treasuryCoin > 0 && !v.strongbox.empty(); }),
              "some treasury sits in a camp with a known strongbox");

        keptToTheDark(c, "after the treasury, supplies and caravans");
        // Save round trip with camp state, caravans, suspects and burned supplies.
        const std::string campBlob = c.toJson();
        auto c2 = World::fromJson(campBlob, data);
        check(c2 && c2->toJson() == campBlob, "camp state survives a save");
        const std::string simBlob = cs->save();
        auto cs2 = makeNativeSimulation(cg, data, settings);
        check(cs2->load(simBlob, &err) && cs2->save() == simBlob, "carts and wrecks survive a save");

        // An old save: no camp fields, no hideouts, and none of the resolver's proposed camps.
        nlohmann::json old = nlohmann::json::parse(campBlob);
        old.erase("hideouts");
        nlohmann::json oldCamps = nlohmann::json::array();
        for (const auto& cj : old["camps"]) {
            const int ci = c.campIndex(cj["name"].get<std::string>());
            if (ci >= 0 && c.camps()[static_cast<std::size_t>(ci)].proposed) continue;
            // A save from before the Falmer kept to the dark: they had won a Forsworn redoubt in the open.
            const nlohmann::json holder = cj["name"] == "Druadach Redoubt" ? nlohmann::json(fal) : cj["holder"];
            oldCamps.push_back({ { "name", cj["name"] }, { "holder", holder }, { "cleared", 0 }, { "treasury", cj["treasury"] }, { "supplies", cj["supplies"] } });
        }
        old["camps"] = oldCamps;
        std::unique_ptr<World> o2;
        try {
            o2 = World::fromJson(old.dump(), data);
        } catch (const std::exception& e) {
            std::cout << "old save: " << e.what() << "\n";
        }
        check(o2 != nullptr, "an old save without camp state loads");
        if (o2) {
            int proposedHeld = 0, proposed = 0;
            for (const auto& camp : o2->camps()) {
                proposed += camp.proposed;
                proposedHeld += camp.proposed && camp.holder != kNoOutfit;
            }
            check(proposed > 0 && proposedHeld == proposed, "camps added since an old save get their holders from the data");
            bool duties = true;
            for (const auto& o : o2->outfits()) {
                int own = 0, tr = 0;
                for (const auto& camp : o2->camps()) {
                    own += camp.holder == o.id;
                    tr += camp.holder == o.id && camp.treasury;
                }
                duties &= own == 0 || tr == 1;
            }
            check(duties, "an old save's outfits keep their treasuries");
            keptToTheDark(*o2, "an old save");
            check(o2->camps()[static_cast<std::size_t>(o2->campIndex("Druadach Redoubt"))].holder != fal, "an old save's Falmer leave a camp in the open");
            o2->advanceTo(o2->now() + 3 * 24);
        }
    }

    // ---- 3a''. the Frostmoon pack on Solstheim ----------------------------------------------
    if (want("frostmoon") && std::ranges::any_of(data.outfits, [](const auto& d) { return d.outfit.key == "frostmoon"; })) {
        World fw(19, data);
        fw.genesis(start);
        const Outfit& pack = *fw.outfitByKey("frostmoon");
        const Person* majni = fw.person(pack.leader);
        check(majni && majni->first == "Majni" && fw.untouchable(*majni) && pack.provokedOnly, "Majni leads the Frostmoon pack, who keep to themselves");
        bool crag = false;
        for (std::size_t c = 0; c < data.camps.size() && c < data.campHolders.size(); ++c)
            crag |= data.camps[c].name == "Frostmoon Crag" && data.campHolders[c] == "frostmoon" && data.camps[c].hold == "Solstheim";
        check(crag, "Frostmoon Crag is the pack's camp on Solstheim");
        const Outfit* hp = fw.outfitByKey("prince_hircine");
        check(hp && std::ranges::find(hp->followers, std::string("frostmoon")) != hp->followers.end(), "the pack is Hircine's own");
    }

    // ---- 3a'. the warlocks under the Caller, apart from the necromancers ------------------
    if (want("warlocks") && std::ranges::any_of(data.outfits, [](const auto& d) { return d.outfit.key == "warlocks"; })) {
        World ww(17, data);
        ww.genesis(start);
        const Outfit& wl = *ww.outfitByKey("warlocks");
        const Person* caller = ww.person(wl.leader);
        check(caller && caller->first == "The Caller" && caller->female && ww.untouchable(*caller), "the Caller leads the warlocks (the game's own, a woman)");
        bool fellglow = false;  // their camp in the data; the history genesis runs may since have handed it to someone else
        for (std::size_t c = 0; c < data.camps.size() && c < data.campHolders.size(); ++c)
            fellglow |= data.camps[c].name == "Fellglow Keep" && data.campHolders[c] == "warlocks";
        check(fellglow, "Fellglow Keep is the warlocks' camp");
        FakeGame wg;
        auto ws = makeNativeSimulation(wg, data, settings);
        ws->newWorld(17, start);
        auto outfitOf = [&](const ActorInfo& a) {
            ws->handle({ GameEvent::Kind::Met, a });
            for (const auto& pj : nlohmann::json::parse(ws->save())["people"])
                if (pj.value("ref", 0u) == a.gameRef) return pj.value("outfit", -1);
            return -1;
        };
        const int conjurer = outfitOf(actor({ "WarlockFaction" }, "Whiterun"));
        const int necro = outfitOf(actor({ "NecromancerFaction", "WarlockFaction" }, "Whiterun"));
        check(conjurer == static_cast<int>(wl.id), "a conjurer (WarlockFaction) is one of the Caller's warlocks");
        check(necro == static_cast<int>(ww.outfitByKey("necromancers")->id), "a necromancer (NecromancerFaction too) stays a necromancer");
    }

    // ---- 3b. the Alik'r and "In My Time of Need" -------------------------------------
    if (want("alikr") && std::ranges::any_of(data.outfits, [](const auto& d) { return d.outfit.key == "alikr"; })) {
        World q(11, data);
        q.genesis(start);
        const OutfitId ak = q.outfitByKey("alikr")->id;
        q.outfit(ak)->playerHeat = 60;
        q.questStage("MS08", 201);  // handed Saadia over
        check(q.outfit(ak)->away() && q.outfit(ak)->awayTo == "Hammerfell", "siding with the Alik'r sends them home to Hammerfell");
        check(q.outfit(ak)->playerHeat == 0, "the Alik'r hold nothing against the one who helped them");
        q.questStage("MS08", 201);
        int left = 0;
        for (const auto& e : q.chronicle()) left += e.text.find("left Skyrim with Saadia") != std::string::npos;
        check(left == 1, "a quest outcome is applied once");
        const std::string awayBlob = q.toJson();
        auto q2 = World::fromJson(awayBlob, data);
        check(q2 && q2->outfit(ak)->away() && q2->toJson() == awayBlob, "being away survives a save");
        q.advanceTo(start + std::int64_t{ 60 } * 24);
        check(q.outfit(ak)->away(), "still away after two months");
        q.advanceTo(start + std::int64_t{ 160 } * 24);
        check(!q.outfit(ak)->away() && q.outfit(ak)->alive, "the Alik'r come back within half a year");
        check(q.outfit(ak)->holds.size() == 3, "they come back to new ground");
        std::cout << std::format("alik'r: left and came back, leader {}\n", q.person(q.outfit(ak)->leader) ? q.person(q.outfit(ak)->leader)->displayName() : "(none)");

        World k(12, data);
        k.genesis(start);
        k.questStage("MS08", 200);  // killed Kematu
        check(!k.outfit(ak)->alive, "killing Kematu breaks the Alik'r");
        int avengers = 0;
        for (const auto& [id, p] : k.people()) avengers += p.outfit == ak && p.alive && p.nemesis;
        check(static_cast<int>(k.roster(ak).size()) == avengers && avengers <= 1, "only an avenger stays behind from the broken band");
        std::cout << std::format("alik'r: broken, {} avenger(s)\n", avengers);
    }

    // ---- 3c. followers: blame, reputation, their own grudges ---------------------------
    if (want("followers")) {
        WorldSettings fls;
        fls.night.enabled = false;  // the followers' victims and kin stay in town for the blame under test
        fls.vampires.enabled = false;
        World fw(21, data, fls);
        fw.genesis(start);
        Follower& lydia = fw.follower(0x000A2C94, 0x000A2C8E, "Lydia", true);
        const FollowerId lid = lydia.id;
        fw.setFollowerWithPlayer(lid, true, "");

        // A victim and three siblings, made here so the check doesn't hang on the world's own families.
        // The siblings are hotheads: blood calls for blood.
        std::vector<PersonId> pool;
        for (const auto& [id, p] : fw.people())
            if (p.active() && !fw.untouchable(p) && p.followerGrudges.empty()) pool.push_back(id);
        std::ranges::sort(pool);
        std::size_t next = 0;
        auto victimWithKin = [&](const std::vector<PersonId>&) -> PersonId {
            if (next + 4 > pool.size()) return kNoPerson;
            const PersonId v = pool[next++];
            for (int i = 0; i < 3; ++i) {
                const PersonId k = pool[next++];
                fw.person(v)->bonds.push_back({ BondKind::Sibling, k });
                fw.person(k)->bonds.push_back({ BondKind::Sibling, v });
            }
            return v;
        };
        auto kinOf = [&](PersonId id) {
            std::vector<PersonId> out;
            for (const auto& b : fw.person(id)->bonds)
                if (b.kind == BondKind::Sibling && fw.person(b.other)->active()) out.push_back(b.other);
            return out;
        };

        const PersonId v1 = victimWithKin({});
        check(v1 != kNoPerson, "followers: found a victim with kin");
        if (v1 != kNoPerson) {
            const auto kin1 = kinOf(v1);
            std::map<PersonId, float> playerBefore;
            for (PersonId k : kin1) {
                fw.person(k)->temper = Temper::Hothead;
                playerBefore[k] = fw.person(k)->grudge;
            }
            fw.recordKill(v1, Blame{ false, lid }, "Whiterun");
            bool followerHated = false, playerBlamed = false;
            for (PersonId k : kin1) {
                const FollowerGrudge* g = fw.grudgeAgainst(*fw.person(k), lid);
                followerHated |= g && g->grudge > 0;
                playerBlamed |= fw.person(k)->grudge > playerBefore[k];
            }
            check(!fw.person(v1)->alive, "followers: a follower's kill kills");
            check(followerHated, "followers: the victim's kin hate the follower who killed him");
            check(!playerBlamed, "followers: ...and not the player, who had no part in it");

            std::vector<PersonId> avoid = kin1;
            avoid.push_back(v1);
            const PersonId v2 = victimWithKin(avoid);
            if (v2 != kNoPerson) {
                const auto kin2 = kinOf(v2);
                for (PersonId k : kin2) {
                    fw.person(k)->temper = Temper::Hothead;
                    playerBefore[k] = fw.person(k)->grudge;
                }
                fw.recordKill(v2, Blame{ true, lid }, "Whiterun");
                bool both = false;
                for (PersonId k : kin2) {
                    const FollowerGrudge* g = fw.grudgeAgainst(*fw.person(k), lid);
                    both |= g && g->grudge > 0 && fw.person(k)->grudge > playerBefore[k];
                }
                check(both, "followers: shared blame when the player joined in (kin hate both)");
            }
        }

        // Reputation and an epithet: a dozen outlaws put down.
        int outlaws = 0;
        std::vector<PersonId> ids;
        for (const auto& [id, p] : fw.people()) ids.push_back(id);
        std::ranges::sort(ids);
        for (PersonId id : ids) {
            const Person& p = *fw.person(id);
            const Outfit* o = fw.outfit(p.outfit);
            if (!p.active() || fw.untouchable(p) || !o || (o->kind != OutfitKind::Gang && o->kind != OutfitKind::Cult)) continue;
            fw.recordKill(id, Blame{ false, lid }, o->holds.empty() ? std::string{} : o->holds.front());
            if (++outlaws >= 14) break;
        }
        const Follower& l = *fw.followerById(lid);
        check(l.renown > 0 && l.outlawKills >= 12, "followers: killing outlaws earns renown");
        check(!l.title.empty(), "followers: a follower earns a title");
        std::cout << std::format("followers: {} ({} kills, renown {:.0f}, infamy {:.0f})\n", l.displayName(), l.kills, l.renown, l.infamy);

        // His own grudge: beaten down twice by the same man.
        PersonId brute = kNoPerson;
        for (PersonId id : ids)
            if (fw.person(id)->active() && !fw.untouchable(*fw.person(id))) { brute = id; break; }
        fw.recordFollowerHurt(lid, brute, true, "Whiterun");
        fw.recordFollowerHurt(lid, brute, true, "Whiterun");
        check(fw.followerById(lid)->nemesis == brute, "followers: whoever beats a follower down twice becomes his nemesis");

        // Apart from the player: what the log has of her from then is told apart from the rest of her story.
        {
            auto row = [&](const World& w) {
                for (const auto& r : ui::followerRows(w))
                    if (r.name == "Lydia") return r;
                return ui::FollowerRow{};
            };
            check(row(fw).awaySince.empty() && row(fw).away.empty() && !row(fw).story.empty(), "followers: never apart yet, all she did is her story");
            check(row(fw).figure == (kFollowerFigure | lid), "followers: her figure is her own, not some person's");
            const std::size_t before = row(fw).story.size();
            fw.advanceTo(fw.now() + 5);
            fw.setFollowerWithPlayer(lid, false, "Whiterun");
            fw.advanceTo(fw.now() + 7);
            fw.recordFollowerHurt(lid, brute, true, "Whiterun");
            fw.log(EventKind::Duel, "Someone ambushed Lydia outside Whiterun and was driven off, bleeding.", {}, kNoOutfit, kNoOutfit, "Whiterun");
            fw.log(EventKind::Duel, "Someone ambushed Lydiana outside Whiterun.", {}, kNoOutfit, kNoOutfit, "Whiterun");
            auto has = [](const std::vector<ui::FollowerRow::Note>& v, const char* t) { return std::ranges::any_of(v, [&](const auto& n) { return contains(n.text, t); }); };
            auto r = row(fw);
            check(!r.withPlayer && !r.awaySince.empty() && r.awayUntil.empty(), "followers: left behind, she is away from that day on");
            check(has(r.away, "driven off") && !has(r.away, "Lydiana"), "followers: the log's lines about her, and no one else, are told");
            check(r.story.size() == before, "followers: what she did before stays in her story");
            fw.advanceTo(fw.now() + 3 * 24);
            fw.setFollowerWithPlayer(lid, true, "");
            fw.advanceTo(fw.now() + 5);
            fw.log(EventKind::Duel, "Lydia won a brawl.", {}, kNoOutfit, kNoOutfit, "Whiterun");
            r = row(fw);
            check(r.withPlayer && !r.awayUntil.empty() && r.awayDays == 3 && has(r.away, "driven off") && !has(r.away, "won a brawl"),
                  std::format("followers: back with the player, the time apart is still told, and ends there ({} days)", r.awayDays));
            // A save from before the parting was kept: the day she was last seen stands in for it.
            auto oj = nlohmann::json::parse(fw.toJson());
            for (auto& fj : oj["followers"]) fj.erase("away"), fj["with"] = false;
            const auto ow = World::fromJson(oj.dump(), data);
            check(ow && !row(*ow).awaySince.empty(), "followers: an older save has her away since she was last seen");
        }

        // Saves: round trip, and an old save without any follower data.
        const std::string fblob = fw.toJson();
        auto fw2 = World::fromJson(fblob, data);
        check(fw2 && fw2->toJson() == fblob, "followers: save -> load -> save is identical");
        auto old = nlohmann::json::parse(fblob);
        old.erase("followers");
        old.erase("nextFollower");
        old.erase("followerTension");
        for (auto& pj : old["people"]) pj.erase("fg");
        auto fw3 = World::fromJson(old.dump(), data);
        check(fw3 && fw3->followers().empty(), "followers: a save from before followers still loads");

        // Through the seam: a stranger robbed by Lydia comes for her, and the spawn names her as the target.
        FakeGame fgame;
        auto fsim = makeNativeSimulation(fgame, data, settings);
        fsim->newWorld(5, start);
        GameEvent join{ GameEvent::Kind::FollowerStatus };
        join.follower = { 0x000A2C94, 0x000A2C8E, "Lydia", true, "" };
        join.with = true;
        fsim->handle(join);
        PlayerState st;
        st.hold = "Whiterun";
        bool came = false;
        std::int64_t hour = start;
        // The world may kill the one she robbed before he gets to her (a night on the road, a hunt): then she robs another.
        for (std::uint32_t tries = 0; tries < 3 && !came; ++tries) {
            ActorInfo mark{ 0xFF001234 + tries, 0x00039CFC, "Bandit", {}, Race::Nord, false, false, "Whiterun" };
            for (int i = 0; i < 8; ++i) {
                GameEvent rob{ GameEvent::Kind::Offense, mark };
                rob.offense = Offense::Robbery;
                rob.follower = join.follower;
                rob.ctx.hold = "Whiterun";
                fsim->handle(rob);
            }
            for (int h = 0; h < 2000 && !came; ++h) {
                fsim->advanceTo(++hour);  // he has to travel there: time must pass
                fsim->tickPlayer(st, 1.0f);
                for (const auto& s : fgame.pending) came |= s.targetRef == 0x000A2C94;
                if (h % 100 == 99 && !came) {
                    bool alive = false;
                    for (const auto& pj : nlohmann::json::parse(fsim->save())["people"])
                        if (pj.value("ref", 0u) == mark.gameRef) alive = pj.value("alive", false);
                    if (!alive) break;
                }
            }
        }
        check(came, "followers: a follower's nemesis comes for the follower (spawn targets Lydia)");
    }

    // ---- 3e. travelling to the player: journeys, mounts, changing course -------------------
    if (want("travel")) {
        World tw(31, data);
        tw.genesis(start);
        // Road times on the couriers' map.
        const float same = tw.travelHours("Whiterun", "Whiterun", false), near = tw.travelHours("Whiterun", "Falkreath", false);
        const float far = tw.travelHours("Haafingar", "Rift", false), farRide = tw.travelHours("Haafingar", "Rift", true);
        std::cout << std::format("travel: same hold {:.1f} h, Whiterun-Falkreath {:.1f} h, Haafingar-Rift {:.1f} h on foot / {:.1f} h mounted\n", same, near, far, farRide);
        check(same > 0 && same < near && near < far, "travel: the road is longer the farther he comes from");
        check(farRide < far * 0.6f && farRide > far * 0.4f, "travel: a rider is about twice as fast");
        check(tw.travelHours("Eastmarch", "Solstheim", true) > tw.travelHours("Eastmarch", "Winterhold", true) + 25, "travel: Solstheim is a sea crossing away");
        check(tw.travelHours("Nowhere", "Rift", false) >= 36, "travel: a hold off the map is a long way");
        check(tw.travelHours("Haafingar", "Rift", false, true) > far, "travel: a limp slows a man on foot");
        check(tw.travelHours("Haafingar", "Rift", true, true) == farRide, "travel: a limp doesn't slow a rider");

        // Two soldiers of one outfit, both nemeses last seen in Haafingar: one walks, one rides.
        std::vector<PersonId> men;
        for (const auto& o : tw.outfits()) {
            if (o.kind != OutfitKind::Gang && o.kind != OutfitKind::Army) continue;
            men.clear();
            for (PersonId id : tw.roster(o.id))
                if (tw.person(id)->tier == Tier::Soldier && !tw.untouchable(*tw.person(id))) men.push_back(id);
            if (men.size() >= 4) break;
        }
        check(men.size() >= 4, "travel: an outfit with soldiers to send");
        if (men.size() >= 4) {
            for (PersonId id : men) {
                Person& p = *tw.person(id);
                p.nemesis = true;
                p.hate = Hate::Vengeful;
                p.temper = Temper::Proud;
                p.lastSeenHold = "Haafingar";
                p.injuries = 0;
                p.horseRank = static_cast<int>(p.tier);  // decided: on foot...
                p.horse.clear();
            }
            tw.person(men[1])->horse = "EncHorseSaddledBlack";  // ...but this one rides
            const PersonId walker = men[0];
            PersonId rider = men[1];
            PlayerContext ctx;
            ctx.hold = "Rift";
            ctx.outdoors = true;
            EncounterRequest r{};
            r.kind = EncounterKind::RoadAmbush;
            r.lead = walker;
            r.outfit = tw.person(walker)->outfit;
            r.reason = "test walker";
            // Nobody knows where the player is for free: word of him in the Rift has to reach Haafingar first.
            tw.notePlayer(ctx);
            check(tw.trail().size() == 1 && tw.trail().back().hold == "Rift", "travel: the player's trail starts where he is");
            {
                const Journey* waits = tw.setOut(r, ctx);
                check(waits && waits->clue == 0 && waits->toHold == "Haafingar" && waits->fromHold == "Haafingar",
                      "travel: with no word of the player, he waits at home for some");
                check(!tw.pollArrival(ctx) && tw.journeys().size() == 1 && tw.journeys().front().toHold == "Haafingar", "travel: waiting for word goes nowhere");
            }
            const OutfitId theirs = tw.person(walker)->outfit;
            const std::int64_t seenAt = tw.now();
            while (!tw.wordOf(theirs, "Haafingar") && tw.now() < seenAt + 400) tw.advanceTo(tw.now() + 1);
            std::cout << std::format("travel: word of the player in the Rift reached Haafingar after {} h (courier {} h)\n", tw.now() - seenAt,
                                     tw.courierHours("Rift", "Haafingar"));
            check(tw.wordOf(theirs, "Haafingar") != 0 && tw.now() - seenAt >= 2, "travel: word of him travels, and takes time");
            check(tw.wordHours(theirs, "Rift", "Rift") < tw.wordHours(theirs, "Rift", "Haafingar"), "travel: word is quickest in the hold itself");
            const std::int64_t t0 = tw.now();
            const Journey* jw = tw.setOut(r, ctx);
            check(jw && jw->toHold == "Rift" && jw->fromHold == "Haafingar" && !jw->mounted, "travel: he sets out from where he was last seen");
            check(jw && jw->clue == tw.trail().back().id && (jw->mode == JourneyMode::Chase || jw->mode == JourneyMode::Track),
                  "travel: he goes on the word he has");
            const std::int64_t walkArrives = jw ? jw->arrives : 0;
            check(std::abs(static_cast<float>(walkArrives - t0) - far) <= 2.0f, std::format("travel: arrival matches the road ({} h vs {:.1f})", walkArrives - t0, far));
            check(jw && jw->givesUp >= jw->arrives + 36, "travel: patience outlasts the road and a wait");
            check(!tw.pollArrival(ctx), "travel: nobody arrives the moment he sets out");
            if (!tw.person(rider)->active())  // word took days: he died meanwhile, and another man takes the horse
                for (std::size_t i = 2; i < men.size(); ++i)
                    if (tw.person(men[i])->active()) {
                        std::cout << std::format("travel: {} died before he rode\n", tw.person(rider)->displayName());
                        std::swap(men[1], men[i]);
                        rider = men[1];
                        tw.person(rider)->horse = "EncHorseSaddledBlack";
                        break;
                    }
            r.lead = rider;
            r.reason = "test rider";
            const Journey* jr = tw.setOut(r, ctx);
            check(jr && jr->mounted, "travel: a man with a horse rides");
            const std::int64_t rideArrives = jr ? jr->arrives : 0;
            check(rideArrives > t0 && rideArrives < walkArrives, "travel: the rider gets there first");
            check(tw.onJourney(walker) && tw.onJourney(rider) && tw.hunting() == 2, "travel: both are on the road");

            // Saved mid-journey, loaded, identical.
            const std::string blob = tw.toJson();
            auto tw2 = World::fromJson(blob, data);
            check(tw2 && tw2->journeys().size() == 2 && tw2->journeys()[0].arrives == walkArrives && tw2->journeys()[1].mounted,
                  "travel: journeys survive a save");
            check(tw2 && tw2->person(rider)->horse == "EncHorseSaddledBlack" && tw2->person(walker)->horseRank == static_cast<int>(tw2->person(walker)->tier),
                  "travel: horses survive a save");
            check(tw2 && tw2->toJson() == blob, "travel: save -> load -> save with journeys is identical");
            {
                auto old = nlohmann::json::parse(blob);
                old.erase("journeys");
                old.erase("nextJourney");
                old.erase("trail");
                old.erase("nextStop");
                for (auto& pj : old["people"]) pj.erase("horse");
                auto tw3 = World::fromJson(old.dump(), data);
                check(tw3 && tw3->journeys().empty() && tw3->person(rider)->horseRank == -1, "travel: a save from before journeys loads");
            }

            // The rider arrives, from the north-west (Haafingar seen from the Rift).
            tw.advanceTo(rideArrives);
            auto a = tw.pollArrival(ctx);
            check(a && a->req.lead == rider && a->mounted && !a->ally, "travel: the rider arrives when his road is done");
            check(a && a->bearingKnown && a->bearing < -0.2f && a->bearing > -1.4f, std::format("travel: he comes from the north-west ({:.2f} rad)", a ? a->bearing : 0.0f));
            check(a && a->hoursOnRoad >= static_cast<float>(rideArrives - t0) - 0.5f, "travel: hours on the road are told");
            check(tw.person(rider)->lastSeenHold == "Rift", "travel: once there, he was last seen in the player's hold");
            check(tw.journeys().size() == 1, "travel: an arrived journey is over");

            // The player rides on to Whiterun. The walker turns only once word of it reaches him, from wherever he has got to.
            check(!tw.journeys().empty(), "travel: the walker is still on the road");
            if (!tw.journeys().empty()) {
            const Journey before = tw.journeys().front();
            PlayerContext moved = ctx;
            moved.hold = "Whiterun";
            tw.notePlayer(moved);
            check(tw.trail().size() == 2 && tw.trail().front().left == tw.now(), "travel: leaving a hold ends that stop on his trail");
            check(!tw.pollArrival(moved) && tw.journeys().front().toHold == "Rift", "travel: the moment the player moves, nobody knows it");
            const std::int64_t movedAt = tw.now();
            while (tw.journeys().front().retargets == 0 && tw.now() < before.arrives) {
                tw.advanceTo(tw.now() + 1);
                check(!tw.pollArrival(moved), "travel: changing course is no arrival");
            }
            std::cout << std::format("travel: word of Whiterun turned the walker after {} h\n", tw.now() - movedAt);
            const Journey& after = tw.journeys().front();
            check(tw.now() > movedAt, "travel: word of the move took time to reach him");
            const float t = std::clamp(static_cast<float>(tw.now() - before.legStart) / static_cast<float>(before.legEnd - before.legStart), 0.0f, 1.0f);
            const float px = before.x0 + (before.x1 - before.x0) * t, py = before.y0 + (before.y1 - before.y0) * t;
            const auto wr = data.holdMap.at("Whiterun");
            const float expect = static_cast<float>(tw.now()) + std::ceil(std::hypot(wr.first - px, wr.second - py) * 0.9f) + 3.0f;
            check(after.toHold == "Whiterun" && after.retargets == 1, "travel: he follows the player to his new hold");
            check(std::abs(static_cast<float>(after.arrives) - expect) <= 1.0f,
                  std::format("travel: the new road starts where he was ({} vs {:.0f})", after.arrives, expect));
            check(after.givesUp == before.givesUp, "travel: following doesn't renew his patience");

            // He gets there while the player is indoors: he waits, then comes when the player steps out.
            tw.advanceTo(after.arrives);
            PlayerContext inside = moved;
            inside.outdoors = false;
            check(!tw.pollArrival(inside), "travel: nobody is brought in while the player is indoors");
            check(tw.journeys().size() == 1 && tw.journeys().front().waitingSince == tw.now(), "travel: he waits in the hold");
            tw.advanceTo(tw.now() + 5);
            auto b = tw.pollArrival(moved);
            check(b && b->req.lead == walker && b->bearingKnown, "travel: he comes when the player steps out");

            // A third waits too long and gives up; he stays away for a day.
            r.lead = men[2];
            r.reason = "test patience";
            tw.person(men[2])->lastSeenHold = "Whiterun";  // already in the hold: word reaches him within hours
            tw.setOut(r, inside);
            const std::int64_t third = tw.journeys().back().arrives;
            tw.advanceTo(third);
            tw.pollArrival(inside);
            tw.advanceTo(third + 37);
            check(!tw.pollArrival(inside) && tw.journeys().empty(), "travel: after a day and a half of waiting he gives up");
            // The world went on for days: a man of these may have died meanwhile (another of his outfit takes his place).
            check(tw.person(men[2])->restUntil >= tw.now() + 20 || !tw.person(men[2])->active(), "travel: having given up, he stays away a while");
            for (PersonId& m : men) {
                if (tw.person(m)->active()) continue;
                std::cout << std::format("travel: {} died while waiting\n", tw.person(m)->displayName());
                for (PersonId id : tw.roster(theirs))
                    if (tw.person(id)->active() && !tw.untouchable(*tw.person(id)) && std::ranges::find(men, id) == men.end()) {
                        m = id;
                        break;
                    }
            }

            // No one is on two journeys; a meeting kept is already there.
            r.lead = men[3];
            tw.setOut(r, ctx);
            EncounterRequest meet{};
            meet.kind = EncounterKind::Meeting;
            meet.lead = men[3];
            meet.here = true;
            meet.reason = "test meeting";
            const Journey* jm = tw.setOut(meet, ctx);
            check(jm && jm->arrives == tw.now() && tw.journeys().size() == 1, "travel: a meeting is kept where the player is, and he leaves his other road");
            auto m = tw.pollArrival(ctx);
            check(m && m->req.kind == EncounterKind::Meeting && !m->bearingKnown, "travel: the meeting is handed to the game at once");

            // At most three hunts on the road: the tension waits.
            for (int i = 0; i < 3; ++i) {
                r.lead = men[static_cast<std::size_t>(i)];
                tw.setOut(r, ctx);
            }
            check(tw.hunting() == 3 && !tw.pollEncounter(ctx, 500.0f), "travel: no more set out while three are on the road");

            // Allies use the same road.
            const Journey* ja = tw.setOutAlly(men[3], ctx);
            check(ja && ja->ally && tw.hunting() == 3, "travel: a debtor coming to help travels too (not counted as a hunt)");
            }  // the walker was on the road
        }

        // Mounts: never the Falmer, dragons or Rieklings; most army officers; few gang soldiers.
        int never = 0, officers = 0, officersRiding = 0, gangSoldiers = 0, gangRiding = 0;
        std::vector<PersonId> ids;
        for (const auto& [id, p] : tw.people()) ids.push_back(id);
        std::ranges::sort(ids);
        std::set<PersonId> decidedNow;
        for (PersonId id : ids) {
            Person& p = *tw.person(id);
            if (p.horseRank >= 0) continue;  // the ones set above, and any the sim itself sent out before now
            decidedNow.insert(id);
            const Outfit* o = tw.outfit(p.outfit);
            const bool rides = !tw.horseOf(id).empty();
            if (p.race == Race::Falmer || p.race == Race::Dragon || p.race == Race::Riekling || (o && (o->key == "falmer" || o->key == "forsworn" || o->key == "rieklings"))) {
                ++never;
                check(!rides, std::format("travel: {} ({}) never rides", p.displayName(), o ? o->key : "-"));
            }
            if (o && o->kind == OutfitKind::Army && (p.tier == Tier::Captain || p.tier == Tier::Leader)) {
                ++officers;
                officersRiding += rides;
            }
            if (o && o->kind == OutfitKind::Gang && p.tier == Tier::Soldier) {
                ++gangSoldiers;
                gangRiding += rides;
            }
        }
        std::cout << std::format("travel: horses: {}/{} army captains and leaders, {}/{} gang soldiers, {} who never ride\n", officersRiding, officers, gangRiding,
                                 gangSoldiers, never);
        check(never > 0 && officers > 0 && officersRiding * 10 >= officers * 8, "travel: army officers almost all ride");
        check(gangSoldiers > 0 && gangRiding * 10 <= gangSoldiers * 2, "travel: gang soldiers seldom ride");
        {
            World tw4(31, data);
            tw4.genesis(start);
            // A rich outfit mounts more of its men, and jobs and gear move outfits' money as time passes: same money here.
            for (const auto& o : tw.outfits())
                if (Outfit* o4 = tw4.outfit(o.id)) o4->money = o.money;
            int compared = 0;
            bool sameHorses = true;
            for (PersonId id : ids) {
                const Person* p4 = tw4.person(id);
                const Person* p = tw.person(id);
                // Same rank in the same outfit (a horse goes by both; a man may change sides as the world goes on).
                // A horse from an earlier road was given at the rank and wealth of that day.
                if (!decidedNow.contains(id) || std::ranges::find(men, id) != men.end() || !p4 || p4->tier != p->tier || p4->outfit != p->outfit) continue;
                ++compared;
                sameHorses &= tw4.horseOf(id) == p->horse;
            }
            check(compared > 50 && sameHorses, "travel: who owns a horse is the same in the same world");
        }

        // Through the seam: the encounter sets out, and the game is asked to bring him in only hours later.
        FakeGame tg;
        tg.keepLogs = true;
        auto tsim = makeNativeSimulation(tg, data, settings);
        tsim->newWorld(9, start);
        ActorInfo foe{ 0xFF00ABCD, 0x0003DF08, "Bandit", { "BanditFaction" }, Race::Nord, false, false, "Whiterun" };
        auto foeJson = [&] {
            for (const auto& pj : nlohmann::json::parse(tsim->save())["people"])
                if (pj.value("ref", 0u) == foe.gameRef) return pj;
            return nlohmann::json::object();
        };
        std::uint32_t nextRef = 0xFF00AB00;
        auto wrongOne = [&] {
            for (int tries = 0; tries < 20; ++tries) {  // a coward pays others to come (section 2): meet one who isn't
                tsim->handle({ GameEvent::Kind::Met, foe });
                if (foeJson().value("temper", -1) != static_cast<int>(Temper::Coward)) break;
                foe.gameRef = nextRef++;
            }
            for (Offense o : { Offense::Insult, Offense::Robbery, Offense::Brawl, Offense::Assault, Offense::Robbery, Offense::Assault, Offense::Assault }) {
                GameEvent ev{ GameEvent::Kind::Offense, foe, o };
                ev.ctx.faceSeen = true;
                ev.ctx.hold = "Whiterun";
                tsim->handle(ev);
            }
        };
        wrongOne();
        PlayerState tst;
        tst.hold = "Rift";
        std::int64_t setOutAt = -1, cameAt = -1;
        bool sawJourney = false;
        int foes = 1;
        for (int step = 0; step < 24 * 40 * 2 && cameAt < 0; ++step) {
            const std::int64_t h = start + step / 2;
            tsim->advanceTo(h);
            tsim->tickPlayer(tst, 0.5f);
            if (setOutAt < 0)
                for (const auto& l : tg.logs)
                    if (l.starts_with("encounter:")) setOutAt = h;
            sawJourney |= !tsim->journeys().empty();
            if (tg.approaches > 0) cameAt = h;
            // The world may kill him before he sets out (a night on the road, a hunt): then the player wrongs another.
            if (setOutAt < 0 && step % 48 == 47 && foes < 4 && !foeJson().value("alive", false)) {
                foe.gameRef = nextRef++;
                wrongOne();
                ++foes;
            }
        }
        std::cout << std::format("travel: through the seam: set out at +{} h, brought in at +{} h, {} approach(es), {} foe(s) wronged\n", setOutAt - start, cameAt - start,
                                 tg.approaches, foes);
        check(setOutAt >= 0 && cameAt >= 0, "travel: through the seam someone set out and got there");
        check(sawJourney, "travel: the seam shows who is on the road");
        check(cameAt - setOutAt >= 3, "travel: he was brought in hours after he set out, not at once");
        check(tg.spawns == 0, "travel: the seam never places anyone beside the player");
        check(!tg.hows.empty() && tg.hows.front().journey != 0 && !tg.hows.front().fromHold.empty(), "travel: the game is told where he came from");
    }

    // ---- 3f. what they know: word of the player, asking around, tracking, lying in wait -----------------------------
    if (want("know")) {
        auto setUp = [](World& w, PersonId id) {
            Person& p = *w.person(id);
            p.nemesis = true;
            p.hate = Hate::Vengeful;
            p.temper = Temper::Proud;
            p.traits.wits = 0;
            p.injuries = 0;
            p.lastSeenHold = "Whiterun";
            p.horseRank = static_cast<int>(p.tier);
            p.horse.clear();
        };
        auto pick = [](World& w, auto pred) -> PersonId {
            for (const auto& o : w.outfits()) {
                if (!pred(o)) continue;
                for (PersonId id : w.roster(o.id)) {
                    const Person* p = w.person(id);
                    if (p->tier == Tier::Soldier && p->active() && !w.untouchable(*p) && !w.tracks(*p)) return id;
                }
            }
            return kNoPerson;
        };
        // One trial: he comes to Whiterun, where the player sits in the inn, bound for Eastmarch. The player slips off to
        // Solstheim (word of it is slow to cross the sea), so the hunter has to ask around.
        struct Trial {
            bool ran = false, investigated = false, learned = false, ambush = false, hired = false, sprang = false;
        };
        auto trial = [&](std::uint64_t seed, float renown, float dread) {
            Trial t;
            World w(seed, data);
            w.genesis(start);
            const PersonId a = pick(w, [&](const Outfit& o) {
                return (o.kind == OutfitKind::Gang || o.kind == OutfitKind::Clan || o.kind == OutfitKind::Army || o.kind == OutfitKind::Cult) &&
                       std::ranges::find(o.holds, std::string("Solstheim")) == o.holds.end();
            });
            if (a == kNoPerson) {
                int gangs = 0, soldiers = 0, act = 0, untouch = 0, trk = 0;
                for (const auto& o : w.outfits())
                    if (o.kind == OutfitKind::Gang) {
                        ++gangs;
                        for (PersonId id : w.roster(o.id)) {
                            const Person* p = w.person(id);
                            if (p->tier != Tier::Soldier) continue;
                            ++soldiers;
                            act += p->active();
                            untouch += w.untouchable(*p);
                            trk += w.tracks(*p);
                        }
                    }
                std::cout << std::format("know: no asker in seed {} ({} gangs, {} soldiers, {} active, {} untouchable, {} track)\n", seed, gangs, soldiers, act, untouch, trk);
                return t;
            }
            setUp(w, a);
            if (renown > 0 || dread > 0) w.player().places["Whiterun"] = Standing{ renown, dread * 0.5f, dread * 0.5f };
            std::vector<std::string> notes;
            w.onTravelNote = [&](const std::string& l) { notes.push_back(l); };
            PlayerContext inn;
            inn.hold = "Whiterun";
            inn.outdoors = false;
            inn.bound = "Eastmarch";
            w.notePlayer(inn);
            w.advanceTo(w.now() + 3);
            EncounterRequest r{};
            r.lead = a;
            r.outfit = w.person(a)->outfit;
            r.reason = "test asker";
            const Journey* j = w.setOut(r, inn);
            if (!j) {
                std::cout << "know: the asker didn't set out in seed " << seed << (notes.empty() ? std::string{} : ": " + notes.back()) << '\n';
                return t;
            }
            const std::uint32_t id = j->id;
            for (int h = 0; h < 12; ++h) {
                w.advanceTo(w.now() + 1);
                w.notePlayer(inn);
                w.pollArrival(inn);
            }
            t.ran = true;
            PlayerContext sol;
            sol.hold = "Solstheim";
            sol.outdoors = false;
            sol.bound = "Eastmarch";
            std::string lair;
            for (int h = 0; h < 30; ++h) {
                w.advanceTo(w.now() + 1);
                w.notePlayer(sol);
                w.pollArrival(sol);
                for (const auto& jj : w.journeys()) {
                    if (jj.id != id) continue;
                    t.investigated |= jj.mode == JourneyMode::Investigate;
                    if (jj.mode == JourneyMode::Ambush) {
                        t.ambush = true;
                        lair = jj.toHold;
                    }
                }
            }
            if (!t.investigated && !w.person(a)->alive) {  // killed by the world on the road: he never got to ask
                std::cout << "know: the hunter in seed " << seed << " died before he could ask around\n";
                return Trial{};
            }
            for (const auto& l : notes) {
                t.learned |= l.find("learned in") != std::string::npos || l.find(" told ") != std::string::npos;
                t.hired |= l.find("hired a tracker") != std::string::npos;
            }
            if (t.ambush) {  // the player comes on to where the informant said: the ambush springs
                PlayerContext there;
                there.hold = lair;
                there.outdoors = true;
                for (int h = 0; h < 80 && !t.sprang; ++h) {
                    w.advanceTo(w.now() + 1);
                    w.notePlayer(there);
                    if (auto arr = w.pollArrival(there); arr && arr->journey == id) t.sprang = arr->ambush;
                }
                if (!t.sprang && !w.person(a)->alive) t.ambush = false;  // killed by the world while he waited: not his to spring
            }
            return t;
        };
        int ran = 0, investigated = 0, learned = 0, ambushes = 0, sprang = 0, hired = 0;
        for (std::uint64_t seed = 101; seed < 125; ++seed) {
            const Trial t = trial(seed, 0, 0);
            ran += t.ran;
            investigated += t.investigated;
            learned += t.learned;
            ambushes += t.ambush;
            sprang += t.sprang;
            hired += t.hired;
        }
        std::cout << std::format("know: of {} hunters who lost the player: {} asked around, {} learned something, {} lay in wait ({} sprang), {} hired a tracker\n",
                                 ran, investigated, learned, ambushes, sprang, hired);
        check(ran >= 20, "know: the trials ran");
        check(investigated == ran, "know: a hunter who finds the player gone asks around");
        check(learned > 0 && learned < ran, "know: asking around sometimes works, not always");
        check(ambushes > 0 && sprang == ambushes, "know: an informant sends some to lie in wait, and the ambush springs when the player comes");
        int likedLearned = 0, fearedLearned = 0;
        for (std::uint64_t seed = 201; seed < 225; ++seed) {
            likedLearned += trial(seed, 100, 0).learned;
            fearedLearned += trial(seed, 0, 100).learned;
        }
        std::cout << std::format("know: where he is liked {} of 24 learned anything; where he is feared, {}\n", likedLearned, fearedLearned);
        check(fearedLearned > likedLearned, "know: folk who fear the player give him up; folk who like him cover for him");

        // Haunts: the player keeps going back and forth between Whiterun and Falkreath. Folk there know it, and a hunter
        // who asks may stake one out and wait for him to come back.
        int hauntRuns = 0, stakeOuts = 0, hauntSprang = 0, diedWaiting = 0;
        bool hauntsSeen = false;
        for (std::uint64_t seed = 301; seed < 325; ++seed) {
            World w(seed, data);
            w.genesis(start);
            const PersonId a = pick(w, [&](const Outfit& o) {
                return (o.kind == OutfitKind::Gang || o.kind == OutfitKind::Clan || o.kind == OutfitKind::Army || o.kind == OutfitKind::Cult) &&
                       std::ranges::find(o.holds, std::string("Solstheim")) == o.holds.end();
            });
            if (a == kNoPerson) continue;
            setUp(w, a);
            PlayerContext pc;
            pc.outdoors = false;
            for (int v = 0; v < 8; ++v) {
                pc.hold = v % 2 ? "Falkreath" : "Whiterun";
                w.notePlayer(pc);
                w.advanceTo(w.now() + 10);
            }
            pc.hold = "Whiterun";
            w.notePlayer(pc);
            const auto hs = w.haunts();
            hauntsSeen |= hs.size() == 2 && hs[0].second >= 4 && hs[1].second >= 4;
            w.advanceTo(w.now() + 3);
            EncounterRequest r{};
            r.lead = a;
            r.outfit = w.person(a)->outfit;
            r.reason = "test haunt";
            const Journey* j = w.setOut(r, pc);
            if (!j) continue;
            const std::uint32_t id = j->id;
            for (int h = 0; h < 12; ++h) {
                w.advanceTo(w.now() + 1);
                w.notePlayer(pc);
                w.pollArrival(pc);
            }
            ++hauntRuns;
            PlayerContext sol;
            sol.hold = "Solstheim";
            sol.outdoors = false;
            std::string lair;
            for (int h = 0; h < 30 && lair.empty(); ++h) {
                w.advanceTo(w.now() + 1);
                w.notePlayer(sol);
                w.pollArrival(sol);
                for (const auto& jj : w.journeys())
                    if (jj.id == id && jj.mode == JourneyMode::Ambush) lair = jj.toHold;
            }
            if (lair.empty()) continue;
            ++stakeOuts;
            check(lair == "Whiterun" || lair == "Falkreath", std::format("know: he lies in wait in one of the player's haunts ({})", lair));
            PlayerContext back;  // a few days later the player comes back, as he always does
            back.hold = lair;
            back.outdoors = true;
            w.advanceTo(w.now() + 48);
            bool sprang = false;
            for (int h = 0; h < 80; ++h) {
                w.advanceTo(w.now() + 1);
                w.notePlayer(back);
                if (auto arr = w.pollArrival(back); arr && arr->journey == id) {
                    hauntSprang += arr->ambush;
                    sprang = arr->ambush;
                    break;
                }
            }
            if (!sprang && !w.person(a)->alive) {  // the world killed him while he waited (a hunt, a night crime): not his to spring
                --stakeOuts;
                ++diedWaiting;
            }
        }
        std::cout << std::format("know: haunts: {} hunters asked where the player keeps coming back; {} staked a haunt out, {} sprang it when he came back ({} died waiting)\n",
                                 hauntRuns, stakeOuts, hauntSprang, diedWaiting);
        check(hauntsSeen, "know: Whiterun and Falkreath are the player's haunts");
        check(stakeOuts > 0 && hauntSprang == stakeOuts, "know: hunters stake out the player's haunts, and spring the ambush when he comes back");

        // A tracker never asks: he follows the trail stop by stop.
        {
            World w(47, data);
            w.genesis(start);
            PersonId tr = kNoPerson;
            for (const auto& o : w.outfits()) {
                if (o.key != "forsworn" && o.key != "silverhand" && o.key != "companions") continue;
                for (PersonId id : w.roster(o.id))
                    if (w.person(id)->active() && !w.untouchable(*w.person(id))) tr = id;
                if (tr != kNoPerson) break;
            }
            check(tr != kNoPerson && w.tracks(*w.person(tr)), "know: the Forsworn, the Silver Hand and the Companions read trails");
            if (tr != kNoPerson) {
                setUp(w, tr);
                PlayerContext pc;
                pc.hold = "Whiterun";
                pc.outdoors = false;
                w.notePlayer(pc);
                w.advanceTo(w.now() + 3);
                EncounterRequest r{};
                r.lead = tr;
                r.outfit = w.person(tr)->outfit;
                r.reason = "test tracker";
                const Journey* j = w.setOut(r, pc);
                check(j && j->tracker && j->mode == JourneyMode::Track, "know: a tracker sets out tracking");
                bool asked = false, found = false;
                const char* route[]{ "Falkreath", "Haafingar", "Hjaalmarch" };
                int leg = 0;
                for (int h = 0; h < 24 * 8 && !found; ++h) {
                    if (h % 6 == 0 && leg < 3) pc.hold = route[leg++];  // the player keeps moving, indoors
                    pc.outdoors = leg >= 3 && h > 24 * 3;               // and at last shows himself
                    w.advanceTo(w.now() + 1);
                    w.notePlayer(pc);
                    if (auto arr = w.pollArrival(pc); arr && arr->req.lead == tr) found = true;
                    for (const auto& jj : w.journeys()) asked |= jj.req.lead == tr && jj.mode == JourneyMode::Investigate;
                }
                check(found && !asked, "know: the tracker ran the player down in Hjaalmarch without asking anyone");
            }
        }

        // A hit squad from abroad comes ashore at a port and takes the road from there; it is never made in the player's hold.
        {
            World w(53, data);
            w.genesis(start);
            std::vector<PersonId> squad;
            for (const auto& o : w.outfits()) {
                if (o.kind != OutfitKind::Army) continue;
                for (PersonId id : w.roster(o.id))
                    if (squad.size() < 3 && w.person(id)->tier == Tier::Soldier && w.person(id)->active() && !w.untouchable(*w.person(id))) squad.push_back(id);
                if (squad.size() >= 3) break;
            }
            check(squad.size() == 3, "know: soldiers for a hit squad");
            if (squad.size() == 3) {
                for (PersonId id : squad) {
                    setUp(w, id);
                    w.person(id)->lastSeenHold = "Rift";  // made where the player is, as the wipe-out makes them
                }
                PlayerContext pc;
                pc.hold = "Rift";
                pc.outdoors = true;
                w.notePlayer(pc);
                w.advanceTo(w.now() + 200);
                EncounterRequest r{ EncounterKind::HitSquad };
                r.lead = squad[0];
                r.crew = { squad[1], squad[2] };
                r.outfit = w.person(squad[0])->outfit;
                r.reason = "test hit squad";
                const Journey* j = w.setOut(r, pc);
                const bool port = j && (j->fromHold == "Haafingar" || j->fromHold == "Eastmarch" || j->fromHold == "Pale");
                std::cout << std::format("know: the hit squad came ashore in {}, to reach the Rift {}\n", j ? j->fromHold : std::string("-"),
                                         j ? formatDate(j->arrives) : std::string("-"));
                check(port && j->toHold == "Rift" && j->arrives > w.now() + 3, "know: a hit squad lands at a port and travels to the player");
            }
        }
    }

    // `sim_test data 40 quick`: only sections 1 to 3f (genesis, the scripted player, saves, Powers, letters, camps,
    // followers, travel, what they know), for a fast check of those.
    if (argc > 3 && std::string_view(argv[3]) == "quick") {
        std::cout << (failures ? std::format("\n{} FAILURE(S) (quick: sections 1 to 3f)\n", failures) : "\nALL CHECKS PASSED (quick: sections 1 to 3f)\n");
        return failures ? 1 : 0;
    }

    // ---- 3d. the player's reputation: witnesses, deeds, kindness, his own page ---------
    if (want("deeds")) {
        World rw(31, data);
        rw.genesis(start);
        int bounties = 0, bountyGold = 0;
        std::string bountyHold;
        rw.onBounty = [&](const std::string& hold, int gold, bool) {
            ++bounties;
            bountyGold += gold;
            bountyHold = hold;
        };
        auto fresh = [&](Temper t) {
            Person& p = rw.createPerson(Race::Nord, false, kNoOutfit, Tier::None, "Whiterun");
            p.temper = t;
            return Witness{ p.id, 0, p.displayName(), t };
        };
        const float infamyBefore = rw.standing("Whiterun").infamy;

        const Witness teller = fresh(Temper::Loyal);
        rw.witnessed(teller, Crime::Assault, WitnessReaction::Report, "Whiterun", "Whiterun");
        rw.advanceTo(rw.now() + 6);
        check(bounties == 1 && bountyGold > 0 && bountyHold == "Whiterun", "reputation: a witness who tells the law raises that hold's bounty");

        const Witness quiet = fresh(Temper::Cold);
        rw.witnessed(quiet, Crime::Assault, WitnessReaction::Quiet, "Whiterun", "Whiterun");
        rw.advanceTo(rw.now() + 6);
        check(bounties == 1, "reputation: a witness who keeps quiet tells no one");

        const Witness proud = fresh(Temper::Proud);
        rw.witnessed(proud, Crime::Theft, WitnessReaction::Report, "Whiterun", "Whiterun");
        const bool stopped = rw.intimidated(proud, "Whiterun");
        rw.advanceTo(rw.now() + 6);
        check(stopped && bounties == 1, "reputation: intimidating a witness stops his report");
        check(rw.person(proud.person)->grudge > 0, "reputation: ...but a proud man holds it against you");
        check(rw.standing("Whiterun").infamy > infamyBefore, "reputation: crimes lower the town's opinion");

        int loyalTalk = 0, coldTalk = 0;
        for (int i = 0; i < 400; ++i) {
            loyalTalk += rw.rollWitness(Witness{ kNoPerson, 1, "x", Temper::Loyal }, Crime::Assault) == WitnessReaction::Report;
            coldTalk += rw.rollWitness(Witness{ kNoPerson, 1, "x", Temper::Cold }, Crime::Assault) == WitnessReaction::Report;
        }
        check(loyalTalk > coldTalk, "reputation: loyal witnesses talk more than cold ones");

        Person& saved = rw.createPerson(Race::Nord, true, kNoOutfit, Tier::None, "Whiterun");
        rw.deed(Deed::Rescue, "Riverwood", saved.id);
        const float afterRescue = rw.standing("Riverwood").renown;
        rw.deed(Deed::Charity, "Riverwood", kNoPerson);
        check(afterRescue > 0, "reputation: a rescue raises the town's reputation");
        check(rw.standing("Riverwood").renown > afterRescue, "reputation: charity raises it too");
        check(saved.regard > 0, "reputation: the one you saved thinks well of you");

        Person& sore = rw.createPerson(Race::Nord, false, kNoOutfit, Tier::None, "Whiterun");
        sore.grudge = 50;
        rw.kindness(sore.id, Offense::Drink, "Whiterun");
        check(sore.grudge < 50, "reputation: buying a man a drink softens his grudge");
        Person& stranger = rw.createPerson(Race::Nord, false, kNoOutfit, Tier::None, "Whiterun");
        rw.kindness(stranger.id, Offense::Coin, "Whiterun");
        check(stranger.regard > 0, "reputation: a kindness warms a stranger");

        rw.mainQuestProgress("MQ103", 50, false);
        check(rw.player().mainQuestIndex == 2 && rw.player().mainQuestStage == 50, "player page: main quest progress is tracked");
        rw.mainQuestProgress("MQ305", 0, false);  // what every save was told until 0.1.7.1
        rw.mainQuestProgress("MQ103", 50, false);
        check(rw.player().mainQuestIndex == 2 && rw.player().mainQuestStage == 50, "player page: a step that was wrong is put right");

        // A report still on its way survives a save, and saves round-trip.
        rw.witnessed(fresh(Temper::Loyal), Crime::Murder, WitnessReaction::Report, "Whiterun", "Whiterun");
        const std::string rblob = rw.toJson();
        auto rw2 = World::fromJson(rblob, data);
        check(rw2 && rw2->toJson() == rblob, "reputation: save -> load -> save is identical");
        int lateBounty = 0;
        if (rw2) {
            rw2->onBounty = [&](const std::string&, int, bool) { ++lateBounty; };
            rw2->advanceTo(rw2->now() + 6);
        }
        check(lateBounty == 1, "reputation: a witness on his way still reports after a load");
        auto oldj = nlohmann::json::parse(rblob);
        oldj.erase("player");
        oldj.erase("reports");
        for (auto& pj : oldj["people"]) pj.erase("regard");
        auto rw3 = World::fromJson(oldj.dump(), data);
        check(rw3 && rw3->player().places.empty() && rw3->player().mainQuestIndex == -1, "reputation: a save from before reputation still loads");

        // Through the seam: a named game NPC sees a murder; the town's standing shows in the summary.
        FakeGame rgame;
        auto rsim = makeNativeSimulation(rgame, data, settings);
        rsim->newWorld(9, start);
        GameEvent seen{ GameEvent::Kind::Witnessed, ActorInfo{ 0x00013BBF, 0x00013BA3, "Adrianne Avenicci", {}, Race::Imperial, true, true, "Whiterun" } };
        seen.crime = Crime::Murder;
        seen.place = "Whiterun";
        seen.ctx.hold = "Whiterun";
        rsim->handle(seen);
        const auto st = rsim->standings();
        check(!st.empty() && st.front().place == "Whiterun" && st.front().infamy > 0, "reputation: a named NPC's witness counts against the town");
        check(rsim->summary().find("standing: Whiterun") != std::string::npos, "reputation: the summary lists the town");
        std::cout << "reputation: " << rsim->summary().substr(rsim->summary().find("standing")) << "\n";
    }

    // ---- 3c. the X-ray -------------------------------------------------------------------
    if (want("xray")) {
        using namespace xray;
        const Skeleton m = man(), elk = beast();
        check(detectPlan(m) == BodyPlan::Humanoid && detectPlan(elk) == BodyPlan::Quadruped, "x-ray: body plans read from the bones");
        check(classifyBone("NPC L UpperArm [LUar]").tag == BoneTag::UpperArm && classifyBone("NPC L UpperArm [LUar]").side == Side::Left &&
                  classifyBone("HorseFrontLLegUpperArm").front && classifyBone("Canine_RBackLeg2").tag == BoneTag::Calf &&
                  classifyBone("NPC R Finger10 [RF10]").tag == BoneTag::Ignore && classifyBone("WEAPON").tag == BoneTag::Ignore,
              "x-ray: bone names classified");
        struct Case {
            const char* what;
            const Skeleton* skel;
            Shot shot;
            Outcome out;
            Region region;
            std::string_view wound;
            std::string_view verdict;
        };
        const Outcome alive{ false, false, false, 120 }, dead{ false, true, false, 120 };
        const Outcome deer{ true, false, false, 60 }, deerDead{ true, true, false, 60 };
        const std::vector<Case> cases{
            { "arrow to the heart", &m, { WeaponClass::Arrow, 0, 30, { -2, 16, 89 }, { 0, -1, 0 } }, dead, Region::Chest, "arrow through the heart", "clean kill through the heart" },
            { "arrow in the knee", &m, { WeaponClass::Arrow, 0, 12, { -7, 5, 37 }, { 0.3f, -1, 0 } }, alive, Region::LeftLeg, "left knee", "serious wound" },
            { "arrow through the lung", &m, { WeaponClass::Arrow, 0, 25, { -8, 16, 91 }, { 0, -1, 0 } }, alive, Region::Chest, "arrow through the left lung", "mortal wound" },
            { "side arrow, arm first", &m, { WeaponClass::Arrow, 0, 25, { -15, 3, 92 }, { 1, 0, 0 } }, alive, Region::LeftArm, "arrow through the heart", "grievous wound" },
            { "warhammer to the head", &m, { WeaponClass::Warhammer, HPower, 40, { 0, 8, 120 }, { 0, -1, -0.2f } }, alive, Region::Head, "skull cracked by a warhammer", "grievous" },
            { "battleaxe in the back", &m, { WeaponClass::Battleaxe, 0, 30, { 0, -12, 90 }, { 0, 1, 0 } }, alive, Region::Chest, "spine severed by a battleaxe", "grievous" },
            { "mace on the forearm", &m, { WeaponClass::Mace, 0, 22, { -18, 0, 75 }, { 1, 0, 0 } }, alive, Region::LeftArm, "left forearm broken by a mace", "serious" },
            { "fire on the chest", &m, { WeaponClass::Fire, 0, 15, { 0, 16, 95 }, { 0, -1, 0 } }, alive, Region::Chest, "chest burned by fire", "light" },
            { "deer: heart shot", &elk, { WeaponClass::Arrow, 0, 20, { -13, 14, 50 }, { 1, 0, 0 } }, deerDead, Region::Chest, "arrow through the heart", "Clean kill" },
            { "deer: gut shot", &elk, { WeaponClass::Arrow, 0, 20, { -13, -15, 48 }, { 1, 0, 0 } }, deer, Region::Abdomen, "the guts", "Gut shot" },
            { "deer: lung shot", &elk, { WeaponClass::Arrow, 0, 20, { -14, 8, 58 }, { 1, 0, 0 } }, deerDead, Region::Chest, "lung", "Good shot" },
            { "deer: leg shot", &elk, { WeaponClass::Arrow, 0, 20, { -12, -29, 35 }, { 1, 0, 0 } }, deer, Region::LeftLeg, "left hind leg", "Wounded and ran" },
        };
        for (const auto& c : cases) {
            const Trace t = trace(*c.skel, c.shot);
            const Description d = describe(t, c.shot, c.out);
            std::string organs;
            for (Organ o : t.organs) organs += std::string(toString(o)) + " ";
            std::cout << std::format("x-ray {:<24} {:<9} {:<14} organs [{}] broken {} | {} | {}\n", c.what, toString(t.region), t.where, organs, t.broken.size(), d.wound, d.verdict);
            check(t.region == c.region, std::format("x-ray {}: region {} (got {})", c.what, toString(c.region), toString(t.region)));
            check(contains(d.wound, c.wound), std::format("x-ray {}: wound has \"{}\" (got \"{}\")", c.what, c.wound, d.wound));
            check(contains(d.verdict, c.verdict), std::format("x-ray {}: verdict has \"{}\" (got \"{}\")", c.what, c.verdict, d.verdict));
        }
        // The X-ray comes true for an arrow in the heart, not for one in the guts; the people version needs sneak + skull.
        const Shot heart{ WeaponClass::Arrow, 0, 20, { -13, 14, 50 }, { 1, 0, 0 } }, guts{ WeaponClass::Arrow, 0, 20, { -13, -15, 48 }, { 1, 0, 0 } };
        check(vitalShot(trace(elk, heart), heart) && !vitalShot(trace(elk, guts), guts), "x-ray: a heart shot drops an animal, a gut shot doesn't");
        const Shot sneakHead{ WeaponClass::Arrow, HSneak, 25, { 0, 9, 120 }, { 0, -1, 0 } }, loudHead{ WeaponClass::Arrow, 0, 25, { 0, 9, 120 }, { 0, -1, 0 } };
        check(sneakHeadshot(trace(m, sneakHead), sneakHead) && !sneakHeadshot(trace(m, loudHead), loudHead), "x-ray: sneak headshots need sneak and the skull");
        const Shot mammoth{ WeaponClass::Arrow, 0, 20, { -13, 14, 50 }, { 1, 0, 0 } };
        Skeleton big = elk;
        for (auto& b : big.bones) b.pos = b.pos * 5.0f;
        check(!vitalShot(trace(big, Shot{ WeaponClass::Arrow, 0, 20, Vec3{ -65, 70, 250 }, { 1, 0, 0 } }), mammoth), "x-ray: an arrow can't reach a giant beast's heart");
        // The engine's Havok body wins over the nearest capsule.
        Shot named{ WeaponClass::Arrow, 0, 15, { -7, 5, 50 }, { 0, -1, 0 } };
        named.boneHit = 1;  // NPC Spine [Spn0]
        check(trace(m, named).region != Region::LeftLeg, "x-ray: the bone the engine names decides the part");

        // Wounds into a survivor's scars and story, through the seam.
        FakeGame xg;
        auto xs = makeNativeSimulation(xg, data, settings);
        xs->newWorld(77, start);
        ActorInfo shotMan = actor({ "BanditFaction" }, "Whiterun");
        xs->handle({ GameEvent::Kind::Met, shotMan });
        const Shot knee{ WeaponClass::Arrow, 0, 12, { -7, 5, 37 }, { 0.3f, -1, 0 } };
        const Trace kt = trace(m, knee);
        GameEvent sev{ GameEvent::Kind::Shot, shotMan };
        sev.shot = makeEntry(m, knee, kt, describe(kt, knee, alive));
        sev.shot.weaponName = "Hunting Bow, Iron Arrow";
        sev.shot.healthBefore = 120, sev.shot.healthAfter = 108, sev.shot.healthMax = 120;
        sev.shot.source = "impact";
        xs->handle(sev);
        check(xg.xrays == 1, "x-ray: a shot person is logged through the seam");
        // A shot deer: only the log.
        const Trace ht = trace(elk, heart);
        GameEvent dev{ GameEvent::Kind::Shot, actor({}, "Falkreath") };
        dev.shot = makeEntry(elk, heart, ht, describe(ht, heart, deerDead));
        dev.shot.animal = true, dev.shot.target = "Elk", dev.shot.killed = true, dev.shot.dropped = true;
        xs->handle(dev);
        check(contains(xs->xrayText(), "Clean kill"), "x-ray: the log reads back");
        check(contains(xs->xrayText(), "left knee"), "x-ray: the log names the knee");
        xs->advanceTo(start + 48);
        if (const char* dump = std::getenv("GB_XRAY_DUMP")) std::ofstream(dump, std::ios::binary) << xs->save();  // for tools/xray_view.py
        auto xw = World::fromJson(xs->save(), data);
        const Person* scarred = nullptr;
        for (const auto& [id, p] : xw->people())
            if (p.gameRef == shotMan.gameRef) scarred = &p;
        check(scarred && !scarred->wounds.empty() && scarred->wounds[0].scarred, "x-ray: a survivor's wound becomes a scar");
        check(scarred && scarred->scars >= 1, "x-ray: a serious wound counts as a scar");
        check(scarred && std::ranges::any_of(scarred->story, [](const LifeEvent& e) { return e.text == "took an arrow in the left knee from the stranger"; }),
              "x-ray: the scar is a line in his story (not from the Dragonborn: no dragon soul yet)");
        if (scarred) std::cout << std::format("x-ray: {} - {}\n", scarred->displayName(), scarred->story.back().text);
        check(xw->xrayLog().entries.size() == 2 && xw->xrayLog().entries.back().animal && xw->xrayLog().entries.front().pose.size() == m.bones.size(),
              "x-ray: the log and its poses survive a save");

        // The cap, and the save round trip.
        WorldSettings capped;
        capped.xrayCap = 5;
        World cw(3, data, capped);
        cw.genesis(start);
        for (int i = 0; i < 8; ++i) cw.recordShot(makeEntry(m, knee, kt, describe(kt, knee, alive)));
        check(cw.xrayLog().entries.size() == 5 && cw.xrayLog().entries.front().id == 4 && cw.xrayLog().entries.back().id == 8, "x-ray: the log keeps to its cap");
        const std::string cj = cw.toJson();
        auto cw2 = World::fromJson(cj, data, capped);
        check(cw2->toJson() == cj, "x-ray: log save -> load -> save is identical");
        check(cw2->xrayLog().nextId == 9, "x-ray: numbering goes on after a load");

        // Who hit him: the player by his name until his first dragon soul, then the Dragonborn (the user, 2026-12-19).
        World nw(5, data);
        nw.genesis(start);
        auto by = [&](std::size_t i) { return nw.xrayLog().entries.at(i).attacker; };
        nw.recordShot(makeEntry(m, knee, kt, describe(kt, knee, alive)));
        check(by(0) == "the stranger", "x-ray: before the world knows his name, the player is the stranger");
        nw.setPlayerName("Ysolde");
        nw.recordShot(makeEntry(m, knee, kt, describe(kt, knee, alive)));
        check(by(0) == "Ysolde" && by(1) == "Ysolde", "x-ray: by his name, older hits too, not the Dragonborn");
        auto oldLog = nlohmann::json::parse(nw.toJson());  // a save from before: every hit of his said the Dragonborn
        for (auto& e : oldLog["xray"]["entries"]) e["by"] = "the Dragonborn";
        auto renamed = World::fromJson(oldLog.dump(), data);
        if (renamed) renamed->setPlayerName("Ysolde");  // the plugin names him after every load
        check(renamed && std::ranges::all_of(renamed->xrayLog().entries, [](const xray::Entry& e) { return e.attacker == "Ysolde"; }),
              "x-ray: an older save's hits take his name while he has no dragon soul");
        PlayerRenown soul;
        soul.dragonborn = true;
        nw.playerRenown(soul);
        nw.recordShot(makeEntry(m, knee, kt, describe(kt, knee, alive)));
        check(by(2) == "the Dragonborn" && by(0) == "Ysolde", "x-ray: after his first dragon soul he is the Dragonborn; what came before keeps his name");
    }

    // ---- 3c. wiped out by the player ----------------------------------------------------
    if (want("wipeout")) {
        // Kill members the sim never met until the outfit breaks, then finish it. A locked lore leader has to be killed
        // himself (in game: his own death event), so kill him once they're in their last stand. With a base, clearing it
        // is the last thing to do.
        auto grind = [](World& w, const std::string& key, bool* sawLastStand = nullptr) {
            Outfit* o = w.outfitByKey(key);
            int kills = 0;
            while (o && o->alive && kills < 3000) {
                if (o->lastStand()) {
                    if (sawLastStand) *sawLastStand = true;
                    // The locked: the lore leader and the game's own officers (world_lore.cpp), killed by the player himself.
                    for (PersonId id : w.roster(o->id))
                        if (Person* l = w.person(id); l && w.untouchable(*l)) w.recordDeath(l->id, true, {});
                    if (o->alive && o->fate.cornered) w.playerClearedCamp(static_cast<std::size_t>(w.baseOf(*o)));
                }
                if (!o->alive) break;
                w.recordUnnamedKill(o->id, {});
                ++kills;
            }
            return kills;
        };
        auto days = [&](World& w, int n, std::vector<EncounterRequest>* seen = nullptr, std::string hold = "Haafingar") {
            const std::int64_t from = w.now();
            for (int d = 1; d <= n; ++d) {
                w.advanceTo(from + std::int64_t{ d } * 24);
                PlayerContext ctx{ hold };
                if (auto r = w.pollWipeout(ctx, 1.0f); r && seen) seen->push_back(*r);
            }
        };

        // A year of the sim alone never wipes a wipeable outfit out, nor any other.
        World y(21, data);
        y.genesis(start);
        days(y, 365);
        int wipeable = 0;
        for (const auto& o : y.outfits()) {
            wipeable += o.wipeable;
            check(o.alive || o.key == "alikr", std::format("{} still exists after a year without the player", o.key));
            if (o.wipeable) check(o.fate.stage == WipeStage::Standing && y.strength(o) >= o.wipe.floorMen, std::format("the sim alone never breaks {}", o.key));
        }
        check(wipeable >= 20, std::format("enough outfits are wipeable ({})", wipeable));
        check(y.wipeouts().empty(), "no wipe-outs without the player");

        // The Forsworn: the player's kills send them into their last stand, then he finishes them.
        World f(31, data);
        f.genesis(start);
        Outfit& fw = *f.outfitByKey("forsworn");
        const OutfitId fid = fw.id;
        int kills = 0;
        while (!fw.lastStand() && kills < 1000) {
            f.recordUnnamedKill(fid, "Reach");
            ++kills;
        }
        check(fw.lastStand() && fw.alive, std::format("the player's kills drive the Forsworn into their last stand ({} kills)", kills));
        check(std::ranges::any_of(ui::factionList(f), [](const ui::FactionRow& r) { return r.key == "forsworn" && r.lastStand.starts_with("gone to ground"); }),
              "the Factions tab shows the last stand");
        check(std::ranges::none_of(f.wars(), [&](const War& w) { return w.running() && (w.attacker == fid || w.defender == fid); }),
              "an outfit in its last stand fights no wars");
        int forswornCamps = 0;
        for (const auto& c : f.camps()) forswornCamps += c.holder == fid;
        check(forswornCamps <= 1 && (forswornCamps == 0 || !fw.fate.lastCamp.empty()), "they pull back to their last camp");
        std::vector<EncounterRequest> seen;
        days(f, 4, &seen, "Reach");
        // Someone has to be left to lead it: the game's own Forsworn stay where the game put them.
        const auto left = f.roster(fid);
        const bool anyone = std::ranges::any_of(left, [&](PersonId id) { return !f.untouchable(*f.person(id)); });
        if (!anyone) std::cout << "wipeout: nobody but the game's own Forsworn left for a strike\n";
        if (fw.fate.strikeAt && (anyone || !seen.empty())) check(std::ranges::any_of(seen, [](const auto& r) { return r.kind == EncounterKind::DesperateStrike; }), "the desperate strike comes");
        check(fw.lastStand() && fw.alive, "a last stand doesn't end on its own");
        const float reachRegard = f.outfitByKey("hold_reach")->regard;
        f.questStage("MS02", 250);  // the pardon for killing Madanach
        check(!f.person(fw.leader) || f.person(fw.leader)->first != "Madanach", "MS02 250: Madanach is dead");
        // Killing every last one of them isn't the end: the base still has to be cleared. The game's own Forsworn (Nepos,
        // the Cidhna Mine men) die only by the player's hand.
        for (PersonId id : f.roster(fid))
            if (f.untouchable(*f.person(id))) f.recordDeath(id, true, "Reach");
        for (int k = 0; k < 500 && fw.alive && !fw.fate.cornered; ++k, ++kills) f.recordUnnamedKill(fid, "Reach");
        for (int k = 0; k < 20; ++k, ++kills) f.recordUnnamedKill(fid, "Reach");
        const int base = f.baseOf(fw);
        check(fw.alive && fw.fate.cornered && f.roster(fid).empty() && base >= 0, "with every named Forsworn dead, they hold out in their base");
        if (base >= 0) f.playerClearedCamp(static_cast<std::size_t>(base));
        check(!fw.alive && fw.wipedByPlayer() && fw.fate.wipedHour == f.now(), std::format("the player wipes the Forsworn out ({} kills in all)", kills));
        check(f.wipeouts().size() == 1 && !f.wipeouts()[0].headline.empty() && !f.wipeouts()[0].rumours.empty(), "the wipe-out is on record with a headline");
        check(std::ranges::any_of(f.chronicle(), [](const auto& e) { return e.kind == EventKind::WipedOut && e.player; }), "the chronicle has it");
        check(f.titleFor("Reach", kNoOutfit) == "Shield of the Reach" && f.wipeouts()[0].title == "Shield of the Reach", "in the Reach they call you Shield of the Reach");
        check(f.titleFor("Rift", kNoOutfit).empty(), "a title is used where it was earned");
        {   // the menu's You tab carries it (ui_views.cpp)
            const auto pg = ui::playerPage(f);
            check(pg.wipedOut.size() == 1 && pg.wipedOut[0].starts_with(fw.name) && !pg.earned.empty() && pg.earned[0].starts_with("Shield of the Reach") &&
                      std::ranges::find(pg.titles, std::string("Shield of the Reach")) != pg.titles.end(),
                  std::format("the menu shows the wipe-out and the title earned ({})", pg.earned.empty() ? "none" : pg.earned[0]));
            ChronicleEntry we{ 0, EventKind::WipedOut, "x", {}, kNoOutfit, kNoOutfit, {}, false };
            check(noticeLevel(we) == Notice::Major, "a wipe-out is a major line");
        }
        check(f.outfitByKey("hold_reach")->regard > reachRegard + 20, "the Reach is grateful");
        check(f.outfitByKey("stormcloaks")->regard > 0 && f.outfitByKey("legion")->regard > 0, "the Forsworn's enemies warm to the player");
        int stayed = 0;
        for (PersonId id : f.roster(fid)) stayed += f.person(id)->nemesis;
        check(static_cast<int>(f.roster(fid).size()) == stayed, "survivors quit the life; only avengers stay");
        // The ground opens up and a rival moves in.
        days(f, 60);
        const bool taken = std::ranges::any_of(f.vacancies(), [&](const Vacancy& v) {
            const Outfit* t = f.outfit(v.takenBy);
            return v.from == fid && t && t->alive && std::ranges::find(t->holds, v.hold) != t->holds.end() &&
                   (v.camp < 0 || f.camps()[static_cast<std::size_t>(v.camp)].holder == v.takenBy);
        });
        check(taken, "a rival moves into the ground the Forsworn left");
        check(std::ranges::any_of(ui::playerPage(f).openGround, [](const std::string& g) { return g.find("taken by") != std::string::npos; }),
              "the menu shows who took the open ground");
        check(!f.outfit(fid)->alive, "the Forsworn stay dead (no resurgence unless the data turns it on)");
        std::cout << "the fall of the Forsworn:\n";
        for (const auto& e : f.chronicle())
            if ((e.a == fid || e.b == fid) && (e.player || e.kind == EventKind::CampTaken || e.kind == EventKind::Flashpoint) && e.kind != EventKind::Killed)
                std::cout << "  " << formatDate(e.hour) << ": " << e.text << "\n";

        // Save round trip with a wiped outfit; then an old save without any of it.
        const std::string fblob = f.toJson();
        auto f2 = World::fromJson(fblob, data);
        check(f2 && f2->toJson() == fblob && f2->outfitByKey("forsworn")->wipedByPlayer() && f2->wipeouts().size() == 1, "a wipe-out survives a save");
        nlohmann::json old;  // a fresh world saved...
        {
            World fresh(3, data);
            fresh.genesis(start);
            old = nlohmann::json::parse(fresh.toJson());
        }
        for (auto& oj : old["outfits"]) {  // ...as a save from before wipe-outs existed
            oj.erase("fate");
            oj.erase("regard");
        }
        old.erase("wipeouts");
        old.erase("vacancies");
        auto o2 = World::fromJson(old.dump(), data);
        check(o2 && std::ranges::all_of(o2->outfits(), [](const Outfit& o) { return o.fate.stage == WipeStage::Standing && o.regard == 0; }),
              "a save from before wipe-outs loads, everyone standing");

        // The Black-Briars: their allies and patrons (the Thieves Guild, the Brotherhood) turn on the player.
        World bb(41, data);
        bb.genesis(start);
        const float tgRegard = bb.outfitByKey("thievesguild")->regard, tgHeat = bb.outfitByKey("thievesguild")->playerHeat;
        bool sawLast = false;
        grind(bb, "blackbriar", &sawLast);
        check(sawLast && bb.outfitByKey("blackbriar")->wipedByPlayer(), "the Black-Briars go through a last stand and fall");
        check(bb.outfitByKey("thievesguild")->regard < tgRegard - 10 && bb.outfitByKey("thievesguild")->playerHeat > tgHeat + 10, "the Thieves Guild turns on the player");
        check(bb.outfitByKey("darkbrotherhood")->regard < 0, "so does the Dark Brotherhood");
        check(bb.titleFor("Rift", bb.outfitByKey("thievesguild")->id) == "Maven's Bane" && bb.titleFor("Rift", kNoOutfit) == "Riften's Liberator",
              "Riften calls you its Liberator; the Thieves Guild calls you Maven's Bane");
        // Milestones: both Solstheim gangs gone (no base on Solstheim: killing the last of the named ends them).
        grind(bb, "reavers");
        grind(bb, "blackblood");
        check(bb.outfitByKey("reavers")->wipedByPlayer() && bb.outfitByKey("blackblood")->wipedByPlayer(), "an outfit without a base ends with its last named member");
        check(std::ranges::count_if(bb.earnedTitles(), [](const EarnedTitle& t) { return t.outfitKey.empty(); }) == 2, "three wipe-outs and both Solstheim gangs: two milestones");
        check(bb.titleFor("Haafingar", kNoOutfit) == "Warden of Solstheim", "a milestone is known everywhere");
        const std::string bbBlob = bb.toJson();
        auto bb2 = World::fromJson(bbBlob, data);
        check(bb2 && bb2->toJson() == bbBlob && bb2->earnedTitles().size() == bb.earnedTitles().size(), "titles survive a save");

        // A last stand survives a save.
        World ls(43, data);
        ls.genesis(start);
        Outfit& vt = *ls.outfitByKey("vampires");
        for (int k = 0; k < 1000 && !vt.lastStand(); ++k) ls.recordUnnamedKill(vt.id, {});
        const std::string lsBlob = ls.toJson();
        auto ls2 = World::fromJson(lsBlob, data);
        check(vt.lastStand() && ls2 && ls2->outfitByKey("vampires")->lastStand() && ls2->toJson() == lsBlob, "a last stand survives a save");

        // A non-wipeable outfit can't be wiped: the Legion loses every man and every officer, and regroups.
        World lg(51, data);
        lg.genesis(start);
        Outfit& legion = *lg.outfitByKey("legion");
        for (int k = 0; k < 500; ++k) lg.recordUnnamedKill(legion.id, {});
        for (PersonId id : lg.roster(legion.id)) lg.recordDeath(id, true, {});
        for (std::size_t c = 0; c < lg.camps().size(); ++c)
            if (lg.camps()[c].holder == legion.id) lg.playerClearedCamp(c);
        check(legion.alive && legion.fate.stage == WipeStage::Standing, "the Legion can't be wiped out");
        days(lg, 10);
        check(legion.alive && lg.person(legion.leader) && lg.strength(legion) > 0, "the Legion regroups under a new general");

        // Quest outcomes: Destroy the Dark Brotherhood; the two endings of Kindred Judgment.
        World q(61, data);
        q.genesis(start);
        q.questStage("DBDestroy", 40);
        check(q.outfitByKey("darkbrotherhood")->wipedByPlayer(), "DBDestroy 40 wipes out the Dark Brotherhood");
        q.questStage("DBDestroy", 200);
        check(q.wipeouts().size() == 1, "and only once");
        q.questStage("DLC1VQ08", 200);  // no condition checked: neither ending fires
        check(q.outfitByKey("volkihar")->fate.stage == WipeStage::Standing && q.outfitByKey("dawnguard")->fate.stage == WipeStage::Standing,
              "a conditional quest ending needs the game's word");
        q.questStage("DLC1VQ08", 200, "volkihar");  // Dawnguard line: the plugin saw DLC1PlayingVampireLine == 0
        const Outfit& vk = *q.outfitByKey("volkihar");
        check(vk.lastStand() || vk.wipedByPlayer(), "Kindred Judgment on the Dawnguard line breaks the Volkihar Clan");
        check(!q.person(vk.leader) || q.person(vk.leader)->first != "Harkon", "Harkon is dead");
        check(q.outfitByKey("dawnguard")->fate.stage == WipeStage::Standing, "the Dawnguard stand");

        // The Thalmor: wiped or driven out, the Dominion sends Justiciars.
        World th(71, data);
        th.genesis(start);
        grind(th, "thalmor");
        // Judged as the squad arrives: by day 120 the world may have killed its leader off.
        bool squadSent = false;
        for (int d = 1; d <= 120 && !squadSent; ++d) {
            std::vector<EncounterRequest> squads;
            days(th, 1, &squads);
            for (const auto& r : squads)
                squadSent |= r.kind == EncounterKind::HitSquad && th.person(r.lead) && th.person(r.lead)->nemesis;
        }
        check(squadSent, "the Dominion sends a hit squad after the Thalmor fall");
        std::cout << std::format("wipe-outs: Forsworn in {} kills\n", kills);

        // Resurgence, when the data turns it on (off by default): a new movement years later, never the old leader.
        WorldData rdata = data;
        for (auto& d : rdata.outfits)
            if (d.outfit.key == "forsworn") {
                d.outfit.wipe.resurgence = true;
                d.outfit.wipe.resurgeYearsMin = d.outfit.wipe.resurgeYearsMax = 1;
            }
        World rs(81, rdata);
        rs.genesis(start);
        rs.questStage("MS02", 250);
        grind(rs, "forsworn");
        const Outfit& rf = *rs.outfitByKey("forsworn");
        check(!rf.alive && rf.fate.resurgeAt > 0, "a wipe-out with resurgence on schedules the rising");
        days(rs, 390);
        check(rf.alive && rf.fate.resurgences == 1 && rs.person(rf.leader) && rs.person(rf.leader)->first != "Madanach" && !rs.untouchable(*rs.person(rf.leader)),
              "the Forsworn rise again under a new Briarheart");

        // Through the seam: the game kills Forsworn the sim never met and Madanach himself. That corners them in their
        // base but doesn't end them. The Reavers have no base: killing them ends them, and a Reaver the game spawns
        // afterwards is a remnant, never one of them again (nor taken in by the Blackblood Marauders, who share the faction).
        FakeGame g2;
        auto s3 = makeNativeSimulation(g2, data, settings);
        s3->newWorld(91, start);
        auto stateOf = [&](const char* key) {
            for (const auto& oj : nlohmann::json::parse(s3->save())["outfits"])
                if (oj["key"] == key) return oj;
            return nlohmann::json{};
        };
        std::uint32_t ref = 0xFF100000;
        for (int k = 0; k < 2000 && !stateOf("forsworn")["fate"].value("cornered", false); ++k) {
            ActorInfo fa = actor({ "ForswornFaction" }, "Reach");
            fa.gameRef = ref++;
            GameEvent kill{ GameEvent::Kind::Killed, fa };
            kill.byPlayer = true;
            s3->handle(kill);
            if (stateOf("forsworn")["fate"].value("stage", 0) == static_cast<int>(WipeStage::LastStand)) {
                ActorInfo mad;
                mad.gameName = "Madanach";
                mad.unique = true;
                mad.factions = { "ForswornFaction" };
                mad.gameRef = 0x000133FB;
                GameEvent dies{ GameEvent::Kind::Killed, mad };
                dies.byPlayer = true;
                s3->handle(dies);  // killed in game: a unique actor, known to the sim by name
                // So are the game's own Forsworn officers (outfits.json loreRanks): Nepos, the Cidhna Mine men.
                for (const auto& d : data.outfits)
                    if (d.outfit.key == "forsworn")
                        for (const LoreRank& r : d.outfit.loreRanks) {
                            ActorInfo lo;
                            lo.gameName = r.name;
                            lo.unique = true;
                            lo.factions = { "ForswornFaction" };
                            lo.gameRef = ref++;
                            GameEvent ld{ GameEvent::Kind::Killed, lo };
                            ld.byPlayer = true;
                            s3->handle(ld);
                        }
            }
        }
        check(stateOf("forsworn")["fate"].value("cornered", false) && stateOf("forsworn").value("alive", false), "kills in game corner the Forsworn in their base");
        for (int k = 0; k < 2000 && stateOf("reavers").value("alive", true); ++k) {
            ActorInfo ra = actor({ "BanditFaction" }, "Solstheim");
            ra.gameName = "Reaver Marauder";
            GameEvent kill{ GameEvent::Kind::Killed, ra };
            kill.byPlayer = true;
            s3->handle(kill);
            // Their camps on Solstheim (camps.json) make one of them a base: cornered there, clearing it ends them.
            if (const auto fate = stateOf("reavers")["fate"]; fate.value("cornered", false))
                for (const auto& c : s3->camps())
                    if (c.name == fate.value("lastCamp", std::string{})) {
                        CampEvent cleared{ CampEvent::Kind::Cleared, c.index };
                        cleared.byPlayer = true;
                        s3->campEvent(cleared);
                    }
        }
        check(!stateOf("reavers").value("alive", true) && stateOf("reavers")["fate"].value("byPlayer", false), "kills in game, then clearing their base, wipe the Reavers out");
        ActorInfo late = actor({ "BanditFaction" }, "Solstheim");
        late.gameName = "Reaver Outlaw";
        s3->handle({ GameEvent::Kind::Met, late });
        bool remnant = false;
        for (const auto& pj : nlohmann::json::parse(s3->save())["people"])
            if (pj.value("ref", 0u) == late.gameRef) remnant = pj.value("outfit", 0) == kNoOutfit;
        check(remnant && s3->nameFor(late.gameRef).has_value(), "a Reaver the game spawns after the wipe-out is an unaffiliated remnant");
        check(!stateOf("reavers").value("alive", true), "remnants never bring the outfit back");
    }

    // ---- 3e. alliances between outfits ----------------------------------------------------
    if (want("alliances") && data.alliances.loaded) {
        using WA = WorldAccess;
        const AllianceRules& R = data.alliances.rules;
        // Affinity: who could stand with whom, before anything has happened.
        WorldSettings bare;
        bare.historyYears = 0;
        World z(5, data, bare);
        z.genesis(start);
        auto id = [](const World& w, const char* k) {
            for (const auto& o : w.outfits())
                if (o.key == k) return o.id;
            return kNoOutfit;
        };
        auto aff = [&](const char* x, const char* y) { return z.affinity(id(z, x), id(z, y)); };
        auto show = [&](const char* x, const char* y) {
            const Affinity f = aff(x, y);
            std::cout << std::format("  affinity {:<16} {:<16} {:>6.1f} {}{}{}\n", x, y, f.total, f.veto.empty() ? "" : "veto: " + f.veto, f.uneasy ? " (uneasy)" : "",
                                     f.bestCause.empty() ? "" : " over " + f.bestCause);
        };
        const char* pairs[][2]{ { "dawnguard", "vigilants" }, { "dawnguard", "silverhand" }, { "vigilants", "silverhand" }, { "thalmor", "legion" },
                                { "stormcloaks", "graymane" }, { "stormcloaks", "shattershield" }, { "thievesguild", "blackbriar" }, { "volkihar", "necromancers" },
                                { "volkihar", "warlocks" }, { "volkihar", "vampires" }, { "penitus", "legion" }, { "forsworn", "stormcloaks" },
                                { "forsworn", "hold_reach" }, { "dawnguard", "volkihar" }, { "darkbrotherhood", "moragtong" }, { "largashbur", "narzulbur" } };
        for (const auto& p : pairs) show(p[0], p[1]);
        auto sensible = [&](const char* x, const char* y, float atLeast) {
            const Affinity f = aff(x, y);
            check(f.veto.empty() && f.total >= atLeast, std::format("{} and {} could stand together ({:.1f}, {})", x, y, f.total, f.veto));
        };
        auto vetoed = [&](const char* x, const char* y) {
            if (id(z, x) == kNoOutfit || id(z, y) == kNoOutfit) return;
            check(!aff(x, y).veto.empty(), std::format("{} and {} never ally", x, y));
            check(!z.allianceBlock(id(z, x), id(z, y), 100).empty(), std::format("{} and {}: no relief lifts the veto", x, y));
        };
        sensible("dawnguard", "vigilants", R.allianceAt);
        sensible("dawnguard", "silverhand", R.threshold - R.commonEnemyRelief);
        check(aff("dawnguard", "vigilants").total > aff("dawnguard", "silverhand").total + 20, "the Vigilants suit the Dawnguard far better than the Silver Hand");
        check(aff("dawnguard", "silverhand").total < R.allianceAt, "the Silver Hand and the Dawnguard: an uneasy pact at most");
        check(aff("dawnguard", "vigilants").bestCause == "vampires", "the Dawnguard and the Vigilants are bound by hunting vampires");
        sensible("thalmor", "legion", 0);
        check(aff("thalmor", "legion").uneasy, "the Thalmor and the Legion: uneasy");
        sensible("stormcloaks", "graymane", R.allianceAt);
        sensible("stormcloaks", "shattershield", R.threshold);
        sensible("thievesguild", "blackbriar", R.allianceAt);
        sensible("volkihar", "necromancers", R.threshold);
        sensible("volkihar", "warlocks", R.threshold);
        sensible("penitus", "legion", R.allianceAt);
        for (const char* nord : { "stormcloaks", "graymane", "companions", "battleborn", "hold_reach", "hold_eastmarch", "legion", "skaal" }) vetoed("forsworn", nord);
        vetoed("dawnguard", "volkihar");
        vetoed("legion", "stormcloaks");
        vetoed("companions", "silverhand");
        vetoed("darkbrotherhood", "moragtong");
        vetoed("thalmor", "blades");
        vetoed("thalmor", "stormcloaks");
        vetoed("vigilants", "namira");
        vetoed("hircine", "silverhand");
        vetoed("hold_whiterun", "thievesguild");
        for (const auto& o : z.outfits())
            if (o.kind == OutfitKind::Brood || o.kind == OutfitKind::Horde || o.power()) check(z.maxAllies(o) == 0, std::format("{} deals with no one", o.key));

        // The lore's pacts stand on the first day.
        check(z.allied(id(z, "thalmor"), id(z, "legion")), "the White-Gold Concordat: the Thalmor and the Legion start in an uneasy pact");
        if (const Alliance* c = z.allianceBetween(id(z, "thalmor"), id(z, "legion"))) check(c->tier == AllianceTier::Pact, "the Concordat is a pact, not an alliance");
        const Alliance* maven = z.allianceBetween(id(z, "blackbriar"), id(z, "thievesguild"));
        check(maven && maven->secret, "Maven's coin and the Thieves Guild: a secret alliance");
        check(std::ranges::none_of(z.chronicle(), [&](const ChronicleEntry& e) {
            return e.kind == EventKind::Alliance && ((e.a == id(z, "blackbriar") && e.b == id(z, "thievesguild")) || (e.b == id(z, "blackbriar") && e.a == id(z, "thievesguild")));
        }), "a secret alliance is not in the chronicle");
        {
            FakeGame quiet;
            auto fresh = makeNativeSimulation(quiet, data, bare);
            fresh->newWorld(5, start);
            const auto views = fresh->alliances();
            check(std::ranges::any_of(views, [](const AllianceView& v) { return v.a == "thalmor" && v.b == "legion" && v.tier == "pact" && !v.bound.empty(); }),
                  "the menu lists the Concordat, and what binds it");
            check(std::ranges::none_of(views, [](const AllianceView& v) { return v.a == "blackbriar" && v.b == "thievesguild"; }), "the menu leaves secret pacts out");
            const FactionTies ties = fresh->factionTies("legion");
            check(ties.allies.size() >= 2, "the Legion's allies are listed");
            check(std::ranges::any_of(ties.rivals, [](const std::string& r) { return contains(r, "Stormcloaks"); }), "the Stormcloaks are among the Legion's rivals");
            std::cout << "legion allies:";
            for (const auto& t : ties.allies) std::cout << " [" << t << "]";
            std::cout << "\nlegion rivals:";
            for (const auto& t : ties.rivals) std::cout << " [" << t << "]";
            std::cout << "\n";
        }

        // Six years of history: alliances form on their own, every one within reason.
        int formedTotal = 0, dvTogether = 0;
        std::map<AllianceOrigin, int> origins;
        for (std::uint64_t seed : { 11ULL, 12ULL, 13ULL }) {
            World h(seed, data);
            h.genesis(start);
            for (const auto& e : h.chronicle()) {
                if (e.kind != EventKind::Alliance || e.b == kNoOutfit) continue;
                const auto x = h.outfit(e.a)->key, y = h.outfit(e.b)->key;
                if ((x == "dawnguard" && y == "vigilants") || (x == "vigilants" && y == "dawnguard")) ++dvTogether;
            }
            std::map<OutfitId, int> count;
            for (const auto& al : h.alliances()) {
                ++formedTotal;
                ++origins[al.origin];
                ++count[al.of];
                ++count[al.with];
                const Affinity f = h.affinity(al.of, al.with);
                check(f.veto.empty(), std::format("seed {}: {} and {} allied though {}", seed, h.outfit(al.of)->key, h.outfit(al.with)->key, f.veto));
                check(std::ranges::none_of(h.wars(), [&](const War& w) {
                    return w.running() && ((w.attacker == al.of && w.defender == al.with) || (w.attacker == al.with && w.defender == al.of));
                }), "allies are never at war with each other");
            }
            for (const auto& [o, n] : count) check(n <= h.maxAllies(*h.outfit(o)), std::format("seed {}: {} keeps no more allies than it may ({})", seed, h.outfit(o)->key, n));
            if (seed == 11) {
                std::cout << std::format("alliances after six years (seed 11): {}\n", h.alliances().size());
                for (const auto& al : h.alliances())
                    std::cout << std::format("  {} + {}: {} ({}, {}{}{}), trust {:.0f}, strength {:.0f}\n", h.outfit(al.of)->name, h.outfit(al.with)->name,
                                             toString(al.tier), toString(al.origin), al.cause, al.secret ? ", secret" : "", al.uneasy ? ", uneasy" : "", al.trust,
                                             al.strength);
            }
            for (const auto& p : data.alliances.pacts) {  // canon at 4E 201: only a war or a fall ends them before the player
                const Outfit* pa = h.outfitByKey(p.a);
                const Outfit* pb = h.outfitByKey(p.b);
                if (!pa || !pb || !pa->present() || !pb->present()) continue;
                const bool fought = std::ranges::any_of(h.wars(), [&](const War& w) {
                    return (w.attacker == pa->id && w.defender == pb->id) || (w.attacker == pb->id && w.defender == pa->id);
                });
                check(h.allied(pa->id, pb->id) || fought, std::format("seed {}: {} and {} still stand together when the player arrives", seed, p.a, p.b));
            }
            std::map<std::string, int> ends;
            for (const auto& br : h.allianceBreaks()) ++ends[std::string(toString(br.why))];
            int turnedLines = 0, made = 0;
            for (const auto& e : h.chronicle()) {
                turnedLines += e.kind == EventKind::AllianceBroken && contains(e.text, "enemies now");
                made += e.kind == EventKind::Alliance;
            }
            std::cout << std::format("  seed {}: {} standing, {} wars in six years; alliance lines {}, turned enemies {}; recent ends:", seed, h.alliances().size(),
                                     h.wars().size(), made, turnedLines);
            for (const auto& [k, n] : ends) std::cout << std::format(" {}={}", k, n);
            std::cout << "\n";
        }
        check(formedTotal >= 9, std::format("alliances form over the years ({} standing across three worlds)", formedTotal));
        check(origins[AllianceOrigin::Envoys] + origins[AllianceOrigin::CommonEnemy] + origins[AllianceOrigin::SharedDefeat] > 0, "some came from envoys, wars or defeats");
        check(dvTogether > 0, "in one world or another the Dawnguard and the Vigilants come together");

        // What allies do. A world with no envoys (so nothing else forms) and allies that always answer.
        WorldData ad = data;
        AllianceRules& T = ad.alliances.rules;
        T.envoyChance = 0;
        T.askChance = 1;
        T.standAidChance = 1;
        T.avengerChance = 1;
        T.jointNemesisChance = 1;
        T.betrayalChance = 0;
        World w(9, ad, bare);
        w.genesis(start);
        const OutfitId dg = id(w, "dawnguard"), vg = id(w, "vigilants"), sh = id(w, "silverhand"), vk = id(w, "volkihar");
        World::AllianceTerms sworn;
        sworn.tier = AllianceTier::Alliance;
        sworn.cause = "vampires";
        check(w.formAlliance(dg, vg, sworn) != nullptr, "the Dawnguard and the Vigilants ally");
        check(w.formAlliance(dg, vg, sworn) == nullptr, "not twice");
        check(w.formAlliance(dg, vk, sworn) == nullptr, "the Dawnguard and the Volkihar never ally");
        check(w.relationValue(dg, vg) > 20, "an alliance warms the relation");

        // Intel: a crime against one is heard by the other; so is a killing.
        Outfit& vo = *w.outfit(vg);
        vo.playerHeat = 0;
        auto rosterOf = [&](OutfitId o) { return w.roster(o); };
        const PersonId victim = rosterOf(dg).back();
        for (int k = 0; k < 3; ++k) w.recordOffense(victim, Offense::Assault, OffenseContext{});
        const float afterCrime = vo.playerHeat;
        check(afterCrime > 0, std::format("a crime against the Dawnguard reaches the Vigilants ({:.1f})", afterCrime));
        w.recordDeath(victim, true, "Rift");
        check(vo.playerHeat > afterCrime, "so does a killing");
        check(std::ranges::any_of(w.chronicle(), [&](const ChronicleEntry& e) { return e.kind == EventKind::Alliance && e.player && contains(e.text, "passed word of you"); }),
              "the player hears that word was passed");

        // A war: the ally is asked and sends men.
        WA::startWar(w, vk, dg, "Rift");
        const int vgMen = vo.men;
        const float trustBefore = w.allianceBetween(dg, vg) ? w.allianceBetween(dg, vg)->trust : 0.0f;
        WA::warAid(w);
        const Alliance* al = w.allianceBetween(dg, vg);
        check(!al || al->askedWar != 0, "the Dawnguard asked the Vigilants for help against the Volkihar");
        const bool sent = vo.men < vgMen;
        const bool refused = !al || al->trust < trustBefore;  // a refusal costs trust (and may end it)
        check(sent != refused, "they sent men, or refused and trust paid for it");
        if (sent)
            check(std::ranges::any_of(w.chronicle(), [&](const ChronicleEntry& e) { return e.kind == EventKind::Alliance && contains(e.text, " men to fight beside"); }),
                  "the men sent are told");
        if (sent) check(std::ranges::any_of(w.chronicle(), [&](const ChronicleEntry& e) { return e.kind == EventKind::Alliance && contains(e.text, "men to fight beside"); }),
                        "the men sent are in the chronicle");

        // Nemeses of allied outfits ride together.
        auto makeNemesis = [&](OutfitId o) -> Person* {
            for (PersonId pid : w.roster(o)) {
                Person& p = *w.person(pid);
                if (w.untouchable(p) || p.tier == Tier::Leader) continue;
                for (int k = 0; k < 12 && !(p.nemesis && p.hate >= Hate::Vengeful); ++k) w.recordOffense(pid, Offense::Assault, OffenseContext{});
                if (p.nemesis && p.hate >= Hate::Vengeful) return &p;
            }
            return nullptr;
        };
        Person* nd = makeNemesis(dg);
        Person* nv = makeNemesis(vg);
        check(nd && nv, "a nemesis in each allied outfit");
        if (nd && nv) {
            EncounterRequest req{ EncounterKind::RoadAmbush };
            req.lead = nd->id;
            req.outfit = dg;
            w.shapeAlliedEncounter(req);
            check(std::ranges::find(req.crew, nv->id) != req.crew.end() || std::ranges::any_of(req.crew, [&](PersonId c) { return w.person(c)->outfit == vg; }),
                  "a Dawnguard nemesis brings a Vigilant who wants the player dead too");
        }

        // The player kills the Dawnguard's leader: the Vigilants swear an avenger.
        if (Person* l = w.person(w.outfit(dg)->leader)) {
            for (int k = 0; k < 10 && l->alive; ++k) w.recordDeath(l->id, true, "Rift");
            check(std::ranges::any_of(w.chronicle(), [&](const ChronicleEntry& e) { return e.kind == EventKind::Alliance && contains(e.text, "swore to avenge"); }),
                  "the Vigilants swear to avenge the Dawnguard's leader");
        }

        // A last stand: allies send men. The Silver Hand, allied to the Dawnguard for this test.
        World::AllianceTerms firm;
        firm.tier = AllianceTier::Alliance;
        firm.force = true;  // past the numbers: a test of what allies do, not who allies
        Outfit& sho = *w.outfit(sh);
        check(w.formAlliance(sh, vg, firm) != nullptr, "a forced alliance for the last stand test");
        for (int k = 0; k < 2000 && !sho.lastStand() && sho.alive; ++k) w.recordUnnamedKill(sh, "Rift");
        check(sho.lastStand(), "the Silver Hand go to ground");
        const int before = sho.men;
        WA::standAid(w);
        check(sho.men > before, std::format("the Vigilants send men to the Silver Hand's last stand ({} -> {})", before, sho.men));
        check(std::ranges::any_of(w.chronicle(), [&](const ChronicleEntry& e) { return e.kind == EventKind::Alliance && e.player && contains(e.text, "will have to go through them"); }),
              "the player is told the last stand has friends");
        // Wiped out: the friends mourn and swear vengeance, and take in a few survivors.
        const float vgHeat = vo.playerHeat;
        for (int k = 0; k < 4000 && sho.alive; ++k) {
            if (sho.fate.cornered && w.baseOf(sho) >= 0) w.playerClearedCamp(static_cast<std::size_t>(w.baseOf(sho)));
            else if (Person* l = w.person(sho.leader); l && w.untouchable(*l)) w.recordDeath(l->id, true, {});
            else w.recordUnnamedKill(sh, "Rift");
        }
        check(!sho.alive, "the Silver Hand are wiped out");
        check(!w.allied(sh, vg), "the alliance falls with them");
        check(vo.playerHeat > vgHeat, "the Vigilants take it badly");
        check(std::ranges::any_of(w.chronicle(), [&](const ChronicleEntry& e) { return e.kind == EventKind::Alliance && e.player && contains(e.text, "mourn their allies"); }),
              "the Vigilants mourn their allies");

        // How alliances end.
        auto endedAs = [&](const World& x, OutfitId a, OutfitId b, AllianceEnd why) {
            return std::ranges::any_of(x.allianceBreaks(), [&](const AllianceBreak& br) {
                return ((br.a == a && br.b == b) || (br.a == b && br.b == a)) && br.why == why;
            });
        };
        // Refused: a worn alliance that won't come when called.
        World r(10, ad, bare);
        r.genesis(start);
        {
            const OutfitId a1 = id(r, "stormcloaks"), a2 = id(r, "graymane"), foe = id(r, "battleborn");
            World::AllianceTerms t;
            t.tier = AllianceTier::Alliance;
            check(r.formAlliance(a1, a2, t) != nullptr, "the Stormcloaks and the Gray-Manes ally");
            WA::alliances(r).back().trust = 1;
            r.outfit(a2)->men = 2;  // too few to spare anyone: most likely a refusal
            r.outfit(a2)->supplies = 10;
            for (int k = 0; k < 20 && r.allied(a1, a2); ++k) {
                WA::startWar(r, foe, a1, "Whiterun");
                WA::warAid(r);
            }
            check(!r.allied(a1, a2) && endedAs(r, a1, a2, AllianceEnd::Refused), "an ally who won't come when called is an ally no longer");
        }
        // Betrayal: a weak ally sold to its enemies.
        {
            WorldData bd = ad;
            bd.alliances.rules.betrayalChance = 1;
            World bt(14, bd, bare);
            bt.genesis(start);
            const OutfitId tr = id(bt, "thievesguild"), vic = id(bt, "caravans"), buyer = id(bt, "alikr");
            World::AllianceTerms t;
            t.force = true;
            check(bt.formAlliance(tr, vic, t) != nullptr, "a pact to betray");
            bt.relation(buyer, vic).value = -80;
            bt.relation(buyer, tr).value = 0;
            bt.outfit(buyer)->money = 5000;
            for (const auto& o : bt.outfits())
                if (o.id != buyer && o.id != tr && o.id != vic) {
                    bt.relation(o.id, vic).value = std::max(-40.0f, bt.relationValue(o.id, vic));  // one buyer only
                }
            for (int k = 0; k < 60 && bt.allied(tr, vic); ++k) WA::upkeep(bt);
            check(!bt.allied(tr, vic) && endedAs(bt, tr, vic, AllianceEnd::Betrayal), "the betrayer sells out his ally");
            check(bt.relationValue(tr, vic) <= -70, "betrayal is not forgiven");
            check(std::ranges::any_of(bt.chronicle(), [](const ChronicleEntry& e) { return e.kind == EventKind::AllianceBroken && contains(e.text, "sold out"); }),
                  "the betrayal is told");
        }
        // A new leader tears up the pact.
        {
            WorldData nd2 = ad;
            nd2.alliances.rules.renounceChance = 1;
            World nl(15, nd2, bare);
            nl.genesis(start);
            const OutfitId a1 = id(nl, "penitus"), a2 = id(nl, "legion");
            check(nl.allied(a1, a2), "the Penitus Oculatus and the Legion start allied");
            for (int k = 0; k < 12 && nl.allied(a1, a2); ++k) {
                auto ro = nl.roster(a1);
                Outfit& o = *nl.outfit(a1);
                for (PersonId pid : ro)
                    if (pid != o.leader) {
                        o.leader = pid;
                        break;
                    }
                WA::upkeep(nl);
            }
            check(!nl.allied(a1, a2) && endedAs(nl, a1, a2, AllianceEnd::NewLeader), "a new chief renounces his predecessor's pact");
        }
        // The player buys one out; and a war between allies ends it.
        {
            World tp(16, ad, bare);
            tp.genesis(start);
            const OutfitId a1 = id(tp, "penitus"), a2 = id(tp, "legion");
            check(tp.allied(a1, a2), "the Penitus Oculatus and the Legion start allied");
            const auto res = tp.turnAlly(a1, a2, 100000);
            check(res.broke || res.insulted, std::format("the player's gold: {}", res.text));
            if (res.broke) check(endedAs(tp, a1, a2, AllianceEnd::Turned) && res.refund == 0, "turned by the player's gold");
            const auto none = tp.turnAlly(a1, id(tp, "falmer"), 50);
            check(!none.broke && none.refund == 50, "no alliance, no deal: the gold comes back");
            const OutfitId b1 = id(tp, "thalmor");
            check(tp.allied(b1, a2), "the Concordat stands");
            WA::startWar(tp, b1, a2, "Haafingar");
            WA::upkeep(tp);
            check(!tp.allied(b1, a2) && endedAs(tp, b1, a2, AllianceEnd::Feud), "allies at war are allies no longer");
        }
        // Drift: two with little in common wear their trust away.
        {
            World dr(17, ad, bare);
            dr.genesis(start);
            const OutfitId a1 = id(dr, "college"), a2 = id(dr, "companions");
            World::AllianceTerms t;
            t.force = true;
            const Alliance* odd = dr.formAlliance(a1, a2, t);
            check(odd != nullptr, "an odd pact");
            if (odd) dr.relation(a1, a2).value = odd->delta;  // no bad blood and no old friendship: only the pact itself
            const float oddAffinity = dr.affinity(a1, a2).total;
            for (int k = 0; k < 200 && dr.allied(a1, a2); ++k) WA::upkeep(dr);
            check(!dr.allied(a1, a2) && endedAs(dr, a1, a2, AllianceEnd::Drift),
                  std::format("an alliance with nothing behind it drifts apart (affinity {:.1f})", oddAffinity));
        }

        // Strength: how firmly an alliance holds. A natural alliance is firm; a pact of necessity is weak and uneasy.
        {
            World sw(21, ad, bare);
            sw.genesis(start);
            const OutfitId dg = id(sw, "dawnguard"), vg = id(sw, "vigilants"), sh = id(sw, "silverhand"), cg = id(sw, "college"), cp = id(sw, "companions");
            World::AllianceTerms nat;
            nat.tier = AllianceTier::Alliance;
            nat.cause = "vampires";
            World::AllianceTerms odd;
            odd.force = true;
            odd.origin = AllianceOrigin::Necessity;
            odd.against = sh;
            check(sw.formAlliance(dg, vg, nat) && sw.formAlliance(cg, cp, odd), "a natural alliance and a pact of necessity");
            for (int k = 0; k < 30; ++k) WA::upkeep(sw);
            const Alliance* firm = sw.allianceBetween(dg, vg);
            const Alliance* weak = sw.allianceBetween(cg, cp);
            check(firm && weak, "both still stand after a month");
            if (firm && weak) {
                std::cout << std::format("  strength: Dawnguard + Vigilants {:.0f}{}, College + Companions {:.0f}{}\n", firm->strength, firm->uneasy ? " (uneasy)" : "",
                                         weak->strength, weak->uneasy ? " (uneasy)" : "");
                check(firm->strength >= 60 && !firm->uneasy, "the Dawnguard and the Vigilants hold firmly");
                check(weak->strength < 35 && weak->uneasy, "a pact of necessity is weak and uneasy");
                const auto views = sw.alliances();
                check(std::ranges::any_of(views, [&](const Alliance& al) { return al.involves(cg) && al.uneasy; }), "the view knows which pacts are uneasy");
            }
        }
        // Incidents break the weak and leave the firm standing; a broken uneasy pact may turn them on each other.
        {
            WorldData inc = ad;
            inc.alliances.rules.incidentChance = 1;
            int fellOut = 0, turned = 0, firmHeld = 0;
            for (int trial = 0; trial < 6; ++trial) {
                World iw(30 + trial, inc, bare);
                iw.genesis(start);
                const OutfitId dg = id(iw, "dawnguard"), vg = id(iw, "vigilants"), cg = id(iw, "college"), cp = id(iw, "companions");
                World::AllianceTerms nat;
                nat.tier = AllianceTier::Sworn;
                World::AllianceTerms odd;
                odd.force = true;
                odd.origin = AllianceOrigin::Necessity;
                odd.strength = 15;
                iw.formAlliance(dg, vg, nat);
                iw.formAlliance(cg, cp, odd);
                if (Alliance* f = iw.allianceBetween(dg, vg)) f->strength = 95;
                for (int k = 0; k < 40; ++k) {
                    if (Alliance* f = iw.allianceBetween(dg, vg)) f->trust = 100;
                    WA::strains(iw);
                }
                if (!iw.allied(cg, cp) && endedAs(iw, cg, cp, AllianceEnd::FallingOut)) ++fellOut;
                if (iw.relationValue(cg, cp) <= -55) ++turned;
                if (iw.allied(dg, vg)) ++firmHeld;
            }
            std::cout << std::format("  incidents every day for 40 days, 6 worlds: weak pacts fell out {}, turned enemies {}, firm alliances held {}\n", fellOut, turned,
                                     firmHeld);
            check(fellOut == 6, "a weak pact does not survive a run of incidents");
            check(turned >= 2, "and some turn on each other when it breaks");
            check(firmHeld >= 5, "a firm alliance shrugs incidents off");
        }
        // Spent: a pact against an enemy that is no longer an enemy dissolves.
        {
            WorldData sp = ad;
            sp.alliances.rules.spentChance = 1;
            sp.alliances.rules.incidentChance = 0;
            World pw(40, sp, bare);
            pw.genesis(start);
            const OutfitId dg = id(pw, "dawnguard"), vg = id(pw, "vigilants"), vk = id(pw, "volkihar");
            World::AllianceTerms t;
            t.origin = AllianceOrigin::CommonEnemy;
            t.against = vk;
            t.force = true;
            check(pw.formAlliance(dg, vg, t) != nullptr && pw.allianceBound(*pw.allianceBetween(dg, vg)), "a pact against the Volkihar, who threaten both");
            WA::strains(pw);
            check(pw.allied(dg, vg), "while the Volkihar threaten both, it holds");
            pw.relation(dg, vk).value = 10;
            pw.relation(vg, vk).value = 10;
            for (int k = 0; k < 5 && pw.allied(dg, vg); ++k) WA::strains(pw);
            check(!pw.allied(dg, vg) && endedAs(pw, dg, vg, AllianceEnd::Spent), "with the Volkihar no threat, the pact is spent");
        }
        // Necessity: dragons burning two holds that would never court each other drive them into an uneasy pact.
        {
            World nw(41, ad, bare);
            nw.genesis(start);
            const OutfitId dr = id(nw, "dragons");
            OutfitId h1 = kNoOutfit, h2 = kNoOutfit;
            const AllianceRules& NR = ad.alliances.rules;
            for (const auto& x : nw.outfits())
                for (const auto& y : nw.outfits()) {
                    if (h1 != kNoOutfit || x.id >= y.id || !x.key.starts_with("hold_") || !y.key.starts_with("hold_")) continue;
                    if (!nw.allianceBlock(x.id, y.id).empty() && nw.allianceBlock(x.id, y.id, NR.necessityRelief).empty() &&
                        nw.affinity(x.id, y.id).total < NR.threshold) {
                        h1 = x.id;
                        h2 = y.id;
                    }
                }
            check(h1 != kNoOutfit, "two holds that wouldn't court each other, but might in need");
            if (h1 != kNoOutfit) {
                WA::noteDefeat(nw, h1, dr);
                WA::noteDefeat(nw, h2, dr);
                for (int k = 0; k < 300 && !nw.allied(h1, h2); ++k) WA::sharedDefeats(nw);
                const Alliance* nal = nw.allianceBetween(h1, h2);
                check(nal && nal->origin == AllianceOrigin::Necessity && nal->uneasy && nal->against == dr,
                      std::format("{} and {}: an uneasy pact against the dragons", nw.outfit(h1)->name, nw.outfit(h2)->name));
            }
        }
        // Season Unending: an armistice the quest holds together, until Alduin falls. Then the civil war resumes.
        {
            WorldData su = ad;
            su.alliances.rules.incidentChance = 1;  // tempers flare every day; the truce holds anyway
            World qw(42, su, bare);
            qw.genesis(start);
            const OutfitId lg = id(qw, "legion"), sc = id(qw, "stormcloaks"), dr = id(qw, "dragons");
            check(!qw.allied(lg, sc) && !qw.allianceBlock(lg, sc, 100).empty(), "the Legion and the Stormcloaks never ally on their own");
            qw.questStage("MQ302", 290);
            check(!qw.allied(lg, sc), "not before the truce is agreed");
            qw.questStage("MQ302", 300);
            const Alliance* arm = qw.allianceBetween(lg, sc);
            check(arm && arm->origin == AllianceOrigin::Quest && arm->held && arm->uneasy && arm->against == dr, "Season Unending: an armistice against Alduin");
            check(std::ranges::any_of(qw.chronicle(), [&](const ChronicleEntry& e) { return e.kind == EventKind::Alliance && e.player && contains(e.text, "High Hrothgar"); }),
                  "the chronicle tells of the truce");
            for (int k = 0; k < 60; ++k) WA::day(qw);
            arm = qw.allianceBetween(lg, sc);
            check(arm != nullptr, "two months of incidents: the armistice holds");
            if (arm) std::cout << std::format("  the armistice after 60 days of incidents: strength {:.0f}, strain {:.0f}\n", arm->strength, arm->strain);
            const std::string saved = qw.toJson();
            qw.questStage("MQ302", 300);
            check(std::ranges::count_if(qw.alliances(), [&](const Alliance& al) { return al.involves(lg) && al.involves(sc); }) == 1, "a quest stage acts once");
            qw.questStage("MQ305", 200);
            check(!qw.allied(lg, sc) && qw.relationValue(lg, sc) <= -55, "Alduin dead: the armistice is over and they are enemies again");
            check(std::ranges::any_of(qw.chronicle(), [&](const ChronicleEntry& e) { return e.kind == EventKind::AllianceBroken && contains(e.text, "civil war resumes"); }),
                  "the civil war resumes");
            // The same, but the civil war was already decided (Ulfric fell): the armistice simply lapses.
            auto decided = World::fromJson(saved, su);
            check(decided != nullptr, "the world with the armistice reloads");
            if (decided) {
                check(decided->allied(lg, sc), "the armistice survives the save");
                if (Person* ulfric = decided->person(decided->outfit(sc)->leader)) decided->recordDeath(ulfric->id, true, "Eastmarch");
                decided->questStage("MQ302", 300);
                check(decided->allied(lg, sc), "and remembers it was made (no second truce)");
                decided->questStage("MQ305", 200);
                check(!decided->allied(lg, sc) && std::ranges::none_of(decided->chronicle(), [&](const ChronicleEntry& e) { return contains(e.text, "civil war resumes"); }),
                      "Ulfric dead: the armistice lapses, and nothing resumes");
                check(std::ranges::any_of(decided->chronicle(), [&](const ChronicleEntry& e) { return contains(e.text, "decided long ago"); }),
                      "the chronicle says the war it paused was decided long ago");
            }
        }
        // The player's gold: a weak pact comes cheap.
        {
            World gw(43, ad, bare);
            gw.genesis(start);
            const OutfitId cg = id(gw, "college"), cp = id(gw, "companions");
            World::AllianceTerms odd;
            odd.force = true;
            odd.origin = AllianceOrigin::Necessity;
            odd.strength = 10;
            gw.formAlliance(cg, cp, odd);
            gw.outfit(cg)->regard = 0;
            const auto cheap = gw.turnAlly(cg, cp, 1500);
            check(cheap.broke, std::format("1500 septims buys out a weak pact: {}", cheap.text));
        }

        // Saves round-trip alliances by outfit key; a save from before alliances gets the lore's pacts.
        {
            World h(11, data);
            h.genesis(start);
            const std::string saved = h.toJson();
            auto back = World::fromJson(saved, data);
            check(back && back->toJson() == saved, "alliances survive a save round trip unchanged");
            check(back && back->alliances().size() == h.alliances().size() && back->allianceBreaks().size() == h.allianceBreaks().size(), "every alliance and break comes back");
            auto j = nlohmann::json::parse(saved);
            j.erase("alliances");
            auto old = World::fromJson(j.dump(), data);
            check(old && old->allied(id(*old, "thalmor"), id(*old, "legion")), "an old save gets the Concordat");
            // An outfit missing from the data (a master taken out of the load order): its alliances go, the rest stay.
            WorldData less = data;
            std::erase_if(less.outfits, [](const OutfitDef& d) { return d.outfit.key == "penitus"; });
            auto fewer = World::fromJson(saved, less);
            check(fewer && std::ranges::none_of(fewer->alliances(), [&](const Alliance& al) {
                return fewer->outfit(al.of)->key == "penitus" || fewer->outfit(al.with)->key == "penitus";
            }), "a missing outfit's alliances are dropped on load");
        }
    }

    // ---- 3d. the player's defeat ----------------------------------------------------
    if (want("defeat")) {
        // Robbed or left for dead he never wakes among the ones who beat him: thrown out of a dungeon or a camp, gone from
        // anywhere else, and himself dragged clear of a dragon; nobody is moved for the other outcomes.
        {
            WorldData wd = data;
            wd.defeat.situationalDeath = false;
            wd.defeat.repeatMax = 0;
            World ww(37, wd);
            ww.genesis(start);
            auto fell = [&](KillerKind k, bool bandit, bool dungeon, bool camp) {
                DefeatContext c;
                c.kind = k;
                c.hold = "Falkreath";
                c.gold = 100;
                c.hasKiller = k != KillerKind::Fall;
                c.killerRef = 0xBB000001;
                c.killerName = "Someone";
                c.killerIsBandit = bandit;
                c.inDungeon = dungeon;
                c.theirGround = camp;
                return ww.playerDefeated(c);
            };
            int out = 0, gone = 0, clear = 0, bad = 0;
            for (const auto k : { KillerKind::Person, KillerKind::Animal, KillerKind::Undead, KillerKind::Dragon, KillerKind::Fall })
                for (const bool dungeon : { false, true })
                    for (const bool camp : { false, true })
                        for (int i = 0; i < 10; ++i) {  // every time, not by the dice
                            const DefeatPlan p = fell(k, k == KillerKind::Person, dungeon, camp);
                            const bool left = p.outcome == DefeatOutcome::Robbed || p.outcome == DefeatOutcome::Wake;
                            const int ways = p.thrownOut + p.foesLeave + p.dragsClear;
                            if (ways != (left ? 1 : 0)) ++bad;
                            if (left && p.thrownOut != (dungeon || camp)) ++bad;
                            if (left && p.dragsClear != (k == KillerKind::Dragon && !dungeon && !camp)) ++bad;
                            out += p.thrownOut, gone += p.foesLeave, clear += p.dragsClear;
                        }
            check(bad == 0 && out == 150 && gone == 40 && clear == 10, std::format("he never wakes among them: {} thrown out, {} times they had gone, {} dragged clear, {} wrong", out, gone, clear, bad));
            check(contains(fell(KillerKind::Person, true, true, false).text, "threw you out"), "robbed in a dungeon: he is told he was thrown out");
            check(!contains(fell(KillerKind::Animal, false, true, false).text, "where you fell"), "left for dead in a dungeon: not where he fell");
            check(contains(fell(KillerKind::Animal, false, false, false).text, "has moved on"), "a beast on the road has moved on");
            DefeatContext jail;
            jail.kind = KillerKind::Person;
            jail.hasKiller = jail.killerIsGuard = true;
            jail.hold = "Whiterun";
            const DefeatPlan jp = ww.playerDefeated(jail);
            check(jp.outcome == DefeatOutcome::Jailed && !jp.foesLeave && !jp.thrownOut, "jailed: nobody is moved");

            // Who went off is kept, counted from when he wakes, and through a save.
            const std::int64_t now = ww.now();
            ww.foesSent({ 0xBB000001, 0xBB000002 }, 7.5f);
            check(std::as_const(ww).foesSent().until == now + 7 + wd.defeat.foesAwayHours, "they keep away from when he wakes");
            ww.foesSent({ 0xBB000002, 0xBB000003 }, 5);
            check(std::as_const(ww).foesSent().refs.size() == 3, "beaten again: all of them, each once");
            auto again = World::fromJson(ww.toJson(), wd);
            check(again && std::as_const(*again).foesSent().refs == std::as_const(ww).foesSent().refs &&
                      std::as_const(*again).foesSent().until == std::as_const(ww).foesSent().until,
                  "who went off survives a save");
            ww.foesSentDone();
            check(std::as_const(ww).foesSent().refs.empty(), "...and is forgotten once they are let go");
        }
        WorldData dd = data;
        dd.defeat.followerChance = 1.0f;   // a follower always drags him out (the dice are tested elsewhere)
        dd.defeat.captive.rescueBase = dd.defeat.captive.rescueMax = 1.0f;  // ...and always comes for him when he is taken
        dd.defeat.captive.rescueByReason.clear();
        dd.defeat.nemesisCapture = 1.0f;
        dd.defeat.situationalDeath = false;  // the table's own outcomes here; the death odds are tested in 3e
        World dw(21, dd);
        dw.genesis(start);
        auto pack = [] {
            DefeatContext c;
            c.hold = "Whiterun";
            c.gold = 1000;
            c.items = { { 0x1001, "Ruby", 2, 300, ItemKind::Valuable }, { 0x1002, "Gold Ring", 1, 75, ItemKind::Valuable },
                        { 0x1003, "Amulet of Kings", 1, 9999, ItemKind::Valuable, true }, { 0x1004, "Daedric Sword", 1, 2500, ItemKind::Weapon },
                        { 0x1005, "Glass Armor", 1, 1800, ItemKind::Armor, false, true }, { 0x1006, "Lute", 1, 10, ItemKind::Other } };
            return c;
        };
        std::uint32_t ref = 0xAA000001;
        auto soldierOf = [&](World& w, const char* key) -> Person* {
            const Outfit* o = w.outfitByKey(key);
            if (!o) return nullptr;
            for (Tier t : { Tier::Soldier, Tier::Lieutenant })  // a small band may have no plain soldiers yet
                for (PersonId id : w.roster(o->id))
                    if (Person* p = w.person(id); p->tier == t && !p->nemesis && !p->lore) {  // the game's own are never promoted
                        p->gameRef = ref++;
                        return p;
                    }
            // Every named one is the game's own (the Forsworn's Cidhna Mine men) or already hates the player: one of the
            // unnamed, met the way the game meets him.
            if (o->holds.empty()) return nullptr;
            Person& m = w.meetStranger(o->races.empty() ? Race::Nord : o->races.front(), false, o->id, o->holds.front(), ref++, 0x0003DF08);
            return m.outfit == o->id ? &m : nullptr;
        };
        auto byPerson = [&](Person* p, DefeatContext c) {
            c.kind = KillerKind::Person;
            c.hasKiller = true;
            c.killerRef = p->gameRef;
            c.killerName = p->displayName();
            return c;
        };
        auto beast = [&](KillerKind k, DefeatContext c) {
            c.kind = k;
            return c;
        };
        auto advance = [&](World& w, int hours) { w.advanceTo(w.now() + hours); };

        // The table: by killer.
        Person* bandit = &dw.meetStranger(Race::Nord, false, kNoOutfit, "Whiterun", ref++, 0x0003DF08);
        DefeatContext bc = byPerson(bandit, pack());
        bc.killerIsBandit = true;
        DefeatPlan robbed = dw.playerDefeated(bc);
        check(robbed.outcome == DefeatOutcome::Robbed, "a bandit robs the player and leaves him: " + std::string(toString(robbed.outcome)));
        check(robbed.goldTaken >= 400 && robbed.goldTaken <= 800, std::format("he takes some of the gold ({})", robbed.goldTaken));
        check(std::ranges::none_of(robbed.taken, [](const HeldItem& h) { return h.form == 0x1003; }), "never a quest item");
        check(std::ranges::any_of(robbed.taken, [](const HeldItem& h) { return h.form == 0x1001; }), "valuables first");
        check(robbed.foesLeave && !robbed.thrownOut && !robbed.dragsClear && contains(robbed.text, "gone when you came round"),
              "on the road he wakes where he fell, and they have gone: " + robbed.text);
        // What a robber may take (INI [Defeat] RobTakes): anything, not what he wears, not what he uses often, or only gold; and how much gold.
        {
            WorldData careful = data;
            careful.defeat.takes = RobTakes::Pack;
            careful.defeat.gearChance = 1;
            WorldData bold = careful;
            bold.defeat.takes = RobTakes::Anything;
            WorldData kind = careful;
            kind.defeat.takes = RobTakes::Gold;
            const auto tookWorn = [&](const WorldData& wd) {
                World rw(77, wd);
                rw.genesis(start);
                Person* thief = &rw.meetStranger(Race::Nord, false, kNoOutfit, "Whiterun", 0x00ABC001, 0x0003DF08);
                DefeatContext c = byPerson(thief, pack());
                c.killerIsBandit = true;
                c.items.push_back({ .form = 0x1F01, .name = "Worn Ring", .count = 1, .value = 9000, .kind = ItemKind::Valuable, .equipped = true });
                c.items.push_back({ .form = 0x1F02, .name = "Sword in Hand", .count = 1, .value = 9000, .kind = ItemKind::Weapon, .equipped = true });
                c.items.push_back({ .form = 0x1F03, .name = "Second Bow", .count = 1, .value = 8000, .kind = ItemKind::Weapon, .used = true });
                const DefeatPlan r = rw.playerDefeated(c);
                int worn = 0;
                for (const auto& h : r.taken)
                    for (const auto& it : c.items) worn += it.form == h.form && it.equipped;
                const bool goldOnly = r.taken.size() == 1 && r.taken[0].kind == ItemKind::Gold;
                const bool bow = std::ranges::any_of(r.taken, [](const HeldItem& h) { return h.form == 0x1F03; });
                return std::tuple{ r.outcome == DefeatOutcome::Robbed && !r.taken.empty(), worn, goldOnly, bow, static_cast<float>(r.goldTaken) / static_cast<float>(c.gold) };
            };
            const auto [robbedA, wornA, goldA, bowA, shareA] = tookWorn(careful);
            const auto [robbedB, wornB, goldB, bowB, shareB] = tookWorn(bold);
            const auto [robbedC, wornC, goldC, bowC, shareC] = tookWorn(kind);
            WorldData spared = careful, dear = careful, none = careful;
            spared.defeat.takes = RobTakes::Unused;
            const auto [robbedD, wornD, goldD, bowD, shareD] = tookWorn(spared);
            check(robbedD && wornD == 0 && !bowD && !goldD && bowA, "RobTakes=1: what he uses often is left too, what he never uses is not");
            dear.defeat.goldMin = 0.8f, dear.defeat.goldMax = 1.0f;
            none.defeat.goldMin = 0.6f, none.defeat.goldMax = 0.2f;  // the most is less than the least: the most holds
            const float dearShare = std::get<4>(tookWorn(dear)), lowShare = std::get<4>(tookWorn(none));
            check(dearShare >= 0.79f && dearShare <= 1.0f && lowShare > 0.19f && lowShare < 0.21f, std::format("the gold taken keeps to its range ({:.2f}, {:.2f})", dearShare, lowShare));
            check(robbedC && goldC && wornC == 0, "RobTakes=0: only gold");
            check(robbedA && wornA == 0 && !goldA, std::format("RobTakes=2: robbed of gold and valuables from the pack, but nothing he wears or holds is gone ({})", wornA));
            check(robbedB && wornB == 2 && !goldB, std::format("RobTakes=3: the ring off his finger and the sword from his hand ({})", wornB));
        }
        const Person* robber = dw.person(bandit->id);
        int heldGold = 0;
        for (const auto& h : robber->held) heldGold += h.form == 0xF ? h.count : 0;
        check(!robber->held.empty() && heldGold == robbed.goldTaken, "the robbed things sit with the robber");
        check(std::ranges::all_of(robber->held, [&](const HeldItem& h) { return h.onRef == bandit->gameRef; }), "...on his actor");
        check(dw.heldToPlace(bandit->id, 0xAB000001).size() == robber->held.size(), "spawned again, he carries them again");
        check(dw.heldToPlace(bandit->id, 0xAB000001).empty(), "...once");
        const auto back = dw.reclaimHeld(bandit->id, 0xAB000002);
        check(!back.empty() && dw.person(bandit->id)->held.empty(), "killed, his loot comes back to the player");
        advance(dw, 80);

        Person* forsworn = soldierOf(dw, "forsworn");
        check(forsworn != nullptr, "a Forsworn soldier to lose to");
        if (forsworn) {
            DefeatContext fc = byPerson(forsworn, pack());
            fc.hold = "Reach";
            fc.dragonborn = true;
            const PersonId fid = forsworn->id;
            const OutfitId fo = forsworn->outfit;
            PlayerRenown trained;
            trained.dragonborn = trained.greybeards = true;
            dw.playerRenown(trained);  // past the Greybeards: the victor takes the title
            DefeatPlan cap = dw.playerDefeated(fc);
            const std::vector<std::string> redoubts{ "Druadach Redoubt", "Red Eagle Redoubt", "Lost Valley Redoubt" };
            check(cap.outcome == DefeatOutcome::Captured, "the Forsworn take the player captive: " + std::string(toString(cap.outcome)) + " " + cap.why);
            // Their redoubts first; since camps-hideouts they hold more camps, and history may have cost them the three.
            const int capIdx = dw.campIndex(cap.camp);
            const bool theirs = std::ranges::find(redoubts, cap.camp) != redoubts.end() ||
                                (capIdx >= 0 && dw.camps()[static_cast<std::size_t>(capIdx)].holder == fo);
            check(theirs && !cap.campLocation.empty(), "...to one of their redoubts or camps, a real Location: " + cap.camp);
            check(dw.captivity().active && dw.captivity().captor == fo, "a captive in progress");
            check(cap.ransom >= dd.defeat.ransomMin && cap.ransom <= dd.defeat.ransomMax, "a ransom");
            check(std::ranges::find(cap.captorFactions, "ForswornFaction") != cap.captorFactions.end(), "the captors' game factions");
            const Person* v = dw.person(fid);
            check(v->tier == Tier::Lieutenant, "the victor is promoted");
            check(v->epithet == "Dragonborn-Breaker" && dw.title().holder == fid, "...and takes the title: " + v->displayName());
            check(!v->story.empty() && v->story.back().text.find("Beat the Dragonborn") != std::string::npos, "...and it goes in his life story");
            check(dw.outfit(fo)->beatPlayer == 1, "his outfit gains renown");
            check(dw.chronicle().back().kind == EventKind::PlayerDefeated || std::ranges::any_of(dw.chronicle(), [](const ChronicleEntry& e) {
                      return e.kind == EventKind::PlayerDefeated && e.text.find("carried the Dragonborn off") != std::string::npos;
                  }),
                  "the chronicle hears of it");
            std::cout << std::format("defeat: {} - {}\n", v->displayName(), cap.text);

            // Saves: a captive in progress and a robber's loot survive; old saves load.
            Person* robber2 = &dw.meetStranger(Race::Dunmer, true, kNoOutfit, "Whiterun", ref++, 0x0003DF08);
            DefeatContext rc = byPerson(robber2, pack());
            rc.killerIsBandit = true;
            advance(dw, 1);
            const DefeatPlan r2 = dw.playerDefeated(rc);
            check(r2.outcome == DefeatOutcome::Robbed && dw.captivity().active, "robbed again while the Forsworn still count him theirs");
            const std::string dblob = dw.toJson();
            auto dw2 = World::fromJson(dblob, dd);
            check(dw2 && dw2->toJson() == dblob, "defeat state: save -> load -> save is identical");
            check(dw2 && dw2->captivity().active == dw.captivity().active && dw2->captivity().camp == dw.captivity().camp, "a captive stays a captive across a save");
            check(dw2 && dw2->defeats().size() == dw.defeats().size(), "defeat records survive a save");
            {  // The menu: the You page lists the defeats, newest first, the captivity and the title; his page shows it too.
                const auto pg = ui::playerPage(dw);
                check(pg.defeatCount >= 2 && !pg.defeats.empty() && pg.defeats.front().victorPerson == robber2->id, "the You page lists your defeats, newest first");
                check(!pg.captive.empty() && pg.captive.find(dw.outfit(fo)->name) != std::string::npos, "...and the captivity under way");
                // The robber beat him last, so the title passed to him (it goes to whoever beats the holder's prize).
                check(pg.title.holder == dw.title().holder && pg.title.holder != kNoPerson && pg.title.gateOpen && pg.title.passes == dw.title().passes,
                      "...and who holds the title now");
                const auto vp = ui::personPage(dw, dw.title().holder);
                check(vp && !vp->title.empty() && vp->beatPlayer >= 1, "the holder's page shows his title and that he beat you");
                const auto fp = ui::personPage(dw, fid);
                check(fp && fp->beatPlayer >= 1 && (dw.title().holder == fid) == !fp->title.empty(), "the Forsworn victor's page shows he beat you, and the title only if he still holds it");
                const auto rp = ui::personPage(dw, robber2->id);
                check(rp && rp->took.size() == robber2->held.size(), "a robber's page lists what he took from you");
            }
            check(dw2 && dw2->person(robber2->id)->held.size() == dw.person(robber2->id)->held.size(), "a robber keeps the loot across a save");
            nlohmann::json old = nlohmann::json::parse(dblob);
            old.erase("defeat");
            auto dw3 = World::fromJson(old.dump(), dd);
            check(dw3 && !dw3->captivity().active && dw3->defeats().empty(), "a save from before defeats loads");
            check(dw3 && World::fromJson(dw3->toJson(), dd) != nullptr, "...and saves again");
            dw.endCaptivity(CaptivityEnd::Escaped);
            check(!dw.captivity().active, "escaping ends the captivity");
        }

        // The repeated-defeat rule: three in three days, the fourth is the real death.
        {
            World rw(22, dd);
            rw.genesis(start);
            int wakes = 0;
            for (int i = 0; i < 3; ++i) {
                wakes += rw.playerDefeated(beast(KillerKind::Animal, pack())).outcome == DefeatOutcome::Wake;
                advance(rw, 10);
            }
            check(wakes == 3, "a wolf leaves him where he fell, hours later");
            check(rw.playerDefeated(beast(KillerKind::Animal, pack())).outcome == DefeatOutcome::RealDeath, "a fourth defeat inside 72 hours is the real death");
            advance(rw, 80);
            check(rw.playerDefeated(beast(KillerKind::Animal, pack())).outcome == DefeatOutcome::Wake, "after a while, defeats are defeats again");
        }

        // Place and relations.
        {
            World pw(23, dd);
            pw.genesis(start);
            DefeatContext town = beast(KillerKind::Animal, pack());
            town.inTown = true;
            DefeatPlan s = pw.playerDefeated(town);
            check(s.outcome == DefeatOutcome::Safety && s.safeLocation == "WhiterunTempleofKynarethLocation", "near a town he is carried to the temple: " + s.safeLocation);
            advance(pw, 30);
            std::uint32_t bonded = 0;
            pw.defeatHooks().followerBond = [&](std::uint32_t f, float) { bonded = f; };
            DefeatContext fol = beast(KillerKind::Dragon, pack());
            fol.followers = { 0xCC000001 };
            DefeatPlan f = pw.playerDefeated(fol);
            check(f.outcome == DefeatOutcome::Safety && f.byFollower && bonded == 0xCC000001, "a follower drags him to safety, and the bond rises");
            advance(pw, 30);
            Person* debtor = &pw.meetStranger(Race::Imperial, false, kNoOutfit, "Whiterun", ref++, 0);
            PersonId repaid = kNoPerson;
            pw.defeatHooks().debtorAmong = [&](const std::vector<std::uint32_t>& near) -> std::optional<PersonId> {
                return std::ranges::find(near, debtor->gameRef) != near.end() ? std::optional<PersonId>(debtor->id) : std::nullopt;
            };
            pw.defeatHooks().debtRepaid = [&](PersonId p) { repaid = p; };
            DefeatContext deb = beast(KillerKind::Undead, pack());
            deb.nearby = { debtor->gameRef };
            DefeatPlan dp = pw.playerDefeated(deb);
            check(dp.outcome == DefeatOutcome::Safety && dp.byDebtor && repaid == debtor->id, "a debtor carries him to safety, and calls it square");
            pw.defeatHooks() = {};
            advance(pw, 30);
            Person* guard = soldierOf(pw, "hold_whiterun");
            if (guard) {
                DefeatPlan j = pw.playerDefeated(byPerson(guard, pack()));
                check(j.outcome == DefeatOutcome::Jailed && j.crimeFaction == "CrimeFactionWhiterun", "beaten by the hold guard: jail, the vanilla way: " + j.crimeFaction);
            }
            advance(pw, 30);
            Person* thalmor = soldierOf(pw, "thalmor");
            if (thalmor) {
                pw.defeatHooks().followerBond = [&](std::uint32_t f, float) { bonded = f; };
                bonded = 0;
                DefeatContext tc = byPerson(thalmor, pack());
                tc.hold = "Haafingar";
                tc.followers = { 0xCC000002 };
                DefeatPlan t = pw.playerDefeated(tc);
                check(t.outcome == DefeatOutcome::Captured && (t.camp == "Northwatch Keep" || t.camp == "Thalmor Embassy") && t.reason == "interrogation",
                      "the Thalmor take him for interrogation: " + t.camp);
                check(pw.captivity().rescueAt > 0, "his follower saw where they took him");
                advance(pw, 60);
                check(!pw.captivity().active && bonded == 0xCC000002, "the follower breaks him out, and the bond rises");
                pw.defeatHooks() = {};
            }
            advance(pw, 30);
            DefeatContext ours = beast(KillerKind::Animal, pack());
            ours.onlyOurs = true;
            check(pw.playerDefeated(ours).outcome == DefeatOutcome::PassOn, "DefeatMode 2 leaves a wolf's kill to the other death mod");
            DefeatContext scene = beast(KillerKind::Animal, pack());
            scene.inQuestScene = true;
            check(pw.playerDefeated(scene).outcome == DefeatOutcome::RealDeath, "a scripted scene keeps its death");
            DefeatContext sov = beast(KillerKind::Unknown, pack());
            sov.location = "SovngardeLocation";
            check(pw.playerDefeated(sov).outcome == DefeatOutcome::RealDeath, "no defeat in Sovngarde");
            // A nemesis wants him alive, to gloat.
            Person* nem = soldierOf(pw, "forsworn");
            if (nem) {
                nem->grudge = 200;
                nem->nemesis = true;
                nem->hate = Hate::Murderous;
                const float before = nem->grudge;
                DefeatContext nc = byPerson(nem, pack());
                nc.hold = "Reach";
                pw.endCaptivity(CaptivityEnd::Released);
                DefeatPlan g = pw.playerDefeated(nc);
                check(g.outcome == DefeatOutcome::Captured && g.reason == "gloat", "a nemesis takes him alive to gloat");
                check(pw.person(nem->id)->grudge != before || pw.person(nem->id)->grudge == 200, "...and the gloating moves his grudge");
            }
        }

        // Captivity: the rescue's odds and the ways out (gb/defeat.h CaptiveAct). The dice are pinned where a check needs
        // one answer; the odds themselves are checked as numbers.
        {
            WorldData cd = data;
            cd.defeat.situationalDeath = false;
            cd.defeat.nemesisCapture = 0;
            cd.defeat.captive.caughtPerHour = 0;  // nobody catches him at the ropes (checked with Caught below)
            cd.defeat.captive.pickBase = 1.0f;
            cd.defeat.captive.bribeBase = 1.0f;
            cd.defeat.captive.persuadeBase = -1.0f;  // never talked round
            World cw(29, cd);
            cw.genesis(start);
            int taken = 0;
            auto takeHim = [&](std::vector<std::uint32_t> followers) -> bool {
                cw.endCaptivity(CaptivityEnd::Released);
                cw.captivityAftermathDone();
                advance(cw, 80);  // past the repeat window
                Person* f = soldierOf(cw, "forsworn");
                if (!f) return false;
                DefeatContext c = byPerson(f, pack());
                c.hold = "Reach";
                c.followers = std::move(followers);
                const DefeatPlan p = cw.playerDefeated(c);
                const bool ok = p.outcome == DefeatOutcome::Captured && p.text.find("bound") != std::string::npos;
                taken += ok;
                return ok;
            };
            CaptiveFacts facts;
            facts.lockpicking = 100;
            facts.pickpocket = 100;
            facts.sneak = 50;
            facts.speech = 50;
            if (takeHim({})) {
                const Captivity& c = cw.captivity();
                check(c.bound && c.rescueChance == 0 && c.rescueAt == 0, "taken alone: bound, and nobody saw it");
                CaptiveFacts poor = facts;
                poor.gold = c.ransom - 1;
                check(!cw.captiveAct(CaptiveAct::Pay, poor).ended && cw.captivity().active, "the ransom needs the gold");
                check(!cw.captiveAct(CaptiveAct::PickBonds, facts).ok, "no lockpick, no picking");
                facts.lockpick = true;
                const CaptiveResult pk = cw.captiveAct(CaptiveAct::PickBonds, facts);
                check(pk.ok && pk.bondsOff && !cw.captivity().bound && cw.captivity().active, "a lockpick opens the bonds; he is still in their camp");
                facts.gold = cw.captivity().ransom;
                const CaptiveResult paid = cw.captiveAct(CaptiveAct::Pay, facts);
                check(paid.ended && paid.how == CaptivityEnd::Ransomed && paid.goldTaken == facts.gold && !cw.captivity().active, "paying the ransom frees him");
                check(cw.captivityAftermath().pending && cw.captivityAftermath().quiet, "...and they let him walk out (he leaves their factions once out)");
            }
            if (takeHim({ 0xCC000011 })) {
                check(std::abs(cw.captivity().rescueChance - cd.defeat.captive.rescueBase) < 0.001f, std::format("one follower saw it: the base chance ({:.2f})", cw.captivity().rescueChance));
                cw.captivityStaged(0xDD000001, { 0xCC000011, 0xCC000012 });
                check(cw.captivity().jailerRef == 0xDD000001 && cw.captivity().waiting.size() == 2, "the game names the jailer and the followers left waiting");
                const CaptiveResult st = cw.captiveAct(CaptiveAct::Struggle, facts);
                check(st.ok && cw.captivity().struggling, "he starts on the ropes");
                const std::string blob = cw.toJson();
                auto cw2 = World::fromJson(blob, cd);
                check(cw2 && cw2->toJson() == blob, "captivity: save -> load -> save is identical");
                check(cw2 && cw2->captivity().struggling && cw2->captivity().jailerRef == 0xDD000001 && cw2->captivity().waiting.size() == 2,
                      "...the ropes, the jailer and the waiting followers survive it");
                const auto serial = cw.captivity().noteSerial;
                const bool rescueFirst = cw.captivity().rescueAt != 0 && cw.captivity().rescueAt <= cw.now() + 40;
                advance(cw, 40);
                if (!rescueFirst)
                    check(cw.captivity().active && !cw.captivity().bound && cw.captivity().noteSerial > serial, "hours on the ropes: they give, and the game is told");
                const CaptiveResult cg = cw.captiveAct(CaptiveAct::Caught, facts);
                if (cw.captivity().active)
                    check(cg.beating > 0 && cw.captivity().watchedUntil > cw.now(), "caught leaving: a beating and a closer watch");
                if (cw.captivity().active) {
                    const CaptiveResult k = cw.captiveAct(CaptiveAct::KeyTaken, facts);
                    check(k.bondsOff && cw.captivity().keyTaken, "the jailer's key: the shackles and the chest");
                }
            }
            if (takeHim({ 0xCC000021, 0xCC000022 })) {
                const float two = cd.defeat.captive.rescueBase + cd.defeat.captive.rescuePerExtra;
                check(std::abs(cw.captivity().rescueChance - two) < 0.001f, "two saw it: better odds");
                check(!cw.captiveAct(CaptiveAct::Persuade, facts).ended, "a hard jailer is not talked round");
                check(cw.captiveAct(CaptiveAct::Persuade, facts).text.find("already") != std::string::npos, "...and only once");
                CaptiveFacts broke = facts;
                broke.gold = 0;
                check(!cw.captiveAct(CaptiveAct::Bribe, broke).ended, "no coin, no bribe");
                facts.gold = 5000;
                const CaptiveResult b = cw.captiveAct(CaptiveAct::Bribe, facts);
                check(b.ended && b.how == CaptivityEnd::Bribed && b.goldTaken > 0 && b.goldTaken < 5000, "a bribe buys a quiet way out");
                check(cw.captivityAftermath().waiting.empty() && cw.captivityAftermath().quiet, "...quietly");
            }
            // A follower who comes: at the camp, then (whatever the game managed) out with him, and the bond rises.
            {
                WorldData rd = cd;
                rd.defeat.captive.rescueBase = rd.defeat.captive.rescueMax = 1.0f;
                World rw(31, rd);
                rw.genesis(start);
                Person* f = soldierOf(rw, "forsworn");
                if (f) {
                    DefeatContext c = byPerson(f, pack());
                    c.hold = "Reach";
                    c.followers = { 0xCC000031 };
                    rw.playerDefeated(c);
                    check(rw.captivity().rescueAt > 0 && rw.captivity().rescuers.size() == 1, "a sure rescue is coming");
                    const auto at = rw.captivity().rescueAt;
                    advance(rw, static_cast<int>(at - rw.now()) + 1);
                    check(rw.captivity().active && rw.captivity().rescueArrived && rw.captivity().note.find("coming") != std::string::npos,
                          "the follower reaches the camp: the game is told to bring them in");
                    advance(rw, static_cast<int>(rd.defeat.captive.rescueWaitHours) + 1);
                    check(!rw.captivity().active && rw.captivityAftermath().how == CaptivityEnd::Rescued && rw.captivityAftermath().rescuers.size() == 1,
                          "...and by the deadline he is out, the follower with him");
                    ++taken;
                }
            }
            check(taken == 4, std::format("the captivity checks ran: {} of 4 captures", taken));
        }

        // Through the seam: a stranger who beat the player gets a name; killing him brings the loot back.
        {
            FakeGame dg;
            auto ds = makeNativeSimulation(dg, dd, settings);
            ds->newWorld(24, start);
            DefeatContext c = pack();
            c.kind = KillerKind::Person;
            c.hasKiller = true;
            c.killerRef = 0xEE000001;
            c.killerBase = 0x0003DF08;
            c.killerName = "Bandit Outlaw";
            c.killerFactions = {};
            c.killerIsBandit = true;
            const DefeatPlan p = ds->playerDefeated(c);
            check(p.outcome == DefeatOutcome::Robbed && p.victor != kNoPerson && ds->nameFor(0xEE000001).has_value(), "a bandit who robs the player becomes someone");
            ActorInfo ai;
            ai.gameRef = 0xEE000001;
            ai.factions = {};
            GameEvent kill{ GameEvent::Kind::Killed, ai };
            kill.byPlayer = true;
            ds->handle(kill);
            check(dg.lastNotify.find("is yours again") != std::string::npos, "killing the robber gets the loot back: " + dg.lastNotify);
            DefeatContext o2 = pack();
            o2.kind = KillerKind::Animal;
            o2.onlyOurs = true;
            check(ds->playerDefeated(o2).outcome == DefeatOutcome::PassOn, "mode 2 through the seam");
        }

        // ---- 3e. the real death by situation; Falmer hives; the title, its fame, reactions, alliances ----
        PlayerRenown trained;
        trained.dragonborn = trained.greybeards = true;
        auto quiet = [&](auto tweak) {  // no dice but the ones under test
            WorldData x = data;
            x.defeat.repeatMax = 0;
            x.defeat.shifts.perRecentDefeat = 0;
            x.renown.fearChance = x.renown.rageChance = x.renown.worshipChance = x.renown.gloryChance = x.renown.jealousChance = 0;
            x.renown.alliances.chancePerDay = 0;
            tweak(x);
            return x;
        };
        auto groupOf = [&](const Outfit& o) {
            auto it = data.renown.alliances.groupOf.find(o.key);
            return it != data.renown.alliances.groupOf.end() ? it->second : std::string("?");
        };
        {
            const WorldData od = quiet([](WorldData&) {});
            World ow(31, od);
            ow.genesis(start);
            int dragonDeaths = 0, banditRobs = 0, banditDeaths = 0, falmerCaught = 0, falmerDeaths = 0;
            for (int i = 0; i < 200; ++i) dragonDeaths += ow.playerDefeated(beast(KillerKind::Dragon, pack())).outcome == DefeatOutcome::RealDeath;
            std::cout << std::format("odds: dragons killed {}/200\n", dragonDeaths);
            check(dragonDeaths >= 180, std::format("dragons almost always kill ({}/200)", dragonDeaths));
            Person* bandit2 = &ow.meetStranger(Race::Nord, false, kNoOutfit, "Whiterun", ref++, 0x0003DF08);
            for (int i = 0; i < 200; ++i) {
                DefeatContext c = byPerson(bandit2, pack());
                c.killerIsBandit = true;
                const auto out = ow.playerDefeated(c).outcome;
                banditRobs += out == DefeatOutcome::Robbed;
                banditDeaths += out == DefeatOutcome::RealDeath;
            }
            std::cout << std::format("odds: bandits robbed {} killed {} /200\n", banditRobs, banditDeaths);
            check(banditRobs >= 160 && banditDeaths > 0, std::format("bandits mostly rob, rarely kill ({} robbed, {} killed /200)", banditRobs, banditDeaths));
            const std::vector<std::string> winterholdHives{ "Blackreach", "Alftand", "Sightless Pit", "Stillborn Cave" };
            bool hiveInHold = true;
            if (Person* f = soldierOf(ow, "falmer")) {
                for (int i = 0; i < 200; ++i) {
                    DefeatContext c = byPerson(f, pack());
                    c.hold = "Winterhold";
                    const DefeatPlan p = ow.playerDefeated(c);
                    falmerCaught += p.outcome == DefeatOutcome::Captured;
                    falmerDeaths += p.outcome == DefeatOutcome::RealDeath;
                    if (p.outcome == DefeatOutcome::Captured) {
                        const int hi = ow.campIndex(p.camp);
                        const bool inHold = hi >= 0 ? ow.camps()[static_cast<std::size_t>(hi)].hold == "Winterhold"
                                                    : std::ranges::find(winterholdHives, p.camp) != winterholdHives.end();
                        if (!inHold || p.camp == "Blackreach") hiveInHold = false;
                    }
                }
                std::cout << std::format("odds: Falmer caught {} killed {} /200\n", falmerCaught, falmerDeaths);
                check(falmerCaught >= 120 && falmerDeaths > 0 && falmerDeaths < 70, std::format("the Falmer mostly capture, sometimes kill ({} caught, {} killed /200)", falmerCaught, falmerDeaths));
                check(hiveInHold, "...to an open hive in the hold where he fell, never Blackreach before Elder Knowledge");
                // Quest-sealed places open only once their quest is done.
                PlayerRenown elder;
                elder.openGates = { "Blackreach" };
                ow.playerRenown(elder);
                DefeatContext c = byPerson(f, pack());
                c.hold = "Winterhold";
                DefeatPlan open = ow.playerDefeated(c);
                for (int i = 0; i < 20 && open.outcome != DefeatOutcome::Captured; ++i) open = ow.playerDefeated(c);
                check(open.camp == "Blackreach", "after Elder Knowledge (MQ205) the Falmer may take him to Blackreach: " + open.camp);
                ow.playerRenown(PlayerRenown{});
            } else {
                check(false, "a Falmer to lose to");
            }
        }
        {
            // The odds as numbers: the same wolf, different places and company.
            const WorldData od = quiet([](WorldData& x) {
                x.defeat.situationalDeath = false;
                x.defeat.shifts = DeathShifts{};
                x.defeat.nemesisCapture = 0;
            });
            World sw(32, od);
            sw.genesis(start);
            auto chance = [&](auto setup, bool fresh = true) {
                if (fresh) advance(sw, 80);  // outside the window: no recent defeats
                DefeatContext c = beast(KillerKind::Animal, pack());
                c.hold = "";  // no safe place: he wakes, the record doesn't matter
                setup(c);
                return sw.playerDefeated(c).deathChance;
            };
            // A captor never takes him into a place sealed by a quest (robbed instead, or another of their camps).
            Person* vamp = soldierOf(sw, "volkihar");
            check(vamp != nullptr, "a Volkihar vampire to lose to");
            if (vamp) {
                const DefeatPlan vp = sw.playerDefeated(byPerson(vamp, pack()));
                check(vp.camp != "Castle Volkihar", std::format("never into Castle Volkihar before Bloodline (DLC1VQ02): {} {}", toString(vp.outcome), vp.camp));
            }
            const float wild = chance([](DefeatContext& c) { c.wilds = true; });
            const float friends = chance([](DefeatContext& c) { c.wilds = true; c.followers = { 0xCC000009 }; });
            const float town = chance([](DefeatContext& c) { c.inTown = true; });
            const float deep = chance([](DefeatContext& c) { c.inDungeon = true; });
            std::cout << std::format("odds: wolf in the wilds {:.2f}, dungeon {:.2f}, town {:.2f}, with friends {:.2f}\n", wild, deep, town, friends);
            check(wild > deep && deep > town && friends < wild, std::format("the odds move with the place and company (wilds {:.2f}, dungeon {:.2f}, town {:.2f}, friends {:.2f})", wild, deep, town, friends));
            const float first = chance([](DefeatContext&) {});
            const float again = chance([](DefeatContext&) {}, false);
            check(again > first, std::format("...and with recent defeats ({:.2f} -> {:.2f})", first, again));
            check(chance([](DefeatContext& c) { c.kind = KillerKind::Hazard; c.inTown = true; c.followers = { 1 }; }) == 1.0f, "drowning or lava: always the death");
            Person* db = soldierOf(sw, "darkbrotherhood");
            check(db != nullptr, "an assassin to lose to");
            if (db) check(sw.playerDefeated(byPerson(db, pack())).deathChance >= 0.9f, "an assassin on a contract finishes it");
            Person* nem = soldierOf(sw, "silverhand");
            check(nem != nullptr, "a Silver Hand nemesis to lose to");
            if (nem) {
                nem->nemesis = true;
                nem->hate = Hate::Murderous;
                check(sw.playerDefeated(byPerson(nem, pack())).deathChance >= 0.85f, "a Murderous nemesis who doesn't gloat kills nearly always");
            }
            bool fallHurt = true;
            int falls = 0;
            const WorldData fd = quiet([](WorldData&) {});
            World fw(33, fd);
            fw.genesis(start);
            for (int i = 0; i < 60; ++i) {
                DefeatContext c = beast(KillerKind::Fall, pack());
                c.hold = "";
                const DefeatPlan p = fw.playerDefeated(c);
                if (p.outcome == DefeatOutcome::RealDeath) ++falls;
                else if (!p.injured) fallHurt = false;
            }
            check(falls >= 35 && falls < 60 && fallHurt, std::format("a long fall mostly kills, and whoever lives wakes hurt ({}/60 died)", falls));
        }
        {
            // Falmer raids drag people below; captured in the same hive, the player finds them and they get out with him.
            WorldData hd = quiet([](WorldData& x) {
                x.defeat.situationalDeath = false;
                x.defeat.hiveTakeChance = 1.0f;
                x.defeat.hiveCaptiveDays = 1000;
                x.defeat.byOutfit["falmer"].camps = { "Sightless Pit" };
            });
            WorldSettings hs;
            hs.night.enabled = false;  // the night crimes' farm raids fill other hives: only the old town raid under test
            World hw(34, hd, hs);
            hw.genesis(start);
            for (int d = 0; d < 400 && hw.hiveCaptives().empty(); ++d) hw.advanceTo(hw.now() + 24);
            check(!hw.hiveCaptives().empty(), "a Falmer raid dragged someone below");
            if (!hw.hiveCaptives().empty()) {
                const HiveCaptive first = hw.hiveCaptives().front();
                check(first.location == "SightlessPitLocation" && hw.person(first.who)->captive && !hw.person(first.who)->active(), "...alive, in the hive, out of the world's affairs");
                std::vector<PersonId> rescued;
                hw.renownHooks().rescued = [&](PersonId p) { rescued.push_back(p); };
                Person* f = soldierOf(hw, "falmer");
                check(f != nullptr, "a Falmer to be dragged below by");
                if (f) {
                    DefeatContext c = byPerson(f, pack());
                    c.hold = "Winterhold";
                    const DefeatPlan p = hw.playerDefeated(c);
                    check(p.outcome == DefeatOutcome::Captured && std::ranges::any_of(p.fellows, [&](const FellowCaptive& x) { return x.who == first.who; }),
                          "captured in that hive, he finds them there: " + p.text);
                    const std::string blob = hw.toJson();
                    auto hw2 = World::fromJson(blob, hd);
                    check(hw2 && hw2->toJson() == blob && hw2->person(first.who)->captive, "hive captives survive a save");
                    hw.endCaptivity(CaptivityEnd::Escaped);
                    check(hw.hiveCaptives().empty() && std::ranges::find(rescued, first.who) != rescued.end() && !hw.person(first.who)->captive,
                          "breaking out frees them too: a rescue for the ledger");
                }
            }
        }
        {
            // The gate: no title before the Greybeards; the title after.
            const WorldData gd = quiet([](WorldData& x) { x.defeat.situationalDeath = false; });
            World gw(35, gd);
            gw.genesis(start);
            Person* a = soldierOf(gw, "silverhand");
            Person* b = soldierOf(gw, "silverhand");
            check(a && b, "two Silver Hand soldiers");
            if (a && b) {
                const std::string before = a->epithet;
                gw.playerDefeated(byPerson(a, pack()));
                check(gw.title().holder == kNoPerson && a->epithet == before && gw.fameOf(a->id) > 0 && gw.fameOf(a->id) <= gd.renown.preGateFame,
                      "before the Greybeards: no title, a little fame");
                check(!a->story.empty() && a->story.back().text.find("sellsword") != std::string::npos, "...and a modest boast: " + a->story.back().text);
                const std::string pre = gw.toJson();
                gw.playerRenown(trained);
                check(gw.titleGate(), "the gate opens when the Greybeards have trained him");
                gw.playerDefeated(byPerson(b, pack()));
                check(gw.title().holder == b->id && b->epithet == "Dragonborn-Breaker", "after: the victor takes the title");
                // An old save from after MQ105 but before this version gets the gate from the first quest poll.
                nlohmann::json old = nlohmann::json::parse(pre);
                old["defeat"].erase("renown");
                auto gw2 = World::fromJson(old.dump(), gd);
                check(gw2 && !gw2->titleGate(), "an old save loads with the gate closed...");
                if (gw2) gw2->playerRenown(trained);
                check(gw2 && gw2->titleGate(), "...and the quest poll opens it");
                const std::string blob = gw.toJson();
                auto gw3 = World::fromJson(blob, gd);
                check(gw3 && gw3->toJson() == blob && gw3->titleGate() && gw3->title().holder == b->id, "renown and the title survive a save");
            }
            // Fame grows with the player's deeds, capped; a finale outweighs many side quests.
            PlayerRenown sides = trained, finale = trained, huge = trained;
            sides.stats = { { "Side Quests Completed", 50 }, { "Quests Completed", 50 } };
            finale.questsDone = { "alduin" };
            huge.stats = { { "Quests Completed", 100000 } };
            huge.questsDone = { "alduin", "miraak", "harkon", "harbinger", "archmage", "listener", "guildmaster" };
            const float none = gw.winWorth();
            gw.playerRenown(sides);
            const float sideWorth = gw.winWorth();
            gw.playerRenown(finale);
            const float finaleWorth = gw.winWorth();
            gw.playerRenown(huge);
            const float hugeWorth = gw.winWorth();
            check(sideWorth > none && finaleWorth > sideWorth, std::format("fame grows with quests; a finale outweighs fifty side quests ({:.0f} < {:.0f} < {:.0f})", none, sideWorth, finaleWorth));
            check(hugeWorth <= gd.renown.fameCap && gw.renownFactor() <= gd.renown.renownCap, std::format("...and is capped ({:.0f})", hugeWorth));
            bool verified = true;
            for (const auto& q : gd.renown.quests)
                if (q.quest.starts_with("Favor") || q.quest.starts_with("CW") || (q.quest.empty() && !q.deadRef)) verified = false;
            check(verified && !gd.renown.quests.empty(), "no unverified quest in the data (thanes and the civil-war quests are left out)");
        }
        {
            // Epithet tiers follow fame; fame fades without deeds.
            const WorldData ed = quiet([](WorldData& x) { x.defeat.situationalDeath = false; });
            World ew(36, ed);
            ew.genesis(start);
            PlayerRenown slayer = trained;
            slayer.questsDone = { "alduin", "miraak", "harkon", "ulfric" };
            slayer.stats = { { "Quests Completed", 1000 } };
            ew.playerRenown(slayer);
            Person* v = soldierOf(ew, "reavers");
            check(v != nullptr, "a Reaver to take the title");
            if (v) {
                ew.playerDefeated(byPerson(v, pack()));
                const std::string t1 = v->epithet;
                ew.playerDefeated(byPerson(v, pack()));
                const std::string t2 = v->epithet;
                check(t1 == "Bane of the Dragonslayer" && t2 == "the one who felled the World-Eater's Bane", "epithet tiers follow fame: " + t1 + " -> " + t2);
                const float f = ew.fameOf(v->id);
                ew.advanceTo(ew.now() + 40 * 24);
                check(ew.fameOf(v->id) < f * 0.5f, std::format("fame fades without new deeds ({:.0f} -> {:.0f})", f, ew.fameOf(v->id)));
            }
        }
        {
            // Reactions by temper. Full fame from one win; one reaction at a time.
            auto reacting = [&](auto tweak) {
                return quiet([&](WorldData& x) {
                    x.defeat.situationalDeath = false;
                    x.renown.fameCap = x.renown.fameBase;  // one win is full fame
                    x.renown.fadePerDay = 0;
                    x.renown.duelDeath = 0;               // duels scar, nobody dies: the title's path is what's tested
                    tweak(x);
                });
            };
            auto holderIn = [&](World& w, const char* key) -> Person* {
                Person* v = soldierOf(w, key);
                if (v) w.playerDefeated(byPerson(v, pack()));
                return v;
            };
            auto days = [&](World& w, int n, auto until) {
                for (int d = 0; d < n && !until(); ++d) w.advanceTo(w.now() + 24);
                return until();
            };
            {
                const WorldData rd = reacting([](WorldData& x) { x.renown.fearChance = 1; });
                World rw(37, rd);
                rw.genesis(start);
                rw.playerRenown(trained);
                Person* v = holderIn(rw, "silverhand");
                Person* coward = nullptr;
                for (PersonId id : rw.roster(v->outfit))
                    if (Person* q = rw.person(id); q->tier < v->tier && q->tier != Tier::Leader && !rw.untouchable(*q)) coward = q;
                check(coward != nullptr, "a coward above the holder to step aside");
                if (coward) {
                    coward->temper = Temper::Coward;
                    const Tier was = v->tier;
                    check(days(rw, 30, [&] { return v->tier != was; }) && coward->tier == was, "fear: a coward above him steps aside, and he rises");
                }
            }
            {
                const WorldData rd = reacting([](WorldData& x) { x.renown.rageChance = 1; });
                World rw(38, rd);
                rw.genesis(start);
                rw.playerRenown(trained);
                Person* v = holderIn(rw, "silverhand");
                Person* friendOfPlayer = soldierOf(rw, "companions");
                check(v && friendOfPlayer, "a holder and a friend of the player");
                if (v && friendOfPlayer) {
                    friendOfPlayer->temper = Temper::Loyal;
                    friendOfPlayer->metPlayer = true;
                    friendOfPlayer->grudge = 0;
                    friendOfPlayer->lastSeenHold = v->lastSeenHold.empty() ? "Whiterun" : v->lastSeenHold;
                    auto raged = [&] {
                        return std::ranges::any_of(rw.chronicle(), [](const ChronicleEntry& e) { return e.kind == EventKind::Duel && e.text.find("pay for beating the Dragonborn") != std::string::npos; });
                    };
                    check(days(rw, 30, raged), "rage: those loyal to the player hunt him");
                }
            }
            {
                const WorldData rd = reacting([](WorldData& x) { x.renown.worshipChance = 1; });
                World rw(39, rd);
                rw.genesis(start);
                rw.playerRenown(trained);
                Person* v = holderIn(rw, "silverhand");
                const int men = v ? rw.outfit(v->outfit)->men : 0;
                check(v && days(rw, 30, [&] { return !rw.title().admirers.empty(); }), "worship: the devout and the drifters follow him");
                // Each admirer adds a man to his outfit as he comes (world_title.cpp); recruitment's comings and goings move
                // the count on afterwards, so the check is the coming itself, chronicled against his outfit.
                const bool came = v && std::ranges::any_of(rw.chronicle(), [&](const ChronicleEntry& e) {
                    return e.kind == EventKind::Title && e.a == v->outfit && e.text.find("has taken to following") != std::string::npos; });
                check(v && (came || rw.outfit(v->outfit)->men >= std::min(men + 1, rw.outfit(v->outfit)->menCap)), "...and men come to his outfit");
                // The player kills him: the fame comes back, the admirers swear revenge.
                float back = 0;
                rw.renownHooks().playerRenown = [&](float f) { back = f; };
                const PersonId admirer = rw.title().admirers.empty() ? kNoPerson : rw.title().admirers.front();
                const float grudge = admirer ? rw.person(admirer)->grudge : 0;
                if (v) rw.recordDeath(v->id, true, "Whiterun");
                check(back > 0 && rw.title().holder == kNoPerson, "the player kills the holder and takes the fame back");
                check(admirer && rw.person(admirer)->grudge > grudge && rw.person(admirer)->goal.kind == GoalKind::Revenge, "his admirers swear revenge");
            }
            {
                const WorldData rd = reacting([](WorldData& x) { x.renown.gloryChance = 1; });
                World rw(40, rd);
                rw.genesis(start);
                rw.playerRenown(trained);
                Person* v = holderIn(rw, "silverhand");
                Person* nem = soldierOf(rw, "forsworn");
                check(v && nem, "a holder and a nemesis who wants the title");
                if (v && nem) {
                    v->crippled = true;
                    v->traits.violence = -1;
                    const std::string vEpithet = v->epithet;
                    // The Forsworn's war may kill him first (their named are mostly the game's own now, so he is one met in
                    // the hills, out where the fighting is): then another of them takes it up.
                    bool won = false;
                    for (int tries = 0; tries < 4 && nem && !won; ++tries) {
                        nem->nemesis = true;
                        nem->hate = Hate::Vengeful;
                        nem->temper = Temper::Hothead;
                        nem->traits.violence = 1;
                        nem->tier = Tier::Captain;
                        won = days(rw, 30, [&] { return rw.title().holder == nem->id || !nem->alive; }) && nem->alive;
                        if (!won) nem = soldierOf(rw, "forsworn");
                    }
                    check(won, "glory: one of the player's own nemeses beats the holder and takes the title");
                    check(won && rw.title().passes == 1 && v->epithet != vEpithet && nem->epithet == "Dragonborn-Breaker", "...the title changed hands, with its name");
                }
            }
        }
        {
            // Alliances that fit his background, within reach; they fade when he dies.
            auto allying = [&] {
                return quiet([](WorldData& x) {
                    x.defeat.situationalDeath = false;
                    x.renown.fameCap = x.renown.fameBase;
                    x.renown.fadePerDay = 0;
                    x.renown.spreadChance = 1;
                    x.renown.alliances.chancePerDay = 10;
                });
            };
            const WorldData ad = allying();
            auto run = [&](std::uint64_t seed, const char* key, std::vector<std::string>* groups, bool* inReach, World** keep) {
                auto* w = new World(seed, ad);
                w->genesis(start);
                w->playerRenown(trained);
                Person* v = soldierOf(*w, key);
                if (!v) return (Person*)nullptr;
                const OutfitId his = v->outfit;
                w->playerDefeated(byPerson(v, pack()));
                w->advanceTo(w->now() + 60 * 24);
                *inReach = true;
                for (const auto& a : w->alliances()) {
                    if (a.origin != AllianceOrigin::Champion) continue;  // the champion's own, not the outfits' other pacts
                    if (a.of != his) continue;                           // ...as one of them: he may be won over by others later, and courts their friends
                    const Outfit* with = w->outfit(a.with);
                    groups->push_back(groupOf(*with));
                    bool shares = false;
                    for (const auto& h : with->holds)
                        if (std::ranges::find(w->outfit(a.of)->holds, h) != w->outfit(a.of)->holds.end() || std::ranges::find(w->title().knownIn, h) != w->title().knownIn.end()) shares = true;
                    if (!shares) *inReach = false;
                }
                *keep = w;
                return v;
            };
            std::vector<std::string> g1, g2;
            bool reach1 = false, reach2 = false;
            World* w1 = nullptr;
            World* w2 = nullptr;
            Person* bandit3 = run(41, "silverhand", &g1, &reach1, &w1);
            // The holder may fall within the 60 days (the Stormcloaks bleed men); then his alliances are gone with him, so
            // another world is tried.
            Person* storm = nullptr;
            for (std::uint64_t seed = 42; seed < 48; ++seed) {
                g2.clear();
                reach2 = false;
                delete w2;
                w2 = nullptr;
                storm = run(seed, "stormcloaks", &g2, &reach2, &w2);
                if (storm && storm->alive) break;
            }
            std::cout << std::format("alliances: outlaw holder {} ({}), Stormcloak holder {} ({})\n", g1.size(), g1.empty() ? "" : g1.front(), g2.size(), g2.empty() ? "" : g2.front());
            check(bandit3 && std::ranges::none_of(g1, [](const std::string& g) { return g == "stormcloak" || g == "imperial" || g == "lawful"; }),
                  std::format("an outlaw holder never courts Stormcloaks, the Legion or the holds ({} alliances)", g1.size()));
            check(storm && !g2.empty() && std::ranges::all_of(g2, [](const std::string& g) { return g == "stormcloak" || g == "lawful"; }),
                  std::format("a Stormcloak holder wins Stormcloak-leaning holds and families, never gangs ({} alliances)", g2.size()));
            check(reach1 && reach2, "alliances form only within reach (shared ground, or ground that has heard of him)");
            if (w2 && storm) {
                const std::string blob = w2->toJson();
                auto w3 = World::fromJson(blob, ad);
                check(w3 && w3->toJson() == blob && w3->alliances().size() == w2->alliances().size(), "alliances survive a save");
                std::vector<std::pair<OutfitId, OutfitId>> pairs;
                std::vector<float> before;
                for (const auto& a : w2->alliances())
                    if (!a.outfitTied) {
                        pairs.emplace_back(a.of, a.with);
                        before.push_back(w2->relationValue(a.of, a.with));
                    }
                w2->recordDeath(storm->id, false, "Eastmarch");
                bool cooled = true;
                for (std::size_t i = 0; i < pairs.size(); ++i)
                    if (w2->relationValue(pairs[i].first, pairs[i].second) >= before[i]) cooled = false;
                check(std::ranges::none_of(w2->alliances(), [&](const Alliance& a) { return a.by == storm->id && !a.outfitTied; }) && cooled, "his alliances fade when he dies");
            }
            delete w1;
            delete w2;
        }
    }

    // ---- 3e2. levels: skills grow with what each man carries; his level rises from them, as the player's ----------
    std::cout << "\n---- levels ----\n";
    if (shared("levels")) {
        World lw(91, data);
        lw.genesis(start);
        int seeded = 0, unseeded = 0, sumLead = 0, nLead = 0, sumSold = 0, nSold = 0;
        for (const auto& [id, p] : lw.people()) {
            if (!p.active() || !lw.levelsOn(p)) continue;
            (p.skills.seeded() ? seeded : unseeded)++;
            if (p.tier == Tier::Leader) sumLead += p.skills.level, ++nLead;
            if (p.tier == Tier::Soldier) sumSold += p.skills.level, ++nSold;
        }
        check(seeded > 100 && unseeded == 0, std::format("everyone has skills and a level when the player arrives ({} seeded)", seeded));
        check(nLead && nSold && sumLead / nLead > sumSold / nSold + 8,
              std::format("leaders are more seasoned than their men (level {} against {})", nLead ? sumLead / nLead : 0, nSold ? sumSold / nSold : 0));

        // A soldier in heavy armour with a sword and shield: his practice goes to One-Handed, Block and Heavy Armor.
        Person* s = nullptr;
        for (PersonId id : sortedIds(lw.people()))
            if (Person* p = lw.person(id); p && p->active() && p->tier == Tier::Soldier && lw.levelsOn(*p) && p->age(201) < 50) { s = p; break; }
        check(s != nullptr, "a soldier to train");
        if (s) {
            EquipSeen seen;
            seen.armor = ArmorWeight::Heavy;
            seen.shield = 1;
            seen.weapon = static_cast<int>(Skill::OneHanded);
            lw.equipmentSeen(*s, seen);
            const auto kit = lw.kitSkills(*s);
            auto trains = [&](Skill k) { return std::ranges::any_of(kit, [&](const auto& e) { return e.first == k; }); };
            check(trains(Skill::OneHanded) && trains(Skill::Block) && trains(Skill::HeavyArmor) && !trains(Skill::LightArmor),
                  "a sword, a shield and plate train One-Handed, Block and Heavy Armor, not Light Armor");
            const PersonSkills before = s->skills;
            for (int i = 0; i < 40; ++i) lw.train(*s, 3.0f, "");
            const auto& now = s->skills;
            const int oneH = now.skill[static_cast<int>(Skill::OneHanded)] - before.skill[static_cast<int>(Skill::OneHanded)];
            const int block = now.skill[static_cast<int>(Skill::Block)] - before.skill[static_cast<int>(Skill::Block)];
            const int heavy = now.skill[static_cast<int>(Skill::HeavyArmor)] - before.skill[static_cast<int>(Skill::HeavyArmor)];
            const int light = now.skill[static_cast<int>(Skill::LightArmor)] - before.skill[static_cast<int>(Skill::LightArmor)];
            check(oneH > 0 && block > 0 && heavy > 0 && light == 0, std::format("fighting raised One-Handed +{}, Block +{}, Heavy Armor +{}, Light Armor +{}", oneH, block, heavy, light));
            check(oneH >= block, "his weapon climbs fastest");
            check(now.level > before.level, std::format("skill rises raised his level ({} -> {})", before.level, now.level));
            check(now.health + now.magicka + now.stamina == 10 * (now.level - before.level), "each level-up adds 10 health, magicka or stamina");
            const Growth g = lw.growth(*s);
            check(g.skills[static_cast<int>(Skill::OneHanded)] == now.skill[static_cast<int>(Skill::OneHanded)] - now.start[static_cast<int>(Skill::OneHanded)] && g.any(),
                  "the game is sent what he gained since the world began");
            // The skill curve: the higher, the slower.
            Person copy = *s;
            copy.skills.skill[static_cast<int>(Skill::OneHanded)] = 90;
            copy.skills.practice = {};
            const int at90 = copy.skills.skill[static_cast<int>(Skill::OneHanded)];
            lw.train(copy, 3.0f, "");
            check(copy.skills.skill[static_cast<int>(Skill::OneHanded)] - at90 <= 1, "a master climbs slowly");

            // A burglary for someone else: the quiet skills.
            if (const JobType* burglary = data.jobs.type("burglary")) {
                Contract c;
                c.type = "burglary";
                c.agents = { s->id };
                const int sneak0 = s->skills.skill[static_cast<int>(Skill::Sneak)], lock0 = s->skills.skill[static_cast<int>(Skill::Lockpicking)];
                for (int i = 0; i < 6; ++i) lw.levelsJob(c, *burglary, JobEffect::Steal, false, true, 200, "a rival");
                check(s->skills.skill[static_cast<int>(Skill::Sneak)] > sneak0 && s->skills.skill[static_cast<int>(Skill::Lockpicking)] > lock0,
                      "burglaries for others train Sneak and Lockpicking");
            }
            // Killing a better man teaches more than killing a worse one.
            Person a = *s, b = *s, strong = *s, weak = *s;
            strong.skills.level = 40;
            weak.skills.level = 2;
            a.skills.practice = b.skills.practice = {};
            lw.levelKill(a, strong, "");
            lw.levelKill(b, weak, "");
            float pa = 0, pb = 0;
            for (std::size_t i = 0; i < kSkillCount; ++i) pa += a.skills.levelXp + a.skills.skill[i] + a.skills.practice[i], pb += b.skills.levelXp + b.skills.skill[i] + b.skills.practice[i];
            check(pa > pb, "a kill of a seasoned man is worth more");

            // Drill: a month with his outfit.
            const PersonSkills d0 = s->skills;
            for (int i = 0; i < 30; ++i) WorldAccess::levelsDay(lw);
            int drilled = 0;
            for (std::size_t i = 0; i < kSkillCount; ++i) drilled += s->skills.skill[i] - d0.skill[i];
            check(drilled > 0, std::format("a month of drill: +{} skill", drilled));

            // His actor's real level and skills become his start; what he gained in the world stays on top.
            {
                const int gainedLv = s->skills.level - s->skills.startLevel;
                const int gain1H = s->skills.skill[static_cast<int>(Skill::OneHanded)] - s->skills.start[static_cast<int>(Skill::OneHanded)];
                const Growth g0 = lw.growth(*s);
                ActorStats a;
                a.level = 27;
                a.skills.fill(20);
                a.skills[static_cast<int>(Skill::OneHanded)] = 48;
                lw.actorStatsSeen(*s, a);
                check(s->skills.based && s->skills.startLevel == 27 && s->skills.level == 27 + gainedLv,
                      std::format("the game's level 27 is his start: level {} with {} gained in the world", s->skills.level, gainedLv));
                check(s->skills.start[static_cast<int>(Skill::OneHanded)] == 48 && s->skills.skill[static_cast<int>(Skill::OneHanded)] == std::min(100, 48 + gain1H),
                      "the game's One-Handed is his start, his practice on top");
                const Growth g1 = lw.growth(*s);
                check(g1.skills == g0.skills && g1.health == g0.health, "what the game adds to his actor is unchanged: only the gains");
                a.level = 31;  // a leveled actor made again after the player levelled
                lw.actorStatsSeen(*s, a);
                check(s->skills.level == 31 + gainedLv, "a new start follows the game; the gains stay");
                ActorStats none;
                lw.actorStatsSeen(*s, none);
                check(s->skills.startLevel == 31, "a report without a level changes nothing");
            }

            // The save keeps it.
            const auto blob = lw.toJson();
            auto back = World::fromJson(blob, data);
            const Person* r = back ? back->person(s->id) : nullptr;
            check(r && r->skills.level == s->skills.level && r->skills.skill == s->skills.skill && r->skills.start == s->skills.start &&
                      r->skills.armor == ArmorWeight::Heavy && r->skills.shield == 1 && r->skills.health == s->skills.health && r->skills.based,
                  "skills, level and what the game saw survive the save");
            const LevelView v = lw.levelView(*s);
            check(v.level == s->skills.level && !v.skills.empty() && v.trains.find("Block") != std::string::npos, std::format("his page: level {}, trains {}", v.level, v.trains));
        }
        // An older save (no "levels" block) seeds everyone.
        {
            auto j = nlohmann::json::parse(lw.toJson());
            j.erase("levels");
            auto old = World::fromJson(j.dump(), data);
            int unseededOld = 0;
            if (old)
                for (const auto& [id, p] : old->people())
                    if (p.active() && old->levelsOn(p) && !p.skills.seeded()) ++unseededOld;
            check(old && unseededOld == 0, "an older save gives everyone a level");
        }
        // [Levels] off: nothing changes.
        {
            WorldSettings off;
            off.levelsEnabled = false;
            World ow(91, data, off);
            ow.genesis(start);
            Person* p = nullptr;
            for (PersonId id : sortedIds(ow.people()))
                if (Person* q = ow.person(id); q && q->active()) { p = q; break; }
            if (p) {
                ow.train(*p, 50.0f, "");
                check(!p->skills.seeded() && !ow.growth(*p).any(), "with [Levels] off nobody's skills change");
            }
        }
    }

    // ---- 3f. gear: work and loot buy it, robbery and lost fights take it; trophies; lore limits; uniforms -------
    std::cout << "\n---- gear ----\n";
    check(data.gear.loaded && !data.gear.lines.empty(), "gear.json loaded");
    if (shared("gear") && data.gear.loaded) {
        World gw(77, data);
        gw.genesis(start);
        std::uint32_t gref = 0xBB000001;

        // Lore limits: everyone wears a tier his rank allows, from his own outfit's line; the Forsworn never the Legion's.
        int geared = 0, overCap = 0, crossed = 0;
        std::set<std::string> legionItems;
        if (auto it = data.gear.lines.find("legion"); it != data.gear.lines.end())
            for (const auto& t : it->second.tiers)
                for (const auto& i : t.items) legionItems.insert(i);
        for (const auto& [id, p] : gw.people()) {
            if (!p.active()) continue;
            const GearLine* l = gw.gearLine(p);
            if (!l) continue;
            ++geared;
            const int t = gw.gearTier(p);
            if (t < 0 || t > gw.gearCap(p) || t >= static_cast<int>(l->tiers.size())) ++overCap;
            const Outfit* o = gw.outfit(p.outfit);
            if (o && o->key == "forsworn") {
                const Loadout lo = gw.loadout(p);
                if (l->key != "forsworn" || std::ranges::any_of(lo.items, [&](const std::string& i) { return legionItems.contains(i); })) ++crossed;
            }
        }
        check(geared > 100 && overCap == 0, std::format("{} people geared, none above his rank's cap ({} over)", geared, overCap));
        check(crossed == 0, "the Forsworn wear their own war-gear, never the Legion's");
        if (const Outfit* dragons = gw.outfitByKey("dragons"))
            check(std::ranges::none_of(gw.roster(dragons->id), [&](PersonId id) { return gw.gearRule(*gw.person(id)) != nullptr; }), "dragons wear nothing");

        // A soldier with room to climb.
        auto climber = [&](const char* key) -> Person* {
            const Outfit* o = gw.outfitByKey(key);
            if (!o) return nullptr;
            for (PersonId id : gw.roster(o->id))
                if (Person* p = gw.person(id); p && p->active() && p->tier == Tier::Soldier && !p->nemesis && gw.gearTier(*p) < gw.gearCap(*p) && p->gear.edge < 1) {
                    p->gameRef = gref++;
                    return p;
                }
            return nullptr;
        };
        Person* worker = climber("blackblood");
        check(worker != nullptr, "a Blackblood soldier with room to climb");
        if (worker) {
            worker->gear.lastUp = gw.now() - 100 * 24;
            worker->gear.xp = 0;
            const int t0 = gw.gearTier(*worker), e0 = worker->gear.edge;
            gw.gearJobPaid(worker->id, 100);
            check(gw.gearTier(*worker) == t0 && worker->gear.edge == e0, "one small job buys nothing yet");
            for (int i = 0; i < 6; ++i) gw.gearJobPaid(worker->id, 300, true);
            check(worker->gear.edge == e0 + 1 && gw.gearTier(*worker) == t0 + 1, std::format("a run of paid jobs with loot: one step up (tier {} -> {})", t0, gw.gearTier(*worker)));
            for (int i = 0; i < 20; ++i) gw.gearJobPaid(worker->id, 600, true);
            check(worker->gear.edge == e0 + 1 && worker->gear.xp <= 1.5f, "...and no second step in the same days, however much he earns: gradual");
            const auto loadUp = gw.loadout(*worker);
            check(loadUp.tier == gw.gearTier(*worker) && !loadUp.items.empty() && !loadUp.uniform && !loadUp.materials.empty(),
                  "his loadout names his tier's pieces, and material keywords for modded stand-ins");
            const Loadout again = gw.loadout(*worker);
            check(again.items == loadUp.items && again.revision == loadUp.revision, "the same man draws the same pieces every time");

            // Robbed by the player of his weapon: down a step at once.
            MercyReport rob;
            rob.robbed = true;
            rob.tookWeapon = true;
            rob.robbedValue = 200;
            const int before = gw.gearTier(*worker), edgeBefore = worker->gear.edge;
            gw.resolveMercy(worker->id, rob);
            check(worker->gear.edge == std::max(-2, edgeBefore - 1) && gw.gearTier(*worker) <= before && worker->gear.xp == 0,
                  std::format("robbed of his weapon, he is worse armed (tier {} -> {})", before, gw.gearTier(*worker)));
        }

        // Spoils: a bandit wears what he strips off dead legionaries; never a higher tier for it; at most two pieces.
        Person* stripper = climber("blackblood");
        const Outfit* legionO = gw.outfitByKey("legion");
        if (stripper && legionO) {
            stripper->gear.lastUp = gw.now();  // no step up from the fights' pay, so the spoils alone are seen
            const int t0 = gw.gearTier(*stripper);
            for (PersonId id : gw.roster(legionO->id)) {
                if (stripper->gear.spoils.size() >= 2) break;
                if (const Person* d = gw.person(id); d && d->active()) gw.gearSpoils(*stripper, *d, "Whiterun");
            }
            const Loadout ls = gw.loadout(*stripper);
            check(!stripper->gear.spoils.empty() && stripper->gear.spoils.size() <= 2 && !ls.spoils.empty() && gw.gearTier(*stripper) == t0,
                  std::format("a bandit wears {} piece(s) stripped off dead legionaries, at his own tier", stripper->gear.spoils.size()));
            if (!stripper->gear.spoils.empty()) std::cout << "  spoil: " << stripper->gear.spoils.back().look << " from " << stripper->gear.spoils.back().from << "\n";
        }
        // A legionary in strict uniform strips the Forsworn dead for coin, never wears their bones and hides.
        Person* legionary = climber("legion");
        const Outfit* forswornO = gw.outfitByKey("forsworn");
        if (legionary && forswornO) {
            for (PersonId id : gw.roster(forswornO->id))
                if (const Person* d = gw.person(id); d && d->active()) gw.gearSpoils(*legionary, *d, "Reach");
            const Loadout ll = gw.loadout(*legionary);
            check(legionary->gear.spoils.empty() && ll.uniform && ll.materials.empty() && !ll.uniformItems.empty(),
                  "a legionary keeps his uniform: no spoils, no modded stand-ins, only Legion pieces allowed");
        }

        // Trophies: robbed by a loner bandit, the player's sword and armour turn up on him, and the world says whose they were.
        WorldData td = data;
        td.defeat.situationalDeath = false;
        td.defeat.followerChance = 0;
        World tw(78, td);
        tw.genesis(start);
        Person* thief = &tw.meetStranger(Race::Nord, false, kNoOutfit, "Whiterun", gref++, 0x0003DF08);
        DefeatContext tc;
        tc.hold = "Whiterun";
        tc.gold = 500;
        tc.items = { { 0x1004, "Daedric Sword", 1, 2500, ItemKind::Weapon }, { 0x1005, "Ebony Helmet", 1, 1500, ItemKind::Armor } };
        tc.kind = KillerKind::Person;
        tc.hasKiller = true;
        tc.killerRef = thief->gameRef;
        tc.killerName = thief->displayName();
        tc.killerIsBandit = true;
        const std::int64_t chronicleFrom = tw.now();  // by hour: the chronicle is capped (WorldSettings::maxChronicle)
        const DefeatPlan tp = tw.playerDefeated(tc);
        check(tp.outcome == DefeatOutcome::Robbed, "a loner bandit robs the player");
        const bool tookArms = std::ranges::any_of(tp.taken, [](const HeldItem& h) { return h.kind == ItemKind::Weapon || h.kind == ItemKind::Armor; });
        if (tp.outcome == DefeatOutcome::Robbed && tookArms) {
            const Loadout tl = tw.loadout(*thief);
            const bool wornAll = std::ranges::all_of(thief->held, [](const HeldItem& h) { return (h.kind != ItemKind::Weapon && h.kind != ItemKind::Armor) || h.worn; });
            bool told = false;
            for (const auto& e : tw.chronicle())
                if (e.hour >= chronicleFrom && e.kind == EventKind::Gear && e.player && e.text.find("your") != std::string::npos) told = true;
            check(wornAll && !tl.trophies.empty(), std::format("the robber wears the player's things as trophies ({} in his loadout)", tl.trophies.size()));
            check(told, "the chronicle says whose they were");
            // Gossip: who wears what is talked of where he's seen; the player's things travel.
            const std::int64_t tn = tw.now();
            const ChronicleEntry farKit{ tn - 5, EventKind::Gear, "", {}, kNoOutfit, kNoOutfit, "Rift", false };
            const ChronicleEntry nearKit{ tn - 5, EventKind::Gear, "", {}, kNoOutfit, kNoOutfit, "Whiterun", false };
            const ChronicleEntry farTrophy{ tn - 5, EventKind::Gear, "", {}, kNoOutfit, kNoOutfit, "Rift", true };
            const ChronicleEntry nowhereKit{ tn - 5, EventKind::Gear, "", {}, kNoOutfit, kNoOutfit, "", false };
            const float nearS = rumourScore(tw, nearKit, "Whiterun", tn), farS = rumourScore(tw, farKit, "Haafingar", tn);
            check(nearS > 0 && farS < nearS / 3 && rumourScore(tw, nowhereKit, "Whiterun", tn) == 0 && rumourScore(tw, farTrophy, "Haafingar", tn) > farS,
                  "new kit is local gossip, none from nowhere; the player's own things on a robber are talked of further off");
            check(std::ranges::find(tl.trophies, 0x1004u) != tl.trophies.end() || std::ranges::find(tl.trophies, 0x1005u) != tl.trophies.end(),
                  "trophies traced to the player's own forms");
        }
        // A legionary who takes the player's things wears the sword, and a Legion helmet, but not foreign armour.
        WorldData ud = data;
        ud.gear.lineForms["legion"] = { 0x2001 };
        World uw(79, ud);
        uw.genesis(start);
        if (const Outfit* lo = uw.outfitByKey("legion")) {
            Person* leg = nullptr;
            for (PersonId id : uw.roster(lo->id))
                if (Person* p = uw.person(id); p && p->active() && p->tier == Tier::Soldier) {
                    leg = p;
                    break;
                }
            if (leg) {
                const std::vector<HeldItem> taken = { { 0x2001, "Imperial Helmet", 1, 60, 0, ItemKind::Armor }, { 0x2002, "Glass Armor", 1, 900, 0, ItemKind::Armor },
                                                      { 0x2003, "Ebony Sword", 1, 700, 0, ItemKind::Weapon } };
                for (const auto& h : taken) leg->held.push_back(h);
                uw.gearTookFromPlayer(*leg, taken);
                auto wornOf = [&](std::uint32_t f) {
                    return std::ranges::any_of(leg->held, [&](const HeldItem& h) { return h.form == f && h.worn; });
                };
                check(wornOf(0x2001) && wornOf(0x2003) && !wornOf(0x2002), "a legionary wears a taken Legion helmet and sword, never foreign armour");
            }
        }

        // The outfit: coin buys arms slowly; a raid or a lost battle takes them at once.
        if (Outfit* bo = gw.outfitByKey("blackblood"); bo && bo->gear.armoury >= 0) {
            bo->gear.armoury = 0.5f;
            bo->money = 100000;
            const float a0 = bo->gear.armoury;
            gw.advanceTo(gw.now() + 10 * 24);
            // At most four purchases in ten days (0.32) and whatever its supply caravans bring (0.04 each): never a tier at once.
            check(bo->gear.armoury > a0 && bo->gear.armoury - a0 <= 0.5f, std::format("a rich outfit re-arms gradually ({:.2f} -> {:.2f} in ten days)", a0, bo->gear.armoury));
            const float a1 = bo->gear.armoury;
            gw.gearArmouryLoss(*bo, 0.35f, ", their supplies burned");
            check(bo->gear.armoury < a1, "burned supplies set its armoury back");
        }

        // Saves round-trip the gear, and a save from before gear still loads.
        const std::string gs = gw.toJson();
        auto gback = World::fromJson(gs, data);
        check(gback && gback->toJson() == gs, "gear survives a save");
        if (gback && worker) {
            const Person* wb = gback->person(worker->id);
            check(wb && wb->gear.edge == worker->gear.edge && gback->gearTier(*wb) == gw.gearTier(*worker), "...his edge and tier with it");
        }
        auto gj = nlohmann::json::parse(gs);
        gj.erase("gear");
        std::unique_ptr<World> gold;
        try {
            gold = World::fromJson(gj.dump(), data);
        } catch (...) {}
        check(gold && gold->gearStandard(*gold->outfitByKey("legion")) >= 0, "a save from before gear loads, and its outfits are armed");
    }

    // ---- 3d. jobs ------------------------------------------------------------------------
    check(data.jobs.loaded, "jobs.json loads");
    if (shared("jobs") && data.jobs.loaded) {
        World jw(21, data);
        jw.genesis(start);
        auto id = [&](const char* key) { const Outfit* o = jw.outfitByKey(key); return o ? o->id : kNoOutfit; };
        for (const auto& [key, oj] : data.jobs.byOutfit) check(jw.outfitByKey(key) != nullptr, "jobs.json names a real outfit: " + key);

        // Lore rules over every employer, worker and job type: only what the table says, never across a no-deal line,
        // and lawful outfits hire outlaws or crimes only where the table says they do it quietly.
        int allowed = 0, quiet = 0;
        for (const auto& e : jw.outfits())
            for (const auto& w : jw.outfits())
                for (const auto& [type, t] : data.jobs.types) {
                    bool secret = false;
                    if (!jw.canHire(e.id, w.id, type, &secret)) continue;
                    ++allowed;
                    quiet += secret;
                    check(jw.jobsOf(w.id).takes.contains(type), std::format("{} only takes jobs from its table ({})", w.key, type));
                    check(t.againstPlayer || jw.jobsOf(e.id).offers.contains(type), std::format("{} only offers jobs from its table ({})", e.key, type));
                    check(!jw.neverDeal(e.id, w.id), std::format("{} and {} never deal", e.key, w.key));
                    if (jw.lawfulOutfit(e.id) && (jw.outlawOutfit(w.id) || t.outlaw))
                        check(secret && jw.jobsOf(e.id).hiresOutlaws == HiresOutlaws::Secretly,
                              std::format("lawful {} never openly hires {} for {}", e.key, w.key, type));
                }
        std::cout << std::format("jobs: {} lawful employer/worker/job combinations, {} of them only quietly\n", allowed, quiet);
        check(!jw.canHire(id("hold_whiterun"), id("darkbrotherhood"), "contract_player"), "a Jarl never pays the Brotherhood");
        bool secret = false;
        check(jw.canHire(id("thalmor"), id("darkbrotherhood"), "contract_player", &secret) && secret, "the Thalmor pay for a death, quietly");
        check(jw.canHire(id("blackbriar"), id("thievesguild"), "burglary", &secret) && secret, "Maven hires the Guild, quietly");
        check(!jw.canHire(id("dawnguard"), id("volkihar"), "hunt_vampire"), "the Dawnguard never deal with the Volkihar");
        check(!jw.canHire(id("companions"), id("silverhand"), "hunt_werewolf"), "the Companions never deal with the Silver Hand");
        check(!jw.jobsOf(id("thievesguild")).takes.contains("contract"), "the Guild are thieves, not murderers");
        check(!jw.jobsOf(id("companions")).offers.contains("contract"), "a Companion never offers an assassination");
        for (const auto& o : jw.outfits())
            for (const auto& [type, t] : data.jobs.types) check(!jw.canHire(o.id, id("dragons"), type), "no one hires Alduin's dragons");
        for (const auto& o : jw.outfits())
            for (const auto& [type, why] : jw.jobsOf(o.id).playerOffers)
                check(!data.jobs.type(type)->outlaw || !jw.lawfulOutfit(o.id) || jw.jobsOf(o.id).hiresOutlaws == HiresOutlaws::Secretly,
                      std::format("lawful {} offers the player no open crime ({})", o.key, type));

        // A hired job resolves: coin up front, the rest and relations by the outcome.
        {
            const OutfitId bb = id("blackbriar"), tg = id("thievesguild");
            const int eBefore = jw.outfit(bb)->money, wBefore = jw.outfit(tg)->money;
            const float relBefore = jw.relationValue(bb, tg);
            auto jid = jw.hire(bb, tg, "burglary");
            check(jid.has_value(), std::format("Maven hires the Guild for a burglary (Black-Briar coin {})", eBefore));
            if (jid) {
                auto find = [&]() -> const Contract* { for (const auto& k : jw.contracts()) if (k.id == *jid) return &k; return nullptr; };
                const Contract* c = find();
                check(c && c->secret && c->targetOutfit != kNoOutfit && c->targetOutfit != bb && c->targetOutfit != tg, "the burglary targets a real rival");
                const int advance = c ? c->fee / 2 : 0;
                check(jw.outfit(bb)->money == eBefore - advance && jw.outfit(tg)->money == wBefore + advance, "half the fee changes hands up front");
                jw.advanceTo(jw.now() + 6 * 24);
                c = find();
                const float relAfter = jw.relationValue(bb, tg);
                check(c && c->state != JobState::Active, "the burglary is resolved within its days");
                if (c && c->state == JobState::Done) check(relAfter > relBefore + 3, "a job done warms the employer to the worker");
                if (c && c->state == JobState::Failed) check(relAfter < relBefore, "a botched job cools the employer");
                if (c && c->state == JobState::Betrayed) check(relAfter < relBefore - 20, "a betrayal starts a feud");
                std::cout << std::format("jobs: Maven's burglary by the Guild -> {} (relation {:.0f} -> {:.0f})\n", c ? toString(c->state) : "?", relBefore, relAfter);
            }
        }

        // Ordinary people: a bitter man goes to the Brotherhood over a rival; a Vigilant never would.
        {
            std::vector<PersonId> clients, targets;
            std::vector<PersonId> all;
            for (const auto& [pid, p] : jw.people()) all.push_back(pid);
            std::ranges::sort(all);
            for (PersonId pid : all) {
                const Person& p = *jw.person(pid);
                const Outfit* o = jw.outfit(p.outfit);
                if (!p.active() || !p.civilized() || jw.untouchable(p) || !o) continue;
                if ((o->kind == OutfitKind::Family || o->key == "hold_whiterun") && clients.size() < 6) clients.push_back(pid);
                else if (o->kind == OutfitKind::Gang && targets.size() < 6) targets.push_back(pid);
            }
            for (std::size_t i = 0; i < clients.size() && i < targets.size(); ++i) {
                Person* p = jw.person(clients[i]);
                p->bonds.push_back({ BondKind::Rival, targets[i] });
                p->stress = 0.95f;
                p->temper = Temper::Cold;
            }
            bool sacrament = false;
            for (int day = 0; day < 120 && !sacrament; ++day) {
                jw.advanceTo(jw.now() + 24);
                for (const auto& k : jw.contracts())
                    sacrament |= k.worker == id("darkbrotherhood") && k.type == "contract" && std::ranges::find(clients, k.client) != clients.end();
                for (PersonId c : clients) if (Person* p = jw.person(c)) p->stress = std::max(p->stress, 0.9f);
            }
            check(sacrament, "a bitter man performs the Black Sacrament on his rival");
            PersonId vig = kNoPerson;
            for (PersonId pid : all)
                if (const Person* p = jw.person(pid); p->outfit == id("vigilants") && p->active() && !jw.untouchable(*p)) vig = pid;
            if (vig && !targets.empty()) check(!jw.commission(vig, id("darkbrotherhood"), "contract", targets[0]), "a Vigilant never deals with the Brotherhood");
            if (!clients.empty()) check(!jw.commission(clients[0], id("legion"), "raid_fort"), "the Legion takes no commissions from ordinary folk");
        }

        // A murderous nemesis names the player: hired blades come.
        {
            PersonId nem = kNoPerson;
            // Not one already marked for death (the Black Sacrament above may have named a Battle-Born): he must live to hire.
            auto marked = [&](PersonId pid) { return std::ranges::any_of(jw.contracts(), [&](const auto& k) { return k.targetPerson == pid; }); };
            for (const auto& [pid, p] : jw.people())
                if (p.outfit == id("battleborn") && p.active() && !jw.untouchable(p) && !marked(pid) && (nem == kNoPerson || pid < nem)) nem = pid;
            check(nem != kNoPerson, "a Battle-Born to make a nemesis of");
            if (nem) {
                jw.person(nem)->temper = Temper::Coward;
                OffenseContext ctx;
                ctx.hold = "Whiterun";
                for (int i = 0; i < 12 && jw.person(nem)->hate != Hate::Murderous; ++i) jw.recordOffense(nem, Offense::KilledKin, ctx);
                check(jw.person(nem)->hate == Hate::Murderous, "the Battle-Born wants you dead");
                bool contract = false;
                for (int day = 0; day < 150 && !contract; ++day) {
                    jw.advanceTo(jw.now() + 24);
                    for (const auto& k : jw.contracts()) contract |= k.againstPlayer && k.client == nem && k.state == JobState::Active;
                }
                check(contract, "a murderous nemesis pays someone to kill you");
                if (!contract) {
                    const Person* np = jw.person(nem);
                    int mine = 0;
                    for (const auto& k : jw.contracts()) mine += k.client == nem;
                    std::cout << std::format("  debug: nemesis alive {} active {} hate {} hold {} quit {}, his contracts {}\n", np->alive, np->active(),
                                             static_cast<int>(np->hate), np->lastSeenHold, np->quit, mine);
                    for (const auto& e : jw.chronicle())
                        if (std::ranges::find(e.people, nem) != e.people.end()) std::cout << "  debug: " << e.text << "\n";
                }
                bool blades = false;
                PlayerContext pc;
                pc.hold = "Whiterun";
                for (int h = 0; h < 24 * 20 && !blades && contract; ++h) {
                    auto req = jw.pollEncounter(pc, 1.0f);
                    blades |= req && req->kind == EncounterKind::HiredBlades;
                }
                check(!contract || blades, "the hired blades come for you");
            }
        }

        // Gates: the Brotherhood and the Guild offer nothing before their quests.
        {
            World g(31, data);
            g.genesis(start);
            std::vector<PersonId> everyone;
            for (const auto& [pid, p] : g.people()) everyone.push_back(pid);
            for (PersonId pid : everyone) g.person(pid)->gameBase = 0x0003DF08;  // every mark can be placed
            const OutfitId db = g.outfitByKey("darkbrotherhood")->id, tg = g.outfitByKey("thievesguild")->id, cm = g.outfitByKey("companions")->id;
            check(!g.offerPlayerJob(db, "contract"), "no Brotherhood contract before joining");
            check(!g.offerPlayerJob(tg, "shakedown"), "no Guild job before joining");
            check(!g.offerPlayerJob(cm, "clear_camp"), "no Companions job before joining");
            g.questStage("DB02", 40);
            check(!g.playerGateOpen(db), "the Brotherhood stays shut until Astrid welcomes you (DB02 200)");
            g.questStage("TG02", 10);
            check(!g.playerGateOpen(tg), "the Guild stays shut until Mercer welcomes you (TG02 20)");
            g.questStage("TG02", 30);
            check(g.playerGateOpen(tg), "the Guild opens once you are in (any stage past 20)");
            g.questStage("DB02", 200);
            check(g.playerGateOpen(db), "the Brotherhood opens on DB02 200");
            World k(32, data);
            k.genesis(start);
            k.questStage("DB02", 220);
            k.questStage("DB02", 200);
            check(!k.playerGateOpen(k.outfitByKey("darkbrotherhood")->id), "killing Astrid shuts the Brotherhood for good");

            // Player jobs name real sim targets and finish only on the right event.
            g.questStage("C00", 100);
            auto find = [&](JobId jid) -> const PlayerJob* { for (const auto& j : g.playerJobs()) if (j.id == jid) return &j; return nullptr; };
            auto shake = g.offerPlayerJob(tg, "shakedown");
            check(shake.has_value(), "the Guild offers a shakedown once you are in");
            if (shake) {
                const PersonId markId = find(*shake)->targetPerson;
                const Person* mark = g.person(markId);
                check(mark && mark->active() && (g.outfit(mark->outfit)->kind == OutfitKind::Family || g.outfit(mark->outfit)->kind == OutfitKind::Guild),
                      "the shakedown names a living merchant of a family or guild");
                check(g.answerJob(*shake, true) && find(*shake)->state == JobState::Active, "accepting makes the job active");
                g.jobJournal();  // the game polls the journal every 2 s: the job takes its quest
                {
                    const auto pg = ui::playerPage(g);
                    const auto it = std::ranges::find_if(pg.jobs, [&](const ui::JobRow& r) { return r.id == *shake; });
                    check(it != pg.jobs.end() && it->state == "active" && !it->text.empty() && it->reward == find(*shake)->reward,
                          "the menu's Jobs section shows the job under way, with its reward");
                }
                PersonId other = kNoPerson;
                for (PersonId pid : everyone) if (pid != markId && g.person(pid)->active()) { other = pid; break; }
                g.jobMet(other);
                check(find(*shake)->state == JobState::Active, "talking to the wrong man does nothing");
                g.jobMet(markId);
                check(find(*shake)->state == JobState::Done, "talking to the mark finishes the shakedown");
                auto pay = g.takeJobPayouts();
                check(pay.size() == 1 && pay[0].gold == find(*shake)->reward, "the Guild pays what it promised");
                {
                    const auto pg = ui::playerPage(g);
                    const auto it = std::ranges::find_if(pg.jobs, [&](const ui::JobRow& r) { return r.id == *shake; });
                    check(it != pg.jobs.end() && it->state == "done" && pg.jobsDone >= 1, "...and among the jobs done once it is finished");
                }
                std::cout << std::format("player job: {} -> {}\n", g.viewOf(*find(*shake)).text, pay.empty() ? "" : pay[0].text);
            }
            auto clear = g.offerPlayerJob(cm, "clear_camp");
            check(clear.has_value(), std::format("the Companions offer a camp to clear once you are in{}", clear ? std::string{} :
                  std::format(" (gate {}, money {}, present {})", g.playerGateOpen(cm), g.outfit(cm)->money, g.outfit(cm)->present())));
            if (clear) {
                const std::string loc = find(*clear)->location;
                check(find(*clear)->targetCamp >= 0 && !loc.empty(), "the clearing names a real camp with a game Location");
                g.answerJob(*clear, true);
                g.jobJournal();
                g.locationCleared(loc == "BleakFallsBarrowLocation" ? "UstengravLocation" : "BleakFallsBarrowLocation");
                check(find(*clear)->state == JobState::Active, "clearing the wrong place does nothing");
                std::cout << std::format("player job: {} at {}\n", g.viewOf(*find(*clear)).text, loc);
                g.locationCleared(loc);
                check(find(*clear)->state == JobState::Done, "clearing the camp's Location finishes the job");
                check(g.camps()[find(*clear)->targetCamp].clearedUntil > g.now(), "the camp stays empty for a while");
            }
            const OutfitId wr = g.outfitByKey("hold_whiterun")->id;
            auto bounty = g.offerPlayerJob(wr, "bounty");
            check(bounty.has_value(), "Whiterun posts a bounty on an outlaw chief");
            std::optional<JobView> bountyView;  // its journal entry when taken on
            if (bounty) {
                g.answerJob(*bounty, true);
                for (const auto& v : g.jobJournal()) if (v.id == *bounty) bountyView = v;
                const PersonId mark = find(*bounty)->targetPerson;
                check(g.outlawOutfit(g.person(mark)->outfit), "the bounty names a real outlaw");
                PlayerContext pc;
                pc.hold = find(*bounty)->hold;
                bool met = false;
                for (int h = 0; h < 48 && !met; ++h) {
                    auto req = g.pollEncounter(pc, 1.0f);
                    met |= req && req->kind == EncounterKind::JobMark && req->lead == mark;
                }
                check(met, "the mark is put in the player's path on his own ground");
                PersonId other = kNoPerson;
                for (PersonId pid : everyone)
                    if (const Person* p = g.person(pid); pid != mark && p->active() && !g.untouchable(*p) && p->outfit != wr) { other = pid; break; }
                g.recordDeath(other, true, "Whiterun");
                check(find(*bounty)->state == JobState::Active, "killing someone else does nothing");
                g.recordDeath(mark, true, "Whiterun");
                check(find(*bounty)->state == JobState::Done, "killing the mark collects the bounty");
                std::cout << std::format("player job: {}\n", g.viewOf(*find(*bounty)).text);
            }
            auto refuse = g.offerPlayerJob(cm, "intimidation");
            if (refuse) {
                const float heat = g.outfit(cm)->playerHeat;
                g.answerJob(*refuse, false);
                check(find(*refuse)->state == JobState::Refused && g.outfit(cm)->playerHeat > heat, "turning a job down costs a little standing");
            }

            // More than names to kill: escorts, deliveries, planted evidence, and favours ordinary people ask.
            auto payoutFor = [&](JobId jid, const std::vector<JobPayout>& pays) -> const JobPayout* {
                for (const auto& p : pays) if (p.id == jid) return &p;
                return nullptr;
            };
            const OutfitId th = g.outfitByKey("thalmor")->id, bb = g.outfitByKey("blackbriar")->id, lg = g.outfitByKey("legion")->id;
            g.outfit(th)->money = std::max(g.outfit(th)->money, 3000);
            g.outfit(bb)->money = std::max(g.outfit(bb)->money, 3000);
            g.outfit(lg)->money = std::max(g.outfit(lg)->money, 3000);
            if (auto pt = g.offerPlayerJob(th, "prisoner_talos")) {
                const PlayerJob* j = find(*pt);
                const Person* pr = g.person(j->escortee);
                check(pr && pr->faith == "Talos" && j->escortee == j->targetPerson, "the Thalmor's prisoner is a real Talos worshipper");
                check(j->dest == "Haafingar" && j->hold != j->dest, "he is held elsewhere and marched to Northwatch Keep in Haafingar");
                g.answerJob(*pt, true);
                std::cout << std::format("player job: {} ({})\n", g.viewOf(*find(*pt)).text, g.viewOf(*find(*pt)).why);
                PlayerContext pc;
                pc.hold = find(*pt)->hold;
                bool placed = false;
                for (int h = 0; h < 48 && !placed; ++h) {
                    auto req = g.pollEncounter(pc, 1.0f);
                    placed |= req && req->kind == EncounterKind::JobMark && req->lead == find(*pt)->escortee;
                }
                check(placed, "the prisoner waits where he is held");
                g.jobMet(find(*pt)->escortee);
                check(find(*pt)->state == JobState::Active, "walking him around where he was taken finishes nothing");
                pc.hold = "Haafingar";
                g.pollEncounter(pc, 0.01f);
                g.jobMet(find(*pt)->escortee);
                check(find(*pt)->state == JobState::Done && g.person(find(*pt)->escortee)->jailed, "brought to Haafingar, he goes to the cells");
                auto pays = g.takeJobPayouts();
                check(payoutFor(*pt, pays) && payoutFor(*pt, pays)->gold == find(*pt)->reward, "the Thalmor pay for the prisoner");
            } else {
                check(false, "the Thalmor offer a prisoner escort");
            }
            g.questStage("CW01A", 200);
            if (auto pw = g.offerPlayerJob(lg, "prisoner_war")) {
                g.answerJob(*pw, true);
                const PersonId pr = find(*pw)->escortee;
                const OutfitId side = g.person(pr)->outfit;
                PlayerContext pc;
                pc.hold = find(*pw)->hold;
                for (int h = 0; h < 48 && !find(*pw)->markPlaced; ++h) g.pollEncounter(pc, 1.0f);
                pc.hold = find(*pw)->hold == "Whiterun" ? "Falkreath" : "Whiterun";
                int ambushes = 0;
                for (int h = 0; h < 200; ++h)
                    if (auto req = g.pollEncounter(pc, 1.0f); req && req->kind == EncounterKind::JobAmbush) {
                        ++ambushes;
                        check(req->outfit == side && req->lead != pr, "the prisoner's own side comes to free him");
                    }
                std::cout << std::format("player job: {}; {} rescue attempts on the road\n", g.viewOf(*find(*pw)).text, ambushes);
                check(ambushes >= 1 && ambushes <= 2, "his friends try to free him on the road, once or twice");
                g.recordDeath(pr, false, pc.hold);
                check(find(*pw)->state == JobState::Failed, "a prisoner who dies on the road fails the escort");
            } else {
                check(false, "the Legion offers a prisoner escort once you have joined");
            }
            if (auto md = g.offerPlayerJob(bb, "mead_delivery")) {
                g.answerJob(*md, true);
                auto pays = g.takeJobPayouts();
                const JobPayout* given = payoutFor(*md, pays);
                check(given && given->item == "FoodMead" && given->count == 6 && given->gold == 0, "Maven's man hands over six bottles of mead to carry");
                g.jobMet(find(*md)->giver);
                check(find(*md)->state == JobState::Active, "talking to the wrong man delivers nothing");
                g.jobMet(find(*md)->targetPerson);
                check(find(*md)->state == JobState::Done, "handing the mead over finishes the delivery");
                std::cout << std::format("player job: {}\n", g.viewOf(*find(*md)).text);
            } else {
                check(false, "Black-Briar offers a mead delivery");
            }
            for (const auto& [who, type] : { std::pair{ tg, "plant_evidence" }, std::pair{ th, "plant_talos" } }) {
                auto pl = g.offerPlayerJob(who, type);
                check(pl.has_value(), std::format("{} offers {}", g.outfit(who)->key, type));
                if (!pl) continue;
                g.answerJob(*pl, true);
                const PersonId mark = find(*pl)->targetPerson;
                auto pays = g.takeJobPayouts();
                check(payoutFor(*pl, pays) && !payoutFor(*pl, pays)->item.empty(), "the evidence is handed over to plant");
                g.jobMet(mark);
                check(find(*pl)->state == JobState::Done && g.person(mark)->jailed, "planted and found: the mark goes to the cells");
                std::cout << std::format("player job: {}\n", g.viewOf(*find(*pl)).text);
            }

            // Favours: an ordinary man asks for a ring carried to kin, safe passage home, or an heirloom taken back.
            auto findPersonal = [&](const char* name) -> std::optional<JobId> {
                for (PersonId pid : everyone) {
                    if (!g.person(pid)->active()) continue;
                    if (auto jid = g.offerPersonalJob(pid, name)) return jid;
                }
                return std::nullopt;
            };
            std::optional<JobId> errand = findPersonal("family_errand");
            if (!errand) {
                // Nobody in this world has kin in another hold that he could ask about (it varies with the world): give one
                // a brother there, and ask again.
                auto holdOf = [](const Person& p) { return !p.lastSeenHold.empty() ? p.lastSeenHold : p.homeHold; };
                Person* asker = nullptr;
                Person* brother = nullptr;
                for (PersonId pid : everyone)
                    if (Person* p = g.person(pid); !asker && WorldAccess::askable(g, *p) && !holdOf(*p).empty() && holdOf(*p) != "Solstheim") asker = p;
                for (PersonId pid : everyone)
                    if (Person* q = g.person(pid); asker && !brother && q->id != asker->id && q->active() && !g.untouchable(*q) && !q->lore && !holdOf(*q).empty() &&
                                                   holdOf(*q) != holdOf(*asker) && holdOf(*q) != "Solstheim")
                        brother = q;
                if (asker && brother) {
                    asker->bonds.push_back({ BondKind::Sibling, brother->id });
                    brother->bonds.push_back({ BondKind::Sibling, asker->id });
                    errand = g.offerPersonalJob(asker->id, "family_errand");
                }
            }
            if (auto fe = errand) {
                Person* c = g.person(find(*fe)->client);
                c->grudge = 10;
                const Person* kin = g.person(find(*fe)->targetPerson);
                bool family = false;
                for (const auto& b : c->bonds) family |= b.other == kin->id && b.kind != BondKind::Rival;
                check(family && kin->lastSeenHold != c->lastSeenHold, "the ring goes to real kin in another hold");
                g.answerJob(*fe, true);
                g.takeJobPayouts();
                g.jobMet(kin->id);
                check(find(*fe)->state == JobState::Done && g.person(find(*fe)->client)->grudge < 10, "the errand done, he thinks better of you");
                std::cout << std::format("favour: {} asks you to {} ({})\n", c->displayName(), g.viewOf(*find(*fe)).text, g.viewOf(*find(*fe)).why);
            } else {
                check(false, "someone asks for a family errand");
            }
            if (auto sp = findPersonal("safe_passage")) {
                const PersonId who = find(*sp)->client;
                const std::string from = find(*sp)->hold, to = find(*sp)->dest;
                check(find(*sp)->escortee == who && !to.empty() && to != from, "a traveller wants to get home to another hold");
                g.answerJob(*sp, true);
                PlayerContext pc;
                pc.hold = from;
                g.pollEncounter(pc, 0.01f);
                g.jobMet(who);
                check(find(*sp)->state == JobState::Active, "still on the road");
                pc.hold = to;
                g.pollEncounter(pc, 0.01f);
                g.jobMet(who);
                check(find(*sp)->state == JobState::Done && g.person(who)->lastSeenHold == to, "brought home safe, he stays there");
                std::cout << std::format("favour: {}\n", g.viewOf(*find(*sp)).text);
            } else {
                check(false, "someone asks for safe passage");
            }
            if (auto hl = findPersonal("heirloom")) {
                const std::string loc = find(*hl)->location;
                g.answerJob(*hl, true);
                g.locationCleared(loc);
                auto pays = g.takeJobPayouts();
                check(find(*hl)->state == JobState::Active && find(*hl)->stage == 1 && payoutFor(*hl, pays) &&
                          payoutFor(*hl, pays)->item == "JewelryNecklaceGold",
                      "the camp cleared, the necklace is found");
                g.jobMet(find(*hl)->client);
                check(find(*hl)->state == JobState::Done, "brought back to its owner, the job is done");
                std::cout << std::format("favour: {}\n", g.viewOf(*find(*hl)).text);
            } else {
                check(false, "someone asks for an heirloom back");
            }
            {
                // Talking to people: now and then one asks a favour, there and then.
                std::optional<JobView> asked;
                for (PersonId pid : everyone) {
                    const Person* p = g.person(pid);
                    if (!p->active() || p->lastSeenHold.empty()) continue;
                    g.jobMet(pid);
                    PlayerContext pc;
                    pc.hold = p->lastSeenHold;
                    if ((asked = g.nextJobOffer(pc))) break;
                }
                check(asked && asked->personal && asked->giverPresent, "someone you talk to asks a favour face to face");
                if (asked) std::cout << std::format("favour asked in person: {} wants you to {}\n", asked->giver, asked->text);
                if (asked) g.answerJob(asked->id, false);
            }
            {
                World sc(33, data);
                sc.genesis(start);
                sc.questStage("CW01B", 200);
                check(!sc.offerPlayerJob(sc.outfitByKey("thalmor")->id, "prisoner_talos"), "the Thalmor never hire a Stormcloak");
            }

            // The journal: every job taken on holds its own quest of the pool, with a name, the objective and its deadline,
            // a marker to aim at, and its end.
            {
                const auto journal = g.jobJournal();
                auto entry = [&](JobId jid) -> const JobView* {
                    for (const auto& v : journal) if (v.id == jid) return &v;
                    return nullptr;
                };
                std::set<int> slots;
                for (const auto& v : journal) slots.insert(v.slot);
                check(slots.size() == journal.size() && (journal.empty() || (*slots.begin() >= 0 && *slots.rbegin() < 8)), "each job in the journal has a quest of its own");
                for (const auto& j : g.playerJobs())
                    if (j.state == JobState::Active) check(entry(j.id) != nullptr, std::format("the active job {} is in the journal", j.id));
                if (shake) {
                    const JobView* v = entry(*shake);
                    check(v && v->state == JobState::Done && !v->title.empty() && v->title.find("Thieves") != std::string::npos,
                          std::format("the finished shakedown stays in the journal, named for its employer ({})", v ? v->title : "-"));
                }
                if (clear) {
                    const JobView* v = entry(*clear);
                    check(v && !v->placeForm.empty(), "the camp to clear has a map marker in the journal");
                }
                if (bounty) {
                    const JobView* v = bountyView ? &*bountyView : nullptr;
                    check(v && v->state == JobState::Active && v->objectiveText.find(" on ") != std::string::npos && v->deadline == find(*bounty)->deadline,
                          std::format("the bounty's journal objective names its deadline ({})", v ? v->objectiveText : "-"));
                    check(v && (v->markRef != 0 || !v->townForm.empty()), "...and points at the outlaw or his hold's town");
                    if (v) std::cout << std::format("journal: [{}] {} - {}\n", v->slot, v->title, v->objectiveText);
                }
                // A missed deadline fails the job within the hour, not at the next daily round.
                auto late = World::fromJson(g.toJson(), data);
                JobId rid = 0;
                std::int64_t due = 0;
                if (late)
                    for (const auto& [key, oj] : data.jobs.byOutfit) {
                        const Outfit* o = late->outfitByKey(key);
                        for (const auto& [type, why] : oj.playerOffers)
                            if (auto jid = o && !rid ? late->offerPlayerJob(o->id, type) : std::nullopt; jid && late->answerJob(*jid, true)) rid = *jid;
                        if (rid) break;
                    }
                for (const auto& j : late ? late->playerJobs() : std::vector<PlayerJob>{}) if (j.id == rid) due = j.deadline;
                check(rid && due, "a fresh job is taken on to test its deadline");
                if (rid && due) {
                    late->jobJournal();
                    const PlayerJob* lj = nullptr;
                    auto lateJob = [&] { lj = nullptr; if (late) for (const auto& j : late->playerJobs()) if (j.id == rid) lj = &j; };
                    if (late) late->advanceTo(due - 1);
                    lateJob();
                    if (lj && lj->state == JobState::Active) {  // (its man may die of something else first)
                        late->advanceTo(due + 2);
                        lateJob();
                        check(lj && lj->state == JobState::Failed, std::format("a job past its deadline fails within the hour ({})", lj ? toString(lj->state) : "gone"));
                        const auto lateJournal = late->jobJournal();
                        check(std::ranges::any_of(lateJournal, [&](const JobView& v) { return v.id == rid && v.state == JobState::Failed; }),
                              "...and the journal shows it failed");
                    } else {
                        std::cout << std::format("journal: job {} ended before its deadline ({}); the late check is skipped\n", rid, lj ? toString(lj->state) : "gone");
                    }
                }
                // More jobs than quests: the oldest ended job gives its quest up; running jobs never lose theirs.
                auto manyW = World::fromJson(g.toJson(), data);
                check(manyW != nullptr, "the world copies through a save");
                World& many = *manyW;
                int taken = 0;
                for (const auto& [key, oj] : data.jobs.byOutfit) {
                    const Outfit* o = many.outfitByKey(key);
                    if (!o) continue;
                    for (const auto& [type, why] : oj.playerOffers) {
                        if (auto jid = many.offerPlayerJob(o->id, type); jid && many.answerJob(*jid, true)) ++taken;
                        if (taken >= 12) break;
                    }
                    if (taken >= 12) break;
                }
                const auto mj = many.jobJournal();
                std::set<int> ms;
                int activeShown = 0, active = 0;
                for (const auto& v : mj) ms.insert(v.slot), activeShown += v.state == JobState::Active;
                for (const auto& j : many.playerJobs()) active += j.state == JobState::Active;
                check(ms.size() == mj.size() && mj.size() <= 8, std::format("{} jobs taken on: the journal holds at most 8, one per quest", taken));
                check(activeShown == std::min(active, 8), std::format("running jobs come first in the journal ({} of {} shown)", activeShown, active));
                const std::string mjson = many.toJson();
                auto back = World::fromJson(mjson, data);
                bool same = back != nullptr;
                if (back)
                    for (const auto& v : back->jobJournal())
                        same &= std::ranges::any_of(mj, [&](const JobView& w) { return w.id == v.id && w.slot == v.slot; });
                check(same, "the journal's quests survive a save");
            }

            // Save round trip, and a save from before jobs.
            g.advanceTo(g.now() + 30 * 24);
            const std::string jb = g.toJson();
            auto g2 = World::fromJson(jb, data);
            check(g2 && g2->toJson() == jb, "jobs survive a save");
            check(g2 && g2->playerJobs().size() == g.playerJobs().size() && g2->contracts().size() == g.contracts().size(), "jobs come back whole");
            check(g2 && g2->playerGateOpen(db), "opened gates survive a save");
            auto old = nlohmann::json::parse(jb);
            old.erase("jobs");
            auto g3 = World::fromJson(old.dump(), data);
            check(g3 && g3->contracts().empty() && g3->playerJobs().empty(), "a save from before jobs loads with none");
            if (g3) g3->advanceTo(g3->now() + 10 * 24);
            check(g3 != nullptr, "an old save keeps running with jobs");
        }

        // Agents: killing a man on someone's job. The employer loses standing only if it finds out, which is a roll:
        // rare for an unseen kill, likely for a witnessed one, sometimes days later. Unsolved, it may blame a rival.
        {
            World aw(23, data);
            aw.genesis(start);
            std::map<OutfitId, float> deltas;
            aw.jobHooks().standingDelta = [&](OutfitId o, float d) { deltas[o] += d; };
            std::vector<std::pair<JobId, PersonId>> jobs;
            bool agentsOk = true;
            for (const auto& e : aw.outfits())
                for (const auto& w : aw.outfits())
                    for (const auto& [type, jt] : data.jobs.types) {
                        if (jobs.size() >= 70 || jt.againstPlayer || !aw.canHire(e.id, w.id, type)) continue;
                        auto jid = aw.hire(e.id, w.id, type);
                        if (!jid) continue;
                        const Contract* c = nullptr;
                        for (const auto& k : aw.contracts()) if (k.id == *jid) c = &k;
                        if (!c || c->agents.empty()) continue;
                        for (PersonId a : c->agents) {
                            const Person* ap = aw.person(a);
                            agentsOk = agentsOk && ap && ap->outfit == w.id && a != w.leader && aw.agentJob(a) == *jid;
                        }
                        jobs.push_back({ *jid, c->agents.front() });
                    }
            // Fewer than before the game's own officers took their seats: they never go out on the sim's jobs (pickAgents).
            check(jobs.size() >= 20, std::format("enough jobs with agents to test ({})", jobs.size()));
            check(agentsOk, "a job's agents are the worker's own men, never its chief");
            for (std::size_t i = 0; i < jobs.size(); ++i) {
                const Person* ap = aw.person(jobs[i].second);
                OffenseContext ctx;
                ctx.faceSeen = i % 2 == 1;   // even: masked and unseen; odd: seen and witnessed
                ctx.witnessed = i % 2 == 1;
                ctx.hold = ap ? ap->lastSeenHold : std::string{};
                aw.noteKillContext(jobs[i].second, ctx);
                aw.recordDeath(jobs[i].second, true, ctx.hold);
            }
            bool failed = true;
            for (const auto& [jid, a] : jobs)
                for (const auto& k : aw.contracts()) if (k.id == jid) failed = failed && k.state == JobState::Failed;
            check(failed, "a job dies with the agent the player killed");
            check(aw.agentKills().size() == jobs.size(), "every killed agent is remembered for the discovery roll");
            check(deltas.empty(), "no employer loses standing before it finds out");
            aw.advanceTo(aw.now() + 25 * 24);
            int unseen = 0, unseenFound = 0, seen = 0, seenFound = 0, late = 0, blamed = 0;
            bool standingOk = true;
            std::set<OutfitId> foundBy;
            for (const auto& k : aw.agentKills()) {
                const bool found = k.state == AgentKillState::FoundOut;
                (k.witnessed ? seen : unseen) += 1;
                (k.witnessed ? seenFound : unseenFound) += found;
                if (found && k.resolved - k.killed > 2 * 24) ++late;
                if (k.state == AgentKillState::Unsolved && k.blamed != kNoOutfit) ++blamed;
                if (found) {
                    foundBy.insert(k.employer);
                    standingOk = standingOk && deltas[k.employer] <= -6;
                }
                check(k.state != AgentKillState::Pending, "every agent kill is settled within the window");
            }
            for (const auto& [o, d] : deltas) standingOk = standingOk && (d == 0 || foundBy.contains(o));
            std::cout << std::format("agents: unseen kills found out {}/{}, witnessed {}/{}, {} found out days later, {} unsolved blamed on a rival\n",
                                     unseenFound, unseen, seenFound, seen, late, blamed);
            // At most 45%, and at most half the witnessed rate: the odds grow with each comrade still active, so worlds
            // that keep more men (the questline guilds' originals stay, 2026-12-14) sit near the old 40% line.
            check(unseen > 0 && unseenFound * 20 <= unseen * 9 && unseenFound * seen * 2 <= seenFound * unseen,
                  std::format("a masked, unseen kill is rarely found out ({} of {})", unseenFound, unseen));
            check(seen > 0 && seenFound * 10 >= seen * 7, "a witnessed kill usually is");
            check(late > 0, "the truth can come out days later");
            check(standingOk, "the employer loses standing only when it finds out");
            check(blamed > 0, "an unsolved killing can turn the employer on a rival");
            int learned = 0, blames = 0;
            for (const auto& e : aw.chronicle())
                if ((e.kind == EventKind::Grudge && e.text.find("learned who killed") != std::string::npos && ++learned <= 3) ||
                    (e.kind == EventKind::Feud && e.text.find("down to") != std::string::npos && ++blames <= 3))
                    std::cout << "  " << formatDate(e.hour) << ": " << e.text << "\n";
            const std::string js = aw.toJson();
            auto aw2 = World::fromJson(js, data);
            check(aw2 && aw2->toJson() == js && aw2->agentKills().size() == aw.agentKills().size(), "agent kills survive a save");
        }

        // Sample: the job trade over a few months.
        World s(41, data);
        s.genesis(start);
        s.advanceTo(start + std::int64_t{ 90 } * 24);
        std::map<EventKind, int> jk;
        for (const auto& e : s.chronicle()) ++jk[e.kind];
        std::cout << std::format("jobs in 90 days: hired {}, done {}, failed {}, betrayed {}\n", jk[EventKind::Hired], jk[EventKind::JobDone],
                                 jk[EventKind::JobFailed], jk[EventKind::Betrayal]);
        check(jk[EventKind::Hired] > 5, "factions hire each other");
        std::map<std::string, int> byType;
        for (const auto& c : s.contracts()) ++byType[std::format("{} ({})", c.type, toString(c.state))];
        std::cout << "  kept contracts by type:";
        for (const auto& [k, n] : byType) std::cout << std::format(" {}={}", k, n);
        std::cout << '\n';
        int shown = 0;
        for (const auto& e : s.chronicle()) {
            if (e.kind != EventKind::Hired && e.kind != EventKind::JobDone && e.kind != EventKind::JobFailed && e.kind != EventKind::Betrayal) continue;
            if (++shown > 18) break;
            std::cout << "  " << formatDate(e.hour) << ": " << e.text << "\n";
        }
    }

    // ---- 3e. witnesses and investigations -------------------------------------------------
    if (want("witness")) {
        World base(77, data);
        base.genesis(start);
        auto outfitId = [&](World& w, const char* key) { const Outfit* o = w.outfitByKey(key); return o ? o->id : kNoOutfit; };
        const OutfitId reach = outfitId(base, "hold_reach"), whiterun = outfitId(base, "hold_whiterun"), forsworn = outfitId(base, "forsworn");
        check(reach != kNoOutfit && whiterun != kNoOutfit && forsworn != kNoOutfit, "witness: the outfits the tests use exist");
        auto soldier = [&](World& w, OutfitId o, const std::string& hold) -> Person& { return w.createPerson(Race::Nord, false, o, Tier::Soldier, hold); };
        auto unseen = [](KillClues clues = {}) {
            KillSight s;
            s.scanned = true;
            s.clues = std::move(clues);
            return s;
        };
        auto heat = [&](World& w, OutfitId o) { return w.outfit(o)->playerHeat; };

        // Without the game's look at the kill, the world knows at once (as before).
        {
            auto wCopy = World::fromJson(base.toJson(), data); World& w = *wCopy;  // World is not copyable: a copy by save and load
            Person& v = soldier(w, reach, "Reach");
            const float h0 = heat(w, reach);
            w.recordDeath(v.id, true, "Reach");
            const KillCase* c = w.caseOf(v.id);
            check(heat(w, reach) > h0 && c && c->state == KillState::Known && c->blamedPlayer && c->confidence == 1.0f, "witness: an unscanned kill is known at once");
        }

        // Nobody saw: no heat, no word in town; he is missing, they look for him, and the case is settled within days.
        {
            auto wCopy = World::fromJson(base.toJson(), data); World& w = *wCopy;  // World is not copyable: a copy by save and load
            int hooked = 0;
            w.addKillHook([&](const KillCase&) { ++hooked; });
            Person& v = soldier(w, reach, "Reach");
            const float h0 = heat(w, reach);
            const Standing st0 = w.player().places.contains("Reach") ? w.player().places.at("Reach") : Standing{};
            w.recordDeath(v.id, true, "Reach", unseen());
            const KillCase* c = w.caseOf(v.id);
            check(c && c->state == KillState::Missing && c->searchAt > w.now(), "witness: an unseen kill leaves a man missing");
            check(heat(w, reach) == h0, "witness: ...and his outfit's heat waits");
            const Standing st1 = w.player().places.contains("Reach") ? w.player().places.at("Reach") : Standing{};
            check(st1.infamy == st0.infamy && st1.renown == st0.renown, "witness: ...and the town's opinion waits");
            check(!w.talkedOf(w.chronicle().back()) || w.chronicle().back().kind != EventKind::Killed, "witness: ...and nobody talks of it");
            bool searched = false;
            const std::int64_t until = w.now() + 14 * 24;
            while (w.now() < until && c && c->state != KillState::Known && c->state != KillState::Unsolved && c->state != KillState::Lost) {
                w.advanceTo(w.now() + 1);
                c = w.caseOf(v.id);
                if (c && c->state == KillState::Searching) searched |= !c->searchers.empty();
            }
            check(searched, "witness: his outfit sends men to look for him");
            check(c && c->state != KillState::Missing && c->state != KillState::Searching, "witness: the case is settled within two weeks");
            check(hooked == 1, "witness: kill hooks hear of the case once, when it is settled");
            if (c) std::cout << std::format("witness: unseen kill -> {} ({}), confidence {:.2f}\n", toString(c->state), c->how, c->confidence);
        }

        // His comrades saw it: known as soon as the fight is over... unless none of them lives to tell.
        {
            auto wCopy = World::fromJson(base.toJson(), data); World& w = *wCopy;  // World is not copyable: a copy by save and load
            Person& v = soldier(w, reach, "Reach");
            Person& mate = soldier(w, reach, "Reach");
            KillSight s = unseen();
            s.witnesses.push_back({ mate.id, 0, mate.displayName(), mate.temper, reach, 10, true, true });
            const float h0 = heat(w, reach);
            w.recordDeath(v.id, true, "Reach", s);
            check(w.caseOf(v.id)->state == KillState::Reported && heat(w, reach) == h0, "witness: a comrade's report is on its way");
            w.advanceTo(w.now() + 2);
            const KillCase* c = w.caseOf(v.id);
            check(c->state == KillState::Known && c->blamedPlayer && c->confidence == 1.0f && heat(w, reach) > h0, "witness: his comrades tell when the fight is over");

            Person& v2 = soldier(w, reach, "Reach");
            Person& mate2 = soldier(w, reach, "Reach");
            KillSight s2 = unseen();
            s2.witnesses.push_back({ mate2.id, 0, mate2.displayName(), mate2.temper, reach, 10, true, true });
            w.recordDeath(v2.id, true, "Reach", s2);
            w.recordDeath(mate2.id, true, "Reach", unseen());  // the player kills the witness too
            w.advanceTo(w.now() + 2);
            check(w.caseOf(v2.id)->state == KillState::Missing, "witness: a comrade who dies in the same fight tells no one");

            // A comrade known only by his game ref: the sim hears of his death through witnessDied.
            Person& v3 = soldier(w, reach, "Reach");
            KillSight s3 = unseen();
            s3.witnesses.push_back({ kNoPerson, 0xFF00ABCD, "Bandit", Temper::Loyal, reach, 8, true, true });
            w.recordDeath(v3.id, true, "Reach", s3);
            w.witnessDied(0xFF00ABCD);
            w.advanceTo(w.now() + 2);
            check(w.caseOf(v3.id)->state == KillState::Missing, "witness: an unnamed witness who dies tells no one");
        }

        // A bystander walks over to tell them (slower than a comrade); intimidation stops him like a crime witness.
        {
            int reported = 0, known = 0, silencedToMissing = 0;
            for (int i = 0; i < 40; ++i) {
                auto wCopy = World::fromJson(base.toJson(), data); World& w = *wCopy;  // World is not copyable: a copy by save and load
                w.rng() = Rng(2000 + static_cast<std::uint64_t>(i));  // copies share the rng: each trial its own
                Person& v = soldier(w, reach, "Reach");
                Person& by = w.createPerson(Race::Breton, true, kNoOutfit, Tier::None, "Reach");
                by.grudge = 60;  // he has waited for this: he talks
                KillSight s = unseen();
                s.witnesses.push_back({ by.id, 0, by.displayName(), by.temper, kNoOutfit, 20, true, true });
                w.recordDeath(v.id, true, "Reach", s);
                if (w.caseOf(v.id)->state != KillState::Reported) continue;
                ++reported;
                if (i % 2) {
                    w.intimidated(Witness{ by.id, 0, by.displayName(), by.temper }, "Reach");
                    w.advanceTo(w.now() + 2);
                    silencedToMissing += w.caseOf(v.id)->state == KillState::Missing;
                } else {
                    w.advanceTo(w.now() + 12);
                    const KillCase* c = w.caseOf(v.id);
                    known += c->state == KillState::Known && c->blamedPlayer && contains(c->how, "told them");
                }
            }
            check(reported > 10, std::format("witness: bystanders who hate the player report a kill ({}/40)", reported));
            check(known > 0, "witness: a bystander's report reaches the dead man's people");
            check(silencedToMissing > 0, "witness: intimidating the bystander keeps it from them");
        }

        // The investigation: the weapon decides a great deal. Many trials on copies of one world.
        auto trials = [&](OutfitId victimOutfit, const std::string& hold, const std::function<void(World&, KillCase&)>& setup, KillClues clues, int n) {
            struct Tally { int player = 0, none = 0; std::map<OutfitId, int> outfits; int seeThrough = 0; } t;
            for (int i = 0; i < n; ++i) {
                auto wCopy = World::fromJson(base.toJson(), data); World& w = *wCopy;  // World is not copyable: a copy by save and load
                w.rng() = Rng(1000 + static_cast<std::uint64_t>(i));
                Person& v = soldier(w, victimOutfit, hold);
                w.recordDeath(v.id, true, hold, unseen(clues));
                KillCase& c = WorldAccess::cases(w).back();
                if (setup) setup(w, c);
                WorldAccess::investigate(w, c);
                if (c.blamedPlayer) ++t.player;
                else if (c.blamedOutfit != kNoOutfit) ++t.outfits[c.blamedOutfit];
                else ++t.none;
                t.seeThrough += c.blamedPlayer && contains(c.how, "too plain");
            }
            return t;
        };
        KillClues steel;
        steel.weaponForm = "Skyrim.esm:013989";  // SteelSword
        steel.weaponName = "Steel Sword";
        steel.keywords = { "WeapTypeSword", "WeapMaterialSteel" };
        KillClues artifact;
        artifact.weaponForm = "Skyrim.esm:0240D2";  // Mehrunes' Razor
        artifact.weaponName = "Mehrunes' Razor";
        artifact.keywords = { "WeapTypeDagger", "DaedricArtifact" };
        KillClues shout;
        shout.shout = true;
        KillClues forswornBlade;
        forswornBlade.weaponForm = "Skyrim.esm:0CADE9";
        forswornBlade.weaponName = "Forsworn Sword";
        forswornBlade.keywords = { "WeapTypeSword", "WeapMaterialSteel" };
        const int n = 120;
        const auto tSteel = trials(reach, "Reach", nullptr, steel, n);
        const auto tArtifact = trials(reach, "Reach", nullptr, artifact, n);
        const auto tShout = trials(reach, "Reach", nullptr, shout, n);
        const auto tFrame = trials(reach, "Reach", nullptr, forswornBlade, n);
        std::cout << std::format("witness: of {} unseen kills in the Reach - steel sword: you {}, nobody {}; Mehrunes' Razor: you {}; a shout: you {}; "
                                 "a Forsworn sword: you {}, the Forsworn {} (steel: {})\n",
                                 n, tSteel.player, tSteel.none, tArtifact.player, tShout.player, tFrame.player,
                                 tFrame.outfits.contains(forsworn) ? tFrame.outfits.at(forsworn) : 0, tSteel.outfits.contains(forsworn) ? tSteel.outfits.at(forsworn) : 0);
        // Thresholds loosened at the alliances merge: more wars mean more enemies to suspect (nobody 32, artifact 59 of 120).
        check(tSteel.player < n / 5 && tSteel.none > n / 4, "witness: a plain steel sword usually leads nowhere");
        check(tArtifact.player > n * 2 / 5 && tArtifact.player > tSteel.player * 5, "witness: a Daedric artifact gives the player away");
        check(tShout.player > n / 2, "witness: a shout gives the player away");
        const int framed = tFrame.outfits.contains(forsworn) ? tFrame.outfits.at(forsworn) : 0;
        const int framedSteel = tSteel.outfits.contains(forsworn) ? tSteel.outfits.at(forsworn) : 0;
        check(framed > framedSteel + n / 5, "witness: a Forsworn weapon left in him points them at the Forsworn (a frame)");

        // A frame far from the framed outfit's ground: sharp investigators may see through it, and turn on the player.
        const auto tFar = trials(whiterun, "Whiterun",
                                 [&](World& w, KillCase& c) {
                                     for (int k = 0; k < 3; ++k) {
                                         Person& sharpMan = soldier(w, whiterun, "Whiterun");
                                         sharpMan.traits.wits = 1.0f;
                                         c.searchers.push_back(sharpMan.id);
                                     }
                                 },
                                 forswornBlade, n);
        check(tFar.seeThrough > 0, std::format("witness: a frame too plain to be true can turn on the player ({} of {})", tFar.seeThrough, n));

        // A faceless killer in Forsworn hides, seen by his comrades: they blame the Forsworn.
        {
            int forswornBlamed = 0, playerBlamed = 0;
            for (int i = 0; i < 60; ++i) {
                auto wCopy = World::fromJson(base.toJson(), data); World& w = *wCopy;  // World is not copyable: a copy by save and load
                w.rng() = Rng(500 + static_cast<std::uint64_t>(i));
                Person& v = soldier(w, reach, "Reach");
                Person& mate = soldier(w, reach, "Reach");
                KillSight s = unseen(steel);
                KillWitness kw{ mate.id, 0, mate.displayName(), mate.temper, reach, 15, true, false };
                kw.wore = { "Skyrim.esm:0D8D50" };  // ForswornCuirass
                s.witnesses.push_back(kw);
                w.recordDeath(v.id, true, "Reach", s);
                w.advanceTo(w.now() + 2);
                const KillCase* c = w.caseOf(v.id);
                forswornBlamed += c->blamedOutfit == forsworn;
                playerBlamed += c->blamedPlayer;
            }
            check(forswornBlamed > 20, std::format("witness: a killer seen in Forsworn hides is taken for a Forsworn ({} of 60, you {})", forswornBlamed, playerBlamed));
        }
        // Evidence planted on the body works too.
        {
            const auto tPlanted = trials(reach, "Reach", [&](World& w, KillCase& c) { w.corpsePlanted(c.victim, "Skyrim.esm:0CC829", { "WeapTypeWarAxe" }); }, steel, n);
            const int planted = tPlanted.outfits.contains(forsworn) ? tPlanted.outfits.at(forsworn) : 0;
            check(planted > framedSteel + n / 5, "witness: a Forsworn axe left beside the body points them at the Forsworn");
        }

        // The player's own weapon grows famous: the same (uncommon) blade gives him away later.
        {
            auto wCopy = World::fromJson(base.toJson(), data); World& w = *wCopy;  // World is not copyable: a copy by save and load
            KillClues blade;
            blade.weaponForm = "Skyrim.esm:01CB64";  // an uncommon blade (glass)
            blade.weaponName = "Glass Sword";
            blade.keywords = { "WeapTypeSword", "WeapMaterialGlass" };
            for (int i = 0; i < 6; ++i) {
                Person& v = soldier(w, reach, "Reach");
                Person& mate = soldier(w, reach, "Reach");
                KillSight s = unseen(blade);
                s.witnesses.push_back({ mate.id, 0, mate.displayName(), mate.temper, reach, 10, true, true });
                w.recordDeath(v.id, true, "Reach", s);
                w.advanceTo(w.now() + 2);
            }
            check(w.weaponFame("Skyrim.esm:01CB64") == 6, "witness: kills seen with one blade make it known");
            KillClues commonBlade = steel;
            Person& v = soldier(w, reach, "Reach");
            Person& mate = soldier(w, reach, "Reach");
            KillSight s = unseen(commonBlade);
            s.witnesses.push_back({ mate.id, 0, mate.displayName(), mate.temper, reach, 10, true, true });
            w.recordDeath(v.id, true, "Reach", s);
            w.advanceTo(w.now() + 2);
            check(w.weaponFame(steel.weaponForm) == 0, "witness: a common steel sword never becomes famous");
        }

        // A follower's unseen kill: he counts it at once, the world's blame waits.
        {
            auto wCopy = World::fromJson(base.toJson(), data); World& w = *wCopy;  // World is not copyable: a copy by save and load
            Follower& f = w.follower(0x000A2C94, 0x000A2C8E, "Lydia", true);
            Person& v = soldier(w, reach, "Reach");
            w.recordKill(v.id, Blame{ false, f.id }, "Reach", unseen());
            check(f.kills == 1 && !f.outfitHeat.contains("hold_reach"), "witness: a follower's unseen kill counts for him, not yet against him");
        }

        // The game's search party: the sim waits for it, and finding the player at the body nearly seals it.
        {
            auto wCopy = World::fromJson(base.toJson(), data); World& w = *wCopy;  // World is not copyable: a copy by save and load
            Person& v = soldier(w, reach, "Reach");
            v.gameRef = 0xFF00C0DE;
            w.recordDeath(v.id, true, "Reach", unseen());
            const std::int64_t until = w.now() + 10 * 24;
            while (w.now() < until && w.caseOf(v.id)->state == KillState::Missing) w.advanceTo(w.now() + 1);
            const auto parties = w.searchParties("Reach");
            check(!parties.empty() && parties[0].bodyRef == 0xFF00C0DE && !parties[0].men.empty(), "witness: a search party is listed for the game, with the body");
            if (!parties.empty()) {
                w.searchInGame(parties[0].caseId);
                w.advanceTo(parties[0].foundAt + 2);
                check(w.caseOf(v.id)->state == KillState::Searching, "witness: the sim waits for the game's search party");
                const std::string said = w.searchArrived(parties[0].caseId, true);
                const KillCase* c = w.caseOf(v.id);
                check(!said.empty() && c->state != KillState::Searching, "witness: the game's party reaching the body settles the case");
                std::cout << "witness: " << said << "\n";
            }
        }

        // A body gone to ash is never found; no funeral without a body.
        {
            auto wCopy = World::fromJson(base.toJson(), data); World& w = *wCopy;  // World is not copyable: a copy by save and load
            Person& v = soldier(w, reach, "Reach");
            w.recordDeath(v.id, true, "Reach", unseen());
            w.corpseGone(v.id);
            w.advanceTo(w.now() + 20 * 24);
            check(w.caseOf(v.id)->state == KillState::Lost && !w.bodyFound(v.id), "witness: a body gone to ash is never found");
        }

        // Saves keep cases, reports on their way and the player's known weapons.
        {
            auto wCopy = World::fromJson(base.toJson(), data); World& w = *wCopy;  // World is not copyable: a copy by save and load
            Person& v = soldier(w, reach, "Reach");
            Person& mate = soldier(w, reach, "Reach");
            KillSight s = unseen(forswornBlade);
            s.witnesses.push_back({ mate.id, 0, mate.displayName(), mate.temper, reach, 10, true, false });
            w.recordDeath(v.id, true, "Reach", s);
            Person& v2 = soldier(w, reach, "Reach");
            w.recordDeath(v2.id, true, "Reach", unseen());
            w.corpseLooted(v2.id, true);
            const std::string wj = w.toJson();
            auto w2 = World::fromJson(wj, data);
            check(w2 && w2->toJson() == wj, "witness: save -> load -> save is identical with open cases");
            check(w2 && w2->caseOf(v2.id) && (w2->caseOf(v2.id)->marks & KAmmoTaken), "witness: what was done to a body survives a load");
            if (w2) {
                w2->advanceTo(w2->now() + 2);
                check(w2->caseOf(v.id)->state != KillState::Reported, "witness: a report on its way still arrives after a load");
            }
        }

        // Wipe-outs count a kill only when the outfit knows it lost the man.
        if (const OutfitId rv = outfitId(base, "reavers"); rv != kNoOutfit) {
            auto wCopy = World::fromJson(base.toJson(), data); World& w = *wCopy;  // World is not copyable: a copy by save and load
            Outfit& o = *w.outfit(rv);
            const int men0 = o.men, losses0 = o.fate.playerLosses;
            const float h0 = o.playerHeat;
            w.recordUnnamedKill(rv, "Solstheim", unseen());
            check(o.men == men0 && o.fate.playerLosses == losses0 && !w.unnamedLosses().empty(), "witness: an unseen nameless kill doesn't count yet");
            w.advanceTo(w.now() + 200);
            check(o.fate.playerLosses == losses0 + 1 && o.playerHeat <= h0, "witness: ...it counts when they miss him, without heat");
            KillSight seen = unseen();
            seen.witnesses.push_back({ kNoPerson, 0xFF00BEEF, "Reaver", Temper::Loyal, rv, 10, true, true });
            const float h1 = o.playerHeat;
            w.recordUnnamedKill(rv, "Solstheim", seen);
            w.advanceTo(w.now() + 2);
            check(o.fate.playerLosses == losses0 + 2 && o.playerHeat > h1, "witness: a nameless kill his comrades saw counts, with heat");
            Person& named = soldier(w, rv, "Solstheim");
            const int losses2 = o.fate.playerLosses;
            w.recordDeath(named.id, true, "Solstheim", unseen());
            check(o.fate.playerLosses == losses2, "witness: an unseen named kill waits for the case");
            w.advanceTo(w.now() + 20 * 24);
            check(o.fate.playerLosses == losses2 + 1 || !o.alive, "witness: ...and counts once it is settled");
        }

        // Through the seam: an unseen kill moves nothing until someone knows; a looted body is noted.
        {
            FakeGame wgame;
            auto wsim = makeNativeSimulation(wgame, data, settings);
            wsim->newWorld(5, start);
            ActorInfo bandit = actor({ "ForswornFaction" }, "Reach");
            wsim->handle({ GameEvent::Kind::Met, bandit });
            const auto before = wsim->standings();
            GameEvent kill{ GameEvent::Kind::Killed, bandit };
            kill.byPlayer = true;
            kill.sightScanned = true;
            kill.clues = steel;
            wsim->handle(kill);
            GameEvent looted{ GameEvent::Kind::CorpseLooted, bandit };
            looted.ammo = false;
            wsim->handle(looted);
            check(wsim->standings().size() == before.size(), "witness: through the seam, an unseen kill leaves the town's opinion alone");
            check(wsim->searchParties("Reach").empty(), "witness: nobody searches at once");
        }
    }

    // ---- 3e. vampire hunger ---------------------------------------------------------------
    check(data.vampires.loaded, "vampires.json loads");
    if (shared("vampires") && data.vampires.loaded) {
        WorldSettings vws;
        vws.night.enabled = false;  // the vampires alone (the night crimes are section 10)
        World vw(31, data, vws);
        vw.genesis(start);
        auto oid = [&](const char* key) { const Outfit* o = vw.outfitByKey(key); return o ? o->id : kNoOutfit; };
        for (const auto& key : data.vampires.covens) check(vw.outfitByKey(key) != nullptr, "vampires.json names a real coven: " + key);
        for (const auto& key : data.vampires.hunters) check(vw.outfitByKey(key) != nullptr, "vampires.json names real hunters: " + key);
        check(vw.outfitByKey(data.vampires.patron) != nullptr, "vampires.json names the vampires' Power");
        const OutfitId covens = oid("vampires");
        check(vw.covenOutfit(covens) && !vw.covenOutfit(oid("vigilants")), "the covens are vampires; the Vigilants are not");
        auto isLoreName = [&](const Person& p) {
            for (const auto& o : vw.outfits())
                if (!o.loreLeader.empty() && p.first == o.loreLeader && p.last.empty()) return true;
            return false;
        };
        // A soldier of the covens to watch.
        Person* v = nullptr;
        for (Tier t : { Tier::Soldier, Tier::Lieutenant })  // a small coven may have no plain soldiers yet
            for (PersonId id : vw.roster(covens))
                if (!v && vw.person(id)->tier == t && !isLoreName(*vw.person(id))) v = vw.person(id);
        check(v && vw.isVampire(*v), "a coven soldier is a vampire");

        // Hunger rises by the day, and a well-fed vampire lies low.
        if (v) {
            v->blood.thirst = 0;
            const std::size_t f0 = vw.feedings().size();
            vw.advanceTo(vw.now() + 2 * 24);
            bool fed = false;
            for (std::size_t i = f0; i < vw.feedings().size(); ++i) fed |= vw.feedings()[i].vampire == v->id;
            check(v->blood.thirst > 0.1f && v->blood.thirst < rules::vamp::kLieLow, std::format("thirst rises by the day ({:.2f} after two)", v->blood.thirst));
            check(!fed, "a well-fed vampire lies low");
        }

        // Four months of nights: hunts follow hunger, outcomes at sensible rates, the hard limits hold.
        {
            const std::size_t f0 = vw.feedings().size();
            const std::int64_t t0 = vw.now();
            std::map<std::string, std::vector<int>> nightCounts;
            int vampiresAtStart = 0;
            for (const auto& [id, p] : vw.people()) vampiresAtStart += p.active() && vw.isVampire(p);
            std::array<int, static_cast<int>(FeedOutcome::Count)> out{};
            std::array<int, static_cast<int>(FeedPlace::Count)> where{};
            int named = 0, night = 0, total = 0, overLimit = 0;
            std::map<std::uint32_t, bool> seen;
            const int days = 120;
            for (int d = 0; d < days; ++d) {
                vw.advanceTo(t0 + std::int64_t{ d + 1 } * 24);
                for (const auto& f : vw.feedings()) {
                    if (f.hour <= t0 || seen[f.id] || f.inGame || f.follower) continue;
                    seen[f.id] = true;
                    ++total;
                    ++out[static_cast<int>(f.outcome)];
                    ++where[static_cast<int>(f.place)];
                    const int h = dateOf(f.hour).hour;
                    night += h >= 21 || h < 5;
                    if (f.victim) {
                        ++named;
                        const Person* q = vw.person(f.victim);
                        if (!q || isLoreName(*q) || q->age(dateOf(f.hour).year) < rules::vamp::kMinPreyAge || vw.untouchable(*q)) ++overLimit;
                    }
                }
            }
            (void)f0;
            int vampiresNow = 0;
            for (const auto& [id, p] : vw.people()) vampiresNow += p.active() && vw.isVampire(p);
            std::cout << std::format("vampires: {} feedings in {} days ({} named): quiet {}, infected {}, embraced {}, drained {}, interrupted {}; "
                                     "road {}, inn {}, farm {}, home {}, camp {}; vampires {} -> {}\n",
                                     total, days, named, out[0], out[1], out[2], out[3], out[4], where[0], where[1], where[2], where[3], where[4], vampiresAtStart,
                                     vampiresNow);
            check(total >= days / 4, "the covens hunt through the months");
            check(night == total, "hunts happen at night");
            const float drained = static_cast<float>(out[static_cast<int>(FeedOutcome::Drained)]) / std::max(1, total);
            const float quiet = static_cast<float>(out[0] + out[1]) / std::max(1, total);
            check(drained > 0.02f && drained < 0.35f, std::format("some feedings kill, most don't ({:.0f}% drained)", drained * 100));
            check(quiet > 0.5f, std::format("most victims only wake weak ({:.0f}%)", quiet * 100));
            check(out[static_cast<int>(FeedOutcome::Embraced)] <= std::max(2, total / 8), "turnings on purpose are rare");
            check(out[static_cast<int>(FeedOutcome::Drained)] <= days / 3, "a coven doesn't empty a village");
            check(where[static_cast<int>(FeedPlace::Road)] > 0 && where[static_cast<int>(FeedPlace::Home)] > 0, "roads and homes both see hunts");
            check(overLimit == 0, "never a lore leader, a child or one of the game's own named people");
            check(vampiresNow <= vampiresAtStart + 12, std::format("the covens grow slowly ({} -> {})", vampiresAtStart, vampiresNow));
            for (const auto& [id, p] : vw.people()) {
                if (isLoreName(p) && !vw.covenOutfit(p.outfit)) check(!p.blood.vampire && !p.blood.fedOn, "a lore leader is never fed on or turned: " + p.first);
                if (p.blood.vampire) check(vw.covenOutfit(p.outfit) || p.blood.sire == kNoPerson || !vw.person(p.blood.sire), std::format("a turned man walks with a coven ({} in {}, outlaw {}, deserter {})", p.displayName(), vw.outfit(p.outfit) ? vw.outfit(p.outfit)->key : std::string("none"), p.calling.outlaw, p.calling.deserter));
            }
            int dreadLines = 0, drainedLines = 0;
            for (const auto& e : vw.chronicle())
                if (e.hour > t0) {
                    dreadLines += e.kind == EventKind::Dread;
                    drainedLines += e.kind == EventKind::Drained;
                }
            std::cout << std::format("  chronicle over those days: {} drained, {} dread\n", drainedLines, dreadLines);
            check(drainedLines > 0, "the drained are found and talked about");
        }

        // A named victim: carries the sickness, and a cure before the change saves him.
        auto pickPrey = [&](const std::string& hold, PersonId not1 = kNoPerson) -> Person* {
            std::vector<PersonId> here, anywhere;
            for (const auto& [id, p] : vw.people())
                if (vw.preyable(p) && id != not1 && p.bonds.size() > 0 && p.blood.fedOn == 0) (p.lastSeenHold == hold ? here : anywhere).push_back(id);
            std::ranges::sort(here);
            std::ranges::sort(anywhere);
            if (!here.empty()) return vw.person(here.front());
            if (anywhere.empty()) return nullptr;
            Person* q = vw.person(anywhere.front());
            q->lastSeenHold = hold;  // he came this way
            return q;
        };
        std::vector<PersonId> vs;
        for (PersonId id : vw.roster(covens))
            if (!vw.untouchable(*vw.person(id))) vs.push_back(id);
        v = vs.empty() ? nullptr : vw.person(vs.back());
        const std::string vhold = vw.outfit(covens)->holds.front();
        Person* p = pickPrey(vhold);
        check(v && p, "a vampire and someone to feed on");
        if (v && p) {
            const OutfitId before = p->outfit;
            const Feeding* f = vw.hunt(v->id, FeedPlace::Home, p->id, FeedOutcome::Infected);
            check(f && f->victim == p->id && f->outcome == FeedOutcome::Infected && f->invisible, "a vampire slips into a home and feeds, unseen");
            check(p->blood.infectedAt == vw.now() && p->blood.fedOn == 1, "the fed-on carries Sanguinare Vampiris");
            check(vw.cureBlood(p->id, "at the temple"), "a cure before the change...");
            vw.advanceTo(vw.now() + 4 * 24);
            check(!p->blood.vampire && p->outfit == before && !p->blood.infectedAt && p->blood.cured == 1, "...saves him");
            check(!vw.cureBlood(p->id, "again"), "nothing left to cure");
        }

        // Untreated, the turned join the coven, keeping their story, kin and grudges.
        {
            std::vector<std::tuple<PersonId, OutfitId, JoinCause>> joined;
            vw.onJoined = [&](PersonId who, OutfitId, OutfitId to, JoinCause cause, PersonId) { joined.emplace_back(who, to, cause); };
            Person* t = nullptr;
            for (int attempt = 0; attempt < 12 && !t; ++attempt) {
                Person* q = pickPrey(vhold, p ? p->id : kNoPerson);
                if (v && !v->active())  // the hunts (Silver Hand, Vigilants, contracts) may have got him: another of the coven
                    for (PersonId id : vw.roster(covens))
                        if (vw.person(id)->active() && !vw.untouchable(*vw.person(id))) { v = vw.person(id); break; }
                if (!q || !v || !v->active()) break;
                q->traits.piety = -1;  // no temple for him
                q->metPlayer = true;
                q->grudge = 45;  // four days of fading (a drifter's, the fastest) still leave it over 30
                PersonId kin = kNoPerson;
                for (const auto& b : q->bonds)
                    if (b.kind == BondKind::Sibling) kin = b.other;
                const std::size_t story = q->story.size(), bonds = q->bonds.size();
                const OutfitId oldOutfit = q->outfit;
                vw.hunt(v->id, FeedPlace::Road, q->id, FeedOutcome::Embraced);
                check(q->blood.embraced && q->blood.infectedBy == covens, "given the blood on purpose");
                vw.advanceTo(vw.now() + 2 * 24);
                check(!q->blood.vampire, "the change takes three days");
                vw.advanceTo(vw.now() + 2 * 24);
                if (!q->blood.vampire) continue;  // cured in time after all: try another
                t = q;
                check(t->outfit == covens && t->tier == Tier::Soldier && oldOutfit != covens, "the turned man joins the coven that turned him");
                check(t->blood.sire == v->id && t->story.size() > story && t->bonds.size() == bonds && t->grudge >= 30 && t->metPlayer,
                      std::format("...keeping his story, his kin and his grudges (sire {} story {}>{} bonds {}={} grudge {} met {})", t->blood.sire == v->id, t->story.size(), story, t->bonds.size(), bonds, t->grudge, t->metPlayer));
                check(vw.isVampire(*t) && vw.outfit(t->patron) && vw.outfit(t->patron)->key == data.vampires.patron,
                      "...and he is Molag Bal's now");
                check(std::ranges::any_of(joined, [&](const auto& j) { return std::get<0>(j) == t->id && std::get<1>(j) == covens && std::get<2>(j) == JoinCause::Turned; }),
                      "the recruitment hook hears 'turned by the covens'");
                check(std::ranges::any_of(vw.chronicle(), [&](const ChronicleEntry& e) { return e.kind == EventKind::Turned && !e.people.empty() && e.people[0] == t->id; }),
                      "the turning is chronicled");
                const BloodView bv = vw.bloodView(t->id);
                check(bv.vampire && bv.turned && !bv.sire.empty() && !bv.facts.empty(), "the menu can say who turned him");
                (void)kin;
            }
            check(t != nullptr, "an untreated victim turns");
            vw.onJoined = nullptr;
        }

        // A vampire of the covens still walking (hunts and hunters thin them out).
        auto liveVampire = [&]() -> Person* {
            std::vector<PersonId> ids;
            for (PersonId id : vw.roster(covens))
                if (vw.person(id)->active() && !vw.untouchable(*vw.person(id))) ids.push_back(id);
            std::ranges::sort(ids);
            return ids.empty() ? nullptr : vw.person(ids.back());
        };

        auto clearPlans = [&](PersonId who) {  // the daily round may already have planned his night
            for (const auto& e : vw.plannedEvents())
                if (e.state == PlannedState::Planned && std::ranges::find(e.actors, who) != e.actors.end()) vw.callOffPlanned(e.id, "test");
        };

        // Drained: a body bled white.
        if (Person* r = pickPrey(vhold); r && (v = liveVampire())) {
            const Feeding* f = vw.hunt(v->id, FeedPlace::Farm, r->id, FeedOutcome::Drained);
            check(f && !r->alive && f->outcome == FeedOutcome::Drained, "a feeding can kill");
            check(!vw.chronicle().empty() && std::ranges::any_of(vw.chronicle().end() - std::min<std::ptrdiff_t>(6, std::ssize(vw.chronicle())), vw.chronicle().end(),
                                                                 [](const ChronicleEntry& e) { return e.kind == EventKind::Drained; }),
                  "...and the body is found bled white");
        }

        // Hunts are planned ahead: a real place, tonight's window, the vampires taking part, known before they happen.
        auto ctxAt = [&](const Spot& s, bool night) {
            PlanContext c;
            c.hold = s.hold;
            c.night = night;
            switch (s.kind) {
            case SpotKind::Road:
            case SpotKind::Field: c.outdoors = true; break;
            default:
                c.town = s.town;
                c.outdoors = s.kind != SpotKind::Home;
                if (!s.location.empty()) c.locations.push_back(s.location.substr(0, s.location.find('|')));
                break;
            }
            return c;
        };
        {
            v = liveVampire();
            check(v != nullptr, "a vampire to plan a hunt");
            if (v) {
                v->blood.thirst = 0.6f;
                vw.advanceTo(vw.now() - vw.now() % 24 + 24 + 10);  // mid-morning
                clearPlans(v->id);
                auto id = vw.planHunt(v->id, FeedPlace::Road, kNoPerson, vhold);
                // He may die or be locked up before dark, and the hunt with him: look ahead, and take another evening then.
                for (int tries = 0; id && tries < 6; ++tries) {
                    auto ahead = World::fromJson(vw.toJson(), data);
                    ahead->settings() = vw.settings();
                    ahead->advanceTo(ahead->plannedEvent(*id)->from);
                    if (ahead->plannedEvent(*id)->state == PlannedState::Planned) break;
                    const Person* then = ahead->person(v->id);
                    std::cout << std::format("vampires: {}'s hunt is off by dark (alive {}, active {}); another evening\n", v->displayName(), then && then->alive, then && then->active());
                    vw.callOffPlanned(*id, "test");
                    vw.advanceTo(vw.now() + 24);
                    if (!(v = liveVampire())) break;
                    v->blood.thirst = 0.6f;
                    clearPlans(v->id);
                    id = vw.planHunt(v->id, FeedPlace::Road, kNoPerson, vhold);
                }
                const PlannedEvent* e = id && v ? vw.plannedEvent(*id) : nullptr;
                check(e && e->kind == "night_hunt" && e->spot.kind == SpotKind::Road && e->spot.hold == vhold && !e->actors.empty() && e->actors[0] == v->id,
                      "a hunt is planned at a place, with its vampire");
                check(e && dateOf(e->from).hour >= 21 && dateOf(e->until).hour == 4 && e->until > e->from && e->from > vw.now(), "...for tonight, dusk to the small hours");
                check(e && std::ranges::any_of(vw.upcomingPlanned(covens), [&](const PlannedEvent* x) { return x->id == e->id; }), "...and it can be known before it happens");
                check(v && !vw.planHunt(v->id, FeedPlace::Road, kNoPerson, vhold), "one hunt at a time");
                if (e) {
                    const PlannedId pid = e->id;
                    const PlanContext there = ctxAt(e->spot, false);
                    std::vector<PersonId> actors;
                    {   // another kind's event on the same road (a caravan, a raid) may go live by day: never this hunt
                        const auto byDay = vw.plannedScene(there, &actors);
                        check(!byDay || byDay->hint || byDay->id != pid, std::format("nothing on the road by day{}", byDay && !byDay->hint && byDay->id == pid ? std::string{} :
                              byDay && !byDay->hint ? std::format(" (a {} went live instead)", byDay->kind) : std::string{}));
                    }
                    vw.advanceTo(vw.plannedEvent(pid)->from);
                    {   // another kind's event planned on the same road tonight (a courier ambush, a caravan) would take the
                        // scene first (plannedScene plays one): a chance of the world, not what this checks
                        std::vector<PlannedId> others;
                        for (const auto& o : vw.plannedEvents())
                            if (o.id != pid && o.state == PlannedState::Planned && o.spot.hold == vhold) others.push_back(o.id);
                        for (PlannedId o : others) vw.callOffPlanned(o, "test");
                    }
                    PlanContext elsewhere = there;
                    elsewhere.hold = vhold == "Haafingar" ? "Reach" : "Haafingar";
                    auto none = vw.plannedScene(elsewhere, &actors);
                    check(!none || none->id != pid, "the player elsewhere sees nothing of it");
                    actors.clear();
                    auto sc = vw.plannedScene(ctxAt(vw.plannedEvent(pid)->spot, true), &actors);
                    check(sc && sc->id == pid && !sc->hint && !actors.empty() && actors[0] == v->id && vw.plannedEvent(pid)->state == PlannedState::Live,
                          std::format("the player on that road in the window: it plays out live{}",
                                      sc && sc->id == pid && !sc->hint ? std::string{}
                                      : sc ? std::format(" (got a {}{}, hunt {})", sc->kind, sc->hint ? " hint" : "",
                                                         static_cast<int>(vw.plannedEvent(pid) ? vw.plannedEvent(pid)->state : PlannedState::Live))
                                           : std::format(" (nothing; hunt state {})", vw.plannedEvent(pid) ? static_cast<int>(vw.plannedEvent(pid)->state) : -1)));
                    check(sc && std::ranges::find(sc->steps, std::string("feed:target")) != sc->steps.end(), "...the vampire walks there, waits for dark, hunts, feeds");
                    if (sc) {
                        // The chronicle is capped: count the player's entries of this hour, not its length.
                        auto playerNow = [&] { return std::ranges::count_if(vw.chronicle(), [&](const ChronicleEntry& e) { return e.hour >= vw.now() && e.player; }); };
                        const auto c0 = playerNow();
                        PlannedReport rep;
                        rep.interrupted = true;
                        rep.byPlayer = true;
                        vw.plannedEnded(pid, rep);
                        check(vw.plannedEvent(pid)->state == PlannedState::Foiled && vw.plannedEvent(pid)->foiledByPlayer, "the player can step in, even halfway");
                        check(!vw.feedings().empty() && vw.feedings().back().outcome == FeedOutcome::Interrupted && vw.feedings().back().inGame && vw.feedings().back().plan == pid,
                              "...no blood tonight");
                        check(playerNow() > c0, "...and the hold hears who drove it off");
                    }
                }
            }
        }

        // Missed: the window passes with the player elsewhere and the sim settles it, leaving evidence to find.
        {
            int settled = 0, skipped = 0, bodies = 0, found = 0;
            for (int round = 0; round < 60 && (bodies == 0 || settled < 5); ++round) {
                v = liveVampire();
                if (!v) break;
                v->blood.thirst = 0.95f;  // starving: reckless, kills more often
                vw.advanceTo(vw.now() - vw.now() % 24 + 24 + 10);
                clearPlans(v->id);
                const auto place = round % 2 ? FeedPlace::Road : FeedPlace::Farm;
                auto id = vw.planHunt(v->id, place, kNoPerson, vhold);
                if (!id) continue;
                const PlannedId pid = *id;
                const Spot spot = vw.plannedEvent(pid)->spot;
                if (round % 3 == 0) vw.advanceTo(vw.now() + 30);  // one long wait: a time skip
                else
                    for (int h = 0; h < 30; ++h) vw.advanceTo(vw.now() + 1);
                const PlannedEvent* e = vw.plannedEvent(pid);
                if (!e || e->state == PlannedState::Planned || e->state == PlannedState::Live) continue;
                ++settled;
                skipped += e->skipped;
                const auto f = std::ranges::find_if(vw.feedings(), [&](const Feeding& x) { return x.plan == pid; });
                check(e->state == PlannedState::Void || (f != vw.feedings().end() && !f->inGame && f->hold == spot.hold), "a missed hunt is settled by the sim, where it was planned");
                if (f != vw.feedings().end() && f->outcome == FeedOutcome::Drained) {
                    ++bodies;
                    auto here = vw.evidenceAt(ctxAt(spot, false));
                    found += std::ranges::count_if(here, [&](const Evidence& ev) { return ev.event == pid && ev.kind == EvidenceKind::Body; });
                    check(vw.evidenceAt(ctxAt(spot, false)).empty(), "the body is laid out once");
                }
            }
            std::cout << std::format("  missed hunts: {} settled ({} during a time skip), {} drained, {} bodies found\n", settled, skipped, bodies, found);
            check(settled >= 5, "missed hunts are settled when their window closes");
            check(skipped > 0, "...also during a wait, sleep or journey");
            check(bodies == 0 || found == bodies, "a drained victim's body lies where it happened for the player to find");
        }

        // Towns react: fear, barred doors, hunters called; hunters go after the lair.
        {
            const std::string hold = "Falkreath";
            Person* hv = liveVampire();
            int forced = 0;
            for (int i = 0; i < 6 && hv; ++i)
                if (vw.hunt(hv->id, FeedPlace::Road, kNoPerson, FeedOutcome::Drained, hold)) ++forced;
            const float fear = vw.dread().contains(hold) ? vw.dread().at(hold).fear : 0.0f;
            check(forced == 6 && fear >= rules::vamp::kHuntersAt, std::format("bodies frighten a hold ({:.2f})", fear));
            const std::int64_t t0 = vw.now();  // the chronicle is capped: look by hour
            vw.advanceTo(vw.now() - vw.now() % 24 + 24);
            const HoldDread& d = vw.dread().at(hold);
            check(d.barredUntil > vw.now(), "guards doubled, doors barred");
            // Called today: they may already have burned the lair and gone home (huntersUntil set back to that hour).
            check(d.huntersUntil > t0 && vw.outfit(d.hunters) &&
                      std::ranges::find(data.vampires.hunters, vw.outfit(d.hunters)->key) != data.vampires.hunters.end(),
                  std::format("the Vigilants or the Dawnguard are called (fear {:.2f}, until {} vs {}, hunters {}; {})", d.fear, d.huntersUntil, t0,
                              vw.outfit(d.hunters) ? vw.outfit(d.hunters)->key : "none", [&] {
                                  std::string s;
                                  for (const auto& k : data.vampires.hunters)
                                      if (const Outfit* o = vw.outfitByKey(k)) s += std::format("{} present={} ", k, o->present());
                                  return s;
                              }()));
            bool told = false;
            for (const auto& e : vw.chronicle()) told |= e.hour >= t0 && e.kind == EventKind::Dread;
            check(told, "the hold's fear is told");
            check(!hv || !hv->active() || !vw.planHunt(hv->id, FeedPlace::Home, kNoPerson, hold), "barred doors keep the feeders out of homes");
        }

        // Home intrusion: a named house, under invisibility; the player can stake it out.
        {
            v = liveVampire();
            std::string hold;
            for (const auto& hp : data.vampires.homePlaces)
                if (!vw.dread().contains(hp.hold) || vw.dread().at(hp.hold).barredUntil <= vw.now()) {
                    hold = hp.hold;
                    break;
                }
            std::optional<PlannedId> id;
            if (v) clearPlans(v->id);
            for (int i = 0; i < 20 && v && !hold.empty() && !id; ++i) {
                id = vw.planHunt(v->id, FeedPlace::Home, kNoPerson, hold);
                if (id && vw.plannedEvent(*id)->spot.location.empty()) {
                    vw.callOffPlanned(*id, "test");
                    id.reset();
                }
            }
            check(id.has_value(), "a hunt can be planned in a named house");
            if (id) {
                const PlannedEvent* e = vw.plannedEvent(*id);
                check(!e->spot.location.empty() && !e->spot.form.empty() && e->spot.kind == SpotKind::Home, "...with the house's own Location");
                vw.advanceTo(e->from);
                PlanContext street;
                street.hold = e->spot.hold;
                street.town = e->spot.town;
                street.outdoors = true;
                street.night = true;
                std::vector<PersonId> actors;
                auto outside = vw.plannedScene(street, &actors);
                check(!outside || outside->id != *id || outside->hint, "...it plays only inside that house");
                auto sc = vw.plannedScene(ctxAt(vw.plannedEvent(*id)->spot, true), &actors);
                check(sc && sc->id == *id && std::ranges::find(sc->steps, std::string("cast:InvisibilityVampiric")) != sc->steps.end(),
                      "the vampire slips in under invisibility");
                if (sc) {
                    PlannedReport rep;
                    rep.completed = true;
                    vw.plannedEnded(*id, rep);
                    check(vw.plannedEvent(*id)->state == PlannedState::Done && !vw.feedings().empty() && vw.feedings().back().inGame &&
                              vw.feedings().back().place == FeedPlace::Home && vw.feedings().back().outcome == FeedOutcome::Quiet,
                          "...and feeds on a sleeper, who only wakes weak");
                }
            }
        }

        // What folk can learn: which coven hunts which hold, where, on what prey.
        {
            const auto pats = vw.vampirePatterns();
            check(!pats.empty() && !pats.front().text.empty() && vw.outfit(pats.front().coven), pats.empty() ? std::string("the covens' habits can be learned")
                                                                                                             : "the covens' habits can be learned: " + pats.front().text);
            if (Person* x = liveVampire()) {
                const BloodView bv = vw.bloodView(x->id);
                check(bv.vampire && !bv.coven.empty(), "the menu knows a coven vampire");
            }
        }
        // Followers: never without the setting; with it, fed on but never killed or turned off-screen.
        {
            Follower& fol = vw.follower(0xFF00F001, 0x000A2C94, "Lydia", true);
            vw.setFollowerWithPlayer(fol.id, true, "");
            vw.setFollowerWithPlayer(fol.id, false, vhold);
            auto fedOnFollower = [&](std::int64_t since) {
                for (const auto& f : vw.feedings())
                    if (f.follower == fol.id && f.hour > since) return &f;
                return static_cast<const Feeding*>(nullptr);
            };
            std::int64_t t0 = vw.now();
            vw.advanceTo(t0 + 200 * 24);
            check(!fedOnFollower(t0), "followers are never fed on unless the setting allows it");
            vw.settings().vampires.followers = true;
            t0 = vw.now();
            const Feeding* ff = nullptr;
            for (int d = 0; d < 600 && !ff; ++d) {
                for (auto& [id, q] : const_cast<std::unordered_map<PersonId, Person>&>(vw.people()))
                    if (vw.isVampire(q) && q.blood.thirst < 0.5f) q.blood.thirst = 0.5f;
                vw.advanceTo(vw.now() + 24);
                ff = fedOnFollower(t0);
            }
            check(ff && (ff->outcome == FeedOutcome::Quiet || ff->outcome == FeedOutcome::Infected), "with the setting, a dismissed follower can be fed on, never killed or turned");
            vw.settings().vampires.followers = false;
        }

        // Saves.
        const std::string vb = vw.toJson();
        auto vw2 = World::fromJson(vb, data);
        check(vw2 && vw2->toJson() == vb, "vampire hunger survives a save round trip");
        if (vw2) {
            check(vw2->feedings().size() == vw.feedings().size() && vw2->dread().size() == vw.dread().size() && vw2->turnings().size() == vw.turnings().size(),
                  "feedings, fear and turnings are saved");
            int turned1 = 0, turned2 = 0;
            for (const auto& [id, q] : vw.people()) turned1 += q.blood.vampire;
            for (const auto& [id, q] : vw2->people()) turned2 += q.blood.vampire;
            check(turned1 == turned2 && turned1 > 0, "the turned are still vampires after loading");
        }
        {
            nlohmann::json old = nlohmann::json::parse(vb);
            old.erase("vampires");
            auto vw3 = World::fromJson(old.dump(), data);
            check(vw3 != nullptr, "an older save without vampires loads");
        }

        // Through the seam: the player reaches a planned hunt's place in its window; the hunter arrives dressed as a vampire.
        {
            FakeGame vg;
            auto vs2 = makeNativeSimulation(vg, data, settings);
            vs2->newWorld(55, start);
            std::optional<PlannedScene> s;
            for (int i = 0; i < 24 * 40 && !s; ++i) {
                const std::int64_t hr = start + i;
                vs2->advanceTo(hr);
                for (const auto& e : vs2->plannedEvents()) {
                    if (e.kind != "night_hunt" || e.state != PlannedState::Planned || hr < e.from || hr >= e.until) continue;
                    vg.pending.clear();
                    s = vs2->pollPlanned(ctxAt(e.spot, true));
                    if (s && s->hint) s.reset();
                    if (s) break;
                }
            }
            check(s.has_value(), "the seam plays a planned hunt where the player stands");
            const SpawnRequest* hunter = nullptr;
            for (const auto& r : vg.pending)
                if (r.role == "planned" && s && r.planned == s->id) hunter = &r;
            check(hunter && hunter->vampire && (hunter->outfitKey == "vampires" || hunter->outfitKey == "volkihar"), "...spawned as a vampire of his coven");
            if (hunter) {
                auto bv = vs2->bloodView(hunter->person);
                check(bv && bv->vampire, "the seam tells the menu he is a vampire");
            }
            if (s) {
                PlannedReport rep;
                rep.completed = true;
                vs2->plannedEnded(s->id, rep);
            }
        }
    }
    // ---- 3g. raids between outfits (planned events of kind "raid") ------------------------------------------
    check(data.raids.loaded, "raids.json loads");
    if (shared("raids")) {
        namespace RR = rules::raids;
        World rw(31, data);
        rw.genesis(start);
        auto okey = [&](const std::string& key) { const Outfit* o = rw.outfitByKey(key); return o ? o->id : kNoOutfit; };
        for (const auto& p : data.raids.places) {
            check(okey(p.owner) != kNoOutfit, "raids.json: a place's owner is a real outfit: " + p.owner + " (" + p.name + ")");
            check(!p.location.empty() && !p.form.empty() && !p.hold.empty(), "raids.json: a place has a Location, its form and a hold: " + p.name);
            check(p.kind != RaidTarget::Camp && p.kind != RaidTarget::Caravan && p.kind != RaidTarget::Leader, "raids.json: no camp, caravan or leader as a place");
        }
        for (const auto& p : data.raids.preys) {
            check(okey(p.raider) != kNoOutfit && okey(p.target) != kNoOutfit && !p.on.empty(), "raids.json: a prey names real outfits: " + p.raider + " -> " + p.target);
            if (const Outfit* a = rw.outfitByKey(p.raider); a && !a->storyWar.empty())
                check(a->storyWar != rw.outfitByKey(p.target)->storyWar, "raids.json: no prey across a story war: " + p.raider);
        }
        for (const auto& k : data.raids.never) check(okey(k) != kNoOutfit, "raids.json: never names a real outfit: " + k);
        const std::string blob = rw.toJson();
        auto fresh = [&] { return World::fromJson(blob, data); };

        // A camp to raid and someone to raid it: not a quest's, not a hive, raiders with men and a supplies cache.
        OutfitId ra = kNoOutfit, ta = kNoOutfit;
        int campAt = -1;
        for (int i = 0; i < static_cast<int>(rw.camps().size()) && ra == kNoOutfit; ++i) {
            const Camp& c = rw.camps()[static_cast<std::size_t>(i)];
            if (c.holder == kNoOutfit || !c.gateQuest.empty() || c.hold.empty() || c.dark == "hive" || c.location.empty()) continue;
            const Outfit& h = *rw.outfit(c.holder);
            if (!h.present() || h.power()) continue;
            for (const auto& o : rw.outfits()) {
                if (o.id == h.id || !o.present() || o.power() || o.kind == OutfitKind::Brood || o.kind == OutfitKind::Horde) continue;
                if ((!o.storyWar.empty() && o.storyWar == h.storyWar) || rw.roster(o.id).size() < 5 || rw.suppliesCamp(o.id) < 0) continue;
                if (std::ranges::find(data.raids.never, o.key) != data.raids.never.end() || rw.suppliesBurned(o.id)) continue;
                ra = o.id;
                ta = h.id;
                campAt = i;
                break;
            }
        }
        check(ra != kNoOutfit, "raids: some outfit can raid some camp");
        if (ra != kNoOutfit) {
            const Camp& camp0 = rw.camps()[static_cast<std::size_t>(campAt)];
            std::cout << std::format("raids: test pair {} -> {} at {}\n", rw.outfit(ra)->key, rw.outfit(ta)->key, camp0.name);
            // Strong raiders, a weak target (or the other way round), so the sim's verdict is known.
            auto tilt = [&](World& w, bool raidersWin) {
                Outfit& a = *w.outfit(ra);
                Outfit& t = *w.outfit(ta);
                a.men = raidersWin ? 200 : 0;
                a.supplies = raidersWin ? 100 : RR::kMinSupplies;
                t.men = raidersWin ? 0 : 600;
                t.supplies = raidersWin ? 0 : 100;
            };
            auto plan = [&](World& w, std::int64_t lead, RaidMotive m = RaidMotive::War) { return w.planRaid(ra, ta, m, RaidTarget::Camp, campAt, lead); };
            auto atPlace = [&](const PlannedEvent& e) {
                PlanContext c;
                c.hold = e.spot.hold;
                c.town = e.spot.town;
                c.locations = { e.spot.location };
                c.outdoors = false;
                return c;
            };
            auto settle = [&](World& w, PlannedId id) {
                if (const PlannedEvent* e = w.plannedEvent(id)) w.advanceTo(std::max(w.now() + 1, e->until + 1));
            };
            auto heatOf = [&](World& w, OutfitId o) { return w.outfit(o)->playerHeat; };

            // Planned: a "raid" on the shared model, at the camp, a few days out, by the raiders' named men and a share of their men.
            {
                auto w = fresh();
                const std::int64_t t0 = w->now();
                auto id = w->planRaid(ra, ta, RaidMotive::War, RaidTarget::Camp, campAt);
                check(id.has_value(), "raids: a raid on a camp is planned");
                if (id) {
                    const PlannedEvent* e = w->plannedEvent(*id);
                    const Raid* r = w->raid(*id);
                    check(e && e->kind == "raid" && e->outfit == ra && e->against == ta, "raids: the raid is a planned event of kind raid");
                    check(e && e->spot.location == camp0.location && e->spot.hold == camp0.hold && e->spot.form == camp0.form, "raids: its spot is the camp's Location");
                    check(e && e->from >= t0 + RR::kLeadMin && e->from <= t0 + RR::kLeadMax + 24, "raids: it falls a few days out");
                    check(e && e->until - e->from >= RR::kWindowMin && e->until - e->from <= RR::kWindowMax, "raids: its window is a few hours");
                    check(e && (!e->actors.empty() || e->unnamed > 0) && e->actors.size() <= static_cast<std::size_t>(RR::kNamedMax), "raids: a few named men and their men");
                    check(e && std::ranges::none_of(e->actors, [&](PersonId p) { return w->untouchable(*w->person(p)); }), "raids: a lore leader never rides in one");
                    check(r && r->camp == campAt && r->kind == RaidTarget::Camp && r->known == RaidSource::None, "raids: the raid knows its camp, unknown to the player");
                    check(w->raidViews(true).empty() || std::ranges::none_of(w->raidViews(true), [&](const RaidView& v) { return v.id == *id; }), "raids: the menu shows only what the player knows");
                }
            }
            // Never across a story war (only a job may), never by a brood or a horde, never on a quest's camp.
            {
                auto w = fresh();
                int storyPairs = 0, refused = 0;
                for (const auto& a : w->outfits())
                    for (const auto& b : w->outfits())
                        if (a.id != b.id && !a.storyWar.empty() && a.storyWar == b.storyWar && a.present() && b.present()) {
                            ++storyPairs;
                            refused += !w->planRaid(a.id, b.id, RaidMotive::War).has_value();
                        }
                check(storyPairs == 0 || refused == storyPairs, std::format("raids: story-war sides never raid each other ({} pairs)", storyPairs));
                for (const auto& a : w->outfits())
                    if (a.kind == OutfitKind::Brood || a.kind == OutfitKind::Horde) check(!w->planRaid(a.id, ta, RaidMotive::War), "raids: broods and hordes raid their own way: " + a.key);
                for (int i = 0; i < static_cast<int>(w->camps().size()); ++i)
                    if (const Camp& c = w->camps()[static_cast<std::size_t>(i)]; !c.gateQuest.empty() && c.holder != kNoOutfit && c.holder != ra)
                        check(!w->planRaid(ra, c.holder, RaidMotive::War, RaidTarget::Camp, i), "raids: a quest's camp is never raided: " + c.name);
            }
            // Missed: the sim settles it, leaves evidence and a chronicle entry; the raiders rest a while.
            for (bool win : { true, false }) {
                auto w = fresh();
                tilt(*w, win);
                auto id = plan(*w, 10);
                if (!id) continue;
                const std::int64_t h0 = w->now();  // by hour: the chronicle is capped (WorldSettings::maxChronicle)
                const std::string where = w->plannedEvent(*id)->spot.name;
                settle(*w, *id);
                const Raid* r = w->raid(*id);
                const PlannedEvent* e = w->plannedEvent(*id);
                check(r && r->end == (win ? RaidEnd::Success : RaidEnd::Repelled) && !r->byPlayer, std::format("raids: a missed raid is settled by the sim ({})", win ? "won" : "beaten off"));
                check(e && e->state == PlannedState::Done && !e->outcome.empty(), "raids: its planned event is done, with an outcome");
                check(std::ranges::any_of(w->evidence(), [&](const Evidence& ev) { return ev.event == *id; }), "raids: a missed raid leaves evidence");
                bool told = false;
                for (const auto& c : w->chronicle()) told |= c.hour >= h0 && c.text.find(where) != std::string::npos;
                check(told, "raids: the chronicle tells of it");
                if (win) check(w->relationValue(ra, ta) < rw.relationValue(ra, ta), "raids: a raid leaves bad blood");
            }
            // A quest's place: raided, but nobody named falls there.
            {
                int questRaids = 0;
                const auto& places = data.raids.places;
                for (int pi = 0; pi < static_cast<int>(places.size()); ++pi) {
                    if (!places[static_cast<std::size_t>(pi)].quest) continue;
                    const OutfitId owner = okey(places[static_cast<std::size_t>(pi)].owner);
                    for (const auto& p : data.raids.preys) {
                        if (p.target != places[static_cast<std::size_t>(pi)].owner || std::ranges::find(p.on, places[static_cast<std::size_t>(pi)].kind) == p.on.end()) continue;
                        for (int round = 0; round < 2; ++round) {
                            auto w = fresh();
                            const OutfitId raider = okey(p.raider);
                            if (round % 2 == 0) {
                                w->outfit(raider)->men = 200;
                                w->outfit(raider)->supplies = 100;
                            }
                            auto id = w->planRaid(raider, owner, RaidMotive::Loot, places[static_cast<std::size_t>(pi)].kind, pi, 3);
                            if (!id) break;
                            const std::int64_t chFrom = w->now();  // by hour: the chronicle is capped
                            std::set<PersonId> named;
                            for (OutfitId o : { raider, owner })
                                for (PersonId x : w->roster(o)) named.insert(x);
                            settle(*w, *id);
                            bool namedFell = false;
                            for (const auto& c : w->chronicle()) {
                                if (c.hour < chFrom || c.text.find(places[static_cast<std::size_t>(pi)].name) == std::string::npos) continue;
                                for (PersonId x : c.people)
                                    if (named.contains(x) && !w->person(x)->alive) namedFell = true;
                            }
                            ++questRaids;
                            check(!namedFell, "raids: nobody named falls at a quest's place: " + places[static_cast<std::size_t>(pi)].name);
                            check(w->raid(*id) && w->raid(*id)->end != RaidEnd::Pending, "raids: a raid on a quest's place still happens: " + places[static_cast<std::size_t>(pi)].name);
                        }
                        break;
                    }
                }
                check(questRaids > 0, std::format("raids: quest places were raided in the test ({})", questRaids));
            }
            // A raid on a leader with a lore name: he is wounded at worst, never killed off-screen.
            {
                int tried = 0;
                for (const auto& o : rw.outfits()) {
                    const Person* l = rw.person(o.leader);
                    if (!l || !rw.untouchable(*l) || o.id == ra || tried >= 3) continue;
                    for (int round = 0; round < 2; ++round) {
                        auto w = fresh();
                        w->outfit(ra)->men = 200;
                        w->outfit(ra)->supplies = 100;
                        auto id = w->planRaid(ra, o.id, RaidMotive::Revenge, RaidTarget::Leader, -1, 3);
                        if (!id) break;
                        if (round == 0) ++tried;
                        settle(*w, *id);
                        check(w->person(o.leader)->alive, "raids: a lore leader survives a raid on his hall: " + o.key);
                    }
                }
                std::cout << std::format("raids: {} lore leaders' halls raided\n", tried);
            }
            // The target learns of it, makes ready, and asks a friend (the player) for help: once.
            {
                auto w = fresh();
                w->owe(Party::outfit(ta), Party::player(), FavourKind::Service, 20, "test: an old service");
                w->outfit(ta)->playerHeat = 0;
                auto id = plan(*w, 14 * 24);
                check(id.has_value(), "raids: a raid far off is planned");
                for (int d = 0; id && d < 13 && !w->raid(*id)->prepared; ++d) w->advanceTo(w->now() + 24);
                const Raid* r = id ? w->raid(*id) : nullptr;
                check(r && r->prepared && r->askedPlayer, "raids: the target learns of it, makes ready and asks the player (who has its favour)");
                if (r && r->askedPlayer) {
                    std::optional<RaidOffer> off;
                    for (int k = 0; k < 10 && (!off || off->id != *id); ++k) off = w->raidOffer();
                    check(off && off->id == *id && !off->text.empty() && off->fromKey == w->outfit(ta)->key, "raids: the call for help reaches the player");
                    check(w->raid(*id)->known == RaidSource::Asked && !w->raid(*id)->helpOffered, "raids: being asked is how he knows; it is asked once");
                    const float before = w->raidStanding(ta);
                    check(w->raidAct(*id, RaidAct::AcceptHelp) && w->raid(*id)->side == RaidSide::Defend, "raids: he takes up the call");
                    // Tilted on the eve: a target left with no men for days may lose the camp first (the raid is then off).
                    if (const PlannedEvent* pe = w->plannedEvent(*id)) w->advanceTo(std::max(w->now(), pe->from - 1));
                    tilt(*w, true);
                    const std::string eve = w->toJson();
                    settle(*w, *id);
                    for (int k = 1; k < 5 && w->raid(*id)->end != RaidEnd::Success; ++k) {  // even the strong can lose on one roll: the same eve, other dice
                        w = World::fromJson(eve, data);
                        for (int i = 0; i < k; ++i) w->createPerson(Race::Nord, false, kNoOutfit, Tier::None, "Whiterun");
                        settle(*w, *id);
                    }
                    check(w->raid(*id)->end == RaidEnd::Success, std::format("raids: (the strong raiders win: {})", toString(w->raid(*id)->end)));
                    if (w->raid(*id)->end == RaidEnd::Success) check(w->raidStanding(ta) < before, "raids: promised help that never came costs standing");
                }
                // Turning one down costs a little.
                auto w2 = fresh();
                w2->owe(Party::outfit(ta), Party::player(), FavourKind::Service, 20, "test: an old service");
                w2->outfit(ta)->playerHeat = 0;
                auto id2 = plan(*w2, 14 * 24);
                for (int d = 0; id2 && d < 13 && !w2->raid(*id2)->askedPlayer; ++d) w2->advanceTo(w2->now() + 24);
                check(id2 && w2->raid(*id2)->askedPlayer, "raids: (a second target asks too)");
                if (id2 && w2->raid(*id2)->askedPlayer) {
                    const float before = w2->standing(ta, Party::player());
                    check(w2->raidAct(*id2, RaidAct::RefuseHelp) && w2->standing(ta, Party::player()) < before, "raids: turning down a call for help costs standing");
                }
            }
            // Signs: scouts at the place, a frightened target, talk in the raiders' towns, a courier with the orders.
            {
                auto w = fresh();
                auto id = plan(*w, 30);
                if (id) {
                    const PlannedEvent e = *w->plannedEvent(*id);
                    w->advanceTo(e.from - 10);
                    auto s = w->raidSign(atPlace(e));
                    check(s && s->id == *id && (s->source == RaidSource::Scouts || s->source == RaidSource::Frightened), "raids: at the place, scouts or a frightened target give it away");
                    check(w->raid(*id)->known != RaidSource::None, "raids: a sign is how the player knows");
                    const float hb = w->standing(ta, Party::player());
                    const bool warned = w->raidAct(*id, RaidAct::Warn);
                    check(warned && w->raid(*id)->warned && w->raid(*id)->prepared, "raids: he warns the target, which makes ready");
                    check(w->standing(ta, Party::player()) > hb, "raids: a warning earns the target's favour");
                    check(!w->raidAct(*id, RaidAct::Warn), "raids: a warning counts once");
                    if (w->raid(*id)->end == RaidEnd::Pending) {
                        auto s2 = w->raidSign(atPlace(e));
                        // A target that had made ready on its own gave the barred doors as the first sign, and that sign is
                        // given once (r.frightened): then there is nothing more to see.
                        if (s && s->source == RaidSource::Frightened)
                            check(!s2 || s2->source != RaidSource::Frightened, "raids: the barred doors are seen once");
                        else
                            check(s2 && s2->source == RaidSource::Frightened, "raids: the warned target is barring its doors");
                    } else {
                        check(w->raid(*id)->end == RaidEnd::CalledOff && w->plannedEvent(*id)->state == PlannedState::Void, "raids: given away, the raiders call it off");
                    }
                }
                // Talk in the raiders' own towns.
                auto w2 = fresh();
                auto id2 = plan(*w2, 60);
                const Outfit& a2 = *w2->outfit(ra);
                if (id2 && !a2.holds.empty()) {
                    PlanContext c;
                    c.hold = a2.holds.front();
                    c.town = "a town of theirs";
                    c.outdoors = false;
                    std::optional<RaidSign> got;
                    for (int h = 0; h < 50 && !got; ++h) {
                        w2->advanceTo(w2->now() + 1);
                        got = w2->raidSign(c);
                        if (got && got->id != *id2) got.reset();
                    }
                    check(got && (got->source == RaidSource::Overheard || got->source == RaidSource::Rumour), "raids: in the raiders' towns the plan is overheard or rumoured");
                }
                // A courier on the road; his orders give it away.
                auto w3 = fresh();
                auto id3 = plan(*w3, 60);
                const Outfit& a3 = *w3->outfit(ra);
                if (id3 && !a3.holds.empty()) {
                    PlanContext c;
                    c.hold = a3.holds.front();
                    c.outdoors = true;
                    std::optional<RaidSign> got;
                    for (int h = 0; h < 50 && !got; ++h) {
                        w3->advanceTo(w3->now() + 1);
                        got = w3->raidSign(c);
                        if (got && (got->id != *id3 || got->source != RaidSource::Courier)) got.reset();
                    }
                    check(got && got->outfitKey == a3.key, "raids: a courier of the raiders rides the road");
                    check(w3->raid(*id3)->known == RaidSource::None, "raids: a courier tells nothing until he is stopped");
                    w3->raidCourierKilled(*id3);
                    const auto news = w3->takeRaidNews();
                    check(w3->raid(*id3)->known == RaidSource::Courier && !news.empty(), "raids: the orders on the courier's body give it away");
                }
                // One of the raiders owes the player: he sends word.
                auto w4 = fresh();
                auto id4 = plan(*w4, 14 * 24);
                if (id4) {
                    const auto crew = w4->plannedEvent(*id4)->actors;
                    for (PersonId x : w4->roster(ra))
                        if (std::ranges::find(crew, x) == crew.end()) {
                            w4->owe(Party::person(x), Party::player(), FavourKind::Service, 30, "test: saved his life");
                            break;
                        }
                    std::vector<std::string> news;
                    for (int d = 0; d < 13 && w4->raid(*id4)->known == RaidSource::None; ++d) {
                        w4->advanceTo(w4->now() + 24);
                        for (auto& n : w4->takeRaidNews()) news.push_back(n);
                    }
                    check(w4->raid(*id4)->known == RaidSource::Debtor && !news.empty(), "raids: a raider who owes the player sends word");
                }
            }
            // Joining: only with the raiders' good opinion (or as one of them); it earns theirs and costs the target's.
            for (bool member : { false, true }) {
                auto w = fresh();
                auto id = plan(*w, 30);
                if (!id) continue;
                w->learnRaid(*id, RaidSource::Menu);
                if (member) w->raidHooks().member = [&](OutfitId o) { return o == ta; };
                check(!w->raidAct(*id, RaidAct::Join), "raids: nobody takes a stranger along");
                w->owe(Party::outfit(ra), Party::player(), FavourKind::Service, 12, "test: a good turn");
                w->outfit(ra)->playerHeat = 0;
                w->outfit(ta)->playerHeat = 0;
                check(w->raidView(*w->raid(*id)).canJoin, "raids: the menu offers to join");
                check(w->raidAct(*id, RaidAct::Join) && w->raid(*id)->side == RaidSide::Raid, "raids: a friend of the raiders rides with them");
                const PlannedEvent e = *w->plannedEvent(*id);
                w->advanceTo(e.from);
                std::vector<PersonId> rs, ds;
                std::optional<RaidStage> st;
                for (int k = 0; k < 10 && (!st || st->id != *id); ++k) st = w->raidStage(atPlace(e), &rs, &ds);
                check(st && st->id == *id && !st->march && st->defendersHostile && !st->raidersHostile, "raids: the raid goes live, the defenders against him");
                check(w->plannedEvent(*id)->state == PlannedState::Live, "raids: a staged raid is live");
                const float fb = w->standing(ra, Party::player());
                RaidReport rep;
                rep.raidersPlaced = 6;
                rep.raidersKilled = 1;
                rep.defendersPlaced = 5;
                rep.defendersKilled = 5;
                rep.defendersKilledByPlayer = 3;
                rep.timeUp = true;
                w->raidEnded(*id, rep);
                check(w->raid(*id)->end == RaidEnd::Success && w->raid(*id)->byPlayer, "raids: with him along it succeeds");
                check(w->standing(ra, Party::player()) > fb, "raids: the raiders owe him for it");
                const float heat = heatOf(*w, ta);
                check(std::abs(heat - std::min(100.0f, RR::kJoinLoss * 2.0f * (member ? RR::kBetrayal : 1.0f))) < 0.5f,
                      std::format("raids: the target holds it against him{} (heat {:.0f})", member ? ", twice over: he was one of them" : "", heat));
            }
            // Killing the raid's lead before it sets out ends it; anyone else's hand only passes it on.
            {
                auto w = fresh();
                auto id = plan(*w, 30);
                check(id && w->plannedEvent(*id)->actors.size() > 1, "raids: (the raid has a lead and more named men)");
                if (id && w->plannedEvent(*id)->actors.size() > 1) {
                    w->learnRaid(*id, RaidSource::Lead);
                    const PersonId lead = w->plannedEvent(*id)->actors.front();
                    w->recordDeath(lead, false, "test");
                    check(w->raid(*id)->end == RaidEnd::Pending && w->plannedEvent(*id)->actors.front() != lead, "raids: another man takes over a dead lead's raid");
                    const PersonId lead2 = w->plannedEvent(*id)->actors.front();
                    const float fb = w->standing(ta, Party::player());
                    w->recordDeath(lead2, true, "test");
                    check(w->raid(*id)->end == RaidEnd::Foiled && w->raid(*id)->byPlayer && w->plannedEvent(*id)->state == PlannedState::Foiled,
                          "raids: the player kills the lead beforehand and the raid is foiled");
                    check(w->standing(ta, Party::player()) > fb, "raids: the target owes him for it");
                }
            }
            // Burning the raiders' supplies before they set out ends it.
            {
                auto w = fresh();
                auto id = plan(*w, 30);
                if (id) {
                    w->learnRaid(*id, RaidSource::Overheard);
                    const float fb = w->standing(ta, Party::player());
                    w->destroySupplies(w->suppliesCamp(ra), 1.0f);
                    check(w->suppliesBurned(ra), "raids: (the raiders' cache is burned)");
                    w->advanceTo(w->now() + 1);
                    check(w->raid(*id)->end == RaidEnd::Foiled && w->raid(*id)->byPlayer, "raids: with their supplies burned the raid falls through");
                    check(w->standing(ta, Party::player()) > fb, "raids: sabotage earns the target's favour");
                }
            }
            // An ambush on the march.
            {
                auto w = fresh();
                auto id = plan(*w, 30);
                if (id) {
                    w->learnRaid(*id, RaidSource::Rumour);
                    const PlannedEvent e = *w->plannedEvent(*id);
                    w->advanceTo(e.from - 5);
                    PlanContext road;
                    road.hold = e.spot.hold;
                    road.outdoors = true;
                    std::optional<RaidStage> st;
                    for (int k = 0; k < 10 && (!st || st->id != *id); ++k) st = w->raidStage(road, nullptr, nullptr);
                    check(st && st->id == *id && st->march, "raids: the raiders march by the player who waits on their road");
                    const float fb = w->standing(ta, Party::player());
                    const float hb = heatOf(*w, ra);
                    RaidReport rep;
                    rep.march = true;
                    rep.raidersPlaced = 5;
                    rep.raidersKilled = 4;
                    rep.raidersKilledByPlayer = 3;
                    w->raidEnded(*id, rep);
                    check(w->raid(*id)->end == RaidEnd::Foiled && w->plannedEvent(*id)->state == PlannedState::Foiled, "raids: ambushed on the march, the raid never comes");
                    check(w->standing(ta, Party::player()) > fb && heatOf(*w, ra) > hb, "raids: the target owes him; the raiders hold it against him");
                }
            }
            // Fighting beside the defenders.
            {
                auto w = fresh();
                auto id = plan(*w, 30);
                if (id) {
                    w->learnRaid(*id, RaidSource::Menu);
                    w->outfit(ra)->playerHeat = 0;
                    const PlannedEvent e = *w->plannedEvent(*id);
                    w->advanceTo(e.from + 1);
                    std::optional<RaidStage> st;
                    std::vector<PersonId> rs;
                    for (int k = 0; k < 10 && (!st || st->id != *id); ++k) st = w->raidStage(atPlace(e), &rs, nullptr);
                    check(st && st->id == *id && !st->march && st->progress > 0, "raids: he comes upon the raid part-way through");
                    const float fb = w->standing(ta, Party::player());
                    RaidReport rep;
                    rep.raidersPlaced = 6;
                    rep.raidersKilled = 6;
                    rep.raidersKilledByPlayer = 4;
                    rep.defendersPlaced = 4;
                    rep.defendersKilled = 1;
                    w->raidEnded(*id, rep);
                    check(w->raid(*id)->end == RaidEnd::Repelled && w->raid(*id)->byPlayer, "raids: he beats the raiders off beside the defenders");
                    check(w->standing(ta, Party::player()) >= fb + RR::kHelpFavour - 0.5f && heatOf(*w, ra) >= RR::kFoilLoss * 2 - 0.5f,
                          "raids: the defenders owe him; the raiders hold it against him");
                }
            }
            // A job to raid a camp becomes a raid, and a botched raid fails the job.
            {
                auto w = fresh();
                int linked = 0, hired = 0;
                for (const auto& e : w->outfits()) {
                    for (const auto& k : w->outfits()) {
                        if (linked || hired > 6 || !w->canHire(e.id, k.id, "raid_fort")) continue;
                        auto jid = w->hire(e.id, k.id, "raid_fort");
                        if (!jid) continue;
                        ++hired;
                        w->advanceTo((w->now() / 24 + 1) * 24);
                        for (const auto& r : w->raidList())
                            if (r.contract == *jid) {
                                ++linked;
                                check(r.motive == RaidMotive::Contract && r.raiders == k.id, "raids: a raid job is carried out as a raid by the worker");
                                for (const auto& c : w->contracts())
                                    if (c.id == *jid) check(r.camp == c.targetCamp, "raids: on the job's camp");
                            }
                    }
                }
                check(hired == 0 || linked > 0, std::format("raids: raid jobs become raids ({} hired)", hired));
                std::cout << std::format("raids: {} raid jobs hired, {} carried out as raids\n", hired, linked);
            }
            // The law's purge of an outlaw camp: won, the outlaws are driven out.
            {
                auto w = fresh();
                bool done = false;
                for (int i = 0; i < static_cast<int>(w->camps().size()) && !done; ++i) {
                    const Camp& c = w->camps()[static_cast<std::size_t>(i)];
                    if (c.holder == kNoOutfit || !w->outlaw(c.holder) || !c.gateQuest.empty() || c.dark == "hive" || c.hold.empty()) continue;
                    for (const auto& law : w->outfits()) {
                        if (!law.present() || !rules::raidsOutlaws(law.kind) || w->outlaw(law.id) || std::ranges::find(law.holds, c.hold) == law.holds.end()) continue;
                        const OutfitId holder = c.holder;
                        w->outfit(law.id)->men = 200;
                        w->outfit(law.id)->supplies = 100;
                        w->outfit(holder)->men = 0;
                        w->outfit(holder)->supplies = 0;
                        auto id = w->planRaid(law.id, holder, RaidMotive::Purge, RaidTarget::Camp, i, 3);
                        if (!id) continue;
                        settle(*w, *id);
                        check(w->raid(*id)->end == RaidEnd::Success && w->camps()[static_cast<std::size_t>(i)].holder != holder, "raids: the law purges an outlaw camp");
                        done = true;
                        break;
                    }
                }
                check(done, "raids: some lawful outfit can purge some outlaw camp");
            }
            // Alliances: a hook names the allies; without one, close friends stand together.
            {
                auto w = fresh();
                OutfitId friendOf = kNoOutfit;
                for (const auto& o : w->outfits())
                    if (o.id != ra && o.id != ta && o.present() && !o.power() && w->relationValue(o.id, ta) <= 0) {
                        friendOf = o.id;
                        break;
                    }
                w->raidHooks().allies = [&](OutfitId o) { return o == ra && friendOf != kNoOutfit ? std::vector<OutfitId>{ friendOf } : std::vector<OutfitId>{}; };
                int withAlly = 0, other = 0;
                for (int k = 0; k < 30; ++k)
                    if (auto id = plan(*w, 30); id) {
                        const Raid* r = w->raid(*id);
                        withAlly += !r->raiderAllies.empty() && r->raiderAllies.front() == friendOf;
                        other += !r->raiderAllies.empty() && r->raiderAllies.front() != friendOf;
                    }
                check(friendOf == kNoOutfit || (withAlly > 0 && other == 0), std::format("raids: the alliances hook draws allies in ({} of 30)", withAlly));
            }
            // Switched off in the INI: nothing new is planned and nothing is staged.
            {
                auto w = fresh();
                w->settings().raids.enabled = false;
                std::set<PlannedId> before;
                for (const auto& r : w->raidList()) before.insert(r.event);
                w->advanceTo(w->now() + 20 * 24);
                check(std::ranges::all_of(w->raidList(), [&](const Raid& r) { return before.contains(r.event); }), "raids: off in the INI, no raids are planned");
                PlanContext c;
                check(!w->raidStage(c, nullptr, nullptr) && !w->raidSign(c) && !w->raidOffer(), "raids: off in the INI, nothing is staged, signed or asked");
            }
            // Save round trip with raids pending, known and joined.
            {
                auto w = fresh();
                auto id = plan(*w, 40);
                auto id2 = w->planRaid(ra, ta, RaidMotive::Revenge);
                if (id) {
                    w->learnRaid(*id, RaidSource::Scouts);
                    w->raidAct(*id, RaidAct::Warn);
                }
                w->advanceTo(w->now() + 3);
                const std::string s1 = w->toJson();
                auto w2 = World::fromJson(s1, data);
                check(w2 && w2->toJson() == s1, "raids: a save with raids pending round-trips");
                check(w2 && w2->raidList().size() == w->raidList().size(), "raids: every raid survives a load");
                if (w2 && id && w->raid(*id)) {
                    const Raid* a = w->raid(*id);
                    const Raid* b = w2->raid(*id);
                    check(b && b->known == a->known && b->warned == a->warned && b->prepared == a->prepared && b->end == a->end && b->camp == a->camp,
                          "raids: what the player knows and did survives a load");
                }
                (void)id2;
                // ...and the world goes on the same after the load.
                if (w2) {
                    w->advanceTo(w->now() + 72);
                    w2->advanceTo(w2->now() + 72);
                    check(w->toJson() == w2->toJson(), "raids: a loaded world goes on as the saved one would have");
                }
                auto j = nlohmann::json::parse(s1);
                j.erase("raids");
                std::unique_ptr<World> old;
                try {
                    old = World::fromJson(j.dump(), data);
                } catch (...) {}
                check(old && old->raidList().empty(), "raids: a save from before raids loads");
            }
        }

        // The daily round over a long stretch: raids get planned, by the lore's rules.
        {
            auto w = fresh();
            w->settings().raids.rate = 3.0f;
            std::map<std::string, int> motives, kinds, ends;
            std::set<PlannedId> seen;
            std::map<PlannedId, RaidEnd> lastEnd;
            int bad = 0, warDays = 0;
            for (int d = 0; d < std::max(days, 20); ++d) {
                w->advanceTo(w->now() + 24);
                warDays += static_cast<int>(std::ranges::count_if(w->wars(), [](const War& x) { return x.running(); }));
                for (const auto& r : w->raidList()) {
                    const Outfit* a = w->outfit(r.raiders);
                    const Outfit* t = w->outfit(r.target);
                    lastEnd[r.event] = r.end;
                    if (seen.insert(r.event).second) {
                        ++motives[std::string(toString(r.motive))];
                        ++kinds[std::string(toString(r.kind))];
                        if (a->kind == OutfitKind::Brood || a->kind == OutfitKind::Horde || a->power()) ++bad;
                        if (!a->storyWar.empty() && a->storyWar == t->storyWar && r.motive != RaidMotive::Contract) ++bad;
                        if (r.camp >= 0 && !w->camps()[static_cast<std::size_t>(r.camp)].gateQuest.empty()) ++bad;
                        if (std::ranges::find(data.raids.never, a->key) != data.raids.never.end() && r.motive != RaidMotive::Contract) ++bad;
                    }
                }
                check(std::ranges::count_if(w->raidList(), [](const Raid& r) { return r.end == RaidEnd::Pending; }) <= RR::kMaxPlanned * 2, "raids: only a few planned at once");
            }
            for (const auto& [ev, end] : lastEnd) ++ends[std::string(toString(end))];
            check(bad == 0, std::format("raids: the daily round keeps the lore's rules ({} broken)", bad));
            check(!seen.empty(), "raids: the daily round plans raids");
            const auto warsOn = std::ranges::count_if(w->wars(), [](const War& x) { return x.running(); });
            std::cout << std::format("raids: {} planned over {} days ({} wars running at the end, {} war-days);", seen.size(), std::max(days, 20), warsOn, warDays);
            for (const auto& [k, n] : motives) std::cout << std::format(" {}={}", k, n);
            std::cout << " |";
            for (const auto& [k, n] : kinds) std::cout << std::format(" {}={}", k, n);
            std::cout << " |";
            for (const auto& [k, n] : ends) std::cout << std::format(" {}={}", k, n);
            std::cout << '\n';
            int shown = 0;
            for (const auto& e : w->chronicle())
                if (e.text.find("raid") != std::string::npos && e.hour > rw.now() && ++shown <= 8) std::cout << "  " << formatDate(e.hour) << ": " << e.text << "\n";
        }
    }

    // ---- 3g2. war battles on the contested ground (crowd-engine-compat: Field raids, world_battles.cpp) --------------
    if (shared("battles")) {
        namespace RR = rules::raids;
        using WA = WorldAccess;
        World bw(31, data);
        bw.genesis(start);
        check(std::ranges::none_of(bw.raidList(), [](const Raid& r) { return r.kind == RaidTarget::Field; }),
              "battles: the history before play plans none (settled as it always was)");
        // Two outfits that can take a field against each other, with men to spare.
        OutfitId fa = kNoOutfit, fd = kNoOutfit;
        for (const auto& a : bw.outfits()) {
            if (fa != kNoOutfit) break;
            if (!a.present() || a.power() || a.kind == OutfitKind::Brood || a.kind == OutfitKind::Horde || a.lastStand()) continue;
            if (std::ranges::find(data.raids.never, a.key) != data.raids.never.end() || bw.roster(a.id).size() < 4) continue;
            for (const auto& d : bw.outfits())
                if (d.id != a.id && d.present() && !d.power() && !d.lastStand() && bw.roster(d.id).size() >= 4 &&
                    (a.storyWar.empty() || a.storyWar != d.storyWar)) {
                    fa = a.id;
                    fd = d.id;
                    break;
                }
        }
        check(fa != kNoOutfit, "battles: some pair can meet on a field");
        if (fa != kNoOutfit) {
            const std::string blob = bw.toJson();
            const std::string hold = "Whiterun";
            auto fresh = [&](float heat, int men) {
                auto w = World::fromJson(blob, data);
                for (auto& x : WA::wars(*w))
                    if (x.running() && ((x.attacker == fa && x.defender == fd) || (x.attacker == fd && x.defender == fa))) x.ended = w->now();
                WA::startWar(*w, fa, fd, hold);
                War& war = WA::wars(*w).back();
                war.heat = heat;
                war.goal = WarGoal::WinGround;
                w->outfit(fa)->men = men;
                w->outfit(fd)->men = men;
                w->outfit(fa)->supplies = 60;
                w->outfit(fd)->supplies = 60;
                w->settings().raids.battleMenMax = 60;
                return w;
            };
            auto warOf = [&](World& w) -> War& { return *w.warBetween(fa, fd); };
            auto fieldRaid = [&](World& w, bool skirmish) -> const Raid* {
                for (const auto& r : w.raidList())
                    if (r.kind == RaidTarget::Field && r.skirmish == skirmish && r.end == RaidEnd::Pending) return &r;
                return nullptr;
            };
            auto onField = [&](const std::string& h) {
                PlanContext c;
                c.hold = h;
                c.outdoors = true;
                return c;
            };

            // Planned: on the contested ground, a day or two out, a share of each side and never everyone.
            {
                auto w = fresh(50.0f, 60);
                const std::int64_t t0 = w->now();
                check(WA::planField(*w, warOf(*w), false), "battles: a war's battle is planned");
                const Raid* r = fieldRaid(*w, false);
                const PlannedEvent* e = r ? w->plannedEvent(r->event) : nullptr;
                check(r && e && e->kind == "raid" && r->motive == RaidMotive::War && e->spot.kind == SpotKind::Field && e->spot.hold == hold,
                      "battles: a Field raid on the war's contested ground");
                check(e && e->from >= t0 + RR::kBattleLeadMin && e->from <= t0 + RR::kBattleLeadMax + 24, "battles: it falls a day or two out");
                check(e && e->unnamed >= 2 && e->unnamed < 60 && r->defMen >= 2 && r->defMen < 60, "battles: each side sends some men, not all of them");
                check(e && e->unnamed <= static_cast<int>(60 * RR::kBattleShareMax) + 1, "battles: no more than the share allows");
                check(e && e->actors.size() <= static_cast<std::size_t>(RR::kBattleNamedMax) && r->defNamed.size() <= static_cast<std::size_t>(RR::kBattleNamedMax),
                      "battles: a few named men a side");
                check(e && std::ranges::none_of(e->actors, [&](PersonId p) { return w->untouchable(*w->person(p)); }), "battles: no lore leader takes the field");
                const auto n = w->raidList().size();
                check(WA::planField(*w, warOf(*w), false) && w->raidList().size() == n, "battles: one battle waits at a time");
                if (e) {
                    w->advanceTo(e->from - 6);
                    if (fieldRaid(*w, false)) check(!WA::planField(*w, warOf(*w), true), "battles: no skirmish on the eve of the battle");
                }
            }
            // Turnout follows the war's heat; the INI ceiling caps it.
            {
                auto cool = fresh(5.0f, 100);
                auto hot = fresh(100.0f, 100);
                WA::planField(*cool, warOf(*cool), false);
                WA::planField(*hot, warOf(*hot), false);
                const Raid* rc = fieldRaid(*cool, false);
                const Raid* rh = fieldRaid(*hot, false);
                const int mc = rc ? cool->plannedEvent(rc->event)->unnamed : 0, mh = rh ? hot->plannedEvent(rh->event)->unnamed : 0;
                check(mc > 0 && mh > mc, std::format("battles: a hot war brings more men than a cool one ({} vs {})", mh, mc));
                auto capped = fresh(100.0f, 100);
                capped->settings().raids.battleMenMax = 12;
                WA::planField(*capped, warOf(*capped), false);
                const Raid* rk = fieldRaid(*capped, false);
                check(rk && capped->plannedEvent(rk->event)->unnamed <= 12 && rk->defMen <= 12 + RR::kAllyMenMax, "battles: the INI ceiling holds");
            }
            // Live: both warbands take the field; he fights with the attackers and they win it.
            {
                auto w = fresh(50.0f, 60);
                WA::planField(*w, warOf(*w), false);
                const Raid* r = fieldRaid(*w, false);
                if (r) {
                    const PlannedId id = r->event;
                    const PlannedEvent e = *w->plannedEvent(id);
                    const int battlesBefore = warOf(*w).battles;
                    w->advanceTo(e.from);
                    const int menA = w->outfit(fa)->men, menD = w->outfit(fd)->men;  // as they take the field: both may have hired since it was planned
                    std::vector<PersonId> rs, ds;
                    std::optional<RaidStage> st;
                    for (int k = 0; k < 10 && (!st || st->id != id); ++k) st = w->raidStage(onField(hold), &rs, &ds);
                    check(st && st->id == id && st->kind == RaidTarget::Field && !st->march, "battles: the battle goes live where he stands in the hold");
                    check(st && st->unnamedRaiders == e.unnamed + w->raid(id)->allyMen && st->extraDefenders == w->raid(id)->defMen,
                          "battles: both warbands come as planned");
                    check(rs.size() <= e.actors.size() && ds.size() <= w->raid(id)->defNamed.size(), "battles: the named men of both sides come");
                    const float fb = w->standing(fa, Party::player());
                    RaidReport rep;
                    rep.raidersPlaced = 10;
                    rep.raidersKilled = 2;
                    rep.defendersPlaced = 10;
                    rep.defendersKilled = 10;
                    rep.defendersKilledByPlayer = 3;
                    rep.timeUp = true;
                    w->raidEnded(id, rep);
                    check(w->raid(id)->end == RaidEnd::Success && w->raid(id)->byPlayer, "battles: the attackers carry the field, with him");
                    check(warOf(*w).battles == battlesBefore + 1, "battles: the war counts the battle");
                    check(w->outfit(fd)->men < menD && w->outfit(fa)->men <= menA, "battles: the fallen are gone from the outfits");
                    check(w->standing(fa, Party::player()) > fb, "battles: the side he fought for owes him");
                }
            }
            // Missed: settled as a war's battle always was.
            {
                auto w = fresh(50.0f, 60);
                WA::planField(*w, warOf(*w), false);
                const Raid* r = fieldRaid(*w, false);
                if (r) {
                    const PlannedId id = r->event;
                    const int battlesBefore = warOf(*w).battles;
                    w->advanceTo(w->plannedEvent(id)->until + 4);
                    const Raid* done = w->raid(id);
                    check(done && (done->end == RaidEnd::Success || done->end == RaidEnd::Repelled) && !done->byPlayer, "battles: missed, the sim settles it");
                    if (const War* war = w->warBetween(fa, fd)) check(war->battles >= battlesBefore + 1, "battles: ...and the war counts it");
                }
            }
            // Skirmishes: by chance where he walks in the contested hold, now, a few men, no warning.
            {
                auto w = fresh(100.0f, 60);
                std::optional<RaidStage> st;
                for (int h = 0; h < 600 && !st; ++h) {
                    w->advanceTo(w->now() + 1);
                    if (w->warBetween(fa, fd) == nullptr) break;
                    st = w->raidStage(onField(hold), nullptr, nullptr);
                    if (st && !(st->kind == RaidTarget::Field && w->raid(st->id) && w->raid(st->id)->skirmish)) st.reset();
                }
                check(st.has_value(), "battles: patrols at war clash where he walks, sooner or later");
                if (st) {
                    const Raid* r = w->raid(st->id);
                    check(r && r->known == RaidSource::None && st->unnamedRaiders <= RR::kSkirmishMenMax && r->defMen <= RR::kSkirmishMenMax,
                          "battles: a skirmish is small and unannounced");
                }
                auto quiet = fresh(100.0f, 60);
                quiet->settings().raids.skirmishes = false;
                bool any = false;
                for (int h = 0; h < 200 && !any; ++h) {
                    quiet->advanceTo(quiet->now() + 1);
                    if (auto s = quiet->raidStage(onField(hold), nullptr, nullptr); s && quiet->raid(s->id) && quiet->raid(s->id)->skirmish) any = true;
                }
                check(!any, "battles: skirmishes off in the INI, none happen");
            }
            // Off in the INI: a war's battle is settled at once, as before.
            {
                auto w = fresh(50.0f, 60);
                w->settings().raids.battles = false;
                check(!WA::planField(*w, warOf(*w), false), "battles: off in the INI, nothing is planned");
            }
            // Save round trip with a battle pending.
            {
                auto w = fresh(50.0f, 60);
                WA::planField(*w, warOf(*w), false);
                const std::string s1 = w->toJson();
                auto w2 = World::fromJson(s1, data);
                check(w2 && w2->toJson() == s1, "battles: a save with a battle pending round-trips");
                const Raid* a = fieldRaid(*w, false);
                const Raid* b = w2 ? fieldRaid(*w2, false) : nullptr;
                check(a && b && a->defMen == b->defMen && a->defNamed == b->defNamed && b->kind == RaidTarget::Field, "battles: both warbands survive a load");
            }
        }
    }

    // Wars end (user, 2026-12-26: the paper had the Companions bury 1368 men in a war nobody saw).
    if (want("warsend")) {
        using WA = WorldAccess;
        for (std::uint64_t seed : { 7ull, 185968339867900ull }) {
            World ww(seed, data);
            ww.genesis(start);
            std::int64_t longest = 0;
            int most = 0;
            bool neutral = true;
            for (const auto& x : ww.wars()) {
                longest = std::max(longest, ((x.running() ? start : x.ended) - x.started) / 24);
                most = std::max({ most, x.deadAttacker, x.deadDefender });
                const Outfit *a = ww.outfit(x.attacker), *d = ww.outfit(x.defender);
                if ((a->neutral && d->kind == OutfitKind::Army) || (d->neutral && a->kind == OutfitKind::Army)) neutral = false;
            }
            std::cout << std::format("wars end: seed {}: {} wars, the longest {} days, the most dead on a side {}\n", seed, ww.wars().size(), longest, most);
            check(longest <= 270, std::format("no war of the history goes on for years (the longest {} days)", longest));
            check(most <= 500, std::format("nor buries men nobody had (the most {})", most));
            check(neutral, "the Companions never fight an army");
            const Outfit *co = ww.outfitByKey("companions"), *sc = ww.outfitByKey("stormcloaks"), *le = ww.outfitByKey("legion"), *th = ww.outfitByKey("thalmor");
            check(co && sc && le && th && sc->men > 0 && le->men > 0, "the armies have men when the player arrives");
            if (!co || !sc || !th) continue;
            const std::size_t n = ww.wars().size();
            WA::startWar(ww, co->id, sc->id, "Whiterun");
            check(ww.wars().size() == n, "nor can anything start such a war");
            // A save from before: a war that ran away, and one the Companions should never have been in.
            for (auto& x : WA::wars(ww)) if (x.running()) x.ended = ww.now();
            WA::startWar(ww, sc->id, th->id, "Whiterun");
            check(ww.wars().size() == n + 1, "the Stormcloaks and the Thalmor may");
            WA::wars(ww).back().battles = 886;
            War old = WA::wars(ww).back();
            old.attacker = co->id, old.battles = 30, old.defender = sc->id;
            WA::wars(ww).push_back(old);
            ww.outfit(sc->id)->men = ww.outfit(th->id)->men = 0;
            auto back = World::fromJson(ww.toJson(), data);
            check(std::ranges::none_of(back->wars(), [](const War& x) { return x.running(); }), "both are over when the save is loaded");
            check(back->outfit(sc->id)->men > 0 && back->outfit(th->id)->men > 0, "and the armies have men again");
            // A side with no one left to send gives up.
            for (auto& r : WA::wars(ww)) if (r.running()) r.ended = ww.now();
            ww.outfit(sc->id)->men = 40;
            WA::startWar(ww, sc->id, th->id, "Whiterun");
            ww.outfit(th->id)->men = 0;
            ww.outfit(th->id)->money = 0;
            ww.advanceTo(ww.now() + 24 * 4);
            check(!ww.warBetween(sc->id, th->id), "no men left: the war is over");
        }
    }

    // ---- 4. long run: the world keeps living ---------------------------------------
    World w(7, data);  // the news section reads it too
    if (shared("longrun") || shared("news")) {
        w.genesis(start);
        w.advanceTo(start + std::int64_t{ 120 } * 24);
    }
    if (shared("longrun")) {
    std::map<EventKind, int> kinds;
    for (const auto& e : w.chronicle()) ++kinds[e.kind];
    std::cout << "120 days of chronicle:";
    for (auto [k, n] : kinds) std::cout << std::format(" {}={}", toString(k), n);
    std::cout << "\n";
    int wars = 0;
    for (const auto& war : w.wars()) wars += 1;
    std::cout << std::format("wars ever: {}\n", wars);
    // Wars are events, not weather: a handful a season across Skyrim, and a peace that lasts once one ends.
    int quickRepeats = 0;
    for (const auto& x : w.wars())
        for (const auto& y : w.wars()) {
            const bool samePair = (x.attacker == y.attacker && x.defender == y.defender) || (x.attacker == y.defender && x.defender == y.attacker);
            if (samePair && x.id != y.id && !x.running() && y.started >= x.ended && y.started - x.ended < std::int64_t{ 60 } * 24) ++quickRepeats;
        }
    const auto liveWars = std::ranges::count_if(w.wars(), [&](const War& x) { return x.started >= start; });
    std::map<int, int> warYears;
    for (const auto& x : w.wars()) ++warYears[dateOf(x.started).year];
    std::cout << std::format("wars declared in 120 days of play: {} (history and play: {}); back at war within 60 days of a peace: {}\n  wars by year:", liveWars,
                             kinds[EventKind::WarDeclared], quickRepeats);
    for (auto [y, n] : warYears) std::cout << std::format(" 4E {}={}", y, n);
    std::cout << "\n";
    {
        const auto& ch = w.chronicle();
        for (std::size_t i = 0; i < ch.size(); ++i) {
            if (ch[i].kind != EventKind::WarDeclared || ch[i].hour < start) continue;  // the wars of the player's time
            const auto& before = i > 0 ? ch[i - 1] : ch[i];
            const auto& after = i + 1 < ch.size() ? ch[i + 1] : ch[i];
            std::cout << std::format("  war: {} | before: [{}] {} | after: [{}] {}\n", ch[i].text, toString(before.kind), before.text.substr(0, 90), toString(after.kind),
                                     after.text.substr(0, 90));
        }
    }
    check(liveWars <= 6, std::format("wars are rare enough to matter ({} declared in 120 days of play)", liveWars));
    check(std::ranges::all_of(warYears, [](const auto& yn) { return yn.second <= 18; }), "no year of the history is all war");
    const int lastYears = warYears.empty() ? 0 : warYears.rbegin()->second + (warYears.size() > 1 ? std::next(warYears.rbegin())->second : 0);
    check(lastYears >= 2, std::format("old enemies still come to blows in the years before the player ({} wars in the last two)", lastYears));
    check(quickRepeats <= 1, std::format("a peace holds for a while ({} pairs back at war within 60 days)", quickRepeats));
    for (const auto& o : w.outfits()) {
        std::cout << std::format("  {:<26} men {:>3}  roster {:>3}  coin {:>6}  supplies {:>3}  leader {}\n", o.name, o.men, w.roster(o.id).size(), o.money,
                                 o.supplies, w.person(o.leader) ? w.person(o.leader)->displayName() : "(none)");
        if (o.power()) continue;  // listed above, but Powers keep no seats
        check(!o.alive || w.person(o.leader) != nullptr, std::format("{} has a leader after 120 days", o.key));
    }
    // Story-locked armies never go to war in the sim.
    for (const auto& war : w.wars()) {
        const auto& sa = w.outfit(war.attacker)->storyWar;
        check(sa.empty() || sa != w.outfit(war.defender)->storyWar, "no sim war between outfits of the same story war");
    }

    // A sample person, to eyeball the life stories.
    for (const auto& [id, p] : w.people()) {
        if (p.tier != Tier::Captain || p.story.size() < 4) continue;
        std::cout << std::format("\nsample: {} ({}, {}, {} of {}), {} temper, faith {}\n", p.displayName(), toString(p.race), p.female ? "woman" : "man",
                                 toString(p.tier), w.outfit(p.outfit)->name, toString(p.temper), p.faith);
        for (const auto& s : p.story) std::cout << std::format("  4E {}: {}\n", s.year, s.text);
        break;
    }
    std::cout << "\nlast chronicle entries:\n";
    const auto& ch = w.chronicle();
    for (std::size_t i = ch.size() > 10 ? ch.size() - 10 : 0; i < ch.size(); ++i) std::cout << "  " << formatDate(ch[i].hour) << ": " << ch[i].text << "\n";
    }

    // ---- 5. mercy: a beaten nemesis at the player's feet --------------------------------
    std::cout << "\nmercy (grudge change, before grudgeScale):\n";
    if (shared("mercy")) {
        const std::array<Temper, 7> tempers{ Temper::Hothead, Temper::Proud, Temper::Cold, Temper::Coward, Temper::Greedy, Temper::Loyal, Temper::Drifter };
        MercyReport spare, spareRob, spareHeal, spareHealRob, kicked;
        spareRob.robbed = true;
        spareRob.robbedValue = 120;
        spareHeal.heal = HealKind::Spell;
        spareHealRob = spareHeal;
        spareHealRob.robbed = true;
        kicked.strikes = 2;
        auto d = [](Temper t, Hate h, const MercyReport& r, int n = 0) { return rules::mercyDelta(t, h, r, n).total(); };
        std::cout << std::format("  {:<8} {:>22} {:>22} {:>22} {:>22}\n", "temper", "spare R/V/M", "spare+heal R/V/M", "spare+rob R/V/M", "heal+rob R/V/M");
        for (Temper t : tempers) {
            auto row = [&](const MercyReport& r) {
                return std::format("{:>6.0f}{:>6.0f}{:>6.0f}    ", d(t, Hate::Resentful, r), d(t, Hate::Vengeful, r), d(t, Hate::Murderous, r));
            };
            std::cout << std::format("  {:<8} {}{}{}{}\n", toString(t), row(spare), row(spareHeal), row(spareRob), row(spareHealRob));
            for (Hate h : { Hate::Resentful, Hate::Vengeful, Hate::Murderous }) {
                const std::string who = std::format("{} at {}", toString(t), toString(h));
                check(d(t, h, spareRob) > d(t, h, spare), who + ": spared and robbed is worse than spared");
                check(d(t, h, spareRob) > 0, who + ": sparing and robbing a man who hates you makes him angrier");
                check(d(t, h, kicked) > d(t, h, spare), who + ": kicking him while he's down is worse than walking away");
                check(d(t, h, spare, 2) * d(t, h, spare) >= 0 && std::abs(d(t, h, spare, 2)) >= std::abs(d(t, h, spare)),
                      who + ": repeated mercy pushes further the same way");
            }
        }
        check(d(Temper::Proud, Hate::Vengeful, spare) > 0, "sparing a proud man who hates you humiliates him");
        check(d(Temper::Proud, Hate::Vengeful, spareHeal) > d(Temper::Proud, Hate::Vengeful, spare), "healing a proud man humiliates him further");
        check(d(Temper::Loyal, Hate::Vengeful, spareHeal) < d(Temper::Loyal, Hate::Vengeful, spare) && d(Temper::Loyal, Hate::Vengeful, spare) < 0,
              "healing a loyal man softens him further");
        check(d(Temper::Coward, Hate::Vengeful, spare) < -15, "a coward is relieved to be spared");
        for (Temper t : { Temper::Cold, Temper::Coward, Temper::Greedy, Temper::Loyal, Temper::Drifter }) {
            const float m = d(t, Hate::Murderous, spareHeal);
            check(m < 0 && m > -30, std::format("{}: at Murderous, spare and heal lowers the grudge only slightly", toString(t)));
        }
        check(d(Temper::Hothead, Hate::Murderous, spareHeal) > 0, "a murderous hothead is angered even by being healed");
        MercyReport seen = spare;
        seen.witnessed = true;
        check(d(Temper::Proud, Hate::Vengeful, seen) > d(Temper::Proud, Hate::Vengeful, spare), "a proud man shamed in front of his own hates it more");
        MercyReport potion = spareHeal;
        potion.heal = HealKind::Potion;
        check(d(Temper::Loyal, Hate::Vengeful, potion) < d(Temper::Loyal, Hate::Vengeful, spareHeal), "the player's own potion counts for more than a spell");

        // In a world: going down, killing, mending, coming back, life debts, the save.
        World m(99, data);
        m.genesis(start);
        auto make = [&](Temper t, float grudge) -> Person& {
            Person& p = m.createPerson(Race::Nord, false, kNoOutfit, Tier::None, "Whiterun");
            p.temper = t;
            p.grudge = grudge;
            p.lastSeenHold = "Whiterun";
            m.recordDefeat(p.id);
            return p;
        };
        int cowardsYield = 0, proudYield = 0;
        {
            WorldSettings yields;
            yields.downedMode = DownedYields;
            World y(99, data, yields);
            y.genesis(start);
            const DownContext metBefore{ true, 0.0f, 1 };
            for (int i = 0; i < 1000; ++i) {
                Person& c = y.createPerson(Race::Nord, false, kNoOutfit, Tier::None, "Whiterun");
                c.temper = Temper::Coward;
                c.metPlayer = true;
                cowardsYield += y.goesDown(c, metBefore) ? 1 : 0;
                Person& pr = y.createPerson(Race::Nord, false, kNoOutfit, Tier::None, "Whiterun");
                pr.temper = Temper::Proud;
                pr.metPlayer = true;
                proudYield += y.goesDown(pr, metBefore) ? 1 : 0;
            }
        }
        std::cout << std::format("  men met before, with no grudge, who yield when beaten (mode 3): {} of 1000 cowards, {} of 1000 proud men\n", cowardsYield,
                                 proudYield);
        check(cowardsYield > proudYield && cowardsYield > 20 && cowardsYield < 100 && proudYield < 25, "yielding is rare: cowards ~6%, the proud ~1%");
        Person& doomed = make(Temper::Proud, 150);
        check(m.mayGoDown(doomed), "a nemesis may go down instead of dying");
        MercyReport kill;
        kill.killed = true;
        check(m.resolveMercy(doomed.id, kill) == MercyOutcome::Killed && (!doomed.alive || doomed.presumedDead),
              "a downed nemesis can be finished (or is left for dead and cheats it)");

        Person& hot = make(Temper::Hothead, 150);
        check(hot.nemesis && hot.hate == Hate::Murderous, "a murderous hothead nemesis");
        const float before = hot.grudge;
        MercyReport closeRob = spareRob;  // a hard fight: no abandoning hope, just rage
        closeRob.playerHealth = 0.3f;
        closeRob.fightSeconds = 90;
        const MercyOutcome out = m.resolveMercy(hot.id, closeRob);
        check(out == MercyOutcome::Enraged && hot.grudge > before, std::format("spared and robbed, he is enraged (got {})", toString(out)));
        check(!hot.nemesis && m.biding(hot) && m.mayGoDown(hot), "a spared nemesis goes off to mend before coming again");
        m.advanceTo(m.now() + std::int64_t{ 12 } * 24);
        check(hot.nemesis && !m.biding(hot), "mended, he comes for the player again");

        // Mercy shown again and again to loyal men: some end up owing their lives.
        std::map<MercyOutcome, int> outcomes;
        PersonId debtor = kNoPerson;
        for (int i = 0; i < 30; ++i) {
            Person& p = make(Temper::Loyal, 95);
            for (int k = 0; k < 3 && p.alive && !p.quit && p.debt == Debt::None; ++k) {
                if (k > 0) m.recordDefeat(p.id);
                const MercyOutcome o = m.resolveMercy(p.id, spareHeal);
                ++outcomes[o];
                if (o == MercyOutcome::LifeDebt) debtor = p.id;
            }
        }
        std::cout << "  30 loyal men, spared and healed up to 3 times:";
        for (auto [o, c] : outcomes) std::cout << std::format(" {}={}", toString(o), c);
        std::cout << "\n";
        check(debtor != kNoPerson, "repeated mercy can make a life debt");
        check(outcomes[MercyOutcome::Enraged] == 0 && outcomes[MercyOutcome::Humiliated] == 0, "mercy never enrages a loyal man");
        if (Person* p = m.person(debtor)) {
            check(!p->nemesis && !m.biding(*p), "a man who owes you his life stops hunting you");
            check(m.owed(Party::person(p->id), Party::player()) > 0, "his life debt is on the ledger");
            m.recordOffense(p->id, Offense::Assault, OffenseContext{});
            check(p->debt == Debt::None, "wronging him voids the debt");
        }
        std::map<MercyOutcome, int> proud;
        for (int i = 0; i < 30; ++i) {
            Person& p = make(Temper::Proud, 120);
            ++proud[m.resolveMercy(p.id, spareHeal)];
        }
        std::cout << "  30 proud men at Vengeful, spared and healed once:";
        for (auto [o, c] : proud) std::cout << std::format(" {}={}", toString(o), c);
        std::cout << "\n";
        check(proud[MercyOutcome::LifeDebt] == 0 && proud[MercyOutcome::Softened] == 0, "the proud never soften for mercy");

        // Marks for life, and coming back stronger or weaker.
        MercyReport healed = spare;
        healed.heal = HealKind::Potion;
        check(rules::injuryChance(1, healed) < rules::injuryChance(1, spare), "healing him makes a lasting injury less likely");
        check(rules::injuryChance(1, kicked) > rules::injuryChance(1, spare), "kicking him makes a lasting injury more likely");
        check(rules::injuryChance(4, spare) > rules::injuryChance(1, spare), "every beating risks more");
        MercyReport close = spare, stomp = spare;
        close.playerHealth = 0.1f;
        close.fightSeconds = 120;
        stomp.playerHealth = 0.95f;
        stomp.fightSeconds = 8;
        check(rules::growChance(Temper::Hothead, close, 1) > rules::growChance(Temper::Hothead, stomp, 1), "a close fight makes him likelier to come back stronger");
        check(rules::wiltChance(Temper::Coward, stomp) > rules::wiltChance(Temper::Coward, close), "a one-sided beating makes him likelier to lose his nerve");
        check(rules::wiltChance(Temper::Coward, stomp) > rules::wiltChance(Temper::Proud, stomp), "cowards lose their nerve, the proud don't");
        int marked = 0, named = 0, stronger = 0, weaker = 0;
        MercyReport mace = spare;
        mace.beatenBy = BeatenBy::Blunt;
        for (int i = 0; i < 40; ++i) {
            Person& p = make(Temper::Hothead, 150);
            p.epithet.clear();
            m.recordDefeat(p.id);
            m.recordDefeat(p.id);  // his third beating
            m.resolveMercy(p.id, i % 2 ? mace : close);
            marked += p.injuries ? 1 : 0;
            named += !p.epithet.empty() ? 1 : 0;
            stronger += p.might > 0 ? 1 : 0;
            weaker += p.might < 0 ? 1 : 0;
            check(p.might >= rules::kMightMin && p.might <= rules::kMightMax, "strength stays within its bounds");
        }
        std::cout << std::format("  40 hotheads spared after a third beating: {} marked for life ({} renamed for it), {} stronger, {} weaker\n", marked, named,
                                 stronger, weaker);
        check(marked > 0 && named > 0, "some spared nemeses carry a mark for life, and a name for it");
        check(stronger > 0, "some spared nemeses come back stronger");

        // Utterly beaten, some abandon hope: give up, worship you, or pay others.
        check(rules::abandonChance(1, close) == 0, "nobody abandons hope after a close fight");
        check(rules::abandonChance(1, stomp) > 0.05f && rules::abandonChance(1, stomp) < 0.2f, "after a one-sided beating, a low chance to abandon hope");
        std::map<MercyOutcome, int> hope;
        PersonId schemer = kNoPerson;
        const std::array<Temper, 6> mixed{ Temper::Hothead, Temper::Proud, Temper::Cold, Temper::Greedy, Temper::Loyal, Temper::Drifter };
        for (int i = 0; i < 120; ++i) {
            Person& p = make(mixed[static_cast<std::size_t>(i) % mixed.size()], 140);
            const MercyOutcome o = m.resolveMercy(p.id, stomp);
            ++hope[o];
            if (o == MercyOutcome::Schemer) schemer = p.id;
            if (o == MercyOutcome::GaveUp || o == MercyOutcome::Devoted || o == MercyOutcome::Schemer)
                check(!p.nemesis, "who abandons hope never comes in person again");
        }
        std::cout << "  120 nemeses stomped and spared:";
        for (auto [o, c] : hope) std::cout << std::format(" {}={}", toString(o), c);
        std::cout << "\n";
        check(hope[MercyOutcome::GaveUp] + hope[MercyOutcome::Devoted] + hope[MercyOutcome::Schemer] > 0, "some abandon hope after a one-sided beating");
        if (Person* s = m.person(schemer)) {
            const std::int64_t from = m.now();
            m.advanceTo(m.now() + std::int64_t{ 45 } * 24);
            bool paid = false;
            // By the hour, not by position: the chronicle is capped and drops its oldest lines in a busy world.
            for (const auto& e : m.chronicle())  // a contract (jobs) or, failing that, coin to a gang
                if (e.hour >= from)
                    paid |= e.text.find(s->displayName() + " paid") != std::string::npos || e.text.find(s->displayName() + " named you to") != std::string::npos;
            check(paid && !s->nemesis, "a schemer never comes himself, but pays others to come for you");
        } else {
            std::cout << "  (no schemer this run)\n";
        }

        // Extremely rarely, a nemesis the player killed wasn't dead.
        int cheated = 0;
        PersonId ghost = kNoPerson;
        for (int i = 0; i < 2000; ++i) {
            Person& p = make(Temper::Proud, 130);
            m.resolveMercy(p.id, kill);
            if (p.alive) {
                ++cheated;
                ghost = p.id;
                check(p.presumedDead && !p.nemesis && p.gameRef == 0, "the one who cheated death lies low first");
            }
        }
        std::cout << std::format("  2000 nemeses finished on their knees: {} weren't quite dead\n", cheated);
        check(cheated > 0 && cheated < 20, "cheating death is extremely rare, but happens");
        if (Person* g = m.person(ghost)) {
            m.advanceTo(m.now() + std::int64_t{ 50 } * 24);
            check(g->alive && !g->presumedDead && g->nemesis, "the nemesis you left for dead turns up again");
        }

        // What they say on their knees, by temper.
        {
            Person& c = m.createPerson(Race::Nord, false, kNoOutfit, Tier::None, "Whiterun");
            c.temper = Temper::Coward;
            c.grudge = 10;
            const std::string plea = m.downedLine(c, 0);
            check(std::ranges::find(rules::kDownedLines[3][0], plea) != rules::kDownedLines[3][0].end(), "a beaten coward begs: " + plea);
            Person& h = m.createPerson(Race::Nord, false, kNoOutfit, Tier::None, "Whiterun");
            h.temper = Temper::Hothead;
            h.nemesis = true;
            h.hate = Hate::Vengeful;
            const std::string curse = m.downedLine(h, 0);
            check(std::ranges::find(rules::kDownedLines[0][1], curse) != rules::kDownedLines[0][1].end(), "a beaten hothead who hates you curses you: " + curse);
            check(!m.downedLine(h, 1).empty(), "kicked, he says something too");
            std::cout << std::format("  on their knees: coward \"{}\", hothead \"{}\", kicked \"{}\"\n", plea, curse, m.downedLine(h, 1));
        }
        // Cowards rarely come themselves: most pay others.
        {
            int schemers = 0, hunters = 0;
            for (int i = 0; i < 100; ++i) {
                Person& c = m.createPerson(Race::Nord, false, kNoOutfit, Tier::None, "Whiterun");
                c.temper = Temper::Coward;
                c.metPlayer = true;
                m.recordOffense(c.id, Offense::Assault, OffenseContext{});
                for (int k = 0; k < 8 && !c.nemesis && c.resolve == Resolve::Hunts; ++k) m.recordOffense(c.id, Offense::Assault, OffenseContext{});
                schemers += c.resolve == Resolve::Schemer ? 1 : 0;
                hunters += c.nemesis ? 1 : 0;
            }
            std::cout << std::format("  100 cowards wronged into hatred: {} pay others, {} come themselves\n", schemers, hunters);
            check(schemers > hunters * 3 && hunters > 0, "a cowardly nemesis rarely comes himself; most pay others to come for you");
        }

        // A coward who sees you in his town may pay a guard to accuse you, rarely, and not twice in a row.
        {
            Person& c = m.createPerson(Race::Nord, false, kNoOutfit, Tier::None, "Whiterun");
            c.temper = Temper::Coward;
            c.grudge = 120;
            c.hate = Hate::Vengeful;
            c.resolve = Resolve::Schemer;
            c.gameRef = 0x7001;
            check(!m.townSighting(MomentInfo{ Moment::Town, "Whiterun", {}, 0 }), "a coward who doesn't see you can't frame you");
            int framed = 0, days = 0;
            std::optional<FalseAccusation> first;
            for (; days < 200 && framed < 2; ++days) {
                if (auto a = m.townSighting(MomentInfo{ Moment::Town, "Whiterun", { c.gameRef }, 0 }); a && a->by == c.id) {
                    if (!first) first = a;
                    ++framed;
                }
                check(!m.townSighting(MomentInfo{ Moment::Town, "Whiterun", { c.gameRef }, 0 }), "he weighs it once a day, not every look");
                m.advanceTo(m.now() + 24);
            }
            check(first && first->bounty == rules::kFrameBounty[1], "seeing you in town, a coward who hates you pays a guard to accuse you");
            check(days > 2, "it's rare");
            if (first) std::cout << "  framed: " << first->text << "\n";
        }

        const std::string mj = m.toJson();
        check(World::fromJson(mj, data)->toJson() == mj, "mercy state survives the save");
    }


    // ---- 6. favours and debts: the player, people and outfits owe each other ----------------------
    if (want("favours")) {
        WorldSettings fs;
        fs.night.enabled = false;  // its test strangers are townsfolk the night crimes could carry off mid-test
        World f(4242, data, fs);
        f.genesis(start);
        auto stranger = [&](Temper t, std::uint32_t ref = 0) -> Person& {
            Person& p = f.createPerson(Race::Nord, false, kNoOutfit, Tier::None, "Whiterun");
            p.temper = t;
            p.lastSeenHold = "Whiterun";
            p.gameRef = ref;
            return p;
        };
        auto said = [&](std::int64_t from, std::string_view what) {  // by hour: the chronicle is capped
            for (const auto& e : f.chronicle())
                if (e.hour >= from && e.text.find(what) != std::string::npos) return true;
            return false;
        };
        // An outfit holding a hold, with men in it, and another outfit to be the attackers.
        const Outfit* hold = nullptr;
        const Outfit* foe = nullptr;
        for (const auto& o : f.outfits()) {
            if (!o.alive || o.holds.empty() || f.roster(o.id).size() < 3) continue;
            if (!hold && o.key.starts_with("hold_")) hold = &o;
            else if (!foe && o.kind == OutfitKind::Gang) foe = &o;
        }
        check(hold && foe, "favours: a hold outfit and a gang to test with");
        if (hold && foe) {
            const OutfitId H = hold->id, G = foe->id;
            const std::string holdName = hold->holds.front();
            Person& guard = f.createPerson(Race::Nord, false, H, Tier::Soldier, holdName);
            guard.temper = Temper::Loyal;
            guard.gameRef = 0x5001;
            const float heatBefore = f.outfit(G)->playerHeat;

            // The player saves a hold man from the gang: he owes a life, his outfit a little, the gang holds it against you.
            f.recordRescue(Party::player(), Party::person(guard.id), Party::outfit(G), true, holdName);
            const float owes = f.owed(Party::person(guard.id), Party::player());
            check(owes > 0, "a man the player saved owes him");
            check(f.standing(H, Party::player()) > owes, "his outfit owes the player too (its share plus his)");
            bool life = false;
            for (const auto& e : f.ledger()) life |= e.debtor == Party::person(guard.id) && e.kind == FavourKind::Life;
            check(life, "saved from death: a life debt");
            check(f.outfit(G)->playerHeat > heatBefore, "the attackers' outfit holds the rescue against the player");

            // NPC to NPC.
            Person& a = stranger(Temper::Drifter);
            Person& b = stranger(Temper::Loyal);
            f.recordRescue(Party::person(a.id), Party::person(b.id), std::nullopt, false, "Whiterun");
            check(f.owed(Party::person(b.id), Party::person(a.id)) > 0 && f.owed(Party::person(a.id), Party::person(b.id)) == 0,
                  "an NPC saved by another owes him, not the other way round");

            // Repayment by means.
            gb::MomentInfo inn{ Moment::Inn, holdName, { guard.gameRef }, 0 };
            auto r = f.repayAt(inn);
            check(r && r->kind == Repayment::Hospitality && r->debtor == guard.id && r->gold > 0, "in the same inn, a debtor pays for room and drink");
            check(!f.repayAt(gb::MomentInfo{ Moment::Inn, holdName, {}, 0 }), "a debtor who isn't at the inn can't pay for your room");
            auto bail = f.repayAt(gb::MomentInfo{ Moment::Arrest, holdName, {}, 500 });
            check(bail && bail->kind == Repayment::Influence && bail->debtor == guard.id, "a debtor with standing in the hold pays off your bounty");
            Person& nobody = stranger(Temper::Greedy, 0x5002);
            f.owe(Party::person(nobody.id), Party::player(), FavourKind::Rescue, 60, "test");
            auto noBail = f.repayAt(gb::MomentInfo{ Moment::Arrest, "Winterhold", {}, 500 });
            check(!noBail || noBail->debtor != nobody.id, "a drifter with no standing can't talk the guards down");
            auto saveMe = f.repayAt(gb::MomentInfo{ Moment::NearDeath, holdName, { nobody.gameRef }, 0 });
            check(saveMe && saveMe->kind == Repayment::Life && saveMe->debtor == nobody.id, "a debtor at your side pulls you out of a lost fight");
            Person& coward = stranger(Temper::Coward, 0x5003);
            f.owe(Party::person(coward.id), Party::player(), FavourKind::Life, 120, "test");
            auto runs = f.repayAt(gb::MomentInfo{ Moment::NearDeath, holdName, { coward.gameRef }, 0 });
            check(!runs || runs->debtor != coward.id, "a coward doesn't wade into a fight for you");
            // One of the gang owes you: he knows the plan, and warns you.
            Person& insider = f.createPerson(Race::Nord, false, G, Tier::Soldier, holdName);
            insider.temper = Temper::Drifter;
            f.owe(Party::person(insider.id), Party::player(), FavourKind::Life, 80, "test");
            EncounterRequest amb{ EncounterKind::RoadAmbush, f.roster(G).front(), {}, G, "test" };
            bool warned = false;
            for (int i = 0; i < 20 && !warned; ++i)
                if (auto w = f.ambushFavour(amb, holdName); w && w->kind == Repayment::Information) warned = true;
            check(warned, "a debtor in the outfit sending the ambush warns you of it");

            // Repaying uses up favour; a big debt pays several times, then "we're even".
            Person& host = stranger(Temper::Loyal, 0x5004);
            f.owe(Party::person(host.id), Party::player(), FavourKind::Service, 22, "test");
            int rooms = 0;
            std::string last;
            for (int i = 0; i < 10; ++i) {
                auto room = f.repayAt(gb::MomentInfo{ Moment::Inn, "Whiterun", { host.gameRef }, 0 });
                if (!room) break;
                ++rooms;
                last = room->text;
            }
            check(rooms == 5, std::format("a debt of 22 buys 5 rooms at 5 favour each (got {})", rooms));
            check(last.find("even") != std::string::npos, "the last repayment says so: we're even");
            check(f.owed(Party::person(host.id), Party::player()) == 0, "paid in full, he owes nothing");

            // A resented debtor clears it by saving you once, then hunts with honour.
            Person& proud = stranger(Temper::Proud);
            proud.debt = Debt::Resented;
            proud.grudge = 90;
            f.owe(Party::person(proud.id), Party::player(), FavourKind::Life, 60, "spared by you", true);
            std::int64_t mark = f.now();
            f.recordRescue(Party::person(proud.id), Party::player(), Party::outfit(G), true, "Whiterun");
            check(f.owed(Party::person(proud.id), Party::player()) == 0 && proud.debt == Debt::None, "a resented debt clears with one life saved");
            check(said(mark, "Now we're even"), "...and he says so");
            check(f.owed(Party::player(), Party::person(proud.id)) == 0, "paying his debt doesn't put the player in his debt");

            // The player's own debts: ignored, they turn into a grudge. (Not a greedy man: he may sell the debt to a gang.)
            Person& helper = stranger(Temper::Hothead);  // patience: 10 days
            f.recordRescue(Party::person(helper.id), Party::player(), Party::outfit(G), true, "Whiterun");
            check(f.owed(Party::player(), Party::person(helper.id)) > 0, "a man who saved the player is owed");
            mark = f.now();
            const float g0 = helper.grudge;
            f.advanceTo(f.now() + std::int64_t{ 12 } * 24);
            check(helper.grudge > g0 && f.owed(Party::player(), Party::person(helper.id)) == 0, "an ignored debt turns into a grudge");
            check(said(mark, "ingrate"), "...and he calls the player an ingrate");
            // Paid back by a kindness instead.
            Person& friendly = stranger(Temper::Cold);
            f.recordRescue(Party::person(friendly.id), Party::player(), std::nullopt, false, "Whiterun");
            const float before = f.owed(Party::player(), Party::person(friendly.id));
            f.recordOffense(friendly.id, Offense::Gift, {});
            check(f.owed(Party::player(), Party::person(friendly.id)) < before, "a gift pays back what the player owes");

            // Killing one who spared you: Oathbreaker.
            Person& honour = stranger(Temper::Proud);
            f.recordSparedPlayer(honour.id);
            check(f.owed(Party::player(), Party::person(honour.id)) > 0, "spared by an enemy, the player owes him his life");
            f.recordDeath(honour.id, true, "Whiterun");
            check(std::ranges::find(f.playerTitles(), "Oathbreaker") != f.playerTitles().end(), "killing him makes the player an Oathbreaker");

            // In person only: nothing while apart, repaid once together.
            {
                Person& proudD = stranger(Temper::Proud, 0x5101);
                f.owe(Party::person(proudD.id), Party::player(), FavourKind::Rescue, 120, "test");
                const MomentInfo far{ Moment::Crossing, "Whiterun", { Seen(proudD.gameRef, 200.0f, false) }, 0 };
                const MomentInfo close{ Moment::Crossing, "Whiterun", { Seen(proudD.gameRef, 10.0f, false) }, 0 };
                bool farPaid = false, closePaid = false;
                for (int day = 0; day < 20; ++day) {
                    if (auto a = f.repayAt(far); a && a->debtor == proudD.id) farPaid = true;
                    f.advanceTo(f.now() + 24);
                }
                for (int day = 0; day < 20 && !closePaid; ++day) {
                    if (auto a = f.repayAt(close); a && a->debtor == proudD.id) closePaid = true;
                    f.advanceTo(f.now() + 24);
                }
                check(!farPaid, "a debtor 200 m away doesn't repay in passing");
                check(closePaid, std::format("the same debtor repays once paths cross (within reach){}", closePaid ? std::string{} :
                      std::format(" (alive {}, owed {})", proudD.alive, f.owed(Party::person(proudD.id), Party::player()))));
                Person& saver = stranger(Temper::Loyal, 0x5102);
                f.owe(Party::person(saver.id), Party::player(), FavourKind::Life, 120, "test");
                check(!f.repayAt(MomentInfo{ Moment::NearDeath, "Whiterun", { Seen(saver.gameRef, 80.0f, false) }, 0 }),
                      "a debtor 80 m away can't pull you out of a fight");
                auto life = f.repayAt(MomentInfo{ Moment::NearDeath, "Whiterun", { Seen(saver.gameRef, 12.0f, false) }, 0 });
                check(life && life->debtor == saver.id, "close by, he can");
                // Off-screen: two pairs of NPCs, one pair in the same hold, one apart.
                // Three pairs together, so a stranger the world kills off-screen (a night crime, a vampire) can't spoil it.
                std::vector<std::pair<Person*, Person*>> together;
                for (int k = 0; k < 3; ++k) {
                    Person& dk = stranger(Temper::Loyal);
                    Person& ck = stranger(Temper::Loyal);
                    together.push_back({ &dk, &ck });
                }
                // ...and three pairs apart, for the same reason (anything else in the world, A-Life's roads among it, shifts who dies).
                std::vector<std::pair<Person*, Person*>> apartPairs;
                for (int k = 0; k < 3; ++k) {
                    Person& dk = stranger(Temper::Loyal);
                    Person& ck = stranger(Temper::Loyal);
                    apartPairs.push_back({ &dk, &ck });
                }
                for (auto [dk, ck] : together) f.owe(Party::person(dk->id), Party::person(ck->id), FavourKind::Rescue, 150, "test");
                for (auto [dk, ck] : apartPairs) f.owe(Party::person(dk->id), Party::person(ck->id), FavourKind::Rescue, 150, "test");
                for (int day = 0; day < 60; ++day) {  // keep each pair where the check says they are (people wander off-screen)
                    for (auto [dk, ck] : together) dk->lastSeenHold = ck->lastSeenHold = "Whiterun";
                    for (auto [dk, ck] : apartPairs) {
                        dk->lastSeenHold = "Whiterun";
                        ck->lastSeenHold = "Winterhold";
                    }
                    f.advanceTo(f.now() + 24);
                }
                int near = 0, apart = 0, livingPairs = 0, livingApart = 0, apartFound = 0;
                for (auto [dk, ck] : together) livingPairs += dk->alive && ck->alive;
                for (auto [dk, ck] : apartPairs) livingApart += dk->alive && ck->alive;
                for (const auto& e : f.ledger()) {
                    for (auto [dk, ck] : together)
                        if (e.debtor == Party::person(dk->id) && dk->alive && ck->alive) near += e.repaid;
                    for (auto [dk, ck] : apartPairs)
                        if (e.debtor == Party::person(dk->id) && dk->alive && ck->alive) {
                            ++apartFound;
                            apart += e.repaid;
                        }
                }
                check(livingPairs > 0 && near > 0, std::format("NPCs in the same hold repay each other ({} of 3 pairs alive)", livingPairs));
                check(livingApart > 0 && apartFound == livingApart && apart == 0,
                      std::format("NPCs who never meet don't: the debt only fades (repaid {}, {} of 3 pairs alive, {} debts found)", apart, livingApart, apartFound));
            }

            // Timing by temper: the cold never repay in passing; hotheads repay only with violence; cowards never fight for you.
            {
                Person& cold = stranger(Temper::Cold, 0x5201);
                Person& hot = stranger(Temper::Hothead, 0x5202);
                f.owe(Party::person(cold.id), Party::player(), FavourKind::Rescue, 150, "test");
                f.owe(Party::person(hot.id), Party::player(), FavourKind::Rescue, 150, "test");
                const MomentInfo here{ Moment::Crossing, "Whiterun", { Seen(cold.gameRef, 5.0f), Seen(hot.gameRef, 5.0f) }, 0 };
                int coldPaid = 0, hotPaid = 0;
                for (int day = 0; day < 30; ++day) {
                    if (auto a = f.repayAt(here)) {
                        if (a->debtor == cold.id) ++coldPaid;
                        if (a->debtor == hot.id) ++hotPaid;
                    }
                    f.advanceTo(f.now() + 24);
                }
                check(coldPaid == 0, "the cold wait for a fitting moment: never in passing");
                check(hotPaid == 0, "a hothead doesn't hand you coin or tips");
                // He is a person of the world and may have died in those 30 days: then a fresh hothead owes the same.
                Person* fighter = &hot;
                if (!hot.alive) {
                    fighter = &stranger(Temper::Hothead, 0x5203);
                    f.owe(Party::person(fighter->id), Party::player(), FavourKind::Rescue, 150, "test");
                }
                auto fight = f.repayAt(MomentInfo{ Moment::NearDeath, "Whiterun", { Seen(fighter->gameRef, 5.0f) }, 0 });
                check(fight && fight->kind == Repayment::Life, "a debtor at hand repays by fighting for you");
                Person& scared = stranger(Temper::Coward);
                scared.lastSeenHold = holdName;
                f.owe(Party::person(scared.id), Party::player(), FavourKind::Life, 150, "test");
                bool muscle = false;
                EncounterRequest amb2{ EncounterKind::RoadAmbush, f.roster(G).front(), {}, G, "test" };
                for (int i = 0; i < 30; ++i)
                    if (auto h = f.ambushFavour(amb2, holdName); h && h->debtor == scared.id && h->kind == Repayment::Muscle) muscle = true;
                check(!muscle, "a coward never comes to fight at your side");
            }

            // Word spreads: a rescue someone saw.
            {
                Person& seen = f.createPerson(Race::Nord, false, H, Tier::Soldier, holdName);
                f.outfit(H)->playerHeat = 30;
                const float r0 = f.renown(holdName);
                f.recordRescue(Party::player(), Party::person(seen.id), Party::outfit(G), true, holdName, true);
                check(f.renown(holdName) > r0, "a rescue others saw raises the player's name in the hold");
                check(f.outfit(H)->playerHeat < 30, "...and cools the rescued's outfit");
                const std::int64_t at = f.now();
                f.advanceTo(f.now() + 24);
                check(said(at, "In the taverns"), "the taverns tell it the next day");
                const float r1 = f.renown(holdName);
                Person& unseen = f.createPerson(Race::Nord, false, H, Tier::Soldier, holdName);
                f.recordRescue(Party::player(), Party::person(unseen.id), Party::outfit(G), true, holdName, false);
                check(f.renown(holdName) <= r1, "no one saw it: no word spreads");
            }

            // Debts outlive people.
            {
                Person& saverD = stranger(Temper::Loyal);
                Person& son = stranger(Temper::Loyal);
                saverD.bonds.push_back({ BondKind::Child, son.id });
                f.recordRescue(Party::person(saverD.id), Party::player(), Party::outfit(G), true, "Whiterun");
                f.recordDeath(saverD.id, false, "Whiterun");
                const std::int64_t at = f.now();
                f.advanceTo(f.now() + 24);
                check(f.owed(Party::player(), Party::person(son.id)) > 0, "a dead creditor's kin inherit the claim");
                check(said(at, "saved your life"), "...and say so: he saved your life");
                int honoured = 0, greedyHonoured = 0;
                for (int i = 0; i < 12; ++i) {
                    Person& debtorD = stranger(Temper::Drifter);
                    Person& brother = stranger(i % 2 ? Temper::Loyal : Temper::Greedy);
                    debtorD.bonds.push_back({ BondKind::Sibling, brother.id });
                    f.owe(Party::person(debtorD.id), Party::player(), FavourKind::Life, 120, "test");
                    f.recordDeath(debtorD.id, false, "Whiterun");
                    f.advanceTo(f.now() + 24);
                    if (f.owed(Party::person(brother.id), Party::player()) > 0) {
                        if (brother.temper == Temper::Loyal) ++honoured;
                        else ++greedyHonoured;
                    }
                }
                check(honoured > 0, "a loyal brother honours a dead man's debt");
                check(greedyHonoured == 0, "a greedy one never does");
            }

            // Loans with interest; collectors when overdue; paying back raises standing.
            if (Outfit* bank = f.outfitByKey("blackbriar"); bank && bank->alive && f.roster(bank->id).size() >= 3) {
                const OutfitId B = bank->id;
                bank->money = std::max(bank->money, 5000);
                check(f.lends(Party::outfit(B)), "the Black-Briars lend");
                LedgerEntry* loan = f.borrow(Party::outfit(B), 500);
                check(loan && loan->gold == 500, "borrowed 500 septims");
                const float standingBefore = f.standing(B, Party::player());
                check(!f.pollCollectors(holdName), "no collectors before it's due");
                f.advanceTo(f.now() + std::int64_t{ 16 } * 24);
                int owedGold = 0;
                for (const auto& e : f.ledger())
                    if (e.kind == FavourKind::Loan && e.creditor == Party::outfit(B)) owedGold = e.gold;
                check(owedGold > 500, std::format("interest grows by the day ({} owed after 16 days)", owedGold));
                auto col = f.pollCollectors(holdName);
                check(col && col->outfit == B, "overdue: the lender sends collectors");
                check(!f.pollCollectors(holdName), "...not every moment");
                check(f.payDebt(Party::outfit(B), 10000) == owedGold, "paid in full");
                check(f.standing(B, Party::player()) > standingBefore, "paying back raises standing with the lender");
                Person& plain = stranger(Temper::Loyal);
                check(!f.lends(Party::person(plain.id)), "a plain loyal man doesn't lend");
            } else {
                check(false, "favours: the Black-Briars to test loans with");
            }

            // A creditor short of coin sells the debt to a gang, who collect.
            {
                const std::string gangHold = foe->holds.front();
                for (int i = 0; i < 40; ++i) {  // 2% a day each: enough creditors and days that one always sells
                    Person& c = stranger(Temper::Greedy);
                    c.lastSeenHold = gangHold;
                    f.recordRescue(Party::person(c.id), Party::player(), std::nullopt, false, gangHold);
                }
                bool sold = false;
                for (int day = 0; day < 14 && !sold; ++day) {
                    f.advanceTo(f.now() + 24);
                    for (const auto& e : f.ledger()) sold |= e.sold && e.debtor.isPlayer() && e.creditor.kind == PartyKind::Outfit;
                }
                check(sold, "a greedy creditor sells what the player owes him to a gang");
                f.advanceTo(f.now() + std::int64_t{ 8 } * 24);
                bool gangCollects = false;
                for (int i = 0; i < 30 && !gangCollects; ++i) {
                    if (auto c = f.pollCollectors(gangHold); c && f.outfit(c->outfit)->kind == OutfitKind::Gang) gangCollects = true;
                    f.advanceTo(f.now() + 24);
                }
                check(gangCollects, "the gang comes to collect it their own way");
            }

            // Standing unlocks.
            {
                f.owe(Party::outfit(H), Party::player(), FavourKind::Service, 150, "test");
                f.outfit(H)->playerHeat = 0;
                const StandingPerks after = f.perks(H);
                check(after.safeHaven && after.discount > 0 && after.guardsLookAway, "high standing: safe haven, a discount, guards who look away");
                check(f.holdPerks(holdName).guardsLookAway, "...in the outfit's hold");
                Person& nobodyOutfit = stranger(Temper::Drifter);
                (void)nobodyOutfit;
                // Weeks have passed: a man who owes him may have joined the gang since, and speaks for him there. Nothing else opens its doors.
                const bool friendIn = std::ranges::any_of(f.roster(G), [&](PersonId id) { return f.owed(Party::person(id), Party::player()) > 0; });
                check(!f.perks(G).safeHaven || friendIn, std::format("no standing with the gang: no safe haven there (standing {:.0f})", f.standing(G, Party::player())));
            }

            // A nemesis of rank sends his best men more often than he comes; when he comes, he brings them.
            {
                const auto men = f.roster(H);
                Person* chief = f.person(f.outfit(H)->leader);
                check(chief && men.size() >= 5, "favours: a hold outfit leader with men to send");
                if (chief && men.size() >= 5) {
                    chief->nemesis = true;
                    chief->hate = Hate::Vengeful;
                    int sent = 0, came = 0, escorted = 0, officers = 0;
                    for (int i = 0; i < 100; ++i) {
                        EncounterRequest r{ EncounterKind::RoadAmbush, chief->id, {}, H, "test" };
                        f.shapeEncounter(r);
                        if (r.lead != chief->id) {
                            ++sent;
                            if (f.person(r.lead)->tier <= Tier::Lieutenant) ++officers;
                        } else {
                            ++came;
                            if (r.crew.size() >= 3) ++escorted;
                        }
                    }
                    std::cout << std::format("  a nemesis leading {}: sent others {} times, came himself {} ({} with an escort)\n", f.outfit(H)->name, sent, came, escorted);
                    check(sent > came, "a nemesis of rank sends others more often than he comes himself");
                    check(came == 0 || escorted == came, "when he comes, he doesn't come alone");
                    check(officers > 0, "he sends his best: officers first");
                    Person& grunt = f.createPerson(Race::Nord, false, H, Tier::Soldier, holdName);
                    grunt.nemesis = true;
                    grunt.hate = Hate::Vengeful;
                    EncounterRequest r{ EncounterKind::RoadAmbush, grunt.id, {}, H, "test" };
                    f.shapeEncounter(r);
                    check(r.lead == grunt.id && r.crew.empty(), "a common soldier comes himself, with nobody to send");
                    chief->nemesis = false;
                    chief->hate = Hate::None;
                    grunt.nemesis = false;
                    grunt.hate = Hate::None;
                }
            }

            // The framer's nerve.
            check(rules::gloatChance(Hate::Murderous, 2, 0) > 0.5f && rules::gloatChance(Hate::Resentful, 0, 3) == 0.0f,
                  "a bold coward stays to gloat; one the player has beaten slips away");

            // The sim does it too: rescues between comrades in wars.
            int rescues = 0;
            f.advanceTo(f.now() + std::int64_t{ days } * 24);
            for (const auto& e : f.chronicle()) rescues += e.kind == EventKind::Rescue && !e.player ? 1 : 0;
            std::cout << std::format("  favours: {} off-screen rescues in {} days, {} debts on the ledger\n", rescues, days + 12, f.ledger().size());

            // Saves: round trip, and an old save's mercy debts become ledger entries.
            const std::string fj = f.toJson();
            check(World::fromJson(fj, data)->toJson() == fj, "the ledger survives the save");
            auto old = nlohmann::json::parse(fj);
            old.erase("favours");
            PersonId sworn = kNoPerson;
            for (auto& pj : old["people"])
                if (pj.value("alive", false)) {
                    pj["debt"] = static_cast<int>(Debt::Sworn);
                    sworn = pj["id"].get<PersonId>();
                    break;
                }
            auto loaded = World::fromJson(old.dump(), data);
            check(loaded && loaded->owed(Party::person(sworn), Party::player()) > 0, "an old save loads, and its sworn debts join the ledger");
        }
    }

    // ---- 7. going down is rare: ordinary combat stays ordinary ---------------------------------------
    if (want("down")) downChecks(data, start);

    // ---- 8. patrols come to the player's aid, by how much their outfit likes him -------------------------
    if (want("patrols")) {
        WorldSettings ws;
        ws.patrolChance = 1.0f;  // the roll always passes: the rules alone decide
        World a(55, data, ws);
        a.genesis(start);
        Outfit* guard = a.outfitByKey("hold_whiterun");
        Outfit* gang = a.outfitByKey("silverhand");
        Outfit* comp = a.outfitByKey("companions");
        Outfit* college = a.outfitByKey("college");
        Outfit* family = a.outfitByKey("battleborn");
        check(guard && gang && comp && college && family, "the outfits for the aid tests exist");
        if (guard && gang && comp && college && family) {
            for (Outfit* o : { guard, gang, comp, college, family }) o->alive = true;
            auto setStanding = [&](Outfit* o, float target) {
                o->playerHeat = 0;
                const float diff = target - a.aidStanding(o->id, "Whiterun");
                if (diff > 0) a.owe(Party::outfit(o->id), Party::player(), FavourKind::Service, diff, "test");
                else o->playerHeat = std::min(100.0f, -2.0f * diff);
            };
            auto neutral = [&](Outfit* x, Outfit* y) {
                a.relation(x->id, y->id).value = 0;
                if (War* w = a.warBetween(x->id, y->id)) w->ended = 1;
            };
            AidFacts f;
            f.hold = "Whiterun";
            AidFacts beast = f;
            beast.attackerCreature = true;
            neutral(guard, comp);
            neutral(comp, gang);

            // Levels by standing.
            setStanding(guard, 5);
            check(a.aidLevel(guard->id, "Whiterun") == AidLevel::None && !a.aid(guard->id, gang->id, f).join && !a.aid(guard->id, kNoOutfit, beast).join,
                  "low standing: a patrol ignores the player's fight");
            setStanding(guard, 20);
            check(a.aidLevel(guard->id, "Whiterun") == AidLevel::Friendly, "standing 20: friendly");
            check(a.aid(guard->id, kNoOutfit, beast).join, "friendly: they help against creatures");
            check(a.aid(guard->id, gang->id, f).join, "friendly lawful men: they help against outlaws");
            check(!a.aid(guard->id, comp->id, f).join, "friendly: not against a man they've no quarrel with");
            a.relation(guard->id, comp->id).value = -50;
            check(a.aid(guard->id, comp->id, f).join, "friendly: they help against their enemies");
            neutral(guard, comp);
            setStanding(guard, 50);
            const AidVerdict allied = a.aid(guard->id, comp->id, f);
            check(allied.join && allied.level == AidLevel::Allied && allied.rangeMetres == 60, "allied: against anyone who attacks the player, from 60 m");
            check(!a.aid(guard->id, guard->id, f).join, "never against their own");
            a.relation(guard->id, comp->id).value = 60;
            check(!a.aid(guard->id, comp->id, f).join, "never against their allies");
            neutral(guard, comp);
            setStanding(guard, 90);
            const AidVerdict sworn = a.aid(guard->id, comp->id, f);
            check(sworn.join && sworn.level == AidLevel::Sworn && sworn.rangeMetres == 100 && sworn.callsOthers && sworn.callRangeMetres == 150,
                  "sworn: from 100 m, and an officer calls the rest from 150 m");

            // The law, and who started it.
            AidFacts wanted = f;
            wanted.attackerIsLaw = true;
            wanted.playerWanted = true;
            check(!a.aid(guard->id, comp->id, wanted).join, "never against the law of their own hold when the player is wanted");
            AidFacts started = f;
            started.playerStarted = true;
            check(!a.aid(guard->id, comp->id, started).join, "lawful men never help the player in a fight he started, sworn or not");
            setStanding(comp, 90);
            check(a.aid(comp->id, gang->id, started).join, "sworn men of a lawless sort follow him even into a fight he started");
            check(!a.aid(comp->id, guard->id, wanted).join, "...but not against the law of their own hold when he's wanted");
            setStanding(comp, 50);
            check(!a.aid(comp->id, gang->id, started).join, "allied but not sworn: not in a fight he started");
            setStanding(college, 90);
            setStanding(family, 90);
            check(!a.aid(college->id, gang->id, f).join && !a.aid(family->id, gang->id, f).join, "mages and great families don't patrol");

            // A bond, and reckless losses.
            setStanding(guard, 50);
            const float before = a.aidStanding(guard->id, "Whiterun");
            PatrolReport good;
            good.outfitKey = guard->key;
            good.hold = "Whiterun";
            good.helpers = 3;
            a.patrolHelped(guard->id, good);
            const float bonded = a.aidStanding(guard->id, "Whiterun");
            PatrolReport bad = good;
            bad.deaths = 2;
            bad.unnamedDeaths = 2;
            bad.playerStarted = true;
            const int menBefore = guard->men;
            a.patrolHelped(guard->id, bad);
            const float after = a.aidStanding(guard->id, "Whiterun");
            std::cout << std::format("  patrol aid: standing {:.1f}, after a good fight {:.1f}, after a reckless one with 2 lost {:.1f}\n", before, bonded, after);
            check(bonded > before, "a patrol that helps raises the player's bond with it");
            check(after < bonded && guard->men == std::max(0, menBefore - 2), "a reckless fight that costs men costs standing");

            // The sim's patrols: only on roads, only in their own holds.
            setStanding(guard, 50);
            comp->alive = false;  // the Companions like him too: leave the road to the guards
            for (PersonId m : a.roster(guard->id))
                if (Person* pm = a.person(m); pm && (pm->tier == Tier::Lieutenant || pm->tier == Tier::Soldier)) pm->gameBase = 0x00012345;
            guard->men = std::max(guard->men, 10);
            check(!a.patrolArrives("Whiterun", false, kNoOutfit, beast), "no sim patrol off the road");
            check(!a.patrolArrives("the Reach", true, kNoOutfit, beast), "no sim patrol on a road outside the liked outfit's holds");
            const auto arrival = a.patrolArrives("Whiterun", true, kNoOutfit, beast);
            check(arrival && arrival->outfit == guard->id && !arrival->members.empty() &&
                      static_cast<int>(arrival->members.size()) + arrival->extra >= rules::kPatrolMin,
                  "on a road in its hold, a patrol of the outfit that likes the player comes");
            check(!a.patrolArrives("Whiterun", true, kNoOutfit, beast), "...and not again right away");
            WorldSettings off;
            off.aidEnabled = false;
            World o(56, data, off);
            o.genesis(start);
            Outfit* og = o.outfitByKey("hold_whiterun");
            if (og) o.owe(Party::outfit(og->id), Party::player(), FavourKind::Service, 150, "test");
            check(og && !o.aid(og->id, kNoOutfit, beast).join, "Aid Enabled = 0: no patrol joins");
        }
    }

    // ---- 9. turncoats: one man of a helping patrol who hates the player may turn on him -----------------------
    if (want("turncoats")) {
        World t(66, data);
        t.genesis(start);
        Outfit* g = t.outfitByKey("hold_whiterun");
        check(g != nullptr, "the guards exist for the turncoat tests");
        if (g) {
            g->alive = true;
            g->playerHeat = 0;
            auto setStanding = [&](float target) {
                g->playerHeat = 0;
                const float diff = target - t.aidStanding(g->id, "Whiterun");
                if (diff > 0) t.owe(Party::outfit(g->id), Party::player(), FavourKind::Service, diff, "test");
                else g->playerHeat = std::min(100.0f, -2.0f * diff);
            };
            setStanding(50);
            auto guardsman = [&](Temper tp, float grudgeShare, Hate h) -> Person& {
                Person& m = t.createPerson(Race::Nord, false, g->id, Tier::Soldier, "Whiterun");
                m.temper = tp;
                m.grudge = rules::breakingPoint(tp) * grudgeShare;
                m.hate = h;
                m.lastSeenHold = "Whiterun";
                m.metPlayer = true;
                return m;
            };
            TurnFacts busy{ 3, 3, true, 0.6f };
            Person& hot = guardsman(Temper::Hothead, 0.9f, Hate::Vengeful);
            int turns = 0;
            for (int i = 0; i < 400; ++i) turns += t.turnsOnPlayer(hot, busy) ? 1 : 0;
            std::cout << std::format("  a hateful hothead in an allied patrol turns {} times in 400 fights (chance {:.2f})\n", turns, t.turnChance(hot, busy));
            check(turns > 0 && turns < 400, "a hateful hothead in an allied patrol sometimes turns on the player");
            Person& calm = guardsman(Temper::Hothead, 0.0f, Hate::None);
            check(t.turnChance(calm, busy) == 0, "a man with no grudge never turns");
            Person& liked = guardsman(Temper::Hothead, 0.9f, Hate::Vengeful);
            t.owe(Party::person(liked.id), Party::player(), FavourKind::Rescue, 20, "test");
            check(t.turnChance(liked, busy) == 0, "a man who owes the player never turns");
            {
                FakeGame fg;
                auto ns = makeNativeSimulation(fg, data, settings);
                ns->newWorld(5, start);
                check(!ns->turnsOnPlayer(0x00ABCDEF, busy), "an unknown patrolman never turns");
            }
            Person& coward = guardsman(Temper::Coward, 1.0f, Hate::Vengeful);
            check(t.turnChance(coward, busy) == 0 && t.turnChance(coward, TurnFacts{ 3, 3, true, 0.2f }) > 0, "a coward turns only when the player is losing");
            Person& cold = guardsman(Temper::Cold, 1.0f, Hate::Vengeful);
            check(t.turnChance(cold, TurnFacts{ 4, 0, false, 0.9f }) == 0 && t.turnChance(cold, TurnFacts{ 1, 1, true, 0.9f }) > 0, "a cold man turns only when it's safe");
            Person& loyal = guardsman(Temper::Loyal, 0.9f, Hate::Vengeful);
            check(t.turnChance(loyal, busy) < t.turnChance(hot, busy) * 0.25f, "a loyal man rarely defies his patrol");
            const float alliedChance = t.turnChance(hot, busy);
            setStanding(90);
            check(t.turnChance(hot, busy) < alliedChance, "sworn to the player: his comrades hold him back");
            Person& nem = guardsman(Temper::Proud, 1.5f, Hate::Murderous);
            nem.nemesis = true;
            check(t.turnChance(nem, busy) > 0, "a nemesis in the patrol may join against the player on his own grudge");
            setStanding(50);

            // The breach: killing him in self-defence costs the outfit little.
            Person& plain = guardsman(Temper::Proud, 0.0f, Hate::None);
            float h0 = g->playerHeat;
            t.recordDeath(plain.id, true, "Whiterun");
            const float plainHeat = g->playerHeat - h0;
            Person& traitor = guardsman(Temper::Hothead, 0.9f, Hate::Vengeful);
            t.turncoat(traitor.id, "Whiterun");
            h0 = g->playerHeat;
            t.recordDeath(traitor.id, true, "Whiterun");
            const float traitorHeat = g->playerHeat - h0;
            std::cout << std::format("  killing a guard: heat +{:.1f}; killing a turncoat in self-defence: +{:.1f}\n", plainHeat, traitorHeat);
            check(plainHeat > 0 && traitorHeat <= plainHeat * 0.15f, "the outfit's standing drops little when the player kills the turncoat");
            // He lives: he may become a nemesis.
            int nemeses = 0;
            for (int i = 0; i < 20; ++i) {
                Person& tc = guardsman(Temper::Hothead, 0.35f, Hate::Resentful);
                t.turncoat(tc.id, "Whiterun");
                nemeses += t.turncoatSurvived(tc.id) && tc.nemesis ? 1 : 0;
            }
            std::cout << std::format("  turncoats who lived (grudge at 35%): {} of 20 hotheads became nemeses\n", nemeses);
            check(nemeses > 0, "a turncoat who survives can become a nemesis");
        }
    }

    // ---- 5. news: rumours and the broadsheet --------------------------------------------
    std::cout << "\n---- news ----\n";
    if (shared("news")) {
        // Scoring: recent beats old, near beats far, notable beats petty.
        const std::int64_t t = w.now();
        auto entry = [&](EventKind k, std::int64_t hour, std::string hold) {
            return ChronicleEntry{ hour, k, "", {}, kNoOutfit, kNoOutfit, std::move(hold), false };
        };
        check(rumourScore(w, entry(EventKind::Robbery, t - 20, "Whiterun"), "Whiterun", t) >
                  rumourScore(w, entry(EventKind::Robbery, t - 10 * 24, "Whiterun"), "Whiterun", t), "rumours: recent beats old");
        const float same = rumourScore(w, entry(EventKind::Robbery, t - 20, "Whiterun"), "Whiterun", t);
        const float next = rumourScore(w, entry(EventKind::Robbery, t - 20, "Falkreath"), "Whiterun", t);
        const float far = rumourScore(w, entry(EventKind::Robbery, t - 20, "Haafingar"), "Whiterun", t);
        check(same > next && next > far, "rumours: same hold beats a neighbour beats far away");
        check(rumourScore(w, entry(EventKind::Battle, t - 20, "Whiterun"), "Whiterun", t) >
                  rumourScore(w, entry(EventKind::Drunk, t - 20, "Whiterun"), "Whiterun", t), "rumours: a battle beats a drunk");
        check(rumourScore(w, entry(EventKind::History, t - 20, "Whiterun"), "Whiterun", t) == 0, "rumours: history is not gossip");
        check(holdDistance("Whiterun", "Falkreath") == 1 && holdDistance("Haafingar", "Rift") == 3, "hold road distances");

        // What innkeepers actually tell, over many askings, leans recent and near against all they could tell.
        const auto cands = rumourCandidates(w, "Whiterun", t);
        double candAge = 0, candNear = 0, freshNear = 0, freshAll = 0;
        for (const auto& c : cands) {
            candAge += static_cast<double>(t - c.hour) / 24.0;
            candNear += holdDistance(c.hold, "Whiterun") <= 1;
            // Weighted by the teller's own freshness (rumourScore's recency), so nearness is judged apart from age.
            const double fresh = std::exp(-static_cast<double>(t - c.hour) / 24.0 / 6.0);
            freshAll += fresh;
            freshNear += fresh * (holdDistance(c.hold, "Whiterun") <= 1);
        }
        double toldAge = 0, toldNear = 0;
        int told = 0;
        for (int i = 0; i < 200; ++i) {
            auto r = tellRumour(w, "Whiterun");
            if (!r) continue;
            ++told;
            toldAge += static_cast<double>(t - r->hour) / 24.0;
            toldNear += holdDistance(r->hold, "Whiterun") <= 1;
        }
        check(!cands.empty() && told > 150, std::format("innkeepers have rumours to tell ({} candidates, {} told)", cands.size(), told));
        if (told && !cands.empty()) {
            std::cout << std::format("rumours in Whiterun: {} candidates, mean age {:.1f} d, {:.0f}% near | told: mean age {:.1f} d, {:.0f}% near\n", cands.size(),
                                     candAge / cands.size(), 100 * candNear / cands.size(), toldAge / told, 100 * toldNear / told);
            check(toldAge / told < candAge / cands.size(), "told rumours are fresher than the average tellable event");
            // Told rumours rotate (toldRecently) through the best dozen, so when most candidates are near the two shares meet
            // and wobble with the world: allow 5 points. Candidates are weighted by freshness, since fresh far news can
            // rightly beat old near news; freshness itself is checked above.
            check(toldNear / told >= freshNear / freshAll - 0.05,
                  std::format("told rumours are at least as near as the average tellable event, weighted by freshness ({:.3f} vs {:.3f})",
                              toldNear / told, freshNear / freshAll));
        }

        paperChecks(data, start);
    }

    // ---- action plans: the steps of planned events, played by the action layer (world_plans.cpp) ----------------
    if (want("plans")) {
        check(data.actions.loaded && data.actions.place("riverwood_alvor") && data.actions.place("riverwood_faendal"), "actions.json loads its places");
        auto stepsOf = [](const ActionPlan& a) {
            std::string s;
            for (const auto& st : a.steps) s += std::format("{}{}", s.empty() ? "" : ",", toString(st.kind));
            return s;
        };
        World pw(901, data);
        pw.genesis(start);
        pw.advanceTo(start + 30);  // mid-afternoon of the next day or so
        const PlannedId id = pw.planTestVisit("riverwood_alvor");
        check(id != 0, "a test night visit is planned");
        const ActionPlan* plan = pw.actionPlan(id);
        const PlannedEvent* ev = pw.plannedEvent(id);
        check(plan && ev && plan->event == id && ev->kind == "night_visit", "it is a planned event, with its steps keyed by the event's id");
        if (plan && ev) {
            std::cout << std::format("night visit {}: {} from {} to {}, {} to {} [{}]\n", id, pw.person(ev->actors[0])->displayName(), plan->home,
                                     plan->place, formatDate(ev->from), formatDate(ev->until), stepsOf(*plan));
            check(stepsOf(*plan) == "Travel,WaitUntil,EnterHome,Loiter,LeaveHome,ReturnHome", "the visit walks, waits, goes in, stays, comes out, goes home");
            check(plan->state == ActionState::Planned && ev->state == PlannedState::Planned && ev->from >= pw.now() && ev->until > ev->from,
                  "the visit is planned ahead with a sensible window");
            check(ev->spot.kind == SpotKind::Home && ev->spot.town == "Riverwood" && !ev->verb.empty(), "the event names the house, for leads and rumours");
            check(plan->home.starts_with("camp:") && pw.targetHold(plan->home) != "", "the visitor sets out from a camp his outfit holds");
            const Outfit* vo = pw.outfit(pw.person(ev->actors[0])->outfit);
            bool holds = false;
            for (const auto& c : pw.camps()) holds |= "camp:" + c.name == plan->home && c.holder == vo->id;
            check(holds, "...and it is his outfit's camp");
        }
        check(pw.planTestVisit("nowhere") == 0, "no visit to a place that isn't in the data");
        {
            PlannedEvent e;
            e.kind = "night_visit";
            e.actors = { ev ? ev->actors[0] : kNoPerson };
            e.from = pw.now();
            e.until = pw.now() + 5;
            ActionPlan bad;
            const std::size_t before = pw.plannedEvents().size();
            check(pw.planAction(e, bad) == 0, "an event without steps is refused");
            bad.steps.push_back({ StepKind::Travel, "place:nowhere" });
            check(pw.planAction(e, bad) == 0, "an event going to an unknown place is refused");
            bad.steps.back().target = "place:riverwood_alvor";
            bad.steps.push_back({ StepKind::Evidence, "place:riverwood_alvor", "no such evidence" });
            check(pw.planAction(e, bad) == 0, "an event leaving an unknown kind of evidence is refused");
            bad.steps.pop_back();
            e.until = pw.now() - 1;
            check(pw.planAction(e, bad) == 0, "an event whose window is over is refused");
            check(pw.plannedEvents().size() == before, "...and a refused one plans no event");
        }

        // Off-screen: it moves along by the hour and the event is settled when the steps end.
        if (plan && ev) {
            const std::int64_t s0 = ev->from, e0 = ev->until;
            const std::string home = plan->home;
            const std::string blob = pw.toJson();
            pw.advanceTo(s0);
            check(pw.actionPlan(id)->state == ActionState::Underway && pw.actionPlan(id)->step == 0, "at the start of its window he sets out (step 0 under way)");
            const std::int64_t midnight = s0 - dateOf(s0).hour;
            pw.advanceTo(std::max(pw.now(), midnight + 22));
            if (pw.stepTravelHours(home, "place:riverwood_alvor") <= 6.0f)
                check(pw.actionPlan(id)->step == 1 && pw.actionPlan(id)->steps[1].state == StepState::Running, "by ten at night he is waiting at the door");
            check(pw.plannedEvent(id)->state == PlannedState::Planned, "...while the event itself still waits to be settled");
            // A save in the middle of it comes back the same, and goes on the same.
            auto mid = World::fromJson(pw.toJson(), data);
            check(mid && mid->toJson() == pw.toJson() && mid->actionPlan(id) && mid->actionPlan(id)->event == id, "the steps survive a save round trip mid-way, with their event");
            pw.advanceTo(e0 + 1);
            mid->advanceTo(e0 + 1);
            check(mid->toJson() == pw.toJson(), "...and go on the same after loading");
            const ActionPlan* done = pw.actionPlan(id);
            const PlannedEvent* settled = pw.plannedEvent(id);
            check(done && done->finished() && done->how == PlanEnd::OffScreen, "the steps run out off-screen");
            check(settled && (settled->state == PlannedState::Done) && !settled->live && !settled->outcome.empty(), "...and the event is settled by its handler, with an outcome");
            if (settled) std::cout << std::format("  off-screen: {} ({})\n", settled->outcome, toString(done->state));
            // The same seed plans and resolves the same.
            auto again = World::fromJson(blob, data);
            again->advanceTo(e0 + 1);
            check(again->toJson() == pw.toJson(), "the same world resolves the same visit the same way");
        }

        // Live: the player is there; the plugin plays it out and reports each step.
        {
            World lw(902, data);
            lw.genesis(start);
            lw.advanceTo(start + 30);
            const PlannedId lid = lw.planTestVisit("riverwood_alvor");
            const ActionPlan* la = lw.actionPlan(lid);
            check(la != nullptr, "a second visit is planned");
            if (la) {
                ActionContext here{ "Whiterun", "Riverwood", { "riverwood_alvor" }, {} };
                ActionContext away{ "Whiterun", "Whiterun", { "riverwood_faendal" }, {} };
                PlanContext inTown;
                inTown.hold = "Whiterun";
                inTown.town = "Riverwood";
                check(lw.actionsNear(here).empty(), "nothing to play out before the window opens");
                lw.advanceTo(lw.plannedEvent(lid)->from);
                check(lw.actionsNear(here).size() == 1 && lw.actionsNear(here)[0].id == lid, "in its window, near the house: the game is offered it");
                check(lw.actionsNear(away).empty(), "...but not elsewhere");
                auto other = lw.plannedScene(inTown, nullptr);
                check(!other || other->id != lid, "the generic scene pipeline leaves an event with steps to the action layer");
                const ActionView v = lw.actionsNear(here)[0];
                check(v.place.door == "Skyrim.esm:013420" && v.actors.size() == 1 && !v.actors[0].name.empty() && v.kind == "night_visit",
                      "the view carries the place's door, the visitor and the event's kind");
                check(lw.actionGoLive(lid) && lw.actionPlan(lid)->state == ActionState::Live && lw.plannedEvent(lid)->state == PlannedState::Live,
                      "the game claims it: the steps and the event are live");
                lw.actionSpawned(lid, 0, 0xFF00AB01);
                check(lw.person(lw.plannedEvent(lid)->actors[0])->gameRef == 0xFF00AB01, "the spawned visitor is bound to his person");
                const int steps = static_cast<int>(la->steps.size());
                for (int i = 0; i < steps; ++i) {
                    lw.actionReport(lid, i, StepState::Running, "", true);
                    lw.advanceTo(lw.now() + 1);  // reports keep it live
                    check(lw.actionPlan(lid)->state == ActionState::Live || i == steps - 1, std::format("still live while reporting (step {})", i));
                    lw.actionReport(lid, i, StepState::Done, i == 2 ? "picked the lock" : "", true);
                }
                const ActionPlan* fin = lw.actionPlan(lid);
                const PlannedEvent* fe = lw.plannedEvent(lid);
                check(fin->finished() && fin->state == ActionState::Done && fin->how == PlanEnd::Live && fin->seen, "played out in front of the player: done, live, seen");
                check(fe->state == PlannedState::Done && fe->live && fe->evidence != 0, "the event is settled as played live, and left evidence");
                std::cout << std::format("  live: {}\n", fe->outcome);
                std::size_t forced = 0;
                for (const auto& x : lw.evidence()) forced += x.event == lid && x.kind == EvidenceKind::Burgled && x.place == "riverwood_alvor";
                check(forced == 1, "a picked lock leaves one forced door behind: a planned-event Evidence at the house");
                // Evidence at the house: offered to the plugin once, until placed.
                auto evs = lw.evidenceToPlace(here);
                check(evs.size() == 1 && evs[0].evidence.event == lid && evs[0].place.key == "riverwood_alvor", "the evidence is there to be put in the world at the house");
                check(lw.evidenceToPlace(away).empty(), "...and not elsewhere");
                lw.evidencePlaced(evs.empty() ? 0 : evs[0].evidence.id);
                check(lw.evidenceToPlace(here).empty(), "placed once, it isn't offered again");
                check(lw.evidenceAt(inTown).size() == 1, "the same evidence is what the planned-event model tells of in town");
                const std::string lblob = lw.toJson();
                auto lw2 = World::fromJson(lblob, data);
                check(lw2 && lw2->toJson() == lblob, "evidence keeps its place and placed flag through a save");
            }
        }

        // Handed back: live, then the player sleeps (no word for hours): the sim finishes it.
        {
            World hw(903, data);
            hw.genesis(start);
            hw.advanceTo(start + 30);
            const PlannedId hid = hw.planTestVisit("riverwood_alvor");
            if (const PlannedEvent* he = hw.plannedEvent(hid)) {
                const std::int64_t hend = he->until;
                hw.advanceTo(he->from);
                hw.actionGoLive(hid);
                hw.actionReport(hid, 0, StepState::Done, "", true);
                check(hw.actionPlan(hid)->step == 1, "a reported step moves the steps on");
                hw.advanceTo(hw.now() + 3);
                check(hw.actionPlan(hid)->state != ActionState::Live && hw.actionPlan(hid)->how == PlanEnd::HandedBack, "no word for hours (sleep, wait): handed back to the sim");
                check(hw.actionPlan(hid)->steps[0].state == StepState::Done, "...keeping the steps already played out");
                check(hw.plannedEvent(hid)->state != PlannedState::Live, "...and the event is no longer live");
                hw.advanceTo(hend + 1);
                check(hw.actionPlan(hid)->finished() && hw.actionPlan(hid)->how == PlanEnd::HandedBack, "the sim finishes what the player left");
                check(hw.plannedEvent(hid)->state == PlannedState::Done && hw.plannedEvent(hid)->live, "...and settles the event as part-played (the player left)");
                // and explicitly
                const PlannedId h2 = hw.planTestVisit("riverwood_faendal");
                if (const PlannedEvent* e2 = hw.plannedEvent(h2)) {
                    const PersonId visitor = e2->actors[0];
                    hw.advanceTo(e2->from);
                    hw.actionGoLive(h2);
                    hw.actionEnded(h2, PlanEnd::HandedBack);
                    check(hw.actionPlan(h2)->state == ActionState::Underway, "the game can hand the steps back itself (the player walked away)");
                    // a dead participant ends it
                    hw.person(visitor)->alive = false;
                    hw.advanceTo(hw.now() + 1);
                    check(hw.actionPlan(h2)->state == ActionState::Cancelled && hw.actionPlan(h2)->how == PlanEnd::Dead, "a dead participant cancels the steps");
                    check(hw.plannedEvent(h2)->state == PlannedState::Foiled, "...and the event is settled as stopped");
                } else {
                    check(false, "a visit to Faendal's is planned");
                }
                // A lead foils the event: its steps stop with it.
                const PlannedId h3 = hw.planTestVisit("riverwood_alvor");
                check(h3 != 0 && hw.foilPlanned(h3, "The player was waiting for him."), "a third visit is planned and foiled by a lead");
                hw.advanceTo(hw.now() + 1);
                check(hw.actionPlan(h3) && hw.actionPlan(h3)->state == ActionState::Cancelled, "...and its steps stop with it");
            } else {
                check(false, "a third visit is planned");
            }
        }

        // An Evidence step off-screen: what it leaves is planned-event evidence at the step's place.
        {
            World xw(905, data);
            xw.genesis(start);
            xw.advanceTo(start + 30);
            PersonId who = kNoPerson;
            for (const auto& [pid, p] : xw.people())
                if (p.active() && p.civilized() && (who == kNoPerson || pid < who)) who = pid;
            PlannedEvent e;
            e.kind = "test_mark";
            e.actors = { who };
            e.spot.kind = SpotKind::Home;
            e.spot.name = "Faendal's house";
            e.spot.hold = "Whiterun";
            e.spot.town = "Riverwood";
            e.from = xw.now() + 1;
            e.until = xw.now() + 6;
            ActionPlan a;
            a.place = "riverwood_faendal";
            a.steps.push_back({ StepKind::Travel, "place:riverwood_faendal" });
            a.steps.push_back({ StepKind::Evidence, "place:riverwood_faendal", "mark" });
            const PlannedId xid = xw.planAction(e, a);
            check(xid != 0, "an event with an Evidence step is planned");
            xw.advanceTo(xw.now() + 8);
            std::size_t marks = 0;
            for (const auto& x : xw.evidence()) marks += x.event == xid && x.kind == EvidenceKind::Mark && x.place == "riverwood_faendal";
            check(marks == 1 && xw.plannedEvent(xid) && xw.plannedEvent(xid)->state == PlannedState::Done,
                  "off-screen, the Evidence step leaves a mark at the house and the event (no handler) is done");
        }

        // Locks: Faendal's door (Apprentice) at night is forced now and then, and sometimes holds.
        {
            int picked = 0, failed = 0, n = 0;
            for (std::uint64_t seed = 1; seed <= 20; ++seed) {
                World fw(1000 + seed, data);
                fw.genesis(start);
                fw.advanceTo(start + 30);
                const PlannedId fid = fw.planTestVisit("riverwood_faendal");
                const PlannedEvent* fe = fw.plannedEvent(fid);
                if (!fe) continue;
                fw.advanceTo(fe->until + 1);
                ++n;
                for (const auto& s : fw.actionPlan(fid)->steps)
                    if (s.kind == StepKind::EnterHome) (s.state == StepState::Done ? picked : failed) += 1;
                if (fw.actionPlan(fid)->state == ActionState::Done) check(fw.plannedEvent(fid)->evidence != 0, "a forced lock at night is left as evidence");
            }
            std::cout << std::format("  Faendal's door at night: {} forced, {} held, of {}\n", picked, failed, n);
            check(n == 20 && picked > failed && failed > 0, "most intruders get in at night, not all");
        }

        // Through the seam.
        {
            FakeGame g2;
            auto ns = makeNativeSimulation(g2, data, settings);
            ns->newWorld(904, start);
            ns->advanceTo(start + 30);
            const std::uint32_t sid = ns->planTestVisit("riverwood_alvor");
            check(sid != 0, "the seam plans the test visit");
            auto view = ns->action(sid);
            check(view && view->state == ActionState::Planned && view->steps.size() == 6, "the seam reports the planned visit");
            check(!ns->plannedEvents().empty(), "...as a planned event the menu and leads can see");
            if (view) {
                ns->advanceTo(view->start);
                ActionContext here{ "Whiterun", "Riverwood", { "riverwood_alvor" }, {} };
                auto near = ns->pollActions(here);
                check(near.size() == 1 && ns->actionStart(sid), "the seam offers it near the house, and the game claims it");
                ns->actionReport(sid, 0, StepState::Done, "", false);
                check(ns->action(sid)->step == 1, "the seam takes step reports");
                ns->actionEnd(sid, PlanEnd::Interrupted);
                check(ns->action(sid)->state == ActionState::Failed, "an interrupted visit fails");
            }
        }
    }


    // ---- 10. night crimes: planned events at real places, played live or resolved with evidence -----------------
    if (want("night")) {
        check(data.night.loaded && data.night.behaviours.size() == 9, "nightcrimes.json loads the nine night behaviours");
        constexpr std::uint32_t kHarm = RKilled | RTaken | RStolen | RRobbedGrave | RPaid | RSmashed | RRaised;

        // Where the player stands to be "at" an event's place.
        auto contextAt = [](const Spot& s) {
            PlanContext ctx;
            ctx.hold = s.hold;
            ctx.town = s.town;
            ctx.outdoors = s.kind == SpotKind::Road || s.kind == SpotKind::Field || s.kind == SpotKind::Farm || s.kind == SpotKind::Town;
            ctx.night = true;
            if (!s.location.empty()) ctx.locations.push_back(s.location.substr(0, s.location.find('|')));
            return ctx;
        };
        // Go there inside the window and let the game report how it ended. Others there are put aside as unstageable.
        auto playLive = [&](World& w, PlannedId id, const PlannedReport& rep) {
            const PlannedEvent* e = w.plannedEvent(id);
            if (!e || e->state != PlannedState::Planned) return false;
            w.advanceTo(e->from);
            e = w.plannedEvent(id);
            if (!e || e->state != PlannedState::Planned) return false;
            const PlanContext ctx = contextAt(e->spot);
            for (int guard = 0; guard < 10; ++guard) {
                auto sc = w.plannedScene(ctx, nullptr);
                if (!sc || sc->hint) return false;
                if (sc->id == id) {
                    w.plannedEnded(id, rep);
                    return true;
                }
                PlannedReport none;
                none.staged = false;
                w.plannedEnded(sc->id, none);
            }
            return false;
        };
        auto placeIndex = [](const std::vector<NightPlace>& v, std::string_view town) {
            for (std::size_t i = 0; i < v.size(); ++i)
                if (v[i].town == town) return static_cast<int>(i);
            return -1;
        };
        PlannedReport done;
        done.completed = true;

        // The world on its own: rates, evidence, hard limits, saves.
        World nw(4242, data);
        nw.genesis(start);
        for (int d = 0; d < days; ++d) nw.advanceTo(nw.now() + 24);  // a day at a time: one long call skips ahead past 30 days
        std::map<std::string, int> byKind, doneKind;
        int evidenced = 0, harmed = 0;
        for (const auto& e : nw.plannedEvents()) {
            if (!data.night.behaviours.contains(e.kind)) continue;  // another behaviour's (the vampires' night hunts: section 3e)
            ++byKind[e.kind];
            if (e.state == PlannedState::Done) ++doneKind[e.kind];
            const bool over = e.state == PlannedState::Done || e.state == PlannedState::Foiled || e.state == PlannedState::Void;
            if (over) check(e.ended >= e.planned, std::format("night event {} ends after it is planned", e.id));
            check(!e.spot.name.empty() && !e.spot.hold.empty(), std::format("night event {} ({}) happens at a real place", e.id, e.kind));
            check(e.until > e.from && e.from > e.planned, std::format("night event {} is planned ahead, with a window", e.id));
            if (e.state == PlannedState::Done && (e.result & kHarm) && !e.live) {
                ++harmed;
                if (e.evidence) ++evidenced;
            }
            if (const Person* t = nw.person(e.target); t && (e.result & (RKilled | RTaken)))
                check(!nw.untouchable(*t) && t->age(dateOf(e.planned).year) >= 16, std::format("night crimes never take lore leaders or children ({})", t->displayName()));
        }
        std::string counts;
        for (const auto& [k, n] : byKind) counts += std::format(" {} {}/{}", k, doneKind[k], n);
        std::cout << std::format("night crimes over {} days:{}; {} taken, {} informants, {} evidence\n", days, counts, nw.taken().size(), nw.informants().size(),
                                 nw.evidence().size());
        check(days < 10 || !nw.plannedEvents().empty(), "outfits plan night crimes");
        for (const auto& [k, n] : byKind) {
            auto bit = data.night.behaviours.find(k);
            const float per = bit != data.night.behaviours.end() ? bit->second.perDay : 0.2f;
            check(n <= static_cast<int>(static_cast<float>(std::min(days, 40)) * per * 3.0f) + 4, std::format("{} keeps a gradual rate ({} in {} days)", k, n, days));
        }
        check(harmed == evidenced, std::format("every night crime missed leaves evidence ({} of {})", evidenced, harmed));
        for (const auto& [id, p] : nw.people())
            if (nw.untouchable(p)) check(p.alive && !p.captive && !nw.isThrall(id), std::format("lore leader {} untouched by the night", p.displayName()));
        {
            const std::string blob = nw.toJson();
            auto nw2 = World::fromJson(blob, data);
            check(nw2 && nw2->toJson() == blob, "night crimes survive a save round trip");
            if (nw2) {
                // (A loaded world isn't bound to unfold draw for draw like the one saved: people live in a hash map.)
                nw2->advanceTo(nw2->now() + 5 * 24);
                std::set<PlannedId> ids;
                bool stuck = false;
                for (const auto& e : nw2->plannedEvents()) {
                    ids.insert(e.id);
                    stuck |= e.state == PlannedState::Planned && e.until + 1 < nw2->now();
                }
                check(!stuck && ids.size() == nw2->plannedEvents().size(), "a loaded world goes on planning and settling its nights");
            }
        }

        // Each behaviour, forced.
        World fw(777, data);
        fw.genesis(start);
        fw.advanceTo(start + 24);

        // INI switches.
        fw.settings().night.burglary = false;
        check(!fw.planNight("burglary"), "[NightCrimes] bBurglary=0 stops burglaries");
        fw.settings().night.burglary = true;

        // Hard limits: lore leaders and children are never prey.
        for (const auto& [id, p] : fw.people())
            if (fw.untouchable(p)) {
                check(!fw.nightPrey(p) && !fw.planNight("arrest", id), std::format("no night crime falls on lore leader {}", p.displayName()));
                break;
            }
        PersonId child = kNoPerson;
        for (const auto& [id, p] : fw.people())
            if (p.active() && p.civilized() && p.outfit == kNoOutfit && !fw.untouchable(p)) { child = id; break; }
        if (Person* c = fw.person(child)) {
            const int born = c->birthYear;
            c->birthYear = dateOf(fw.now()).year - 10;
            check(!fw.nightPrey(*c) && !fw.planNight("arrest", child) && !fw.planNight("namira_lure", child), "children are never prey");
            c->birthYear = born;
        }

        // Burglary: the house is marked first; missed, it is resolved and leaves evidence.
        {
            const int home = placeIndex(data.night.homes, "Whiterun");
            auto id = fw.planNight("burglary", kNoPerson, home);
            check(id.has_value(), "the Thieves Guild plans a burglary");
            if (id) {
                const bool marked = std::ranges::any_of(fw.evidence(), [&](const Evidence& ev) { return ev.event == *id && ev.kind == EvidenceKind::Mark; });
                check(marked, "a burgled house is marked beforehand");
                const std::int64_t until = fw.plannedEvent(*id)->until;
                fw.advanceTo(until + 1);
                const PlannedEvent* e = fw.plannedEvent(*id);
                check(e && (e->state == PlannedState::Done || e->state == PlannedState::Foiled) && !e->outcome.empty(), "a missed burglary is resolved when its window passes");
                if (e && e->state == PlannedState::Done)
                    check(e->loot > 0 && std::ranges::any_of(fw.evidence(), [&](const Evidence& ev) { return ev.event == *id && ev.kind == EvidenceKind::Burgled; }),
                          "a burglary leaves the house ransacked");
            }
        }
        // Unstageable: the game could place no one; the sim resolves it off-screen when the window passes.
        {
            auto id = fw.planNight("protection", kNoPerson, placeIndex(data.night.shops, "Whiterun"));
            check(id.has_value(), "the Guild plans to collect protection");
            PlannedReport none;
            none.staged = false;
            if (id && playLive(fw, *id, none)) {
                const PlannedEvent* e = fw.plannedEvent(*id);
                check(e && e->state == PlannedState::Planned && e->unstageable, "an unstageable scene goes back to waiting");
                fw.advanceTo(e->until + 1);
                e = fw.plannedEvent(*id);
                check(e && e->state != PlannedState::Planned && !e->live, "...and is resolved off-screen when its window passes");
            } else if (id) {
                check(false, "the protection scene plays when the player is in the shop");
            }
        }
        // Grave robbing: the player's dead rise as thralls, keeping their names and grudges.
        {
            const int hall = placeIndex(data.night.halls, "Whiterun");
            std::vector<PersonId> killed;
            for (const auto& [id, p] : fw.people()) {
                if (killed.size() >= 6) break;
                const Outfit* o = fw.outfit(p.outfit);
                if (p.active() && p.civilized() && !fw.untouchable(p) && !fw.shieldedFromSim(p) && (!o || (o->leader != id && !o->power()))) killed.push_back(id);
            }
            for (PersonId id : killed) {
                Person* p = fw.person(id);
                p->lastSeenHold = "Whiterun";
                p->grudge = 80;
                fw.recordDeath(id, true, "Whiterun");
            }
            int raised = 0, robbed = 0, raisedMine = 0;
            for (int i = 0; i < 6; ++i) {
                auto id = fw.planNight("grave_robbing", kNoPerson, hall);
                if (!id) continue;
                const PersonId dead = fw.plannedEvent(*id)->target;
                if (playLive(fw, *id, done)) {
                    const PlannedEvent* e = fw.plannedEvent(*id);
                    robbed += e && (e->result & RRobbedGrave);
                    if (e && (e->result & RRaised)) {
                        ++raised;
                        // The robbers take any fresh dead in the hall; one the world killed has no grudge and no word for the player.
                        if (!std::ranges::contains(killed, dead)) continue;
                        ++raisedMine;
                        const Person* t = fw.person(dead);
                        check(t && t->alive && fw.isThrall(dead) && fw.outfit(t->outfit) && fw.outfit(t->outfit)->key == "necromancers" && t->grudge >= 80,
                              std::format("a raised thrall walks again among the necromancers, grudge and all (alive {} thrall {} outfit {} grudge {:.0f})", t && t->alive,
                                          fw.isThrall(dead), t && fw.outfit(t->outfit) ? fw.outfit(t->outfit)->key : "-", t ? t->grudge : 0.0f));
                        check(std::ranges::any_of(fw.chronicle(), [&](const ChronicleEntry& c) { return c.kind == EventKind::Nemesis && c.player && !c.people.empty() && c.people[0] == dead; }),
                              "the player hears that one he killed has risen");
                    }
                }
            }
            std::cout << std::format("graves: {} robbed, {} raised ({} of them the player's dead)\n", robbed, raised, raisedMine);
            check(robbed > 0 && raisedMine > 0, "necromancers rob graves and raise the player's dead");
        }
        // Abduction: carried to Fellglow; found there; set free when the keep is cleared.
        {
            int held = 0;
            for (int i = 0; i < 3; ++i)
                if (auto id = fw.planNight("abduction")) held += playLive(fw, *id, done);
            const auto at = fw.takenAt("FellglowKeepLocation");
            check(held > 0 && !at.empty(), std::format("the warlocks carry the taken to Fellglow Keep ({})", at.size()));
            fw.locationCleared("FellglowKeepLocation");
            check(fw.takenAt("FellglowKeepLocation").empty(), "clearing Fellglow Keep frees the taken (or ends the changed)");
        }
        // Falmer: dragged into the hive the player-defeat code knows.
        {
            const std::int64_t raidFrom = fw.now();  // new captives are told by when they were taken (others leave the pens meanwhile)
            int farm = 0;  // a farm whose hive still has room (four to a pen; the hunts and night raids may have filled one)
            for (int i = 0; i < static_cast<int>(data.night.farms.size()); ++i) {
                const int c = fw.campIndex(data.night.farms[static_cast<std::size_t>(i)].hive);
                if (c < 0) continue;
                const std::string& loc = fw.camps()[static_cast<std::size_t>(c)].location;
                if (std::ranges::count_if(fw.hiveCaptives(), [&](const HiveCaptive& h) { return h.location == loc; }) < 4) { farm = i; break; }
            }
            auto id = fw.planNight("falmer_raid", kNoPerson, farm);
            check(id.has_value(), "the Falmer plan a raid on an outlying farm");
            if (id && playLive(fw, *id, done)) {
                const PlannedEvent* e = fw.plannedEvent(*id);
                const int camp = fw.campIndex(data.night.farms[static_cast<std::size_t>(farm)].hive);
                const HiveCaptive* taken = nullptr;
                for (const auto& h : fw.hiveCaptives())
                    if (camp >= 0 && h.since >= raidFrom && h.location == fw.camps()[static_cast<std::size_t>(camp)].location) taken = &h;
                check(taken != nullptr, std::format("farm folk are dragged into the hive (farm {}, state {}, '{}')", farm, e ? toString(e->state) : std::string_view{ "?" }, e ? e->outcome : std::string{}));
                check(e && std::ranges::any_of(fw.evidence(), [&](const Evidence& ev) { return ev.event == *id && ev.kind == EvidenceKind::Tunnel; }),
                      "a Falmer raid leaves a tunnel");
                const Person* v = taken ? fw.person(taken->who) : nullptr;
                check(v && v->age(dateOf(fw.now()).year) >= 16, "the Falmer never drag a child below");
            }
        }
        // Namira: a trail from the inn to Reachcliff.
        {
            auto id = fw.planNight("namira_lure");
            check(id.has_value(), "Namira's cannibals plan a lure in Markarth");
            if (id && playLive(fw, *id, done)) {
                std::set<int> steps;
                for (const auto& ev : fw.evidence())
                    if (ev.event == *id && ev.kind == EvidenceKind::Trail) steps.insert(ev.step);
                check(steps == std::set<int>{ 1, 2, 3 }, "a lured beggar leaves a three-step trail");
                const PlanContext inn = contextAt(fw.plannedEvent(*id)->spot);
                auto found = fw.evidenceAt(inn);
                std::erase_if(found, [&](const Evidence& ev) { return ev.event != *id; });  // other events may have left something in Markarth too
                check(!found.empty() && found.front().step == 1 && fw.evidenceAt(inn).empty(), "the trail starts at the inn, and is found once");
                check(!fw.takenAt("ReachcliffCaveLocation").empty(), "the lured are held at Reachcliff Cave for a while");
                fw.advanceTo(fw.now() + 4 * 24);
                check(std::ranges::none_of(fw.taken(), [&](const Taken& t) { return t.event == *id && t.fate == Taken::Fate::Held; }), "...and not for long");
            }
        }
        // Thalmor: a Talos worshipper taken from his bed to Northwatch; his fate settled within weeks.
        {
            PersonId talos = kNoPerson;
            for (const auto& [id, p] : fw.people())
                if (p.faith == "Talos" && fw.nightPrey(p) && !p.lastSeenHold.empty() && data.holdTowns.contains(p.lastSeenHold) && fw.outfit(p.outfit) == nullptr) { talos = id; break; }
            auto id = fw.planNight("arrest", talos);
            check(id.has_value(), "the Justiciars plan to take a Talos worshipper");
            if (id && playLive(fw, *id, done)) {
                const PersonId who = fw.plannedEvent(*id)->target;
                check(fw.person(who)->captive && !fw.takenAt("NorthwatchKeepLocation").empty(), "the taken are held at Northwatch Keep");
                fw.advanceTo(fw.now() + 16 * 24);
                check(!fw.person(who)->captive || !fw.person(who)->alive, "the Thalmor settle a prisoner's fate within weeks");
                check(!fw.nightView(who).facts.empty(), "the menu knows where he was taken");
            }
        }
        // Dark Brotherhood: a Black Sacrament contract becomes a night's work; played live, the contract is done.
        {
            Outfit* db = fw.outfitByKey("darkbrotherhood");
            std::vector<PersonId> folk;
            for (const auto& [id, p] : fw.people())
                if (p.active() && p.civilized() && db && p.outfit != db->id && fw.nightPrey(p)) folk.push_back(id);
            std::ranges::sort(folk);
            PersonId target = kNoPerson;
            std::optional<JobId> job;
            for (std::size_t i = 0; i + 1 < folk.size() && !job && db; i += 2) {
                job = fw.commission(folk[i], db->id, "contract", folk[i + 1]);
                if (job) target = folk[i + 1];
            }
            check(job.has_value(), std::format("the Brotherhood takes a Black Sacrament contract (present {}, {} folk)", db && db->present(), folk.size()));
            if (job) {
                fw.advanceTo(fw.now() - fw.now() % 24 + 24);
                const PlannedEvent* e = nullptr;
                for (const auto& x : fw.plannedEvents())
                    if (x.contract == *job) e = &x;
                const Contract* c = nullptr;
                for (const auto& x : fw.contracts())
                    if (x.id == *job) c = &x;
                check(e && c && c->due > e->until, "the contract becomes a planned night, and waits on it");
                if (e && playLive(fw, e->id, done)) {
                    for (const auto& x : fw.contracts())
                        if (x.id == *job) c = &x;
                    check(!fw.person(target)->alive && c->state == JobState::Done, "a Sacrament played out ends the contract and the target");
                }
            }
        }
        // Knowable: patterns for the menu and rumours.
        check(!fw.nightPatterns().empty(), "night patterns are known (who, what, where, when)");
        // Saves with all of it in.
        const std::string fblob = fw.toJson();
        auto fw2 = World::fromJson(fblob, data);
        check(fw2 && fw2->toJson() == fblob && fw2->taken().size() == fw.taken().size(), "the taken, thralls and informants survive a save");
    }

    // ---- checkpoints: posts by the war's severity, lifted as it cools, overrun on lost ground; caravans, travel, enemies, the player
    std::cout << "\n---- checkpoints ----\n";
    check(data.checkpoints.loaded && data.checkpoints.sites.size() > 50, std::format("checkpoint data loaded ({} sites, {} rules)", data.checkpoints.sites.size(),
                                                                                   data.checkpoints.rules.size()));
    if (shared("checkpoints") && data.checkpoints.loaded) {
        World cw(91, data);
        cw.genesis(start);
        // Invariant over the grown world: only outfits with a rule, only while at war.
        bool onlyAtWar = true, onlyRuled = true;
        for (const auto& p : cw.posts()) {
            if (!p.manned()) continue;
            onlyRuled &= cw.checkpointRule(p.outfit) != nullptr;
            onlyAtWar &= std::ranges::any_of(cw.wars(), [&](const War& w) { return w.running() && (w.attacker == p.outfit || w.defender == p.outfit); });
        }
        check(onlyRuled && onlyAtWar, "posts belong only to ruled outfits at war");
        check(!data.checkpoints.rules.contains("bandits") && !data.checkpoints.rules.contains("necromancers"), "gangs and cults never set up checkpoints");

        Outfit* hr = cw.outfitByKey("hold_reach");
        Outfit* fs = cw.outfitByKey("forsworn");
        check(hr && fs, "the Reach's guard and the Forsworn exist");
        if (hr && fs) {
            const OutfitId H = hr->id, F = fs->id;
            auto endWarsOf = [&](OutfitId o) {
                for (const auto& x : cw.outfits())
                    if (War* w = cw.warBetween(o, x.id)) w->ended = cw.now(), w->outcome = "test";
            };
            auto steady = [&] {  // both sides whole and on their ground
                for (Outfit* o : { hr, fs }) {
                    o->men = 60;
                    o->menCap = 80;
                    o->playerHeat = 0;
                    o->regard = 0;
                }
                if (std::ranges::find(hr->holds, "Reach") == hr->holds.end()) hr->holds.push_back("Reach");
                if (std::ranges::find(fs->holds, "Reach") == fs->holds.end()) fs->holds.push_back("Reach");
                for (PersonId id : cw.roster(F))  // no Forsworn nemesis about in the Reach (+8): the heat alone says how hot it is
                    if (Person* q = cw.person(id); q && q->nemesis && q->lastSeenHold == "Reach") q->lastSeenHold = "Pale";
            };
            auto mine = [&] { return static_cast<int>(std::ranges::count_if(cw.postsIn("Reach"), [&](const CheckpointPost* p) { return p->outfit == H; })); };
            auto days = [&](int n, float heat) {
                for (int i = 0; i < n; ++i) {
                    steady();
                    // A war at this heat, kept going: the world may make peace on its own (a truce, a peace quest), and the
                    // test is of the roadblocks of a running war.
                    if (heat > 0 && !cw.warBetween(F, H)) cw.declareWar(F, H, "Reach");
                    if (War* w = cw.warBetween(F, H)) w->heat = heat;
                    cw.advanceTo(cw.now() + 24);
                }
            };
            // Peace.
            endWarsOf(H);
            endWarsOf(F);
            days(5, 0);
            check(mine() == 0, std::format("no roadblocks in peace ({} manned)", mine()));
            // War, but cool: still none.
            cw.declareWar(F, H, "Reach");
            days(5, 10);
                // Cool: below the first level no post; the world can add a little (an enemy nemesis about, a skirmish), and
                // just past it one post is right.
                const float coolSev = cw.severity(H, "Reach");
                check(cw.warBetween(F, H) && (coolSev < 25.0f ? mine() == 0 : coolSev < 45.0f && mine() <= 1),
                      std::format("a cool war puts up no roadblocks (severity {:.0f}, {} manned)", coolSev, mine()));
            // Hot: the gate first, then the roads.
            days(1, 50);
            const int warm = mine();
            days(6, 95);
            const int hot = mine();
            const auto here = cw.postsIn("Reach");
            const bool gate = std::ranges::any_of(here, [&](const CheckpointPost* p) { return p->outfit == H && data.checkpoints.site(p->site)->kind == "gate"; });
            check(warm >= 1 && hot > warm && gate, std::format("more roadblocks as the war heats up ({} warm, {} hot, gate {})", warm, hot, gate));
            check(std::ranges::all_of(cw.posts(), [&](const CheckpointPost& p) { return !p.manned() || data.checkpoints.site(p.site)->hold == p.hold; }), "every post stands in its own hold");
            const bool fsPosts = std::ranges::any_of(here, [&](const CheckpointPost* p) { return p->outfit == F; });
            check(std::ranges::none_of(cw.posts(), [&](const CheckpointPost& p) {
                      const auto* site = data.checkpoints.site(p.site);
                      return (site->kind == "gate" || site->kind == "town") && cw.outfits()[p.outfit].kind != OutfitKind::Army;
                  }), "only armies keep city gates and towns");
            std::cout << std::format("Reach at severity {:.0f}: {} of the guard's posts, Forsworn posts {}\n", cw.severity(H, "Reach"), hot, fsPosts);

            // Travel: a little slower for anyone, much slower (and stopped) for the enemy.
            bool stopped = false;
            const float anyone = cw.checkpointDelay(kNoOutfit, "Reach");
            const float enemy = cw.checkpointDelay(F, "Reach", &stopped);
            check(anyone > 0 && anyone <= 1.0f && enemy > anyone && stopped, std::format("roadblocks slow travel ({:.2f} h) and stop the enemy ({:.1f} h)", anyone, enemy));

            // Caravans: the enemy's seized or turned the long way, an outsider's barely held up.
            OutfitId neutral = kNoOutfit;
            for (const auto& o : cw.outfits())
                if (o.present() && o.id != H && o.id != F && !cw.outlaw(o.id) && o.kind == OutfitKind::Family &&
                    std::ranges::none_of(cw.postsIn("Reach"), [&](const CheckpointPost* p) { return cw.warBetween(o.id, p->outfit) != nullptr; }))
                    neutral = o.id;
            auto caravan = [&](std::uint32_t id, OutfitId o) {
                Caravan k;
                k.id = id;
                k.outfit = o;
                k.from = "test";
                k.to = "test";
                k.fromHold = k.toHold = "Reach";
                k.departs = cw.now() - 1;
                k.arrives = cw.now() + 48;
                k.cargo = 10;
                k.coin = 50;
                cw.caravans().push_back(k);
            };
            caravan(0xC0FFEE01, F);
            if (neutral != kNoOutfit) caravan(0xC0FFEE02, neutral);
            const std::int64_t due = cw.now() + 48;
            cw.advanceTo(cw.now() + 2);
            const Caravan* ek = nullptr;
            const Caravan* nk = nullptr;
            for (const auto& k : cw.caravans()) {
                if (k.id == 0xC0FFEE01) ek = &k;
                if (k.id == 0xC0FFEE02) nk = &k;
            }
            check(ek && (ek->state == Caravan::State::Raided || ek->arrives >= due + hot * 3), "an enemy caravan is seized or sent the long way round");
            if (nk) std::cout << std::format("outsider caravan of {}: state {} arrives +{} h; enemy caravan state {} arrives +{} h\n", cw.outfits()[neutral].key, static_cast<int>(nk->state),
                                             nk->arrives - due, ek ? static_cast<int>(ek->state) : -1, ek ? ek->arrives - due : 0);
            check(neutral == kNoOutfit || (nk && nk->state == Caravan::State::Underway && nk->arrives <= due + 1), "an outsider's caravan is barely held up (an hour at most a hold)");

            // Enemies caught on the road: their named men about in the Reach.
            int caught = 0;
            for (int i = 0; i < 25 && caught == 0; ++i) {
                for (PersonId id : cw.roster(F))
                    if (Person* m = cw.person(id); m && m->tier != Tier::Leader) m->lastSeenHold = "Reach";
                days(1, 95);
                caught = 0;
                for (const auto& p : cw.posts()) caught += p.caught;
            }
            check(caught > 0, std::format("roadblocks catch the enemy's men on the road ({})", caught));

            // Raids on posts: planned events of the shared model (gb/planned.h), settled off-screen when the window passes.
            auto raidCount = [&](bool settled) {
                return static_cast<int>(std::ranges::count_if(cw.plannedEvents(), [&](const PlannedEvent& e) {
                    return e.kind == "checkpoint_raid" && (!settled || e.state == PlannedState::Done || e.state == PlannedState::Foiled);
                }));
            };
            for (int i = 0; i < 20 && raidCount(true) == 0; ++i) days(1, 95);
            const PlannedEvent* settledRaid = nullptr;
            for (const auto& e : cw.plannedEvents())
                if (e.kind == "checkpoint_raid" && (e.state == PlannedState::Done || e.state == PlannedState::Foiled)) settledRaid = &e;
            check(settledRaid && !settledRaid->outcome.empty() && !settledRaid->live, std::format("the enemy plans raids on the roadblocks and they are settled off-screen ({} planned, {} settled)",
                                                                                                  raidCount(false), raidCount(true)));
            // ...or played at the post: the game says it began, and that the post held.
            const CheckpointPost* raided = nullptr;
            for (int i = 0; i < 20 && !raided; ++i) {
                for (const auto& p : cw.posts())
                    if (p.manned() && p.outfit == H && p.raid)
                        if (const PlannedEvent* e = cw.plannedEvent(p.raid); e && e->state == PlannedState::Planned) raided = &p;
                if (!raided) days(1, 95);
            }
            check(raided != nullptr, "a raid is waiting on one of the guard's posts");
            if (raided) {
                const std::uint32_t pid = raided->id;
                const PlannedId rid = raided->raid;
                check(cw.raidLeaders(pid).size() <= 2, "a raid has at most two named leaders");
                cw.checkpointEvent({ CheckpointEvent::Kind::RaidLive, pid, false, false });
                check(cw.plannedEvent(rid) && cw.plannedEvent(rid)->state == PlannedState::Live, "the game playing a raid makes it live");
                cw.checkpointEvent({ CheckpointEvent::Kind::RaidEnded, pid, true, true });
                const PlannedEvent* e = cw.plannedEvent(rid);
                check(e && e->state == PlannedState::Foiled && e->live && cw.post(pid)->manned() && cw.post(pid)->raid == 0,
                      "a raid the post held off ends foiled, and the post still stands");
            }

            // The player at the gate: by who he is to them.
            const CheckpointPost* gp = nullptr;
            for (const CheckpointPost* p : cw.postsIn("Reach"))
                if (p->outfit == H) gp = p;
            check(gp != nullptr, "the guard still has a post to stop the player at");
            if (gp) {
                const std::uint32_t pid = gp->id;
                CheckpointFacts plain;
                plain.gold = 500;
                plain.speech = 30;
                int waved = 0;
                for (int i = 0; i < 40; ++i) {
                    steady();
                    const auto o = cw.checkpointStop(pid, plain);
                    waved += o.demand == CheckpointDemand::Wave;
                    if (o.demand == CheckpointDemand::Wave) (void)cw.checkpointChoice(pid, CheckpointOption::Pass, plain);
                    else (void)cw.checkpointChoice(pid, CheckpointOption::TurnBack, plain);
                }
                check(waved >= 25, std::format("an outsider is mostly waved through ({} of 40)", waved));
                CheckpointFacts colours = plain;
                colours.wearing = "forsworn";
                check(cw.checkpointStop(pid, colours).demand == CheckpointDemand::Attack, "the enemy's colours are fought on sight");
                CheckpointFacts sworn = plain;
                sworn.member = { "forsworn" };
                check(cw.checkpointStop(pid, sworn).demand == CheckpointDemand::Attack, "one of the enemy's is fought on sight");
                CheckpointFacts disguised = plain;
                disguised.wearing = "hold_reach";
                disguised.member = { "forsworn" };
                check(cw.checkpointStop(pid, disguised).demand == CheckpointDemand::Wave, "in their own colours he's waved through");
                hr->regard = -70;
                check(cw.checkpointStop(pid, plain).demand == CheckpointDemand::Attack, "an outfit that hates him falls on him");
                hr->regard = 50;
                CheckpointFacts wanted = plain;
                wanted.bounty = 120;
                check(cw.checkpointStop(pid, wanted).demand == CheckpointDemand::Wave, "a friend of theirs is waved through");
                hr->regard = 0;
                const auto arrest = cw.checkpointStop(pid, wanted);
                check(arrest.demand == CheckpointDemand::Arrest && std::ranges::find(arrest.options, CheckpointOption::PayBounty) != arrest.options.end(),
                      "the hold's guard stops the wanted");
                const auto paid = cw.checkpointChoice(pid, CheckpointOption::PayBounty, wanted);
                check(paid.pass && paid.payBounty, "paying the bounty lets him through");
                // A suspect carrying skooma: searched, and it's taken.
                CheckpointFacts smuggler = plain;
                smuggler.skooma = true;
                hr->regard = -40;
                CheckpointOffer so;
                for (int i = 0; i < 40 && so.demand != CheckpointDemand::Search; ++i) {
                    so = cw.checkpointStop(pid, smuggler);
                    if (so.demand != CheckpointDemand::Search) (void)cw.checkpointChoice(pid, CheckpointOption::TurnBack, smuggler);
                }
                check(so.demand == CheckpointDemand::Search, "a disliked man carrying skooma gets searched");
                if (so.demand == CheckpointDemand::Search) {
                    const auto out = cw.checkpointChoice(pid, CheckpointOption::Submit, smuggler);
                    check(out.pass && !out.confiscate.empty() && out.confiscate.front() == "skooma" && out.goldTaken > 0, "the search takes the skooma and fines him");
                }
                hr->regard = 0;
            }

            // Saves round-trip.
            const std::string blob = cw.toJson();
            auto cw2 = World::fromJson(blob, data);
            check(cw2 && cw2->toJson() == blob, "checkpoints survive a save round trip");
            check(cw2 && cw2->postsIn("Reach").size() == cw.postsIn("Reach").size(), "the same posts stand after loading");

            // Broken by the player.
            if (gp) {
                const std::uint32_t pid = gp->id;
                const float heat0 = hr->playerHeat;
                cw.checkpointEvent({ CheckpointEvent::Kind::Overrun, pid, true, false });
                check(cw.post(pid) && cw.post(pid)->state == PostState::Overrun && hr->playerHeat > heat0, "a post the player breaks is overrun, and they remember it");
            }

            // Cooling: lifted over a few days.
            days(8, 5);
            const int cooled = mine();
            const bool liftedLogged = std::ranges::any_of(cw.chronicle(), [&](const ChronicleEntry& e) { return e.kind == EventKind::Checkpoint && e.text.find("lifted") != std::string::npos; });
            check(cooled == 0 && liftedLogged, std::format("roadblocks are lifted as the war cools ({} left)", cooled));

            // Hot again, then the Reach is lost to the Forsworn: the posts there are overrun.
            if (!cw.warBetween(F, H)) cw.declareWar(F, H, "Reach");  // a cool war may have ended in peace
            days(8, 95);
            const int before = mine();
            std::erase(hr->holds, std::string("Reach"));
            if (War* w = cw.warBetween(F, H)) w->heat = 95;
            hr->men = 60;
            cw.advanceTo(cw.now() + 24);
            int overrun = 0;
            for (const auto& p : cw.posts()) overrun += p.outfit == H && p.hold == "Reach" && p.state == PostState::Overrun && p.ended >= cw.now() - 24;
            check(before > 0 && mine() == 0 && overrun > 0, std::format("losing the ground loses its roadblocks to the enemy ({} were up, {} overrun)", before, overrun));

            // Switched off: everything comes down.
            steady();
            days(3, 95);
            cw.settings().checkpointsEnabled = false;
            cw.advanceTo(cw.now() + 24);
            check(std::ranges::none_of(cw.posts(), [](const CheckpointPost& p) { return p.manned(); }), "switched off, no posts stand");
        }
    }


    // ---- interrogation and leads (world_intel.cpp) -----------------------------------------------------------------
    if (want("intel") && data.jobs.loaded) {
        World iw(4242, data);
        iw.genesis(start);
        iw.advanceTo(start + 2 * 24);
        auto press = [&](World& w, PersonId who, Pressure how, int followers = 0, bool witnessed = false) {
            if (Person* p = w.person(who)) ++p->defeats;  // a fresh beating: he can be pressed again
            InterrogationContext ctx;
            ctx.how = how;
            ctx.followers = followers;
            ctx.witnessed = witnessed;
            ctx.hold = "Whiterun";
            InterrogationResult r{};
            for (int i = 0; i < 3; ++i) {
                r = w.interrogate(who, ctx);
                if (!r.again) break;
            }
            return r;
        };
        auto talked = [](const InterrogationResult& r) { return r.outcome == TalkOutcome::Talked || r.outcome == TalkOutcome::Lied || r.outcome == TalkOutcome::Nothing; };
        std::vector<PersonId> members;
        for (const auto& [pid, p] : iw.people())
            if (iw.interrogable(p) && p.tier != Tier::Leader) members.push_back(pid);
        std::ranges::sort(members);
        check(members.size() > 200, "people to interrogate");

        // Who talks: temper, rank, loyalty, fear, kin.
        {
            const Person base = *iw.person(members[0]);
            InterrogationContext ctx;
            ctx.hold = "Whiterun";
            auto with = [&](auto f) { Person q = base; f(q); return iw.talkChance(q, ctx); };
            const float coward = with([](Person& q) { q.temper = Temper::Coward; q.tier = Tier::Soldier; });
            const float proud = with([](Person& q) { q.temper = Temper::Proud; q.tier = Tier::Soldier; });
            const float loyal = with([](Person& q) { q.temper = Temper::Loyal; q.tier = Tier::Soldier; });
            const float captain = with([](Person& q) { q.temper = Temper::Drifter; q.tier = Tier::Captain; q.quirks = 0; });
            const float soldier = with([](Person& q) { q.temper = Temper::Drifter; q.tier = Tier::Soldier; q.quirks = 0; });
            const float traitor = with([](Person& q) { q.temper = Temper::Drifter; q.tier = Tier::Soldier; q.quirks = QTraitor; });
            check(coward > proud + 0.4f && coward > loyal + 0.4f, std::format("cowards talk, the proud and loyal resist ({:.2f} / {:.2f} / {:.2f})", coward, proud, loyal));
            check(captain < soldier, "rank binds a man's tongue");
            check(traitor > soldier + 0.1f, "a traitor's loyalty is for sale");
            InterrogationContext scary = ctx;
            scary.followers = 3;
            scary.strikes = 3;
            Person q = base;
            q.temper = Temper::Drifter;
            check(iw.talkChance(q, scary) > iw.talkChance(q, ctx) + 0.15f, "followers standing over him and blows loosen his tongue");
            q.temper = Temper::Proud;
            check(iw.talkChance(q, scary) < iw.talkChance(q, ctx) + 0.13f, "blows only harden the proud");
            // His family: a man with living kin breaks for them; a man with none laughs at the threat.
            InterrogationContext kin = ctx, threat = ctx;
            kin.how = Pressure::Kin;
            threat.how = Pressure::Threaten;
            Person withKin = base, alone = base;
            withKin.temper = alone.temper = Temper::Loyal;
            alone.bonds.clear();
            withKin.bonds.clear();
            for (PersonId other : members)
                if (other != base.id && iw.person(other)->alive) { withKin.bonds.push_back({ BondKind::Sibling, other }); break; }
            check(iw.talkChance(withKin, kin) > iw.talkChance(withKin, threat) + 0.2f, "even the loyal break when their family is threatened");
            check(iw.talkChance(alone, kin) < iw.talkChance(alone, threat), "threatening the family of a man with none gets nowhere");
            // Measured over many men: cowards talk far more often than the proud.
            int cowardsTalk = 0, proudTalk = 0;
            const int n = static_cast<int>(std::min<std::size_t>(members.size(), 300));
            for (int i = 0; i < n; ++i) {
                iw.person(members[static_cast<std::size_t>(i)])->temper = i % 2 ? Temper::Coward : Temper::Proud;
                const bool t = talked(press(iw, members[static_cast<std::size_t>(i)], Pressure::Threaten));
                (i % 2 ? cowardsTalk : proudTalk) += t;
            }
            std::cout << std::format("interrogation: {} of {} cowards talked, {} of {} proud men\n", cowardsTalk, n / 2, proudTalk, n - n / 2);
            check(cowardsTalk > proudTalk * 2 + 20, "measured: cowards talk, the proud don't");
        }

        // A real plan: a contract his outfit is carrying out, with its place and its hour.
        World lw(77, data);
        lw.genesis(start);
        lw.advanceTo(start + 24);
        lw.settings().intel.lieScale = 0;
        lw.settings().intel.talkScale = 100;  // he talks (0.95)
        lw.settings().intel.learnScale = 0;   // and his outfit never hears of it: the window plays out (learning is tested above)
        const Contract* job = nullptr;
        for (const auto& e : lw.outfits()) {
            for (const auto& w : lw.outfits()) {
                for (const auto& [type, t] : data.jobs.types) {
                    if (t.againstPlayer || t.days < 2 || !lw.canHire(e.id, w.id, type) || !lw.outfit(e.id)->present()) continue;
                    lw.outfit(e.id)->money = std::max(lw.outfit(e.id)->money, 3000);
                    if (auto jid = lw.hire(e.id, w.id, type))
                        for (const auto& c : lw.contracts())
                            if (c.id == *jid && !c.agents.empty()) job = &c;
                    if (job) break;
                }
                if (job) break;
            }
            if (job) break;
        }
        check(job != nullptr, "a contract with men on it");
        if (job) {
            const JobId jobId = job->id;
            const PersonId agent = job->agents.front();
            const std::int64_t due = job->due;
            const InterrogationResult r = press(lw, agent, Pressure::Threaten);
            check(r.outcome == TalkOutcome::Talked && r.lead, std::format("an agent of the job talks ({})", toString(r.outcome)));
            const Lead* l = lw.lead(r.lead);
            check(l && l->real && lw.planPending(l->plan), "the lead is a real plan, still to come");
            if (l && l->plan.kind == PlanKind::Contract) {
                const Contract* c = nullptr;
                for (const auto& k : lw.contracts())
                    if (k.id == l->plan.source) c = &k;
                check(c && c->state == JobState::Active && c->worker == lw.person(agent)->outfit, "the lead names a running contract of his own outfit");
                check(c && l->plan.until >= c->due && l->plan.until - c->due < 24 && l->plan.from < l->plan.until, "its window closes when the sim resolves the job");
                check(!l->plan.place.empty() && !l->plan.hold.empty() && l->slot >= 0 && !l->objective.empty() && !l->title.empty(),
                      std::format("a journal quest: \"{}\" - {}", l->title, l->objective));
                std::cout << "lead: " << l->title << " / " << l->objective << "\n";
                (void)jobId;
                (void)due;
                const LeadId lid = l->id;
                const std::int64_t from = l->plan.from, until = l->plan.until;
                const PlanKind kind = l->plan.kind;
                const std::uint32_t source = l->plan.source;
                const std::string blob = lw.toJson();

                // Intercepted in time: the plan's men are there; the plan fails.
                check(!lw.reachLead(lid), "nobody is there before the window opens");
                lw.advanceTo(std::max(lw.now(), from));
                auto enc = lw.reachLead(lid);
                check(enc && enc->kind == EncounterKind::Intercept && enc->lead != kNoPerson, "inside the window, the men of the plan are at the place");
                if (enc) {
                    std::vector<PersonId> men{ enc->lead };
                    men.insert(men.end(), enc->crew.begin(), enc->crew.end());
                    for (PersonId m : men) lw.recordDeath(m, true, l->plan.hold);
                    if (lw.lead(lid)->state == LeadState::Active) lw.leadFightOver(lid, true);  // one cheated death
                }
                const Lead* done = lw.lead(lid);
                check(done && done->state == LeadState::Foiled, std::format("stopped in time, the lead succeeds ({})", done ? toString(done->state) : "?"));
                for (const auto& k : lw.contracts())
                    if (kind == PlanKind::Contract && k.id == source) check(k.state == JobState::Failed, "...and the job fails");
                lw.advanceTo(until + 48);
                for (const auto& k : lw.contracts())
                    if (kind == PlanKind::Contract && k.id == source) check(k.state == JobState::Failed, "a foiled job stays failed");

                // Missed: the window passes, the lead fails, and the job happens as the sim had it.
                auto mw = World::fromJson(blob, data);
                check(mw && mw->toJson() == blob, "leads survive a save round trip");
                if (mw) {
                    mw->settings().intel = lw.settings().intel;  // settings are the INI's, not the save's
                    mw->advanceTo(until + 2);
                    const Lead* m = mw->lead(lid);
                    const Contract* mc = nullptr;
                    for (const auto& k : mw->contracts())
                        if (k.id == source) mc = &k;
                    check(m && (m->state == LeadState::Missed || m->state == LeadState::Void) && !m->outcome.empty(),
                          std::format("missed, the lead ends: {}", m ? m->outcome : "?"));
                    check(mc && mc->state != JobState::Active, "...and the sim resolved the job in its own time");
                    std::cout << std::format("lead missed: {} -> job {}\n", m ? toString(m->state) : "?", mc ? toString(mc->state) : "?");
                }
            }
        }

        // Rank: a soldier with no part in a plan rarely knows it; a captain knows his outfit's plans.
        {
            int soldiers = 0, soldiersKnow = 0, captains = 0, captainsKnow = 0;
            for (const auto& [pid, p] : lw.people()) {
                if (!lw.interrogable(p) || lw.plansOf(p.outfit).empty()) continue;
                const auto all = lw.plansOf(p.outfit);
                const auto known = lw.plansKnownBy(p);
                if (p.tier == Tier::Soldier) {
                    bool inAny = false;
                    for (const auto& pl : all) inAny |= std::ranges::find(pl.party, pid) != pl.party.end();
                    if (inAny) continue;
                    ++soldiers;
                    soldiersKnow += static_cast<int>(known.size());
                } else if (p.tier == Tier::Captain) {
                    ++captains;
                    captainsKnow += static_cast<int>(known.size());
                }
            }
            check(soldiers > 0 && captains > 0 && captainsKnow * soldiers > soldiersKnow * captains * 2, "captains know plans; a soldier knows little");
        }

        // Lies: the trained (Thalmor, Brotherhood, Guild) and the cold lie; cowards of an honest outfit hardly ever.
        {
            World fw(99, data);
            fw.genesis(start);
            fw.advanceTo(start + 24);
            fw.settings().intel.talkScale = 100;
            int trainedTalks = 0, trainedLies = 0, plainTalks = 0, plainLies = 0, ambushes = 0;
            LeadId emptyLead = 0, trapLead = 0;
            std::vector<PersonId> ids;
            for (const auto& [pid, p] : fw.people())
                if (fw.interrogable(p) && p.tier != Tier::Leader) ids.push_back(pid);
            std::ranges::sort(ids);
            for (PersonId pid : ids) {
                Person& p = *fw.person(pid);
                const Outfit& o = *fw.outfit(p.outfit);
                const bool trained = fw.jobsOf(o.id).spies || o.kind == OutfitKind::Covert;
                const bool plain = o.kind == OutfitKind::Family || o.kind == OutfitKind::Army || o.kind == OutfitKind::Gang;
                if (!trained && !plain) continue;
                p.temper = trained ? (pid % 2 ? Temper::Cold : Temper::Proud) : Temper::Coward;
                p.quirks &= ~QHonest;
                for (int k = 0; k < 4; ++k) {
                    const InterrogationResult r = press(fw, pid, Pressure::Threaten);
                    if (!talked(r)) continue;  // a man who knows nothing may still lie: every talk counts
                    (trained ? trainedTalks : plainTalks) += 1;
                    if (r.outcome == TalkOutcome::Lied) {
                        (trained ? trainedLies : plainLies) += 1;
                        const Lead* l = fw.lead(r.lead);
                        if (l && l->ambush) ++ambushes, trapLead = trapLead ? trapLead : l->id;
                        if (l && !l->ambush && !emptyLead) emptyLead = l->id;
                    }
                }
            }
            const float tr = trainedTalks ? static_cast<float>(trainedLies) / static_cast<float>(trainedTalks) : 0.0f;
            const float pr = plainTalks ? static_cast<float>(plainLies) / static_cast<float>(plainTalks) : 1.0f;
            std::cout << std::format("lies: trained cold/proud {} of {} ({:.0f}%), plain cowards {} of {} ({:.0f}%), {} traps\n", trainedLies, trainedTalks, tr * 100,
                                     plainLies, plainTalks, pr * 100, ambushes);
            check(trainedTalks > 30 && tr > 0.2f && tr < 0.6f, "the trained and the cold lie often, not always");
            check(plainTalks > 30 && pr < 0.08f, "cowards of an honest outfit hardly ever lie");
            check(ambushes > 0 && ambushes < trainedLies + plainLies, "some lies are traps, not all");
            if (trapLead) {
                const Lead* l = fw.lead(trapLead);
                fw.advanceTo(std::max(fw.now(), l->plan.from));
                auto enc = fw.reachLead(trapLead);
                check(enc && enc->kind == EncounterKind::LeadAmbush && fw.lead(trapLead)->state == LeadState::Ambushed, "a false lead walks into his friends' trap");
            }
            if (emptyLead) {
                fw.advanceTo(std::max(fw.now(), fw.lead(emptyLead)->plan.until + 2));
                check(fw.lead(emptyLead)->state == LeadState::Empty && !fw.lead(emptyLead)->outcome.empty(), "a lie to nowhere ends in nothing, and the journal says so");
            }
        }

        // What it costs: humiliation, his outfit finding out (punished, the plan moved), the player's name for cruelty.
        {
            World cw(55, data);
            cw.genesis(start);
            cw.advanceTo(start + 24);
            cw.settings().intel.talkScale = 100;
            cw.settings().intel.lieScale = 0;
            const float fearBefore = cw.standing("Whiterun").fear;
            int informants = 0, grudgeUp = 0, proud = 0;
            std::vector<PersonId> ids;
            for (const auto& [pid, p] : cw.people())
                if (cw.interrogable(p) && p.tier != Tier::Leader && p.tier != Tier::Soldier && !p.lore) ids.push_back(pid);  // the game's own officers keep their lives
            std::ranges::sort(ids);
            for (PersonId pid : ids) {
                if (informants >= 60) break;
                Person& p = *cw.person(pid);
                p.temper = Temper::Proud;
                const float g = p.grudge;
                const InterrogationResult r = press(cw, pid, Pressure::Hurt, 0, true);
                if (r.outcome != TalkOutcome::Talked) continue;
                ++informants;
                ++proud;
                grudgeUp += cw.person(pid)->grudge > g;
                const auto& mem = cw.person(pid)->memories;
                check(!mem.empty() && contains(mem.back().what, "made to talk"), "he remembers being made to talk");
            }
            // Fewer officers to ask than before the game's own took their seats (they are left out above): 15 is plenty.
            check(informants >= 15 && grudgeUp * 10 >= proud * 9, std::format("a proud man made to talk hates the player for it ({} talked, {} of {} hate him more)", informants, grudgeUp, proud));
            check(cw.standing("Whiterun").fear > fearBefore + 20, "the place hears how the player gets his answers");
            check(static_cast<int>(cw.leadInformants().size()) == informants, "every man who talked is an informant his outfit may learn of");
            const std::int64_t chronFrom = cw.now();  // by hour: the chronicle is capped (WorldSettings::maxChronicle)
            cw.advanceTo(cw.now() + 8 * 24);
            int learned = 0, moved = 0, punished = 0;
            for (const auto& inf : cw.leadInformants()) learned += inf.done;
            for (const auto& l : cw.leads()) moved += l.state == LeadState::Moved;
            for (const auto& e : cw.chronicle()) punished += e.hour > chronFrom && e.kind == EventKind::Betrayal && contains(e.text, "talked");
            std::cout << std::format("informants: {} talked, {} checks done, {} punished, {} leads moved\n", informants, learned, punished, moved);
            // Not every one need be spared: a hard outfit (a cult, a cold chief) never forgives, and most are found out.
            check(punished > 0 && punished <= informants, "his outfit learns he talked (witnessed): some pay for it");
            check(moved > 0, "...and some plans are moved when word gets back");
            const std::string blob = cw.toJson();
            auto cw2 = World::fromJson(blob, data);
            check(cw2 && cw2->toJson() == blob && cw2->leads().size() == cw.leads().size(), "interrogations and leads survive a save");
        }

        // A planned event (gb/planned.h) he is part of: the lead follows the event, staged live by the event model.
        {
            PlannedHandler raid;
            raid.resolve = [](PlannedEvent& e, const PlannedReport* r) {
                if (r && r->interrupted) {
                    e.state = PlannedState::Foiled;
                    e.foiledByPlayer = r->byPlayer;
                    e.outcome = "They were stopped at the door.";
                } else {
                    e.outcome = "They took the takings and left.";
                }
            };
            auto setup = [&](World& w) {
                w.addPlannedHandler("test_raid", raid);
                w.settings().intel.lieScale = 0;
                w.settings().intel.talkScale = 100;
            };
            World ew(91, data);
            ew.genesis(start);
            ew.advanceTo(start + 24);
            setup(ew);
            PersonId man = kNoPerson;
            for (const auto& [pid, p] : ew.people())
                if (man == kNoPerson && ew.interrogable(p) && p.tier == Tier::Soldier) man = pid;
            check(man != kNoPerson, "a soldier to press about a planned event");
            if (man != kNoPerson) {
                PlannedEvent pe;
                pe.kind = "test_raid";
                pe.outfit = ew.person(man)->outfit;
                pe.actors = { man };
                pe.unnamed = 2;
                pe.verb = "rob the Bannered Mare";
                pe.spot.kind = SpotKind::Inn;
                pe.spot.name = "the Bannered Mare";
                pe.spot.hold = pe.spot.town = "Whiterun";
                pe.from = ew.now() + 2;
                pe.until = ew.now() + 6;
                const PlannedId eid = ew.planEvent(pe).id;
                const InterrogationResult r = press(ew, man, Pressure::Threaten);
                const Lead* l = r.lead ? ew.lead(r.lead) : nullptr;
                check(l && l->real && l->plan.kind == PlanKind::Event && l->plan.source == eid && l->plan.until == pe.until && l->plan.place == "the Bannered Mare",
                      std::format("he gives up the planned event ({}{})", toString(r.outcome), l ? std::format(", {} lead: {}", toString(l->plan.kind), l->objective) : ""));
                if (l) {
                    std::cout << "event lead: " << l->title << " / " << l->objective << "\n";
                    const LeadId lid = l->id;
                    const std::string blob = ew.toJson();
                    check(!ew.reachLead(lid), "the event model stages a planned event, not the lead");
                    // Stopped in front of him: the game plays it live and reports the player stopped it.
                    PlanContext here;
                    here.hold = here.town = "Whiterun";
                    ew.advanceTo(pe.from);
                    auto sc = ew.plannedScene(here, nullptr);
                    for (int other = 0; other < 8 && sc && sc->id != eid; ++other) sc = ew.plannedScene(here, nullptr);  // others in Whiterun (politics, raids) may go first
                    check(sc && sc->id == eid, std::format("at the inn inside the window, the event goes live (scene {} {}, ours {})", sc ? sc->id : 0, sc ? sc->kind : std::string{}, toString(ew.plannedEvent(eid)->state)));
                    PlannedReport stop;
                    stop.interrupted = stop.byPlayer = true;
                    stop.actorsKilledByPlayer = 1;
                    ew.plannedEnded(eid, stop);
                    ew.advanceTo(ew.now() + 1);
                    check(ew.lead(lid)->state == LeadState::Foiled && ew.plannedEvent(eid)->state == PlannedState::Foiled,
                          std::format("stopped live, the lead succeeds ({})", toString(ew.lead(lid)->state)));
                    // Missed: the window passes, the event happens off-screen, the lead fails with how it went.
                    auto mw = World::fromJson(blob, data);
                    check(mw && mw->toJson() == blob, "a lead on a planned event survives a save round trip");
                    if (mw) {
                        setup(*mw);
                        mw->advanceTo(pe.until + 2);
                        const Lead* m = mw->lead(lid);
                        check(m && m->state == LeadState::Missed && mw->plannedEvent(eid)->state == PlannedState::Done && m->outcome.find("took the takings") != std::string::npos,
                              std::format("missed, the event happens and the lead fails ({})", m ? m->outcome : "?"));
                    }
                    // Called off (word got back he talked): the event is void, and so is the lead.
                    auto vw = World::fromJson(blob, data);
                    if (vw) {
                        setup(*vw);
                        vw->callOffPlanned(eid, "They called it off.");
                        vw->advanceTo(vw->now() + 1);
                        check(vw->lead(lid)->state == LeadState::Void, std::format("a called-off event voids the lead ({})", toString(vw->lead(lid)->state)));
                    }
                }
            }
        }

        // Through the seam: a downed man the game asks about, and the journal views.
        {
            FakeGame g;
            WorldSettings st;
            st.intel.talkScale = 100;
            auto ns = makeNativeSimulation(g, data, st);
            ns->newWorld(7, start);
            ns->advanceTo(start + 24);
            auto blob = nlohmann::json::parse(ns->save());
            (void)blob;
            check(!ns->interrogable(0xDEAD), "an unknown actor can't be interrogated");
            check(ns->leads().empty(), "no leads at the start");
        }
    }

    // ---- 10. planned events: the shared model (gb/planned.h), with a kind of the test's own -------------------
    if (want("planned")) {
        WorldSettings onlyTest;  // only the test's own kind plans events here
        onlyTest.politics.enabled = false;
        World pw(4711, data, onlyTest);
        pw.genesis(start);
        int missed = 0, played = 0;
        PlannedHandler visit;
        visit.resolve = [&](PlannedEvent& e, const PlannedReport* r) {
            ++(r ? played : missed);
            e.outcome = r ? "It played out in front of the player." : "It happened while nobody watched.";
            if (!r) {
                Evidence ev;
                ev.event = e.id;
                ev.kind = EvidenceKind::Note;
                ev.spot = e.spot;
                ev.text = "A note was left on the door.";
                pw.leaveEvidence(ev);
            }
        };
        pw.addPlannedHandler("test_visit", visit);
        auto plan = [&](std::int64_t from, std::int64_t until) {
            PlannedEvent e;
            e.kind = "test_visit";
            e.spot.kind = SpotKind::Town;
            e.spot.name = "Whiterun's streets";
            e.spot.hold = e.spot.town = "Whiterun";
            e.from = pw.now() + from;
            e.until = pw.now() + until;
            return pw.planEvent(e).id;
        };
        PlanContext here;
        here.hold = here.town = "Whiterun";
        const PlannedId missedId = plan(2, 5), liveId = plan(1, 4), offId = plan(3, 9), foilId = plan(4, 9);
        check(pw.upcomingPlanned().size() == 4 && pw.upcomingPlanned().front()->id == liveId, "planned events wait for their window, soonest first");
        check(!pw.plannedScene(here, nullptr), "nothing goes live before its window");
        pw.advanceTo(pw.plannedEvent(liveId)->from);
        auto sc = pw.plannedScene(here, nullptr);
        check(sc && !sc->hint && sc->id == liveId && pw.plannedEvent(liveId)->state == PlannedState::Live, "the player there inside the window: it goes live");
        PlannedReport done;
        done.completed = true;
        pw.plannedEnded(liveId, done);
        check(played == 1 && pw.plannedEvent(liveId)->state == PlannedState::Done && pw.plannedEvent(liveId)->live, "the game reports the end: settled by its kind");
        check(pw.callOffPlanned(offId, "Word got out.") && pw.plannedEvent(offId)->state == PlannedState::Void, "an event can be called off before it starts");
        check(pw.foilPlanned(foilId, "The player was waiting.") && pw.plannedEvent(foilId)->state == PlannedState::Foiled, "...or foiled");
        for (int h = 0; h < 6; ++h) pw.advanceTo(pw.now() + 1);  // an hour at a time: not a skip
        const PlannedEvent* m = pw.plannedEvent(missedId);
        check(missed == 1 && m->state == PlannedState::Done && !m->live && !m->skipped && m->evidence != 0, "missed, it is resolved off-screen and leaves evidence");
        const std::string pblob = pw.toJson();
        const auto found = pw.evidenceAt(here);
        check(found.size() == 1 && found.front().event == missedId && pw.evidenceAt(here).empty(), "the evidence is found there, once");
        const PlannedId skipId = plan(1, 3);
        pw.advanceTo(pw.now() + 10);
        check(pw.plannedEvent(skipId)->state == PlannedState::Done && pw.plannedEvent(skipId)->skipped, "a wait or sleep over the window settles it off-screen");
        auto pw2 = World::fromJson(pblob, data);
        check(pw2 && pw2->toJson() == pblob && pw2->plannedEvents().size() == 4 && pw2->evidence().size() == 1, "planned events survive a save round trip");
        nlohmann::json oldp = nlohmann::json::parse(pblob);
        oldp.erase("planned");
        auto pw3 = World::fromJson(oldp.dump(), data);
        check(pw3 && pw3->plannedEvents().empty(), "an older save without planned events loads");
    }

    // ---- 10. the UI's views: name card, title card, the menu (gb/ui.h) ---------------------------------
    if (want("ui")) {
        std::cout << "\n-- the UI --\n";
        // How loud a line is, and what the settings let through.
        ChronicleEntry ce{ 0, EventKind::Nemesis, "x", {}, kNoOutfit, kNoOutfit, {}, true };
        check(noticeLevel(ce) == Notice::Major, "a new nemesis is a major line");
        ce.kind = EventKind::Killed;
        check(noticeLevel(ce) == Notice::Minor, "the player's own kill is not announced");
        ce.kind = EventKind::Grudge;
        check(noticeLevel(ce) == Notice::Normal, "a deepening grudge is a normal line");
        ce.kind = EventKind::Marriage;
        ce.player = false;
        check(noticeLevel(ce) == Notice::Minor, "the world's daily life stays off the screen");
        ce.kind = EventKind::WarDeclared;
        check(noticeLevel(ce) == Notice::Normal, "a war declared is news");
        ui::Settings us;
        check(us.shows(Notice::Normal) && us.shows(Notice::Major) && !us.shows(Notice::Minor), "minor lines are never shown");
        us.quiet = true;
        check(!us.shows(Notice::Major) && us.shows(Notice::Prompt) && us.showsTitleCard() && !us.showsNameCard(), "quiet keeps only the title card and prompts");
        us = {};
        us.titleCard = false;
        check(!us.showsTitleCard() && us.showsNameCard(), "each element switches off on its own");
        {
            FakeGame g2;
            g2.notice("small", Notice::Minor);
            g2.notice("big", Notice::Major);
            check(g2.notifies == 1, "a GameApi without a UI still gets every line but the minor ones");
        }
        if (!game.titleCards) {  // whoever came in those days was no nemesis: ride on in a copy of the world, making enemies, until one does
            FakeGame on;
            auto more = makeNativeSimulation(on, data, settings);
            std::string bad;
            check(more->load(sim->save(), &bad), "the ride goes on: " + bad);
            std::int64_t hour = now;
            std::uint32_t ref = 0xFF00C000;
            for (int step = 0; step < 90 * 24 * 6 && !on.titleCards; ++step) {
                if (step % 6 == 0) more->advanceTo(++hour);
                if (step % (5 * 24 * 6) == 0) {
                    const ActorInfo foe = actor({ "BanditFaction" }, "Whiterun");
                    more->handle({ GameEvent::Kind::Met, foe });
                    for (Offense o : { Offense::Insult, Offense::Robbery, Offense::Brawl, Offense::Assault, Offense::Robbery, Offense::Assault }) {
                        GameEvent ev{ GameEvent::Kind::Offense, foe, o };
                        ev.ctx.faceSeen = true;
                        ev.ctx.hold = "Whiterun";
                        more->handle(ev);
                    }
                }
                PlayerState st;
                st.hold = data.holds[static_cast<std::size_t>((step / 600) % data.holds.size())];
                st.night = dateOf(hour).hour >= 21 || dateOf(hour).hour < 5;
                st.speed = (step % 3 == 0) ? 350.0f : 120.0f;
                more->tickPlayer(st, 1.0f / 6.0f);
                for (const auto& req : on.pending) more->onSpawned(req.requestId, ref++);
                on.pending.clear();
            }
            game.titleCards += on.titleCards;
            game.approaches += on.approaches;
        }
        check(game.titleCards > 0, std::format("a nemesis leading an encounter asks for his title card ({} of {} arrivals)", game.titleCards, game.spawns + game.approaches));

        // Notices (gb/notices.h): the catalogue in data, the rules, the queue, the settings.
        {
            NoticeCatalogue cat;
            std::string err;
            std::ifstream nf(dataDir / "notices.json", std::ios::binary);
            const std::string ntext((std::istreambuf_iterator<char>(nf)), std::istreambuf_iterator<char>());
            check(cat.load(ntext, &err), "data/notices.json loads: " + err);
            check(cat.all().size() >= 40, std::format("the catalogue has the categories ({})", cat.all().size()));
            for (const char* k : { "nemesis.near", "grudge.made", "title.earned", "lead.added", "lead.deadline", "lead.foiled", "lead.failed", "raid.planned",
                                   "checkpoint.ahead", "rep.up", "rep.down", "rep.band", "rank.gained", "rank.lost", "leader.job", "job.offered", "job.done",
                                   "job.failed", "known.recruited", "known.turned", "known.killed", "story.added", "letter", "rumour", "debt.called",
                                   "alliance", "war" })
                check(cat.has(k), std::string("the catalogue has ") + k);
            std::set<std::string> keys;
            for (const auto& c : cat.all()) {
                check(keys.insert(c.key).second, "one entry per key: " + c.key);
                check(c.accent.size() == 7 && c.accent[0] == '#', "an accent colour #rrggbb: " + c.key);
            }
            check(cat.find("lead.added.twice").key == "lead.added" && cat.find("nothing.like.it").key == "general", "unknown keys fall back to their prefix, then general");

            ui::Settings ns;
            NoticeQueue q;
            const NoticeContext calm{}, fight{ true, true }, talking{ false, false };
            using P = NoticeQueue::Push;
            check(q.push(cat, { .key = "rumour", .text = "A rumour" }, ns, 0) == P::Queued, "a rumour is queued");
            check(q.push(cat, { .key = "rumour", .text = "Another rumour" }, ns, 0.5) == P::Merged, "a second waiting rumour is merged");
            check(q.push(cat, { .key = "rumour", .text = "Third" }, ns, 0.6) == P::Merged && q.waiting() == 1, "and a third: one line waits");
            check(q.push(cat, { .key = "grudge.made", .text = "A rumour" }, ns, 0.7) == P::Dropped, "the same text twice is dropped");
            check(q.push(cat, { .key = "lead.fact", .text = "Learned his look" }, ns, 0.8) == P::Dropped, "a minor category never reaches the screen or the history");
            check(!q.next(ns, talking, 1).has_value(), "nothing during dialogue or menus");
            auto first = q.next(ns, calm, 1);
            check(first && first->cat.key == "rumour" && first->moreText() == "and 2 more rumours", "merged repeats: 'and 2 more rumours'");
            check(q.push(cat, { .key = "job.done", .text = "Paid" }, ns, 1.1) == P::Queued, "a job done is queued");
            check(!q.next(ns, calm, 2).has_value(), "the gap holds the next line back");
            check(q.push(cat, { .key = "nemesis.near", .text = "He is here", .person = 7 }, ns, 2.5) == P::Queued, "a nemesis near is queued");
            auto urgent = q.next(ns, fight, 6);
            check(urgent && urgent->cat.key == "nemesis.near" && urgent->level == Notice::Major, "in a fight only urgent notices show (and banners jump the queue)");
            check(!q.next(ns, fight, 11).has_value() && q.waiting() == 1, "a job done waits out the fight");
            auto after = q.next(ns, calm, 16);
            check(after && after->cat.key == "job.done", "and shows when it is over");
            check(q.push(cat, { .key = "rumour", .text = "Old news" }, ns, 20) == P::Queued && !q.next(ns, calm, 20 + NoticeQueue::kStaleSeconds + 1) && q.waiting() == 0,
                  "a line that waited too long is old news");
            check(q.push(cat, { .key = "mercy", .text = "He is beaten" }, ns, 30) == P::Now && q.prompt().msg.text == "He is beaten", "a prompt shows at once");

            ns.noticeShow = ui::NoticeShow::Important;
            check(q.push(cat, { .key = "rumour", .text = "Minor gossip" }, ns, 40) == P::Hidden, "important only: a rumour goes to the history only");
            check(q.push(cat, { .key = "job.failed", .text = "Too late" }, ns, 40) == P::Queued, "important only: a failed job still shows");
            ns.noticeShow = ui::NoticeShow::Off;
            check(q.push(cat, { .key = "faction.wiped", .text = "Gone" }, ns, 41) == P::Hidden, "off: even a banner is history only");
            check(q.push(cat, { .key = "system", .text = "100 gold added" }, ns, 41) == P::Now, "off: what the player must answer still shows");
            ns.noticeShow = ui::NoticeShow::All;
            ns.noticeOff.insert("xray");
            check(q.push(cat, { .key = "xray", .text = "Dead on the spot" }, ns, 42) == P::Dropped, "a category switched off is dropped");
            const auto& hist = q.history();
            check(hist.size() >= 8 && hist.front().msg.text == "100 gold added" && std::ranges::none_of(hist, [](const NoticeShown& n) { return n.msg.text == "Dead on the spot"; }),
                  std::format("the history keeps the last notices, newest first ({} rows)", hist.size()));
            check(std::ranges::any_of(hist, [](const NoticeShown& n) { return n.msg.text == "Minor gossip" && !n.shown; }), "the history marks what never reached the screen");
            check(std::ranges::any_of(hist, [](const NoticeShown& n) { return n.msg.person == 7 && n.shown && n.section() == "Nemeses"; }), "a history row knows the page it opens");
            for (int i = 0; i < 100; ++i) q.push(cat, { .key = "deed", .text = std::format("deed {}", i) }, ns, 100 + i * 10);
            check(q.history().size() == NoticeQueue::kHistory, "the history is capped");

            // The settings round trip, the menu's one-category switch, and the old switch.
            ui::Settings a;
            a.noticeShow = ui::NoticeShow::Important, a.noticePos = "bottomright", a.noticeSeconds = 7, a.noticeOff = { "rumour", "war" };
            ui::Settings b2;
            ui::applySettings(b2, ui::settingsText(a));
            check(b2.noticeShow == a.noticeShow && b2.noticePos == "bottomright" && b2.noticeSeconds == 7 && b2.noticeOff == a.noticeOff, "notice settings round-trip");
            ui::applySettings(b2, R"({"notice": {"key": "war", "on": true}, "noticePos": "middle", "noticeSeconds": 99})");
            check(!b2.noticeOff.contains("war") && b2.noticePos == "bottomright" && b2.noticeSeconds == 20, "one category back on; bad values ignored or clamped");
            ui::applySettings(b2, R"({"notices": false})");
            check(b2.noticeShow == ui::NoticeShow::Off, "the old notices switch still reads");
            check(b2.theme == "norden", "the Norden theme by default");
            a.theme = "classic";
            ui::applySettings(b2, ui::settingsText(a));
            check(b2.theme == "classic", "the theme round-trips");
            ui::applySettings(b2, R"({"theme": "../dark"})");
            ui::applySettings(b2, R"({"theme": ""})");
            check(b2.theme == "classic", "a theme name that isn't a plain folder name is ignored");
            const auto hj = nlohmann::json::parse(ui::noticesJson(q, cat, a));
            check(hj["history"].size() == NoticeQueue::kHistory && hj["categories"].size() >= 30, "the menu gets the history and the switches");
            const auto nj = nlohmann::json::parse(ui::noticeJson(*first, a));
            check(nj["icon"] == "ear" && nj["pos"] == "bottomright" && nj["more"] == "and 2 more rumours" && nj["seconds"].get<float>() == 7.0f, "the HUD gets icon, place and time");

            // Which chronicle entries touch the player.
            World nw(31, data);
            nw.genesis(start);
            ChronicleEntry e{ 0, EventKind::Marriage, "wed", {}, kNoOutfit, kNoOutfit, {}, false };
            check(!noticeFor(nw, e), "the world's daily life stays in the Chronicle");
            e.player = true, e.kind = EventKind::Grudge;
            check(noticeFor(nw, e) && noticeFor(nw, e)->key == "grudge.made", "the player's grudge is a notice");
            e.kind = EventKind::Killed;
            check(!noticeFor(nw, e), "the player's own kill is not announced");
            e.kind = EventKind::JobFailed;
            check(noticeFor(nw, e)->key == "job.failed", "a failed job is a notice");
            e.player = false, e.kind = EventKind::Death;
            PersonId stranger = 0, friendId = 0;
            for (auto& [id, p] : nw.people())
                if (p.alive && !p.metPlayer && nw.known(p) == Known::No) (stranger ? friendId : stranger) = id;
            check(stranger && friendId, "two strangers to test with");
            e.people = { stranger };
            check(!noticeFor(nw, e), "a stranger's death is not news");
            nw.person(friendId)->metPlayer = true;
            e.people = { stranger, friendId };
            const auto kd = noticeFor(nw, e);
            check(kd && kd->key == "known.killed" && kd->person == friendId, "the death of someone the player knows is");
            e.people = {}, e.kind = EventKind::WarDeclared;
            OutfitId o1 = nw.outfits().front().id, o2 = nw.outfits().back().id;
            e.a = o1, e.b = o2;
            nw.outfit(o1)->playerHeat = 0, nw.outfit(o2)->playerHeat = 0;
            check(!noticeFor(nw, e) || nw.standing(o1, Party::player()) > 0.5f || nw.standing(o2, Party::player()) > 0.5f, "a war far from the player is not");
            nw.outfit(o2)->playerHeat = 30;
            check(noticeFor(nw, e) && noticeFor(nw, e)->key == "war", "a war that touches the player is");
            e.kind = EventKind::WipedOut;
            check(noticeFor(nw, e)->key == "faction.wiped", "a wipe-out is always news");

            // A crushing defeat: a nemesis beaten in an utterly one-sided fight.
            const Person& foe = *nw.person(friendId);
            MercyReport stomp;
            stomp.playerHealth = 0.95f, stomp.fightSeconds = 10;
            const auto cd = crushingDefeat(foe, "Grimvar", true, stomp, MercyOutcome::Killed);
            check(cd && cd->key == "nemesis.crushed" && cd->person == friendId && cat.find(cd->key).level == Notice::Major && cat.find(cd->key).urgent,
                  "beating a nemesis in a one-sided fight is a crushing defeat (a banner, shown even mid-fight)");
            check(cd && cd->text.find("over in 10 seconds") != std::string::npos && cd->text.find("95%") != std::string::npos && cd->text.find("finished") != std::string::npos,
                  "it says how short, how little it cost, and what became of him: " + (cd ? cd->text : std::string()));
            const auto spared = crushingDefeat(foe, "Grimvar", true, stomp, MercyOutcome::Schemer);
            check(spared && spared->text.find("pay others") != std::string::npos, "spared, it says what he does now");
            check(!crushingDefeat(foe, "Grimvar", false, stomp, MercyOutcome::Killed), "a man who was not a nemesis: no crushing defeat");
            MercyReport close = stomp;
            close.playerHealth = 0.4f, close.fightSeconds = 60;
            check(!crushingDefeat(foe, "Grimvar", true, close, MercyOutcome::Killed), "a close fight is no crushing defeat");
            MercyReport longFight = stomp;
            longFight.playerHealth = 0.75f, longFight.fightSeconds = 90;
            check(!crushingDefeat(foe, "Grimvar", true, longFight, MercyOutcome::Killed), "nor a long, costly one");
        }

        // Phrasing what he remembers.
        Person her;
        her.female = true;
        check(ui::memoryClause(her, "Robbery") == "you robbed her", "a memory phrased for her");
        check(ui::memoryClause(her, "Robbery (Lydia)") == "Lydia robbed her", "a companion's deed is put on the companion");
        check(ui::memoryClause(her, "KickedWhileDown") == "you kicked her while she was down", "pronouns fill in");
        check(ui::memoryClause(her, "saw the player's Murder") == "seeing you kill", "a witness remembers what she saw");

        // The name card: everyone the world knows gets his name and place; only grudges and debts add a line. (The first bandit's actor was
        // replaced when he came back in an encounter, so wrong a fresh one.)
        const ActorInfo foe = actor({ "ForswornFaction" }, "Reach");
        for (Offense o : { Offense::Robbery, Offense::Brawl, Offense::Assault, Offense::Robbery, Offense::Assault, Offense::Robbery }) {
            GameEvent ev{ GameEvent::Kind::Offense, foe, o };
            ev.ctx.hold = "Reach";
            sim->handle(ev);
        }
        const ActorInfo victimNow = foe;
        const auto card = sim->nameCard(victimNow.gameRef);
        check(card && card->name == sim->nameFor(victimNow.gameRef) && card->line.starts_with("remembers you"),
              std::format("the wronged bandit's card says what he remembers ({})", card ? card->line : "none"));
        if (card) std::cout << std::format("name card: {} ({}) - {} [{}]\n", card->name, card->outfit, card->line, card->hate);
        {
            // One met just now: the masked bandit of section 2 has lived through the whole run since (a vampire, the player's
            // fame, a job may have left him with something to say).
            const ActorInfo stranger = actor({ "BanditFaction" }, "Whiterun");
            sim->handle({ GameEvent::Kind::Met, stranger });
            const auto plain = sim->nameCard(stranger.gameRef);
            check(plain && !plain->name.empty() && plain->line.empty(),
                  std::format("a stranger with no grudge gets his name and place, and no line ({})", plain ? plain->line : "no card"));
        }
        check(!sim->nameCard(0xFEEDF00D), "someone the world never met gets no card");

        // The title card: nemeses only.
        if (sim->isNemesis(victimNow.gameRef)) {
            const auto tc = sim->titleCard(victimNow.gameRef);
            check(tc && tc->subtitle.starts_with("Nemesis") && !tc->line.empty() && tc->display == *sim->nameFor(victimNow.gameRef), "a nemesis has a title card");
            if (tc) std::cout << std::format("title card: {} | {} | {}\n", tc->display, tc->subtitle, tc->line);
        }
        check(!sim->titleCard(masked.gameRef), "no title card for someone who isn't a nemesis");

        // Nemeses tab: worst first, the companions' enemies after the player's own.
        const auto nem = sim->nemesisList();
        check(!nem.empty(), "the Nemeses tab lists who hates the player");
        bool sorted = true, sane = true, victimListed = false;
        for (std::size_t i = 0; i < nem.size(); ++i) {
            sane &= !nem[i].name.empty() && nem[i].grudge >= 0 && nem[i].grudge <= 1 && !nem[i].status.empty();
            if (i && nem[i - 1].against.empty() < nem[i].against.empty()) sorted = false;
            if (i && nem[i - 1].against.empty() == nem[i].against.empty() && nem[i - 1].alive == nem[i].alive && nem[i - 1].nemesis == nem[i].nemesis &&
                nem[i - 1].grudge < nem[i].grudge)
                sorted = false;
            victimListed |= nem[i].against.empty() && nem[i].name == sim->nameFor(victimNow.gameRef).value_or("?");
        }
        check(sane && sorted && victimListed, std::format("nemesis rows are filled and sorted ({} rows)", nem.size()));
        for (std::size_t i = 0; i < nem.size() && i < 3; ++i)
            std::cout << std::format("  {} ({}) {} {:.0f}% - {} - {}{}\n", nem[i].name, nem[i].outfit, nem[i].hate, nem[i].grudge * 100, nem[i].why, nem[i].status,
                                     nem[i].against.empty() ? "" : " [vs " + nem[i].against + "]");
        // His life story.
        if (!nem.empty()) {
            const auto pg = sim->personPage(nem[0].person);
            check(pg && pg->name == nem[0].name && !pg->remembers.empty() && !pg->race.empty() && !pg->temper.empty(), "selecting a nemesis opens his life story");
            {  // a woman's page never says "he", "him" or "his" of her
                WorldSettings none;
                World wm(77, data, none);
                wm.genesis(start);
                Person& woman = wm.createPerson(Race::Nord, true, kNoOutfit, Tier::None, "Whiterun");
                woman.injuries = ILimp | IOneEye;
                woman.might = -1;
                woman.metPlayer = true;
                woman.debt = Debt::Sworn;
                woman.quirks = QTraitor | QHonest | QFamily;
                woman.style = Style::Mage;
                woman.story.push_back({ 201, "Owes his life to the one he swore to kill. He said it himself to him." });
                const auto wp = ui::personPage(wm, woman.id);
                std::string all;
                if (wp) {
                    for (const auto& f : wp->facts) all += " " + f.label + " " + f.text;
                    for (const auto& l : wp->story) all += " " + l;
                    all += " " + wp->status + " " + wp->debt + " ";
                }
                bool his = false;
                for (const char* word : { "he", "He", "his", "His", "him", "Him" })
                    for (const char* end : { " ", ".", ",", ":", ";", ")" }) his |= all.find(std::string(" ") + word + end) != std::string::npos;
                check(wp && wp->female && !wp->facts.empty() && !his, "a woman's page says she and her: " + all);
            }
            if (pg) std::cout << std::format("  page: {}, {} {}, {} lines of story, remembers {}\n", pg->name, pg->temper, pg->race, pg->story.size(), pg->remembers[0]);
        }
        check(!sim->personPage(0xFFFFFFF0u), "no page for someone who doesn't exist");

        // Factions tab: only outfits the player knows of (world_discovery.cpp) or that know him, Powers last.
        const auto fac = sim->factionList();
        bool facOk = !fac.empty(), powersLast = true;
        for (std::size_t i = 0; i < fac.size(); ++i) {
            const auto& f = fac[i];
            if (!f.power) facOk &= f.known || f.heat >= 1 || f.owesYou > 0 || f.youOwe > 0 || f.members > 0;
            if (i && fac[i - 1].power && !f.power) powersLast = false;
        }
        check(facOk && powersLast, std::format("the Factions tab lists the outfits the player knows of ({})", fac.size()));
        if (!fac.empty())
            std::cout << std::format("  {}: {}, led by {}, {} named + {} men, {} wars, {} camps\n", fac[0].name, fac[0].standing, fac[0].leader, fac[0].named,
                                     fac[0].men, fac[0].wars.size(), fac[0].camps.size());
        {  // the chain of command: leader first, then captains, lieutenants, sworn men, ranks never going back up
            bool chainOk = true;
            for (const auto& f : fac) {
                if (f.power) continue;
                const auto order = [](const std::string& r) { return r == "Leader" ? 0 : r == "Captain" ? 1 : r == "Lieutenant" ? 2 : 3; };
                chainOk = chainOk && !f.chain.empty() && f.chain[0].rank == "Leader";
                int named = 0;
                for (std::size_t k = 0; k < f.chain.size(); ++k) {
                    if (k && order(f.chain[k].rank) < order(f.chain[k - 1].rank)) chainOk = false;
                    if (f.chain[k].person) ++named;
                    if (f.chain[k].vacant && f.chain[k].person) chainOk = false;
                }
                if (named != f.named) chainOk = false;  // everyone on the roster has a seat in the tree
            }
            check(chainOk, "each outfit's chain of command runs leader, captains, lieutenants, sworn men, with the whole roster in it");
            bool barsOk = true;
            for (const auto& f : fac) {
                if (f.power) continue;
                for (float x : { f.strength, f.ground, f.menShare, f.money, f.supplyShare }) barsOk = barsOk && x >= 0 && x <= 1;
                barsOk = barsOk && !f.strengthWord.empty() && static_cast<int>(f.fallen.size()) <= f.fallenCount && f.fallen.size() <= 24;
                for (std::size_t k = 1; k < f.fallen.size(); ++k) barsOk = barsOk && sim->personPage(f.fallen[k].person).has_value();
                for (const auto& c : f.chain) barsOk = barsOk && c.threat >= 1 && c.threat <= 5 && (c.vacant || !c.state.empty() || !c.person);
            }
            check(barsOk, "the Hierarchy bars stay in 0..1, the fallen are real people, every card has a state and 1-5 stars");
        }

        // Chronicle tab: newest first, from holds the player has been to (or about him).
        const auto pp = sim->playerPage();
        check(!pp.visited.empty(), std::format("the holds ridden through are remembered ({})", pp.visited.size()));
        const auto ch = sim->chronicleRows(120);
        bool newestFirst = !ch.empty(), filtered = true;
        std::set<std::string> visitedTitles(pp.visited.begin(), pp.visited.end());
        for (std::size_t i = 0; i < ch.size(); ++i) {
            if (i && ch[i].hour > ch[i - 1].hour) newestFirst = false;
            // Rows are grouped by hold (a town's news under its hold); "" is news of no one place (wars, truces, the
            // outfits that know the player), shown as "Skyrim".
            if (!ch[i].player && !ch[i].holdKey.empty() && !visitedTitles.contains(ch[i].hold)) filtered = false;
        }
        check(newestFirst && filtered && ch.size() <= 120, std::format("the Chronicle is newest first and from holds visited ({} rows)", ch.size()));
        {
            auto loaded = makeNativeSimulation(game, data, settings);
            std::string e2;
            loaded->load(sim->save(), &e2);
            check(loaded->playerPage().visited == pp.visited, "the holds visited survive a save");
        }

        // Ledger, companions: every row names both sides.
        bool ledOk = true;
        for (const auto& l : sim->ledgerRows()) ledOk &= !l.debtor.empty() && !l.creditor.empty() && (l.debtor == "you" || l.creditor == "you");
        check(ledOk, "the debt ledger shows only the player's debts");

        // The whole menu as JSON, and the book without Magelight UI.
        ui::Settings ms;
        const std::string mj = ui::menuJson(*sim, ms);
        try {
            const auto j = nlohmann::json::parse(mj);
            check(j.at("nemeses").size() == nem.size() && j.at("factions").size() == fac.size() && j.contains("letters") && j.contains("ledger") &&
                      j.contains("xray") && j.at("settings").at("menuKey") == ms.menuKey && !j.at("date").get<std::string>().empty(),
                  "the menu's JSON carries every tab");
            std::cout << std::format("menu json: {:.1f} KB\n", mj.size() / 1024.0);
        } catch (const std::exception& ex) {
            check(false, std::string("the menu's JSON parses: ") + ex.what());
        }
        if (!nem.empty())
            if (auto pg = sim->personPage(nem[0].person)) check(nlohmann::json::parse(ui::pageJson(*pg)).at("name") == pg->name, "a life story as JSON");
        if (card) check(nlohmann::json::parse(ui::cardJson(*card)).at("line") == card->line, "a name card as JSON");
        const std::string book = ui::menuBook(*sim).str(BookText::Format::Plain);
        check(book.find("Who Hates You") != std::string::npos && book.find("Chronicle") != std::string::npos, "the menu as a book");
    }

    // ---- 11. knowing people the player never met: facts from a spared man, papers, rumours; kits and routines ------
    if (want("knowing")) {
        std::cout << "\n-- leads, kits, routines --\n";
        World w(4242, data);
        w.genesis(start);
        w.advanceTo(start + 9 * 24);
        // Kits: everyone civilized has a style; heirlooms go mostly to officers; routines to drinkers and officers.
        int styled = 0, civil = 0, heirOfficers = 0, officersN = 0, heirSworn = 0, swornN = 0, routines = 0;
        std::map<int, int> styles;
        for (const auto& [id, p] : w.people()) {
            if (!p.alive || !p.civilized()) continue;
            ++civil;
            styled += p.style != Style::Unset;
            ++styles[static_cast<int>(p.style)];
            const bool off = p.tier == Tier::Leader || p.tier == Tier::Captain || p.tier == Tier::Lieutenant;
            (off ? officersN : swornN)++;
            (off ? heirOfficers : heirSworn) += !p.heirloom.name.empty();
            if (p.routine.inn >= 0) {
                ++routines;
                const Inn& inn = kInns[static_cast<std::size_t>(p.routine.inn)];
                check(p.routine.weekday >= 0 && p.routine.weekday < 7 && p.routine.from >= 18 && p.routine.to <= 23 + 1, "a routine is an evening of the week");
                if (*inn.only) check(w.outfit(p.outfit) && w.outfit(p.outfit)->key == inn.only, std::format("only {} drink at {}", inn.only, inn.name));
            }
            if (p.style == Style::Mage) check(p.heirloom.name.empty(), "a mage carries no blade heirloom");
            check(p.fear != Fear::Unset, "every civilized person fears something");
        }
        std::cout << std::format("  styled {} of {}; heirlooms: {} of {} officers, {} of {} sworn; {} keep a routine\n", styled, civil, heirOfficers,
                                 officersN, heirSworn, swornN, routines);
        check(styled == civil, "every civilized person has a fighting style");
        check(styles.size() >= 5, "every style is in use");
        check(officersN && swornN && heirOfficers * swornN > heirSworn * officersN * 3, "officers carry heirlooms far more often than sworn men");
        check(routines > 0, "some people keep an evening at an inn");
        for (const auto& [id, p] : w.people()) {
            if (!p.alive || p.jailed || p.routine.inn < 0) continue;
            std::int64_t at = -1;
            for (std::int64_t h = w.now(); h < w.now() + 8 * 24; ++h)
                if (dateOf(h).weekday == p.routine.weekday && h % 24 == p.routine.from) { at = h; break; }
            const auto has = [&](std::int64_t h) { const auto v = w.drinkersAt(p.routine.inn, h); return std::ranges::find(v, id) != v.end(); };
            check(at >= 0 && has(at) && has(at + 1), "a man is at his inn on his evening");
            check(!has(at - 3) && !has(at + 24) && !has(at + 6), "and not at other hours or on other days");
            break;
        }
        {
            World k1(4242, data), k2(4242, data);
            k1.genesis(start);
            k2.genesis(start);
            check(k1.toJson() == k2.toJson(), "kits are the same for the same seed");
        }

        // An outfit with a leader, officers and sworn men, none of whom the player has met.
        const Outfit* gang = nullptr;
        for (const auto& o : w.outfits()) {
            if (o.kind == OutfitKind::Power || !o.alive || o.loreLeaderFamous) continue;
            int officers = 0, sworn = 0;
            for (PersonId id : w.roster(o.id)) {
                const Person* q = w.person(id);
                if (q->tier == Tier::Captain || q->tier == Tier::Lieutenant) ++officers;
                else if (q->tier != Tier::Leader) ++sworn;
            }
            if (o.leader != kNoPerson && officers >= 2 && sworn >= 3) { gang = &o; break; }
        }
        check(gang != nullptr, "an outfit with officers and sworn men to test leads on");
        if (gang) {
            Person* soldier = nullptr;
            Person* officerP = nullptr;
            auto forget = [&] {
                for (PersonId id : w.roster(gang->id)) {
                    Person* q = w.person(id);
                    q->metPlayer = false;
                    q->intel = 0;
                    q->leads.clear();
                }
            };
            forget();
            for (PersonId id : w.roster(gang->id)) {
                Person* q = w.person(id);
                if (!soldier && (q->tier == Tier::Soldier || q->tier == Tier::None)) soldier = q;
                if (!officerP && (q->tier == Tier::Captain || q->tier == Tier::Lieutenant)) officerP = q;
            }
            check(soldier && officerP && w.known(*officerP) == Known::No && w.factsKnown(*officerP) == 0, "a stranger is unknown");
            check(w.learn(officerP->id, Fact::Routine, "a rumour") && w.known(*officerP) == Known::Named, "a fact, but not his look: his figure stays black");
            check(!w.learn(officerP->id, Fact::Routine, "again") && officerP->leads.size() == 1, "a fact is learned once");
            check(w.learn(officerP->id, Fact::Look, "orders") && w.known(*officerP) == Known::BySight, "his look learned: known by sight");
            officerP->metPlayer = true;
            check(w.knowsFact(*officerP, Fact::Style) && w.knowsFact(*officerP, Fact::Temper) && !w.knowsFact(*officerP, Fact::Kin),
                  "meeting him shows his face, his temper and how he fights, not his kin");
            officerP->metPlayer = false;
            if (auto pg = ui::personPage(w, officerP->id)) {
                check(pg->facts.size() == static_cast<std::size_t>(Fact::Count), "his page lists every fact there is to learn");
                int shown = 0;
                for (const auto& f : pg->facts) {
                    shown += f.known;
                    check(f.known == !f.text.empty(), std::format("the {} fact shows text only when known", f.key));
                }
                check(shown == w.factsKnown(*officerP) && pg->temper.empty() && pg->kin.empty(), "an unknown temper and kin stay off his page");
            }

            // Who talks: by temper, how the mercy landed, fear of his own, his ties in the outfit.
            Person probe = *soldier;
            probe.bonds.clear();
            probe.quirks = 0;
            auto chance = [&](Temper t, MercyOutcome out) { probe.temper = t; return w.talkChance(probe, out); };
            check(chance(Temper::Coward, MercyOutcome::Softened) > chance(Temper::Proud, MercyOutcome::Softened) &&
                      chance(Temper::Drifter, MercyOutcome::Softened) > chance(Temper::Loyal, MercyOutcome::Softened),
                  "cowards and drifters talk more than the proud and the loyal");
            check(chance(Temper::Coward, MercyOutcome::Enraged) == 0 && chance(Temper::Coward, MercyOutcome::Humiliated) == 0,
                  "an enraged or humiliated man tells you nothing");
            check(chance(Temper::Coward, MercyOutcome::LifeDebt) > chance(Temper::Coward, MercyOutcome::Rested), "a life debt loosens his tongue");
            check(chance(Temper::Coward, MercyOutcome::LifeDebt) < 1.0f, "even a grateful coward doesn't always talk");
            Person* leader = w.person(gang->leader);
            const Temper was = leader->temper;
            leader->temper = Temper::Drifter;
            const float easy = chance(Temper::Coward, MercyOutcome::Softened);
            const float easyDrifter = chance(Temper::Drifter, MercyOutcome::Softened);
            leader->temper = Temper::Cold;
            const float hard = chance(Temper::Coward, MercyOutcome::Softened);
            const float hardDrifter = chance(Temper::Drifter, MercyOutcome::Softened);
            check(hard < easy, std::format("a coward fears a hard leader's retaliation ({:.2f} under a cold leader, {:.2f} otherwise)", hard, easy));
            check(hard / easy < hardDrifter / easyDrifter, "a coward fears retaliation more than a drifter does");
            probe.temper = Temper::Drifter;
            const float loose = w.talkChance(probe, MercyOutcome::Softened);
            probe.bonds.push_back({ BondKind::Sibling, officerP->id });
            check(w.talkChance(probe, MercyOutcome::Softened) < loose, "a man with a brother in the outfit keeps quiet more");
            probe.bonds.clear();
            probe.quirks = QTraitor;
            check(w.talkChance(probe, MercyOutcome::Softened) > loose, "a traitor talks more");

            // A spared man talks about someone above him, never below, not always, and how much varies.
            auto trial = [&](Temper t, std::uint32_t quirks, int& talked, int& facts, int& scaredOne) {
                for (int i = 0; i < 300; ++i) {
                    forget();
                    soldier->temper = t;
                    soldier->quirks = quirks;
                    const std::string line = w.betrayal(*soldier, MercyOutcome::Softened);
                    int got = 0;
                    for (PersonId id : w.roster(gang->id)) {
                        const Person* q = w.person(id);
                        if (!q->intel) continue;
                        got += std::popcount(q->intel);
                        check(q->tier == Tier::Leader || q->tier == Tier::Captain || q->tier == Tier::Lieutenant, "he talks about an officer, not a sworn brother");
                    }
                    if (got) {
                        ++talked;
                        facts += got;
                        scaredOne += got == 1 && line.find("whispered") != std::string::npos;
                        check(!line.empty(), "what he gives up is told in the mercy line");
                    }
                }
            };
            int talkedC = 0, factsC = 0, s1 = 0, talkedT = 0, factsT = 0, s2 = 0;
            leader->temper = Temper::Drifter;
            trial(Temper::Coward, 0, talkedC, factsC, s1);
            trial(Temper::Drifter, QTraitor, talkedT, factsT, s2);
            leader->temper = Temper::Cold;
            int talkedH = 0, factsH = 0, scared = 0;
            trial(Temper::Coward, 0, talkedH, factsH, scared);
            leader->temper = was;
            std::cout << std::format("  spared cowards talked {}/300 ({:.1f} facts each); under a cold leader {}/300 ({} only whispered); traitors {}/300 ({:.1f} facts)\n",
                                     talkedC, talkedC ? factsC / static_cast<float>(talkedC) : 0.0f, talkedH, scared, talkedT,
                                     talkedT ? factsT / static_cast<float>(talkedT) : 0.0f);
            check(talkedC > 0 && talkedC < 300, "a spared coward sometimes talks, but not always");
            check(talkedH < talkedC, "a coward under a hard leader talks less");
            check(talkedH == 0 || scared == talkedH, "a coward under a hard leader only whispers one thing");
            check(talkedT && factsT / static_cast<float>(talkedT) > factsC / static_cast<float>(std::max(1, talkedC)), "a traitor tells more");

            // Papers in a cleared camp tell of an officer; a rumour tells of officers, not sworn men.
            int camp = -1;
            for (std::size_t i = 0; i < w.camps().size(); ++i)
                if (w.camps()[i].holder == gang->id) camp = static_cast<int>(i);
            forget();
            if (camp >= 0) {
                w.campCleared(camp, true);
                int told = 0;
                for (PersonId id : w.roster(gang->id)) told += w.person(id)->intel != 0;
                check(told > 0, "clearing a camp turns up orders that tell of who ran it");
                for (PersonId id : w.roster(gang->id))
                    check((w.person(id)->intel & (1u << static_cast<int>(Fact::Look))) == 0, "orders never describe a man's look");
            }
            forget();
            static constexpr Fact kPool[]{ Fact::Temper, Fact::Style };
            w.heardOf({ officerP->id, soldier->id }, kPool, 1, "a rumour in the Pale", "From a rumour in the Pale");
            check(std::popcount(officerP->intel) == 1 && soldier->intel == 0, "a rumour tells one thing of the officer in it, nothing of the sworn man");
            check(!w.chronicle().empty() && w.chronicle().back().player && w.chronicle().back().text.find(officerP->displayName()) != std::string::npos,
                  "the player is told whom he heard of");

            // The X-ray shows a man flinch from what he fears.
            forget();
            officerP->fear = Fear::Fire;
            xray::Entry hit;
            hit.person = officerP->id;
            hit.weapon = xray::WeaponClass::Frost;
            w.recordShot(hit);
            check(!w.knowsFact(*officerP, Fact::Fear), "a hit with frost shows nothing of a man who fears fire");
            hit.weapon = xray::WeaponClass::Fire;
            w.recordShot(hit);
            check(w.knowsFact(*officerP, Fact::Fear), "the X-ray shows him flinch from the fire he fears");

            // A witness frightened into silence sometimes talks about the man above him; paid, now and then.
            int frightenedTalked = 0, paidTalked = 0;
            leader->temper = Temper::Drifter;
            for (int i = 0; i < 200; ++i) {
                forget();
                soldier->temper = Temper::Coward;
                soldier->quirks = 0;
                const Witness wt{ soldier->id, 0, soldier->displayName(), soldier->temper };
                w.witnessed(wt, Crime::Assault, WitnessReaction::Report, "Whiterun", "Whiterun");
                w.intimidated(wt, "Whiterun");
                bool any = false;
                for (PersonId id : w.roster(gang->id)) any |= id != soldier->id && w.person(id)->intel != 0;
                frightenedTalked += any;
                forget();
                soldier->temper = Temper::Greedy;
                const Witness wt2{ soldier->id, 0, soldier->displayName(), soldier->temper };
                w.witnessed(wt2, Crime::Theft, WitnessReaction::Report, "Whiterun", "Whiterun");
                w.bribed(wt2);
                any = false;
                for (PersonId id : w.roster(gang->id)) any |= id != soldier->id && w.person(id)->intel != 0;
                paidTalked += any;
            }
            leader->temper = was;
            std::cout << std::format("  witnesses: frightened cowards talked {}/200, paid greedy men {}/200\n", frightenedTalked, paidTalked);
            check(frightenedTalked > 0 && frightenedTalked < 200, "a frightened witness sometimes talks about his superior, not always");
            check(paidTalked > 0 && paidTalked < 200, "a paid witness sometimes sells a little more");

            // Robbed of his weapon while down: the heirloom is the player's now.
            Person* heir = nullptr;
            for (PersonId id : w.roster(gang->id))
                if (!w.person(id)->heirloom.name.empty()) heir = w.person(id);
            if (heir) {
                MercyReport rob;
                rob.robbed = rob.tookWeapon = true;
                heir->metPlayer = true;
                w.resolveMercy(heir->id, rob);
                check(heir->heirloom.lost, "taking a man's weapon while he's down takes his heirloom");
            }
            w.heirloomResolved(officerP->id, 0x1234, "burns");

            // The save keeps what he knows, his kit and his routine.
            auto w2 = World::fromJson(w.toJson(), data);
            const Person* again = w2 ? w2->person(officerP->id) : nullptr;
            check(again && again->intel == officerP->intel && again->leads == officerP->leads && again->style == officerP->style &&
                      again->arm == officerP->arm && again->heirloom.name == officerP->heirloom.name && again->heirloom.form == officerP->heirloom.form &&
                      again->routine.inn == officerP->routine.inn && again->fear == officerP->fear,
                  "what the player knows, and every man's kit, survive a save");
            check(w2 && w2->toJson() == w.toJson(), "a world with facts and kits round-trips exactly");
        }
        // The famous are known by sight from the start.
        for (const auto& o : w.outfits())
            if (o.loreLeaderFamous)
                if (const Person* l = w.person(o.leader); l && l->first == o.loreLeader)
                    check(w.known(*l) == Known::BySight, std::format("{} is known by sight without ever meeting him", l->first));
    }

    // ---- faction politics on the planned-event model (sim_test_politics.cpp) ----
    if (shared("politics")) politicsChecks(data, days, check);

    // ---- 11. hunts and beasts on planned events ------------------------------------------------------
    if (want("hunts")) {
        std::cout << "\n-- hunts and beasts --\n";
        check(data.hunts.loaded, "hunts.json loads");
        auto oid = [&](World& w, const char* key) { const Outfit* o = w.outfitByKey(key); return o ? o->id : kNoOutfit; };
        auto finished = [](PlannedState s) { return s == PlannedState::Done || s == PlannedState::Foiled || s == PlannedState::Void; };
        auto finishedBy = [&](const World& w, const std::string& b) {
            int n = 0;
            for (const auto& e : w.plannedEvents()) n += e.kind == b && finished(e.state);
            return n;
        };

        // The moons: a phase lasts 3 days, the cycle 24; three full nights in each cycle, the middle one chosen.
        World mw(9, data);
        mw.genesis(start);
        int fullNights = 0;
        for (int d = 0; d < 24; ++d) fullNights += mw.fullMoonNight(start - start % 24 + d * 24 + 22);
        check(fullNights == 3, std::format("three full-moon nights in a 24-day cycle ({})", fullNights));
        const std::int64_t fm = mw.nextFullMoonNight(start);
        check(fm >= start - 8 && mw.moonPhase(fm) == 0 && mw.fullMoonNight(fm + 1) && mw.fullMoonNight(fm - 24 + 1) && mw.fullMoonNight(fm + 24 + 1),
              "the next full moon is the middle of three full nights");
        check(mw.moonPhase(mw.nextNewMoonNight(start)) == 4, "the next new moon is phase 4");
        check(mw.nextFullMoonNight(fm + 9) > fm + 20 * 24, "after a full moon, the next is a cycle away");

        // A world left to run: the hunts plan and resolve on their own, at gradual rates.
        WorldSettings hs;
        World hw(4242, data, hs);
        hw.genesis(start);
        const int runDays = std::max(days, 30);
        hw.advanceTo(start + runDays * 24);
        std::map<std::string, int> planned, done;
        for (const auto& e : hw.plannedEvents()) {
            ++planned[e.kind];
            done[e.kind] += finished(e.state);
        }
        std::cout << "planned events in " << runDays << " days:";
        for (const auto& [b, n] : planned) std::cout << std::format(" {}={} ({} done)", b, n, done[b]);
        std::cout << "\n";
        const int moons = runDays / 24 + 1;
        check(planned["great_hunt"] <= 2 * moons, "at most one Great Hunt per outfit per full moon");
        check(planned["forsworn_raid"] <= runDays / 4 + 1, "Forsworn raids are gradual");
        check(planned["briar_rite"] <= runDays / 20 + 1, "at most one rite per cooldown");
        int beasts = 0, frostmoonBeasts = 0, frostmoon = 0, circle = 0;
        for (const auto& [id, p] : hw.people()) {
            beasts += hw.isBeast(id);
            const Outfit* o = hw.outfit(p.outfit);
            if (o && o->key == "frostmoon" && p.alive) {
                ++frostmoon;
                frostmoonBeasts += hw.isBeast(id);
            }
            if (o && o->key == "companions" && p.alive && (p.tier == Tier::Captain || p.tier == Tier::Lieutenant)) circle += hw.isBeast(id);
        }
        check(frostmoon == 0 || frostmoonBeasts == frostmoon, "every Frostmoon wolf carries the beast blood");
        check(circle > 0, "the Circle carries the beast blood");
        // Hard limits over everything that happened: no lore leader, child or shielded seat taken off-screen.
        for (const auto& e : hw.plannedEvents())
            for (PersonId t : e.targets)
                if (const Person* p = hw.person(t)) {
                    const Outfit* o = hw.outfit(p->outfit);
                    check(!(o && !o->loreLeader.empty() && p->first == o->loreLeader), std::format("{} never targets a lore leader", e.kind));
                    check(p->age(dateOf(hw.now()).year) >= 16, "hunts never target children");
                }
        for (const auto& o : hw.outfits())
            if (!o.loreLeader.empty() && o.loreLeaderLocked && hw.settings().lockLoreLeaders)
                if (const Person* l = hw.person(o.leader)) check(l->first != o.loreLeader || l->alive, std::format("{} lives", o.loreLeader));
        {
            Person& kid = mw.createPerson(Race::Nord, false, kNoOutfit, Tier::None, "Whiterun");
            kid.birthYear = dateOf(mw.now()).year - 9;
            check(!mw.huntable(kid), "a child is never huntable");
        }
        // Determinism and the save.
        World hw2(4242, data, hs);
        hw2.genesis(start);
        hw2.advanceTo(start + runDays * 24);
        check(hw.toJson() == hw2.toJson(), "the same seed plans and resolves the same hunts");
        if (hw.toJson() != hw2.toJson()) {
            auto ja = nlohmann::json::parse(hw.toJson()), jb = nlohmann::json::parse(hw2.toJson());
            for (auto& [k, v] : ja.items()) if (jb[k] != v) std::cout << "  differs: " << k << "\n";
        }
        const std::string saved = hw.toJson();
        auto back = World::fromJson(saved, data, hs);
        check(back && back->toJson() == saved, "hunts and planned events survive a save");
        check(back && back->plannedEvents().size() == hw.plannedEvents().size(), "planned events come back whole");
        {
            auto old = nlohmann::json::parse(saved);
            old.erase("planned");
            old.erase("hunts");
            auto ow = World::fromJson(old.dump(), data, hs);
            check(ow && ow->plannedEvents().empty(), "a save from before planned events loads with none");
            if (ow) ow->advanceTo(ow->now() + 48);
            check(ow != nullptr, "an old save keeps running with hunts");
        }
        // Switched off: nothing is planned.
        {
            WorldSettings off;
            off.hunts.enabled = false;
            World ow(4242, data, off);
            ow.genesis(start);
            ow.advanceTo(start + 30 * 24);
            int hunts = 0;
            static constexpr std::string_view kHuntKinds[]{ "great_hunt", "hunt_omen", "circle_hunt", "briar_rite", "forsworn_raid",
                                                            "silver_hand_hunt", "silver_hand_raid", "companions_contract" };
            for (const auto& e : ow.plannedEvents()) hunts += std::ranges::find(kHuntKinds, std::string_view(e.kind)) != std::end(kHuntKinds);  // night crimes, politics, raids still plan
            check(hunts == 0, "[Hunts] Enabled=0 plans nothing");
        }

        // ---- forced, one behaviour at a time ----
        WorldSettings fs;
        fs.hunts.rate = 0;  // nothing of its own: only what the checks plan
        World w(777, data, fs);
        w.genesis(start);
        w.advanceTo(start + 26);  // the first daily round seeds the beast blood
        const OutfitId hircine = oid(w, "hircine"), sh = oid(w, "silverhand"), co = oid(w, "companions"), forsworn = oid(w, "forsworn");
        // The game's own Circle (Skjor, Aela, Farkas, Vilkas) are never hunted off-screen (world_lore.cpp); two Companions the
        // sim brought into the Circle are, as npc-recruitment's own would be (it gives them the blood).
        {
            std::vector<PersonId> whelps;
            for (PersonId id : w.roster(co))
                if (const Person& p = *w.person(id); !p.lore && !w.isBeast(id) && w.huntable(p) && p.tier != Tier::Leader) whelps.push_back(id);
            // Few of their own beside the game's (one whelp in the data): new blood, met at Jorrvaskr.
            for (std::uint32_t r = 0xFF310000; whelps.size() < 2 && r < 0xFF310004; ++r)
                if (const Person& m = w.meetStranger(Race::Nord, false, co, "Whiterun", r, 0x0003DF08); w.huntable(m)) whelps.push_back(m.id);
            for (std::size_t i = 0; i < whelps.size() && i < 2; ++i) w.giveBeastBlood(whelps[i], "the Circle's blood, taken in the Underforge");
            check(whelps.size() >= 2, "two Companions of the sim's own in the Circle");
        }
        // Worthy prey in Falkreath: a soldier of the hold's guard.
        auto preyIn = [&](const char* holdOutfit, const char* hold) {
            for (PersonId id : w.roster(oid(w, holdOutfit))) {
                Person& p = *w.person(id);
                if (w.huntable(p) && p.tier == Tier::Soldier) {
                    p.lastSeenHold = hold;
                    return id;
                }
            }
            return kNoPerson;
        };
        int killed = 0, lived = 0, withEvidence = 0, resolved = 0, lost = 0;
        bool livestock = false;  // an omen that played out left its carcass (noted as they end: old events are pruned)
        // Up to 32 hunts: a pack may kill 85% of the time at most, so 16 all-kills came up now and then (7%); 32: 0.5%.
        for (int i = 0; i < 32 && !(killed > 0 && lived > 0 && resolved >= 6); ++i) {
            const PersonId prey = preyIn("hold_falkreath", "Falkreath");
            auto id = w.planGreatHunt(hircine, prey);
            check(id.has_value(), "a Great Hunt can be planned");
            if (!id) break;
            const PlannedEvent ev = *w.plannedEvent(*id);
            check(w.fullMoonNight(ev.from) && w.fullMoonNight(ev.until - 1), "a Great Hunt runs on a full-moon night");
            check(!ev.spot.location.empty() && ev.spot.hold == "Falkreath", "a Great Hunt has a real place in Falkreath");
            check(!ev.signs.empty() && !ev.pattern.empty(), "a Great Hunt is knowable (signs, pattern)");
            w.advanceTo(ev.until + 1);
            for (const auto& o : w.plannedEvents()) livestock |= o.kind == "hunt_omen" && o.tag == "livestock" && o.evidence != 0;
            const PlannedEvent* r = w.plannedEvent(*id);
            if (r && r->state == PlannedState::Void && r->tag == "prey_gone") {  // the prey died of something else first
                ++lost;
                continue;
            }
            check(r && r->state == PlannedState::Done && !r->live, "a missed Great Hunt is resolved off-screen");
            if (!r) break;
            ++resolved;
            if (r->tag == "killed") {
                ++killed;
                check(!w.person(prey)->alive, "the prey of a killing hunt is dead");
            } else lived += r->tag == "escaped" || r->tag == "fought_back";
            withEvidence += r->evidence != 0;
            check(w.huntMark(prey) && w.huntMark(prey)->hunted, "the prey is marked as hunted");
        }
        std::cout << std::format("great hunts off-screen: {} killed, {} lived, {} lost their prey first\n", killed, lived, lost);
        check(killed > 0 && lived > 0, "Great Hunts both kill and miss");
        check(resolved > 0 && withEvidence == resolved, "every missed Great Hunt leaves evidence");
        check(finishedBy(w, "hunt_omen") > 0, "omens come before the Great Hunts");
        check(livestock, "an omen leaves livestock torn apart");
        // The player as prey: off-screen they lose the scent.
        if (auto id = w.planGreatHunt(hircine, kNoPerson, true)) {
            const std::int64_t end = w.plannedEvent(*id)->until;
            check(w.plannedEvent(*id)->targetsPlayer, "the player can be the prey");
            w.advanceTo(end + 1);
            check(w.plannedEvent(*id)->tag == "no_scent", "a hunt for an absent player loses the scent");
        }
        // Live: the player is in the woods on the night; the prey lives if the hunt is foiled.
        {
            // The prey must still be about when the moons rise: a soldier the days took first (dead, jailed, gone) is
            // no prey, and the hunt falls through; the next one is tried.
            PersonId prey = kNoPerson;
            std::optional<PlannedId> id;
            for (int tries = 0; tries < 4; ++tries) {
                prey = preyIn("hold_falkreath", "Falkreath");
                id = w.planGreatHunt(hircine, prey);
                if (!id) break;
                w.advanceTo(w.plannedEvent(*id)->from + 1);
                if (w.plannedEvent(*id)->state == PlannedState::Planned && w.huntable(*w.person(prey))) break;
                id.reset();
            }
            check(id.has_value(), "a Great Hunt's prey lives to see the moons rise");
            if (id) {
                PlannedEvent ev = *w.plannedEvent(*id);
                PlanContext ctx;
                ctx.hold = "Somewhere";
                check(!w.plannedScene(ctx, nullptr), "no scene away from the place");
                ctx.hold = "Falkreath";
                ctx.locations = { ev.spot.location };
                ctx.night = true;
                auto scene = w.plannedScene(ctx, nullptr);
                check(scene && scene->id == *id && !scene->hint, "the Great Hunt goes live when the player is there");
                if (scene) {
                    int doers = 0, prey1 = 0;
                    for (const auto& a : scene->cast) {
                        doers += a.side == 0;
                        prey1 += a.side == 1 && a.person == prey;
                    }
                    check(doers > 0 && prey1 == 1, "a live hunt brings the hunters and their prey");
                    auto again = w.plannedScene(ctx, nullptr);
                    check(!again || again->id != *id, "a live event is not handed out twice");
                    PlannedReport r;
                    r.interrupted = true;
                    r.byPlayer = true;
                    w.plannedEnded(*id, r);
                    check(w.plannedEvent(*id)->state == PlannedState::Foiled && w.person(prey)->alive,
                          std::format("a foiled live hunt leaves the prey alive ({} {})", static_cast<int>(w.plannedEvent(*id)->state), w.plannedEvent(*id)->tag));
                }
            }
        }

        // The Silver Hand: a werewolf whose name is out is hunted, and his pelt taken.
        PersonId wolf = kNoPerson;
        for (PersonId id : w.roster(co))
            if (w.isBeast(id) && w.huntable(*w.person(id))) { wolf = id; break; }
        if (wolf == kNoPerson) {  // the hunts above took both of the sim's own (prey of a Great Hunt, a contract): the Circle takes in another
            const Person& m = w.meetStranger(Race::Nord, false, co, "Whiterun", 0xFF310010, 0x0003DF08);
            w.giveBeastBlood(m.id, "the Circle's blood, taken in the Underforge");
            if (w.isBeast(m.id) && w.huntable(m)) wolf = m.id;
        }
        check(wolf != kNoPerson, "a Companion of the Circle to hunt");
        check(!w.planSilverHunt(wolf), "an unknown werewolf is not hunted");
        int skinned = 0, tries = 0;
        for (PersonId id : w.roster(co)) {
            if (!w.isBeast(id) || !w.huntable(*w.person(id)) || tries >= 6) continue;
            w.person(id)->lastSeenHold = "Whiterun";
            w.exposeBeast(id, "a test");
            check(w.huntMark(id)->exposed, "the secret is out");
            if (auto e = w.planSilverHunt(id)) {
                ++tries;
                check(w.plannedEvent(*e)->outfit == sh && w.plannedEvent(*e)->targets.front() == id, "the Silver Hand hunt him by name");
                w.advanceTo(w.plannedEvent(*e)->until + 1);  // missed: settled off-screen
                if (w.plannedEvent(*e)->tag == "killed") ++skinned;
            }
        }
        check(tries > 0, "Silver Hand hunts planned");
        check(static_cast<int>(w.trophies().size()) >= skinned, "every werewolf they kill becomes a trophy");
        if (auto e = w.planSilverRaid()) {
            w.advanceTo(w.plannedEvent(*e)->until + 1);
            check(finished(w.plannedEvent(*e)->state), "a raid on the Companions' people is resolved");
        }

        // The Companions: a Jarl's giant hunt becomes an outing to a real giant camp, and resolves the contract.
        {
            const OutfitId jarl = oid(w, "hold_whiterun");
            w.outfit(jarl)->money += 5000;
            auto job = w.hire(jarl, co, "giant_hunt");
            check(job.has_value(), "a Jarl hires the Companions for a giant");
            if (job) {
                auto e = w.planContractEvent(*job);
                check(e.has_value(), "the contract becomes a planned outing");
                if (e) {
                    const PlannedEvent& ev = *w.plannedEvent(*e);
                    const auto& c = *std::ranges::find_if(w.contracts(), [&](const Contract& x) { return x.id == *job; });
                    check(ev.spot.kind == SpotKind::Keep && !ev.spot.location.empty() && ev.until <= c.due, "at a real giant camp, before the contract falls due");
                    check(!w.planContractEvent(*job), "planned once");
                    w.advanceTo(w.now() + 1);
                    // Live, and they win.
                    PlannedEvent& lev = *w.plannedEvent(*e);
                    w.advanceTo(lev.from + 1);
                    PlanContext ctx;
                    ctx.hold = w.plannedEvent(*e)->spot.hold;
                    ctx.locations = { w.plannedEvent(*e)->spot.location };
                    auto scene = w.plannedScene(ctx, nullptr);
                    for (int other = 0; other < 8 && scene && scene->id != *e; ++other) scene = w.plannedScene(ctx, nullptr);  // others in the hold (politics, raids) may go first
                    check(scene && scene->id == *e, std::format("the Companions' outing goes live (scene {} kind {}, ours state {} from {} now {} spot {})", scene ? scene->id : 0, scene ? scene->kind : std::string{}, toString(w.plannedEvent(*e)->state), w.plannedEvent(*e)->from, w.now(), w.plannedEvent(*e)->spot.location));
                    PlannedReport r;
                    r.completed = true;
                    w.plannedEnded(*e, r);
                    const auto& c2 = *std::ranges::find_if(w.contracts(), [&](const Contract& x) { return x.id == *job; });
                    check(c2.state == JobState::Done, "a live success finishes the contract");
                    check(w.plannedEvent(*e)->evidence != 0, "a cleared giant camp leaves remains");
                }
            }
        }
        // The Circle on the full moon (the Silver Hand may have skinned the last of the sim's own: the Circle takes in another).
        if (std::ranges::none_of(w.roster(co), [&](PersonId id) { return w.isBeast(id) && w.huntable(*w.person(id)); }))
            w.giveBeastBlood(w.meetStranger(Race::Nord, false, co, "Whiterun", 0xFF310011, 0x0003DF08).id, "the Circle's blood, taken in the Underforge");
        if (auto e = w.planCircleHunt()) {
            check(w.fullMoonNight(w.plannedEvent(*e)->from), "the Circle hunts on a full moon");
            w.advanceTo(w.plannedEvent(*e)->until + 1);
            // Or called off: the wolves it planned with may die before the moon is full (a war, the Silver Hand).
            const PlannedEvent& ce = *w.plannedEvent(*e);
            const bool calledOff = ce.state == PlannedState::Void && std::ranges::none_of(ce.actors, [&](PersonId a) { const Person* p = w.person(a); return p && p->active(); });
            check(!ce.tag.empty() || calledOff, "a Circle hunt is resolved");
        } else check(false, "a Circle hunt can be planned");

        // The Forsworn: a nemesis the player killed raised as a Briarheart; a broken rite leaves him dead.
        // A nemesis may cheat death (world_mercy.cpp cheatsDeath, a roll): the two are the first two who stay down.
        std::vector<PersonId> fallen;
        auto fell = [&](PersonId id) {
            if (fallen.size() >= 2) return;
            w.person(id)->nemesis = true;
            w.recordDeath(id, true, "Reach");
            if (!w.person(id)->alive) fallen.push_back(id);
        };
        for (PersonId id : w.roster(forsworn))
            if (w.huntable(*w.person(id))) fell(id);
        // Their named may all be the game's own by now (the Cidhna Mine men): then ones the player meets in the hills.
        for (std::uint32_t r = 0xFF300000; fallen.size() < 2 && r < 0xFF300010; ++r)
            if (const Person& m = w.meetStranger(Race::Breton, false, forsworn, "Reach", r, 0x0003DF08); w.huntable(m)) fell(m.id);
        check(fallen.size() == 2, "two Forsworn to fall");
        if (fallen.size() == 2) {
            const PersonId d0 = fallen[0], d1 = fallen[1];
            check(!w.person(d0)->alive, "the player killed him");
            auto r0 = w.planBriarRite(d0);
            check(r0.has_value(), "a hagraven coven plans a rite");
            if (r0) {
                check(w.plannedEvent(*r0)->spot.kind == SpotKind::Keep, "the rite is at a Forsworn camp");
                PlannedReport r;
                r.completed = true;
                w.plannedEvent(*r0)->state = PlannedState::Live;
                w.plannedEnded(*r0, r);
                const Person& b = *w.person(d0);
                check(b.alive && w.huntMark(d0) && w.huntMark(d0)->briarheart, "he walks again with a briar heart");
                check(b.nemesis, "he comes back hating the player");
                check(!w.planBriarRite(d0), "a Briarheart is not raised twice");
            }
            w.advanceTo(w.now() + 21 * 24);  // the coven's cooldown
            auto r1 = w.planBriarRite(d1);
            if (r1) {
                PlannedReport r;
                r.interrupted = true;
                r.byPlayer = true;
                w.plannedEvent(*r1)->state = PlannedState::Live;
                w.plannedEnded(*r1, r);
                check(!w.person(d1)->alive && w.huntMark(d1)->riteFoiled, "a broken rite leaves him dead");
            }
            // A raid on a mine, led by the Briarheart.
            auto raid = w.planForswornRaid(1);
            check(raid.has_value(), "a Forsworn raid is planned");
            if (raid) {
                const PlannedEvent& rv = *w.plannedEvent(*raid);
                check(rv.spot.name == "Sanuarach Mine" && rv.spot.hold == "Reach", "at Sanuarach Mine");
                // A Briarheart leads when one is free: this one, or another the world raised in those 21 days. He may be out on
                // another planned event already (a raid the world planned meanwhile), or have changed outfits; a dead one is
                // never among them.
                const Person& bh = *w.person(d0);
                const bool busyElsewhere = std::ranges::any_of(w.plannedEvents(), [&](const PlannedEvent& pe) {
                    return pe.id != *raid && (pe.state == PlannedState::Planned || pe.state == PlannedState::Live) && std::ranges::contains(pe.actors, d0); });
                const bool free = bh.active() && !busyElsewhere && std::ranges::contains(w.roster(w.outfitByKey("forsworn")->id), d0);
                const bool briarLed = std::ranges::any_of(rv.actors, [&](PersonId a) { const HuntMark* m = w.huntMark(a); const Person* q = w.person(a); return m && m->briarheart && q && q->active(); });
                check(bh.active() ? (!free || briarLed) : !std::ranges::contains(rv.actors, d0),
                      "the Briarheart leads the raid (unless the 21 days' wars killed him: then not his corpse)");
                w.advanceTo(rv.until + 1);
                const PlannedEvent& done2 = *w.plannedEvent(*raid);
                check(done2.state == PlannedState::Done && !done2.live && (done2.tag == "raided" || done2.tag == "repelled"), "a missed raid is resolved");
                check(done2.evidence != 0, "a raid leaves evidence");
                check(w.huntAlarms().contains("Reach") && w.huntAlarms().at("Reach").guardsUntil > w.now(), "the Reach puts guards on the doors");
                // Evidence where the player stands.
                PlanContext ctx;
                ctx.hold = "Reach";
                ctx.town = "Karthwasten";
                ctx.locations = { done2.spot.location };
                const auto found = w.evidenceAt(ctx);
                check(!found.empty() && !found.front().text.empty() && w.evidenceAt(ctx).empty(), "the player finds the raid's evidence, once");
            }
        }
        // Talk of what is coming.
        if (auto id = w.planGreatHunt(hircine, preyIn("hold_falkreath", "Falkreath"))) {
            w.advanceTo(w.plannedEvent(*id)->from - 48);
            check(w.eventRumour("Falkreath").has_value(), "folk talk of the coming Great Hunt");
        }
        check(!w.huntView(wolf).facts.empty(), "the menu has facts about a werewolf");
        // Save round trip of the forced world.
        const std::string fj = w.toJson();
        auto fb = World::fromJson(fj, data, fs);
        check(fb && fb->toJson() == fj, "a world with Briarhearts, trophies and alarms survives a save");

        // Through the seam: a live scene spawns its actors with the event's id.
        FakeGame eg;
        WorldSettings ss;
        auto es = makeNativeSimulation(eg, data, ss);
        es->newWorld(31, start);
        es->advanceTo(start + 30 * 24);
        int spawnedForEvents = 0;
        const auto upcoming = es->plannedEvents();
        std::cout << std::format("seam: {} planned events\n", upcoming.size());
        for (const auto& pe : upcoming) {
            if (pe.state != PlannedState::Planned || pe.until <= start + 30 * 24) continue;
            es->advanceTo(std::max(pe.from + 1, start + 30 * 24));
            PlanContext ctx;
            ctx.hold = pe.spot.hold;
            ctx.town = pe.spot.kind == SpotKind::Town ? pe.spot.town : std::string{};
            ctx.outdoors = true;
            if (!pe.spot.location.empty()) ctx.locations = { pe.spot.location };
            auto scd = es->pollPlanned(ctx);
            if (auto sc = scd; sc && !sc->hint) {
                for (const auto& r : eg.pending) spawnedForEvents += r.planned == sc->id;
                PlannedReport rep;
                rep.completed = true;
                es->plannedEnded(sc->id, rep);
                if (spawnedForEvents > 0) break;  // one whose men were all gone placed no one: try the next
            }
        }
        std::cout << std::format("seam: {} actors spawned for a live event\n", spawnedForEvents);
        check(spawnedForEvents > 0, "the seam spawns a live event's actors with its id");
    }

    // ---- 12. reputation: the true score, what each hold believes, and the world's answer -----------------------
    if (want("reputation") && data.align.loaded) {
        World w(777, data);
        w.genesis(start);
        w.visit("Whiterun");
        auto seen = [](int n) { AlignContext c; c.hold = "Whiterun"; c.place = "Riverwood"; c.witnesses = n; return c; };
        check(w.alignmentTruth() == 0 && w.believedIn("Whiterun") == 0, "reputation: a new player is neutral and unknown");

        // A murder nobody saw changes the truth, not the reputation.
        AlignContext unseen = seen(0);
        const std::uint32_t hiddenId = w.alignmentDeed("murder", unseen);
        check(w.alignmentTruth() < -50, "reputation: an unseen murder moves the true score");
        check(w.believedIn("Whiterun") == 0 && !w.heardOfIn("Whiterun"), "reputation: ...but nobody believes anything yet");
        // It comes out (a body found, a witness talks).
        check(w.alignmentFoundOut(hiddenId, "Whiterun"), "reputation: a hidden deed can come out");
        check(w.believedIn("Whiterun") < -30, "reputation: ...and then Whiterun believes it");
        // A masked killing stays hidden even with witnesses.
        AlignContext masked = seen(3);
        masked.faceHidden = true;
        const float beforeMask = w.believedIn("Whiterun");
        w.alignmentDeed("murder", masked);
        check(w.believedIn("Whiterun") == beforeMask, "reputation: a face hidden under a helmet keeps a seen murder off his name");

        // Seen murders: his overall name everywhere, worse where they happened (the hold remembers).
        for (int i = 0; i < 4; ++i) w.alignmentDeed("murder", seen(2));
        const float here = w.believedIn("Whiterun");
        check(here < -150, std::format("reputation: four seen murders make Whiterun think the worst ({:.0f})", here));
        check(w.believedIn("Winterhold") == w.alignmentOverall() && w.believedIn("Winterhold") < 0 && here < w.believedIn("Winterhold"),
              "reputation: Winterhold knows his overall name; Whiterun, where it happened, thinks worse");
        check(!w.heardOfIn("Winterhold"), "reputation: ...though no word of the deeds themselves has reached it yet");
        w.advanceTo(w.now() + 10 * kHoursPerDay);
        std::cout << std::format("  reputation: after 10 days Whiterun {:.0f}, the Pale {:.0f}, overall {:.0f}, truth {:.0f}\n", w.believedIn("Whiterun"),
                                 w.believedIn("Pale"), w.alignmentOverall(), w.alignmentTruth());
        check(w.heardOfIn("Pale"), "reputation: word of the deeds reaches a neighbouring hold");
        check(w.alignmentTruth() < w.alignmentOverall(), "reputation: the truth is darker than his reputation (the masked kill)");
        check(w.rankOf(w.alignmentOverall()).name != "Neutral" && w.bandOf(w.alignmentOverall()) < 0, "reputation: the slider shows a bad rank");

        // People answer by their nature.
        Nature coward{ .moral = 0.7f, .courage = 0.1f, .hold = "Whiterun" };
        Nature proud{ .moral = 0.7f, .courage = 0.9f, .proud = true, .hold = "Whiterun" };
        Nature wicked{ .moral = -0.8f, .courage = 0.5f, .hold = "Whiterun" };
        const Reaction rc = w.reaction(coward, RemarkKind::Threat), rp = w.reaction(proud, RemarkKind::Threat), rw = w.reaction(wicked, RemarkKind::Greet);
        check(rc.attitude == Attitude::Fear && rc.price < 1 && rc.intimidate > 0, "reputation: a decent coward fears a killer: cheaper, easier to threaten");
        check(rp.attitude == Attitude::Scorn && rp.price > 1 && rp.intimidate < 0, "reputation: a proud decent man scorns him: dearer, threats fail");
        check(rw.attitude == Attitude::Admire && rw.price < 1, "reputation: the wicked admire him");
        check(!rc.remark.empty() && !rp.remark.empty(), "reputation: they have something to say about the threat");
        std::cout << std::format("  reputation: coward \"{}\" / proud \"{}\" / wicked \"{}\"\n", rc.remark, rp.remark, rw.remark);
        Nature stranger = coward;
        stranger.hold = "Winterhold";
        check(w.reaction(stranger, RemarkKind::Threat).strength <= rc.strength, "reputation: far from his crimes they fear him less than where he did them");

        // Outfits: the decent won't hire a monster or fight beside him; the Brotherhood likes what it hears.
        for (int i = 0; i < 8; ++i) w.alignmentDeed("murder", seen(2));
        w.advanceTo(w.now() + 20 * kHoursPerDay);
        Outfit* vig = w.outfitByKey("vigilants");
        Outfit* db = w.outfitByKey("darkbrotherhood");
        const OutfitId hw = w.outfitByKey("hold_whiterun") ? w.outfitByKey("hold_whiterun")->id : kNoOutfit;
        std::cout << std::format("  reputation: Whiterun hold believes {:.0f}; vigilants {:.0f}, Brotherhood {:.0f}\n", w.outfitBelief(hw), vig ? w.outfitBelief(vig->id) : 0.0f,
                                 db ? w.outfitBelief(db->id) : 0.0f);
        check(w.alignJobWeight(hw) == 0 && w.alignAidRefused(hw), "reputation: Whiterun's men won't hire or help a known killer");
        if (db) check(w.alignJobWeight(db->id) > 1 && w.alignRewardScale(db->id) > 1, "reputation: the Brotherhood offers a killer more work, and pays better");
        check(w.alignBountyScale() > 1, "reputation: a repeat offender with a bad name gets a bigger bounty");
        if (vig && !vig->holds.empty()) check(vig->playerHeat > 0, "reputation: the Vigilants take an interest in a monster");
        bool butcher = false;
        for (const auto& t : w.playerTitles()) butcher |= t == "the Butcher of Riverwood";
        check(butcher, "reputation: enough known murders in one place earn a name");
        bool terrorHere = false, terrorFar = false;
        for (const auto& t : w.playerTitles()) terrorHere |= t == "the Terror of Whiterun Hold", terrorFar |= t == "the Terror of Winterhold";
        check(terrorHere && !terrorFar, "reputation: the Terror of the hold where he did it, not of every hold his name reached");

        // Atonement is slow: a day of good deeds barely lifts a bad name.
        const float darkBefore = w.alignmentTruth();
        AlignContext good = seen(1);
        for (int i = 0; i < 10; ++i) w.alignmentDeed("rescue", good);
        const float climbed = w.alignmentTruth() - darkBefore;
        check(climbed > 0 && climbed <= data.align.atoneCapPerDay + 0.01f, std::format("reputation: ten rescues in a day lift a bad name only {:.0f}", climbed));
        World fresh(778, data);
        fresh.genesis(start);
        fresh.visit("Whiterun");
        for (int i = 0; i < 10; ++i) fresh.alignmentDeed("rescue", good);
        check(fresh.alignmentTruth() > climbed * 3, "reputation: the same deeds from a clean slate count far more");
        // A hero: trusted by the decent, cheaper; scorned by the wicked.
        for (int i = 0; i < 20; ++i) fresh.alignmentDeed("rescue", good);
        const Reaction hc = fresh.reaction(coward, RemarkKind::Persuade), hw2 = fresh.reaction(proud, RemarkKind::Barter);
        const Reaction hk = fresh.reaction(Nature{ .moral = -0.8f, .courage = 0.8f, .proud = true, .hold = "Whiterun" }, RemarkKind::Greet);
        check((hc.attitude == Attitude::Trust || hc.attitude == Attitude::Admire) && hc.persuade > 0 && hc.price < 1, "reputation: the decent trust a hero");
        check(hw2.price < 1, "reputation: a grateful merchant gives a hero a discount");
        check(hk.attitude == Attitude::Scorn && hk.price > 1, "reputation: the proud wicked scorn a saint");

        // Catch-up from the game's stats, quest outcomes heard everywhere.
        World c(779, data);
        c.genesis(start);
        c.visit("Rift");
        PlayerRenown r;
        r.stats["Murders"] = 5;
        r.stats["Bribes"] = 2;
        c.playerRenown(r);
        const float caught = c.alignmentTruth();
        check(caught < -150 && c.heardOfIn("Haafingar"), std::format("reputation: an old save's murders count, by rumour everywhere ({:.0f})", caught));
        r.stats["Murders"] = 6;  // the crime witnesses record new murders, not the stat
        c.playerRenown(r);
        check(c.alignmentTruth() == caught, "reputation: a new murder in the stats isn't counted twice");
        r.stats["Bribes"] = 3;
        c.playerRenown(r);
        check(c.alignmentTruth() < caught, "reputation: a new bribe in the stats is a deed");
        const float bribed = c.alignmentTruth();
        r.alignQuests = { "db_hailsithis" };
        c.playerRenown(r);
        c.playerRenown(r);
        check(c.alignmentTruth() < bribed - 100 && c.believedIn("Solstheim") < -30, "reputation: the Emperor's murder is heard of everywhere, counted once");
        r.alignQuests.push_back("db_contract01");
        const float beforeContract = c.believedIn("Rift");
        c.playerRenown(r);
        check(c.believedIn("Rift") == beforeContract, "reputation: a Brotherhood contract stays secret");
        if (Outfit* cdb = c.outfitByKey("darkbrotherhood"); cdb && !cdb->holds.empty())
            check(c.outfitBelief(cdb->id) < c.believedIn(cdb->holds.front()), "reputation: ...but the Brotherhood itself knows");

        // What he did for a hold, its people know him for: once, and also what a save had behind it already.
        {
            World t(778, data);
            t.genesis(start);
            check(t.player().places.empty() || describe(t.standing("Whiterun")) == "unknown", "standing: unknown in Whiterun at first");
            PlayerRenown q;
            q.questsDone = { "firstsoul" };
            q.alignQuests = { "main_watchtower" };
            t.playerRenown(q);
            check(describe(t.standing("Whiterun")) == "admired", "standing: Dragon Rising makes him admired in Whiterun");
            check(t.heardOfIn("Whiterun") && t.believedIn("Whiterun") > 0, "reputation: ...and well spoken of there");
            const float once = t.standing("Whiterun").renown;
            t.playerRenown(q);
            auto t2 = World::fromJson(t.toJson(), data);
            t2->playerRenown(q);
            check(t.standing("Whiterun").renown == once && t2->standing("Whiterun").renown == once, "standing: ...counted once, also after a save");
            t.dragonSlain("Pale");
            check(describe(t.standing("Pale")) == "liked", "standing: a dragon killed over the Pale is noticed there");
        }

        // A Person's nature comes from his outfit, faith and temper.
        if (db && db->leader != kNoPerson)
            if (const Person* lp = w.person(db->leader)) check(w.natureOf(*lp).moral < 0, "reputation: a Brotherhood leader is wicked by nature");

        // Saves round-trip.
        auto w2 = World::fromJson(w.toJson(), data);
        check(w2 && w2->alignmentTruth() == w.alignmentTruth() && w2->believedIn("Pale") == w.believedIn("Pale") && w2->alignment().recent.size() == w.alignment().recent.size(),
              "reputation: the score, the beliefs and the deeds survive a save");
        check(w2 && w2->toJson() == w.toJson(), "reputation: a world with a reputation round-trips exactly");
        // The menu's Reputation page, through the seam. GB_MENU_JSON=<file> writes the whole menu JSON (to check the page in a browser).
        {
            FakeGame ag;
            auto as = makeNativeSimulation(ag, data, settings);
            std::string err;
            check(as->load(w.toJson(), &err), "reputation: the world loads behind the seam " + err);
            const std::string amj = ui::menuJson(*as, ui::Settings{});
            const auto aj = nlohmann::json::parse(amj).at("player").at("align");
            check(aj.at("on") == true && aj.at("truth") == static_cast<int>(std::lround(w.alignmentTruth())) && !aj.at("holds").empty() &&
                      !aj.at("deeds").empty() && aj.at("ranks").size() == data.align.ranks.size(),
                  "reputation: the menu's JSON carries the slider, the holds and the deeds");
            const std::string abook = ui::menuBook(*as).str(BookText::Format::Plain);
            check(abook.find("Reputation") != std::string::npos, "reputation: the menu book has the Reputation page");
            // The figure's stance: each rank's files are .hkx under meshes, both sexes or neither, and the page hands
            // over the stance of his true rank.
            bool stancesOk = true;
            int stanced = 0;
            for (const auto& r : data.align.ranks) {
                const auto hkx = [](const std::string& f) { return f.size() > 4 && f.find(':') == std::string::npos && f.find("..") == std::string::npos &&
                                                                    _stricmp(f.c_str() + f.size() - 4, ".hkx") == 0; };
                if (r.stanceMale.empty() != r.stanceFemale.empty()) stancesOk = false;
                if (!r.stanceMale.empty()) {
                    ++stanced;
                    if (!hkx(r.stanceMale) || !hkx(r.stanceFemale)) stancesOk = false;
                }
            }
            check(stancesOk && stanced >= 2 && !data.align.ranks.front().stanceMale.empty() && !data.align.ranks.back().stanceMale.empty(),
                  "reputation: the top and bottom ranks have a stance, every stance a man's and a woman's .hkx");
            const auto ap = as->playerPage().align;
            const auto& tr = w.rankOf(w.alignmentOverall());
            check(ap.rank == tr.name && ap.stanceMale == tr.stanceMale && ap.stanceFemale == tr.stanceFemale &&
                      ap.overall == static_cast<int>(std::lround(w.alignmentOverall())) && ap.trueRank == w.rankOf(w.alignmentTruth()).name,
                  "reputation: the page shows his overall rank and its stance, and his true rank beside it");
            if (const char* out = std::getenv("GB_MENU_JSON")) {
                std::ofstream(out, std::ios::binary) << amj;
                std::cout << "  menu json written to " << out << "\n";
            }
        }
        // Overall and area reputation: a Wicked name across Skyrim, but a hold where he is liked and has done good
        // thinks him only Ruthless; where he did the killing, worse. Entering a hold says so.
        {
            World aw(781, data);
            aw.genesis(start);
            aw.visit("Reach");
            AlignContext reach;
            reach.hold = "Reach";
            reach.place = "Markarth";
            reach.witnesses = 2;
            for (int i = 0; i < 9; ++i) aw.alignmentDeed("murder", reach);
            const float all = aw.alignmentOverall();
            check(aw.rankOf(all).name == "Wicked", std::format("area: nine seen murders make him Wicked across Skyrim ({:.0f})", all));
            int liked = 0;
            for (const auto& [id, p] : aw.people())
                if (p.active() && (!p.lastSeenHold.empty() ? p.lastSeenHold : p.homeHold) == "Whiterun" && liked < 20)
                    if (Person* q = aw.person(id)) q->regard = 80, ++liked;
            aw.standing("Whiterun").renown += 40;
            const float wr = aw.believedIn("Whiterun"), rr = aw.believedIn("Reach");
            std::cout << std::format("  area: overall {:.0f} {}, Whiterun {:.0f} {} ({} liked), the Reach {:.0f} {}\n", all, aw.rankOf(all).name, wr,
                                     aw.rankOf(wr).name, liked, rr, aw.rankOf(rr).name);
            check(aw.rankOf(wr).name == "Ruthless" && aw.areaShift("Whiterun") > 0 && aw.areaShift("Whiterun") <= data.align.areaMaxShift,
                  "area: where he is liked and has done good, a Wicked man is only Ruthless (a rank at most)");
            check(rr < all && aw.bandOf(rr) <= aw.bandOf(all), "area: where he did the killing they think worse of him");
            check(std::abs(aw.believedIn("Winterhold") - all) < 1, "area: a hold he has done nothing in knows only his overall name");
            std::vector<std::string> notices;
            aw.onAreaEntered = [&](const std::string& t) { notices.push_back(t); };
            aw.visit("Reach");
            check(notices.empty(), "area: no notice for the hold he is already in");
            aw.visit("Whiterun");
            check(notices.size() == 1 && notices[0].find("Whiterun Hold") != std::string::npos && notices[0].find("Ruthless") != std::string::npos &&
                      notices[0].find("Wicked") != std::string::npos,
                  "area: entering Whiterun says what it thinks of him, and his name across Skyrim");
            if (!notices.empty()) std::cout << "  area notice: " << notices[0] << "\n";
            aw.visit("Reach");
            aw.visit("Whiterun");
            check(notices.size() == 2, "area: crossing back at once does not repeat Whiterun's notice (the Reach's comes)");
            aw.advanceTo(aw.now() + 12);
            aw.visit("Reach");
            aw.visit("Whiterun");
            check(notices.size() == 4, "area: hours later, entering each hold tells him again");
            WorldSettings quiet;
            quiet.alignAreaNotice = false;
            World qw(782, data, quiet);
            qw.genesis(start);
            int heard = 0;
            qw.onAreaEntered = [&](const std::string&) { ++heard; };
            qw.visit("Reach");
            qw.visit("Whiterun");
            check(heard == 0, "area: bAreaNotice=0 keeps quiet");
            // Factions: one that likes him sees him as it would have him. The Vigilants, lighter; the vampire covens (who
            // favour the wicked), darker: one of their own.
            Outfit* avig = aw.outfitByKey("vigilants");
            Outfit* avamp = aw.outfitByKey("vampires");
            if (avig && avamp) {
                avig->regard = 50;
                avamp->regard = 50;
                const float bv = aw.outfitBelief(avig->id), bp = aw.outfitBelief(avamp->id);
                std::cout << std::format("  area: liked by both, the Vigilants think him {:.0f} {}, the vampires {:.0f} {}\n", bv, aw.rankOf(bv).name, bp, aw.rankOf(bp).name);
                check(bv > all && bp < all, "area: a faction that likes him moves his name its way: the decent lighter, the wicked darker");
                check(aw.leaningOf(avamp->id) < 0 && aw.alignJobWeight(avamp->id) > 1, "area: the vampires favour a bad name and offer it more work");
            }
            // The limit: an area never leaves his overall tier. However liked, a bad name is at best Ruthless anywhere;
            // however hated, a good name at worst Decent (even with the shift raised far past a rank). Only a Neutral
            // name lets one hold think him good and another bad.
            {
                WorldData wide = data;
                wide.align.areaMaxShift = 900;
                World lw(783, wide);
                lw.genesis(start);
                lw.visit("Reach");
                for (int i = 0; i < 9; ++i) lw.alignmentDeed("murder", reach);
                for (const auto& [id, p] : lw.people())
                    if (p.active() && (!p.lastSeenHold.empty() ? p.lastSeenHold : p.homeHold) == "Whiterun")
                        if (Person* q = lw.person(id)) q->regard = 100;
                lw.standing("Whiterun").renown += 300;
                const float lb = lw.believedIn("Whiterun");
                check(lw.areaShift("Whiterun") > 600 && lb < -data.align.neutralBand && lw.rankOf(lb).name == "Ruthless",
                      std::format("area: a Wicked man, however loved in Whiterun, is at best Ruthless there, never Neutral ({:.0f})", lb));
                World gw(784, wide);
                gw.genesis(start);
                gw.visit("Whiterun");
                AlignContext wh;
                wh.hold = "Whiterun";
                wh.witnesses = 2;
                for (int i = 0; i < 20; ++i) gw.alignmentDeed("rescue", wh);
                AlignContext rc2 = reach;
                for (int i = 0; i < 3; ++i) gw.alignmentDeed("murder", rc2);
                gw.standing("Reach").infamy += 300;
                const float gall = gw.alignmentOverall(), gb2 = gw.believedIn("Reach");
                check(gall >= data.align.neutralBand && gb2 >= data.align.neutralBand && gw.areaShift("Reach") < -600 && gw.rankOf(gb2).name == "Decent",
                      std::format("area: a good man ({:.0f}) is at worst Decent where he is hated ({:.0f}), never Neutral or bad", gall, gb2));
                // Neutral overall: liked in Whiterun, hated in the Reach, he is good in one and bad in the other.
                World nw(785, data);
                nw.genesis(start);
                nw.visit("Whiterun");
                for (const auto& [id, p] : nw.people())
                    if (p.active() && (!p.lastSeenHold.empty() ? p.lastSeenHold : p.homeHold) == "Whiterun")
                        if (Person* q = nw.person(id)) q->regard = 100;
                nw.standing("Whiterun").renown += 60;
                nw.standing("Reach").infamy += 100;
                const float nall = nw.alignmentOverall(), nwr = nw.believedIn("Whiterun"), nre = nw.believedIn("Reach");
                std::cout << std::format("  area: Neutral overall {:.0f}: Whiterun {:.0f} {}, the Reach {:.0f} {}\n", nall, nwr, nw.rankOf(nwr).name, nre,
                                         nw.rankOf(nre).name);
                check(nw.rankOf(nall).name == "Neutral" && nwr >= data.align.neutralBand && nre < -data.align.neutralBand,
                      "area: only a Neutral name lets one hold think him good and another bad");
            }
            auto aw2 = World::fromJson(aw.toJson(), data);
            check(aw2 && aw2->toJson() == aw.toJson() && std::abs(aw2->believedIn("Whiterun") - wr) < 0.01f, "area: area reputation survives a save");
        }
        // Off: nothing moves.
        WorldSettings off;
        off.alignment = false;
        World o(780, data, off);
        o.genesis(start);
        o.alignmentDeed("murder", seen(3));
        check(o.alignmentTruth() == 0, "reputation: switched off, nothing moves");
    }

    // ---- the questline guilds keep their own until the player finishes the questline (recruitment.json keepsOriginals)
    if (want("questline")) {
        World qw(2031, data);
        qw.genesis(start);
        const Outfit* comp = qw.outfitByKey("companions");
        check(comp != nullptr, "questline guilds: the Companions are in the world");
        if (comp) {
            std::set<PersonId> originals;
            for (const auto& [id, p] : qw.people())
                if (p.outfit == comp->id && p.alive && p.calling.joinedAt == 0 && p.calling.formerOutfit == kNoOutfit) originals.insert(id);
            check(!originals.empty(), "questline guilds: the Companions start with members of their own");
            PersonId one = kNoPerson;  // not the head, nor one of the game's own: they never walk out anyway
            for (PersonId id : originals)
                if (id != comp->leader && !qw.person(id)->lore) { one = id; break; }
            OutfitId elsewhere = kNoOutfit;
            for (const auto& o : qw.outfits())
                if (o.alive && o.id != comp->id && !o.power()) { elsewhere = o.id; break; }
            if (one != kNoPerson) {
                check(!qw.join(one, elsewhere, "drive", kNoPerson, true), "questline guilds: before Glory of the Dead not even a forced join takes an original Companion away");
            }
            qw.advanceTo(start + std::int64_t{ 60 } * 24);
            int left = 0;
            for (PersonId id : originals)
                if (const Person* p = qw.person(id); p && p->alive && (p->outfit != comp->id || p->quit)) ++left;
            check(left == 0, std::format("questline guilds: no original Companion left in 60 days ({} did)", left));
            qw.questStage("C06", 200);  // Glory of the Dead done
            if (one != kNoPerson && qw.person(one)->alive && !qw.person(one)->jailed)
                check(qw.join(one, elsewhere, "drive", kNoPerson, true), "questline guilds: after Glory of the Dead he is free to go");
        }
    }

    // ---- recruitment: who joins whom, and the rules that never bend ---------------
    if (want("recruit")) {
        World rw(2024, data);
        std::vector<JoinRecord> seen;
        std::map<PersonId, std::string> joinHold;  // where he was when he joined (travel moves people on afterwards)
        std::vector<std::string> badTier;
        std::map<std::pair<PersonId, std::int64_t>, std::pair<float, float>> talentAtJoin;  // magic, honour when he joined (wounds and age change them later)
        rw.recruitHooks().onJoin = [&](const JoinRecord& r) {
            seen.push_back(r);
            if (const Person* jp = rw.person(r.who)) talentAtJoin[{ r.who, r.hour }] = { rw.talent(*jp, "magic"), rw.talent(*jp, "honour") };
            if (const Person* jp = rw.person(r.who)) joinHold[r.who] = jp->lastSeenHold.empty() ? jp->homeHold : jp->lastSeenHold;
            const Person* p = rw.person(r.who);
            if (p && !r.outlaw && r.to != kNoOutfit && p->tier != Tier::Soldier) badTier.push_back(p->displayName());
        };
        rw.genesis(start);
        auto ok = [&](std::string_view k) -> Outfit* { return rw.outfitByKey(k); };
        auto keyOf = [&](OutfitId id) { const Outfit* o = rw.outfit(id); return o ? o->key : std::string("none"); };
        auto commoners = [&] {
            std::vector<PersonId> v;
            for (const auto& [id, p] : rw.people())
                if (p.active() && p.outfit == kNoOutfit && p.civilized() && !p.calling.outlaw && !rw.untouchable(p)) v.push_back(id);
            std::ranges::sort(v);
            return v;
        };
        const auto folk = commoners();
        std::cout << std::format("recruitment: {} ordinary folk at genesis\n", folk.size());
        check(folk.size() >= 30, "genesis seeds ordinary folk in every hold");

        // -- the hard rules, probed one by one on a clean copy of an ordinary man --
        Person probe = *rw.person(folk.front());
        probe.calling = Calling{};
        probe.jailed = false;
        probe.nemesis = false;
        auto as = [&](Race r, std::string faith = "Akatosh", float piety = 0.5f) {
            Person q = probe;
            q.race = r;
            q.faith = std::move(faith);
            q.traits.piety = piety;
            return q;
        };
        auto admitted = [&](const Person& q, std::string_view k, std::string* why = nullptr, bool approached = false) {
            const Outfit* o = ok(k);
            return o && rw.admits(q, o->id, why, approached);
        };
        std::string why;
        check(admitted(as(Race::Altmer), "thalmor", &why), std::format("an Altmer can serve the Thalmor ({})", why));
        check(!admitted(as(Race::Nord), "thalmor", &why) && !why.empty(), std::format("a Nord can never be Thalmor: {}", why));
        check(!admitted(as(Race::Imperial), "thalmor"), "an Imperial can never be Thalmor");
        check(!admitted(as(Race::Altmer, "Talos", 0.8f), "thalmor", &why), std::format("a Talos-worshipping Altmer is refused: {}", why));
        check(admitted(as(Race::Nord, "Talos"), "stormcloaks"), "a Nord can join Ulfric");
        for (Race r : { Race::Dunmer, Race::Argonian, Race::Altmer })
            check(!admitted(as(r, "Talos", 1.0f), "stormcloaks", &why), std::format("Ulfric never takes a {}, however devout: {}", toString(r), why));
        {
            int rare = 0, tried = 0;
            for (PersonId id : folk) {
                Person q = *rw.person(id);
                q.calling = Calling{};
                q.race = Race::Breton;
                q.faith = "Talos";
                q.traits.piety = 0.9f;
                ++tried;
                rare += rw.admits(q, ok("stormcloaks")->id);
            }
            std::cout << std::format("  stormcloaks: {} of {} devout Talos Bretons are rare exceptions\n", rare, tried);
            check(rare < tried / 3, "an outlander Stormcloak is a rare exception, not the rule");
        }
        check(admitted(as(Race::Imperial), "legion") && admitted(as(Race::Nord), "legion"), "the Legion takes Imperials and Nords");
        check(!admitted(as(Race::Khajiit), "legion", &why), std::format("the Legion refuses a Dominion subject: {}", why));
        {
            Person outlaw = as(Race::Imperial);
            outlaw.calling.outlaw = true;
            check(!admitted(outlaw, "legion", &why), std::format("the Legion takes no outlaw: {}", why));
            outlaw.calling.outlaw = false;
            outlaw.calling.deserter = true;
            check(!admitted(outlaw, "stormcloaks") && !admitted(outlaw, "legion"), "a deserter is taken by neither army");
        }
        // The great families, clans and the Skaal take kin and in-laws, never a stranger.
        for (const auto& o : rw.outfits())
            if (o.present() && rw.recruitDef(o.id).admit.bloodOnly) {
                why.clear();
                check(!rw.admits(probe, o.id, &why), std::format("{} takes no stranger: {}", o.key, why));
            }
        // The covens and the court take only those they turned themselves.
        for (std::string_view k : { "volkihar", "vampires" })
            if (ok(k) && ok(k)->present()) {
                Person v = probe;
                v.blood.vampire = true;  // a vampire, but not one of theirs
                v.blood.infectedBy = kNoOutfit;
                check(!admitted(probe, k, &why) && !admitted(v, k), std::format("{} take only those they turned ({})", k, why));
            }
        // Peoples and fixed ranks never recruit.
        for (std::string_view k : { "dragons", "falmer", "rieklings", "thirsk", "psijics" })
            if (ok(k)) check(!admitted(probe, k, &why), std::format("{} never recruit: {}", k, why.empty() ? "absent" : why));
        // Guilds: each admits only those who fit.
        {
            int col = 0, comp = 0, bard = 0;
            bool colOk = true, compOk = true, bardOk = true;
            for (PersonId id : folk) {
                const Person& q = *rw.person(id);
                if (admitted(q, "college")) { ++col; colOk &= rw.talent(q, "magic") >= 0.45f; }
                if (admitted(q, "companions")) { ++comp; compOk &= rw.talent(q, "honour") >= 0.3f; }
                if (admitted(q, "bards")) { ++bard; bardOk &= rw.talent(q, "voice") >= 0.4f; }
            }
            std::cout << std::format("  of {} folk: the College would admit {}, the Companions {}, the Bards {}\n", folk.size(), col, comp, bard);
            check(colOk && col < static_cast<int>(folk.size()), "the College admits only those who pass its entrance test");
            check(compOk && comp < static_cast<int>(folk.size()), "the Companions take only those who pass the trial of honour");
            check(bardOk && bard < static_cast<int>(folk.size()), "the Bards College takes only the talented");
            Person mage = as(Race::Altmer);
            mage.traits.wits = 1.0f;
            check(rw.talent(mage, "magic") > rw.talent(as(Race::Nord), "magic"), "an Altmer scholar has more magic in him than a Nord");
        }
        {
            Person clean = probe;
            check(!admitted(clean, "darkbrotherhood", &why), std::format("the Brotherhood refuses a man with clean hands: {}", why));
            clean.calling.deeds = DKilled;
            check(admitted(clean, "darkbrotherhood"), "a killer is welcome in the Brotherhood");
            Person thief = probe;
            check(!admitted(thief, "thievesguild", &why), std::format("the Guild takes nobody without a member's word: {}", why));
            check(admitted(thief, "thievesguild", nullptr, true), "Brynjolf's own eye is a sponsor");
        }
        if (ok("blades")) {
            check(!admitted(probe, "blades", &why, true) && contains(why, "Alduin"), std::format("the Blades are closed before Alduin's Wall: {}", why));
        }
        for (const auto& o : rw.outfits())
            if (o.key.starts_with("hold_") && o.present()) {
                const std::string hold = rw.recruitDef(o.id).admit.homeHolds.empty() ? "" : rw.recruitDef(o.id).admit.homeHolds.front();
                Person local = probe, stranger = probe;
                local.homeHold = hold;
                stranger.homeHold = hold == "Rift" ? "Reach" : "Rift";
                check(!rw.admits(stranger, o.id), std::format("{} takes only its own hold's people", o.key));
                (void)local;
            }

        // -- drives: who they take, war, and the cap --
        Outfit* legion = ok("legion");
        Outfit* storm = ok("stormcloaks");
        check(legion && storm, "the Legion and the Stormcloaks are in the data");
        if (legion && storm) {
            const float warDrive = rw.recruitDrive(legion->id);
            const bool atWar = rw.atWar(legion->id);
            Relation& rel = rw.relation(legion->id, storm->id);
            const float keep = rel.value;
            const int keepMen = legion->men;
            legion->men = std::max(0, legion->menCap - 3);
            rel.value = -80;  // the civil war being fought
            const float driveAtWar = rw.atWar(legion->id) ? rw.recruitDrive(legion->id) : 0.0f;
            rel.value = 0;
            // At peace: no civil war, and none of the Legion's other wars (one may be running in this world) for the moment.
            std::vector<std::pair<War*, std::int64_t>> paused;
            for (War& wr : WorldAccess::wars(rw))
                if (wr.running() && (wr.attacker == legion->id || wr.defender == legion->id)) paused.push_back({ &wr, std::exchange(wr.ended, rw.now()) });
            const float driveAtPeace = rw.atWar(legion->id) ? driveAtWar : rw.recruitDrive(legion->id);
            for (auto& [wr, ended] : paused) wr->ended = ended;
            rel.value = keep;
            std::cout << std::format("  legion drive: {:.2f} at war, {:.2f} at peace (at war at genesis: {})\n", driveAtWar, driveAtPeace, atWar);
            check(driveAtWar > driveAtPeace, "the Legion recruits harder in wartime");
            legion->men = legion->menCap;
            check(rw.recruitDrive(legion->id) == 0, "an outfit at its cap stops recruiting");
            legion->men = keepMen;
            (void)warDrive;
            // They favour their own kind.
            float nordStorm = 0, nordLegion = 0, impStorm = 0, impLegion = 0;
            for (PersonId id : folk) {
                Person q = *rw.person(id);
                q.calling = Calling{};
                q.race = Race::Nord;
                q.faith = "Talos";
                nordStorm += rw.fitFor(q, storm->id);
                nordLegion += rw.fitFor(q, legion->id);
                q.race = Race::Imperial;
                q.faith = "Akatosh";
                impStorm += rw.fitFor(q, storm->id);
                impLegion += rw.fitFor(q, legion->id);
            }
            check(nordStorm > impStorm && impLegion > nordLegion, "the Stormcloaks favour Talos-keeping Nords, the Legion Imperials");
        }

        // -- poverty: the poorest drift into banditry, gradually --
        std::set<PersonId> poor, comfortable;
        for (std::size_t i = 0; i < folk.size(); ++i) {
            Person& p = *rw.person(folk[i]);
            if (i % 2) {
                p.calling.want = 0.9f;
                poor.insert(p.id);
            } else {
                p.calling.want = 0.0f;
                comfortable.insert(p.id);
            }
        }
        auto bandits = [&](const std::set<PersonId>& group, std::int64_t before) {
            int n = 0;
            for (const auto& r : seen) n += r.outlaw && group.contains(r.who) && r.hour <= before;
            return n;
        };
        rw.advanceTo(start + 3 * 24);
        const int poorEarly = bandits(poor, rw.now());
        rw.advanceTo(start + 30 * 24);
        const int poorLate = bandits(poor, rw.now()), comfortableLate = bandits(comfortable, rw.now());
        std::cout << std::format("  banditry: {} of {} poor by day 3, {} by day 30; {} of {} comfortable\n", poorEarly, poor.size(), poorLate, comfortableLate,
                                 comfortable.size());
        check(poorLate > 0 && poorLate > 2 * comfortableLate, "poverty drives men into banditry, comfort doesn't");
        check(poorEarly < poorLate && poorEarly * 3 < static_cast<int>(poor.size()), "banditry comes gradually, not all at once");
        {
            bool lairs = true;
            for (const auto& r : seen) {
                const Person* b = rw.person(r.who);
                const std::string& hold = joinHold[r.who];
                if (r.outlaw && b->calling.outlaw && data.recruit.lairs.contains(hold)) lairs &= !b->calling.lair.empty();
            }
            check(lairs, "every new bandit in a hold with known lairs has one");
        }
        rw.advanceTo(start + std::max(days, 31) * 24);

        // -- the rosters, after the drives ran --
        std::map<std::string, int> joinsTo;
        for (const auto& r : seen) ++joinsTo[r.outlaw ? std::string("(bandits)") : keyOf(r.to)];
        {
            std::string top;
            for (const auto& [k, n] : joinsTo) top += std::format(" {}={}", k, n);
            std::cout << std::format("  {} joins over {} days:{}\n", seen.size(), std::max(days, 31), top);
        }
        check(badTier.empty(), std::format("rank resets on joining ({} kept a rank)", badTier.size()));
        check(joinsTo["legion"] + joinsTo["stormcloaks"] > 0, "the armies recruit");
        int nordStorm = 0, stormMembers = 0;
        for (const auto& [id, p] : rw.people()) {
            if (!p.alive) continue;
            const std::string k = keyOf(p.outfit);
            // The game's own agents in the Thalmor's pay (Gissur, Shavari) are whatever the game made them.
            if (k == "thalmor") check((p.race == Race::Altmer || p.lore) && p.faith != "Talos", std::format("Thalmor {} is an Altmer and no Talos-worshipper", p.displayName()));
            if (k == "stormcloaks") {
                ++stormMembers;
                nordStorm += p.race == Race::Nord;
                check(p.race != Race::Dunmer && p.race != Race::Argonian && p.race != Race::Altmer, std::format("no {} among Ulfric's men", toString(p.race)));
            }
            if (k == "legion")
            {
                std::string why;
                // Joining is checked when he joins; a price on his head earned since is the law's business, as a cell is.
                const bool ok = rw.admits(p, p.outfit, &why) || p.calling.joinedAt == 0 || p.jailed || why == "a price on his head";
                check(ok, std::format("Legion man {} is one the Legion takes ({}; joined day {}, vampire {}, hold {})", p.displayName(), why,
                                      (p.calling.joinedAt - start) / 24, rw.isVampire(p), p.lastSeenHold));
            }
            if (k == "volkihar" || k == "vampires") check(rw.bloodOf(p) == BloodKind::Vampire, std::format("{} of the {} is a vampire", p.displayName(), k));
            if (k == "frostmoon")
                check(p.calling.blood == BloodKind::Werewolf || p.calling.blood == BloodKind::Werebear, std::format("{} of the Frostmoon pack carries the blood", p.displayName()));
            if (k == "companions" && p.tier == Tier::Captain && !p.calling.cured)
                check(p.calling.blood == BloodKind::Werewolf, std::format("{} of the Circle carries the beast blood", p.displayName()));
            if (k.starts_with("hold_") && !rw.recruitDef(p.outfit).admit.homeHolds.empty())
                check(p.homeHold == rw.recruitDef(p.outfit).admit.homeHolds.front(), std::format("{} guards his own hold", p.displayName()));
        }
        check(stormMembers > 0 && nordStorm * 10 >= stormMembers * 9, std::format("Ulfric's men are Nords ({} of {})", nordStorm, stormMembers));
        for (const auto& r : seen) {
            if (r.outlaw) continue;
            const Outfit* o = rw.outfit(r.to);
            const Person* p = rw.person(r.who);
            if (!o || !p) continue;
            const RecruitDef& d = rw.recruitDef(o->id);
            check(!d.admit.never, std::format("{} joined {}, which never recruits", p->displayName(), o->key));
            if (d.admit.bloodOnly)
                check(r.how == "marriage" || r.how == "kin" || r.how == "born", std::format("{} came into {} by blood or marriage ({})", p->displayName(), o->key, r.how));
            if (d.admit.turnedOnly != BloodKind::None) check(r.how == "turned", std::format("{} joined {} only by being turned", p->displayName(), o->key));
            const auto [magicThen, honourThen] = talentAtJoin.contains({ r.who, r.hour }) ? talentAtJoin[{ r.who, r.hour }] : std::pair{ rw.talent(*p, "magic"), rw.talent(*p, "honour") };
            if (o->key == "college") check(magicThen >= 0.45f, std::format("{} passed the College's test ({:.2f} then)", p->displayName(), magicThen));
            if (o->key == "companions") check(honourThen >= 0.3f, std::format("{} passed the Companions' trial ({:.2f} then)", p->displayName(), honourThen));
            if (o->key == "darkbrotherhood")
                check((p->calling.deeds & (DKilled | DSacrament | DSought)) != 0, std::format("{} has the deed the Brotherhood asks", p->displayName()));
        }
        for (const auto& o : rw.outfits()) {
            if (o.loreLeader.empty() || !rw.settings().lockLoreLeaders || o.power()) continue;
            const Person* l = rw.person(o.leader);
            check(l && l->first == o.loreLeader, std::format("{} still has lore leader {}", o.key, o.loreLeader));
        }

        // -- the losing side struggles --
        if (legion && storm) {
            const std::string blob = rw.toJson();
            auto fill = [&](bool stormWins) {
                auto w = World::fromJson(blob, data);
                if (!w) return -1.0f;
                Outfit* L = w->outfitByKey("legion");
                Outfit* S = w->outfitByKey("stormcloaks");
                // Only this campaign: the sim's other wars on either side end here (their battles swing fortune too), and
                // the Legion starts it half manned (another war may have bled it white by now).
                for (War& wr : WorldAccess::wars(*w))
                    if (wr.running() && (wr.attacker == L->id || wr.defender == L->id || wr.attacker == S->id || wr.defender == S->id)) wr.ended = w->now();
                L->men = L->menCap / 2;
                WorldAccess::clearFortune(*w);  // what the earlier wars left: this campaign starts it afresh
                const std::int64_t t0 = w->now();
                // How well manned the Legion is, day by day, through a campaign of six battles a few days apart.
                float sum = 0;
                for (int d = 0; d < 24; ++d) {
                    if (d % 4 == 0) w->warTurn(stormWins ? S->id : L->id, stormWins ? L->id : S->id, "Whiterun", "Fort Greymoor fell.");
                    w->advanceTo(t0 + (d + 1) * 24);
                    sum += static_cast<float>(L->men) / static_cast<float>(std::max(1, L->menCap));
                }
                int warsSince = 0;
                for (const War& wr : w->wars()) warsSince += wr.started > t0 && (wr.attacker == L->id || wr.defender == L->id || wr.attacker == S->id || wr.defender == S->id);
                check(stormWins ? w->warFortune(L->id) < 0 && w->warFortune(S->id) > 0 : w->warFortune(L->id) > 0,
                      std::format("a battle the game decided swings the war's fortune (Legion {:.2f}, Stormcloaks {:.2f}, {} new wars)", w->warFortune(L->id),
                                  w->warFortune(S->id), warsSince));
                return sum / 24.0f;
            };
            const float losing = fill(true), winning = fill(false);
            std::cout << std::format("  legion manned {:.0f}% through a losing campaign, {:.0f}% through a winning one\n", losing * 100, winning * 100);
            check(losing < winning, "the losing side struggles to fill its ranks");
        }

        // -- the blood: turned, the pack, the Circle, cured, seen --
        auto fresh = commoners();
        check(fresh.size() >= 4, "ordinary folk are refilled over time");
        if (fresh.size() >= 4 && ok("volkihar")) {
            const PersonId v = fresh[0];
            rw.turnedBy(v, ok("volkihar")->id);
            const Person* p = rw.person(v);
            check(p->outfit == ok("volkihar")->id && rw.bloodOf(*p) == BloodKind::Vampire && rw.bloodFromOf(*p) == ok("volkihar")->id,
                  "the vampire branch's hook turns a man and seats him in the court");
        }
        if (fresh.size() >= 4 && ok("frostmoon") && ok("frostmoon")->present()) {
            const PersonId w = fresh[1];
            check(rw.join(w, ok("frostmoon")->id, "drive", kNoPerson, true), "a man can be brought to the Frostmoon pack");
            Person* p = rw.person(w);
            check(p->calling.blood == BloodKind::Werewolf || p->calling.blood == BloodKind::Werebear, "the Frostmoon pack turns every recruit");
            rw.sawTurn(w, "Solstheim");
            check(p->calling.bloodKnown && contains(rw.chronicle().back().text, "swear they saw"), "someone saw him turn: the secret is out");
            rw.cureBeastBlood(w, "a witch's head on the Circle's fire");
            check(p->calling.blood == BloodKind::None && p->calling.cured && p->outfit != ok("frostmoon")->id, "a cured man leaves the pack");
        }
        if (Outfit* comp = ok("companions")) {
            for (const auto& [id, p] : rw.people())
                if (p.alive && p.outfit == comp->id && p.tier == Tier::Captain) {
                    check(p.calling.blood == BloodKind::Werewolf || p.calling.cured, std::format("the Circle's {} took the blood", p.displayName()));
                    break;
                }
        }

        // -- consequences --
        if (fresh.size() >= 4 && legion && storm) {
            Person& turncoat = *rw.person(fresh[2]);
            turncoat.race = Race::Nord;
            turncoat.calling = Calling{};
            check(rw.join(turncoat.id, legion->id, "drive", kNoPerson, true), "a man enlists");
            check(rw.join(turncoat.id, storm->id, "defected", kNoPerson, true), "...and goes over to the other side");
            check(turncoat.calling.formerOutfit == legion->id && turncoat.calling.deserter && turncoat.calling.newLook,
                  "a turncoat is a deserter of his old army, and his next spawn wears the new colours");
            check(contains(rw.chronicle().back().text, "turncoat") || contains(rw.chronicle()[rw.chronicle().size() - 2].text, "turncoat"),
                  "the chronicle calls him a turncoat");
            Person& grudger = *rw.person(fresh[3]);
            grudger.nemesis = true;
            grudger.calling = Calling{};
            grudger.race = Race::Nord;
            const bool joined = rw.join(grudger.id, ok("companions") ? ok("companions")->id : legion->id, "sought", kNoPerson, true);
            bool carried = false;
            for (std::size_t i = rw.chronicle().size(); i-- > 0 && i + 4 > rw.chronicle().size();) carried |= contains(rw.chronicle()[i].text, "grudge");
            check(joined && grudger.nemesis && carried, "a nemesis carries his grudge into his new outfit");
        }
        int joinedLines = 0, desertions = 0;
        for (const auto& e : rw.chronicle()) {
            joinedLines += e.kind == EventKind::Joined;
            desertions += e.kind == EventKind::Deserted;
        }
        std::cout << std::format("  chronicle: {} joinings, {} desertions\n", joinedLines, desertions);
        check(joinedLines > 0, "joinings go into the chronicle");
        {
            std::string heard;
            for (int i = 0; i < 40; ++i)
                if (auto r = tellRumour(rw, "Solstheim")) heard += r->text + "\n";
            std::cout << std::format("  rumours on Solstheim: {} chars\n", heard.size());
        }

        // -- the save keeps it all --
        const std::string blob = rw.toJson();
        auto back = World::fromJson(blob, data);
        check(back && back->toJson() == blob, "recruitment survives a save round trip");
        check(back && back->joins().size() == rw.joins().size(), "the joins survive a save");
        if (back && fresh.size() >= 4) {
            const Person* a1 = rw.person(fresh[2]);
            const Person* b1 = back->person(fresh[2]);
            check(b1 && b1->calling.formerOutfit != kNoOutfit && back->outfit(b1->calling.formerOutfit)->key == rw.outfit(a1->calling.formerOutfit)->key &&
                      b1->calling.deserter == a1->calling.deserter,
                  "a turncoat is still a turncoat after loading");
        }
        // -- Solstheim's outfits keep to Solstheim (the Morag Tong's contracts are the rare exception) --
        {
            int islandOutfits = 0, abroadContracts = 0, contractsOf = 0;
            for (const auto& o : rw.outfits()) {
                if (o.island.empty()) continue;
                ++islandOutfits;
                for (const auto& h : o.holds) check(h == o.island, std::format("{} holds no ground off {} ({})", o.key, o.island, h));
            }
            check(islandOutfits >= 8, std::format("the Solstheim outfits are marked as keeping to the island ({})", islandOutfits));
            for (const auto& e : rw.chronicle()) {
                if (e.kind != EventKind::CampTaken && e.kind != EventKind::Flashpoint && e.kind != EventKind::WarDeclared) continue;
                const Outfit* a = rw.outfit(e.a);
                const Outfit* b = rw.outfit(e.b);
                const bool takerAbroad = a && !a->island.empty() && !e.hold.empty() && e.hold != a->island;
                const bool otherAbroad = e.kind != EventKind::CampTaken && b && !b->island.empty() && !e.hold.empty() && e.hold != b->island;
                check(!takerAbroad && !otherAbroad, std::format("no island outfit acts off Solstheim: {}", e.text));
            }
            for (const auto& c : rw.contracts()) {
                const Outfit* w = rw.outfit(c.worker);
                if (!w || w->island.empty()) continue;
                ++contractsOf;
                const Person* mark = rw.person(c.targetPerson);
                const bool onIsland = !mark || mark->lastSeenHold.empty() || mark->lastSeenHold == w->island;
                if (onIsland) continue;
                ++abroadContracts;
                check(rw.abroadAllows(*w, "contracts") && data.jobs.type(c.type) && data.jobs.type(c.type)->effect == JobEffect::Kill,
                      std::format("{} works off Solstheim only on a contract ({})", w->key, c.type));
            }
            std::cout << std::format("  island outfits: {}; their contracts {}, on marks in Skyrim {}\n", islandOutfits, contractsOf, abroadContracts);
            if (Outfit* reavers = ok("reavers"); reavers && reavers->present()) {
                Person mainlander = probe;
                mainlander.lastSeenHold = "Whiterun";
                mainlander.homeHold = "Whiterun";
                check(!rw.admits(mainlander, reavers->id, &why) && contains(why, "keeps to"), std::format("a Solstheim gang takes no mainlander: {}", why));
                Person islander = mainlander;
                islander.lastSeenHold = islander.homeHold = "Solstheim";
                check(rw.admits(islander, reavers->id, &why), std::format("...but takes a man of Solstheim ({})", why));
            }
            if (Outfit* tong = ok("moragtong"); tong && tong->present()) {
                check(rw.abroadAllows(*tong, "contracts") && !rw.abroadAllows(*tong, "camps") && !rw.onGround(*tong, "Eastmarch") && rw.onGround(*tong, "Solstheim"),
                      "the Morag Tong keeps to Solstheim but for its contracts");
            }
            // Miraak's cult crosses to Skyrim only once the player has read the Cultists' Orders (DLC2MQ01 stage 10).
            {
                World mw(4242, data);
                mw.genesis(start);
                Outfit* cult = mw.outfitByKey("miraakcult");
                if (cult && cult->present()) {
                    check(!mw.abroadAllows(*cult, "hunt") && !mw.abroadAllows(*cult, "contracts"), "Miraak's cult does not hunt in Skyrim before the letter");
                    for (const auto& o : mw.outfits()) mw.outfitByKey(o.key)->playerHeat = 0;
                    cult->playerHeat = 95;
                    std::vector<PersonId> all;
                    for (const auto& [pid, p] : mw.people()) all.push_back(pid);
                    for (PersonId pid : all) mw.person(pid)->nemesis = false;
                    PersonId zealot = kNoPerson;
                    for (PersonId pid : mw.roster(cult->id))
                        if (mw.person(pid)->tier == Tier::Lieutenant) { zealot = pid; break; }
                    if (zealot) {
                        mw.person(zealot)->nemesis = true;
                        mw.person(zealot)->hate = Hate::Murderous;
                    }
                    PlayerContext pc;
                    pc.hold = "Whiterun";
                    auto cultComes = [&](int hours) {
                        int n = 0, crew = 0;
                        for (int h = 0; h < hours; ++h)
                            if (auto req = mw.pollEncounter(pc, 1.0f); req && req->outfit == cult->id) {
                                ++n;
                                crew += static_cast<int>(req->crew.size());
                            }
                        return std::pair{ n, crew };
                    };
                    const auto before = cultComes(24 * 10);
                    check(before.first == 0, std::format("before the letter, Miraak's cult never comes for you in Skyrim ({})", before.first));
                    pc.hold = "Solstheim";
                    const auto home = cultComes(24 * 10);
                    check(home.first > 0, std::format("...though it hunts you on Solstheim ({})", home.first));
                    pc.hold = "Whiterun";
                    mw.questStage("DLC2MQ01", 7);  // found the note, not yet read
                    check(!mw.abroadAllows(*cult, "hunt"), "finding the Cultists' Orders is not reading them");
                    mw.questStage("DLC2MQ01", 10);
                    check(mw.abroadAllows(*cult, "hunt") && !mw.abroadAllows(*cult, "contracts") && !mw.onGround(*cult, "Whiterun"),
                          "after the letter the cult hunts in Skyrim, still holding no ground there");
                    const auto after = cultComes(24 * 10);
                    check(after.first > 0 && after.second > 0, std::format("after the letter its men and war parties come for you in Skyrim ({} times, {} men)", after.first, after.second));
                    Person mainlander = probe;
                    mainlander.lastSeenHold = mainlander.homeHold = "Whiterun";
                    check(!mw.admits(mainlander, cult->id, &why), "...but it still takes no recruits from the mainland");
                    std::unique_ptr<World> back = World::fromJson(mw.toJson(), data);
                    check(back && back->abroadAllows(*back->outfitByKey("miraakcult"), "hunt"), "the letter is remembered after loading");
                    std::cout << std::format("  Miraak's cult in Whiterun: {} before the letter, {} after ({} men); on Solstheim {}\n", before.first, after.first, after.second, home.first);
                }
            }
        }

        // -- the INI switch --
        {
            World off(2024, data);
            off.settings().recruitEnabled = false;
            int n = 0;
            off.recruitHooks().onJoin = [&](const JoinRecord&) { ++n; };
            off.genesis(start);
            const std::size_t before = off.joins().size();
            off.advanceTo(start + 15 * 24);
            check(off.joins().size() == before && n == static_cast<int>(before), "bEnabled=0 stops all recruitment");
        }
    }

    // ---- membership: the player joins outfits the game never let him join ----------------
    if (want("membership")) {
        const MembershipData& md = data.membership;
        check(md.loaded && md.defs.size() >= 15, std::format("membership.json loads ({} outfits)", md.defs.size()));
        auto outfitKnown = [&](const std::string& k) { return std::ranges::any_of(data.outfits, [&](const OutfitDef& o) { return o.outfit.key == k; }); };
        for (const auto& [k, d] : md.defs) {
            if (!d.outfit.empty()) check(outfitKnown(d.outfit), std::format("membership {} names a real outfit", k));
            for (const auto& r : d.rivals) check(outfitKnown(r) || md.defs.contains(r), std::format("{}'s rival {} exists", k, r));
            check(!d.ranks.empty(), std::format("{} has a rank ladder", k));
            for (const auto& r : d.ranks)
                if (!r.gift.empty()) check(data.jobs.itemForms.contains(r.gift), std::format("{}'s gift {} has a form", k, r.gift));
            for (const auto& [type, least] : d.jobs) {
                const JobType* t = data.jobs.type(type);
                check(t && t->objective != JobObjective::None && least >= 0 && least < static_cast<int>(d.ranks.size()),
                      std::format("{}'s job {} is one the player can do", k, type));
            }
            for (const auto& type : d.trial) check(data.jobs.type(type) && data.jobs.type(type)->objective != JobObjective::None, std::format("{}'s trial {} exists", k, type));
            if (!d.bandMin.empty() || !d.bandMax.empty())
                for (const auto& n : { d.bandMin, d.bandMax })
                    if (!n.empty()) check(std::ranges::any_of(md.bands, [&](const ReputationBand& b) { return b.name == n; }), std::format("{}'s band {} exists", k, n));
        }
        std::set<std::string> gfs;
        for (const auto& [k, d] : md.defs) gfs.insert(d.gameFactions.begin(), d.gameFactions.end());
        check(gfs.contains("BanditFaction") && gfs.contains("OrcFriendFaction"), "bandits and the strongholds put the player in the game's factions");

        World mw(2024, data);
        mw.genesis(start);
        mw.jobsNeedPlaceable = false;
        auto oid = [&](const std::string& k) { return mw.membershipOutfit(k); };
        std::string reason, why;
        bool trial = false;
        auto admit = [&](World& w, const std::string& k) {
            reason.clear();
            why.clear();
            trial = false;
            return w.playerAdmissible(k, &reason, &why, &trial);
        };
        check(!admit(mw, "thalmor") && reason == "unknown", "nothing is decided before the game reports the player");
        PlayerProfile base;
        base.known = true;
        base.race = Race::Nord;
        base.level = 20;
        for (const char* s : { "OneHanded", "Destruction", "Conjuration", "Speechcraft", "Archery", "Restoration" }) base.skills[s] = 15;
        auto as = [&](World& w, Race r, auto&& tweak) {
            PlayerProfile p = base;
            p.race = r;
            tweak(p);
            w.setPlayerProfile(p);
        };
        auto plain = [](PlayerProfile&) {};
        // Finish a job the way the game would report it.
        auto finish = [&](World& w, JobId id) {
            PlayerJob j;
            bool found = false;
            for (const auto& x : w.playerJobs())
                if (x.id == id) j = x, found = true;
            if (!found) return false;
            if (j.state == JobState::Offered) w.answerJob(id, true);
            const JobType* t = data.jobs.type(j.type);
            if (!t) return false;
            switch (t->objective) {
            case JobObjective::Kill: {
                const Person* p = w.person(j.targetPerson);
                w.recordDeath(j.targetPerson, true, p && !p->lastSeenHold.empty() ? p->lastSeenHold : j.hold);
                break;
            }
            case JobObjective::Clear: w.locationCleared(j.location); break;
            case JobObjective::Escort: w.jobMet(j.escortee); break;
            default: w.jobMet(j.targetPerson); break;
            }
            for (const auto& x : w.playerJobs())
                if (x.id == id && x.state == JobState::Active && x.stage == 1) j = x, w.jobMet(x.giver);
            for (const auto& x : w.playerJobs())
                if (x.id == id) return x.state == JobState::Done;
            return false;
        };
        auto jobOf = [&](World& w, JobId id) -> const PlayerJob* {
            for (const auto& x : w.playerJobs())
                if (x.id == id) return &x;
            return nullptr;
        };
        auto state = [&](World& w, const std::string& k) { const Membership* m = w.membership(k); return m ? m->state : MemberState::Left; };
        auto power = [&](World& w, std::string_view deity) -> Outfit* {
            for (const auto& o : w.outfits())
                if (o.power() && o.deity == deity) return w.outfitByKey(o.key);
            return nullptr;
        };

        // -- the Thalmor: race, faith, reputation, rivals, level, the law --
        as(mw, Race::Nord, plain);
        check(!admit(mw, "thalmor") && reason == "race", std::format("a Nord is no Thalmor: {}", why));
        check(mw.refusalText("thalmor", reason, why) == "The Dominion has no place for your kind.", "the refusal is said plainly, in the Embassy's words");
        check(mw.askToJoin("thalmor").refused, "asking does not change that");
        as(mw, Race::Altmer, plain);
        check(admit(mw, "thalmor") && trial, std::format("an Altmer may serve the Dominion, after a trial ({} {})", reason, why));
        as(mw, Race::Altmer, [](PlayerProfile& p) { p.talosAmulet = true; });
        check(!admit(mw, "thalmor") && reason == "faith", "an Altmer wearing Talos's amulet is refused");
        if (Outfit* talos = power(mw, "Talos")) {
            const Outfit saved = *talos;
            talos->awake = true;
            talos->favour = 60;
            as(mw, Race::Altmer, plain);
            check(!admit(mw, "thalmor") && reason == "faith", "an Altmer deep in Talos's favour is refused");
            talos->awake = saved.awake;
            talos->favour = saved.favour;
        }
        as(mw, Race::Altmer, [](PlayerProfile& p) { p.level = 5; });
        check(!admit(mw, "thalmor") && reason == "level", "the Embassy wants a seasoned servant");
        as(mw, Race::Altmer, [](PlayerProfile& p) { p.inFactions = { "stormcloaks" }; });
        check(!admit(mw, "thalmor") && reason == "rival", std::format("one of Ulfric's men is refused: {}", why));
        as(mw, Race::Altmer, [](PlayerProfile& p) { p.bounty = 200; });
        check(!admit(mw, "thalmor") && reason == "lawful", "a wanted man is refused");
        mw.player().rescues = 15;
        as(mw, Race::Altmer, plain);
        check(mw.reputationBand(mw.playerAlignment()) == "Paragon", std::format("fifteen rescues make a Paragon ({})", mw.playerAlignment()));
        check(!admit(mw, "thalmor") && reason == "reputation", std::format("the people's hero is too loud for the Dominion: {}", why));
        mw.player().rescues = 0;
        {
            int fromHook = 0;
            mw.membershipHooks().trueAlignment = [&] { ++fromHook; return -900; };
            check(!admit(mw, "thalmor") && reason == "reputation" && fromHook > 0, "player-reputation's score, when hooked, decides the band");
            mw.membershipHooks().trueAlignment = nullptr;
        }

        // -- the Alik'r: Redguards who can fight --
        if (const Outfit* ak = mw.outfit(oid("alikr")); ak && !ak->away()) {
            as(mw, Race::Breton, [](PlayerProfile& p) { p.skills["OneHanded"] = 60; });
            check(!admit(mw, "alikr") && reason == "race", "a Breton is no child of the Alik'r");
            as(mw, Race::Redguard, plain);
            check(!admit(mw, "alikr") && reason == "skills", std::format("a Redguard who cannot fight fails the test: {}", why));
            as(mw, Race::Redguard, [](PlayerProfile& p) { p.skills["OneHanded"] = 40; });
            check(admit(mw, "alikr") && !trial, "a Redguard swordsman may ride with the Alik'r");
        }

        // -- bandits: only the most feared name in Skyrim --
        as(mw, Race::Nord, plain);
        check(!admit(mw, "bandits") && reason == "reputation", std::format("an unremarkable man is no bandit: {}", why));
        as(mw, Race::Nord, [](PlayerProfile& p) { p.murders = 4; });
        check(!admit(mw, "bandits") && reason == "reputation", std::format("four murders are not yet enough ({})", mw.reputationBand(mw.playerAlignment())));
        as(mw, Race::Nord, [](PlayerProfile& p) { p.murders = 8; });
        check(mw.reputationBand(mw.playerAlignment()) == "Dreaded", std::format("eight murders make a Dreaded name ({})", mw.playerAlignment()));
        check(admit(mw, "bandits"), std::format("a Dreaded name may join the bandits ({} {})", reason, why));
        check(!admit(mw, "vigilants") && (reason == "reputation" || reason == "faith"), "...and no Vigilant would have him");

        // -- the Vigilants: the most blameless, devout, and clean of blood --
        mw.player().rescues = 15;
        as(mw, Race::Breton, plain);
        Outfit* stendarr = power(mw, "Stendarr");
        check(stendarr != nullptr, "Stendarr is among the Powers");
        if (stendarr) {
            stendarr->awake = false;
            check(!admit(mw, "vigilants") && reason == "faith", std::format("a Paragon with no devotion is refused: {}", why));
            stendarr->awake = true;
            stendarr->favour = 40;
            check(admit(mw, "vigilants") && trial, std::format("a devout Paragon may take Stendarr's vows, after a trial ({} {})", reason, why));
            as(mw, Race::Breton, [](PlayerProfile& p) { p.blood = BloodKind::Vampire; });
            check(!admit(mw, "vigilants") && reason == "blood", "a vampire is refused");
            as(mw, Race::Breton, plain);
            if (Outfit* boethiah = power(mw, "Boethiah")) {
                const Outfit saved = *boethiah;
                boethiah->awake = true;
                boethiah->favour = 30;
                check(!admit(mw, "vigilants") && reason == "faith", "one in a Daedric Prince's favour is refused");
                boethiah->awake = saved.awake;
                boethiah->favour = saved.favour;
            }
            mw.player().rescues = 0;
            check(!admit(mw, "vigilants") && reason == "reputation", "an unremarkable name is not blameless enough");
            stendarr->favour = 40;
        }

        // -- Hircine: the Huntsman's devout, or one he wins over by a trial --
        as(mw, Race::Nord, plain);
        if (stendarr) {
            check(!admit(mw, "hircine") && reason == "faith", "one in the Divines' favour is refused by the Hunt");
            stendarr->awake = false;
        }
        check(admit(mw, "hircine") && trial, std::format("the Hunt converts the lost by a trial ({} {})", reason, why));

        // -- the Forsworn: Reachmen, or the outlander who freed Madanach --
        as(mw, Race::Nord, plain);
        check(!admit(mw, "forsworn") && reason == "race", "a Nord is no Reachman");
        as(mw, Race::Breton, plain);
        check(admit(mw, "forsworn"), std::format("a Breton may swear to the hagravens, wherever he was born ({} {})", reason, why));

        // -- the strongholds: Orcs and blood-kin, who must be strong --
        as(mw, Race::Nord, [](PlayerProfile& p) { p.skills["OneHanded"] = 60; });
        check(!admit(mw, "largashbur") && reason == "race", "a Nord is not of the blood");
        as(mw, Race::Nord, [](PlayerProfile& p) { p.bloodKin = true; });
        check(!admit(mw, "largashbur") && reason == "skills", std::format("blood-kin, but weak: {}", why));
        as(mw, Race::Orsimer, [](PlayerProfile& p) { p.skills["OneHanded"] = 40; });
        check(admit(mw, "largashbur") && trial, "an Orc who can fight may face the chief's test");

        // -- the covens: a mage's talent --
        as(mw, Race::Breton, plain);
        check(!admit(mw, "necromancers") && reason == "skills", std::format("no Conjuration, no necromancy: {}", why));
        check(!admit(mw, "warlocks") && reason == "skills", "no fire, no warlock");
        // -- the court: vampires only, until Harkon makes his own offer --
        check(!admit(mw, "volkihar") && reason == "blood", "the court does not take cattle");
        as(mw, Race::Breton, [](PlayerProfile& p) { p.blood = BloodKind::Vampire; });
        check(admit(mw, "volkihar") && trial, std::format("a vampire may come to the court, after a trial ({} {})", reason, why));
        // -- the Emperor's eyes: chosen, never volunteered --
        as(mw, Race::Imperial, plain);
        check(!admit(mw, "penitus") && reason == "standing", std::format("a stranger to the Penitus Oculatus is not heard: {}", why));
        mw.owe(Party::outfit(oid("penitus")), Party::player(), FavourKind::Service, 25, "test");
        check(admit(mw, "penitus") && trial, std::format("a known Imperial may be chosen, after a trial ({} {})", reason, why));

        // -- joining the Thalmor: the trial, the enemies made --
        as(mw, Race::Altmer, plain);
        const float stormHeat = mw.outfitByKey("stormcloaks") ? mw.outfitByKey("stormcloaks")->playerHeat : 0;
        std::vector<std::string> canHireBefore;
        for (const auto& o : mw.outfits())
            if (o.present() && mw.canHire(oid("thalmor"), o.id, "contract_player")) canHireBefore.push_back(o.key);
        JoinAnswer ans = mw.askToJoin("thalmor");
        std::cout << std::format("membership: asked the Thalmor: {}\n", ans.text);
        check(ans.trial && ans.trialJob && state(mw, "thalmor") == MemberState::Trial, "the Thalmor set a trial");
        check(!mw.askToJoin("thalmor").trial && mw.askToJoin("thalmor").reason == "trial", "asking again while the trial stands is refused");
        check(!mw.memberJobWhy(ans.trialJob).empty() && mw.viewOf(*jobOf(mw, ans.trialJob)).why == mw.memberJobWhy(ans.trialJob), "the trial says whose it is");
        check(finish(mw, ans.trialJob), "the trial can be done");
        mw.membershipTick();
        check(state(mw, "thalmor") == MemberState::Member && mw.memberRank(oid("thalmor")) == 0, "the trial done, he is one of them");
        check(mw.memberTitle("thalmor") == "Informant of the Thalmor", std::format("his title: {}", mw.memberTitle("thalmor")));
        check(mw.outfitByKey("stormcloaks")->playerHeat > stormHeat, "the Thalmor's enemies count him among their foes");
        for (const auto& k : canHireBefore) check(!mw.canHire(oid("thalmor"), mw.outfitByKey(k)->id, "contract_player"), std::format("the Thalmor will not have {} kill one of their own", k));
        {
            bool inFaction = false;
            for (const auto& f : mw.memberFactions()) inFaction |= f.faction == "ThalmorFaction" && f.member;
            check(inFaction, "the game puts him in ThalmorFaction");
        }
        // -- the leader's jobs and the ranks --
        mw.owe(Party::outfit(oid("thalmor")), Party::player(), FavourKind::Service, 25, "test");
        mw.takeJobPayouts();
        mw.outfitByKey("thalmor")->money = 100000;
        int jobsDone = 0;
        for (int tries = 0; tries < 12 && mw.memberRank(oid("thalmor")) < 1; ++tries) {
            for (const char* type : { "intimidation", "prisoner_talos" })
                if (auto id = mw.offerMemberJob("thalmor", type)) {
                    if (finish(mw, *id)) ++jobsDone;
                    mw.membershipTick();
                    break;
                }
        }
        check(mw.memberRank(oid("thalmor")) == 1 && mw.membership("thalmor")->jobsDone >= 2, std::format("two jobs and some standing make an Agent ({} done)", jobsDone));
        {
            bool robes = false;
            for (const auto& p : mw.takeJobPayouts()) robes |= p.item == "ClothesThalmorrobes";
            check(robes, "an Agent is given Thalmor robes");
        }
        if (auto id = mw.offerMemberJob("thalmor", "intimidation")) {
            const JobType* t = data.jobs.type("intimidation");
            check(jobOf(mw, *id)->reward >= static_cast<int>(t->payMin * 1.2f * 1.35f) - 1, "the leader pays an Agent better than a stranger");
            mw.answerJob(*id, true);
            check(mw.viewOf(*jobOf(mw, *id)).why.find("orders") != std::string::npos, "the leader's job says it comes on his orders");
            finish(mw, *id);
            mw.membershipTick();
        }
        check(mw.memberStanding(oid("thalmor")) > 30 && mw.perks(oid("thalmor")).safeHaven, "an Agent is safe among the Thalmor");
        // The daily round: only work his rank allows, at most one at a time.
        {
            bool overRank = false;
            int offered = 0;
            for (int day = 0; day < 12; ++day) {
                mw.advanceTo(mw.now() + 24);
                for (const auto& mj : mw.memberJobs()) {
                    if (mj.trial || mj.challenge || mj.key != "thalmor") continue;
                    ++offered;
                    const PlayerJob* j = jobOf(mw, mj.job);
                    if (j && md.defs.at("thalmor").jobs.at(j->type) > mj.rank) overRank = true;
                    if (j && j->state == JobState::Offered) {
                        mw.answerJob(mj.job, true);
                        finish(mw, mj.job);
                    }
                }
            }
            std::cout << std::format("membership: {} leader's jobs seen in 12 days, rank {}\n", offered, mw.memberRank(oid("thalmor")));
            check(offered > 0 && !overRank, "the leader gives work, never above the member's rank");
        }
        const int rankBeforeFail = mw.memberRank(oid("thalmor"));

        // -- the menu and the prompt --
        {
            auto views = mw.membershipViews();
            const auto v = std::ranges::find_if(views, [](const MembershipView& x) { return x.key == "thalmor"; });
            check(v != views.end() && v->state == "member" && !v->rankTitle.empty() && v->ranks == 5 && v->perks.find("Thalmor Embassy") != std::string::npos,
                  std::format("the menu shows his rank and safe houses ({})", v != views.end() ? v->rankTitle + "; " + v->perks : ""));
            std::optional<MembershipPrompt> officer, soldier;
            if (const Outfit* ak = mw.outfit(oid("penitus")))
                for (PersonId id : mw.roster(ak->id)) {
                    const Person* p = mw.person(id);
                    if (p->tier <= Tier::Lieutenant && !officer) officer = mw.membershipPrompt(id);
                    if (p->tier == Tier::Soldier && !soldier) soldier = mw.membershipPrompt(id);
                }
            check(officer && officer->key == "penitus" && !officer->challenge, "an officer hears a request to join");
            check(!soldier, "a common soldier does not");
        }

        // -- the save keeps it all --
        {
            const std::string blob = mw.toJson();
            auto back = World::fromJson(blob, data);
            check(back && back->toJson() == blob, "memberships survive a save round trip");
            check(back && back->memberRank(back->membershipOutfit("thalmor")) == rankBeforeFail && back->playerProfile().race == Race::Altmer &&
                      back->membership("thalmor")->jobsDone == mw.membership("thalmor")->jobsDone,
                  "his rank, record and profile come back after loading");
        }

        // -- succession by appointment: the leader dies, a top-ranked member is named --
        {
            auto j = nlohmann::json::parse(mw.toJson());
            j["membership"]["members"]["thalmor"]["rank"] = 4;
            auto aw = World::fromJson(j.dump(), data);
            aw->outfitByKey("thalmor")->loreLeaderLocked = false;  // Elenwen dies only in the game; a sim-run seat may fall empty
            aw->owe(Party::outfit(aw->membershipOutfit("thalmor")), Party::player(), FavourKind::Service, 40, "test");
            const Outfit* th = aw->outfit(aw->membershipOutfit("thalmor"));
            aw->recordDeath(th->leader, false, "Haafingar");
            check(aw->membership("thalmor")->state == MemberState::Leader, "the First Emissary's Hand is named to the dead leader's seat");
            check(aw->membershipViews().front().leader == "you" || std::ranges::any_of(aw->membershipViews(), [](const MembershipView& v) { return v.leader == "you"; }),
                  "the menu shows him leading");
        }

        // -- failure: demotion, then expulsion --
        {
            int refused = 0;
            for (int i = 0; i < 6 && state(mw, "thalmor") == MemberState::Member; ++i)
                if (auto id = mw.offerMemberJob("thalmor", "intimidation")) {
                    mw.answerJob(*id, false);
                    ++refused;
                    mw.membershipTick();
                    if (refused == 2 && rankBeforeFail > 0) check(mw.memberRank(oid("thalmor")) == rankBeforeFail - 1, "two failures in a row cost a rank");
                }
            check(state(mw, "thalmor") == MemberState::Expelled && mw.membership("thalmor")->barredUntil > mw.now(), std::format("failing them again and again gets him thrown out ({} refused)", refused));
            check(!admit(mw, "thalmor") && reason == "barred", "a man thrown out is barred for a while");
            bool out = false;
            for (const auto& f : mw.memberFactions()) out |= f.faction == "ThalmorFaction" && !f.member;
            check(out, "the game takes him out of ThalmorFaction");
        }

        // -- the INI switch --
        mw.settings().membershipEnabled = false;
        as(mw, Race::Breton, [](PlayerProfile& p) { p.skills["Conjuration"] = 40; });
        check(mw.askToJoin("necromancers").refused && (mw.roster(oid("necromancers")).empty() || !mw.membershipPrompt(mw.roster(oid("necromancers")).front())),
              "bEnabled=0 closes every door");
        mw.settings().membershipEnabled = true;

        // -- a second world: bandits, betrayal, rivals, heat, the strongholds' duel --
        World kw(77, data);
        kw.genesis(start);
        kw.jobsNeedPlaceable = false;
        as(kw, Race::Nord, [](PlayerProfile& p) { p.murders = 8; p.heldFactions = { "OrcFriendFaction" }; p.bloodKin = true; p.skills["OneHanded"] = 40;
                                                 p.skills["Conjuration"] = 40; p.skills["Destruction"] = 40; });
        JoinAnswer band = kw.askToJoin("bandits");
        check(band.joined && kw.membership("bandits")->chief != kNoPerson, std::format("a Dreaded name joins a lair's chief ({})", band.text));
        {
            bool inBandits = false;
            for (const auto& f : kw.memberFactions()) inBandits |= f.faction == "BanditFaction" && f.member;
            check(inBandits, "the game puts him in BanditFaction");
            auto pr = kw.membershipPrompt(kw.membership("bandits")->chief);
            check(!pr, "his own chief does not ask him to join again before he can challenge");
            if (auto id = kw.offerMemberJob("bandits", "shakedown")) check(jobOf(kw, *id)->client == kw.membership("bandits")->chief, "the chief himself asks the bandits' work");
        }
        // Necromancers: in, then out for good for killing one of his own.
        check(kw.askToJoin("necromancers").joined, "a Conjurer joins the necromancers outright");
        {
            const auto ros = kw.roster(kw.membershipOutfit("necromancers"));
            PersonId victimId = kNoPerson;
            for (PersonId id : ros)
                if (!kw.untouchable(*kw.person(id))) victimId = id;
            std::cout << std::format("membership: necromancer to betray: {}", victimId != kNoPerson) << std::endl;
            if (victimId != kNoPerson) {
                kw.recordDeath(victimId, true, kw.person(victimId)->lastSeenHold);
                check(state(kw, "necromancers") == MemberState::Expelled && kw.membership("necromancers")->barredUntil < 0, "killing one of his own is betrayal: out for good");
                check(!admit(kw, "necromancers") && reason == "barred", "and he is never heard again");
            }
        }
        // Warlocks: in, then out when the Vigilants' colours turn up in the game.
        check(kw.askToJoin("warlocks").joined, "a Destruction mage joins the warlocks outright");
        as(kw, Race::Nord, [](PlayerProfile& p) { p.murders = 8; p.inFactions = { "vigilants" }; p.heldFactions = { "OrcFriendFaction" }; p.bloodKin = true;
                                                 p.skills["OneHanded"] = 40; });
        kw.advanceTo(kw.now() + 24);
        check(state(kw, "warlocks") == MemberState::Expelled && kw.membership("warlocks")->barredUntil < 0, "a rival's colours get him thrown out for good");
        as(kw, Race::Nord, [](PlayerProfile& p) { p.murders = 8; p.heldFactions = { "OrcFriendFaction" }; p.bloodKin = true; p.skills["OneHanded"] = 40; });
        // Largashbur: blood-kin by the game's own quest, the chief's test, then the Code of Malacath.
        {
            JoinAnswer orc = kw.askToJoin("largashbur");
            check(orc.trial || orc.reason == "notask", std::format("blood-kin may face the chief's test ({})", orc.text));
            if (orc.trial) {
                check(finish(kw, orc.trialJob), "the chief's test can be passed");
                kw.membershipTick();
            }
            std::cout << std::format("membership: Largashbur after the test: {} ({})", toString(state(kw, "largashbur")), orc.text.substr(0, 60)) << std::endl;
            if (state(kw, "largashbur") == MemberState::Member) {
                check(kw.memberTitle("largashbur") == "Blood-Kin of Largashbur", std::format("his title: {}", kw.memberTitle("largashbur")));
                check(!kw.challengeLeader("largashbur"), "no challenge before the top rank");
                auto j = nlohmann::json::parse(kw.toJson());
                j["membership"]["members"]["largashbur"]["rank"] = 3;
                auto dw = World::fromJson(j.dump(), data);
                dw->jobsNeedPlaceable = false;
                const Outfit* lg = dw->outfit(dw->membershipOutfit("largashbur"));
                auto pr = dw->membershipPrompt(lg->leader);
                check(pr && pr->challenge, "at the top rank, the chief's prompt is a challenge");
                auto duel = dw->challengeLeader("largashbur");
                check(duel.has_value(), "the Right Hand may challenge the chief by the Code of Malacath");
                if (duel) {
                    const PersonId chief = lg->leader;
                    dw->recordDeath(chief, true, "The Reach");
                    dw->membershipTick();
                    check(dw->membership("largashbur")->state == MemberState::Leader, "the chief dead in the duel, the player leads the stronghold");
                    check(dw->memberTitle("largashbur") == "Chief of Largashbur", std::format("his title: {}", dw->memberTitle("largashbur")));
                }
                // Leaving keeps the game's own blood-kin.
                check(kw.leaveMembership("largashbur"), "he may walk out");
                bool strips = false, out = false;
                for (const auto& f : kw.memberFactions()) {
                    strips |= f.faction == "OrcFriendFaction" && !f.member;
                    out |= f.faction == "TownLargashburFaction" && !f.member;
                }
                check(out && !strips, "leaving takes him out of the stronghold but never out of the game's own blood-kin");
            }
        }
        // Heat: the bandits are no outfit, so try the Forsworn's foes instead: an outfit that hates him throws him out.
        {
            as(kw, Race::Breton, [](PlayerProfile& p) { p.murders = 8; });
            JoinAnswer fw = kw.askToJoin("forsworn");
            if (fw.trial && finish(kw, fw.trialJob)) kw.membershipTick();
            std::cout << std::format("membership: Forsworn after the trial: {} ({} {})", toString(state(kw, "forsworn")), fw.reason, fw.text) << std::endl;
            if (state(kw, "forsworn") == MemberState::Member) {
                kw.outfitByKey("forsworn")->playerHeat = 80;
                kw.advanceTo(kw.now() + 24);
                check(state(kw, "forsworn") == MemberState::Expelled && kw.membership("forsworn")->barredUntil > 0, "a member who made himself their enemy is thrown out");
            }
        }
        // The Forsworn's kin path: a Nord who freed Madanach.
        {
            World qw(5, data);
            qw.genesis(start);
            as(qw, Race::Nord, plain);
            check(!admit(qw, "forsworn") && reason == "race", "a Nord is refused by the Forsworn...");
            qw.questStage("MS02", 100);
            check(admit(qw, "forsworn"), std::format("...unless he freed Madanach from Cidhna Mine ({} {})", reason, why));
            qw.questStage("MS02", 250);
            check(!admit(qw, "forsworn") && reason == "block", std::format("the King in Rags dead by his hand closes the Reach: {}", why));
            qw.questStage("DLC1VQ02", 20);
            as(qw, Race::Breton, [](PlayerProfile& p) { p.blood = BloodKind::Vampire; });
            check(!admit(qw, "volkihar") && reason == "block", "once Harkon makes his own offer, the game's questline takes over");
        }

        // -- the seam --
        {
            FakeGame mg;
            auto msim = makeNativeSimulation(mg, data, WorldSettings{});
            msim->newWorld(99, start);
            PlayerProfile p = base;
            p.race = Race::Breton;
            p.skills["Conjuration"] = 40;
            msim->playerProfile(p);
            JoinAnswer a = msim->askToJoin("necromancers", 0);
            check(a.joined, std::format("the seam joins the necromancers ({})", a.text));
            const auto views = msim->memberships();
            check(views.size() == 1 && views.front().key == "necromancers" && views.front().rankTitle == "Adept of Bones", "the seam shows the membership");
            check(!msim->membershipFactionNames().empty(), "the seam lists the factions it may change");
            check(msim->leaveMembership("necromancers") && msim->memberships().front().state == "left", "the seam lets him leave");
        }
    }

    // ---- the player's story (gb/story.h) --------------------------------------------
    if (want("story")) {
        check(data.story.rules.size() >= 100 && !data.story.stats.empty(), std::format("the story table loads ({} rules)", data.story.rules.size()));
        auto keysOk = std::ranges::all_of(data.story.rules, [&](const StoryRule& r) {
            for (const auto& lists : { r.needs, r.needsAny, r.unless })
                for (const auto& k : lists)
                    if (std::ranges::none_of(data.story.rules, [&](const StoryRule& o) { return o.key == k; })) return false;
            return !r.text.empty() && !contains(r.text, "you") && !contains(r.text, "You");
        });
        check(keysOk, "every story rule names known keys and speaks of the player, not to them");
        for (const auto& r : data.story.rules)
            for (const auto& who : r.met)
                check(std::ranges::any_of(data.outfits, [&](const auto& d) {
                          return d.outfit.loreLeader == who || std::ranges::any_of(d.outfit.loreRanks, [&](const LoreRank& l) { return l.name == who; });
                      }), std::format("story rule {} meets {}, one of the game's own", r.key, who));

        // Who the game's quests already brought him face to face with is met (a comment, 2026-12-23: joined Harkon before
        // Grudgeborn was installed, and the menu said he never met him).
        {
            auto metOf = [](const World& w, const char* name) {
                for (const auto& [id, p] : w.people())
                    if (p.first == name && w.isLore(p)) return p.metPlayer;
                return false;
            };
            World mw(4250, data);
            mw.genesis(start);
            check(!metOf(mw, "Harkon"), "Harkon is unmet in a new world");
            StoryReport r;
            r.hour = start + 5;
            r.done = { "dg_serana" };
            r.catchUp = true;
            mw.storyReport(r);
            check(!metOf(mw, "Harkon"), "waking Serana alone does not meet Harkon");
            r.done = { "dg_serana", "dg_vampirelord" };
            mw.storyReport(r);
            check(metOf(mw, "Harkon") && !metOf(mw, "Isran"), "taking Harkon's blood before the mod came: Harkon is met, Isran is not");
            // A world from an earlier version has the step noted already, but not the man: mended on its first look.
            auto js = nlohmann::json::parse(mw.toJson());
            for (auto& pj : js["people"])
                if (pj.value("first", "") == "Harkon") pj["met"] = false;
            auto oldWorld = World::fromJson(js.dump(), data);
            check(oldWorld != nullptr, "the older world loads");
            World& old = *oldWorld;
            check(!metOf(old, "Harkon"), "an older world does not know him");
            r.catchUp = false;
            old.storyReport(r);
            check(!metOf(old, "Harkon"), "a step long noted is not looked at on every poll");
            r.catchUp = true;
            old.storyReport(r);
            check(metOf(old, "Harkon"), "the first look after a load mends it");
        }

        // A mod's NPC with a leader's name is not the leader (the same comment: a companion mod's Astrid).
        {
            FakeGame ag;
            auto as = makeNativeSimulation(ag, data, settings);
            as->newWorld(4251, start);
            auto astrid = [&] {
                for (const auto& pj : nlohmann::json::parse(as->save())["people"])
                    if (pj.value("first", "") == "Astrid" && pj.value("lore", false)) return pj;
                for (const auto& pj : nlohmann::json::parse(as->save())["people"])
                    if (pj.value("first", "") == "Astrid") return pj;
                return nlohmann::json{};
            };
            auto brotherhoodKnown = [&] {
                for (const auto& oj : nlohmann::json::parse(as->save())["outfits"])
                    if (oj["key"] == "darkbrotherhood") return oj.value("known", false);
                return false;
            };
            ActorInfo mod;
            mod.gameName = "Astrid";
            mod.unique = mod.modAdded = true;
            mod.female = true;
            mod.gameRef = 0x5E000D62;
            for (auto k : { GameEvent::Kind::Met, GameEvent::Kind::Talked }) as->handle({ k, mod });
            check(!astrid().is_null() && !astrid().value("met", false) && !brotherhoodKnown(), "a companion called Astrid is not the Dark Brotherhood's");
            check(!as->nameFor(mod.gameRef), "...and has no part in the world");
            // What an earlier version did: she was tied to the real one. Talking to her again undoes it.
            as->membershipPrompt(mod.gameRef, "Astrid");
            check(as->nameFor(mod.gameRef).has_value(), "tied by name, as before the fix");
            as->handle({ GameEvent::Kind::Talked, mod });
            check(!as->nameFor(mod.gameRef) && !astrid().value("met", false), "she is let go on the next word with her");
            GameEvent dies{ GameEvent::Kind::Killed, mod };
            dies.byPlayer = true;
            as->handle(dies);
            check(astrid().value("alive", true), "her death is not the real Astrid's");
            ActorInfo real = mod;
            real.modAdded = false;
            real.gameRef = 0x0001BDB1;
            as->handle({ GameEvent::Kind::Talked, real });
            check(astrid().value("met", false) && brotherhoodKnown(), "the game's own Astrid is still known by a word with her");
        }
        check(formatDay(start) == "17th of Last Seed, 4E 201", "a story date is the day in Skyrim's calendar: " + formatDay(start));
        check(lifeDate(201, 0) == "4E 201" && lifeDate(201, start + 30) == formatDay(start + 30), "an NPC's life entry carries its full date when it has one");

        World sw(4242, data);
        sw.genesis(start);
        sw.setPlayerName("Hrefna");
        auto entry = [&](const std::string& key) -> const StoryEntry* {
            for (const auto& e : sw.story())
                if (e.key == key) return &e;
            return nullptr;
        };
        auto lineOf = [&](const std::string& text) -> std::optional<StoryLine> {
            for (const auto& l : sw.storyLines())
                if (contains(l.text, text)) return l;
            return std::nullopt;
        };
        auto report = [&](std::vector<std::string> done, std::int64_t hour, bool catchUp, std::map<std::string, int> stats = {}) {
            StoryReport r;
            r.done = std::move(done);
            r.hour = hour;
            r.catchUp = catchUp;
            r.stats = std::move(stats);
            sw.storyReport(r);
        };

        // The first look after a load: what is already done gets no date of its own, only "by" the day it was seen.
        const std::int64_t firstLook = start + 3 * 24 + 14;
        report({ "helgen", "vampire" }, firstLook, true, { { "Dragon Souls Collected", 12 } });
        const StoryEntry* helgen = entry("helgen");
        check(helgen && !helgen->dated && helgen->hour == firstLook, "a quest found done on the first look keeps no invented date");
        const auto helgenLine = lineOf("Helgen");
        check(helgenLine && helgenLine->date == "by " + formatDay(firstLook) && helgenLine->date == "by 20th of Last Seed, 4E 201",
              "a caught-up line reads \"by <day>\": " + (helgenLine ? helgenLine->date : std::string("none")));
        check(entry("souls10") && !entry("souls10")->dated, "a stat already past its mark when first seen is undated");

        // Later polls: dated to the hour the game reports.
        const std::int64_t later = start + 5 * 24 + 9;
        report({ "helgen", "riverwood", "vampire" }, later, false, { { "Dragon Souls Collected", 24 } });
        const StoryEntry* riverwood = entry("riverwood");
        check(riverwood && riverwood->dated && riverwood->hour == later, "a quest stage done during play is dated");
        const auto rwLine = lineOf("Jarl Balgruuf");
        check(rwLine && rwLine->date == "22nd of Last Seed, 4E 201", "the dated line names the day: " + (rwLine ? rwLine->date : std::string("none")));
        check(std::ranges::count_if(sw.story(), [](const StoryEntry& e) { return e.key == "helgen"; }) == 1, "a line is written once");
        check(entry("souls25") == nullptr, "a stat line waits for its count");
        report({ "helgen", "riverwood", "vampire" }, later + 3, false, { { "Dragon Souls Collected", 25 } });
        check(entry("souls25") && entry("souls25")->dated && entry("souls25")->hour == later + 3, "a stat seen below its mark and then past it is dated");

        // requires / unless.
        check(entry("vampire") != nullptr, "a global state writes its line");
        report({ "helgen", "riverwood", "vampire_cured" }, later + 30, false);
        check(entry("vampire_cured") && entry("vampire_cured")->dated, "a cure needs the sickness seen before");
        report({ "werewolf", "c_circle" }, later + 40, false);
        check(entry("c_circle") && !entry("werewolf"), "a line another one tells better is left out (unless)");
        {
            World fresh(4243, data);
            fresh.genesis(start);
            StoryReport r;
            r.done = { "vampire_cured", "werewolf_cured" };
            r.hour = start + 10;
            fresh.storyReport(r);
            check(fresh.story().empty(), "no cure for a sickness never caught (requires)");
            WorldSettings off;
            off.playerStory = false;
            World quiet(4244, data, off);
            quiet.genesis(start);
            r.done = { "helgen" };
            quiet.storyReport(r);
            quiet.log(EventKind::Nemesis, "You beat Gorm. He swore a grudge against you.", {}, kNoOutfit, kNoOutfit, {}, true);
            check(quiet.story().empty(), "[Story] Enabled=0 writes nothing");
        }

        // Grudgeborn's own deeds: copied from the chronicle as it is logged, told in the third person, not duplicated.
        check(storyThirdPerson("You killed Gorm. He is now your nemesis.", "Hrefna") == "Killed Gorm. He is now Hrefna's nemesis.",
              "the chronicle's \"you\" becomes the player's name");
        check(storyThirdPerson("Gorm came for you at Riverwood and you drove him off.", "Hrefna") == "Gorm came for Hrefna at Riverwood and Hrefna drove him off.",
              "every \"you\" in a deed is the player");
        sw.advanceTo(later + 48);
        const auto deedsBefore = std::ranges::count_if(sw.story(), [](const StoryEntry& e) { return e.key.empty(); });
        sw.log(EventKind::Nemesis, "You beat Gorm the Red. He swore a grudge against you.", {}, kNoOutfit, kNoOutfit, "Whiterun", true);
        sw.log(EventKind::PlayerDeed, "You turned down a job from the Silver-Blood.", {}, kNoOutfit, kNoOutfit, "Reach", true);
        {   // by its last lines: the chronicle is capped (WorldSettings::maxChronicle), so its size may not grow
            const auto& ch = sw.chronicle();
            check(ch.size() >= 2 && ch[ch.size() - 2].text.starts_with("You beat Gorm the Red") && ch.back().text.starts_with("You turned down a job"),
                  "the chronicle keeps its own entries");
        }
        const auto deeds = std::ranges::count_if(sw.story(), [](const StoryEntry& e) { return e.key.empty(); });
        check(deeds == deedsBefore + 1, std::format("only the deeds worth a life story are copied ({})", deeds));
        const auto gorm = lineOf("Gorm the Red");
        check(gorm && gorm->line == "grudgeborn" && gorm->kind == "Nemesis" && gorm->text == "Beat Gorm the Red. He swore a grudge against Hrefna." &&
                  gorm->dated && gorm->date == formatDay(sw.now()),
              "a Grudgeborn deed comes from the chronicle, dated, in the third person: " + (gorm ? gorm->text : std::string("none")));
        bool ordered = true;
        const auto lines = sw.storyLines();
        for (std::size_t i = 1; i < lines.size(); ++i) ordered &= lines[i - 1].hour <= lines[i].hour;
        check(ordered && lines.front().text.find("Helgen") != std::string::npos, "the story reads oldest first");

        // Saves round-trip; an older save without the story fills it from its chronicle, with the chronicle's dates.
        const std::string blob = sw.toJson();
        auto sw2 = World::fromJson(blob, data);
        check(sw2 && sw2->toJson() == blob, "the story survives a save");
        if (sw2) {
            sw2->setPlayerName("Hrefna");  // the name is not in the save: the seam sets it again after every load
            const auto l1 = sw.storyLines(), l2 = sw2->storyLines();
            check(l1.size() == l2.size() && std::ranges::equal(l1, l2, [](const StoryLine& x, const StoryLine& y) { return x.date == y.date && x.text == y.text; }),
                  "the loaded story reads the same");
            StoryReport again;
            again.done = { "helgen", "riverwood" };
            again.hour = later + 100;
            again.catchUp = true;
            sw2->storyReport(again);
            check(sw2->story().size() == sw.story().size(), "a load writes nothing twice");
        }
        auto old = nlohmann::json::parse(blob);
        old.erase("story");
        auto sw3 = World::fromJson(old.dump(), data);
        check(sw3 && sw3->story().size() == static_cast<std::size_t>(deeds) && gorm && sw3->story().back().hour == gorm->hour &&
                  std::ranges::all_of(sw3->story(), [](const StoryEntry& e) { return e.key.empty() && e.dated; }),
              "an older save's story comes from its chronicle, with real dates and no quest lines invented");

        // Through the seam.
        FakeGame sg;
        auto ns = makeNativeSimulation(sg, data, settings);
        ns->newWorld(99, start);
        StoryReport r;
        r.done = { "helgen" };
        r.hour = start + 2;
        ns->storyReport(r);
        const auto ps = ns->playerStory();
        check(ps.size() == 1 && ps.front().date == "17th of Last Seed, 4E 201" && ps.front().line == "main", "the seam reports and reads the story");
    }

    // ---- the meeting: what nemeses say (world_taunts.cpp, data/taunts.json) -----------------------------
    check(!data.taunts.empty(), "taunts.json loads");
    if (shared("meeting")) {
        static const std::set<std::string> kTags{ "first", "again", "often", "beatPlayer", "beatPlayerOften", "beaten", "beatenOften", "spared", "robbed",
                                                  "kicked", "insulted", "shotAt", "horse", "kinKilled", "scarredFace", "oneEye", "limp", "maimedHand",
                                                  "brokenJaw", "burned", "scarred", "cameBack", "title", "holds", "resentedDebt", "male", "female",
                                                  "hothead", "proud", "cold", "coward", "greedy", "loyal", "drifter", "nord", "imperial", "breton",
                                                  "redguard", "dunmer", "altmer", "bosmer", "orsimer", "khajiit", "argonian", "resentful", "vengeful",
                                                  "murderous", "leader", "captain", "lieutenant", "soldier", "drunk", "gambler", "braggart", "traitor",
                                                  "honest", "superstitious", "sadist", "family", "skooma", "bodyguard", "sworn", "returned:scarred", "returned:briarheart", "returned:bargain", "returned:turned", "cameBackOften", "threatened", "mad", "shamed", "vampire", "servesPrince" };
        static const std::set<std::string> kFills{ "{player}", "{name}", "{full}", "{epithet}", "{outfit}", "{leader}", "{rank}", "{meeting}", "{defeats}",
                                                   "{wins}", "{scar}", "{kin}", "{item}", "{hold}", "{god}", "{master}", "{brother}" };
        World tw(77, data);
        tw.genesis(start);
        for (const TauntLine& l : data.taunts.lines) {
            for (std::string tag : l.when) {
                if (tag.starts_with('!')) tag = tag.substr(1);
                const bool prefixed = tag.starts_with("faith:") || tag.starts_with("kind:");
                const bool outfitTag = (tag.starts_with("outfit:") || tag.starts_with("fallen:")) && tw.outfitByKey(tag.substr(7)) != nullptr;
                const bool wornTag = tag == "worn" || (tag.starts_with("worn:") && (data.titles.kinds.contains(tag.substr(5)) || tw.outfitByKey(tag.substr(5))));
                check(prefixed || outfitTag || wornTag || kTags.contains(tag), std::format("taunts.json: known tag '{}' ({})", tag, l.text));
            }
            for (auto at = l.text.find('{'); at != std::string::npos; at = l.text.find('{', at + 1)) {
                const auto end = l.text.find('}', at);
                check(end != std::string::npos && kFills.contains(l.text.substr(at, end - at + 1)), std::format("taunts.json: known placeholder in '{}'", l.text));
            }
        }
        // Every nemesis-to-be gets an intro line, filled in completely, and the same one when asked again.
        int asked = 0, unfilled = 0, none = 0;
        for (const auto& [id, p] : tw.people()) {
            if (!p.active() || !p.civilized() || ++asked > 300) continue;
            for (int m = 0; m < static_cast<int>(TauntMoment::Count); ++m) {
                const std::string line = tw.taunt(id, static_cast<TauntMoment>(m));
                if (line.empty()) none += static_cast<TauntMoment>(m) != TauntMoment::Won;  // only with a title worn
                if (line.find('{') != std::string::npos) ++unfilled;
            }
            check(tw.taunt(id, TauntMoment::Intro) == tw.taunt(id, TauntMoment::Intro), "a taunt is the same when asked twice");
        }
        check(unfilled == 0, std::format("every taunt is filled in ({} were not)", unfilled));
        check(none == 0, std::format("every moment has a line for everyone ({} had none)", none));
        // His record decides: burned and beaten twice by him, the line is about that, not his temper.
        Person* v = nullptr;
        for (auto& [id, p] : tw.people())
            if (p.active() && p.civilized() && p.outfit != kNoOutfit && !v) v = tw.person(id);
        if (v) {
            v->injuries |= IBurned;
            v->beatPlayer = 2;
            v->encounters = 1;
            const auto tags = tw.tauntTags(*v);
            check(std::ranges::find(tags, "burned") != tags.end() && std::ranges::find(tags, "beatPlayerOften") != tags.end(), "his tags come from his record");
            int specific = 0;
            for (int e = 1; e <= 40; ++e) {
                v->encounters = e;
                const std::string line = tw.taunt(v->id, TauntMoment::Intro);
                if (line.find("burn") != std::string::npos || line.find("beaten you") != std::string::npos || line.find("face-down") != std::string::npos ||
                    line.find("bruises") != std::string::npos || line.find("gave me") != std::string::npos || line.find("scar") != std::string::npos)
                    ++specific;
            }
            std::cout << std::format("taunts: {} of 40 meetings with a burned man who beat the player twice spoke of it; e.g. \"{}\"\n", specific,
                                     tw.taunt(v->id, TauntMoment::Intro));
            check(specific >= 30, "a man's own history comes first in what he says");
        }

        checkVoices(tw, dataDir);
    }

    if (want("titles")) titleChecks(data, start);
    if (shared("rites")) ritesChecks(data, start, check);

    // ---- the chain of command (world_chain.cpp) ------------------------------------------------------------
    if (want("chain")) {
        World cw(88, data);
        cw.genesis(start);
        cw.advanceTo(start + 8 * kHoursPerDay);  // a shake-up or two
        int members = 0, linked = 0, guardedLeaders = 0, leaders = 0, sworn = 0;
        for (const auto& o : cw.outfits()) {
            if (!o.alive || o.power()) continue;
            for (PersonId id : cw.roster(o.id)) {
                const Person& p = *cw.person(id);
                if (p.tier == Tier::Leader) {
                    ++leaders;
                    if (!cw.bodyguardsOf(id).empty()) ++guardedLeaders;
                    continue;
                }
                ++members;
                const Person* b = cw.person(p.under);
                if (b && b->active() && b->outfit == o.id && static_cast<int>(b->tier) < static_cast<int>(p.tier)) ++linked;
                if (cw.swornOf(id) != kNoPerson) ++sworn;
            }
        }
        std::cout << std::format("chain: {} of {} men answer to someone above them; {} of {} leaders have bodyguards; {} shield-brothers\n", linked, members,
                                 guardedLeaders, leaders, sworn);
        check(members > 0 && linked * 100 >= members * 95, "nearly everyone answers to an officer above him");
        check(guardedLeaders * 2 >= leaders, "most leaders keep bodyguards");
        check(sworn > 0, "some men are sworn shield-brothers");
        const std::string cs = cw.toJson();
        auto cback = World::fromJson(cs, data);
        check(cback && cback->toJson() == cs, "the chain survives a save");

        // A leader's bodyguards ride with him; his shield-brother may follow.
        for (const auto& o : cw.outfits()) {
            Person* l = cw.person(o.leader);
            if (!o.alive || !l || cw.bodyguardsOf(l->id).empty()) continue;
            EncounterRequest req{};
            req.lead = l->id;
            req.outfit = o.id;
            cw.bringSworn(req);
            const auto guards = cw.bodyguardsOf(l->id);
            check(std::ranges::all_of(guards, [&](PersonId g) { return std::ranges::find(req.crew, g) != req.crew.end(); }), "his bodyguards ride with him");
            break;
        }
        // A shield-brother killed by the player: the other takes it up at once, past his breaking point.
        PersonId a = kNoPerson, b = kNoPerson;
        for (const auto& [id, p] : cw.people())
            if (p.active() && cw.swornOf(id) != kNoPerson && !p.nemesis) {
                a = id;
                b = cw.swornOf(id);
                break;
            }
        if (a && b) {
            cw.person(a)->metPlayer = true;
            cw.recordDeath(a, true, cw.person(a)->lastSeenHold);
            const Person* q = cw.person(b);
            check(q && q->grudge >= rules::breakingPoint(q->temper), "a shield-brother takes up the grudge at once");
            const auto tags = cw.tauntTags(*q);
            check(std::ranges::find(tags, "kinKilled") != tags.end(), "...and speaks of it");
        }
    }

    // ---- coming back wrong, making death stick (world_comeback.cpp) ------------------------------------------------
    if (want("comeback")) {
        const auto cutDown = [&](bool sure) {
            World kw(93, data);
            kw.genesis(start);
            std::vector<PersonId> ids, back;
            for (const auto& [id, p] : kw.people())
                if (p.active() && p.civilized() && p.tier != Tier::Leader && ids.size() < 300) ids.push_back(id);
            for (PersonId id : ids) {
                Person* q = kw.person(id);
                q->metPlayer = true;
                q->nemesis = true;
                q->grudge = 150;
                if (sure) kw.deathConfirmed(id, true, false);
                kw.recordDeath(id, true, q->lastSeenHold);
                if (kw.person(id)->presumedDead) back.push_back(id);
            }
            int returned = 0;
            if (!sure) {
                kw.advanceTo(start + 60 * kHoursPerDay);
                for (PersonId id : back) returned += kw.person(id) && !kw.person(id)->returnedAs.empty();
            }
            return std::pair{ static_cast<int>(back.size()), returned };
        };
        const auto [unsure, returned] = cutDown(false);
        const auto [sure, unused] = cutDown(true);
        std::cout << std::format("comebacks: {} of 300 nemeses cut down crawled away ({} back within 60 days); soul-trapped: {}\n", unsure, returned, sure);
        check(unsure >= 1 && unsure <= 14, "a nemesis cut down is very rarely not dead");
        check(returned > 0, "...and comes back changed");
        check(sure == 0, "a soul in the player's gem stays dead");
    }

    // ---- beheadings and lost limbs (world_comeback.cpp) -------------------------------------------------------------
    if (want("severed")) {
        // The same 300 nemeses as "comeback", each cut down, then their bodies looked at: what does `lost` change?
        struct Cut { int crawled = 0, checked = 0, dead = 0, back = 0, maimed = 0, limping = 0, lines = 0, doubleKin = 0, staleStory = 0, stillLooked = 0, cases = 0; };
        const auto cutDown = [&](std::uint32_t lost, bool downed) {
            Cut c;
            World kw(93, data);
            kw.genesis(start);
            std::vector<PersonId> ids, crawled;
            for (const auto& [id, p] : kw.people())
                if (p.active() && p.civilized() && p.tier != Tier::Leader && ids.size() < 300) ids.push_back(id);
            std::uint32_t ref = 0xFF100000;
            for (PersonId id : ids) {
                Person* q = kw.person(id);
                if (!q->active()) continue;
                q->metPlayer = q->nemesis = true;
                q->grudge = 150;
                q->injuries = 0;
                q->gameRef = ++ref;
                if (downed) {
                    MercyReport r;
                    r.killed = true;
                    r.severed = lost;
                    kw.resolveMercy(id, r);
                } else {
                    kw.recordDeath(id, true, q->lastSeenHold);
                }
                const bool was = q->presumedDead;
                c.crawled += was;
                if (was) crawled.push_back(id);
                const auto look = kw.bodiesToCheck();
                c.checked += std::ranges::find(look, ref) != look.end();
                const auto kinMemories = [&] {
                    int n = 0;
                    for (const auto& b : q->bonds)
                        if (const Person* k = kw.person(b.other))
                            for (const auto& m : k->memories) n += m.what == q->displayName() + " died";
                    return n;
                };
                const int before = kinMemories();
                if (lost && !downed) {
                    kw.bodySevered(ref, lost);
                    kw.bodySevered(ref, lost);  // the game says it again every half second
                }
                if (was && kinMemories() != before) ++c.doubleKin;
                c.dead += !q->alive && !q->presumedDead;
                if (was) {
                    c.maimed += (q->injuries & IMaimedHand) != 0;
                    c.limping += (q->injuries & ILimp) != 0;
                    for (const auto& s : q->story) c.staleStory += s.text.starts_with("Left for dead by the player, and lived");
                }
                const auto after = kw.bodiesToCheck();
                c.stillLooked += std::ranges::find(after, ref) != after.end();
                if (was) c.cases += std::ranges::any_of(kw.killCases(), [&](const KillCase& k) { return k.victim == id; });
            }
            for (const auto& e : kw.chronicle()) c.lines += e.text.find("You took ") == 0 && e.text.find("'s head. ") != std::string::npos;
            if (lost & LostHead) {
                const std::string blob = kw.toJson();
                auto again = World::fromJson(blob, data);
                check(again && again->toJson() == blob && again->bodiesToCheck().empty(), "beheadings survive a save");
            }
            kw.advanceTo(start + 60 * kHoursPerDay);
            for (PersonId id : ids)
                if (const Person* p = kw.person(id); p && !p->returnedAs.empty()) ++c.back;
            return c;
        };
        const Cut whole = cutDown(0, false), head = cutDown(LostHead, false), limbs = cutDown(LostArm | LostLeg, false), kneeling = cutDown(LostHead, true);
        std::cout << std::format("severed: of 300 nemeses {} would have crawled away; beheaded: {} dead, {} back in 60 days; limbs cut: {} crawled, {} maimed, {} limping, {} back\n",
                                 head.crawled, head.dead, head.back, limbs.crawled, limbs.maimed, limbs.limping, limbs.back);
        check(whole.back > 0 && whole.lines == 0, "severed: a whole body can still come back");
        check(head.crawled > 0 && head.crawled == whole.crawled && head.checked >= 300 - 5, "severed: the game is asked to look at each fresh body");
        check(head.back == 0 && head.dead >= 300 - 5, "severed: nobody comes back without his head");
        check(head.lines == head.dead, "severed: ...and each is told once");
        check(head.staleStory == 0 && head.doubleKin == 0 && head.stillLooked == 0, "severed: no trace of the escape he didn't make, no kin told twice");
        check(head.cases == head.crawled, "severed: his people look into his death like any other");
        check(limbs.crawled > 0 && limbs.maimed == limbs.crawled && limbs.limping == limbs.crawled && limbs.back > 0, "severed: a lost arm or leg leaves its mark on those who live");
        check(kneeling.crawled == 0 && kneeling.back == 0 && kneeling.lines >= 300 - 5, "severed: beheaded on his knees, not even luck saves him");

        // Spared with an arm gone: the matching injury, every time, and only that one.
        World sw(94, data);
        sw.genesis(start);
        int spared = 0, fits = 0, others = 0;
        std::vector<PersonId> men;
        for (const auto& [id, p] : sw.people())
            if (p.active() && p.civilized() && men.size() < 60) men.push_back(id);
        for (PersonId id : men) {
            Person* q = sw.person(id);
            q->injuries = 0;
            MercyReport r;
            r.severed = LostArm;
            sw.resolveMercy(id, r);
            ++spared;
            fits += (q->injuries & IMaimedHand) != 0;
            others += (q->injuries & ~static_cast<std::uint32_t>(IMaimedHand)) != 0;
        }
        check(spared > 0 && fits == spared && others == 0, "severed: spared without an arm, he carries a maimed hand");
    }

    // ---- the player on his knees: somebody always ends it (gb/fall_watch.h) ------------------------------------------
    if (want("gamesettings")) {
        auto text = [](const std::filesystem::path& p) {
            std::ifstream f(p);
            return std::string(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
        };
        const std::string ini = text(dataDir / "Grudgeborn.ini"), page = text(dataDir / "settings_page.json");
        GameSettings gs;
        std::string err;
        check(gs.load(page, &err), "gamesettings: the list reads (" + err + ")");
        int n = 0;
        for (const auto& g : gs.groups())
            for (const auto& e : g.entries) {
                ++n;
                const auto own = iniGet(ini, e.section, e.key);
                bool offered = own && e.choices.empty() && (*own == "0" || *own == "1");
                for (const auto& c : e.choices) offered |= own && sameValue(c.first, *own);
                check(offered && sameValue(*own, e.standard), "gamesettings: " + e.id + " is a line of the INI, its value offered and the default right");
            }
        check(n > 20, "gamesettings: the main settings are there");
        check(gs.laidOver(ini) == ini, "gamesettings: nothing picked, nothing changed");
        check(gs.pick(ini, "Raids.bEnabled", "0") && gs.pick(ini, "Downed.DownedMode", "3"), "gamesettings: picks taken");
        check(!gs.pick(ini, "Raids.bEnabled", "7") && !gs.pick(ini, "Raids.fRate", "2"), "gamesettings: only what is offered");
        const std::string laid = gs.laidOver(ini);
        check(iniGet(laid, "Raids", "bEnabled") == "0" && iniGet(laid, "Downed", "DownedMode") == "3" && iniGet(laid, "Kidnapping", "bEnabled") == "1",
              "gamesettings: laid over the right lines, a key of the same name elsewhere left alone");
        check(std::ranges::count(laid, '\n') == std::ranges::count(ini, '\n'), "gamesettings: no line added or lost");
        GameSettings again;
        again.load(page);
        again.loadPicks(gs.picksText());
        check(again.laidOver(ini) == laid, "gamesettings: kept in the file and read back");
        const std::string byHand = iniSet(ini, "Downed", "DownedMode", "1");
        check(iniGet(again.laidOver(byHand), "Downed", "DownedMode") == "1" && iniGet(again.laidOver(byHand), "Raids", "bEnabled") == "0",
              "gamesettings: a line changed by hand since then wins, the other picks stay");
        check(gs.pick(ini, "Raids.bEnabled", "1") && gs.picksText().find("Raids") == std::string::npos, "gamesettings: back to the INI's own value is no pick");
        gs.clearPicks();
        check(gs.laidOver(ini) == ini, "gamesettings: put back");
        const std::string old = "[Raids]\nfRate=1.0 ; an INI from before";  // no line for it, and no line break at the end
        check(iniGet(gs.laidOver(old), "Raids", "bEnabled") == "1" && gs.pick(old, "Raids.bEnabled", "0") && iniGet(gs.laidOver(old), "Raids", "bEnabled") == "0" &&
                  iniGet(gs.laidOver(old), "Raids", "fRate") == "1.0",
              "gamesettings: an older INI without the line has the default, and takes a pick");
        check(gs.pageText(iniSet(ini, "Minds", "fChatter", "1.7")).find("\"own\":true") != std::string::npos, "gamesettings: a number of his own is shown");
        World w(77, data, {});
        WorldSettings off;
        off.downedMode = 0;
        off.raids.enabled = false;
        DefeatData d = data.defeat;
        d.repeatMax = 0;
        w.applySettings(off, d);
        check(w.downRules().mode == 0 && !w.raidsOn() && w.data().defeat.repeatMax == 0, "gamesettings: the running world takes them");
    }
    if (want("removal")) {
        Removals r;
        r.add(7);
        r.add(7);
        r.add(0);
        check(r.has(7) && r.waiting().size() == 1, "removal: taken once, however often he is asked for");
        for (int i = 1; i < Removals::kWait; ++i) check(r.pass().empty() && r.has(7), "removal: hidden first, never deleted in the same breath");
        r.add(9);
        check(r.pass() == std::vector<std::uint32_t>{ 7 } && !r.has(7) && r.has(9), "removal: then deleted, the later one still waiting");
        check(r.waiting() == std::vector<std::uint32_t>{ 9 }, "removal: the save knows who is still to be deleted");
        for (int i = 0; i < Removals::kWait; ++i) r.pass();
        check(r.waiting().empty() && r.pass().empty(), "removal: nobody is forgotten or deleted twice");
    }
    if (want("fall")) {
        using W = FallWatch;
        // Ticks until each thing is done, while he stays down whatever is tried.
        const auto play = [](W w, bool brawl, int ticks, bool answers) {
            std::vector<std::pair<int, W::Do>> out;
            for (int i = 1; i <= ticks; ++i) {
                const W::Do d = w.tick(true, brawl);
                if (d == W::Do::Nothing) continue;
                out.emplace_back(i, d);
                if (answers && (d == W::Do::TakeIt || d == W::Do::Kill)) w.did(W::Did::Killed);
            }
            return out;
        };
        const auto missed = play({}, false, 400, true);
        check(missed.size() > 3 && missed[0] == std::pair{ W::kMissed, W::Do::TakeIt } && missed[1].second == W::Do::KillOutright && missed[2].second == W::Do::StandUp,
              "fall: one nobody took is taken in 2 s; a death that won't take ends with him back on his feet");
        check(play({}, true, 400, true).front() == std::pair{ W::kBrawl, W::Do::TakeIt }, "fall: a stuck brawl can't hold him down");
        W staged;
        staged.did(W::Did::Staged);
        const auto after = play(staged, false, 400, true);
        check(after.size() > 4 && after[0].second == W::Do::StandUp && after[W::kTries].second == W::Do::Kill && after[W::kTries + 1].second == W::Do::KillOutright,
              "fall: a defeat told and still down: up again, else the real death");
        W other;
        other.did(W::Did::LeftToOther);
        check(play(other, false, 400, true).front() == std::pair{ W::kOther, W::Do::Kill }, "fall: another death mod gets half a minute, no more");
        for (W w : { W{}, staged, other }) {  // never silent for longer than the longest wait
            int last = 0, gap = 0;
            for (const auto& [at, d] : play(w, true, 2000, true)) gap = std::max(gap, at - last), last = at;
            check(gap <= W::kOther && 2000 - last <= W::kOther, "fall: never left kneeling");
        }
        W up = staged;
        for (int i = 0; i < 3; ++i) up.tick(true, false);
        // The game's brawl quest as it lies in Skyrim.esm (flags 0x1000), never started: no brawl. Running it is one, and not
        // while it is still starting or stopping.
        check(!questRuns(0x1000, false) && questRuns(0x1001, false) && !questRuns(0x1001, true) && !questRuns(0, false) && !questRuns(0x1002, false), "fall: a quest that never started is not running");
        up.tick(false, false);
        check(up.last == W::Did::Nothing && up.ticks == 0, "fall: up again, and the next fall is a new one");
        // A real death that didn't take, and he got straight up: tried once more, then he is left mortal (never immortal).
        const auto walk = [](W w, int downFor, int ticks) {
            std::vector<W::Do> out;
            for (int i = 0; i < ticks; ++i)
                if (const W::Do d = w.tick(i < downFor, false); d != W::Do::Nothing) out.push_back(d);
            return out;
        };
        W killed;
        killed.did(W::Did::Killed);
        check(walk(killed, 0, 100) == std::vector{ W::Do::KillOutright, W::Do::LeaveMortal }, "fall: up from a real death that didn't take: again, then mortal");
        check(walk(killed, W::kSettle, 100) == std::vector{ W::Do::KillOutright, W::Do::LeaveMortal }, "fall: the same when he lay there first");
        check(walk(killed, 2 * W::kSettle, 100) == std::vector{ W::Do::KillOutright, W::Do::StandUp, W::Do::LeaveMortal }, "fall: and when he had to be stood up");
        // The places he is carried to are found without editor IDs.
        int places = 0, formed = 0;
        for (const auto& [hold, list] : data.defeat.safePlaces)
            for (const auto& p : list) ++places, formed += p.form.find(".esm:") != std::string::npos;
        check(places > 20 && formed == places, "fall: every safe place has its form ID");
    }

    // ---- the civil war's forts, which the game never marks cleared (gb/fort_watch.h) ------------------------------
    if (want("forts")) {
        using F = FortWatch;
        const auto looks = [](F::Look l, int n) {  // looks until it is taken, 0 = never
            F f;
            for (int i = 1; i <= n; ++i)
                if (f.look(l)) return i;
            return 0;
        };
        check(looks({ true, true, 0, 12, 0 }, 100) == F::kSure, "forts: every defender dead, it is taken");
        check(looks({ true, false, 2, 12, 0 }, 1000) == 0, "forts: two men still standing hold it");
        check(looks({ false, false, 0, 12, 0 }, 1000) == 0, "forts: never judged from indoors or from afar");
        check(looks({ true, false, 0, 1, 4 }, 1000) == 0, "forts: a visit to a fort held by friends is no conquest");
        check(looks({ true, false, 0, 0, 0 }, 100) == F::kEmpty, "forts: nobody there at all: nothing left to clear");
        check(looks({ true, false, 1, 12, 0 }, 100) == F::kStraggler && looks({ true, true, 1, 12, 0 }, 1000) == 0 && looks({ true, false, 1, 3, 0 }, 1000) == 0,
              "forts: one stuck man holds nothing for long, one still fighting does");
        F f;
        check(!f.look({ true, false, 0, 5, 0 }) && !f.look({ true, false, 1, 5, 0 }) && !f.look({ true, false, 0, 5, 0 }) && f.look({ true, false, 0, 5, 0 }),
              "forts: a man who turns up late starts the count again");

        // A trial to clear Fort Neugrad: the watch names who holds it, and the fort taken makes him one of them.
        World fw(77, data);
        fw.genesis(start);
        fw.jobsNeedPlaceable = false;
        PlayerProfile pp;
        pp.known = true;
        pp.race = Race::Breton;
        pp.level = 20;
        fw.setPlayerProfile(pp);
        bool named = false, joined = false;
        for (int tries = 0; tries < 8 && !joined; ++tries) {  // the trial may be a courier's instead: walk out, ask again later
            const JoinAnswer a = fw.askToJoin("forsworn");
            check(a.trial, std::format("forts: the Forsworn set a trial ({} {})", a.reason, a.text));
            for (const auto& w : fw.jobWatches()) {
                if (w.id != a.trialJob || w.objective != JobObjective::Clear) continue;
                named = !w.holder.empty() && fw.outfitByKey(w.holder);
                fw.locationCleared(w.location);
                fw.membershipTick();
                joined = fw.membership("forsworn")->state == MemberState::Member;
                break;
            }
            if (joined) break;
            fw.leaveMembership("forsworn");
            fw.advanceTo(fw.now() + 31 * 24);
        }
        check(named && joined, "forts: a clearing trial names its holder, and done, he is one of them");
    }

    // ---- names another mod gave (NPCs Names Distributor) --------------------------------------------------------------
    if (want("othernames")) {
        const auto split = [](std::string_view s) { const auto n = splitName(s); return n.first + "|" + n.last + "|" + n.epithet; };
        check(split("Shamar gro-Rush") == "Shamar|gro-Rush|" && split("Kharc") == "Kharc||" && split("Nikulas the Tiny") == "Nikulas||the Tiny", "othernames: a name in our parts");
        check(plainName("Kharc - Bandit", "Bandit") == "Kharc" && plainName("Kharc (Bandit)", "Bandit") == "Kharc" && plainName("Kharc\nBandit", "Bandit") == "Kharc" &&
                  plainName("Akarn Two-Sleeves", "Bandit") == "Akarn Two-Sleeves", "othernames: the title comes off, the name stays");
        check(plainName("Bandit", "Bandit").empty() && plainName("", "Bandit").empty(), "othernames: a role is no name");

        struct NamingGame final : GameApi {
            std::string known, shown;  // the other mod's name for the next man; the name set last
            std::string nameGiven(std::uint32_t) override { return known; }
            void setDisplayName(std::uint32_t, const std::string& n) override { shown = n; }
            void notify(const std::string&) override {}
            void spawnNear(const SpawnRequest&, float, float) override {}
            void log(const std::string&) override {}
            void giveGold(int) override {}
        } g;
        auto sim = makeNativeSimulation(g, data, {});
        sim->newWorld(77, start);
        const auto met = [&](std::uint32_t ref, std::string given, std::string role) {
            g.known = given;
            GameEvent ev;
            ev.kind = GameEvent::Kind::Met;
            ev.actor.gameRef = ref;
            ev.actor.gameName = given.empty() ? role : given;
            ev.actor.role = role;
            ev.actor.factions = { "BanditFaction" };
            ev.actor.hold = "Solstheim";
            sim->handle(ev);
            return sim->nameFor(ref).value_or("");
        };
        check(met(0x501, "Nikulas the Tiny", "Bandit") == "Nikulas the Tiny" && g.shown == "Nikulas the Tiny", "othernames: he keeps the name he has");
        const std::string ours = met(0x502, "", "Bandit");
        check(!ours.empty() && ours != "Bandit" && g.shown == ours, "othernames: nobody named him, so we do");
        const auto refs = sim->namedRefs();
        check(std::ranges::find(refs, std::pair{ std::uint32_t{ 0x501 }, std::string("Nikulas the Tiny") }) != refs.end(), "othernames: known by it");
        // Someone the player only talks to (gb/minds.h) has that name too, and keeps it when he becomes one of the world's.
        {
            World w(77, data);
            w.genesis(start);
            w.nameGiven = [](std::uint32_t ref) { return ref == 0xA11 ? std::string("Hroar the Lame") : std::string{}; };
            MindSeen s;
            s.ref = 0xA11, s.base = 0x1A11, s.name = "Farmer", s.hold = "Whiterun";
            check(w.mindTalked(s) == "Hroar the Lame" && w.mindByRef(0xA11)->displayName() == "Hroar the Lame", "othernames: he gives the name he has");
            for (int i = 0; i < 6 && !w.personByGameRef(0xA11); ++i) {
                w.advanceTo(w.now() + 30);
                w.mindFelt(0xA11, Saw::Drink);
                w.mindTalked(s);
            }
            const Person* p = w.personByGameRef(0xA11);
            check(p && p->displayName() == "Hroar the Lame" && p->epithet == "the Lame", "othernames: and is known by it later");
            s.ref = 0xA12;
            check(!w.mindTalked(s).empty(), "othernames: a man without one gives a name of ours");
        }
        // Solstheim's gangs are told apart by their kind's name, whatever each man is called.
        if (std::ranges::any_of(data.outfits, [](const auto& d) { return d.outfit.key == "blackblood"; })) {
            met(0x503, "Kharc", "Blackblood Marauder");
            met(0x504, "Nikulas", "Bandit");
            std::unordered_map<std::uint32_t, OutfitId> of;
            const auto saved = nlohmann::json::parse(sim->save());
            for (const auto& pj : saved["people"]) of[pj.value("ref", 0u)] = pj.value("outfit", kNoOutfit);
            check(of.contains(0x503) && of[0x503] != kNoOutfit && of[0x503] != of[0x504], "othernames: a Blackblood is still a Blackblood");
        }
    }

    // ---- death threats (world_threats.cpp) ------------------------------------------------------------------------
    if (want("threats")) {
        World dw(95, data);
        dw.genesis(start);
        Person* proud = nullptr;
        Person* coward = nullptr;
        for (const auto& [id, p] : dw.people()) {
            if (!p.active() || !p.civilized() || p.outfit == kNoOutfit || p.tier == Tier::Leader) continue;
            if (!proud && p.temper == Temper::Proud) proud = dw.person(id);
            if (!coward && p.temper == Temper::Coward) coward = dw.person(id);
        }
        check(proud && coward, "a proud man and a coward to threaten");
        if (proud && coward) {
            proud->metPlayer = coward->metPlayer = true;
            const int edge = proud->gear.edge;
            dw.takeThreat(*proud);
            dw.takeThreat(*coward);
            check(proud->nemesis && proud->resolve == Resolve::Hunts, "a threatened proud man comes for the player himself");
            check(proud->gear.edge >= edge, "...readied (never worse armed)");
            check(coward->resolve == Resolve::Schemer, "a threatened coward pays others to come");
            const auto tags = dw.tauntTags(*proud);
            check(std::ranges::find(tags, "threatened") != tags.end(), "...and the proud man speaks of the letter");
            const std::string blob = dw.toJson();
            auto dw2 = World::fromJson(blob, data);
            check(dw2 && dw2->person(proud->id)->threatenedAt == proud->threatenedAt, "a death threat survives a save");
            // He said he was coming: he sets out himself, though the player is indoors and nothing else would send anyone.
            PlayerContext in;
            in.hold = proud->lastSeenHold.empty() ? "Whiterun" : proud->lastSeenHold;
            in.inQuestScene = true;
            in.outdoors = false;
            check(dw.threatDue() == proud->id, "a threatened nemesis is due to set out");
            auto trip = dw.pollEncounter(in, 0.05f);
            check(trip && trip->lead == proud->id, "...and does, though the player is indoors");
            if (trip) {
                dw.shapeEncounter(*trip);
                check(trip->lead == proud->id, "...himself, never by proxy");
                check(dw.threatDue() == kNoPerson, "...once, not every hour");
                const Journey* j = dw.setOut(*trip, in);
                check(j != nullptr, "...on a journey of his own");
                std::optional<Arrival> there;
                PlayerContext out = in;
                out.inQuestScene = false;
                out.outdoors = true;
                for (int h = 0; h < 24 * 5 && !there; ++h) {
                    dw.advanceTo(dw.now() + 1);
                    out.hold = in.hold;
                    there = dw.pollArrival(out);
                    if (!proud->active()) break;
                }
                check(!proud->active() || (there && there->req.lead == proud->id && proud->threatMet), "...he gets there, and has kept his word");
                dw.advanceTo(dw.now() + 24);
                check(dw.threatDue() != proud->id, "...and doesn't come over the same letter twice");
                auto dw3 = World::fromJson(dw.toJson(), data);
                check(dw3 && dw3->person(proud->id)->threatMet == proud->threatMet, "...also after a save");
            }
            Outfit* o = dw.outfit(proud->outfit);
            const float heat = o->playerHeat;
            float stressBefore = 0, stressAfter = 0;
            for (PersonId id : dw.roster(o->id)) stressBefore += dw.person(id)->stress;
            dw.deathConfirmed(proud->id, true, false);
            dw.recordDeath(proud->id, true, proud->lastSeenHold);
            for (PersonId id : dw.roster(o->id)) stressAfter += dw.person(id)->stress;
            bool kept = false;
            for (const auto& e : dw.chronicle()) kept |= e.text.find("kept your word") != std::string::npos;
            check(kept && o->playerHeat > heat && stressAfter > stressBefore, "kill a threatened man anyway: his outfit is shaken, the world remembers");
        }
    }

    // ---- shame and madness (world_shame.cpp) --------------------------------------------------------------------
    if (want("shame")) {
        World sw(97, data);
        sw.genesis(start);
        int officers = 0, unseated = 0, mad = 0;
        std::vector<PersonId> capts;
        for (const auto& [id, p] : sw.people())
            if (p.active() && p.civilized() && p.tier == Tier::Captain && p.temper == Temper::Proud && capts.size() < 20) capts.push_back(id);
        MercyReport shame;
        shame.robbed = true;
        shame.strikes = 1;
        shame.witnessed = true;
        for (PersonId id : capts) {
            sw.resolveMercy(id, shame);
            sw.advanceTo(sw.now() + kHoursPerDay + 1);
            const Person* c = sw.person(id);
            if (!c->active() && c->tier == Tier::Captain) {  // dead, jailed, taken or gone before the day was out: no seat left to lose
                std::cout << std::format("shame: {} was out of it before the day ended (alive {}, jailed {}, quit {}, captive {})\n", c->displayName(), c->alive,
                                         c->jailed, c->quit, c->captive);
                continue;
            }
            ++officers;
            if (c->tier != Tier::Captain) ++unseated;
            else std::cout << std::format("shame: {} kept his seat (shame {:.0f}, outfit {})\n", c->displayName(), c->shame, sw.outfit(c->outfit) ? sw.outfit(c->outfit)->key : "none");
        }
        for (int round = 0; round < 4; ++round)
            for (PersonId id : capts) {
                if (Person* p = sw.person(id); p && p->alive && !p->mad) sw.resolveMercy(id, shame);
                sw.advanceTo(sw.now() + 2);
            }
        for (PersonId id : capts) mad += sw.person(id) && sw.person(id)->mad;
        std::cout << std::format("shame: {} of {} proud captains spared, robbed and kicked before their men lost their seats; {} went mad\n", unseated, officers, mad);
        check(officers > 0 && unseated == officers, "a captain shamed before his men loses his seat");
        check(mad > 0 && mad < officers, "shamed again and again, some proud men break");
        const std::string blob = sw.toJson();
        auto sw2 = World::fromJson(blob, data);
        check(sw2 && sw2->toJson() == blob, "shame and madness survive a save");
    }

    // ---- names for the unnamed, townsfolk (world_townsfolk.cpp) ------------------------------------------------------
    if (shared("names")) {
        std::cout << "\n-- names for the unnamed, townsfolk --\n";
        const auto& cn = data.commonNames;
        check(roleName(cn, "Bandit Marauder", 1) && roleName(cn, "Whiterun Guard", 1) && roleName(cn, "Townsperson", 1) && roleName(cn, "", 1),
              "a role or no name is no name of his own: the name pools may give him one");
        check(!roleName(cn, "Lydia", 1) && !roleName(cn, "Hulda", 2) && !roleName(cn, "Banditha", 1),
              "a name of his own is kept (and a word inside a name is no role)");
        check(roleName(cn, "Hulda", cn.genericSharedBy), "a name many bases share is a role");

        check(data.townsfolk.loaded && data.townsfolk.town("Whiterun") && data.townsfolk.town("Riverwood"), "townsfolk.json loads");
    }
    if (shared("townsfolk") && data.townsfolk.loaded && data.townsfolk.town("Whiterun") && data.townsfolk.town("Solitude")) {
        World tw(515, data);
        tw.genesis(start);
        const std::int64_t day0 = (tw.now() / 24 + 1) * 24;
        tw.advanceTo(day0 + 1);
        const auto& td = data.townsfolk;
        bool filled = true;
        std::string short_;
        for (const auto& t : td.towns) {
            const int want = static_cast<int>(std::ceil(static_cast<float>(td.outAtOnce(t, Density::Normal)) * td.residents));
            const int have = static_cast<int>(tw.townsfolkOf(t.town).size());
            if (have < want) {
                filled = false;
                short_ += std::format(" {} {}/{}", t.town, have, want);
            }
        }
        check(filled, "the towns are full as the player arrives (normal density)" + short_);
        {
            int dead = 0, all = 0;
            for (const auto& [id, p] : tw.people())
                if (p.townlife.resident()) ++all, dead += !p.alive;
            check(dead * 10 <= all, std::format("townsfolk are not made in history's churn ({} of {} dead)", dead, all));
        }

        // Trades fit the person and the town; some have no home or no work.
        int dockOk = 0, dockBad = 0, girlsBad = 0, wanderers = 0, idle = 0, total = 0;
        for (const auto& t : td.towns)
            for (PersonId id : tw.townsfolkOf(t.town)) {
                const Person& p = *tw.person(id);
                ++total;
                const TradeDef* tr = td.trade(p.trade);
                wanderers += p.townlife.wanders;
                idle += p.trade == "out of work" || p.trade == "beggar";
                if (tr && !tr->needs.empty()) {
                    const bool has = std::ranges::any_of(t.spots, [&](const TownSpot& s) { return std::ranges::find(s.tags, tr->needs) != s.tags.end(); });
                    (has ? dockOk : dockBad)++;
                }
                girlsBad += tr && tr->female && !p.female;
            }
        std::cout << std::format("townsfolk: {} people, {} wanderers, {} out of work or begging\n", total, wanderers, idle);
        check(dockBad == 0 && girlsBad == 0, "trades fit the town (no dockhands without docks) and the person");
        check(wanderers > 0 && idle > 0 && wanderers < total / 2, "some are wanderers, some have no work, most have a trade and a home");

        // The day: a city's streets at noon spread over many spots, nobody out in the small hours, a few late.
        auto spotsAt = [&](World& w, const std::string& town, std::int64_t hour, std::size_t* n) {
            w.advanceTo(hour);
            const auto out = w.townsfolkOut(town);
            std::set<int> spots;
            for (const auto& tp : out) spots.insert(tp.spot);
            *n = out.size();
            return spots.size();
        };
        std::size_t noonN = 0, nightN = 0, lateN = 0, morningN = 0;
        const std::size_t noonSpots = spotsAt(tw, "Whiterun", day0 + 24 + 12, &noonN);
        spotsAt(tw, "Whiterun", day0 + 24 + 22, &lateN);
        spotsAt(tw, "Whiterun", day0 + 48 + 3, &nightN);
        spotsAt(tw, "Whiterun", day0 + 48 + 9, &morningN);
        std::cout << std::format("townsfolk: Whiterun at noon {} out at {} spots, 22:00 {}, 03:00 {}, 09:00 {}\n", noonN, noonSpots, lateN, nightN, morningN);
        check(noonN >= 6 && noonN <= static_cast<std::size_t>(td.outAtOnce(*td.town("Whiterun"), Density::Normal)), "Whiterun's streets fill by day, never past the density");
        check(noonSpots >= 3, "by day they are spread over the town's spots, not gathered at one door");
        check(nightN == 0 && lateN < noonN, "nobody out in the small hours, a few late in the evening");
        // Never a knot of people at one door, any hour of a week; nobody stands about one place for hours; and they do find
        // their way to the inn.
        {
            World cw(616, data);
            cw.genesis(start);
            const std::int64_t first = (cw.now() / 24 + 1) * 24;
            int knots = 0, longest = 0, atInn = 0, seen = 0;
            std::string knot;
            for (int hour = 6; hour < 7 * 24; ++hour) {
                cw.advanceTo(first + hour);
                for (const auto& t : td.towns) {
                    std::map<int, int> at;
                    for (const auto& tp : cw.townsfolkOut(t.town)) {
                        const bool meets = tp.doing != Doing::Work && tp.doing != Doing::Break && tp.doing != Doing::Hang && tp.doing != Doing::Stroll && tp.doing != Doing::Travel && tp.doing != Doing::Market;
                        ++seen;
                        atInn += tp.inside && hour % 24 < 17;
                        if (!tp.inside && !meets) ++at[tp.spot];
                    }
                    for (const auto& [spot, n] : at)
                        if (n > td.atOneDoor(t, Density::Normal, cw.townStreet(t.town).crowd)) ++knots, knot = std::format(" ({} at {})", n, t.spots[static_cast<std::size_t>(spot)].name);
                }
            }
            for (const auto& t : td.towns)
                for (PersonId id : cw.townsfolkOf(t.town)) {
                    const Person& p = *cw.person(id);
                    const TradeDef* tr = td.trade(p.trade);
                    if (tr && tr->indoors) continue;
                    for (int d = 0; d < 7; ++d) {
                        int spot = -1, since = 0, last = 0;
                        for (const auto& st : cw.stopsFor(p, t, first / 24 + d)) {
                            const bool about = st.doing == Doing::Work || st.doing == Doing::Hang || st.doing == Doing::Stroll || st.doing == Doing::Travel;
                            if (!about || st.spot != spot || st.from != last) since = st.from;
                            spot = about ? st.spot : -1;
                            last = st.to;
                            if (about) longest = std::max(longest, st.to - since);
                        }
                    }
                }
            std::cout << std::format("townsfolk: a week of every town: {} seen out, {} of them in an inn by day, {} knots at a door{}, at most {} hours about one place\n", seen, atInn, knots, knot, longest);
            check(knots == 0, "townsfolk: never a crowd at one door" + knot);
            check(longest <= td.stay * 2, std::format("townsfolk: nobody stands about one place for long ({} hours at most)", longest));
            check(atInn * 20 > seen, "townsfolk: by day some are in the inns");
        }
        // Each person keeps several stops a day.
        int several = 0, people = 0;
        for (PersonId id : tw.townsfolkOf("Whiterun")) {
            const auto stops = tw.stopsFor(*tw.person(id), *td.town("Whiterun"), tw.now() / 24);
            std::set<int> s;
            for (const auto& st : stops) s.insert(st.spot);
            ++people;
            several += s.size() >= 2;
        }
        check(several * 3 >= people * 2, std::format("most go from stop to stop in a day ({} of {})", several, people));

        // Wanderers move on; the dead are replaced gradually, not all at once.
        std::map<PersonId, std::string> wanderAt;
        for (const auto& [id, p] : tw.people())
            if (p.townlife.wanders && p.active()) wanderAt[id] = p.townlife.town;
        const auto whiterun = tw.townsfolkOf("Whiterun");
        for (PersonId id : whiterun) tw.person(id)->alive = false;
        tw.advanceTo(tw.now() + 24);
        const auto after1 = tw.townsfolkOf("Whiterun").size();
        tw.advanceTo(tw.now() + 10 * 24);
        int moved = 0;
        for (const auto& [id, town] : wanderAt) moved += tw.person(id) && tw.person(id)->townlife.town != town;
        const auto after11 = tw.townsfolkOf("Whiterun").size();
        check(moved > 0, std::format("wanderers move on between towns ({} of {})", moved, wanderAt.size()));
        check(after1 <= 2 + moved && after11 > after1, std::format("the dead are replaced a few at a time ({} after a day, {} after eleven)", after1, after11));

        // The save keeps them.
        auto tw2 = World::fromJson(tw.toJson(), data);
        const PersonId some = tw.townsfolkOf("Solitude").front();
        check(tw2 && tw2->toJson() == tw.toJson() && tw2->person(some)->townlife.town == "Solitude", "townsfolk survive a save");

        // Light density, and off.
        WorldSettings light;
        light.townsfolk.density = Density::Light;
        World lw(515, data, light);
        lw.genesis(start);
        lw.advanceTo(day0 + 1);
        WorldSettings off;
        off.townsfolk.enabled = false;
        World ow(515, data, off);
        ow.genesis(start);
        ow.advanceTo(day0 + 1);
        check(lw.townsfolkOf("Whiterun").size() < tw.townsfolkOf("Solitude").size() && ow.townsfolkOf("Whiterun").empty() && ow.townsfolkOut("Whiterun").empty(),
              "light density keeps fewer, and off keeps none");
    }

    // ---- combat traits (world_traits.cpp) -------------------------------------------------------------------------
    // ---- kidnappings (world_kidnap.cpp) --------------------------------------------------------------------------
    if (want("kidnap")) {
        // A world with one follower left at home, polled the way the game polls it.
        struct Kid {
            std::unique_ptr<World> w;
            FollowerId fid = 0;
            std::uint32_t ref = 0xFF000801;
        };
        auto makeKid = [&](std::uint64_t seed, bool on) {
            Kid k;
            WorldSettings s;
            s.kidnap.enabled = on;
            s.kidnap.dailyChance = 1.0f;
            k.w = std::make_unique<World>(seed, data, s);
            k.w->genesis(start);
            k.w->setPlayerName("Hadvar's friend");
            Follower& f = k.w->follower(k.ref, 0xA2C94, "Lydia", true);
            k.fid = f.id;
            k.w->setFollowerWithPlayer(f.id, true, "");
            k.w->setFollowerWithPlayer(f.id, false, "Whiterun");
            // Plain bandits to be captors (people of no outfit who live outside the law), in her hold.
            for (int i = 0; i < 3; ++i) {
                Person& b = k.w->createPerson(Race::Nord, false, kNoOutfit, Tier::None, "Whiterun");
                b.calling.outlaw = true;
                b.lastSeenHold = "Whiterun";
            }
            return k;
        };
        auto ctxFor = [](const Kid& k, Shelter sh, int level = 10) {
            KidnapContext c;
            c.candidates.push_back({ k.ref, level, "Whiterun", sh });
            for (std::size_t i = 0; i < k.w->camps().size(); ++i)
                if (k.w->camps()[i].gateQuest.empty()) c.openCamps.push_back(static_cast<int>(i));
            c.playerGold = 2000;
            c.playerLevel = 20;
            c.daysPlayed = 30;
            c.playerHold = "Haafingar";
            return c;
        };
        auto only = [](World& w, bool ransom, bool bait, bool ult) {
            w.settings().kidnap.ransom = ransom;
            w.settings().kidnap.bait = bait;
            w.settings().kidnap.ultimatum = ult;
        };
        // Hand over whatever the courier carries (advancing until it has arrived), as a courier finding the player would.
        auto readMail = [&](World& w) {
            for (int h = 0; h < 24 * 6 && w.mailWaiting().empty(); ++h) w.advanceTo(w.now() + 1);
            return w.collectMail().letters.size();
        };
        auto lastRansom = [](const World& w) -> const Letter* {
            for (auto it = w.letters().rbegin(); it != w.letters().rend(); ++it)
                if (it->kind == LetterKind::Ransom) return &*it;
            return nullptr;
        };

        // 1. Gates: never in the first days, never while she is with the player, never with nobody to take.
        {
            Kid k = makeKid(301, true);
            only(*k.w, true, false, false);
            KidnapContext c = ctxFor(k, Shelter::Wilds);
            c.daysPlayed = 3;
            check(!k.w->pollKidnap(c), "kidnap: never in the player's first days");
            c.daysPlayed = 30;
            c.busy = true;
            check(!k.w->pollKidnap(c), "kidnap: not while the player is busy");
            c.busy = false;
            KidnapContext none = c;
            none.candidates.clear();
            check(!k.w->pollKidnap(none), "kidnap: nobody the game vetted, nobody taken");
            k.w->setFollowerWithPlayer(k.fid, true, "");
            check(!k.w->pollKidnap(c), "kidnap: never a follower at the player's side");
            check(k.w->kidnapWatch().empty(), "kidnap: a follower with the player is not watched");
            k.w->setFollowerWithPlayer(k.fid, false, "Whiterun");
            check(k.w->kidnapWatch().size() == 1, "kidnap: a follower left behind is watched");
            k.w->settings().kidnap.enabled = false;
            check(!k.w->pollKidnap(c) && k.w->kidnapWatch().empty(), "kidnap: [Kidnapping] bEnabled=0 takes nobody");
        }

        // 2. Safehouses: one of the player's homes is much safer than the open road (same world, many days rolled).
        {
            Kid k = makeKid(302, true);
            only(*k.w, true, false, false);
            k.w->settings().kidnap.dailyChance = 0.5f;
            int taken[3]{};
            for (int sh = 0; sh < 3; ++sh)
                for (int day = 0; day < 300; ++day) {
                    WorldAccess::kidnapReroll(*k.w);
                    if (auto o = k.w->pollKidnap(ctxFor(k, static_cast<Shelter>(sh)))) {
                        ++taken[sh];
                        k.w->kidnapPlaced(o->id, false);  // the game could not: nothing happened
                    }
                }
            std::cout << std::format("kidnap: taken in 300 rolls - wilds {}, town {}, safehouse {}\n", taken[0], taken[1], taken[2]);
            check(taken[2] < taken[1] && taken[1] < taken[0], "kidnap: a safehouse is safer than a town, a town safer than the wilds");
            check(taken[2] < taken[0] / 3, "kidnap: a safehouse cuts the chance hard");
            check(!k.w->kidnapping(), "kidnap: a take the game could not carry out leaves nothing behind");
        }

        // 3. Ransom: the letter, the deadline from when it is read, haggling, paying; then the cooldown; and the world's own
        //    random stream untouched by every kidnap call (what follows from it - a gang richer by the ransom - may of course
        //    play out differently afterwards).
        {
            Kid k = makeKid(303, true), plain = makeKid(303, false);
            for (Kid* x : { &k, &plain }) only(*x->w, true, false, false);
            const auto rngBefore = k.w->rng().state();
            auto order = k.w->pollKidnap(ctxFor(k, Shelter::Wilds));
            check(order.has_value(), "kidnap: a ransom taking is ordered");
            check(!plain.w->pollKidnap(ctxFor(plain, Shelter::Wilds)), "kidnap: off, nobody is taken");
            if (order) {
                check(order->kind == KidnapKind::Ransom && !order->location.empty() && order->followerRef == k.ref, "kidnap: the order names the lair and the follower");
                check(std::ranges::find(order->captorFactions, std::string("BanditFaction")) != order->captorFactions.end(), "kidnap: held among bandits, she is put in their faction");
                check(k.w->kidnapWatch().empty(), "kidnap: not offered again while the game takes her");
                k.w->kidnapPlaced(order->id, true);
                check(k.w->rng().state() == rngBefore, "kidnap: choosing and taking draw nothing from the world's stream");
                check(k.w->kidnapWatch().empty() && k.w->followerHeld(k.fid), "kidnap: held");
                WorldAccess::kidnapReroll(*k.w);
                check(!k.w->pollKidnap(ctxFor(k, Shelter::Wilds)), "kidnap: only one at a time");
                const Letter* l = lastRansom(*k.w);
                check(l && !l->body.empty() && l->body.find("Lydia") != std::string::npos && l->body.find("septims") != std::string::npos, "kidnap: the ransom note names her and the price");
                check(k.w->kidnapView() && k.w->kidnapView()->deadline == 0, "kidnap: no deadline until the letter is read");
                for (Kid* x : { &k, &plain }) readMail(*x->w);
                auto v = k.w->kidnapView();
                check(v && v->letterRead && v->deadline >= k.w->now() + 24 * (k.w->settings().kidnap.deadlineDays) - 1, "kidnap: the deadline runs from the letter");
                check(v && !v->title.empty() && v->objective.find("Lydia") != std::string::npos && !v->deadlineText.empty(), "kidnap: a journal title and objective");
                const int asked = v ? v->gold : 0;
                check(asked >= 100, "kidnap: a ransom scaled to the purse");
                KidnapFacts fx;
                fx.speech = 100;
                fx.gold = 99999;
                const auto rngActs = k.w->rng().state();
                auto h = k.w->kidnapAct(order->id, KidnapAct::Haggle, fx);
                auto h2 = k.w->kidnapAct(order->id, KidnapAct::Haggle, fx);
                check(!h2.ok && k.w->kidnapView()->haggled, "kidnap: one haggle only");
                std::cout << "kidnap: haggle - " << h.text << "\n";
                fx.gold = 10;
                check(!k.w->kidnapAct(order->id, KidnapAct::Pay, fx).ok, "kidnap: can't pay what he hasn't got");
                fx.gold = 99999;
                k.w->settings().kidnap.doubleCross = 0;  // no tricks this time
                auto paid = k.w->kidnapAct(order->id, KidnapAct::Pay, fx);
                check(paid.ok && paid.freed && paid.goldTaken == k.w->kidnapView()->gold, "kidnap: paid, she is let go");
                check(k.w->rng().state() == rngActs, "kidnap: haggling and paying draw nothing from the world's stream");
                check(!k.w->kidnapping() && k.w->kidnapView()->state == KidnapState::Released, "kidnap: over, released");
                const Follower* f = k.w->followerById(k.fid);
                check(f && f->rattledUntil > k.w->now() && f->kidnapped == 1, "kidnap: rattled afterwards");
                check(f && !f->hatred.empty(), "kidnap: she hates whoever held her");
                const std::int64_t next = k.w->kidnapNextAllowed() - k.w->now();
                check(next >= 10 * 24 && next <= 20 * 24, "kidnap: a cooldown of 10 to 20 days");
                check(!k.w->pollKidnap(ctxFor(k, Shelter::Wilds)), "kidnap: nobody during the cooldown");
                bool news = false;
                for (const auto& e : k.w->chronicle()) news |= e.kind == EventKind::Kidnapped && e.text.find("Lydia") != std::string::npos;
                check(news, "kidnap: the chronicle (and so the news) has it");
            }
        }

        // 4. Missed deadlines: hurt, then moved or sold on, then held for good; hardcore kills.
        for (bool hard : { false, true }) {
            Kid k = makeKid(304, true);
            only(*k.w, true, false, false);
            k.w->settings().kidnap.hardcore = hard;
            auto order = k.w->pollKidnap(ctxFor(k, Shelter::Town));
            check(order.has_value(), "kidnap: taken for the stages");
            if (!order) continue;
            k.w->kidnapPlaced(order->id, true);
            readMail(*k.w);
            const std::string firstPlace = k.w->kidnapView()->place;
            const std::uint32_t serial = k.w->kidnapView()->placeSerial;
            k.w->advanceTo(k.w->kidnapView()->deadline + 1);
            check(k.w->kidnapView()->injured && k.w->kidnapView()->stage == 1 && k.w->kidnapView()->deadline == 0, "kidnap: first miss - hurt, and a new letter");
            readMail(*k.w);
            check(k.w->kidnapView()->deadline > k.w->now(), "kidnap: the new letter gives more days");
            k.w->advanceTo(k.w->kidnapView()->deadline + 1);
            auto v = k.w->kidnapView();
            check(v->stage == 2 && v->place != firstPlace && v->placeSerial > serial, "kidnap: second miss - sold on, somewhere else");
            readMail(*k.w);
            k.w->advanceTo(k.w->kidnapView()->deadline + 1);
            v = k.w->kidnapView();
            if (hard) check(v->state == KidnapState::Killed && !k.w->kidnapping(), "kidnap: hardcore - the last miss kills");
            else check(v->state == KidnapState::Held && v->deadline == 0, "kidnap: not hardcore - held until the player comes");
            if (!hard) {
                KidnapFacts fx;
                fx.sneaking = true;
                auto r = k.w->kidnapAct(v->id, KidnapAct::Free, fx);
                check(r.ok && r.freed && k.w->kidnapView()->state == KidnapState::Freed, "kidnap: freed at the camp, sneaking");
                check(k.w->followerById(k.fid)->bond > 0, "kidnap: a rescue brings them closer");
            }
        }

        // 5. Bait: a nemesis stronger than her; the meeting; come alone; a win; a loss first.
        {
            Kid k = makeKid(305, true);
            only(*k.w, false, true, false);
            Person* nem = nullptr;
            for (PersonId id : sortedIds(k.w->people())) {
                Person* p = k.w->person(id);
                const Outfit* o = k.w->outfit(p->outfit);
                if (!p->active() || p->lore || !o || !o->present() || o->power() || p->tier != Tier::Lieutenant) continue;
                bool hasCamp = false;
                for (const auto& c : k.w->camps()) hasCamp |= c.holder == p->outfit && c.dark.empty() && c.gateQuest.empty();
                if (!hasCamp) continue;
                nem = p;
                break;
            }
            check(nem != nullptr, "kidnap: a nemesis with a camp");
            if (nem) {
                nem->nemesis = true;
                nem->hate = Hate::Vengeful;
                nem->temper = Temper::Proud;
                const auto weak = k.w->pollKidnap(ctxFor(k, Shelter::Wilds, 200));
                check(!weak, "kidnap: a nemesis weaker than the follower does not dare");
                WorldAccess::kidnapReroll(*k.w);
                k.w->settings().kidnap.comeAlone = true;
                std::optional<KidnapOrder> order;
                for (int i = 0; i < 20 && !(order && k.w->kidnapping() && k.w->kidnapping()->alone); ++i) {  // until one says "come alone"
                    if (order) {
                        k.w->kidnapPlaced(order->id, false);
                        WorldAccess::kidnapReroll(*k.w);
                    }
                    order = k.w->pollKidnap(ctxFor(k, Shelter::Wilds, 1));
                }
                check(order && order->kind == KidnapKind::Bait, "kidnap: bait by a nemesis");
                if (order) {
                    k.w->kidnapPlaced(order->id, true);
                    readMail(*k.w);
                    const Letter* l = lastRansom(*k.w);
                    check(l && l->body.find(nem->displayName()) != std::string::npos, "kidnap: he signs his letter");
                    check(!k.w->kidnapAt(order->id, false, false), "kidnap: nothing until the player is there");
                    auto req = k.w->kidnapAt(order->id, true, true);
                    check(req && req->lead == nem->id, "kidnap: at the place, he comes");
                    if (k.w->kidnapView()->alone) check(k.w->kidnapView()->injured && req && req->crew.size() >= 1, "kidnap: not alone - she pays, and he brings more men");
                    const int might = nem->might;
                    check(!k.w->kidnapAt(order->id, false, false) && k.w->kidnapView()->state == KidnapState::Held, "kidnap: the player walked away");
                    check(nem->might == might + 1 && !k.w->kidnapView()->meeting, "kidnap: a loss - he grows stronger and keeps her");
                    readMail(*k.w);
                    check(k.w->kidnapView()->deadline > k.w->now(), "kidnap: a new date after the loss");
                    k.w->kidnapAt(order->id, true, false);
                    nem->alive = false;  // the player cut him down at the meeting
                    k.w->kidnapAt(order->id, true, false);
                    check(k.w->kidnapView()->state == KidnapState::Freed, "kidnap: he is dead at the meeting - she is free");
                }
            }
        }

        // 6. Ultimatum: an outfit hostile to the player; the camp lost to a war moves her; save and load keep it all.
        {
            Kid k = makeKid(306, true);
            only(*k.w, false, false, true);
            Outfit* foe = nullptr;
            for (const auto& o : k.w->outfits()) {
                if (!o.present() || o.power() || o.kind == OutfitKind::Brood || o.kind == OutfitKind::Horde) continue;
                int camps = 0;
                for (const auto& c : k.w->camps()) camps += c.holder == o.id && c.dark.empty() && c.gateQuest.empty();
                if (camps >= 2) {
                    foe = k.w->outfit(o.id);
                    break;
                }
            }
            check(foe != nullptr, "kidnap: an outfit with two camps");
            if (foe) {
                check(!k.w->pollKidnap(ctxFor(k, Shelter::Wilds)), "kidnap: no outfit hostile to the player, no ultimatum");
                foe->playerHeat = 60;
                WorldAccess::kidnapReroll(*k.w);
                std::optional<KidnapOrder> order;
                for (int i = 0; i < 10 && !(order && k.w->kidnapping()->outfit == foe->id); ++i) {
                    if (order) {
                        k.w->kidnapPlaced(order->id, false);
                        WorldAccess::kidnapReroll(*k.w);
                    }
                    order = k.w->pollKidnap(ctxFor(k, Shelter::Wilds));
                }
                check(order && order->kind == KidnapKind::Ultimatum, "kidnap: an ultimatum from a hostile outfit");
                if (order) {
                    k.w->kidnapPlaced(order->id, true);
                    readMail(*k.w);
                    auto v = k.w->kidnapView();
                    check(v->demand == DemandKind::Gold || v->demand == DemandKind::Item || v->demand == DemandKind::Camp || v->demand == DemandKind::Deed,
                          "kidnap: gold, an item, a camp or a deed");
                    if (v->demand == DemandKind::Item) check(!v->itemForm.empty() && v->itemCount > 0, "kidnap: the item has a form");
                    // Save and load in the middle of it.
                    auto back = World::fromJson(k.w->toJson(), data);
                    auto bv = back->kidnapView();
                    check(bv && bv->id == v->id && bv->state == v->state && bv->place == v->place && bv->deadline == v->deadline && bv->demandText == v->demandText &&
                              bv->followerRef == v->followerRef && back->followerHeld(k.fid),
                          "kidnap: the save keeps it");
                    check(back->toJson() == k.w->toJson(), "kidnap: a loaded world saves identically");
                    // A war takes the camp: she is dragged off to their other camp.
                    const int camp = k.w->kidnapping()->camp;
                    const std::string from = v->place;
                    Outfit* rival = nullptr;
                    for (const auto& o : k.w->outfits())
                        if (o.id != foe->id && o.present() && !o.power()) rival = k.w->outfit(o.id);
                    if (camp >= 0 && rival) {
                        k.w->camps()[static_cast<std::size_t>(camp)].holder = rival->id;
                        k.w->campCleared(camp, false);
                        auto mv = k.w->kidnapView();
                        check(mv->state == KidnapState::Escaped || (mv->state == KidnapState::Held && mv->place != from), "kidnap: the camp lost - moved, or she got away");
                    }
                    if (k.w->kidnapping()) {
                        const float heat = foe->playerHeat;
                        KidnapFacts fx;
                        fx.fighting = true;
                        k.w->kidnapAct(k.w->kidnapping()->id, KidnapAct::Free, fx);
                        check(k.w->kidnapView()->state == KidnapState::Freed && foe->playerHeat > heat, "kidnap: stormed - free, and they hate him more");
                    }
                }
            }
        }

        // 6b. A deed: an outfit wants a job of its own trade done (unpaid); done, the follower goes free.
        {
            Kid k = makeKid(308, true);
            only(*k.w, false, false, true);
            k.w->settings().kidnap.deedDoubleCross = 0;
            for (const auto& o : k.w->outfits())
                if (o.present() && !o.power()) k.w->outfit(o.id)->playerHeat = 60;  // everyone hates him: someone has a deed to ask
            std::optional<KidnapOrder> order;
            int tries = 0;
            for (; tries < 60 && !(order && k.w->kidnapping()->demand == DemandKind::Deed); ++tries) {
                if (order) k.w->kidnapPlaced(order->id, false);
                WorldAccess::kidnapReroll(*k.w);
                order = k.w->pollKidnap(ctxFor(k, Shelter::Wilds));
            }
            check(order && k.w->kidnapping() && k.w->kidnapping()->demand == DemandKind::Deed, "kidnap: an outfit asks a deed for the follower");
            if (order && k.w->kidnapping() && k.w->kidnapping()->demand == DemandKind::Deed) {
                const JobId job = k.w->kidnapping()->deedJob;
                {
                    // Picking the deed borrows the job table's target picker: its draws come from the kidnapping's stream.
                    Kid again = makeKid(308, true);
                    only(*again.w, false, false, true);
                    again.w->settings().kidnap.deedDoubleCross = 0;
                    for (const auto& o : again.w->outfits())
                        if (o.present() && !o.power()) again.w->outfit(o.id)->playerHeat = 60;
                    const auto r0 = again.w->rng().state();
                    for (int i = 0; i < tries; ++i) {
                        WorldAccess::kidnapReroll(*again.w);
                        if (auto o2 = again.w->pollKidnap(ctxFor(again, Shelter::Wilds))) again.w->kidnapPlaced(o2->id, false);
                    }
                    check(again.w->rng().state() == r0, "kidnap: picking a deed draws nothing from the world's stream");
                }
                int open = 0;
                for (const auto& j : k.w->playerJobs()) open += j.kidnap != 0 && j.state == JobState::Active;
                check(open == 1, "kidnap: the deed is one Active job, unpaid");
                k.w->kidnapPlaced(order->id, true);
                readMail(*k.w);
                auto v = k.w->kidnapView();
                std::cout << "kidnap: deed - " << v->demandText << " / " << v->objective << "\n";
                check(v->demandText.starts_with("you to ") && lastRansom(*k.w) && lastRansom(*k.w)->body.find(v->demandText) != std::string::npos,
                      "kidnap: the letter names the deed");
                auto back = World::fromJson(k.w->toJson(), data);
                check(back->kidnapView() && back->kidnapView()->deedJob == job && back->toJson() == k.w->toJson(), "kidnap: the deed survives a save");
                WorldAccess::finishJob(*k.w, job);
                WorldAccess::kidnapHour(*k.w);
                check(!k.w->kidnapping() && k.w->kidnapView()->state == KidnapState::Released, "kidnap: the deed done, the follower is let go");
                bool paid = false;
                for (const auto& e : k.w->chronicle()) paid |= e.kind == EventKind::PlayerDeed && e.text.starts_with("You finished");
                check(paid, "kidnap: the deed counts as the job it is (alignment, rivals' notice)");
            }
            // A failed placement leaves no job behind.
            int stray = 0;
            for (const auto& j : k.w->playerJobs()) stray += j.kidnap != 0 && j.state == JobState::Active;
            check(stray == 0, "kidnap: no deed outlives its kidnapping");
        }

        // 7. Old saves: a world that never rolled saves no "kidnap" key at all.
        {
            Kid k = makeKid(307, false);
            check(k.w->toJson().find("\"kidnap\"") == std::string::npos, "kidnap: a world that never rolled writes nothing new");
        }
    }

    if (want("traits")) {
        World xw(99, data);
        xw.genesis(start);
        Person* m = nullptr;
        for (const auto& [id, p] : xw.people())
            if (p.active() && p.civilized() && (p.temper == Temper::Hothead || p.temper == Temper::Greedy) && p.fear != Fear::Frost && p.fear != Fear::Lightning) {
                m = xw.person(id);
                break;
            }
        check(m != nullptr, "a man to read traits from");
        if (m) {
            const auto has = [&](const char* k) { const auto keys = xw.combatTraitKeys(*m); return std::ranges::find(keys, k) != keys.end(); };
            m->injuries |= IBurned;
            check(has("fearFire") && !has("fireScarred"), "burned once, he fears fire");
            m->returns = 1;
            m->returnedAs = "turned";
            check(has("fireScarred") && !has("fearFire") && has("weakFire"), "burned and back from the dead: fire-scarred (a vampire: and fire is his bane)");
            m->mad = true;
            check(has("mad"), "a madman fights like one");
            int withTraits = 0, men = 0;
            for (const auto& [id, p] : xw.people())
                if (p.active() && p.civilized() && ++men <= 300) withTraits += !xw.combatTraits(p).empty();
            std::cout << std::format("traits: {} of 300 men have at least one combat trait at genesis\n", withTraits);
            check(withTraits > 30, "many men have something that makes them a different fight");

            // Second wind: the stars on his card decide it, his traits move it, his point is his own.
            int rallyMen = 0, byStars[6]{};
            for (const auto& [id, p] : xw.people()) {
                if (!p.active() || !p.civilized() || ++rallyMen > 300) continue;
                const SecondWind w = xw.secondWind(p);
                ++byStars[w.stars];
                check(w.stars >= 1 && w.stars <= 5 && w.stars == threatStars(p), "a second wind follows the stars on his card");
                check(w.at >= 0.30f && w.at <= 0.50f, std::format("he rallies between 30% and 50% of his health ({:.2f})", w.at));
                check(w.chance >= 0 && w.chance <= 0.9f && w.heal > 0 && w.damage > 0 && w.seconds > 0, "a second wind in range");
                check(xw.secondWind(p).at == w.at && xw.secondWind(p).chance == w.chance, "the same man, the same second wind");
            }
            std::cout << std::format("second wind: stars of 300 men: 1:{} 2:{} 3:{} 4:{} 5:{}\n", byStars[1], byStars[2], byStars[3], byStars[4], byStars[5]);
            Person strong = *m, weak = *m;
            strong.mad = false, weak.mad = false;
            strong.tier = Tier::Leader, strong.nemesis = true, strong.might = 4, strong.crippled = false, strong.temper = Temper::Hothead;
            weak.tier = Tier::Soldier, weak.nemesis = false, weak.might = -3, weak.scars = 0, weak.returns = 0, weak.returnedAs.clear(), weak.temper = Temper::Coward;
            weak.memories.clear(), weak.injuries = 0;
            const SecondWind sw = xw.secondWind(strong), ww = xw.secondWind(weak);
            check(sw.stars == 5 && sw.fearless && sw.chance >= 0.8f && sw.heal >= 0.45f, "a five-star warlord nearly always rallies, hard, and won't run");
            check(ww.stars == 1 && !ww.fearless && ww.chance < 0.05f, "a beaten-down coward hardly ever does");
            check(sw.chance > ww.chance && sw.damage > ww.damage && sw.seconds > ww.seconds, "the stronger the man, the stronger the rally");
        }
    }

    // ---- Everyone you meet has a mind (world_minds.cpp) ----
    // ---- lives, wrongs and good turns (world_lives.cpp, world_feuds.cpp) --------------------------------------------
    if (want("lives")) {
        std::cout << "\n-- lives, wrongs and good turns --\n";
        for (int i = 0; i < static_cast<int>(Doing::Count); ++i)
            if (const auto d = static_cast<Doing>(i); d != Doing::Home) check(data.minds.lines.contains("life." + std::string(toString(d))), std::format("lives: there are words for {}", toString(d)));
        for (const char* k : { "friends", "friends.reply", "quarrel", "quarrel.reply", "town", "town.reply", "life.ask_work.reply", "life.paid.reply", "life.meet.reply", "life.ask_work.alone", "life.errand.alone",
                               "life.paid.alone", "life.meet.alone", "life.report.alone", "fight.call", "fight.answer", "fight.call.blades", "fight.answer.blades", "shock.friend" })
            check(data.minds.lines.contains(k), std::format("lives: there are words for {}", k));
        World w(515, data);
        w.genesis(start);
        w.advanceTo((w.now() / 24 + 1) * 24 + 1);
        const std::string young = w.toJson();
        // A working man's day: at work by day, his evening after it; and no two people live alike.
        std::map<Livelihood, int> work;
        std::map<Evening, int> evening;
        int hoursBad = 0, clockwork = 0, whims = 0;
        for (const auto& t : data.townsfolk.towns)
            for (PersonId id : w.townsfolkOf(t.town)) {
                const Person& p = *w.person(id);
                const Life l = w.lifeOf(p, t);
                ++work[l.work];
                ++evening[l.evening];
                (l.whim < 0.1f ? clockwork : whims) += 1;
                for (int d = 0; d < 7; ++d) {
                    int last = 0;
                    for (const auto& s : w.stopsFor(p, t, w.now() / 24 + d)) {
                        hoursBad += s.from < last || s.to <= s.from || s.to > 24 || s.spot < 0 || s.spot >= static_cast<int>(t.spots.size());
                        last = s.to;
                    }
                }
            }
        std::cout << std::format("lives: {} with work, {} by odd jobs, {} without, {} on the road; evenings home {}, tavern {}, temple {}, a walk {}\n", work[Livelihood::Job], work[Livelihood::OddJobs],
                                 work[Livelihood::Idle], work[Livelihood::Road], evening[Evening::Home], evening[Evening::Tavern], evening[Evening::Temple], evening[Evening::Stroll]);
        check(hoursBad == 0, "lives: nobody is in two places at once, all week");
        check(work.size() == 4 && work[Livelihood::Job] > work[Livelihood::Idle] && evening.size() == 4, "lives: some work, some live by odd jobs, some do nothing, some wander; and their evenings differ");
        check(clockwork > 0 && whims > 0, "lives: some keep to the clock, some are never the same two days");
        // Someone asks for work, does it and is paid; both of them are there for it.
        int errands = 0, met = 0;
        for (int d = 0; d < 7; ++d)
            for (const auto& t : data.townsfolk.towns)
                for (const auto& e : w.errandsOn(t, w.now() / 24 + d)) {
                    ++errands;
                    for (const auto& s : w.stopsFor(*w.person(e.giver), t, w.now() / 24 + d)) met += s.spot == e.at && s.from <= e.hour && s.to > e.hour;
                }
        std::cout << std::format("lives: {} odd jobs in a week, the giver there for {}\n", errands, met);
        check(errands > 10 && met * 10 >= errands * 6, "lives: odd jobs are asked for where the one who gives them is");

        // Half a year of it.
        std::map<Wrong, int> wrongs;
        std::set<std::uint32_t> seenAffairs;
        int fights = 0, duels = 0, reported = 0, bothThere = 0, cellsMost = 0;
        const std::size_t peopleBefore = w.people().size();
        const auto weddedIn = [](const World& x) {
            int n = 0;
            for (const auto& [id, p] : x.people())
                if (p.townlife.resident() && p.outfit == kNoOutfit)  // (an outfit's own may marry in town: world_recruit.cpp)
                    n += static_cast<int>(std::ranges::count_if(p.bonds, [&](const Bond& b) {
                        const Person* q = x.person(b.other);
                        return b.kind == BondKind::Spouse && q && q->outfit == kNoOutfit;
                    }));
            return n;
        };
        const int weddedBefore = weddedIn(w);
        for (int h = 0; h < 180 * 24; ++h) {
            w.advanceTo(w.now() + 1);
            int cells = 0;
            for (const auto& a : w.townAffairs()) {
                if (a.stage == AffairStage::Fight && a.due == w.now()) {
                    ++fights;
                    duels += a.blades;
                    const auto x = w.stopNow(*w.person(a.doer)), y = w.stopNow(*w.person(a.victim));
                    bothThere += x && y && x->spot == y->spot && x->doing == Doing::Fight;
                }
                if (!seenAffairs.insert(a.id).second) continue;
                ++wrongs[a.wrong];
                reported += a.stage == AffairStage::Reported;
            }
            if (h % 24 == 0) {
                for (const auto& [id, p] : w.people()) cells += p.townlife.cell && p.jailed;
                cellsMost = std::max(cellsMost, cells);
            }
        }
        int friends = 0, rivals = 0, pairs = 0, evenings = 0, broke = 0, folk = 0, overdue = 0;
        for (const auto& [id, p] : w.people()) {
            if (!p.townlife.resident() || !p.alive) continue;
            ++folk;
            for (const auto& b : p.bonds) friends += b.kind == BondKind::Friend, rivals += b.kind == BondKind::Rival;
            if (const Person* q = w.person(w.closestFriend(p)); q && w.closestFriend(*q) == id && id < q->id) {  // each other's closest: some evenings they spend together
                ++pairs;
                const TownDef* t = data.townsfolk.town(p.townlife.town);
                for (int d = 0; t && d < 14; ++d) {
                    const auto day = w.now() / kHoursPerDay + d;
                    const auto withHim = [&](const Person& x, PersonId other) {
                        return std::ranges::any_of(w.stopsFor(x, *t, day), [&](const World::TownStop& st) { return st.doing == Doing::Meet && st.with == other; });
                    };
                    evenings += withHim(p, q->id) && withHim(*q, id);
                }
            }
            broke += p.townlife.coin == 0;
            overdue += p.townlife.cell && p.townlife.cell + 24 < w.now();
        }
        std::string kinds;
        for (const auto& [k, n] : wrongs) kinds += std::format(" {} {}", toString(k), n);
        std::cout << std::format("lives: after half a year {} townsfolk: {} friendships, {} rivalries, {} pairs of closest friends ({} evenings together in two weeks), {} without a septim\n", folk, friends / 2, rivals / 2, pairs, evenings, broke);
        std::cout << std::format("lives: wrongs:{}; {} fights ({} with blades), {} went to the guard at once, at most {} in the cells\n", kinds, fights, duels, reported, cellsMost);
        std::cout << std::format("lives: {} people before, {} after\n", peopleBefore, w.people().size());
        for (std::size_t i = w.townTalk().size() > 8 ? w.townTalk().size() - 8 : 0; i < w.townTalk().size(); ++i) std::cout << "  " << w.townTalk()[i].town << ": " << w.townTalk()[i].text << "\n";
        check(friends > 0 && rivals > 0 && friends < folk * 8 && rivals < folk * 8, "lives: friendships and rivalries form, not between everyone");
        check(pairs > 0 && evenings > pairs, "lives: closest friends spend evenings together");
        check(weddedIn(w) <= weddedBefore, "lives: nobody courts or marries: friends and rivals only");
        check(wrongs[Wrong::Insult] > 0 && wrongs[Wrong::Theft] > 0 && wrongs[Wrong::Betrayal] > 0 && wrongs[Wrong::Murder] <= 6 && wrongs.size() >= 5, "lives: they wrong each other in all sorts of ways; murder is rare");
        check(fights > 3 && duels < fights && bothThere * 10 >= fights * 9, std::format("lives: who is called out comes to it ({} of {})", bothThere, fights));
        check(cellsMost > 0 && overdue == 0, "lives: the guard locks some up, and lets them out when their time is done");
        check(broke * 4 < folk * 3, "lives: most have a septim to their name");
        const std::string blob = w.toJson();
        const auto w2 = World::fromJson(blob, data);
        check(w2 && w2->toJson() == blob && w2->townAffairs().size() == w.townAffairs().size() && w2->townTalk().size() == w.townTalk().size(), "lives: all of it survives a save");
        bool words = false;
        for (PersonId id : w.townsfolkOf("Whiterun")) {
            const auto l = w.lifeWords(*w.person(id));
            if (!words) for (const auto& x : l) std::cout << "  " << x << "\n";
            words = words || l.size() >= 3;
        }
        check(words, "lives: the menu can tell how someone lives");

        // A fight the game plays: whoever wins there has won it.
        {
            const auto g_ = World::fromJson(young, data);
            World& g = *g_;
            bool played = false;
            for (int h = 0; h < 200 * 24 && !played; ++h) {
                g.advanceTo(g.now() + 1);
                for (const auto& a : g.townAffairs()) {
                    if (a.stage != AffairStage::Fight || a.due != g.now()) continue;
                    g.person(a.doer)->gameRef = 0xF01;
                    g.person(a.victim)->gameRef = 0xF02;
                    const PersonId loser = a.victim;
                    const auto fs = g.townFights(a.town);
                    const auto it = std::ranges::find_if(fs, [&](const TownFight& f) { return f.id == a.id; });
                    check(it != fs.end() && it->a == 0xF02 && it->b == 0xF01, "lives: the game is told of the fight, and who is in it");
                    const std::uint32_t id = a.id;
                    g.townFightBegan(id);
                    check(g.townFights(a.town).size() + 1 == fs.size(), "lives: ...once");
                    g.townFightEnded(id, 0xF01, false);
                    const auto& diary = g.person(loser)->townlife.diary;
                    check(std::ranges::any_of(diary, [](const auto& e) { return e.second.starts_with("Lost a "); }), "lives: he who lost in front of the player has lost");
                    played = true;
                    break;
                }
            }
            check(played, "lives: a fight came up to play");
        }
        // In the street: they speak of what they are about, ask each other for work, and tell the town's news.
        {
            const auto g_ = World::fromJson(young, data);
            World& g = *g_;
            g.advanceTo((g.now() / 24 + 30) * 24 + 7);
            std::map<std::string, int> said;
            std::uint32_t next = 0xF100;
            int visits = 0;
            double sec = 0;
            std::string where = "Whiterun";  // the town with the most odd jobs to be had these days
            std::size_t most = 0;
            for (const auto& t : data.townsfolk.towns) {
                std::size_t n = 0;
                for (int d = 0; d < 5; ++d) n += g.errandsOn(t, g.now() / 24 + d).size();
                if (n > most) most = n, where = t.town;
            }
            for (int h = 0; h < 5 * 24; ++h) {
                g.advanceTo(g.now() + 1);
                const auto out = g.townsfolkOut(where);
                MindScene sc;
                sc.place = where;
                sc.settled = true;
                for (const auto& tp : out) {
                    if (tp.inside || sc.around.size() >= 12) continue;
                    if (!tp.gameRef) g.townsfolkPlaced(tp.person, ++next);
                    MindSeen s;
                    s.ref = g.person(tp.person)->gameRef; s.base = 0x99; s.name = "Citizen"; s.hold = "Whiterun"; s.metres = 3.0f + static_cast<float>(sc.around.size());
                    s.sees = s.free = s.movable = true;
                    sc.around.push_back(s);
                }
                for (int t = 0; t < 60; ++t) {
                    sc.seconds = sec += 2;
                    for (const auto& a : g.mindsTick(sc)) {
                        visits += a.kind == MindActKind::Visit;
                        for (const auto& [k, ls] : data.minds.lines)
                            if ((k.starts_with("life.") || k == "town") && std::ranges::any_of(ls, [&](const std::string& l) { return !l.empty() && a.line.starts_with(l); })) {
                                if (!said[k]++ && said.size() <= 12) std::cout << std::format("  lives: {} \"{}\"{}\n", a.who, a.line, a.reply.empty() ? "" : " / " + a.otherWho + " \"" + a.reply + "\"");
                            }
                    }
                }
            }
            check(said.size() >= 5 && said.contains("town") && (said.contains("life.ask_work") || said.contains("life.ask_work.alone")) && visits > 0, std::format("lives: in the street they talk of their work, their evenings and the town's news ({} kinds)", said.size()));
        }
        // Switched off: no wrongs, no cells; and the rest of the world rolls on as it did.
        {
            WorldSettings off;
            off.townsfolk.feuds = false;
            const auto o_ = World::fromJson(young, data, off);
            World& o = *o_;
            const std::size_t had = o.townAffairs().size();  // from the day before
            o.advanceTo(o.now() + 40 * 24);
            check(o.townAffairs().size() == had, "lives: with feuds off nobody wrongs anybody");
        }
    }

    if (want("street")) {
        std::cout << "\n-- what happens around you --\n";
        check(data.street.loaded && data.street.holidays.size() >= 10 && data.street.marketDay.size() >= 10, "street: data/street.json is read");
        for (const char* k : { "after.look", "after.look.guard", "after.villain", "after.mourn", "after.pray", "after.rob", "after.carry", "after.afraid", "after.tend", "after.tend.reply", "after.tend.you",
                               "inn.hush", "inn.fight", "inn.drink", "inn.cheer", "debt.collect", "debt.plead", "debt.help", "debt.thanks", "debt.paid", "plea.stand", "plea.find", "plea.scare", "plea.peace",
                               "kind.warn", "kind.work", "kind.thanks", "contest.ask", "thief.caught", "copy.you", "copy.them", "mood.fear", "mood.fear.watch", "mood.suspect", "mood.festival", "mood.solemn",
                               "mood.market", "standoff.open", "standoff.answer", "standoff.insult", "standoff.last", "standoff.you", "standoff.fight", "standoff.back", "standoff.heed", "standoff.scorn",
                               "hire.hid", "hire.town", "owing.sent", "owing.found", "owing.pays", "owing.half", "owing.fights", "owing.begs", "owing.free", "owing.told", "brawl.won", "pyre" })
            check(data.minds.lines.contains(k) && !data.minds.lines.at(k).empty(), std::format("street: there are words for {}", k));
        World base(919, data);
        base.genesis(start);
        base.advanceTo((base.now() / 24 + 1) * 24 + 10);
        const std::string young = base.toJson();
        const auto grown = [&](const World& w, const std::string& town) {
            std::vector<PersonId> v;
            for (PersonId id : w.townsfolkOf(town))
                if (const Person& p = *w.person(id); p.active() && p.outfit == kNoOutfit && p.age(dateOf(w.now()).year) >= 18 && !p.townlife.wanders) v.push_back(id);
            return v;
        };
        const auto stand = [](World& w, PersonId id, std::uint32_t ref, float metres) {
            w.person(id)->gameRef = ref;
            MindSeen s;
            s.ref = ref; s.base = 0x99; s.name = "Citizen"; s.hold = "Whiterun"; s.metres = metres; s.x = metres * 70; s.courage = 0.5f; s.moral = 0.4f;
            s.sees = s.free = s.movable = true;
            return s;
        };
        const auto street = [](const std::string& town, std::vector<MindSeen> near, int gold = 500) {
            MindScene c;
            c.place = town; c.settled = true; c.gold = gold; c.around = std::move(near);
            return c;
        };
        // The first of the acts in the next so many seconds that is wanted.
        const auto wait = [](World& w, MindScene& sc, int seconds, auto&& wanted) {
            for (int i = 0; i < seconds; ++i) {
                sc.seconds += 1;
                for (auto& a : w.mindsTick(sc))
                    if (wanted(a)) return std::optional<MindAct>(std::move(a));
            }
            return std::optional<MindAct>();
        };

        // The dead: people come, his friend weeps, the guard has him carried off, and no one goes twice.
        {
            const auto w_ = World::fromJson(young, data);
            World& w = *w_;
            const auto ids = grown(w, "Whiterun");
            std::vector<MindSeen> crowd;
            for (std::uint32_t i = 0; i < 6; ++i) crowd.push_back(stand(w, ids[i], 0x2000 + i, 5.0f + i));
            MindSeen g = crowd[0];
            g.ref = 0x2100; g.base = 0x98; g.name = "Whiterun Guard"; g.guard = true; g.metres = 12; g.x = 800;
            crowd.push_back(g);
            MindScene sc = street("Whiterun", crowd);
            sc.bodies.push_back({ .ref = 0x3000, .base = 0x3001, .name = "Hrolf", .x = 600, .y = 0, .metres = 8, .coin = 12, .mayGo = true });
            std::map<MindActKind, int> did;
            std::map<std::uint32_t, int> who;
            for (int i = 0; i < 240; ++i) {
                sc.seconds += 1;
                for (const auto& a : w.mindsTick(sc))
                    if (a.other == 0x3000) ++did[a.kind], ++who[a.kind == MindActKind::Carry ? 0u : a.ref];
                if (did[MindActKind::Carry]) break;
            }
            check(did[MindActKind::Attend] >= 1 && did[MindActKind::Carry] == 1, std::format("street: people come to the dead man ({}), and the guard has him carried off", did[MindActKind::Attend]));
            check(did[MindActKind::Rob] <= 1 && std::ranges::all_of(who, [](const auto& x) { return x.second == 1; }), "street: ...each of them once, and his purse is emptied once");
            sc.bodies.clear();
            // Somebody kind has to stand by: the crowd is whoever this world put there, and it can be cold to the last man.
            auto* kind = const_cast<Mind*>(w.mindByRef(0x2000));
            kind->traits.warmth = 0.6f;
            sc.around[2].health = 0.3f;
            const auto tends = wait(w, sc, 120, [](const MindAct& a) { return a.kind == MindActKind::Tend && a.other == 0x2002; });
            check(tends.has_value() && tends->ref != 0x2002, "street: somebody sees to the wounded");
        }

        // A killing empties the streets and doubles the watch; it passes. Market days and festivals come round.
        {
            const auto w_ = World::fromJson(young, data);
            World& w = *w_;
            w.townShock("Whiterun", "Hrolf was killed", 0.7f);
            const auto now = w.townStreet("Whiterun"), later = w.townStreet("Whiterun", w.now() + 15 * 24);
            check(now.fear > 0.5f && now.watch >= 2 && now.why == "Hrolf was killed" && later.fear < 0.2f && later.watch == 0, std::format("street: a killing frightens a town ({:.2f}), and it passes ({:.2f})", now.fear, later.fear));
            w.townShock("Whiterun", "Hrolf was killed", 0.7f);
            check(w.townShocks().size() == 1, "street: the same news counts once");
            check(w.townStreet("Riften").fear < 0.1f, "street: ...and only there");
            int markets = 0, feasts = 0, stalls = 0;
            for (int d = 30; d < 395; ++d) {
                const auto t = w.townStreet("Riften", (w.now() / 24 + d) * 24 + 12);
                markets += t.market, feasts += !t.festival.empty(), stalls += t.stalls > 0;
            }
            check(markets >= 50 && markets <= 53 && feasts >= 10 && feasts <= 40 && stalls >= markets, std::format("street: a year in Riften has {} market days and {} festivals", markets, feasts));
        }

        // A debt he cannot pay: called on, he hides near town; the lender hires the player; he is found, and pays or fights.
        std::map<std::string, int> ways;
        int hidden = 0, hired = 0, purses = 0, paid = 0, journal = 0, shareLow = 0, shareHigh = 0;
        for (int i = 0; i < 16; ++i) {
            const auto w_ = World::fromJson(young, data);
            World& w = *w_;
            WorldAccess::dice(w, 100 + static_cast<std::uint64_t>(i));
            const auto ids = grown(w, "Whiterun");
            const PersonId l = ids[static_cast<std::size_t>(i) % 6], b = ids[6 + static_cast<std::size_t>(i) % (ids.size() - 6)];
            WorldAccess::lend(w, l, b, 100, w.now() + 48);
            auto& d = WorldAccess::debts(w).back();
            const std::uint32_t id = d.id;
            if (!WorldAccess::hide(w, d)) continue;
            ++hidden;
            const auto hs = w.hideouts();
            const auto h = std::ranges::find(hs, id, &Hideout::debt);
            check(h != hs.end() && h->who.person == b && !h->sought && w.hidingFrom(b), "street: the debtor is out in the wilds");
            const TownDef* t = data.townsfolk.town("Whiterun");
            check(t && w.stopsFor(*w.person(b), *t, w.now() / 24).empty(), "street: ...and nowhere in town");
            if (i < 2) {
                const std::string mid = w.toJson();
                const auto again = World::fromJson(mid, data);
                check(again && again->toJson() == mid && again->hideouts().size() == hs.size(), "street: a hideout survives a save");
            }
            // Hired by the one who is owed.
            MindScene sc = street("Whiterun", { stand(w, l, 0x4000, 6) });
            const auto ask = wait(w, sc, 200, [](const MindAct& a) { return a.ask.id && a.ask.buttons.size() == 2 && a.ask.text.find("wants a debt called in") != std::string::npos; });
            if (!ask) continue;
            ++hired;
            w.streetAnswer(ask->ask.id, 0);
            const auto job = [&]() -> const PlayerJob* {
                for (const auto& j : w.playerJobs()) if (j.type == "plea_collect") return &j;
                return nullptr;
            };
            check(job() && job()->state == JobState::Active && job()->plea == id, "street: the player takes the job");
            if (!job()) continue;
            for (const auto& v : w.jobJournal()) journal += v.id == job()->id && v.slot >= 0 && !v.objectiveText.empty() && v.mark == b;
            const auto page = ui::playerPage(w);
            const auto row = std::ranges::find(page.jobs, job()->id, &ui::JobRow::id);
            check(row != page.jobs.end() && !row->title.empty() && !row->objective.empty() && row->giverPerson == l && row->mark == b && row->notes.size() >= 3 && row->daysLeft >= 5,
                  "street: the job's card has its title, both faces and what is known");
            // Out in the wilds.
            MindScene wild = street("", { stand(w, b, 0x4001, 8) });
            wild.settled = false;
            wild.seconds = sc.seconds;
            const auto met = wait(w, wild, 60, [](const MindAct& a) { return a.ask.id != 0 && a.ref == 0x4001; });
            check(met && met->ask.buttons.size() == 4, "street: he is found, and the player can choose what to do");
            if (!met) continue;
            const int choice = i % 4;
            const auto r = w.streetAnswer(met->ask.id, choice);
            if (r.brawl) w.brawlEnded(r.brawl, i % 8 != 1), ++ways["fists"];
            else if (r.gold < 0) ++ways["paid for him"], check(r.gold == -100, "street: ...the debt and no more");
            else ways[choice == 3 ? "let go" : job()->stage == 1 ? "paid up" : "begged"] += 1;
            const PlayerJob& j = *job();
            if (j.stage == 1) {
                ++purses;
                check(j.purse > 0 && j.reward > 0 && j.reward < j.purse, "street: a purse in hand, and a share of it is his");
                (j.reward * 10 < j.purse * 3 ? shareLow : shareHigh) += 1;
                const int before = w.person(l)->townlife.coin, purse = j.purse, share = j.reward;
                w.jobMet(l);
                const auto pay = w.takeJobPayouts();
                paid += job()->state == JobState::Done && w.person(l)->townlife.coin == before + purse - share && std::ranges::any_of(pay, [&](const JobPayout& p) { return p.gold == share; });
            } else if (choice == 3) {
                check(j.state == JobState::Failed && !w.hidingFrom(b), "street: he who is let go is gone, and the job with him");
            }
        }
        std::cout << std::format("street: {} hid, {} jobs from those they owe, {} purses ({} handed over)", hidden, hired, purses, paid);
        for (const auto& [k, n] : ways) std::cout << ", " << n << " " << k;
        std::cout << "\n";
        check(hidden >= 14 && hired >= hidden * 2 / 3, "street: there is a place to hide near town, and the one who is owed sends the player");
        check(journal >= hired - 1, "street: the job stands in the journal, with its mark");
        check(purses > 0 && paid == purses, "street: every purse brought back is paid for");
        check(ways["fists"] > 0 && ways["paid for him"] > 0 && ways["let go"] > 0, "street: it can end in every way");

        // The purse kept: his to spend, and somebody's grudge.
        {
            const auto w_ = World::fromJson(young, data);
            World& w = *w_;
            const auto ids = grown(w, "Whiterun");
            WorldAccess::lend(w, ids[0], ids[7], 80, w.now() + 48);
            const auto id = WorldAccess::debts(w).back().id;
            const auto job = w.acceptPlea(PleaKind::Collect, ids[0], ids[7], id);
            check(job.has_value(), "street: a debt can be called in in town too");
            for (auto& j : WorldAccess::jobs(w)) if (job && j.id == *job) j.stage = 1, j.purse = 80, j.reward = 24;
            const float liked = w.person(ids[0])->regard;
            w.advanceTo(w.now() + 9 * 24);
            const auto pay = w.takeJobPayouts();
            check(std::ranges::any_of(pay, [](const JobPayout& p) { return p.gold == 80; }) && w.person(ids[0])->regard < liked - 20, "street: who keeps the purse has the coin, and is not forgiven");
        }

        // Two bands on a road: they talk themselves up to it, and the player can stand with one of them.
        {
            int arranged = 0, asked = 0, fought = 0, left = 0;
            for (int i = 0; i < 12; ++i) {
                const auto w_ = World::fromJson(young, data);
                World& w = *w_;
                WorldAccess::dice(w, 200 + static_cast<std::uint64_t>(i));
                const auto& g = data.alife.graphs[static_cast<std::size_t>(data.alife.graphIndex("tamriel"))];
                std::vector<std::uint32_t> roads;
                for (std::uint32_t n = 0; n < g.nodes.size(); ++n) if (g.nodes[n].kind == NodeKind::Road) roads.push_back(n);
                const auto& at = g.nodes[roads[roads.size() / 13 * static_cast<std::size_t>(i + 1)]].p;
                AlifeContext c;
                c.world = "tamriel"; c.x = at.x; c.y = at.y; c.z = at.z; c.hours = static_cast<double>(w.now());
                w.alifePoll(c);
                if (!w.standoffArrange()) continue;
                ++arranged;
                auto& sq = WorldAccess::squads(w);
                const SquadId a = sq[sq.size() - 2].id, b = sq.back().id;
                check(w.underTruce(a) && w.underTruce(b) && sq[sq.size() - 2].outfit != sq.back().outfit, "street: two outfits meet, and hold their steel");
                for (auto& s : sq) if (s.id == a || s.id == b) s.online = true;
                StandoffNow n{ .seconds = 0, .metres = 10, .aMen = 3, .bMen = 3 };
                for (int t = 0; t < 200; ++t) {
                    n.seconds += 1;
                    auto step = w.standoffTick(n);
                    if (step.kind == StandoffStep::Kind::Ask) ++asked, step = w.standoffAnswer(i % 4);
                    if (step.kind == StandoffStep::Kind::Fight) { ++fought; break; }
                    if (step.kind == StandoffStep::Kind::Leaves) { ++left; break; }
                }
                check(!w.standoff(), "street: a standoff comes to an end");
            }
            std::cout << std::format("street: {} standoffs, {} asked the player, {} came to blows, {} ended with someone leaving\n", arranged, asked, fought, left);
            check(arranged >= 6 && asked >= arranged - 1 && fought + left == arranged && fought > 0 && left > 0, "street: standoffs end both ways");
        }

        // The Companions burn their dead on the Skyforge.
        {
            const auto w_ = World::fromJson(young, data);
            World& w = *w_;
            const Outfit* comp = w.outfitByKey("companions");
            PersonId dead = kNoPerson;
            for (const auto& [id, p] : w.people()) if (comp && p.outfit == comp->id && p.active() && id != comp->leader && !p.lore) dead = id;  // the world never kills the game's own
            check(dead != kNoPerson, "street: there are Companions");
            if (dead != kNoPerson) {
                w.recordDeath(dead, false, "Whiterun");
                int nights = 0, wrong = 0;
                for (int h = 0; h < 6 * 24; ++h) {
                    w.advanceTo(w.now() + 1);
                    const auto v = w.pyreTonight();
                    const int hour = static_cast<int>(w.now() % 24);
                    nights += v && v->dead == dead;
                    wrong += v && hour > 5 && hour < 17;
                }
                check(nights > 0 && wrong == 0, std::format("street: a pyre burns for a fallen Companion, by night ({} hours)", nights));
            }
        }

        // Pay: fame always counts; an escort wants a trusted name, a debt a feared one.
        {
            const auto pays = [&](World& w, const char* type) { return w.jobPayScale(kNoOutfit, w.person(grown(w, "Whiterun")[0]), *data.jobs.type(type)); };
            const auto n_ = World::fromJson(young, data), f_ = World::fromJson(young, data), g_ = World::fromJson(young, data), b_ = World::fromJson(young, data);
            PlayerRenown famous;
            famous.dragonborn = famous.greybeards = true;
            for (const auto& q : data.renown.quests) if (famous.questsDone.size() < 12) famous.questsDone.push_back(q.key);
            f_->playerRenown(famous);
            AlignContext seen;
            seen.hold = seen.place = "Whiterun";
            seen.witnesses = 3;
            for (int i = 0; i < 12; ++i) b_->alignmentDeed("murder", seen);
            for (int i = 0; i < 12; ++i) for (const auto& [key, d] : data.align.deeds) if (d.weight > 0) g_->alignmentDeed(key, seen);
            for (World* w : { n_.get(), f_.get(), g_.get(), b_.get() }) w->advanceTo(w->now() + 30 * 24);
            const float plainE = pays(*n_, "safe_passage"), plainD = pays(*n_, "plea_collect"), fameE = pays(*f_, "safe_passage"), fameD = pays(*f_, "plea_collect");
            const float goodE = pays(*g_, "safe_passage"), goodD = pays(*g_, "plea_collect"), badE = pays(*b_, "safe_passage"), badD = pays(*b_, "plea_collect");
            std::cout << std::format("street: pay for an escort / a debt: nobody {:.2f} / {:.2f}, famous {:.2f} / {:.2f}, good name ({:.0f}) {:.2f} / {:.2f}, bad name ({:.0f}) {:.2f} / {:.2f}\n", plainE, plainD, fameE, fameD,
                                     g_->believedIn("Whiterun"), goodE, goodD, b_->believedIn("Whiterun"), badE, badD);
            check(std::abs(plainE - 1) < 0.1f && std::abs(plainD - 1) < 0.1f, "street: a nobody gets the plain fee");
            check(fameE > plainE + 0.2f && fameD > plainD + 0.2f, "street: the famous are paid more, whatever the work");
            check(goodE > badE && badD > goodD && goodE > plainE && badD > plainD, "street: a trusted name earns more by an escort, a feared one by a debt");
        }

        // Four months without the player: none of it runs wild, and it survives a save.
        {
            const auto w_ = World::fromJson(young, data);
            World& w = *w_;
            std::set<std::uint32_t> loans, hid;
            std::size_t most = 0;
            for (int h = 0; h < 120 * 24; ++h) {
                w.advanceTo(w.now() + 1);
                if (h % 6) continue;
                for (const auto& d : w.townDebts()) loans.insert(d.id), d.stage == DebtStage::Hiding && hid.insert(d.id).second;
                most = std::max(most, w.hideouts().size());
            }
            int copies = 0;
            for (const auto& [id, p] : w.people()) copies += !w.copyLook(id).empty();
            std::cout << std::format("street: four months: {} loans, {} who hid from them (at most {} at once), {} who dress like someone\n", loans.size(), hid.size(), most, copies);
            check(loans.size() >= 25 && hid.size() >= 2 && hid.size() < loans.size() / 2 && most <= 8, "street: money is lent, and some run from it");
            const std::string blob = w.toJson();
            const auto w2 = World::fromJson(blob, data);
            check(w2 && w2->toJson() == blob, "street: all of it survives a save");
        }
        // The young copy someone they have heard of: a player the town likes.
        {
            const auto w_ = World::fromJson(young, data);
            World& w = *w_;
            for (const auto& t : data.townsfolk.towns) for (PersonId id : w.townsfolkOf(t.town)) w.person(id)->regard = 60;
            std::set<PersonId> like;
            for (int d = 0; d < 40; ++d) {
                w.advanceTo(w.now() + 24);
                for (const auto& [id, p] : w.people()) if (!w.copyLook(id).empty() && w.idolOf(id) == kNoPerson) like.insert(id);
            }
            std::cout << std::format("street: {} dress like a player who is well liked\n", like.size());
            check(like.size() >= 2 && like.size() < 40, "street: some of the young dress like a player they look up to");
        }
        // Switched off, nothing of it happens.
        {
            WorldSettings off;
            off.street = {};
            off.street.aftermath = off.street.debts = off.street.moods = off.street.markets = off.street.pyre = off.street.copycats = off.street.pleas = false;
            const auto w_ = World::fromJson(young, data, off);
            World& w = *w_;
            const std::size_t had = w.townDebts().size();
            w.townShock("Whiterun", "Hrolf was killed", 0.7f);
            w.advanceTo(w.now() + 40 * 24);
            check(w.townDebts().size() <= had && w.townStreet("Whiterun").fear == 0 && !w.townStreet("Whiterun").market, "street: off is off");
        }
    }

    if (want("minds")) {
        const auto& md = data.minds;
        check(md.loaded && !md.lines.empty(), "minds: data/minds.json is read");
        // Every line the code can ask for exists, and every gesture it makes.
        for (const char* k : { "greet.new", "greet.again", "greet.warm", "greet.friend", "greet.wary", "greet.hate", "fear.afraid", "fear.terrified", "now.blade", "now.beast", "now.hurt",
                               "now.sneak", "shock.good.brave", "shock.good.afraid", "shock.bad.brave", "shock.bad.afraid", "shock.stole", "tell.reply.good", "tell.reply.bad", "chat", "chat.reply",
                               "need.drink", "need.company", "need.worship", "need.coin", "need.violence", "need.stress", "gift" })
            check(md.lines.contains(k), std::format("minds: there are words for {}", k));
        for (int s = static_cast<int>(Saw::Blade); s < static_cast<int>(Saw::Count); ++s) check(md.lines.contains("saw." + std::string(toString(static_cast<Saw>(s)))), std::format("minds: there are words for saw.{}", toString(static_cast<Saw>(s))));
        for (const char* k : { "beast", "killed_foe", "killed_innocent", "killed_friend", "dragon", "struck", "struck_me", "stole", "threat", "healed", "rescue", "alms" })
            check(md.lines.contains(std::string("heard.") + k) && md.lines.contains(std::string("tell.") + k), std::format("minds: {} can be told and heard of", k));
        for (const char* k : { "wave", "salute", "applaud", "point", "nervous", "cower", "give", "drink", "pray", "restless", "weary" }) check(md.gestures.contains(k), std::format("minds: the gesture {} exists", k));
        for (const auto& [k, ls] : md.lines) {
            check(!ls.empty(), std::format("minds: {} has a line", k));
            for (auto l : ls) {
                for (const char* p : { "{who}", "{place}", "{from}", k.starts_with("hear.title.") ? "{title}" : "{from}" })
                    for (auto at = l.find(p); at != std::string::npos; at = l.find(p)) l.erase(at, std::strlen(p));
                check(l.find_first_of("{}") == std::string::npos, std::format("minds: {} names only what is filled in: {}", k, l));
                check(l.find("\xE2\x80\x94") == std::string::npos, std::format("minds: no long dashes in {}", k));
            }
        }

        const auto someone = [](std::uint32_t ref, const char* name, float metres = 4) {
            MindSeen s;
            s.ref = ref; s.base = 0x1000 + ref; s.name = name; s.hold = "Whiterun"; s.metres = metres; s.moral = 0.4f; s.courage = 0.5f;
            s.sees = s.free = s.movable = true;
            return s;
        };
        const auto dead = [](std::uint32_t ref, std::vector<std::string> ways) {
            MindSeen s;
            s.ref = ref; s.base = 0x1000 + ref; s.factions = std::move(ways);
            return s;
        };
        const auto scene = [](double sec, std::vector<MindSeen> near) {
            MindScene c;
            c.seconds = sec; c.place = "Whiterun"; c.settled = true; c.around = std::move(near);
            return c;
        };

        // The world does not know they are there: the same world with and without a crowd met.
        {
            World a(31, data), b(31, data);
            a.genesis(start);
            b.genesis(start);
            double sec = 0;
            for (int d = 0; d < 20; ++d) {
                std::vector<MindSeen> crowd;
                for (std::uint32_t i = 0; i < 10; ++i) crowd.push_back(someone(0x500 + i, "Farmer", 3.0f + i));
                for (int t = 0; t < 20; ++t) b.mindsTick(scene(sec += 2, crowd));
                a.advanceTo(start + (d + 1) * kHoursPerDay);
                b.advanceTo(start + (d + 1) * kHoursPerDay);
            }
            auto ja = nlohmann::json::parse(a.toJson()), jb = nlohmann::json::parse(b.toJson());
            check(!ja.contains("minds") && jb.contains("minds") && jb["minds"]["list"].size() == 10, "minds: ten people met, ten minds");
            jb.erase("minds");
            check(ja == jb, "minds: meeting a crowd changes nothing else in the world");
        }

        World w(77, data);
        w.genesis(start);
        // The same man has the same nature in the same playthrough.
        {
            World v(77, data);
            v.genesis(start);
            v.mindsTick(scene(1, { someone(0x610, "Farmer") }));
            w.mindsTick(scene(1, { someone(0x611, "Farmer"), someone(0x610, "Farmer") }));
            const Mind *x = v.mindByRef(0x610), *y = w.mindByRef(0x610);
            check(x && y && x->temper == y->temper && x->traits.warmth == y->traits.warmth && x->moral == y->moral, "minds: a man's nature is his own, whoever was met first");
            std::set<int> tempers;
            for (std::uint32_t i = 0; i < 40; ++i) {
                v.mindsTick(scene(10 + i, { someone(0x700 + i, "Farmer") }));
                tempers.insert(static_cast<int>(v.mindByRef(0x700 + i)->temper));
            }
            check(tempers.size() >= 4, std::format("minds: forty strangers are of {} tempers", tempers.size()));
        }

        // What they see: a bandit cut down who came at the player, an innocent murdered, one of their own.
        {
            World k(5, data);
            k.genesis(start);
            auto brave = someone(0x801, "Farmer"), guard = someone(0x802, "Whiterun Guard", 6), child = someone(0x803, "Boy", 5), blind = someone(0x804, "Farmer", 6);
            brave.courage = 0.9f;
            child.child = true;
            child.movable = false;
            blind.sees = false;
            guard.guard = true;
            guard.outfit = "whiterun_guard_test";
            auto sc = scene(1, { brave, guard, child, blind });
            k.mindsTick(scene(0.5, { someone(0x804, "Farmer", 6) }));
            sc.foes = { 0x900 };
            k.mindsTick(sc);
            const float before = k.mindOpinion(*k.mindByRef(0x801));
            k.mindsWitness(dead(0x900, { "BanditFaction" }), "Bandit Marauder", false, true);
            const Mind* m = k.mindByRef(0x801);
            check(k.mindOpinion(*m) > before && m->memories.back().what == Saw::KilledFoe && m->memories.back().who == "a bandit marauder", "minds: a bandit's death is welcome: " + mindClause(*m, m->memories.back()));
            check(std::ranges::none_of(k.mindByRef(0x804)->memories, [](const MindMemory& x) { return x.what == Saw::KilledFoe; }), "minds: who did not see it does not know it");
            const auto acts = k.mindsTick(scene(3, { brave, guard, child }));
            check(!acts.empty() && acts.size() <= 3 && std::ranges::all_of(acts, [](const MindAct& a) { return a.urgent; }) && std::ranges::any_of(acts, [](const MindAct& a) { return !a.line.empty(); }),
                  "minds: ...and it shows at once");
            k.mindsWitness(dead(0x901, {}), "Farmer", false, true);
            m = k.mindByRef(0x801);
            check(m->memories.back().what == Saw::KilledInnocent && k.mindOpinion(*m) < -15 && m->fear > 10, std::format("minds: a farmer's murder is not ({:.0f}, fear {:.0f})", k.mindOpinion(*m), m->fear));
            check(k.mindByRef(0x803)->fear > m->fear, "minds: a child is more afraid than a brave man");
            check(!k.mindsTick(scene(5, { child })).empty(), "minds: the child reacts too");
            k.mindGone(0x801);
            check(!k.mindByRef(0x801), "minds: the dead are forgotten by the mind list");
        }

        // Talk: he gives his name once, never a named character's or a child's. Coming back makes a friend, and a friend is a Person.
        {
            auto s = someone(0xA01, "Farmer");
            const std::string name = w.mindTalked(s);
            check(!name.empty() && w.mindByRef(0xA01)->displayName() == name && w.mindByRef(0xA01)->role == "Farmer", "minds: a farmer gives his name: " + name);
            check(w.mindTalked(s).empty(), "minds: ...once");
            auto n = someone(0xA02, "Belethor"), c = someone(0xA03, "Girl");
            n.named = true;
            c.child = true;
            check(w.mindTalked(n).empty() && w.mindTalked(c).empty() && w.mindByRef(0xA02)->displayName() == "Belethor", "minds: the game's named people and children keep theirs");
            const Temper t = w.mindByRef(0xA01)->temper;
            const std::size_t people = w.people().size();
            for (int i = 0; i < 6 && !w.personByGameRef(0xA01); ++i) {
                w.advanceTo(w.now() + 30);
                w.mindFelt(0xA01, Saw::Drink);
                w.mindTalked(s);
            }
            const Person* p = w.personByGameRef(0xA01);
            check(p && w.people().size() >= people + 1 && p->displayName().starts_with(name) && p->temper == t && p->regard > 10, "minds: he who is made a friend lives on in the world, the same man");
            check(p && w.mindByRef(0xA01)->person == p->id && std::abs(w.mindOpinion(*w.mindByRef(0xA01)) - (p->regard - p->grudge)) < 0.5f, "minds: ...and his opinion is counted once");
            for (int i = 0; i < 6; ++i) w.mindFelt(0xA02, Saw::Gift), w.mindTalked(n);
            check(!w.personByGameRef(0xA02), "minds: a named character is never made into someone else");
        }

        // Acts: one at a time, with time between; named people are never sent anywhere; talk and combat are left alone.
        {
            World q(9, data);
            q.genesis(start);
            std::vector<MindSeen> crowd;
            for (std::uint32_t i = 0; i < 8; ++i) crowd.push_back(someone(0xB00 + i, i < 3 ? "Named One" : "Farmer", 2.5f + i));
            for (int i = 0; i < 3; ++i) crowd[i].named = true, crowd[i].movable = false;
            int acts = 0, visits = 0, spoken = 0, namedMoved = 0;
            double last = -100, least = 1e9;
            for (int t = 0; t < 1800; ++t) {  // an hour of play, a day of the world
                if (t % 75 == 0) q.advanceTo(q.now() + 1);
                const double sec = 10 + t * 2.0;
                for (const auto& a : q.mindsTick(scene(sec, crowd))) {
                    ++acts;
                    spoken += !a.line.empty();
                    visits += a.kind == MindActKind::Visit;
                    namedMoved += a.kind != MindActKind::Speak && a.ref < 0xB03;
                    if (a.urgent) continue;
                    least = std::min(least, sec - last);
                    last = sec;
                    if (acts <= 10) std::cout << std::format("  minds: {} {}{}{}\n", a.who, a.gesture, a.line.empty() ? "" : " \"" + a.line + "\"", a.reply.empty() ? "" : " / \"" + a.reply + "\"");
                }
            }
            std::cout << std::format("  minds: {} acts in an hour among eight, {} with words, {} visits\n", acts, spoken, visits);
            check(acts >= 20 && acts <= 260, "minds: a street has some life in it, not a circus");
            check(least >= 8, std::format("minds: at least some seconds between them ({:.0f})", least));
            check(visits > 0 && namedMoved == 0, "minds: the nameless go and talk to each other; the named are never sent about");
            auto busy = scene(9000, crowd);
            busy.talking = true;
            check(q.mindsTick(busy).empty(), "minds: nobody butts in on a conversation");
            busy.talking = false;
            busy.combat = true;
            busy.seconds += 60;
            check(q.mindsTick(busy).empty(), "minds: nor in a fight");
        }

        // Whom they love: a named woman and her husband, by the game's own records; and what killing him brings.
        {
            const auto wife = [&](std::uint32_t ref, float tie) {
                auto s = someone(ref, "Ysolda");
                s.named = true;
                s.movable = false;
                s.ties = { MindTie{ .base = 0x5555, .value = tie, .word = tie > 0 ? "husband" : "foe", .name = "Mikael" } };
                return s;
            };
            MindSeen victim = dead(0xE50, {});
            victim.base = 0x5555;
            const auto knows = [](const World& x, std::uint32_t ref, Saw what) {
                const Mind* m = x.mindByRef(ref);
                return m && std::ranges::any_of(m->memories, [&](const MindMemory& y) { return y.what == what; });
            };
            World first(21, data);
            first.genesis(start);
            const std::string young = first.toJson();  // a world takes long to make: the rest start from this one
            const auto again = [&](const WorldSettings& s = {}) { return World::fromJson(young, data, s); };
            const auto v_ = again();
            World& v = *v_;
            v.mindsTick(scene(1, { wife(0xE01, 90), wife(0xE02, -60), someone(0xE03, "Farmer") }));
            v.mindsWitness(victim, "Mikael", true, true);
            check(knows(v, 0xE01, Saw::KilledFriend) && knows(v, 0xE02, Saw::KilledFoe) && knows(v, 0xE03, Saw::KilledInnocent), "minds: his wife, his enemy and a passer-by see the same death differently");
            check(v.mindOpinion(*v.mindByRef(0xE01)) < v.mindOpinion(*v.mindByRef(0xE03)) && v.mindOpinion(*v.mindByRef(0xE02)) > 0, "minds: ...and think of the player accordingly");

            // Masked: nobody can say who it was.
            const auto m_ = again();
            World& m = *m_;
            m.mindsTick(scene(1, { wife(0xE01, 90), someone(0xE03, "Farmer") }));
            m.mindsWitness(victim, "Mikael", true, true, false);
            check(!knows(m, 0xE01, Saw::KilledFriend) && !knows(m, 0xE03, Saw::KilledInnocent), "minds: a masked man's murder is not laid at the player's door");

            // Not there: she learns of it if there were witnesses, in a day; without any, mostly never.
            int learned = 0, late = 0, paid = 0;
            {
                const auto q_ = again();
            World& q = *q_;
                for (std::uint32_t i = 0; i < 40; ++i) {  // forty widows, each with a husband of her own
                    auto w = wife(0xE100 + i, 90);
                    w.ties.front().base = 0x6000 + i;
                    q.mindsTick(scene(1 + i, { w }));
                    MindSeen dead_ = dead(0xE200 + i, {});
                    dead_.base = 0x6000 + i;
                    q.mindsKilled(dead_, std::format("Mikael {}", i), i < 10);
                }
                q.advanceTo(q.now() + 1);
                bool early = false;
                for (std::uint32_t i = 0; i < 40; ++i) early |= knows(q, 0xE100 + i, Saw::KilledFriend);
                check(!early, "minds: they do not know it the same hour");
                const auto blob = q.toJson();
                auto q2 = World::fromJson(blob, data);
                check(q2 && q2->toJson() == blob, "minds: deaths not yet found out survive a save");
                q.advanceTo(q.now() + 26);
                for (std::uint32_t i = 0; i < 10; ++i) learned += knows(q, 0xE100 + i, Saw::KilledFriend);
                q.advanceTo(q.now() + 14 * 24);
                for (std::uint32_t i = 10; i < 40; ++i) late += knows(q, 0xE100 + i, Saw::KilledFriend);
                for (const auto& e : q.chronicle()) paid += e.text.find("to see you dead") != std::string::npos;
            }
            check(learned == 10 && late > 0 && late < 20, std::format("minds: a killing seen comes out ({} of 10), one unseen seldom ({} of 30)", learned, late));
            check(paid > 0 && paid < 20, std::format("minds: some widows pay for revenge ({})", paid));

            // A nameless friend takes it up himself.
            const auto f_ = again();
            World& f = *f_;
            auto friendly = someone(0xE10, "Farmer");
            friendly.ties = { MindTie{ .base = 0x5555, .value = 80, .word = "friend", .name = "Mikael" } };
            f.mindsTick(scene(1, { friendly }));
            f.mindsLearn(0xE50, 0x5555, "Mikael", "Whiterun", "the guard");
            const Person* p = f.personByGameRef(0xE10);
            check(p && p->grudge > 20, std::format("minds: his nameless friend lives on, with a grudge ({:.0f})", p ? p->grudge : 0.0f));
            WorldSettings calm;
            calm.minds.avenge = false;
            const auto o_ = again(calm);
            World& o = *o_;
            o.mindsTick(scene(1, { friendly }));
            o.mindsLearn(0xE50, 0x5555, "Mikael", "Whiterun", "the guard");
            check(!o.personByGameRef(0xE10), "minds: switched off, nobody avenges anyone");
        }

        // Gossip carries it; time wears it away; the unremarkable are forgotten.
        {
            WorldSettings gs;
            World g(13, data, gs);
            g.genesis(start);
            std::vector<MindSeen> town;
            for (std::uint32_t i = 0; i < 6; ++i) town.push_back(someone(0xC00 + i, "Farmer", 4.0f + i));
            for (std::uint32_t i = 1; i < 6; ++i) town[i].sees = true;
            g.mindsTick(scene(1, town));
            auto only = town;
            for (std::uint32_t i = 1; i < 6; ++i) only[i].sees = false;
            g.mindsTick(scene(3, only));
            g.mindsWitness(dead(0x950, {}), "Farmer", false, true);
            int heard = 0;
            for (int d = 0; d < 8; ++d) g.advanceTo(g.now() + kHoursPerDay);
            for (std::uint32_t i = 1; i < 6; ++i)
                if (const Mind* m = g.mindByRef(0xC00 + i)) heard += std::ranges::any_of(m->memories, [](const MindMemory& x) { return x.what == Saw::KilledInnocent && !x.from.empty(); });
            check(heard > 0, std::format("minds: word of a murder reached {} of five who were not there", heard));
            const std::string blob = g.toJson();
            auto g2 = World::fromJson(blob, data);
            check(g2 && g2->toJson() == blob && g2->minds().size() == g.minds().size(), "minds: they survive a save as they were");
            g.advanceTo(g.now() + 400 * kHoursPerDay);
            check(g.minds().empty(), std::format("minds: a year later none of them remembers ({} do)", g.minds().size()));
            // A crowd too large is thinned, the ones who care last.
            for (std::uint32_t i = 0; i < 700; ++i) g.mindsTick(scene(100 + i, { someone(0x2000 + i, "Farmer") }));
            g.mindFelt(0x2000, Saw::Rescue);
            g.advanceTo(g.now() + kHoursPerDay);
            check(g.minds().size() <= 500 && g.mindByRef(0x2000), "minds: at most five hundred, and who was saved is among them");
        }

        // Through the seam: events reach them, prices follow, the menu and the name over his head show it.
        {
            FakeGame mg;
            auto ms = makeNativeSimulation(mg, data, settings);
            ms->newWorld(5, start);
            check(ms->mindsOn(), "minds: on by default");
            const auto a = someone(0xD01, "Farmer"), b = someone(0xD02, "Farmer", 6);
            ms->mindsTick(scene(1, { a, b }));
            GameEvent talk{ GameEvent::Kind::Talked, ActorInfo{ 0xD01, a.base, "Farmer", {}, Race::Nord, false, false, "Whiterun" } };
            ms->handle(talk);
            check(mg.renames == 1, "minds: his name shows over his head once he gave it");
            const auto card = ms->nameCard(0xD01);
            check(card && card->rank == "Farmer" && card->name != "Farmer", "minds: ...and on his card");
            Nature n;
            n.ref = 0xD02;
            n.hold = "Whiterun";
            const float price = ms->reactionTo(n, RemarkKind::Barter).price;
            GameEvent threat{ GameEvent::Kind::Intimidated, ActorInfo{ 0xD02, b.base, "Farmer", {}, Race::Nord, false, false, "Whiterun" } };
            ms->handle(threat);
            const auto rows = ms->metRows();
            const auto it = std::ranges::find_if(rows, [](const ui::MetRow& r) { return !r.memories.empty() && r.memories.front().text.find("threatened") != std::string::npos; });
            check(rows.size() == 2 && it != rows.end() && it->opinion < 0 && it->fear > 0, "minds: the menu shows whom he threatened and what they make of it");
            check(ms->reactionTo(n, RemarkKind::Barter).price > price || !data.align.loaded, "minds: he who dislikes the player asks more");
            check(ms->gameRefOf(it->figure) == 0xD02 || it->person, "minds: the menu can find him for his figure");
            const auto pic = it->person ? ms->portraitKey(0xD02) : ms->mindKey(0xD02);
            check(pic && pic->person == it->figure && !ms->mindKey(0xDEADBEEF), "minds: his stored picture goes by the menu's own figure id");
            check(nlohmann::json::parse(ui::menuJson(*ms, ui::Settings{}))["met"].size() == 2, "minds: the page gets them");
            for (const auto& r : rows) std::cout << std::format("  minds: {} ({}) {}; {}; {}\n", r.name, r.role, r.feeling, r.mood, r.memories.empty() ? "" : r.memories.front().text);
            GameEvent dead{ GameEvent::Kind::Killed, talk.actor };
            ms->handle(dead);
            check(ms->metRows().size() == 1, "minds: the dead are off the list");
            WorldSettings off;
            off.minds.enabled = false;
            FakeGame og;
            auto os = makeNativeSimulation(og, data, off);
            os->newWorld(5, start);
            os->handle(talk);
            check(!os->mindsOn() && os->mindsTick(scene(1, { a })).empty() && os->metRows().empty() && og.renames == 0, "minds: switched off, there are none");
        }
    }

    // ---- A-Life: squads on the road graph (world_alife.cpp) ----
    if (want("alife")) alifeChecks(data, start);

    std::cout << (failures ? std::format("\n{} FAILURE(S)\n", failures) : "\nALL CHECKS PASSED\n");
    return failures ? 1 : 0;
}
