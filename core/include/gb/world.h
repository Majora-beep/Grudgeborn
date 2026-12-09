#pragma once
#include "gb/data.h"
#include "gb/follower.h"
#include "gb/reputation.h"
#include "gb/letters.h"
#include "gb/news.h"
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
    float health = 1;                   // player health, 0..1
    bool inCombat = false;
    bool inDialogue = false;
    bool outdoors = true;
    bool undeadNear = false;            // hostile undead close by in this fight
    std::string bound;                  // the hold his tracked quest's target is in ("" = unknown): an informant may know it
};

// One stop on the player's trail (world_travel.cpp): a hold he passed through. Hunters learn of stops only as word
// reaches them, by investigating, or by tracking.
struct TrailStop {
    std::uint32_t id = 0;
    std::string hold;
    std::int64_t arrived = 0, left = 0;  // left 0 = still there
    std::string bound;                  // where he was bound while here (his quest's hold), if the game knew
};

// What a hunter on the road is doing.
enum class JourneyMode : std::uint8_t {
    Chase,        // heading for the latest place he heard the player was
    Track,        // reading the trail stop by stop (a tracker)
    Investigate,  // asking around where the player was
    Ambush,       // lying in wait where an informant said the player was bound (or on the way there)
    Known,        // he knows where to go: a meeting kept, a debtor told where to come
};
const char* toString(JourneyMode m);

// The sim asks the game layer to put someone in front of the player.
enum class EncounterKind : std::uint8_t { RoadAmbush, Tailing, CampByRoad, Sniper, BountyHunters, TownGrudge, Warband, Aftermath,
                                          Meeting,          // an honest meeting agreed by letter
                                          DesperateStrike,  // an outfit in its last stand throws its last men at the player
                                          HitSquad };       // sent from abroad after a wipe-out (Thalmor Justiciars)
struct EncounterRequest {
    EncounterKind kind = EncounterKind::RoadAmbush;
    PersonId lead = kNoPerson;
    std::vector<PersonId> crew;
    OutfitId outfit = kNoOutfit;
    std::string reason;
    FollowerId targetFollower = kNoFollower;  // he comes for one of the player's followers, not the player
    bool here = false;                        // already where the player is (a meeting kept): no road to travel
};

// Someone on the road to the player (world_travel.cpp). Map points are on the couriers' 0..100 hold map.
struct Journey {
    std::uint32_t id = 0;
    EncounterRequest req;               // who goes and why (lead, crew, outfit, kind, target follower)
    bool ally = false;                  // a debtor coming to warn or help the player
    std::string fromHold;               // where he set out
    std::string fromLocation;           // his camp's Location editor ID, if he set out from a camp
    std::string toHold;                 // the hold he is heading for (the player's, as last known)
    JourneyMode mode = JourneyMode::Chase;
    bool tracker = false;               // someone in the party can read a trail
    std::uint32_t clue = 0;             // the trail stop he is going on (0 = none)
    std::int64_t busyUntil = 0;         // the current investigation round, or the ambush, ends then
    int rounds = 0;                     // failed investigation rounds at this place
    float x0 = 0, y0 = 0, x1 = 0, y1 = 0;  // this leg on the map: from, to (the seat of toHold)
    bool mapped = false;                // both ends are on the map (else the leg is a flat number of hours)
    std::int64_t setOut = 0;            // hour he set out
    std::int64_t legStart = 0, legEnd = 0;  // on the road this leg between these hours
    std::int64_t arrives = 0;           // reaches the player's hold (legEnd + the last stretch)
    std::int64_t givesUp = 0;           // patience: gone home if not there by then
    std::int64_t waitingSince = 0;      // in the player's hold, waiting for him to step out (0 = not yet)
    bool mounted = false;               // the whole party rides
    int retargets = 0;                  // times the player moved on and he followed
};

// A journey that reached the player: the game brings these people in from out of sight.
struct Arrival {
    EncounterRequest req;
    std::uint32_t journey = 0;
    bool ally = false;
    bool mounted = false;
    std::string fromHold, fromLocation;
    float bearing = 0;                  // radians clockwise from north (Skyrim's heading) toward where he came from
    bool bearingKnown = false;
    float hoursOnRoad = 0;
    bool ambush = false;                // he lay in wait: the game puts him ahead of the player, not behind
};

