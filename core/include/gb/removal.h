// People and things taken out of the game go in two steps. The game only queues the hiding (Disable) and carries it out
// on a later pass; a reference deleted in the same breath, whose cell has just unloaded, was gone by then, and the game
// crashed on it (Nexus, 2026-12-26: into the Bannered Mare, with townsfolk out in the street behind him). So: hidden now,
// deleted kWait passes later. Pure, for sim_test; the game's side is plugin/src/removal.cpp.
#pragma once

#include <algorithm>
#include <cstdint>
#include <vector>

namespace gb {

class Removals {
public:
    static constexpr int kWait = 3;  // passes, half a second each, none while the game is paused or loading

    void add(std::uint32_t id) {
        if (id && !has(id)) items_.push_back({ id, 0 });
    }
    bool has(std::uint32_t id) const {
        return std::ranges::any_of(items_, [id](const Item& i) { return i.id == id; });
    }
    // One pass of the running game: whoever has waited long enough, now off the list.
    std::vector<std::uint32_t> pass() {
        std::vector<std::uint32_t> due;
        std::erase_if(items_, [&](Item& i) { return ++i.passes >= kWait && (due.push_back(i.id), true); });
        return due;
    }
    // Hidden but not deleted yet: kept in the save, to be deleted after it is loaded.
    std::vector<std::uint32_t> waiting() const {
        std::vector<std::uint32_t> out;
        for (const auto& i : items_) out.push_back(i.id);
        return out;
    }
    void clear() { items_.clear(); }

private:
    struct Item {
        std::uint32_t id = 0;
        int passes = 0;
    };
    std::vector<Item> items_;
};

}  // namespace gb
