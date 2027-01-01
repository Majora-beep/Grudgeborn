// The player's defeat in Skyrim: catching the death, asking the simulation what happens (gb/defeat.h), staging it.
//
// How the death is caught: the player is made essential (the actor base flag Papyrus' SetEssential sets; Respawn -
// Soulslike Edition does the same), so at 0 health he enters bleedout instead of dying. TESEnterBleedoutEvent tells us;
// nothing is hooked or patched. Then: controls off, fade to black, health back to the plan's level (which ends the
// bleedout), the outcome staged, time passed, fade in, the note. The real death, when the plan says so, is Papyrus'
// Actor.KillEssential on the player.
//
// Other death mods (logged at load, docs/DESIGN.md "Defeat"):
//  - Respawn - Soulslike Edition (Respawn - Death Overhaul.esp, LoreRim's own; "Save our Souls - Death Alternative" is
//    its LoreRim patch): makes the player essential and, on OnEnterBleedout, waits fRespawndelays (LoreRim: 10 s) and
//    acts only if he is still bleeding out. DefeatMode 1: its PlayerRef alias is emptied while Grudgeborn has deaths
//    (refilled when DefeatMode goes back to 0 or 2). DefeatMode 2: it keeps running; Grudgeborn takes the deaths to its
//    own people and gets the player up within two seconds, so Respawn's check finds him standing and steps aside.
//  - Trick Death (TrickDeath.dll, the OoT bridge profiles' Game Over): owns the bleedout and shows its Game Over menu.
//    Grudgeborn makes that menu "Load Last Save" or "Continue" (user, 2026-12-21: "the only options should be to reload
//    the save, or continue which would activate grudgeborns death mechanics"): at each load its other respawns are
//    blocked (TrickDeathNative.SetRespawnPolicy, [Defeat] TrickDeathBlock), the context is read where he fell (its
//    TrickDeathStarted animation event: the last one to hit him, the place, who is near, what he carries), and when a
//    respawn option is picked (TrickDeath_RespawnSelected, [Defeat] TrickDeathOptions) and Trick Death has him up
//    (TrickDeath_RespawnCompleted / TrickDeathRespawn), Grudgeborn's defeat is staged as for a bleedout. The real death
//    turns Trick Death off for that one death (policy bit 16) and kills him. Another mod that revives him itself (the
//    OoT bridge's bottled fairy) sends the mod event Grudgeborn_SpareDefeat while he is down.
//  - Requiem - ST - Essential Stay Down (GMSTs only: essential actors stay down longer): helps, nothing to do.
#include "state.h"

#include "gb/calendar.h"
#include "gb/fall_watch.h"
#include "plugin_forms.h"

#include <deque>
#include <fstream>
#include <mutex>
#include <set>

namespace grudge::defeat {
namespace {

using Clock = std::chrono::steady_clock;

// ---- config: Data/SKSE/Plugins/Grudgeborn/Grudgeborn.ini, [Defeat] ----------------------------------------------------

int g_modeIni = -1;  // -1 auto, 0 off, 1 every death, 2 only Grudgeborn's
int g_mode = 0;      // in effect, after looking at the other death mods
int g_tdOptions = 1 | 2 | 4;  // Trick Death's respawn options that bring Grudgeborn's defeat (1 here, 2 bed, 4 checkpoint)
int g_tdBlock = 2 | 4;        // ...and the ones its Game Over no longer offers (8 = Load Last Save is never blocked)

std::string Trim(std::string s) {
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) s.pop_back();
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front()))) s.erase(s.begin());
    return s;
}

bool g_skyTimelapse = true;  // SkyTimelapse: out of doors the hours he lay there run by in the sky

void ReadIni(gb::DefeatData& data) {
    auto in = config::Open();
    std::string line, section;
    while (std::getline(in, line)) {
        if (auto c = line.find(';'); c != std::string::npos) line.erase(c);
        line = Trim(line);
        if (line.empty()) continue;
        if (line.front() == '[') {
            section = line;
            continue;
        }
        const auto eq = line.find('=');
        if (section != "[Defeat]" || eq == std::string::npos) continue;
        const std::string key = Trim(line.substr(0, eq)), value = Trim(line.substr(eq + 1));
        try {
            if (key == "DefeatMode") g_modeIni = std::clamp(std::stoi(value), -1, 2);
            else if (key == "RealDeathChance") data.realDeathChance = std::clamp(std::stof(value) / 100.0f, 0.0f, 1.0f);
            else if (key == "SituationalDeath") data.situationalDeath = std::stoi(value) != 0;
            else if (key == "MaxDefeats") data.repeatMax = std::max(0, std::stoi(value));
            else if (key == "DefeatWindowHours") data.repeatWindowHours = std::max(1, std::stoi(value));
            else if (key == "RobTakes") data.takes = static_cast<gb::RobTakes>(std::clamp(std::stoi(value), 0, 3));
            else if (key == "RobGoldMin") data.goldMin = std::clamp(std::stof(value) / 100.0f, 0.0f, 1.0f);
            else if (key == "RobGoldMax") data.goldMax = std::clamp(std::stof(value) / 100.0f, 0.0f, 1.0f);
            else if (key == "SkyTimelapse") g_skyTimelapse = std::stoi(value) != 0;
            else if (key == "TrickDeathOptions") g_tdOptions = std::clamp(std::stoi(value), 0, 7);
            else if (key == "TrickDeathBlock") g_tdBlock = std::clamp(std::stoi(value), 0, 7);
        } catch (...) {
            spdlog::warn("defeat: bad value in Grudgeborn.ini: {}", line);
        }
    }
}

// ---- Papyrus calls (the game's own functions, no offsets) --------------------------------------------------------------

RE::BSScript::Internal::VirtualMachine* VM() { return RE::BSScript::Internal::VirtualMachine::GetSingleton(); }

bool CallStatic(const char* cls, const char* fn, RE::BSScript::IFunctionArguments* args) {
    std::unique_ptr<RE::BSScript::IFunctionArguments> own{ args };
    auto* vm = VM();
    RE::BSTSmartPointer<RE::BSScript::IStackCallbackFunctor> cb;
    const bool ok = vm && vm->DispatchStaticCall(cls, fn, own.get(), cb);
    if (!ok) spdlog::warn("defeat: {}.{} not sent", cls, fn);
    return ok;
}

bool CallMethod(RE::TESForm* form, const char* cls, const char* fn, RE::BSScript::IFunctionArguments* args) {
    std::unique_ptr<RE::BSScript::IFunctionArguments> own{ args };
    auto* vm = VM();
    auto* policy = vm ? vm->GetObjectHandlePolicy() : nullptr;
    auto* bind = vm ? vm->GetObjectBindPolicy() : nullptr;
    if (!form || !policy || !bind) return false;
    const RE::VMHandle h = policy->GetHandleForObject(static_cast<RE::VMTypeID>(form->GetFormType()), form);
    bool ok = h != policy->EmptyHandle();
    // The call needs a script object on the form. The player has none of his own (nor has a faction, or a chest): with few
    // mods nothing else puts one there, so the plain one is bound on first use, as in intel.cpp.
    RE::BSTSmartPointer<RE::BSScript::Object> obj;
    if (ok && (!vm->FindBoundObject(h, cls, obj) || !obj)) {
        ok = vm->CreateObject2(cls, obj) && obj;
        if (ok) bind->BindObject(obj, h);
    }
    RE::BSTSmartPointer<RE::BSScript::IStackCallbackFunctor> cb;
    ok = ok && vm->DispatchMethodCall(h, cls, fn, own.get(), cb);
    if (!ok) spdlog::warn("defeat: {}.{} on {:08X} not sent", cls, fn, form->GetFormID());
    return ok;
}

void Controls(bool on) {
    if (on) CallStatic("Game", "EnablePlayerControls", RE::MakeFunctionArguments(true, true, true, true, true, true, true, true, 0));
    else CallStatic("Game", "DisablePlayerControls", RE::MakeFunctionArguments(true, true, false, false, false, true, true, false, 0));
}

// Game.FadeOutGame(abFadingOut, abBlackFade, afSecsBeforeFade, afFadeDuration)
void Fade(bool out, float secs) { CallStatic("Game", "FadeOutGame", RE::MakeFunctionArguments(bool(out), true, 0.0f, float(secs))); }

// ---- Trick Death's respawn policy (TrickDeathNative.psc: RespawnHere 1, LastSleep 2, LastCheckpoint 4, ReloadSave 8,
// DisableTrickDeath 16; any blocking policy wins). Grudgeborn's policy is owned by the player's ref, global (no area),
// not kept in Trick Death's co-save: set again at every load. --------------------------------------------------------------

namespace td {
constexpr int kOff = 16;

void Policy(int blocked) {
    auto* owner = static_cast<RE::TESForm*>(RE::PlayerCharacter::GetSingleton());
    if (!owner) return;
    if (blocked)
        CallStatic("TrickDeathNative", "SetRespawnPolicy",
                   RE::MakeFunctionArguments(std::move(owner), static_cast<RE::TESForm*>(nullptr), static_cast<std::int32_t>(blocked), false));
    else
        CallStatic("TrickDeathNative", "ClearRespawnPolicies", RE::MakeFunctionArguments(std::move(owner)));
}

// The real death under Trick Death: it would catch this death too and show its Game Over again. So it is turned off
// first, and the death comes half a second later (td::Tick), after the policy call has run.
// He has only just been put up again and something may still protect him, so it is looked at every tick until he is dead.
struct Kill {
    bool pending = false;
    int tries = 0;
    Clock::time_point at{};
    RE::ActorHandle killer;
    std::string why;
} g_kill;

void Off(RE::Actor* killer, std::string why) {
    Policy(g_tdBlock | kOff);
    g_kill = { true, 0, Clock::now() + 1400ms, killer ? killer->GetHandle() : RE::ActorHandle{}, std::move(why) };
    spdlog::info("defeat: Trick Death turned off for the real death");
}
}  // namespace td

// ---- other death mods --------------------------------------------------------------------------------------------------

struct Others {
    bool respawn = false, saveOurSouls = false, trickDeath = false, stayDown = false, knockdown = false, acheron = false;
    std::vector<std::string> maybe;  // plugins whose name sounds like one
    bool any() const { return respawn || trickDeath || acheron || !maybe.empty(); }
} g_others;

// Acheron: takes the killing blow before it lands, the player's and other people's, and puts a keyword of its own on whoever
// it has down. Only looked up here.
bool AcheronHas(const RE::Actor* a) {
    static auto* down = [] {
        auto* dh = RE::TESDataHandler::GetSingleton();
        return dh && g_others.acheron ? dh->LookupForm<RE::BGSKeyword>(0x801, "Acheron.esm") : nullptr;
    }();
    return down && a && a->HasKeyword(down);
}

namespace rs {  // Respawn - Soulslike Edition: its _RespawnScript lives on _RespawnQuest's PlayerRef alias
constexpr const char* kPlugin = "Respawn - Death Overhaul.esp";
constexpr RE::FormID kQuest = 0xD61;
RE::TESQuest* quest = nullptr;
RE::BGSRefAlias* alias = nullptr;
RE::VMHandle handle = 0;

bool Find() {
    if (alias) return true;
    auto* dh = RE::TESDataHandler::GetSingleton();
    auto* vm = VM();
    auto* policy = vm ? vm->GetObjectHandlePolicy() : nullptr;
    quest = dh ? dh->LookupForm<RE::TESQuest>(kQuest, kPlugin) : nullptr;
    if (!quest || !policy) return false;
    for (auto* a : quest->aliases) {
        if (!a || a->GetVMTypeID() != RE::BGSRefAlias::VMTYPEID) continue;
        const RE::VMHandle h = policy->GetHandleForObject(RE::BGSRefAlias::VMTYPEID, a);
        RE::BSTSmartPointer<RE::BSScript::Object> obj;
        if (h != policy->EmptyHandle() && vm->FindBoundObject(h, "_RespawnScript", obj) && obj) {
            alias = static_cast<RE::BGSRefAlias*>(a);
            handle = h;
            break;
        }
    }
    if (!alias) spdlog::warn("defeat: Respawn - Soulslike Edition loaded but its _RespawnScript alias was not found");
    return alias != nullptr;
}

// DefeatMode 1: no OnEnterBleedout reaches Respawn. Otherwise: it runs as LoreRim set it up.
void Keep(int mode) {
    if (!Find()) return;
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (mode == 1 && alias->GetReference()) {
        auto* vm = VM();
        std::unique_ptr<RE::BSScript::IFunctionArguments> args{ RE::MakeFunctionArguments() };
        RE::BSTSmartPointer<RE::BSScript::IStackCallbackFunctor> cb;
        const bool sent = vm && vm->DispatchMethodCall(handle, "ReferenceAlias", "Clear", args.get(), cb);
        spdlog::info("defeat: Respawn - Soulslike Edition muted while Grudgeborn has every death (its PlayerRef alias emptied{})", sent ? "" : " - NOT sent");
    } else if (mode != 1 && player && quests::Running(quest) && !alias->GetReference()) {
        alias->ForceRefTo(player);
        spdlog::info("defeat: Respawn - Soulslike Edition's PlayerRef alias filled again");
    }
}
}  // namespace rs

// Trick Death: its Game Over's Continue is Grudgeborn's (every death, auto); Acheron: his defeat is Acheron's, unless the
// player says otherwise (then Grudgeborn has whatever Acheron lets through); Respawn alone: only Grudgeborn's own.
int ModeOf() { return g_modeIni >= 0 ? g_modeIni : g_others.trickDeath ? 1 : g_others.acheron ? 0 : g_others.respawn ? 2 : 1; }

