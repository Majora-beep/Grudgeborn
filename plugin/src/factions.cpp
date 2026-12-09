// Skyrim factions -> outfits.json faction keys.
//
// Keys are faction editor IDs. Skyrim keeps few editor IDs at runtime, so this
// needs powerofthree's Tweaks "Load EditorIDs" (LoreRim ships it) or a resolved
// table (TODO: tools/resolve_forms.py reading Skyrim.esm). Missing ones are logged.
#include "state.h"

namespace grudge::factions {
namespace {
std::unordered_map<RE::FormID, std::string> g_keys;
}

void Resolve(const gb::WorldData& data) {
    g_keys.clear();
    int found = 0, missing = 0;
    for (const auto& def : data.outfits) {
        std::vector<std::string> all = def.outfit.gameFactions;
        all.insert(all.end(), def.outfit.alsoFactions.begin(), def.outfit.alsoFactions.end());
        for (const auto& key : all) {
            if (std::ranges::any_of(g_keys, [&](const auto& kv) { return kv.second == key; })) continue;  // shared, already resolved
            if (auto* f = RE::TESForm::LookupByEditorID<RE::TESFaction>(key)) {
                g_keys[f->GetFormID()] = key;
                ++found;
                spdlog::info("factions: {} -> {:08X} ({})", key, f->GetFormID(), def.outfit.key);
            } else {
                ++missing;
                spdlog::warn("factions: {} not found (no editor ID at runtime?) - {} won't recognise its members", key, def.outfit.key);
            }
        }
    }
    spdlog::info("factions: {} resolved, {} missing", found, missing);
}

std::vector<std::string> KeysOf(RE::Actor* a) {
    std::vector<std::string> out;
    if (!a) return out;
    a->VisitFactions([&](RE::TESFaction* f, std::int8_t rank) {
        if (f && rank >= 0) {
            if (auto it = g_keys.find(f->GetFormID()); it != g_keys.end()) out.push_back(it->second);
        }
        return false;  // keep visiting
    });
    return out;
}

}  // namespace grudge::factions
