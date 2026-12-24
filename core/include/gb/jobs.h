#pragma once
// Jobs: factions hiring each other, ordinary people commissioning them, and work offered to the player.
// The table of who offers and takes what (with the lore reason) is data/jobs.json; the rules are in
// core/src/world_jobs.cpp and core/src/rules_jobs.h.
#include "gb/types.h"

#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace gb {

using JobId = std::uint32_t;

enum class JobTarget : std::uint8_t { None, Person, Outfit, Camp, Place, Treasury, Caravan };
enum class JobEffect : std::uint8_t { Kill, Arrest, Steal, Weaken, Clear, Profit, Intel, Recover, Tribute };
// Kill: the mark dies by the player's hand. Clear: a Location's cleared flag comes on. Meet: the player talks to the mark.
// Deliver: the player hands the mark what he was given to carry. Escort: the player brings someone (a prisoner, a
// traveller) to the destination hold alive. Plant: the player slips the carried item into the mark's pockets.
enum class JobObjective : std::uint8_t { None, Kill, Clear, Meet, Deliver, Escort, Plant };

struct JobType {
    std::string key;                    // "contract"
    std::string name;                   // "contract"
    std::string brief;                  // "kill {target}"
    JobTarget target = JobTarget::None;
    std::vector<std::string> targets;   // filters, see data/jobs.json
    JobEffect effect = JobEffect::Profit;
    JobObjective objective = JobObjective::None;  // None = never offered to the player
    float suits = 0;                    // whose hands they want for it: 1 = only a trusted name, -1 = the more feared the better, 0 = by the employer
    bool outlaw = false;                // a crime: lawful outfits never hire it openly
    bool againstPlayer = false;         // contract_player: the target is the player
    int days = 3;
    int payMin = 100, payMax = 300;
    float difficulty = 0.4f;
    // Player jobs only:
    std::string carry;                  // item (itemForms key) handed to the player to deliver or plant
    std::string carryName;              // "six bottles of Black-Briar mead", for {item}
    int carryCount = 1;
    std::string dest;                   // escort: "seat" (the employer's first hold) | "home" (the escorted man's kin or home)
    std::string bringBack;              // after the objective, an item found to bring back to the giver (itemForms key)
    std::string bringBackName;
};

// Small jobs ordinary people ask of the player, by what they need.
struct PersonalJob {
    std::string type;                   // a job type
    std::string need;                   // kin_away | travel | rival | robbed
    std::string reason;
    std::vector<Temper> tempers;        // only people of these tempers ask it (empty: anyone)
};

// A game quest stage that opens (or shuts) something. exact: one of `stages` exactly (branching quests);
// otherwise any stage at or past the first one.
struct QuestGate {
    std::string quest;
    std::vector<int> stages;
    bool exact = false;
    bool empty() const { return quest.empty() || stages.empty(); }
};

enum class HiresOutlaws : std::uint8_t { Never, Secretly };

// One outfit's place in the job trade (or a kind's defaults).
struct OutfitJobs {
    std::map<std::string, std::string> offers;      // type -> lore reason: work it hires others for
    std::map<std::string, std::string> takes;       // type -> lore reason: work it carries out
    std::map<std::string, std::string> fromPeople;  // type -> how ordinary folk reach them
    std::vector<std::string> neverWith;             // outfit keys or "kind:<kind>"
    std::optional<bool> lawful, outlaw;             // unset: by kind
    HiresOutlaws hiresOutlaws = HiresOutlaws::Never;
    bool isolated = false;                          // deals with nobody
    std::string seat;                               // where its escorts end: "Castle Dour" (in its first hold)
    bool spies = false;                             // eyes everywhere: learns who killed its agents, sooner or later
    std::map<std::string, std::string> playerOffers;  // type -> lore reason
    QuestGate playerGate, playerBlock;
    std::vector<std::string> items;                 // reward item editor IDs
};

struct JobPlace {
    std::string name, hold, location, kind;         // kind "ruin" for artifact jobs; "" = a camp's location by name
    std::string form;                               // "Skyrim.esm|019187": how the game finds the Location
};

