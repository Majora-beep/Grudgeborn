#pragma once
// A-Life (docs/DESIGN.md "A-Life: squads on a road graph"): squads of bandits, patrols, war bands, travellers and
// beasts on a graph of Skyrim's roads and wilds, simulated offline and turned into real actors near the player.
//
// The graph comes from data/alife_graph.json (tools/bake_graph.py, from the masters' navmesh), the squad kinds from
// data/alife.json. The core moves squads in game units on that graph; the game layer only places and reads actors.
#include "gb/jobs.h"
#include "gb/street.h"
#include "gb/types.h"

#include <cstdint>
#include <filesystem>
#include <map>
#include <string>
#include <vector>

namespace gb {

using SquadId = std::uint32_t;
constexpr std::uint32_t kNoNode = 0xFFFFFFFFu;

// ---- the graph ---------------------------------------------------------------------------------------------------

enum class NodeKind : std::uint8_t { Road, Wild, Site };
enum class EdgeKind : std::uint8_t { Road, Gap, Wild, Link };

struct GraphPoint {
    float x = 0, y = 0, z = 0;
};

struct GraphNode {
    GraphPoint p;
    std::uint16_t hold = 0;             // index into WorldGraph::holds
    NodeKind kind = NodeKind::Wild;
};

struct GraphEdge {
    std::uint32_t a = 0, b = 0;
    float length = 0;                   // game units along the polyline
    EdgeKind kind = EdgeKind::Wild;
    std::vector<GraphPoint> poly;       // a road's points from a to b (navmesh centroids); empty = straight
};

struct GraphSite {
    std::uint32_t node = 0;
    std::string location, form, kind, name, hold;  // kind: city, town, settlement, fort, bandit_camp, den...
};

struct WorldGraph {
    std::string key, form;              // "tamriel", "Skyrim.esm:00003C"
    std::vector<GraphNode> nodes;
    std::vector<GraphEdge> edges;
    std::vector<std::vector<std::uint32_t>> adj;   // node -> edges touching it
    std::vector<GraphSite> sites;
    std::map<std::string, int> siteOf;  // Location editor ID (and aliases: a house -> its city) -> site index
    std::vector<std::string> holds;     // hold names, by GraphNode::hold
    std::map<std::pair<int, int>, std::vector<std::uint32_t>> buckets;  // nodes by 8192-unit square (nearest lookups)

