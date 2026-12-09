#pragma once
// Tuning for the planned-event model (world_planned.cpp, gb/planned.h). A behaviour's own rates and odds are its own.
#include <cstdint>

namespace gb::rules::planned {

constexpr std::int64_t kLiveGrace = 3;        // hours past its window a live event may run before the sim settles it
constexpr std::int64_t kKeepEnded = 24 * 40;  // finished events are kept this long (rumours, the menu, leads)
constexpr int kKeepEndedMax = 160;
constexpr int kEvidenceMax = 120;
constexpr std::int64_t kHintCooldown = 6;     // hours between "something is afoot" words

}  // namespace gb::rules::planned
