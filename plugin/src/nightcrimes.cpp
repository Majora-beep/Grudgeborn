// Night crimes in the game (gb/nightcrimes.h, gb/planned.h): where the player stands for the planned events, staging an
// event live when he is at its place inside its window, watching it and telling the sim how it ended, the evidence
// left behind, raised thralls shown risen, and the taken at the keeps.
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

gb::PlanContext Context(RE::PlayerCharacter* player) {
    gb::PlanContext ctx;
    ctx.hold = people::HoldOf(player);
    if (people::InTown(player)) ctx.town = people::PlaceOf(player);
    auto* cell = player->GetParentCell();
    ctx.outdoors = !(cell && cell->IsInteriorCell());
    if (auto* cal = RE::Calendar::GetSingleton()) {
        const float h = cal->GetHour();
        ctx.night = h >= 20.0f || h < 6.0f;
    }
    auto* ui = RE::UI::GetSingleton();
    ctx.inQuestScene = ui && ui->IsMenuOpen(RE::DialogueMenu::MENU_NAME);
    ctx.inCombat = player->IsInCombat();
    for (auto* loc = player->GetCurrentLocation(); loc; loc = loc->parentLoc) {
        auto it = g_places.find(loc);
        if (it != g_places.end()) ctx.locations.push_back(it->second.substr(0, it->second.find('|')));
        else if (const char* id = loc->GetFormEditorID(); id && *id) ctx.locations.emplace_back(id);
    }
    // A quest that owns a place while it runs: nothing is placed there (the Hall of the Dead in Markarth during
    // The Taste of Death, Fellglow Keep during Hitting the Books, Northwatch Keep during Missing in Action).
    if (const gb::NightData* d = S().sim->nightData()) {
        auto busy = [&](const gb::NightPlace& p) {
            if (!p.busyQuest.empty() && Running(p.busyQuest)) ctx.busy.push_back(p.location);
        };
        for (const auto* v : { &d->halls, &d->homes, &d->shops, &d->farms })
            for (const auto& p : *v) busy(p);
        for (const auto& [k, p] : d->keeps) busy(p);
        for (const auto& [k, p] : d->inns) busy(p);
    }
    return ctx;
}

// ---- settings ----------------------------------------------------------------------------------------------------------

std::string Trim(std::string s) {
    const auto a = s.find_first_not_of(" \t\r\n");
    const auto b = s.find_last_not_of(" \t\r\n");
    return a == std::string::npos ? std::string{} : s.substr(a, b - a + 1);
}

// ---- a scene in progress -------------------------------------------------------------------------------------------------

struct Scene {
    gb::PlannedScene sc;
    std::vector<RE::ActorHandle> actors;    // its men, named and not
    std::vector<RE::ActorHandle> placed;    // what we placed (cleaned up after: unnamed men, a stand-in target, atronachs)
    RE::ActorHandle target;
    float startedAt = 0, endsAt = 0;        // game hours
    bool fought = false;
    bool active = false;
};
Scene g_scene;
int g_poll = 0;
bool g_staging = false;                     // spawnNear calls for a scene's named men come through OnSpawned now
std::set<std::string> g_keepsVisited;       // keep Locations the taken were placed in this visit

float GameHours() {
    auto* cal = RE::Calendar::GetSingleton();
    return cal ? cal->GetHoursPassed() : 0.0f;
}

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

