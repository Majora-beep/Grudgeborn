#pragma once
// The seam between a game and the living-world simulation.
//
// The game layer (plugin/) only ever talks to a Simulation, and the simulation
// only ever reaches the game through a GameApi. That keeps two things
// swappable without touching the Skyrim code:
//
//   * NativeSimulation (World, this repo's C++ core), and
//   * any other backend, e.g. a simulation written in another language and
//     hosted through its runtime.
//
// Everything crossing the seam is plain data: ids, strings, enums. No Skyrim
// types, no game pointers.
#include "gb/reputation.h"
#include "gb/alife.h"
#include "gb/carts.h"
#include "gb/minds.h"
#include "gb/feuds.h"
#include "gb/checkpoint.h"
#include "gb/alignment.h"
#include "gb/defeat.h"
#include "gb/gear.h"
#include "gb/levels.h"
#include "gb/renown.h"
#include "gb/taunts.h"
#include "gb/jobs.h"
#include "gb/kidnap.h"
#include "gb/plan.h"
#include "gb/nightcrimes.h"
#include "gb/intel.h"
#include "gb/planned.h"
#include "gb/notices.h"
#include "gb/raids.h"
#include "gb/hunts.h"
#include "gb/townsfolk.h"
#include "gb/membership.h"
#include "gb/story.h"
#include "gb/types.h"
#include "gb/ui.h"
#include "gb/witness.h"
#include "gb/vampire.h"
#include "gb/planned.h"
#include "gb/xray.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace gb {

struct WorldData;
struct WorldSettings;

// ---- game -> simulation ------------------------------------------------------

// The game identifies people by its own reference ids; the simulation by PersonId.
struct ActorInfo {
    std::uint32_t gameRef = 0;
    std::uint32_t gameBase = 0;
    std::string gameName;             // what the game calls him ("Bandit Marauder"; with a naming mod, "Kharc")
    std::vector<std::string> factions;  // the game's faction keys he is in
    Race race = Race::Nord;
    bool female = false;
    bool unique = false;              // a named game NPC: never renamed or given a story
    std::string hold;
    bool modAdded = false;            // his own record comes from a mod, not the game: never one of the game's leaders, whatever his name
    std::vector<std::string> ways;    // what else his factions say of him: a bandit, an innkeeper (MindData villains and jobs)
    std::string role;                 // what his kind is called, whatever name he goes by ("Reaver Marauder")
};

// One of the player's followers, as the game describes him.
struct FollowerInfo {
    std::uint32_t gameRef = 0;        // 0 = no follower involved
    std::uint32_t gameBase = 0;
    std::string name;
    bool female = false;
    std::string where;                // FollowerStatus: where he was left (a town or hold)
};

struct GameEvent {
    enum class Kind : std::uint8_t {
        Met,          // player greeted / talked to / first noticed an actor
        Offense,      // player wronged an actor (offense field)
        Killed,       // actor died (byPlayer says who)
        Downed,       // actor went down but lived (bleedout); spine = crippling hit
        PlayerJailed, PlayerSpared,
        QuestStage,   // a quest reached a stage (quest, stage); no actor
        Rescue,         // someone was saved from an attacker: actor = rescuer, other = rescued, third = attacker (see flags)
        SparedPlayer,   // an honourable enemy (actor) spared the beaten player
        Defeated,       // a man who goes down (Simulation::goesDown) went down at the player's hand
        MercyResolved,  // ...and the player decided: mercy holds what he did (killed, healed, robbed, kicked)
        FollowerStatus,  // a follower joined (with = true) or was dismissed (follower); no actor
        FollowerHurt,    // actor hit or beat down (downed) the follower
        Witnessed,       // actor saw the player commit `crime` at `place` (hold in ctx)
        Intimidated,     // the player intimidated actor (Speech)
        Bribed,          // the player bribed actor
        GoodDeed,        // `deed` at `place`; actor = the one helped (optional: gameRef 0)
        Kindness,        // offense = Drink / Coin / Gift to actor at `place`
        MainQuest,       // the main quest is at `quest` (stage, with = completed); no actor
        PlayerLockpick, PlayerUnlocked, PlayerOpened, PlayerLooted, PlayerCourting,  // locks and containers (the Powers' event triggers); no actor
        Shot,         // the X-ray of a hit by the player or a follower (shot); actor = the one hit
        LocationCleared,  // a Location's cleared flag came on (location = editor ID); no actor
        // What happened to a body after the kill (witness.h); actor = the corpse.
        CorpseLooted,   // the player took from it (ammo: arrows or bolts from the wound)
        CorpsePlanted,  // the player left `item` on it or beside it (itemKeywords)
        CorpseMoved,    // dragged away from where it fell
        CorpseGone,     // ash, eaten, disintegrated, deleted
        BeastSeen,        // actor turned into his beast (werewolf, werebear) where the player could see (hold in ctx)
        Talked,           // the player opened a conversation with actor (his outfit is known now: world_discovery.cpp)
    };
    Kind kind;
    ActorInfo actor;
    Offense offense = Offense::Insult;
    bool byPlayer = false;
    bool spine = false;
    OffenseContext ctx;
    std::string quest;                // QuestStage: quest editor ID
    int stage = 0;
    MercyReport mercy;                // MercyResolved
    // Rescue: who saved whom from whom. The player has no ActorInfo, so these flags stand in for him.
    ActorInfo other, third;
    bool rescuerIsPlayer = false, rescuedIsPlayer = false, attackerKnown = true, lifeSaved = false;
    bool witnessed = false;           // Rescue: others saw it (word spreads)
    // Offense / Killed done by a follower (follower.gameRef != 0); alsoPlayer = the player joined in (shared blame).
    // FollowerStatus / FollowerHurt: the follower concerned.
    FollowerInfo follower;
    bool alsoPlayer = false;
    bool with = false;                // FollowerStatus
    bool downed = false;              // FollowerHurt; GoodDeed: he lies beaten at the player's mercy
    Crime crime = Crime::Assault;     // Witnessed
    Deed deed = Deed::Rescue;         // GoodDeed
    std::string place;                // town, or hold outside towns
    std::string campName;             // GoodDeed CampCleared: the location cleared
    int worth = 0;                    // ...and what it is worth to his name (0: a camp's usual)
    bool questKill = false;           // Killed: a dragon the main quest counts itself, or one of its own
    xray::Entry shot;                 // Shot: measured and described by the game layer (gb/xray.h)
    std::string outfitKey;            // QuestStage: only this outfit's rule (its condition held in game); empty = every outfit's
    std::string location;             // LocationCleared: Location editor ID
    // Killed: the game's look at the kill (witness.h). sightScanned = false: the world knows at once, as before.
    struct Onlooker {
        ActorInfo who;
        float metres = 0;
        bool sawKill = true;          // false: saw the player near, not the blow
        bool masked = false;          // the player wore a mask or a hood: only one who knows him well sees through it
        bool sawFace = true;          // false: a figure (hooded, masked, dark, invisible)
    };
    bool sightScanned = false;
    std::vector<Onlooker> seenBy;
    std::vector<std::string> killerWore, killerWoreKeywords;  // the killer's armour ("Plugin.esm:LocalId") and its keywords
    KillClues clues;
    // CorpseLooted / CorpsePlanted
    bool ammo = false;
    std::string item;                 // "Plugin.esm:LocalId"
    std::vector<std::string> itemKeywords;
    bool soulTrapped = false, burned = false;  // Killed: a sure death (his soul in the player's gem; fire did it)
};

// How a place sees the player (for logs now, the map/UI later).
struct PlaceStanding {
    std::string place;
    float renown = 0, infamy = 0, fear = 0;
    std::string word;                 // "admired", "feared"...
};

