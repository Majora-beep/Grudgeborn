// Night crimes in the game (gb/nightcrimes.h). The planned events themselves go through planned.cpp, shared with the
// vampires' night hunts: it polls the sim where the player stands, places the named actors, watches the scene, reports
// how it ended and lays out what missed events left behind. This file adds what the night crimes need on top:
//   - the places of nightcrimes.json (Locations by form) and the quests that own them while they run, for the context;
//   - a scene's unnamed men (by the outfit's actor bases), a stand-in for a target the game has no actor for, the
//     conjurer's atronach, invisibility for a burglar or an assassin, the attack on the target;
//   - raised thralls shown risen, and the taken placed at the keeps that hold them.
// The steps of a scene (sneak, pick the lock, carry the target off...) belong to the action layer (branch action-layer):
// until it is merged, a scene places its people, lets them fight if they are hostile, and runs for its minutes.
// Every form comes from data/nightcrimes.json "game", checked against the masters with tools/check_nightcrimes.py.
#include "state.h"

#include <fstream>
#include <map>
#include <set>

namespace grudge::nightcrimes {
namespace {

RE::TESForm* FormOf(const std::string& s) {
    const auto colon = s.rfind(':');
    auto* dh = RE::TESDataHandler::GetSingleton();
    if (colon == std::string::npos || !dh) return nullptr;
    return dh->LookupForm(static_cast<RE::FormID>(std::strtoul(s.c_str() + colon + 1, nullptr, 16)), s.substr(0, colon));
}

RE::TESBoundObject* BoundOf(const std::string& s) {
    auto* f = FormOf(s);
    return f && f->IsBoundObject() ? static_cast<RE::TESBoundObject*>(f) : nullptr;
}

template <class T>
T* Named(const std::string& key) {
    const gb::NightData* d = S().sim ? S().sim->nightData() : nullptr;
    if (!d) return nullptr;
    auto it = d->forms.find(key);
    auto* f = it != d->forms.end() ? FormOf(it->second) : nullptr;
    return f ? f->As<T>() : nullptr;
}

bool On() {
    auto& s = S();
    return s.worldReady && s.sim && s.sim->nightData() && s.settings.night.enabled;
}

// ---- where the player is ---------------------------------------------------------------------------------------------

// The Locations nightcrimes.json names, by form (Locations keep no editor IDs at runtime): BGSLocation -> its "a|b" spec.
std::map<RE::BGSLocation*, std::string> g_places;
bool g_placesBuilt = false;

void BuildPlaces() {
    g_placesBuilt = true;
    g_places.clear();
    const gb::NightData* d = S().sim ? S().sim->nightData() : nullptr;
    if (!d) return;
    auto add = [](const gb::NightPlace& p) {
        if (p.form.empty() || p.location.empty()) return;
        if (auto* f = FormOf(p.form); f && f->As<RE::BGSLocation>()) g_places[f->As<RE::BGSLocation>()] = p.location;
        else spdlog::warn("nightcrimes: {} ({}) not found", p.name, p.form);
    };
    for (const auto* v : { &d->halls, &d->homes, &d->shops, &d->farms })
        for (const auto& p : *v) add(p);
    for (const auto& [k, p] : d->keeps) add(p);
    for (const auto& [k, p] : d->inns) add(p);
    spdlog::info("nightcrimes: {} places resolved", g_places.size());
}

bool Running(const std::string& quest) {
    auto* q = quest.empty() ? nullptr : RE::TESForm::LookupByEditorID<RE::TESQuest>(quest);
    return q && q->IsRunning() && !q->IsCompleted();
}

// ---- a scene in progress -------------------------------------------------------------------------------------------------

struct Scene {
    std::uint32_t id = 0;
    std::string kind;
    std::vector<RE::ActorHandle> placed;    // what we placed (cleaned up after: unnamed men, a stand-in target)
    RE::ActorHandle target;
};
std::optional<Scene> g_scene;
int g_poll = 0;
std::set<std::string> g_keepsVisited;       // keep Locations the taken were placed in this visit

RE::Actor* Place(RE::TESBoundObject* base, RE::PlayerCharacter* player, float metres) {
    if (!base || !player) return nullptr;
    auto placed = player->PlaceObjectAtMe(base, false);
    auto* a = placed ? placed->As<RE::Actor>() : nullptr;
    if (!a) return nullptr;
    const float angle = player->GetAngleZ() + RE::NI_PI + (static_cast<float>(std::rand() % 1000) / 1000.0f - 0.5f) * 1.6f;
    auto pos = player->GetPosition();
    pos.x += std::sin(angle) * metres * 70.0f;
    pos.y += std::cos(angle) * metres * 70.0f;
    a->SetPosition(pos, true);
    return a;
}

// One of the taken, kept in the keep: his own body if he has one (bodies.cpp), else his body for life.
RE::Actor* PlaceTaken(const gb::TakenView& t, RE::TESBoundObject* base, RE::PlayerCharacter* player, float metres) {
    if (!player) return nullptr;
    const auto body = bodies::Take(t.who, 0, t.name, base, player);
    auto* a = body.actor;
    if (!a || body.inView) return a;
    const float angle = player->GetAngleZ() + RE::NI_PI + (static_cast<float>(std::rand() % 1000) / 1000.0f - 0.5f) * 1.6f;
    auto pos = player->GetPosition();
    pos.x += std::sin(angle) * metres * 70.0f;
    pos.y += std::cos(angle) * metres * 70.0f;
    a->SetPosition(pos, true);
    return a;
}

RE::TESBoundObject* UnnamedBase(const gb::PlannedScene& sc) {
    const gb::NightData* d = S().sim->nightData();
    if (d) {
        for (const std::string& key : { sc.outfitKey + ":" + sc.kind, sc.outfitKey }) {
            auto it = d->spawnBases.find(key);
            if (it != d->spawnBases.end() && !it->second.empty())
                if (auto* b = BoundOf(it->second[static_cast<std::size_t>(std::rand()) % it->second.size()])) return b;
        }
    }
    return camps::SpawnBaseFor(sc.outfitKey);
}

RE::TESBoundObject* CommonerBase(bool female) {
    const gb::NightData* d = S().sim->nightData();
    if (!d || d->commoners.empty()) return nullptr;
    return BoundOf(d->commoners[female && d->commoners.size() > 1 ? 1 : 0]);
}

void Cast(RE::Actor* caster, RE::SpellItem* spell, RE::TESObjectREFR* target) {
    if (!caster || !spell) return;
    if (auto* mc = caster->GetMagicCaster(RE::MagicSystem::CastingSource::kInstant))
        mc->CastSpellImmediate(spell, false, target ? target : caster, 1.0f, false, 0.0f, caster);
}

bool NightKind(const std::string& kind) {
    const gb::NightData* d = S().sim ? S().sim->nightData() : nullptr;
    return d && d->behaviours.contains(kind);
}

void PlaceTaken(RE::PlayerCharacter* player, const gb::PlanContext& ctx) {
    std::erase_if(g_keepsVisited, [&](const std::string& l) { return std::ranges::find(ctx.locations, l) == ctx.locations.end(); });  // left: next visit places them again
    if (ctx.locations.empty() || ctx.inCombat) return;
    for (const auto& loc : ctx.locations) {
        if (g_keepsVisited.contains(loc)) continue;
        if (std::ranges::find(ctx.busy, loc) != ctx.busy.end()) continue;
        const auto taken = S().sim->takenAt(loc);
        if (taken.empty()) continue;
        g_keepsVisited.insert(loc);
        for (const auto& t : taken) {
            RE::TESBoundObject* base = t.gameBase ? RE::TESForm::LookupByID<RE::TESBoundObject>(t.gameBase) : CommonerBase(t.female);
            if (auto* a = PlaceTaken(t, base, player, 15.0f)) {
                a->SetDisplayName(t.name.c_str(), true);
                if (t.changed) a->StartCombat(player);
                spdlog::info("nightcrimes: {} placed at {}{}", t.name, loc, t.changed ? " (changed)" : "");
            }
        }
    }
}

std::string Trim(std::string s) {
    const auto a = s.find_first_not_of(" \t\r\n");
    const auto b = s.find_last_not_of(" \t\r\n");
    return a == std::string::npos ? std::string{} : s.substr(a, b - a + 1);
}

}  // namespace

void Extend(gb::PlanContext& ctx) {
    if (!On()) return;
    if (!g_placesBuilt) BuildPlaces();
    auto* player = RE::PlayerCharacter::GetSingleton();
    for (auto* loc = player ? player->GetCurrentLocation() : nullptr; loc; loc = loc->parentLoc)
        if (auto it = g_places.find(loc); it != g_places.end()) {
            std::string id = it->second.substr(0, it->second.find('|'));
            if (std::ranges::find(ctx.locations, id) == ctx.locations.end()) ctx.locations.push_back(std::move(id));
        }
    // A quest that owns a place while it runs: nothing is placed there (the Hall of the Dead in Markarth during
    // The Taste of Death, Fellglow Keep during Hitting the Books, Northwatch Keep during Missing in Action).
    const gb::NightData* d = S().sim->nightData();
    auto busy = [&](const gb::NightPlace& p) {
        if (!p.busyQuest.empty() && Running(p.busyQuest)) ctx.busy.push_back(p.location);
    };
    for (const auto* v : { &d->halls, &d->homes, &d->shops, &d->farms })
        for (const auto& p : *v) busy(p);
    for (const auto& [k, p] : d->keeps) busy(p);
    for (const auto& [k, p] : d->inns) busy(p);
}

void SceneStarted(const gb::PlannedScene& sc, std::vector<RE::ActorHandle>& actors) {
    g_scene.reset();
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (!player || !On() || !NightKind(sc.kind)) return;
    Scene scene;
    scene.id = sc.id;
    scene.kind = sc.kind;
    for (int i = 0; i < sc.unnamed; ++i)
        if (auto* a = Place(UnnamedBase(sc), player, 30.0f + 5.0f * static_cast<float>(i))) {
            camps::MakeOutlaw(a, sc.outfitKey);
            actors.push_back(a->GetHandle());
            scene.placed.push_back(a->GetHandle());
        }
    // The one it falls on: his own actor if the game has him, else a stand-in.
    RE::Actor* target = sc.targetRef ? RE::TESForm::LookupByID<RE::Actor>(sc.targetRef) : nullptr;
    const bool needsTarget = sc.kind == "abduction" || sc.kind == "atronach" || sc.kind == "namira_lure" || sc.kind == "assassination" || sc.kind == "arrest";
    if (!target && needsTarget && !actors.empty())
        if ((target = Place(CommonerBase(sc.targetFemale), player, 20.0f))) {
            if (!sc.targetWho.empty()) target->SetDisplayName(sc.targetWho.c_str(), true);
            scene.placed.push_back(target->GetHandle());
        }
    if (target) scene.target = target->GetHandle();
    RE::Actor* lead = actors.empty() ? nullptr : actors.front().get().get();
    if (sc.kind == "atronach" && lead) {
        static constexpr const char* kConjure[]{ "conjureFlame", "conjureFrost", "conjureStorm" };
        Cast(lead, Named<RE::SpellItem>(kConjure[std::rand() % 3]), lead);
    }
    if ((sc.kind == "burglary" || sc.kind == "assassination") && lead) Cast(lead, Named<RE::SpellItem>("invisibility"), lead);
    if (target && (sc.kind == "assassination" || sc.kind == "atronach" || sc.kind == "falmer_raid"))
        for (auto& h : actors)
            if (auto a = h.get(); a && !a->IsDead()) a->StartCombat(target);
    spdlog::info("nightcrimes: staged {} at {} ({} men, {} unnamed, progress {:.2f})", sc.kind, sc.spot.name, actors.size(), sc.unnamed, sc.progress);
    g_scene = std::move(scene);
}

void SceneEnded(std::uint32_t id, gb::PlannedReport& r) {
    if (!g_scene || g_scene->id != id) return;
    auto t = g_scene->target.get();
    if (t && !t->IsDead() && r.completed && (g_scene->kind == "assassination" || g_scene->kind == "atronach")) t->KillImmediate();
    if (t && t->IsDead()) r.targetDead = true;
    for (auto& h : g_scene->placed)
        if (auto a = h.get(); a && !a->IsDead()) bodies::Dismiss(a.get());  // a named man's body is kept
    g_scene.reset();
}

void LoadSettings(gb::NightRules& r) {
    std::ifstream in("Data/SKSE/Plugins/Grudgeborn/Grudgeborn.ini");
    std::string line, section;
    while (std::getline(in, line)) {
        if (auto c = line.find(';'); c != std::string::npos) line.erase(c);
        line = Trim(line);
        if (line.empty()) continue;
        if (line.front() == '[') {
            section = Trim(line.substr(1, line.find(']') - 1));
            continue;
        }
        const auto eq = line.find('=');
        if (section != "NightCrimes" || eq == std::string::npos) continue;
        const std::string k = Trim(line.substr(0, eq)), v = Trim(line.substr(eq + 1));
        const bool on = v == "1" || v == "true";
        if (k == "bEnabled") r.enabled = on;
        else if (k == "bLive") r.live = on;
        else if (k == "fRate") r.rate = std::clamp(static_cast<float>(std::atof(v.c_str())), 0.0f, 5.0f);
        else if (k == "bGraveRobbing") r.graveRobbing = on;
        else if (k == "bThralls") r.thralls = on;
        else if (k == "bAbductions") r.abductions = on;
        else if (k == "bAtronachs") r.atronachs = on;
        else if (k == "bFalmerRaids") r.falmer = on;
        else if (k == "bCannibals") r.cannibals = on;
        else if (k == "bBurglary") r.burglary = on;
        else if (k == "bProtection") r.protection = on;
        else if (k == "bAssassins") r.assassins = on;
        else if (k == "bJusticiars") r.justiciars = on;
        else if (k == "bInformants") r.informants = on;
    }
    spdlog::info("nightcrimes: {} (live {}, rate {:.2f})", r.enabled ? "on" : "off", r.live, r.rate);
}

void OnSpawned(RE::Actor* a, const gb::SpawnRequest& req) {
    if (a && S().sim && S().sim->risen(req.person))
        if (auto* shader = Named<RE::TESEffectShader>("risenShader")) a->ApplyEffectShader(shader, -1.0f);
}

void Tick() {
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (!player || !On() || ++g_poll % 4 != 0) return;  // every couple of seconds
    gb::PlanContext ctx;
    ctx.inCombat = player->IsInCombat();
    Extend(ctx);
    PlaceTaken(player, ctx);
}

void Reset() {
    g_scene.reset();  // a load mid-scene: the sim settles it when its window passes
    g_keepsVisited.clear();
    g_placesBuilt = false;
}

}  // namespace grudge::nightcrimes
