#pragma once
// The seam between a game and the living-world simulation.
//
// The game layer (plugin/) only ever talks to a Simulation, and the simulation
// only ever reaches the game through a GameApi. That keeps two things
// swappable without touching the Skyrim code:
//
//   * NativeSimulation (World, this repo's C++ core), and
//   * any other backend, e.g. one that hosts enRAGE's own C# simulation
//     through the .NET runtime, if its author agrees (docs/ADOPTING_ENRAGE.md).
//
// Everything crossing the seam is plain data: ids, strings, enums. No Skyrim
// types, no game pointers.
#include "gb/types.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace gb {

// ---- game -> simulation ------------------------------------------------------

// The game identifies people by its own reference ids; the simulation by PersonId.
struct ActorInfo {
    std::uint32_t gameRef = 0;
    std::uint32_t gameBase = 0;
    std::string gameName;             // what the game calls him ("Bandit Marauder")
    std::vector<std::string> factions;  // the game's faction keys he is in
    Race race = Race::Nord;
    bool female = false;
    bool unique = false;              // a named game NPC: never renamed or given a story
    std::string hold;
};

struct GameEvent {
    enum class Kind : std::uint8_t {
        Met,          // player greeted / talked to / first noticed an actor
        Offense,      // player wronged an actor (offense field)
        Killed,       // actor died (byPlayer says who)
        Downed,       // actor went down but lived (bleedout); spine = crippling hit
        PlayerJailed, PlayerSpared,
        QuestStage,   // a quest reached a stage (quest, stage); no actor
    };
    Kind kind;
    ActorInfo actor;
    Offense offense = Offense::Insult;
    bool byPlayer = false;
    bool spine = false;
    OffenseContext ctx;
    std::string quest;                // QuestStage: quest editor ID
    int stage = 0;
};

struct PlayerState {
    std::string hold;
    bool inTown = false;
    bool inQuestScene = false;
    bool night = false;
    float speed = 0;
};

// ---- simulation -> game ------------------------------------------------------

struct SpawnRequest {
    std::uint32_t requestId = 0;
    PersonId person = kNoPerson;
    std::uint32_t gameBase = 0;       // 0 = let the game pick a fitting actor for outfit/race
    std::string outfitKey;
    Race race = Race::Nord;
    bool female = false;
    std::string displayName;
    Hate hate = Hate::None;
    bool hostile = false;
    bool outlaw = false;              // camps.json "outlaws": the game keeps him out of every crime faction (no bounty)
    std::string role;                 // "" encounter, "guard" at a strongbox, "caravan" rider
};

// ---- camps (world_camps.cpp) ---------------------------------------------------

// What the game layer needs to know about one camp.
struct CampView {
    int index = -1;
    std::string name, hold, location, form, strongbox;  // location: editor ID; form/strongbox: "Plugin.esm:01916F"
    std::string holderKey;            // "" = empty
    bool outlaw = false;              // held by an outlaw outfit
    bool dweller = false;             // held by an outfit that keeps to the dark (the Falmer)
    std::string dark;                 // "hive", "ruin" or "" (the surface)
    std::string gateQuest, gateForm;  // closed until this quest is done ("" = open): no one is taken there, nothing placed
    int gateStage = 0;
    bool hostile = false;             // the holder hates the player (Wanted+) or a nemesis of theirs is on that ground
    bool treasury = false, supplies = false, suppliesBurned = false;
    int treasuryCoin = 0;             // septims its strongbox should hold
    int stocked = 0;                  // septims the game put there and are still in it
    std::uint32_t strongboxRef = 0;
    std::int8_t gameCleared = -1;
};

// What the player did at a camp, reported by the game.
struct CampEvent {
    enum class Kind : std::uint8_t {
        Seen,              // first look at the location's cleared flag (cleared)
        Cleared,           // the location's cleared flag went on (byPlayer: the player was there)
        Reset,             // the game's respawn turned it off again
        CoinStocked,       // amount septims put in the strongbox (ref); 0 = taken out again (treasury moved)
        CoinTaken,         // the player took amount septims from the strongbox
        SuppliesDestroyed, // share (0..1) of the supply cache burned, emptied or its horses killed
        CaravanRaided,     // caravan id: its riders dead or its cargo taken
    };
    Kind kind = Kind::Seen;
    int camp = -1;
    int amount = 0;
    float share = 0;
    std::uint32_t ref = 0;
    std::uint32_t caravan = 0;
    bool cleared = false;
    bool byPlayer = true;
};

// A supply caravan on the road where the player is: the game places a loaded cart and its riders.
struct CaravanEncounter {
    std::uint32_t caravan = 0;
    std::string outfitKey, from, to;
    bool outlaw = false, hostile = false;
    int cargo = 0, coin = 0;
    std::vector<SpawnRequest> riders;  // answer each via Simulation::onSpawned
};

// What a backend may ask of the game. The plugin implements this.
class GameApi {
public:
    virtual ~GameApi() = default;
    virtual void notify(const std::string& text) = 0;                       // top-left message
    virtual void setDisplayName(std::uint32_t gameRef, const std::string& name) = 0;
    virtual void spawnNear(const SpawnRequest& req, float minDist, float maxDist) = 0;  // async; answer via Simulation::onSpawned
    virtual void log(const std::string& line) = 0;
};

// What the game may ask of a backend. NativeSimulation implements this over World.
class Simulation {
public:
    virtual ~Simulation() = default;
    virtual const char* backendName() const = 0;

    // lifetime
    virtual void newWorld(std::uint64_t seed, std::int64_t nowHour) = 0;
    virtual bool load(const std::string& blob, std::string* error) = 0;   // from the save
    virtual std::string save() const = 0;

    // time and events
    virtual void advanceTo(std::int64_t nowHour) = 0;
    virtual void handle(const GameEvent& ev) = 0;
    virtual void tickPlayer(const PlayerState& st, float dtHours) = 0;    // tension, encounters
    virtual void onSpawned(std::uint32_t requestId, std::uint32_t gameRef) = 0;

    // queries the game UI needs
    virtual std::optional<std::string> nameFor(std::uint32_t gameRef) const = 0;
    virtual std::string summary() const = 0;                             // one-paragraph state for logs/console

    // camps, treasuries, supplies, caravans (a backend without them returns nothing)
    virtual std::vector<CampView> camps() const { return {}; }
    virtual void campEvent(const CampEvent& ev) { (void)ev; }
    virtual std::optional<CaravanEncounter> pollCaravan(const PlayerState& st) { (void)st; return std::nullopt; }
    virtual std::vector<SpawnRequest> campGuards(int camp, int count) { (void)camp; (void)count; return {}; }
};

struct WorldData;
struct WorldSettings;
std::unique_ptr<Simulation> makeNativeSimulation(GameApi& api, const WorldData& data, const WorldSettings& settings);

}  // namespace gb
