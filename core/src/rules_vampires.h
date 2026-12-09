#pragma once
// Tuning for vampire hunger (world_vampires.cpp). Rates are per day unless they say otherwise. Gradual by design: a
// coven feeds every few nights, kills now and then, and turns someone rarely; it never empties a village.
#include "gb/types.h"

namespace gb::rules::vamp {

// ---- thirst ----
constexpr float kThirstDefault = 0.08f;     // per day, a coven not named in vampires.json
constexpr float kLieLow = 0.32f;            // below this a vampire doesn't hunt (well fed: lies low)
constexpr float kReckless = 0.75f;          // above this he is starving: towns, homes, killing
constexpr float kHuntSlope = 0.65f;         // hunt chance per day = (thirst - kLieLow) * slope, scaled by temper and the INI
constexpr float kHistoryHuntScale = 0.25f;  // the years before the player: most hungry nights met at home, so the chronicle isn't all blood
constexpr float kLairFeedDefault = 0.5f;    // share of hungry nights met at home (thralls, captives), a coven not in vampires.json
constexpr float kAfterLair = 0.12f;         // thirst left after drinking from a thrall
constexpr float kAfterQuiet = 0.22f;        // thirst left after a feed he held back from
constexpr float kAfterDrained = 0.04f;      // ...and after he drank a man dry
constexpr float kAfterEmbrace = 0.28f;

// ---- prey ----
constexpr float kNamedPrey = 0.12f;         // chance the victim is someone the world has a name for (if any is there)
constexpr int kMinPreyAge = 16;             // children never
constexpr float kPairHunt = 0.3f;           // a second vampire goes with him (in game)

// ---- outcomes (shares of a feeding) ----
constexpr float kKillBase = 0.06f;
constexpr float kKillStarving = 0.20f;      // added in full at thirst 1 (from kReckless up)
constexpr float kKillSadist = 0.12f;
constexpr float kKillHothead = 0.05f;
constexpr float kKillCold = -0.04f;         // the Cold and the Loyal leave fewer bodies
constexpr float kEmbraceBase = 0.035f;      // given the blood on purpose (x2 when the coven is short of named men)
constexpr float kInfect = 0.18f;            // a quiet feed passes on Sanguinare Vampiris
constexpr float kInterruptWatch = 0.22f;    // x guard watch x place: seen and stopped
constexpr float kSlainWhenCaught = 0.15f;   // of interrupted hunts: the guards catch and burn him

// ---- the turning ----
constexpr std::int64_t kTurnHours = 72;     // Sanguinare Vampiris becomes vampirism in three days
constexpr float kCureBase = 0.12f;          // a day's chance someone cures it in time
constexpr float kCurePious = 0.12f;         // the devout go to the temple
constexpr float kCureTemple = 0.10f;        // his hold has a temple that cures
constexpr float kCureHunters = 0.15f;       // the Vigilants (or the Dawnguard) are on the ground
constexpr float kCureEmbraced = 0.30f;      // the embraced are kept close: their cure chance is scaled by this
constexpr float kUnnamedCure = 0.25f;       // unnamed victims, per day

// ---- the holds answer ----
constexpr float kFearQuiet = 0.02f;         // folk notice: a man woke weak
constexpr float kFearInfected = 0.03f;
constexpr float kFearEmbraced = 0.05f;      // someone vanished
constexpr float kFearDrained = 0.14f;       // a body bled white
constexpr float kFearTurned = 0.08f;        // one of their own seen among the vampires
constexpr float kFearInterrupted = 0.05f;
constexpr float kFearFade = 0.025f;         // per day
constexpr float kBarAt = 0.35f;             // guards doubled, doors barred
constexpr float kHuntersAt = 0.55f;         // hunters called
constexpr int kBarDays = 10;
constexpr int kHuntersDays = 15;
constexpr float kBarredHuntScale = 0.5f;    // hunting in a barred hold
constexpr float kLairChance = 0.14f;        // per day while hunters are there: they track the coven to its lair
constexpr float kRaidRelief = 0.25f;        // fear lifted by a raid on the lair

// ---- kin ----
constexpr float kKinVengeance = 0.45f;      // a victim's kin swears to destroy the vampire (x1.5 Loyal, Hothead, Proud)
constexpr float kKinCommission = 0.35f;     // ...and pays hunters to do it (jobs: hunt_vampire)
constexpr float kAvengerFinds = 0.05f;      // per day: he finds the one he hunts
constexpr float kAvengerWins = 0.35f;       // + violence x 0.2 + might steps x 0.05

// ---- the player's followers (VampireRules::followers) ----
constexpr float kFollowerFed = 0.01f;       // per day, a dismissed follower at home in a hold a coven hunts

// ---- planned night hunts (gb/planned.h, kind "night_hunt") ----
constexpr std::int64_t kWindowStart = 21;   // a hunt's window opens at dusk (+0..2 hours)...
constexpr std::int64_t kWindowEnd = 4;      // ...and closes in the small hours
constexpr float kSceneMinutes = 30;         // game minutes a live hunt runs before it's over, unless stopped
constexpr float kSceneHostile = 0.6f;       // thirst past this: on the road he falls on whoever comes by
constexpr float kHintFear = 0.08f;          // a hold this afraid talks of a hunt under way nearby
constexpr int kPatternMin = 2;              // feedings at one place before folk see a habit in it
constexpr std::int64_t kBodyHours = 48;     // a drained body lies where it was found this long

// ---- Molag Bal ----
constexpr float kPatronFeed = 1;            // the vampire's favour with his patron, per feeding
constexpr float kPatronDrain = 2;
constexpr float kPatronTurn = 3;
constexpr float kTurnedFavour = 30;         // a turned man starts this high with Molag Bal

constexpr int kKeepFeedings = 80;           // feedings kept in the save

}  // namespace gb::rules::vamp