void Detect() {
    auto* dh = RE::TESDataHandler::GetSingleton();
    auto loaded = [&](const char* name) { return dh && (dh->LookupLoadedModByName(name) || dh->LookupLoadedLightModByName(name)); };
    g_others = {};
    g_others.respawn = loaded(rs::kPlugin);
    g_others.saveOurSouls = loaded("Respawn - Death Overhaul (Defeated not Dead) - Lorerim.esp");
    g_others.stayDown = loaded("EssentialStayDown.esp");
    g_others.knockdown = loaded("Requiem_knockdown_patch.esp");
    g_others.trickDeath = REX::W32::GetModuleHandleW(L"TrickDeath.dll") != nullptr;
    g_others.acheron = loaded("Acheron.esm") && REX::W32::GetModuleHandleW(L"Acheron.dll") != nullptr;
    if (dh)
        for (auto* file : dh->files) {
            if (!file) continue;
            const std::string n(file->GetFilename());
            std::string low = n;
            std::ranges::transform(low, low.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            if (low.find("death") != std::string::npos || low.find("respawn") != std::string::npos || low.find("defeat") != std::string::npos ||
                low.find("bleedout") != std::string::npos)
                g_others.maybe.push_back(n);
        }
    g_mode = ModeOf();
    if (g_others.trickDeath)
        spdlog::info("defeat: Trick Death (TrickDeath.dll) has the bleedout and its Game Over menu - {}", g_mode == 0
                         ? "Grudgeborn stays out (DefeatMode 0)"
                         : fmt::format("Grudgeborn's defeat runs on its Continue (options {}, blocked {})", g_tdOptions, g_tdBlock));
    spdlog::info("defeat: other death mods - Respawn - Soulslike Edition {}, Save our Souls (its LoreRim patch) {}, Trick Death {}, Essential Stay Down {}, "
                 "Requiem knockdown {}, Acheron {}",
                 g_others.respawn ? "LOADED" : "no", g_others.saveOurSouls ? "LOADED" : "no", g_others.trickDeath ? "LOADED" : "no",
                 g_others.stayDown ? "LOADED" : "no", g_others.knockdown ? "LOADED" : "no", g_others.acheron ? "LOADED" : "no");
    for (const auto& m : g_others.maybe) spdlog::info("defeat:   plugin with a death-ish name: {}", m);
    static constexpr const char* names[]{ "off", "every death", "only deaths to Grudgeborn's outfits and nemeses" };
    spdlog::info("defeat: DefeatMode {} ({}){}", g_mode, names[g_mode], g_modeIni < 0 ? " - auto" : "");
}

// ---- essential: the catch ----------------------------------------------------------------------------------------------

bool g_essential = false;  // we want it on him at the moment
bool g_ours = false;       // and it was we who put it there. Another death mod's own is never taken off (its player died in earnest with Grudgeborn's defeats switched off)
std::optional<bool> g_savedOurs;  // what the save just loaded says of that; an older save says nothing
bool g_mortal = false;     // a real death didn't take: he stays mortal, so the next one is the game's own (until a load or a defeat)

// Only with a world to take the fall: until then (a save still being adapted, data that didn't load) a death is a death.
bool CanCatch() { return g_mode != 0 && !g_others.trickDeath && S().worldReady && S().sim; }

void SetEssential(bool on, bool whoever = false) {  // whoever: he is to die, so the mark goes, whoever put it there
    auto* player = RE::PlayerCharacter::GetSingleton();
    auto* base = player ? player->GetActorBase() : nullptr;
    if (!base) return;
    g_essential = on;
    if (on) {
        if (!base->actorData.actorBaseFlags.any(RE::ACTOR_BASE_DATA::Flag::kEssential)) g_ours = true;
        base->actorData.actorBaseFlags.set(RE::ACTOR_BASE_DATA::Flag::kEssential);
    } else if (g_ours || whoever) {
        g_ours = false;
        base->actorData.actorBaseFlags.reset(RE::ACTOR_BASE_DATA::Flag::kEssential);
        player->GetActorRuntimeData().boolFlags.reset(RE::Actor::BOOL_FLAGS::kEssential);  // his own copy of it, or no death takes
    }
}

// While a defeat is told and for a moment after he wakes, nothing hurts him: a second fall in the middle of the first
// would go unheard, and a horde is still standing over him.
bool g_shielded = false;
bool g_guarded = false;  // a nemesis's camera shot has the controls (intro.cpp)
bool g_flagOurs = false;  // the flag is on, and by us
int g_shieldTicks = -1;  // counts down once he is up; -1 = until told otherwise
constexpr int kShieldAfter = 8;  // 4 s

void ApplyShield() {
    auto* player = RE::PlayerCharacter::GetSingleton();
    auto* base = player ? player->GetActorBase() : nullptr;
    if (!base) return;
    auto& flags = base->actorData.actorBaseFlags;
    const bool want = g_shielded || g_guarded;
    if (want && !g_flagOurs && !flags.any(RE::ACTOR_BASE_DATA::Flag::kInvulnerable)) {
        flags.set(RE::ACTOR_BASE_DATA::Flag::kInvulnerable);
        g_flagOurs = true;
    } else if (!want && g_flagOurs) {
        flags.reset(RE::ACTOR_BASE_DATA::Flag::kInvulnerable);
        g_flagOurs = false;
    }
}

void Shield(bool on) {
    g_shielded = on;
    ApplyShield();
    g_shieldTicks = -1;
}

gb::FallWatch g_fall;

// The real death: what the plan says, or what the game would have done.
void RealDeath(RE::Actor* killer, const std::string& why) {
    auto* player = RE::PlayerCharacter::GetSingleton();
    g_fall.did(gb::FallWatch::Did::Killed);
    Shield(false);
    spdlog::info("defeat: the real death ({})", why);
    SetEssential(false, true);
    if (!CallMethod(player, "Actor", "KillEssential", RE::MakeFunctionArguments(static_cast<RE::Actor*>(killer))) && player) {
        spdlog::warn("defeat: the script call for it failed - killed outright");
        player->KillImmediate();
    }
}

// ---- who hit him last; a captive's doings ------------------------------------------------------------------------------

std::atomic<RE::FormID> g_lastHitBy{ 0 };
std::atomic<std::int64_t> g_lastHitAt{ 0 };
std::int64_t NowMs() { return std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now().time_since_epoch()).count(); }

std::vector<RE::TESFaction*> g_captorFactions;  // the captive is one of them meanwhile (as a disguise makes him)
std::atomic<bool> g_captive{ false };
std::atomic<bool> g_escapeHit{ false };
std::atomic<RE::FormID> g_gearChest{ 0 };
std::atomic<bool> g_gearTaken{ false };
std::atomic<bool> g_keyLifted{ false };      // the captor's key came into his pack from someone (the jailer's pocket)
std::atomic<RE::FormID> g_keyForm{ 0 };       // GB_CaptorKey, once the data is loaded

constexpr RE::FormID kLockpick = 0xA, kGold = 0xF;
constexpr float kLeash = 1500.0f;          // this far from his spot, a captor who sees him raises the alarm
constexpr float kRescueReach = 400.0f;     // a rescuer this close has him out
constexpr auto kRescueWarp = 60s;          // a rescuer not with him by then is put beside him

struct Held {
    RE::FormID spot = 0;            // where he woke (the camp's CaptiveMarker)
    RE::FormID jailer = 0;
    bool bound = false;             // the bonds applied in the game
    Clock::time_point boundCheck{};
    bool chestSetup = true;         // false: lock the chest (right after the capture)
    int chestTries = 0;
    bool lockpickPlanted = true;    // false: leave one in the camp (right after the capture)
    std::uint32_t seenSerial = 0;
    bool serialKnown = false;
    bool rescueStaged = false;
    Clock::time_point rescueSince{};
    int seenTicks = 0;              // ticks in a row a captor saw him past the leash
    Clock::time_point calmUntil{};  // just dragged back: the watch looks away while the camp settles
    bool boxOpen = false;
    bool endedByAct = false;        // the end came from his own doing (the box or the watch): its text is shown already
    bool afterHandled = false;
} g_held;
std::atomic<bool> g_activated{ false };     // Activate pressed while held (input thread); the box is chosen on the tick
std::atomic<RE::FormID> g_activatedOn{ 0 };
Clock::time_point g_outsideSince{};

void LetWait(RE::Actor* a, bool wait) {
    if (!a || a->IsDead()) return;
    a->AsActorValueOwner()->SetActorValue(RE::ActorValue::kWaitingForPlayer, wait ? 1.0f : 0.0f);
    a->EvaluatePackage(true, false);
}


void OnBleedout();
void OnFall();
void Begin(RE::Actor* killer, const gb::DefeatContext& ctx);

struct HitSink : RE::BSTEventSink<RE::TESHitEvent> {
    RE::BSEventNotifyControl ProcessEvent(const RE::TESHitEvent* e, RE::BSTEventSource<RE::TESHitEvent>*) override {
        if (!e || !e->target || !e->cause) return RE::BSEventNotifyControl::kContinue;
        auto* player = RE::PlayerCharacter::GetSingleton();
        if (e->target.get() == player && e->cause.get() != player) {
            g_lastHitBy = e->cause->GetFormID();
            g_lastHitAt = NowMs();
        } else if (e->cause.get() == player && g_captive) {
            g_escapeHit = true;  // a captive who strikes someone is breaking out
        }
        return RE::BSEventNotifyControl::kContinue;
    }
};

struct BleedSink : RE::BSTEventSink<RE::TESEnterBleedoutEvent> {
    RE::BSEventNotifyControl ProcessEvent(const RE::TESEnterBleedoutEvent* e, RE::BSTEventSource<RE::TESEnterBleedoutEvent>*) override {
        if (e && e->actor && e->actor.get() == RE::PlayerCharacter::GetSingleton())
            if (auto* tasks = SKSE::GetTaskInterface()) tasks->AddTask([] { OnBleedout(); });
        return RE::BSEventNotifyControl::kContinue;
    }
};

struct ContainerSink : RE::BSTEventSink<RE::TESContainerChangedEvent> {
    RE::BSEventNotifyControl ProcessEvent(const RE::TESContainerChangedEvent* e, RE::BSTEventSource<RE::TESContainerChangedEvent>*) override {
        const RE::FormID chest = g_gearChest;
        if (e && chest && e->oldContainer == chest && e->newContainer == 0x14) g_gearTaken = true;  // into the player's pack
        if (e && g_captive && e->newContainer == 0x14 && e->oldContainer != 0 && e->oldContainer != chest && g_keyForm && e->baseObj == g_keyForm)
            g_keyLifted = true;  // picked from the jailer's pocket (or his body)
        return RE::BSEventNotifyControl::kContinue;
    }
};

// ---- describing the defeat -----------------------------------------------------------------------------------------------

// The player's height over the last few seconds (sampled each tick), for falls. Cleared on a cell change, so a load
// door or a MoveTo never reads as a drop.
std::deque<std::pair<Clock::time_point, float>> g_heights;
RE::TESObjectCELL* g_heightCell = nullptr;
constexpr float kFallDrop = 1500.0f;  // game units (~21 m): a long fall onto rocks

void SampleHeight() {
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (!player || !player->Is3DLoaded()) return;
    auto* cell = player->GetParentCell();
    if (cell != g_heightCell) {
        g_heights.clear();
        g_heightCell = cell;
    }
    const auto now = Clock::now();
    g_heights.emplace_back(now, player->GetPosition().z);
    while (!g_heights.empty() && now - g_heights.front().first > 4s) g_heights.pop_front();
}

float RecentDrop() {
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (!player || g_heights.empty()) return 0;
    float top = player->GetPosition().z;
    for (const auto& [at, z] : g_heights) top = std::max(top, z);
    return top - player->GetPosition().z;
}

gb::KillerKind KindOf(RE::Actor* a) {
    if (!a) {
        // No one hit him: drowning (lava is not told apart yet: it reads as unknown), a long fall, or something unseen.
        auto* player = RE::PlayerCharacter::GetSingleton();
        if (auto* st = player ? player->AsActorState() : nullptr; st && st->IsSwimming()) return gb::KillerKind::Hazard;
        if (RecentDrop() >= kFallDrop) return gb::KillerKind::Fall;
        return gb::KillerKind::Unknown;
    }
    if (a->HasKeywordString("ActorTypeDragon")) return gb::KillerKind::Dragon;
    if (a->HasKeywordString("ActorTypeDaedra")) return gb::KillerKind::Daedra;  // before ActorTypeNPC: dremora
    if (a->HasKeywordString("ActorTypeUndead")) return gb::KillerKind::Undead;
    if (a->HasKeywordString("ActorTypeAnimal")) return gb::KillerKind::Animal;
    if (a->HasKeywordString("ActorTypeNPC")) return gb::KillerKind::Person;
    return gb::KillerKind::Creature;
}

bool LocHas(RE::BGSLocation* loc, std::initializer_list<const char*> kws) {
    for (; loc; loc = loc->parentLoc)
        for (const char* k : kws)
            if (loc->HasKeywordString(k)) return true;
    return false;
}

// Out of doors, places that belong to whoever lives there: they are not the ones to leave.
constexpr std::initializer_list<const char*> kLairs{ "LocTypeBanditCamp", "LocTypeForswornCamp", "LocTypeGiantCamp", "LocTypeMilitaryCamp",
                                                     "LocTypeMilitaryFort", "LocTypeDragonLair", "LocTypeHagravenNest", "LocTypeWarlockLair",
                                                     "LocTypeVampireLair", "LocTypeAnimalDen", "LocTypeDraugrCrypt", "LocTypeFalmerHive",
                                                     "LocTypeDwarvenAutomatons", "LocTypeDragonPriestLair", "LocTypeSprigganGrove",
                                                     "LocTypeWerewolfLair", "LocTypeOrcStronghold" };

gb::ItemKind ItemKindOf(RE::TESBoundObject* obj) {
    if (obj->GetFormID() == 0xF) return gb::ItemKind::Gold;  // Gold001
    if (obj->IsWeapon() || obj->Is(RE::FormType::Ammo)) return gb::ItemKind::Weapon;
    if (auto* kw = obj->As<RE::BGSKeywordForm>()) {
        if (kw->HasKeywordString("VendorItemGem") || kw->HasKeywordString("VendorItemJewelry") || kw->HasKeywordString("ArmorJewelry") ||
            kw->HasKeywordString("VendorItemSoulGem"))
            return gb::ItemKind::Valuable;
    }
    if (obj->IsArmor()) return gb::ItemKind::Armor;
    return gb::ItemKind::Other;
}

