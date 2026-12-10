#pragma once
// Skyrim's inns, where people keep their routines (Person::routine) and the player can find them. Shared by the core
// (which inn a man drinks at) and the plugin (which inn the player is standing in, by Location). Every Location was
// checked against the masters with tools/list_records.py LCTN (Skyrim.esm, Dragonborn.esm): the ids are local to the
// plugin that defines them.

#include <array>
#include <cstdint>

namespace gb {

struct Inn {
    const char* hold;     // the sim's hold key
    const char* town;
    const char* name;     // "the Bannered Mare"
    const char* plugin;   // "Skyrim.esm"
    std::uint32_t local;  // the Location's form id within that plugin
    bool remote;          // a roadside or village inn: outlaws drink here, not in the cities
    const char* only;     // outfit key whose men alone drink here ("" = anyone)
};

inline constexpr std::array<Inn, 20> kInns{ {
    { "Whiterun", "Whiterun", "the Bannered Mare", "Skyrim.esm", 0x01F86D, false, "" },              // WhiterunBanneredMareLocation
    { "Whiterun", "Whiterun", "the Drunken Huntsman", "Skyrim.esm", 0x01F872, false, "" },           // WhiterunDrunkenHuntsmanLocation
    { "Whiterun", "Riverwood", "the Sleeping Giant Inn", "Skyrim.esm", 0x01CB8C, true, "" },         // RiverwoodSleepingGiantInnLocation
    { "Whiterun", "Rorikstead", "the Frostfruit Inn", "Skyrim.esm", 0x01F883, true, "" },            // RoriksteadFrostfruitInnLocation
    { "Haafingar", "Solitude", "the Winking Skeever", "Skyrim.esm", 0x0200A5, false, "" },           // SolitudeWinkingSkeeverLocation
    { "Haafingar", "Dragon Bridge", "the Four Shields Tavern", "Skyrim.esm", 0x020008, true, "" },   // DragonBridgeFourShieldsTavernLocation
    { "Reach", "Markarth", "the Silver-Blood Inn", "Skyrim.esm", 0x01F30E, false, "" },              // MarkarthSilverBloodInnLocation
    { "Reach", "Old Hroldan", "Old Hroldan Inn", "Skyrim.esm", 0x01F7CB, true, "" },                 // OldHroldanInnLocation
    { "Hjaalmarch", "Morthal", "the Moorside Inn", "Skyrim.esm", 0x01EB96, false, "" },              // MorthalMoorsideInnLocation
    { "Pale", "Dawnstar", "the Windpeak Inn", "Skyrim.esm", 0x020065, false, "" },                   // DawnstarWindpeakInnLocation
    { "Pale", "the Pale", "Nightgate Inn", "Skyrim.esm", 0x020054, true, "" },                       // NightgateInnLocation
    { "Winterhold", "Winterhold", "the Frozen Hearth", "Skyrim.esm", 0x01EB7C, false, "" },          // WinterholdTheFrozenHearthLocation
    { "Eastmarch", "Windhelm", "Candlehearth Hall", "Skyrim.esm", 0x0209EA, false, "" },             // WindhelmCandlehearthHallLocation
    { "Eastmarch", "Windhelm", "the New Gnisis Cornerclub", "Skyrim.esm", 0x0209F0, false, "" },     // WindhelmNewGnisisCornerclubLocation
    { "Eastmarch", "Kynesgrove", "the Braidwood Inn", "Skyrim.esm", 0x020A02, true, "" },            // KynesgroveBraidwoodInnLocation
    { "Rift", "Riften", "the Bee and Barb", "Skyrim.esm", 0x02247E, false, "" },                     // RiftenBeeandBarbLocation
    { "Rift", "Riften", "the Ragged Flagon", "Skyrim.esm", 0x02264A, false, "thievesguild" },        // RiftenRaggedFlagonLocation
    { "Rift", "Ivarstead", "the Vilemyr Inn", "Skyrim.esm", 0x0226AA, true, "" },                    // IvarsteadVilemyrInnLocation
    { "Falkreath", "Falkreath", "Dead Man's Drink", "Skyrim.esm", 0x05CA26, true, "" },              // FalkreathDeadMansDrinkLocation
    { "Solstheim", "Raven Rock", "the Retching Netch", "Dragonborn.esm", 0x019A24, false, "" },      // DLC2RRRetchingNetchLocation
} };

}  // namespace gb
