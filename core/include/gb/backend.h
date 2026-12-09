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
};

// ---- letters (both ways) -----------------------------------------------------

// One letter as the game's letters menu shows it.
struct LetterView {
    std::uint32_t id = 0;
    std::string kind;                 // "Peace offer", "Reply", "News"...
    bool fromPlayer = false;
    std::string correspondent;        // the other party's name ("the courier" for returned letters)
    std::string subject, body;
    int gold = 0;
    std::string sentOn;               // date
    std::string status;               // player letters: "on the road", "delivered", "answered: accepted"...
    bool read = false;
};

// Someone the player could write to.
struct Correspondent {
    std::uint32_t person = 0;
    std::string name, outfit, hold;
    std::string standing;             // "nemesis (Vengeful)", "pen pal", "acquaintance"
};

// What a backend may ask of the game. The plugin implements this.
class GameApi {
public:
    virtual ~GameApi() = default;
    virtual void notify(const std::string& text) = 0;                       // top-left message
    virtual void setDisplayName(std::uint32_t gameRef, const std::string& name) = 0;
    virtual void spawnNear(const SpawnRequest& req, float minDist, float maxDist) = 0;  // async; answer via Simulation::onSpawned
    virtual void log(const std::string& line) = 0;
    virtual void giveGold(int amount) = 0;                                  // a debtor's gift or the price of a room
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

    // letters (defaults: a backend without letters)
    // The player hands a letter to a courier where he stands; gold is already out of his purse. false + why if refused.
    virtual bool sendLetter(const std::string& kind, std::uint32_t person, int gold, const std::string& fromHold, std::string* why) {
        (void)kind, (void)person, (void)gold, (void)fromHold;
        if (why) *why = "this backend has no couriers";
        return false;
    }
    // A courier found the player: newly handed-over letters (returned gold goes through GameApi::giveGold).
    virtual std::vector<LetterView> collectMail() { return {}; }
    virtual int mailWaiting() const { return 0; }
    virtual std::vector<LetterView> letters() const { return {}; }      // newest first
    virtual std::vector<Correspondent> correspondents() const { return {}; }
    virtual std::string courierEstimate(std::uint32_t person, const std::string& fromHold) const { (void)person, (void)fromHold; return {}; }
    virtual void markLetterRead(std::uint32_t id) { (void)id; }
    virtual void setPlayerName(const std::string& name) { (void)name; }

    // queries the game UI needs
    virtual std::optional<std::string> nameFor(std::uint32_t gameRef) const = 0;
    virtual std::string summary() const = 0;                             // one-paragraph state for logs/console
};

struct WorldData;
struct WorldSettings;
std::unique_ptr<Simulation> makeNativeSimulation(GameApi& api, const WorldData& data, const WorldSettings& settings);

}  // namespace gb