struct PlayerState {
    std::string hold;
    bool inTown = false;
    bool inQuestScene = false;
    bool night = false;
    float speed = 0;
    float health = 1;                 // 0..1
    bool inCombat = false;
    bool inDialogue = false;
    bool outdoors = true;
    bool undeadNear = false;          // hostile undead within ~25 m
    std::string hall;                 // town of the Hall of the Dead the player stands in ("" = none): funerals
    int inn = -1;                     // the inn (gb/inns.h kInns) the player stands in, -1 = none: men keep their evenings there
    std::string bound;                // hold of his tracked quest's target ("" = unknown): informants may learn it
};

// The broadsheet on sale where the player is (news.h): for the broadsheet page, and the game's book reader without it.
struct BroadsheetInfo {
    std::string paper;                // key ("bellman")
    std::string name;                 // "The Eastmarch Bellman"
    int number = 0;
    int price = 0;                    // septims
    bool owned = false;               // bought already: reading again is free
    std::string edition;              // "No. 1347. Middas, 19th of Last Seed, 4E 201. Five septims."
    std::string pageJson;             // the issue for the broadsheet page (news.h issueJson)
    std::string bookText;             // Skyrim book markup (the reader without Magelight UI)
    std::string plainText;            // for the log
};

// One paper in a courier's bundle: the last few of every paper in Skyrim, sold for their price like the new one.
struct BackIssue {
    std::string paper, name;          // key, "The Eastmarch Bellman"
    int number = 0;
    int price = 0;
    bool owned = false;
    std::string date;                 // "Middas, 19th of Last Seed, 4E 201"
    std::string lead;                 // its first headline
};

// ---- simulation -> game ------------------------------------------------------

struct SpawnRequest {
    std::uint32_t requestId = 0;
    PersonId person = kNoPerson;
    std::uint32_t gameBase = 0;       // 0 = let the game pick a fitting actor for outfit/race
    std::string outfitKey;
    Race race = Race::Nord;
    bool female = false;
    std::string displayName;
    Hate hate = Hate::None;
    bool hostile = false;
    bool ally = false;                // on the player's side (a debtor coming to his aid)
    std::uint32_t existingRef = 0;    // ally already in the world: bring that actor, don't make another
    bool aid = false;                 // a patrol joining the player's fight: fights his attackers, never a follower
    std::uint32_t injuries = 0;       // Injury flags (limp: slower; maimed hand: worse with weapons; one eye: worse with a bow)
    int might = 0;                    // strength steps: health and skills up or down
    std::uint32_t targetRef = 0;      // he came for this follower: attack him (0 = the player, as usual)
    std::uint32_t avengerRef = 0;     // a follower who wants him dead: that follower goes for him on sight
    // His patron Power's help in this fight (empty = none): cast at once / when the player has him nearly beaten.
    // Actions: heal | restore:<AV> | spell:<SpellEditorID>[@player|@enemies]; the texts are shown when they happen.
    std::string blessing, blessingText;
    std::string rescue, rescueText;
    bool outlaw = false;              // camps.json "outlaws": the game keeps him out of every crime faction (no bounty)
    std::string role;                 // "" encounter, "guard" at a strongbox, "caravan" rider, "planned" (a planned event's actor), "body"
    std::uint32_t planned = 0;        // role "planned": the PlannedEvent he is part of (gb/planned.h)
    bool titleCard = false;           // a nemesis leading an encounter: the game shows his title card when he comes into view
    // His kit (world_kit.cpp), equipped by the game: a weapon of his style from the vanilla leveled lists unless he
    // already carries one of that kind, or his heirloom (resolved from the vanilla enchanted lists the first time, then
    // the same form; the game reports it back with Simulation::heirloomResolved).
    Style style = Style::Unset;
    Arm arm = Arm::None;
    std::string heirloomName;         // "" = none (or lost)
    std::uint32_t heirloomForm = 0;   // 0 = not resolved yet
    // Vampire hunger (world_vampires.cpp): show him as a vampire (a turned man: the vampire twin of his race, VampireFaction);
    // cast the vampire's own invisibility on him (a feeder slipping into a home); lay him out dead (a drained body).
    bool vampire = false;
    bool invisible = false;
    bool corpse = false;
    Loadout gear;                     // what he wears (gb/gear.h); tier -1 = as the game made him
    // His skills and level (gb/levels.h): what he gained since the world began, added to the actor the game makes.
    // The game reports what it dressed him in (Simulation::equipmentSeen) so the right skills train.
    Growth growth;
    std::string horse;                // his own horse: editor ID of a vanilla saddled horse ("" = on foot)
    // A joint crew (allied outfits riding together): the game factions of the other outfits in it. The game puts him in
    // them too, so the crew doesn't turn on itself. Empty for a crew of one outfit.
    std::vector<std::string> bandFactions;
    // faction-politics: a planned scene's actor
    std::string baseForm;             // "Skyrim.esm:1065F0": the base to place when gameBase is 0 ("" = by outfit/race)
    std::string scene;                // the scene's direction (PlannedScene::direction), "" = not a politics scene
    int side = 0;                     // its side there: 0 doers, 1 those it falls on, 2 the law, 3 captives
    std::string sceneRole;            // "courier", "headsman", "bard"...
    // faction-hunts (gb/hunts.h): `side` above is also a hunt's (0 the doers, 1 their prey, 2 bystanders and bodies), `corpse`
    // lays a body out; and an actor base or leveled list by editor ID instead of his own (a beast form, a hagraven), and a
    // spell he carries (a Briarheart's heart).
    std::string baseEditorId;
    std::string ability;
    // Recruitment (world_recruit.cpp): he changed outfits since the game knew him, or carries a blood.
    std::vector<std::string> joinFactions;   // game factions of his new outfit (or a bandit's) to put him in
    std::vector<std::string> leaveFactions;  // ...and of the old one to take him out of
    std::string look;                 // BGSOutfit editor ID: his new outfit's look ("" = keep his own)
    std::string blood;                // "werewolf" | "werebear": can turn in a fight; "vampire": his race's vampire form
    std::vector<std::string> traits;  // combat traits (World::combatTraits keys), applied by the game (plugin/src/traits.cpp)
    SecondWind secondWind;            // his rally when half beaten (World::secondWind; plugin/src/secondwind.cpp)
};

// How someone the sim sends reaches the player (GameApi::approach). The game never places him in the loaded area:
// he starts out of sight, on the side he comes from, and walks or rides in.
struct Approach {
    std::uint32_t journey = 0;        // the sim's journey (0: none, e.g. an urgent call)
    std::string fromHold;             // where he set out ("" unknown)
    std::string fromLocation;         // his camp's Location editor ID, when he set out from a camp in the player's hold
    float bearing = 0;                // radians clockwise from north (Skyrim's heading): the side he comes from
    bool bearingKnown = false;
    bool lead = false;                // the one the party follows
    bool urgent = false;              // already close (a debtor present, a patrol joining a fight): nearest way in
    bool ambush = false;              // he lay in wait: start him ahead of the player on his road, not behind
    float hoursOnRoad = 0;            // how long the sim's journey took (logs)
};

// Someone on the road to the player, for the UI and logs.
struct JourneyView {
    std::uint32_t id = 0;
    std::string who, why, fromHold, toHold;
    bool mounted = false, ally = false, waiting = false;
    std::string mode;                 // "chase", "track", "investigate", "ambush", "known"
    std::int64_t setOut = 0, arrives = 0, givesUp = 0;
    int people = 0;
};


