#pragma once
#include "gb/data.h"
#include "gb/follower.h"
#include "gb/reputation.h"
#include "gb/letters.h"
#include "gb/news.h"
#include "gb/jobs.h"
#include "gb/outfit.h"
#include "gb/person.h"
#include "gb/rng.h"

#include <functional>
#include <nlohmann/json_fwd.hpp>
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
    float health = 1;                   // player health, 0..1
    bool inCombat = false;
    bool inDialogue = false;
    bool outdoors = true;
    bool undeadNear = false;            // hostile undead close by in this fight
};

// The sim asks the game layer to put someone in front of the player.
enum class EncounterKind : std::uint8_t { RoadAmbush, Tailing, CampByRoad, Sniper, BountyHunters, TownGrudge, Warband, Aftermath,
                                          Meeting,          // an honest meeting agreed by letter
                                          DesperateStrike,  // an outfit in its last stand throws its last men at the player
                                          HitSquad,       // sent from abroad after a wipe-out (Thalmor Justiciars)
                                          HiredBlades, JobMark,    // jobs: a contract on the player; the mark of a player job
                                          JobAmbush };             // ...and those who come to free the man he escorts
struct EncounterRequest {
    EncounterKind kind;
    PersonId lead = kNoPerson;
    std::vector<PersonId> crew;
    OutfitId outfit = kNoOutfit;
    std::string reason;
    FollowerId targetFollower = kNoFollower;  // he comes for one of the player's followers, not the player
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
    // Gear (INI [Gear]): on/off, and a multiplier on every gain (losses are not scaled).
    bool gearEnabled = true;
    float gearPace = 1.0f;
    // Recruitment (INI [Recruitment]): people joining and leaving outfits.
    bool recruitEnabled = true;
    float recruitScale = 1.0f;          // multiplies every drive and push
    int commonersPerHold = -1;          // ordinary folk kept per hold (-1: rules_recruit.h, 0: none)
    // The player's memberships (INI [Membership]): on/off, trials, taking the leader's seat, how often the leader has work.
    bool membershipEnabled = true;
    bool memberTrials = true;           // off: no trial asked, where a trial would stand in for a sponsor or a conversion
    bool memberSuccession = true;       // off: no challenges and no appointments
    float memberJobRate = 1.0f;         // multiplies the leader's daily chance of a job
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
    const PlayerRenown& renown() const { return playerRenown_; }
    bool titleGate() const { return playerRenown_.dragonborn && playerRenown_.greybeards; }
    float renownFactor() const;         // 1 + weighted counters (capped) + specific quests, capped
    float winWorth() const;             // fame for beating the player now: base x renownFactor, capped
    const TitleState& title() const { return title_; }
    float fameOf(PersonId p) const;
    const std::vector<Alliance>& alliances() const { return alliances_; }
    RenownHooks& renownHooks() { return renownHooks_; }
    // Falmer captives below; freeing them all at a hive (the player cleared it, or broke out with them).
    const std::vector<HiveCaptive>& hiveCaptives() const { return hiveCaptives_; }
    std::vector<PersonId> freeCaptivesAt(const std::string& location, bool withPlayer);

    // ---- gear (world_gear.cpp): outfits and people re-arm through work, loot and coin, and lose it again ----
    const GearRule* gearRule(const Person& p) const;  // nullptr: his gear never changes (dragons, the Powers...)
    const GearLine* gearLine(const Person& p) const;
    int gearCap(const Person& p) const;               // highest tier his rank may wear
    int gearTier(const Person& p) const;              // the tier he wears now, -1 = none
    int gearStandard(const Outfit& o) const;          // what its soldiers wear, -1 = none
    Loadout loadout(const Person& p) const;
    GearView gearView(const Person& p) const;
    // A job paid off (faction-jobs: call with the worker's share). loot: he came home with spoils besides.
    void gearJobPaid(PersonId worker, int pay, bool loot = false);
    // Coin that reached an outfit's chest from contracts: some of it is set aside for arms.
    void gearContractPaid(OutfitId o, int coin);
    void gearGain(Person& p, float xp, const std::string& why);   // toward a step up (gradual: rules_gear.h)
    void gearLoss(Person& p, int steps, const std::string& why);  // robbed or stripped: down at once
    void gearSpoils(Person& killer, const Person& dead, const std::string& hold);  // a kill's loot
    void gearArmouryLoss(Outfit& o, float tiers, const std::string& why);         // stores burned, a battle lost
    void gearTookFromPlayer(Person& victor, const std::vector<HeldItem>& taken); // the player robbed: trophies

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

