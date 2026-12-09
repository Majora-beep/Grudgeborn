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
constexpr int kJobDeadlineDays = 10;
constexpr int kMaxActivePlayerJobs = 2;
constexpr float kNeutralHeat = 10;                // heat below this counts as neutral
constexpr int kNeutralMinMoney = 400;             // ...and the outfit must be paying
constexpr float kFriendlyStanding = 30;           // the ledger's standing (hook) that makes an outfit offer work
constexpr float kRefuseHeat = 1.5f, kFailHeat = 3.0f, kDoneHeatRelief = 5.0f;
constexpr float kRefuseStanding = -3, kFailStanding = -6, kDoneStanding = 8;
constexpr float kFoundOutChance = 0.35f;          // the target outfit learns who did it
constexpr float kFoundOutHeat = 12;
constexpr float kItemChance = 0.25f;

}  // namespace gb::rules::jobs