// ---- what the player uses ----------------------------------------------------------------------------------------------
// When he last put each thing on or took it off, in game days: a robber told to leave what he uses often (RobTakes 1)
// leaves those of the last few days, whatever he wears now, and his favourites.
constexpr float kUsedDays = 3.0f;
std::mutex g_usedLock;  // equip events may come from any thread
std::unordered_map<RE::FormID, float> g_used;

float Today() {
    auto* cal = RE::Calendar::GetSingleton();
    return cal ? cal->GetDaysPassed() : 0.0f;
}

struct EquipSink : RE::BSTEventSink<RE::TESEquipEvent> {
    RE::BSEventNotifyControl ProcessEvent(const RE::TESEquipEvent* e, RE::BSTEventSource<RE::TESEquipEvent>*) override {
        if (e && e->actor && e->baseObject && e->actor->IsPlayerRef()) {
            auto* form = RE::TESForm::LookupByID(e->baseObject);
            if (form && (form->IsWeapon() || form->IsArmor() || form->IsAmmo() || form->Is(RE::FormType::Light))) {
                std::scoped_lock l(g_usedLock);
                g_used[e->baseObject] = Today();
            }
        }
        return RE::BSEventNotifyControl::kContinue;
    }
};

bool UsedLately(RE::FormID id) {
    std::scoped_lock l(g_usedLock);
    const auto it = g_used.find(id);
    return it != g_used.end() && Today() - it->second < kUsedDays;
}

gb::DefeatContext Describe(RE::Actor* killer) {
    auto* player = RE::PlayerCharacter::GetSingleton();
    gb::DefeatContext c;
    c.kind = KindOf(killer);
    if (killer) {
        const gb::ActorInfo ai = people::Describe(killer);
        c.hasKiller = true;
        c.killerRef = ai.gameRef;
        c.killerBase = ai.gameBase;
        c.killerName = ai.gameName;
        c.killerRole = ai.role;
        c.killerFactions = ai.factions;
        c.killerRace = ai.race;
        c.killerFemale = ai.female;
        c.killerUnique = ai.unique;
        c.killerIsGuard = killer->IsGuard();
        if (auto* bandits = RE::TESForm::LookupByEditorID<RE::TESFaction>("BanditFaction")) c.killerIsBandit = killer->IsInFaction(bandits);
    }
    c.hold = people::HoldOf(player);
    auto* loc = player->GetCurrentLocation();
    if (loc)
        if (const char* e = loc->GetFormEditorID(); e && *e) c.location = e;
    c.inTown = people::InTown(player);
    c.nearTown = c.inTown || LocHas(loc, { "LocTypeHabitation", "LocTypeInn", "LocTypeFarm" });
    auto* cell = player->GetParentCell();
    c.inDungeon = LocHas(loc, { "LocTypeDungeon" }) || (cell && cell->IsInteriorCell() && !c.inTown && !LocHas(loc, { "LocTypeHouse", "LocTypeInn" }));
    if (!c.inDungeon && !c.nearTown && !(cell && cell->IsInteriorCell())) c.theirGround = LocHas(loc, kLairs);
    c.wilds = !c.inTown && !c.nearTown && !c.inDungeon && !(cell && cell->IsInteriorCell());
    if (c.kind == gb::KillerKind::Fall) c.fallHeight = RecentDrop();
    c.inQuestScene = player->GetCurrentScene() != nullptr;
    if (auto* mq = RE::TESForm::LookupByEditorID<RE::TESQuest>("MQ104")) c.dragonborn = mq->IsCompleted();
    // Who is near: followers to drag him out, people who might owe him.
    if (auto* pl = RE::ProcessLists::GetSingleton()) {
        pl->ForEachHighActor([&](RE::Actor* a) {
            if (!a || a->IsDead() || a == killer || a->GetPosition().GetDistance(player->GetPosition()) > 4000.0f) return RE::BSContainer::ForEachResult::kContinue;
            if (a->IsPlayerTeammate()) c.followers.push_back(a->GetFormID());
            else if (a->HasKeywordString("ActorTypeNPC") && !people::Mannequin(a) && !a->IsHostileToActor(player)) c.nearby.push_back(a->GetFormID());
            return RE::BSContainer::ForEachResult::kContinue;
        });
    }
    // What he carries.
    for (auto& [obj, entry] : player->GetInventory()) {
        if (!obj || entry.first <= 0) continue;
        const auto kind = ItemKindOf(obj);
        if (kind == gb::ItemKind::Gold) {
            c.gold += entry.first;
            continue;
        }
        gb::DefeatItem it;
        it.form = obj->GetFormID();
        if (const char* n = obj->GetName(); n) it.name = n;
        it.count = entry.first;
        it.value = obj->GetGoldValue();
        it.kind = kind;
        it.quest = entry.second && entry.second->IsQuestObject();
        it.equipped = entry.second && entry.second->IsWorn();
        it.used = UsedLately(it.form) || (entry.second && entry.second->IsFavorited());
        c.items.push_back(std::move(it));
    }
    c.onlyOurs = g_mode == 2;
    return c;
}

// ---- staging -----------------------------------------------------------------------------------------------------------

enum class Step { Idle, FadingOut, FadingIn, Sky };
std::atomic_bool g_telling{ false };  // for Hurry, read on the ticker's thread
struct Stage {
    Step step = Step::Idle;
    Clock::time_point at{};
    gb::DefeatPlan plan;
    RE::ActorHandle killer;
    // Robbed or left for dead: where he comes to.
    std::vector<RE::ActorHandle> foes, friends;  // who was against him where he fell; his followers there
    float hours = 0;                             // still to pass: seen in the sky, if he comes to out of doors
    bool outdoors = false;                       // where he was put
    bool moved = false;                          // he was put somewhere else: the fade waits until it has loaded
    Clock::time_point movedAt{}, arrivedAt{};
    std::optional<RE::NiPoint3> stand;           // the exact spot, once there (outside a door)
    std::vector<RE::FormID> tried;               // map markers he was already moved to
    std::string where;                           // told with the note
} g_stage;

// Location ref types in Skyrim.esm (tools/list_locations.py --types)
constexpr RE::FormID kCaptiveMarker = 0x130FA, kLocationCenter = 0x1BDF1, kInsideEntrance = 0x130FC, kOutsideEntrance = 0x130FB, kBossContainer = 0x130F8;

RE::TESObjectREFR* SpecialRef(RE::BGSLocation* loc, RE::FormID type) {
    if (!loc) return nullptr;
    for (const auto& sr : loc->specialRefs)
        if (sr.type && sr.type->GetFormID() == type)
            if (auto* r = RE::TESForm::LookupByID<RE::TESObjectREFR>(sr.refData.refID)) return r;
    return nullptr;
}

// A Location by editor ID, or by the form ID our data has for it: the game keeps no Location editor IDs of its own
// (powerofthree's Tweaks does).
RE::BGSLocation* FindPlace(const std::string& edid) {
    if (edid.empty()) return nullptr;
    if (auto* loc = RE::TESForm::LookupByEditorID<RE::BGSLocation>(edid)) return loc;
    const auto& data = S().data;
    std::string form;
    for (const auto& c : data.camps)
        if (c.location == edid) form = c.form;
    for (const auto& [hold, places] : data.defeat.safePlaces)
        for (const auto& p : places)
            if (p.location == edid) form = p.form;
    const auto colon = form.rfind(':');  // "Plugin.esm:LocalId"
    auto* dh = RE::TESDataHandler::GetSingleton();
    if (colon == std::string::npos || !dh) return nullptr;
    return dh->LookupForm<RE::BGSLocation>(static_cast<RE::FormID>(std::strtoul(form.c_str() + colon + 1, nullptr, 16)), form.substr(0, colon));
}

RE::TESObjectREFR* PlaceIn(const std::string& edid, std::initializer_list<RE::FormID> prefer) {
    auto* loc = edid.empty() ? nullptr : FindPlace(edid);
    if (!loc) {
        spdlog::warn("defeat: Location {} not found, by editor ID or by form - he stays where he is", edid);
        return nullptr;
    }
    for (RE::FormID t : prefer)
        if (auto* r = SpecialRef(loc, t)) return r;
    return loc->worldLocMarker.get().get();
}

void MoveItems(RE::TESObjectREFR* to, const std::vector<gb::HeldItem>& items) {
    auto* player = RE::PlayerCharacter::GetSingleton();
    for (const auto& h : items) {
        auto* obj = RE::TESForm::LookupByID<RE::TESBoundObject>(h.form);
        if (!obj) continue;
        player->RemoveItem(obj, h.count, to ? RE::ITEM_REMOVE_REASON::kStoreInContainer : RE::ITEM_REMOVE_REASON::kRemove, nullptr, to);
    }
}

void PassHours(float hours) {
    auto* cal = RE::Calendar::GetSingleton();
    if (!cal || hours <= 0 || !cal->gameHour || !cal->gameDaysPassed) return;
    cal->gameHour->value += hours;  // the calendar rolls the day over on its next update
    cal->gameDaysPassed->value += hours / 24.0f;
}

void JoinCaptors(const std::vector<std::string>& keys) {
    auto* player = RE::PlayerCharacter::GetSingleton();
    for (const auto& k : keys)
        if (auto* f = RE::TESForm::LookupByEditorID<RE::TESFaction>(k)) {
            player->AddToFaction(f, 0);
            g_captorFactions.push_back(f);
        }
    g_captive = true;
}

void LeaveCaptors() {
    auto* player = RE::PlayerCharacter::GetSingleton();
    for (auto* f : g_captorFactions) CallMethod(player, "Actor", "RemoveFromFaction", RE::MakeFunctionArguments(static_cast<RE::TESFaction*>(f)));
    g_captorFactions.clear();
    g_captive = false;
    g_gearChest = 0;
    g_gearTaken = false;
    g_escapeHit = false;
}

// ---- where he comes to: never among the ones who beat him -----------------------------------------------------------------
//
// Robbed or left for dead (DefeatPlan): thrown out of a dungeon or a camp of theirs (its OutsideEntranceMarker, else the
// way out through its load doors, else its map marker); anywhere else the ones who beat him are moved off to a wild place
// out of the loaded area and kept there some hours (World::foesSent). Whatever still stands near him that would go for
// him once the screen clears: he is moved on to the nearest place where folk live or pass, up to three times.

constexpr float kFoeReach = 6000.0f;      // against him and this near: one of them (~85 m)
constexpr float kFoesFar = 15000.0f, kFoesFarthest = 60000.0f;
constexpr float kCampFarthest = 120000.0f;  // their own camp may lie further off
constexpr float kDanger = 4000.0f;        // no enemy this near when he opens his eyes
constexpr float kCrawlMin = 6000.0f, kCrawlMax = 80000.0f;
constexpr std::size_t kFoesKept = 8;      // action slots spent on keeping them there (GB_ActionsQuest has 16)

bool AgainstHim(RE::Actor* a) {
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (!a || a == player || a->IsDead() || a->IsDisabled() || a->IsPlayerTeammate() || people::IsFollower(a)) return false;
    return a->IsHostileToActor(player) || a->GetActorRuntimeData().currentCombatTarget.get().get() == player;
}

void NoteWhoIsThere(RE::Actor* killer) {
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (killer && !killer->IsDead()) g_stage.foes.push_back(killer->GetHandle());
    if (auto* pl = RE::ProcessLists::GetSingleton())
        pl->ForEachHighActor([&](RE::Actor* a) {
            if (!a || a == killer || a->IsDead() || a->GetPosition().GetDistance(player->GetPosition()) > kFoeReach) return RE::BSContainer::ForEachResult::kContinue;
            if (a->IsPlayerTeammate()) {
                auto* av = a->AsActorValueOwner();
                if (av && av->GetActorValue(RE::ActorValue::kWaitingForPlayer) == 0) g_stage.friends.push_back(a->GetHandle());
            } else if (AgainstHim(a)) {
                g_stage.foes.push_back(a->GetHandle());
            }
            return RE::BSContainer::ForEachResult::kContinue;
        });
}

void MovePlayer(RE::TESObjectREFR* to) {
    RE::PlayerCharacter::GetSingleton()->MoveTo(to);
    g_stage.moved = true;
    g_stage.outdoors = to->GetWorldspace() != nullptr;
    g_stage.movedAt = Clock::now();
    g_stage.arrivedAt = {};
    g_stage.stand.reset();
}

const RE::MapMarkerData* MarkerData(RE::TESObjectREFR* r) {
    auto* x = r ? r->extraList.GetByType<RE::ExtraMapMarker>() : nullptr;
    return x ? x->mapData : nullptr;
}

std::string MarkerName(RE::TESObjectREFR* r) {
    auto* d = MarkerData(r);
    const char* n = d ? d->locationName.GetFullName() : nullptr;
    return n ? n : "";
}

// Where the game sets a traveller down at a map marker: its linked heading marker.
RE::TESObjectREFR* StandAt(RE::TESObjectREFR* marker) { return marker ? marker->GetLinkedRef(nullptr) : nullptr; }

// The open country he is in: his worldspace and position, or from indoors those of the nearest map marker up his Locations.
RE::TESWorldSpace* Country(RE::NiPoint3& at) {
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (auto* ws = player->GetWorldspace()) {
        at = player->GetPosition();
        return ws;
    }
    for (auto* l = player->GetCurrentLocation(); l; l = l->parentLoc)
        if (auto m = l->worldLocMarker.get(); m && m->GetWorldspace()) {
            at = m->GetPosition();
            return m->GetWorldspace();
        }
    return nullptr;
}

float Flat(const RE::NiPoint3& a, const RE::NiPoint3& b) { return std::hypot(a.x - b.x, a.y - b.y); }

// Places where folk live or pass, for him; wild ones, for them.
bool FolkMarker(RE::MARKER_TYPE t) {
    using T = RE::MARKER_TYPE;
    switch (t) {
    case T::kCity: case T::kTown: case T::kSettlement: case T::kFarm: case T::kWoodMill: case T::kWheatMill: case T::kStable: case T::kDocks:
    case T::kDoomstone: case T::kShrine: case T::kLandmark: case T::kPass: case T::kDLC02RavenRock: case T::kDLC02StandingStone: return true;
    default: return t >= T::kRiftenCapitol && t <= T::kDawnstarCapitol;  // the capitals and their keeps
    }
}

