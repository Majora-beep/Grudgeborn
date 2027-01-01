#pragma once
// Raids between outfits (core/src/world_raids.cpp, data/raids.json): one outfit plans to fall on another's camp,
// caravan, home, mine, farm, temple, stores or leader. Each raid is a planned event (gb/planned.h, kind "raid"): a real
// place, a time window, the raiders and a motive. The player can find out (rumours, a frightened target, scouts,
// overheard plans, a courier's orders, a debtor's tip, interrogation leads, the menu) and intervene: warn the target,
// fight beside the defenders, ambush the raiders on the march, kill their leader beforehand, burn their supplies, or
// join the raid. Missed, the sim resolves it and leaves the evidence. Standing moves through the favour ledger.
#include "gb/types.h"

#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace gb {

using PlannedId = std::uint32_t;  // gb/planned.h

// What a raid falls on.
// Field (crowd-engine-compat): a pitched battle of a running war on its contested ground; both warbands march.
enum class RaidTarget : std::uint8_t { Camp, Caravan, Home, Mine, Farm, Temple, Stores, Leader, Field, Count };
// Why: a running war, an old grievance, plunder, an ally at war asked for it, a contract (raid_fort...), or the law
// purging an outlaw camp (what camps-hideouts' lawful raids became). Ground: a war band marches to take a camp and keep
// it (world_squadwar.cpp).
enum class RaidMotive : std::uint8_t { War, Revenge, Loot, Ally, Contract, Purge, Ground, Count };
// How the player came to know of it.
enum class RaidSource : std::uint8_t { None, Rumour, Frightened, Scouts, Overheard, Courier, Debtor, Lead, Asked, Menu, Count };
// Where the player stands in it.
enum class RaidSide : std::uint8_t { None, Defend, Raid };
// How it ended.
enum class RaidEnd : std::uint8_t { Pending, Success, Repelled, CalledOff, Foiled, Count };

std::string_view toString(RaidTarget);
std::string_view toString(RaidMotive);
std::string_view toString(RaidSource);
std::string_view toString(RaidEnd);

// A place worth raiding that is no camp (data/raids.json "places"). Every Location editor ID is checked against the
// masters (tools/list_records.py LCTN, parents by the location's PNAM).
struct RaidPlace {
    std::string name, owner;            // owner: outfit key whose place it is
    RaidTarget kind = RaidTarget::Home;
    std::string hold, town;             // town "" outside towns
    std::string location, form;         // Location editor ID; "Skyrim.esm:018E3A"
    int guards = 3;                     // who stands there on an ordinary night
    bool quest = false;                 // a quest runs through it: raided, never emptied, nobody named dies there
};

// Lore preying (data/raids.json "preys"): who raids whom without a war, on what, and why.
struct RaidPrey {
    std::string raider, target;         // outfit keys
    std::vector<RaidTarget> on;         // what they go for
    float weight = 1;                   // relative to the base rate
    std::string why;
};

struct RaidData {
    std::vector<RaidPlace> places;
    std::vector<RaidPrey> preys;
    std::vector<std::string> never;     // outfit keys that never raid (beyond Powers, broods and hordes)
    std::map<std::string, std::string> spawnBases;  // outfit key -> leveled list "Skyrim.esm:0xxxxx" for unnamed raiders
    bool loaded = false;
};
// data/raids.json (optional: missing file = only wars, grievances and the law's purges plan raids).
RaidData loadRaidData(const std::filesystem::path& folder);

// INI [Raids].
struct RaidRules {
    bool enabled = true;
    bool live = true;                   // play raids (and marches) in front of the player
    float rate = 1.0f;                  // multiplies how often raids are planned
    bool signs = true;                  // rumours, scouts, couriers, overheard plans
    bool askHelp = true;                // a target that learns of it asks the player for help
    bool lawful = true;                 // the law's purges of outlaw camps go through raids (else camps-hideouts' own)
    // crowd-engine-compat: war battles planned ahead and played live (Field raids), and chance skirmishes
    bool battles = true;                // a war's battle is planned on its contested ground (else settled at once, off-screen)
    bool skirmishes = true;             // patrols of two sides at war may clash where the player walks in their contested hold
    int battleMenMax = 12;              // most unnamed men one side brings (the plugin raises it when Crowd Engine is loaded)
};

// Hooks into other branches. Unset, raids fall back on relations and nothing else.
struct RaidHooks {
    std::function<bool(OutfitId)> member;                    // player-membership: is the player one of them?
    std::function<std::vector<OutfitId>(OutfitId)> allies;   // faction-alliances: who stands with them
};

// How it went, from the game.
struct RaidReport {
    bool staged = true;                 // false: no one could be placed (the sim settles it)
    bool march = false;
    bool playerLeft = false;
    int raidersPlaced = 0, raidersKilled = 0, raidersKilledByPlayer = 0;
    int defendersPlaced = 0, defendersKilled = 0, defendersKilledByPlayer = 0;  // killed: or, for whoever the game lets nobody kill, beaten
    bool leaderKilledByPlayer = false;  // the raid's lead fell to the player
    bool timeUp = false;                // its minutes ran out with raiders still standing
};

