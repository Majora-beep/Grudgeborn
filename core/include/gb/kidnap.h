#pragma once
// Kidnappings (docs/DESIGN.md "Kidnappings"): a follower the player left behind (dismissed, at home) is taken by
// someone who hates the player, held at the captor's camp, and the captor writes. Three kinds:
//
//   * Ransom: bandits want gold, scaled to the player's purse. Pay at the drop (their camp's marker), haggle with
//     Speech, storm the camp or sneak the follower out. Some gangs take the gold and ask again.
//   * Bait: a nemesis stronger than the follower writes "come to me within N days", sometimes "come alone". Beat him
//     there and the follower is free; walk away beaten and he grows stronger and keeps the follower longer.
//   * Ultimatum: an outfit hostile to the player wants gold, an item, or one of the camps of an outfit he belongs to.
//     Taking their camp is the other answer.
//
// Missing the deadline is staged, each step a setting: the follower is hurt, then moved or sold on, then (hardcore,
// off by default) killed. A rescued follower is rattled for a few days, closer to the player, and hates the captor.
//
// The sim decides who, when, what is asked and what follows (world_kidnap.cpp, its own random stream so the world's
// draws stay as they were); the game vets the candidates, moves and binds the follower, keeps the journal and asks the
// player (plugin/src/kidnap.cpp). Plain data, no Skyrim types.
#include "gb/types.h"

#include <cstdint>
#include <string>
#include <vector>