bool WildMarker(RE::MARKER_TYPE t, bool people) {
    using T = RE::MARKER_TYPE;
    switch (t) {
    case T::kCave: case T::kGrove: case T::kClearing: case T::kLandmark: case T::kPass: case T::kRock: return true;
    case T::kCamp: case T::kShack: case T::kNordicTower: case T::kImperialTower: case T::kMine: return people;
    default: return false;
    }
}

// The nearest place with folk, not too near and not tried yet.
bool CrawlAway() {
    RE::NiPoint3 here;
    auto* ws = Country(here);
    RE::TESObjectREFR *best = nullptr, *stand = nullptr;
    float bestDist = kCrawlMax;
    for (const auto& h : travel::MapMarkers(ws)) {
        auto r = h.get();
        auto* d = r && !r->IsDisabled() ? MarkerData(r.get()) : nullptr;
        auto* at = StandAt(r.get());
        if (!d || !at || !FolkMarker(d->type.get()) || std::ranges::find(g_stage.tried, r->GetFormID()) != g_stage.tried.end()) continue;
        const float dist = Flat(here, at->GetPosition());
        if (dist < kCrawlMin || dist >= bestDist) continue;
        best = r.get();
        stand = at;
        bestDist = dist;
    }
    if (!best) {
        spdlog::warn("defeat: nowhere to move him on to");
        return false;
    }
    g_stage.tried.push_back(best->GetFormID());
    MovePlayer(stand);
    const std::string name = MarkerName(best);
    g_stage.where = name.empty() ? " You came to some way off." : std::format(" You came to near {}.", name);
    spdlog::info("defeat: he is moved on to {} ({:08X}), {:.0f} units off", name, best->GetFormID(), bestDist);
    return true;
}

// Out of the dungeon through its load doors: the first one that leads outside, by the fewest doors.
bool OutThroughDoors() {
    auto* cell = RE::PlayerCharacter::GetSingleton()->GetParentCell();
    if (!cell || !cell->IsInteriorCell()) return false;
    std::deque<RE::TESObjectCELL*> todo{ cell };
    std::set<RE::FormID> seen{ cell->GetFormID() };
    while (!todo.empty() && seen.size() < 60) {
        auto* c = todo.front();
        todo.pop_front();
        std::vector<RE::NiPointer<RE::TESObjectREFR>> doors;  // looked at after: the cell's lock is held while listing
        c->ForEachReference([&](RE::TESObjectREFR* r) {
            if (r && !r->IsDisabled() && r->extraList.HasType(RE::ExtraDataType::kTeleport)) doors.emplace_back(r);
            return RE::BSContainer::ForEachResult::kContinue;
        });
        for (const auto& door : doors) {
            auto* tele = door->extraList.GetByType<RE::ExtraTeleport>();
            auto* data = tele ? tele->teleportData : nullptr;
            auto other = data ? data->linkedDoor.get() : RE::TESObjectREFRPtr{};
            if (!other) continue;
            if (other->GetWorldspace()) {
                MovePlayer(other.get());
                g_stage.stand = data->position;  // before the door, not in it
                spdlog::info("defeat: thrown out by the door {:08X}, {} cells looked through", other->GetFormID(), seen.size());
                return true;
            }
            auto* next = other->GetParentCell() ? other->GetParentCell() : other->GetSaveParentCell();
            if (next && seen.insert(next->GetFormID()).second) todo.push_back(next);
        }
    }
    return false;
}

// Someone who would go for him already stands there, as far as the game has the place loaded.
bool TakenBy(RE::TESObjectREFR* spot) {
    bool taken = false;
    auto* ws = spot->GetWorldspace();
    if (auto* pl = RE::ProcessLists::GetSingleton(); pl && ws)
        pl->ForEachHighActor([&](RE::Actor* a) {
            if (!AgainstHim(a) || a->GetWorldspace() != ws || a->GetPosition().GetDistance(spot->GetPosition()) > kDanger) return RE::BSContainer::ForEachResult::kContinue;
            taken = true;
            return RE::BSContainer::ForEachResult::kStop;
        });
    return taken;
}

bool ThrowOut() {
    auto* player = RE::PlayerCharacter::GetSingleton();
    auto* loc = player->GetCurrentLocation();
    for (auto* l = loc; l; l = l->parentLoc)
        if (auto* r = SpecialRef(l, kOutsideEntrance); r && (r->GetWorldspace() || (r->GetParentCell() && r->GetParentCell() != player->GetParentCell()))) {
            if (TakenBy(r)) {  // straight on, not there first and then on
                spdlog::info("defeat: thrown out, but enemies stand at the outside marker {:08X}", r->GetFormID());
                if (CrawlAway()) return true;
            }
            MovePlayer(r);
            spdlog::info("defeat: thrown out, to the outside marker {:08X}", r->GetFormID());
            return true;
        }
    if (OutThroughDoors()) return true;
    if (!player->GetWorldspace())
        for (auto* l = loc; l; l = l->parentLoc) {
            if (!l->HasKeywordString("LocTypeDungeon")) continue;  // a hold's own marker is a city's
            if (auto m = l->worldLocMarker.get())
                if (auto* at = StandAt(m.get())) {
                    MovePlayer(at);
                    spdlog::info("defeat: thrown out, to the place's map marker {:08X}", m->GetFormID());
                    return true;
                }
        }
    return CrawlAway();
}

// The ones who beat him, gone off with it: to a camp of their own if one lies near enough, else the nearest wild place
// out of the loaded area. Guards and people a running quest needs stay (Settled moves him on from those).
void SendOff() {
    auto& s = S();
    auto& plan = g_stage.plan;
    auto* killer = g_stage.killer.get().get();
    const bool people = killer && killer->HasKeywordString("ActorTypeNPC");
    RE::NiPoint3 here;
    auto* ws = Country(here);
    RE::TESObjectREFR* to = nullptr;
    std::string name;
    float best = kCampFarthest;
    auto consider = [&](RE::TESObjectREFR* marker, RE::TESObjectREFR* stand, const std::string& called) {
        if (!marker || !stand || stand->GetWorldspace() != ws) return;
        const float d = Flat(here, stand->GetPosition());
        if (d < kFoesFar || d >= best || travel::Loaded(stand->GetPosition())) return;
        to = stand;
        name = called;
        best = d;
    };
    if (ws && plan.band != gb::kNoOutfit && plan.band < s.data.outfits.size())
        for (const auto& c : s.sim->camps())
            if (c.holderKey == s.data.outfits[plan.band].outfit.key)
                if (auto* m = actions::CampSpot(c)) consider(m, StandAt(m) ? StandAt(m) : m, c.name);
    if (!to) {
        best = kFoesFarthest;
        for (const auto& h : travel::MapMarkers(ws)) {
            auto r = h.get();
            auto* d = r && !r->IsDisabled() ? MarkerData(r.get()) : nullptr;
            if (d && WildMarker(d->type.get(), people)) consider(r.get(), StandAt(r.get()), MarkerName(r.get()));
        }
    }
    if (!to) {
        spdlog::warn("defeat: nowhere to send the ones who beat him");
        return;
    }
    std::vector<std::uint32_t> kept;
    int sent = 0;
    for (const auto& h : g_stage.foes) {
        auto a = h.get();
        if (!a || a->IsDead() || a->IsGuard() || kidnap::Needed(a.get())) continue;
        a->StopCombat();
        a->MoveTo(to);
        ++sent;
        // Kept there, or his own AI walks him straight back; A-Life's squads have their own road.
        if (kept.size() < kFoesKept && !alife::Marches(a.get()) && actions::Patrol(a.get(), to)) kept.push_back(a->GetFormID());
    }
    s.sim->foesSent(kept, plan.hours);
    if (sent && people && !name.empty()) g_stage.where = std::format(" Their tracks lead off toward {}.", name);
    spdlog::info("defeat: {} of {} who beat him gone to {} ({:08X}), {:.0f} units off, {} kept there", sent, g_stage.foes.size(), name, to->GetFormID(), best,
                 kept.size());
}

void LeaveThem() {
    const auto& plan = g_stage.plan;
    for (const auto& h : g_stage.foes)
        if (auto a = h.get(); a && !a->IsDead()) a->StopCombat();
    if (plan.thrownOut) ThrowOut();
    else if (plan.dragsClear) CrawlAway();
    else if (plan.foesLeave) SendOff();
}

// Before the screen clears: he is where he was put, his followers beside him, and nobody near would go for him.
bool Settled() {
    const auto& plan = g_stage.plan;
    const bool freeToGo = plan.outcome == gb::DefeatOutcome::Robbed || plan.outcome == gb::DefeatOutcome::Wake;
    auto* player = RE::PlayerCharacter::GetSingleton();
    const auto now = Clock::now();
    if (g_stage.moved) {
        auto* cell = player->GetParentCell();
        auto* ui = RE::UI::GetSingleton();
        const bool there = player->Is3DLoaded() && cell && cell->IsAttached() && !(ui && ui->IsMenuOpen(RE::LoadingMenu::MENU_NAME));
        if (!there && now - g_stage.movedAt < 30s) return false;
        if (g_stage.arrivedAt == Clock::time_point{}) {
            g_stage.arrivedAt = now;
            if (g_stage.stand && there) player->SetPosition(*g_stage.stand, true);
            for (const auto& h : plan.outcome == gb::DefeatOutcome::Captured ? std::vector<RE::ActorHandle>{} : g_stage.friends)  // a captive's wait where he fell
                if (auto a = h.get(); a && !a->IsDead() && (a->GetParentCell() != cell || a->GetPosition().GetDistance(player->GetPosition()) > 1500.0f)) a->MoveTo(player);
        }
        if (now - g_stage.arrivedAt < 1000ms) return false;  // the ones who live here load in
    }
    if (!freeToGo) return true;
    RE::Actor* standing = nullptr;
    if (auto* pl = RE::ProcessLists::GetSingleton())
        pl->ForEachHighActor([&](RE::Actor* a) {
            if (!AgainstHim(a) || !a->Is3DLoaded() || a->GetPosition().GetDistance(player->GetPosition()) > kDanger) return RE::BSContainer::ForEachResult::kContinue;
            standing = a;
            return RE::BSContainer::ForEachResult::kStop;
        });
    if (!standing) return true;
    const char* n = standing->GetName();
    spdlog::info("defeat: {} ({:08X}) still stands near him", n ? n : "someone", standing->GetFormID());
    if (g_stage.tried.size() >= 3 || !CrawlAway()) return true;
    return false;
}

// Their hours are up: back to their own lives.
void WatchFoesSent() {
    auto& s = S();
    auto f = s.sim->foesSent();
    auto* cal = RE::Calendar::GetSingleton();
    if (!f || !cal || gb::fromSkyrimHours(cal->GetHoursPassed()) < f->until) return;
    for (const auto ref : f->refs) actions::Free(RE::TESForm::LookupByID<RE::Actor>(ref));
    s.sim->foesSentDone();
    spdlog::info("defeat: the {} who went off after beating him are their own men again", f->refs.size());
}

void Apply() {
    auto* player = RE::PlayerCharacter::GetSingleton();
    auto& plan = g_stage.plan;
    auto* killer = g_stage.killer.get().get();
    // Up again: no bleedout, health to the plan's level.
    player->GetActorRuntimeData().boolFlags.reset(RE::Actor::BOOL_FLAGS::kNoBleedoutRecovery);
    if (auto* av = player->AsActorValueOwner()) {
        const float max = av->GetPermanentActorValue(RE::ActorValue::kHealth), cur = av->GetActorValue(RE::ActorValue::kHealth);
        av->RestoreActorValue(RE::ActorValue::kHealth, std::max(1.0f, max * plan.health - cur));
    }
    switch (plan.outcome) {
    case gb::DefeatOutcome::Robbed: MoveItems(killer, plan.taken); break;
    case gb::DefeatOutcome::Wake:
        MoveItems(nullptr, plan.taken);  // the scavenger's
        if (!plan.disease.empty())
            if (auto* s = RE::TESForm::LookupByEditorID<RE::SpellItem>(plan.disease)) player->AddSpell(s);
        break;
    case gb::DefeatOutcome::Safety:
        if (auto* r = PlaceIn(plan.safeLocation, { kLocationCenter })) MovePlayer(r);
        else CrawlAway();  // no such place to be found: at least not at their feet
        break;
    case gb::DefeatOutcome::Captured: {
        // His followers wait where he fell; one who saw it may come for him (the sim rolls it).
        std::vector<std::uint32_t> waiting;
        if (auto* pl = RE::ProcessLists::GetSingleton())
            pl->ForEachHighActor([&](RE::Actor* a) {
                if (a && !a->IsDead() && a->IsPlayerTeammate()) {
                    LetWait(a, true);
                    waiting.push_back(a->GetFormID());
                }
                return RE::BSContainer::ForEachResult::kContinue;
            });
        g_held = {};
        g_held.chestSetup = false;       // locked to the jailer's key once its cell is there
        g_held.lockpickPlanted = false;  // and someone careless leaves a lockpick about
        auto* loc = FindPlace(plan.campLocation);
        auto* chest = SpecialRef(loc, kBossContainer);
        // Stripped: everything but quest items goes into the camp's chest.
        if (chest) {
            for (auto& [obj, entry] : player->GetInventory()) {
                if (!obj || entry.first <= 0 || (entry.second && entry.second->IsQuestObject())) continue;
                player->RemoveItem(obj, entry.first, RE::ITEM_REMOVE_REASON::kStoreInContainer, nullptr, chest);
            }
            g_gearChest = chest->GetFormID();
        } else {
            spdlog::warn("defeat: {} has no boss container - the captive keeps his gear", plan.campLocation);
        }
        auto* where = PlaceIn(plan.campLocation, { kCaptiveMarker, kLocationCenter });
        if (where) MovePlayer(where);
        JoinCaptors(plan.captorFactions);
        if (where) g_held.spot = where->GetFormID();
        S().sim->captivityStaged(0, waiting);
        // Others the captors keep here (a Falmer hive): the ones met in the game stand chained beside him.
        for (const auto& f : plan.fellows) {
            auto* base = f.gameBase && where ? RE::TESForm::LookupByID<RE::TESBoundObject>(f.gameBase) : nullptr;
            if (!base) continue;  // never met in the game: only heard of
            const auto body = bodies::Take(f.who, 0, f.name, base, where);  // his own body if he has one
            if (auto* a = body.actor) {
                othernames::Give(a, f.name);
                for (auto* fac : g_captorFactions) a->AddToFaction(fac, 0);  // left alone by the captors, like him
                spdlog::info("defeat: fellow captive {} placed as {:08X}", f.name, a->GetFormID());
            }
        }
        break;
    }
    default: break;  // Jailed: after the fade-in, the game's own jail
    }
    if (plan.outcome == gb::DefeatOutcome::Robbed || plan.outcome == gb::DefeatOutcome::Wake) LeaveThem();
    // Indoors (and for the jail) the hours pass now, under the black: whoever is there has long gone about his day when it
    // clears. Out of doors they are kept for the sky.
    if (!g_stage.moved) g_stage.outdoors = player->GetWorldspace() != nullptr;
    if (g_skyTimelapse && g_stage.outdoors && plan.outcome != gb::DefeatOutcome::Jailed) g_stage.hours = plan.hours;
    else PassHours(plan.hours);
}

