// The civil war's forts (Neugrad, Amol, Dunstad, Greenwall, Hraggstad, Kastav, Snowhawk, Sungard) have no boss and no
// LocTypeClearable in the game's own data, so Skyrim never marks them cleared and a job to clear one could never end. The
// game layer counts who stands and who lies dead there every 2 s, and this says when the fort is taken. Pure, so sim_test
// plays it.
#pragma once

namespace gb {

struct FortWatch {
    static constexpr int kFallen = 3;      // this many of its men dead, and none left: taken
    static constexpr int kSure = 2;        // looks in a row, in case the last man was only being loaded
    static constexpr int kEmpty = 15;      // no one there at all, living or dead: half a minute's look round is enough
    static constexpr int kMany = 6;        // with this many dead...
    static constexpr int kStraggler = 30;  // ...one man who can't be found (fallen off a wall, stuck) holds nothing: a minute

    struct Look {
        bool there = false;     // the player stands in the fort, out of doors: its men are all in sight of the game
        bool fighting = false;  // the player is in combat
        int standing = 0;       // its men alive (hostile to him, or of the outfit that holds it)
        int fallen = 0;         // its men dead, whoever killed them
        int others = 0;         // anyone else alive there but his own companions
    };

    int none = 0, empty = 0, last = 0;

    // True once: the fort is taken.
    bool look(const Look& l) {
        if (!l.there) {  // indoors or gone: what he saw outside no longer counts
            *this = {};
            return false;
        }
        none = l.standing == 0 && l.fallen >= kFallen ? none + 1 : 0;
        empty = l.standing == 0 && l.others == 0 ? empty + 1 : 0;
        last = l.standing == 1 && l.fallen >= kMany && !l.fighting ? last + 1 : 0;
        if (none < kSure && empty < kEmpty && last < kStraggler) return false;
        *this = {};
        return true;
    }
};

}  // namespace gb