// A Power asks the game to act (heal the player, cast a spell, change the weather...). See PowerIntervention.
struct InterventionRequest {
    OutfitId power = kNoOutfit;
    std::string action;
    std::string text;
};

// What a favoured mortal's patron does for him in a fight with the player (decided when he is spawned).
struct MortalAid {
    std::string blessing, blessingText;  // at once
    std::string rescue, rescueText;      // when the player has him nearly beaten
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
    // Downed state (INI [Downed]): mode, yield scale; the limits use rules.h unless set (> 0, >= 0).
    int downedMode = DownedGrudges;
    float yieldChanceScale = 1.0f;
    int downedMaxHostiles = 0;
    float downedCooldownMinutes = -1;
    // Patrol aid (INI [Aid]): on/off, the allied range in metres (others scale with it), sim patrol chance per check.
    bool aidEnabled = true;
    float aidRangeMetres = 0;           // 0: rules.h
    float patrolChance = -1;            // -1: rules.h, 0: no sim patrols
    int xrayCap = 200;                  // X-ray log entries kept per save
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
    const Person* personByGameRefConst(std::uint32_t ref) const;
    const std::unordered_map<PersonId, Person>& people() const { return people_; }
    // A stranger the player just met: give him a name, temper and life, optionally in an outfit.
    Person& meetStranger(Race race, bool female, OutfitId outfit, const std::string& hold, std::uint32_t gameRef, std::uint32_t gameBase);

    // ---- the player ----
    void recordOffense(PersonId victim, Offense what, const OffenseContext& ctx);
    void recordDeath(PersonId victim, bool byPlayer, const std::string& hold);
    void recordDowned(PersonId victim, bool spine);  // shot down but lived: scars, maybe crippled
    std::optional<EncounterRequest> pollEncounter(const PlayerContext& ctx, float dtHours);
    // A game quest reached a stage: outfits with a rule for it leave Skyrim, scatter... (questRules). Applied once.
    // The Powers (world_powers.cpp): quest deeds, kills, favour and wrath.
    void powersNoteKill(OutfitId victimOutfit);
    // Called with every player poll: a Power may step in (low health in a fight, a fight starting, the open road).
    std::optional<InterventionRequest> pollIntervention(const PlayerContext& ctx, float dtHours);
    // Mortals and the Powers: each person may have a patron Power and a favour score with it.
    void assignPatron(Person& p);
    MortalAid aidFor(PersonId id);      // rolled when he is put in front of the player
    bool patronSaves(Person& p);
    // Extremely rare: a nemesis high in an awake Power's favour calls on it against the player. If the player stands
    // higher with that Power, it backfires on him instead (and nothing reaches the game).
    std::optional<InterventionRequest> pollInvocation(const PlayerContext& ctx, float dtHours);
    // An event trigger (Lockpick, Unlocked, Open, Looted): one roll per event, the usual cooldowns.
    std::optional<InterventionRequest> interventionOn(PowerIntervention::When when, const std::string& hold);
    void resetInterventionCooldown() { lastIntervention_ = -100000; }  // tests
    const PoolEffect* drawPool(const Outfit& power, const std::string& pool);  // one effect from a Power's named pool
    std::optional<InterventionRequest> invokePatron(Person& nemesis);        // off-screen: his patron turns a death away (logs it); used by the sim
    void changeFavour(Outfit& power, float delta);

