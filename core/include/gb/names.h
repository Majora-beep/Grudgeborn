#pragma once
#include "gb/data.h"
#include "gb/rng.h"

#include <optional>
#include <string>

namespace gb {

struct GeneratedName {
    std::string first, last, epithet;
};

// What the namer may know of the person: rank (Khajiit prefixes, how likely an epithet is) and temper (epithets).
struct NameHints {
    Tier tier = Tier::None;
    std::optional<Temper> temper;
};

// Names from data/names.json, with race rules: patronymics ("Hakon-Son", "gro-Burzog"), surname formats ("gra-Bagol"),
// Khajiit rank prefixes on stems ("Ri'zahjar"), Argonian deed-names ("Wades-In-Reeds"), epithets by race, deed and temper.
// Dragons, Falmer and Rieklings get names made in code.
GeneratedName generateName(Rng& rng, const WorldData& data, Race race, bool female, const std::string& fatherFirst = {},
                           const NameHints& hints = {});

// A whole name from another mod in our parts: "Shamar gro-Rush", "Nikulas the Tiny" (a byname), "Kharc".
GeneratedName splitName(std::string_view name);

// What another mod shows for a man, without the title it may add ("Kharc - Bandit", "Kharc (Bandit)"); "" when all that is
// left is his role, or it can't be a name.
std::string plainName(std::string_view shown, std::string_view role);

// The name a spared man gets for an injury (bit index of Injury): rules::kInjuryEpithet ("One-Eye") half the time,
// otherwise a variant from names.json Common.injuries ("Patch-Eye").
std::string injuryEpithet(Rng& rng, const WorldData& data, int injury);

// Whether a game NPC's own name is a role the pools may replace ("Bandit Marauder", "Whiterun Guard") rather than a name
// the game or a mod gave him ("Lydia", a mod's "Hrolfdir"): names.json "Common" "generic". `basesWithName` is how many NPC
// bases in the load order carry exactly this name (the plugin counts them). An empty name is a role.
bool roleName(const CommonNames& rules, std::string_view name, int basesWithName);

// names.json Common.injuries keys, in Injury bit order.
inline constexpr const char* kInjuryKeys[kInjuryKinds]{ "scar", "eye", "limp", "hand", "jaw", "burn" };

}  // namespace gb
