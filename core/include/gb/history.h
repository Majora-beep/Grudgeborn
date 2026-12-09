#pragma once
#include "gb/data.h"
#include "gb/person.h"
#include "gb/rng.h"

namespace gb {

// Writes a person's life story first (dated in 4E years, woven into Skyrim's
// own history), then nudges his temper, traits, quirks, faith and trade to
// match what he lived through.
void writeLifeStory(Rng& rng, const WorldData& data, Person& p, int currentYear);

}  // namespace gb
