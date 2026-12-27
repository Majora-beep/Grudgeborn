#pragma once
// The player's defeat: what happens when the player would die and Grudgeborn takes it instead.
//
// The game layer catches the death (plugin/src/defeat.cpp), describes it in a DefeatContext (who did it, where, who
// is near, what the player carries) and asks the simulation for a DefeatPlan: robbed and left, taken prisoner to the
// captor's camp, jailed by the hold, carried to safety, or waking where he fell hours later. Or the real death.
//
// The table that picks the outcome is data (data/defeat.json, defaults in core/src/rules_defeat.h).
#include "gb/types.h"

#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace gb {

// What a robber may take: gold alone; what the player seldom uses too; anything he is not wearing; or that as well.
enum class RobTakes : std::uint8_t { Gold, Unused, Pack, Anything };
enum class DefeatOutcome : std::uint8_t { RealDeath, Robbed, Captured, Jailed, Safety, Wake, PassOn, Count };
// PassOn: not Grudgeborn's death (DefeatMode 2 and the killer is not one of its people): the game leaves it to the
// other death mod, or to the real death.

enum class KillerKind : std::uint8_t { Person, Creature, Animal, Undead, Dragon, Fall, Unknown, Daedra, Hazard, Count };
// Fall: a long fall onto rocks (no one hit him lately and he dropped far). Hazard: drowning or lava.
// Unknown: no one hit him lately and nothing else explains it (a trap, the cold). Daedra: daedra and dremora.

enum class ItemKind : std::uint8_t { Gold, Valuable, Weapon, Armor, Other };

// Something the player carries, offered for robbery and scavenging. The game never offers what it can't take
// (quest items are flagged and never taken).
struct DefeatItem {
    std::uint32_t form = 0;             // base FormID
    std::string name;
    int count = 1;
    int value = 0;                      // per item, in gold
    ItemKind kind = ItemKind::Other;
    bool quest = false;
    bool equipped = false;
    bool used = false;                  // he wore it lately, or it is one of his favourites
};

// Taken from the player and kept by someone in the world: the robber has it, and the player can take it back.
struct HeldItem {
    std::uint32_t form = 0;
    std::string name;
    int count = 1;
    int value = 0;
    std::uint32_t onRef = 0;            // the game reference that physically carries it now (0 = none yet)
    ItemKind kind = ItemKind::Other;    // what it is (a weapon or armour can be worn: a trophy)
    bool worn = false;                  // he wears it where the player can see it (gear: a trophy); the game equips it
};

// Someone else the captors keep at the same place (Falmer hives): found there, and freed when he gets out.
struct FellowCaptive {
    PersonId who = kNoPerson;
    std::string name;
    std::uint32_t gameBase = 0;         // 0 = never met in the game: only heard, not placed
    bool female = false;
};

struct DefeatContext {
    // who
    KillerKind kind = KillerKind::Unknown;
    bool hasKiller = false;             // killer below is filled
    std::uint32_t killerRef = 0;
    std::uint32_t killerBase = 0;
    std::string killerName;             // what the game calls him ("Bandit Outlaw", "Frost Troll")
    std::string killerRole;             // his kind's name, whatever he goes by (ActorInfo::role)
    std::vector<std::string> killerFactions;  // outfits.json faction keys he is in
    Race killerRace = Race::Nord;
    bool killerFemale = false;
    bool killerUnique = false;
    bool killerIsBandit = false;        // in BanditFaction
    bool killerIsGuard = false;         // a hold guard (IsGuard)
    // where
    std::string hold;
    std::string location;               // Location editor ID where he fell ("" = none/unknown)
    bool inTown = false;
    bool nearTown = false;              // within sight of a town's walls (the game decides)
    bool inDungeon = false;             // LocTypeDungeon / interior that is not a house or town
    bool theirGround = false;           // out of doors, but in a camp, a fort or a lair: whoever beat him lives here
    bool inQuestScene = false;          // a scripted scene that needs the death
    bool wilds = false;                 // out in the wilds: no town, no settlement, no road inn in sight
    float fallHeight = 0;               // Fall: how far he dropped, in game units
    // who else
    std::vector<std::uint32_t> followers;   // follower refs close enough to drag him out
    std::vector<std::uint32_t> nearby;      // other living, non-hostile people close by (debtors, friends)
    // what he carries
    int gold = 0;
    std::vector<DefeatItem> items;
    bool dragonborn = false;            // the main quest has named him (epithets)
    bool onlyOurs = false;              // DefeatMode 2: take only deaths to Grudgeborn's outfits and nemeses
};

