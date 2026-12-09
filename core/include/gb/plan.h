#pragma once
// Action plans (world_plans.cpp): the steps people carry out for a behaviour, at a real place inside a time window.
// The plugin's action toolkit (plugin/src/actions.cpp) carries them out with real actors when the player is there; the
// sim resolves them step by step (leaving clues behind) when he isn't, or when time skips (wait, sleep, fast travel).
// A behaviour (vampire hunts, Justiciar arrests, burglaries, grave robbing...) only builds the steps and, if it wants,
// decides how a step or the whole plan turns out off-screen (PlanBehaviour).
//
// This is the "how" layer. The "what" of an event (its kind, target, result, the evidence the player hears of) is the
// planned-event model of gb/planned.h (faction-night-crimes, shared with vampire-hunger). A PlannedEvent's handler
// hands its scene to an ActionPlan (ActionPlan::event names it) so its men really walk, enter and act. Until that
// model is merged here an ActionPlan stands alone; docs/DESIGN.md, "The action layer", says how the two fold together.
// Places in data/actions.json; the game side's forms are checked against the masters.
#include "gb/types.h"

#include <filesystem>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace gb {

// ---- places (data/actions.json) ------------------------------------------------------------------

// A spot a behaviour can send people to. Forms are "Plugin.esm:XXXXXX" (a master's local ID), checked with
// tools/find_doors.py / tools/list_records.py; "" = the place has none.
struct ActionPlace {
    std::string key;            // "riverwood_alvor"
    std::string name;           // "Alvor and Sigrid's house"
    std::string kind;           // house, inn, shop, farm, temple, grave, road
    std::string hold, town;
    std::string door;           // the outside of its load door: what an actor walks up to from outside
    std::string insideDoor;     // the same door from inside: where he comes in, and goes back out
    std::string bed, container, marker;  // a bed in it, a container worth robbing, a spot to stand at
    std::string cell;           // the interior cell
    int lockLevel = 0;          // the door's lock in the masters (0 none); the game also bars town doors at night
    std::string owner;          // "Alvor and Sigrid" (text only)
};

// Forms the toolkit uses by key (every one checked against the masters).
struct ActionForms {
    std::map<std::string, std::string> spells, idles, items, hazards;
};

struct ActionData {
    bool loaded = false;
    std::vector<ActionPlace> places;
    ActionForms forms;
    const ActionPlace* place(const std::string& key) const;
};
ActionData loadActionData(const std::filesystem::path& folder);  // data/actions.json; missing file = no places

// ---- steps ---------------------------------------------------------------------------------------

// What one step asks for. Targets: "place:<key>" (its door from outside), "place:<key>.inside" / ".bed" / ".container" /
// ".marker" / ".door", "camp:<camp name>", "person:<PersonId>", "" (where he stands).
enum class StepKind : std::uint8_t {
    Travel,       // walk (or ride, if he has a horse) to target
    Run,          // the same, running
    Sneak,        // sneak to target
    WaitUntil,    // wait near target until hour of day `until`
    Loiter,       // sandbox near target for `hours`
    EnterHome,    // through target place's load door: the lock picked or opened as he can, else the step fails
    LeaveHome,    // back out through it
    Sleep,        // to a bed near target, asleep until `until`
    Follow,       // follow participant `other`
    Escort,       // lead participant `other` (a captive, following bound) to target
    Flee,         // run home
    ReturnHome,   // walk home
    Cast,         // cast spell `param` (at `other`, else himself)
    Idle,         // play idle `param` (with `other`: a paired idle, e.g. a kill move or a feed)
    Knockout,     // knock `other` out
    Kill,         // kill `other`
    Take,         // take goods worth up to `amount` from target's container (or `other`'s pockets)
    Plant,        // put item `param` into target's container (or `other`'s pockets)
    SetFire,      // set target alight
    Fight,        // start a fight with `other`
    StopFight,    // end his fight
    Clue,         // leave a clue `param` (a ClueKind name) at target
    Count
};
enum class StepState : std::uint8_t { Pending, Running, Done, Failed, Skipped, Count };
std::string_view toString(StepKind);
std::string_view toString(StepState);
std::optional<StepKind> stepKindNamed(std::string_view);

struct ActionStep {
    StepKind kind = StepKind::Travel;
    std::string target;
    std::string param;
    int who = 0;                // participant index doing it; -1 = all of them
    int other = -1;             // participant index acted on
    int until = -1;             // hour of day (WaitUntil, Sleep)
    float hours = 0;            // Loiter; for any step, > 0 overrides the sim's estimate
    int amount = 0;             // Take: septims
    bool optional = false;      // its failure doesn't end the event
    StepState state = StepState::Pending;
    std::string note;           // how it went ("lock picked", "door barred", "seen by a guard")
};

