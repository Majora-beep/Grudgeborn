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
#include "gb/reputation.h"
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

// One of the player's followers, as the game describes him.
struct FollowerInfo {
    std::uint32_t gameRef = 0;        // 0 = no follower involved
    std::uint32_t gameBase = 0;
    std::string name;
    bool female = false;
    std::string where;                // FollowerStatus: where he was left (a town or hold)
};

struct GameEvent {
    enum class Kind : std::uint8_t {
        Met,          // player greeted / talked to / first noticed an actor
        Offense,      // player wronged an actor (offense field)
        Killed,       // actor died (byPlayer says who)
        Downed,       // actor went down but lived (bleedout); spine = crippling hit
        PlayerJailed, PlayerSpared,
        QuestStage,   // a quest reached a stage (quest, stage); no actor
        FollowerStatus,  // a follower joined (with = true) or was dismissed (follower); no actor
        FollowerHurt,    // actor hit or beat down (downed) the follower
        Witnessed,       // actor saw the player commit `crime` at `place` (hold in ctx)
        Intimidated,     // the player intimidated actor (Speech)
        Bribed,          // the player bribed actor
        GoodDeed,        // `deed` at `place`; actor = the one helped (optional: gameRef 0)
        Kindness,        // offense = Drink / Coin / Gift to actor at `place`
        MainQuest,       // the main quest is at `quest` (stage, with = completed); no actor
    };
    Kind kind;
    ActorInfo actor;
    Offense offense = Offense::Insult;
    bool byPlayer = false;
    bool spine = false;
    OffenseContext ctx;
    std::string quest;                // QuestStage: quest editor ID
    int stage = 0;
    // Offense / Killed done by a follower (follower.gameRef != 0); alsoPlayer = the player joined in (shared blame).
    // FollowerStatus / FollowerHurt: the follower concerned.
    FollowerInfo follower;
    bool alsoPlayer = false;
    bool with = false;                // FollowerStatus
    bool downed = false;              // FollowerHurt
    Crime crime = Crime::Assault;     // Witnessed
    Deed deed = Deed::Rescue;         // GoodDeed
    std::string place;                // town, or hold outside towns
    std::string campName;             // GoodDeed CampCleared: the location cleared
};

// How a place sees the player (for logs now, the map/UI later).
struct PlaceStanding {
    std::string place;
    float renown = 0, infamy = 0, fear = 0;
    std::string word;                 // "admired", "feared"...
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
    std::uint32_t targetRef = 0;      // he came for this follower: attack him (0 = the player, as usual)
    std::uint32_t avengerRef = 0;     // a follower who wants him dead: that follower goes for him on sight
};

// What a backend may ask of the game. The plugin implements this.
class GameApi {
public:
    virtual ~GameApi() = default;
    virtual void notify(const std::string& text) = 0;                       // top-left message
    virtual void setDisplayName(std::uint32_t gameRef, const std::string& name) = 0;
    virtual void spawnNear(const SpawnRequest& req, float minDist, float maxDist) = 0;  // async; answer via Simulation::onSpawned
    virtual void log(const std::string& line) = 0;
    virtual void addBounty(const std::string& hold, int gold, bool violent) { (void)hold, (void)gold, (void)violent; }  // a witness reported a crime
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
    virtual std::vector<PlaceStanding> standings() const { return {}; }  // the player's standing per place, best known first
};

struct WorldData;
struct WorldSettings;
std::unique_ptr<Simulation> makeNativeSimulation(GameApi& api, const WorldData& data, const WorldSettings& settings);

}  // namespace gb
