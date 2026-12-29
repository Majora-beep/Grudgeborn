#pragma once
// Tuning numbers for interrogation and leads (world_intel.cpp). Temper order: Hothead, Proud, Cold, Coward, Greedy,
// Loyal, Drifter. Pressure order: Spare, Threaten, Hurt, Kin.
#include <array>

namespace gb::rules::intel {

using PerTemper = std::array<float, 7>;

// ---- does he talk? -----------------------------------------------------------------------------------------------
// The base chance by temper: cowards talk, the proud and the loyal resist.
constexpr PerTemper kTalkBase{ 0.28f, 0.10f, 0.28f, 0.72f, 0.48f, 0.10f, 0.48f };
// How each way of pressing him moves it, by temper. Promising his life works on cowards and the greedy and insults the
// proud; blows break cowards and the cold-blooded who weigh their skin; his family moves even the loyal.
constexpr std::array<PerTemper, 4> kPressure{ {
    { 0.00f, -0.08f, 0.05f, 0.12f, 0.12f, -0.04f, 0.10f },  // Spare
    { 0.02f, -0.04f, 0.04f, 0.12f, 0.06f, 0.02f, 0.08f },   // Threaten
    { 0.06f, -0.02f, 0.10f, 0.18f, 0.12f, 0.08f, 0.12f },   // Hurt
    { 0.20f, 0.18f, 0.18f, 0.25f, 0.12f, 0.28f, 0.20f },    // Kin (only with living kin)
} };
constexpr float kKinFamilyMan = 0.12f;    // QFamily: his family is everything
constexpr float kKinNone = -0.05f;        // threatening a man with no kin: he laughs at you
constexpr std::array<float, 4> kTier{ -0.15f, -0.06f, -0.03f, 0.0f };  // leader, captain, lieutenant, soldier: rank binds
constexpr float kTraitor = 0.20f;         // QTraitor: loyalty is for sale anyway
constexpr float kLeaderKin = -0.15f;      // his leader is his kin
constexpr float kLeaderFriend = -0.08f;   // ...or his friend
constexpr float kLastStand = 0.10f;       // his outfit is going under: why die for it
constexpr float kStress = 0.15f;          // times his stress (0..1)
constexpr std::array<float, 4> kHate{ 0.0f, -0.04f, -0.08f, -0.12f };  // spite (halved for cowards)
constexpr float kFearPerPlace = 0.0015f;  // per point of the player's fear in this place...
constexpr float kFearPlaceCap = 0.15f;
constexpr float kFearRenown = 0.05f;      // per step of renownFactor over 1 (the Dragonborn's deeds), capped
constexpr float kFearRenownCap = 0.10f;
constexpr float kFearDefeat = 0.04f;      // per earlier defeat at the player's hand
constexpr float kFearDefeatCap = 0.12f;
constexpr float kFearStrike = 0.04f;      // per blow while down (the proud harden instead)
constexpr float kFearStrikeCap = 0.12f;
constexpr float kProudStrike = -0.02f;
constexpr float kFearFollower = 0.04f;    // per follower standing over him
constexpr float kFearFollowerCap = 0.12f;
constexpr float kSwornDebt = 0.25f;       // he owes the player his life and means it
constexpr float kSparedBefore = 0.05f;    // spared before, no debt sworn
constexpr float kPressAgain = 0.05f;      // each further time he is hurt (not the proud)
constexpr float kTalkMin = 0.02f, kTalkMax = 0.95f;
constexpr int kMaxPresses = 3;            // then he has said all he will
// Refusing outright for good, by temper (else he can be pressed again).
constexpr PerTemper kSpit{ 0.40f, 0.50f, 0.15f, 0.05f, 0.05f, 0.35f, 0.05f };

// ---- does he lie? ------------------------------------------------------------------------------------------------
constexpr float kLieBase = 0.05f;
constexpr PerTemper kLieTemper{ 0.03f, 0.10f, 0.14f, -0.04f, 0.05f, 0.04f, 0.0f };
constexpr float kLieTrained = 0.15f;      // outfits that train for it: spies (jobs.json) and covert outfits
constexpr float kLieHonest = -0.08f;      // QHonest
constexpr float kLieTraitor = -0.03f;     // QTraitor sells the truth
constexpr float kLieWits = 0.08f;         // times wits (-1..1): a sharp man lies better
constexpr float kLieKin = -0.08f;         // his family's lives on it
constexpr float kLieHurtCold = 0.04f;     // the cold tell you what you want to hear
constexpr float kLieHurt = -0.02f;
constexpr float kLieHate = 0.04f;         // Vengeful or worse: he wants you dead
constexpr float kLieMax = 0.6f;
// A lie with men waiting (else a lead to nowhere): an armed outfit with men to spare.
constexpr float kAmbushBase = 0.40f, kAmbushHard = 0.20f, kAmbushTrained = 0.15f, kAmbushHate = 0.15f;
constexpr int kAmbushMinMen = 3;

// ---- what he knows -----------------------------------------------------------------------------------------------
// Chance (stable per man and plan) that he knows a plan of his outfit he has no part in, by tier.
constexpr std::array<float, 4> kKnows{ 1.0f, 0.95f, 0.6f, 0.25f };
// A man of no outfit has only heard things. Chance (stable per man and plan) that a plan around where he lives came to his
// ears; covert outfits' plans seldom do. With nothing heard, he likely knows of an outlaw's hideout there all the same.
constexpr float kHeardScheme = 0.20f, kHeardCaravan = 0.35f, kHeardHideout = 0.35f, kHeardCovert = 0.25f, kHeardAnyHideout = 0.80f;
constexpr float kNobodysMan = 0.15f;      // no brothers to betray: he talks sooner
constexpr float kMinHoursLeft = 3;        // a plan whose window ends sooner is no use to anyone
constexpr int kPlanHorizonDays = 6;       // plans further off than this aren't settled yet

// ---- windows -----------------------------------------------------------------------------------------------------
constexpr int kContractWindowHours = 14;  // the men on a job are at the place this long before it is done
constexpr int kLeaderGuards = 2;          // named men with a leader at his bed
constexpr int kFalseLeadMinHours = 8, kFalseLeadMaxHours = 30;  // a lie's window opens this soon
constexpr int kFalseLeadSpanMin = 10, kFalseLeadSpanMax = 16;
constexpr int kEndGraceHours = 30;        // a missed lead waits this long for the sim to resolve its plan

// ---- what it costs him, and the player ---------------------------------------------------------------------------
constexpr PerTemper kTalkGrudge{ 18, 25, 10, 0, 4, 15, 4 };  // made to betray his own: humiliation
constexpr PerTemper kTalkStress{ 0.1f, 0.1f, 0.05f, 0.3f, 0.15f, 0.25f, 0.2f };
constexpr float kBrokenMight = 0.4f;      // cowards and drifters: the nerve goes
constexpr float kBrokenQuit = 0.15f;      // a coward who talked can't face his own: leaves the life
constexpr float kRefuseGrudge = 8;        // the proud and hotheads, hurt and silent
constexpr float kLieGrudge = 4;
constexpr float kHurtFear = 2, kHurtInfamy = 1;  // the place hears how the player gets answers
constexpr float kKinFear = 3, kKinInfamy = 3;
constexpr float kThreatFear = 0.5f;

// ---- his outfit learns he talked ---------------------------------------------------------------------------------
constexpr float kLearnBase = 0.10f;       // per daily check
constexpr float kLearnWitnessed = 0.50f;  // his own people saw (first check)
constexpr float kLearnSpies = 0.08f;      // the Guild, the Brotherhood, the Thalmor hear everything
constexpr float kLearnHome = 0.05f;       // per day he is home, bruised and quiet
constexpr int kLearnChecks = 6;           // after this nobody will ever know
constexpr float kMoveChance = 0.6f;       // learned while the plan still stands: they change it
constexpr int kMoveHoursMin = 20, kMoveHoursMax = 48;  // a contract's hour moves this much
// Punishment, by how hard the leader is (Hothead, Proud, Cold; covert outfits and cults): killed / hunted / demoted.
constexpr std::array<float, 3> kPunishHard{ 0.45f, 0.35f, 0.20f };
constexpr std::array<float, 3> kPunishSoft{ 0.0f, 0.2f, 0.5f };   // the rest is forgiven

// ---- foiling a plan ----------------------------------------------------------------------------------------------
constexpr float kFoilRenown = 4;          // standing in the place
constexpr float kFoilLifeFavour = 40;     // a man whose killers the player stopped owes him his life
constexpr float kFoilOutfitFavour = 20;   // an outfit whose goods or camp he saved
constexpr int kFoilPurseMin = 60, kFoilPurseMax = 180;  // a lawful outfit's purse for it
constexpr float kFoilHeat = 8;            // the outfit whose plan he broke
constexpr float kTrapHeat = 4;            // ...and one whose trap he walked out of

}  // namespace gb::rules::intel
