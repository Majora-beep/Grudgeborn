#pragma once
#include "gb/alife.h"
#include "gb/alliance.h"
#include "gb/data.h"
#include "gb/feuds.h"
#include "gb/follower.h"
#include "gb/inns.h"
#include "gb/reputation.h"
#include "gb/letters.h"
#include "gb/news.h"
#include "gb/jobs.h"
#include "gb/join.h"
#include "gb/vampire.h"
#include "gb/hunts.h"
#include "gb/intel.h"
#include "gb/outfit.h"
#include "gb/planned.h"
#include "gb/person.h"
#include "gb/plan.h"
#include "gb/planned.h"
#include "gb/politics.h"
#include "gb/rng.h"
#include "gb/witness.h"
#include "gb/nightcrimes.h"
#include "gb/raids.h"

#include <functional>
#include <span>
#include <nlohmann/json_fwd.hpp>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <nlohmann/json_fwd.hpp>
#include <algorithm>
#include <unordered_map>

namespace gb {

struct NoticeMsg;  // gb/notices.h

// The stars on his card, 1..5: how dangerous he is to the player (world_traits.cpp; the menu and his second wind).
int threatStars(const Person& p);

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
                                          HitSquad,       // sent from abroad after a wipe-out (Thalmor Justiciars)
                                          HiredBlades, JobMark,    // jobs: a contract on the player; the mark of a player job
                                          JobAmbush,               // ...and those who come to free the man he escorts
                                          Intercept,               // leads: the men of a plan the player was told of, where he was told
                                          LeadAmbush };            // ...or the friends of a liar, waiting for him there
struct EncounterRequest {
    EncounterKind kind = EncounterKind::RoadAmbush;
    PersonId lead = kNoPerson;
    std::vector<PersonId> crew;
    OutfitId outfit = kNoOutfit;
    std::string reason;
    FollowerId targetFollower = kNoFollower;  // he comes for one of the player's followers, not the player
    // Those who come later, into the fight (world_chain.cpp): a shield-brother, a rival nemesis after the same prey.
    struct Late {
        PersonId who = kNoPerson;
        float afterHours = 0.2f;  // game hours after the encounter starts (about a minute of real time at 20x)
        bool rival = false;       // he hates the lead too: he goes for him, not only the player
        std::string why;          // shown when he arrives
    };
    std::vector<Late> late;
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
    NightRules night;                   // INI [NightCrimes] (world_nightcrimes.cpp)
    RaidRules raids;                    // INI [Raids] (world_raids.cpp)
    MindRules minds;                    // INI [Minds] (world_minds.cpp)
    StreetRules street;                 // INI [Street] (world_street.cpp, world_standoffs.cpp)
    int historyYears = 6;               // years simulated before the player arrives
    int maxChronicle = 4000;            // oldest entries trimmed past this
    // Downed state (INI [Downed]): mode, yield scale; the limits use rules.h unless set (> 0, >= 0).
    int downedMode = DownedGrudges;
    float yieldChanceScale = 1.0f;
    int masks = 1;                      // a mask or a hood hides the player: 0 never, 1 yes, 2 a closed helmet too
    bool demandSurrender = true;        // Activate by a badly hurt enemy: he may give up
    float surrenderHealth = 0.25f;      // ...at this share of his health or less
    float surrenderScale = 1.0f;        // ...times his chance (rules.h kAskedYield)
    int downedMaxHostiles = 0;
    float downedCooldownMinutes = -1;
    float downedNemesisChance = 0.5f, downedGrudgeChance = 0.25f;
    // Patrol aid (INI [Aid]): on/off, the allied range in metres (others scale with it), sim patrol chance per check.
    bool aidEnabled = true;
    float aidRangeMetres = 0;           // 0: rules.h
    float patrolChance = -1;            // -1: rules.h, 0: no sim patrols
    int xrayCap = 200;                  // X-ray log entries kept per save
    // Alliances (INI [Alliances]): on/off, how often they form, a cap on allies per outfit (0 = the data's), how much
    // of the player's notoriety allies pass on, nemeses and warbands of allied outfits riding together, allies in wars.
    bool alliancesEnabled = true;
    float allianceChanceScale = 1.0f;
    int allianceMaxAllies = 0;
    float allianceHeatScale = 1.0f;
    bool allianceJointCrews = true;
    bool allianceWarAid = true;
    IntelRules intel;                   // INI [Interrogation]
    // Gear (INI [Gear]): on/off, and a multiplier on every gain (losses are not scaled).
    bool gearEnabled = true;
    float gearPace = 1.0f;
    // Skills and levels (INI [Levels]): on/off, and a multiplier on every gain of practice.
    bool levelsEnabled = true;
    float levelPace = 1.0f;
    VampireRules vampires;              // INI [Vampires]
    PoliticsRules politics;             // INI [Politics]
    HuntRules hunts;                    // INI [Hunts]
    TownsfolkRules townsfolk;           // INI [Townsfolk]
    // Checkpoints (INI [Checkpoints]): outfits at war post men on their roads; a multiplier on how strict they are.
    bool checkpointsEnabled = true;
    float checkpointStrictness = 1.0f;
    // Reputation (INI [Alignment]): the whole system, and the world's answers one by one.
    bool alignment = true, alignPrices = true, alignSpeech = true, alignRemarks = true;
    bool alignAreaNotice = true;  // a notice of the hold's reputation of him when he enters it
    bool alignStance = true;  // his figure on the Reputation page stands as his rank does (alignment.json ranks' stance)
    // Recruitment (INI [Recruitment]): people joining and leaving outfits.
    bool recruitEnabled = true;
    float recruitScale = 1.0f;          // multiplies every drive and push
    int commonersPerHold = -1;          // ordinary folk kept per hold (-1: rules_recruit.h, 0: none)
    // The player's memberships (INI [Membership]): on/off, trials, taking the leader's seat, how often the leader has work.
    bool membershipEnabled = true;
    bool memberTrials = true;           // off: no trial asked, where a trial would stand in for a sponsor or a conversion
    bool memberSuccession = true;       // off: no challenges and no appointments
    float memberJobRate = 1.0f;         // multiplies the leader's daily chance of a job
    // The player's story (INI [Story]): kept at all; Grudgeborn's own deeds copied into it; how many of those it keeps.
    bool playerStory = true;
    bool storyDeeds = true;
    int storyDeedsMax = 400;
    AlifeRules alife;                   // INI [ALife]: squads on the road graph (world_alife.cpp)
    KidnapRules kidnap;                 // INI [Kidnapping] (world_kidnap.cpp)
};

// People in id order. The people map's own order depends on how it was filled, so a world loaded from a save walks it
// differently from the one that was saved: every loop over people that draws from a random stream walks this instead.
inline std::vector<PersonId> sortedIds(const std::unordered_map<PersonId, Person>& people) {
    std::vector<PersonId> ids;
    ids.reserve(people.size());
    for (const auto& [id, p] : people) ids.push_back(id);
    std::ranges::sort(ids);
    return ids;
}

class World {
public:
    World(std::uint64_t seed, WorldData data, WorldSettings settings = {});
    // Planned-event handlers hold this world's address: a World is never copied or moved.
    World(const World&) = delete;
    World& operator=(const World&) = delete;

    // ---- setup ----
    // Builds outfits, leaders, rosters, camps and years of past events. Call once per new world.
    void genesis(std::int64_t nowHour);

    // ---- time ----
    // Simulates every whole hour up to nowHour (capped at 30 days per call: long waits skip ahead coarsely).
    void advanceTo(std::int64_t nowHour);
    std::int64_t now() const { return now_; }

    // ---- people ----
    // given: the name he already goes by (another mod's), else he gets one of ours
    Person& createPerson(Race race, bool female, OutfitId outfit, Tier tier, const std::string& hold, std::string_view given = {});
    Person* person(PersonId id);
    const Person* person(PersonId id) const;
    Person* personByGameRef(std::uint32_t ref);
    const Person* personByGameRefConst(std::uint32_t ref) const;
    const std::unordered_map<PersonId, Person>& people() const { return people_; }
    // A stranger the player just met: give him a name, temper and life, optionally in an outfit.
    Person& meetStranger(Race race, bool female, OutfitId outfit, const std::string& hold, std::uint32_t gameRef, std::uint32_t gameBase,
                         std::string_view given = {});

    // ---- townsfolk (world_townsfolk.cpp, gb/townsfolk.h) ----
    // Who is out in the town's streets this hour and at which spot (capped by INI [Townsfolk] Density), everyone who
    // lives there (or is passing through), and the game placing one of them or sending him back indoors.
    std::vector<TownPresence> townsfolkOut(const std::string& town) const;
    std::vector<PersonId> townsfolkOf(const std::string& town) const;
    void townsfolkPlaced(PersonId id, std::uint32_t gameRef);
    std::string townsfolkFace(PersonId id, const std::vector<std::string>& faces);  // which of these is his ("" none): given once, the least worn in his town
    bool townsfolkGone(PersonId id);  // false: he is no longer only one of the townsfolk (an outfit's, dead): leave him be
    struct TownStop { int spot = 0; int from = 0, to = 0; Doing doing = Doing::Stroll; PersonId with = kNoPerson; };  // hours of the day, [from, to)
    std::vector<TownStop> stopsFor(const Person& p, const TownDef& t, std::int64_t day) const;
    PersonId closestFriend(const Person& p) const;  // of the same town; kNoPerson = nobody that close
    // Lives of their own (world_lives.cpp): how he lives, the odd jobs of a day, and what he is about right now.
    Life lifeOf(const Person& p, const TownDef& t) const;
    bool awayFromWork(const Person& p, int hour) const;  // an hour at the inn or about town, then back
    std::vector<TownErrand> errandsOn(const TownDef& t, std::int64_t day) const;
    std::optional<TownStop> stopNow(const Person& p) const;  // none: at home
    float howClose(PersonId a, PersonId b) const;           // -100 can't stand each other .. 100
    // Wrongs and good turns (world_feuds.cpp): what the town says, and fights called for this hour, for the game to play.
    const std::vector<TownTalk>& townTalk() const { return townTalk_; }
    const std::vector<TownAffair>& townAffairs() const { return affairs_; }
    std::vector<TownFight> townFights(const std::string& town) const;
    std::string townFightLine(bool first, bool blades);     // what he says as it begins
    void townFightBegan(std::uint32_t id);
    void townFightEnded(std::uint32_t id, std::uint32_t winnerRef, bool killed);
    // The life of the street (world_street.cpp, gb/street.h): the mood of a town, its market days and festivals, debts,
    // what people ask of the player, and what comes of his answer.
    bool streetOn() const { return data_.street.loaded && !historyMode_; }
    TownStreet townStreet(const std::string& town) const { return townStreet(town, now_); }
    TownStreet townStreet(const std::string& town, std::int64_t hour) const;
    const Holiday* holidayOn(std::int64_t hour, const std::string& town) const;
    void townShock(const std::string& town, const std::string& what, float weight);
    const std::vector<TownShock>& townShocks() const { return shocks_; }
    const std::vector<TownDebt>& townDebts() const { return debts_; }
    StreetAnswer streetAnswer(std::uint32_t ask, int choice);      // choice: the button; < 0: he never got an answer
    StreetAnswer brawlEnded(std::uint32_t id, bool won);           // a fist fight a StreetAnswer began: the player won it, or did not
    bool standDown(std::uint32_t fight, bool playerThere);         // the player stands by one of them: the other thinks better of it
    std::vector<std::string> takeStreetNotes() { return std::exchange(streetNotes_, {}); }  // for the player, at once
    std::string copyLook(PersonId id) const;                       // OTFT of one who dresses like his idol ("" = as he always did)
    std::optional<PersonId> idolOf(PersonId id) const;             // kNoPerson: the player
    std::optional<JobId> acceptPlea(PleaKind kind, PersonId client, PersonId target, std::uint32_t affair);
    // Two rival bands facing each other on a road (world_standoffs.cpp): the one both of whose bands are in the game now.
    std::optional<StandoffView> standoff() const;
    StandoffStep standoffTick(const StandoffNow& n);
    StandoffStep standoffAnswer(int choice);
    bool standoffArrange();                                        // now, near where the player is (false: no place or nobody for it)
    bool underTruce(SquadId id) const;
    std::function<void(const std::string&)> standoffLog;
    std::vector<Hideout> hideouts() const;                         // world_collect.cpp: who is out in the wilds, hiding from a debt
    const TownDebt* hidingFrom(PersonId id) const;
    std::optional<PyreView> pyreTonight() const;                   // the Companions burn one of theirs tonight (news.cpp has the notice)
    // The printed funerals under way in the Hall of the Dead in `hallTown` that the player has walked in on (world_rites.cpp),
    // and what is said at one: `there` are those who took their places, `priest` whether the hall's own leads it.
    std::vector<RiteView> ritesAt(const std::string& hallTown) const;
    std::vector<RiteStep> riteSteps(const RiteView& v, const std::vector<PersonId>& there, bool priest) const;
    std::vector<std::string> lifeWords(const Person& p) const;  // for the menu: his work, his evenings, whom he keeps with, just now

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
    bool mayGoDown(const Person& p, const DownContext& c = {}) const;  // the kind who can: goesDown without its dice
    // Blows traded with the player lately; or beaten by him, and what becomes of him not yet settled (a day at most).
    bool inFight(const Person& p) const { return p.fightAt >= 0 && now_ - p.fightAt <= (p.beatenFrom >= 0 ? 24 : 1); }
    void fightsOver();
    float blowShare(Person& p, float add) const;                      // of one blow in a fight, that is one wrong
    void maskedWrong(Person& p, Offense what, const OffenseContext& ctx);
    void masksDaily();                                                // they ask around; some find out  // hourly: who lived through a fight with the player hates him for it now
    bool goesDown(std::uint32_t gameRef, const DownContext& c) const;
    // The player demands he give up: his chance (0: not one to ask, or not hurt enough), and his answer. One roll for one
    // day and defeat, against a chance that grows as he bleeds: asking again changes nothing, hurting him more may.
    float yieldChance(const Person& p, const YieldAsk& c) const;
    std::optional<YieldAnswer> demandYield(const Person& p, const YieldAsk& c) const;
    std::optional<YieldAnswer> demandYield(std::uint32_t gameRef, const YieldAsk& c) const;
    DownRules downRules() const;  // rules.h, with the INI's overrides
    void recordDefeat(PersonId victim);                                   // he went down at the player's hand
    MercyOutcome resolveMercy(PersonId victim, const MercyReport& report);  // what the player did before walking away
    bool biding(const Person& p) const;  // mending or honour-bound: won't come for the player for now
    // What he says on his knees, by temper and hate (kick = 0: going down; n: the nth kick while he's down).
    std::string downedLine(const Person& p, int kick) const;
    // Beaten and let live, and no enemy before: does he make one of the player? By his nature, how he was beaten, what was
    // done to him on the ground, and the player's name. 0..1; why, if given, gets the reasons for the log.
    float grudgeTaken(const Person& p, const MercyReport& r, bool maimed, std::string* why = nullptr) const;
    // How the player's ties to the factions look to a man of this one, -1..1: what it thinks of him itself, and whether he
    // stands with its friends or its enemies. 0 for a man of no faction. why: the names that weighed most.
    float factionTies(OutfitId his, std::string* why = nullptr) const;
    const std::string& lastWeigh() const { return lastWeigh_; }  // the last such decision, for the log ("" none in the last verdict)
    void healedAfter(Person& p);  // let live already, and healed after all: he may think better of it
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
    void dragonSlain(const std::string& hold);           // a dragon nobody had a name for, dead by his side's hand
    // Someone saw the player commit a crime. Roll what he does (by temper, crime and how he feels about the player),
    // then apply it: a report reaches the guards in a few hours unless the witness is intimidated or bribed first.
    WitnessReaction rollWitness(const Witness& w, Crime crime);
    void witnessed(const Witness& w, Crime crime, WitnessReaction reaction, const std::string& place, const std::string& hold);
    bool intimidated(const Witness& w, const std::string& place);  // true if it stopped a report
    bool bribed(const Witness& w);
    // A good deed where it happened; the one helped (if a Grudgeborn person) remembers it. campName for CampCleared.
    void deed(Deed d, const std::string& place, PersonId helped, const std::string& campName = {}, int worth = 0);
    // A small kindness (Drink, Coin, Gift): softens a grudge, warms a stranger, and the place notices a little.
    void kindness(PersonId who, Offense kind, const std::string& place);
    void mainQuestProgress(const std::string& quest, int stage, bool completed);
    void visit(const std::string& hold);  // the player is in this hold (remembered once: the menu's Chronicle filter)
    // Called when a report reaches the guards (the plugin adds the bounty).
    std::function<void(const std::string& hold, int gold, bool violent)> onBounty;