// Whoever is fighting him lets go.
void CalmFoes() {
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (auto* pl = RE::ProcessLists::GetSingleton())
        pl->ForEachHighActor([&](RE::Actor* a) {
            if (a && a->IsInCombat() && a->GetActorRuntimeData().currentCombatTarget.get().get() == player) a->StopCombat();
            return RE::BSContainer::ForEachResult::kContinue;
        });
    if (player) player->StopCombat();
}

void Finish(bool clear = false) {  // clear: the screen already is
    auto& plan = g_stage.plan;
    plan.text += g_stage.where;
    if (!clear) Fade(false, 2.0f);
    ui::HoldBlack(false, 1.2f);
    Controls(true);
    if (auto* cm = RE::ControlMap::GetSingleton()) {  // the menus at once: the call above goes through Papyrus, and a box may be up before it runs
        std::uint32_t now = 0, stored = 0;
        cm->GetControlsState(now, stored);
        cm->SetControlsState(now | static_cast<std::uint32_t>(RE::UserEvents::USER_EVENT_FLAG::kMenu), stored);
    }
    if (plan.outcome == gb::DefeatOutcome::Jailed) {
        auto* faction = plan.crimeFaction.empty() ? nullptr : RE::TESForm::LookupByEditorID<RE::TESFaction>(plan.crimeFaction);
        if (!faction)
            if (auto* k = g_stage.killer.get().get()) faction = k->GetCrimeFaction();
        if (faction) {
            CallMethod(faction, "Faction", "ModCrimeGold", RE::MakeFunctionArguments(int(plan.bounty), false));
            CallMethod(faction, "Faction", "SendPlayerToJail", RE::MakeFunctionArguments(true, true));
        } else {
            spdlog::warn("defeat: no crime faction for the jail - he wakes free");
        }
        RE::SendHUDMessage::ShowHUDMessage(plan.text.c_str());
    } else {
        ui::Tell(plan.text, "Beaten");
    }
    CalmFoes();  // those who came running meanwhile
    g_shieldTicks = kShieldAfter;
    g_fall.did(gb::FallWatch::Did::Staged);
    g_stage = {};
}

// Fists: the game's own brawl or ours (street.cpp). To lose one is no defeat, and it ends itself.
bool Brawl() { return street::Brawling() || quests::Running(RE::TESForm::LookupByEditorID<RE::TESQuest>("DGIntimidateQuest")); }

void OnBleedout() {
    auto& s = S();
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (!player || g_mode == 0 || g_others.trickDeath) return;
    if (AcheronHas(player)) {
        spdlog::info("defeat: Acheron has him down - left to it");
        return;
    }
    if (g_stage.step != Step::Idle || !s.worldReady || !s.sim) {
        spdlog::info("defeat: he fell, not taken ({})", g_stage.step != Step::Idle ? "a defeat is still being told" : "no world yet");
        return;
    }
    if (Brawl()) {
        spdlog::info("defeat: he fell in a brawl - no defeat");
        return;
    }
    OnFall();
}

void OnFall() {
    auto* player = RE::PlayerCharacter::GetSingleton();
    RE::Actor* killer = nullptr;
    if (NowMs() - g_lastHitAt.load() < 6000)
        if (auto* a = RE::TESForm::LookupByID<RE::Actor>(g_lastHitBy.load()); a && a != player) killer = a;
    Begin(killer, Describe(killer));
}

// The defeat from a context: asking the simulation, then the real death or the staging (fade out, Apply, fade in).
void Begin(RE::Actor* killer, const gb::DefeatContext& ctx) {
    auto& s = S();
    auto* player = RE::PlayerCharacter::GetSingleton();
    gb::DefeatPlan plan = s.sim->playerDefeated(ctx);
    spdlog::info("defeat: {} ({}) by {} in {} [{}]", gb::toString(plan.outcome), plan.why, killer ? ctx.killerName : std::string(gb::toString(ctx.kind)), ctx.hold,
                 ctx.location);
    switch (plan.outcome) {
    case gb::DefeatOutcome::PassOn:
        if (g_others.trickDeath) return;  // not Grudgeborn's (DefeatMode 2): Trick Death's continue as it comes
        if (g_others.respawn) {
            g_fall.did(gb::FallWatch::Did::LeftToOther);
        } else if (!g_ours || g_others.any()) {  // one we don't know by name may be waiting for just this fall
            g_fall.did(gb::FallWatch::Did::LeftToMaybe);
            spdlog::info("defeat: not Grudgeborn's - left to another death mod for a moment");
        } else {
            RealDeath(killer, "not Grudgeborn's and no other death mod");
        }
        return;  // Respawn - Soulslike Edition takes it after its delay
    case gb::DefeatOutcome::RealDeath:
        if (g_others.trickDeath) td::Off(killer, plan.why);  // or Trick Death catches this death too: its Game Over again
        else RealDeath(killer, plan.why);
        return;
    default: break;
    }
    if (g_captive && plan.outcome != gb::DefeatOutcome::Captured) LeaveCaptors();
    g_stage.plan = std::move(plan);
    g_stage.killer = killer ? killer->GetHandle() : RE::ActorHandle{};
    g_stage.step = Step::FadingOut;
    g_telling = true;
    g_stage.at = Clock::now() + 900ms;
    g_mortal = false;  // told as a defeat after all
    NoteWhoIsThere(killer);  // before the fight is stopped: who was in it
    if (killer)  // the title he wore, thrown in his face as he goes down (data/taunts.json "won")
        voice::Line(killer, ctx.killerName, s.sim->taunt(killer->GetFormID(), gb::TauntMoment::Won), false, true);
    Controls(false);
    Shield(true);
    CalmFoes();
    Fade(true, 0.8f);
    ui::HoldBlack(true, 0.35f);  // the game's own fade can be taken off under us (Trick Death lets him up, a far move): he was seen being moved (2026-12-26)
}

bool OnHisKnees(RE::Actor* a) {
    const auto state = a->AsActorState()->GetLifeState();
    return state == RE::ACTOR_LIFE_STATE::kEssentialDown || state == RE::ACTOR_LIFE_STATE::kBleedout;
}

void StandUp(RE::Actor* player) {
    player->GetActorRuntimeData().boolFlags.reset(RE::Actor::BOOL_FLAGS::kNoBleedoutRecovery);
    auto* av = player->AsActorValueOwner();
    const float low = av->GetPermanentActorValue(RE::ActorValue::kHealth) * 0.3f, cur = av->GetActorValue(RE::ActorValue::kHealth);
    if (cur < low) av->RestoreActorValue(RE::ActorValue::kHealth, low - cur);
    player->SetLifeState(RE::ACTOR_LIFE_STATE::kAlive);
    player->NotifyAnimationGraph("BleedoutStop");
}

// Twice a second: a fall nobody took is taken now, and one that was taken really ends (gb/fall_watch.h).
void WatchFall() {
    auto* player = RE::PlayerCharacter::GetSingleton();
    auto* ui = RE::UI::GetSingleton();
    if (!player || !ui || ui->GameIsPaused() || !player->Is3DLoaded()) return;
    if (g_shieldTicks > 0 && --g_shieldTicks == 0) Shield(false);  // first: a defeat told on Trick Death's Continue has it too
    if (player->IsDead()) {  // it took; whoever raises him again, his next fall is caught like any other
        g_fall = {};
        g_mortal = false;
        return;
    }
    if (g_mode == 0 || g_others.trickDeath || g_stage.step != Step::Idle) return;
    if (AcheronHas(player)) {  // on his knees, and Acheron's for as long as it likes
        g_fall = {};
        return;
    }
    const bool down = OnHisKnees(player);
    // The world is ready (a save just adapted), or another mod raised him. Never while a real death is still owed: made
    // essential again before it took, he could not die at all.
    if (!down && !g_essential && !g_mortal && g_fall.last != gb::FallWatch::Did::Killed && CanCatch()) SetEssential(true);
    if (!down && g_fall.last == gb::FallWatch::Did::Nothing && g_fall.ticks > 0)
        spdlog::warn("defeat: he was down {} ticks and got up before anybody took it{}", g_fall.ticks, Brawl() ? " (a brawl)" : "");
    switch (g_fall.tick(down, Brawl())) {
    case gb::FallWatch::Do::Nothing: break;
    case gb::FallWatch::Do::TakeIt:
        if (CanCatch()) {
            spdlog::warn("defeat: he is down and nobody took it - taking it now");
            OnFall();
        } else if (g_essential) {
            RealDeath(nullptr, "down, and no world yet to take it");
        }
        break;
    case gb::FallWatch::Do::Kill: RealDeath(nullptr, "still down long after it was dealt with"); break;
    case gb::FallWatch::Do::KillOutright:
        spdlog::warn("defeat: the real death didn't take - again");
        SetEssential(false, true);
        player->KillImmediate();
        break;
    case gb::FallWatch::Do::LeaveMortal:
        spdlog::warn("defeat: he outlived the real death twice - left mortal, the next one is the game's own");
        SetEssential(false, true);
        g_mortal = true;
        break;
    case gb::FallWatch::Do::StandUp:
        spdlog::warn("defeat: still on his knees - back on his feet");
        StandUp(player);
        break;
    }
}

// ---- Trick Death: down where he fell, Continue picked, up again -> Grudgeborn's defeat ---------------------------------------

namespace td {
std::atomic<bool> g_picked{ false }, g_up{ false }, g_spared{ false };
std::atomic<std::int64_t> g_upAt{ 0 };
// read on the main thread only (SKSE tasks and Tick)
bool g_have = false;
gb::DefeatContext g_ctx;
RE::ActorHandle g_killer;

// Where he fell, before Trick Death moves him anywhere: the same description a bleedout gets.
void Fell() {
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (!player || g_mode == 0) return;
    RE::Actor* killer = nullptr;
    if (NowMs() - g_lastHitAt.load() < 6000)
        if (auto* a = RE::TESForm::LookupByID<RE::Actor>(g_lastHitBy.load()); a && a != player) killer = a;
    g_ctx = Describe(killer);
    g_killer = killer ? killer->GetHandle() : RE::ActorHandle{};
    g_have = true;
    spdlog::info("defeat: Trick Death has him down (by {} in {}) - Grudgeborn's defeat if Continue is picked",
                 killer ? g_ctx.killerName : std::string(gb::toString(g_ctx.kind)), g_ctx.location);
}

struct AnimSink : RE::BSTEventSink<RE::BSAnimationGraphEvent> {
    RE::BSEventNotifyControl ProcessEvent(const RE::BSAnimationGraphEvent* e, RE::BSTEventSource<RE::BSAnimationGraphEvent>*) override {
        if (!e || !e->tag.c_str()) return RE::BSEventNotifyControl::kContinue;
        const std::string_view tag(e->tag.c_str());
        if (tag == "TrickDeathStarted") {
            g_picked = false;
            g_up = false;
            g_spared = false;
            if (auto* tasks = SKSE::GetTaskInterface()) tasks->AddTask([] { Fell(); });
        } else if (tag == "TrickDeathRespawn" && !g_up.exchange(true)) {
            g_upAt = NowMs();
        }
        return RE::BSEventNotifyControl::kContinue;
    }
} g_anim;

struct ModSink : RE::BSTEventSink<SKSE::ModCallbackEvent> {
    RE::BSEventNotifyControl ProcessEvent(const SKSE::ModCallbackEvent* e, RE::BSTEventSource<SKSE::ModCallbackEvent>*) override {
        if (!e || !e->eventName.c_str()) return RE::BSEventNotifyControl::kContinue;
        const std::string_view name(e->eventName.c_str());
        if (name == "TrickDeath_RespawnSelected") {
            const int bit = static_cast<int>(e->numArg + 0.5f);
            g_picked = (bit & g_tdOptions) != 0;
            spdlog::info("defeat: Trick Death's option {} picked{}", bit, g_picked ? " - Grudgeborn's defeat once he is up" : "");
        } else if (name == "TrickDeath_RespawnCompleted" && !g_up.exchange(true)) {
            g_upAt = NowMs();
        } else if (name == "Grudgeborn_SpareDefeat") {
            g_spared = true;
            spdlog::info("defeat: another mod revives him itself ({}) - no defeat this time", e->strArg.c_str() ? e->strArg.c_str() : "");
        }
        return RE::BSEventNotifyControl::kContinue;
    }
} g_mods;

void Reset() {
    g_kill = {};
    g_picked = g_up = g_spared = false;
    g_have = false;
    g_killer = {};
}

void OnGameLoaded() {
    Reset();
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (!player) return;
    player->RemoveAnimationGraphEventSink(&g_anim);
    const bool watched = player->AddAnimationGraphEventSink(&g_anim);
    Policy(g_mode != 0 ? g_tdBlock : 0);  // also takes back a real death's "off" from before the load
    spdlog::info("defeat: Trick Death - its animation events {}, its Game Over without options {}", watched ? "watched" : "NOT watched",
                 g_mode != 0 ? g_tdBlock : 0);
}

// The real death he is owed. The script call alone can leave him standing (2026-12-26: told he was dead, he fought on
// for 7 s until the same bandit killed him again), so from the second look on he is killed outright.
void Owed() {
    constexpr int kTries = 8;
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (!player || player->IsDead()) {
        if (g_kill.tries > 1) spdlog::info("defeat: the real death took at try {}", g_kill.tries);
        g_kill = {};
        return;
    }
    if (g_kill.tries >= kTries) {
        spdlog::warn("defeat: he outlived the real death {} times - left mortal, the next one is the game's own", kTries);
        g_kill = {};
        return;
    }
    g_kill.at = Clock::now() + 500ms;
    auto* base = player->GetActorBase();
    const auto flag = [&](RE::ACTOR_BASE_DATA::Flag f) { return base && base->actorData.actorBaseFlags.any(f); };
    if (++g_kill.tries == 1) {
        spdlog::info("defeat: before the real death - ghost {}, invulnerable {}, essential {}", player->IsGhost(),
                     flag(RE::ACTOR_BASE_DATA::Flag::kInvulnerable), player->IsEssential());
        RealDeath(g_kill.killer.get().get(), g_kill.why);
        return;
    }
    spdlog::warn("defeat: the real death didn't take (try {}; ghost {}, invulnerable {}, essential {}) - killed outright", g_kill.tries,
                 player->IsGhost(), flag(RE::ACTOR_BASE_DATA::Flag::kInvulnerable), player->IsEssential());
    SetEssential(false, true);
    player->KillImmediate();
}

// After Trick Death's own respawn. The 1.2 s other mods take to settle him (the OoT bridge's continue hearts) pass under
// the fade: Apply sets his health after it, and a real death waits its own while (Off).
constexpr std::int64_t kUpWait = 300;
void Tick() {
    if (g_kill.pending && Clock::now() >= g_kill.at) Owed();
    if (!g_up) return;
    if (!g_picked) {  // up without a continue: Load Last Save on its way, or an ally saved him (Borrowed Time)
        if (NowMs() - g_upAt.load() < 1000) return;  // unless word of the pick is only late
        g_up = false;
        return;
    }
    if (NowMs() - g_upAt.load() < kUpWait || g_stage.step != Step::Idle) return;
    g_up = g_picked = false;
    auto& s = S();
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (g_spared.exchange(false)) spdlog::info("defeat: Trick Death's continue - spared");
    else if (!g_have) spdlog::warn("defeat: Trick Death's continue, but where he fell was never read - no defeat");
    else if (g_mode != 0 && s.worldReady && s.sim && player && !player->IsDead()) Begin(g_killer.get().get(), g_ctx);
    g_have = false;
}
}  // namespace td

