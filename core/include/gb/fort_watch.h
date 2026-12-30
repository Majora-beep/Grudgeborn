// The civil war's forts (Neugrad, Amol, Dunstad, Greenwall, Hraggstad, Kastav, Snowhawk, Sungard) have no boss and no
// LocTypeClearable in the game's own data, so Skyrim never marks them cleared and a job to clear one could never end. The
// game layer counts who stands and who lies dead there every 2 s, and this says when the fort is taken. Pure, so sim_test
// plays it.
#pragma once

#include <algorithm>
#include <cstdint>
#include <map>
#include <set>
#include <vector>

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

// A place of several rooms the game never marks cleared (Movarth's Lair has no boss): each room is judged while the
// player stands in it, and the place is taken once he has been through them all.
struct RoomsWatch {
    static constexpr std::uint32_t kOutside = 0;  // the ground in front of it: it counts once some of its men were seen there
    std::map<std::uint32_t, FortWatch> rooms;
    std::set<std::uint32_t> done;
    bool outside = false;

    // room: where the player stands; all: the place's rooms (empty = only this one is known). True once: the place is taken.
    bool look(std::uint32_t room, const FortWatch::Look& l, const std::vector<std::uint32_t>& all) {
        for (auto& [id, w] : rooms)
            if (id != room) w = {};
        if (l.standing > 0 && l.fallen < FortWatch::kMany) done.erase(room);  // someone came back
        if (room == kOutside && (l.standing > 0 || l.fallen > 0)) outside = true;
        if (rooms[room].look(l)) done.insert(room);
        if (!done.contains(room) || (outside && !done.contains(kOutside))) return false;
        if (!std::ranges::all_of(all, [&](std::uint32_t r) { return done.contains(r); })) return false;
        *this = {};
        return true;
    }
};

}  // namespace gb
