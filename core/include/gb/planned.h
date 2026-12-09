#pragma once
// Planned events (core/src/world_planned.cpp): what an outfit means to do, at a real place, in a real time window, with
// real people. Every behaviour that should happen "in the world" rather than in a dice roll is one of these:
//
//   * planned ahead by the sim (the daily round), from the outfit's nature, agenda, means and the people in reach;
//   * live: if the player is at the place inside the window (or arrives part-way), the cast is put in front of him and
//     the game reports how it ended (World::plannedScene / plannedSceneEnded);
//   * missed: when the window passes with the player elsewhere, or during a wait, sleep or fast travel, the sim resolves
//     it and leaves evidence the player can still find (bodies, a burned barn, notices on the doors, frightened folk);
//   * knowable: patterns, announcements and rumours, so a player who knows what a faction does, and where, can go and
//     catch them at it. Other systems (interrogation leads, the menu) read the same events.
//
// The model is general: a system registers a handler (World::PlannedHandler) under its name and owns the meaning of
// its behaviours; this file and world_planned.cpp own the schedule, the live/missed state machine, scenes, evidence and
// the save. The faction-politics branch wrote it (no shared model existed yet in vampire-hunger or action-layer); it is
// meant to be the one model, so other behaviour branches add a handler rather than a second scheduler.
#include "gb/types.h"

#include <cstdint>
#include <string>
#include <vector>