// A Power stepping in (the Psijics, a Daedric Prince, a Divine). action: heal | restore:<AV> | drain:<AV> |
// spell:<SpellEditorID>[@enemies] | weather:<WeatherEditorID> | gold:<+n|-n> | item:<EditorID>:<n> | spawn:<EditorID>:<n>
struct Intervention {
    std::string power;                // outfit key ("prince_hircine")
    std::string action;
    std::string text;                 // already shown through the chronicle
};

// ---- letters (both ways) -----------------------------------------------------

// One letter as the game's letters menu shows it.
struct LetterView {
    std::uint32_t id = 0;
    std::string kind;                 // "Peace offer", "Reply", "News"...
    bool fromPlayer = false;
    std::string correspondent;        // the other party's name ("the courier" for returned letters)
    std::string subject, body;
    int gold = 0;
    std::string sentOn;               // date
    std::string status;               // player letters: "on the road", "delivered", "answered: accepted"...
    bool read = false;
    // The writer's hand, for the menu: empty for the player's own letters and the courier's. The page picks a
    // handwriting from the race and varies it per writer (seed); dim wits and drink make it messier.
    std::string handRace;
    std::uint32_t handSeed = 0;
    float handWits = 0;               // -1..1
    bool handDrunk = false;
    // The outfit whose stamp the letter may carry: a summons, or anything its officers write (Lieutenant and up).
    // The page decides which outfits have a stamp; a soldier's own letters carry none.
    std::string sealOutfit, sealName;
};

// Someone the player could write to.
struct Correspondent {
    std::uint32_t person = 0;
    std::string name, outfit, hold;
    std::string standing;             // "nemesis (Vengeful)", "pen pal", "acquaintance"
};

// ---- alliances (world_alliances.cpp) --------------------------------------------

// One alliance as the menu shows it. Secret pacts stay out until they come to light.
struct AllianceView {
    std::string a, b;                 // outfit keys
    std::string aName, bName;
    std::string tier;                 // "pact" (uneasy) | "alliance" | "sworn"
    std::string origin;               // "envoys", "common enemy", "shared defeat", "the player", "champion", "lore"
    std::string bound;                // "bound by hunting vampires", "against the Stormcloaks", "against you", ""
    std::string since;                // date it was made
    int days = 0;                     // how long it has held
    float trust = 0;                  // 0..100
    float strength = 0;               // 0..100: how firmly it holds now (incidents' strain already taken off)
    bool uneasy = false;              // easily broken, and may turn them on each other
    bool againstPlayer = false;
};

// One outfit's friends and foes, for the factions tab.
struct FactionTies {
    std::vector<std::string> allies;  // "the Vigilants of Stendarr (sworn, bound by hunting vampires)"
    std::vector<std::string> rivals;  // "the Volkihar Clan (at war)", "the vampire covens (blood feud)"
    std::vector<std::string> broken;  // "the Silver Hand (betrayal)": alliances that ended lately
};

// The player paid one outfit to break with another (Simulation::turnAlly).
struct TurnAllyResult {
    bool broke = false;
    int refund = 0;                   // gold the courier brings back
    std::string text;
};

// ---- camps (world_camps.cpp) ---------------------------------------------------

// What the game layer needs to know about one camp.
struct CampView {
    int index = -1;
    std::string name, hold, location, form, strongbox;  // location: editor ID; form/strongbox: "Plugin.esm:01916F"
    std::string holderKey;            // "" = empty
    std::string holderName;           // "the Forsworn" (the menu)
    bool lastStand = false;           // the holder is in its last stand: this is all it has left
    bool outlaw = false;              // held by an outlaw outfit
    bool dweller = false;             // held by an outfit that keeps to the dark (the Falmer)
    std::string dark;                 // "hive", "ruin" or "" (the surface)
    std::string gateQuest, gateForm;  // closed until this quest is done ("" = open): no one is taken there, nothing placed
    int gateStage = 0;
    bool hostile = false;             // the holder hates the player (Wanted+) or a nemesis of theirs is on that ground
    bool treasury = false, supplies = false, suppliesBurned = false;
    int treasuryCoin = 0;             // septims its strongbox should hold
    int stocked = 0;                  // septims the game put there and are still in it
    std::uint32_t strongboxRef = 0;
    std::int8_t gameCleared = -1;
};

// What the player did at a camp, reported by the game.
struct CampEvent {
    enum class Kind : std::uint8_t {
        Seen,              // first look at the location's cleared flag (cleared)
        Cleared,           // the location's cleared flag went on (byPlayer: the player was there)
        Reset,             // the game's respawn turned it off again
        Taken,             // the player left nobody standing at the base of an outfit in its last stand, where no flag ever goes on
        CoinStocked,       // amount septims put in the strongbox (ref); 0 = taken out again (treasury moved)
        CoinTaken,         // the player took amount septims from the strongbox
        SuppliesDestroyed, // share (0..1) of the supply cache burned, emptied or its horses killed
        CaravanRaided,     // caravan id: its riders dead or its cargo taken
    };
    Kind kind = Kind::Seen;
    int camp = -1;
    int amount = 0;
    float share = 0;
    std::uint32_t ref = 0;
    std::uint32_t caravan = 0;
    bool cleared = false;
    bool byPlayer = true;
};

// A cart put on its road near the player (gb/carts.h): what is on it and who walks beside it.
struct CaravanEncounter {
    std::uint32_t caravan = 0;
    std::string outfitKey, name, from, to, goods;  // name: the outfit's; goods: "grain and vegetables"
    bool trade = false;
    bool outlaw = false, hostile = false;
    int coin = 0;
    std::vector<ItemCount> items;       // in the chest
    std::vector<GraphPoint> trail;      // the road behind it, oldest first, ending where its horse stands
    std::vector<SpawnRequest> riders;   // answer each via Simulation::onSpawned
};

// A search party the game may put in the world: real men walking to the body (never placed in view).
struct SearchParty {
    std::uint32_t caseId = 0;
    std::uint32_t bodyRef = 0;        // the corpse
    std::string outfitKey, victimName, hold;
    std::int64_t foundAt = 0;         // game hour the sim has them reach it
    std::vector<SpawnRequest> men;    // answer each via Simulation::onSpawned
};

// Who a loaded actor is, for his portrait (Phantasm): a new portrait is taken when tier, outfit or scars change.
struct PortraitKey {
    std::uint32_t person = 0;  // PersonId
    std::uint8_t tier = 255;
    std::uint32_t outfit = 0;
    std::uint32_t scars = 0;
    bool met = false;          // he has met the player (an encounter, a fight): the player has seen him
};

