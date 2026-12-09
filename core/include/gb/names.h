#pragma once
#include "gb/data.h"
#include "gb/rng.h"

namespace gb {

struct GeneratedName {
    std::string first, last, epithet;
};

// Names from data/names.json, with race rules: Nord patronymics (-son / -dottir),
// Orsimer gro-/gra-, Argonian deed-names, Khajiit prefixes.
GeneratedName generateName(Rng& rng, const WorldData& data, Race race, bool female, const std::string& fatherFirst = {});

}  // namespace gb