// ---- the player's renown: the quest poll and Game.QueryStat --------------------------------------------------------------

std::mutex g_statsMx;
std::map<std::string, int> g_stats;  // filled by Game.QueryStat's answers, which come back later on the VM's thread

class StatAnswer final : public RE::BSScript::IStackCallbackFunctor {
public:
    explicit StatAnswer(std::string name) : name_(std::move(name)) {}
    void operator()(RE::BSScript::Variable result) override {
        if (!result.IsInt()) return;
        std::lock_guard lock(g_statsMx);
        g_stats[name_] = result.GetSInt();
    }
    void SetObject(const RE::BSTSmartPointer<RE::BSScript::Object>&) override {}

private:
    std::string name_;
};

void AskStats() {
    auto* vm = VM();
    if (!vm) return;
    std::vector<std::string> names;
    for (const auto& [name, weight] : S().data.renown.statWeights) names.push_back(name);
    for (const auto& st : S().data.align.stats)  // reputation: catch-up and live counts
        if (st.stat != reputation::kAdopted && std::ranges::find(names, st.stat) == names.end()) names.push_back(st.stat);
    for (const auto& name : names) {
        std::unique_ptr<RE::BSScript::IFunctionArguments> args{ RE::MakeFunctionArguments(RE::BSFixedString(name)) };
        RE::BSTSmartPointer<RE::BSScript::IStackCallbackFunctor> cb{ new StatAnswer(name) };
        vm->DispatchStaticCall("Game", "QueryStat", args.get(), cb);
    }
}

// Done: completed (not failed), or its current stage reached `stage` when one is given.
bool QuestDone(const std::string& edid, int stage) {
    auto* q = edid.empty() ? nullptr : RE::TESForm::LookupByEditorID<RE::TESQuest>(edid);
    if (!q) return false;
    if (q->IsCompleted() && !q->data.flags.any(RE::QuestFlag::kFailed)) return true;
    return stage > 0 && q->GetCurrentStageID() >= stage;
}

std::optional<gb::PlayerRenown> g_renownSent;
int g_renownPoll = 0;

void PollRenown() {
    auto& s = S();
    const gb::RenownData& rd = s.data.renown;
    auto* dh = RE::TESDataHandler::GetSingleton();
    gb::PlayerRenown r;
    r.dragonborn = QuestDone(rd.gateDragonbornQuest, rd.gateDragonbornStage);
    r.greybeards = QuestDone(rd.gateGreybeardsQuest, rd.gateGreybeardsStage);
    for (const auto& q : rd.quests) {
        if (!dh || !(dh->LookupLoadedModByName(q.plugin) || dh->LookupLoadedLightModByName(q.plugin))) continue;
        bool done = false;
        if (q.deadRef) {
            auto* a = dh->LookupForm<RE::Actor>(q.deadRef, q.plugin);
            done = a && a->IsDead();
        } else {
            done = q.exact ? alignment::StageDone(RE::TESForm::LookupByEditorID<RE::TESQuest>(q.quest), q.stage) : QuestDone(q.quest, q.stage);
        }
        if (done) r.questsDone.push_back(q.key);
    }
    // Places sealed by a quest (data/defeat.json "campGates"): open once it is done; a missing master keeps it closed.
    for (const auto& [camp, gate] : s.data.defeat.campGates)
        if (dh && (dh->LookupLoadedModByName(gate.plugin) || dh->LookupLoadedLightModByName(gate.plugin)) && QuestDone(gate.quest, gate.stage))
            r.openGates.push_back(camp);
    for (const auto& c : s.data.camps)  // camps.json "gate": the one table for camps
        if (!c.gateForm.empty() && camps::QuestDone(c.gateForm, c.gateStage)) r.openGates.push_back(c.name);
    {
        std::lock_guard lock(g_statsMx);
        r.stats = g_stats;
    }
    r.stats.erase(reputation::kAdopted);  // the game has no such count: ours
    if (const int n = reputation::Adopted(); n >= 0) r.stats[reputation::kAdopted] = n;
    for (const auto& q : s.data.align.quests)  // reputation: quest outcomes (exact stages via GetStageDone)
        if (alignment::QuestOutcome(q)) r.alignQuests.push_back(q.key);
        else if (alignment::Misread(q)) r.alignMisread.push_back(q.key);
    if (auto* player = RE::PlayerCharacter::GetSingleton()) {  // the outfits he has joined in the game (world_discovery.cpp)
        r.factions = factions::KeysOf(player);
        std::ranges::sort(r.factions);
    }
    const bool same = g_renownSent && g_renownSent->dragonborn == r.dragonborn && g_renownSent->greybeards == r.greybeards &&
                      g_renownSent->questsDone == r.questsDone && g_renownSent->openGates == r.openGates &&
                      g_renownSent->stats == r.stats && g_renownSent->alignQuests == r.alignQuests && g_renownSent->alignMisread == r.alignMisread && g_renownSent->factions == r.factions;
    if (!same) {
        s.sim->playerRenown(r);
        spdlog::info("renown: Dragonborn {}, trained {}, {} deeds, {} stats", r.dragonborn, r.greybeards, r.questsDone.size(), r.stats.size());
        g_renownSent = std::move(r);
    }
    AskStats();  // answers arrive for the next poll
}

// ---- Falmer hives: people dragged below, found and freed ---------------------------------------------------------------------

std::string g_heardIn;  // the hive where he last heard them

void WatchHives() {
    auto& s = S();
    auto* player = RE::PlayerCharacter::GetSingleton();
    auto* loc = player ? player->GetCurrentLocation() : nullptr;
    const char* e = loc ? loc->GetFormEditorID() : nullptr;
    if (!e || !*e || g_captive) return;
    const std::string edid = e;
    const auto captives = s.sim->captivesAt(edid);
    if (captives.empty()) return;
    if (loc->IsCleared()) {
        s.sim->freeCaptivesAt(edid);  // the chronicle tells the player who walks free
        g_heardIn.clear();
    } else if (g_heardIn != edid) {
        g_heardIn = edid;
        RE::SendHUDMessage::ShowHUDMessage(captives.size() == 1 ? "Someone is calling for help, deeper in." : "Voices call for help, deeper in.");
    }
}

// ---- a captive in progress -------------------------------------------------------------------------------------------------
//
// Held (gb/defeat.h Captivity; docs/DESIGN.md "Captivity: rescue and escape"). He is bound (the fighting controls off, the
// bound-hands offset), the gear chest is locked to GB_CaptorKey, the key is on a jailer who walks about the captive's spot
// (actions::Patrol), and a lockpick lies in some container of the camp. The sim decides; this watches and stages:
//   * the key lifted from the jailer's pocket (the container event);
//   * a captor turning on him (a pocket picked badly): bound, dragged back and beaten (Caught); hands free, the break-out;
//   * past kLeash from his spot while a captor sees him: the same;
//   * out of the camp's Location for 10 s, unseen: Slipped;
//   * Activate on a captor (not sneaking): the ransom, a bribe, talk, a threat; on nothing while bound: the ropes, a pick;
//   * a follower coming for him (Captivity::rescueArrived): put at the camp's way in, walks to him, cuts him loose.
// When it ends (CaptivityAftermath) the bonds come off, the chest opens, the waiting followers are let go, and if they let
// him go he wears their colours until he is out of their camp.

RE::TESKey* CaptorKey() {
    auto* dh = RE::TESDataHandler::GetSingleton();
    return dh ? dh->LookupForm<RE::TESKey>(forms::GB_CaptorKey, forms::kPlugin) : nullptr;
}

int CountOf(RE::TESObjectREFR* ref, RE::TESBoundObject* obj) {
    if (!ref || !obj) return 0;
    const auto counts = ref->GetInventoryCounts();
    const auto it = counts.find(obj);
    return it == counts.end() ? 0 : it->second;
}

RE::TESObjectREFR* GearChest() { return g_gearChest ? RE::TESForm::LookupByID<RE::TESObjectREFR>(g_gearChest) : nullptr; }

bool IsCaptor(RE::Actor* a) {
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (!a || a == player || a->IsDead() || a->IsPlayerTeammate()) return false;
    for (auto* f : g_captorFactions)
        if (a->IsInFaction(f)) return true;
    return false;
}

template <class F>
void ForCaptors(F&& fn) {
    if (auto* pl = RE::ProcessLists::GetSingleton())
        pl->ForEachHighActor([&](RE::Actor* a) {
            if (IsCaptor(a)) fn(a);
            return RE::BSContainer::ForEachResult::kContinue;
        });
}

// Hands tied: no fighting, no spells; the bound-hands offset the Helgen cart uses.
void Bind(bool on) {
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (on) {
        CallStatic("Game", "DisablePlayerControls", RE::MakeFunctionArguments(false, true, false, false, false, false, false, false, 0));
        player->NotifyAnimationGraph("OffsetBoundStandingStart");
    } else {
        CallStatic("Game", "EnablePlayerControls", RE::MakeFunctionArguments(false, true, false, false, false, false, false, false, 0));
        player->NotifyAnimationGraph("OffsetStop");
    }
    g_held.bound = on;
    g_held.boundCheck = Clock::now() + 2s;
    spdlog::info("defeat: bonds {}", on ? "on" : "off");
}

void Beat(float share) {
    auto* player = RE::PlayerCharacter::GetSingleton();
    auto* av = player ? player->AsActorValueOwner() : nullptr;
    if (!av || share <= 0) return;
    const float cur = av->GetActorValue(RE::ActorValue::kHealth), max = av->GetPermanentActorValue(RE::ActorValue::kHealth);
    av->DamageActorValue(RE::ActorValue::kHealth, std::min(max * share, std::max(0.0f, cur - 1.0f)));  // hurt, never killed
}

void TakeGold(int amount) {
    auto* gold = RE::TESForm::LookupByID<RE::TESBoundObject>(kGold);
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (!gold || amount <= 0) return;
    if (auto* chest = GearChest()) {  // from his things in the chest first
        const int fromChest = std::min(amount, CountOf(chest, gold));
        if (fromChest > 0) chest->RemoveItem(gold, fromChest, RE::ITEM_REMOVE_REASON::kRemove, nullptr, nullptr);
        amount -= fromChest;
    }
    if (amount > 0) player->RemoveItem(gold, std::min(amount, CountOf(player, gold)), RE::ITEM_REMOVE_REASON::kRemove, nullptr, nullptr);
}

void OpenChest() {
    if (auto* chest = GearChest())
        if (auto* lock = chest->GetLock(); lock && lock->IsLocked()) lock->SetLocked(false);
}

// Right after the capture, once the chest's cell is there: locked to the captor's key.
void SetUpChest() {
    if (g_held.chestSetup) return;
    auto* chest = GearChest();
    if (!chest) {
        g_held.chestSetup = true;
        return;
    }
    if (auto* lock = chest->GetLock()) {
        lock->baseLevel = static_cast<std::int8_t>(std::clamp(S().data.defeat.captive.lockLevel, 0, 100));
        lock->key = CaptorKey();
        lock->flags.reset(RE::REFR_LOCK::Flag::kLeveled);
        lock->SetLocked(true);
        g_held.chestSetup = true;
        spdlog::info("defeat: gear chest {:08X} locked (level {}) to the captor's key", chest->GetFormID(), lock->baseLevel);
    } else if (g_held.chestTries++ < 10) {
        CallMethod(chest, "ObjectReference", "Lock", RE::MakeFunctionArguments(true, false));  // makes the lock; set up next tick
    } else {
        g_held.chestSetup = true;
        spdlog::warn("defeat: gear chest {:08X} takes no lock", chest->GetFormID());
    }
}