// What a backend may ask of the game. The plugin implements this.
class GameApi {
public:
    virtual ~GameApi() = default;
    virtual void notify(const std::string& text) = 0;                       // top-left message
    // A line with a loudness (gb/ui.h): the game layer rate-limits and filters by the player's settings. The default
    // keeps a GameApi without a UI working: everything but Minor goes to notify.
    virtual void notice(const std::string& text, Notice level) {
        if (level != Notice::Minor) notify(text);
    }
    // THE entry point for anything worth telling the player (gb/notices.h): a category key from data/notices.json,
    // the text, and optionally the man it is about (his page opens from the history). The game layer applies the
    // catalogue, the player's settings and the queue rules. The default keeps a GameApi without a UI working.
    virtual void notice(const NoticeMsg& m) { notice(m.text, m.level.value_or(Notice::Normal)); }
    virtual void setDisplayName(std::uint32_t gameRef, const std::string& name) = 0;
    // The name another mod already gave him ("" = none): a stranger who becomes someone here keeps it.
    virtual std::string nameGiven(std::uint32_t) { return {}; }
    // One of the game's named people: the name it shows for him and his relationship with the player (nullopt = not found,
    // or the reference is somebody else's by now). A naming mod may hide a name until the player has been introduced.
    virtual std::optional<MindNow> mindNow(std::uint32_t gameRef, std::uint32_t gameBase) { (void)gameRef, (void)gameBase; return std::nullopt; }
    virtual void spawnNear(const SpawnRequest& req, float minDist, float maxDist) = 0;  // async; answer via Simulation::onSpawned
    // Someone coming for (or to) the player: started out of sight and brought in on foot or horseback (async; answer
    // via Simulation::onSpawned). Everyone the sim sends goes through here. A game without travel may fall back to
    // placing him, which is what this default does.
    virtual void approach(const SpawnRequest& req, const Approach& how) { (void)how; spawnNear(req, 60.0f, 110.0f); }
    virtual void log(const std::string& line) = 0;
    virtual void giveGold(int amount) = 0;                                  // a debtor's gift or the price of a room: into the purse
    virtual void courierGold(int amount) { giveGold(amount); }              // gold sent back by letter: the courier brings it
    virtual void addBounty(const std::string& hold, int gold, bool violent) { (void)hold, (void)gold, (void)violent; }  // a witness reported a crime
    virtual void intervene(const Intervention&) {}                           // a Power acts; default: nothing
    virtual void xrayLogged(const std::string& text) { (void)text; }    // a new X-ray log entry, readable
    // A game global by editor ID (wipe-out aftermath: DLC1VQMinLevelVampireAttacks once Volkihar is gone). Optional.
    virtual std::string fortHeldBy(const std::string& form) { (void)form; return {}; }  // gb/jobs.h JobHooks::fortHeld
    virtual bool locationCleared(const std::string& form) { (void)form; return false; }  // "Plugin.esp|00ABCD" of a Location: empty now
    virtual void setGlobal(const std::string& editorId, float value) { (void)editorId; (void)value; }
    // Put things the player lost into this reference's inventory (a robber who was spawned again, a robber's corpse).
    virtual void giveItems(std::uint32_t gameRef, const std::vector<HeldItem>& items) { (void)gameRef, (void)items; }
};

// What the game may ask of a backend. NativeSimulation implements this over World.
class Simulation {
public:
    virtual ~Simulation() = default;
    virtual const char* backendName() const = 0;

    // lifetime
    virtual void newWorld(std::uint64_t seed, std::int64_t nowHour) = 0;
    virtual bool load(const std::string& blob, std::string* error) = 0;   // from the save
    virtual std::string save() const = 0;

    // time and events
    virtual void advanceTo(std::int64_t nowHour) = 0;
    virtual void handle(const GameEvent& ev) = 0;
    virtual void tickPlayer(const PlayerState& st, float dtHours) = 0;    // tension, encounters
    virtual void onSpawned(std::uint32_t requestId, std::uint32_t gameRef) = 0;
    // The game's own officers (outfits.json "loreRanks"): the living ones whose reference the game layer checks, and
    // the one it found dead there (killed in a quest, or before the mod was installed).
    struct LoreRef { std::uint32_t person = 0; std::string plugin; std::uint32_t ref = 0; };
    virtual std::vector<LoreRef> loreRefs() const { return {}; }
    virtual void loreDead(std::uint32_t person) { (void)person; }
    // The game dressed one of ours (spawned, or his body loaded in): his armour, shield, weapon and spells (gb/levels.h).
    virtual void equipmentSeen(std::uint32_t gameRef, const EquipSeen& seen) { (void)gameRef; (void)seen; }
    // His actor's real level and skills, before anything of ours (growth, might, injuries, traits) is added: they become
    // where he started, with what he gained in the world kept on top (gb/levels.h). person 0: look him up by gameRef.
    virtual void actorStatsSeen(std::uint32_t person, std::uint32_t gameRef, const ActorStats& s) { (void)person, (void)gameRef, (void)s; }
    // Beheadings and lost limbs (World::bodySevered): the fresh bodies the game should look at, and what it found
    // missing on one (LostPart flags).
    virtual std::vector<std::uint32_t> bodiesToCheck() const { return {}; }
    // Everyone alive with a body in the game, and the name he goes by here.
    virtual std::vector<std::pair<std::uint32_t, std::string>> namedRefs() const { return {}; }
    virtual void bodySevered(std::uint32_t gameRef, std::uint32_t lost) { (void)gameRef, (void)lost; }
    // The game resolved a man's heirloom ("burns", "freezes"...): he carries that form from now on.
    virtual void heirloomResolved(std::uint32_t person, std::uint32_t form, const std::string& effect) { (void)person, (void)form, (void)effect; }

    // queries the game needs
    // letters (defaults: a backend without letters)
    // The player hands a letter to a courier where he stands; gold is already out of his purse. false + why if refused.
    virtual bool sendLetter(const std::string& kind, std::uint32_t person, int gold, const std::string& fromHold, std::string* why) {
        (void)kind, (void)person, (void)gold, (void)fromHold;
        if (why) *why = "this backend has no couriers";
        return false;
    }
    // A courier found the player: newly handed-over letters (returned gold goes through GameApi::courierGold).
    virtual std::vector<LetterView> collectMail() { return {}; }
    virtual int mailWaiting() const { return 0; }
    virtual std::vector<LetterView> letters() const { return {}; }      // newest first
    virtual std::vector<Correspondent> correspondents() const { return {}; }
    virtual std::string courierEstimate(std::uint32_t person, const std::string& fromHold) const { (void)person, (void)fromHold; return {}; }
    virtual void markLetterRead(std::uint32_t id) { (void)id; }
    virtual void setPlayerName(const std::string& name) { (void)name; }

    // queries the game UI needs
    virtual std::optional<std::string> nameFor(std::uint32_t gameRef) const = 0;
    // Beaten, does he drop to his knees instead of dying? (rare: World::goesDown). The game snapshots grudgeOf and
    // knows() when a fight begins, and keeps a DownGate built from downRules for the global limits.
    virtual bool goesDown(std::uint32_t gameRef, const DownContext& c) const = 0;
    // Activate by a badly hurt enemy: does he give up? (nullopt: not one to ask, or not hurt enough: World::demandYield)
    virtual std::optional<YieldAnswer> demandYield(std::uint32_t gameRef, const YieldAsk& c) const = 0;
    virtual std::optional<float> grudgeOf(std::uint32_t gameRef) const = 0;
    virtual bool isNemesis(std::uint32_t gameRef) const = 0;
    virtual DownRules downRules() const = 0;
    virtual std::optional<std::string> downedLine(std::uint32_t gameRef, int kick) const = 0;  // what he says down there
    // An inn, an arrest, a fight being lost: does anyone owe the player enough to step in? The game carries out the
    // answer (clears the bounty, heals the player...); gold, if any, is already given through GameApi::giveGold.
    virtual std::optional<RepayAction> moment(const MomentInfo& m) = 0;
    // The player in town (m.kind Town, m.nearby): a false accusation, if a coward who hates him is there. The game adds
    // the bounty to the hold's crime faction.
    virtual std::optional<FalseAccusation> townSighting(const MomentInfo& m) = 0;
    // Standing the player has earned with the actor's outfit, and with a hold's own outfits.
    virtual StandingPerks perksFor(const ActorInfo& a) const = 0;
    virtual StandingPerks holdPerks(const std::string& hold) const = 0;
    // Loans (hooks; no game UI yet): borrow from an actor (gold given via GameApi::giveGold), pay coin toward what the
    // player owes him or his outfit. Return the septims lent / used.
    // Patrol aid: does this patrolman join the player's fight against this attacker? (World::aid)
    virtual AidVerdict aidFor(const ActorInfo& helper, const ActorInfo& attacker, const AidFacts& f) const = 0;
    virtual bool isOfficer(std::uint32_t gameRef) const = 0;           // leader, captain or lieutenant
    virtual void patrolHelped(const PatrolReport& r) = 0;              // the fight is over
    // Fighting on a road: rarely the sim sends a patrol (spawned with SpawnRequest::aid). True if one comes.
    virtual bool patrolCall(const ActorInfo& attacker, const AidFacts& f, bool onRoad) = 0;
    // Turncoats: a known man of a helping patrol who hates the player may attack him (asked once per fight).
    virtual bool turnsOnPlayer(std::uint32_t gameRef, const TurnFacts& f) = 0;
    virtual bool turncoat(std::uint32_t gameRef, const std::string& hold) = 0;  // true: his comrades subdue him
    virtual bool turncoatSurvived(std::uint32_t gameRef) = 0;                   // true: a nemesis now
    virtual int borrow(std::uint32_t lenderRef, int gold) = 0;
    virtual int payDebt(std::uint32_t creditorRef, int gold) = 0;
    virtual std::string summary() const = 0;                             // one-paragraph state for logs/console
    virtual std::vector<PlaceStanding> standings() const { return {}; }  // the player's standing per place, best known first
    virtual std::vector<JourneyView> journeys() const { return {}; }     // who is on the road to the player

