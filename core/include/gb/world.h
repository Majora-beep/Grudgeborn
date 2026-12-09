#pragma once
#include "gb/data.h"
#include "gb/follower.h"
#include "gb/reputation.h"
#include "gb/outfit.h"
#include "gb/person.h"
#include "gb/rng.h"

#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <unordered_map>

namespace gb {

// What the game layer tells the sim about the player each poll.
struct PlayerContext {
    std::string hold;                   // hold the player is in ("" = unknown / interior)
    bool inTown = false;
    bool inQuestScene = false;          // a story quest is running a scene: stay out of the way
    bool night = false;
    float speed = 0;                    // riding raises tension faster
};

// The sim asks the game layer to put someone in front of the player.
enum class EncounterKind : std::uint8_t { RoadAmbush, Tailing, CampByRoad, Sniper, BountyHunters, TownGrudge, Warband, Aftermath };
struct EncounterRequest {
    EncounterKind kind;
    PersonId lead = kNoPerson;
    std::vector<PersonId> crew;
    OutfitId outfit = kNoOutfit;
    std::string reason;
    FollowerId targetFollower = kNoFollower;  // he comes for one of the player's followers, not the player
};

struct WorldSettings {
    float grudgeScale = 1.0f;           // multiplies every offense
    float tensionScale = 1.0f;          // how often encounters fire
    bool lockLoreLeaders = true;
    int historyYears = 6;               // years simulated before the player arrives
    int maxChronicle = 4000;            // oldest entries trimmed past this
};

class World {
public:
    World(std::uint64_t seed, WorldData data, WorldSettings settings = {});

    // ---- setup ----
    // Builds outfits, leaders, rosters, camps and years of past events. Call once per new world.
    void genesis(std::int64_t nowHour);

    // ---- time ----
    // Simulates every whole hour up to nowHour (capped at 30 days per call: long waits skip ahead coarsely).
    void advanceTo(std::int64_t nowHour);
    std::int64_t now() const { return now_; }

    // ---- people ----
    Person& createPerson(Race race, bool female, OutfitId outfit, Tier tier, const std::string& hold);
    Person* person(PersonId id);
    const Person* person(PersonId id) const;
    Person* personByGameRef(std::uint32_t ref);
    const std::unordered_map<PersonId, Person>& people() const { return people_; }
    // A stranger the player just met: give him a name, temper and life, optionally in an outfit.
    Person& meetStranger(Race race, bool female, OutfitId outfit, const std::string& hold, std::uint32_t gameRef, std::uint32_t gameBase);

    // ---- the player ----
    void recordOffense(PersonId victim, Offense what, const OffenseContext& ctx);
    void recordDeath(PersonId victim, bool byPlayer, const std::string& hold);
    void recordDowned(PersonId victim, bool spine);  // shot down but lived: scars, maybe crippled
    std::optional<EncounterRequest> pollEncounter(const PlayerContext& ctx, float dtHours);
    // A game quest reached a stage: outfits with a rule for it leave Skyrim, scatter... (questRules). Applied once.
    void questStage(const std::string& quest, int stage);

    // ---- the player's followers (world_followers.cpp) ----
    // Registers a follower on first sight (by reference), refreshes name/base after that.
    Follower& follower(std::uint32_t gameRef, std::uint32_t gameBase, const std::string& name, bool female);
    Follower* followerById(FollowerId id);
    const Follower* followerById(FollowerId id) const;
    Follower* followerByRef(std::uint32_t gameRef);
    const std::map<FollowerId, Follower>& followers() const { return followers_; }
    void setFollowerWithPlayer(FollowerId id, bool with, const std::string& where);
    // Deeds with blame: the player alone goes through recordOffense / recordDeath; a follower (alone or with the player)
    // through these. Shared blame splits the weight (rules::kSharedBlame each).
    void recordOffense(PersonId victim, const Blame& blame, Offense what, const OffenseContext& ctx);
    void recordKill(PersonId victim, const Blame& blame, const std::string& hold);
    // Someone hurt (or beat down) a follower: the follower holds it against him.
    void recordFollowerHurt(FollowerId id, PersonId attacker, bool downed, const std::string& hold);
    const FollowerGrudge* grudgeAgainst(const Person& p, FollowerId id) const;

