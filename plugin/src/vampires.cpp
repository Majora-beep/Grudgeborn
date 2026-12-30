// Vampire hunger in the game (gb/vampire.h, data/vampires.json). The sim plans the hunts (planned.cpp plays them);
// this file dresses the actors: a coven vampire or a turned man shows as the vampire twin of his race in VampireFaction
// (and his coven's faction), a feeder slipping into a house casts the vampires' own invisibility, and in a house he finds
// a sleeper and feeds on him with the game's own bed-feeding idles (the sleeper may catch Sanguinare Vampiris). A body
// bled white is laid out dead where the sim says it lies. Every form is looked up from vampires.json ("Plugin.esm:ID",
// each checked against the masters): nothing is guessed.
#include "state.h"

#include <set>
#include <unordered_map>

namespace grudge::vampires {
namespace {

struct Feeder {
    RE::ActorHandle actor;
    std::uint32_t scene = 0;
    bool home = false;            // a house: find a sleeper and feed
    RE::ActorHandle victim;
    std::chrono::steady_clock::time_point fedAt{};
    bool fed = false;
};

std::vector<Feeder> g_feeders;
std::set<std::uint32_t> g_fedScenes;
std::unordered_map<std::uint32_t, bool> g_homeScene;  // scene id -> a house feeding
std::set<RE::FormID> g_dressed;                     // turned men dressed this session
int g_poll = 0;

template <class T>
T* Form(const std::string& s) {  // "Skyrim.esm:088794"
    const auto colon = s.find(':');
    auto* dh = RE::TESDataHandler::GetSingleton();
    if (!dh || colon == std::string::npos) return nullptr;
    const auto id = static_cast<RE::FormID>(std::strtoul(s.c_str() + colon + 1, nullptr, 16));
    return id ? look::Up<T>(id, s.substr(0, colon)) : nullptr;
}

const gb::VampireData& D() { return S().data.vampires; }

void CastOn(RE::Actor* caster, RE::SpellItem* spell, RE::Actor* target) {
    if (!caster || !spell || !target) return;
    if (auto* mc = caster->GetMagicCaster(RE::MagicSystem::CastingSource::kInstant)) mc->CastSpellImmediate(spell, false, target, 1.0f, false, 0.0f, caster);
}

// The vampire twin of his race, VampireFaction and his coven's faction. A race the data has no twin for keeps its look.
void MakeVampire(RE::Actor* a, const std::string& covenKey, gb::Race race) {
    if (!a) return;
    if (!a->HasKeywordString("Vampire")) {
        const auto it = D().vampireRaces.find(std::string(gb::toString(race)));
        if (auto* vr = it != D().vampireRaces.end() ? Form<RE::TESRace>(it->second) : nullptr) gear::WhenBuilt(a, [vr](RE::Actor* x) { x->SwitchRace(vr, false); });
    }
    if (auto* f = Form<RE::TESFaction>(D().vampireFaction)) a->AddToFaction(f, 0);
    if (auto it = D().covenFactions.find(covenKey); it != D().covenFactions.end())
        if (auto* f = Form<RE::TESFaction>(it->second)) a->AddToFaction(f, 0);
}

bool Sleeping(RE::Actor* a) {
    auto* st = a ? a->AsActorState() : nullptr;
    return st && st->GetSitSleepState() == RE::SIT_SLEEP_STATE::kIsSleeping;
}

// The nearest sleeper in the same cell: never the player, a follower or a child.
RE::Actor* FindSleeper(RE::Actor* origin) {
    auto* lists = RE::ProcessLists::GetSingleton();
    if (!origin || !lists) return nullptr;
    RE::Actor* best = nullptr;
    float bestDist = 1e9f;
    lists->ForEachHighActor([&](RE::Actor* a) {
        if (!a || a == origin || a->IsPlayerRef() || a->IsDead() || a->IsChild() || people::IsFollower(a) || a->GetParentCell() != origin->GetParentCell() || !Sleeping(a))
            return RE::BSContainer::ForEachResult::kContinue;
        const float d = a->GetPosition().GetDistance(origin->GetPosition());
        if (d < bestDist) {
            bestDist = d;
            best = a;
        }
        return RE::BSContainer::ForEachResult::kContinue;
    });
    return best;
}

void TickFeeders() {
    for (auto& f : g_feeders) {
        auto a = f.actor.get();
        if (!a || a->IsDead() || f.fed) continue;
        if (!f.home) continue;  // on the road the scene's time is the feeding; planned.cpp reports it
        if (a->IsInCombat()) continue;  // caught: no feeding now
        auto victim = f.victim.get();
        if (!victim || victim->IsDead() || !Sleeping(victim.get())) {
            f.victim = {};
            if (auto* s = FindSleeper(a.get())) f.victim = s->GetHandle();
            victim = f.victim.get();
            if (!victim) continue;
        }
        // Unseen, he crosses the dark room to the bed. (The action layer will walk him there; until then he is set
        // beside it, invisible.)
        if (a->GetPosition().GetDistance(victim->GetPosition()) > 160.0f) {
            a->MoveTo(victim.get());
            continue;
        }
        auto* process = a->GetActorRuntimeData().currentProcess;
        const auto& idles = D().bedIdles;
        if (process && !idles.empty())
            if (auto* idle = Form<RE::TESIdleForm>(idles[static_cast<std::size_t>(std::rand()) % std::min<std::size_t>(2, idles.size())]))
                process->PlayIdle(a.get(), idle, victim.get());
        CastOn(a.get(), Form<RE::SpellItem>(D().drain), victim.get());
        // The game's own named people only wake weak; an unnamed sleeper may carry the sickness away.
        auto* base = victim->GetActorBase();
        if (base && !people::IsNamed(victim.get()) && std::rand() % 100 < 18)
            if (auto* disease = Form<RE::SpellItem>(D().disease)) victim->AddSpell(disease);
        f.fed = true;
        f.fedAt = std::chrono::steady_clock::now();
        g_fedScenes.insert(f.scene);
        spdlog::info("vampires: {:08X} fed on sleeper {:08X}", a->GetFormID(), victim->GetFormID());
    }
    std::erase_if(g_feeders, [](const Feeder& f) { auto a = f.actor.get(); return !a || a->IsDead() || (f.fed && std::chrono::steady_clock::now() - f.fedAt > std::chrono::minutes(2)); });
}

// Turned men the game already has loaded: dressed once a session (the sim says which coven).
void DressTurned() {
    auto& s = S();
    auto* lists = RE::ProcessLists::GetSingleton();
    if (!s.sim || !lists) return;
    lists->ForEachHighActor([&](RE::Actor* a) {
        if (!a || a->IsDead() || a->IsPlayerRef() || g_dressed.contains(a->GetFormID())) return RE::BSContainer::ForEachResult::kContinue;
        if (auto coven = s.sim->turnedCoven(a->GetFormID())) {
            g_dressed.insert(a->GetFormID());
            MakeVampire(a, *coven, people::Describe(a).race);
            spdlog::info("vampires: {:08X} shows as a vampire of {}", a->GetFormID(), coven->empty() ? "no coven" : *coven);
        }
        return RE::BSContainer::ForEachResult::kContinue;
    });
}

}  // namespace

RE::TESBoundObject* CorpseBase(gb::Race race, bool female) {
    auto it = D().corpses.find(std::string(gb::toString(race)));
    if (it == D().corpses.end()) it = D().corpses.find("Nord");
    if (it == D().corpses.end() || it->second.empty()) return nullptr;
    const auto& pair = it->second;
    return Form<RE::TESBoundObject>(pair[female && pair.size() > 1 ? 1 : 0]);
}

void Dress(RE::Actor* a, const gb::SpawnRequest& req) {
    if (!a) return;
    if (req.corpse) {  // a body bled white: dead where it lies
        a->KillImmediate();
        return;
    }
    if (req.vampire) {
        MakeVampire(a, req.outfitKey, req.race);
        g_dressed.insert(a->GetFormID());
    }
    if (req.invisible) CastOn(a, Form<RE::SpellItem>(D().invisibility), a);
    if (req.role == "planned" && req.vampire) {
        const auto it = g_homeScene.find(req.planned);
        g_feeders.push_back({ a->GetHandle(), req.planned, it != g_homeScene.end() && it->second });
    }
}

void SceneStarted(const gb::PlannedScene& scene) {
    if (scene.kind != "night_hunt") return;
    const bool home = std::ranges::find(scene.steps, std::string("find:sleeper")) != scene.steps.end();
    g_homeScene[scene.id] = home;
    for (auto& f : g_feeders)  // spawned before the scene reached planned.cpp
        if (f.scene == scene.id) f.home = home;
}

bool FedInScene(std::uint32_t scene) {
    // A house: only if he reached a sleeper. On the road or in the streets: the scene ran its course unstopped.
    auto it = g_homeScene.find(scene);
    return it == g_homeScene.end() || !it->second || g_fedScenes.contains(scene);
}

void Reset() {
    g_feeders.clear();
    g_fedScenes.clear();
    g_homeScene.clear();
    g_dressed.clear();
    g_poll = 0;
}

void Tick() {
    if ((!S().settings.vampires.enabled && g_feeders.empty()) || !D().loaded) return;  // a feeding underway is seen through
    TickFeeders();
    if (++g_poll >= 6) {  // every 3 s
        g_poll = 0;
        DressTurned();
    }
}

}  // namespace grudge::vampires