    // news (news.h): innkeepers' rumours and the broadsheet. Defaults: a backend without news says nothing.
    virtual std::optional<std::string> rumour(const std::string& hold) { (void)hold; return std::nullopt; }
    virtual std::optional<BroadsheetInfo> broadsheet(const std::string& hold) { (void)hold; return std::nullopt; }
    virtual std::vector<BackIssue> backIssues(const std::string& hold) const { (void)hold; return {}; }  // this hold's paper first, each newest first
    virtual std::optional<BroadsheetInfo> issue(const std::string& paper, int number) const { (void)paper; (void)number; return std::nullopt; }
    virtual void broadsheetBought(const std::string& paper, int number) { (void)paper; (void)number; }
    virtual std::vector<BroadsheetInfo> broadsheetsOwned() const { return {}; }  // bought issues still kept, newest first
    virtual std::string xrayText(std::size_t lastN = 0) const { (void)lastN; return {}; }  // the save's X-ray log, readable

    // camps, treasuries, supplies, caravans (a backend without them returns nothing)
    virtual std::vector<CampView> camps() const { return {}; }
    virtual void campEvent(const CampEvent& ev) { (void)ev; }
    // Carts on the roads (gb/carts.h): one that could be put near the player, putting it there, the road under it as it
    // goes, whoever falls on it, and what became of it. attacks: INI bCartAttacks.
    virtual std::optional<CartOffer> cartPoll(const AlifeContext& ctx) { (void)ctx; return std::nullopt; }
    virtual std::optional<CaravanEncounter> cartPlace(std::uint32_t caravan, const CartSpot& at, double hours, bool attacks) { (void)caravan; (void)at; (void)hours; (void)attacks; return std::nullopt; }
    virtual CartStep cartStep(std::uint32_t caravan, const GraphPoint& horse, double hours) { (void)caravan; (void)horse; (void)hours; return {}; }
    virtual std::optional<CartAttack> cartAttack(std::uint32_t caravan) { (void)caravan; return std::nullopt; }
    virtual void cartEvent(const CartEvent& ev) { (void)ev; }
    // Everyone the player meets has a mind (gb/minds.h): who is near him now -> what some of them do about it.
    virtual void maskOff(std::uint32_t gameRef) { (void)gameRef; }  // he sees the face under the mask
    virtual bool mindsOn() const { return false; }
    virtual void mindForget(std::uint32_t gameRef) { (void)gameRef; }  // he was no person at all (a mannequin)
    virtual std::vector<MindAct> mindsTick(const MindScene& scene) { (void)scene; return {}; }
    // Two townsfolk who are to fight this hour, both in the street (gb/feuds.h); and how it went in front of the player.
    virtual std::vector<TownFight> townFights(const std::string& town) { (void)town; return {}; }
    virtual void townFightBegan(std::uint32_t id) { (void)id; }
    virtual void townFightEnded(std::uint32_t id, std::uint32_t winnerRef, bool killed) { (void)id, (void)winnerRef, (void)killed; }
    virtual std::vector<ui::TalkRow> townTalk() const { return {}; }    // the menu: what the towns say, newest first
    virtual const MindGesture* mindGesture(const std::string& key) const { (void)key; return nullptr; }
    virtual std::vector<ui::MetRow> metRows() const { return {}; }       // the menu: who he met, strongest feelings first
    virtual std::vector<CartView> carts(double hours) const { (void)hours; return {}; }
    virtual std::vector<SpawnRequest> campGuards(int camp, int count) { (void)camp; (void)count; return {}; }
    // Checkpoints (gb/checkpoint.h): the manned posts, a guard stopping the player and his answer, what happened there,
    // and who stands it / who raids it (role "checkpoint" / "raider"; answer each via onSpawned).
    virtual std::vector<CheckpointView> checkpoints() const { return {}; }
    virtual CheckpointOffer checkpointStop(std::uint32_t post, const CheckpointFacts& f) { (void)f; CheckpointOffer o; o.post = post; o.options = { CheckpointOption::Pass }; return o; }
    virtual CheckpointOutcome checkpointChoice(std::uint32_t post, CheckpointOption choice, const CheckpointFacts& f) { (void)post, (void)choice, (void)f; CheckpointOutcome o; o.pass = true; return o; }
    virtual void checkpointEvent(const CheckpointEvent& ev) { (void)ev; }
    virtual std::vector<SpawnRequest> checkpointGuards(std::uint32_t post, int count) { (void)post; (void)count; return {}; }
    virtual std::string guardBase(const std::string& outfitKey) const { (void)outfitKey; return {}; }  // a hold's guard, "Skyrim.esm:0ABE18", in the colours of whoever holds it; "" for anyone else
    virtual std::vector<SpawnRequest> checkpointRaiders(std::uint32_t post) { (void)post; return {}; }

    // Grudgeborn's own UI (gb/ui.h): read-only views. A backend without them shows an empty menu.
    virtual std::optional<ui::NameCard> nameCard(std::uint32_t gameRef) const { (void)gameRef; return std::nullopt; }    // aiming at him
    virtual std::optional<ui::TitleCard> titleCard(std::uint32_t gameRef) const { (void)gameRef; return std::nullopt; }  // nemeses only
    // A line for him to say now (gb/taunts.h): hurt, beaten down, dying. "" = none, or not one of ours.
    virtual std::string taunt(std::uint32_t gameRef, TauntMoment m) const { (void)gameRef; (void)m; return {}; }
    virtual std::vector<ui::NemesisRow> nemesisList() const { return {}; }         // worst first; companions' enemies after
    virtual std::optional<ui::PersonPage> personPage(std::uint32_t person) const { (void)person; return std::nullopt; }
    virtual std::vector<ui::FactionRow> factionList() const { return {}; }         // outfits that know the player, hottest first
    virtual std::vector<ui::ChronicleRow> chronicleRows(std::size_t max) const { (void)max; return {}; }  // newest first, holds visited
    virtual std::vector<ui::ChronicleRow> logRows(std::size_t max) const { (void)max; return {}; }  // newest first, everything since arrival
    virtual std::vector<ui::HistoryRow> historyRows() const { return {}; }  // Skyrim's canon history, oldest first
    virtual std::vector<ui::LedgerRow> ledgerRows() const { return {}; }           // debts the player is party to
    virtual std::vector<ui::FollowerRow> followerRows() const { return {}; }
    virtual void wearTitle(const std::string& shown) { (void)shown; }              // "" = none (gb/titles.h)
    virtual bool moraReady() const { return false; }  // Hermaeus Mora's blessing: his title worn, and not used today
    virtual void moraUsed() {}
    virtual ui::PlayerPage playerPage() const { return {}; }
    // the player's defeat (gb/defeat.h). The default backend answers with the real death.
    virtual DefeatPlan playerDefeated(const DefeatContext& ctx) { (void)ctx; return {}; }
    virtual std::optional<Captivity> captivity() const { return std::nullopt; }  // a captive in progress
    virtual void endCaptivity(CaptivityEnd how) { (void)how; }
    // held: what the player tries, and what the game set up (the jailer, the followers left waiting)
    virtual CaptiveResult captiveAct(CaptiveAct act, const CaptiveFacts& facts) { (void)act; (void)facts; return {}; }
    virtual void captivityStaged(std::uint32_t jailerRef, const std::vector<std::uint32_t>& waiting) { (void)jailerRef; (void)waiting; }
    // ended: what the game still has to undo (factions, waiting followers), until captivityAftermathDone
    virtual std::optional<CaptivityAftermath> captivityAftermath() const { return std::nullopt; }
    virtual void captivityAftermathDone() {}
    // robbed or left for dead: the ones the game moved off, kept away from there until `until` (none = nullopt)
    virtual void foesSent(const std::vector<std::uint32_t>& refs, float hoursOut) { (void)refs; (void)hoursOut; }
    virtual std::optional<FoesSent> foesSent() const { return std::nullopt; }
    virtual void foesSentDone() {}

