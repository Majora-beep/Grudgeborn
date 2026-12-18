// Procedural Combat Scars (nozarashi001, GPL-3.0) through its API for other plugins: called at runtime only, none of its
// code is here. The header, third_party/CombatScarsAPI/CombatScarsAPI.h, is MIT (that file only). Without the mod, or with a
// version that has no API, everything here does nothing.
//
// Every named person's body for life (bodies.cpp) is kept by Combat Scars: the marks of his fights stay on him, in the
// save, alive or dead, past its usual limit of people. A fight the player sees marks him by itself; what the sim does
// off-screen is added here: each injury he carries for life (a scarred face, an eye lost, a limp, a maimed hand, a broken
// jaw, burns) becomes one healed wound on his body, once. A wound that finds no bare skin (a helmet over the face) is
// tried again the next time he comes.
#include "state.h"

#include "../../third_party/CombatScarsAPI/CombatScarsAPI.h"

#include <unordered_map>

namespace grudge::scars {
namespace {

using API = CombatScarsAPI::IVCombatScars1;
using Kind = CombatScarsAPI::Kind;
using Place = CombatScarsAPI::Place;

constexpr std::uint32_t kRecordVersion = 1;
constexpr float kHealed = 2.5f;  // between pink and healed: an old wound, still plain to see

API* g_api = nullptr;
std::unordered_map<RE::FormID, std::uint32_t> g_given;  // injuries already put on that body (Injury bits); main thread only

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
    if (!g_api->IsKept(a)) {
        g_api->Keep(a, true);
        spdlog::info("scars: {:08X} kept", id);
    }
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

void Revert() { g_given.clear(); }

}  // namespace grudge::scars