// Someone was careless: one lockpick in a container of the camp, not the gear chest, not right by him.
void PlantLockpick(RE::TESObjectREFR* spot) {
    if (g_held.lockpickPlanted || !spot) return;
    auto* cell = spot->GetParentCell();
    if (!cell || !cell->IsAttached()) return;
    std::vector<RE::TESObjectREFR*> pool;
    cell->ForEachReference([&](RE::TESObjectREFR* r) {
        auto* base = r ? r->GetBaseObject() : nullptr;
        if (base && base->Is(RE::FormType::Container) && r->GetFormID() != g_gearChest && !r->IsDisabled() && !r->IsLocked()) {
            const float d = r->GetPosition().GetDistance(spot->GetPosition());
            if (d > 300.0f && d < 3000.0f) pool.push_back(r);
        }
        return RE::BSContainer::ForEachResult::kContinue;
    });
    g_held.lockpickPlanted = true;
    auto* pick = RE::TESForm::LookupByID<RE::TESBoundObject>(kLockpick);
    if (pool.empty() || !pick) {
        spdlog::info("defeat: no container near the captive for a lockpick");
        return;
    }
    auto* into = pool[static_cast<std::size_t>(Clock::now().time_since_epoch().count()) % pool.size()];
    into->AddObjectToContainer(pick, nullptr, 1, nullptr);
    spdlog::info("defeat: a lockpick left in {:08X} ({})", into->GetFormID(), into->GetName());
    ui::Notice("captivity", "One of them was careless: somewhere in this camp lies a lockpick.");
}

// The jailer: the captor the sim named, else the one nearest the captive's spot. He carries the key and walks about it.
void SetUpJailer(const gb::Captivity& cap, RE::TESObjectREFR* spot) {
    if (g_held.jailer || !spot) return;
    auto* player = RE::PlayerCharacter::GetSingleton();
    RE::Actor* jailer = cap.jailerRef ? RE::TESForm::LookupByID<RE::Actor>(cap.jailerRef) : nullptr;
    if (jailer && (!IsCaptor(jailer) || !jailer->Is3DLoaded())) jailer = nullptr;
    if (!jailer) {
        float best = 4000.0f;
        ForCaptors([&](RE::Actor* a) {
            if (!a->Is3DLoaded() || a->HasKeywordString("ActorTypeAnimal") || a->HasKeywordString("ActorTypeCreature")) return;
            const float d = a->GetPosition().GetDistance(spot->GetPosition());
            if (d < best) best = d, jailer = a;
        });
    }
    if (!jailer) return;  // nobody loaded yet: next tick
    g_held.jailer = jailer->GetFormID();
    if (auto* key = CaptorKey(); key && !cap.keyTaken && CountOf(jailer, key) == 0 && CountOf(player, key) == 0)
        jailer->AddObjectToContainer(key, nullptr, 1, nullptr);
    actions::Patrol(jailer, spot);
    S().sim->captivityStaged(jailer->GetFormID(), {});
    spdlog::info("defeat: {} ({:08X}) is the jailer", jailer->GetName(), jailer->GetFormID());
}

// ---- his choices ------------------------------------------------------------------------------------------------------------

void ShowBox(const std::string& body, const std::vector<std::string>& buttons, std::function<void(int)> fn) {
    g_held.boxOpen = true;
    ui::Prompt q;
    q.title = "Captive";
    q.text = body;
    q.buttons = buttons;
    q.cancel = static_cast<int>(buttons.size()) - 1;  // "Not now", "Leave it"
    q.then = [fn = std::move(fn)](int b) {
        g_held.boxOpen = false;
        fn(b);
    };
    ui::Ask(std::move(q));
}

gb::CaptiveFacts Facts(RE::Actor* with) {
    auto* player = RE::PlayerCharacter::GetSingleton();
    auto* av = player->AsActorValueOwner();
    gb::CaptiveFacts f;
    f.lockpicking = static_cast<int>(av->GetActorValue(RE::ActorValue::kLockpicking));
    f.pickpocket = static_cast<int>(av->GetActorValue(RE::ActorValue::kPickpocket));
    f.sneak = static_cast<int>(av->GetActorValue(RE::ActorValue::kSneak));
    f.speech = static_cast<int>(av->GetActorValue(RE::ActorValue::kSpeech));
    auto* gold = RE::TESForm::LookupByID<RE::TESBoundObject>(kGold);
    f.gold = CountOf(player, gold) + CountOf(GearChest(), gold);
    f.lockpick = CountOf(player, RE::TESForm::LookupByID<RE::TESBoundObject>(kLockpick)) > 0;
    if (auto* mq = RE::TESForm::LookupByEditorID<RE::TESQuest>("MQ104")) f.dragonborn = mq->IsCompleted();
    f.jailerRef = with ? with->GetFormID() : 0;
    return f;
}

void Act(gb::CaptiveAct act, RE::Actor* with) {
    auto& s = S();
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (!s.sim || !s.sim->captivity()) return;
    const gb::CaptiveResult r = s.sim->captiveAct(act, Facts(with));
    if (r.goldTaken > 0) TakeGold(r.goldTaken);
    if (r.pickBroken)
        if (auto* pick = RE::TESForm::LookupByID<RE::TESBoundObject>(kLockpick)) player->RemoveItem(pick, 1, RE::ITEM_REMOVE_REASON::kRemove, nullptr, nullptr);
    if (r.beating > 0) Beat(r.beating);
    if (r.bondsOff && g_held.bound) Bind(false);
    if (r.ended) g_held.endedByAct = true;
    if (auto cap = s.sim->captivity()) g_held.seenSerial = cap->noteSerial;  // what this did is told here, not again by the note
    spdlog::info("defeat: captive {} -> {}{}", gb::toString(act), r.ok ? "worked" : "no", r.ended ? std::format(" ({})", gb::toString(r.how)) : std::string{});
    if (!r.text.empty()) ui::Tell(r.text, "Captive");
}

void AskSelf() {
    auto cap = S().sim->captivity();
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (!cap || !cap->bound) return;
    std::vector<std::string> buttons;
    std::vector<gb::CaptiveAct> acts;
    buttons.push_back(cap->struggling ? "Stop working at the ropes" : "Work at the ropes");
    acts.push_back(cap->struggling ? gb::CaptiveAct::StopStruggle : gb::CaptiveAct::Struggle);
    if (CountOf(player, RE::TESForm::LookupByID<RE::TESBoundObject>(kLockpick)) > 0) {
        buttons.push_back("Pick the lock of your shackles");
        acts.push_back(gb::CaptiveAct::PickBonds);
    }
    buttons.push_back("Not now");
    std::string body = "Your hands are bound.";
    if (cap->struggling)
        body += cap->loosened >= 0.66f ? " The ropes are nearly worked loose." : cap->loosened >= 0.33f ? " The ropes are half worked loose." : " You are working at the ropes.";
    if (cap->struggling) body += " Wait or sleep: the hours do the work.";
    ShowBox(body, buttons, [acts](int b) {
        if (b >= 0 && static_cast<std::size_t>(b) < acts.size()) Act(acts[static_cast<std::size_t>(b)], nullptr);
    });
}

void AskCaptor(RE::Actor* a) {
    auto cap = S().sim->captivity();
    if (!cap || !a) return;
    const gb::CaptiveFacts f = Facts(a);
    std::vector<std::string> buttons;
    std::vector<gb::CaptiveAct> acts;
    buttons.push_back(std::format("Pay the ransom ({} gold)", cap->ransom));
    acts.push_back(gb::CaptiveAct::Pay);
    buttons.push_back("Offer a bribe");
    acts.push_back(gb::CaptiveAct::Bribe);
    if (!cap->talked) {
        buttons.push_back("Talk your way out");
        acts.push_back(gb::CaptiveAct::Persuade);
    }
    if (!cap->threatened) {
        buttons.push_back("Threaten");
        acts.push_back(gb::CaptiveAct::Intimidate);
    }
    buttons.push_back("Leave it");
    const char* name = a->GetName();
    const std::string body = std::format("{} watches you.\n\nThey want {} gold for you. With what lies in the chest you have {}.", name && *name ? name : "Your captor",
                                         cap->ransom, f.gold);
    const RE::ActorHandle h = a->GetHandle();
    ShowBox(body, buttons, [acts, h](int b) {
        if (b >= 0 && static_cast<std::size_t>(b) < acts.size()) Act(acts[static_cast<std::size_t>(b)], h.get().get());
    });
}

struct InputSink : RE::BSTEventSink<RE::InputEvent*> {
    RE::BSEventNotifyControl ProcessEvent(RE::InputEvent* const* events, RE::BSTEventSource<RE::InputEvent*>*) override {
        if (!events || !g_captive) return RE::BSEventNotifyControl::kContinue;
        auto* ui = RE::UI::GetSingleton();
        if (!ui || ui->GameIsPaused() || ui::Asking() || ui->IsItemMenuOpen()) return RE::BSEventNotifyControl::kContinue;
        for (auto* e = *events; e; e = e->next) {
            auto* button = e->AsButtonEvent();
            if (!button || !button->IsDown() || button->QUserEvent() != RE::UserEvents::GetSingleton()->activate) continue;
            RE::FormID on = 0;
            if (auto* cross = RE::CrosshairPickData::GetSingleton())
                if (auto ref = cross->GetActiveTarget().get()) on = ref->GetFormID();
            g_activatedOn = on;
            g_activated = true;
        }
        return RE::BSEventNotifyControl::kContinue;
    }
};

// ---- the watch ----------------------------------------------------------------------------------------------------------------

std::string NamesOf(const std::vector<std::uint32_t>& refs) {
    std::vector<std::string> names;
    for (const auto ref : refs)
        if (auto* a = RE::TESForm::LookupByID<RE::Actor>(ref))
            if (const char* n = a->GetName(); n && *n) names.push_back(n);
    if (names.empty()) return refs.size() > 1 ? "Your companions" : "Your companion";
    std::string out;
    for (std::size_t i = 0; i < names.size(); ++i) out += (i == 0 ? "" : i + 1 == names.size() ? " and " : ", ") + names[i];
    return out;
}

// A follower who saw it comes: put at the camp's way in, he walks to the player (a teammate follows him).
void StageRescue(const gb::Captivity& cap) {
    g_held.rescueStaged = true;
    g_held.rescueSince = Clock::now();
    auto* loc = FindPlace(cap.location);
    RE::TESObjectREFR* in = SpecialRef(loc, kInsideEntrance);
    if (!in && loc) in = loc->worldLocMarker.get().get();
    for (const auto ref : cap.rescuers) {
        auto* a = RE::TESForm::LookupByID<RE::Actor>(ref);
        if (!a || a->IsDead()) continue;
        LetWait(a, false);
        if (in) a->MoveTo(in);
        spdlog::info("defeat: rescuer {} brought to {}", a->GetName(), cap.camp);
    }
}

void WatchRescue(const gb::Captivity& cap, RE::PlayerCharacter* player) {
    if (!cap.rescueArrived) return;
    if (!g_held.rescueStaged) StageRescue(cap);
    bool reached = false, any = false;
    for (const auto ref : cap.rescuers) {
        auto* a = RE::TESForm::LookupByID<RE::Actor>(ref);
        if (!a || a->IsDead()) continue;
        any = true;
        if (a->GetParentCell() == player->GetParentCell() && a->GetPosition().GetDistance(player->GetPosition()) < kRescueReach) reached = true;
        else if (Clock::now() - g_held.rescueSince > kRescueWarp) a->MoveTo(player);  // lost on the way in
    }
    if (reached) {
        g_held.endedByAct = false;
        S().sim->endCaptivity(gb::CaptivityEnd::Rescued);
    } else if (!any) {
        g_held.rescueStaged = true;  // nobody to bring: the sim's own deadline frees him
    }
}

// Seen out of line: still bound, dragged back and beaten; hands free, the break-out.
void Seen(const gb::Captivity& cap, RE::PlayerCharacter* player, RE::TESObjectREFR* spot, const char* how) {
    g_held.seenTicks = 0;
    if (cap.bound) {
        ForCaptors([](RE::Actor* a) {
            if (a->IsInCombat()) a->StopCombat();
        });
        player->StopCombat();
        g_held.calmUntil = Clock::now() + 15s;
        if (spot) player->MoveTo(spot);
        spdlog::info("defeat: captive caught ({})", how);
        Act(gb::CaptiveAct::Caught, nullptr);
        return;
    }
    spdlog::info("defeat: captive breaks out ({})", how);
    g_held.endedByAct = true;
    S().sim->endCaptivity(gb::CaptivityEnd::Escaped);
    ui::Notice("captivity", "They've seen you! Fight, or run.");
}

void WatchAftermath() {
    auto& s = S();
    auto am = s.sim->captivityAftermath();
    if (!am) return;
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (!g_held.afterHandled) {
        g_held.afterHandled = true;
        if (g_held.bound) Bind(false);
        OpenChest();
        if (auto* j = g_held.jailer ? RE::TESForm::LookupByID<RE::Actor>(g_held.jailer) : nullptr) actions::Free(j);
        for (const auto ref : am->waiting)
            if (std::ranges::find(am->rescuers, ref) == am->rescuers.end()) LetWait(RE::TESForm::LookupByID<RE::Actor>(ref), false);
        if (!g_held.endedByAct) {
            if (am->how == gb::CaptivityEnd::Rescued)
                ui::Tell(std::format("{} cut your bonds. Your gear is in the chest: take it, and go.", NamesOf(am->rescuers)), "Free");
            else if (am->how == gb::CaptivityEnd::Released)
                ui::Tell("They tire of you. Someone cuts your ropes and leaves the way out open. Take your things and go.", "Free");
        }
        spdlog::info("defeat: captivity over ({}), {}", gb::toString(am->how), am->quiet ? "they let him walk out" : "they turn on him");
        if (!am->quiet) {
            LeaveCaptors();
            s.sim->captivityAftermathDone();
            g_held = {};
            return;
        }
        g_outsideSince = {};
    }
    // Let go: he wears their colours until he is out of their camp (or strikes one of them).
    auto* camp = FindPlace(am->location);
    auto* here = player->GetCurrentLocation();
    const bool inside = camp && here && (here == camp || here->IsParent(camp));
    if (inside) g_outsideSince = {};
    else if (g_outsideSince == Clock::time_point{}) g_outsideSince = Clock::now();
    if (g_escapeHit.exchange(false) || !camp || (!inside && Clock::now() - g_outsideSince > 5s)) {
        LeaveCaptors();
        s.sim->captivityAftermathDone();
        g_held = {};
        spdlog::info("defeat: out of the captors' camp, their factions left");
    }
}

