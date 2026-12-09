#pragma once
#include "gb/data.h"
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
enum class EncounterKind : std::uint8_t { RoadAmbush, Tailing, CampByRoad, Sniper, BountyHunters, TownGrudge, Warband, Aftermath,
                                          DesperateStrike,  // an outfit in its last stand throws its last men at the player
                                          HitSquad };       // sent from abroad after a wipe-out (Thalmor Justiciars)
struct EncounterRequest {
    EncounterKind kind;
    PersonId lead = kNoPerson;
    std::vector<PersonId> crew;
    OutfitId outfit = kNoOutfit;
    std::string reason;
};

// A wipe-out by the player, kept for the systems that react to it: the broadsheet and tavern rumours (headline,
// rumours), town reputation (holds, renown, fear), the Powers (prince). Saved; read with World::wipeouts().
struct Wipeout {
    OutfitId outfit = kNoOutfit;
    std::string key, name;
    std::int64_t hour = 0;
    bool fled = false;                  // driven out of Skyrim rather than destroyed
    std::string fledTo;
    std::vector<std::string> holds;     // the ground it preyed on
    std::string prince;
    std::string headline;
    std::vector<std::string> rumours;
    int renown = 0, fear = 0;           // for town reputation: how loudly the holds talk of it, and how afraid they are
    std::string title, foeTitle;        // what the player is called for it (EarnedTitle)
    std::vector<std::string> foes;      // outfits that took it badly (keys)
    int fallen = 0;                     // members the player and his followers killed in all
    std::vector<std::int64_t> nextAt;   // per aftermath entry: when it acts next (0 = done)
    std::vector<int> left;              // per aftermath entry: how many more times
};

// A title the player earned by wiping outfits out. Per outfit: the grateful in its holds use `title`, its friends and kin
// (`foes`) use `foeTitle`. Milestones (outfitKey empty) are known everywhere. Saved; read with earnedTitles() / titleFor().
struct EarnedTitle {
    std::string title, foeTitle;
    std::string outfitKey;              // the outfit it was earned on; "" = a milestone (wipeTitles)
    std::vector<std::string> holds;     // where it is used; empty = everywhere
    std::vector<std::string> foes;      // outfit keys that use foeTitle instead
    std::int64_t hour = 0;
};

// Ground a wiped outfit left behind. Rivals move in; two who hate each other may fight over it; bandits fill what's left.
struct Vacancy {
    std::string hold;
    int camp = -1;                      // index into camps(), -1 = open ground only
    OutfitId from = kNoOutfit;
    std::int64_t since = 0;
    OutfitId takenBy = kNoOutfit;       // kNoOutfit while open
    bool closed = false;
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
    // onlyOutfit: apply just that outfit's rule (the game checked its condition). Rules with a condition ("global") are
    // applied only that way, so a shared quest's two endings (DLC1VQ08) never both fire.
    void questStage(const std::string& quest, int stage, std::string_view onlyOutfit = {});

    // ---- wiped out by the player (world_wipeout.cpp) ----
    // The player or a follower killed a member the sim has no name for: one man fewer. In a last stand with no men left,
    // he stands in for one of the named remnant (never a lore leader, who must be killed himself).
    void recordUnnamedKill(OutfitId outfit, const std::string& hold);
    // The player cleared a camp. Its holder loses a share of its strength; an outfit in its last stand is finished with
    // its base, which is the last thing to do. Camps and hideouts' campCleared(camp, true) calls this first, before it
    // empties the camp.
    void playerClearedCamp(std::size_t camp);
    int baseOf(const Outfit& o) const;  // the camp a last stand holds out in (index), -1 = none
    // The game's own leader killed in game (a unique actor the sim knows only by name): his Person, if he leads an outfit.
    Person* loreLeaderNamed(std::string_view gameName);
    // A met stranger who belonged to a wiped outfit: unaffiliated, with a memory of who broke them.
    void markRemnant(Person& p, OutfitId wiped);
    // Encounters that come from wipe-outs: an outfit's desperate strike, hit squads from abroad. Call when
    // pollEncounter brought no one.
    std::optional<EncounterRequest> pollWipeout(const PlayerContext& ctx, float dtHours);
    // The sim may not kill or retire this person: a locked lore leader, or one of a wipeable outfit's last seats.
    bool shieldedFromSim(const Person& p) const;
    int strength(const Outfit& o) const;  // men + active named members
    const std::vector<Wipeout>& wipeouts() const { return wipeouts_; }
    const std::vector<Vacancy>& vacancies() const { return vacancies_; }
    const std::vector<EarnedTitle>& earnedTitles() const { return earnedTitles_; }
    // What someone in `hold` from outfit `speaker` (kNoOutfit = anyone) calls the player: a foe title if his outfit took
    // a wipe-out badly, else the latest title earned on that ground, else the latest milestone. "" = none.
    std::string titleFor(const std::string& hold, OutfitId speaker) const;
    std::function<void(const Wipeout&)> onWipeout;                        // after the world has responded
    std::function<void(const std::string& global, float value)> onGameGlobal;  // aftermath SetGlobal (the plugin sets it)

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
    Person* questLeader(Outfit& o);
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
    // world_wipeout.cpp
    void playerLoss(Outfit& o, int count);
    void enterLastStand(Outfit& o, const std::string& why);
    // fallShare: share of the remaining named who die in the final blow (a cleared last camp, a quest's massacre).
    void wipeOut(Outfit& o, bool fled, const std::string& why, float fallShare = 0);
    void worldResponds(Outfit& o, Wipeout& rec);
    void earnTitles(const Outfit& o, Wipeout& rec);
    void wipeDaily();
    void vacancyDaily();
    void resurge(Outfit& o);
    int lastStandAt(const Outfit& o) const;
    PersonId pickAvenger(std::vector<PersonId>& survivors);
    void swearVengeance(Person& p, const Outfit& o);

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
    std::vector<Wipeout> wipeouts_;
    std::vector<Vacancy> vacancies_;
    std::vector<EarnedTitle> earnedTitles_;
};

}  // namespace gb