void Stage(const gb::PlannedScene& sc, const std::vector<gb::SpawnRequest>& named, RE::PlayerCharacter* player) {
    g_scene = {};
    g_scene.sc = sc;
    g_scene.active = true;
    g_scene.startedAt = GameHours();
    g_scene.endsAt = g_scene.startedAt + std::max(0.1f, sc.minutes * (1.0f - sc.progress * 0.7f)) / 60.0f;
    g_staging = true;
    for (const auto& req : named) S().game->spawnNear(req, 25.0f, 45.0f);  // through people.cpp: gear, risen thralls
    g_staging = false;
    for (int i = 0; i < sc.unnamed; ++i)
        if (auto* a = Place(UnnamedBase(sc), player, 30.0f + 5.0f * static_cast<float>(i))) {
            camps::MakeOutlaw(a, sc.outfitKey);
            g_scene.actors.push_back(a->GetHandle());
            g_scene.placed.push_back(a->GetHandle());
        }
    if (g_scene.actors.empty()) {  // no one to place: the sim resolves it off-screen
        gb::PlannedReport r;
        r.staged = false;
        S().sim->plannedEnded(sc.id, r);
        g_scene.active = false;
        spdlog::info("nightcrimes: {} at {} could not be staged", sc.kind, sc.spot.name);
        return;
    }
    // The one it falls on: his own actor if the game has him, else a stand-in.
    RE::Actor* target = sc.targetRef ? RE::TESForm::LookupByID<RE::Actor>(sc.targetRef) : nullptr;
    const bool needsTarget = sc.kind == "abduction" || sc.kind == "atronach" || sc.kind == "namira_lure" || sc.kind == "assassination" || sc.kind == "arrest";
    if (!target && needsTarget)
        if ((target = Place(CommonerBase(sc.targetFemale), player, 20.0f))) {
            if (!sc.targetWho.empty()) target->SetDisplayName(sc.targetWho.c_str(), true);
            g_scene.placed.push_back(target->GetHandle());
        }
    if (target) g_scene.target = target->GetHandle();
    RE::Actor* lead = g_scene.actors.front().get().get();
    if (sc.kind == "atronach" && lead) {
        static constexpr const char* kConjure[]{ "conjureFlame", "conjureFrost", "conjureStorm" };
        Cast(lead, Named<RE::SpellItem>(kConjure[std::rand() % 3]), lead);
    }
    if ((sc.kind == "burglary" || sc.kind == "assassination") && lead) Cast(lead, Named<RE::SpellItem>("invisibility"), lead);
    if (target && (sc.kind == "assassination" || sc.kind == "atronach" || sc.kind == "falmer_raid"))
        for (auto& h : g_scene.actors)
            if (auto a = h.get(); a && !a->IsDead()) a->StartCombat(target);
    if (!sc.text.empty()) RE::SendHUDMessage::ShowHUDMessage(sc.text.c_str());
    spdlog::info("nightcrimes: staged {} at {} ({} men, progress {:.2f})", sc.kind, sc.spot.name, g_scene.actors.size(), sc.progress);
}

void Finish(gb::PlannedReport r) {
    for (auto& h : g_scene.actors)
        if (auto a = h.get(); a && a->IsDead()) ++r.actorsKilled;
    if (r.interrupted) r.actorsKilledByPlayer = r.actorsKilled;
    if (auto t = g_scene.target.get(); t && t->IsDead()) r.targetDead = true;
    S().sim->plannedEnded(g_scene.sc.id, r);
    for (auto& h : g_scene.placed)
        if (auto a = h.get(); a && !a->IsDead()) {
            a->Disable();
            a->SetDelete(true);
        }
    spdlog::info("nightcrimes: {} ended (completed {}, interrupted {}, left {}, killed {})", g_scene.sc.kind, r.completed, r.interrupted, r.playerLeft, r.actorsKilled);
    g_scene = {};
}

void Watch(RE::PlayerCharacter* player, const gb::PlanContext& ctx) {
    gb::PlannedReport r;
    bool anyAlive = false, anyNear = false;
    for (auto& h : g_scene.actors) {
        auto a = h.get();
        if (!a || a->IsDead()) continue;
        anyAlive = true;
        if (a->GetPosition().GetDistance(player->GetPosition()) < 6000.0f && a->GetParentCell() == player->GetParentCell()) anyNear = true;
        if (a->IsInCombat() && player->IsInCombat() && a->IsHostileToActor(player)) g_scene.fought = true;
    }
    if (!anyAlive || g_scene.fought) {
        if (!anyAlive || !player->IsInCombat()) {  // all down, or the fight is over
            r.interrupted = true;
            r.byPlayer = true;
            Finish(r);
        }
        return;
    }
    if (!anyNear || !S().sim->nightData() || (!g_scene.sc.spot.hold.empty() && ctx.hold != g_scene.sc.spot.hold)) {
        r.playerLeft = true;
        Finish(r);
        return;
    }
    if (GameHours() >= g_scene.endsAt) {
        r.completed = true;
        if (auto t = g_scene.target.get(); t && !t->IsDead() && (g_scene.sc.kind == "assassination" || g_scene.sc.kind == "atronach")) t->KillImmediate();
        Finish(r);
    }
}

