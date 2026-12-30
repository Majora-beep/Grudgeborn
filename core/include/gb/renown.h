#pragma once
// The player's renown and the title of the one who beat him (docs/DESIGN.md, "The Dragonborn-Breaker").
//
// The game reports what the player has done (quest counters and finished quests, gb::PlayerRenown); a victor's fame is
// worth more the more famous the player is. Once the Greybeards have trained him (MQ105) whoever beats him takes the
// title: fear, rage, worship, glory hunters and alliances follow, and the title changes hands when someone beats the
// holder. The numbers and the quest table are data (data/renown.json).
#include "gb/alliance.h"
#include "gb/types.h"

#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <vector>

namespace gb {

// What the game reports of the player (plugin quest poll and Game.QueryStat).
struct PlayerRenown {
    bool dragonborn = false;            // Dragon Rising (MQ104) done: the main quest has named him
    bool greybeards = false;            // The Way of the Voice (MQ105) done: the title's gate
    std::map<std::string, int> stats;   // misc stat name ("Quests Completed") -> count
    std::vector<std::string> questsDone;  // keys of RenownData::quests that are done
    std::vector<std::string> openGates;   // camps of DefeatData::campGates whose quest is done (closed until reported)
    std::vector<std::string> alignQuests; // keys of AlignData::quests whose outcome happened (gb/alignment.h)
    std::vector<std::string> alignMisread;  // ...and of those that did not, though the quest went past their stage: another ending
    std::vector<std::string> factions;    // the player's Skyrim factions that are some outfit's (editor IDs): he joined them
};

// A specific deed with a fame weight. Done when the quest is completed or its current stage is at least `stage`, or
// (deadRef) when that unique actor reference is dead. Every editor ID and stage was checked against the masters.
struct RenownQuest {
    std::string key;                    // unique key in the data ("alduin")
    std::string quest;                  // quest editor ID ("MQ305"); "" with deadRef
    std::string plugin = "Skyrim.esm";  // the master it comes from (skipped when not loaded)
    int stage = 0;                      // 0 = only the quest's completion counts
    bool exact = false;                 // the stage itself must have run: completing the quest another way does not count
    std::uint32_t deadRef = 0;          // local FormID of a unique actor reference in `plugin`
    float weight = 0;
    std::string category;               // biggest, large, medium, story (for the docs and the log)
    std::string what;                   // "slew Alduin"
    std::string hold;                   // whose people think better of him for it ("*" = every hold); "" = none
    float standing = 0;                 // by how much (Standing::renown)
};

struct EpithetTier {
    float fame = 0;                     // the holder's fame from which it applies
    std::string name;
    std::vector<std::string> needs;     // RenownQuest keys the player must have done
};

// Who a titled victor may court, by background. Groups: "outlaw", "shady", "imperial", "stormcloak", "lawful",
// "never". Outlaws court outlaws and the shady; the shady court both; soldiers court their own side and the neutral
// lawful; the neutral lawful court any lawful side; cults court cults of the same or a friendly Prince.
struct ChampionAllianceRules {  // a titled victor courting friends (World::courtAlliance)
    float chancePerDay = 0.12f;         // at full fame, with a strong outfit
    float relationGain = 25;            // what the alliance adds to the relation
    float enemyCool = 10;               // the new friend's enemies cool toward his outfit by this
    float truceDays = 30;               // a truce when the two were at odds
    int menGain = 2;                    // men the ally sends
    float minRelation = -30;            // no alliance below this
    std::map<std::string, std::string> groupOf;   // outfit key -> group
    std::map<std::string, std::string> princeOf;  // cult key -> its Prince
    std::vector<std::pair<std::string, std::string>> friendlyPrinces;
    std::string thalmor = "thalmor";    // Altmer with Thalmor sympathies only, never Talos worshippers
    std::vector<std::string> thalmorSympathy{ "Aldmeri Dominion" };  // life-story words that show it
};

struct RenownData {
    std::string gateDragonbornQuest = "MQ104";
    int gateDragonbornStage = 160;
    std::string gateGreybeardsQuest = "MQ105";
    int gateGreybeardsStage = 160;
    std::string boast = "Bested a wandering sellsword {where}.";  // before the gate: a boast, a little fame, nothing more
    float preGateFame = 2;
    // fame of a win = base x (1 + sum of stat weight x count (capped) + sum of specific quest weights), capped
    float fameBase = 20, fameCap = 400, renownCap = 8;
    std::map<std::string, float> statWeights;
    float statCap = 2.0f;
    std::vector<RenownQuest> quests;
    std::vector<EpithetTier> epithets;
    // spread and fade
    float fadePerDay = 0.04f;           // fame lost each day once his last deed is older than freshDays
    int freshDays = 7;
    float spreadChance = 0.4f;          // a day: word reaches one more hold (by fame)
    // reactions, a day, at full fame (scaled by fame and, for glory hunters and worshippers, the player's renown)
    float fearChance = 0.3f, rageChance = 0.25f, worshipChance = 0.3f, gloryChance = 0.25f, jealousChance = 0.12f;
    float duelDeath = 0.6f;             // the loser of a duel dies; else he lives with a scar
    float rivalLeaderFame = 120;        // past this his own leader sees a rival
    int bandAdmirers = 5;               // admirers who ride with him: a band of his own
    float playerKillFame = 0.5f;        // share of the holder's fame the player takes back by killing him
    float admirerGrudge = 60;           // what his admirers swear when the player kills him
    ChampionAllianceRules alliances;
};

// The title and who holds it.
struct TitleState {
    PersonId holder = kNoPerson;
    std::string epithet;                // the tier he goes by now
    std::string formerEpithet;          // what he was called before; given back when he loses the title
    std::int64_t since = 0, lastDeed = 0;
    int passes = 0;                     // times it changed hands
    std::vector<std::string> knownIn;   // holds that have heard of him
    std::vector<PersonId> admirers;
    bool band = false;                  // his admirers ride with him
    bool leaderRival = false;           // his leader already sees a rival in him
};

// An alliance a titled victor won for his outfit (or for himself).
// A titled victor's alliance is an Alliance (gb/alliance.h) with origin Champion; outfitTied when he leads the outfit.

// Someone the Falmer (a hive outfit) dragged below. Freed with the player, by the player, or dead after a while.
struct HiveCaptive {
    PersonId who = kNoPerson;
    OutfitId captor = kNoOutfit;
    std::string hive, location;         // camp name and Location editor ID
    std::int64_t since = 0;
};

// What other systems may plug in. Unset ones do nothing.
struct RenownHooks {
    std::function<void(float fame)> playerRenown;  // the player took back fame (killed a titled victor)
    std::function<void(OutfitId, PersonId leader, PersonId rival)> powerStruggle;  // a leader sees a rival
    std::function<void(PersonId rescued)> rescued;  // favours ledger: the player freed someone from a hive
};

}  // namespace gb
