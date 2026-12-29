// NPCs Names Distributor (NND, Nexus 73081): it names every nameless man itself and answers for his name everywhere in the
// game, over the display name we set. Without a word between us, one man has two names: his in the game, ours in the menu
// and the letters. So:
//  - a man it named first keeps that name: he becomes one of ours under it (NameOf, asked by the sim as he is made);
//  - a man we named first (someone sent to the player, a captor from a letter) is marked NNDUnique, NND's own keyword for
//    "he has a name already", and it leaves him alone (Give, Loaded).
// The keyword goes on his actor base, so only on one that is his alone: the copy a leveled list makes for each man, or a
// base of our own plugin. On a base he shares with others it would take their names away; he keeps NND's name there.
// NND reads the keyword as his 3D loads, hence before that: right after he is placed, and again from the co-save.
#include "state.h"

#include "gb/names.h"

#include <set>
#include <unordered_map>

#include <Windows.h>

namespace grudge::othernames {
namespace {

// The part of NND's interface used here (github.com/adya/NPCs-Names-Distributor, include/NND_API.h, GPL-3.0), version 1.
enum class Context : std::uint8_t { kInventory = 5, kDialogue = 4, kOther = 8 };

class INames {
public:
    virtual std::string_view GetName(RE::ActorHandle actor, Context context) noexcept = 0;
    virtual std::string_view GetName(RE::Actor* actor, Context context) noexcept = 0;
    virtual void RevealName(RE::ActorHandle actor) noexcept = 0;
    virtual void RevealName(RE::Actor* actor) noexcept = 0;
};

INames* g_names = nullptr;
RE::BGSKeyword* g_unique = nullptr;
std::unordered_map<RE::FormID, std::string> g_its;  // those who took NND's name since the load, and it
std::set<RE::FormID> g_shared;                      // bases already told of in the log

// SPID or NND makes the keyword once the data has loaded, maybe after us: looked for when first needed.
RE::BGSKeyword* Unique() {
    if (!g_unique)
        if (auto* dh = RE::TESDataHandler::GetSingleton())
            for (auto* k : dh->GetFormArray<RE::BGSKeyword>())
                if (k && k->formEditorID == "NNDUnique") {
                    g_unique = k;
                    break;
                }
    return g_unique;
}

// The name NND shows for him now ("" = it leaves him alone), without the title the player may have it add.
std::string Shown(RE::Actor* a) {
    for (const auto c : { Context::kOther, Context::kDialogue, Context::kInventory }) {
        std::string n = gb::plainName(g_names->GetName(a, c), people::RoleOf(a));
        if (!n.empty()) return n;
    }
    return {};
}

bool HisAlone(RE::TESNPC* base) {
    if (base->GetFormID() >= 0xFF000000) return true;
    const auto* file = base->GetFile(0);
    return file && file->GetFilename() == "Grudgeborn.esp";
}

void LeaveAlone(RE::Actor* a, const std::string& name) {
    auto* base = a->GetActorBase();
    auto* key = Unique();
    if (!base || !key || base->HasKeyword(key)) return;
    if (HisAlone(base)) {
        base->AddKeyword(key);
        spdlog::info("names: {} ({:08X}) keeps the name we gave him", name, a->GetFormID());
    } else if (g_shared.insert(base->GetFormID()).second) {
        spdlog::info("names: {} ({:08X}) shares his base {:08X} with others: NPCs Names Distributor names him", name, a->GetFormID(), base->GetFormID());
    }
}

// The display name set on him ("" = none), past NND, which answers for the rest.
std::string SetName(RE::Actor* a) {
    const auto* x = a->extraList.GetByType<RE::ExtraTextDisplayData>();
    return x && x->displayName.c_str() ? x->displayName.c_str() : "";
}

}  // namespace

void Connect() {
    const HMODULE dll = GetModuleHandleW(L"NPCsNamesDistributor.dll");
    if (!dll) return;
    using Get = void* (*)(std::uint8_t version);
    const auto get = reinterpret_cast<Get>(GetProcAddress(dll, "RequestPluginAPI"));
    g_names = get ? static_cast<INames*>(get(0)) : nullptr;  // 0 = version 1, all we need
    spdlog::info("names: NPCs Names Distributor {}", g_names ? "found - its names are used" : "found, but without its interface");
}

std::string NameOf(RE::Actor* a) {
    if (!g_names || !a) return {};
    auto* base = a->GetActorBase();
    auto* key = Unique();
    if (!base || (key && base->HasKeyword(key))) return {};
    g_names->RevealName(a);  // he is about to be known by name; hidden, all it says is "Bandit" or "Stranger"
    std::string n = Shown(a);
    if (n.empty()) return n;
    spdlog::info("names: {:08X} is {}, as NPCs Names Distributor has it", a->GetFormID(), n);
    g_its[a->GetFormID()] = n;
    return gb::utf8(n);  // put right, it isn't what NND shows: Give sets it
}

void Give(RE::Actor* a, const std::string& name) {
    if (!a || name.empty()) return;
    if (const auto it = g_its.find(a->GetFormID()); it != g_its.end()) {
        if (it->second == name) return;  // nothing to set: NND shows it, with his role as the title ("Kharc - Bandit")
        g_its.erase(it);                 // a byname since ("Kharc the Lame"): ours from now on
    }
    a->SetDisplayName(name.c_str(), true);
    if (g_names) LeaveAlone(a, name);
}

bool Answers(RE::Actor* a, const std::string& name) {
    if (!a) return false;
    if (const char* n = a->GetDisplayFullName(); n && name == n) return true;
    return SetName(a) == name || (g_names && Shown(a) == name);
}

void Loaded() {
    if (!g_names || !S().sim) return;
    for (const auto& [ref, name] : S().sim->namedRefs())
        // Keywords aren't saved. By our name on him, not by the ref alone: an old save's temporary ref may be someone else.
        if (auto* a = RE::TESForm::LookupByID<RE::Actor>(ref); a && SetName(a) == name) LeaveAlone(a, name);
}

void Revert() { g_its.clear(); }

}  // namespace grudge::othernames
