#pragma once
// Grudgeborn core types. Nothing here knows about Skyrim: the plugin maps
// game objects onto these ids.
#include <array>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace gb {

using PersonId = std::uint32_t;
using OutfitId = std::uint16_t;
using WarId = std::uint32_t;
constexpr PersonId kNoPerson = 0;
constexpr OutfitId kNoOutfit = 0xFFFF;

// ---- who a person is --------------------------------------------------------

enum class Race : std::uint8_t { Nord, Imperial, Breton, Redguard, Dunmer, Altmer, Bosmer, Orsimer, Khajiit, Argonian, Dragon, Falmer, Riekling, Count };

// Decides how he fights, whether he backs down, whether he talks, whether he forgives.
enum class Temper : std::uint8_t { Hothead, Proud, Cold, Coward, Greedy, Loyal, Drifter, Count };

// Each axis is -1..+1.
struct Traits {
    float warmth = 0;    // surly .. friendly
    float violence = 0;  // slow .. quick to violence
    float wits = 0;      // dim .. sharp
    float piety = 0;     // godless .. devout
};

enum Quirk : std::uint32_t {
    QDrunk = 1u << 0,
    QGambler = 1u << 1,
    QBraggart = 1u << 2,
    QTraitor = 1u << 3,
    QHonest = 1u << 4,
    QSuperstitious = 1u << 5,
    QSadist = 1u << 6,
    QFamily = 1u << 7,
    QSkoomaFiend = 1u << 8,
};

enum class BondKind : std::uint8_t { Sibling, Parent, Child, Cousin, Spouse, Friend, Rival, Sworn };  // Sworn: shield-brothers (world_chain.cpp). Saved as a number: append only
struct Bond {
    BondKind kind;
    PersonId other;
};

// Rises over time; met by visiting the right place or doing the right thing.
struct Needs {
    float drink = 0, company = 0, worship = 0, coin = 0, violence = 0;  // 0..1
};

enum class GoalKind : std::uint8_t { None, Revenge, Rise, GetOut, Riches, Protect };
struct Goal {
    GoalKind kind = GoalKind::None;
    PersonId target = kNoPerson;  // for Revenge / Protect
};

struct Memory {
    std::int64_t hour;   // absolute game hour
    std::string what;
    float weight;        // fades toward 0; big ones stay
};

struct LifeEvent {
    int year;            // 4E year
    std::string text;
    std::int64_t hour = 0;  // absolute game hour when the sim saw it happen (calendar.h); 0 = only the year is known
};

// ---- grudges against the player --------------------------------------------

enum class Hate : std::uint8_t { None, Resentful, Vengeful, Murderous };

enum class Offense : std::uint8_t {
    Insult, Brawl, Assault, ShotAt, Robbery, Theft, Pickpocket, Intimidate,
    HorseAttacked, HorseStolen, KilledFriend, KilledKin, KilledComrade, Spared,
    // kindness lowers the score
    Greeting, Gift, Help, Defused, Mercy,
    // a beaten man at the player's feet (world_mercy.cpp)
    KickedWhileDown, LootedWhileDown, Healed,
    Drink, Coin,  // bought him a drink; gave him coin
    Count
};

// ---- mercy: a beaten nemesis at the player's feet (world_mercy.cpp) ---------------

enum class HealKind : std::uint8_t { None, Spell, Potion };
enum class BeatenBy : std::uint8_t { Blade, Blunt, Arrow, Fire, Frost, Shock, Unarmed, Count };

// Marks for life a spared man may carry (Person::injuries, bit flags). Order matches rules::kInjuryWeights.
enum Injury : std::uint32_t {
    IScarredFace = 1u << 0, IOneEye = 1u << 1, ILimp = 1u << 2, IMaimedHand = 1u << 3, IBrokenJaw = 1u << 4, IBurned = 1u << 5,
};
constexpr int kInjuryKinds = 6;

// What a body has lost for good, seen by the game (dismemberment mods, the engine's own beheadings). Bit flags.
enum LostPart : std::uint32_t { LostHead = 1u << 0, LostArm = 1u << 1, LostLeg = 1u << 2 };