// ---- evidence and the taken -------------------------------------------------------------------------------------------

RE::TESBoundObject* CorpseFor(const gb::Evidence& ev) {
    if (ev.gameBase)
        if (auto* b = RE::TESForm::LookupByID<RE::TESBoundObject>(ev.gameBase)) return b;
    const gb::NightData* d = S().sim->nightData();
    if (!d) return nullptr;
    std::string key = ev.race == gb::Race::Khajiit ? "khajiit" : ev.female ? "female" : "male";
    auto it = d->corpses.find(key);
    if (it == d->corpses.end() || it->second.empty()) it = d->corpses.find("male");
    return it != d->corpses.end() && !it->second.empty() ? BoundOf(it->second.front()) : nullptr;
}

void ShowEvidence(RE::PlayerCharacter* player, const gb::PlanContext& ctx) {
    for (const auto& ev : S().sim->evidenceAt(ctx)) {
        if (!ev.text.empty()) RE::SendHUDMessage::ShowHUDMessage(ev.text.c_str());
        if (ev.kind == gb::EvidenceKind::Body)
            if (auto* a = Place(CorpseFor(ev), player, 12.0f)) {
                a->KillImmediate();
                spdlog::info("nightcrimes: a body laid out at {}", ev.spot.name);
            }
    }
}

void PlaceTaken(RE::PlayerCharacter* player, const gb::PlanContext& ctx) {
    std::erase_if(g_keepsVisited, [&](const std::string& l) { return std::ranges::find(ctx.locations, l) == ctx.locations.end(); });  // left: next visit places them again
    if (ctx.locations.empty() || ctx.inCombat) return;
    for (const auto& loc : ctx.locations) {
        const std::string& key = loc;
        if (g_keepsVisited.contains(key)) continue;
        const auto taken = S().sim->takenAt(loc);
        if (taken.empty()) continue;
        if (std::ranges::find(ctx.busy, loc) != ctx.busy.end()) continue;
        g_keepsVisited.insert(key);
        for (const auto& t : taken) {
            RE::TESBoundObject* base = t.gameBase ? RE::TESForm::LookupByID<RE::TESBoundObject>(t.gameBase) : CommonerBase(t.female);
            if (auto* a = Place(base, player, 15.0f)) {
                a->SetDisplayName(t.name.c_str(), true);
                if (t.changed) a->StartCombat(player);
                spdlog::info("nightcrimes: {} placed at {}{}", t.name, loc, t.changed ? " (changed)" : "");
            }
        }
    }
}

}  // namespace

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
    if (!a) return;
    if (S().sim && S().sim->risen(req.person))
        if (auto* shader = Named<RE::TESEffectShader>("risenShader")) a->ApplyEffectShader(shader, -1.0f);
    if (g_staging && req.role == "planned") g_scene.actors.push_back(a->GetHandle());
}

void Tick() {
    auto& s = S();
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (!s.worldReady || !s.sim || !player || !s.sim->nightData() || !s.settings.night.enabled) return;
    if (!g_placesBuilt) BuildPlaces();
    if (++g_poll % 4 != 0 && !g_scene.active) return;  // every couple of seconds; every pass while a scene runs
    const gb::PlanContext ctx = Context(player);
    if (g_scene.active) {
        Watch(player, ctx);
        return;
    }
    ShowEvidence(player, ctx);
    PlaceTaken(player, ctx);
    std::vector<gb::SpawnRequest> named;
    if (auto sc = s.sim->pollPlanned(ctx, &named)) {
        if (sc->hint) {
            if (!sc->text.empty()) RE::SendHUDMessage::ShowHUDMessage(sc->text.c_str());
        } else {
            Stage(*sc, named, player);
        }
    }
}

void Reset() {
    if (g_scene.active) {  // a load mid-scene: the sim settles it when its window passes
        g_scene = {};
    }
    g_keepsVisited.clear();
    g_placesBuilt = false;
}

}  // namespace grudge::nightcrimes
