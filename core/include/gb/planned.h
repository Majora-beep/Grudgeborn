#pragma once
// Planned events (core/src/world_planned.cpp): the shared model every faction behaviour uses.
//
// A behaviour is planned ahead as an event: a real place (a road, a named house, a Hall of the Dead, a farm, a keep), a
// time window and the people taking part. If the player is there inside the window (or arrives part-way) it plays out
// live, with real actors, through the game (Simulation::pollPlanned / plannedEnded). If the window passes with the
// player elsewhere, or during a wait, sleep or fast travel, the sim resolves it and leaves evidence the player can find.
// Upcoming events are plain data, so other systems can offer them (interrogation leads, rumours, the menu).
//
// The model knows nothing of what an event means: each kind registers a PlannedHandler (World::addPlannedHandler) that
// resolves it, live or missed (the night crimes, the vampires' night hunts, hunts, politics...).
//
// This header is owned by branch faction-night-crimes. Another branch may only append: new fields at the end of a
// struct, new enumerators just before Count, each marked with its branch name, so merges union them.
#include "gb/types.h"

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace gb {

using PlannedId = std::uint32_t;
using JobRef = std::uint32_t;  // a gb::JobId (jobs.h), kept loose so this header stands alone

// What kind of place an event happens at. Decides when the player counts as "there".
enum class SpotKind : std::uint8_t {
    Road,     // the roads of a hold: outdoors in that hold, outside towns
    Home,     // a named house (its Location), or "his home" in a town
    Shop,     // a named shop
    Inn,      // a town's inn
    Farm,     // a farm, mill or mining camp outside the towns (its Location)
    Hall,     // a Hall of the Dead (its Location)
    Field,    // a fresh battlefield in a hold: outdoors in that hold
    Town,     // anywhere in a town
    Keep,     // a faction's keep or lair (its Location): where the taken are held
    Wilds,    // faction-hunts: the wilds by a named place (its Location): a hunting ground
    Count
};
std::string_view toString(SpotKind);

struct Spot {
    SpotKind kind = SpotKind::Town;
    std::string name;                   // "Proudspire Manor", "the road out of Rorikstead", "the Hall of the Dead in Whiterun"
    std::string hold, town;             // town "" outside towns
    std::string location;               // Location editor ID ("" = no single Location: a road, a field, a town's streets)
    std::string form;                   // the Location as "Skyrim.esm:01F87E" ("" = unknown)
};

// Planned: waiting for its window. Live: playing in front of the player now. Done: it happened (live or resolved off
// screen). Foiled: stopped (the player, the guards, its men dead or taken). Void: fell through before it began (the
// target died or left, the outfit is gone, a lead made them call it off).
enum class PlannedState : std::uint8_t { Planned, Live, Done, Foiled, Void, Count };
std::string_view toString(PlannedState);

struct PlannedEvent {
    PlannedId id = 0;
    std::string kind;                   // the handler's key ("burglary", "grave_robbing", "night_hunt"...)
    OutfitId outfit = kNoOutfit;        // whose plan it is
    std::vector<PersonId> actors;       // the named people carrying it out
    int unnamed = 0;                    // ...and men without names
    PersonId target = kNoPerson;        // the person it falls on (kNoPerson: none, or someone the world has no name for)
    std::string targetWho;              // how to name the target in text ("a beggar", or his name)
    Race targetRace = Race::Nord;       // an unnamed target, for a body the game lays out
    bool targetFemale = false;
    OutfitId against = kNoOutfit;       // whose people or goods it falls on
    PersonId client = kNoPerson;        // who asked for it (the Black Sacrament, a denunciation)
    JobRef contract = 0;                // the job it carries out (jobs.h), 0 = its outfit's own
    Spot spot;
    std::int64_t planned = 0;           // hour it was planned
    std::int64_t from = 0, until = 0;   // the window (absolute hours)
    PlannedState state = PlannedState::Planned;
    std::string verb;                   // "rob Proudspire Manor": what an informant would say they mean to do
    std::string outcome;                // how it went, readable ("" until it ended)
    std::int64_t ended = 0;
    bool live = false;                  // it played in front of the player
    bool unstageable = false;           // the game could not stage it (no actor base for anyone): resolved off-screen
    bool skipped = false;               // resolved while time was skipped (waiting, sleeping, travelling)
    bool hinted = false;                // the player was told something was afoot nearby
    bool foiledByPlayer = false;
    std::uint32_t result = 0;           // PlannedResult bits
    int loot = 0;                       // septims' worth taken
    std::uint32_t evidence = 0;         // id of the first evidence it left (0 = none)
    // faction-politics (saved in the "politics" block by event id)
    std::vector<PersonId> victims;      // those it falls on, named (prisoners in a wagon, a caravan's riders)
    std::string who, subject, detail;   // text pieces: who it is about, a song's title or a loser's name, what is sung
    std::string rumour;                 // what an innkeeper says of it beforehand ("" = nothing)
    int value = 0;                      // recruits, septims, men caught...
    int won = 0;                        // a duel or brawl: 1 the doers won, 2 the other side
    bool announced = false;             // proclaimed beforehand (an execution, a challenge, a song)
    bool knownToPlayer = false;         // the player heard of it (a rumour)
    bool playerJoined = false;          // the player struck those it fell on
    std::vector<PersonId> targets;      // faction-hunts: every mark it falls on (`target` is the first)
    bool targetsPlayer = false;         // faction-hunts: the player is the prey
    std::string pattern;                // faction-hunts: the habit folk know of ("on full-moon nights...": leads, rumours, the menu)
    std::vector<std::string> signs;     // faction-hunts: what folk say before it (omens, rumours)
    std::string tag;                    // faction-hunts: how it went as a key ("killed", "no_scent"); `outcome` is the readable line
    std::uint32_t link = 0;             // faction-hunts: what it belongs to (an omen's hunt, the dead man of a rite)
};

// What came of an event (PlannedEvent::result, bit flags): the outcomes every kind shares. A behaviour's own bits are
// in its header (bits 3-7 and 9 are the night crimes', gb/nightcrimes.h); new ones take bits from 16 up.
enum PlannedResult : std::uint32_t {
    RKilled = 1u << 0,     // the target died
    RTaken = 1u << 1,      // the target was carried off
    RStolen = 1u << 2,     // goods or coin taken
    RCaught = 1u << 8,     // one of its men caught or killed
    RHurt = 1u << 10,      // the target was hurt, not killed
};

// What an event leaves behind for the player to find (one vocabulary for every kind). Kept until `until`, then forgotten.
enum class EvidenceKind : std::uint8_t {
    Body,       // a body where it happened (the game lays one out when the player is there)
    Missing,    // someone gone: an empty bed, a door left open
    OpenGrave,  // a grave dug open, the body gone
    Burgled,    // a forced lock, a ransacked room
    Mark,       // a thieves' mark by a door
    Tunnel,     // a hole dug from below, chaurus chitin, livestock torn apart
    Scorch,     // burned ground on a road, a conjurer's circle
    Trail,      // one step of a trail the player can follow (Evidence::step)
    Guards,     // guards doubled on the doors
    Fear,       // townsfolk talking, doors barred
    Note,       // a note left behind
    Carcass,    // faction-hunts: a beast or livestock torn open (the game lays out the animal)
    Count
};
std::string_view toString(EvidenceKind);

struct Evidence {
    std::uint32_t id = 0;
    PlannedId event = 0;
    EvidenceKind kind = EvidenceKind::Note;
    Spot spot;
    std::string text;                   // what the player sees or hears there
    PersonId person = kNoPerson;        // the victim, if the world knows him
    Race race = Race::Nord;             // a body: the victim's race and sex (unnamed)
    bool female = false;
    std::uint32_t gameBase = 0;         // a body: the victim's own actor base (0 = a stand-in by race)
    int step = 0;                       // Trail: 1, 2, 3...
    std::int64_t from = 0, until = 0;
    bool found = false;                 // the player saw it
    std::string place;                  // action-layer: a place key of data/actions.json (a house: its door, container, marker)
    bool placed = false;                // action-layer: the plugin has put it in the world (a door left unlocked, a body laid out)
};

// ---- across the seam -------------------------------------------------------------------------------

// Where the player is, for the planned events. The plugin fills it every tick.
struct PlanContext {
    std::string hold, town;             // town "" outside towns
    std::vector<std::string> locations; // the current Location editor ID and its parents, innermost first
    bool outdoors = true;
    bool night = false;
    bool inQuestScene = false;          // a story scene or dialogue: nothing starts now
    bool inCombat = false;
    std::vector<std::string> busy;      // Location editor IDs a running quest owns right now (nothing placed there)
};

// faction-hunts: one actor of a live scene as its kind dresses it (PlannedHandler::scene): which side he plays (0 the doers,
// 1 their prey or marks: the two sides fight; 2 bystanders and bodies), an actor base or leveled list by editor ID instead
// of his own (a beast form, a hagraven, livestock), a spell he carries, laid out dead. Named actors not in the cast are
// placed as doers.
struct PlannedCast {
    PersonId person = kNoPerson;        // a sim person (none: an unnamed one from `base`)
    int side = 0;
    std::string base, name, ability;
    bool corpse = false;
};

// One event to play live. The game places the actors (SpawnRequests come through GameApi::spawnNear with role
// "planned"), puts the steps to the action layer, watches, and answers with Simulation::plannedEnded.
struct PlannedScene {
    PlannedId id = 0;
    std::string kind, outfitKey;
    Spot spot;
    float progress = 0;                 // 0 just beginning .. 1 nearly over: the player came part-way through
    std::vector<std::string> steps;     // for the action layer, e.g. "goto:spot", "sneak", "enter:home", "cast:InvisibilityVampiric",
                                        // "conjure:ConjureFlameAtronach", "knockout:target", "carry:target", "take:valuables",
                                        // "mark:ShadowMarkLootStone01", "kill:target", "dig", "leave"
    std::uint32_t targetRef = 0;        // the target's actor if the game already has him (0 = none / spawned)
    std::string targetWho;              // the target as text; with no targetRef the game places a stand-in of this race and sex
    Race targetRace = Race::Nord;
    bool targetFemale = false;
    int unnamed = 0;                    // men without names to place beside the named actors (by the outfit's actor bases)
    bool hostile = false;               // its men fall on the player on sight
    bool hint = false;                  // nothing to place: only a word that something is afoot nearby (text)
    float minutes = 0;                  // game minutes it runs before it's done, unless stopped
    std::string text;                   // a line for the player ("" = nothing said)
    // faction-politics
    std::string direction;              // how politics stages it: speech, ambush, brawl, duel, execution... ("" = not politics)
    std::vector<std::string> lines;     // said while it plays, by whoever stands for the doers
    std::vector<PlannedCast> cast;      // faction-hunts: sides, beast forms, a hagraven, a body (see PlannedCast)
};

// How a live event ended, from the game.
struct PlannedReport {
    bool staged = true;                 // false: the game could place no one (the sim resolves it off-screen)
    bool completed = false;             // they did what they came for
    bool interrupted = false;           // stopped: the player, the guards, a fight
    bool byPlayer = false;              // the player (or a follower) did the stopping
    bool targetDead = false;            // the target died in the scene
    bool playerLeft = false;            // the player left before it was over (the sim finishes it)
    int actorsKilled = 0;               // its men killed
    int actorsKilledByPlayer = 0;
    // faction-politics: the sides of a politics scene (SpawnRequest::side)
    int doers = 0;                      // side 0 placed (actorsKilled: how many of them went down)
    int victims = 0, victimsDown = 0;   // side 1
    int captives = 0, captivesDown = 0; // side 3
    bool playerJoined = false;          // the player struck side 1 or 3
};

// What an event kind does. resolve(e, report): report is nullptr when the window passed with the player elsewhere or
// the game couldn't stage it; set e.state (Done / Foiled), e.outcome, e.result and leave evidence (World::leaveEvidence).
// scene: dress a scene for the game (steps, hostility, text); unset = actors walk in and the game watches.
// still: is the event still possible at all (target alive and free, actors able)? false = Void. Unset = always.
// stageable: may it play live now (an INI switch, a quest owning the place)? Unset = yes.
// hint: a word in town while it is under way nearby ("" = none). Unset = none.
struct PlannedHandler {
    std::function<void(PlannedEvent& e, const PlannedReport* report)> resolve;
    std::function<void(const PlannedEvent& e, PlannedScene& scene)> scene;
    std::function<bool(const PlannedEvent& e)> still;
    std::function<bool(const PlannedEvent& e)> stageable;
    std::function<std::string(const PlannedEvent& e)> hint;
};

}  // namespace gb