// Everything the player did while he lay beaten. One report per defeat.
struct MercyReport {
    bool killed = false;       // finished off where he lay
    HealKind heal = HealKind::None;
    bool robbed = false;       // took anything from him
    int robbedValue = 0;       // septims' worth taken
    bool tookWeapon = false;   // took his weapon
    int strikes = 0;           // hit again without killing him (a kick, a punch)
    bool yielded = false;      // he had given up when the player told him to
    bool letGo = false;        // killed: the player had let him live already
    std::uint32_t severed = 0; // LostPart flags: what the player's blow cut off him
    bool witnessed = false;    // his own people saw it
    // how the fight went
    BeatenBy beatenBy = BeatenBy::Blade;  // what put him down
    float playerHealth = 1.0f;            // the player's health share when he went down (low = a close fight)
    float fightSeconds = 30;              // from the first blow to his fall
};

enum class MercyOutcome : std::uint8_t {
    Killed,        // finished off
    Softened,      // the grudge fell
    Rested,        // barely moved, but he needs time before he can come again
    Humiliated,    // being spared fed his hatred
    Enraged,       // robbed or kicked while down: worse than before
    LifeDebt,      // owes his life and means it: he's done hunting you
    ResentedDebt,  // owes his life and hates you for it: honour holds his blade for a while
    Broken,        // a coward who has had enough: leaves the life
    Forgiven,      // let it go entirely
    // utterly beaten in a one-sided fight, rarely he abandons hope of ever harming the player himself:
    GaveUp,        // stops coming after you
    Devoted,       // in awe: worships you
    Schemer,       // won't face you again, pays others to (bounty hunters, gangs, assassins)
};

// What a nemesis does about the player after abandoning hope (Person::resolve).
// ---- who goes down instead of dying (World::goesDown, DownGate): rare, so ordinary combat stays ordinary ----
// DownedMode (INI): 0 off, 1 nemeses only, 2 nemeses and strong grudges (default), 3 plus rare yields.
enum DownedMode : int { DownedOff = 0, DownedNemeses = 1, DownedGrudges = 2, DownedYields = 3 };
// What the game knows about the fight he's in.
struct DownContext {
    bool metBefore = false;     // the world knew him before this fight began (a first meeting never goes down)
    float grudgeAtStart = -1;   // his grudge when this fight began (-1: none); hits in this fight don't count
    int hostiles = 1;           // actors fighting the player right now
    bool nemesisAtStart = true; // a nemesis already when this fight began
};
// "Yield!": the player presses Activate by a badly hurt enemy (World::yieldChance). It works whatever DownedMode says:
// the player asked for it, so there is no cooldown between downings either.
struct YieldAsk {
    float health = 0;        // his, 0..1
    float playerHealth = 1;  // the player's, 0..1: a man who smells blood fights on
    int hostiles = 1;        // actors fighting the player right now, him included
    bool kneeling = false;   // on his knees already: he has nothing left to refuse with
};
struct YieldAnswer {
    bool yields = false;
    float chance = 0;        // for the log
    std::string line;        // what he says to it when he won't
};
struct DownRules {
    int mode = DownedGrudges;
    float yieldScale = 1;
    int maxHostiles = 4;        // in a bigger fight only a nemesis goes down
    float cooldownSeconds = 600;  // between downings (nemeses too)
    float nemesisChance = 0.5f;   // a nemesis beaten: he goes down this often, else he dies
    float grudgeChance = 0.25f;   // ...a man with an old grudge, or one mending or honour-bound
    int atOnce = 1;             // downed at the same time (a nemesis too)
    float againSeconds = 1800;  // the same man won't go down again this soon
};
// The global limits, in real seconds. The plugin keeps one; tests drive it with a fake clock.
class DownGate {
public:
    explicit DownGate(DownRules r = {}) : r_(r) {}
    void setRules(const DownRules& r) { r_ = r; }
    const DownRules& rules() const { return r_; }
    bool allows(double now, int downedNow) const {
        if (r_.mode == DownedOff || downedNow >= r_.atOnce) return false;
        return last_ < 0 || now - last_ >= r_.cooldownSeconds;
    }
    void downed(double now) { last_ = now; }

private:
    DownRules r_;
    double last_ = -1;
};