    // ---- mercy (world_mercy.cpp): a beaten nemesis at the player's feet ----
    // Should this man go down instead of dying when the player beats him? (nemeses and real grudges)
    // Does he drop to his knees instead of dying? Rare: nemeses; a grudge already strong when the fight began; men
    // mending or honour-bound; and (DownedYields) a few men the player met before, by temper.
    bool goesDown(const Person& p, const DownContext& c = {}) const;
    bool goesDown(std::uint32_t gameRef, const DownContext& c) const;
    DownRules downRules() const;  // rules.h, with the INI's overrides
    void recordDefeat(PersonId victim);                                   // he went down at the player's hand
    MercyOutcome resolveMercy(PersonId victim, const MercyReport& report);  // what the player did before walking away
    bool biding(const Person& p) const;  // mending or honour-bound: won't come for the player for now
    // What he says on his knees, by temper and hate (kick = 0: going down; n: the nth kick while he's down).
    std::string downedLine(const Person& p, int kick) const;
    // The player was seen in town (m.nearby): a coward who hates him may pay a guard to accuse him.
    std::optional<FalseAccusation> townSighting(const MomentInfo& m);
    // A nemesis of rank or wealth sends his best men instead of coming, or comes with them (call after pollEncounter).
    void shapeEncounter(EncounterRequest& req);

    // ---- favours and debts (world_favors.cpp): the player, people and outfits owe each other ----
    LedgerEntry& owe(Party debtor, Party creditor, FavourKind kind, float favour, std::string origin, bool resented = false);
    float owed(Party debtor, Party creditor) const;                 // all favour debtor owes creditor
    float standing(OutfitId o, Party creditor) const;               // the outfit's own debt plus its members'
    const std::vector<LedgerEntry>& ledger() const { return ledger_; }
    // Someone was saved: rescuer saved rescued from attacker (any of them may be the player).
    void recordRescue(Party rescuer, Party rescued, std::optional<Party> attacker, bool lifeSaved, const std::string& hold, bool witnessed = false);
    void recordSparedPlayer(PersonId enemy);                        // an honourable enemy spared the beaten player
    std::optional<RepayAction> repayAt(const MomentInfo& m);         // inn, arrest, near death
    std::optional<RepayAction> ambushFavour(const EncounterRequest& req, const std::string& hold);  // a warning, or a sword at your side
    std::vector<RepayAction> takeFavourActions();                     // gifts and tips from the daily round, for the game to show
    const std::vector<std::string>& playerTitles() const { return titles_; }
    float renown(std::string_view hold) const;                       // word of the player's deeds in a hold
    bool lends(Party p) const;
    LedgerEntry* borrow(Party lender, int gold);                     // nullptr: he won't, or can't
    int payDebt(Party creditor, int gold);                           // coin toward what the player owes (loans first)
    std::optional<EncounterRequest> pollCollectors(const std::string& hold);  // an overdue loan: collectors come
    StandingPerks perks(OutfitId o) const;
    StandingPerks holdPerks(std::string_view hold) const;
    // ---- patrol aid ----
    float aidStanding(OutfitId id, std::string_view hold) const;  // ledger + heat + renown in his own holds
    AidLevel aidLevel(OutfitId id, std::string_view hold) const;
    // Does a patrolman of `patrol` join the player's fight against a man of `attacker` (kNoOutfit: none known)?
    AidVerdict aid(OutfitId patrol, OutfitId attacker, const AidFacts& f) const;
    void patrolHelped(OutfitId id, const PatrolReport& r);  // bond up; reckless losses cost standing
    // Fighting on a road: rarely, a patrol of an outfit holding that hold comes up it and joins in.
    std::optional<PatrolArrival> patrolArrives(std::string_view hold, bool onRoad, OutfitId attacker, const AidFacts& f);
    // Turncoats: one man of a helping patrol who hates the player may attack him anyway, by grudge, hate and temper.
    float turnChance(const Person& p, const TurnFacts& f) const;
    bool turnsOnPlayer(const Person& p, const TurnFacts& f);    // rolls turnChance
    bool turncoat(PersonId id, const std::string& hold);       // he did: the breach is told; true if his comrades subdue him
    bool turncoatSurvived(PersonId id);                        // after the fight: true if he becomes a nemesis
    static bool lawful(const Outfit& o);
    static bool armed(const Outfit& o);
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

