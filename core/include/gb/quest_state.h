// Is a quest of the game running? CommonLibSSE-NG's TESQuest::IsRunning() says yes to one that never started: it leaves the
// enabled flag out (and compares the flags with -1). With it every fight was taken for the game's own brawl
// (DGIntimidateQuest) and no defeat was, unless he lay there twelve seconds (Nexus, 2026-12-26). Pure, for sim_test.
#pragma once

#include <cstdint>

namespace gb {

constexpr std::uint32_t kQuestEnabled = 1;  // QUST DNAM / QuestFlag::kEnabled: set while it runs, whatever else is

// changing: its start or stop is still under way (TESQuest::promoteTask)
constexpr bool questRuns(std::uint32_t flags, bool changing) { return (flags & kQuestEnabled) != 0 && !changing; }

}  // namespace gb