    // ---- witnesses and investigations (world_witness.cpp, gb/witness.h) ----
    // A kill the game looked at: who saw it decides when (and whether) the world knows. Without sight (sight.scanned
    // false) the world knows at once, as recordDeath(victim, byPlayer, hold) / recordKill(victim, blame, hold) always did.
    void recordDeath(PersonId victim, bool byPlayer, const std::string& hold, const KillSight& sight);
    void recordKill(PersonId victim, const Blame& blame, const std::string& hold, const KillSight& sight);
    void witnessDied(std::uint32_t gameRef);  // someone known only by his game ref died: if he saw a kill, he tells no one
    // What happened to a body after the kill (the plugin reports what it sees).
    void corpseLooted(PersonId victim, bool ammo);  // ammo: the arrows or bolts in him went too
    void corpsePlanted(PersonId victim, const std::string& form, const std::vector<std::string>& keywords);  // left on or by him
    void corpseMoved(PersonId victim);              // dragged away and hidden
    void corpseGone(PersonId victim);               // ash, eaten, disintegrated: nothing to find
    void playerSeenIn(const std::string& hold);     // the player walked through a town of this hold (sightings)
    const std::vector<KillCase>& killCases() const { return cases_; }
    const KillCase* killCase(KillCaseId id) const;
    const KillCase* caseOf(PersonId victim) const;  // the newest case for this man, if any
    // For the news: is this chronicle entry common knowledge? (a player's kill only once someone knows it was him)
    bool talkedOf(const ChronicleEntry& e) const;
    bool bodyFound(PersonId victim) const;          // false while he is missing (no case: true)
    // Search parties on their way to a body in this hold (the game may put them in the world).
    std::vector<SearchView> searchParties(const std::string& hold) const;
    void searchInGame(KillCaseId id);               // the game placed them: the sim waits for searchArrived
    std::string searchArrived(KillCaseId id, bool playerAtBody);  // they reached the body: the verdict, for the player
    // Called when a case is settled (Known, Unsolved or Lost). Jobs, wipe-outs, the menu: anything that waited on "they know".
    using KillHook = std::function<void(const KillCase&)>;
    void addKillHook(KillHook h) { killHooks_.push_back(std::move(h)); }
    int weaponFame(const std::string& form) const;  // kills known to be done with this weapon

    // ---- reputation (world_alignment.cpp, gb/alignment.h) ----
    // The player's true alignment (-1000 reviled .. 1000 revered) and what a hold believes of him.
    bool alignmentOn() const { return data_.align.loaded && settings_.alignment; }
    float alignmentTruth() const { return align_.truth; }
    // His overall reputation: the truth less what no one knows (deeds still hidden, or buried for good).
    float alignmentOverall() const;
    // A hold's reputation of him: the overall one, moved at most areaMaxShift by what he did there (known deeds in the
    // hold, its standing, the people there who think well of him).
    float believedIn(const std::string& hold) const;
    float areaShift(const std::string& hold) const;
    float alignLimit(float base, float v) const;               // keep v in the tier of `base` (bad / good); a Neutral base: free
    // The line shown when he walks into a hold ("Whiterun Hold: here you are Ruthless (across Skyrim, Wicked)").
    std::string areaNotice(const std::string& hold) const;
    std::function<void(const NoticeMsg& m)> onNotice;     // a notice the world sends itself (a deed moved his reputation)
    std::function<std::string(std::uint32_t gameRef)> nameGiven;  // the name another mod gave him ("" = none): he has no other
    std::function<void(const std::string& text)> onAreaEntered;  // he entered another hold (INI bAreaNotice)
    bool heardOfIn(const std::string& hold) const;             // anyone there knows anything of what he did
    float outfitBelief(OutfitId id) const;                     // a faction: the overall reputation moved by its own regard and its holds; the Brotherhood also knows the hidden
    const AlignRank& rankOf(float score) const;
    int bandOf(float score) const;                             // -3 Dreaded .. 0 .. 3 Paragon (ranks' order)
    float leaningOf(OutfitId id) const;                        // -1 wicked .. +1 good (data)
    // A deed the game saw (crime stats, feeding, a quest outcome) or the world worked out. Returns the deed id (0: none).
    std::uint32_t alignmentDeed(const std::string& key, const AlignContext& ctx);
    // A hidden deed came out (a body found, a witness talked, an interrogated man named him): believed in `hold`.
    bool alignmentFoundOut(std::uint32_t deedId, const std::string& hold, float firmness = 1.0f);
    bool alignmentFoundOutVictim(PersonId victim, const std::string& hold, float firmness = 1.0f);
    void alignmentFromStory();                                 // outcomes told by his story (AlignQuest::story)
    void alignmentOutcome(const AlignQuest& q, bool rumour);   // once each
    void alignmentTakeBack(const AlignQuest& q);               // counted once, but the quest had ended another way
    void alignmentFromRenown(const PlayerRenown& r);           // quest outcomes and stat counts from the game's poll
    Nature natureOf(const Person& p) const;
    // How someone of this nature answers what his hold believes. Non-const: the remark is a roll.
    Reaction reaction(const Nature& n, RemarkKind kind);
    float alignJobWeight(OutfitId id) const;                   // weight of its offers to the player; 0 = it won't offer work
    // Pay follows his fame, and his name as far as the work asks for one: trusted for an escort, feared for a debt (world_jobs.cpp).
    float jobPayScale(OutfitId employer, const Person* client, const JobType& t) const;
    std::string jobPayNote(const PlayerJob& j) const;          // "They trust your name: the pay is 30 percent better."
    float alignRewardScale(OutfitId id) const;                 // what it pays for a job
    float alignBountyScale() const;                            // repeat offenders: the guards add more
    bool alignAidRefused(OutfitId id) const;                   // a good outfit won't help a monster (and the wicked a saint)
    const AlignmentState& alignment() const { return align_; }
    // What people at large know of him (world_public.cpp): his arms, skills, deeds, crimes, company.
    void playerSeenFighting(const PublicSight& s);
    void publicCatchUp();                                      // once, for a world from before people kept count
    PublicView publicKnowledge() const;
    std::vector<AlignView> alignHolds() const;
    std::vector<AlignView> alignOutfits() const;               // outfits with an opinion, strongest first
    const std::string& alignHold() const { return alignHold_; }  // where the player is
    // ---- the X-ray (world_xray.cpp) ----
    // A hit the game measured: into the save's X-ray log (kept to settings.xrayCap) and, for one of our people, his wounds.
    const xray::Entry& recordShot(xray::Entry entry);
    // Who the X-ray says hit him when the player did: his name until he drank his first dragon soul (MQ104), then
    // "the Dragonborn" (the user, 2026-12-19); "the stranger" while the world doesn't know his name yet.
    std::string xrayPlayerName() const;
    void renameXrayPlayer();  // hits logged as "the Dragonborn" before he was one take his name (older saves too)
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
    // ...as the game saw it (world_witness.cpp): counted when his comrades tell, or when they miss him.
    void recordUnnamedKill(OutfitId outfit, const std::string& hold, const KillSight& sight);
    const std::vector<UnnamedLoss>& unnamedLosses() const { return unnamed_; }
    // The player cleared a camp. Its holder loses a share of its strength; an outfit in its last stand is finished with
    // its base, which is the last thing to do. Camps and hideouts' campCleared(camp, true) calls this first, before it
    // empties the camp.
    void playerClearedCamp(std::size_t camp);

    // ---- A-Life (world_alife.cpp, gb/alife.h): squads on the road and terrain graph ----
    std::vector<QuestGate> surgeGates() const;                  // quest stages the game should report for the surges
    bool surging(const std::string& key) const { auto it = surges_.find(key); return it != surges_.end() && it->second.ended < 0; }
    bool alifeOn() const;                                       // INI [ALife] bEnabled and the data loaded
    // Every poll from the game: where the player is; back come the squads to place, steer or take away.
    std::vector<SquadOrder> alifePoll(const AlifeContext& ctx);
    void alifeReport(const SquadReport& r);                     // what came of a squad's actors
    std::vector<RemainsView> alifeRemains(const AlifeContext& ctx) const;  // bodies of offline fights to lay out here
    void alifeRemainsLaid(std::uint32_t id);
    std::vector<ClearedCampView> alifeClearedCamps(const AlifeContext& ctx) const;  // camps the guards cleared, near the player
    void alifeCampSettled(const std::string& location);          // the game laid that camp's own occupants dead
    std::string squadManName(SquadId squad, int member) const;  // "" = none (a beast, bLastingMembers=0)
    std::string squadManName(std::uint32_t man) const;          // by his own number, alive in some squad ("" = gone)
    bool squadManAlive(std::uint32_t man) const;                // the game keeps his body for as long as this
    // What the player's character knows of the squads (world_squadmap.cpp): seen, told by his own side, by a prisoner,
    // a guard, a traveller, an innkeeper. Each says when, and how surely.
    std::vector<SquadMap> squadMaps() const;
    std::vector<SquadGround> squadGround() const;               // the land under the marks: never changes while the game runs
    std::string squadManOfRef(std::uint32_t ref) const;         // the name of one of a squad's men in the game now
    std::string squadTalkedTo(std::uint32_t ref, OutfitId outfit, const std::string& hold);  // the player spoke with him: what he tells of the roads
    Rankings rankings() const;
    const std::map<SquadId, SquadSighting>& sightings() const { return sightings_; }
    std::string squadRumour(const std::string& hold);           // an innkeeper's talk of the roads ("" = nothing to tell)
    std::string squadsBetrayed(OutfitId outfit, const std::string& by, bool lie);  // a prisoner gives up where his people are
    // Met on the road (world_squadmeet.cpp): someone calls for help, rivals after the same work.
    std::optional<Messenger> messenger();                       // to be placed now (told once)
    std::optional<RoadAsk> roadAsk();                           // someone wants a word (told once)
    RoadAnswer roadAnswer(std::uint32_t id, int choice);        // choice -1: he never answered
    std::optional<FarSign> farSign() const;                     // the nearest fight out of sight, within earshot
    std::optional<FindView> findView() const;                   // what lies at a ruin's door near him (world_squadlife.cpp)
    void findTaken(std::uint32_t id);
    std::string findRumour();                                   // an innkeeper's talk of a find ("" = none, or he knows)
    SquadCommand squadCommand() const;                          // men of his own: whether he may have any, and what they do
    RoadAnswer squadOrder(SquadTask task, const std::string& where);
    std::vector<SmokeView> smokes() const;                      // burnt camps near the player
    std::vector<SquadView> alifeSquads() const;                 // every squad (console, log, tests)
    const std::vector<Squad>& squads() const { return squads_; }
    const Squad* squad(SquadId id) const;
    std::vector<std::pair<std::string, SquadId>> alifeCamps() const;  // bandit camps and who holds them (0: empty)
    void alifeLocationCleared(const std::string& location);     // the player cleared a camp or den
    int baseOf(const Outfit& o) const;  // the camp a last stand holds out in (index), -1 = none
    // The game's own leader or officer (a unique actor the sim knows only by name): his living Person, if any.
    // "Chief Yamarz" in the game finds the leader "Yamarz" of the data.
    Person* loreLeaderNamed(std::string_view gameName);
    // A mod's NPC was taken for one of the game's own by his name (before 0.1.6: a companion called Astrid): he is let go,
    // and the real one is unmet again. The game's people are never disowned.
    void disownLore(std::uint32_t gameRef);

    // ---- the game's own officers (world_lore.cpp) ----
    // Galmar under Ulfric, Brynjolf under Mercer: outfits.json "loreRanks", seated before any invented officer.
    bool isLore(const Person& p) const;  // the lore leader of his outfit, or one of its lore officers
    // A lore person's reference is dead in the game (the Companions' questline killed Skjor): dead here too, no blame.
    void loreDied(PersonId id);
    struct LoreWatch { PersonId person; std::string plugin; std::uint32_t ref; };
    std::vector<LoreWatch> loreWatch() const;  // the living lore officers with a reference the game layer can check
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
    // ---- wearing a title (world_titles.cpp, gb/titles.h) ----
    std::vector<PlayerTitle> ownTitles() const;           // everything he can wear
    std::optional<PlayerTitle> wornTitle() const;
    bool wearTitle(const std::string& shown);             // "" = none; false: not one of his
    bool moraReady() const;                               // Hermaeus Mora's blessing: his title worn, and not used today
    void moraUsed();
    std::function<void(const Wipeout&)> onWipeout;                        // after the world has responded
    std::function<void(const std::string& global, float value)> onGameGlobal;  // aftermath SetGlobal (the plugin sets it)

    // ---- the player's defeat (world_defeat.cpp) ----
    // The player went down. killerOutfit: the killer's outfit if he isn't a person the world knows yet.
    DefeatPlan playerDefeated(const DefeatContext& ctx, OutfitId killerOutfit = kNoOutfit);
    const Captivity& captivity() const { return captivity_; }
    void endCaptivity(CaptivityEnd how);
    // Held: what the player tries (gb/defeat.h CaptiveAct), and what the game set up (the jailer, the followers left
    // waiting where he fell).
    CaptiveResult captiveAct(CaptiveAct act, const CaptiveFacts& facts);
    void captivityStaged(std::uint32_t jailerRef, const std::vector<std::uint32_t>& waiting);
    // Ended: what the game still has to undo (the captors' factions, the waiting followers), until it says it did.
    const CaptivityAftermath& captivityAftermath() const { return aftermath_; }
    void captivityAftermathDone() { aftermath_ = {}; }
    // The game moved the ones who beat him off (DefeatPlan::foesLeave): they keep away until foesSent().until,
    // counted from when he wakes (hoursOut: how long he lies there, not yet passed).
    void foesSent(const std::vector<std::uint32_t>& refs, float hoursOut);
    const FoesSent& foesSent() const { return foesSent_; }
    void foesSentDone() { foesSent_ = {}; }
    // The robber died at the player's hand: what he held comes back. Returns the items not already on corpseRef.
    std::vector<HeldItem> reclaimHeld(PersonId robber, std::uint32_t corpseRef);
    // He was placed in the game again as ref: what he holds that isn't on that reference yet (now marked as on it).
    std::vector<HeldItem> heldToPlace(PersonId who, std::uint32_t ref);
    const std::vector<DefeatRecord>& defeats() const { return defeats_; }
    DefeatHooks& defeatHooks() { return defeatHooks_; }

    // ---- the player's renown and the title of the one who beat him (world_title.cpp) ----
    // What the game reports of the player: the gate (MQ104, MQ105), quest counters, specific quests done.
    void playerRenown(const PlayerRenown& r);
    // ---- what the player knows of the outfits (world_discovery.cpp): the Hierarchy lists the known ----
    // Each discovery is a chronicle line and a "Faction discovered" notice; quiet: none (an older save). None is known
    // from the start, not even the famous (the user, 2026-12-19).
    void discoverOutfit(OutfitId o, std::string_view how, bool quiet = false);
    void talkedTo(OutfitId o, PersonId who);                          // a conversation with one of them (who: if the world knows him)
    void discoverByLine(const std::string& line, bool quiet);         // a step of their quest line (Outfit::storyLine)
    void discoverByFactions(const std::vector<std::string>& playerFactions);  // he is one of them in the game
    void discoverySweep(bool quiet);                                  // anyone who knows him already (heat, a debt, met)
    void forgetFameOnly();                                            // a save from when the famous were known from the start
    const PlayerRenown& renown() const { return playerRenown_; }
    bool titleGate() const { return playerRenown_.dragonborn && playerRenown_.greybeards; }
    float renownFactor() const;         // 1 + weighted counters (capped) + specific quests, capped
    float winWorth() const;             // fame for beating the player now: base x renownFactor, capped
    const TitleState& title() const { return title_; }
    float fameOf(PersonId p) const;
    RenownHooks& renownHooks() { return renownHooks_; }

    // ---- what a nemesis says to the player's face (world_taunts.cpp, data/taunts.json) ----
    // The tags his record gives him ("beatPlayer", "spared", "cameBack", "burned", "hothead", "nord"...), and a line
    // for the moment, chosen from the matching ones (the most specific first) and filled in. "" = nothing fits.
    // Pure: the same meeting gives the same line; the next meeting may give another.
    std::vector<std::string> tauntTags(const Person& p) const;