struct JobsData {
    std::map<std::string, JobType> types;
    std::map<std::string, OutfitJobs> byOutfit;
    std::map<OutfitKind, OutfitJobs> byKind;
    std::vector<std::pair<std::string, std::string>> noDeals;
    std::vector<std::pair<std::string, std::string>> rivals;  // read as "rival" by target filters
    std::vector<JobPlace> places;
    std::map<std::string, std::string> itemForms;   // reward item editor ID -> "plugin|FormID"
    std::map<std::string, PersonalJob> personal;    // by name
    float payFame = 0.6f;                           // pay: what the greatest fame adds
    float payLiked = 0.4f, payLoathed = 0.25f;      // ...what the best name among those who hire adds, and the worst takes off
    std::string escortPackage;                      // plugin|FormID of a follow-the-player package for escorts
    bool loaded = false;

    const JobType* type(const std::string& key) const {
        auto it = types.find(key);
        return it == types.end() ? nullptr : &it->second;
    }
    // Every quest gate in the table (the plugin polls these).
    std::vector<QuestGate> gates() const;
};

// Loads jobs.json from the data folder. Missing file = no jobs (loaded stays false). Throws on a bad file.
JobsData loadJobsData(const std::filesystem::path& folder);

// ---- running jobs (saved) ---------------------------------------------------------

enum class JobState : std::uint8_t { Offered, Active, Done, Failed, Refused, Expired, Betrayed };

// A job between factions, or commissioned by a person, carried out off-screen.
struct Contract {
    JobId id = 0;
    std::string type;
    OutfitId employer = kNoOutfit;       // kNoOutfit when a person commissioned it
    PersonId client = kNoPerson;         // the person who commissioned it (the Black Sacrament...)
    OutfitId worker = kNoOutfit;
    PersonId targetPerson = kNoPerson;
    OutfitId targetOutfit = kNoOutfit;
    int targetCamp = -1;                 // index into World::camps()
    int targetPlace = -1;                // index into JobsData::places
    bool againstPlayer = false;          // a contract on the player: hired blades come
    bool secret = false;                 // a lawful employer quietly hiring outlaws
    int fee = 0;
    std::int64_t started = 0, due = 0;
    int attempts = 0;                    // against the player: crews sent so far
    std::vector<PersonId> agents;        // the worker's men carrying it out, while it runs
    JobState state = JobState::Active;
};

// The player killed a man carrying out someone's job. Whether the employer learns who did it is rolled each day.
enum class AgentKillState : std::uint8_t { Pending, FoundOut, Unsolved };

struct AgentKill {
    PersonId agent = kNoPerson;
    JobId job = 0;
    std::string type;
    OutfitId employer = kNoOutfit;       // kNoOutfit when a person commissioned it
    PersonId client = kNoPerson;
    OutfitId worker = kNoOutfit;
    std::vector<PersonId> comrades;      // the other agents on the job when he died
    std::string hold;                    // where he died
    std::int64_t killed = 0, resolved = 0;
    int fee = 0;                         // what the job was worth to the employer
    bool faceSeen = true, witnessed = false, nearTarget = false;
    int checks = 0;                      // daily rolls made so far
    OutfitId blamed = kNoOutfit;         // Unsolved: the rival the employer suspects instead
    AgentKillState state = AgentKillState::Pending;
};