// ---- patrols coming to the player's aid (World::aid): how much the outfit likes him decides it ----
enum class AidLevel : std::uint8_t { None, Friendly, Allied, Sworn };
// What the game knows about the fight, beyond who the patrolman and the attacker are.
struct AidFacts {
    std::string hold;
    bool attackerCreature = false;  // animals, creatures, undead, dragons
    bool attackerIsLaw = false;     // a guard
    bool playerWanted = false;      // the player has a bounty with the attacker's crime faction
    bool playerStarted = false;     // the player struck first
};
struct AidVerdict {
    bool join = false;
    AidLevel level = AidLevel::None;
    float rangeMetres = 0;          // how far away they still come running
    float callRangeMetres = 0;      // how far a sworn officer's call carries
    bool callsOthers = false;       // sworn: an officer among them brings the rest
    std::string outfitKey, outfitName;
};
// A patrolman who hates the player, his comrades helping: does he turn on him? (World::turnChance)
struct TurnFacts {
    int comrades = 0;               // others of his outfit near the fight
    int comradesBusy = 0;           // ...of them already fighting
    bool playerAlone = true;        // no followers with him
    float playerHealth = 1;         // 0..1
};
// A fight a patrol joined, reported when it's over.
struct PatrolReport {
    std::string outfitKey, hold;
    std::vector<std::uint32_t> helperRefs;
    int helpers = 0, deaths = 0, unnamedDeaths = 0;
    bool playerStarted = false;
};
// The sim sends a patrol up the road where the player is fighting (World::patrolArrives).
struct PatrolArrival {
    OutfitId outfit = kNoOutfit;
    AidLevel level = AidLevel::None;
    std::vector<PersonId> members;  // named men who come (met before: their game actor is known)
    int extra = 0;                  // unnamed men from the same actor base as the first member
    std::string text;
};

enum class Resolve : std::uint8_t { Hunts, GaveUp, Devoted, Schemer };

enum class Debt : std::uint8_t { None, Sworn, Resented };

// ---- favours and debts between the player, people and outfits (world_favors.cpp) -----------------

// A side of a debt. Follower is reserved for the followers work (follower records).
enum class PartyKind : std::uint8_t { Player, Person, Outfit, Follower };
struct Party {
    PartyKind kind = PartyKind::Player;
    std::uint32_t id = 0;  // PersonId / OutfitId / follower id; 0 for the player
    static Party player() { return {}; }
    static Party person(PersonId p) { return { PartyKind::Person, p }; }
    static Party outfit(OutfitId o) { return { PartyKind::Outfit, o }; }
    bool isPlayer() const { return kind == PartyKind::Player; }
    bool operator==(const Party&) const = default;
};

// What the debt is for. Life: saved from death (and the mercy debts: sworn, resented).
// Loan: coin lent to the player (gold and interest below); a sold debt becomes one.
enum class FavourKind : std::uint8_t { Life, Rescue, Bail, Gift, Healing, Service, Loan, Count };

// How a debtor pays the player back.
enum class Repayment : std::uint8_t {
    Hospitality,  // in the same inn: pays for your room or drink
    Information,  // warns you of an ambush, or tells you where a nemesis was seen
    Muscle,       // comes to your aid when you're ambushed nearby
    Influence,    // has standing in the hold: pays off your bounty, talks the guards down
    Coin,         // a gift
    Life,         // pulls you out of a fight you were losing
    Count
};

// One debt: debtor owes creditor `favour` points (0..200). Entries of the same pair and kind merge.
struct LedgerEntry {
    std::uint32_t id = 0;
    Party debtor, creditor;
    FavourKind kind = FavourKind::Service;
    float favour = 0;
    std::string origin;           // "saved him from the Forsworn near Markarth"
    std::int64_t made = 0;        // absolute hour
    std::int64_t lastRepaid = 0;  // 0 = never
    int repaid = 0;               // times paid back in part
    bool resented = false;        // owed, and hated for it (the proud spared): clears by saving the player once
    // Loans (and debts sold to a gang): septims owed, interest included; daily rate; when collectors come.
    int gold = 0;
    float rate = 0;
    std::int64_t due = 0, lastCollect = 0;
    bool sold = false;            // bought from the original creditor: the buyer collects his own way
    std::string heirOf;           // inherited: whose claim (or debt) it was ("his father, Grimvar")
};

// Standing with an outfit (or a hold's own outfits) the player has earned through favours.
struct StandingPerks {
    bool safeHaven = false;       // its camps and men don't turn on him unprovoked
    bool guardsLookAway = false;  // its guards forget minor crimes in its holds
    float discount = 0;           // 0..1 off its merchants' prices
    int minorCrimeGold = 0;       // what counts as minor
};