    // ---- recruitment (world_recruit.cpp): people joining, leaving and being turned ----
    // An island outfit (Solstheim's) acts only on its island; abroadAllows names its rare exceptions ("contracts").
    bool onGround(const Outfit& o, std::string_view hold) const { return o.island.empty() || hold.empty() || hold == o.island; }
    bool abroadAllows(const Outfit& o, std::string_view what) const;
    const RecruitDef& recruitDef(OutfitId id) const;        // the outfit's own entry, else its kind's
    // The hard rule: would outfit o take p at all? why: the rule that refused him. approached: its recruiter asked him
    // (a recruiter's eye counts as a sponsor for the light-fingered).
    bool admits(const Person& p, OutfitId o, std::string* why = nullptr, bool approached = false) const;
    bool rankAllows(const Person& p, OutfitId o, Tier t, std::string* why = nullptr) const;
    float fitFor(const Person& p, OutfitId o) const;       // the soft side: how well he suits it (0..5)
    float pushOn(const Person& p, OutfitId o) const;       // what drives him toward it (0..2)
    float recruitDrive(OutfitId o) const;                   // today's effort to seek men out
    float talent(const Person& p, const std::string& test) const;  // magic | voice | honour, -1..1
    bool atWar(OutfitId o) const;                           // a running war, or a story war still being fought
    float warFortune(OutfitId o) const;                     // -1 losing .. +1 winning
    // p leaves his outfit for o, if o admits him (force: skip the rule, for turnedBy). false if refused or not allowed.
    bool join(PersonId p, OutfitId o, const std::string& how, PersonId sponsor = kNoPerson, bool force = false);
    bool takeToBanditry(PersonId p, const std::string& why); // no outfit: a bandit lair in his hold
    // The vampire branch's hook: p was turned by outfit `by` (a coven, the Volkihar): the blood, and his place there.
    void turnedBy(PersonId p, OutfitId by, Blood blood = Blood::Vampire);
    void giveBlood(Person& p, Blood b, OutfitId from, const std::string& storyText);
    void cureBlood(PersonId p, const std::string& how);     // Kodlak's wish, a Glenmoril witch's head
    void sawTurn(PersonId p, const std::string& hold);      // someone saw him turn into the beast: the secret is out
    void warTurn(OutfitId winner, OutfitId loser, const std::string& hold, const std::string& text);  // a battle the game decided
    const std::vector<JoinRecord>& joins() const { return joins_; }  // the latest, kept in the save
    RecruitHooks& recruitHooks() { return recruitHooks_; }