    GraphPoint at(std::uint32_t edge, std::uint32_t from, float along) const;  // a point `along` units from `from`
    std::uint32_t nearest(float x, float y, float maxDist = 1e9f) const;      // the closest node (kNoNode: none)
    std::uint32_t edgeBetween(std::uint32_t a, std::uint32_t b) const;        // kNoNode: none
    const std::string& holdOf(std::uint32_t node) const { return holds[nodes[node].hold]; }
};

// ---- squad kinds (data/alife.json) --------------------------------------------------------------------------------

enum class SquadRole : std::uint8_t { Bandits, Patrol, WarBand, Travellers, Predators, RaidParty, Dragons, Hunters, Traders, Count };  // Hunters: after a job of the player's. Traders: to a camp that changed hands
std::string_view toString(SquadRole);

struct SquadKind {
    std::string key;                    // "bandits", "guards", "warband", "travellers", "wolves", "bears", "sabrecats"
    SquadRole role = SquadRole::Bandits;
    std::string name;                   // in text: "bandits", "a wolf pack"
    std::string outfit;                 // its outfit's key ("" = none; "hold_{hold}" = the hold's own guard outfit)
    std::vector<std::string> worlds;    // graph keys it lives in (empty: every one)
    std::vector<std::string> bases;     // leveled actor lists ("Skyrim.esm:039CFC"); empty = its outfit's spawn bases
    std::string leaderBase;             // the first man's ("" = from `bases`)
    std::map<std::string, std::vector<std::string>> basesBySide;  // patrols: "imperial" / "sons" -> bases (by the hold's side)
    std::vector<std::string> homes;     // site kinds it lives at ("bandit_camp", "den", "city"...); "camps" = its outfit's camps
    int sizeMin = 2, sizeMax = 4;
    float power = 1.0f;                 // one healthy member's worth in a fight
    float toughness = 1.0f;             // damage it takes is divided by this (a dragon shrugs off what kills a man)
    float speed = 1.0f;                 // times the walking speed
    float perHold = 1.0f;               // most squads of this kind per hold (rounded; 0 = none)
    float daily = 0.5f;                 // new squads a day per hold, while under the cap
    bool beast = false;                 // wildlife: no outfit, no loot, bodies are carcasses
    int worldMax = 0;                   // most squads of this kind in one worldspace (0: no cap beyond perHold)
    bool hibernates = false;            // stays in its lair through the winter months (bears)
    bool ownAi = false;                 // online: left to its own AI, no travel packages (dragons fly their own way)
    bool remains = true;                // its dead are laid out where it fell offline (not dragons: no free souls)
    bool scavenges = false;             // feeds on the fresh dead of offline fights (wolves)
    std::string gate;                   // "dragonborn": only once Dragon Rising (MQ104) is done
    std::vector<std::string> outfits;   // war bands: these outfits' instead of AlifeData::warbandOutfits
    bool marches = true;                // war bands: may set out to take a camp
};

// While one of the game's quests stirs them up, some outfits are about more (world_surges.cpp, alife.json "surges").
struct Surge {
    std::string key;
    std::vector<std::string> outfits;
    std::vector<QuestGate> from, until; // any of them
    int days = 0;                       // over after so many (0: only by `until`)
    float squads = 1, raids = 1, hunts = 1;  // times as many bands, raids, vampires' night hunts
    std::string text, endText;          // told when it begins and ends
};

// Who goes out with animals (alife.json "animals"): no men of the outfit, no names, no page.
struct SquadAnimal {
    std::string base;                   // "Dawnguard.esm:018B30"
    std::vector<std::string> with;      // squad kinds or outfits
    QuestGate needs;                    // only once this quest got there
    float chance = 0;                   // of a squad having them
    int min = 1, max = 1;
};

// What squads go out to gather, and what they may find (data/alife.json "goods").
struct SquadGood {
    std::string form;                   // "Skyrim.esm:03AD74"
    std::string one, many;              // "a wolf pelt", "wolf pelts"
    std::string from;                   // "wild", "mine", "ruin"; "find": a thing worth racing for
    int value = 0, min = 1, max = 1;
};

struct AlifeData {
    std::vector<SquadGood> goods;
    std::vector<WorldGraph> graphs;
    std::vector<SquadKind> kinds;
    std::map<std::string, std::string> holdSide;  // hold -> "imperial" / "sons" (the guards' look by default)
    std::vector<std::string> warbandOutfits;      // outfits that send war bands out of their camps
    std::vector<Surge> surges;
    std::vector<SquadAnimal> animals;
    std::map<std::string, float> riders;          // squad kind or outfit -> the share of its small squads on horseback
    bool loaded = false;                // both files read: the layer can run
    const SquadKind* kind(std::string_view key) const;
    int graphIndex(std::string_view key) const;
};

// data/alife.json + data/alife_graph.json; either missing: loaded = false (A-Life off). Throws on a broken file.
AlifeData loadAlifeData(const std::filesystem::path& folder);

// ---- squads (saved in the world JSON "alife") ---------------------------------------------------------------------

// Help: to a fight under way (Squad::helps). Scavenge: to the dead of one (Squad::carrion). Gather: pelts, ore, what a
// ruin holds. Follow: the player's own men, to him.
enum class SquadGoal : std::uint8_t { Hold, Patrol, Travel, Watch, Take, Clear, Hunt, Return, March, Roam, Sell, Help, Scavenge, Gather, Follow, Count };
std::string_view toString(SquadGoal);

// A thing one of a squad's men wears, or carries off the dead.
struct SquadItem {
    std::string form;                   // "Skyrim.esm:013982"
    int count = 1;
    int value = 0;                      // septims each
    bool loot = false;                  // taken off the dead: sold when they reach a town
};

// One man of a squad, the same man for as long as he lives (world_squadmen.cpp): who he is, his kills, what he carries.
struct SquadMember {
    std::uint8_t base = 0;              // index into its kind's bases (0 = the leader's when there is one)
    float health = 1;                   // 0..1; a dead member is removed
    std::uint32_t id = 0;               // his own number for life (0: not given yet, or a beast's)
    std::string name;
    Race race = Race::Nord;
    bool female = false;
    bool seen = false;                  // the game placed him once: race, sex and name are its own from then on
    bool known = false;                 // the player has seen or heard of him by name
    int kills = 0;
    int gold = 0;
    std::vector<SquadItem> items;       // his own gear as the game last saw it, and loot
};

struct Squad {
    SquadId id = 0;
    std::string kind;
    OutfitId outfit = kNoOutfit;
    std::uint8_t world = 0;             // AlifeData::graphs index
    std::vector<SquadMember> members;
    // Position: at node `at`, or on edge `edge` (kNoNode: none) `along` units from `at`.
    std::uint32_t at = 0;
    std::uint32_t edge = kNoNode;
    float along = 0;
    std::vector<std::uint32_t> path;    // nodes still to reach, next first
    SquadGoal goal = SquadGoal::Hold;
    int home = -1;                      // site index of its home (-1: none, a beast's lair is `lair`)
    std::uint32_t lair = kNoNode;       // a beast's lair node (a den's node or a wild node)
    int target = -1;                    // site index it is going to (Travel, Take, Clear, March)
    SquadId prey = 0;                   // Hunt: the squad it is after
    std::int64_t until = 0;             // the goal ends by this hour (Hold, Watch, Roam)
    std::int64_t born = 0;
    std::int64_t lastFight = -100000;
    double movedAt = 0;                 // game hour (fractional) its position is good for
    float morale = 1;                   // 0..1: low sends it home
    bool online = false;                // real actors in the game now
    std::int64_t retryAt = 0;           // the game could not place it: not before this hour
    std::uint32_t raid = 0;             // RaidParty, or a war band on a march (world_squadwar.cpp): the planned raid (PlannedId)
    std::uint32_t helps = 0;            // Help: the fight it hurries to (SquadBattle::id)
    bool helpsA = false;                // ...on the side of the one who began it
    std::uint32_t carrion = 0;          // Scavenge: whose dead it goes to (Remains::id)
    int loot = 0;                       // septims' worth of loot its men carry now (the sum over them)
    std::uint32_t battle = 0;           // the fight it is in (SquadBattle::id; 0: none): it stays where it is
    GraphPoint was;                     // where it stood some hours ago (what a rumour still says)
    std::int64_t wasAt = -1;            // ...the hour of that (-1: not noted yet)
    int startSize = 0;                  // members it set out with (a raid party cut below a share of it is broken)
    bool settled = false;               // a trader: he has set up at his camp
    bool arrived = false;               // reached the end of its path (goal handled next round)
    int animalsLost = 0;                // of the animals it had with it (world_surges.cpp squadAnimals)
};

// An offline fight under way: a round every so often, so the player can walk into the middle of it.
struct SquadBattle {
    std::uint32_t id = 0;
    SquadId a = 0, b = 0;               // a fell on b
    std::uint8_t world = 0;
    GraphPoint p;                       // between them
    std::string aName, bName;           // as they were when it began
    float aStart = 0, bStart = 0;       // their strength then
    int round = 0;
    double next = 0;                    // the game hour of its next round
    std::int64_t at = 0;                // the hour it began
    bool aRout = false, bRout = false;
    int aDead = 0, bDead = 0;           // in all, so far
    std::vector<SquadMember> aFell, bFell;  // the dead not laid out as Remains yet
    std::vector<PersonId> named;        // the named dead, both sides
    bool met = false;                   // the player came upon it: the game fights it out now
    bool dragonDown = false;
    bool stripped = false;              // not saved: the winners robbed the dead they are laying now
    struct Helper {                     // a squad that came to one side's help (world_squadwar.cpp)
        SquadId squad = 0;
        bool forA = false;
        std::string name;
        std::vector<SquadMember> fell;  // its dead not laid out yet
    };
    std::vector<Helper> helpers;
    int extra = 0;                      // rounds more than usual: someone came and it goes on
    bool asked = false;                 // someone ran for help and found the player
    bool promised = false;              // ...and the player said he would come
    bool forA = false;                  // ...to this side's help
};

// Bodies of an offline fight, for the game to lay out when the spot loads.
struct Remains {
    std::uint32_t id = 0;
    std::uint8_t world = 0;
    GraphPoint p;
    std::string kind;                   // squad kind of the dead
    OutfitId outfit = kNoOutfit;
    std::vector<std::uint8_t> bases;    // one per body (index into the kind's bases)
    std::vector<PersonId> named;        // the named dead among them (laid out in their own looks, by name)
    std::vector<std::uint32_t> men;     // the squad men's own numbers, one per body (0: nobody in particular)
    bool stripped = false;              // the winners went through their pockets and took what was worth taking
    std::int64_t at = 0;                // the hour of the fight
    std::int64_t until = 0;
    bool laid = false;
    bool scorched = false;              // a dragon killed them: burnt bodies, smoke while fresh
    bool bones = false;                 // a dragon brought down: its bones, not bodies
    bool wagon = false;                 // a cart robbed here: its wreck stands among them
    float heading = 0;                  // ...turned this way
    std::string scavenger;              // kind key of the beasts feeding on them ("" = none)
    std::uint8_t scavengers = 0;        // how many
};

// A bandit camp or a den: who lives there now (A-Life's own; outfit camps stay world_camps.cpp's).
struct SiteHold {
    SquadId squad = 0;                  // its garrison (0: empty)
    std::int64_t emptyUntil = 0;        // cleared: nobody moves in before this hour
    bool byGuards = false;              // the guards cleared it off-screen: the game's own occupants still stand there
    bool settled = false;               // ... and the game has laid them dead (once per clearing)
    bool taken = false;                 // its new holders are not the game's own occupants: they are placed there themselves
    std::int64_t since = 0;             // taken: from this hour on (a trader comes after some days)
    std::int64_t settledAt = 0;         // the hour the game laid them dead (its respawn brings them back: laid again)
};

// ---- what the player knows of the squads (world_squadmap.cpp; saved) -------------------------------------------------

enum class SquadSource : std::uint8_t { Seen, Own, Ally, Prisoner, Guard, Traveller, Rumour, Count };
std::string_view toString(SquadSource);

// What he last saw or heard of one squad: right when he learned it, not since.
struct SquadSighting {
    SquadId squad = 0;
    std::string kind, name;             // "bandits", "the guards of Whiterun"
    OutfitId outfit = kNoOutfit;
    std::uint8_t world = 0;
    GraphPoint p;
    float radius = 0;                   // 0: seen on the spot; else somewhere within this
    std::int64_t hour = 0;              // the hour they were there
    int count = 0;                      // 0: he does not know how many
    std::string doing;                  // "on the road to Riften" ("" = he does not know)
    SquadSource source = SquadSource::Seen;
    std::string from;                   // "a guard of Whiterun", "the innkeeper"
};

// ---- across the seam --------------------------------------------------------------------------------------------

// INI [ALife].
struct AlifeRules {
    bool enabled = true;
    bool online = true;
    bool bandits = true, patrols = true, warBands = true, travellers = true, wildlife = true, raidParties = true;
    bool remains = true;
    bool namedDeaths = true;            // INI bNamedDeaths: an outfit's named men can die in off-screen fights
    bool aftermath = true;              // INI bAftermath: scorched dead, dragon bones, scavengers, cleared camps' dead
    bool dragons = true;                // INI bDragons: dragons from their lairs, once Dragon Rising is done
    int maxSquads = 4, maxActors = 16;
    bool members = true;                // INI bLastingMembers: the same men each time, by name, with what they carry
    bool looting = true;                // INI bLooting: squads strip the dead and sell it in town
    bool midFight = true;               // INI bMidFight: fights take a while off-screen and can be walked into
    bool campOwners = true;             // INI bCampOwners: a captured camp shows its new owners
    bool marches = true;                // INI bMarches: war bands march on camps and take them
    bool safeguards = true;             // INI bFactionSafeguards: nobody stays short of men or coin for long
    bool landMatters = true;            // INI bLandMatters: more camps, more recruits; fewer, fewer
    bool reinforce = true;              // INI bReinforcements: fights draw in friends, and beasts and robbers to the dead
    bool helpCalls = true;              // INI bCallsForHelp: someone runs to the player from a fight under way
    bool rivals = true;                 // INI bRivalHunters: others go after the player's jobs
    bool tagAlong = true;               // INI bTagAlong: walk with a squad
    bool squadWork = true;              // INI bSquadWork: work from any squad
    bool gathering = true;              // INI bGathering: pelts, ore, ruins, and finds worth racing for
    bool campTraders = true;            // INI bCampTraders
    bool surges = true;                 // INI bQuestSurges: quests stir factions up (world_surges.cpp)
    bool animals = true;                // INI bPatrolAnimals: some squads have dogs, wolves, trolls with them
    bool riders = true;                 // INI bRiders: some small patrols are on horseback
    bool remnants = true;               // INI bWarRemnants: the army that loses the civil war shrinks to a few diehards
    bool ownSquad = true;               // INI bOwnSquad: men of the player's own, with rank enough
    bool farSigns = true;               // INI bFarSigns: battle heard, smoke seen from afar
    bool map = true;                    // INI bSquadMap: the squad map and the rankings in the menu
    float spawnScale = 1.0f;
    float onlineRadius = 0;             // game units; 0 = rules_alife.h
};

// Where the player is, every poll.
struct AlifeContext {
    std::string world;                  // graph key ("tamriel"), "" = none of ours (an interior, another worldspace)
    float x = 0, y = 0, z = 0;
    bool outdoors = true;
    double hours = 0;                   // game hours (fractional, the sim's clock: fromSkyrimHours)
    float secondsPerHour = 180;         // real seconds per game hour (3600 / timescale)
    std::vector<std::string> busy;      // Location editor IDs a running quest owns now: nothing goes online there
    int gold = 0;                       // the player's coin
    bool calm = true;                   // nobody is fighting him, no menu is open: he can be spoken to
    struct Live {                       // where each online squad's leader is now
        SquadId squad = 0;
        float x = 0, y = 0, z = 0;
        bool valid = false;             // false: its actors are unloaded or gone
        bool seen = false;              // the player can see one of them
        int standing = 0;               // how many are alive (0 with seen false: not told)
    };
    std::vector<Live> live;
};

struct SquadMemberOrder {
    int index = 0;                      // the member's index in the squad (reports use it)
    std::string base;                   // "Skyrim.esm:039CFC" ("" = its outfit's spawn base)
    float health = 1;
    std::uint32_t man = 0;              // his own number: the game keeps one body for him (0: anyone)
    std::string name;
    int gold = 0;
    std::vector<SquadItem> loot;        // what he took off the dead and still carries
};

// What the game should do with one squad now.
struct SquadOrder {
    enum class Kind : std::uint8_t { Spawn, Move, Despawn };
    Kind kind = Kind::Move;
    SquadId squad = 0;
    std::string kindKey, outfitKey, name;
    bool beast = false, outlaw = false;
    bool hostileToPlayer = false;       // falls on the player on sight
    std::vector<SquadMemberOrder> members;  // Spawn
    std::string horse;                  // Spawn: each rides one of these ("EncHorseSaddledBlack"; "" = on foot)
    std::vector<std::string> animals;   // Spawn: with them ("Dawnguard.esm:018B30")
    GraphPoint at;                      // Spawn: where (a navmesh point); Move: unused
    float heading = 0;                  // Spawn: radians, toward its next point
    GraphPoint goal;                    // the point its leader walks to
    bool run = false;                   // the player's own men, catching up with him
    bool sandbox = false;               // loiter at the goal instead of travelling (Hold, Watch, Roam at the spot)
    bool ownAi = false;                 // no packages: its own AI (dragons); placed high and far, left to fly
    bool truce = false;                 // they attack nobody (world_standoffs.cpp)
    SquadId foe = 0;                    // in the middle of a fight with this squad (Move: come to help against it)
    bool camp = false;                  // Spawn: the new owners of a captured camp, at home in it
};

// ---- standoffs (world_standoffs.cpp) ----
struct StandoffView {
    std::uint32_t id = 0;
    SquadId a = 0, b = 0;
    std::string aName, bName;
    GraphPoint spot;                    // between them
};
struct StandoffNow {                    // the game's look at it, every second or so
    double seconds = 0;
    float metres = 1e9f;                // from the player to the spot
    int aMen = 0, bMen = 0;
    bool fighting = false;
};
struct StandoffStep {
    enum class Kind : std::uint8_t { None, Say, Ask, Fight, Leaves } kind = Kind::None;
    bool first = true;                  // whose leader speaks (and, Leaves, who leaves): a's, else b's
    bool both = false;                  // Leaves: all of them
    std::string line, gesture, notice;
    StreetAsk ask;                      // Ask: World::standoffAnswer
    SquadId with = 0;                   // the player stands with these
};

// ---- met on the road (world_squadmeet.cpp) ----
// Someone who ran from a fight to find help: the game places him out of sight and lets him run to the player.
struct Messenger {
    std::uint32_t id = 0;               // the fight (SquadBattle::id)
    std::string base, outfitKey;        // "Skyrim.esm:073FC2" ("" = one of that outfit's)
    GraphPoint from;                    // where the fight is
    std::string line;                   // what he calls out
};
// One of a squad (or a messenger) wants something of the player: a box with buttons.
struct RoadAsk {
    std::uint32_t id = 0;
    SquadId squad = 0;                  // whose leader speaks (0: the messenger)
    std::string line, text;
    std::vector<std::string> buttons;
};
struct RoadAnswer {
    bool trade = false;                 // open his wares
    std::string line;                   // said by the one who asked
    std::string notice;
    int gold = 0;                       // the player gets (or pays: negative)
    SquadId fights = 0;                 // these go for the player now
    std::vector<std::pair<std::string, int>> gives, takes;  // form (or item editor ID), count
};
// What a fight too far to see is heard as.
struct FarSign {
    std::uint32_t id = 0;               // the fight
    std::string kind;                   // "men", "beasts", "dragon"
    GraphPoint p;
    float distance = 0;
};
// Something worth having at a ruin's door: the game puts a chest with it there and says when it was taken.
struct FindView {
    std::uint32_t id = 0;
    std::string form, name;
    GraphPoint p;
};
// The player's own men (world_squadlife.cpp), for the menu.
enum class SquadTask : std::uint8_t { Muster, Follow, Patrol, Hold, Raid, Dismiss };
struct SquadCommand {
    struct Target { std::string location, name, hold, holder; };
    bool can = false, mustered = false;
    std::string outfit, outfitKey, why; // why: not now
    int cost = 0, men = 0;
    SquadTask task = SquadTask::Follow;
    std::string doing, place;
    std::vector<std::string> names;
    std::vector<Target> holds, raids;
};
struct SmokeView {
    std::uint32_t id = 0;
    GraphPoint p;
};

// The game tells the sim what came of a squad's actors.
struct SquadReport {
    SquadId squad = 0;
    enum class Kind : std::uint8_t { Spawned, Refused, Died, Offline, AnimalDied } kind = Kind::Spawned;
    int member = -1;                    // Died
    bool byPlayer = false;              // Died: the player or a follower
    std::vector<float> health;          // Offline: every member placed, in order (0: dead)
    SquadId killer = 0;                 // Died: the squad of whoever killed him (0: none of them)
    int killerMember = -1;
    struct Man {                        // Spawned: who the game made of him; Offline: what he carries
        bool valid = false;
        std::uint32_t ref = 0;          // Spawned: his reference in the game
        Race race = Race::Nord;
        bool female = false;
        std::string name;               // another mod's name for him ("" = none)
        int gold = 0;
        std::vector<SquadItem> items;
    };
    std::vector<Man> men;               // by member index (empty: not told)
    GraphPoint p;                       // Offline: where the leader is (snapped to the graph)
    bool valid = false;                 // Offline: p is good
};

struct RemainsView {
    std::uint32_t id = 0;
    GraphPoint p;
    std::string kind, outfitKey;
    bool beast = false;
    std::vector<std::string> bases;
    // The named dead among them, laid out as themselves (a body of their own base, by name; not their kept body).
    struct Named {
        PersonId person = kNoPerson;
        std::uint32_t gameBase = 0;     // 0 = never met: the outfit's own list
        std::string name;
        Race race = Race::Nord;
        bool female = false;
    };
    std::vector<Named> named;
    std::vector<std::uint32_t> men;     // one per base: the squad man's own number (0: anyone)
    bool stripped = false;              // robbed: no coin, no weapon worth taking left on them
    bool scorched = false;              // burnt (a dragon's kill)
    bool smoke = false;                 // still smouldering (scorched and fresh)
    bool bones = false;                 // a dragon's bones: no bodies
    bool wagon = false;                 // the wreck of a robbed cart, its chest broken open
    float heading = 0;
    std::vector<std::pair<std::string, int>> leftovers;  // what the robbers left in it: form, count
    std::vector<std::string> scavengers;  // beasts feeding on the dead (bases), placed alive
};

// A bandit camp the guards cleared off-screen, near the player: the game's own occupants should lie dead there.
struct ClearedCampView {
    std::string location;               // its Location editor ID
    GraphPoint p;                       // its node
};

// ---- for the menu (world_squadmap.cpp): only what the player's character would know ----
struct SquadMark {
    SquadId squad = 0;
    std::string name, side;             // side: "friend", "neutral", "foe"
    std::string outfit;                 // its outfit's name ("" = none, or he does not know whose they are)
    bool beast = false;
    int hours = 0;                      // how old the word is
    std::string icon;                   // "bandits", "guards", "warband", "travellers", "beast", "dragon"
    std::string place, count, doing;    // "near Riverwood", "4 men" / "a few", "on the road to Riften"
    std::string when, source;           // "3 hours ago", "seen by you"
    float x = 0, y = 0, radius = 0;
    float fresh = 1;                    // 1 now .. 0 forgotten
    bool now = false;                   // in sight at this moment
    bool own = false;                   // the player's own men
};
struct SquadMap {
    std::string world, name;            // graph key, "Skyrim"
    bool here = false;                  // the player is on it
    float x = 0, y = 0;                 // ...there
    std::vector<SquadMark> marks;       // freshest last (drawn on top)
    std::string find, findPlace;        // what is said to lie in a ruin here ("" = he has heard of nothing), and which
    float findX = 0, findY = 0;
};
// The land the marks lie on: drawn from the road graph.
struct SquadGround {
    std::string world, name;
    float x0 = 0, y0 = 0, x1 = 0, y1 = 0;                   // game units
    std::vector<std::vector<GraphPoint>> roads;
    std::vector<std::vector<GraphPoint>> land;              // dots by height: low, middle, high
    struct Place { std::string name, kind; float x = 0, y = 0; };
    std::vector<Place> towns, holds;                        // kind: "city", "town"; holds: where their names go
};
struct StandingNews {
    std::string day, text;              // "20th of Last Seed", what he heard
};
struct FactionStanding {
    int place = 0;
    OutfitId id = kNoOutfit;            // of one he knows
    std::string key, name, side;        // name "" with known false: "unknown"
    bool known = false;
    float share = 0;                    // its strength against the strongest, 0..1
    int men = 0, camps = 0;
    std::string word;                   // "Strong"...
    int moved = 0;                      // places won (+) or lost (-) this last week
    PersonId leader = kNoPerson;        // whoever leads them, if he knows him
    std::string leaderName;
    std::vector<std::pair<std::string, std::string>> foes, friends;  // key and name: the wars they are in, their sworn allies
    std::vector<StandingNews> news;     // the last he heard of them
};
struct FighterStanding {
    int place = 0;
    bool known = false, player = false;
    std::string name, outfit, title;    // title: "captain of the Forsworn", "a bandit"
    PersonId person = kNoPerson;        // a named man's page
    int score = 0, kills = 0;
    std::string where;                  // last he was heard of ("" = unknown)
    std::string outfitKey;
    int threat = 0;                     // 1..5, the stars on his card
    bool bySight = false, nemesis = false;  // bySight: his face may be shown
    int met = 0, beaten = 0, beatYou = 0;   // between him and the player
    std::vector<StandingNews> news;
};
struct Rankings {
    std::vector<FactionStanding> factions;
    std::vector<FighterStanding> fighters;  // the twenty best
};

// One squad, for the console and the log.
struct SquadView {
    SquadId id = 0;
    std::string kind, outfit, world, hold, goal, place;  // place: "near Riverwood"
    int members = 0;
    float strength = 0;
    float x = 0, y = 0;
    bool online = false;
};

}  // namespace gb