void WatchCaptivity() {
    auto& s = S();
    auto* player = RE::PlayerCharacter::GetSingleton();
    auto cap = s.sim->captivity();
    if (!cap) {
        if (s.sim->captivityAftermath()) WatchAftermath();
        else if (g_captive) LeaveCaptors();  // ended where nothing is left to undo
        return;
    }
    g_held.afterHandled = false;
    if (!g_captive) return;  // a save loaded mid-captivity is picked up in OnGameLoaded
    auto* ui = RE::UI::GetSingleton();
    if (!g_held.spot)
        if (auto* r = PlaceIn(cap->location, { kCaptiveMarker, kLocationCenter })) g_held.spot = r->GetFormID();
    auto* spot = g_held.spot ? RE::TESForm::LookupByID<RE::TESObjectREFR>(g_held.spot) : nullptr;

    // the bonds, as the sim has them (and kept on: other mods turn the controls back on)
    if (cap->bound != g_held.bound && player->Is3DLoaded()) Bind(cap->bound);
    else if (g_held.bound && Clock::now() > g_held.boundCheck) {
        g_held.boundCheck = Clock::now() + 2s;
        if (auto* cm = RE::ControlMap::GetSingleton(); cm && cm->IsFightingControlsEnabled())
            CallStatic("Game", "DisablePlayerControls", RE::MakeFunctionArguments(false, true, false, false, false, false, false, false, 0));
    }
    SetUpChest();
    SetUpJailer(*cap, spot);
    PlantLockpick(spot);

    // what the hours did (the ropes, a guard who caught him at it, help at the camp)
    if (!g_held.serialKnown) {
        g_held.serialKnown = true;
        g_held.seenSerial = cap->noteSerial;
    } else if (cap->noteSerial != g_held.seenSerial) {
        g_held.seenSerial = cap->noteSerial;
        if (cap->beating > 0) Beat(cap->beating);
        if (!cap->note.empty()) ui::Notice("captivity", cap->note);
    }

    if (g_keyLifted.exchange(false)) {
        Act(gb::CaptiveAct::KeyTaken, nullptr);
        return;
    }
    WatchRescue(*cap, player);
    if (!s.sim->captivity()) return;

    if (g_escapeHit.exchange(false) && !cap->bound) {  // he struck one of them
        g_held.endedByAct = true;
        s.sim->endCaptivity(gb::CaptivityEnd::Escaped);
        return;
    }
    const bool calm = Clock::now() < g_held.calmUntil;
    bool hunted = false;
    if (!calm) ForCaptors([&](RE::Actor* a) {
        if (a->IsInCombat() && a->GetActorRuntimeData().currentCombatTarget.get().get() == player) hunted = true;
    });
    if (hunted) {
        Seen(*cap, player, spot, "a captor turned on him");
        return;
    }

    // out of line: past the leash, seen
    const bool sameCell = spot && spot->GetParentCell() == player->GetParentCell();
    const bool away = spot && (!sameCell ? (player->GetParentCell() && player->GetParentCell()->IsInteriorCell()) || (spot->GetParentCell() && spot->GetParentCell()->IsInteriorCell())
                                         : player->GetPosition().GetDistance(spot->GetPosition()) > kLeash);
    if (away && !calm) {
        bool seen = false;
        ForCaptors([&](RE::Actor* a) {
            if (!seen && a->Is3DLoaded() && a->GetPosition().GetDistance(player->GetPosition()) < 4000.0f && a->RequestDetectionLevel(player) > 0) seen = true;
        });
        g_held.seenTicks = seen ? g_held.seenTicks + 1 : 0;
        if (g_held.seenTicks >= 2) {
            Seen(*cap, player, spot, "seen leaving");
            return;
        }
    } else {
        g_held.seenTicks = 0;
    }

    // out of the camp, unseen
    auto* camp = FindPlace(cap->location);
    auto* here = player->GetCurrentLocation();
    const bool inside = camp && here && (here == camp || here->IsParent(camp));
    if (inside) g_outsideSince = {};
    else if (g_outsideSince == Clock::time_point{}) g_outsideSince = Clock::now();
    else if (Clock::now() - g_outsideSince > 10s) {
        g_held.endedByAct = true;
        s.sim->endCaptivity(gb::CaptivityEnd::Slipped);
        ui::Notice("captivity", cap->bound ? "You got away unseen. A sharp rock saws through the ropes." : "You got away unseen.");
        return;
    }

    // his choices: Activate on a captor (not sneaking: that is a pocket), or on nothing while bound
    if (g_activated && !g_held.boxOpen && ui && !ui->GameIsPaused() && !ui::Asking() && !ui->IsMenuOpen(RE::DialogueMenu::MENU_NAME) &&
        !ui->IsItemMenuOpen()) {
        g_activated = false;
        const RE::FormID on = g_activatedOn;
        auto* a = on ? RE::TESForm::LookupByID<RE::Actor>(on) : nullptr;
        if (a && IsCaptor(a) && !player->IsSneaking()) AskCaptor(a);
        else if (!on && cap->bound) AskSelf();
    }
}

}  // namespace

void LoadConfig(gb::DefeatData& data) { ReadIni(data); }

void Install() {
    Detect();
    auto* events = RE::ScriptEventSourceHolder::GetSingleton();
    if (!events) return;
    static HitSink hit;
    static BleedSink bleed;
    static ContainerSink container;
    events->AddEventSink<RE::TESHitEvent>(&hit);
    events->AddEventSink<RE::TESEnterBleedoutEvent>(&bleed);
    events->AddEventSink<RE::TESContainerChangedEvent>(&container);
    static EquipSink equip;
    events->AddEventSink<RE::TESEquipEvent>(&equip);
    static InputSink input;
    if (auto* devices = RE::BSInputDeviceManager::GetSingleton()) devices->AddEventSink(&input);  // Activate while held: the choices
    spdlog::info("defeat: bleedout, hit and container sinks installed");
    if (g_others.trickDeath)
        if (auto* mods = SKSE::GetModCallbackEventSource()) {
            mods->AddEventSink(&td::g_mods);
            spdlog::info("defeat: Trick Death's mod events watched");
        }
}

void Save(SKSE::SerializationInterface* s) {
    std::scoped_lock l(g_usedLock);
    std::erase_if(g_used, [now = Today()](const auto& u) { return now - u.second >= kUsedDays; });
    if (!s->OpenRecord(kRecord, kRecordVersion)) return;
    const auto n = static_cast<std::uint32_t>(g_used.size());
    s->WriteRecordData(&n, sizeof(n));
    for (const auto& [id, day] : g_used) {
        s->WriteRecordData(&id, sizeof(id));
        s->WriteRecordData(&day, sizeof(day));
    }
    const std::uint8_t ours = g_ours;
    s->WriteRecordData(&ours, sizeof(ours));
}

bool Load(SKSE::SerializationInterface* s, std::uint32_t type, std::uint32_t version, std::uint32_t) {
    if (type != kRecord) return false;
    std::scoped_lock l(g_usedLock);
    g_used.clear();
    if (version != 1 && version != kRecordVersion) return true;
    std::uint32_t n = 0;
    if (!s->ReadRecordData(&n, sizeof(n))) return true;
    for (std::uint32_t i = 0; i < n; ++i) {
        RE::FormID id = 0, now = 0;
        float day = 0;
        if (!s->ReadRecordData(&id, sizeof(id)) || !s->ReadRecordData(&day, sizeof(day))) break;
        if (s->ResolveFormID(id, now)) g_used[now] = day;
    }
    std::uint8_t ours = 0;
    if (version >= 2 && s->ReadRecordData(&ours, sizeof(ours))) g_savedOurs = ours != 0;
    return true;
}

void Revert() {
    std::scoped_lock l(g_usedLock);
    g_used.clear();
    g_savedOurs.reset();
}

void ModeChanged() {
    if (ModeOf() == g_mode) return;
    g_mode = ModeOf();
    spdlog::info("defeat: DefeatMode {} from now on", g_mode);
    if (g_others.trickDeath) return td::Policy(g_mode != 0 ? g_tdBlock : 0);
    if (CanCatch()) SetEssential(true);
    else if (!g_others.respawn) SetEssential(false);
    if (g_others.respawn) rs::Keep(g_mode);
}

bool Staging() { return g_stage.step != Step::Idle; }

bool OtherHas(RE::Actor* a) { return AcheronHas(a); }

void Guard(bool on) {
    g_guarded = on;
    ApplyShield();
}

void OnGameLoaded() {
    skyshot::End();
    if (g_stage.step != Step::Idle) Controls(true);  // loaded in the middle of a defeat
    g_stage = {};
    g_fall = {};
    g_mortal = false;
    Shield(false);
    // This session's captive state belongs to the save just left: forget it without touching the new one.
    g_captorFactions.clear();
    g_captive = false;
    g_gearChest = 0;
    g_gearTaken = false;
    g_escapeHit = false;
    g_keyLifted = false;
    g_activated = false;
    g_held = {};
    g_outsideSince = {};
    if (auto* key = CaptorKey()) g_keyForm = key->GetFormID();
    // A save made mid-captivity: the faction membership rode in the save; pick the watch up again.
    auto& s = S();
    if (auto cap = s.sim ? s.sim->captivity() : std::nullopt; cap && cap->captor < s.data.outfits.size()) {
        for (const auto& k : s.data.outfits[cap->captor].outfit.gameFactions)
            if (auto* f = RE::TESForm::LookupByEditorID<RE::TESFaction>(k)) g_captorFactions.push_back(f);
        if (auto* chest = SpecialRef(FindPlace(cap->location), kBossContainer)) g_gearChest = chest->GetFormID();
        g_captive = true;
        spdlog::info("defeat: still a captive of {} at {}{}", s.data.outfits[cap->captor].outfit.key, cap->camp, cap->bound ? ", bound" : "");
    } else if (auto am = s.sim ? s.sim->captivityAftermath() : std::nullopt; am && am->captor < s.data.outfits.size()) {
        // Let go, but not yet out of their camp when he saved: still one of them until he is.
        for (const auto& k : s.data.outfits[am->captor].outfit.gameFactions)
            if (auto* f = RE::TESForm::LookupByEditorID<RE::TESFaction>(k)) g_captorFactions.push_back(f);
        g_captive = true;
        g_held.afterHandled = true;  // the bonds, the chest and the followers were seen to before the save
    }
    g_renownSent.reset();  // the new save's world hears the renown again at the next poll (old saves get the gate this way)
    g_renownPoll = 1000;
    {
        std::lock_guard lock(g_statsMx);
        g_stats.clear();
    }
    g_heights.clear();
    g_heardIn.clear();
    // (A save from before 0.2.4 doesn't say. Acheron puts no such mark on the player: one there is an old one of ours.)
    if (g_savedOurs.value_or(!g_others.respawn && !g_others.trickDeath)) g_ours = true;
    if (CanCatch()) SetEssential(true);  // Trick Death catches the death itself; without a world yet, WatchFall sees to it later
    else if (!g_others.respawn && !g_others.trickDeath) SetEssential(false);  // nobody else wants it: a mortal again
    if (g_others.respawn && !g_others.trickDeath) rs::Keep(g_mode);
    if (g_others.trickDeath) td::OnGameLoaded();
}

// The telling itself, step by step. Every 50 ms while there is one (ticker.cpp): at the ticker's own half second, each
// step could wait that long for nothing (2026-12-26: 5 s from Trick Death's Continue to the sky).
void TellOn() {
    if (g_others.trickDeath) td::Tick();
    if (g_stage.step == Step::FadingOut && Clock::now() >= g_stage.at) {
        Apply();
        g_stage.step = Step::FadingIn;
        g_stage.at = Clock::now() + (g_stage.moved ? 300ms : 600ms);  // where he fell: only the ones sent off have to be gone
    } else if (g_stage.step == Step::FadingIn && Clock::now() >= g_stage.at && Settled()) {
        if (g_stage.hours > 0 && skyshot::Begin(g_stage.hours)) {
            g_stage.step = Step::Sky;
            Fade(false, 1.5f);
            ui::HoldBlack(false, 1.5f);
        } else {
            PassHours(g_stage.hours);
            Finish();
        }
    } else if (g_stage.step == Step::Sky && !skyshot::Running()) {
        PassHours(skyshot::End());  // none left, unless something cut it short
        Finish(true);
    }
    g_telling = g_stage.step != Step::Idle;
    if (!g_telling) ui::HoldBlack(false, 0.5f);  // nothing being told: never left in the dark (a game loaded in the middle)
}

bool Hurry() { return g_telling || td::g_up; }

void Tick() {
    TellOn();
    SampleHeight();
    WatchFall();
    if (g_stage.step == Step::Idle && S().worldReady && S().sim) {
        WatchCaptivity();
        if (++g_renownPoll >= 10) {  // every 5 s
            g_renownPoll = 0;
            PollRenown();
            WatchHives();
            WatchFoesSent();
        }
    }
}

void GiveItems(std::uint32_t gameRef, const std::vector<gb::HeldItem>& items) {
    auto* ref = RE::TESForm::LookupByID<RE::TESObjectREFR>(gameRef);
    if (!ref) return;
    for (const auto& h : items)
        if (auto* obj = RE::TESForm::LookupByID<RE::TESBoundObject>(h.form)) ref->AddObjectToContainer(obj, nullptr, h.count, nullptr);
    spdlog::info("defeat: {} of the player's things put on {:08X}", items.size(), gameRef);
    gear::EquipTrophies(gameRef, items);  // the ones he wears for all to see
}

}  // namespace grudge::defeat