// Work offered to (and taken by) the player.
struct PlayerJob {
    JobId id = 0;
    std::string type;
    OutfitId employer = kNoOutfit;       // kNoOutfit for a personal job
    PersonId client = kNoPerson;         // a personal job: the man who asks it (also the giver)
    std::string personal;                // ...and which of data/jobs.json "personal" it is
    PersonId giver = kNoPerson;          // the member who brings the offer
    PersonId targetPerson = kNoPerson;
    OutfitId targetOutfit = kNoOutfit;   // whose hostility the player earns if found out
    int targetCamp = -1;
    int targetPlace = -1;
    std::string location;                // Location editor ID to clear (camp or place), if any
    std::string hold;                    // where the target is
    int reward = 0;
    int payPct = 0;                      // how far his fame and reputation moved it, in percent
    std::string item;                    // a reward item editor ID, sometimes
    std::int64_t offered = 0, deadline = 0;
    bool byLetter = false;               // delivered by courier (hook) rather than in person
    bool presented = false;              // the offer was put in front of the player
    std::int64_t markPlaced = 0;         // kill/meet: when the mark was last put in the player's path
    PersonId escortee = kNoPerson;       // escort: who is brought (the prisoner, or the client himself)
    std::string dest;                    // escort: the hold to bring him to
    int stage = 0;                       // 1: the objective is done, bring back the found item to the giver
    int ambushes = 0;                    // escort: rescuers sent so far
    bool inPerson = false;               // a personal job asked face to face: the giver is already there
    std::uint32_t kidnap = 0;            // a captor's price for a follower (world_kidnap.cpp): no pay, no offer, its deadline is the kidnapping's
    std::uint32_t plea = 0;              // a townsman's own trouble (world_street.cpp): the TownAffair it is about (0 for a peace between two)
    int purse = 0;                       // plea_collect: the coin fetched, not yet handed over
    int slot = -1;                       // the journal quest it shows in (GB_Job00..07), -1 = none (World::jobJournal)
    JobState state = JobState::Offered;
};

// What the game shows the player about a job.
struct JobView {
    JobId id = 0;
    std::string employer, employerKey, giver, type, typeName, text, why, hold, location, item;
    std::uint32_t giverRef = 0, giverBase = 0;
    PersonId giverPerson = kNoPerson;   // for his face
    std::string targetOutfit;           // who will not forgive it ("" = nobody)
    std::uint32_t targetRef = 0;
    std::string carry, carryName, dest; // what the player is handed, and an escort's destination
    int carryCount = 0;
    bool personal = false;              // asked by one person, not an outfit
    bool giverPresent = false;          // asked face to face: nobody needs to walk up
    int stage = 0;
    int reward = 0;
    std::string payNote;                // "Your name raises the pay by 35 percent."
    JobState state = JobState::Offered;
    JobObjective objective = JobObjective::None;
    std::int64_t deadline = 0;
    // The journal (World::jobJournal only): which quest of the pool shows it, and what that quest says and points at.
    int slot = -1;
    std::string title;                  // the quest's name: "Contract for the Dark Brotherhood"
    std::string objectiveText;          // objective 10: "Kill Nazeem, before dusk on Morndas, the 3rd of Frostfall."
    std::string returnText;             // objective 20 (stage 1): "Bring back the Gauldur amulet to Farengar..."
    PersonId mark = kNoPerson;          // ...and who that is
    std::uint32_t markRef = 0;          // the person the job is about (a mark, a recipient, the man to escort), if placed
    std::string placeForm;              // the Location it is at (a camp or a place), "Plugin.esm:ID" or "Plugin.esm|ID"
    std::string townForm;               // the hold's town: an escort's destination, or where to look for a mark not yet met
};

// What the plugin must watch for the player's active jobs.
struct JobWatch {
    JobId id = 0;
    JobObjective objective = JobObjective::None;
    std::uint32_t targetRef = 0;         // Meet/Kill/Deliver/Plant: the mark; Escort: the escorted man (0 until placed)
    std::string location;                // Clear: Location editor ID
    std::string holder;                  // Clear: outfits.json key of the outfit it is to be taken from ("" = none)
    std::string item;                    // Deliver/Plant: what must be handed over or planted (itemForms key)
    int count = 0;
    std::string destHold;                // Escort: arriving here with him completes it
};

// Gold and items owed to the player for finished jobs.
struct JobPayout {
    JobId id = 0;
    int gold = 0;
    std::string item;
    std::string text;
    int count = 1;
};

// Hooks into systems on other branches. Unset, jobs fall back on playerHeat and in-person offers.
struct JobHooks {
    std::function<float(OutfitId)> standing;                    // the favour ledger's standing, -100..100
    std::function<void(OutfitId, float)> standingDelta;         // ...and how jobs change it
    std::function<bool(const PlayerJob&)> sendByLetter;         // courier letters: true = sent, no in-person offer
    std::function<std::optional<bool>(const PlayerJob&)> witnessed;  // witnesses: did the target outfit find out?
};

std::string_view toString(JobState);

}  // namespace gb