// Moments the game asks debtors about (Simulation::moment).
// Crossing: paths crossed (the people near the player, every few seconds): a debtor right there may repay in person.
enum class Moment : std::uint8_t { Inn, Arrest, NearDeath, Town, Crossing };
// Someone near the player: his ref, how far (metres), and whether he's in the same interior cell.
struct Seen {
    std::uint32_t ref = 0;
    float metres = 0;
    bool sameCell = true;
    Seen() = default;
    Seen(std::uint32_t r, float m = 0, bool cell = true) : ref(r), metres(m), sameCell(cell) {}
};
struct MomentInfo {
    Moment kind = Moment::Inn;
    std::string hold;
    std::vector<Seen> nearby;           // the people around the player
    int bounty = 0;                     // Arrest: the player's bounty in this hold
};

// A coward who saw the player in his town paid a guard to name him for a crime he didn't commit.
struct FalseAccusation {
    PersonId by = kNoPerson;
    std::uint32_t byRef = 0;      // his actor
    int bounty = 0;
    std::string text;
    bool gloats = false;          // he'll be there when the guard comes, celebrating
};

// A debtor paying the player back, for the game to carry out.
struct RepayAction {
    Repayment kind = Repayment::Coin;
    PersonId debtor = kNoPerson;
    std::uint32_t debtorRef = 0;  // his actor, if he is in the world
    std::string debtorName;
    std::string text;             // what the player is told
    int gold = 0;                 // Coin / Hospitality: septims for the player
    bool cancelAmbush = false;    // Information: the ambush is called off
    bool bringIn = false;         // he isn't in the scene yet: the game brings him to the player
};

// A grudge aimed at one of the player's followers instead of the player (Person::followerGrudges).
using FollowerId = std::uint32_t;
constexpr FollowerId kNoFollower = 0;
struct FollowerGrudge {
    float grudge = 0;
    Hate hate = Hate::None;
    bool nemesis = false;
    int encounters = 0;
};

struct OffenseContext {
    bool faceSeen = true;    // masked/hooded/unseen: no grudge against the player
    bool masked = false;     // ...because of a mask or a hood: a grudge against the masked stranger (World::maskedWrong)
    bool witnessed = false;  // someone else saw it (word spreads)
    std::string hold;
    bool blow = false;       // a blow in a fight: the whole fight is one wrong, and he hates for it once he has lived through it
    bool lethal = false;     // the blow that killed him: the dead bear no grudge
};

// ---- outfits ------------------------------------------------------------------

enum class OutfitKind : std::uint8_t { Army, Gang, Clan, Cult, Order, Covert, Guild, Brood, Horde, Family, Power };  // Brood: Alduin's dragons; Horde: Falmer, Rieklings; Family: Battle-Born...;
// Power: the Psijic Order, the Daedric Princes, the Divines (dormant until unlocked; favour, not grudges)

enum class Tier : std::uint8_t { Leader = 0, Captain = 1, Lieutenant = 2, Soldier = 3, None = 255 };

enum class Agenda : std::uint8_t { Hold, Expand, Revenge, Riches, HuntPlayer, Purge };

enum class Notoriety : std::uint8_t { Unknown, Noticed, Wanted, Hunted, BloodFeud };

struct Camp {
    std::string name;
    std::string hold;
    std::string location;   // Skyrim Location editor ID, resolved by the plugin
    OutfitId holder = kNoOutfit;
    std::int64_t clearedUntil = 0;  // absolute hour; empty until then
    bool treasury = false;
    bool supplies = false;
    // From the data (tools/resolve_forms.py), not saved:
    std::string form;        // "Skyrim.esm:01916F": the Location by plugin + local id (when editor IDs aren't loaded)
    std::string strongbox;   // the location's boss container ref, same notation ("" = the plugin looks for one)
    bool proposed = false;   // added by the resolver from the location's LocType keyword
    bool clears = true;      // false: a home, a guild or a questline's own ground. Skyrim never marks it cleared: no job is to clear it
    bool open = false;       // in the open air: tents to burn, and smoke over them seen from afar
    std::string dark;        // under the earth: "hive" (Falmer hive) or "ruin" (Dwemer ruin); "" = the surface
    std::string gateQuest, gateForm;  // a questline seals the place: closed until that quest is done ("" = always open)
    int gateStage = 0;                // the quest's "Complete Quest" stage (from the masters)
    // Saved (world_camps.cpp):
    OutfitId formerHolder = kNoOutfit;  // who held it before it was cleared or taken
    std::int64_t clearedAt = 0;         // when it was last emptied (0 = never)
    std::int8_t gameCleared = -1;       // the game's own cleared flag when the plugin last looked (-1 = not seen yet)
    std::vector<PersonId> knowers;      // treasury: the officers who know it is kept here
    int stocked = 0;                    // treasury: septims the plugin put in the strongbox and still in it
    int taken = 0;                      // treasury: septims the player took since it was stocked
    std::uint32_t strongboxRef = 0;     // treasury: the container the coin went into
    float suppliesLost = 0;             // share of the supply cache destroyed on this visit (0..1)
};