    // ---- the chain of command (world_chain.cpp) ----
    // Who answers to whom, bodyguards, shield-brothers. Kept after every shake-up and checked daily (old saves too).
    void chainOfCommand(Outfit& o);
    void chainDaily();
    std::vector<PersonId> bodyguardsOf(PersonId master) const;
    PersonId swornOf(PersonId p) const;  // his living shield-brother, if any
    // An encounter takes shape: his bodyguards ride with him; his shield-brother and a rival nemesis may come later.
    void bringSworn(EncounterRequest& req);

    // ---- making death stick (world_comeback.cpp) ----
    // The game saw how he died: his soul went into the player's gem, or he burned. Such a death is sure: he will not
    // crawl away from it. Call before recordDeath; it applies to that one death.
    void deathConfirmed(PersonId who, bool soulTrapped, bool burned);
    // Beheadings and lost limbs. A head can come off after the death is recorded (a moment later, or a blow on the
    // corpse), so the game looks at these bodies (reference FormIDs) and says what it found missing (LostPart flags).
    // No head: he is dead for good, even if he was going to crawl away. An arm or a leg: he comes back maimed there.
    std::vector<std::uint32_t> bodiesToCheck() const;
    void bodySevered(std::uint32_t gameRef, std::uint32_t lost);

    // ---- combat traits (world_traits.cpp): read from his record, applied by the game ----
    std::vector<CombatTrait> combatTraits(const Person& p) const;
    std::vector<std::string> combatTraitKeys(const Person& p) const;
    SecondWind secondWind(const Person& p) const;  // his rally when half beaten (world_traits.cpp)

    // ---- shame and madness (world_shame.cpp) ----
    void shamed(Person& p, const MercyReport& r);  // the player beat and spared him
    void shameDaily();                             // the shamed lose their seats

    // ---- death threats (world_threats.cpp) ----
    bool threatened(const Person& p) const;
    void takeThreat(Person& p);                          // he takes the player's letter as a death threat
    PersonId threatDue() const;                          // the threatened man who sets out next, kNoPerson if none
    std::int64_t threatTried_ = -1000;                   // the hour the last one was sent (not saved: his journey is)
    void threatKept(Person& p, const std::string& hold); // the player killed him anyway
    std::string taunt(PersonId id, TauntMoment m) const;
    // Falmer captives below; freeing them all at a hive (the player cleared it, or broke out with them).
    const std::vector<HiveCaptive>& hiveCaptives() const { return hiveCaptives_; }
    std::vector<PersonId> freeCaptivesAt(const std::string& location, bool withPlayer);

    // ---- skills and levels (world_levels.cpp): practice for the skills of what he carries; a level from the rises ----
    bool levelsOn(const Person& p) const;              // false: no skills (dragons, or [Levels] off)
    int levelOf(const Person& p) const;                // 0 when levels are off
    PersonSkills skillsOf(const Person& p) const;      // his, or what he would start with if not seeded yet
    std::vector<std::pair<Skill, float>> kitSkills(const Person& p) const;  // what his weapon, shield, armour and spells train
    ArmorWeight armorOf(const Person& p) const;        // what the game saw, else his outfit's gear tier
    int fightingSkill(const Person& p) const;          // his best weapon or school + half his level
    Growth growth(const Person& p) const;              // what the game adds to his actor (SpawnRequest::growth)
    LevelView levelView(const Person& p) const;
    void equipmentSeen(Person& p, const EquipSeen& e); // the game dressed him: what he really carries trains from now on
    void actorStatsSeen(Person& p, const ActorStats& s);  // his actor's real level and skills become his start; gains kept
    void train(Person& p, float uses, const std::string& why);  // practice split over his kit (rules_levels.h)
    void trainSkills(Person& p, std::initializer_list<Skill> skills, float uses, const std::string& why);  // a quiet job's skills
    void levelKill(Person& killer, const Person& dead, const std::string& why);  // more for a better man
    void levelsJob(const Contract& c, const JobType& t, JobEffect effect, bool bloody, bool success, int cut, const std::string& boss);
    void levelsBattle(OutfitId winner, OutfitId loser, const std::string& hold);
    void levelsPlanned(const PlannedEvent& e);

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
    const War* warBetween(OutfitId a, OutfitId b) const { return const_cast<World*>(this)->warBetween(a, b); }
    std::vector<Camp>& camps() { return camps_; }
    const std::vector<Camp>& camps() const { return camps_; }
    std::vector<PersonId> roster(OutfitId id) const;  // living, active members, leader first
    // A locked lore leader (Tullius, Ulfric, Madanach...): only the game's own quests decide his fate.
    bool untouchable(const Person& p) const;

    // ---- alliances (world_alliances.cpp) ----
    // Why two outfits would (or never would) stand together: shared causes, enemies, Powers, people, relation, lore.
    Affinity affinity(OutfitId a, OutfitId b) const;
    // What stops them allying today ("" = nothing): the veto, war, bad blood, full ranks, a recent break. relief: a
    // common enemy or the player makes strange bedfellows (threshold and relation relax by this much).
    std::string allianceBlock(OutfitId a, OutfitId b, float relief = 0) const;
    const Alliance* allianceBetween(OutfitId a, OutfitId b) const;
    Alliance* allianceBetween(OutfitId a, OutfitId b);
    bool allied(OutfitId a, OutfitId b) const { return allianceBetween(a, b) != nullptr; }
    std::vector<OutfitId> alliesOf(OutfitId o) const;
    int maxAllies(const Outfit& o) const;
    const std::vector<Alliance>& alliances() const { return alliances_; }
    const std::vector<AllianceBreak>& allianceBreaks() const { return allianceBreaks_; }
    // Make one directly (genesis pacts, a champion's fame, tests). nullptr if either side can't (allianceBlock with
    // `relief`), unless force. Logs the chronicle line (text = "" for the usual one; secret ones log nothing).
    struct AllianceTerms {
        AllianceOrigin origin = AllianceOrigin::Envoys;
        AllianceTier tier = AllianceTier::Pact;
        std::string cause;
        OutfitId against = kNoOutfit;
        bool againstPlayer = false, secret = false;
        PersonId by = kNoPerson;
        float relief = 0;
        bool force = false;
        std::string text;
        float strength = -1;            // how firm it starts (-1 = allianceTarget)
        bool uneasy = false;            // whatever the numbers say
        bool held = false;              // a quest holds it (Alliance::held)
        std::string quest;              // the quest event that made it
    };
    Alliance* formAlliance(OutfitId of, OutfitId with, const AllianceTerms& terms);
    // End one (index into alliances()). culprit: who broke it (kNoOutfit = neither). text "" = the usual line.
    // turn: the chance they turn on each other (-1 = by the rules); turnText: the line if they do ("" = the usual).
    void breakAlliance(std::size_t index, AllianceEnd why, OutfitId culprit = kNoOutfit, std::string text = {}, bool player = false, float turn = -1,
                       std::string turnText = {});
    // How firm it is right now, toward which its strength drifts (trust, affinity, tier, the threat, a treaty, age).
    float allianceTarget(const Alliance& al) const;
    bool allianceBound(const Alliance& al) const;  // the threat it was made against is still there
    // The player tries to buy `target` out of its alliance with `ally` (gold already taken from him; refund = what
    // comes back). Proud and loyal men may take it as an insult.
    struct TurnResult {
        bool broke = false, insulted = false;
        int refund = 0;
        std::string text;
    };
    TurnResult turnAlly(OutfitId target, OutfitId ally, int gold);
    // The player's deed raised `victim`'s notoriety by `heat`: allies hear of it (a share by how close they are).
    void alliesHearOfPlayer(OutfitId victim, float heat);
    // An encounter is going out: a nemesis may bring one from an allied outfit, a warband men of an ally that also
    // wants the player (called at the end of pollEncounter).
    void shapeAlliedEncounter(EncounterRequest& req);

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
    void setPlayerName(std::string name) {  // letters, the X-ray log, and (rarely) rumours
        news_.playerName = name;
        playerName_ = std::move(name);
        renameXrayPlayer();
    }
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
    std::string guardBase(const std::string& outfitKey) const;  // world_checkpoints.cpp: a hold's guard as the game has them, "" for anyone else
    bool fortNotTheirs(const Camp& c) const;  // a civil war fort the game still fills with somebody else than its holder
    bool campEmpty(const Camp& c) const;  // nobody to clear out: emptied in this world, or the game's own flag says so
    void campSeen(int camp, bool gameCleared);  // the plugin's first look at the cleared flag (no event)
    void treasuryStocked(int camp, int coin, std::uint32_t strongboxRef);  // the plugin put coin in the strongbox
    int robTreasury(int camp, int coinTaken);    // the player took coin; returns the outfit money drained
    void destroySupplies(int camp, float share);  // 0..1 of the cache burned, emptied or scattered
    void raidCaravan(std::uint32_t id, bool byPlayer);
    // Carts on the roads (world_carts.cpp, gb/carts.h): one near the player, put in the game and walked down its road.
    std::optional<CartOffer> cartPoll(const AlifeContext& ctx);
    const Caravan* cartPlace(std::uint32_t id, float along, double hours, bool attacks);  // the game takes it; attacks: INI
    CartStep cartStep(std::uint32_t id, const GraphPoint& at, double hours);
    std::optional<CartAttack> cartAttack(std::uint32_t id);
    void cartEvent(const CartEvent& ev);
    std::vector<ItemCount> cartItems(const Caravan& k) const;   // what lies in its chest (the same every time it is asked)
    std::vector<CartView> cartViews(double hours) const;

    // ---- everyone the player meets has a mind (world_minds.cpp, gb/minds.h) ----
    // Those near the player now: they are met, see what he does, think, and some of them act.
    std::vector<MindAct> mindsTick(const MindScene& scene);
    bool knowsUnderMask(const Person& p) const;                       // a mask doesn't fool him
    void unmasked(PersonId id, const std::string& how);               // he learns who the masked stranger was
    // Something happened to `ref` (or was done by him) at the player's hand: he, and those near who see it, take it in.
    void mindIsNow(MindId id, const std::string& name, int bond);  // a named one: the name the game shows for him, his rank with the player
    std::string mindTalked(const MindSeen& who);                   // the player spoke with him: the name he gives, if he just did
    void mindFelt(std::uint32_t ref, Saw what);                    // done to him
    void mindsWitness(const MindSeen& victim, const std::string& name, bool ownName, bool killed, bool faceSeen = true);  // struck or killed in front of whoever is near
    // The player killed someone: who was close to him learns it was him, or doesn't. mindsKilled: for those the world keeps
    // no book on (for its own people the kill's case decides: world_witness.cpp applyKnown). witnessed: word is on its way.
    void mindsKilled(const MindSeen& victim, const std::string& name, bool witnessed);
    void mindsLearn(std::uint32_t ref, std::uint32_t base, const std::string& name, const std::string& place, const std::string& from);
    float mindTie(const Mind& m, std::uint32_t ref, std::uint32_t base) const;
    void mindsSaw(Saw what, std::uint32_t except = 0, std::uint32_t only = 0);  // anything else done in front of them (only: one of them)
    void mindGone(std::uint32_t ref);                              // he is dead
    const Mind* mindByRef(std::uint32_t ref) const;
    const Mind* mind(MindId id) const;
    const std::map<MindId, Mind>& minds() const { return minds_; }
    float mindOpinion(const Mind& m) const;                        // -100..100: his regard, and as a Person his grudge
    void mindShapes(std::uint32_t ref, RemarkKind kind, Reaction& r);  // what he thinks of the player, on top of what his town does
    GraphPoint cartAt(const Caravan& k, float along, float* heading = nullptr) const;
    float cartAlong(const Caravan& k, double hours) const;
    const std::vector<Caravan>& caravans() const { return caravans_; }
    std::vector<Caravan>& caravans() { return caravans_; }  // tests and other systems
    float suspicion(PersonId id) const;       // treasury lost: officers who knew where it was
    std::vector<PersonId> campGarrison(int camp, int count) const;  // named men to stand guard there

    // ---- what the player knows of people he never met (world_leads.cpp) ----
    // Facts learned one by one (Person::intel): his look, old wounds, resistances, temper and vices, faith, where he is
    // found, his secrets, kin, how he fights, his heirloom, his routine. BySight: met, a famous lore leader, or his look
    // learned (the menu shows his figure); Named: some facts but not his look; No: nothing.
    Known known(const Person& p) const;
    bool knowsFact(const Person& p, Fact f) const;  // met counts for what meeting shows (look, how he fights)
    int factsKnown(const Person& p) const;
    bool learn(PersonId id, Fact f, const std::string& how);  // true if it was new
    // Up to n facts from the pool the player doesn't know yet, picked at random: the facts learned.
    std::vector<Fact> learnSome(PersonId id, std::span<const Fact> pool, int n, const std::string& how);
    // A spared man may give up who he answers to, by his temper, his ties to his outfit and his fear of it. How much he
    // tells depends on how freely he talks; what he can tell, on how close he is to the man. The sentence for the
    // mercy line ("" = he kept quiet and there's nothing to say).
    std::string betrayal(Person& p, MercyOutcome out);
    float talkChance(const Person& p, MercyOutcome out) const;
    PersonId superiorOf(const Person& p, bool forBetrayal = true);
    // A man made to talk some other way (a witness frightened or paid): with `chance`, up to n facts about the man
    // above him, as one chronicle line. Returns what he gave up ("" = nothing).
    std::string tellAbove(Person& p, float chance, int n, const std::string& how, const std::string& lead);  // someone above him; prefers men with most unknown
    void papersFound(int camp, bool strongbox);  // the player cleared a camp or opened its strongbox
    // Rumours and broadsheets the player heard or read: each officer named gives up a fact from the pool.
    void heardOf(const std::vector<PersonId>& people, std::span<const Fact> pool, int n, const std::string& how, const std::string& source);

    // ---- kit and habits (world_kit.cpp) ----
    void ensureKit(Person& p);   // style, heirloom, routine: chosen once from his own hash (never the world's Rng)
    void ensureKits();           // every living person (genesis, daily)
    const Inn* innOf(const Person& p) const;
    // Who keeps his evening at that inn at this hour (his weekday, inside his hours, alive, free, in Skyrim).
    std::vector<PersonId> drinkersAt(int inn, std::int64_t hour) const;  // where his routine takes him (nullptr = none)
    void heirloomResolved(PersonId id, std::uint32_t form, const std::string& effect);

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

    // ---- checkpoints (world_checkpoints.cpp): outfits at war post men on their roads, by how bad the war is ----
    const std::vector<CheckpointPost>& posts() const { return posts_; }
    const CheckpointPost* post(std::uint32_t id) const;
    std::vector<const CheckpointPost*> postsIn(const std::string& hold) const;  // manned, in that hold
    const std::vector<WarSeverity>& severities() const { return severity_; }     // the last daily round's
    float severity(OutfitId o, const std::string& hold) const;                   // 0..100, 0 = no war there
    const CheckpointRule* checkpointRule(OutfitId o) const;                      // nullptr: never sets one up
    std::string guardOf(const CheckpointRule& rule, const std::string& hold) const;  // the soldier base of whoever holds that hold
    // Hours a traveller of `traveller` (kNoOutfit: anyone) loses to the roadblocks in `hold` (for journeys and couriers);
    // *stopped: the posts there would seize him (his outfit is at war with theirs).
    float checkpointDelay(OutfitId traveller, const std::string& hold, bool* stopped = nullptr) const;
    // The player at a post: what the guard wants, then what came of the player's answer.
    CheckpointOffer checkpointStop(std::uint32_t post, const CheckpointFacts& f);
    CheckpointOutcome checkpointChoice(std::uint32_t post, CheckpointOption choice, const CheckpointFacts& f);
    void checkpointEvent(const CheckpointEvent& ev);
    std::vector<CheckpointView> checkpointViews() const;
    std::vector<PersonId> postGarrison(std::uint32_t post) const;   // named men standing it
    std::vector<PersonId> raidLeaders(std::uint32_t post) const;    // named men of its planned raid
    // Start a war now (other systems, tests); the usual chronicle line.
    void declareWar(OutfitId attacker, OutfitId defender, const std::string& hold) { startWar(attacker, defender, hold); }

