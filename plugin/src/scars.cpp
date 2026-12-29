// Procedural Combat Scars (nozarashi001, GPL-3.0) through its API for other plugins: called at runtime only, none of its
// code is here. The header, third_party/CombatScarsAPI/CombatScarsAPI.h, is MIT (that file only). Without the mod, or with a
// version that has no API, everything here does nothing.
//
// Every named person's body for life (bodies.cpp) is kept by Combat Scars: the marks of his fights stay on him, in the
// save, alive or dead, past its usual limit of people. A fight the player sees marks him by itself; what the sim does
// off-screen is added here: each injury he carries for life (a scarred face, an eye lost, a limp, a maimed hand, a broken
// jaw, burns) becomes one healed wound on his body, once. A wound that finds no bare skin (a helmet over the face) is
// tried again the next time he comes.
//
// Kept also means left to us: from 0.9.45 on Combat Scars makes a badly wounded enemy yield or run, but never one who is
// kept. So a nemesis is kept as soon as he is one, in whatever body the game gave him (Tick): how he ends is mercy.cpp's
// to say. Ordinary men stay as Combat Scars has them, and those who gave up are out of a fight (people::GaveUp).
// A body that is removed, or is no longer anyone's, is let go again (Forget): the game uses form ids again, and a
// stranger would come with a dead man's scars.
#include "state.h"

#include "../../third_party/CombatScarsAPI/CombatScarsAPI.h"

#include <chrono>
#include <unordered_map>
#include <vector>

namespace grudge::scars {
namespace {

using API = CombatScarsAPI::IVCombatScars1;
using Kind = CombatScarsAPI::Kind;
using Place = CombatScarsAPI::Place;

constexpr std::uint32_t kRecordVersion = 1;
constexpr int kTickEvery = 4;     // ticker passes (every 2 s)
constexpr auto kTryAgain = std::chrono::seconds(60);
constexpr float kHealed = 2.5f;  // between pink and healed: an old wound, still plain to see

API* g_api = nullptr;
// Everyone kept for us, and the injuries already put on that body (Injury bits); main thread only.
std::unordered_map<RE::FormID, std::uint32_t> g_given;
int g_tick = 0;
std::unordered_map<RE::FormID, std::chrono::steady_clock::time_point> g_later;  // no bare skin there: when to try again

struct Mark {
    std::uint32_t injury;
    Kind kind;
    Place place;
    const char* what;
};
// In Injury bit order (gb/types.h).
constexpr Mark kMarks[] = {
    { gb::IScarredFace, Kind::kCut, Place::kFace, "a scarred face" },
    { gb::IOneEye, Kind::kCut, Place::kEye, "a lost eye" },
    { gb::ILimp, Kind::kStab, Place::kLeg, "a limp" },
    { gb::IMaimedHand, Kind::kChop, Place::kHand, "a maimed hand" },
    { gb::IBrokenJaw, Kind::kBlunt, Place::kFace, "a broken jaw" },
    { gb::IBurned, Kind::kBurn, Place::kFace, "burns" },
};

void Keep(RE::Actor* a) {
    if (g_api->IsKept(a)) return;
    g_api->Keep(a, true);
    spdlog::info("scars: {:08X} kept", a->GetFormID());
}

}  // namespace

void Connect() {
    g_api = CombatScarsAPI::Request();
    if (!g_api) {
        spdlog::info("scars: Procedural Combat Scars with its API not found - bodies are not kept by it");
        return;
    }
    const auto v = g_api->GetVersion();
    spdlog::info("scars: Procedural Combat Scars {}.{}.{} - bodies for life keep their scars", v >> 16, (v >> 8) & 0xFF, v & 0xFF);
}

void Dress(RE::Actor* a, std::uint32_t injuries) {
    if (!g_api || !a) return;
    const RE::FormID id = a->GetFormID();
    Keep(a);
    auto& given = g_given[id];
    for (const auto& m : kMarks) {
        if (!(injuries & m.injury) || (given & m.injury)) continue;
        if (g_api->AddWound(a, m.kind, m.place, kHealed, true)) {
            given |= m.injury;
            spdlog::info("scars: {:08X} {}", id, m.what);
        } else {
            spdlog::info("scars: {:08X} {} - no bare skin there now (or scars are off for people), next time", id, m.what);
        }
    }
}

void Forget(RE::Actor* a) {
    if (!a || !g_given.erase(a->GetFormID()) || !g_api) return;  // only those we asked it to keep
    g_api->Keep(a, false);
    spdlog::info("scars: {:08X} no longer kept", a->GetFormID());
}

void Tick() {
    auto* sim = S().sim.get();
    if (!g_api || !sim || ++g_tick < kTickEvery) return;
    g_tick = 0;
    const auto now = std::chrono::steady_clock::now();
    if (auto* lists = RE::ProcessLists::GetSingleton())
        for (auto& h : lists->highActorHandles) {
            auto a = h.get();
            // Someone beaten and let go carries his mark from then on, in the body he has.
            if (a && !a->IsDead() && !a->IsPlayerRef() && a->Is3DLoaded() && !standins::Is(a->GetFormID()))
                if (const auto key = sim->portraitKey(a->GetFormID()))
                    if (const auto all = sim->injuriesOf(key->person)) {
                        const auto had = g_given.find(a->GetFormID());
                        std::uint32_t ours = 0;
                        for (const auto& m : kMarks) ours |= m.injury;
                        if ((all & ours & ~(had == g_given.end() ? 0u : had->second)) != 0)
                            if (auto& at = g_later[a->GetFormID()]; now >= at) at = now + kTryAgain, Dress(a.get(), all);
                    }
            if (!a || a->IsDead() || g_api->IsKept(a.get()) || !sim->isNemesis(a->GetFormID())) continue;
            Keep(a.get());
            g_given.try_emplace(a->GetFormID(), 0u);
        }
    std::vector<RE::Actor*> gone;
    for (const auto& [id, bits] : g_given) {
        auto* a = RE::TESForm::LookupByID<RE::Actor>(id);
        if (!a || bodies::Has(a) || sim->portraitKey(id)) continue;  // his body, or a living person the world knows by this one
        if (a->IsDead() && a->Is3DLoaded()) continue;                // lying there: his scars show until he is out of sight
        gone.push_back(a);
    }
    for (auto* a : gone) Forget(a);
}

void Save(SKSE::SerializationInterface* s) {
    if (!s->OpenRecord(kRecord, kRecordVersion)) return;
    const auto n = static_cast<std::uint32_t>(g_given.size());
    s->WriteRecordData(&n, sizeof(n));
    for (const auto& [id, bits] : g_given) {
        s->WriteRecordData(&id, sizeof(id));
        s->WriteRecordData(&bits, sizeof(bits));
    }
}

bool Load(SKSE::SerializationInterface* s, std::uint32_t type, std::uint32_t version, std::uint32_t) {
    if (type != kRecord) return false;
    g_given.clear();
    if (version != kRecordVersion) return true;
    std::uint32_t n = 0;
    if (!s->ReadRecordData(&n, sizeof(n))) return true;
    for (std::uint32_t i = 0; i < n; ++i) {
        RE::FormID id = 0, now = 0;
        std::uint32_t bits = 0;
        if (!s->ReadRecordData(&id, sizeof(id)) || !s->ReadRecordData(&bits, sizeof(bits))) break;
        if (s->ResolveFormID(id, now)) g_given[now] = bits;
    }
    return true;
}

void Revert() { g_given.clear(), g_later.clear(); }

}  // namespace grudge::scars
