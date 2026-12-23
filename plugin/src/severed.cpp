// Heads and limbs cut off: what the game's bodies have lost, for the simulation (World::bodySevered) and for a man on his
// knees (mercy.cpp).
//
//   * Next-Gen Decapitations and Dismembering Framework (Seb263): asked through the script functions they publish for other
//     mods (NGDecapitations.IsDecapitated, DismemberingFramework.IsDismembered / IsDismemberedNode). The answers come back
//     a moment later on the VM's thread, so Of() returns what is known so far and asks again.
//   * Skyrim's own beheadings: the body's ExtraDismemberedLimbs.
//   * Any other mod: a head, forearm, hand or calf bone shrunk to nothing.
//
// Heads can come off in the killing blow, moments after it, or on the corpse, so the fresh bodies are looked at again for
// as long as the sim wants them (World::bodiesToCheck: a few at most). Neither mod is needed.
#include "state.h"

#include "RE/E/ExtraDismemberedLimbs.h"

#include <unordered_map>

namespace grudge::severed {
namespace {

constexpr auto kForget = 10s;  // not asked about for this long: forget him (a temporary FormID may be given to someone else)
constexpr float kGone = 0.02f;
constexpr std::uint32_t kSomething = 1u << 31;  // Dismembering Framework: he has lost something; ask which

struct Known {
    std::uint32_t lost = 0;
    std::chrono::steady_clock::time_point asked{};
};
std::mutex g_mx;  // the answers come on the VM's thread
std::unordered_map<RE::FormID, Known> g_known;
bool g_ngd = false, g_df = false;

struct Part {
    const char* node;
    std::uint32_t lost;
};
constexpr Part kParts[] = {
    { "NPC Neck [Neck]", gb::LostHead },     { "NPC Head [Head]", gb::LostHead },     { "NPC L Forearm [LLar]", gb::LostArm }, { "NPC R Forearm [RLar]", gb::LostArm },
    { "NPC L Hand [LHnd]", gb::LostArm },    { "NPC R Hand [RHnd]", gb::LostArm },    { "NPC L Calf [LClf]", gb::LostLeg },    { "NPC R Calf [RClf]", gb::LostLeg },
};

class Answer final : public RE::BSScript::IStackCallbackFunctor {
public:
    Answer(RE::FormID who, std::uint32_t lost) : who_(who), lost_(lost) {}
    void operator()(RE::BSScript::Variable result) override {
        if (!result.IsBool() || !result.GetBool()) return;
        std::lock_guard lock(g_mx);
        if (auto it = g_known.find(who_); it != g_known.end()) it->second.lost |= lost_;  // forgotten meanwhile: too late
    }
    void SetObject(const RE::BSTSmartPointer<RE::BSScript::Object>&) override {}

private:
    RE::FormID who_;
    std::uint32_t lost_;
};

void Ask(const char* cls, const char* fn, RE::Actor* a, std::uint32_t lost, const char* node = nullptr) {
    auto* vm = RE::BSScript::Internal::VirtualMachine::GetSingleton();
    if (!vm) return;
    std::unique_ptr<RE::BSScript::IFunctionArguments> args;
    if (node) args.reset(RE::MakeFunctionArguments(static_cast<RE::Actor*>(a), RE::BSFixedString(node)));
    else args.reset(RE::MakeFunctionArguments(static_cast<RE::Actor*>(a)));
    RE::BSTSmartPointer<RE::BSScript::IStackCallbackFunctor> cb{ new Answer(a->GetFormID(), lost) };
    vm->DispatchStaticCall(cls, fn, args.get(), cb);
}

// What can be seen at once, without asking anyone.
std::uint32_t Look(RE::Actor* a) {
    std::uint32_t lost = 0;
    if (const auto* x = a->extraList.GetByType<RE::ExtraDismemberedLimbs>())
        for (const auto* limb : x->dismemberedLimbs)
            if (limb && limb->limb == RE::BGSBodyPartDefs::LIMB_ENUM::kHead) lost |= gb::LostHead;
    if (auto* root = a->Get3D(false))
        for (const auto& p : kParts)
            if (const auto* n = root->GetObjectByName(p.node); n && n->local.scale < kGone) lost |= p.lost;
    return lost;
}

}  // namespace

void Connect() {
    g_ngd = REX::W32::GetModuleHandleW(L"NextGenDecapitations.dll") != nullptr;
    g_df = REX::W32::GetModuleHandleW(L"DismemberingFramework.dll") != nullptr;
    spdlog::info("severed: Next-Gen Decapitations {}, Dismembering Framework {}", g_ngd ? "found" : "not found", g_df ? "found" : "not found");
}

std::uint32_t Of(RE::Actor* a) {
    if (!a) return 0;
    std::uint32_t known = 0;
    {
        std::lock_guard lock(g_mx);
        const auto now = std::chrono::steady_clock::now();
        std::erase_if(g_known, [&](const auto& kv) { return now - kv.second.asked > kForget; });
        auto& k = g_known[a->GetFormID()];
        k.asked = now;
        k.lost |= Look(a);
        known = k.lost;
    }
    if (g_ngd && !(known & gb::LostHead)) Ask("NGDecapitations", "IsDecapitated", a, gb::LostHead);
    if (g_df) {
        if (!(known & kSomething)) Ask("DismemberingFramework", "IsDismembered", a, kSomething);
        else
            for (const auto& p : kParts)
                if (!(known & p.lost)) Ask("DismemberingFramework", "IsDismemberedNode", a, p.lost, p.node);
    }
    return known & ~kSomething;
}

void Tick() {
    auto& s = S();
    if (!s.sim) return;
    for (const auto ref : s.sim->bodiesToCheck()) {
        auto* a = RE::TESForm::LookupByID<RE::Actor>(ref);
        if (!a || !a->IsDead() || !a->Is3DLoaded()) continue;
        const std::uint32_t lost = Of(a);
        if (!lost) continue;
        static std::pair<RE::FormID, std::uint32_t> told;
        if (told != std::pair{ a->GetFormID(), lost }) {
            told = { a->GetFormID(), lost };
            spdlog::info("severed: {} ({:08X}) lost{}{}{}", a->GetDisplayFullName(), a->GetFormID(), lost & gb::LostHead ? " his head" : "",
                         lost & gb::LostArm ? " an arm" : "", lost & gb::LostLeg ? " a leg" : "");
        }
        s.sim->bodySevered(ref, lost);
    }
}

void Reset() {
    std::lock_guard lock(g_mx);
    g_known.clear();
}

}  // namespace grudge::severed