struct DefeatPlan {
    DefeatOutcome outcome = DefeatOutcome::RealDeath;
    std::string why;                    // for the log: which rule picked it
    float deathChance = 0;              // the chance of the real death the table and the situation gave (0..1)
    std::string text;                   // what the player is told on waking (a healer's note, a captor's words)
    float hours = 0;                    // time that passes before he wakes
    float health = 0.2f;                // health on waking, 0..1 of max

    PersonId victor = kNoPerson;        // who beat him (if a person the world knows)
    std::uint32_t victorRef = 0;
    std::string victorName;

    // Robbed (and Wake when a scavenger took something): taken from the player. With a victor, they go to him.
    std::vector<HeldItem> taken;
    int goldTaken = 0;

    // Captured
    OutfitId captor = kNoOutfit;
    std::string captorKey;
    std::vector<std::string> captorFactions;  // game factions the captors are in (the plugin makes the captive one of them meanwhile)
    std::string camp;                   // camp name
    std::string campLocation;           // Location editor ID
    std::string reason;                 // captive, sacrifice, cattle, interrogation, slave, gloat
    int ransom = 0;
    std::vector<FellowCaptive> fellows; // others kept there (a Falmer hive's captives)

    // Jailed
    std::string crimeFaction;           // the hold's crime faction editor ID
    int bounty = 0;

    // Safety
    std::string town;
    std::string safeLocation;           // Location editor ID (temple or inn)
    std::uint32_t rescuerRef = 0;       // follower or debtor who carried him
    PersonId rescuer = kNoPerson;
    bool byFollower = false, byDebtor = false;

    // Robbed and Wake: he never comes to among the ones who beat him (the game does the moving, plugin/src/defeat.cpp).
    bool thrownOut = false;             // a dungeon or their own camp: he wakes outside it
    bool foesLeave = false;             // anywhere else: they have gone by then (World::foesSent), he wakes where he fell
    bool dragsClear = false;            // nothing that would leave (a dragon): he wakes some way off
    OutfitId band = kNoOutfit;          // the victor's outfit: they go to a camp of theirs, if one is near

    // Wake
    bool injured = false;
    std::string disease;                // disease spell editor ID ("" = none)
};

// A captive in progress, until he escapes, pays or is freed.
//
// He wakes bound (no fighting, no spells), his gear in the camp's chest, locked, the key on a jailer who walks the camp.
// The ways out (captiveAct below and the game's watch, plugin/src/defeat.cpp):
//   * a follower who saw it may come for him (a chance at the capture: rescueChance; then rescueAt, and the follower
//     walks in, rescueArrived, and cuts him loose);
//   * the jailer's key, picked from his pocket: the bonds and the chest open;
//   * working at the ropes over the hours (Struggle; the guards may catch him at it: a beating, a closer watch);
//   * a lockpick (one lies somewhere in the camp): picking the bonds, and the chest's lock the game's own way;
//   * talking to the jailer: the ransom, a bribe, talking his way out, a threat;
//   * slipping out unseen (Slipped), or, hands free, fighting out (Escaped). Seen leaving while still bound: dragged
//     back and beaten (Caught).
// After 5 days they throw him out (Released).
struct Captivity {
    bool active = false;
    OutfitId captor = kNoOutfit;
    std::string camp, location, reason;
    PersonId captorLead = kNoPerson;
    int ransom = 0;
    std::int64_t since = 0;
    std::int64_t rescueAt = 0;          // a follower or debtor comes for him at this hour (0 = no one)
    std::uint32_t rescuerRef = 0;       // the first follower coming (rescuers has them all)
    PersonId rescuer = kNoPerson;       // a debtor coming (no follower)
    bool gearHeld = true;               // his gear sits in the camp's chest

