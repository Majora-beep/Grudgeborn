#pragma once
// Tuning for raids between outfits (world_raids.cpp). Gradual by design: across Skyrim a raid every few days, an outfit
// at most one planned at a time, and most raids cost a few men and some coin rather than ending anyone.
#include <cstdint>

namespace gb::rules::raids {

// ---- planning (daily) ----
constexpr float kWarChance = 0.12f;         // per running war and side, per day
constexpr float kRevengeChance = 0.015f;    // per outfit with a grievance on shared ground, per day
constexpr float kPreyChance = 0.02f;        // per lore prey (x its weight), per day
constexpr float kAllyAsk = 0.35f;           // a war raid: the raiders ask an ally to make one of its own instead
constexpr int kMaxPlanned = 8;              // raids waiting across Skyrim at once
constexpr int kLeadMin = 30, kLeadMax = 96;  // hours between the plan and the window
constexpr int kWindowMin = 4, kWindowMax = 7;  // hours the window stays open
constexpr int kRevengeRelation = -50;
constexpr float kRevengeGrievance = 20.0f;
constexpr int kMinSupplies = 15;            // below this no outfit sets out
constexpr int kOutfitCooldownDays = 6;      // after a raid of theirs ends, before the next
constexpr int kTargetCooldownDays = 4;      // a place raided lately is left alone for a while

// ---- the parties ----
constexpr int kNamedMax = 3;                // named men who ride (never the chief of a big outfit unless he leads it)
constexpr float kMenShare = 0.25f;          // of the outfit's men
constexpr int kMenMin = 2, kMenMax = 10;
constexpr int kAllyMenMin = 2, kAllyMenMax = 5;
constexpr float kNamedWeight = 2.5f;        // a named man counts as this many
constexpr float kPreparedGuard = 1.6f;      // a target that knows it is coming
constexpr int kGarrisonMin = 4, kGarrisonMax = 9;      // men who come out to meet a raid, when the place keeps its own under the earth
constexpr int kHiredGuardMin = 4, kHiredGuardMax = 8;  // men of theirs beside the player who stands with them
constexpr float kAllyGuard = 3.0f;          // per ally that sends men to the defence
constexpr float kCampGuardBase = 6.0f, kCampGuardShare = 0.6f;  // a camp: base + share of the holder's men split over its camps
constexpr float kHomeGround = 1.5f;         // defenders on their own ground, behind their own walls (a place's guards count as named men)
constexpr float kLeaderGuard = 10.0f;        // the hall where a chief sleeps
constexpr float kCaravanGuard = 3.0f;       // a caravan's riders beyond its named guards

// ---- finding out ----
constexpr float kTargetLearns = 0.18f;      // per day: the target's own eyes (x2 with spies)
constexpr float kDebtorTip = 0.25f;         // per day: one of the raiders who owes the player 15+ tips him off
constexpr float kDebtorOwed = 15.0f;
constexpr float kRumourPerHour = 0.05f;     // in a town of the raiders' or target's hold (x3 at an inn)
constexpr float kOverheardPerHour = 0.12f;  // in the raiders' own camp or town
constexpr int kScoutHours = 24;             // scouts watch the place this long before the window
constexpr int kMarchHours = 10;             // the raiders are on the road this long before the window
constexpr float kCourierChance = 0.25f;     // on the road in the raiders' hold during the lead time (once per raid)
constexpr float kAskStanding = 10.0f;       // standing - heat/2 the target needs to ask the player for help
constexpr float kAskNeutralHeat = 8.0f;     // ...or a lawful target with heat below this
constexpr float kJoinStanding = 5.0f;       // the raiders let the player ride with them
constexpr float kJoinHeatMax = 25.0f;

// ---- the player's part ----
constexpr float kWarnCallOff = 0.35f;       // warned, the raiders learn they were given away and call it off
constexpr float kHelpFavour = 22.0f;        // the defenders owe the player for fighting beside them
constexpr float kWarnFavour = 10.0f;        // ...for the warning alone (more if the raid then fails)
constexpr float kAmbushFavour = 16.0f;      // ...for stopping it on the road
constexpr float kLeaderFavour = 18.0f;      // ...for killing the raid's leader beforehand
constexpr float kSabotageFavour = 10.0f;    // ...for burning the raiders' supplies
constexpr float kFoilLoss = 18.0f;          // the raiders' standing lost when the player foils them
constexpr float kJoinFavour = 18.0f;        // the raiders owe the player for riding with them
constexpr float kJoinLoss = 22.0f;          // ...and the raided hold it against him
constexpr float kBetrayal = 2.0f;           // he is a member of the side he wronged
constexpr float kGrudge = 25.0f;            // the raid's leader, foiled by the player and alive
constexpr float kHuntChance = 0.3f;         // a hothead or proud chief foiled: his outfit hunts the player
constexpr float kAcceptedNoShow = 6.0f;     // the player took the request for help and never came
constexpr float kRefuseLoss = 2.0f;

// ---- outcomes ----
constexpr float kSuccessEdge = 1.0f;        // raiders' strength / defenders' strength above this wins
constexpr int kLootMin = 60, kLootMax = 300;
constexpr float kTreasuryLoot = 0.25f;      // of the target's coin, at its treasury camp
constexpr int kSupplyLossMin = 10, kSupplyLossMax = 25;
constexpr int kStoresLossMin = 20, kStoresLossMax = 40;
constexpr float kLeaderDies = 0.25f;        // a leader raid that wins (never a locked lore leader or a last seat)
constexpr float kTakeCamp = 0.35f;          // a war raid that wins a camp it may hold
constexpr float kWarHeat = 10.0f;
constexpr float kWarFromRaid = 0.15f;       // relation past -55 after a raid: it may become a war
constexpr std::int64_t kLiveGrace = 3;      // hours past the window a live raid may run before the sim settles it
constexpr int kKeepEndedDays = 30;          // ended raids kept (menu, rumours, leads)

// ---- war battles on the contested ground (crowd-engine-compat, world_battles.cpp) ----
// A side never sends all its men (user, 2026-12-19): a share of its own strength, more as the war heats up.
constexpr float kBattleShareMin = 0.18f;    // of each side's men and named men, in a cool war
constexpr float kBattleShareHeat = 0.17f;   // ...plus this much at heat 100
constexpr float kBattleShareGoal = 0.08f;   // ...plus this when the war is to take a camp or wipe them out
constexpr float kBattleShareMax = 0.40f;
constexpr float kBattleDefendShare = 1.1f;  // the defenders, on their own ground, turn out a little more
constexpr int kBattleNamedMax = 5;          // named men a side brings
constexpr float kBattleLeaderChance = 0.3f; // a big outfit's chief takes the field himself
constexpr int kBattleLeadMin = 18, kBattleLeadMax = 60;  // hours between the plan and the battle
constexpr int kBattleWindowMin = 5, kBattleWindowMax = 8;
constexpr float kBattleHoldEdge = 1.1f;     // live: the attackers must keep this much more of their men standing to win
constexpr float kSkirmishPerHour = 0.03f;   // per running war in the player's hold, per game hour outdoors (x (0.5 + heat))
constexpr int kSkirmishMenMax = 4;          // unnamed men a side brings to a skirmish
constexpr int kSkirmishHours = 2;
constexpr int kSkirmishQuietHours = 12;    // no skirmish this close to a battle of the same war

}  // namespace gb::rules::raids