    // ---- the X-ray (world_xray.cpp) ----
    // A hit the game measured: into the save's X-ray log (kept to settings.xrayCap) and, for one of our people, his wounds.
    const xray::Entry& recordShot(xray::Entry entry);
    const xray::Log& xrayLog() const { return xray_; }
    xray::Log& xrayLog() { return xray_; }
    // He lived: fresh wounds become scars and lines in his story ("took an arrow in the knee from the Dragonborn").
    void scarWounds(Person& p, bool downed);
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
    void setPlayerName(std::string name) { news_.playerName = name; playerName_ = std::move(name); }  // letters, and (rarely) rumours
    const std::string& playerName() const { return playerName_; }
    // ---- camps, hideouts, treasuries, supplies, caravans (world_camps.cpp) ----
    bool outlaw(OutfitId id) const;     // camps.json "outlaws": no bounty for killing their men
    bool dweller(OutfitId id) const;    // camps.json "dwellers": the Falmer, who keep to the dark
    bool canHold(OutfitId id, const Camp& c) const;  // dwellers only under the earth; no one else in a Falmer hive
    int campIndex(std::string_view nameOrLocation) const;  // -1 if none
    int treasuryCamp(OutfitId id) const;   // -1: carried, no camp
    int suppliesCamp(OutfitId id) const;
    int treasuryCoin(OutfitId id) const;   // septims its strongbox holds now
    bool campHostile(int camp) const;      // the holder hates the player, or a nemesis of theirs is on that ground
    bool suppliesBurned(OutfitId id) const;
    // The game (or a raid) emptied a camp: the outfit loses it and its ground there; it stands empty for days.
    void campCleared(int camp, bool byPlayer);
    // The game's own respawn filled the location again: whoever claims it now holds it (or nobody: plain bandits).
    void campReset(int camp);
    void campSeen(int camp, bool gameCleared);  // the plugin's first look at the cleared flag (no event)
    void treasuryStocked(int camp, int coin, std::uint32_t strongboxRef);  // the plugin put coin in the strongbox
    int robTreasury(int camp, int coinTaken);    // the player took coin; returns the outfit money drained
    void destroySupplies(int camp, float share);  // 0..1 of the cache burned, emptied or scattered
    void raidCaravan(std::uint32_t id, bool byPlayer);
    const Caravan* caravanThrough(const std::string& hold) const;  // underway on a road in that hold now
    void caravanEncountered(std::uint32_t id);
    const std::vector<Caravan>& caravans() const { return caravans_; }
    float suspicion(PersonId id) const;       // treasury lost: officers who knew where it was
    std::vector<PersonId> campGarrison(int camp, int count) const;  // named men to stand guard there

    // ---- travelling to the player (world_travel.cpp) ----
    // He (and his crew) set out for the player's hold. Nothing is placed: pollArrival hands him to the game when he
    // gets there. Members already on another journey leave it. Returns the journey (nullptr: nobody could go).
    const Journey* setOut(const EncounterRequest& req, const PlayerContext& ctx);
    // A debtor coming to warn or help: to `toward` (where the hunters are headed), else where the player is.
    const Journey* setOutAlly(PersonId debtor, const PlayerContext& ctx, const std::string& toward = {});
    // Every poll, before pollArrival: the player's trail (a new stop when he enters another hold).
    void notePlayer(const PlayerContext& ctx);
    const std::vector<TrailStop>& trail() const { return trail_; }
    const TrailStop* trailStop(std::uint32_t id) const;
    // Hours for word of the player at stopHold to reach someone of `outfit` at listenerHold.
    float wordHours(OutfitId outfit, const std::string& stopHold, const std::string& listenerHold) const;
    // The latest trail stop whose word has reached someone of `outfit` at listenerHold by now (0 = none).
    std::uint32_t wordOf(OutfitId outfit, const std::string& listenerHold) const;
    bool tracks(const Person& p) const;  // can read a trail (hunters by trade, the Forsworn, the Silver Hand...)
    // Holds the player keeps coming back to (rules::travel::kHauntVisits in the last kHauntWindowDays), most visited first.
    std::vector<std::pair<std::string, int>> haunts() const;
    float notoriety(const std::string& hold) const;  // renown + infamy + fear in a hold and its towns
    // Every poll: follow the player to a new hold, wait, give up, or arrive (at most one arrival per call).
    std::optional<Arrival> pollArrival(const PlayerContext& ctx);
    bool onJourney(PersonId id) const;
    int hunting() const;                // journeys underway that come for the player (allies not counted)
    const std::vector<Journey>& journeys() const { return journeys_; }
    // Hours from one hold to another (the last stretch inside the hold included), on foot or mounted.
    float travelHours(const std::string& fromHold, const std::string& toHold, bool mounted, bool limp = false) const;
    // Does he own a horse? Decided once (again only if he rises in rank); never the Falmer, dragons, Rieklings...
    const std::string& horseOf(PersonId id, EncounterKind kind = EncounterKind::RoadAmbush);
    std::function<void(const std::string&)> onTravelNote;  // set out, changed course, waits, gave up (for the log)
    float mountChance(const Person& p, EncounterKind kind = EncounterKind::RoadAmbush) const;
    std::string startHold(const Person& p, const std::string& toward, std::string* location = nullptr) const;
    std::string outfitStart(OutfitId o, const std::string& toward, std::string* location = nullptr) const;

