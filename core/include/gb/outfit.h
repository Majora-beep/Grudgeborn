#pragma once
#include "gb/gear.h"
#include "gb/types.h"

#include <map>
#include <optional>

namespace gb {

// What a game quest's outcome does to an outfit (from outfits.json "questRules"). Example: the Alik'r leave Skyrim with
// Saadia when the player sides with them (MS08 stage 201), and scatter when he kills Kematu (stage 200).
struct QuestRule {
    std::string quest;                  // quest editor ID ("MS08")
    int stage = 0;                      // the stage that means this outcome
    // Leave / Break: see below. LastStand: a wipeable outfit goes to ground (world_wipeout.cpp). Wipe: the quest itself
    // destroyed it (DBDestroy). LeaderDies: the quest's own leader died at the player's hand (MS02 250, Madanach).
    enum class Effect : std::uint8_t { Leave, Break, LastStand, Wipe, LeaderDies } effect = Effect::Leave;
    bool leaderDies = false;            // LastStand: the leader fell in the quest that broke them (Harkon)
    bool byPlayer = true;               // LeaderDies: false = he fell in the quest, but not to the player (Yamarz)
    std::string successor;              // LeaderDies: the officer (a "loreRanks" name) the game puts in his place (Gularzob)
    std::string global;                 // only when this game global has globalValue (checked by the plugin, which knows
    float globalValue = 0;              // the game; DLC1PlayingVampireLine tells the two Dawnguard endings apart)
    std::string text;                   // chronicle line when it happens
    std::string awayTo;                 // Leave: where they go ("Hammerfell")
    int awayDaysMin = 0, awayDaysMax = 0;  // Leave: how long until they come back (0 = never)
    std::vector<std::string> returnHolds;  // Leave: ground on their return (empty = as before)
    std::string returnText;             // Leave: chronicle line on their return
    float avengerChance = 0;            // Break: chance a survivor swears vengeance on the player
};

// Something the player does that a Power notices (outfits.json "deeds"). A quest deed fires once when the plugin sees
// the quest at that stage; a kill deed counts every player kill of a member of the listed outfits.
struct PowerDeed {
    std::string quest;                  // quest editor ID, or empty for a kill deed
    int stage = 0;
    bool orLater = false;               // also fires when the quest is already past that stage (an old save)
    std::vector<std::string> killsOf;   // outfit keys
    float favour = 0;                   // change in favour (per kill for kill deeds); negative = wrath
    bool wakes = true;                  // counts toward waking the Power
    int wakeAt = 1;                     // kill deeds: kills needed before it wakes
    std::string text;                   // chronicle line (quest deeds)
};

// A Power reaching into the player's life (outfits.json "interventions"). Rare by design: each Power acts at most once
// a week and all of them together at most once a day. The action is carried out by the game layer:
//   heal | restore:<Health|Magicka|Stamina> | drain:<...> | spell:<SpellEditorID>[@enemies] | weather:<WeatherEditorID>
//   gold:<+n|-n> | item:<EditorID>:<n> | spawn:<ActorOrLeveledEditorID>:<n>
// One effect in a named pool ("pools" per Power): interventions, curses and mortal interventions may name a pool
// instead of a fixed action, and one entry is drawn at random each time (Sheogorath's whims).
struct PoolEffect {
    std::string action, text;
};

struct PowerIntervention {
    // Lockpick: the player starts picking a lock; Unlocked: he just picked one; Open: he opened a container;
    // Looted: he took something out of one. These four come from game events, one chance each time.
    // Undead: undead join a fight the player is in. Courting: he starts talking to someone he could marry.
    enum class When : std::uint8_t { LowHealth, CombatStart, Road, Night, Lockpick, Unlocked, Open, Looted, Undead, Courting };
    When when = When::LowHealth;
    float mood = 30;                    // > 0: favour at least this; < 0: favour at most this (wrath)
    float chance = 0.2f;                // per trigger (Road/Night: per game hour)
    std::string action;
    std::string text;                   // what the player is told (chronicle + notification)
    std::string pool;                   // instead of action/text: draw one from this pool
};

// Which mortals a Power takes to (outfits.json "mortals"), and the life deeds that please or anger it.
struct MortalFavour {
    std::vector<Race> races;
    std::vector<Temper> tempers;
    std::uint32_t quirks = 0;           // any of these Quirk bits
    std::vector<std::string> trades;
    bool pious = false;                 // the devout
    bool sharp = false;                 // the quick-witted
    std::vector<std::pair<EventKind, float>> deeds;  // the person's own chronicle deeds: Duel (won), Robbery, Marriage...
};

// A Power stepping in for one of its favoured mortals ("mortalInterventions"). {} in the text is the person's name.
//   spawn: as he comes at the player (spell on himself)   lowHealth: when the player has him nearly beaten
//   death: off-screen, a death in a duel, a battle or a sickness is turned away
// Actions: heal | restore:<AV> | spell:<SpellEditorID>[@player|@enemies]
struct MortalIntervention {
    enum class When : std::uint8_t { Spawn, LowHealth, Death };
    When when = When::LowHealth;
    float mood = 50;                    // the person's favour needed
    float chance = 0.3f;
    std::string action;
    std::string text;
    std::string pool;                   // instead of action/text: draw one ({} = his name)
};

// What a favoured nemesis can ask of his patron against the player ("curses"). {} in the texts is the nemesis's name.
// It works only if he stands higher with the Power than the player does; otherwise it backfires on him.
struct PowerCurse {
    std::string action;                 // as PowerIntervention::action, done to the player
    std::string text;                   // "{} used his favour with Hircine to send a werewolf after you."
    std::string backfire;               // "{} begged Hircine for a werewolf, but Hircine favours you. It found {} instead."
    std::string pool;                   // instead of action: draw one; its text follows this one's
    std::vector<std::string> backfires; // more backfire lines, one drawn at random
};

// A threshold of favour or wrath that, once crossed, is remembered (the Psijics marking the player...).
struct PowerMark {
    float at = 0;                       // > 0: favour at least this; < 0: favour at most this
    std::string text;
};

// What follows a wipe-out, outfit by outfit (outfits.json "wipe" / "aftermath"). See docs/DESIGN.md "Wiped out by the player".
struct Aftermath {
    enum class Kind : std::uint8_t { Text, Strengthen, HitSquads, SetGlobal } kind = Kind::Text;
    std::string text;                   // chronicle line when it happens (HitSquads: when the first squad lands)
    std::string outfit;                 // Strengthen: who grows; HitSquads: whose look the squad spawns with
    int men = 0, supplies = 0;          // Strengthen
    std::string name, from;             // HitSquads: "Thalmor Justiciars", "Alinor"
    int afterDaysMin = 30, afterDaysMax = 90;   // HitSquads: the first one
    int everyDaysMin = 60, everyDaysMax = 150;  // HitSquads: then one every so often
    int times = 3;                      // HitSquads: how many in all
    int crewMin = 2, crewMax = 4;       // HitSquads
    std::string global;                 // SetGlobal: game global set on the wipe-out and put back on a resurgence
    float value = 0, restore = 0;
};

struct WipeRule {
    int floorMen = 3;                   // the sim never takes its men below this...
    int floorSeats = 2;                 // ...nor kills or retires a named member while this few are left
    float lastStandBelow = 0.25f;       // the player's losses take it under this share of its starting strength: last stand
    float strikeChance = 0.5f;          // in its last stand: one desperate strike at the player
    std::string fleeTo;                 // or it tries to leave Skyrim for good ("Alinor"); empty = it never runs
    float fleeChance = 0;
    int fleeDaysMin = 5, fleeDaysMax = 12;  // days in its last stand before it tries to run
    float avengerChance = 0.35f;        // a survivor swears vengeance (each, up to maxAvengers)
    int maxAvengers = 2;
    float campLoss = 0.34f;             // share of its strength lost when the player clears one of its camps
    std::string prince;                 // the Daedric Prince who notices (cults), for the Powers
    std::vector<std::string> patrons;   // outfits that hate the player for it beyond relations (keys; missing ones ignored)
    std::vector<std::string> grateful;  // outfits that thank the player beyond relations
    std::string lastStandText, wipedText, fledText, headline;
    std::string title;                  // what the grateful call the player afterwards ("" = "Bane of <name>")
    std::string foeTitle;               // what its friends and kin call him ("" = "Butcher of <name>")
    std::vector<std::string> rumours;   // tavern talk afterwards
    std::vector<Aftermath> aftermath;
    // Resurgence: off unless the data turns it on. A movement (not the same people) rises again years later.
    bool resurgence = false;
    int resurgeYearsMin = 5, resurgeYearsMax = 10;
    std::string resurgeText;
};

enum class WipeStage : std::uint8_t { Standing, LastStand, Wiped };

// Saved: where a wipeable outfit stands with the player.
struct WipeState {
    WipeStage stage = WipeStage::Standing;
    int playerLosses = 0;               // members lost to the player and his followers (named and unnamed)
    std::int64_t since = 0;             // last stand began
    std::int64_t strikeAt = 0;          // last stand: when the desperate strike comes (0 = no strike)
    bool struck = false;
    std::int64_t fleeAt = 0;            // last stand: when they try to run (0 = they won't)
    std::string lastCamp;               // last stand: the camp they pulled back to: clearing it is what finishes them
    bool cornered = false;              // last stand: every named member is dead; only the base is left to clear
    std::int64_t wipedHour = 0;
    bool byPlayer = false;              // wipedByPlayer
    bool fled = false;                  // ended by fleeing Skyrim rather than dying
    std::int64_t resurgeAt = 0;         // 0 = never
    int resurgences = 0;
    std::vector<std::string> formerHolds;  // ground it held when it fell (the vacuum, and a resurgence's ground)
};

// One of the game's own named NPCs in an outfit's chain of command under its lore leader (outfits.json "loreRanks"):
// Galmar Stone-Fist under Ulfric, Brynjolf under Mercer. He takes his seat before any invented officer, keeps his real
// name and, like the lore leader, lives and dies by the game (World::loreDied); the sim never promotes, kills or moves
// him. Every name, base and reference was checked against the masters (docs/DESIGN.md "The game's own officers").
struct LoreRank {
    std::string name;                   // the game's display name ("Galmar Stone-Fist")
    Tier tier = Tier::Captain;          // Captain (second in command), Lieutenant or Soldier
    std::string role;                   // what he is in the game ("Ulfric's housecarl and general")
    Race race = Race::Nord;
    bool female = false;
    // His placed references ("Plugin.esm", local FormID): any one dead there = dead here. Usually one; a civil war
    // field commander has one per camp. Empty: none to watch (the player's own hand still counts, by name).
    std::vector<std::pair<std::string, std::uint32_t>> refs;
};

// What is left of an army that lost the civil war (outfits.json "remnant"; World::armyScatters).
struct RemnantRule {
    std::string name;                   // "the Stormcloak remnants"
    std::vector<std::string> holds;     // where they hide
    std::string winner;                 // outfit key: its camps go to them
    std::string joined;                 // the game's quest that has the player on the winning side ("CW01A")
    std::string text;                   // chronicle line
};

// A faction that runs its own affairs: leader, officers, men, coin, supplies, ground.
struct Outfit {
    OutfitId id = kNoOutfit;
    std::string key;                    // "forsworn"
    std::string name;                   // "the Forsworn"
    OutfitKind kind = OutfitKind::Gang;
    std::vector<std::string> gameFactions;  // Skyrim faction editor IDs whose members belong here (any of them)
    std::vector<std::string> alsoFactions;  // ...and who are in every one of these too (guards: crime faction + IsGuardFaction)
    std::vector<std::string> holds;     // ground they claim
    std::vector<Race> races;            // who they recruit (weights by repetition)