    // ---- chronicle ----
    const std::vector<ChronicleEntry>& chronicle() const { return chronicle_; }
    void log(EventKind kind, std::string text, std::vector<PersonId> people = {}, OutfitId a = kNoOutfit, OutfitId b = kNoOutfit,
             std::string hold = {}, bool player = false);
    // Called for each new entry (the plugin shows notifications / writes the log).
    std::function<void(const ChronicleEntry&)> onChronicle;

    // ---- planned events (world_planned.cpp): the shared model of gb/planned.h ----
    // A behaviour registers a handler for its kind, then plans events: a place, a window, the people taking part. Each
    // hour, events whose window passed are resolved by their handler (evidence left behind); the game plays one live
    // when the player is there (plannedScene / plannedEnded).
    void addPlannedHandler(const std::string& kind, PlannedHandler h);
    // Adds an event (id and planned hour set here). The reference is good until the next event is planned.
    const PlannedEvent& planEvent(PlannedEvent e);
    PlannedEvent* plannedEvent(PlannedId id);
    const PlannedEvent* plannedEvent(PlannedId id) const;
    const std::vector<PlannedEvent>& plannedEvents() const { return planned_; }
    // Still to come (Planned), soonest first; kNoOutfit = every outfit's. For leads, rumours and the menu.
    std::vector<const PlannedEvent*> upcomingPlanned(OutfitId outfit = kNoOutfit) const;
    bool foilPlanned(PlannedId id, const std::string& how);      // stopped in time (a lead, the player): Foiled
    bool callOffPlanned(PlannedId id, const std::string& why);   // its outfit learned it was given away: Void
    // The player is at ctx: an event whose window is open and whose place this is goes Live and is returned for the game
    // to play (actors: the named men to place). Or, when one is under way in his town, a hint.
    std::optional<PlannedScene> plannedScene(const PlanContext& ctx, std::vector<PersonId>* actors);
    void plannedEnded(PlannedId id, const PlannedReport& r);
    const Evidence& leaveEvidence(Evidence ev);
    std::vector<Evidence> evidenceAt(const PlanContext& ctx);    // not yet seen and here now; marked found
    const std::vector<Evidence>& evidence() const { return evidence_; }
    bool atSpot(const Spot& s, const PlanContext& ctx) const;
    bool skipping() const { return skipping_; }                  // the hour being simulated is part of a wait, sleep or journey

    // ---- night crimes (world_nightcrimes.cpp, gb/nightcrimes.h) ----
    // May a night crime take, rob or kill him off-screen? Never lore leaders, children, the Powers' people, the captive,
    // the shielded (a wipeable outfit's last seats), nor anyone of the outfit doing it.
    bool nightPrey(const Person& p) const;
    // Plan one now (the daily round does this by itself). target/place forced for tests and other systems (-1 = pick).
    std::optional<PlannedId> planNight(const std::string& behaviour, PersonId target = kNoPerson, int place = -1);
    const std::vector<Taken>& taken() const { return taken_; }
    std::vector<Taken> takenAt(const std::string& location) const;   // held there now (alive, or changed)
    std::vector<PersonId> freeTakenAt(const std::string& location, bool byPlayer);  // the place was cleared
    const std::vector<ThalmorInformant>& informants() const { return informants_; }
    bool isThrall(PersonId id) const;                   // raised from his grave by a necromancer
    PersonId thrallMaster(PersonId id) const;
    std::vector<NightPattern> nightPatterns() const;    // who does what, where and when (the menu, rumours)
    NightView nightView(PersonId id) const;
    float nightFear(const std::string& town) const;     // 0..1: how frightened a town (or a hold's farms) is of the night

    // ---- raids between outfits (world_raids.cpp, gb/raids.h): planned events of kind "raid" ----
    // Plan one now (the daily round does this by itself). kind/index force the target (index: a camp, a raids.json place,
    // or a caravan id); leadHours forces the hours until the window (-1: a few days, at the hour such men strike).
    std::optional<PlannedId> planRaid(OutfitId raiders, OutfitId target, RaidMotive motive, std::optional<RaidTarget> kind = std::nullopt, int index = -1,
                                      std::int64_t leadHours = -1);
    const std::vector<Raid>& raidList() const { return raids_; }
    const Raid* raid(PlannedId id) const;
    RaidView raidView(const Raid& r) const;
    std::vector<RaidView> raidViews(bool knownOnly) const;          // the menu: what the player knows (or everything)
    bool learnRaid(PlannedId id, RaidSource how);                   // the player now knows of it (a lead, a sign, the menu)
    std::optional<RaidSign> raidSign(const PlanContext& ctx);        // a rumour, a frightened target, scouts, a courier...
    void raidCourierKilled(PlannedId id);                            // the orders found on his body
    std::vector<std::string> takeRaidNews();                         // word that reached the player (a debtor's tip, orders)
    std::optional<RaidOffer> raidOffer();                            // a target asks the player for help (once)
    bool raidAct(PlannedId id, RaidAct act);                         // warn, join, take or turn down a call for help
    // The player is at ctx: a raid whose window is open here goes live (both sides), or the raiders he waits for march by.
    std::optional<RaidStage> raidStage(const PlanContext& ctx, std::vector<PersonId>* raiders, std::vector<PersonId>* defenders);
    void raidEnded(PlannedId id, const RaidReport& r);
    RaidHooks& raidHooks() { return raidHooks_; }
    bool raidsOn() const;
    float raidStanding(OutfitId o) const;                            // ledger standing less half the heat, as the perks read it
    bool playerMayJoin(const Raid& r) const;

    // ---- the player's story (world_story.cpp, gb/story.h) ----
    // What the game says is true now (data/player_story.json rules) and its misc stats: new lines, dated with r.hour
    // (undated when r.catchUp: found already done after a load). Lines are written once.
    void storyReport(const StoryReport& r);
    const std::vector<StoryEntry>& story() const { return story_; }
    bool storyHas(const std::string& key) const;
    // The story as the menu shows it: oldest first, dated, the chronicle's deeds told in the third person.
    std::vector<StoryLine> storyLines() const;
    std::string storyName() const;      // what the story calls the player: the name, else "the Dragonborn" or "the stranger"
    // Canon events in Skyrim during play (rules with "history" in data/player_story.json), oldest first. Recorded whether
    // or not the player's story is on; the simulation never writes here.
    const std::vector<HistoryEntry>& canonHistory() const { return history_; }
    const std::vector<HistoryEntry>& questNews() const { return questNews_; }  // for the papers; forgotten after three weeks
    // When the player came into Skyrim (genesis' "now"). The chronicle before it is the simulation's own back-story: the
    // world remembers it, the Chronicle tab does not show it.
    std::int64_t arrived() const { return arrived_; }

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
    // The journal: every job that holds a journal quest (active ones, and ended ones until the quest is reused), by
    // slot. Active jobs without a quest get one first (a free slot, else the oldest ended job's).
    std::vector<JobView> jobJournal();
    void jobMet(PersonId who);                              // the player spoke with someone
    void locationCleared(const std::string& location);      // the game says a Location was cleared
    std::vector<JobPayout> takeJobPayouts();
    // Work in the papers, and jobs with a course of their own (world_notices.cpp)
    void postNotices(Issue& is);                            // news.cpp: an issue comes off the press
    PostedAnswer takePostedJob(JobId id);                   // the player answers a notice; what to tell him
    std::string postedState(JobId id) const;                // "open", "taken", "done", "gone"
    bool trackJob(JobId id, bool on);                       // in his quest log or not (the Jobs page)
    std::vector<HuntPack> huntPacks() const;
    void packCounted(JobId id, int left);                   // how many of them still live
    void jobGoods(JobId id, bool ready);                    // he carries what was asked for, or no longer
    std::vector<JobCaptive> jobCaptives(const std::string& location) const;
    std::string escortStruck(PersonId who);                 // by the player ("" = nobody's job); what to tell him
    bool jobKeeps(PersonId id) const;                       // held for a job, or walking with the player
    bool jobSeeks(PersonId id) const;
    bool jobReturnsTo(PersonId id) const;   // the player is to come (back) to this giver                       // the player has to find him in his town
    PersonId jobAwaited(const PlayerJob& j) const;          // whom to put in the player's path for it now
    const std::string& jobHold(const PlayerJob& j) const;   // the hold it takes him to now
    bool jobPlaceable(const Person& p) const;
    std::vector<std::string> plannedNotes(const PlayerJob& j) const;  // what the Jobs page says of its course
    // Agents: who carries out a job, and what came of the player killing one.
    std::optional<JobId> agentJob(PersonId who) const;      // the running job he is an agent of, if any
    bool markAgent(JobId job, PersonId who);                // other systems may put a man on a job
    void noteKillContext(PersonId victim, const OffenseContext& ctx);  // before recordDeath: masked? witnessed?
    const std::vector<AgentKill>& agentKills() const { return agentKills_; }
    JobView viewOf(const PlayerJob& j) const;
    void dressJob(const PlayerJob& j, JobView& v) const;            // title, objectiveText, returnText
    bool markComes(const PlayerJob& j) const;                       // the one it is about turns up near the player in j.hold
    std::vector<PersonId> askedAbout(JobId job) const { const auto it = clues_.find(job); return it == clues_.end() ? std::vector<PersonId>{} : it->second; }
    bool jobsNeedPlaceable = true;  // player kill/meet marks must have a known actor base (until spawns use outfit bases)

    // ---- action plans (gb/plan.h, world_plans.cpp): the steps of a planned event ----
    // A behaviour plans an event (gb/planned.h) with the steps its actors carry out. Returns the event's id, 0 if refused:
    // no steps or actors, an unknown place or camp, a window already over, a dead or missing actor. The sim moves the
    // steps along by the hour while nobody watches; the plugin plays them out when the player is there. When they end,
    // the event is settled by its PlannedHandler (World::addPlannedHandler), which reads the steps to see how it went.
    PlannedId planAction(PlannedEvent e, ActionPlan steps);
    const std::vector<ActionPlan>& actionPlans() const { return plans_; }
    ActionPlan* actionPlan(PlannedId event);
    const ActionPlan* actionPlan(PlannedId event) const;
    void registerBehaviour(const std::string& kind, PlanBehaviour b);
    bool resolveStep(const PlannedEvent& e, ActionPlan& a, ActionStep& s);  // the default off-screen outcome of a step
    float stepHours(const ActionPlan& a, std::size_t step, std::int64_t at) const;  // the sim's estimate of a step
    float stepTravelHours(const std::string& from, const std::string& to) const;    // between two step targets
    std::string targetHold(const std::string& target) const;  // the hold a step target lies in ("" unknown)
    // The plugin's side: events with steps to play out where the player is, going live, progress, the end of a live run.
    std::vector<ActionView> actionsNear(const ActionContext& ctx) const;
    ActionView actionView(const ActionPlan& a) const;
    bool actionGoLive(PlannedId id);
    void actionReport(PlannedId id, int step, StepState st, const std::string& note, bool seen);
    void actionEnded(PlannedId id, PlanEnd how);
    void actionSpawned(PlannedId id, int actor, std::uint32_t gameRef);
    // Evidence at places of data/actions.json near the player, not yet put in the world; then marked placed.
    std::vector<EvidenceView> evidenceToPlace(const ActionContext& ctx) const;
    void evidencePlaced(std::uint32_t evidenceId);
    // The test behaviour: a man walks from his camp to a house at night, waits for the dark, goes in, comes out, goes home.
    PlannedId planNightVisit(PersonId who, const std::string& placeKey, std::int64_t day);
    PlannedId planTestVisit(const std::string& placeKey);  // picks a visitor whose outfit holds a camp nearby

    // ---- vampire hunger (world_vampires.cpp) ----
    // Thirst, night hunts, feeding (quiet, drained, turned), Sanguinare Vampiris and its cure, and how holds and families
    // answer. The daily round runs it; these are for the game, the menu and tests.
    bool covenOutfit(OutfitId id) const;                    // vampires.json "covens"
    bool isVampire(const Person& p) const;                  // turned, or a member of a coven
    // The one answer to "what blood does he carry": a vampire by the vampires' model above (Person::blood, the covens),
    // else recruitment's beast blood (Person::calling: werewolf, werebear). calling.blood never holds Vampire.
    BloodKind bloodOf(const Person& p) const;
    OutfitId bloodFromOf(const Person& p) const;            // who gave it: the coven that turned him, or calling.bloodFrom
    // May a vampire feed on him off-screen? Never lore leaders, Powers' people, other vampires, the captive or the
    // shielded (a wipeable outfit's last seats), nor anyone under 16.
    bool preyable(const Person& p) const;
    // One hunt resolved now (the sim does this for a planned hunt the player missed, and in the years before he came).
    // place/prey/outcome/hold: forced (tests, the planned event); kNoPerson / "" = pick. nullptr: no hunt.
    const Feeding* hunt(PersonId vampire, std::optional<FeedPlace> place = std::nullopt, PersonId prey = kNoPerson,
                        std::optional<FeedOutcome> outcome = std::nullopt, const std::string& hold = {}, PlannedId plan = 0);
    // Plan a night hunt as a planned event (gb/planned.h, kind "night_hunt"): a real place (a road stretch, an inn's
    // street, a named farmstead or house), tonight's window, the vampire (and a companion). The daily round does this by
    // itself; forced place/prey/hold for tests. It plays live if the player is there in the window, else the sim settles
    // it when the window closes and leaves evidence (a body bled white).
    std::optional<PlannedId> planHunt(PersonId vampire, std::optional<FeedPlace> place = std::nullopt, PersonId prey = kNoPerson,
                                      const std::string& hold = {});
    // What can be learned of the covens' habits: which coven hunts which hold, where, on what prey (the menu, rumours).
    std::vector<VampirePattern> vampirePatterns() const;
    // A cure before the change (a temple, a potion of Cure Disease, the Vigilants). False if he carried nothing curable.
    bool cureBlood(PersonId who, const std::string& how);
    // Shared with npc-recruitment: a person changes outfit (rank resets, an old leader's seat empties, onJoined is told).
    void joinOutfit(Person& p, OutfitId to, JoinCause cause, PersonId sponsor = kNoPerson);
    // "a person was turned by outfit X": he joins the coven keeping his story, kin and grudges.
    void personTurned(PersonId who, OutfitId by, PersonId sire);
    std::function<void(PersonId who, OutfitId from, OutfitId to, JoinCause cause, PersonId sponsor)> onJoined;
    const std::vector<Feeding>& feedings() const { return feedings_; }
    const Feeding* feeding(std::uint32_t id) const;
    const std::map<std::string, HoldDread>& dread() const { return dread_; }
    const std::vector<Turning>& turnings() const { return turnings_; }
    BloodView bloodView(PersonId id) const;

    // ---- politics (world_politics.cpp, gb/politics.h) ----
    // The civil war in the streets, the Black-Briars, the Battle-Born/Gray-Mane feud, orc chiefs, the caravans, songs.
    // Planned by the daily round; tests and other systems may plan one now. nullopt: nothing fitting to plan.
    // Events are planned on the shared model (gb/planned.h) with kind = the behaviour's key ("speech", "brawl"...).
    std::optional<PlannedId> planPolitic(Politic kind, OutfitId outfit = kNoOutfit);
    std::optional<PlannedId> planExecution(PersonId prisoner);  // a captured Stormcloak sent to the block
    std::optional<PoliticsCast> politicsCast(PlannedId id) const;  // a live politics event's people (nullopt: not politics)
    // An innkeeper's word of a politics event soon to come in this hold (an announced execution, a speech tomorrow).
    std::optional<std::string> plannedRumour(const std::string& hold);
    std::string windowText(std::int64_t from, std::int64_t until) const;  // "Middas, 3rd of Frostfall, from midday until..."
    bool wartime() const;                                   // the civil war still on (no peace quest stage seen)
    bool canHarm(const Person& p) const;                    // never lore leaders, shielded seats, or anyone under 16
    const std::vector<TalosShrine>& talosShrines() const { return shrines_; }
    const std::vector<Ballad>& ballads() const { return ballads_; }
    const std::vector<PersonId>& legionPrisoners() const { return prisoners_; }  // Stormcloaks held for the wagon or the block
    std::optional<std::string> songVerse(const std::string& hold) const;  // a verse of a song sung in that hold's inns
    bool farmBurned(const std::string& farm) const;
    bool businessSpoiled(const std::string& business) const;
    OutfitId boughtBy(PersonId id) const;                   // a guard or steward in someone's pocket (kNoOutfit: honest)
    std::vector<std::string> politicsPatterns() const;      // what a player can learn of the habits (the menu)
    PoliticsHooks& politicsHooks() { return politicsHooks_; }


