#pragma once
// Tuning numbers for hunts and beasts (world_hunts.cpp). Rates are per day and scaled by HuntRules::rate.
namespace gb::rules::hunts {

// Planned events in general (world_events.cpp)
constexpr int kKeepFinishedEvents = 80;         // finished events kept for evidence, the menu and leads
constexpr int kEvidenceDays = 6;                // bodies and carcasses can be found this long
constexpr int kLiveGraceHours = 3;              // a live event the game never reports is resolved off-screen after its window + this

// The night: when the beasts and raiders move
constexpr int kNightStart = 20;                 // 8 pm
constexpr int kNightHours = 8;                  // ...to 4 am

// Great Hunts (the Hunters of Hircine, the Frostmoon pack)
constexpr float kGreatHuntChance = 0.65f;       // per full moon, per outfit
constexpr int kGreatHuntPlanDays = 6;           // planned this many days before the full moon at most
constexpr float kPlayerPreyChance = 0.12f;      // the player is the prey (more if he has hurt them, or is famous)
constexpr float kPlayerPreyHeatBonus = 0.15f;   // ...when their heat for him is 30 or more
constexpr int kHuntersMin = 2, kHuntersMax = 4;
constexpr float kPreyKilled = 0.55f;            // off-screen: the prey dies (scaled by the odds)
constexpr float kPreyFightsBack = 0.18f;        // ...or kills one of them
constexpr float kBittenChance = 0.15f;          // a prey who got away from beasts carries the blood after
constexpr int kOmensMin = 1, kOmensMax = 2;     // livestock torn apart in the days before

// The Silver Hand
constexpr float kSilverHuntChance = 0.25f;      // per day with a known werewolf and no hunt planned
constexpr float kSilverRaidChance = 0.06f;      // per day: a raid on the Companions' people
constexpr int kSilverMaxPlanned = 2;
constexpr float kScoutChance = 0.012f;          // per day per beast on their ground: the Silver Hand learns his name
constexpr float kBeastKilled = 0.45f;           // off-screen: the werewolf dies and is skinned
constexpr float kHuntersRouted = 0.22f;         // ...or kills them and is gone
constexpr float kRaidKilled = 0.35f;            // a raid on a Companion: he dies
constexpr float kRaidBeaten = 0.25f;            // ...or the Companions beat them off

// The Companions
constexpr int kContractLeadHours = 6;           // the event ends this long before the contract is due
constexpr float kCircleHuntChance = 0.5f;       // per full moon: the Circle hunts in beast form
constexpr float kCircleLivestock = 0.20f;       // what they take: livestock (blamed on wolves)
constexpr float kCirclePerson = 0.08f;          // ...an outlaw on the road; else game
constexpr float kExposeOnLivestock = 0.10f;
constexpr float kExposeOnPerson = 0.35f;
constexpr float kExposeOnGame = 0.02f;

// The Forsworn
constexpr int kRiteWindowDays = 20;             // the dead can be raised this long after they fell
constexpr float kRiteChanceNemesis = 0.35f;     // per fallen man, once: a nemesis the player killed
constexpr float kRiteChanceOfficer = 0.15f;     // ...a fallen chief or champion
constexpr int kRiteCooldownDays = 20;           // one rite at a time, at most this often
constexpr float kRiteWorks = 0.8f;              // off-screen: the rite raises him
constexpr float kRaidChance = 0.05f;            // per day: a raid on Karthwasten or a mine
constexpr float kRaidRepelled = 0.35f;          // the guards and miners drive them off (more with guards on the doors)
constexpr float kGuardsBonus = 0.25f;
constexpr int kGuardsDays = 10;                 // guards on the doors after a raid

// Fear in a hold
constexpr float kFearDecayPerDay = 0.06f;
constexpr float kFearBody = 0.2f, kFearLivestock = 0.1f, kFearRaid = 0.3f, kFearRaised = 0.15f;

}  // namespace gb::rules::hunts
