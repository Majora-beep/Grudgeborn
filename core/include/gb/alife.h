#pragma once
// A-Life (docs/DESIGN.md "A-Life: squads on a road graph"): squads of bandits, patrols, war bands, travellers and
// beasts on a graph of Skyrim's roads and wilds, simulated offline and turned into real actors near the player.
//
// The graph comes from data/alife_graph.json (tools/bake_graph.py, from the masters' navmesh), the squad kinds from
// data/alife.json. The core moves squads in game units on that graph; the game layer only places and reads actors.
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

enum class SquadRole : std::uint8_t { Bandits, Patrol, WarBand, Travellers, Predators, RaidParty, Dragons, Count };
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
};

struct AlifeData {
    std::vector<WorldGraph> graphs;
    std::vector<SquadKind> kinds;
    std::map<std::string, std::string> holdSide;  // hold -> "imperial" / "sons" (the guards' look by default)
    std::vector<std::string> warbandOutfits;      // outfits that send war bands out of their camps
    bool loaded = false;                // both files read: the layer can run
    const SquadKind* kind(std::string_view key) const;
    int graphIndex(std::string_view key) const;
};

// data/alife.json + data/alife_graph.json; either missing: loaded = false (A-Life off). Throws on a broken file.
AlifeData loadAlifeData(const std::filesystem::path& folder);

// ---- squads (saved in the world JSON "alife") ---------------------------------------------------------------------

enum class SquadGoal : std::uint8_t { Hold, Patrol, Travel, Watch, Take, Clear, Hunt, Return, March, Roam, Count };
std::string_view toString(SquadGoal);

struct SquadMember {
    std::uint8_t base = 0;              // index into its kind's bases (0 = the leader's when there is one)
    float health = 1;                   // 0..1; a dead member is removed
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
    std::uint32_t raid = 0;             // RaidParty: the planned raid it marches to (PlannedId)
    int loot = 0;                       // septims' worth taken on the road
    int startSize = 0;                  // members it set out with (a raid party cut below a share of it is broken)
    bool arrived = false;               // reached the end of its path (goal handled next round)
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
    struct Live {                       // where each online squad's leader is now
        SquadId squad = 0;
        float x = 0, y = 0, z = 0;
        bool valid = false;             // false: its actors are unloaded or gone
    };
    std::vector<Live> live;
};

struct SquadMemberOrder {
    int index = 0;                      // the member's index in the squad (reports use it)
    std::string base;                   // "Skyrim.esm:039CFC" ("" = its outfit's spawn base)
    float health = 1;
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
    GraphPoint at;                      // Spawn: where (a navmesh point); Move: unused
    float heading = 0;                  // Spawn: radians, toward its next point
    GraphPoint goal;                    // the point its leader walks to
    bool sandbox = false;               // loiter at the goal instead of travelling (Hold, Watch, Roam at the spot)
    bool ownAi = false;                 // no packages: its own AI (dragons); placed high and far, left to fly
    bool truce = false;                 // they attack nobody (world_standoffs.cpp)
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

// The game tells the sim what came of a squad's actors.
struct SquadReport {
    SquadId squad = 0;
    enum class Kind : std::uint8_t { Spawned, Refused, Died, Offline } kind = Kind::Spawned;
    int member = -1;                    // Died
    bool byPlayer = false;              // Died: the player or a follower
    std::vector<float> health;          // Offline: every member placed, in order (0: dead)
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
