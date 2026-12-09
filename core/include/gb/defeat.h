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

    // Wake
    bool toEntrance = false;            // in a dungeon: he crawled to the entrance
    bool injured = false;
    std::string disease;                // disease spell editor ID ("" = none)
};

// A captive in progress, until he escapes, pays or is freed.
struct Captivity {
    bool active = false;
    OutfitId captor = kNoOutfit;
    std::string camp, location, reason;
    PersonId captorLead = kNoPerson;
    int ransom = 0;
    std::int64_t since = 0;
    std::int64_t rescueAt = 0;          // a follower or debtor comes for him at this hour (0 = no one)
    std::uint32_t rescuerRef = 0;
    PersonId rescuer = kNoPerson;
    bool gearHeld = true;               // his gear sits in the camp's chest
};

enum class CaptivityEnd : std::uint8_t { Escaped, Ransomed, Rescued, Released };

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
    // waking where he fell
    float wakeHoursMin = 4, wakeHoursMax = 10, wakeHealth = 0.15f, injuryChance = 0.35f, scavengeChance = 0.3f, diseaseChance = 0.25f,
          entranceChance = 0.5f;
    // safety
    float safeHoursMin = 8, safeHoursMax = 20, safeHealth = 0.6f, followerChance = 0.85f;
    // captivity
    float captureHoursMin = 6, captureHoursMax = 14, captureHealth = 0.3f, ransomFraction = 0.6f;
    int ransomMin = 150, ransomMax = 2500;
    float rescueHoursMin = 10, rescueHoursMax = 30;
    // jail
    int bounty = 40;
};

std::string_view toString(DefeatOutcome);
std::string_view toString(KillerKind);
std::optional<DefeatOutcome> defeatOutcomeFrom(std::string_view);

}  // namespace gb