// What is left behind for the player, the guards and the gossips to find.
enum class ClueKind : std::uint8_t { Body, Note, MissingGoods, MarkedDoor, PickedLock, Burned, Blood, Count };
std::string_view toString(ClueKind);
std::optional<ClueKind> clueKindNamed(std::string_view);

struct Clue {
    ClueKind kind = ClueKind::PickedLock;
    std::string place;          // a place key ("" = only the hold/town)
    std::string hold, town;
    PersonId person = kNoPerson;  // the body; the note's writer
    std::string text;           // the note's words, or what folk will say
    std::int64_t hour = 0;
    bool placed = false;        // the plugin put it in the world
};

enum class ActionState : std::uint8_t {
    Planned,      // before its window
    Underway,     // in its window, nobody watching: the sim moves it along step by step
    Live,         // the plugin runs it with real actors
    Done, Failed, Cancelled,
    Count
};
enum class PlanEnd : std::uint8_t {
    None,
    OffScreen,    // resolved by the sim (the window passed elsewhere, or time skipped)
    Live,         // played out in front of the player
    HandedBack,   // started live, finished by the sim (the player left, slept, waited, fast travelled)
    Interrupted,  // the player or the guards stopped it
    Dead,         // a participant died
    Count
};
std::string_view toString(ActionState);
std::string_view toString(PlanEnd);

struct ActionPlan {
    std::uint32_t id = 0;
    std::string kind;           // the behaviour that planned it ("night_visit")
    std::uint32_t event = 0;    // the planned event (gb/planned.h PlannedId) this carries out; 0 = a plan of its own
    OutfitId outfit = kNoOutfit;
    std::vector<PersonId> people;  // [0] leads
    std::string hold, town, place;  // where it happens (place key, "" if none)
    std::string home;           // where they set out from and go back to ("camp:<name>")
    std::int64_t start = 0, end = 0;  // the window, absolute hours
    std::vector<ActionStep> steps;
    int step = 0;               // the step under way (steps.size(): all done)
    std::int64_t stepSince = 0; // when that step began
    ActionState state = ActionState::Planned;
    PlanEnd how = PlanEnd::None;
    std::int64_t lastReport = 0;  // live: the plugin's last word
    bool seen = false;          // the player saw some of it
    std::vector<Clue> clues;
    std::string outcome;        // one line, for the chronicle and the menu
    bool finished() const { return state == ActionState::Done || state == ActionState::Failed || state == ActionState::Cancelled; }
};

// A behaviour's say in how its events go off-screen (registered with World::registerBehaviour; not saved, so every
// behaviour registers itself when the World is built). Both hooks are optional.
struct PlanBehaviour {
    // A step done by the sim: return true if it worked (set step.note). Default: World::resolveStep.
    std::function<bool(class World&, ActionPlan&, ActionStep&)> step;
    // The event ended (any way): clues, chronicle, consequences.
    std::function<void(class World&, ActionPlan&)> finish;
};

// ---- across the seam -----------------------------------------------------------------------------

// Where the player is, for the action layer. placesNear: places whose door or inside is loaded around him (the
// plugin's look); camps likewise (camp names). An event goes live when its place, its home or a participant is near.
struct ActionContext {
    std::string hold, town;
    std::vector<std::string> placesNear;
    std::vector<std::string> campsNear;
    bool inQuestScene = false;
};

// One participant as the game needs him.
struct ActionActor {
    PersonId person = kNoPerson;
    std::string name;
    std::uint32_t gameRef = 0, gameBase = 0;
    std::string outfitKey;
    Race race = Race::Nord;
    bool female = false;
};

// An event the game may play out now, as of its current step.
struct ActionView {
    std::uint32_t id = 0;
    std::string kind;
    std::vector<ActionActor> actors;
    ActionPlace place;          // empty key: none
    std::string home;           // "camp:<name>"
    std::string homeLocation, homeForm;  // the camp's Location editor ID and "Plugin.esm:id", for its map marker
    std::int64_t start = 0, end = 0;
    std::vector<ActionStep> steps;
    int step = 0;
    ActionState state = ActionState::Planned;
};

// A clue a finished event left, for the plugin to put in the world when the player comes by.
struct ClueView {
    std::uint32_t plan = 0;
    int index = 0;              // into the plan's clues
    Clue clue;
    ActionPlace place;          // where (empty key: only the hold/town)
    ActionActor person;         // the body, if any
};

}  // namespace gb