    // ---- hunts and beasts (world_hunts.cpp, gb/hunts.h) ----
    int moonPhase(std::int64_t hour) const;                     // 0 full (Masser and Secunda) .. 4 new .. 7
    bool fullMoonNight(std::int64_t hour) const;                // the night (8 pm - 4 am) of a full moon
    std::int64_t nextFullMoonNight(std::int64_t from) const;    // the start (8 pm) of the next middle full-moon night
    std::int64_t nextNewMoonNight(std::int64_t from) const;     // ...and of the next new-moon night (the covens' rites)
    const HuntMark* huntMark(PersonId id) const;
    bool isBeast(PersonId id) const;
    // Shared with npc-recruitment: he carries the beast blood (the Circle, Hircine's gift, a bite he lived through).
    void giveBeastBlood(PersonId who, const std::string& from);
    void exposeBeast(PersonId who, const std::string& how);     // the Silver Hand learns his name
    // May a hunt or a raid kill or take him off-screen? Never lore leaders, the shielded (a wipeable outfit's last
    // seats), captives, children, nor the Powers' people.
    bool huntable(const Person& p) const;
    // Plan one now (the daily round does this by itself; tests force them). nullopt: nothing fit.
    std::optional<PlannedId> planGreatHunt(OutfitId hunters, PersonId prey = kNoPerson, bool player = false);
    std::optional<PlannedId> planSilverHunt(PersonId beast);
    std::optional<PlannedId> planSilverRaid();
    std::optional<PlannedId> planCircleHunt();
    std::optional<PlannedId> planBriarRite(PersonId dead);
    std::optional<PlannedId> planForswornRaid(int target = -1);   // index into HuntsData::raidTargets, -1 = pick
    std::optional<PlannedId> planContractEvent(JobId contract);
    const std::map<std::string, HuntAlarm>& huntAlarms() const { return alarms_; }
    const std::vector<Trophy>& trophies() const { return trophies_; }
    HuntView huntView(PersonId id) const;
    std::optional<std::string> eventRumour(const std::string& hold) const;  // talk of what is coming, or what they always do

    // ---- interrogation and leads (world_intel.cpp, gb/intel.h) ----
    // A man at the player's mercy made to talk: whether he does, and what he gives up (a real plan, or a lie).
    bool interrogable(const Person& p) const;               // someone who may know something, and not pressed out yet
    InterrogationResult interrogate(PersonId who, const InterrogationContext& ctx);
    float talkChance(const Person& p, const InterrogationContext& ctx, int press = 0) const;
    float lieChance(const Person& p, const InterrogationContext& ctx) const;
    std::vector<Plan> plansOf(OutfitId outfit) const;        // what the outfit has scheduled now (all kinds, planned events too)
    std::vector<Plan> plansKnownBy(const Person& p) const;   // ...of which he knows these, best lead first
    // Of no outfit (a common bandit): what he has heard of the outfits around `hold`, the outlaws' hideouts above all.
    std::vector<Plan> plansHeardBy(const Person& p, const std::string& hold) const;
    bool planPending(const Plan& plan) const;               // still to come (not happened, not fallen through)
    std::string planText(const Plan& plan) const;           // "The Dark Brotherhood mean to kill X at Y before dawn on Z"
    const std::vector<Lead>& leads() const { return leads_; }
    const Lead* lead(LeadId id) const;
    std::vector<LeadView> leadViews() const;                // active leads and those ended in the last days
    // The player is at a lead's place: inside the window, the plan's men (or a liar's friends) are put in front of him.
    std::optional<EncounterRequest> reachLead(LeadId id);
    void leadFightOver(LeadId id, bool playerWon);          // the game: everyone put there is dead or gone (won) / he fled
    const std::vector<Informant>& leadInformants() const { return leadInformants_; }
    IntelHooks& intelHooks() { return intelHooks_; }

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
    void turnedBy(PersonId p, OutfitId by, BloodKind blood = BloodKind::Vampire);
    void giveBlood(Person& p, BloodKind b, OutfitId from, const std::string& storyText);
    void cureBeastBlood(PersonId p, const std::string& how);     // Kodlak's wish, a Glenmoril witch's head
    void sawTurn(PersonId p, const std::string& hold);      // someone saw him turn into the beast: the secret is out
    void warTurn(OutfitId winner, OutfitId loser, const std::string& hold, const std::string& text);  // a battle the game decided
    const std::vector<JoinRecord>& joins() const { return joins_; }  // the latest, kept in the save
    RecruitHooks& recruitHooks() { return recruitHooks_; }

    // ---- the player's memberships (world_membership.cpp): outfits the game never let him join, ranks, the leader's jobs ----
    void setPlayerProfile(const PlayerProfile& p) { profile_ = p; }      // what the game reports of the player
    const PlayerProfile& playerProfile() const { return profile_; }
    int playerAlignment() const;                                         // his true record, -1000 reviled .. 1000 revered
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
    bool debugJoin(const std::string& key);       // the menu's debug page: no trial, no rule
    std::vector<std::pair<std::string, std::string>> joinable() const;  // (key, name) of every outfit standing that he is not in
    void debugReputation(float delta);            // world_alignment.cpp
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

    // ---- kidnappings (world_kidnap.cpp, gb/kidnap.h): a follower left behind is taken, held, ransomed or rescued ----
    std::vector<std::uint32_t> kidnapWatch() const;      // followers not with the player and not held: the game vets them
    // The game's poll: at most one roll a game day; an order to take someone, or nothing. Answer with kidnapPlaced.
    std::optional<KidnapOrder> pollKidnap(const KidnapContext& ctx);
    void kidnapPlaced(KidnapId id, bool ok);             // the game moved him there (ok) or could not (nothing happened)
    std::optional<KidnapView> kidnapView() const;        // the one running, else the last to end (the journal's last word)
    std::vector<KidnapView> kidnapHistory() const;       // every one, newest first
    const Kidnapping* kidnapping() const;                // the one running (nullptr: none)
    bool followerHeld(FollowerId id) const;
    std::string kidnapCaptorName(const Kidnapping& k) const;
    KidnapResult kidnapAct(KidnapId id, KidnapAct act, const KidnapFacts& f);
    // Bait: the player is (still) at the meeting place. The first time, the captor and his men are sent (the request);
    // after that it watches the fight: the captor dead or beaten is a win; the player gone while he stands, a loss.
    std::optional<EncounterRequest> kidnapAt(KidnapId id, bool present, bool companions);
    void kidnapFollowerDied(KidnapId id);                // the follower's actor died in the game while held
    std::int64_t kidnapNextAllowed() const { return kidnapNext_; }

    const WorldData& data() const { return data_; }
    WorldSettings& settings() { return settings_; }
    const WorldSettings& settings() const { return settings_; }
    void applySettings(const WorldSettings& s, const DefeatData& d) { settings_ = s, data_.defeat = d; }
    Rng& rng() { return rng_; }