    // ---- the player's reputation, witnesses, deeds (world_reputation.cpp) ----
    PlayerRecord& player() { return player_; }
    const PlayerRecord& player() const { return player_; }
    Standing& standing(const std::string& place) { return player_.places[place]; }
    // Someone saw the player commit a crime. Roll what he does (by temper, crime and how he feels about the player),
    // then apply it: a report reaches the guards in a few hours unless the witness is intimidated or bribed first.
    WitnessReaction rollWitness(const Witness& w, Crime crime);
    void witnessed(const Witness& w, Crime crime, WitnessReaction reaction, const std::string& place, const std::string& hold);
    bool intimidated(const Witness& w, const std::string& place);  // true if it stopped a report
    bool bribed(const Witness& w);
    // A good deed where it happened; the one helped (if a Grudgeborn person) remembers it. campName for CampCleared.
    void deed(Deed d, const std::string& place, PersonId helped, const std::string& campName = {});
    // A small kindness (Drink, Coin, Gift): softens a grudge, warms a stranger, and the place notices a little.
    void kindness(PersonId who, Offense kind, const std::string& place);
    void mainQuestProgress(const std::string& quest, int stage, bool completed);
    // Called when a report reaches the guards (the plugin adds the bounty).
    std::function<void(const std::string& hold, int gold, bool violent)> onBounty;

    // ---- outfits / wars ----
    Outfit* outfit(OutfitId id);
    const Outfit* outfit(OutfitId id) const;
    Outfit* outfitByKey(std::string_view key);
    const std::vector<Outfit>& outfits() const { return outfits_; }
    Relation& relation(OutfitId a, OutfitId b);
    float relationValue(OutfitId a, OutfitId b) const;
    const std::vector<War>& wars() const { return wars_; }
    War* warBetween(OutfitId a, OutfitId b);
    std::vector<Camp>& camps() { return camps_; }
    const std::vector<Camp>& camps() const { return camps_; }
    std::vector<PersonId> roster(OutfitId id) const;  // living, active members, leader first
    // A locked lore leader (Tullius, Ulfric, Madanach...): only the game's own quests decide his fate.
    bool untouchable(const Person& p) const;

    // ---- chronicle ----
    const std::vector<ChronicleEntry>& chronicle() const { return chronicle_; }
    void log(EventKind kind, std::string text, std::vector<PersonId> people = {}, OutfitId a = kNoOutfit, OutfitId b = kNoOutfit,
             std::string hold = {}, bool player = false);
    // Called for each new entry (the plugin shows notifications / writes the log).
    std::function<void(const ChronicleEntry&)> onChronicle;

    const WorldData& data() const { return data_; }
    WorldSettings& settings() { return settings_; }
    Rng& rng() { return rng_; }

    // ---- persistence (serialize.cpp) ----
    std::string toJson() const;
    static std::unique_ptr<World> fromJson(const std::string& json, WorldData data, WorldSettings settings = {});

private:
    friend struct WorldAccess;
    void populateOutfit(OutfitId id);   // leader, officers, soldiers, kin and friends (world.cpp)
    void seedRelations(OutfitId id);    // starting relations of one outfit with every other
    // world_sim.cpp
    void hourly();
    void daily();
    void lifeEvents();
    void needsAndStress(Person& p);
    void shakeup(Outfit& o);
    void fillSeat(Outfit& o, Tier tier, PersonId replacing);
    void grudgeDecay();
    void raids();  // dragons and Falmer strike at towns
    void returns();
    // world_reputation.cpp
    void reportsHourly();
    void playerKilled(const Person& victim, const std::string& hold);  // reputation side of recordDeath
    // world_followers.cpp
    void followersDaily();
    void updateFollowerHate(Person& p, FollowerId id);
    void kinHearOfKill(const Person& dead, const Blame& blame);
    void earnTitle(Follower& f);
    void spreadFame(Follower& f, const std::string& hold);
    std::optional<EncounterRequest> followerEncounter(const PlayerContext& ctx, float dtHours);  // outfits that left Skyrim come back when their time is up
    void leave(Outfit& o, const QuestRule& r);
    void breakUp(Outfit& o, const QuestRule& r);
    void kinHearOfDeath(const Person& dead, bool byPlayer);
    void updateHate(Person& p);
    // world_wars.cpp
    void relationsDrift();
    void flashpoints();
    void warStep(War& w);
    void startWar(OutfitId attacker, OutfitId defender, const std::string& hold);
    void endWar(War& w, std::string outcome);
    void battle(War& w);
    void killMembers(OutfitId o, int count, War* w, std::vector<PersonId>* named);
    bool sharesGround(const Outfit& a, const Outfit& b, std::string* hold) const;

    PersonId nextPersonId_ = 1;
    WarId nextWarId_ = 1;
    std::int64_t now_ = 0;
    float tension_ = 0;
    bool historyMode_ = false;  // genesis: only notable events go in the chronicle
    Rng rng_;
    WorldData data_;
    WorldSettings settings_;
    std::unordered_map<PersonId, Person> people_;
    std::vector<Outfit> outfits_;
    std::map<std::pair<OutfitId, OutfitId>, Relation> relations_;
    std::vector<War> wars_;
    std::vector<Camp> camps_;
    std::vector<ChronicleEntry> chronicle_;
    std::map<FollowerId, Follower> followers_;
    PlayerRecord player_;
    std::vector<PendingReport> reports_;
    FollowerId nextFollowerId_ = 1;
    float followerTension_ = 0;
};

}  // namespace gb
