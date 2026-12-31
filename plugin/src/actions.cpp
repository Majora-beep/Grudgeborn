// The action layer in game (gb/plan.h; records in data/plugin/actions.json -> Grudgeborn.esp).
//
// The toolkit: an actor doing an action is forced into one of GB_ActionsQuest's Actor slots (alias packages outrank his
// own AI), his rank in GB_ActionFaction picks the package (travel, sneak, wait, sandbox, sleep, follow, flee, go home,
// stand still, use something), and his linked references under GB_LinkTarget / GB_LinkHome / GB_LinkLeader say where
// and whom. On top of that: through a load door (the lock picked or opened as he can), the game's own spells and idles,
// knocking out, killing, taking and planting goods, setting fire, fights, and the evidence (gb/planned.h) left behind.
//
// The runner: planned events the sim offers where the player is (Simulation::pollActions) are claimed and played out
// step by step from wherever the sim had got to, each step reported back; an event is handed back to the sim when its
// people walk out of the loaded area, when time skips, or when the run ends. Main thread only (the ticker).
#include "state.h"

#include "gb/calendar.h"
#include "plugin_forms.h"

#include <fstream>
#include <map>

namespace grudge::actions {
namespace {

// ---- Grudgeborn.esp ------------------------------------------------------------------------------

struct Forms {
    bool looked = false, ok = false;
    RE::TESQuest* quest = nullptr;
    RE::TESFaction* mode = nullptr;
    RE::BGSKeyword* target = nullptr;
    RE::BGSKeyword* home = nullptr;
    RE::BGSKeyword* leader = nullptr;
};
Forms g_forms;

const Forms& F() {
    if (g_forms.looked) return g_forms;
    g_forms.looked = true;
    auto* dh = RE::TESDataHandler::GetSingleton();
    if (!dh) return g_forms;
    g_forms.quest = dh->LookupForm<RE::TESQuest>(forms::GB_ActionsQuest, forms::kPlugin);
    g_forms.mode = dh->LookupForm<RE::TESFaction>(forms::GB_ActionFaction, forms::kPlugin);
    g_forms.target = dh->LookupForm<RE::BGSKeyword>(forms::GB_LinkTarget, forms::kPlugin);
    g_forms.home = dh->LookupForm<RE::BGSKeyword>(forms::GB_LinkHome, forms::kPlugin);
    g_forms.leader = dh->LookupForm<RE::BGSKeyword>(forms::GB_LinkLeader, forms::kPlugin);
    g_forms.ok = g_forms.quest && g_forms.mode && g_forms.target && g_forms.home && g_forms.leader;
    if (g_forms.ok) spdlog::info("actions: {} found (quest {:08X})", forms::kPlugin, g_forms.quest->GetFormID());
    else spdlog::warn("actions: {} is not loaded (or is missing records): planned events are left to the sim", forms::kPlugin);
    return g_forms;
}

// Package modes: the rank in GB_ActionFaction that picks each package (plugin_forms.h, from data/plugin/actions.json).
enum class Mode : std::int8_t {
    None = 0,
    Walk = forms::kMode_GB_ActTravelWalk,
    Run = forms::kMode_GB_ActTravelRun,
    Sneak = forms::kMode_GB_ActSneakTo,
    Wait = forms::kMode_GB_ActWaitAt,
    Sandbox = forms::kMode_GB_ActSandbox,
    Sleep = forms::kMode_GB_ActSleep,
    Follow = forms::kMode_GB_ActFollow,
    Stalk = forms::kMode_GB_ActStalk,
    Flee = forms::kMode_GB_ActFlee,
    Home = forms::kMode_GB_ActReturnHome,
    Hold = forms::kMode_GB_ActHold,
    Activate = forms::kMode_GB_ActActivate,
};

// "Skyrim.esm:013420" (or "Skyrim.esm|013420") -> the form.
template <class T>
T* Lookup(const std::string& s) {
    const auto sep = s.find_last_of(":|");
    if (sep == std::string::npos) return nullptr;
    auto* dh = RE::TESDataHandler::GetSingleton();
    const auto id = static_cast<RE::FormID>(std::strtoul(s.c_str() + sep + 1, nullptr, 16));
    return dh && id ? look::Up<T>(id, s.substr(0, sep)) : nullptr;
}

// ---- the toolkit ---------------------------------------------------------------------------------

// Rank in a faction, set in place if he is already in it (AddToFaction otherwise).
void SetRank(RE::Actor* a, RE::TESFaction* f, std::int8_t rank) {
    if (auto* changes = a->extraList.GetByType<RE::ExtraFactionChanges>())
        for (auto& fr : changes->factionChanges)
            if (fr.faction == f) {
                fr.rank = rank;
                return;
            }
    a->AddToFaction(f, rank);
}

// The quest's Actor slots. A slot is free when nobody is in it or its actor no longer has an action (rank 0): the
// game offers no way to clear an alias from native code, so a released actor stays in his slot, inert, until reused.
RE::BGSRefAlias* SlotOf(RE::Actor* a, bool take) {
    const Forms& f = F();
    if (!f.ok) return nullptr;
    if (!quests::Running(f.quest) && !f.quest->IsStarting()) {
        f.quest->Start();
        spdlog::info("actions: started GB_ActionsQuest");
    }
    RE::BGSRefAlias* free = nullptr;
    for (auto* base : f.quest->aliases) {
        auto* ref = base ? skyrim_cast<RE::BGSRefAlias*>(base) : nullptr;
        if (!ref) continue;
        auto* who = ref->GetActorReference();
        if (who == a) return ref;
        const bool idle = !who || who->IsDead() || who->IsDeleted() || who->GetFactionRank(f.mode, false) <= 0;
        if (idle && !free) free = ref;
    }
    if (take && free) free->ForceRefTo(a);
    return take ? free : nullptr;
}

void Link(RE::Actor* a, RE::BGSKeyword* kw, RE::TESObjectREFR* to) {
    if (kw) a->extraList.SetLinkedRef(to, kw);
}

// Point him at a package: target / home / leader (null = leave as is).
bool Assign(RE::Actor* a, Mode m, RE::TESObjectREFR* target, RE::TESObjectREFR* home = nullptr, RE::Actor* leader = nullptr) {
    const Forms& f = F();
    if (!f.ok || !a || a->IsDead()) return false;
    if (!SlotOf(a, true)) {
        spdlog::warn("actions: all {} action slots busy; {:08X} keeps his own AI", 16, a->GetFormID());
        return false;
    }
    if (target) Link(a, f.target, target);
    if (home) Link(a, f.home, home);
    if (leader) Link(a, f.leader, leader);
    SetRank(a, f.mode, static_cast<std::int8_t>(m));
    a->EvaluatePackage(true, false);
    return true;
}

// Back to his own AI.
void Release(RE::Actor* a) {
    const Forms& f = F();
    if (!f.ok || !a) return;
    SetRank(a, f.mode, 0);
    Link(a, f.target, nullptr);
    Link(a, f.leader, nullptr);
    a->EvaluatePackage(true, false);
    townsfolk::Resume(a);
}

float Distance(RE::TESObjectREFR* a, RE::TESObjectREFR* b) {
    if (!a || !b) return 1e9f;
    auto* ca = a->GetParentCell();
    auto* cb = b->GetParentCell();
    if (!ca || !cb) return 1e9f;
    const bool interior = ca->IsInteriorCell() || cb->IsInteriorCell();
    if (interior ? ca != cb : a->GetWorldspace() != b->GetWorldspace()) return 1e9f;
    return a->GetPosition().GetDistance(b->GetPosition());
}

// A locked door or container, opened as he would: with its key if he carries it, else picked if his Lockpicking is up
// to the lock (a little slack: he has all night). "Requires key" locks stop him.
bool OpenLock(RE::Actor* a, RE::TESObjectREFR* door, std::string& how) {
    auto* lock = door ? door->GetLock() : nullptr;
    if (!lock || !lock->IsLocked()) {
        how = "the door was open";
        return true;
    }
    if (lock->key && a->GetInventoryCounts()[lock->key] > 0) {
        lock->SetLocked(false);
        how = "opened it with a key";
        return true;
    }
    const auto level = door->GetLockLevel();
    static constexpr float kNeed[]{ 0, 25, 50, 75, 100 };
    const auto li = static_cast<int>(level);
    if (level == RE::LOCK_LEVEL::kRequiresKey || li < 0 || li > 4) {
        how = "could not get the door open";
        return false;
    }
    const float skill = a->AsActorValueOwner()->GetActorValue(RE::ActorValue::kLockpicking);
    if (skill + 25.0f < kNeed[li]) {
        how = "could not get the door open";
        return false;
    }
    lock->SetLocked(false);
    how = "picked the lock";
    return true;
}

// Through a load door: to where it leads (its teleport marker on the other side).
bool PassDoor(RE::Actor* a, RE::TESObjectREFR* door) {
    auto* tele = door ? door->extraList.GetByType<RE::ExtraTeleport>() : nullptr;
    auto* data = tele ? tele->teleportData : nullptr;
    auto other = data ? data->linkedDoor.get() : RE::TESObjectREFRPtr{};
    if (!other) return false;
    a->MoveTo(other.get());
    a->SetPosition(data->position, true);
    return true;
}

bool CastSpell(RE::Actor* a, const std::string& form, RE::TESObjectREFR* target) {
    auto* spell = Lookup<RE::SpellItem>(form);
    auto* caster = a ? a->GetMagicCaster(RE::MagicSystem::CastingSource::kInstant) : nullptr;
    if (!spell || !caster) return false;
    caster->CastSpellImmediate(spell, false, target ? target : a, 1.0f, false, 0.0f, a);
    return true;
}

bool PlayIdle(RE::Actor* a, const std::string& form, RE::TESObjectREFR* target) {
    auto* idle = Lookup<RE::TESIdleForm>(form);
    auto* proc = a ? a->GetActorRuntimeData().currentProcess : nullptr;
    return idle && proc && proc->PlayIdle(a, idle, target);
}

// Knocked out: down where he stands (the game's unconscious state), not dead.
void Knockout(RE::Actor* victim) {
    if (!victim || victim->IsDead()) return;
    victim->StopCombat();
    victim->SetLifeState(RE::ACTOR_LIFE_STATE::kUnconcious);
}

void Kill(RE::Actor* victim) {
    if (victim && !victim->IsDead()) victim->KillImmediate();
}

// Goods worth up to maxValue out of a container (or pockets) into his: the most valuable first, never quest items.
int TakeGoods(RE::TESObjectREFR* from, RE::Actor* to, int maxValue) {
    if (!from || !to) return 0;
    struct Item {
        RE::TESBoundObject* obj;
        int count, value;
    };
    std::vector<Item> items;
    for (auto& [obj, entry] : from->GetInventory()) {
        if (!obj || entry.first <= 0 || entry.second->IsQuestObject() || obj->GetGoldValue() <= 0) continue;
        items.push_back({ obj, entry.first, std::max(1, obj->GetGoldValue()) });
    }
    std::ranges::sort(items, std::greater{}, &Item::value);
    int taken = 0;
    for (const auto& it : items) {
        const int n = std::min(it.count, std::max(0, (maxValue - taken) / it.value));
        if (n <= 0) continue;
        from->RemoveItem(it.obj, n, RE::ITEM_REMOVE_REASON::kSteal, nullptr, to);
        taken += n * it.value;
        if (taken >= maxValue) break;
    }
    return taken;
}

bool Plant(RE::TESObjectREFR* into, const std::string& form, int count) {
    auto* obj = Lookup<RE::TESBoundObject>(form);
    if (!into || !obj) return false;
    into->AddObjectToContainer(obj, nullptr, std::max(1, count), nullptr);
    return true;
}

bool SetFire(RE::TESObjectREFR* at, const std::string& form) {
    auto* hazard = Lookup<RE::TESBoundObject>(form);
    return at && hazard && at->PlaceObjectAtMe(hazard, false);
}

// ---- where step targets are ----------------------------------------------------------------------

struct Run;
RE::Actor* ActorOf(const Run& r, int index);

RE::TESObjectREFR* CampMarker(const gb::CampView& c) {
    auto* loc = !c.form.empty() ? Lookup<RE::BGSLocation>(c.form) : RE::TESForm::LookupByEditorID<RE::BGSLocation>(c.location);
    return loc ? loc->worldLocMarker.get().get() : nullptr;
}
RE::TESObjectREFR* CampMarker(const std::string& campName) {
    for (const auto& c : S().sim->camps())
        if (c.name == campName) return CampMarker(c);
    return nullptr;
}

RE::TESObjectREFR* PlaceRef(const gb::ActionPlace& p, const std::string& part) {
    const std::string& form = part == "inside" ? (p.insideDoor.empty() ? p.marker : p.insideDoor)
                              : part == "bed"       ? p.bed
                              : part == "container" ? p.container
                              : part == "marker"    ? (p.marker.empty() ? p.door : p.marker)
                                                    : p.door;
    return form.empty() ? nullptr : Lookup<RE::TESObjectREFR>(form);
}

// ---- the runner ----------------------------------------------------------------------------------

struct Run {
    gb::ActionView view;
    std::vector<RE::ActorHandle> actors;
    std::vector<bool> spawned;           // we made him (and remove him once he is gone home)
    int step = -1;                       // the step under way here
    bool started = false;                // its package / action is set
    double gameStart = 0;                // game hours when the step began
    double need = 0;                     // WaitUntil / Sleep: game hours to wait, fixed when the step began
    std::chrono::steady_clock::time_point born = std::chrono::steady_clock::now();
    std::chrono::steady_clock::time_point realStart, lastBeat;
    bool seen = false;
};
std::map<std::uint32_t, Run> g_runs;
int g_poll = 0;
bool g_testPlanned = false;
std::string g_testPlace;                 // INI [Actions] TestVisit
bool g_enabled = true;                   // INI [Actions] Enabled

RE::Actor* ActorOf(const Run& r, int index) {
    if (index < 0 || index >= static_cast<int>(r.actors.size())) return nullptr;
    auto a = r.actors[static_cast<std::size_t>(index)].get();
    return a ? a.get() : nullptr;
}

const gb::ActionPlace* PlaceNamed(const std::string& key) {
    for (const auto& p : S().data.actions.places)
        if (p.key == key) return &p;
    return nullptr;
}

RE::TESObjectREFR* Resolve(const Run& r, const std::string& target) {
    const auto colon = target.find(':');
    if (colon == std::string::npos) return nullptr;
    const std::string kind = target.substr(0, colon);
    std::string key = target.substr(colon + 1), part;
    if (kind == "place") {
        if (const auto dot = key.find('.'); dot != std::string::npos) part = key.substr(dot + 1), key.resize(dot);
        const auto* p = PlaceNamed(key);
        return p ? PlaceRef(*p, part) : nullptr;
    }
    if (kind == "camp") return CampMarker(key);
    if (kind == "person") {
        const auto id = static_cast<gb::PersonId>(std::strtoul(key.c_str(), nullptr, 10));
        for (int i = 0; i < static_cast<int>(r.view.actors.size()); ++i)
            if (r.view.actors[static_cast<std::size_t>(i)].person == id) return ActorOf(r, i);
    }
    return nullptr;
}

double GameHours() {
    auto* cal = RE::Calendar::GetSingleton();
    return cal ? cal->GetHoursPassed() : 0.0;
}

double HoursUntil(int hour) {
    auto* cal = RE::Calendar::GetSingleton();
    const double now = cal ? cal->GetHour() : 0.0;
    double d = hour - now;
    if (d < 0) d += 24;
    return d;
}

void Report(Run& r, int step, gb::StepState st, const std::string& note = {}) {
    S().sim->actionReport(r.view.id, step, st, note, r.seen);
    r.lastBeat = std::chrono::steady_clock::now();
    spdlog::info("actions: event {} step {} ({}) {}{}{}", r.view.id, step, gb::toString(r.view.steps[static_cast<std::size_t>(step)].kind),
                 gb::toString(st), note.empty() ? "" : ": ", note);
}

// Where to bring a participant in, given the step the event has reached.
RE::Actor* Bring(Run& r, int index) {
    auto* player = RE::PlayerCharacter::GetSingleton();
    const auto& who = r.view.actors[static_cast<std::size_t>(index)];
    if (auto* a = who.gameRef ? RE::TESForm::LookupByID<RE::Actor>(who.gameRef) : nullptr; a && !a->IsDead() && !a->IsDisabled() && a->Is3DLoaded())
        return a;  // already here
    auto* base = who.gameBase ? RE::TESForm::LookupByID<RE::TESBoundObject>(who.gameBase) : nullptr;
    if (!base) base = camps::SpawnBaseFor(who.outfitKey);
    if (!base || !player) {
        spdlog::info("actions: no actor base for {} ({}): event {} stays with the sim", who.name, who.outfitKey, r.view.id);
        return nullptr;
    }
    const auto& s = r.view.steps[static_cast<std::size_t>(std::clamp(r.view.step, 0, static_cast<int>(r.view.steps.size()) - 1))];
    RE::TESObjectREFR* anchor = nullptr;
    bool behind = false;
    switch (s.kind) {
    case gb::StepKind::WaitUntil:
    case gb::StepKind::EnterHome: anchor = Resolve(r, s.target); break;     // at the door already
    case gb::StepKind::Loiter:
    case gb::StepKind::LeaveHome:
    case gb::StepKind::Sleep: {
        auto* inside = Resolve(r, s.kind == gb::StepKind::LeaveHome ? s.target + ".inside" : s.target);
        if (inside && inside->GetParentCell() == player->GetParentCell()) anchor = inside;   // the player is in there
        else anchor = Resolve(r, s.kind == gb::StepKind::LeaveHome ? s.target : r.view.place.key.empty() ? s.target : "place:" + r.view.place.key);
        break;
    }
    default: behind = true; break;                                         // on his way: he walks in from out of sight
    }
    if (anchor && !anchor->Is3DLoaded()) anchor = nullptr, behind = true;
    const auto body = bodies::Take(who.person, who.gameRef, who.name, base, anchor ? anchor : player);  // his own body if he has one
    auto* a = body.actor;
    if (!a) return nullptr;
    if ((behind || !anchor) && !body.inView) {
        const float angle = player->GetAngleZ() + RE::NI_PI + (static_cast<float>(std::rand() % 1000) / 1000.0f - 0.5f) * 1.2f;
        const float dist = (45.0f + static_cast<float>(std::rand() % 20)) * 70.0f;
        auto pos = player->GetPosition();
        pos.x += std::sin(angle) * dist;
        pos.y += std::cos(angle) * dist;
        a->SetPosition(pos, true);
    }
    if (!who.name.empty()) othernames::Give(a, who.name);
    r.spawned[static_cast<std::size_t>(index)] = true;
    S().sim->actionSpawned(r.view.id, index, a->GetFormID());
    spdlog::info("actions: event {}: {} brought in as {:08X} ({})", r.view.id, who.name, a->GetFormID(), behind ? "out of sight" : "at the place");
    return a;
}

// Done with the run here: everyone back to his own AI; men we made go once out of sight.
std::vector<RE::ActorHandle> g_toRemove;
void EndRun(Run& r) {
    for (std::size_t i = 0; i < r.actors.size(); ++i) {
        auto* a = ActorOf(r, static_cast<int>(i));
        if (!a) continue;
        Release(a);
        if (r.spawned[i]) {
            if (auto* home = F().home ? a->GetLinkedRef(F().home) : nullptr) Assign(a, Mode::Home, nullptr, home);  // walks off home, then goes
            g_toRemove.push_back(a->GetHandle());
        }
    }
}

void HandBack(Run& r, const char* why) {
    spdlog::info("actions: event {} handed back to the sim ({})", r.view.id, why);
    S().sim->actionEnd(r.view.id, gb::PlanEnd::HandedBack);
    EndRun(r);
}

// One step, again and again until it reports. Returns false when the run is over.
bool Drive(Run& r) {
    auto* player = RE::PlayerCharacter::GetSingleton();
    const auto& steps = r.view.steps;
    if (r.step >= static_cast<int>(steps.size())) return false;
    const auto& s = steps[static_cast<std::size_t>(r.step)];
    const int whoIndex = std::max(0, s.who);
    RE::Actor* a = ActorOf(r, whoIndex);
    RE::Actor* other = ActorOf(r, s.other);
    if (!a || a->IsDead()) {
        S().sim->actionEnd(r.view.id, gb::PlanEnd::Dead);
        EndRun(r);
        return false;
    }
    if (a->IsInCombat() && a->GetActorRuntimeData().currentCombatTarget.get().get() == player) {
        S().sim->actionEnd(r.view.id, gb::PlanEnd::Interrupted);
        EndRun(r);
        return false;
    }
    bool los = false;
    if (Distance(player, a) < 4000.0f && player->HasLineOfSight(a, los)) r.seen = true;
    const auto now = std::chrono::steady_clock::now();
    if (!r.started) {
        r.started = true;
        r.gameStart = GameHours();
        r.realStart = now;
        // a wait whose hour has already passed (he came late) is over at once
        if (s.until >= 0) r.need = HoursUntil(s.until) > 12.0 ? 0.0 : HoursUntil(s.until);
        else r.need = s.hours;
        Report(r, r.step, gb::StepState::Running);
    }
    const float realSecs = std::chrono::duration<float>(now - r.realStart).count();
    const double gameHrs = GameHours() - r.gameStart;
    auto done = [&](const std::string& note = {}) {
        Report(r, r.step, gb::StepState::Done, note);
        ++r.step;
        r.started = false;
        return r.step < static_cast<int>(steps.size());
    };
    auto fail = [&](const std::string& note) {
        Report(r, r.step, gb::StepState::Failed, note);
        if (!s.optional) {
            EndRun(r);
            return false;
        }
        ++r.step;
        r.started = false;
        return true;
    };
    RE::TESObjectREFR* target = Resolve(r, s.target);
    RE::TESObjectREFR* home = Resolve(r, r.view.home);
    // Walked out of the loaded world (or the player left him behind): the sim carries on from here.
    const bool settled = now - r.born > 15s;  // a man just placed takes a moment to get his 3D
    if (settled && !a->Is3DLoaded() && s.kind != gb::StepKind::Loiter && s.kind != gb::StepKind::LeaveHome && s.kind != gb::StepKind::Sleep) {
        if (s.kind == gb::StepKind::ReturnHome || s.kind == gb::StepKind::Flee) return done("out of sight");
        HandBack(r, "out of the loaded area");
        return false;
    }
    auto travel = [&](Mode m, RE::TESObjectREFR* to, float radius) {
        if (!to) return fail("nowhere to go");
        if (gameHrs < 0.01 && realSecs < 1.5f) Assign(a, m, to, home);
        if (Distance(a, to) <= radius) return done();
        // Stuck for minutes where the player can't see: the rest of the way happens off the page.
        if (realSecs > 180.0f && !(Distance(player, a) < 3000.0f && los)) {
            a->MoveTo(to);
            return done("caught up off-screen");
        }
        return true;
    };
    switch (s.kind) {
    case gb::StepKind::Travel: return travel(Mode::Walk, target, 300.0f);
    case gb::StepKind::Run: return travel(Mode::Run, target, 300.0f);
    case gb::StepKind::Sneak: return travel(Mode::Sneak, target, 200.0f);
    case gb::StepKind::ReturnHome: return travel(Mode::Home, home ? home : target, 600.0f);
    case gb::StepKind::Flee: return travel(Mode::Flee, home ? home : target, 600.0f);
    case gb::StepKind::WaitUntil:
    case gb::StepKind::Sleep: {
        if (gameHrs < 0.01 && realSecs < 1.5f) Assign(a, s.kind == gb::StepKind::Sleep ? Mode::Sleep : Mode::Wait, target, home);
        return gameHrs >= r.need ? done() : true;
    }
    case gb::StepKind::Loiter:
        if (gameHrs < 0.01 && realSecs < 1.5f) Assign(a, Mode::Sandbox, target, home);
        return gameHrs >= s.hours ? done() : true;
    case gb::StepKind::EnterHome: {
        if (!target) return fail("no door");
        if (gameHrs < 0.01 && realSecs < 1.5f) Assign(a, Mode::Walk, target, home);
        if (Distance(a, target) > 250.0f) return realSecs > 180.0f ? fail("never reached the door") : true;
        std::string how;
        if (!OpenLock(a, target, how)) return fail(how);
        if (how == "picked the lock") {
            Assign(a, Mode::Hold, nullptr);
            if (auto it = S().data.actions.forms.idles.find("lockpick"); it != S().data.actions.forms.idles.end()) PlayIdle(a, it->second, target);
        }
        if (!PassDoor(a, target)) return fail("the door leads nowhere");
        if (auto* inside = Resolve(r, s.target + ".inside")) Assign(a, Mode::Sandbox, inside, home);
        return done(how);
    }
    case gb::StepKind::LeaveHome: {
        auto* inside = Resolve(r, s.target + ".inside");
        if (!inside) return fail("no way out");
        // Unseen inside (the player is outside): out he comes. Seen: he walks to the door first.
        if (a->Is3DLoaded() && Distance(a, inside) > 250.0f && realSecs < 120.0f) {
            if (gameHrs < 0.01 && realSecs < 1.5f) Assign(a, Mode::Walk, inside, home);
            return true;
        }
        if (!PassDoor(a, inside)) return fail("the door leads nowhere");
        Assign(a, Mode::Home, nullptr, home);
        return done();
    }
    case gb::StepKind::Follow:
    case gb::StepKind::Escort: {
        if (!other) return fail("nobody to follow");
        if (s.kind == gb::StepKind::Follow) {
            if (gameHrs < 0.01 && realSecs < 1.5f) Assign(a, Mode::Follow, nullptr, home, other);
            return (s.hours > 0 && gameHrs >= s.hours) ? done() : true;
        }
        if (gameHrs < 0.01 && realSecs < 1.5f) {
            Assign(other, Mode::Follow, nullptr, nullptr, a);  // the captive walks behind him
            Assign(a, Mode::Walk, target, home);
        }
        return Distance(a, target) <= 400.0f ? done() : true;
    }
    case gb::StepKind::Cast: {
        auto it = S().data.actions.forms.spells.find(s.param);
        const std::string form = it != S().data.actions.forms.spells.end() ? it->second : s.param;
        return CastSpell(a, form, other ? other : nullptr) ? done() : fail("no such spell: " + s.param);
    }
    case gb::StepKind::Idle: {
        auto it = S().data.actions.forms.idles.find(s.param);
        const std::string form = it != S().data.actions.forms.idles.end() ? it->second : s.param;
        if (realSecs < 0.5f) Assign(a, Mode::Hold, nullptr);
        if (realSecs < 1.0f) return true;  // a moment to stop walking
        return PlayIdle(a, form, other) ? done() : (s.optional ? done("the idle would not play") : fail("the idle would not play"));
    }
    case gb::StepKind::Knockout:
        if (!other) return fail("nobody to knock out");
        Knockout(other);
        return done();
    case gb::StepKind::Kill:
        if (!other) return fail("nobody to kill");
        Kill(other);
        return done();
    case gb::StepKind::Take: {
        RE::TESObjectREFR* from = other ? other : Resolve(r, s.target.empty() ? std::string{} : s.target);
        const int took = TakeGoods(from, a, std::max(1, s.amount));
        return done(std::format("took {} septims' worth", took));
    }
    case gb::StepKind::Plant: {
        auto it = S().data.actions.forms.items.find(s.param);
        const std::string form = it != S().data.actions.forms.items.end() ? it->second : s.param;
        return Plant(other ? other : target, form, std::max(1, s.amount)) ? done() : fail("nothing to plant");
    }
    case gb::StepKind::SetFire: {
        auto it = S().data.actions.forms.hazards.find(s.param.empty() ? std::string("fire") : s.param);
        return it != S().data.actions.forms.hazards.end() && SetFire(target ? target : a, it->second) ? done() : fail("no fire");
    }
    case gb::StepKind::Fight:
        if (other) a->StartCombat(other);
        return done();
    case gb::StepKind::StopFight:
        a->StopCombat();
        return done();
    case gb::StepKind::Evidence:
        return done();  // the sim records it on the report (a gb::Evidence) and evidenceToPlace lays it out
    default: return fail("not supported in game");
    }
}

// Evidence at places of data/actions.json near the player: each put in the world once.
void PlaceEvidence(const gb::ActionContext& ctx) {
    for (const auto& ev : S().sim->evidenceToPlace(ctx)) {
        auto* door = ev.place.key.empty() ? nullptr : PlaceRef(ev.place, "");
        bool placed = false;
        switch (ev.evidence.kind) {
        case gb::EvidenceKind::Burgled: {
            // A forced lock stays as he left it: open. A ransacked room: the best thing in its container is gone (removed,
            // not moved: what the thief took never reaches the player's hands).
            if (auto* lock = door ? door->GetLock() : nullptr) lock->SetLocked(false);
            if (auto* box = ev.place.key.empty() ? nullptr : PlaceRef(ev.place, "container"))
                for (auto& [obj, entry] : box->GetInventory())
                    if (obj && entry.first > 0 && !entry.second->IsQuestObject() && obj->GetGoldValue() >= 10) {
                        box->RemoveItem(obj, entry.first, RE::ITEM_REMOVE_REASON::kRemove, nullptr, nullptr);
                        break;
                    }
            placed = door != nullptr;
            break;
        }
        case gb::EvidenceKind::Body: {
            auto* at = ev.place.key.empty() ? nullptr : PlaceRef(ev.place, "marker");
            auto* base = ev.person.gameBase ? RE::TESForm::LookupByID<RE::TESBoundObject>(ev.person.gameBase) : camps::SpawnBaseFor(ev.person.outfitKey);
            if (at && base && at->Is3DLoaded())
                if (auto body = at->PlaceObjectAtMe(base, false); body && body->As<RE::Actor>()) {
                    auto* a = body->As<RE::Actor>();
                    if (!ev.person.name.empty()) othernames::Give(a, ev.person.name);
                    a->KillImmediate();
                    placed = true;
                }
            break;
        }
        default:
            spdlog::info("actions: evidence '{}' at {} has no form to place yet", gb::toString(ev.evidence.kind), ev.place.key);
            placed = true;  // told once
            break;
        }
        if (placed) {
            S().sim->evidencePlaced(ev.evidence.id);
            spdlog::info("actions: evidence '{}' placed at {} ({})", gb::toString(ev.evidence.kind), ev.place.key, ev.evidence.text);
        }
    }
}

gb::ActionContext Context(const gb::PlayerState& st) {
    auto* player = RE::PlayerCharacter::GetSingleton();
    gb::ActionContext ctx;
    ctx.hold = st.hold;
    ctx.town = people::PlaceOf(player);
    ctx.inQuestScene = st.inDialogue;
    for (const auto& p : S().data.actions.places) {
        auto* door = PlaceRef(p, "");
        auto* inside = PlaceRef(p, "inside");
        if ((door && door->Is3DLoaded()) || (inside && inside->GetParentCell() == player->GetParentCell())) ctx.placesNear.push_back(p.key);
    }
    for (const auto& c : S().sim->camps())
        if (auto* m = CampMarker(c); m && m->Is3DLoaded()) ctx.campsNear.push_back(c.name);
    return ctx;
}

void ReadIni() {
    auto in = config::Open();
    std::string line, section;
    while (std::getline(in, line)) {
        if (auto c = line.find_first_of(";#"); c != std::string::npos) line.resize(c);
        auto trim = [](std::string v) {
            const auto a = v.find_first_not_of(" \t\r"), b = v.find_last_not_of(" \t\r");
            return a == std::string::npos ? std::string{} : v.substr(a, b - a + 1);
        };
        line = trim(line);
        if (line.empty()) continue;
        if (line.front() == '[') {
            section = trim(line.substr(1, line.find(']') - 1));
            continue;
        }
        const auto eq = line.find('=');
        if (section != "Actions" || eq == std::string::npos) continue;
        const std::string key = trim(line.substr(0, eq)), value = trim(line.substr(eq + 1));
        if (key == "Enabled") g_enabled = value != "0";
        else if (key == "TestVisit") g_testPlace = value;
    }
    spdlog::info("actions: Enabled {}, TestVisit '{}'", g_enabled, g_testPlace);
}

}  // namespace

bool Patrol(RE::Actor* a, RE::TESObjectREFR* at) { return a && at && Assign(a, Mode::Sandbox, at, at); }

bool Busy(RE::Actor* a) { return a && F().ok && a->GetFactionRank(F().mode, false) > 0; }
bool Send(RE::Actor* a, RE::TESObjectREFR* to, bool run) { return a && to && !Busy(a) && Assign(a, run ? Mode::Run : Mode::Walk, to); }
bool Stay(RE::Actor* a) { return a && !Busy(a) && Assign(a, Mode::Hold, nullptr); }
void Done(RE::Actor* a, RE::FormID to) {
    if (!a || !F().ok) return;
    const int mode = a->GetFactionRank(F().mode, false);
    if (!to) {
        if (mode == static_cast<int>(Mode::Hold)) Release(a);
        return;
    }
    auto* at = a->GetLinkedRef(F().target);
    if ((mode == static_cast<int>(Mode::Walk) || mode == static_cast<int>(Mode::Run)) && (!at || at->GetFormID() == to || to == 0xFFFFFFFF)) Release(a);
}
bool Idle(RE::Actor* a, const std::string& form) { return PlayIdle(a, form, nullptr); }

void Free(RE::Actor* a) {  // not if a planned event has since given him something else to do
    if (a && F().ok && a->GetFactionRank(F().mode, false) == static_cast<int>(Mode::Sandbox)) Release(a);
}

RE::TESObjectREFR* CampSpot(const std::string& campName) { return CampMarker(campName); }
RE::TESObjectREFR* CampSpot(const gb::CampView& camp) { return CampMarker(camp); }

void Install() {
    ReadIni();
}

void Reset() {
    g_runs.clear();  // the save's actors are gone or reloaded; live events are picked up again from the sim
    g_testPlanned = false;
    g_poll = 0;
}

void Tick(const gb::PlayerState& st, float dtHours) {
    auto& s = S();
    if (!g_enabled || !s.sim || ++g_poll % 2) return;  // once a second
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (!player || !F().ok) return;
    if (!g_testPlanned && !g_testPlace.empty()) {
        g_testPlanned = true;
        if (const auto id = s.sim->planTestVisit(g_testPlace)) RE::ConsoleLog::GetSingleton()->Print("Grudgeborn: test visit %u planned to %s", id, g_testPlace.c_str());
    }
    // Remove the men we made once nobody can see them go.
    std::erase_if(g_toRemove, [&](RE::ActorHandle& h) {
        auto a = h.get();
        if (!a) return true;
        if (a->Is3DLoaded() && Distance(player, a.get()) < 5000.0f) return false;
        bodies::Dismiss(a.get());  // a named man's body is kept, only hidden
        return true;
    });
    // Time skipped (wait, sleep, fast travel): the sim takes every live event from here.
    if (dtHours >= 1.0f) {
        for (auto& [id, r] : g_runs) HandBack(r, "time skipped");
        g_runs.clear();
    }
    const gb::ActionContext ctx = Context(st);
    // New events to play out here, and events the sim still thinks live after a load.
    if (!player->IsInCombat())
        for (auto& v : s.sim->pollActions(ctx)) {
            if (g_runs.contains(v.id)) continue;
            if (v.state != gb::ActionState::Live && !s.sim->actionStart(v.id)) continue;
            Run r;
            r.view = v;
            r.step = v.step;
            r.actors.resize(v.actors.size());
            r.spawned.resize(v.actors.size());
            bool ok = true;
            for (int i = 0; i < static_cast<int>(v.actors.size()) && ok; ++i) {
                auto* a = Bring(r, i);
                if (a) r.actors[static_cast<std::size_t>(i)] = a->GetHandle();
                else ok = false;
            }
            if (!ok) {
                HandBack(r, "could not bring everyone in");
                continue;
            }
            spdlog::info("actions: event {} ({}) live at step {} near {}", v.id, v.kind, v.step, v.place.key);
            g_runs.emplace(v.id, std::move(r));
        }
    // Drive them.
    for (auto it = g_runs.begin(); it != g_runs.end();) {
        Run& r = it->second;
        auto now = s.sim->action(r.view.id);
        if (!now || now->state != gb::ActionState::Live) {  // the sim took it back, or it ended
            EndRun(r);
            it = g_runs.erase(it);
            continue;
        }
        if (!Drive(r)) {
            it = g_runs.erase(it);
            continue;
        }
        if (std::chrono::steady_clock::now() - r.lastBeat > 20s) Report(r, r.step, gb::StepState::Running);  // still at it
        ++it;
    }
    if (g_poll % 10 == 0) PlaceEvidence(ctx);
}

}  // namespace grudge::actions
