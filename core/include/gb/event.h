#pragma once
// Planned events (world_events.cpp): what an outfit means to do, where and when, planned ahead by the sim so it can be
// played live in front of the player or resolved off-screen with evidence when its window passes elsewhere (or during a
// wait, sleep or fast travel: those go through World::advanceTo like any other hour).
//
// General for every behaviour. A behaviour plans PlannedEvents with World::planEvent and registers one resolver under
// its key (World::setEventResolver): the resolver decides what happened, live or not, and leaves the evidence. The hunts
// (world_hunts.cpp) are the first behaviours on it; vampire night hunts, night crimes and the interrogation branch's
// journal leads are meant to share it (see docs/DESIGN.md "Planned events").
#include "gb/types.h"

#include <cstdint>
#include <string>
#include <vector>

namespace gb {

using EventId = std::uint32_t;

enum class EventState : std::uint8_t {
    Planned,    // waiting for its window
    Live,       // playing out in front of the player (the game reports the end)
    Done,       // played live to its end: the actors did what they came for
    Missed,     // resolved off-screen: the window passed with the player elsewhere
    Foiled,     // stopped live: the player, guards, or the prey fought them off
    Cancelled,  // never happened: the actors were dead or gone, or the target was
};
std::string_view toString(EventState);
inline bool finished(EventState s) { return s != EventState::Planned && s != EventState::Live; }

// A real place in Skyrim.
struct EventPlace {
    std::string name;                   // "Sanuarach Mine", "the woods below Bloated Man's Grotto"
    std::string hold, town;             // town "" in the wilds
    std::string kind;                   // wilds | road | farm | town | mine | camp | hall | home | inn | grave
    std::string location;               // Location editor ID ("" = none)
    std::string form;                   // the Location as "Plugin.esm:01916F" (the game keeps no editor IDs for Locations)
    std::string marker;                 // a reference there to send actors to: a map marker, a door ("" = near the player)
    int camp = -1;                      // World::camps() index when it is a camp
};

// Something left behind for the player to find (or hear about).
struct Evidence {
    std::string kind;                   // body | missing | livestock | trophy | burned | robbed | marked | fear | guards | tracks | grave | rite
    std::string text;                   // what he finds or hears: "three goats torn open in the pen at Corpselight Farm"
    PersonId who = kNoPerson;           // the dead, the missing, the marked
    Race race = Race::Nord;             // a body for the game to lay out (who == none: an unnamed victim)
    bool female = false;
    std::string form;                   // something the game places, "Plugin.esm:0FE6A9" (a pelt, a carcass base); "" = none
    std::int64_t from = 0, until = 0;   // when it can be found
    bool found = false;                 // the player came upon it (the game said so)
};

// One planned event.
struct PlannedEvent {
    EventId id = 0;
    std::string behaviour;              // resolver key: "great_hunt", "silver_hand_hunt", "companions_contract", "forsworn_raid"...
    OutfitId outfit = kNoOutfit;        // who carries it out
    PersonId lead = kNoPerson;
    std::vector<PersonId> actors;       // lead first
    std::vector<PersonId> targets;      // named prey or marks (may be empty: unnamed folk, livestock, the player)
    std::string targetText;             // "the miners of Sanuarach Mine", "Hroki the Bold"
    bool targetsPlayer = false;         // the player is the prey: it can only happen where he is
    EventPlace place;
    std::int64_t plannedAt = 0;
    std::int64_t start = 0, end = 0;    // the window [start, end) in world hours
    EventState state = EventState::Planned;
    std::string outcome;                // the resolver's short key: "killed", "escaped", "repelled", "raised"...
    std::string summary;                // one line: what happened (also in the chronicle)
    std::vector<Evidence> evidence;
    std::string pattern;                // what folk know of the habit: "the Hunters of Hircine ride when both moons are full"
    std::vector<std::string> signs;     // before it: omens and talk ("wolves howling at noon near Falkreath")
    std::uint32_t link = 0;             // the behaviour's own: a Contract id, a dead man's id...
    int stage = 0;                      // live: how far it got (the game's report)
    bool seen = false;                  // the player was there for some of it
    bool live() const { return state == EventState::Live; }
};

// Where the player is, for planned events (the plugin fills it every poll).
struct EventContext {
    std::string hold, town;             // town "" outside towns
    std::vector<std::string> locations; // his current Location and its parents, as "Plugin.esm:01916F"
    bool night = false;
    bool outdoors = true;
    bool inQuestScene = false;
    bool inCombat = false;
};

// One actor of a live scene. side 0: the doers, side 1: their prey or marks (the two sides fight), side 2: bystanders.
struct EventActor {
    PersonId person = kNoPerson;        // a sim person (none: an unnamed one from `base`)
    int side = 0;
    std::string base;                   // editor ID of the actor base or leveled list to use instead of his own ("" = his own)
    std::string name;                   // display name ("" = his own, or the game's)
    std::string ability;                // a SPEL editor ID he carries (a Briarheart's heart)
    bool corpse = false;                // laid out dead (a body, a torn carcass)
};

// An event going live in front of the player (or its evidence, laid out where he finds it). Its actors arrive
// through GameApi::spawnNear with SpawnRequest::eventId set; the game reports the end with Simulation::eventEnded.
struct EventScene {
    EventId id = 0;
    std::string behaviour;
    std::string text;                   // a line for the player ("" = nothing said)
    EventPlace place;
    bool targetsPlayer = false;
    bool evidence = false;              // only evidence: bodies and carcasses, nothing to end
    std::vector<EventActor> actors;
};

// How a live event ended (the game's report). The deaths themselves come through the usual Killed events.
struct EventEnd {
    bool live = false;                  // false: resolved off-screen (the window passed, or the player left part-way)
    bool succeeded = false;             // live: the doers did what they came for
    bool foiled = false;                // live: they were driven off or killed
    bool playerHelped = false;          // the player fought on the prey's side
    bool playerJoined = false;          // ...or on the doers' side
};

// A place the game watches for planned events and their evidence.
struct EventWatch {
    EventId id = 0;
    std::string behaviour;
    EventPlace place;
    std::int64_t start = 0, end = 0;
    bool evidence = false;              // evidence to find there (bodies, carcasses), not the event itself
};

}  // namespace gb