    // the player's renown (gb/renown.h): the plugin's quest poll and Game.QueryStat, whenever it changes and after a load
    virtual void playerRenown(const PlayerRenown& r) { (void)r; }
    // people dragged below to this Location (a Falmer hive) and still alive there
    virtual std::vector<FellowCaptive> captivesAt(const std::string& location) const { (void)location; return {}; }
    // the player cleared that place: they go free
    virtual void freeCaptivesAt(const std::string& location) { (void)location; }

    // night crimes (gb/nightcrimes.h); their planned events go through pollPlanned/plannedEnded/evidenceAt below.
    // A scene's unnamed men (PlannedScene::unnamed) the game places by outfit (nightData spawnBases).
    virtual const NightData* nightData() const { return nullptr; }       // places, busy quests, forms (nightcrimes.json)
    virtual bool risen(std::uint32_t person) const { (void)person; return false; }  // a raised thrall: shown risen
    virtual std::vector<TakenView> takenAt(const std::string& location) const { (void)location; return {}; }
    virtual std::vector<NightPattern> nightPatterns() const { return {}; }
    virtual std::optional<NightView> nightView(std::uint32_t person) const { (void)person; return std::nullopt; }

    // raids between outfits (gb/raids.h). The plugin fills ctx (gb/planned.h PlanContext) every few seconds.
    // A raid whose window is open here goes live: its named raiders (and, if the target was ready, named defenders) come
    // back as SpawnRequests with role "raid:raider" / "raid:defender"; the unnamed the game places by outfit.
    virtual std::optional<RaidStage> pollRaid(const PlanContext& ctx, std::vector<SpawnRequest>* raiders, std::vector<SpawnRequest>* defenders) {
        (void)ctx; (void)raiders; (void)defenders; return std::nullopt;
    }
    virtual void raidEnded(std::uint32_t id, const RaidReport& r) { (void)id; (void)r; }
    // A sign of a raid to come; a Courier sign may come with a rider to place (role "raid:courier").
    virtual std::optional<RaidSign> raidSign(const PlanContext& ctx, std::optional<SpawnRequest>* courier) { (void)ctx; (void)courier; return std::nullopt; }
    virtual void raidCourierKilled(std::uint32_t id) { (void)id; }
    virtual std::vector<std::string> raidNews() { return {}; }                 // word that reached the player
    virtual std::optional<RaidOffer> raidOffer() { return std::nullopt; }        // a target asks for help (once)
    virtual bool raidAct(std::uint32_t id, RaidAct act) { (void)id; (void)act; return false; }
    virtual std::vector<RaidView> raids(bool knownOnly) const { (void)knownOnly; return {}; }  // the menu
    virtual bool raidsOn() const { return false; }
    // The places raids happen at (Location editor ID, "Plugin.esm:local form"), so the game can name where the player is.
    virtual std::vector<std::pair<std::string, std::string>> raidPlaces() const { return {}; }

    // gear (gb/gear.h): what a known person wears when his actor loads in (none: not ours, or no gear to change)
    virtual std::optional<Loadout> loadoutFor(std::uint32_t gameRef) const { (void)gameRef; return std::nullopt; }
    // what the menu shows of a person's gear (by person id)
    virtual std::optional<GearView> gearView(std::uint32_t person) const { (void)person; return std::nullopt; }
    // jobs (data/jobs.json). Defaults do nothing, so other backends need not implement them.
    virtual std::optional<JobView> pollJobOffer(const PlayerState&) { return std::nullopt; }  // an offer to show now, once
    virtual bool answerJob(std::uint32_t, bool) { return false; }        // the player accepted (true) or refused it
    virtual std::vector<JobView> jobs() const { return {}; }             // the player's offered and active jobs
    virtual std::vector<JobWatch> jobWatches() const { return {}; }      // marks and locations to watch for them
    virtual std::vector<JobView> jobJournal() { return {}; }             // the jobs in journal quests, by slot (World::jobJournal)
    virtual std::vector<JobPayout> collectJobPayouts() { return {}; }    // gold and items now owed to the player
    // Work in the papers, and jobs with a course of their own (core/src/world_notices.cpp).
    virtual PostedAnswer takeNotice(std::uint32_t job) { (void)job; return {}; }                  // a notice in a paper, answered
    virtual bool trackJob(std::uint32_t job, bool on) { (void)job, (void)on; return false; }     // in the quest log or not
    virtual std::vector<HuntPack> huntPacks() const { return {}; }
    virtual void packCounted(std::uint32_t job, int left) { (void)job, (void)left; }
    virtual void jobGoods(std::uint32_t job, bool ready) { (void)job, (void)ready; }             // he carries all that was asked for
    struct CaptiveSpawn { std::uint32_t job = 0; bool agent = false; std::string holder; std::uint32_t gameRef = 0; SpawnRequest who; };
    virtual std::vector<CaptiveSpawn> jobCaptives(const std::string& location) { (void)location; return {}; }  // whom to put there now
    virtual std::string escortStruck(std::uint32_t gameRef) { (void)gameRef; return {}; }        // by the player; what to tell him
    virtual std::string creatureForm(const std::string& key) const { (void)key; return {}; }     // CreatureKind -> "Plugin.esp|00ABCD", to draw it
    virtual std::vector<QuestGate> jobGates() const { return {}; }       // quest stages that open or shut job offers