// A supply run between an outfit's camps (or from a town market to its supply camp), along the roads.
struct Caravan {
    std::uint32_t id = 0;
    OutfitId outfit = kNoOutfit;
    std::string from, to;               // camp names ("" from = a town market)
    std::string fromHold, toHold, fromTown;
    std::int64_t departs = 0, arrives = 0;
    int cargo = 0;                      // supplies it carries
    int coin = 0;                       // septims for the camp
    std::vector<PersonId> guards;
    enum class State : std::uint8_t { Underway, Arrived, Raided } state = State::Underway;
    OutfitId ambusher = kNoOutfit;      // a rival waiting on the road (decided when it sets out)
    bool encountered = false;           // the game put it in front of the player
    bool raidedByPlayer = false;
    // Its road (world_carts.cpp; an empty path: no road between the two, it goes by unseen)
    bool trade = false;                 // goods for a market, not supplies for their own camp
    std::string goods;                  // what it carries (key of data/carts.json "goods")
    std::uint8_t world = 0;             // AlifeData::graphs index
    std::vector<std::uint32_t> path;    // the graph's nodes from start to end
    float length = 0;                   // game units, start to end
    float along = 0;                    // how far it had come...
    double alongAt = 0;                 // ...at this game hour
    float ambushAt = 0.5f;              // share of the way where whoever waits for it strikes
    bool bandits = false;               // bandits without a name wait for it
    bool struck = false;                // that attack has come
    float taken = 0;                    // share of the goods the player lifted from the chest
    bool live = false;                  // on the road in the game now (not saved: the game says so again)
    double retryAt = 0;                 // the game found no place to put it: not before this hour (not saved)
};

// ---- the record of everything -------------------------------------------------

enum class EventKind : std::uint8_t {
    History, Birth, Death, Killed, Duel, Marriage, Jailed, Sick, Drunk, Robbery,
    Promotion, Shakeup, NewLeader, Feud, Flashpoint, WarDeclared, Battle, Truce, Peace,
    CampTaken, CampCleared, Grudge, Nemesis, Forgiven, PlayerDeed, Funeral, QuitLife,
    Rescue, Favour,
    Omen,  // a Power stirs
    LastStand, WipedOut,  // world_wipeout.cpp (appended: saved as numbers)
    PlayerDefeated,  // the player was beaten and lived (gb/defeat.h)
    Title,           // the one who beat the Dragonborn: the title, its fame, who fears, hunts or follows him (gb/renown.h)
    Alliance,        // a titled victor won his outfit a friend; world_alliances.cpp: any alliance made, kept, called on
    Hired, JobDone, JobFailed, Betrayal,  // jobs (world_jobs.cpp)
    Gear,            // world_gear.cpp: someone re-armed, robbed bare, wearing a trophy of the player's or a rival's spoils
    AllianceBroken,  // world_alliances.cpp: an alliance ended
    Fed, Drained, Turned, Cured, Dread,   // vampire hunger (world_vampires.cpp): fed on, bled white, turned, cured; a hold or a family answering
    // politics (world_politics.cpp): speeches, shrines, taxes, smuggling, gates; ambushes and raids on the
    // roads; executions; bribes, sabotage and burnings; the clans' brawls; orc challenges, outcasts, poachers; songs
    Unrest, Ambush, Execution, Sabotage, Brawl, Challenge, Song,
    Hunt, Raid, Raised,                   // planned hunts and raids, a Briarheart raised (world_hunts.cpp)
    Checkpoint,      // world_checkpoints.cpp: a roadblock set up, lifted, overrun; caravans seized, scouts caught
    Joined, Deserted, Beast,              // recruitment (world_recruit.cpp): changed outfits, walked out, took the beast blood
    Discovered,                           // the player learned of an outfit (world_discovery.cpp)
    Level,                                // world_levels.cpp: someone grew more dangerous (a level, his best skill)
    Roads,                                // world_alife.cpp: squads fighting on the roads and in the wilds, bandit camps held and cleared
    Kidnapped                             // world_kidnap.cpp: a follower taken, held, freed or lost
};

