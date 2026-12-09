#pragma once
#include "gb/data.h"
#include "gb/outfit.h"
#include "gb/person.h"
#include "gb/rng.h"

#include <functional>
#include <nlohmann/json_fwd.hpp>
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

    // ---- the player's defeat (world_defeat.cpp) ----
    // The player went down. killerOutfit: the killer's outfit if he isn't a person the world knows yet.
    DefeatPlan playerDefeated(const DefeatContext& ctx, OutfitId killerOutfit = kNoOutfit);
    const Captivity& captivity() const { return captivity_; }
    void endCaptivity(CaptivityEnd how);
    // The robber died at the player's hand: what he held comes back. Returns the items not already on corpseRef.
    std::vector<HeldItem> reclaimHeld(PersonId robber, std::uint32_t corpseRef);
    // He was placed in the game again as ref: what he holds that isn't on that reference yet (now marked as on it).
    std::vector<HeldItem> heldToPlace(PersonId who, std::uint32_t ref);
    const std::vector<DefeatRecord>& defeats() const { return defeats_; }
    DefeatHooks& defeatHooks() { return defeatHooks_; }

    // ---- the player's renown and the title of the one who beat him (world_title.cpp) ----
    // What the game reports of the player: the gate (MQ104, MQ105), quest counters, specific quests done.
    void playerRenown(const PlayerRenown& r);
    const PlayerRenown& renown() const { return renown_; }
    bool titleGate() const { return renown_.dragonborn && renown_.greybeards; }
    float renownFactor() const;         // 1 + weighted counters (capped) + specific quests, capped
    float winWorth() const;             // fame for beating the player now: base x renownFactor, capped
    const TitleState& title() const { return title_; }
    float fameOf(PersonId p) const;
    const std::vector<Alliance>& alliances() const { return alliances_; }
    RenownHooks& renownHooks() { return renownHooks_; }
    // Falmer captives below; freeing them all at a hive (the player cleared it, or broke out with them).
    const std::vector<HiveCaptive>& hiveCaptives() const { return hiveCaptives_; }
    std::vector<PersonId> freeCaptivesAt(const std::string& location, bool withPlayer);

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
    void returns();  // outfits that left Skyrim come back when their time is up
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
    // world_defeat.cpp
    void captivityHourly();
    void victorWins(Person& v, DefeatPlan& plan, const DefeatContext& ctx);
    bool pickCamp(OutfitId captor, const DefeatRule* rule, const std::string& nearHold, std::string* camp, std::string* location);
    void defeatToJson(nlohmann::json& root) const;
    void defeatFromJson(const nlohmann::json& root, const std::vector<OutfitId>& remap);
    // world_title.cpp
    void titleWon(Person& v, float gained, const Person* from);  // from: the holder he beat for it
    void endTitle(const std::string& why);
    void titleDaily();
    void titleHolderDied(const Person& p, bool byPlayer);
    void updateEpithet();
    bool duel(Person& hunter, Person& holder, const std::string& why);
    void reactions(Person& holder);
    void leaderSeesRival(Person& holder, Outfit& o, const std::string& why);
    void courtAlliance(Person& holder);
    bool mayCourt(const Person& holder, const Outfit& his, const Outfit& other) const;
    void fadeAlliances(PersonId by);
    void takeHiveCaptive(const Outfit& brood, const std::string& hold, const std::string& town);
    void hiveDaily();
    void titleToJson(nlohmann::json& block) const;
    void titleFromJson(const nlohmann::json& block, const std::vector<OutfitId>& remap);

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
    std::vector<DefeatRecord> defeats_;
    Captivity captivity_;
    DefeatHooks defeatHooks_;
    PlayerRenown renown_;
    TitleState title_;
    std::map<PersonId, float> fame_;
    std::vector<Alliance> alliances_;
    std::vector<HiveCaptive> hiveCaptives_;
    RenownHooks renownHooks_;
};

}  // namespace gb
