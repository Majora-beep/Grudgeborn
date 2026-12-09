#pragma once
// Politics and word of mouth (core/src/world_politics.cpp): the civil war in the streets, the Black-Briars' quiet
// business, the Battle-Born and Gray-Mane feud, orc chiefs and their challengers, the Khajiit caravans, and the Bards
// College's songs. Every behaviour is a planned event (gb/planned.h). Data in data/politics.json, tuning in
// core/src/rules_politics.h, the game side in plugin/src/politics.cpp.
#include "gb/planned.h"
#include "gb/types.h"

#include <filesystem>
#include <functional>
#include <map>
#include <string>
#include <vector>

namespace gb {

// The behaviours, in data order. Appended only (saved by key, never by number, but tests and INI keys follow this).
enum class Politic : std::uint8_t {
    Speech,          // Stormcloaks: a speech in a town square that recruits on the spot
    CourierAmbush,   // Stormcloaks: an Imperial courier waylaid on the road
    Shrine,          // Stormcloaks: a Talos shrine quietly set up again at night, under the Empire's nose
    PrisonerWagon,   // the Legion: captured Stormcloaks carted to Solitude
    TaxCollection,   // the Legion: a tax collector and his guards
    Execution,       // the Legion: a public execution after a captured raid
    Bribe,           // the Black-Briars: a steward or a guard bought
    Sabotage,        // the Black-Briars: a rival business spoiled (Honningbrew-style)
    FarmBurning,     // the Black-Briars: a rival's farm burned by their mercenaries
    Brawl,           // Battle-Born and Gray-Mane: a brawl at the Bannered Mare
    Insult,          // ...insults traded in the market
    Stall,           // ...a rival pushed off his stall
    ChiefChallenge,  // orc strongholds: a chief challenged to the death
    Outcast,         // ...an outcast taken in
    Poachers,        // ...poachers driven off the hunting grounds
    Song,            // the Bards College: a new song, first sung at an inn
    Skooma,          // Khajiit caravans: skooma handed on behind the stables
    GateRefused,     // ...turned away at a city gate
    CaravanRaid,     // ...bandits fall on a caravan for its goods
    Count
};
std::string_view toString(Politic);       // "speech", "courier_ambush"... (the data's keys)
bool politicFromString(std::string_view key, Politic& out);

// One behaviour as data/politics.json gives it.
struct PoliticDef {
    Politic kind = Politic::Speech;
    bool present = false;               // the data names it
    std::vector<std::string> outfits;   // who carries it out (keys; missing ones skipped)
    std::vector<std::string> against;   // whose people or goods it falls on (keys)
    std::vector<std::string> holds;     // where (empty: the outfit's own ground)
    float everyDays = 7;                // about once in this many days per outfit (scaled by INI Rate)
    int fromHour = 10, toHour = 16;     // the window's hours of the day (toHour < fromHour: through midnight)
    int leadDays = 1;                   // planned this many days ahead (0: the same day)
    int officers = 0, soldiers = 1, unnamed = 0;  // the party
    std::string direction;              // the live scene's direction (PoliticsCast)
    std::string verb;                   // "{lead} means to speak against the Empire in {place}"
    std::string done, stopped;          // chronicle lines ({lead} {outfit} {against} {place} {town} {hold} {target} {who} {n} {subject})
    std::vector<std::string> evidence;  // left to find when it happened
    std::vector<std::string> evidenceStopped;
    std::vector<std::string> lines;     // said while it plays live
    std::string rumour;                 // an innkeeper's word of it beforehand ("" = a secret: only leads tell of it)
    std::string pattern;                // what the player can learn about the habit (the menu)
    std::string text;                   // shown when the player walks into it
    int evidenceDays = 5;
};

// A named place a behaviour can happen at.
struct PoliticPlace {
    Spot place;
    std::string owner;                  // a farm's or a business's family (outfit key), "" = townsfolk
    std::string rivalOf;                // the outfit that wants it ruined (businesses, farms)
};

// INI [Politics].
struct PoliticsRules {
    bool enabled = true;
    bool live = true;                   // play them in front of the player (else every event resolves off-screen)
    float rate = 1;                     // scales how often every behaviour is planned
    std::map<std::string, bool> off;    // behaviour key -> switched off (INI b<Key>=0: bSpeech=0, bCourierAmbush=0...)
    bool on(Politic p) const;
};

// data/politics.json.
struct PoliticsData {
    bool loaded = false;
    std::vector<PoliticDef> defs = std::vector<PoliticDef>(static_cast<std::size_t>(Politic::Count));  // by Politic (on the heap: every World copies WorldData)
    std::map<std::string, PoliticPlace> squares, inns, gates, executions;  // by town (executions: by outfit key)
    std::map<std::string, std::vector<std::string>> roads;                 // hold -> "the road from X to Y"
    std::map<std::string, std::vector<std::string>> shrineTowns;           // hold -> towns where a Talos shrine can stand
    std::vector<PoliticPlace> farms, businesses;
    std::map<std::string, PoliticPlace> strongholds, caravanCamps;         // outfit key / town -> place
    std::map<std::string, float> watch;                                    // hold -> guard presence 0..1
    std::map<std::string, std::string> sympathy;                           // town -> "stormcloaks" / "legion" (who folk lean to)
    std::vector<std::string> wartimeQuests;                                // "CW03:0": wartime once any is seen...
    std::vector<std::string> peaceQuests;                                  // ...and over once any of these is seen
    std::vector<std::string> bandits;                                      // outfit keys that raid caravans (outlaws)
    std::map<std::string, std::string> names;                              // role -> the name over an unnamed man's head
    std::map<std::string, std::string> spawnAs;                            // role -> actor or leveled list ("Skyrim.esm:0001E81B")
    std::vector<std::string> songTitles, songVerses;                       // song templates ({subject} {deed} {place} {outfit})
    std::vector<std::string> crowd;                                        // unnamed listeners, buyers, travellers
    const PoliticDef& def(Politic p) const { return defs[static_cast<int>(p)]; }
};
PoliticsData loadPoliticsData(const std::filesystem::path& folder);

// A Talos shrine set up again in a town (Shrine). Saved.
struct TalosShrine {
    std::string town, hold;
    std::int64_t since = 0;
    PersonId builder = kNoPerson;
    bool torn = false;                  // the Thalmor or the Legion tore it down
    std::int64_t tornAt = 0;
};

// A song the Bards College made (Song). Saved.
struct Ballad {
    std::uint32_t id = 0;
    std::string title;
    std::vector<std::string> verses;
    PersonId bard = kNoPerson;
    PersonId about = kNoPerson;         // the nemesis it is about (kNoPerson: the player, or an outfit's deed)
    bool aboutPlayer = false;
    std::string deed;                   // what it sings of
    std::int64_t made = 0;
    std::vector<std::string> holds;     // where it is sung now (it spreads by the day)
    int sung = 0;                       // times sung in inns
};

// Who the game puts in front of the player when a politics event goes live (native_sim.cpp spawns them).
struct PoliticsMember {
    PersonId person = kNoPerson;        // a named sim person, or kNoPerson for a man without a name
    OutfitId outfit = kNoOutfit;
    Race race = Race::Nord;
    bool female = false;
    std::string name;                   // the name over his head ("Imperial Courier" for the unnamed)
    std::string role;                   // "speaker", "courier", "headsman", "bard"... (spawnAs picks his base)
    int side = 0;                       // 0 doers, 1 those it falls on, 2 the law, 3 captives
    bool hostileToPlayer = false;
};
struct PoliticsCast {
    std::string direction;              // speech, ambush, escort, collect, execution, meet, sabotage, burn, brawl, argue, shove,
                                        // duel, gate, driveoff, perform, handoff, refuse, raid, shrine
    std::string place;
    std::vector<PoliticsMember> members;
};
// How a live politics event ended, by side (from PlannedReport and its faction-politics fields).
struct PoliticsReport {
    int doers = 0, doersDown = 0;
    int victims = 0, victimsDown = 0;
    int captives = 0, captivesDown = 0;
    bool playerStopped = false;         // the player struck the doers (or freed the captives)
    bool playerJoined = false;          // the player struck those it fell on
    bool playerLeft = false;            // he walked away before the end: it ran its course without him
};

// Hooks into other branches' systems. Unset: politics does without.
struct PoliticsHooks {
    // npc-recruitment: a speech in `town` may bring named recruits (the branch's own rules pick them). Returns how many
    // named people joined. Unset: only men without names join (Outfit::men).
    std::function<int(OutfitId outfit, PersonId speaker, const std::string& hold, const std::string& town)> recruit;
    // player-story: a song about the player's deeds was made and is sung in these holds.
    std::function<void(const Ballad& song)> songOfPlayer;
    // A person changes outfit (an outcast taken in by a stronghold). Shared with npc-recruitment / vampire-hunger's
    // World::joinOutfit once they land; unset: politics sets the outfit and rank itself.
    std::function<void(PersonId who, OutfitId to)> joined;
};

}  // namespace gb