    // the rescue
    std::vector<std::uint32_t> sawIt;   // followers who saw him taken (rolled for: rescueChance)
    std::vector<std::uint32_t> rescuers;  // the followers coming, when the roll came up
    float rescueChance = 0;             // the chance it was (0 = nobody saw)
    bool rescueArrived = false;         // they are at the camp: the game brings them in
    std::int64_t rescueBy = 0;          // ...and by this hour they have him out, whatever the game managed
    std::vector<std::uint32_t> waiting; // followers the game told to wait where he fell (let go when it ends)

    // held
    bool bound = true;                  // hands tied: no fighting, no spells
    bool struggling = false;            // working at the ropes, hour by hour
    float loosened = 0;                 // 0..1: the ropes give at 1
    std::int64_t watchedUntil = 0;      // caught at it: a closer watch until then
    int lockpicking = 15, pickpocket = 15, sneak = 15;  // his skills as last told (the hourly ropes use them)
    std::uint32_t jailerRef = 0;        // who carries the key (the game picks him)
    bool keyTaken = false;              // picked from the jailer's pocket
    std::int64_t bribeAgainAt = 0;      // a bribe refused: not again before then
    bool talked = false, threatened = false;  // each tried once

    // the latest thing that happened to him, for the game to show (the serial changes with each)
    std::uint32_t noteSerial = 0;
    std::string note;
    float beating = 0;                  // health he lost to it (0..1 of max)
};

enum class CaptivityEnd : std::uint8_t {
    Escaped,    // fought his way out, or was seen leaving with his hands free
    Ransomed,   // paid
    Rescued,    // a follower or debtor got him out
    Released,   // they tired of him
    Slipped,    // walked out unseen
    Bribed,     // the jailer took the coin and looked away
    TalkedOut,  // talked or frightened the jailer into letting him go
    Count
};
std::string_view toString(CaptivityEnd);

// What the player tries while held (the game asks, the sim answers).
enum class CaptiveAct : std::uint8_t {
    Struggle,       // start working at the ropes (the hours do the rest)
    StopStruggle,
    PickBonds,      // with a lockpick
    KeyTaken,       // he picked the jailer's pocket for the key
    Pay,            // the ransom, from the gold in his pack and the chest
    Bribe,          // less than the ransom, to the jailer, if he takes it
    Persuade,       // Speech
    Intimidate,     // his name and the jailer's nerve
    Caught,         // seen leaving with his hands still bound: dragged back
    Count
};
std::string_view toString(CaptiveAct);

struct CaptiveFacts {
    int lockpicking = 15, pickpocket = 15, sneak = 15, speech = 15;
    int gold = 0;                       // in his pack and the camp's chest together
    bool lockpick = false;              // he has one
    float fame = 0;                     // his renown, 0..100 (a threat carries his name)
    bool dragonborn = false;
    std::uint32_t jailerRef = 0;        // the jailer he speaks to (0 = whoever)
};

struct CaptiveResult {
    bool ok = false;                    // it worked
    bool ended = false;                 // ...and he is free to go (endCaptivity was called: how)
    CaptivityEnd how = CaptivityEnd::Escaped;
    bool bondsOff = false;              // his hands are free now
    bool pickBroken = false;            // the lockpick snapped
    int goldTaken = 0;                  // take this from the chest first, then the pack
    float beating = 0;                  // health lost (0..1 of max)
    std::string text;                   // what he is told
};

// What the game still has to undo once a captivity has ended: the captors' factions he wears until he is out of their
// camp (quiet: they let him go, or never saw him leave), and the followers told to wait where he fell.
struct CaptivityAftermath {
    bool pending = false;
    OutfitId captor = kNoOutfit;
    std::string location;
    CaptivityEnd how = CaptivityEnd::Escaped;
    bool quiet = false;                 // stays among them until he leaves the camp; else they turn on him now
    std::vector<std::uint32_t> waiting; // followers to let go
    std::vector<std::uint32_t> rescuers;  // followers who came (already with him)
};