    // ---- chronicle ----
    const std::vector<ChronicleEntry>& chronicle() const { return chronicle_; }
    void log(EventKind kind, std::string text, std::vector<PersonId> people = {}, OutfitId a = kNoOutfit, OutfitId b = kNoOutfit,
             std::string hold = {}, bool player = false);
    // Called for each new entry (the plugin shows notifications / writes the log).
    std::function<void(const ChronicleEntry&)> onChronicle;

    // ---- news: rumours and broadsheets (news.cpp) ----
    NewsDesk& news() { return news_; }
    const NewsDesk& news() const { return news_; }
    std::uint64_t seed() const { return seed_; }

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
    std::optional<EncounterRequest> followerEncounter(const PlayerContext& ctx, float dtHours);
    void healWounds();  // daily: the living carry yesterday's wounds as scars (world_xray.cpp)
    void leave(Outfit& o, const QuestRule& r);
    void breakUp(Outfit& o, const QuestRule& r);
    void powersQuestStage(const std::string& quest, int stage);
    void applyDeed(Outfit& power, std::size_t deed);
    void powersDaily();
    float patronScore(const Outfit& power, const Person& p) const;
    std::optional<InterventionRequest> chooseIntervention(const std::function<bool(PowerIntervention::When)>& fires, float dtHours,
                                                          const std::string& hold);
    void mortalDeed(PersonId who, EventKind kind);
    Person* questLeader(Outfit& o);
    void kinHearOfDeath(const Person& dead, bool byPlayer);
    void updateHate(Person& p);
    void wakeBiding();  // world_mercy.cpp: the mended and the debt-free come again
    bool cheatsDeath(Person& p);
    int injure(Person& p, BeatenBy by);
    // world_favors.cpp
    void favoursDaily();                       // fading, ingrates, oath pressure, heat, relations, war allies, off-screen rescues
    void onPlayerDeed(Person& p, Offense what);  // a kindness repays the player's debt to him; a wrong voids his debts and makes an ingrate
    void onKilledByPlayer(Person& p);          // killing one who spared you: Oathbreaker
    bool repays(const Person& d, Repayment how, const MomentInfo* m, std::string_view hold) const;
    bool present(const Person& d, const MomentInfo& m, bool sameCellOnly = false) const;  // near enough to repay in person
    void inheritDebts();                       // the dead pass their claims (and, if honourable heirs, their debts) to kin
    std::optional<RepayAction> crossing(const MomentInfo& m);  // a debtor right there pays in person
    void spend(LedgerEntry& e, float cost, std::string& text);
    void dropDebts(PersonId p);                // he's dead or gone: his debts die with him
    std::string partyName(Party p) const;
    void favoursToJson(void* root) const;      // nlohmann::json*, kept out of this header
    void favoursFromJson(const void* root);  // world_mercy.cpp: a mark for life (Injury index, -1 if none left); duels and battles too  // world_mercy.cpp: the player's kill didn't take (extremely rare)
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
    // world_travel.cpp
    std::optional<std::pair<float, float>> seat(const std::string& hold) const;
    std::string nearestHold(float x, float y) const;
    void turnToward(Journey& j, const std::string& hold);
    std::string waylay(const std::string& fromHold, const std::string& bound, const std::string& hunterHold) const;
    void investigate(Journey& j, std::vector<std::string>& notes);
    void lieInWait(Journey& j, const std::string& hold, float hours);
    const Journey* depart(const EncounterRequest& req, const PlayerContext& ctx, bool ally, const std::string& toward);
    void plotLeg(Journey& j, float fx, float fy, bool fromMapped, const std::string& fromHold, const std::string& toHold, std::int64_t start, bool limp) const;
    std::pair<float, float> whereNow(const Journey& j) const;
    bool partyLimps(const Journey& j) const;
    void journeysToJson(nlohmann::json& root) const;
    void journeysFromJson(const nlohmann::json& root);
    // world_wars.cpp
    void relationsDrift();
    void flashpoints();
    void warStep(War& w);
    void startWar(OutfitId attacker, OutfitId defender, const std::string& hold);
    void endWar(War& w, std::string outcome);
    void battle(War& w);
    void killMembers(OutfitId o, int count, War* w, std::vector<PersonId>* named);
    bool sharesGround(const Outfit& a, const Outfit& b, std::string* hold) const;
    // world_camps.cpp
    void ensureCampDuties();            // every outfit with camps keeps its treasury and supplies at one of them
    void pickKnowers(Camp& c, const Outfit& o);
    void moveTreasury(Outfit& o, int fromCamp, bool robbed);
    void campTaken(Camp& c, OutfitId from, OutfitId to);  // a war won it
    void campsDaily();
    void resettle(Camp& c, bool now);
    void lawfulRaids();
    void caravansDaily();
    void caravansHourly();
    void suspectsDaily();
    nlohmann::json campsToJson() const;
    void campsFromJson(const nlohmann::json& camps, const std::vector<OutfitId>& remap);
    void hideoutsToJson(nlohmann::json& root) const;
    void hideoutsFromJson(const nlohmann::json& root, const std::vector<OutfitId>& remap);
    // world_wipeout.cpp
    void playerLoss(Outfit& o, int count);
    int wipeableCampLoss(Outfit& o, const std::string& hold);  // a cleared camp's dead (world_wipeout.cpp)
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
    std::int64_t lastIntervention_ = -100000;  // any Power (saved)
    std::int64_t lastInvocation_ = -100000;    // any nemesis calling on his patron (saved)
    bool lowLatch_ = false, wasInCombat_ = false, undeadLatch_ = false;  // trigger edges (not saved)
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
    std::vector<LedgerEntry> ledger_;
    std::uint32_t nextEntry_ = 1;
    std::vector<RepayAction> favourActions_;
    std::vector<std::string> titles_;           // what the world calls the player ("Oathbreaker")
    std::int64_t lastPatrol_ = -1000000;       // game hour of the last sim patrol (not saved: a cooldown only)
    std::map<OutfitId, float> heatSeen_;        // outfit heat at the last daily round (provocation check)
    std::map<std::string, float> renown_;       // word of the player's deeds, by hold
    std::map<std::uint32_t, std::int64_t> crossWeighed_;  // ledger entry -> hour its debtor last weighed repaying in passing (not saved)
    std::vector<std::pair<std::string, std::string>> tales_;  // told in the taverns at the next daily round
    std::map<FollowerId, Follower> followers_;
    PlayerRecord player_;
    std::vector<PendingReport> reports_;
    FollowerId nextFollowerId_ = 1;
    float followerTension_ = 0;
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
    std::uint64_t seed_ = 0;    // the world's seed (salts news picks; saved)
    NewsDesk news_;
    xray::Log xray_;
    // world_camps.cpp
    std::vector<Caravan> caravans_;
    std::uint32_t nextCaravanId_ = 1;
    std::map<PersonId, float> suspicion_;
    std::map<OutfitId, std::int64_t> burnedUntil_;  // supplies burned: no stocking up past rules::kBurnedSupplyCap until then
    std::vector<Wipeout> wipeouts_;
    std::vector<Vacancy> vacancies_;
    std::vector<EarnedTitle> earnedTitles_;
    // world_travel.cpp
    std::vector<Journey> journeys_;
    std::uint32_t nextJourneyId_ = 1;
    std::vector<TrailStop> trail_;
    std::uint32_t nextStopId_ = 1;
};

}  // namespace gb
