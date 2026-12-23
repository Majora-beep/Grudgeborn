#pragma once
// Carts on the roads (docs/DESIGN.md "Carts on the roads"): who sends them and with what (data/carts.json), and what
// crosses the seam while one is in front of the player. The sim is core/src/world_carts.cpp, the game plugin/src/carts.cpp.
#include "gb/alife.h"

#include <filesystem>
#include <map>
#include <string>
#include <vector>

namespace gb {

struct CartGood {
    std::string form;                   // "Skyrim.esm:04B0BA"
    int min = 1, max = 1;
};

struct CartGoods {
    std::string name;                   // in text: "grain and vegetables"
    std::vector<CartGood> items;
};

struct CartRule {
    std::string goods;                  // key of CartData::goods
    std::vector<std::string> from;      // site names it sets out from; empty = a camp of theirs
};

struct CartData {
    std::map<std::string, CartGoods> goods;
    std::map<std::string, CartRule> outfits;   // outfit key -> its carts; anyone not here runs none
    std::vector<std::string> bandits;          // actor bases of bandits without a name who fall on a cart
    std::vector<CartGood> leftovers;           // what robbers leave behind in the chest
    bool loaded = false;
};

CartData loadCartData(const std::filesystem::path& folder);  // data/carts.json; missing: loaded = false (no carts)

// Where a cart could be put on its road, out of the player's sight; the game takes the first that will do.
struct CartSpot {
    GraphPoint p;
    float heading = 0;                  // radians, down the road
    float along = 0;                    // how far along its route that is
};

struct CartOffer {
    std::uint32_t caravan = 0;
    std::vector<CartSpot> spots;        // best first
};

struct ItemCount {
    std::string form;
    int count = 0;
};

// The road under a live cart: where its horse walks next, and whether something is about to happen.
struct CartStep {
    bool known = false;                 // false: the sim has no such cart on the road any more
    GraphPoint goal;                    // the horse's next point
    bool arrived = false;               // it came to the end of its road
    bool ambush = false;                // someone falls on it now (once): ask cartAttack
};

struct CartAttack {
    std::string outfitKey, name;        // "" = bandits without a name
    std::vector<std::string> bases;     // one actor base per man ("" = the outfit's spawn base)
    bool outlaw = false;
};

struct CartEvent {
    enum class Kind : std::uint8_t {
        Gone,       // the player left it behind: back to a record (robbed: its wreck stays where it stood)
        Robbed,     // its attackers beat the guards and took the goods
        Saved,      // its attackers were beaten off
        Pilfered,   // `share` of the goods taken out of the chest by the player
    } kind = Kind::Gone;
    std::uint32_t caravan = 0;
    bool byPlayer = false;              // Saved: he had a hand in it
    float share = 0;                    // Pilfered: 0..1 of what it set out with
    GraphPoint p;                       // Gone: where it stood
    float heading = 0;
    int bodies = 0;                     // Gone: guards who died there
    double hours = 0;                   // game hours (the sim's clock), fractional
};

// One cart, for tests, the console and the log.
struct CartView {
    std::uint32_t id = 0;
    std::string outfit, from, to, goods, world;
    GraphPoint p;
    float length = 0, along = 0;
    bool trade = false, live = false;
};

}  // namespace gb