// The ones who beat him and then went off: kept away from where he fell until `until`, then back to their own lives.
struct FoesSent {
    std::vector<std::uint32_t> refs;    // game references the plugin moved (empty = nobody)
    std::int64_t until = 0;             // absolute hour
};

struct DefeatRecord {
    std::int64_t hour = 0;
    DefeatOutcome outcome = DefeatOutcome::Wake;
    PersonId victor = kNoPerson;
    std::string hold;
};

// What other systems may plug in (the favours ledger, followers, camps, town reputation). Unset ones do nothing.
struct DefeatHooks {
    // camps-hideouts: the Location editor ID of an outfit's camp ("" = unknown)
    std::function<std::string(OutfitId, const std::string& campName)> campLocation;
    // favours ledger: is one of these game refs a debtor of the player? Returns his PersonId.
    std::function<std::optional<PersonId>(const std::vector<std::uint32_t>& nearby)> debtorAmong;
    // favours ledger: the debtor carried him to safety; his debt counts as repaid.
    std::function<void(PersonId debtor)> debtRepaid;
    // followers: this follower dragged him out (or broke him out of a cell); the bond rises.
    std::function<void(std::uint32_t followerRef, float bond)> followerBond;
    // town reputation: the hold saw him beaten (reputation and fear deltas, -100..100 scale).
    std::function<void(const std::string& hold, float reputation, float fear)> townStanding;
};

// ---- the data table (data/defeat.json) ------------------------------------------------------------------------

struct DefeatRule {
    DefeatOutcome outcome = DefeatOutcome::Wake;
    std::string reason;                 // captive, sacrifice, cattle, interrogation, slave
    std::string text;                   // line on waking
    std::vector<std::string> camps;     // camps preferred, in order (names in camps.json); the one in his hold first
    float death = -1;                   // chance of the real death instead (0..1); -1 = the default for its category
};

// How the situation moves the chance of the real death. Added in log-odds, so a sure thing (1) or never (0) stays.
struct DeathShifts {
    float murderous = 1.2f, vengeful = 0.5f, greedy = -0.8f;  // the victor's hate and temper
    float friendsNear = -1.2f;          // followers or debtors who could carry him off
    float inTown = -1.5f, nearTown = -0.8f, dungeon = 0.5f, wildsAlone = 0.6f;
    float perRecentDefeat = 0.4f;       // each defeat inside the repeat window
};

// A place sealed by a quest (Blackreach before Elder Knowledge...): no captor takes him there before it is done, or he
// could wake where the game never meant him to be and find no way out.
struct CampGate {
    std::string quest;                  // quest editor ID
    std::string plugin = "Skyrim.esm";  // its master; not loaded = the place stays closed
    int stage = 0;                      // open once the quest is completed or its current stage reaches this
};

struct SafePlace {
    std::string town, location, kind;   // kind: temple, inn
    std::string form;                   // the Location's "Plugin.esm:LocalId": editor IDs need powerofthree's Tweaks
};

// Captivity: the rescue's odds and the ways out (data/defeat.json "captivity").
struct CaptivityTuning {
    // the rescue: a follower who saw him taken comes with this chance, moved by the bond and how many saw it
    float rescueBase = 0.45f, rescuePerBond = 0.01f, rescueBondCap = 30, rescuePerExtra = 0.15f, rescueRattled = -0.2f, rescueMax = 0.9f;
    float debtorRescue = 0.6f;          // a debtor who saw it
    std::map<std::string, float> rescueByReason;  // reason -> multiplier (a hive below is hard to reach)
    float rescueWaitHours = 6;          // once at the camp, they have him out by then
    // the ropes
    float ropesPerHour = 0.04f, ropesPerSkill = 0.0005f, ropesWatched = 0.5f;  // skill: Lockpicking + Pickpocket / 2
    float caughtPerHour = 0.04f, caughtSneakCut = 0.6f;  // the chance falls with Sneak (at 100: by this share)
    float beating = 0.15f;              // health lost when caught
    int watchHours = 12;                // a closer watch after
    float caughtKeeps = 0.3f;           // share of the work on the ropes that survives being caught
    // a lockpick on the bonds
    float pickBase = 0.3f, pickPerSkill = 0.006f, pickWatched = -0.2f, pickNoise = 0.15f;
    // the jailer
    float bribeFraction = 0.4f;
    int bribeMin = 40, bribeEveryHours = 24;
    float bribeBase = 0.45f, bribePerSpeech = 0.004f, bribeGreedy = 0.3f, bribeLoyal = -0.3f, bribeKept = 0.5f;
    float persuadeBase = -0.15f, persuadePerSpeech = 0.007f;
    float threatBase = 0.05f, threatPerFame = 0.005f, threatDragonborn = 0.25f, threatCoward = 0.3f, threatProud = -0.2f;
    std::map<std::string, float> talkByReason;   // reason -> multiplier on bribes and talk (zealots don't sell)
    int lockLevel = 50;                 // the chest's lock (the game: 25 novice .. 100 master)
};