    // ---- persistence (serialize.cpp) ----
    std::string toJson() const;
    static std::unique_ptr<World> fromJson(const std::string& json, WorldData data, WorldSettings settings = {});

private:
    friend struct WorldAccess;
    // world_kidnap.cpp
    void kidnapHourly();                                 // deadlines, a captor dead or gone
    void kidnapLetterRead(std::uint32_t letter);         // the courier handed the player a ransom note: the clock runs
    void kidnapCampLost(int camp, bool byPlayer);        // the camp he is held at was cleared or taken
    void kidnapEnd(Kidnapping& k, KidnapState how, const std::string& outcome);
    void kidnapMiss(Kidnapping& k);                      // a deadline passed
    bool kidnapMove(Kidnapping& k, bool sold);           // somewhere else of the captor's (or another's); false: nowhere
    std::uint32_t kidnapDeed(const Kidnapping& k);       // an unpaid job of the captor outfit's trade, Active (0: none fits)
    void kidnapWrite(Kidnapping& k, int why);            // the captor's letter (0 first, 1 hurt, 2 moved, 3 lost meeting, 4 double-cross)
    std::string kidnapDemandText(const Kidnapping& k) const;
    KidnapView kidnapViewOf(const Kidnapping& k) const;
    void kidnapToJson(nlohmann::json& root) const;
    void kidnapFromJson(const nlohmann::json& root, const std::vector<OutfitId>& remap);
    std::vector<Kidnapping> kidnaps_;                     // every one (saved; the last 20 kept)
    KidnapId nextKidnap_ = 1;
    std::int64_t kidnapNext_ = 0;                         // none before this hour (the cooldown)
    std::int64_t kidnapRollDay_ = -1;                     // the game day last rolled
    Rng kidnapRng_{ 0x6b69646e6170ULL };                  // its own rolls (saved), so the world's draws stay as they were
    // world_story.cpp
    bool storyWorthy(const ChronicleEntry& e) const;  // a chronicle entry the player's story keeps
    void storyFromChronicle(const ChronicleEntry& e);
    void storyStats(const std::map<std::string, int>& stats, std::int64_t hour);
    void storyToJson(nlohmann::json& root) const;
    void storyFromJson(const nlohmann::json& root);
    void populateOutfit(OutfitId id);   // leader, officers, soldiers, kin and friends (world.cpp)
    bool seatLoreRanks(OutfitId id);    // world_lore.cpp: the game's own officers, made where missing (genesis and old saves); true: any new
    void adoptLoreRanks();              // world_lore.cpp: an older save gets the game's officers, its invented ones step down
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
    void playerKilled(const Person& victim, const std::string& hold, float certainty = 1);  // reputation side of a kill, once known
    // world_followers.cpp
    void followersDaily();
    void updateFollowerHate(Person& p, FollowerId id);
    void kinHearOfKill(const Person& dead, const Blame& blame, float certainty = 1);
    void followerKillKnown(const Person& dead, const Blame& blame, const std::string& hold, bool nemesisKill, float certainty);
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
    void kinHearOfDeath(const Person& dead, bool byPlayer, float certainty = 1);  // certainty: how sure they are it was the player
    // world_witness.cpp
    KillCase& openCase(Person& victim, const Blame& truth, const std::string& hold, const KillSight& sight, bool nemesisKill, bool kinTold = false);
    KillCase* caseById(KillCaseId id);
    void casesHourly();
    void unnamedHourly();
    void countLoss(const KillCase& c);  // the outfit knows it lost him: the wipe-out rules count it (player kills)
    void killReported(const PendingReport& r);    // a witness reached the victim's people (from reportsHourly)
    void sendSearch(KillCase& c);
    void searchStep(KillCase& c);
    void investigate(KillCase& c);
    void settle(KillCase& c, bool player, OutfitId other, float confidence, std::string how);
    void applyKnown(KillCase& c);
    std::int64_t missDelay(const KillCase& c);
    std::int64_t hoursToReach(OutfitId o, const std::string& hold);
    void witnessToJson(nlohmann::json& root) const;
    void witnessFromJson(const nlohmann::json& root, const std::vector<OutfitId>& remap);
    Person* questLeader(Outfit& o);
    void leaderFell(Outfit& o, Person& leader, const QuestRule& r);  // world_quests.cpp: he died in his own quest; its successor takes the seat
    void updateHate(Person& p);
    void wakeBiding();  // world_mercy.cpp: the mended and the debt-free come again
    bool cheatsDeath(Person& p);
    void comesBack(Person& p);  // he turns up again: how he came back (world_comeback.cpp)
    float comebackRoll(const Person& p) const;  // its own dice, not the world's stream
    int injure(Person& p, BeatenBy by);
    void headOff(Person& p);                     // beheaded: marked, and a closing line for a nemesis
    void takeInjury(Person& p, int i);           // injury i (bit order), its cost and epithet
    std::vector<int> maim(Person& p, std::uint32_t lost);  // the injuries that fit lost limbs, those he hadn't yet
    void playerKillSettled(Person& p, const std::string& hold, const KillSight& sight, bool kinTold);  // what follows a death at the player's hand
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
    // world_alliances.cpp
    void alliancesDaily();
    const Affinity& staticAffinity(OutfitId a, OutfitId b) const;  // causes, bonds, Powers, peoples, vetoes (cached)
    void seedAlliances();                         // the pacts that stand when the world begins
    void allianceUpkeep();                        // drift, new leaders, betrayal, the player turning one, upgrades
    void allianceEnvoys();
    void allianceCommonEnemies();                 // a war or a rising power pushes its victims together
    void allianceSharedDefeats();
    void alliancePlayerThreat();                  // the player hit both
    void allianceWarAid();
    void allianceStandAid();                      // last stands, empty strongboxes, homeless friends
    void allianceStrains();                       // incidents between allies' men; pacts whose threat is gone
    void turnOnEachOther(const Alliance& al, AllianceEnd why, OutfitId culprit, bool quiet, float chance = -1, const std::string& text = {});
    void allianceQuestStage(const std::string& quest, int stage);  // alliances.json questEvents
    void noteDefeat(OutfitId loser, OutfitId winner);  // a war lost or a camp taken (world_wars.cpp)
    void notePlayerHit(OutfitId o);               // the player killed one of theirs
    void alliesMournLeader(const Person& dead, const Outfit& o);  // the player killed their leader
    void alliesAvengeWipeout(Outfit& o, const std::vector<PersonId>& survivors, bool fled);
    void revealAlliance(Alliance& a);
    void alliancesToJson(nlohmann::json& root) const;
    void alliancesFromJson(const nlohmann::json& root);
    // world_jobs.cpp
    void jobsDaily();
    void hireDaily();
    void peopleCommissions();
    void contractsOnPlayer();
    void playerJobsDaily();
    void jobsHourly();                                  // missed deadlines fail on the hour
    void resolveContract(Contract& c, std::optional<bool> forced = std::nullopt);  // forced: it played out in front of the player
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
    std::string holdTownForm(const std::string& hold) const;  // the Location of a hold's town (politics.json), "" if none
    std::optional<EncounterRequest> jobEncounter(const PlayerContext& ctx, float dtHours);
    std::string jobTargetName(const Contract& c) const;
    void jobsToJson(nlohmann::json& root) const;
    void jobsFromJson(const nlohmann::json& root, const std::vector<OutfitId>& remap);
    // world_plans.cpp
    void plansHourly();
    void advancePlan(ActionPlan& a);                   // off-screen: as far as the clock allows
    void finishPlan(ActionPlan& a, ActionState st, PlanEnd how);  // and settles its event
    void registerBuiltinBehaviours();
    int campIndexNamed(const std::string& name) const;
    void plansToJson(nlohmann::json& root) const;
    void plansFromJson(const nlohmann::json& root, const std::vector<OutfitId>& remap);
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
    bool keptByQuestline(const Person& p) const; // an original member of a questline guild before its questline is done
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
    float warWeariness(OutfitId o) const;  // 1 = fresh; less for a war running elsewhere or each one fought lately (rules.h)
    void endWar(War& w, std::string outcome);
    bool atPeaceAlways(const Outfit& a, const Outfit& b) const;  // one of them keeps out of armies' wars (Outfit::neutral)
    void mendWars();  // a loaded save: wars that could not end before are over, and the armies they emptied have men again
    bool battle(War& w);  // settled off-screen; true: the attackers carried the day
    void battleAftermath(War& w, bool attackerWins, const std::vector<PersonId>& fallen, bool player);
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
    void mindsDaily();
    void mindAvenges(Mind& m, float tie, const std::string& name);
    void mindHears(Mind& ear, const MindMemory& told, const std::string& from);  // gossip: what it means to him, not to the teller
    void mindsGrow(Mind& a, Mind& b);  // the two have talked: they like each other better for it, or worse
    void mindDeathsHourly();
    Mind* mindFor(std::uint32_t ref);
    Mind& meetMind(const MindSeen& s);
    void think(Mind& m);                                           // his needs since he last thought
    void feel(Mind& m, Saw what, const std::string& who = {}, const std::string& from = {}, float share = 1.0f);
    void adoptMind(Person& p);                                     // the one he met is a Person now: the same man
    Person* mindMatters(Mind& m);                                  // made a Person of the world
    std::string mindLine(const std::string& key, const Mind& m, const MindMemory* about = nullptr);
    std::string mindSay(std::vector<std::string> pool, const MindMemory* about = nullptr);  // one of these, not said lately
    std::vector<std::string> titleWords(const PlayerTitle& t, const Mind& m, const std::string& place, const std::string& hold) const;
    void titleMood(const PlayerTitle& t, const Mind& m, bool walks, MindAct& a);
    // Talk of a title he has but doesn't wear, by one who doesn't know whose it is (world_titles.cpp).
    std::vector<std::string> hearsay(const PlayerTitle& t, const Mind& m, const std::string& place, const std::string& hold, bool toChild) const;
    std::string hearsayReply(const PlayerTitle& t, const Mind& m);
    bool knowsPlayer(const Mind& m) const;                         // well enough to know who that would be
    std::optional<PlayerTitle> hearsayTitle(const Mind& m, const std::string& place, const std::string& hold, bool toChild);  // which one: each in turn, those of this place first
    void mindsToJson(nlohmann::json& root) const;
    void mindsFromJson(const nlohmann::json& root);
    struct CartStop {
        std::string camp, town, hold;
        int world = -1;
        std::uint32_t node = kNoNode;
    };
    CartStop cartStopAt(const std::string& name, const std::string& hold) const;   // a town by its site's name
    CartStop cartStopAt(const Camp& c) const;
    void cartRoute(Caravan& k, const CartStop& a, const CartStop& b);
    void sendCart(Outfit& o, const CartRule& rule);
    void cartArrive(Caravan& k);
    void cartRobbed(Caravan& k, bool inGame);                   // whoever waited for it took it
    void cartWreck(const Caravan& k, OutfitId robbers, const GraphPoint& p, float heading, int bodies, const std::vector<PersonId>& named);
    Caravan* cart(std::uint32_t id);
    void suspectsDaily();
    // world_planned.cpp
    void plannedHourly();
    void settlePlanned(PlannedEvent& e, const PlannedReport* report);
    void prunePlanned();
    void plannedToJson(nlohmann::json& root) const;
    void plannedFromJson(const nlohmann::json& root, const std::vector<OutfitId>& remap);
    // world_nightcrimes.cpp
    void registerNightCrimes();
    void nightDraws(const std::function<void()>& f);  // run f on the night crimes' own random stream
    void nightDaily();
    void nightRound();
    std::optional<PlannedId> planNightNow(const std::string& behaviour, PersonId target, int place);
    std::vector<PersonId> freeTakenNow(const std::string& location, bool byPlayer);
    void takenDaily();
    void informantsDaily();
    void linkContracts();
    bool nightOn(const std::string& behaviour) const;
    std::optional<PlannedId> planGraves(const NightBehaviour& b, int place);
    std::optional<PlannedId> planAbduction(const NightBehaviour& b, PersonId target);
    std::optional<PlannedId> planAtronach(const NightBehaviour& b);
    std::optional<PlannedId> planFalmer(const NightBehaviour& b, int place);
    std::optional<PlannedId> planLure(const NightBehaviour& b, PersonId target);
    std::optional<PlannedId> planBurglary(const NightBehaviour& b, int place);
    std::optional<PlannedId> planProtection(const NightBehaviour& b, int place);
    std::optional<PlannedId> planArrest(const NightBehaviour& b, PersonId target, PersonId accuser);
    std::optional<PlannedId> planContract(JobRef job);
    void resolveNight(PlannedEvent& e, const PlannedReport* r);
    PlannedEvent nightEvent(const NightBehaviour& b, Outfit& o, Spot spot);
    std::vector<PersonId> nightCrew(const Outfit& o, const NightBehaviour& b);
    float nightOdds(const NightBehaviour& b, const PlannedEvent& e) const;
    void nightFrighten(const std::string& place, float by);
    void takeTo(PlannedEvent& e, const std::string& keep);
    void raiseThrall(Person& dead, PersonId master, const std::string& where);
    std::string nightHome(const Person& p, Spot* spot) const;
    void nightToJson(nlohmann::json& root) const;
    void nightFromJson(const nlohmann::json& root, const std::vector<OutfitId>& remap);
    // world_raids.cpp
    void registerRaids();
    void raidsDaily();
    void raidsHourly();
    void raidsLearnDaily();
    void raidsOnDeath(PersonId victim, bool byPlayer);
    void lawfulRaidPlans();
    void linkRaidContracts();
    void linkRaidCaravans();
    Raid* raidOf(PlannedId id);
    bool raidMember(OutfitId o) const;
    std::vector<OutfitId> raidAllies(OutfitId o) const;
    bool mayRaid(const Outfit& o) const;
    bool mayBeRaided(const Outfit& raiders, const Outfit& target) const;
    bool pickRaidTarget(Raid& r, RaidTarget kind, int index, Spot& spot, std::string& place);
    bool raidStill(const PlannedEvent& e);
    void resolveRaid(PlannedEvent& e, const PlannedReport* r);
    void finishRaid(Raid& r, const PlannedEvent& e, RaidEnd how, bool byPlayer);
    int raidLosses(OutfitId o, int count, bool namedMayDie, const std::string& hold, std::vector<PersonId>* fallen);
    float raidDefence(const Raid& r) const;
    float raidForce(const Raid& r, const PlannedEvent& e) const;
    void standingLoss(OutfitId o, float amount, const std::string& why);
    void raidStandingMove(OutfitId gainer, OutfitId loser, float favour, float loss, const std::string& why);
    void raidersHoldGrudge(const Raid& r, const PlannedEvent& e);
    void raidsToJson(nlohmann::json& root) const;
    void raidsFromJson(const nlohmann::json& root, const std::vector<OutfitId>& remap);
    // world_battles.cpp (crowd-engine-compat): a war's battles as Field raids, planned on the contested ground
    bool planFieldBattle(War& w, bool skirmish = false);   // true: planned now, or one is already waiting
    void fieldSkirmish(const PlanContext& ctx);             // patrols may clash where the player walks (per game hour)
    void resolveFieldBattle(Raid& r, PlannedEvent& e, const PlannedReport* rep);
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
    void captiveNote(std::string text, float beating = 0);  // the latest thing that happened to the captive
    void captiveCaught(std::string text);                    // caught at it: a beating, a closer watch
    float captiveTalkScale() const;                          // the captors' reason: zealots don't sell
    void victorWins(Person& v, DefeatPlan& plan, const DefeatContext& ctx);
    bool pickCamp(OutfitId captor, const DefeatRule* rule, const std::string& nearHold, std::string* camp, std::string* location);
    void defeatToJson(nlohmann::json& root) const;
    void defeatFromJson(const nlohmann::json& root, const std::vector<OutfitId>& remap);
    // world_gear.cpp
    void gearGenesis();
    // world_levels.cpp
    PersonSkills levelSeed(const Person& p) const;  // where he starts: rank, years, kit (a hash: no rolls)
    void levelEnsure(Person& p);
    void practise(Person& p, Skill s, float uses);
    void levelShow(Person& p, int before, const std::string& why);  // tell of a notable man's new level
    void levelsGenesis();
    void levelsDaily();
    void levelsToJson(nlohmann::json& root) const;
    void levelsFromJson(const nlohmann::json& root);
    // world_checkpoints.cpp
    void checkpointsGenesis();
    void checkpointsDaily();
    void checkpointsHourly();
    void checkpointsAfterBattle(const War& w, bool attackerWins);
    void endPost(CheckpointPost& p, PostState how, const std::string& why);
    void checkpointsRegister();  // the "checkpoint_raid" planned-event handler (from the constructor)
    void resolveCheckpointRaid(PlannedEvent& e, const PlannedReport* report);
    float computeSeverity(const Outfit& o, const std::string& hold, WarId* driver, const std::vector<std::pair<OutfitId, std::string>>& nemeses) const;
    void checkpointsToJson(nlohmann::json& root) const;
    void checkpointsFromJson(const nlohmann::json& root, const std::vector<OutfitId>& remap);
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
    // world_townsfolk.cpp
    bool townsfolkOn() const;
    void townsfolkDaily();
    void livesDaily();  // world_lives.cpp
    void befell(Person& p, const std::string& text);
    float getAlong(const Person& a, const Person& b) const;
    // world_feuds.cpp
    std::string wrongWords(const TownAffair& a) const;
    void townSays(const std::string& town, const std::string& text);
    const TownAffair* openFight(PersonId p) const;
    void doWrong(Person& doer, Person& victim, Wrong w, int spot, Rng& r);
    void answerWrong(TownAffair& a, Rng& r);
    void guardDecides(TownAffair& a, Rng& r);
    void settleFight(TownAffair& a, PersonId winner, bool killed, Rng& r);
    void feudsDaily(const TownDef& t, const std::vector<PersonId>& ids);
    void feudsHourly();
    void cellsDaily();
    // world_street.cpp
    struct StreetAskState { enum class Kind : std::uint8_t { Debt, Plea, Contest, Fight, Thief, Owing } kind = Kind::Debt; std::uint32_t ref = 0, other = 0; PersonId a = kNoPerson, b = kNoPerson;
                            std::uint32_t about = 0; PleaKind plea = PleaKind::None; int gold = 0; std::vector<int> does; };
    struct StreetNow { Mind* m; const MindSeen* s; };
    std::optional<MindAct> streetAct(const MindScene& scene);
    std::optional<MindAct> atBodies(const MindScene& scene, const std::vector<StreetNow>& now);
    std::optional<MindAct> atWounded(const MindScene& scene, const std::vector<StreetNow>& now);
    std::optional<MindAct> atInn(const MindScene& scene, const std::vector<StreetNow>& now);
    std::optional<MindAct> atDebt(const MindScene& scene, const std::vector<StreetNow>& now);
    std::optional<MindAct> atPlea(const MindScene& scene, const std::vector<StreetNow>& now);
    std::optional<MindAct> atKindness(const MindScene& scene, const std::vector<StreetNow>& now);
    std::optional<MindAct> atFair(const MindScene& scene, const std::vector<StreetNow>& now);
    std::optional<MindAct> atMood(const MindScene& scene, const std::vector<StreetNow>& now);
    std::string streetLine(const std::string& key, const Mind& m, const std::string& who = {}, const std::string& place = {});
    std::uint32_t newAsk(StreetAskState s) { asks_[nextAsk_] = std::move(s); return nextAsk_++; }
    StreetAnswer brawlWith(StreetAskState s, std::uint32_t ref);
    std::string standoffLine(const std::string& key, const Squad& says, const Squad& to);
    void standoffsHourly();
    float standoffOdds() const;
    void standoffDone(bool fight, SquadId left);
    void standoffOffscreen();
    void streetDaily();
    void debtsDaily(const TownDef& t, const std::vector<PersonId>& ids, Rng& r);
    void copiesDaily(const TownDef& t, const std::vector<PersonId>& ids, Rng& r);
    void kindnessDaily();
    void lend(Person& lender, Person& debtor, int gold, std::int64_t due);
    void settleDebt(TownDebt& d, Rng& r);                          // nobody came between them
    void debtsHourly();
    bool goHiding(TownDebt& d, Rng& r);                            // world_collect.cpp
    void outOfHiding(TownDebt& d, bool home);
    void hidingDaily();
    std::optional<MindAct> atHire(const MindScene& scene, const std::vector<StreetNow>& now);
    std::optional<MindAct> atOwing(const MindScene& scene, const std::vector<StreetNow>& now);
    PlayerJob* collectJob(std::uint32_t debt);
    void purseTaken(PlayerJob& j, TownDebt& d, int coin, StreetAnswer& out);
    StreetAnswer owingAnswer(const StreetAskState& s, int does);
    StreetAnswer owingBrawl(const StreetAskState& s, bool won);
    void purseKept(PlayerJob& j);
    void helpedPoor(const Mind& m, Saw what);
    void pleaClue(PersonId talkedTo);
    void pleaDone(PlayerJob& j);
    void streetToJson(nlohmann::json& root) const;
    void streetFromJson(const nlohmann::json& root);
    void livesToJson(nlohmann::json& root) const;
    void livesFromJson(const nlohmann::json& root);
    void growClose(Person& a, Person& b, float delta, const std::string& where);
    const TradeDef* pickTrade(const TownDef& t, bool female, std::uint64_t h) const;
    Person& addTownsperson(const TownDef& t, std::uint64_t h, bool arriving);
    // world_hunts.cpp
    void registerHunts();
    void huntsDaily();
    void seedBeastBlood();
    void scoutBeasts();
    void alarmsDaily();
    void frightenHold(const std::string& hold, float by, const std::string& why);
    HuntMark& markOf(PersonId id);
    bool eventPlanned(const std::string& behaviour, OutfitId o, std::int64_t after) const;
    PlannedEvent huntEvent(const std::string& behaviour, OutfitId o, std::int64_t start, int hours) const;
    PlannedId planHunt(PlannedEvent e);
    std::vector<PersonId> pickActors(OutfitId o, int count, PersonId lead, const std::vector<PersonId>& exclude) const;
    std::string nearestTown(const std::string& hold) const;
    void leaveBody(PlannedEvent& e, const Person& p, const std::string& text);
    void leaveEvidence(PlannedEvent& e, EvidenceKind kind, std::string text, PersonId who = kNoPerson);
    void resolveGreatHunt(PlannedEvent& e, const HuntEnd& end);
    void resolveOmen(PlannedEvent& e, const HuntEnd& end);
    void resolveSilverHunt(PlannedEvent& e, const HuntEnd& end);
    void resolveSilverRaid(PlannedEvent& e, const HuntEnd& end);
    void resolveContractEvent(PlannedEvent& e, const HuntEnd& end);
    void resolveCircleHunt(PlannedEvent& e, const HuntEnd& end);
    void resolveBriarRite(PlannedEvent& e, const HuntEnd& end);
    void resolveForswornRaid(PlannedEvent& e, const HuntEnd& end);
    void raiseBriarheart(Person& p, const Spot& where);
    bool contractEventLive(JobId id) const;
    PlannedHandler huntHandler(void (World::*resolve)(PlannedEvent&, const HuntEnd&), bool HuntRules::*on);
    void huntsToJson(nlohmann::json& root) const;
    void huntsFromJson(const nlohmann::json& root);
    void titleToJson(nlohmann::json& block) const;
    void titleFromJson(const nlohmann::json& block, const std::vector<OutfitId>& remap);
    // world_vampires.cpp
    void vampiresDaily();
    void thirstAndHunts();
    void turningsDaily();
    void dreadDaily();
    void avengersDaily();
    void followersFedOn();
    Feeding& noteFeeding(Feeding f);
    void frighten(const std::string& hold, OutfitId coven, float by);
    void kinOfVictim(const Person& victim, const Person& vampire, bool turned);
    std::string feedTown(const std::string& hold);
    void registerVampires();
    std::string huntHold(const Person& v, const Person* prey);
    FeedPlace huntPlace(const Person& v, const std::string& hold);
    Person* huntPrey(const std::string& hold, FeedPlace place);
    void resolveHunt(PlannedEvent& e, const PlannedReport* r);
    void huntScene(const PlannedEvent& e, PlannedScene& sc) const;
    bool huntStill(const PlannedEvent& e) const;
    bool huntStageable(const PlannedEvent& e) const;
    std::string huntHint(const PlannedEvent& e) const;
    Spot huntSpot(FeedPlace place, const std::string& hold, const std::string& town, const Person* prey);
    void vampiresToJson(nlohmann::json& root) const;
    void vampiresFromJson(const nlohmann::json& root, const std::vector<OutfitId>& remap);
    // world_politics.cpp
    void registerPolitics();
    void politicsDaily();
    void politicsHourly();
    bool politicsStillOn(const PlannedEvent& e) const;
    void politicsResolve(PlannedEvent& e);
    void politicsResolveLive(PlannedEvent& e, const PoliticsReport& r);
    void politicsScene(const PlannedEvent& e, PlannedScene& sc) const;
    PoliticsCast castOf(const PlannedEvent& e, std::vector<std::string>* lines, std::string* text) const;
    void applyPolitic(PlannedEvent& e, bool happened, const PoliticsReport* live);
    void closePolitic(PlannedEvent& e, bool happened, std::string text, const std::vector<std::string>& evidence, int evidenceDays);
    float politicChance(const PlannedEvent& e) const;
    std::vector<PersonId> pickParty(OutfitId o, int officers, int soldiers, std::int64_t from);
    bool busy(PersonId id, std::int64_t from) const;
    bool politicDue(Politic kind, const Outfit& o) const;
    void politicsToJson(nlohmann::json& root) const;
    void politicsFromJson(const nlohmann::json& root, const std::vector<OutfitId>& remap);
    // world_intel.cpp
    void leadsHourly();
    void leadInformantsDaily();
    void leadsOnDown(PersonId who);                         // dead or beaten: one of the men at a lead's place
    void leadsOnCaravan(const Caravan& k, bool arrived);    // raided (by the player?) or arrived (met on the road?)
    void leadsOnCamp(int camp, PlanKind kind);              // the player robbed a treasury / burned supplies there
    void leadsOnTreasuryMoved(OutfitId outfit);
    Lead& newLead(Plan plan, PersonId informant, bool real, bool ambush);
    void endLead(Lead& l, LeadState state, std::string outcome);
    void foilLead(Lead& l);
    void moveLead(Lead& l, const Person& informant);
    Plan falsePlan(const Person& p, OutfitId of);
    bool planTold(const Plan& pl) const;                    // too late, too far off, or known to the player already
    std::string leadTitle(const Lead& l) const;
    std::string deadlineText(std::int64_t until) const;
    void talkCost(Person& p, const InterrogationContext& ctx, TalkOutcome out);
    void punishInformant(Informant& inf);
    void intelToJson(nlohmann::json& root) const;
    void intelFromJson(const nlohmann::json& root, const std::vector<OutfitId>& remap);