    // action plans (gb/plan.h): the steps of planned events, played by the action layer. Defaults: nothing to play.
    // Planned events with steps to play out where the player is now, as of the step the sim has reached (Live ones
    // included, so the game can pick them up again after a load). The game claims one with actionStart, reports every
    // step (and at least once a game hour while it runs), and ends it with actionEnd; one left without word for two game
    // hours (sleep, wait, fast travel, the player gone) is finished by the sim. Ids are the events' PlannedIds.
    virtual std::vector<ActionView> pollActions(const ActionContext&) { return {}; }
    virtual bool actionStart(std::uint32_t id) { (void)id; return false; }
    virtual void actionSpawned(std::uint32_t id, int actor, std::uint32_t gameRef) { (void)id, (void)actor, (void)gameRef; }
    virtual void actionReport(std::uint32_t id, int step, StepState st, const std::string& note, bool seen) { (void)id, (void)step, (void)st, (void)note, (void)seen; }
    virtual void actionEnd(std::uint32_t id, PlanEnd how) { (void)id, (void)how; }
    virtual std::optional<ActionView> action(std::uint32_t id) const { (void)id; return std::nullopt; }  // its state now
    // Evidence (gb/planned.h) at places of data/actions.json near the player, not yet put in the world.
    virtual std::vector<EvidenceView> evidenceToPlace(const ActionContext&) const { return {}; }
    virtual void evidencePlaced(std::uint32_t evidenceId) { (void)evidenceId; }
    // The test behaviour (INI [Actions] TestVisit=<place key>): a night visit to that place, planned for tonight.
    virtual std::uint32_t planTestVisit(const std::string& placeKey) { (void)placeKey; return 0; }
    // interrogation and leads (gb/intel.h). Defaults do nothing.
    // A man at the player's mercy (downed) who could be made to talk, and pressing him. The result's line is what he says.
    virtual bool interrogable(std::uint32_t gameRef) const { (void)gameRef; return false; }
    virtual std::optional<InterrogationResult> interrogate(std::uint32_t gameRef, const InterrogationContext& ctx) { (void)gameRef, (void)ctx; return std::nullopt; }
    virtual std::vector<LeadView> leads() const { return {}; }          // the journal quests to show, by slot
    // The player is at a lead's place inside its window: the plan's men (or a liar's friends) come through spawnNear.
    virtual void leadReached(std::uint32_t lead) { (void)lead; }
    virtual void leadFightOver(std::uint32_t lead, bool won) { (void)lead, (void)won; }  // all of them dead or gone (won), or he fled
    // planned events (gb/planned.h): every faction behaviour planned at a place and a window. Defaults do nothing.
    // The player is at ctx: a planned event whose window is open here goes live (its actors arrive through
    // GameApi::spawnNear with role "planned"), or a hint of one under way nearby; the game reports the end with
    // plannedEnded. evidenceAt: what was left here by events the player missed (bodies arrive with role "body").
    virtual std::optional<PlannedScene> pollPlanned(const PlanContext&) { return std::nullopt; }
    virtual void plannedEnded(std::uint32_t id, const PlannedReport& r) { (void)id, (void)r; }
    virtual std::vector<Evidence> evidenceAt(const PlanContext&) { return {}; }
    virtual std::vector<PlannedEvent> plannedEvents() const { return {}; }  // upcoming and recent (menu, leads)

    // witnesses and search parties (witness.h). A backend without them: kills are known at once, nobody searches.
    virtual std::vector<SearchParty> searchParties(const std::string& hold) { (void)hold; return {}; }  // on their way to a body there
    virtual void searchPlaced(std::uint32_t caseId) { (void)caseId; }    // the game put them in the world: wait for searchArrived
    // They reached the body (playerAtBody: they found the player there). Returns what the player is told ("" = nothing).
    virtual std::string searchArrived(std::uint32_t caseId, bool playerAtBody) { (void)caseId; (void)playerAtBody; return {}; }

    // portraits (plugin/src/portraits.cpp): who a loaded actor is, and the world's seed to file them under
    virtual std::optional<PortraitKey> portraitKey(std::uint32_t gameRef) const { (void)gameRef; return std::nullopt; }
    // The same for a follower who is nobody else in the world: person is kFollowerFigure | id (gb/follower.h).
    virtual std::optional<PortraitKey> followerKey(std::uint32_t gameRef) const { (void)gameRef; return std::nullopt; }
    // The same for someone on the "People you've met" page who is nobody else in the world: kMindFigure | id (gb/minds.h).
    virtual std::optional<PortraitKey> mindKey(std::uint32_t gameRef) const { (void)gameRef; return std::nullopt; }
    virtual std::uint64_t worldSeed() const { return 0; }
    virtual std::uint32_t gameBaseOf(std::uint32_t person) const { (void)person; return 0; }  // his actor base; 0: never met, dead or unknown
    // What to draw someone from whom the player has never stood before (the menu's figures): one of the game's own by the base
    // or the reference the data knows him by; anyone else by his race, sex, outfit and kit. nullopt: not one of the world's people.
    struct FigureBody {
        std::string base;             // "Skyrim.esm:01327E"
        std::vector<LoreRef> refs;    // or placed references of his: whichever the game has
        std::string outfitKey;        // "" none
        Race race = Race::Nord;
        bool female = false;
        Loadout gear;
    };
    virtual std::optional<FigureBody> figureBody(std::uint32_t person) const { (void)person; return std::nullopt; }
    // One of the world's own people, and dead: the menu shows him with his head bowed. Never a follower or a passing face.
    virtual bool personFallen(std::uint32_t person) const { (void)person; return false; }
    virtual std::uint32_t injuriesOf(std::uint32_t person) const { (void)person; return 0; }  // Injury flags: his marks for life
    virtual std::uint32_t gameRefOf(std::uint32_t person) const { (void)person; return 0; }  // 0: not placed, dead or unknown
    virtual bool personAlive(std::uint32_t person) const { (void)person; return true; }      // unknown: taken as alive
    // alliances between outfits (a backend without them returns nothing)
    virtual std::vector<AllianceView> alliances() const { return {}; }
    virtual FactionTies factionTies(const std::string& outfitKey) const { (void)outfitKey; return {}; }
    // gold is already out of the player's purse; refund comes back to him
    virtual TurnAllyResult turnAlly(const std::string& target, const std::string& ally, int gold) { (void)target, (void)ally; return { false, gold, {} }; }

    // vampire hunger (gb/vampire.h). Defaults do nothing.
    virtual std::vector<VampirePattern> vampirePatterns() const { return {}; }  // the covens' habits (menu, rumours)
    // A turned man the game knows (a met person, now a vampire): the coven's key, to dress him as one. nullopt: not turned.
    virtual std::optional<std::string> turnedCoven(std::uint32_t gameRef) const { (void)gameRef; return std::nullopt; }
    virtual std::optional<BloodView> bloodView(std::uint32_t person) const { (void)person; return std::nullopt; }  // the menu

