#pragma once
#include "gb/data.h"
#include "gb/letters.h"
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
enum class EncounterKind : std::uint8_t { RoadAmbush, Tailing, CampByRoad, Sniper, BountyHunters, TownGrudge, Warband, Aftermath, Meeting };  // Meeting: an honest meeting agreed by letter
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

    // ---- letters and the courier (world_letters.cpp) ----
    struct SendResult {
        bool ok = false;
        std::string why;                // when not ok
        LetterId id = 0;
        std::int64_t arrives = 0;
    };
    // The player hands a letter to a courier at fromHold. Gold is already out of his purse (refunded by the courier
    // if the letter comes back). Peace / Threat / PayOff / Note only.
    SendResult sendLetter(LetterKind kind, PersonId to, int gold, const std::string& fromHold);
    // Letters that reached the player's hold-agnostic mailbox and wait for a courier to hand them over.
    std::vector<LetterId> mailWaiting() const;
    // A courier found the player (a town, an inn, a courier post): hands over the waiting letters. Returned gold comes
    // with them; the caller gives it to the player.
    struct Mail {
        std::vector<LetterId> letters;
        int gold = 0;
    };
    Mail collectMail();
    const std::vector<Letter>& letters() const { return letters_; }
    Letter* letter(LetterId id);
    const Letter* letter(LetterId id) const;
    void markRead(LetterId id);
    std::vector<PersonId> correspondents() const;  // living people the player has met, who could be written to
    bool penPal(PersonId id) const;
    const std::map<PersonId, PenPal>& penPals() const { return penPals_; }
    const std::vector<LetterMeeting>& meetings() const { return meetings_; }
    std::int64_t courierHours(const std::string& fromHold, const std::string& toHold) const;
    LetterHooks& letterHooks() { return letterHooks_; }
    void setPlayerName(std::string name) { playerName_ = std::move(name); }
    const std::string& playerName() const { return playerName_; }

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
    // world_letters.cpp
    void lettersHourly();  // couriers arrive, recipients answer
    void lettersDaily();   // pen pals, taunts, summonses, reminders, meetings that lapsed
    void answer(Letter& l);
    Letter& post(LetterKind kind, PersonId writer, const std::string& subject, std::string body, LetterId replyTo = 0, int gold = 0,
                 OutfitId outfit = kNoOutfit);
    std::optional<EncounterRequest> meetingEncounter(const PlayerContext& ctx);
    std::string personHold(const Person& p) const;
    void lettersToJson(nlohmann::json& root) const;
    void lettersFromJson(const nlohmann::json& root);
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
    // letters
    std::vector<Letter> letters_;
    std::vector<LetterMeeting> meetings_;
    std::map<PersonId, PenPal> penPals_;
    LetterId nextLetterId_ = 1;
    std::int64_t lastTaunt_ = 0;
    std::map<OutfitId, std::int64_t> lastSummons_;
    std::map<PersonId, std::int64_t> lastDebtReminder_;
    std::int64_t lastHeardFrom_ = 0;  // the newest hour the player's mail was handed over
    LetterHooks letterHooks_;
    std::string playerName_ = "traveller";
};

}  // namespace gb