    PersonId nextPersonId_ = 1;
    WarId nextWarId_ = 1;
    std::int64_t now_ = 0;
    float tension_ = 0;
    std::int64_t lastIntervention_ = -100000;  // any Power (saved)
    std::int64_t lastInvocation_ = -100000;    // any nemesis calling on his patron (saved)
    bool lowLatch_ = false, wasInCombat_ = false, undeadLatch_ = false;  // trigger edges (not saved)
    bool historyMode_ = false;  // genesis: only notable events go in the chronicle
    Rng rng_;
    Rng allyRng_;  // alliances roll their own dice, so they don't reshuffle every other system's (world_alliances.cpp)
    WorldData data_;
    WorldSettings settings_;
    std::unordered_map<PersonId, Person> people_;
    const PersonId* personOfRef(std::uint32_t ref) const;
    struct RefIndex { std::unordered_map<std::uint32_t, PersonId> ids; std::uint64_t seen = 0; std::size_t people = 0; };
    mutable RefIndex refIndex_;                               // people by gameRef; made again after any of them changed
    std::vector<Outfit> outfits_;
    std::map<std::pair<OutfitId, OutfitId>, Relation> relations_;
    // The deep enmities outfits.json starts pairs at (rules::kOldHatredBelow or worse): relations settle back toward a
    // share of them (rules::kOldHatred). Not saved: the data decides it.
    mutable std::map<std::pair<OutfitId, OutfitId>, float> naturalRelation_;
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
    Rng cartRng_{ 0x6361727473ULL };                          // the carts' own rolls (saved)
    // minds (world_minds.cpp)
    std::map<MindId, Mind> minds_;                            // saved
    std::unordered_map<std::uint32_t, MindId> mindRefs_;
    MindId nextMind_ = 1;
    Rng mindRng_{ 0x6d696e6473ULL };                          // their own rolls (saved)
    struct MindNear { MindId id = 0; float metres = 0; bool sees = false, free = false, movable = false, sitting = false; };
    std::vector<MindDeath> mindDeaths_;                       // saved with the minds
    std::vector<MindNear> mindNear_;                          // the last look around the player (not saved, like all below)
    std::string mindPlace_;
    std::vector<std::uint32_t> mindFoes_;
    std::set<std::uint32_t> mindStruck_;                      // whom the player struck first
    std::vector<MindAct> mindUrgent_;
    std::map<MindId, double> mindQuiet_;                      // real seconds: he does nothing before
    double mindNext_ = 0, mindSeconds_ = 0, mindTitleNext_ = 0, mindHearNext_ = 0;
    std::set<std::string> mindHeard_;                         // titles talked of since the round began
    std::vector<std::string> mindSaid_;                       // the last lines said, not said again at once
    double cartNext_ = 0;                                     // no other cart before the player until this hour
    std::map<std::tuple<int, std::uint32_t, std::uint32_t>, std::vector<std::uint32_t>> cartRoads_;  // roads found before (not saved)
    std::map<PersonId, float> suspicion_;
    std::map<OutfitId, std::int64_t> burnedUntil_;  // supplies burned: no stocking up past rules::kBurnedSupplyCap until then
    std::vector<Wipeout> wipeouts_;
    std::vector<Vacancy> vacancies_;
    std::vector<EarnedTitle> earnedTitles_;
    std::string wornTitle_;                       // the title he wears, as shown ("" = none)
    std::int64_t moraDay_ = -1;                   // the day Hermaeus Mora last helped him
    // world_alliances.cpp
    std::vector<Alliance> alliances_;
    std::vector<AllianceBreak> allianceBreaks_;
    std::vector<std::string> allianceQuestsDone_;  // "MQ302:300": quest events applied (saved)
    mutable std::vector<Affinity> affinityCache_;  // staticAffinity, by pair (not saved: the data decides it)
    mutable std::vector<bool> affinityKnown_;  // recent breaks and envoys turned away: no talks before `until`
    struct OutfitDefeat {
        OutfitId loser = kNoOutfit, winner = kNoOutfit;
        std::int64_t hour = 0;
    };
    std::vector<OutfitDefeat> outfitDefeats_;    // the last few months' lost wars and camps
    std::map<OutfitId, std::pair<int, std::int64_t>> playerHits_;  // the player's kills per outfit lately: count, last hour
    std::vector<DefeatRecord> defeats_;
    Captivity captivity_;
    CaptivityAftermath aftermath_;
    FoesSent foesSent_;
    Rng captiveRng_{ 0x63617074ULL };                         // captivity's own rolls (saved), so the world's draws stay as they were
    DefeatHooks defeatHooks_;
    PlayerRenown playerRenown_;
    std::vector<std::string> standingFor_;               // RenownQuest keys whose holds have thanked him
    TitleState title_;
    struct SureDeath {
        PersonId who = kNoPerson;
        bool soul = false, fire = false, executed = false, head = false;
    } sureDeath_;  // not saved: it lives from the death event to recordDeath
    struct FreshBody {  // someone the player just killed, or thinks he did; as he was before (cheatsDeath changes him)
        PersonId who = kNoPerson;
        std::uint32_t gameRef = 0;
        std::int64_t hour = 0;
        std::string hold;
        KillSight sight;
        Tier tier = Tier::None;
        bool nemesis = false;
        std::uint32_t injuries = 0;
        int might = 0;
        std::size_t story = 0;     // lines in his story before
        std::string epithet;
        std::uint32_t lost = 0;    // LostPart already dealt with
    };
    std::vector<FreshBody> freshBodies_;  // not saved: the game looks within moments
    std::map<PersonId, float> fame_;
    std::vector<HiveCaptive> hiveCaptives_;
    RenownHooks renownHooks_;
    std::string lastWeigh_;                     // not saved
    bool takesGrudge(Person& p, const MercyReport& r, bool maimed);  // rolls grudgeTaken and settles his grudge either way
    void letsGo(Person& p);
    // checkpoints (world_checkpoints.cpp)
    std::vector<CheckpointPost> posts_;
    std::uint32_t nextPostId_ = 1;
    std::vector<WarSeverity> severity_;
    std::map<WarId, std::pair<int, float>> warWatch_;  // war -> (battles seen, recent battles, decaying)
    std::vector<std::uint64_t> caravanChecked_;        // caravan id << 32 | post id: each caravan meets each post once
    Rng cpRng_{ 0x63686B70ULL };                       // checkpoints' own rolls (saved)
    std::map<std::uint32_t, CheckpointOffer> offers_;  // what each post's guard last asked of the player (not saved)
    Rng gearRng_{ 0x6765617221ULL };            // gear's own rolls, so the rest of the world's draws stay as they were (saved)
    // planned events (world_planned.cpp)
    std::vector<PlannedEvent> planned_;
    PlannedId nextPlanned_ = 1;
    std::vector<Evidence> evidence_;
    std::uint32_t nextEvidence_ = 1;
    std::map<std::string, PlannedHandler> plannedHandlers_;  // not saved: registered when the world is made
    std::int64_t lastHint_ = -1000;                          // not saved: a cooldown only
    bool skipping_ = false;                                  // advanceTo is covering a wait, sleep or journey
    // night crimes (world_nightcrimes.cpp)
    std::vector<Taken> taken_;
    std::vector<ThalmorInformant> informants_;
    std::map<PersonId, PersonId> thralls_;                   // raised dead -> the necromancer who raised him
    std::map<std::string, float> nightFear_;                 // town (or hold, for its farms and roads) -> 0..1
    std::map<std::string, std::int64_t> nightAlarm_;         // town -> guards doubled until this hour
    Rng nightRng_{ 0x6e69676874ULL };                        // the night crimes' own rolls, so the rest of the world's draws stay as they were (saved)
    bool nightDrawing_ = false;                              // inside nightDraws: rng_ and nightRng_ are swapped
    // raids (world_raids.cpp)
    std::vector<Raid> raids_;
    RaidHooks raidHooks_;
    std::map<OutfitId, std::int64_t> raidCooldown_;          // no new raid of theirs before this hour
    std::map<std::string, std::int64_t> raidPlaceCooldown_;  // a place raided lately is left alone until then
    std::vector<std::string> raidNews_;                      // not saved: word for the player, drained by the game
    std::int64_t lastRaidSignRoll_ = -1;                     // not saved: the signs roll once per game hour
    std::int64_t lastSkirmishRoll_ = -1;                     // crowd-engine-compat, not saved: skirmishes roll once per game hour
    Rng raidRng_{ 0x7261696473ULL };                         // the raids' own rolls, so the rest of the world's draws stay as they were (saved)