    // hunts (gb/hunts.h): the moons, the menu, a raised Briarheart met again.
    // The settings changed in the middle of the game (the menu's Settings tab). What a loaded save had stays; the moon's
    // offset, which the plugin sets on its own, is kept.
    virtual void applySettings(const WorldSettings&, const DefeatData&) {}
    virtual void setMoonDayOffset(float days) { (void)days; }            // the game's GameDaysPassed minus the sim's count
    virtual std::optional<HuntView> huntView(std::uint32_t person) const { (void)person; return std::nullopt; }  // the menu
    virtual std::optional<std::string> briarAbility(std::uint32_t gameRef) const { (void)gameRef; return std::nullopt; }  // a raised Briarheart met again
    // townsfolk (gb/townsfolk.h): who is out in the town's streets this hour (the town as people::PlaceOf names it), the
    // game placing one of them, sending one back indoors (or losing him with the cell), and the sandbox radius.
    virtual std::vector<TownPresence> townsfolkOut(const std::string& town) { (void)town; return {}; }
    virtual void townsfolkPlaced(PersonId person, std::uint32_t gameRef) { (void)person, (void)gameRef; }
    virtual std::string townsfolkFace(PersonId person, const std::vector<std::string>& faces) { (void)person, (void)faces; return {}; }  // which of these is his, for good
    virtual bool townsfolkGone(PersonId person) { (void)person; return true; }  // false: he is someone's now, leave him be
    virtual bool townsfolkGoneRef(std::uint32_t gameRef) { (void)gameRef; return true; }  // the same, for a citizen a save kept
    virtual float townsfolkRadius() const { return 900; }
    // reputation (gb/alignment.h): a deed the game saw; how someone answers what he believes of the player; the
    // nature of one of our people (a game NPC's comes from his AI data instead); a hidden killing found out (the victim).
    virtual std::uint32_t alignmentDeed(const std::string& key, const AlignContext& ctx) { (void)key; (void)ctx; return 0; }
    virtual Reaction reactionTo(const Nature& n, RemarkKind kind) { (void)n; (void)kind; return {}; }
    virtual std::optional<Nature> natureOfRef(std::uint32_t gameRef) const { (void)gameRef; return std::nullopt; }
    virtual void alignmentFoundOut(std::uint32_t victimRef, const std::string& hold) { (void)victimRef; (void)hold; }
    virtual bool alignmentOn() const { return false; }
    virtual void playerSeenFighting(const PublicSight&) {}               // he fought or cast before others (what people know of him)
    // recruitment (data/recruitment.json): quests whose stage means a battle won, watched for every new entry into it
    virtual std::vector<std::pair<std::string, int>> warQuests() const { return {}; }
    // the player's memberships (data/membership.json): outfits the game never let him join, their ranks and leaders' jobs
    virtual void playerProfile(const PlayerProfile&) {}                  // race, level, skills, blood, bounty, stats...
    // gameName: a unique NPC the sim knows only by name (the game's own leader: Elenwen, Burguk)
    virtual std::optional<MembershipPrompt> membershipPrompt(std::uint32_t gameRef, const std::string& gameName) { (void)gameRef, (void)gameName; return std::nullopt; }
    virtual JoinAnswer askToJoin(const std::string& key, std::uint32_t recruiterRef) { (void)key, (void)recruiterRef; return {}; }
    virtual bool challengeLeader(const std::string& key) { (void)key; return false; }
    virtual bool leaveMembership(const std::string& key) { (void)key; return false; }
    // The menu's debug page: in without a trial or any rule; every outfit it can put him in (key, name); his reputation moved.
    virtual bool debugJoin(const std::string& key) { (void)key; return false; }
    virtual std::vector<std::pair<std::string, std::string>> joinable() const { return {}; }
    virtual void debugReputation(float delta) { (void)delta; }
    virtual std::vector<MembershipView> memberships() const { return {}; }
    virtual std::vector<MemberFaction> memberFactions() const { return {}; }
    virtual std::vector<std::string> membershipFactionNames() const { return {}; }  // every faction the table can put him in

    // the player's story (gb/story.h): the plugin's poll of data/player_story.json, and the story as the menu shows it
    virtual void storyReport(const StoryReport& r) { (void)r; }
    virtual std::vector<StoryLine> playerStory() const { return {}; }    // oldest first

    // A-Life (gb/alife.h, world_alife.cpp): squads on the road graph, real actors near the player
    virtual bool alifeOn() const { return false; }
    virtual AlifeRules alifeRules() const { return {}; }
    virtual std::vector<SquadOrder> alifePoll(const AlifeContext& ctx) { (void)ctx; return {}; }  // where the player is -> what to place, steer, take away
    virtual void alifeReport(const SquadReport& r) { (void)r; }
    virtual std::vector<RemainsView> alifeRemains(const AlifeContext& ctx) const { (void)ctx; return {}; }  // bodies to lay out here
    virtual void alifeRemainsLaid(std::uint32_t id) { (void)id; }
    // Bandit camps the guards cleared off-screen near the player: their own occupants are to be laid dead (once).
    virtual std::vector<ClearedCampView> alifeClearedCamps(const AlifeContext& ctx) const { (void)ctx; return {}; }
    virtual void alifeCampSettled(const std::string& location) { (void)location; }
    virtual std::vector<SquadView> alifeSquads() const { return {}; }
    virtual std::string squadManName(SquadId squad, int member) const { (void)squad, (void)member; return {}; }  // a squad's man, by his place in it
    virtual bool squadManAlive(std::uint32_t man) const { (void)man; return false; }  // his body is kept for as long as this
    // Met on the road (world_squadmeet.cpp): a man who ran for help, a band after the same work, a fight heard from afar
    virtual std::optional<Messenger> messenger() { return std::nullopt; }
    virtual std::optional<RoadAsk> roadAsk() { return std::nullopt; }
    virtual RoadAnswer roadAnswer(std::uint32_t id, int choice) { (void)id, (void)choice; return {}; }
    virtual std::optional<FarSign> farSign() const { return std::nullopt; }
    virtual std::vector<SmokeView> smokes() const { return {}; }
    // Living among them (world_squadlife.cpp): a find at a ruin's door, and men of the player's own
    virtual std::optional<FindView> findView() const { return std::nullopt; }
    virtual void findTaken(std::uint32_t id) { (void)id; }
    virtual SquadCommand squadCommand() const { return {}; }
    virtual RoadAnswer squadOrder(SquadTask task, const std::string& where) { (void)task, (void)where; return {}; }
    // The squad map and the rankings (world_squadmap.cpp): only what the player's character knows
    virtual std::vector<SquadGround> squadGround() const { return {}; }
    virtual std::vector<SquadMap> squadMaps() const { return {}; }
    virtual Rankings rankings() const { return {}; }
    // the life of the street (gb/street.h, world_street.cpp, world_standoffs.cpp)
    virtual StreetRules streetRules() const { return {}; }
    virtual TownStreet townStreet(const std::string& town) const { (void)town; return {}; }
    virtual StreetAnswer streetAnswer(std::uint32_t ask, int choice) { (void)ask, (void)choice; return {}; }
    virtual StreetAnswer brawlEnded(std::uint32_t id, bool won) { (void)id, (void)won; return {}; }
    virtual std::optional<PyreView> pyreTonight() const { return std::nullopt; }
    virtual std::string pyreLine() { return {}; }
    virtual std::vector<RiteView> ritesAt(const std::string& hallTown) const { (void)hallTown; return {}; }
    virtual std::vector<RiteStep> riteSteps(const RiteView& v, const std::vector<PersonId>& there, bool priest) const { (void)v, (void)there, (void)priest; return {}; }
    virtual std::vector<Hideout> hideouts() const { return {}; }
    virtual std::optional<StandoffView> standoff() const { return std::nullopt; }
    virtual StandoffStep standoffTick(const StandoffNow& n) { (void)n; return {}; }
    virtual StandoffStep standoffAnswer(int choice) { (void)choice; return {}; }
    // kidnappings (gb/kidnap.h, world_kidnap.cpp). Defaults: a backend without them takes nobody.
    virtual std::vector<std::uint32_t> kidnapWatch() const { return {}; }  // followers left behind: the game vets them
    // The game's poll (every few seconds): an order to take one now (answer with kidnapPlaced), or nothing.
    virtual std::optional<KidnapOrder> pollKidnap(const KidnapContext& ctx) { (void)ctx; return std::nullopt; }
    virtual void kidnapPlaced(std::uint32_t id, bool ok) { (void)id, (void)ok; }
    virtual std::optional<KidnapView> kidnapView() const { return std::nullopt; }  // the one running, else the last to end
    virtual KidnapResult kidnapAct(std::uint32_t id, KidnapAct act, const KidnapFacts& f) { (void)id, (void)act, (void)f; return {}; }
    // Bait: the player is (still) at the meeting place. The first time, the captor and his men come (spawnNear, role
    // "kidnap"); after that the sim watches the fight. companions: anyone at his side (a "come alone" letter).
    virtual void kidnapAt(std::uint32_t id, bool present, bool companions) { (void)id, (void)present, (void)companions; }
    virtual void kidnapFollowerDied(std::uint32_t id) { (void)id; }
    virtual bool urgentMail() const { return false; }  // a captor's letter waits: the courier finds the player anywhere
};

std::unique_ptr<Simulation> makeNativeSimulation(GameApi& api, const WorldData& data, const WorldSettings& settings);

}  // namespace gb
