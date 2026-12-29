// Creatures: which ones the load order adds, for hunting notices (docs/DESIGN.md "Work in the papers"), and their drawings.
//
// The bestiary (AddFromLoadOrder, once, before the simulation is made): a mod's creature may be named in a notice when it is
// one the player can already meet (some leveled list has it), would attack him, and has a plain name of its own. One of each
// race, the one with the shortest name ("Goblin", not "Goblin Shaman").
//
// The drawing: while a paper that shows it is open, a live one of them stands below the player for a moment, as standins.cpp
// does with people, so it has whatever model and textures the mod list gives it. It is stood in its own idle, pictured from
// in front, and drawn by gb/sketch.h like the faces in the papers. Taken anew once a session, so a change of mods shows.
// Never while the game runs: below the player is in plain view from the foot of a hill, as under Dragonsreach (a player's
// report on 0.1.9: a daedroth stood still in Whiterun through a whole fight).
#include "state.h"

#include <algorithm>
#include <chrono>
#include <map>
#include <set>

namespace grudge::beasts {
namespace {

using Clock = std::chrono::steady_clock;
using namespace std::chrono_literals;

constexpr float kUnder = 1500.0f;   // below the player's feet
constexpr auto kPatience = 8s;      // for its 3D to load
constexpr auto kAnswer = 20s;       // for its picture
constexpr auto kAgain = 120s;       // after a failure
constexpr std::uint32_t kSide = 800;
constexpr std::size_t kMostKinds = 60;

struct Sitting {
    enum class Step { Loading, Standing, Shooting, Done, Failed } step = Step::Loading;
    RE::ActorHandle actor;
    RE::FormID ref = 0;
    Clock::time_point since;
};
std::map<std::string, Sitting> g_sittings;  // by creature key, this session
std::uint32_t g_round = 0;
int g_tick = 0;

std::string Lower(std::string s) {
    for (auto& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::string Plural(const std::string& s) {
    const auto ends = [&](std::string_view e) { return s.size() > e.size() && s.ends_with(e); };
    if (ends("spawn") || ends("fish") || ends("deer") || ends("elk") || ends("sheep") || ends("kin")) return s;
    if (ends("man")) return s.substr(0, s.size() - 2) + "en";
    if (ends("wolf") || ends("elf")) return s.substr(0, s.size() - 1) + "ves";
    if (ends("mouse")) return s.substr(0, s.size() - 5) + "mice";
    if (ends("s") || ends("x") || ends("z") || ends("ch") || ends("sh")) return s + "es";
    if (ends("y") && !std::string_view("aeiou").contains(s[s.size() - 2])) return s.substr(0, s.size() - 1) + "ies";
    return s + "s";
}

// [Jobs] sSkipCreaturesFrom: plugins (or the start of their names) whose creatures no notice names.
std::vector<std::string> SkippedPlugins() {
    std::vector<std::string> out;
    auto in = config::Open();
    std::string line, section;
    while (std::getline(in, line)) {
        if (const auto c = line.find(';'); c != std::string::npos) line.erase(c);
        while (!line.empty() && std::isspace(static_cast<unsigned char>(line.back()))) line.pop_back();
        if (line.starts_with('[')) section = line;
        else if (section == "[Jobs]" && line.starts_with("sSkipCreaturesFrom=")) {
            std::stringstream names(line.substr(line.find('=') + 1));
            for (std::string n; std::getline(names, n, ',');) {
                while (!n.empty() && n.front() == ' ') n.erase(0, 1);
                while (!n.empty() && n.back() == ' ') n.pop_back();
                if (!n.empty()) out.push_back(Lower(n));
            }
        }
    }
    return out;
}

bool GamesOwn(const std::string& file) {
    static const std::set<std::string> own{ "skyrim.esm", "update.esm", "dawnguard.esm", "hearthfires.esm", "dragonborn.esm" };
    return own.contains(file);
}

bool PlainName(const std::string& n) {
    if (n.size() < 3 || n.size() > 32) return false;
    return std::ranges::all_of(n, [](unsigned char c) { return std::isalpha(c) || c == ' ' || c == '-' || c == '\'' || c >= 0x80; });
}

void Put(Sitting& s, Sitting::Step to) {
    s.step = to;
    s.since = Clock::now();
}

void Leave(Sitting& s) {
    if (auto a = s.actor.get(); a && !a->IsDeleted()) removal::Take(a);
    s.actor = {};
    s.ref = 0;
}

bool Begin(const std::string& key) {
    auto* pc = RE::PlayerCharacter::GetSingleton();
    if (!pc || !pc->GetParentCell() || !pc->GetParentCell()->IsAttached() || !S().sim || !phantasm::Available()) return false;
    auto* base = alife::BaseOf(S().sim->creatureForm(key));
    if (!base) return false;
    const auto placed = pc->PlaceObjectAtMe(base, false);
    auto* a = placed ? placed->As<RE::Actor>() : nullptr;
    if (!a) return false;
    a->EnableAI(false);
    auto at = pc->GetPosition();
    at.z -= kUnder;
    a->SetPosition(at, true);
    Sitting s;
    s.actor = a->GetHandle();
    s.ref = a->GetFormID();
    Put(s, Sitting::Step::Loading);
    g_sittings[key] = s;
    return true;
}

// One look at a sitting; false once there is nothing more to wait for.
bool Step(const std::string& key) {
    auto it = g_sittings.find(key);
    if (it == g_sittings.end()) {
        for (const auto& [k, o] : g_sittings)
            if (o.step != Sitting::Step::Done && o.step != Sitting::Step::Failed) return true;  // one at a time
        if (!Begin(key)) {
            Put(g_sittings[key], Sitting::Step::Failed);
            return false;
        }
        return true;
    }
    Sitting& s = it->second;
    const auto waited = Clock::now() - s.since;
    if (s.step == Sitting::Step::Done) return false;
    if (s.step == Sitting::Step::Failed) {
        if (waited < kAgain) return false;
        g_sittings.erase(it);
        return Step(key);
    }
    auto a = s.actor.get();
    if (!a || a->IsDeleted() || waited > (s.step == Sitting::Step::Shooting ? Clock::duration(kAnswer) : Clock::duration(kPatience))) {
        spdlog::warn("beasts: {} could not be drawn (step {})", key, static_cast<int>(s.step));
        Leave(s);
        Put(s, Sitting::Step::Failed);
        return false;
    }
    if (s.step == Sitting::Step::Loading) {
        if (a->Is3DLoaded() && a->Get3D(false)) Put(s, Sitting::Step::Standing);
        return true;
    }
    if (s.step == Sitting::Step::Standing) {
        // The game moves nobody whose mind is off: his animation is run on by hand, into his standing idle.
        for (int i = 0; i < 6; ++i) a->UpdateAnimation(0.1f);
        if (waited < 700ms) return true;
        Put(s, Sitting::Step::Shooting);
        const bool asked = phantasm::RequestFromInFront(s.ref, kSide, kSide, [key, round = g_round](const phantasm::Portrait& p) {
            const auto now = g_sittings.find(key);
            if (round != g_round || now == g_sittings.end()) return;
            const bool kept = p.ok && portraits::KeepBeast(key, p);
            if (kept) spdlog::info("beasts: {} pictured for the papers", key);
            else spdlog::warn("beasts: no usable picture of {} ({})", key, p.reason);
            Leave(now->second);
            Put(now->second, kept ? Sitting::Step::Done : Sitting::Step::Failed);
        });
        if (!asked) {
            Leave(s);
            Put(s, Sitting::Step::Failed);
            return false;
        }
    }
    return true;
}

}  // namespace

void AddFromLoadOrder(gb::JobsData& jobs) {
    auto* dh = RE::TESDataHandler::GetSingleton();
    if (!dh || !jobs.loaded) return;
    const auto skip = SkippedPlugins();
    std::set<const RE::TESForm*> met;  // in some leveled list: they turn up in the game
    for (const auto* list : dh->GetFormArray<RE::TESLevCharacter>())
        if (list)
            for (const auto& e : list->entries)
                if (e.form) met.insert(e.form);
    std::set<std::string> names;
    for (const auto& c : jobs.creatures) names.insert(Lower(c.name));
    struct Found {
        const RE::TESNPC* npc = nullptr;
        std::string name, file;
        int level = 1;
    };
    std::map<const RE::TESRace*, Found> found;
    for (auto* n : dh->GetFormArray<RE::TESNPC>()) {
        const auto* race = n ? n->GetRace() : nullptr;
        const auto* file = n ? n->GetFile(0) : nullptr;
        if (!race || !file || !met.contains(n)) continue;
        const std::string plugin = Lower(std::string(file->GetFilename()));
        if (GamesOwn(plugin) || std::ranges::any_of(skip, [&](const std::string& s) { return plugin.starts_with(s); })) continue;
        if (n->actorData.templateUseFlags.any(RE::ACTOR_BASE_DATA::TEMPLATE_USE_FLAG::kTraits)) continue;  // it is someone else
        if (n->IsUnique() || n->IsEssential() || n->IsProtected() || n->IsSummonable() || n->IsGhost()) continue;
        if (!race->HasKeywordString("ActorTypeCreature") && !race->HasKeywordString("ActorTypeAnimal")) continue;
        if (race->HasKeywordString("ActorTypeNPC") || race->HasKeywordString("ActorTypeDragon") || race->HasKeywordString("ActorTypeGhost")) continue;
        if (race->data.flags.any(RE::RACE_DATA::Flag::kImmobile) || (race->data.flags.any(RE::RACE_DATA::Flag::kSwims) && !race->data.flags.any(RE::RACE_DATA::Flag::kWalks))) continue;
        if (race->data.raceSize == RE::RACE_SIZE::kExtraLarge) continue;
        if (static_cast<int>(n->GetAggressionLevel()) < 1) continue;
        const char* raw = n->GetName();
        const std::string name = Lower(gb::utf8(raw ? raw : ""));
        if (!PlainName(name) || names.contains(name)) continue;
        int level = n->HasPCLevelMult() ? static_cast<int>(n->actorData.calcLevelMin) : static_cast<int>(n->GetLevel());
        level = std::clamp(level, 1, 60);
        auto& f = found[race];
        if (!f.npc || name.size() < f.name.size() || (name.size() == f.name.size() && level < f.level)) f = { n, name, std::string(file->GetFilename()), level };
    }
    std::vector<Found> all;
    for (auto& [r, f] : found)
        if (names.insert(f.name).second) all.push_back(f);
    std::ranges::sort(all, {}, &Found::name);
    if (all.size() > kMostKinds) {  // a very long list: some of all of it, the same every time
        std::vector<Found> some;
        for (std::size_t i = 0; i < kMostKinds; ++i) some.push_back(all[i * all.size() / kMostKinds]);
        all = std::move(some);
    }
    for (const auto& f : all) {
        gb::CreatureKind c;
        c.key = c.form = std::format("{}|{:06X}", f.file, f.npc->GetLocalFormID());
        c.name = f.name;
        c.plural = Plural(f.name);
        c.level = f.level;
        c.packMin = 1;
        c.packMax = f.level >= 25 ? 1 : f.level >= 12 ? 2 : 4;
        c.modded = true;
        jobs.creatures.push_back(c);
        spdlog::info("beasts: {} ({}, level {}) may be hunted", c.name, c.form, c.level);
    }
    spdlog::info("beasts: {} creatures from the load order beside the {} known", all.size(), jobs.creatures.size() - all.size());
}

bool Is(RE::FormID ref) {
    return ref && std::ranges::any_of(g_sittings, [ref](const auto& kv) { return kv.second.ref == ref; });
}

// A paper is open and shows this creature: `done` with its drawing, or coming = true, ask again in a moment.
void Sketch(const std::string& key, std::uint32_t ink, DoneFn done) {
    const auto it = g_sittings.find(key);
    if (it != g_sittings.end() && it->second.step == Sitting::Step::Done) return portraits::BeastSketch(key, ink, std::move(done));
    if (Step(key)) return done({}, true);
    portraits::BeastSketch(key, ink, std::move(done));  // one from an earlier session is better than none
}

// Only behind an open paper, with the game stopped, does one stand there. Whatever way the menu went, in a fight too, it goes.
void Tick() {
    if (!ui::MenuOpen()) Clear();
}

void Clear() {
    ++g_round;
    std::erase_if(g_sittings, [](auto& kv) {
        if (kv.second.step == Sitting::Step::Done || kv.second.step == Sitting::Step::Failed) return false;
        Leave(kv.second);
        return true;
    });
}

}  // namespace grudge::beasts