    PersonId leader = kNoPerson;
    std::string loreLeader;             // the game's own leader (Madanach, Tullius...) if any
    std::string loreLeaderBase;         // his actor base ("Skyrim.esm:01327E"; tools/resolve_leaders.py): his figure in the menu before he is met
    bool loreLeaderFemale = false;      // the game's leader is a woman (the Caller, Eola...)
    std::optional<Race> loreLeaderRace;   // the game's own man is this, whatever else the outfit takes in (not given: one of "races")
    bool loreLeaderLocked = true;       // lore leaders are met only in the game's quests
    bool loreLeaderFamous = false;      // known by sight across Skyrim (Ulfric, the jarls): never "Undiscovered" in the menu
    std::vector<LoreRank> loreRanks;    // the game's own officers under the lore leader, seated first (from the data)
    bool provokedOnly = false;          // Legion, Vigilants...: never hunt the player unprovoked
    bool neutral = false;               // takes no side in the wars of armies (the Companions): no war, raid, pact or feud with one
    std::string storyWar;               // outfits sharing a story war ("civilwar", "dawnguard") fight it only in the game's quests
    std::string storyLine;              // player_story.json "line" of their quests ("companions"); default storyWar. A step of it makes them known
    // Kept to an island (Solstheim's outfits): never acts, seizes ground or recruits off it. abroad: the rare exceptions
    // ("contracts": the Morag Tong takes writs and contracts on marks in Skyrim; "hunt": its men and war parties come
    // for the player in Skyrim). abroadQuest/abroadStage: the exceptions hold only once the game's quest reached that
    // stage or later (Miraak's cult: DLC2MQ01 10, the player read the Cultists' Orders). World::onGround / abroadAllows.
    std::string island;
    std::vector<std::string> abroad;
    std::string abroadQuest;
    int abroadStage = 0;
    std::vector<std::string> nameHints; // name fragments that pick this outfit when several share a game faction ("Reaver")
    std::string requiresPlugin;               // master/plugin it needs ("Dawnguard.esm"); dropped when that isn't loaded

