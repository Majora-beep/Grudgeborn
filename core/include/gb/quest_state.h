// Is a quest of the game running? CommonLibSSE-NG's TESQuest::IsRunning() says yes to one that never started: it leaves the
// enabled flag out (and compares the flags with -1). With it every fight was taken for the game's own brawl
// (DGIntimidateQuest) and no defeat was, unless he lay there twelve seconds (Nexus, 2026-12-26). Pure, for sim_test.
#pragma once

#include <cstdint>

namespace gb {

constexpr std::uint32_t kQuestEnabled = 1;  // QUST DNAM / QuestFlag::kEnabled: set while it runs, whatever else is

// changing: its start or stop is still under way (TESQuest::promoteTask)
constexpr bool questRuns(std::uint32_t flags, bool changing) { return (flags & kQuestEnabled) != 0 && !changing; }

// A journal quest of ours (jobs, leads, a kidnapping): what is still to be done before the player can read it in his quest
// log. Asked of the quest itself on every pass, not remembered: until 2026-12-28 the journals asked IsRunning(), so a
// quest was never started, its stage and objective went to a quest that was not on, and it was written down as shown.
enum class JournalStep { Start, Wait, Open, Shown };

// stage: the one it is at; open: the one that opens it; objective: QUEST_OBJECTIVE_STATE of its first one (0 = dormant)
constexpr JournalStep journalStep(std::uint32_t flags, bool changing, int stage, int open, int objective) {
    if (changing) return JournalStep::Wait;
    if (!questRuns(flags, changing)) return JournalStep::Start;
    return stage >= open && objective != 0 ? JournalStep::Shown : JournalStep::Open;
}

}  // namespace gb