    // ---- the player's memberships (world_membership.cpp): outfits the game never let him join, ranks, the leader's jobs ----
    void setPlayerProfile(const PlayerProfile& p) { profile_ = p; }      // what the game reports of the player
    const PlayerProfile& playerProfile() const { return profile_; }
    int playerAlignment() const;                                         // his true record, -1000 dark .. 1000 light
    int knownAlignment(const std::vector<std::string>& holds) const;     // what that ground believes (empty: anywhere)
    const std::string& reputationBand(int score) const;                  // "Paragon" .. "Dreaded"
    const MembershipDef* membershipDef(const std::string& key) const;
    OutfitId membershipOutfit(const std::string& key) const;             // kNoOutfit for plain bandits or a missing outfit
    // The hard rule (recruitment.json's admission read for the player) and his own factors, all at once. reason: the
    // MembershipDef::says key that refused him; why: the rule's own words. needsTrial: he passes, but only by a trial.
    bool playerAdmissible(const std::string& key, std::string* reason = nullptr, std::string* why = nullptr, bool* needsTrial = nullptr) const;
    std::string refusalText(const std::string& key, const std::string& reason, const std::string& why) const;
    JoinAnswer askToJoin(const std::string& key, PersonId recruiter = kNoPerson);
    bool leaveMembership(const std::string& key);
    const Membership* membership(const std::string& key) const;
    const std::map<std::string, Membership>& memberships() const { return memberships_; }
    bool memberOf(OutfitId o) const;                                     // a member of it, or its leader
    int memberRank(OutfitId o) const;                                    // -1: not a member
    float memberStanding(OutfitId o) const;                              // what his rank adds to its standing (perks, aid)
    std::string memberTitle(const std::string& key) const;              // "Justiciar of the Thalmor", "" if none
    // Talking to someone: may he ask to join, or challenge the leader? (the game shows the choice)
    std::optional<MembershipPrompt> membershipPrompt(PersonId spokeTo) const;
    std::optional<JobId> challengeLeader(const std::string& key);       // duel / force: the leader is marked for the player
    std::optional<JobId> offerMemberJob(const std::string& key, const std::string& type, bool trial = false);
    std::vector<MembershipView> membershipViews() const;
    std::vector<MemberFaction> memberFactions() const;                   // game factions to be in, or out of
    const std::vector<MemberJob>& memberJobs() const { return memberJobs_; }
    std::string memberJobWhy(JobId id) const;                            // "on Elenwen's orders": for the offer's text
    void membershipTick();                                               // the leader's jobs that ended: credit, failure
    MembershipHooks& membershipHooks() { return membershipHooks_; }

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
    // world_recruit.cpp
    void recruitDaily();
    void seedCommoners();
    void refillCommoners();
    Person& makeCommoner(const std::string& hold);
    void recruitBorn(Person& p);                // a new member of an outfit: its blood, its faith, its ground
    Race rosterRace(const Outfit& o);            // the roster mix, filtered by who it admits
    void wantDaily();
    void drivesDaily();
    void seekersDaily();
    void leaversDaily();
    void marriagesDaily();
    void deserterHuntsDaily();
    void bloodDaily();
    void kinFollow(const Person& joiner, OutfitId o);
    bool movable(const Person& p) const;        // may change outfits at all (never a lore leader or an outfit's head)
    void noteBattle(OutfitId winner, OutfitId loser);
    void recruitQuestStage(const std::string& quest, int stage);
    void recruitRaided(const std::string& hold); // a raid burned farms there
    void recruitRemnant(Person& p);             // his outfit was wiped out
    void recruitDeed(EventKind kind, const std::vector<PersonId>& who, const std::string& text);  // duels, robberies: deeds that open doors
    void recruitToJson(nlohmann::json& root) const;
    void recruitFromJson(const nlohmann::json& root, const std::vector<OutfitId>& remap);
    // world_membership.cpp
    void membershipDaily();
    void membershipOnDeath(PersonId victim, bool byPlayer);
    void membershipOnKill(OutfitId victimOutfit, const Person* victim);  // a member of victimOutfit died by the player's hand
    void memberJoin(Membership& m, const MembershipDef& d, const std::string& how);
    void memberExpel(Membership& m, const std::string& why, bool forGood);
    void memberPromote(Membership& m, const MembershipDef& d);
    void memberLeads(Membership& m, const MembershipDef& d, const std::string& how);
    PersonId memberLeader(const Membership& m) const;
    PersonId banditChief(Membership& m);
    void membershipToJson(nlohmann::json& root) const;
    void membershipFromJson(const nlohmann::json& root);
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
    // world_defeat.cpp
    void captivityHourly();
    void victorWins(Person& v, DefeatPlan& plan, const DefeatContext& ctx);
    bool pickCamp(OutfitId captor, const DefeatRule* rule, const std::string& nearHold, std::string* camp, std::string* location);
    void defeatToJson(nlohmann::json& root) const;
    void defeatFromJson(const nlohmann::json& root, const std::vector<OutfitId>& remap);
    // world_gear.cpp
    void gearGenesis();
    void gearDaily();
    void gearShow(Person& p, const std::string& why);  // tell of a notable change in what he wears
    void gearToJson(nlohmann::json& root) const;
    void gearFromJson(const nlohmann::json& root);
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
    std::vector<DefeatRecord> defeats_;
    Captivity captivity_;
    DefeatHooks defeatHooks_;
    PlayerRenown playerRenown_;
    TitleState title_;
    std::map<PersonId, float> fame_;
    std::vector<Alliance> alliances_;
    std::vector<HiveCaptive> hiveCaptives_;
    RenownHooks renownHooks_;
    Rng gearRng_{ 0x6765617221ULL };            // gear's own rolls, so the rest of the world's draws stay as they were (saved)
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
    // recruitment (world_recruit.cpp)
    std::vector<JoinRecord> joins_;
    std::map<OutfitId, float> fortune_;                   // -1..1: how its wars go (saved)
    std::map<OutfitId, std::int64_t> lastBattle_;         // its last battle, won or lost (saved)
    RecruitHooks recruitHooks_;
    bool commonersSeeded_ = false;                        // genesis made the ordinary folk (saved: old saves get them once)
    // the player's memberships (world_membership.cpp)
    PlayerProfile profile_;                               // saved
    std::map<std::string, Membership> memberships_;       // by membership key (saved)
    std::vector<MemberJob> memberJobs_;                   // saved
    std::map<OutfitId, int> playerKillsOf_;               // members of each outfit the player killed (saved by key)
    int banditKills_ = 0;                                 // outlaws of no outfit (saved)
    std::map<std::string, std::int64_t> memberJobNext_;   // no new leader's job before this hour (saved)
    JobId jobsSeenUpTo_ = 0;                              // betrayal check: player jobs looked at so far (saved)
    MembershipHooks membershipHooks_;
    Rng memberRng_{ 0x6D656D626572ULL };                  // membership's own rolls (saved), so the world's draws stay as they were
};

}  // namespace gb