namespace gb {

using EventId = std::uint32_t;

// What kind of place an event happens at (the game uses it to decide whether the player is "there").
//   Road: anywhere on the roads of `hold` outside towns. Square: outdoors in `town`. Inn, Business, Farm, Stronghold,
//   Castle: at the Location `location` (an interior or a named exterior). Gate: outdoors at `town`'s gate.
enum class PlaceKind : std::uint8_t { Road, Square, Inn, Market, Farm, Business, Shrine, Gate, Stronghold, Castle, Camp, Count };
std::string_view toString(PlaceKind);

// Planned: waiting for its window. Live: being played in front of the player. Happened: it went as the outfit meant.
// Stopped: it was stopped (by the player, the guard, the victims, a rival). FellThrough: it came to nothing on its own
// before its window (its people dead or jailed, its outfit gone, the switch turned off).
enum class PlanState : std::uint8_t { Planned, Live, Happened, Stopped, FellThrough, Count };
std::string_view toString(PlanState);

struct EventPlace {
    PlaceKind kind = PlaceKind::Square;
    std::string name;                   // "the market in Whiterun's Plains District", "the road from Whiterun to Riverwood"
    std::string hold, town;             // town "" = open country
    std::string location;               // Location editor ID ("" = a road, or the town itself)
    std::string form;                   // the same Location as "Skyrim.esm:01F86D" ("" = unknown)
};

// One planned event. Saved (the "planned" block): those still to come, and those that ended in the last weeks.
struct PlannedEvent {
    EventId id = 0;
    std::string system;                 // whose handler gives it meaning ("politics")
    std::string behaviour;              // that system's key ("speech", "courier_ambush")
    OutfitId outfit = kNoOutfit;        // whose plan it is
    OutfitId against = kNoOutfit;       // whose people or goods it falls on (kNoOutfit: none, or townsfolk)
    PersonId lead = kNoPerson;          // the one carrying it out
    std::vector<PersonId> party;        // the named people carrying it out, lead first
    int unnamed = 0;                    // ...and men without names
    PersonId target = kNoPerson;        // the named person it falls on (a chief challenged, a rival, a prisoner)
    std::vector<PersonId> victims;      // more named people it falls on (prisoners on a wagon, a family's brawlers)
    std::string who;                    // the unnamed it falls on ("an Imperial courier", "the farmhands at Sarethi Farm")
    std::string subject;                // a behaviour's own word (a business, a song's title, a farm's name)
    EventPlace place;
    std::int64_t planned = 0;           // when the sim planned it
    std::int64_t from = 0, until = 0;   // the window: it happens between these hours
    PlanState state = PlanState::Planned;
    bool live = false;                  // it was played in front of the player
    bool skipped = false;               // resolved by the sim while the player was elsewhere, waiting or travelling
    bool playerStopped = false;         // the player stopped it (live, or a lead foiled)
    bool playerJoined = false;          // the player took the doers' side
    bool announced = false;             // public: criers and innkeepers tell of it beforehand (executions, songs)
    bool knownToPlayer = false;         // the player was told of it beforehand (a rumour, a lead)
    bool moved = false;                 // its outfit learned it was given away and moved it once
    int outcome = 0;                    // the behaviour's own result code
    int value = 0;                      // the behaviour's own number (recruits, septims, men lost)
    std::string verb;                   // "speak against the Empire", for rumours, leads and the menu
    std::string detail;                 // the behaviour's own text (what a song sings of)
    std::string rumour;                 // an innkeeper's word of it beforehand ("" = a secret: only leads tell of it)
    std::string text;                   // how it ended (the chronicle line), "" while pending
    std::vector<std::string> evidence;  // what is left to find, by someone who goes there afterwards
    std::int64_t evidenceUntil = 0;     // ...until this hour
    std::int64_t ended = 0;
    bool pending() const { return state == PlanState::Planned || state == PlanState::Live; }
};

// ---- the game's side of a live event --------------------------------------------------------------------------------

// Where the player is, for a live event (the plugin fills it a few times a second).
struct SceneContext {
    std::string hold, town;             // town "" outside towns
    std::vector<std::string> locations; // the player's Location and its parents, as forms ("Skyrim.esm:01F86D") and/or editor IDs
    bool interior = false;
    bool onRoad = false;                // outdoors, outside any town (the plugin's guess)
    bool night = false;
    bool inQuestScene = false;          // dialogue, a quest scene, combat already under way: not now
};

// Who a live event puts in front of the player. side 0: the doers; 1: those it falls on; 2: the law and bystanders;
// 3: captives (prisoners, the condemned), who don't fight.
struct SceneMember {
    PersonId person = kNoPerson;        // a named sim person, or kNoPerson for a man without a name
    OutfitId outfit = kNoOutfit;
    Race race = Race::Nord;
    bool female = false;
    std::string name;                   // the name over his head ("Imperial Courier" for the unnamed)
    std::string role;                   // "speaker", "courier", "ambusher", "headsman", "bard"... (the plugin's spawn base)
    int side = 0;
    bool hostileToPlayer = false;
};

struct SceneCast {
    EventId event = 0;
    std::string system, behaviour;
    std::string direction;              // what the game makes of it: "speech", "ambush", "brawl", "duel", "execution"...
    std::string text;                   // a line for the player when it begins ("" = none)
    std::vector<std::string> lines;     // things said while it plays ("Ulfric's man: Skyrim belongs to the Nords!")
    EventPlace place;
    std::vector<SceneMember> members;
};

// How a live event ended, as the game saw it.
struct SceneReport {
    EventId event = 0;
    int doers = 0, doersDown = 0;       // side 0 put in the scene / dead or beaten
    int victims = 0, victimsDown = 0;   // side 1
    int captives = 0, captivesDown = 0; // side 3
    bool playerStopped = false;         // the player struck the doers (or freed the captives)
    bool playerJoined = false;          // the player struck those it fell on
    bool playerLeft = false;            // he walked away before the end: it ran its course without him
};

// For the menu and leads: one event, as the player may know it.
struct PlannedView {
    EventId id = 0;
    std::string system, behaviour;
    std::string outfit;                 // the outfit's name
    std::string verb, place, hold, town;
    std::string when;                   // "Middas, 3rd of Frostfall, from midday until dusk"
    std::int64_t from = 0, until = 0;
    PlanState state = PlanState::Planned;
    std::string text;
    std::vector<std::string> evidence;
    bool announced = false, knownToPlayer = false, live = false;
};

}  // namespace gb
