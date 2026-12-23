#pragma once
// What townsfolk do to each other (core/src/world_feuds.cpp, docs/DESIGN.md "Wrongs and good turns"): one wrongs
// another by his nature, need and dislike; the other finds out or doesn't; and forgives, swallows it, pays it back,
// calls him out to a fight, or goes to the guard. The guard jails, fines, or finds no proof. The town talks of it.
#include "gb/types.h"

#include <cstdint>
#include <string>

namespace gb {

// Saved as numbers: append only.
enum class Wrong : std::uint8_t { Insult, Lies, Cards, Theft, Betrayal, Beating, Damage, Murder, Count };
enum class AffairStage : std::uint8_t {
    Secret,    // he doesn't know who did it (he may yet: until `due`)
    Fight,     // called out: they meet at `spot` at `due`
    Reported,  // the guard is told: the verdict at `due`
    PayBack,   // he waits his chance: at `due`
    Over,
};
std::string_view toString(Wrong);

struct TownAffair {
    std::uint32_t id = 0;
    std::string town;
    Wrong wrong = Wrong::Insult;
    PersonId doer = kNoPerson, victim = kNoPerson;
    std::int64_t at = 0, due = 0;       // hours
    AffairStage stage = AffairStage::Over;
    int spot = 0;                       // where it happened, or where they will fight (index in the town's spots)
    int coin = 0;                       // stolen or cheated out of
    bool seen = false;                  // someone saw it: the guard will believe it
    bool blades = false;                // a duel, not fists
    bool asked = false;                 // the player has been asked into it (world_street.cpp)
    bool live = false;                  // the game is playing the fight in front of the player
};

// Two about to fight, for the game to play out if the player is near (Simulation::townFights).
struct TownFight {
    std::uint32_t id = 0;
    std::uint32_t a = 0, b = 0;         // their references (both out in the street)
    std::string aName, bName, aLine, bLine;
    bool blades = false;
};

struct TownTalk {                       // what the town says, newest last
    std::int64_t hour = 0;
    std::string town, text;             // "Hrolf stole twelve septims from Ysmir. The guard has him."
};

}  // namespace gb