    Agenda agenda = Agenda::Hold;
    OutfitId agendaTarget = kNoOutfit;

    int seatCaptains = 2, seatLieutenants = 4, namedSoldiers = 6;  // seats refilled at each shake-up (from the data)
    int men = 0;                        // fighting men beyond the named roster
    int menCap = 60;                    // most men it can keep
    int money = 0;
    int supplies = 0;                   // 0..100; below 25 they can't start a war
    float playerHeat = 0;               // notoriety score 0..100
    bool known = false;                 // the player has heard of them: in the Hierarchy (world_discovery.cpp; saved)
    std::int64_t lastShakeup = 0;
    bool alive = true;
    RemnantRule remnantRule;            // from the data
    bool remnant = false;               // only its remnants are left: small, and never more again (saved)

    std::vector<QuestRule> questRules;  // from the data
    std::vector<std::string> questsDone;  // "MS08:201" once applied (saved)
    std::int64_t awayUntil = 0;         // gone from Skyrim until this hour (-1 = for good); 0 = here
    std::string awayTo;
    int beatPlayer = 0;                 // times its people left the player beaten (renown; saved in the defeat block)
    bool away() const { return awayUntil != 0; }

    // ---- Powers only (kind Power): the Psijic Order, the Daedric Princes, the Divines ----
    std::string deity;                  // name as in world.json "princes"/"divines": worshippers follow its mood
    std::vector<PowerDeed> deeds;
    std::vector<std::string> followers; // outfits that act for it (Molag Bal: the vampires)
    std::vector<std::string> omensFavour, omensWrath;
    std::vector<PowerMark> marks;
    std::string wakeText;               // chronicle line when it wakes
    bool awake = false;                 // dormant until a deed wakes it (saved)
    float favour = 0;                   // -100 wrath .. +100 favour toward the player (saved)
    std::vector<int> deedCounts;        // per deed (saved)
    std::vector<PowerIntervention> interventions;
    MortalFavour mortals;
    std::vector<MortalIntervention> mortalInterventions;
    std::vector<PowerCurse> curses;
    std::map<std::string, std::vector<PoolEffect>> pools;
    std::int64_t lastIntervention = -100000;  // saved
    bool power() const { return kind == OutfitKind::Power; }
    bool present() const { return alive && !away() && kind != OutfitKind::Power; }  // walks Skyrim as an outfit