struct DefeatData {
    int repeatWindowHours = 72, repeatMax = 3;  // this many defeats inside the window: the next one is real
    float realDeathChance = 0;          // any defeat may simply be death (0..1)
    std::map<OutfitKind, DefeatRule> byKind;
    std::map<std::string, DefeatRule> byOutfit;   // outfit key -> rule
    std::map<KillerKind, DefeatOutcome> byKiller; // non-persons
    DefeatOutcome bandit = DefeatOutcome::Robbed, stranger = DefeatOutcome::Wake, guard = DefeatOutcome::Jailed;
    float nemesisCapture = 0.6f;        // a nemesis whose outfit holds a camp takes him alive to gloat
    // The real death as an outcome of the table: a chance per killer category, then moved by the situation.
    bool situationalDeath = true;
    std::map<KillerKind, float> deathByKiller;   // non-persons
    float banditDeath = 0.05f, guardDeath = 0.02f, strangerDeath = 0.1f, defaultDeath = 0.05f;  // persons
    float gloatDeath = 0.05f;           // a nemesis who took him alive to gloat
    float murderousNemesisDeath = 0.85f;  // a Murderous nemesis who doesn't gloat
    DeathShifts shifts;
    std::map<std::string, std::string> campLocations;  // camp name -> Location editor ID (fallback until camps-hideouts)
    std::map<std::string, std::string> campHolds;      // camp name -> hold, to take him to the nearest of a rule's camps
    std::map<std::string, CampGate> campGates;         // camp name -> the quest that must be done first
    // Hives: captors that keep the people they drag below (Falmer raids), and how long those last down there.
    std::vector<std::string> hiveOutfits;
    float hiveTakeChance = 0.5f;        // a raid drags someone below
    int hiveCaptiveDays = 20;           // then they die below, unless freed
    std::map<std::string, std::vector<SafePlace>> safePlaces;  // hold -> temples and inns
    std::vector<std::string> noDefeatLocations;  // the real death there (Sovngarde)
    std::map<KillerKind, std::vector<std::string>> diseases;
    std::map<std::string, std::string> reasonText;   // reason -> line on waking captive
    // robbery
    float goldMin = 0.4f, goldMax = 0.8f, gearChance = 0.35f;
    int valuables = 3;
    RobTakes takes = RobTakes::Anything;  // INI [Defeat] RobTakes
    // waking where he fell
    float wakeHoursMin = 4, wakeHoursMax = 10, wakeHealth = 0.15f, injuryChance = 0.35f, scavengeChance = 0.3f, diseaseChance = 0.25f;
    int foesAwayHours = 12;             // the ones who beat him stay away from there this long after he wakes
    // safety
    float safeHoursMin = 8, safeHoursMax = 20, safeHealth = 0.6f, followerChance = 0.85f;
    // captivity
    float captureHoursMin = 6, captureHoursMax = 14, captureHealth = 0.3f, ransomFraction = 0.6f;
    int ransomMin = 150, ransomMax = 2500;
    float rescueHoursMin = 10, rescueHoursMax = 30;
    // jail
    int bounty = 40;
    CaptivityTuning captive;
};

std::string_view toString(DefeatOutcome);
std::string_view toString(KillerKind);
std::optional<DefeatOutcome> defeatOutcomeFrom(std::string_view);

}  // namespace gb
