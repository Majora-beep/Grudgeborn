// Skyrim factions -> outfits.json faction keys.
//
// Keys are faction editor IDs. Skyrim keeps few editor IDs at runtime, so this
// needs powerofthree's Tweaks "Load EditorIDs" (LoreRim ships it) or a resolved
// table (TODO: tools/resolve_forms.py reading Skyrim.esm). Missing ones are logged.
#include "state.h"

namespace grudge::factions {
namespace {
std::unordered_map<RE::FormID, std::string> g_keys, g_ways;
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
    // What else they say of a man: that he robs people, that he keeps an inn (data/minds.json).
    g_ways.clear();
    const auto way = [](const std::string& key) {
        if (auto* f = RE::TESForm::LookupByEditorID<RE::TESFaction>(key)) g_ways[f->GetFormID()] = key;
        else spdlog::info("factions: {} not found", key);
    };
    for (const auto& v : data.minds.villains) way(v);
    for (const auto& [job, words] : data.minds.jobs) way(job);
}

static std::vector<std::string> In(RE::Actor* a, const std::unordered_map<RE::FormID, std::string>& keys) {
    std::vector<std::string> out;
    if (!a) return out;
    a->VisitFactions([&](RE::TESFaction* f, std::int8_t rank) {
        if (f && rank >= 0) {
            if (auto it = keys.find(f->GetFormID()); it != keys.end()) out.push_back(it->second);
        }
        return false;  // keep visiting
    });
    return out;
}

std::vector<std::string> KeysOf(RE::Actor* a) { return In(a, g_keys); }
std::vector<std::string> WaysOf(RE::Actor* a) { return In(a, g_ways); }

}  // namespace grudge::factions