// What the player knows of someone (World::known): nothing, some facts but not his face, his face.
enum class Known : std::uint8_t { No, Named, BySight };

// The facts the player can learn about a man without meeting him (world_leads.cpp). Saved as bits: append only.
// Bit positions in Person::intel (saved): append only.
enum class Fact : std::uint8_t { Look, Wounds, Resist, Temper, Faith, Haunt, Secrets, Kin, Style, Heirloom, Routine, Fear, Count };
// What a man fears (world_kit.cpp): one thing, from his hash, his scars and his superstitions. Saved as a number: append only.
enum class Fear : std::uint8_t { Unset, Fire, Frost, Lightning, TheDead, Daedra, Beasts, Dragons, Spiders, DeepWater, Count };

// What makes a man a different fight (world_traits.cpp): read from his record, applied by the game.
// Keys: fireScarred briarheart bargain unbending mad rage weakFire weakPoison fearFire fearFrost fearShock.
struct CombatTrait {
    std::string key, text;
};

// A second wind (world_traits.cpp, docs/DESIGN.md "Second wind"): when the player has him half beaten, a strong man
// may rally once: he heals, hits harder for a while, and the game shows it (a berserker's glow, a shout). How likely
// and how much follow the stars on his card (threatStars) and his traits. chance 0 = he never does.
struct SecondWind {
    int stars = 0;          // his threat, 1..5
    float chance = 0;       // that he rallies, rolled once per fight when his health falls to `at`
    float at = 0.4f;        // share of his health where it can happen (0.30..0.50, his own)
    float heal = 0;         // share of his full health he gets back
    float damage = 0;       // added to his attack damage multiplier while it lasts
    float seconds = 0;      // how long the rage lasts
    bool fearless = false;  // he won't flee while it lasts
};

// How he fights (world_kit.cpp): chosen once, from his race, trade and outfit; the game equips it when he is spawned.
enum class Style : std::uint8_t { Unset, OneHandShield, TwoHanded, DualWield, Archer, Mage, Count };
enum class Arm : std::uint8_t { None, Sword, WarAxe, Mace, Dagger, Greatsword, Battleaxe, Warhammer, Bow, Fire, Frost, Shock, Conjure, Count };

// A named, enchanted weapon a man carries (some officers): resolved in the game from the vanilla enchanted lists the
// first time he is spawned, then kept (form and what it does), so he always carries the same one.
struct Heirloom {
    std::string name;                 // "Widow-Fang" (empty = none)
    Arm arm = Arm::None;              // what kind of weapon
    std::uint32_t form = 0;           // the game's weapon form once resolved (0 = not yet)
    std::string effect;               // "burns", "freezes", "drinks life"... once resolved
    bool lost = false;                // taken from him (robbed while down): he no longer has it
};

// Where he can be found at a set time (world_kit.cpp): an inn, one evening a week.
struct Routine {
    int inn = -1;                     // index into the inn table (rules::kInns), -1 = none
    int weekday = 0;                  // 0 = Sundas .. 6 = Loredas
    int from = 19, to = 23;           // hours
};

struct ChronicleEntry {
    std::int64_t hour;
    EventKind kind;
    std::string text;
    std::vector<PersonId> people;
    OutfitId a = kNoOutfit, b = kNoOutfit;
    std::string hold;
    bool player = false;
};

std::string_view toString(Race);
std::string_view toString(Temper);
std::string_view toString(Hate);
std::string_view toString(MercyOutcome);
std::string_view toString(FavourKind);
std::string_view toString(Repayment);
std::string_view toString(Notoriety);
std::string_view toString(Tier);
std::string_view toString(Offense);
std::string_view toString(EventKind);
std::string_view toString(OutfitKind);
std::string_view toString(Agenda);

}  // namespace gb