    // Wipe-out (world_wipeout.cpp). Only the player can finish a wipeable outfit; the others never die out at all.
    bool wipeable = false;              // from the data
    WipeRule wipe;                      // from the data
    WipeState fate;                     // saved
    float regard = 0;                   // -100..100: how it feels about the player beyond notoriety (saved)
    OutfitGear gear;                    // world_gear.cpp: the standard its men wear (saved)
    bool lastStand() const { return fate.stage == WipeStage::LastStand; }
    bool wipedByPlayer() const { return fate.stage == WipeStage::Wiped && fate.byPlayer; }

    Notoriety notoriety() const;
};

// How a pair of outfits feels. -100 blood feud .. +100 sworn allies.
struct Relation {
    float value = 0;
    float grievance = 0;                // remembered wrongs; slow to fade
    std::int64_t truceUntil = 0;
};

enum class WarGoal : std::uint8_t { TakeCamp, DriveOut, WinGround, Avenge, Exterminate };

struct War {
    WarId id = 0;
    OutfitId attacker = kNoOutfit, defender = kNoOutfit;
    WarGoal goal = WarGoal::WinGround;
    std::string hold;                   // contested ground
    float heat = 50;                    // 0..100; hotter = more battles
    std::int64_t started = 0;
    std::int64_t ended = 0;             // 0 while running
    int battles = 0;
    int deadAttacker = 0, deadDefender = 0;
    std::string outcome;
    bool running() const { return ended == 0; }
};

}  // namespace gb