// One raid (saved under "raids"; the place, window and people are the planned event's).
struct Raid {
    PlannedId event = 0;
    OutfitId raiders = kNoOutfit, target = kNoOutfit;
    RaidTarget kind = RaidTarget::Camp;
    RaidMotive motive = RaidMotive::Loot;
    int camp = -1;                      // Camp / Stores / Leader: index into World::camps()
    std::uint32_t caravan = 0;          // Caravan
    int place = -1;                     // Home / Mine / Farm / Temple: index into RaidData::places
    PersonId leader = kNoPerson;        // Leader: the man they mean to kill
    std::uint32_t contract = 0;         // Contract: the job it carries out (jobs.h JobId)
    std::vector<OutfitId> raiderAllies, targetAllies;  // drawn in by alliances
    int allyMen = 0;                    // men the raiders' allies send
    bool prepared = false;              // the target learned of it: more guards
    bool askedPlayer = false;           // ...and asked the player for help
    bool helpAccepted = false;
    bool helpOffered = false;           // the request is waiting for the player's answer
    RaidSource known = RaidSource::None;  // how the player learned of it (None: he doesn't know)
    std::int64_t knownAt = 0;
    RaidSide side = RaidSide::None;
    bool warned = false;                // the player warned the target
    bool marchMet = false;              // the raiders on the march were put in front of the player
    bool courierSent = false;           // a courier with the orders rode (the game may have placed him)
    bool scouted = false, overheard = false, rumoured = false, frightened = false;  // signs given (each once)
    bool suppliesAtPlan = true;         // the raiders' supplies were whole when it was planned
    int playerKills = 0;                // raiders the player killed (march, scene or beforehand)
    int playerKillsDefenders = 0;
    RaidEnd end = RaidEnd::Pending;
    bool byPlayer = false;              // the player decided how it ended
    std::int64_t ended = 0;
    RaidReport lastReport;              // not saved: the live scene's report, read when the planned model settles it
    bool reported = false;
    // crowd-engine-compat: a Field battle's other warband (the event's actors and unnamed are the attackers')
    int defMen = 0;                     // the defenders' unnamed men (their allies' included)
    std::vector<PersonId> defNamed;     // the defenders' named men
    bool skirmish = false;              // two patrols met by chance (no signs, a few men, settled lightly)
};

// What the menu and other systems see of a raid.
struct RaidView {
    std::uint32_t id = 0;               // the planned event's id
    std::string raiders, raidersKey, target, targetKey, place, hold, motive, kind, verb, outcome;
    std::int64_t from = 0, until = 0;
    bool known = false;
    std::string source;                 // how the player knows
    bool prepared = false, askedPlayer = false, helpOffered = false, warned = false;
    std::string side;                   // "defend", "raid", ""
    int raiderCount = 0;                // named + unnamed + allies' men
    std::string end;                    // "pending", "success"...
    bool canWarn = false, canJoin = false;
};

// A sign the game shows the player now (text, and for a courier one man to place on the road).
struct RaidSign {
    std::uint32_t id = 0;               // the planned event
    RaidSource source = RaidSource::Rumour;
    std::string text;
    std::string outfitKey;              // Courier: whose rider to place
    PersonId courier = kNoPerson;       // Courier: a named man to send, if the world has one placeable
};

// A request for help the game puts in a message box: help the defenders, or turn it down.
struct RaidOffer {
    std::uint32_t id = 0;
    std::string from, fromKey, text;
    std::int64_t opens = 0, until = 0;  // the raid's window
};

// One raid (or march) to play live. The planned event's scene carries the place; this carries both sides.
struct RaidStage {
    std::uint32_t id = 0;
    bool march = false;                 // the raiders on the road before the window: an ambush, no defenders placed
    std::string raidersKey, targetKey, place, hold;
    RaidTarget kind = RaidTarget::Camp;
    int unnamedRaiders = 0;             // placed by the raiders' actor bases, beside the named ones
    int extraDefenders = 0;             // placed by the target's bases (prepared, allies); the place's own people defend too
    std::vector<std::string> raiderAllyKeys, defenderAllyKeys;  // bands joining in (their factions are added)
    bool raidersHostile = false;        // the raiders fall on the player on sight (they hate him, or he defends)
    bool defendersHostile = false;      // the defenders do (he joined the raid)
    float progress = 0;
    float minutes = 0;
    std::string text;
    int minDefenders = 0;               // at least this many on their feet to meet it: the plugin makes up what the place lacks outside
    std::string location;               // the place's Location, for "is he still there" ("" = a road, a field)
    bool withDefenders = false;         // crowd-engine-compat: the player stands with the defenders (they are his side)
};

// What the player may do about a raid he knows of (Simulation::raidAct).
enum class RaidAct : std::uint8_t { Warn, Join, AcceptHelp, RefuseHelp };

}  // namespace gb
