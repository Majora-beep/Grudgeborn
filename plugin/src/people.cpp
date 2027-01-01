// Skyrim actors <-> the simulation's people, and the GameApi the simulation calls.
#include "state.h"
#include "plugin_forms.h"

#include "gb/names.h"

#include <unordered_set>
#include <algorithm>
#include <array>
#include <cctype>
#include <functional>
#include <optional>
#include <random>
#include <string>
#include <string_view>
#include <unordered_map>

namespace grudge::people {

namespace {

// One of ours by the race's record, not by the name shown: mods rename the races (LoreRim: Bosmer, Dunmer, Altmer, Orsimer)
// and other languages translate them, and until 2026-12-28 every elf and orc there was taken for a Nord.
std::optional<gb::Race> RaceOfRecord(const RE::TESRace* race) {
    if (!race) return std::nullopt;
    struct Known {
        RE::FormID id, vampire;  // Skyrim.esm
        std::string_view edid;   // part of the editor ID, for a mod's or a DLC's own copies
        std::string_view name, lore;
        gb::Race race;
    };
    static constexpr Known kRaces[]{
        { 0x013740, 0x08883A, "ArgonianRace", "Argonian", "Saxhleel", gb::Race::Argonian },
        { 0x013741, 0x08883C, "BretonRace", "Breton", "Breton", gb::Race::Breton },
        { 0x013742, 0x08883D, "DarkElfRace", "Dark Elf", "Dunmer", gb::Race::Dunmer },
        { 0x013743, 0x088840, "HighElfRace", "High Elf", "Altmer", gb::Race::Altmer },
        { 0x013744, 0x088844, "ImperialRace", "Imperial", "Cyrodiil", gb::Race::Imperial },
        { 0x013745, 0x088845, "KhajiitRace", "Khajiit", "Khajiit", gb::Race::Khajiit },
        { 0x013746, 0x088794, "NordRace", "Nord", "Nord", gb::Race::Nord },
        { 0x013747, 0x0A82B9, "OrcRace", "Orc", "Orsimer", gb::Race::Orsimer },
        { 0x013748, 0x088846, "RedguardRace", "Redguard", "Redguard", gb::Race::Redguard },
        { 0x013749, 0x088884, "WoodElfRace", "Wood Elf", "Bosmer", gb::Race::Bosmer },
    };
    const auto id = race->GetFormID();
    for (const auto& k : kRaces)
        if (id == k.id || id == k.vampire) return k.race;
    const std::string_view e = race->GetFormEditorID() ? race->GetFormEditorID() : "", n = race->GetFullName() ? race->GetFullName() : "";
    if (e.contains("SnowElf")) return gb::Race::Altmer;  // the game names them High Elf
    if (e.contains("FalmerRace") || n.contains("Falmer")) return gb::Race::Falmer;
    if (e.contains("RieklingRace") || n.contains("Riekling")) return gb::Race::Riekling;
    for (const auto& k : kRaces)
        if (e.contains(k.edid)) return k.race;
    for (const auto& k : kRaces)
        if (n.contains(k.name) || n.contains(k.lore)) return k.race;
    return std::nullopt;
}

}  // namespace

gb::Race RaceOf(RE::Actor* a) {
    if (a && a->HasKeywordString("ActorTypeDragon")) return gb::Race::Dragon;
    return RaceOfRecord(a ? a->GetRace() : nullptr).value_or(gb::Race::Nord);
}

namespace {

// His race only when the game's race is one of ours (Nord included); a werewolf, a draugr: none.
bool KnownRace(RE::Actor* a, gb::Race& out) {
    out = RaceOf(a);
    return out == gb::Race::Dragon || RaceOfRecord(a ? a->GetRace() : nullptr).has_value();
}

// The base to spawn him again from: the leveled list he came out of, if any.
RE::FormID SpawnBaseOf(RE::Actor* a) {
    if (auto* xl = a->extraList.GetByType<RE::ExtraLeveledCreature>(); xl && xl->originalBase) return xl->originalBase->GetFormID();
    auto* base = a->GetActorBase();
    return base ? base->GetFormID() : 0;
}

std::string NormalizeHold(std::string name) {
    if (name.starts_with("The ")) name.erase(0, 4);
    if (name.ends_with(" Hold")) name.erase(name.size() - 5);
    return name;
}

// How many NPC bases in the load order carry each name: "Bandit" hundreds, "Lydia" one. Counted once, on first use
// (after kDataLoaded: the sim only describes actors once a game runs).
const std::unordered_map<std::string, int>& BaseNameCounts() {
    static const auto counts = [] {
        std::unordered_map<std::string, int> m;
        if (auto* dh = RE::TESDataHandler::GetSingleton())
            for (auto* npc : dh->GetFormArray<RE::TESNPC>())
                if (const char* n = npc ? npc->GetFullName() : nullptr; n && *n) ++m[n];
        spdlog::info("names: {} distinct NPC names in the load order", m.size());
        return m;
    }();
    return counts;
}

// Whether his base carries a name of his own rather than a role ("Bandit Marauder", "Whiterun Guard", "Farmer") that the
// pools may replace (gb::roleName, names.json "Common" "generic"). The base's name, not the display name, which may
// already be one we gave him.
bool HasOwnName(RE::TESNPC* base) {
    const char* n = base ? base->GetFullName() : nullptr;
    const std::string name = n ? n : "";
    const auto& counts = BaseNameCounts();
    const auto it = counts.find(name);
    return !gb::roleName(S().data.commonNames, name, it != counts.end() ? it->second : 0);
}

}  // namespace

std::string HoldOf(RE::TESObjectREFR* ref) {
    if (!ref) return {};
    for (auto* loc = ref->GetCurrentLocation(); loc; loc = loc->parentLoc) {
        if (loc->HasKeywordString("LocTypeHold")) {
            const char* n = loc->GetFullName();
            return NormalizeHold(n ? n : "");
        }
    }
    // Solstheim has no hold location: go by the worldspace.
    if (auto* ws = ref->GetWorldspace()) {
        const char* n = ws->GetFullName();
        if (n && std::string_view(n) == "Solstheim") return "Solstheim";
    }
    return {};
}

bool InTown(RE::TESObjectREFR* ref) {
    if (!ref) return false;
    for (auto* loc = ref->GetCurrentLocation(); loc; loc = loc->parentLoc) {
        if (loc->HasKeywordString("LocTypeCity") || loc->HasKeywordString("LocTypeTown") || loc->HasKeywordString("LocTypeSettlement")) return true;
        if (loc->HasKeywordString("LocTypeHold")) break;
    }
    return false;
}

const char* Shown(RE::TESObjectREFR* a) {
    const char* n = a ? a->GetDisplayFullName() : nullptr;
    if (!n || gb::validUtf8(n)) return n;
    static std::mutex mx;
    static std::unordered_set<std::string> mended;  // kept: callers hold the pointer. Few: only names in another encoding
    std::lock_guard lock(mx);
    return mended.insert(gb::utf8(n)).first->c_str();
}

bool Mannequin(RE::Actor* a) {
    const auto* race = a ? a->GetRace() : nullptr;
    if (!race) return false;
    if (race->GetFormID() == 0x10760A) return true;  // ManakinRace, Skyrim.esm (Hearthfire's and Dragonborn's too)
    std::string e = race->GetFormEditorID() ? race->GetFormEditorID() : "";  // a mod's own copy
    std::ranges::transform(e, e.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return e.contains("manakin") || e.contains("mannequin");
}

namespace {
// A script on him that does something when he dies (defaultSetStageOnDeath and the like).
bool ScriptWaits(RE::Actor* a) {
    auto* vm = RE::BSScript::Internal::VirtualMachine::GetSingleton();
    auto* policy = vm ? vm->GetObjectHandlePolicy() : nullptr;
    if (!policy) return false;
    const auto handle = policy->GetHandleForObject(static_cast<RE::VMTypeID>(a->GetFormType()), a);
    if (handle == policy->EmptyHandle()) return false;
    const auto named = [](const RE::BSScript::IFunction* f) {
        const std::string_view n = f ? std::string_view(f->GetName().c_str()) : std::string_view{};
        return _stricmp(n.data() ? n.data() : "", "OnDeath") == 0 || _stricmp(n.data() ? n.data() : "", "OnDying") == 0;
    };
    RE::BSSpinLockGuard lock(vm->attachedScriptsLock);
    const auto it = vm->attachedScripts.find(handle);
    if (it == vm->attachedScripts.end()) return false;
    for (auto& s : it->second) {
        const auto* object = s.get();
        for (auto* type = object ? object->GetTypeInfo() : nullptr; type && type->IsLinkedValid(); type = type->GetParent()) {
            const auto* fns = type->GetMemberFuncIter();
            for (std::uint32_t i = 0; i < type->GetNumMemberFuncs(); ++i)
                if (named(fns[i].func.get())) return true;
            const auto* states = type->GetNamedStateIter();
            for (std::uint32_t i = 0; i < type->GetNumNamedStates(); ++i)
                for (std::uint32_t k = 0; k < states[i].GetNumFuncs(); ++k)
                    if (named(states[i].GetFuncIter()[k].func.get())) return true;
        }
    }
    return false;
}
}  // namespace

// A quest with no type counts when it has objectives: some mods leave the type of a journal quest empty (a player's report,
// 2026-12-30: a raider the player had shouted down far away was taken out of the world, and his quest stood still). Without
// either it is a framework that holds half the town.
bool QuestMan(RE::Actor* a) {
    if (!a) return false;
    if (auto* inst = a->extraList.GetByType<RE::ExtraAliasInstanceArray>()) {
        RE::BSReadLockGuard lock(inst->lock);
        for (const auto* d : inst->aliases) {
            if (!d || !quests::Running(d->quest) || !quests::Journal(d->quest)) continue;
            const auto* file = d->quest->GetFile(0);
            if (!file || file->GetFilename() != forms::kPlugin) return true;
        }
    }
    return a->GetFormID() < 0xFF000000 && ScriptWaits(a);
}

bool Creature(RE::Actor* a) {
    if (Mannequin(a)) return true;
    return !a->HasKeywordString("ActorTypeDragon") &&
           (a->HasKeywordString("ActorTypeAnimal") || a->HasKeywordString("ActorTypeCreature") || a->HasKeywordString("ActorTypeDwarven"));
}

// "Bandit", "Reaver Marauder": the name on his base, whatever name he was given.
std::string RoleOf(RE::Actor* a) {
    auto* base = a ? a->GetActorBase() : nullptr;
    const char* n = base ? base->GetFullName() : nullptr;
    return n ? gb::utf8(n) : "";
}

gb::ActorInfo Describe(RE::Actor* a) {
    gb::ActorInfo info;
    if (!a) return info;
    info.gameRef = a->GetFormID();
    info.gameBase = SpawnBaseOf(a);
    if (const char* n = people::Shown(a)) info.gameName = n;
    info.role = RoleOf(a);
    info.factions = factions::KeysOf(a);
    info.ways = factions::WaysOf(a);
    info.race = RaceOf(a);
    auto* base = a->GetActorBase();
    info.female = base && base->GetSex() == RE::SEX::kFemale;
    // A named NPC keeps his name and his own life: the unique flag, or a name of his own that is not a role (a mod's
    // townsfolk are often not flagged unique). A sim person is never described as one, so what we gave him stays ours.
    info.unique = IsNamed(a);
    info.modAdded = ModAdded(a);
    info.hold = HoldOf(a);
    return info;
}

bool ModAdded(RE::Actor* a) {
    static constexpr std::array<std::string_view, 5> kMasters{ "skyrim.esm", "update.esm", "dawnguard.esm", "hearthfires.esm", "dragonborn.esm" };
    // 1 the game's, 0 a mod's, -1 made while playing (no file)
    const auto from = [](const RE::TESForm* f) {
        const auto* file = f ? f->GetFile(0) : nullptr;  // where it was first made, not who changed it last
        if (!file) return -1;
        std::string name(file->GetFilename());
        std::ranges::transform(name, name.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        return std::ranges::find(kMasters, name) != kMasters.end() ? 1 : 0;
    };
    if (!a) return false;
    const int ref = from(a), base = from(RE::TESForm::LookupByID(SpawnBaseOf(a)));
    return ref != 1 && base != 1 && (ref == 0 || base == 0);
}

// A named one as the game has him now: the name it shows (a naming mod's titles left off; while such a mod hides him it is
// "Female Nord"), and GetRelationshipRank: 4 lover .. -4 archnemesis.
gb::MindNow MindNow(RE::Actor* a) {
    gb::MindNow n;
    if (!a) return n;
    if (const char* s = Shown(a)) n.name = gb::plainName(s, "");
    auto* player = RE::PlayerCharacter::GetSingleton();
    auto* base = a->GetActorBase();
    if (player && base)
        if (auto* rel = RE::BGSRelationship::GetRelationship(base, player->GetActorBase())) n.bond = std::clamp(4 - static_cast<int>(rel->level.get()), -4, 4);
    return n;
}

bool IsNamed(RE::Actor* a) {
    auto* base = a ? a->GetActorBase() : nullptr;
    return base && (base->IsUnique() || HasOwnName(base));
}

// Combat Scars (0.9.45+) makes a badly wounded man yield: both his aggression and his confidence are taken down to nothing
// by a temporary modifier, for three days, and he puts his weapon away. A townsman is peaceful by his base values, so he
// never counts; nor does a man who only runs, who may turn and fight again.
bool GaveUp(RE::Actor* a) {
    if (mercy::Lying(a) || defeat::OtherHas(a)) return true;
    auto* av = a && !a->IsDead() && !a->IsInCombat() ? a->AsActorValueOwner() : nullptr;
    if (!av) return false;
    const auto taken = [&](RE::ActorValue v) { return av->GetBaseActorValue(v) >= 1.0f && av->GetActorValue(v) < 0.5f; };
    return taken(RE::ActorValue::kAggression) && taken(RE::ActorValue::kConfidence);
}

namespace {
std::mutex g_lentMx;
std::unordered_set<RE::FormID> g_lent;
}

void Lend(RE::Actor* a, bool on) {
    if (!a) return;
    std::lock_guard lock(g_lentMx);
    if (on) {
        if (a->IsPlayerTeammate()) return;  // a follower of his already: nothing to lend, nothing to take back
        g_lent.insert(a->GetFormID());
        a->GetActorRuntimeData().boolBits.set(RE::Actor::BOOL_BITS::kPlayerTeammate);
    } else if (g_lent.erase(a->GetFormID()) && !a->IsDead()) {
        a->GetActorRuntimeData().boolBits.reset(RE::Actor::BOOL_BITS::kPlayerTeammate);
    }
}

bool IsFollower(RE::Actor* a) {
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (!a || a == player || a->IsDead() || a->IsSummoned() || a->IsCommandedActor()) return false;
    if (a->IsPlayerTeammate()) {
        std::lock_guard lock(g_lentMx);
        if (!g_lent.contains(a->GetFormID())) return true;
    }
    static auto* current = RE::TESForm::LookupByEditorID<RE::TESFaction>("CurrentFollowerFaction");
    return current && a->IsInFaction(current);
}

namespace {
std::mutex g_followingMx;
std::unordered_set<RE::FormID> g_following;  // the game's own list of who follows the player (ExtraFollower), no enemies
}

void TickFollowing() {
    auto* player = RE::PlayerCharacter::GetSingleton();
    std::unordered_set<RE::FormID> now;
    if (player)
        if (auto* x = player->extraList.GetByType<RE::ExtraFollower>())
            for (auto& f : x->actorFollowers)
                if (auto a = f.actor.get(); a && !a->IsHostileToActor(player)) now.insert(a->GetFormID());
    std::lock_guard lock(g_followingMx);
    g_following = std::move(now);
}

bool OnPlayerSide(RE::Actor* a) {
    if (!a) return false;
    if (a == RE::PlayerCharacter::GetSingleton() || a->IsPlayerTeammate() || a->IsCommandedActor()) return true;
    static auto* current = RE::TESForm::LookupByEditorID<RE::TESFaction>("CurrentFollowerFaction");
    if (current && a->IsInFaction(current)) return true;  // dead or alive (IsFollower: the living)
    std::lock_guard lock(g_followingMx);
    return g_following.contains(a->GetFormID());
}

bool Foe(RE::Actor* a) {
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (!a || !player || a == player) return false;
    return a->IsHostileToActor(player) || (a->IsInCombat() && a->GetActorRuntimeData().currentCombatTarget.get().get() == player);
}

gb::FollowerInfo DescribeFollower(RE::Actor* a) {
    gb::FollowerInfo f;
    if (!a) return f;
    f.gameRef = a->GetFormID();
    auto* base = a->GetActorBase();
    f.gameBase = base ? base->GetFormID() : 0;
    f.name = people::Shown(a) ? people::Shown(a) : "";
    f.female = base && base->GetSex() == RE::SEX::kFemale;
    if (auto* loc = a->GetCurrentLocation(); loc && loc->GetName() && *loc->GetName()) f.where = loc->GetName();
    else f.where = HoldOf(a);
    return f;
}

std::string PlaceOf(RE::TESObjectREFR* ref) {
    for (auto* loc = ref ? ref->GetCurrentLocation() : nullptr; loc; loc = loc->parentLoc)
        if ((loc->HasKeywordString("LocTypeCity") || loc->HasKeywordString("LocTypeTown")) && loc->GetName() && *loc->GetName()) return loc->GetName();
    return HoldOf(ref);
}

float HealthFraction(RE::Actor* a) {
    auto* av = a ? a->AsActorValueOwner() : nullptr;
    if (!av) return 1.0f;
    const float max = av->GetPermanentActorValue(RE::ActorValue::kHealth);
    return max > 0 ? av->GetActorValue(RE::ActorValue::kHealth) / max : 1.0f;
}

namespace {
// ---- helpers for the Powers' effects ----

// Undo something after a while (a size change, a speed change, summoned allies vanishing). Main thread only.
struct Timed {
    std::chrono::steady_clock::time_point at;
    std::function<void()> run;
};
std::vector<Timed> g_timed;
void Later(float seconds, std::function<void()> run) {
    g_timed.push_back({ std::chrono::steady_clock::now() + std::chrono::milliseconds(static_cast<int>(seconds * 1000)), std::move(run) });
}

// A Papyrus native on a reference (SetRelationshipRank, SetCriticalStage, AttachAshPile): queued on the VM.
template <class... Args>
void CallPapyrus(RE::TESObjectREFR* ref, const char* scriptClass, const char* fn, Args&&... args) {
    auto* vm = RE::BSScript::Internal::VirtualMachine::GetSingleton();
    if (!vm || !ref) return;
    const auto handle = vm->GetObjectHandlePolicy()->GetHandleForObject(ref->GetFormType(), ref);
    RE::BSTSmartPointer<RE::BSScript::IStackCallbackFunctor> none;
    vm->DispatchMethodCall(handle, scriptClass, fn, RE::MakeFunctionArguments(static_cast<std::decay_t<Args>>(args)...), none);
}

std::vector<std::string> SplitArgs(const std::string& s) {
    std::vector<std::string> out;
    std::size_t start = 0;
    for (auto at = s.find(':'); ; at = s.find(':', start)) {
        out.push_back(s.substr(start, at == std::string::npos ? std::string::npos : at - start));
        if (at == std::string::npos) break;
        start = at + 1;
    }
    return out;
}

// Grow or shrink someone for a while ("size:<scale>:<seconds>").
void Resize(RE::Actor* a, const std::string& arg) {
    const auto p = SplitArgs(arg);
    const float scale = p.empty() ? 1.0f : std::clamp(static_cast<float>(std::atof(p[0].c_str())), 0.2f, 4.0f);
    const float secs = p.size() > 1 ? static_cast<float>(std::atof(p[1].c_str())) : 60.0f;
    const float before = a->GetScale();
    a->SetScale(scale);
    Later(secs, [h = a->GetHandle(), before] {
        if (auto x = h.get()) x->SetScale(before);
    });
}

// A patron Power acting for an NPC: heal | restore:<AV> | spell:<ID> (on himself) | spell:<ID>@player | spell:<ID>@enemies.
void ActFor(RE::Actor* npc, const std::string& action) {
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (!npc || !player || action.empty()) return;
    const auto colon = action.find(':');
    const std::string verb = action.substr(0, colon);
    std::string arg = colon == std::string::npos ? std::string{} : action.substr(colon + 1);
    auto* av = npc->AsActorValueOwner();
    auto avOf = [](const std::string& n) { return n == "Magicka" ? RE::ActorValue::kMagicka : n == "Stamina" ? RE::ActorValue::kStamina : RE::ActorValue::kHealth; };
    if (verb == "heal") {
        av->RestoreActorValue(RE::ActorValue::kHealth, av->GetPermanentActorValue(RE::ActorValue::kHealth));
    } else if (verb == "restore") {
        av->RestoreActorValue(avOf(arg), av->GetPermanentActorValue(avOf(arg)));
    } else if (verb == "size") {
        Resize(npc, arg);
    } else if (verb == "spell") {
        std::string target = "self";
        if (const auto at = arg.find('@'); at != std::string::npos) {
            target = arg.substr(at + 1);
            arg.resize(at);
        }
        auto* spell = RE::TESForm::LookupByEditorID<RE::SpellItem>(arg);
        auto* caster = npc->GetMagicCaster(RE::MagicSystem::CastingSource::kInstant);
        if (!spell || !caster) {
            spdlog::warn("patron: spell {} not found", arg);
            return;
        }
        if (target == "player") {
            caster->CastSpellImmediate(spell, false, player, 1.0f, false, 0.0f, npc);
        } else if (target == "enemies") {
            if (auto* lists = RE::ProcessLists::GetSingleton())
                for (auto& handle : lists->highActorHandles) {
                    auto a = handle.get();
                    if (a && a.get() != npc && !a->IsDead() && a->IsHostileToActor(npc) && a->GetPosition().GetDistance(npc->GetPosition()) < 2500.0f)
                        caster->CastSpellImmediate(spell, false, a.get(), 1.0f, false, 0.0f, npc);
                }
            if (npc->IsHostileToActor(player)) caster->CastSpellImmediate(spell, false, player, 1.0f, false, 0.0f, npc);
        } else {
            caster->CastSpellImmediate(spell, false, npc, 1.0f, false, 0.0f, npc);
        }
    } else {
        spdlog::warn("patron: unknown action '{}'", action);
        return;
    }
    spdlog::info("patron: {:08X} {}", npc->GetFormID(), action);
}

struct Rescue {
    RE::ActorHandle actor;
    std::string action, text;
};
std::vector<Rescue> g_rescues;  // main thread only (spawns and the ticker both run there)

}  // namespace

// The actor for a spawn request at `at` (an anchor far away, or the player when the caller moves him at once): a named
// man's own body if he has one (bodies.cpp), else a new one; named and marked by his fights with the player. Not yet
// set on anyone.
RE::Actor* Create(const gb::SpawnRequest& req, RE::TESObjectREFR* at, bool* inView) {
    if (inView) *inView = false;
    auto* base = req.gameBase ? RE::TESForm::LookupByID<RE::TESBoundObject>(req.gameBase) : nullptr;
    if (!req.baseEditorId.empty()) {  // a planned event's own base: a beast form, a hagraven, livestock (editor IDs: po3's Tweaks)
        auto* f = RE::TESForm::LookupByEditorID(req.baseEditorId);
        base = f && f->IsBoundObject() ? static_cast<RE::TESBoundObject*>(f) : nullptr;
        if (!base) spdlog::warn("spawn: event base {} not found", req.baseEditorId);
        if (!base && req.role == "planned") return nullptr;  // never a stand-in for a beast or a cow
    }
    if (!base && !req.baseForm.empty()) {  // a planned scene's courier, headsman, bard...: "Skyrim.esm:1065F0"
        const auto colon = req.baseForm.rfind(':');
        auto* dh = RE::TESDataHandler::GetSingleton();
        if (colon != std::string::npos && dh)
            if (auto* f = dh->LookupForm(static_cast<RE::FormID>(std::strtoul(req.baseForm.c_str() + colon + 1, nullptr, 16)), req.baseForm.substr(0, colon)))
                base = f->IsBoundObject() ? static_cast<RE::TESBoundObject*>(f) : nullptr;
    }
    if (!base && req.corpse) base = vampires::CorpseBase(req.race, req.female);  // a stranger bled white: a commoner's body
    if (!base) base = camps::SpawnBaseFor(req.outfitKey);  // never met: the outfit's own leveled list (forms.json)
    // An outfit without one (the holds, the clans, the guilds): as in the camps. A hired job's customer never came otherwise
    // (a player's log, 2027-01-01). Whoever comes to fight is not sent as a timid citizen.
    const bool stranger = !base && !req.corpse && (base = camps::StrangerFor(req)) != nullptr;
    if (stranger && req.hostile && base == townsfolk::Citizen(req.race, req.female)) base = nullptr;
    const auto body = bodies::Take(req, base, at);
    auto* actor = body.actor;
    if (!actor) {
        if (!at || !base) spdlog::info("spawn: skipped {} ({}): no actor base yet", req.displayName, req.outfitKey);
        else spdlog::warn("spawn: PlaceObjectAtMe failed for {:08X}", req.gameBase);
        return nullptr;
    }
    if (inView) *inView = body.inView;
    if (stranger) camps::Settle(actor, req, body.fresh);
    if (!req.displayName.empty()) othernames::Give(actor, req.displayName);
    if (req.person != gb::kNoPerson && !req.corpse)  // his real level, skills, race and sex, before ours are added
        ReportStats(actor, req.person, req.baseEditorId.empty());  // a beast form's race is not his
    if (req.role == "planned") {  // a planned hunt (hunts.cpp): its side, a Briarheart's heart, a body laid out
        hunts::Register(req.planned, req.side, req.corpse, req.person != gb::kNoPerson && !req.corpse, actor);
        if (!req.ability.empty()) {
            if (auto* spell = RE::TESForm::LookupByEditorID<RE::SpellItem>(req.ability)) actor->AddSpell(spell);
            else spdlog::warn("spawn: ability {} not found", req.ability);
        }
        if (req.corpse) {
            actor->KillImmediate();
            spdlog::info("spawn: {} laid out dead for event {} as {:08X}", req.displayName, req.planned, actor->GetFormID());
            return nullptr;  // the dead are not anyone's ref to follow
        }
    }
    // His fights with the player left their mark: strength up or down, and the injuries he carries.
    if (auto* av = actor->AsActorValueOwner()) {
        auto mod = [&](RE::ActorValue v, float by) { av->SetActorValue(v, std::max(0.0f, av->GetBaseActorValue(v) + by)); };
        const float health = av->GetBaseActorValue(RE::ActorValue::kHealth);
        mod(RE::ActorValue::kHealth, health * 0.1f * static_cast<float>(req.might));
        for (auto skill : { RE::ActorValue::kOneHanded, RE::ActorValue::kTwoHanded, RE::ActorValue::kArchery, RE::ActorValue::kBlock })
            mod(skill, 5.0f * static_cast<float>(req.might));
        if (req.injuries & gb::ILimp) mod(RE::ActorValue::kSpeedMult, -20);
        if (req.injuries & gb::IMaimedHand) { mod(RE::ActorValue::kOneHanded, -10); mod(RE::ActorValue::kTwoHanded, -10); }
        if (req.injuries & gb::IOneEye) mod(RE::ActorValue::kArchery, -15);
    }
    ApplyGrowth(actor, req.growth);  // what he learned in the world since it began (world_levels.cpp)
    // A joint crew of allied outfits: in each other's factions too, so they don't fall on each other.
    // (Unverified in game: whether AddToFaction on a freshly placed actor settles their aggression at once.)
    for (const auto& edid : req.bandFactions) {
        if (auto* f = RE::TESForm::LookupByEditorID<RE::TESFaction>(edid)) actor->AddToFaction(f, 0);
        else spdlog::warn("spawn: band faction {} not found", edid);
    }
    recruit::Dress(actor, req);  // a new outfit's factions and look; the beast blood (before his gear, which it would undo)
    kit::Equip(actor, req);  // his fighting style and heirloom (kit.cpp)
    gear::Apply(actor, req.gear);  // his tier, his spoils, the player's things he wears
    traits::Apply(actor, req.traits);  // what his life made of him (traits.cpp)
    secondwind::Watch(actor, req);  // his rally when half beaten (secondwind.cpp)
    if (req.outlaw) camps::MakeOutlaw(actor, req.outfitKey);  // no bounty for killing an outlaw
    spdlog::info("spawn: {} ({}, hate {}) as {:08X}", req.displayName, req.outfitKey, gb::toString(req.hate), actor->GetFormID());
    vampires::Dress(actor, req);    // a vampire's look and powers, or a body laid out dead
    planned::NoteSpawn(req, actor);  // an actor of a planned event: watched by planned.cpp
    nightcrimes::OnSpawned(actor, req);  // a raised thrall shows risen; a planned scene's men are watched
    if (S().sim) S().sim->onSpawned(req.requestId, actor->GetFormID());
    raids::OnSpawned(actor, req);  // a raider or defender of a live raid: watched by raids.cpp
    return actor;
}

// ---- skills and levels (core world_levels.cpp) ------------------------------------------------------------------------

// The sim's Skill i is ActorValue 6 + i (One-Handed .. Enchanting, the game's own order).
static_assert(static_cast<int>(RE::ActorValue::kOneHanded) == 6 && static_cast<int>(RE::ActorValue::kEnchanting) == 23);

void ApplyGrowth(RE::Actor* actor, const gb::Growth& g) {
    auto* av = actor ? actor->AsActorValueOwner() : nullptr;
    if (!av || !g.any()) return;
    for (std::size_t i = 0; i < gb::kSkillCount; ++i) {
        if (g.skills[i] <= 0) continue;
        const auto v = static_cast<RE::ActorValue>(6 + static_cast<int>(i));
        const float base = av->GetBaseActorValue(v);
        av->SetActorValue(v, std::max(base, std::min(100.0f, base + static_cast<float>(g.skills[i]))));  // never past 100, never weaker
    }
    auto add = [&](RE::ActorValue v, int by) { if (by > 0) av->SetActorValue(v, av->GetBaseActorValue(v) + static_cast<float>(by)); };
    add(RE::ActorValue::kHealth, g.health);
    add(RE::ActorValue::kMagicka, g.magicka);
    add(RE::ActorValue::kStamina, g.stamina);
    spdlog::info("levels: {:08X} at level {} (+{} health, +{} magicka, +{} stamina)", actor->GetFormID(), g.level, g.health, g.magicka, g.stamina);
}

// His actor's own level and skills as the game made it: where the sim says he started (world_levels.cpp). Called before
// might, injuries, traits and growth are added; a kept body (bodies.cpp) reports its skills as it was made.
// (Unverified in game: an autocalc NPC's skills straight after PlaceObjectAtMe; all 0 means only the level is used.)
void ReportStats(RE::Actor* actor, gb::PersonId person, bool ownBody) {
    auto* av = actor ? actor->AsActorValueOwner() : nullptr;
    if (!av || !S().sim) return;
    gb::ActorStats st;
    st.level = actor->GetLevel();
    if (ownBody && !actor->HasKeywordString("ActorTypeDragon")) {
        st.bodyKnown = KnownRace(actor, st.race);
        if (auto* npc = actor->GetActorBase()) st.female = npc->IsFemale();
    }
    for (std::size_t i = 0; i < gb::kSkillCount; ++i) {
        const auto skill = static_cast<RE::ActorValue>(6 + static_cast<int>(i));
        float made = 0;  // a kept body (bodies.cpp) carries what we added: read it as it was made
        st.skills[i] = static_cast<int>(bodies::Made(actor, skill, made) ? made : av->GetBaseActorValue(skill));
    }
    S().sim->actorStatsSeen(person, person ? 0 : actor->GetFormID(), st);
}

namespace {
int SchoolOf(const RE::MagicItem* m) {
    if (!m) return -1;
    const int av = static_cast<int>(m->GetAssociatedSkill());
    return av >= static_cast<int>(RE::ActorValue::kAlteration) && av <= static_cast<int>(RE::ActorValue::kRestoration) ? av - 6 : -1;
}
}  // namespace

// What he wears and carries, for the sim to train the right skills: his body armour's weight, a shield, the weapon or
// spell in his right hand, the schools of the spells he knows. (Unverified in game: worn state right after an equip.)
void ReportEquipment(RE::Actor* actor) {
    if (!actor || !S().sim || actor->IsDead()) return;
    gb::EquipSeen e;
    const auto* body = actor->GetWornArmor(RE::BGSBipedObjectForm::BipedObjectSlot::kBody);
    if (!body) e.armor = gb::ArmorWeight::Clothes;
    else switch (body->GetArmorType()) {
        case RE::BIPED_MODEL::ArmorType::kHeavyArmor: e.armor = gb::ArmorWeight::Heavy; break;
        case RE::BIPED_MODEL::ArmorType::kLightArmor: e.armor = gb::ArmorWeight::Light; break;
        default: e.armor = gb::ArmorWeight::Clothes; break;
        }
    const auto* left = actor->GetEquippedObject(true);
    e.shield = left && left->Is(RE::FormType::Armor) ? 1 : 0;
    using W = RE::WEAPON_TYPE;
    if (const auto* right = actor->GetEquippedObject(false)) {
        if (const auto* w = right->As<RE::TESObjectWEAP>()) {
            switch (w->GetWeaponType()) {
            case W::kOneHandSword: case W::kOneHandDagger: case W::kOneHandAxe: case W::kOneHandMace: e.weapon = static_cast<int>(gb::Skill::OneHanded); break;
            case W::kTwoHandSword: case W::kTwoHandAxe: e.weapon = static_cast<int>(gb::Skill::TwoHanded); break;
            case W::kBow: case W::kCrossbow: e.weapon = static_cast<int>(gb::Skill::Archery); break;
            default: break;
            }
        } else if (const auto* sp = right->As<RE::SpellItem>()) {
            e.weapon = SchoolOf(sp);
        }
    }
    auto school = [&](const RE::SpellItem* sp) {
        if (sp && sp->GetSpellType() == RE::MagicSystem::SpellType::kSpell)
            if (const int s = SchoolOf(sp); s >= 0 && std::ranges::find(e.schools, s) == e.schools.end()) e.schools.push_back(s);
    };
    if (const auto* base = actor->GetActorBase(); base && base->actorEffects)
        for (std::uint32_t i = 0; i < base->actorEffects->numSpells; ++i) school(base->actorEffects->spells[i]);
    for (const auto* sp : actor->GetActorRuntimeData().addedSpells) school(sp);
    S().sim->equipmentSeen(actor->GetFormID(), e);
}

// He got to the player: on his side, at his throat, or at his follower's; his patron's help comes now.
void Engage(RE::Actor* actor, const gb::SpawnRequest& req) {
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (!actor || actor->IsDead() || !player) return;
    ReportEquipment(actor);  // dressed by now: what he carries is what trains (world_levels.cpp)
    if (req.ally) favors::MakeAlly(actor);
    else if (req.aid) favors::JoinAid(actor, true);
    // He came for a follower: go for him. A follower who wants him dead goes for him too.
    // (Unverified in game: StartCombat may need a frame or two to stick.)
    if (auto* target = req.targetRef ? RE::TESForm::LookupByID<RE::Actor>(req.targetRef) : nullptr; target && !target->IsDead()) actor->StartCombat(target);
    else if (req.hostile && !req.ally && !req.aid && !actor->IsInCombat()) actor->StartCombat(player);
    if (auto* avenger = req.avengerRef ? RE::TESForm::LookupByID<RE::Actor>(req.avengerRef) : nullptr; avenger && !avenger->IsDead()) avenger->StartCombat(actor);
    if (!req.blessing.empty()) {
        ActFor(actor, req.blessing);
        if (!req.blessingText.empty()) ui::Notice("blessing", req.blessingText);
    }
    if (!req.rescue.empty()) g_rescues.push_back({ actor->GetHandle(), req.rescue, req.rescueText });
    if (req.titleCard) ui::WatchTitle(actor);  // his title card when he comes into view
}

namespace {

class SkyrimGame final : public gb::GameApi {
public:
    void notify(const std::string& text) override { ui::Notice(text, gb::Notice::Normal); }
    void notice(const std::string& text, gb::Notice level) override { ui::Notice(text, level); }  // rate-limited, filtered (ui.cpp)
    void notice(const gb::NoticeMsg& m) override { ui::Notice(m); }

    // A witness reached the guards: add to that hold's bounty. The hold's crime faction comes from its outfit in
    // outfits.json (hold_* outfits list their crime faction first).
    void addBounty(const std::string& hold, int gold, bool violent) override {
        for (const auto& def : S().data.outfits) {
            const auto& o = def.outfit;
            if (o.key.rfind("hold_", 0) != 0 || o.holds.size() != 1 || o.holds[0] != hold || o.gameFactions.empty()) continue;
            if (auto* f = RE::TESForm::LookupByEditorID<RE::TESFaction>(o.gameFactions[0])) {
                f->ModCrimeGold(gold, violent);
                spdlog::info("bounty: +{} in {} ({})", gold, hold, o.gameFactions[0]);
            }
            return;
        }
    }

    void setDisplayName(std::uint32_t gameRef, const std::string& name) override {
        if (auto* a = RE::TESForm::LookupByID<RE::Actor>(gameRef)) othernames::Give(a, name);
    }

    std::optional<gb::MindNow> mindNow(std::uint32_t gameRef, std::uint32_t gameBase) override {
        auto* a = RE::TESForm::LookupByID<RE::Actor>(gameRef);
        if (!a || (gameBase && SpawnBaseOf(a) != gameBase)) return std::nullopt;
        return people::MindNow(a);
    }

    std::string nameGiven(std::uint32_t gameRef) override { return othernames::NameOf(RE::TESForm::LookupByID<RE::Actor>(gameRef)); }

    // Only the funeral's mourners (already gathered in the hall) and backends without travel still come this way;
    // everyone the sim sends to the player goes through approach() (travel.cpp).
    void spawnNear(const gb::SpawnRequest& req, float minDist, float maxDist) override {
        auto* player = RE::PlayerCharacter::GetSingleton();
        if (!player) return;
        bool inView = false;
        auto* actor = Create(req, player, &inView);
        if (!actor) return;
        if (inView) {  // his own body, already near: he walks over from there
            Engage(actor, req);
            return;
        }
        // Out of sight, behind the player; a planned scene (a speech, a brawl) plays ahead of him, where he will see it.
        const float angle = player->GetAngleZ() + (req.scene.empty() ? RE::NI_PI : 0.0f) + (static_cast<float>(std::rand() % 1000) / 1000.0f - 0.5f) * 1.6f;
        const float dist = (minDist + (maxDist - minDist) * static_cast<float>(std::rand() % 1000) / 1000.0f) * 70.0f;  // metres -> units
        auto pos = player->GetPosition();
        pos.x += std::sin(angle) * dist;
        pos.y += std::cos(angle) * dist;
        if (!ground::Indoors(player)) pos = ground::Under(pos);
        else pos = ground::Inside(player, angle, dist).value_or(player->GetPosition());  // this side of the walls
        actor->SetPosition(pos, true);
        Engage(actor, req);
    }

    void approach(const gb::SpawnRequest& req, const gb::Approach& how) override { travel::Approach(req, how); }

    void courierGold(int amount) override { letters::GiveGold(amount); }

    void log(const std::string& line) override { spdlog::info("sim: {}", line); }

    bool locationCleared(const std::string& form) override {
        const auto sep = form.find_last_of(":|");
        auto* loc = sep == std::string::npos ? nullptr : look::Up<RE::BGSLocation>(static_cast<RE::FormID>(std::strtoul(form.c_str() + sep + 1, nullptr, 16)), form.substr(0, sep));
        return loc && loc->IsCleared();
    }

    // Skyrim.esm (read from the records, 2026-12-30): each of the eight forts has three persistent markers its people hang on,
    // told apart by their LocRefType. Monster starts enabled, the armies' two disabled; the civil war's quests switch them.
    std::string fortHeldBy(const std::string& form) override {
        const auto sep = form.find_last_of(":|");
        auto* loc = sep == std::string::npos ? nullptr : look::Up<RE::BGSLocation>(static_cast<RE::FormID>(std::strtoul(form.c_str() + sep + 1, nullptr, 16)), form.substr(0, sep));
        if (!loc) return {};
        std::string who;
        for (const auto& sr : loc->specialRefs) {
            const RE::FormID type = sr.type ? sr.type->GetFormID() : 0;
            const char* one = type == 0x01C4F6 ? "legion" : type == 0x01C4F7 ? "stormcloaks" : type == 0x0D5F07 ? "others" : nullptr;
            if (!one) continue;
            const auto* marker = RE::TESForm::LookupByID<RE::TESObjectREFR>(sr.refData.refID);
            if (!marker || marker->IsDisabled()) continue;
            if (who.empty() || who == "others") who = one;  // an army there counts for more than who was there before
        }
        return who;
    }

    void giveGold(int amount) override {
        auto* player = RE::PlayerCharacter::GetSingleton();
        auto* gold = RE::TESForm::LookupByID<RE::TESBoundObject>(0xF);  // Gold001
        if (player && gold && amount > 0) player->AddObjectToContainer(gold, nullptr, amount, nullptr);
    }

    // A Power steps in. Every form is looked up by editor ID (checked against the masters with tools/list_records.py);
    // a missing one is logged and skipped, never guessed.
    void intervene(const gb::Intervention& iv) override {
        auto* player = RE::PlayerCharacter::GetSingleton();
        if (!player) return;
        if (const auto semi = iv.action.find(';'); semi != std::string::npos) {  // several effects at once
            std::size_t start = 0;
            for (auto at = semi; ; at = iv.action.find(';', start)) {
                intervene({ iv.power, iv.action.substr(start, at == std::string::npos ? std::string::npos : at - start), iv.text });
                if (at == std::string::npos) break;
                start = at + 1;
            }
            return;
        }
        const auto colon = iv.action.find(':');
        const std::string verb = iv.action.substr(0, colon);
        std::string arg = colon == std::string::npos ? std::string{} : iv.action.substr(colon + 1);
        auto avOf = [](const std::string& n) {
            return n == "Magicka" ? RE::ActorValue::kMagicka : n == "Stamina" ? RE::ActorValue::kStamina : RE::ActorValue::kHealth;
        };
        auto* av = player->AsActorValueOwner();
        if (verb == "heal") {
            av->RestoreActorValue(RE::ActorValue::kHealth, av->GetPermanentActorValue(RE::ActorValue::kHealth));
        } else if (verb == "restore") {
            av->RestoreActorValue(avOf(arg), av->GetPermanentActorValue(avOf(arg)));
        } else if (verb == "drain") {
            av->DamageActorValue(avOf(arg), av->GetActorValue(avOf(arg)) * 0.9f);
        } else if (verb == "spell") {
            const bool atEnemies = arg.ends_with("@enemies");
            if (atEnemies) arg.resize(arg.size() - 8);
            auto* spell = RE::TESForm::LookupByEditorID<RE::SpellItem>(arg);
            auto* caster = player->GetMagicCaster(RE::MagicSystem::CastingSource::kInstant);
            if (!spell || !caster) {
                spdlog::warn("intervene: spell {} not found ({})", arg, iv.power);
                return;
            }
            if (!atEnemies) {
                caster->CastSpellImmediate(spell, false, player, 1.0f, false, 0.0f, player);
            } else if (auto* lists = RE::ProcessLists::GetSingleton()) {
                int hit = 0;
                for (auto& handle : lists->highActorHandles) {
                    auto actor = handle.get();
                    if (!actor || actor.get() == player || actor->IsDead() || !actor->IsHostileToActor(player)) continue;
                    if (actor->GetPosition().GetDistance(player->GetPosition()) > 2500.0f) continue;  // ~35 m
                    caster->CastSpellImmediate(spell, false, actor.get(), 1.0f, false, 0.0f, player);
                    ++hit;
                }
                spdlog::info("intervene: {} on {} enemies", arg, hit);
            }
        } else if (verb == "learn") {
            // Hermaeus Mora's gift, the inverse of forget: half a level's progress in N skills (never a whole level).
            static constexpr const char* kNames[] = { "One-Handed", "Two-Handed", "Archery", "Block", "Smithing", "Heavy Armor",
                                                      "Light Armor", "Pickpocket", "Lockpicking", "Sneak", "Alchemy", "Speech",
                                                      "Alteration", "Conjuration", "Destruction", "Illusion", "Restoration", "Enchanting" };
            auto* skills = player->GetPlayerRuntimeData().skills;
            if (!skills || !skills->data) return;
            std::vector<std::size_t> open;
            for (std::size_t i = 0; i < std::size(kNames); ++i)
                if (skills->data->skills[i].levelThreshold > 0 && skills->data->skills[i].xp < skills->data->skills[i].levelThreshold * 0.99f) open.push_back(i);
            std::ranges::shuffle(open, std::mt19937{ std::random_device{}() });
            const std::size_t n = std::min<std::size_t>(open.size(), arg.empty() ? 5 : static_cast<std::size_t>(std::max(1, std::atoi(arg.c_str()))));
            std::string learned;
            for (std::size_t k = 0; k < n; ++k) {
                auto& sk = skills->data->skills[open[k]];
                sk.xp = std::min(sk.xp + sk.levelThreshold * 0.5f, sk.levelThreshold * 0.99f);
                learned += (k ? ", " : "") + std::string{ kNames[open[k]] };
            }
            if (!learned.empty()) ui::Notice("learned", std::format("Learned: {}", learned));
        } else if (verb == "allies") {
            // "allies:<NPC>:<n>:<seconds>": creatures that fight beside the player for a while, then fade.
            const auto p = SplitArgs(arg);
            auto* base = p.empty() ? nullptr : RE::TESForm::LookupByEditorID<RE::TESNPC>(p[0]);
            auto* playerFaction = RE::TESForm::LookupByID<RE::TESFaction>(0x00000DB1);
            if (!base || !playerFaction) {
                spdlog::warn("intervene: allies {} not found", arg);
                return;
            }
            const int n = p.size() > 1 ? std::clamp(std::atoi(p[1].c_str()), 1, 8) : 1;
            const float secs = p.size() > 2 ? static_cast<float>(std::atof(p[2].c_str())) : 60.0f;
            for (int i = 0; i < n; ++i) {
                auto placed = player->PlaceObjectAtMe(base, false);
                auto* a = placed ? placed->As<RE::Actor>() : nullptr;
                if (!a) continue;
                a->AddToFaction(playerFaction, 0);
                const float ang = player->GetAngleZ() + 6.2832f * static_cast<float>(i) / static_cast<float>(n);
                RE::NiPoint3 pos = player->GetPosition();
                pos.x += 220.0f * std::sin(ang);
                pos.y += 220.0f * std::cos(ang);
                a->SetPosition(pos, true);
                Later(secs, [h = a->GetHandle()] {
                    if (auto x = h.get()) {
                        removal::Take(x);
                    }
                });
            }
        } else if (verb == "ash") {
            // Meridia: every undead within the radius burns to ash at once (essential and protected ones are spared).
            const float radius = arg.empty() ? 2500.0f : static_cast<float>(std::atof(arg.c_str()));
            auto* ashPile = RE::TESForm::LookupByEditorID("DefaultAshPile1");
            int burned = 0;
            if (auto* lists = RE::ProcessLists::GetSingleton())
                for (auto& handle : lists->highActorHandles) {
                    auto a = handle.get();
                    if (!a || a->IsDead() || a->IsPlayerTeammate() || a->IsEssential() || a->IsProtected() || !a->HasKeywordString("ActorTypeUndead")) continue;
                    if (a->GetPosition().GetDistance(player->GetPosition()) > radius) continue;
                    a->KillImmediate();
                    CallPapyrus(a.get(), "Actor", "SetCriticalStage", 3);  // CritStage_DisintegrateStart
                    if (ashPile) CallPapyrus(a.get(), "Actor", "AttachAshPile", ashPile);
                    Later(1.5f, [h = a->GetHandle()] {
                        if (auto x = h.get()) CallPapyrus(x.get(), "Actor", "SetCriticalStage", 4);  // CritStage_DisintegrateEnd
                    });
                    ++burned;
                }
            spdlog::info("intervene: ash burned {} undead", burned);
        } else if (verb == "romance") {
            // Mara: the person the player is courting warms to him (Confidant, enough for the marriage talk).
            auto* topics = RE::MenuTopicManager::GetSingleton();
            auto speaker = topics ? topics->speaker.get() : nullptr;
            auto* npc = speaker ? speaker->As<RE::Actor>() : nullptr;
            if (!npc) return;
            if (auto* rel = RE::BGSRelationship::GetRelationship(npc->GetActorBase(), player->GetActorBase());
                rel && static_cast<int>(rel->level.get()) <= static_cast<int>(RE::BGSRelationship::RELATIONSHIP_LEVEL::kConfidant))
                return;  // already close
            CallPapyrus(npc, "Actor", "SetRelationshipRank", static_cast<RE::Actor*>(player), 2);
        } else if (verb == "size") {
            Resize(player, arg);
        } else if (verb == "av") {
            // "av:<ActorValue>:<delta>:<seconds>" (SpeedMult...): changed for a while, then put back.
            const auto p = SplitArgs(arg);
            const RE::ActorValue which = p.empty() ? RE::ActorValue::kNone : RE::ActorValueList::LookupActorValueByName(p[0].c_str());
            if (which == RE::ActorValue::kNone) return;
            const float delta = p.size() > 1 ? static_cast<float>(std::atof(p[1].c_str())) : 0.0f;
            const float secs = p.size() > 2 ? static_cast<float>(std::atof(p[2].c_str())) : 60.0f;
            auto nudge = [](RE::Actor* a) {  // speed changes only apply once the carry weight is recalculated
                a->AsActorValueOwner()->ModActorValue(RE::ACTOR_VALUE_MODIFIER::kPermanent, RE::ActorValue::kCarryWeight, 0.1f);
                a->AsActorValueOwner()->ModActorValue(RE::ACTOR_VALUE_MODIFIER::kPermanent, RE::ActorValue::kCarryWeight, -0.1f);
            };
            av->ModActorValue(RE::ACTOR_VALUE_MODIFIER::kPermanent, which, delta);
            nudge(player);
            Later(secs, [which, delta, nudge] {
                if (auto* pc = RE::PlayerCharacter::GetSingleton()) {
                    pc->AsActorValueOwner()->ModActorValue(RE::ACTOR_VALUE_MODIFIER::kPermanent, which, -delta);
                    nudge(pc);
                }
            });
        } else if (verb == "rain") {
            // "rain:<item>:<n>": things fall out of the sky around the player.
            const auto p = SplitArgs(arg);
            auto* obj = p.empty() ? nullptr : RE::TESForm::LookupByEditorID<RE::TESBoundObject>(p[0]);
            if (!obj) return;
            const int n = p.size() > 1 ? std::clamp(std::atoi(p[1].c_str()), 1, 40) : 10;
            std::mt19937 rng{ std::random_device{}() };
            std::uniform_real_distribution<float> off(-250.0f, 250.0f), up(350.0f, 700.0f);
            for (int i = 0; i < n; ++i)
                if (auto placed = player->PlaceObjectAtMe(obj, false)) {
                    RE::NiPoint3 pos = player->GetPosition();
                    pos.x += off(rng);
                    pos.y += off(rng);
                    pos.z += up(rng);
                    placed->SetPosition(pos);
                }
        } else if (verb == "unlock") {
            // Nocturnal opens the lock he is picking, and the lockpicking screen goes away.
            auto ref = events::LastLock().get();
            if (!ref || !ref->IsLocked()) return;
            if (auto* lock = ref->GetLock()) lock->SetLocked(false);
            if (auto* q = RE::UIMessageQueue::GetSingleton()) q->AddMessage(RE::LockpickingMenu::MENU_NAME, RE::UI_MESSAGE_TYPE::kHide, nullptr);
        } else if (verb == "relock") {
            auto ref = events::LastLock().get();
            if (!ref || ref->IsLocked()) return;
            if (auto* lock = ref->GetLock()) lock->SetLocked(true);
        } else if (verb == "loot") {
            // More in the chest. The container screen is usually already open and won't refresh, so the coin
            // goes straight to the player's purse (the text says it was found in there).
            auto* gold = RE::TESForm::LookupByID<RE::TESBoundObject>(0x0000000F);
            const int n = arg.empty() ? 100 : std::max(1, std::atoi(arg.c_str()));
            if (gold) player->AddObjectToContainer(gold, nullptr, n, nullptr);
            ui::Notice(std::format("{} gold added", n), gb::Notice::Prompt);
        } else if (verb == "unloot") {
            // The most valuable thing he just took from that container, gone. Quest items are never touched.
            const auto loot = events::RecentLoot();
            RE::TESBoundObject* best = nullptr;
            std::int32_t count = 0;
            auto inv = player->GetInventory();
            for (const auto& l : loot) {
                auto* obj = RE::TESForm::LookupByID<RE::TESBoundObject>(l.item);
                if (!obj) continue;
                auto it = inv.find(obj);
                if (it == inv.end() || it->second.first <= 0 || (it->second.second && it->second.second->IsQuestObject())) continue;
                if (!best || obj->GetGoldValue() * l.count > best->GetGoldValue() * count) {
                    best = obj;
                    count = std::min(l.count, it->second.first);
                }
            }
            if (!best) return;
            player->RemoveItem(best, count, RE::ITEM_REMOVE_REASON::kRemove, nullptr, nullptr);
            ui::Notice(std::format("{} removed", best->GetName()), gb::Notice::Prompt);
        } else if (verb == "forget") {
            // Progress toward the next level in N skills, gone (levels themselves stay).
            static constexpr const char* kSkillNames[] = { "One-Handed", "Two-Handed", "Archery", "Block", "Smithing", "Heavy Armor",
                                                           "Light Armor", "Pickpocket", "Lockpicking", "Sneak", "Alchemy", "Speech",
                                                           "Alteration", "Conjuration", "Destruction", "Illusion", "Restoration", "Enchanting" };
            auto* skills = player->GetPlayerRuntimeData().skills;
            if (!skills || !skills->data) return;
            std::vector<std::size_t> learning;
            for (std::size_t i = 0; i < std::size(kSkillNames); ++i)
                if (skills->data->skills[i].xp > 0) learning.push_back(i);
            std::ranges::shuffle(learning, std::mt19937{ std::random_device{}() });
            const std::size_t n = std::min<std::size_t>(learning.size(), arg.empty() ? 5 : static_cast<std::size_t>(std::max(1, std::atoi(arg.c_str()))));
            std::string lost;
            for (std::size_t k = 0; k < n; ++k) {
                skills->data->skills[learning[k]].xp = 0;
                lost += (k ? ", " : "") + std::string{ kSkillNames[learning[k]] };
            }
            if (!lost.empty()) ui::Notice("learned", std::format("Forgotten: {}", lost));
        } else if (verb == "weather") {
            if (auto* w = RE::TESForm::LookupByEditorID<RE::TESWeather>(arg); w && RE::Sky::GetSingleton()) RE::Sky::GetSingleton()->SetWeather(w, false, true);
            else spdlog::warn("intervene: weather {} not found", arg);
        } else if (verb == "gold") {
            auto* gold = RE::TESForm::LookupByID<RE::TESBoundObject>(0x0000000F);
            const int n = std::atoi(arg.c_str());
            if (gold && n > 0) player->AddObjectToContainer(gold, nullptr, n, nullptr);
            if (gold && n < 0) player->RemoveItem(gold, std::min(-n, player->GetGoldAmount()), RE::ITEM_REMOVE_REASON::kRemove, nullptr, nullptr);
        } else if (verb == "item" || verb == "spawn") {
            const auto c2 = arg.find(':');
            const std::string id = arg.substr(0, c2);
            const int n = c2 == std::string::npos ? 1 : std::max(1, std::atoi(arg.c_str() + c2 + 1));
            auto* form = RE::TESForm::LookupByEditorID<RE::TESBoundObject>(id);
            if (!form) {
                spdlog::warn("intervene: {} {} not found ({})", verb, id, iv.power);
                return;
            }
            if (verb == "item") {
                player->AddObjectToContainer(form, nullptr, n, nullptr);
            } else {
                for (int k = 0; k < n; ++k) {
                    auto placed = player->PlaceObjectAtMe(form, false);
                    if (!placed) continue;
                    const float angle = player->GetAngleZ() + static_cast<float>(k) * 2.1f;  // around the player, a few metres out
                    auto pos = player->GetPosition();
                    pos.x += std::sin(angle) * 500.0f;
                    pos.y += std::cos(angle) * 500.0f;
                    if (auto* a = placed->As<RE::Actor>()) a->SetPosition(pos, true);
                    else placed->SetPosition(pos);
                }
            }
        } else {
            spdlog::warn("intervene: unknown action '{}' ({})", iv.action, iv.power);
            return;
        }
        spdlog::info("intervene: {} did {}", iv.power, iv.action);
    }
    void xrayLogged(const std::string& text) override { xray::AppendLog(text); }
    // Wipe-out aftermath. Globals keep their editor IDs at runtime and are saved in the game's own save.
    void setGlobal(const std::string& editorId, float value) override {
        auto* g = RE::TESForm::LookupByEditorID<RE::TESGlobal>(editorId);
        if (!g) {
            spdlog::warn("global: {} not found", editorId);
            return;
        }
        spdlog::info("global: {} {} -> {}", editorId, g->value, value);
        g->value = value;
    }
    void giveItems(std::uint32_t gameRef, const std::vector<gb::HeldItem>& items) override { defeat::GiveItems(gameRef, items); }
};

}  // namespace

std::unique_ptr<gb::GameApi> MakeGameApi() { return std::make_unique<SkyrimGame>(); }

// Favoured NPCs whose patron will step in once the player has them nearly beaten. Called by the ticker.
void TickRescues() {
    const auto now = std::chrono::steady_clock::now();
    std::vector<Timed> due;
    std::erase_if(g_timed, [&](Timed& t) {
        if (t.at > now) return false;
        due.push_back(std::move(t));
        return true;
    });
    for (auto& t : due) t.run();
    std::erase_if(g_rescues, [](const Rescue& r) {
        auto a = r.actor.get();
        if (!a || a->IsDead() || !a->Is3DLoaded()) return true;  // gone: the chance passed
        auto* av = a->AsActorValueOwner();
        const float maxHealth = av->GetPermanentActorValue(RE::ActorValue::kHealth);
        if (maxHealth <= 0 || av->GetActorValue(RE::ActorValue::kHealth) / maxHealth >= 0.25f) return false;
        ActFor(a.get(), r.action);
        if (!r.text.empty()) ui::Notice("blessing", r.text);
        return true;
    });
}

}  // namespace grudge::people
