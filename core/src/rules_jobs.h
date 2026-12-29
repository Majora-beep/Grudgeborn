#pragma once
// Tuning numbers for jobs (world_jobs.cpp).
namespace gb::rules::jobs {

constexpr float kHireChancePerDay = 0.05f;        // per outfit with the coin
constexpr int kHireMinMoney = 250;
constexpr int kMaxContractsPerEmployer = 2;
constexpr int kMaxRunningContracts = 30;
constexpr float kMinRelationToDeal = -15;         // below this they won't work together
constexpr float kEnemyRelation = -30;             // "enemy" target filter
constexpr float kRivalRelation = -5;              // "rival" target filter
constexpr float kAllyRelation = 25;               // "ally" target filter

constexpr float kPeopleCommissionChance = 0.003f; // per day, per bitter person with a rival
constexpr float kDenounceChance = 0.02f;          // per day, a Talos keeper's rival goes to the Thalmor
constexpr float kOrdinaryCommissionChance = 0.2f; // per day, some ordinary client hires honest work
constexpr float kNemesisContractChance = 0.03f;   // per day, a murderous nemesis names the player
constexpr float kOutfitContractChance = 0.03f;    // per day, a hostile outfit pays for the player's death
constexpr int kOutfitContractHeat = 60;
constexpr int kMaxContractsOnPlayer = 2;
constexpr int kContractAttempts = 3;              // crews sent before the worker gives up
constexpr float kContractTensionPerHour = 1.0f / 72.0f;  // a crew every few days while a contract runs
constexpr int kContractCooldownDays = 30;         // a client or employer waits this long before paying again
constexpr float kLoreEnemy = -40;                 // outfits.json relations at or below this never deal

constexpr float kPlayerOfferChance = 0.3f;        // per day, when someone is eligible
constexpr int kOfferCooldownDays = 4;
constexpr int kOfferLifetimeDays = 3;             // an offer nobody put in front of the player lapses
constexpr int kMarkSureHours = 2;       // hours in the hold after which the one a job is about turns up for sure...
constexpr float kMarkPerHour = 0.5f;    // ...and the chance an hour that he does before
constexpr int kMarkAgainHours = 12;     // missed him: he turns up again after this long
constexpr int kJobDeadlineDays = 10;
constexpr int kMaxActivePlayerJobs = 2;
// Work in the papers (world_notices.cpp).
constexpr int kNoticesMin = 2, kNoticesMax = 3;  // to an issue
constexpr int kNoticeDays = 6;                   // how long a notice stands: this issue and the next
constexpr int kMaxPaperJobs = 4;                 // taken on from the papers at one time, beside the others
constexpr float kLairShare = 0.4f;               // creature hunts that are a lair rather than a pack in the wilds
constexpr int kEscortHits = 3;                   // blows from the player before one he escorts will have no more of him
constexpr int kJournalSlots = 8;                 // job quests in the plugin's pool (GB_Job00..07)
constexpr float kNeutralHeat = 10;                // heat below this counts as neutral
constexpr int kNeutralMinMoney = 400;             // ...and the outfit must be paying
constexpr float kFriendlyStanding = 30;           // the ledger's standing (hook) that makes an outfit offer work
constexpr float kRefuseHeat = 1.5f, kFailHeat = 3.0f, kDoneHeatRelief = 5.0f;
constexpr float kRefuseStanding = -3, kFailStanding = -6, kDoneStanding = 8;
constexpr float kFoundOutChance = 0.35f;          // the target outfit learns who did it
constexpr float kFoundOutHeat = 12;
constexpr float kItemChance = 0.25f;

// Personal jobs and the new objectives.
constexpr float kPersonalOfferChance = 0.25f;     // talking to someone who has a need
constexpr float kPersonalDailyChance = 0.2f;      // per day, someone in the player's hold comes to him
constexpr int kPersonalCooldownDays = 10;
constexpr float kPersonalGrudgeRelief = 15;       // done: he thinks better of the player
constexpr float kPersonalFailGrudge = 6;          // let down
constexpr float kAskableGrudge = 20;              // above this nobody asks the player a favour
constexpr float kEscortAmbushPerHour = 1.0f / 18.0f;
constexpr int kEscortMaxAmbushes = 2;
constexpr float kFramedGrudge = 25;               // a framed man who learns who did it

// Agents: the men carrying out a job. The player killing one may come out.
constexpr int kAgentsQuiet = 1, kAgentsViolent = 3;   // up to this many agents per job
constexpr float kAgentFirstBase = 0.08f;          // the first roll (the day after): the body is found, word goes home
constexpr float kAgentWitnessed = 0.45f;          // someone saw it
constexpr float kAgentSurvivor = 0.2f;            // per fellow agent who lived to report it...
constexpr float kAgentSurvivorCap = 0.4f;
constexpr float kAgentNearTarget = 0.1f;          // the body lay near the job's target: easy to guess who stood in the way
constexpr float kAgentSpies = 0.1f;               // the Guild, the Brotherhood, the Thalmor
constexpr float kAgentDailyBase = 0.01f;          // later days: rumours...
constexpr float kAgentDailyWitness = 0.03f;       // ...a witness talks...
constexpr float kAgentDailySurvivor = 0.01f;      // ...a survivor keeps telling it...
constexpr float kAgentDailySpies = 0.03f;         // ...an informant sells it
constexpr float kAgentRumourGrowth = 0.1f;        // each day the story has spread a little further
constexpr float kAgentUnseen = 0.25f;             // masked or unseen: odds times this
constexpr float kAgentSpyFloor = 0.03f;           // ...but spies always have a chance
constexpr int kAgentWindowDays = 20;              // after this nobody will ever know
constexpr float kAgentStanding = 12;              // standing lost by the employer (times the job's stake)
constexpr float kAgentStakeFee = 500;             // a job of this fee has stake 1
constexpr float kAgentRehireChance = 0.5f;        // found out: the employer hires someone else to finish it
constexpr float kAgentBlameChance = 0.5f;         // unsolved: the employer suspects a rival
constexpr float kAgentBlameRelation = 20, kAgentBlameGrievance = 15;
constexpr float kAgentComradeGrudge = 0.5f;       // fellow agents: this share of a friend's killing
constexpr float kAgentClientGrudge = 30;          // a commissioning client whose man the player killed

}  // namespace gb::rules::jobs