namespace gb {

using KidnapId = std::uint32_t;

enum class KidnapKind : std::uint8_t { Ransom, Bait, Ultimatum, Count };
const char* toString(KidnapKind k);

enum class KidnapState : std::uint8_t {
    Taking,    // the game was asked to take him; waiting for KidnapPlaced
    Held,      // held at the captor's place; the letter is on its way or read
    Freed,     // the player cut him loose (stormed, sneaked, won the meeting)
    Released,  // the captor let him go (paid, yielded, the captor gave up)
    Escaped,   // he got away by himself (his captors lost the camp)
    Killed,    // hardcore: the last step of a missed deadline
    Void,      // never happened (the game could not take him) or the follower died some other way
    Count
};
const char* toString(KidnapState s);

// Deed: a job of the captor's own trade done for them (a PlayerJob with no pay, world_jobs.cpp): kill a rival, clear a
// camp, lean on someone. It moves the player's standing as that job would.
enum class DemandKind : std::uint8_t { Gold, Item, Camp, Meet, Deed, Count };
const char* toString(DemandKind d);

// Where a dismissed follower waits, as the game sees it: a home of the player's is far safer than the open road.
enum class Shelter : std::uint8_t { Wilds, Town, Safehouse };

// Settings (INI [Kidnapping]); what only the game uses (distances, the never-take list) is read by the plugin.
struct KidnapRules {
    bool enabled = true;
    bool ransom = true, bait = true, ultimatum = true;  // each kind on or off
    float dailyChance = 0.05f;      // a game day with someone to take and nobody on cooldown: the chance one is taken
    int minDaysPlayed = 7;          // never in the player's first days (GameDaysPassed)
    int cooldownMin = 10, cooldownMax = 20;  // days after one ends before the next can start
    float ransomScale = 1.0f;       // multiplies every ransom and gold demand
    int deadlineDays = 5;           // from the letter reaching the player (bait: this less two, at least two)
    int graceDays = 3;              // each missed step gives this many more days
    bool injure = true;             // first miss: hurt (a debuff until the player rests, once freed)
    bool move = true;               // second miss: moved to another of the captor's places, or sold on
    bool hardcore = false;          // last miss: killed. Off: held until the player comes, with no more deadlines
    float doubleCross = 0.2f;       // bandits who take the ransom and ask again (greedy ones more)
    int rattledDays = 3;            // after a rescue: shaken (lower nerve)
    bool comeAlone = true;          // a nemesis may demand the player come alone
    bool deeds = true;              // an outfit may want a deed done for it instead (a job from its own trade, unpaid)
    float deedDoubleCross = 0.1f;   // the deed done, they ask for gold as well
    float safehouseMult = 0.15f;    // left in one of the player's homes
    float townMult = 0.6f;          // left in a town or city
    float wildsMult = 1.0f;         // left anywhere else
};

// What data/kidnap.json gives: lairs for plain bandits (no outfit holds them), items an ultimatum may ask for, gang
// names and the bandits' game factions.
struct KidnapLair {
    std::string name, hold, location, form;  // Location editor ID; "Plugin.esm:local" form
};
struct KidnapItem {
    std::string form;               // "Skyrim.esm:03AD5B"
    std::string name;               // "a daedra heart"
    int count = 1;
    int value = 0;                  // what it stands for in septims (the demand's weight)
    std::vector<std::string> outfits;  // only these outfits ask for it (empty: any)
    std::vector<std::string> kinds;    // ...or outfits of these kinds ("Cult")
};
struct KidnapData {
    bool loaded = false;
    std::vector<KidnapLair> lairs;
    std::vector<KidnapItem> items;
    std::vector<std::string> gangNames;      // "the Broken Tusk gang"
    std::vector<std::string> banditFactions;  // game factions a captive is put in among plain bandits (BanditFaction)
};

// One follower the game says could be taken now: not with the player, his cell unloaded, the player far away, no
// running story quest needs him, not on the never-take list.
struct KidnapCandidate {
    std::uint32_t gameRef = 0;
    int level = 1;                  // his actor's level (the nemesis must be stronger)
    std::string hold;               // where he is
    Shelter shelter = Shelter::Wilds;
};

// What the game reports each poll (every few seconds; the sim rolls at most once a game day).
struct KidnapContext {
    std::vector<KidnapCandidate> candidates;
    std::vector<int> openCamps;     // camps (World::camps index) the game can take someone into: not sealed by a quest
    int playerGold = 0;
    int playerLevel = 1;
    float daysPlayed = 0;           // GameDaysPassed
    std::string playerHold;
    bool busy = false;              // combat, a scene, a menu: no new kidnapping now
};

// The sim's order: take this follower to this place now. Answer with Simulation::kidnapPlaced.
struct KidnapOrder {
    KidnapId id = 0;
    std::uint32_t followerRef = 0;
    std::string followerName;
    std::string place, location, form, hold;  // Location editor ID / "Plugin.esm:local"
    std::vector<std::string> captorFactions;  // game factions the captive is put in while held (so his captors don't kill him)
    KidnapKind kind = KidnapKind::Ransom;
};

// The kidnapping as the game shows and runs it.
struct KidnapView {
    KidnapId id = 0;
    KidnapKind kind = KidnapKind::Ransom;
    KidnapState state = KidnapState::Held;
    bool active = false;            // Held (or Taking)
    std::uint32_t followerRef = 0;
    std::string followerName;
    bool female = false;
    std::string captor;             // "Ulfgar the Unbroken", "the Broken Tusk gang", "the Thalmor"
    std::uint32_t captorRef = 0;    // the nemesis's actor, when the game placed him (0 = none)
    std::string place, location, form, hold;  // where he is held now
    std::uint32_t placeSerial = 0;  // goes up each time he is moved: the game moves the actor again
    std::vector<std::string> captorFactions;
    DemandKind demand = DemandKind::Gold;
    int gold = 0;                   // Gold
    std::string itemForm, itemName; // Item
    int itemCount = 0;
    std::string yieldCamp;          // Camp: the camp to give up
    std::uint32_t deedJob = 0;      // Deed: the PlayerJob (World::jobViews / jobWatches carry it like any job)
    std::string demandText;         // "500 septims", "the camp at Fort Greymoor", "come to Bleak Falls Barrow"
    bool alone = false;             // Bait: come alone
    bool letterRead = false;        // the letter reached the player: the journal shows it
    std::int64_t deadline = 0;      // world hour; 0 = none (not read yet, or held with no more deadlines)
    std::string deadlineText;       // "by the 14th of Frostfall"
    int stage = 0;                  // deadlines missed so far
    bool injured = false;           // hurt for a missed deadline: weakened until the player rests, once free
    bool haggled = false, doubleCrossed = false;
    bool meeting = false;           // Bait: the player came; the fight is on
    std::string title;              // journal quest name
    std::string objective;          // journal objective text
    std::string outcome;            // ended: what happened, for the journal and a notice
    std::int64_t endedAt = 0;
    int rattledDays = 0;            // ended with him free: shaken for this many days
};

// What the player does about it (Simulation::kidnapAct).
enum class KidnapAct : std::uint8_t {
    Pay,          // the gold (Gold demand) laid at the drop; the game takes it from the purse only if accepted
    Haggle,       // Speech: try to bring the price down (once)
    GiveItem,     // the item left at the drop
    YieldCamp,    // swear to give up the camp asked for
    Free,         // the player cut him loose at the camp
    Count
};
const char* toString(KidnapAct a);

struct KidnapFacts {
    int speech = 15;                // the player's Speech skill (haggling)
    int gold = 0;                   // in his purse
    bool hasItem = false;           // carries the item asked for
    bool sneaking = false;          // Free: unseen, not fighting
    bool fighting = false;          // Free: in combat at the camp, or the camp's men dead around him
};

struct KidnapResult {
    bool ok = false;                // accepted (paid / haggled down / freed)
    std::string text;               // what the player is told
    int goldTaken = 0;              // take this from the purse
    bool itemTaken = false;         // take the item
    bool freed = false;             // let the follower go now
};

// One kidnapping, as the world keeps it (saved under "kidnap" in the world JSON).
struct Kidnapping {
    KidnapId id = 0;
    KidnapKind kind = KidnapKind::Ransom;
    KidnapState state = KidnapState::Taking;
    FollowerId follower = 0;
    std::uint32_t followerRef = 0;
    std::string followerName;
    std::string takenNear;          // where he was when taken (his home, or the hold)
    bool female = false;
    int followerLevel = 1;
    PersonId captor = kNoPerson;    // the nemesis, the bandit chief, or the outfit's leader who writes
    OutfitId outfit = kNoOutfit;    // Ultimatum (and a nemesis's outfit); none for plain bandits
    std::string gang;               // plain bandits: what they call themselves
    // where he is held: a camp of the world (index), or a bandit lair from data/kidnap.json
    int camp = -1;
    std::string place, location, form, hold;
    std::uint32_t placeSerial = 1;
    std::vector<std::string> usedPlaces;  // places he was held at (moving him picks somewhere new)
    // what is asked
    DemandKind demand = DemandKind::Gold;
    int gold = 0;
    std::string itemForm, itemName;
    int itemCount = 0;
    int yieldCamp = -1;             // Camp: World::camps index
    std::uint32_t deedJob = 0;      // Deed: the PlayerJob id (its `kidnap` is this kidnapping's id)
    bool alone = false;
    // the clock
    std::int64_t takenAt = 0;
    std::uint32_t letter = 0;       // LetterId of the latest letter about it
    bool letterRead = false;
    std::int64_t deadline = 0;      // 0: not running (letter unread, or held with no more deadlines)
    int pendingDays = 0;            // days the next letter gives, from when the player reads it (0: no deadline)
    int stage = 0;                  // deadlines missed
    bool injured = false;
    bool moved = false;             // moved or sold on once already
    bool haggled = false, doubleCrossed = false;
    // Bait: the meeting
    bool meeting = false;           // the player is there and the captor was sent
    bool meetingBroken = false;     // he came with company though told to come alone
    int captorDefeatsAtMeeting = 0; // the captor's defeats when the meeting began (a beating counts as a win)
    std::uint32_t captorRef = 0;
    int losses = 0;                 // meetings the player walked away from
    // the end
    std::int64_t endedAt = 0;
    std::string outcome;
};

KidnapData loadKidnapData(const std::string& file);  // kidnap_load.cpp

}  // namespace gb
