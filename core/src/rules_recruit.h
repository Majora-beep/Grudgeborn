#pragma once
// Tuning for recruitment (world_recruit.cpp). Rates are per day unless named otherwise.

namespace gb::rules {

// Ordinary folk: the unaffiliated people of each hold, from whom most recruits come.
inline constexpr int kCommonersPerHold = 5;          // kept at about this many per hold (WorldSettings::commonersPerHold)
inline constexpr float kCommonerRefill = 0.08f;      // chance per hold per day that someone comes of age when short

// Poverty (Calling::want, 0..1).
inline constexpr float kWantPoorTrade = 0.006f;      // a poor trade wears a man down
inline constexpr float kWantVice = 0.004f;           // moon sugar, dice
inline constexpr float kWantEase = 0.004f;           // a good season
inline constexpr float kWantRaided = 0.25f;          // his hold was raided (a burned farm)
inline constexpr float kWantRemnant = 0.3f;          // his outfit was wiped out
inline constexpr float kBanditWant = 0.5f;           // past this, banditry starts to look like a living
inline constexpr float kBanditRate = 0.03f;          // x want: chance a day he takes to it

// People seeking an outfit on their own (grief, faith, revenge).
inline constexpr float kSeekPush = 0.55f;
inline constexpr float kSeekRate = 0.012f;

// Drives: men approached a day = drive x this (x war, x scale), each one a roll.
inline constexpr float kApproaches = 1.0f;
inline constexpr float kAccept = 0.25f;              // x fit x push: the chance an approached man says yes
inline constexpr float kWarDrive = 1.6f;             // drive in wartime
inline constexpr float kUrgency = 1.4f;              // within kUrgencyDays of a battle, won or lost
inline constexpr int kUrgencyDays = 14;
inline constexpr float kFortuneSwing = 0.25f;        // a battle won or lost
inline constexpr float kFortuneFade = 0.02f;         // share of fortune that fades a day
inline constexpr float kFortuneAccept = 0.6f;        // acceptance x (1 + fortune x this): the losing side struggles
inline constexpr int kDriveMoney = 120;              // below this, an outfit can't pay for recruits
inline constexpr float kAttrition = 0.04f;           // x men/menCap: a man lost to age, wounds or drink, a day (room for new blood)
inline constexpr float kWarToll = 0.15f;             // an army fighting a story war loses a man in the field, a day
inline constexpr int kBattleLossMin = 2, kBattleLossMax = 5;  // a battle the game decided: the loser's men

// Leaving an outfit (members): base chance a day x the pushes, x tier.
inline constexpr float kRestless = 0.002f;
inline constexpr float kDesert = 0.012f;             // x -fortune: losing a war
inline constexpr float kDeserterHunt = 0.03f;        // an outfit that hunts its deserters finds one in its ground
inline constexpr float kDeserterHanged = 0.5f;       // ...and hangs him (else drags him back)
inline constexpr float kSpy = 0.25f;                 // a Loyal or treacherous turncoat still reports to his old outfit
inline constexpr float kSpyCaught = 0.004f;

// Kin and marriage.
inline constexpr float kKinFollow = 0.25f;           // a sibling or cousin follows him in
inline constexpr float kFamilyWeds = 0.04f;          // a family or clan marries someone outside, a day

// The blood.
inline constexpr float kTurnSeen = 0.01f;            // a werewolf turns where someone sees it, a day
inline constexpr float kSilverHandHunt = 0.02f;      // the Silver Hand goes after a known werewolf, a day
inline constexpr float kHuntKills = 0.3f;            // ...and kills him (else he tears through them)
inline constexpr float kHuntNamedFall = 0.25f;       // a failed hunt costs one of the hunters\' named men
inline constexpr float kCircleCure = 0.002f;         // a Circle werewolf seeks the cure, a day, once Kodlak is cleansed
inline constexpr float kHircineFavour = 15.0f;       // Hircine's notice of a new werewolf

inline constexpr int kJoinsKept = 200;               // JoinRecords kept in the save

}  // namespace gb::rules
