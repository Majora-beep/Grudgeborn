// The player is on his knees: does somebody end it? The engine tells of a fall once, and that one event can be missed (a
// defeat still being told, a brawl, a save still being adapted), so the game layer also asks this twice a second while he
// is down. However the fall was taken, it ends: a defeat, the real death, or back on his feet. A real death that didn't take
// is not forgotten when he gets up: tried once more, and then he is left mortal. Pure, so sim_test plays it.
#pragma once

#include <cstdint>

namespace gb {

struct FallWatch {
    enum class Did : std::uint8_t { Nothing, Staged, LeftToOther, LeftToMaybe, Killed };  // what was done about this fall so far
    enum class Do : std::uint8_t { Nothing, TakeIt, Kill, KillOutright, StandUp, LeaveMortal };  // what to do now

    static constexpr int kMissed = 4;     // ticks of half a second: down this long and nobody took it
    static constexpr int kBrawl = 24;     // a brawl ends itself, unless its quest is stuck
    static constexpr int kSettle = 6;     // time to get up after a defeat, or to die of a death
    static constexpr int kOther = 60;     // another death mod has it
    static constexpr int kMaybe = 16;     // one that only looks like it may be: its chance, then it is the death it was
    static constexpr int kTries = 3;

    Did last = Did::Nothing;
    int ticks = 0, tries = 0;

    void did(Did d) {
        if (d != last) tries = 0;
        last = d;
        ticks = 0;
    }

    Do tick(bool down, bool brawl) {
        if (!down) {
            if (last != Did::Killed) {
                *this = {};
                return Do::Nothing;
            }
            if (++ticks < kSettle) return Do::Nothing;  // up, with a death still owed him
            ticks = 0;
            if (++tries == 1) return Do::KillOutright;
            *this = {};
            return Do::LeaveMortal;
        }
        ++ticks;
        const int wait = last == Did::Nothing ? (brawl ? kBrawl : kMissed) : last == Did::LeftToOther ? kOther : last == Did::LeftToMaybe ? kMaybe : kSettle;
        if (ticks < wait) return Do::Nothing;
        ticks = 0;
        switch (last) {
        case Did::Nothing: return Do::TakeIt;
        case Did::LeftToOther:
        case Did::LeftToMaybe: return Do::Kill;
        case Did::Staged: return ++tries <= kTries ? Do::StandUp : Do::Kill;  // told and over, yet still on his knees
        default: return ++tries == 1 ? Do::KillOutright : Do::StandUp;        // something keeps him alive: then let him live
        }
    }
};

}  // namespace gb