    // ---- A-Life (world_alife.cpp) ----
    std::vector<Squad> squads_;
    std::vector<Remains> remains_;
    std::vector<SquadBattle> battles_;                          // offline fights under way
    std::uint32_t nextBattle_ = 1, nextMan_ = 1;
    std::map<SquadId, SquadSighting> sightings_;                // what the player knows (saved)
    std::map<std::string, int> factionPlace_, factionPlaceWas_; // the ranking now and a week ago (saved)
    std::int64_t factionPlaceAt_ = 0;
    std::map<std::uint32_t, std::pair<SquadId, std::uint32_t>> squadRefs_;  // not saved: reference -> squad, his own number
    std::map<std::uint32_t, std::int64_t> squadAsked_;          // not saved: a guard tells his news once in a while
    std::map<std::pair<std::uint8_t, int>, SiteHold> siteHolds_;  // (graph, site) -> its garrison: bandit camps
    std::set<std::uint32_t> alifeRaidsSent_;                    // planned raids a party already marched for
    std::map<std::string, std::int64_t> alifeGuardFell_;       // a hold guard outfit's key -> when it last lost a named man (saved)
    SquadId nextSquad_ = 1;
    std::uint32_t nextRemains_ = 1;
    Rng alifeRng_{ 0x616c696665ULL };                         // A-Life's own rolls (saved)
    bool alifeSeeded_ = false;
    std::int64_t alifeNewsDay_ = 0;
    int alifeNewsToday_ = 0;
    // not saved: the game's last poll
    AlifeContext alifePlayer_;
    bool alifeHavePlayer_ = false;
    float alifeSecPerHour_ = 180.0f;
    // A* scratch (not saved): flat arrays over the largest graph, reset by a generation stamp instead of clearing.
    mutable std::vector<float> astarCost_;
    mutable std::vector<std::uint32_t> astarPrev_, astarStamp_;
    mutable std::uint32_t astarGen_ = 0;
    void alifeHourly();
    void alifeDaily();
    void alifePopulate(bool seeding);
    void alifeRaidParties();
    void alifeEncounters(double hour);
    void alifePrune();
    bool alifeRoleOn(SquadRole r) const;
    Squad* squadMut(SquadId id);
    GraphPoint squadPos(const Squad& s) const;
    float squadStrength(const Squad& s) const;
    std::string squadName(const Squad& s) const;
    std::string squadPlace(std::uint8_t world, const GraphPoint& p) const;
    bool alifePath(std::uint8_t world, std::uint32_t from, std::uint32_t to, std::vector<std::uint32_t>& out, float* cost = nullptr) const;
    bool alifeGoTo(Squad& s, std::uint32_t node);
    float alifeSpeed(const Squad& s) const;
    void alifeMove(Squad& s, double toHour);
    bool alifeHostile(const Squad& a, const Squad& b) const;
    float alifeDamage(Squad& s, float amount, std::vector<SquadMember>& dead);
    SquadBattle alifeBattleBegin(Squad& a, Squad& b);
    bool alifeBattleRound(SquadBattle& f, Squad& a, Squad& b);  // false: it is decided
    void alifeBattleLay(SquadBattle& f, Squad& a, Squad& b);    // the dead so far become Remains; losses told to their outfits
    void alifeBattleEnd(SquadBattle& f, Squad& a, Squad& b);
    void alifeBattles(double hour);                             // every fight under way, up to this hour
    void alifeBattleClose(std::uint32_t id);                    // over as it stands
    // the men (world_squadmen.cpp)
    void squadMen(Squad& s);                                    // numbers and names for those without
    void squadNameMan(const Squad& s, SquadMember& m) const;
    bool alifeCampShown(const Squad& s) const;                  // the new owners of a captured camp, to be placed in it
    void alifeMoveIn(std::uint8_t world, int site, const Squad& s);  // whose men the camp shows from now on
    SquadBattle* alifeBattleOf(std::uint32_t id);
    void alifeNotable(const std::string& text, OutfitId of, const std::string& hold);  // news with its own small daily allowance
    int alifeNotableToday_ = 0;
    std::string squadManTitle(const Squad& s) const;            // "a bandit", "a guard of Whiterun"
    void squadKill(Squad& s, std::size_t man);                  // one more on his tally
    bool squadPeople(const Squad& s) const;                     // men, not beasts
    void squadCredit(Squad& winners, const Squad& losers, int kills, std::uint32_t salt);
    void squadLoot(Squad& winners, const Squad& losers, const std::vector<SquadMember>& dead);
    std::vector<SquadItem> squadGear(const Squad& s, const SquadMember& m) const;  // what a dead man leaves worth taking
    void squadSell(Squad& s, const std::string& town, const std::string& hold);
    void squadWorth(Squad& s) const;                            // Squad::loot from what its men carry
    std::uint32_t squadFence(const Squad& s) const;             // where outlaws sell: a road outside the nearest town
    void alifeCampCaptured(int camp, OutfitId to);              // a war won a camp: its new owners move in
    // squads that make war (world_squadwar.cpp)
    SquadId marchTaking_ = 0;                                   // not saved: the band taking a camp at this moment
    std::map<std::string, std::int64_t> landTold_;              // outfit key -> when its luck with land was last told (saved)
    OutfitId campFirst(const std::string& location) const;      // whose the game made it (kNoOutfit: nobody's)
    int landStart(OutfitId o) const;                            // camps it held when the world began
    int landNow(OutfitId o) const;                              // camps it holds, bandit camps it took included
    void marchesDaily();                                        // one band somewhere picks a camp to take
    bool marchGoal(Squad& s);                                   // a band on a march: what it does now (false: no march any more)
    void marchHourly(Squad& s);
    void marchOver(Raid& r, bool won, bool live);               // the fight for the camp is settled
    bool marchHidden(const Squad& s) const;                     // the raid itself is on the stage: the band is not
    const Squad* marchSquad(std::uint32_t raid) const;
    void landDaily();
    void safeguardDaily();                                      // men and coin from home for whoever has too little (world_sim.cpp)
    float backing(const Outfit& o) const;                       // the share of its start it is never long without (0 = no help)
    bool bledOut(const Outfit& o) const;                        // so few men left that it gives up a war
    // ---- quests that stir factions up, animals, riders, remnants (world_surges.cpp) ----
    struct SurgeState {
        std::int64_t began = 0, ended = -1;                     // -1: on now
    };
    std::map<std::string, SurgeState> surges_;                  // by key (saved)
    std::int64_t surgesSince_ = -1;                             // when this world first looked (saved)
    bool anyReached(const std::vector<QuestGate>& gates) const;
    float surgeOf(OutfitId id, float Surge::* what) const;      // the strongest one on now (1: none)
    void surgesCheck();
    OutfitId surgeOutfit(const Surge& s);
    bool squadRides(const Squad& s) const;
    std::string squadHorse(const Squad& s) const;               // "" = on foot
    std::vector<std::string> squadAnimals(const Squad& s) const;
    int squadBodies(const Squad& s) const;
    void surgesToJson(nlohmann::json& alife) const;
    void surgesFromJson(const nlohmann::json& alife);
    void remnantsDaily();
    void armyScatters(Outfit& o);
    void asRemnant(Outfit& o);                                  // its name and its few seats (also after a load)
    bool remnantFull(const Outfit& o) const;  // a beaten army that takes nobody else in
    bool lostCivilWar(const Outfit& o) const;                   // the war is over and its side's leader is dead
    bool alifeFriends(const Squad& a, const Squad& b) const;    // would come to each other's help
    void alifeCallFriends(SquadBattle& f);
    void alifeJoinFights();                                     // those who got there are in it
    void alifeCarrion(std::uint32_t remains);                   // the dead draw wolves and robbers
    void alifeScavenge(Squad& s);                               // at the dead
    bool battleForA(const SquadBattle& f, SquadId s) const;
    float battleStrength(const SquadBattle& f, bool a) const;
    int battleMen(const SquadBattle& f, bool a) const;
    // met on the road (world_squadmeet.cpp)
    enum class RoadTopic : std::uint8_t { Help, Rival, RivalProof, Squad, Trader };
    enum class RoadAct : std::uint8_t { Nothing, Walk, Escort, Part, Camp, Lost, Buy, News, Follow, Patrol };
    struct RoadTalk { std::uint32_t id = 0; RoadTopic topic = RoadTopic::Help; SquadId squad = 0; std::uint32_t about = 0; RoadAsk ask; bool given = false; std::int64_t at = 0; std::vector<std::pair<RoadAct, std::string>> acts; };
    std::optional<RoadTalk> talk_;                              // not saved: asked again after a load
    std::optional<Messenger> messenger_;                        // not saved
    std::uint32_t nextTalk_ = 1;
    std::int64_t lastCall_ = -100000;                           // saved
    std::vector<std::uint32_t> callLooked_;                     // not saved: fights already weighed for a call
    struct Rival { JobId job = 0; SquadId squad = 0; std::string name; int state = 0; bool shared = false, known = false, met = false, sawProof = false; std::int64_t due = 0; int town = -1; int pay = 0; };
    std::vector<Rival> rivals_;                                 // state: 0 asking about in town, 1 on the way, 2 at it, 3 with the proof (saved)
    struct Smoke { std::uint32_t id = 0; std::uint8_t world = 0; GraphPoint p; std::int64_t until = 0; };
    std::vector<Smoke> smokes_;                                 // saved
    void roadsPoll(const AlifeContext& ctx);                    // who has something to say to the player now
    void roadTalk(RoadTopic topic, SquadId squad, std::uint32_t about, std::string line, std::string text, std::vector<std::string> buttons);
    void callsPoll(const AlifeContext& ctx);
    void callOver(const SquadBattle& f, bool lives);            // the fight he was called to is over
    Rival* rivalOf(SquadId squad);
    const Rival* rivalFor(JobId job) const;
    bool rivalSpot(const PlayerJob& j, int& world, std::uint32_t& node, int& site) const;
    void rivalsDaily();
    void rivalsHourly();
    void rivalGoal(Squad& s);
    void rivalArrive(Squad& s);
    void rivalFell(const Squad& s, bool byPlayer);
    void rivalMet(Squad& s);
    PlayerJob* playerJobMut(JobId id);
    void smokeAt(const std::string& location, int hours);
    void squadMeetToJson(nlohmann::json& a) const;
    void squadMeetFromJson(const nlohmann::json& a);
    // living among them (world_squadlife.cpp)
    enum class TagEnd : std::uint8_t { There, Left, Apart, Dead };
    struct Tag { SquadId squad = 0; std::string name, to; std::int64_t since = 0; double seen = 0; int loot = 0, size = 0, pay = 0; };
    struct Find { std::uint32_t id = 0; std::uint8_t world = 0; int site = -1; std::string form, name; int value = 0; std::int64_t until = 0; bool known = false; };
    struct Lost { JobId job = 0; SquadId squad = 0; std::string name; };
    struct Command { SquadId squad = 0; OutfitId outfit = kNoOutfit; SquadTask task = SquadTask::Follow; std::string where; std::int64_t since = 0; };
    std::optional<Tag> tag_;                                    // whom he walks with (saved, as the rest here)
    std::optional<Find> find_;
    std::uint32_t nextFind_ = 1;
    std::vector<Lost> lost_;
    std::optional<Command> command_;
    std::int64_t musterAt_ = 0;
    float squadRoad(const Squad& s) const;
    std::string squadBound(const Squad& s) const;
    void squadTalk(Squad& s);
    RoadAnswer squadTalkAnswer(const RoadTalk& t, int choice);
    void tagPoll(const AlifeContext& ctx);
    void tagOver(Squad* s, TagEnd end);
    bool squadHasWork(SquadId id) const;
    int workCamp(const Squad& s) const;
    JobId squadClearJob(const Squad& s);
    bool workLost(const Squad& s) const;
    JobId squadLostJob(SquadId of);
    const Lost* lostOf(SquadId id) const;
    const Lost* lostFor(JobId id) const;
    void lostFound(PlayerJob& j);
    void lostHourly();
    const SquadGood* goodOf(const std::string& form) const;
    std::string goodsText(const std::string& form, int count) const;
    std::vector<SquadItem> squadGoods(const Squad& s) const;
    std::string squadCargo(const Squad& s) const;
    bool gatherPick(const Squad& s, int& site, std::uint32_t& node);
    bool findRacing(SquadId but) const;
    void squadGather(Squad& s);
    void findsDaily();
    std::string findPlace() const;
    bool findNear() const;
    const Squad* traderHosts(const Squad& s) const;
    void tradersDaily();
    void traderGoal(Squad& s);
    const Outfit* commandOutfit() const;
    bool marchMay(const Outfit& a, int camp) const;
    bool marchSend(Squad& s, int camp, int site);               // world_squadwar.cpp
    void commandGoal(Squad& s);
    bool commandArrive(Squad& s);
    void commandHourly();
    void squadLifeToJson(nlohmann::json& a) const;
    void squadLifeFromJson(const nlohmann::json& a);
    // the map (world_squadmap.cpp)
    void squadHeard(const Squad& s, SquadSource source, float radius, bool count, bool doing, const std::string& from, bool old = false);
    std::string squadDoing(const Squad& s) const;
    std::string squadSide(const Squad& s) const;
    void squadSightings(const AlifeContext& ctx);
    void squadReportsHourly();
    std::string squadSaid(const SquadSighting& g) const;
    int playerPlaceIn(OutfitId o) const;                        // his rank among them; -1: none of theirs
    std::string squadWhen(std::int64_t hour) const;
    std::vector<std::pair<float, OutfitId>> factionScores() const;  // strongest first
    void squadMapToJson(nlohmann::json& a) const;
    void squadMapFromJson(const nlohmann::json& a);
    void alifeDeaths(Squad& s, int n);
    void alifeFight(Squad& a, Squad& b);
    void alifeNews(const std::string& text, OutfitId a, OutfitId b, const std::string& hold, const std::vector<PersonId>& people = {},
                   bool always = false);
    int alifeNamedDeaths(const Squad& s, int dead, const std::string& hold, std::vector<PersonId>& fallen);
    void alifeSetGoal(Squad& s, SquadGoal goal, int target = -1, std::uint32_t node = kNoNode, int hours = 0);
    bool alifeAtHome(const Squad& s) const;
    std::uint32_t alifePickNode(std::uint8_t world, const GraphPoint& from, float range, NodeKind kind, const std::string& hold);
    void alifePickGoal(Squad& s);
    void alifeArrive(Squad& s);
    std::vector<std::string> alifeBases(const Squad& s) const;
    Squad* alifeSpawn(const SquadKind& k, std::uint8_t world, int home, std::uint32_t lair, OutfitId outfit, int size);
    float alifeOfflineRadius() const;
    bool alifeSiteBusy(std::uint8_t world, int site) const;
    void alifeAim(const Squad& s, const GraphPoint& from, SquadOrder& o) const;
    void alifeToJson(nlohmann::json& root) const;
    void alifeFromJson(const nlohmann::json& root);
    // jobs (world_jobs.cpp, world_notices.cpp)
    std::optional<PlayerJob> makeOutfitJob(OutfitId employer, const std::string& type);
    PersonId jobGiver(OutfitId employer) const;
    bool planJob(PlayerJob& j, const JobType& t, const std::string& hold, int& extra);
    bool planHunt(PlayerJob& j, const std::string& hold);
    int enemyCamp(OutfitId employer, const std::string& nearHold, bool amongMen);
    PersonId jobPerson(const std::function<bool(const Person&)>& fits);
    bool jobUses(PersonId id) const;
    float weighPerson(const Person& p) const;
    float weighOutfit(OutfitId id) const;
    float weighJob(const PlayerJob& j, const JobType& t);
    bool priceJob(PlayerJob& j, const JobType& t, int extra);
    std::string creatureText(const PlayerJob& j) const;
    std::string plannedText(const PlayerJob& j, const JobType& t) const;
    JobNotice noticeFor(const PlayerJob& j, const JobType& t);
    bool startJob(PlayerJob& j, std::string* why);
    void noticesDaily();
    void jobLetter(const PlayerJob& j);
    bool jobFirstMet(PlayerJob& j, const JobType& t, PersonId who);
    void jobRaidOver(const Raid& r, const PlannedEvent& e, RaidEnd how, bool byPlayer);
    void jobLetDown(PlayerJob& j);
    void plannedToJson(const PlayerJob& j, nlohmann::json& o) const;
    void plannedFromJson(PlayerJob& j, const nlohmann::json& o, const std::function<OutfitId(OutfitId)>& map) const;
    JobId nextJobId_ = 1;
    JobId nextNoticeId_ = 0x40000000;  // work printed in the papers counts apart: printing a paper changes nothing else
    bool printing_ = false;            // postNotices is at it: what is in print already is not printed twice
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
    // action plans (world_plans.cpp)
    std::vector<ActionPlan> plans_;                       // one per planned event with steps, keyed by ActionPlan::event
    std::map<std::string, PlanBehaviour> behaviours_;     // not saved: registered when the World is built
    // world_witness.cpp
    std::vector<KillCase> cases_;
    KillCaseId nextCase_ = 1;
    std::map<std::string, int> weaponFame_;          // weapon form -> kills known to be the player's with it
    std::map<std::string, std::int64_t> playerSeen_;  // hold -> last hour the player was seen in one of its towns
    std::vector<KillHook> killHooks_;                // not saved: set up by whoever listens
    std::vector<UnnamedLoss> unnamed_;
    // world_travel.cpp
    std::vector<Journey> journeys_;
    std::uint32_t nextJourneyId_ = 1;
    std::vector<TrailStop> trail_;
    std::uint32_t nextStopId_ = 1;
    // vampire hunger (world_vampires.cpp)
    std::vector<Feeding> feedings_;
    std::uint32_t nextFeeding_ = 1;
    std::map<std::string, HoldDread> dread_;
    std::vector<Turning> turnings_;
    // politics (world_politics.cpp)
    std::vector<TalosShrine> shrines_;
    std::vector<Ballad> ballads_;
    std::uint32_t nextBallad_ = 1;
    std::vector<PersonId> prisoners_;                        // captured Stormcloaks in Legion hands
    std::map<PersonId, OutfitId> bought_;                    // guards and stewards in someone's pocket
    std::map<std::string, std::int64_t> spoiled_, burned_;   // business / farm -> until this hour
    std::map<PersonId, std::int64_t> releaseAt_;             // brawlers in the cells overnight
    std::map<std::string, std::int64_t> alarm_;              // hold -> the Legion on alert until this hour
    PoliticsHooks politicsHooks_;
    Rng polRng_;                                             // politics' own dice: they never shift the other systems' draws
    // hunts (world_hunts.cpp)
    std::map<PersonId, HuntMark> huntMarks_;
    std::map<std::string, HuntAlarm> alarms_;
    std::vector<Trophy> trophies_;
    std::int64_t lastRite_ = -100000;
    bool beastBloodSeeded_ = false;
    std::map<std::pair<PersonId, PersonId>, float> closeness_;  // world_lives.cpp: how two people get on (lower id first)
    std::vector<TownAffair> affairs_;   // world_feuds.cpp
    std::vector<TownTalk> townTalk_;
    // world_street.cpp
    struct Kindness { PersonId person = kNoPerson; MindId mind = 0; std::int64_t at = 0; int stage = 0; };  // stage 0: he remembers; 1: he has something for the player
    struct Copy { PersonId who = kNoPerson, idol = kNoPerson; std::int64_t since = 0; std::string look, idolName; };
    struct BodyLog { double seen = 0; int visits = 0; bool robbed = false; std::set<MindId> been; };
    struct StreetNext { double at; MindAct act; };
    std::vector<TownShock> shocks_;
    std::vector<TownDebt> debts_;
    std::uint32_t nextDebt_ = 1;
    std::vector<Kindness> kindness_;
    std::vector<Copy> copies_;
    std::map<std::string, std::int64_t> streetDid_;               // "inn:Whiterun" -> not again before this hour (saved)
    std::map<JobId, std::vector<PersonId>> clues_;                // who has been asked about it (saved)
    // the rest is of this moment only
    struct Standoff { std::uint32_t id = 0; SquadId a = 0, b = 0; GraphPoint pa, pb; std::int64_t until = 0; int step = 0; double next = 0; bool asked = false, waits = false; std::string said; };
    std::optional<Standoff> standoff_;
    std::map<SquadId, std::int64_t> truces_;
    Rng streetRng_{ 0x737472656574ULL };
    double streetNext_ = 0;
    std::vector<StreetNext> streetQueue_;
    std::map<std::uint32_t, BodyLog> bodies_;
    std::map<std::uint32_t, StreetAskState> asks_, brawls_;
    std::map<std::uint32_t, double> tended_;
    std::uint32_t nextAsk_ = 1;
    std::vector<std::string> streetNotes_;
    std::string dress_;
    bool wasInInn_ = false;
    std::uint32_t nextAffair_ = 1;
    bool townsSeeded_ = false;          // world_townsfolk.cpp: the towns were filled once (saved in "townsfolk")
    std::optional<bool> forceContract_;                   // a contract's outcome decided by a live event (world_jobs.cpp reads it)
    // interrogation and leads (world_intel.cpp)
    std::vector<Lead> leads_;
    LeadId nextLead_ = 1;
    std::vector<Informant> leadInformants_;
    std::map<PersonId, int> talked_;                      // times each man was made to talk (saved)
    struct Pressing {
        int defeats = -1;                                 // the beating it belongs to (Person::defeats)
        int presses = 0;
        bool done = false;                                // talked, lied, spat or knew nothing
    };
    std::map<PersonId, Pressing> pressed_;                // not saved: lasts while he lies there
    IntelHooks intelHooks_;
    // world_alignment.cpp
    void alignmentDaily();
    void alignLog(const AlignDeed& d, bool known);
    void alignNotice(const AlignDeed& d, bool rumour);  // tell him a deed moved his name (onNotice)
    float alignFame() const;
    float alignWeigh(float weight, bool atonement);
    void alignTitles();
    void alignToJson(void* root) const;
    void alignFromJson(const void* root);
    AlignmentState align_;
    void publicCount(const PublicSight& s, float weight);
    void publicCrime(const AlignDeed& d, float times);
    void publicToJson(void* root) const;
    void publicFromJson(const void* root);
    PublicState public_;
    std::string alignHold_;                               // the player's hold at the last poll
    std::map<std::string, std::int64_t> areaNoticed_;      // hold -> hour of its last entry notice (not saved)
    Rng alignRng_{ 0x6c69676874ULL };                     // its own rolls (remarks, word getting out), so the world's draws stay as they were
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
    // the player's story (world_story.cpp)
    std::vector<StoryEntry> story_;
    std::set<std::string> storySeen_;                     // rule keys the game has reported true at least once
    std::map<std::string, int> storyStatSeen_;            // misc stat -> the count at the last report
    std::int64_t storySince_ = -1;                        // the first report: the story has watched the game since then
    std::vector<HistoryEntry> history_;                   // canon events seen during play (saved)
    std::vector<HistoryEntry> questNews_;                 // quest steps ordinary people heard of, as they happened (saved)
    std::int64_t arrived_ = 0;                            // the player came into Skyrim (saved; older saves: see serialize.cpp)
};

}  // namespace gb
