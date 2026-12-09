#pragma once
#include "gb/data.h"
#include "gb/jobs.h"
#include "gb/outfit.h"
#include "gb/person.h"
#include "gb/rng.h"

#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <nlohmann/json_fwd.hpp>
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
enum class EncounterKind : std::uint8_t { RoadAmbush, Tailing, CampByRoad, Sniper, BountyHunters, TownGrudge, Warband, Aftermath,
                                          HiredBlades, JobMark,    // jobs: a contract on the player; the mark of a player job
                                          JobAmbush };             // ...and those who come to free the man he escorts
struct EncounterRequest {
    EncounterKind kind;
    PersonId lead = kNoPerson;
    std::vector<PersonId> crew;
    OutfitId outfit = kNoOutfit;
    std::string reason;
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

    // ---- jobs (world_jobs.cpp) ----
    // Factions hire each other (and ordinary people commission them) for work from data/jobs.json, carried out
    // off-screen; outfits offer work to the player. Quest gates come in through questStage().
    const OutfitJobs& jobsOf(OutfitId id) const;            // the outfit's own entry, else its kind's
    bool lawfulOutfit(OutfitId id) const;
    bool outlawOutfit(OutfitId id) const;
    bool neverDeal(OutfitId a, OutfitId b) const;           // neverWith either way, noDeals, isolated
    // Lore rules for employer hiring worker for a job type. secret: allowed only quietly (lawful hiring outlaws).
    bool canHire(OutfitId employer, OutfitId worker, const std::string& type, bool* secret = nullptr) const;
    bool questReached(const QuestGate& g) const;
    std::optional<float> loreRelation(OutfitId a, OutfitId b) const;  // outfits.json's starting value, if it names the pair
    float jobFeeling(OutfitId a, OutfitId b) const;         // today's relation, never warmer than the lore
    bool playerGateOpen(OutfitId id) const;                 // playerGate reached and playerBlock not
    const std::vector<Contract>& contracts() const { return contracts_; }
    const std::vector<PlayerJob>& playerJobs() const { return playerJobs_; }
    JobHooks& jobHooks() { return jobHooks_; }
    // Start a job now (the daily tick does this by itself; tests and other systems may too). Target picked from the world.
    std::optional<JobId> hire(OutfitId employer, OutfitId worker, const std::string& type);
    std::optional<JobId> commission(PersonId client, OutfitId worker, const std::string& type, PersonId target = kNoPerson);
    std::optional<JobId> offerPlayerJob(OutfitId employer, const std::string& type);
    std::optional<JobId> offerPersonalJob(PersonId who, const std::string& name);  // data/jobs.json "personal"
    std::optional<JobId> personalOffer(PersonId who);       // whatever this person might ask, if anything
    void resolveDue();                                      // resolve contracts whose time is up (daily)
    std::optional<JobView> nextJobOffer(const PlayerContext& ctx);  // an offer to put in front of the player now (once)
    bool answerJob(JobId id, bool accept);
    std::vector<JobView> jobViews() const;                  // the player's offered and active jobs
    std::vector<JobWatch> jobWatches() const;               // what the game must watch for them
    void jobMet(PersonId who);                              // the player spoke with someone
    void locationCleared(const std::string& location);      // the game says a Location was cleared
    std::vector<JobPayout> takeJobPayouts();
    // Agents: who carries out a job, and what came of the player killing one.
    std::optional<JobId> agentJob(PersonId who) const;      // the running job he is an agent of, if any
    bool markAgent(JobId job, PersonId who);                // other systems may put a man on a job
    void noteKillContext(PersonId victim, const OffenseContext& ctx);  // before recordDeath: masked? witnessed?
    const std::vector<AgentKill>& agentKills() const { return agentKills_; }
    JobView viewOf(const PlayerJob& j) const;
    bool jobsNeedPlaceable = true;  // player kill/meet marks must have a known actor base (until spawns use outfit bases)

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
    void returns();  // outfits that left Skyrim come back when their time is up
    void leave(Outfit& o, const QuestRule& r);
    void breakUp(Outfit& o, const QuestRule& r);
    void kinHearOfDeath(const Person& dead, bool byPlayer);
    void updateHate(Person& p);
    // world_jobs.cpp
    void jobsDaily();
    void hireDaily();
    void peopleCommissions();
    void contractsOnPlayer();
    void playerJobsDaily();
    void resolveContract(Contract& c);
    bool pickTarget(Contract& c, const JobType& t, bool forPlayer);
    float outfitStrength(OutfitId id) const;
    bool storyLocked(OutfitId a, OutfitId b) const;
    void noteQuestStage(const std::string& quest, int stage);
    void jobsOnDeath(PersonId victim, bool byPlayer);
    void pickAgents(Contract& c, const JobType& t);
    void agentKillsDaily();
    void agentFoundOut(AgentKill& k, const std::string& how);
    void agentUnsolved(AgentKill& k);
    void completePlayerJob(PlayerJob& j);
    void playerObjectiveDone(PlayerJob& j);             // the objective is met: done, or bring back what was found
    bool askable(const Person& p) const;                // would ask the player a favour
    std::string jobBoss(const PlayerJob& j) const;      // who the job is for
    std::string jobText(const PlayerJob& j) const;
    std::string jobDestName(const PlayerJob& j) const;
    std::optional<EncounterRequest> jobEncounter(const PlayerContext& ctx, float dtHours);
    std::string jobTargetName(const Contract& c) const;
    void jobsToJson(nlohmann::json& root) const;
    void jobsFromJson(const nlohmann::json& root, const std::vector<OutfitId>& remap);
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
    // jobs (world_jobs.cpp)
    JobId nextJobId_ = 1;
    std::vector<Contract> contracts_;
    std::vector<PlayerJob> playerJobs_;
    std::vector<JobPayout> payouts_;
    std::map<std::string, std::vector<int>> questSeen_;   // quest -> stages the game reported
    std::map<OutfitId, std::int64_t> offerCooldown_;      // employer -> no new player offer before this hour
    float contractTension_ = 0;
    JobHooks jobHooks_;
    std::vector<AgentKill> agentKills_;
    std::unordered_map<PersonId, OffenseContext> killContext_;  // noted by the game just before a death, used once
    std::string jobPlayerHold_;                           // where the player was at the last encounter poll
    std::map<PersonId, std::int64_t> personalCooldown_;   // no new favour asked before this hour
};

}  // namespace gb
