#pragma once
// Alliances between outfits: who could stand with whom (shared causes, shared enemies, shared Powers, kin and race), how
// pacts are made and kept, what allies do for each other, and how they fall apart. The table of causes and lore ties is
// data/alliances.json; the rules are core/src/world_alliances.cpp; docs/DESIGN.md "Alliances" has the whole picture.
#include "gb/types.h"

#include <cstdint>
#include <filesystem>
#include <limits>
#include <map>
#include <string>
#include <vector>

namespace gb {

// Pact: uneasy, made over one shared enemy (the Silver Hand and the Dawnguard against the night). Alliance: real.
// Sworn: an alliance that held long enough to become blood.
enum class AllianceTier : std::uint8_t { Pact, Alliance, Sworn };
// Envoys: one leader courted the other. CommonEnemy: a war or a rising power pushed them together. SharedDefeat: both
// lost to the same enemy. PlayerThreat: the player hit both. Champion: a titled victor's fame won it. Lore: it stood
// when the world began. Necessity: a dire threat forced two who don't like each other together. Quest: a game quest
// made it (Season Unending's armistice). Appended only: saved as numbers.
enum class AllianceOrigin : std::uint8_t { Envoys, CommonEnemy, SharedDefeat, PlayerThreat, Champion, Lore, Necessity, Quest };
// Spent: the threat that bound them is gone. FallingOut: an incident between their men broke a weak pact.
enum class AllianceEnd : std::uint8_t { Drift, Refused, Betrayal, NewLeader, Turned, Feud, Fell, Faded, Spent, FallingOut };

// ---- the table (data/alliances.json) -----------------------------------------------------------------------------------

// Something outfits stand for or against: hunting the undead, the Empire, Talos, coin, the Daedra...
struct Cause {
    std::string key;                    // "undead"
    float weight = 20;                  // how much sharing it binds (and opposing it divides)
    std::string forText;                // "the night's children", for chronicle lines: "sworn to <for>"
    std::string againstText;            // "hunting the undead": "sworn to <against>"
};

// One outfit's place in the alliance game.
struct OutfitStance {
    std::map<std::string, int> causes;  // cause -> -3 (sworn against) .. +3 (sworn to)
    int maxAllies = -1;                 // -1 = by kind
    std::vector<std::string> hatesRaces;  // peoples it will not stand beside (the Forsworn and the Nords)
    float diplomacy = 1.0f;             // how readily it sends envoys (the Thieves Guild deals; the Forsworn don't)
    std::string seat;                   // where envoys go ("Fort Dawnguard"); "" = no place named
};

// A lore tie or rift the causes don't capture: Maven Black-Briar's coin in the Thieves Guild, the White-Gold Concordat.
struct AllianceBond {
    std::string a, b;
    float affinity = 0;                 // added to (or taken from) the pair's affinity
    std::string why;
};

// An alliance that stands when the world begins (and how firm it is). Secret ones are known only to the two.
struct StartPact {
    std::string a, b;
    AllianceTier tier = AllianceTier::Pact;
    bool secret = false;
    std::string why;                    // "the White-Gold Concordat"
};

// A game quest's stage does something to alliances (alliances.json "questEvents"). The plugin polls these stages.
struct AllianceQuestEvent {
    enum class Effect : std::uint8_t { Pact, End, Strain, Firm };
    std::string quest;                  // editor ID, checked against the masters
    int stage = 0;
    bool orLater = true;                // the stage or any later one (a quest the player is already past)
    Effect effect = Effect::Pact;
    std::string a, b;                   // outfit keys; End/Strain/Firm with b "" = every alliance of a (or against `against`)
    std::string against;                // Pact: the common enemy; End: every alliance made against this one
    AllianceTier tier = AllianceTier::Pact;
    float strength = 25;                // Pact: how firm it starts; Strain/Firm: how much it loses or gains
    bool force = true;                  // Pact: whatever the numbers and the vetoes (the quest says so)
    bool holds = false;                 // Pact: held by the quest: incidents strain it but never end it; only a later event
                                        // (or the player's gold) does
    float turn = -1;                    // End: chance they turn on each other (-1 = by the usual rules)
    bool whileLoreLeaders = false;      // End: `text` and `turn` only while both sides' lore leaders live (Tullius and
                                        // Ulfric: the civil war isn't decided); otherwise `elseText` and no turning
    std::string text;                   // the chronicle line
    std::string elseText;
    std::string turnText;               // End: the line when they do turn ("The civil war resumes...")
};

// The tuning. Everything here is optional in the json; these are the defaults.
struct AllianceRules {
    float threshold = 28;               // affinity needed to court at all
    float allianceAt = 45;              // and to be a real alliance rather than an uneasy pact
    float swornAt = 65;                 // a sworn alliance may grow out of an alliance that held (trust, time)
    float breakBelow = 15;              // affinity under this wears trust down
    float minRelation = -15;            // no envoys below this relation; a common enemy relaxes it by commonEnemyRelief
    float maxGrievance = 45;
    float commonEnemyRelief = 20;       // a war or a shared enemy makes strange bedfellows: threshold and minRelation relax
    float playerThreatRelief = 20;      // the player hitting both
    float envoyChance = 0.035f;         // per outfit per day, at diplomacy 1
    float acceptScale = 40;             // the other side's yes: (affinity - threshold) / acceptScale, clamped
    float sharedEnemyBonus = 6, sharedEnemyCap = 18;
    float friendOfEnemyMalus = 6, friendOfEnemyCap = 18;
    float samePowerBonus = 18, powerClash = 14;
    float sameRaceBonus = 6, raceHate = 40;
    float relationShare = 0.3f, grievanceShare = 0.5f;
    float relationGain[3]{ 8, 18, 28 }; // what the alliance adds to the relation, by tier (taken back when it ends)
    float heatShare[3]{ 0.12f, 0.3f, 0.45f };  // share of the player's notoriety passed on to allies, by tier
    float askChance = 0.2f;             // a day, per running war: one side asks an ally for men
    float willing[3]{ 0.35f, 0.65f, 0.9f };    // the ally says yes, by tier
    float joinWarChance = 0.2f;         // sworn allies who hate the enemy may go to war beside them
    float standAidChance = 0.35f;       // a day: an ally sends men to one in its last stand (alliance or sworn)
    float coinAidChance = 0.08f;        // a day: an ally opens its strongbox to a poor friend
    float campShareChance = 0.05f;      // a day: a sworn ally gives a homeless friend one of its camps
    float jointNemesisChance = 0.3f;    // a nemesis riding out takes along one from an allied outfit
    float jointCrewChance = 0.4f;       // a warband takes men of an ally that also wants the player
    float avengerChance = 0.6f;         // an ally swears an avenger for a leader the player killed
    float betrayalChance = 0.0015f;     // a day per alliance, before temper and weakness
    float renounceChance = 0.3f;        // a new leader tears up his predecessor's pact
    int cooldownDays = 180;             // after a break, before the two would talk again
    int betrayalCooldownDays = 730;
    int refusedCooldownDays = 60;       // envoys turned away
    int sworeDays = 90;                 // an alliance must hold this long before it can become sworn
    // Strength (0..100): how firmly an alliance holds right now. It drifts toward
    //   trust x strengthTrust + affinity x strengthAffinity + tierStrength + bindStrength (the threat that made it is
    //   still there) + loreStrength (an old treaty) + up to ageStrength (years held) - uneasyStrength (some cause
    //   divides them), less the strain of recent incidents.
    float strengthTrust = 0.5f, strengthAffinity = 0.5f;
    float tierStrength[3]{ 10, 25, 40 };
    float bindStrength = 25, loreStrength = 20, ageStrength = 10, uneasyStrength = 15;
    float strengthPull = 0.1f;          // a day, the share of the gap to that target it closes
    float strainFade = 0.97f;           // a day, what is left of the strain of past incidents
    // Incidents: men of the two come to blows. A day: incidentChance x (1 - strength/100)^2 x (1 + what divides them).
    float incidentChance = 0.02f;
    float incidentStrain[2]{ 10, 25 };
    float fragileBelow = 25;            // under this, an incident may end it (FallingOut): chance 1 - strength/fragileBelow
    float spentChance = 0.04f;          // a day, once the threat is gone: (spentChance + (1 - strength/100) x spentChance)
    // Breaking can turn them on each other: turnOn[end] x (1 - strength/100) x (uneasy ? turnUneasy : turnEasy).
    // Order: Drift, Refused, Betrayal, NewLeader, Turned, Feud, Fell, Faded, Spent, FallingOut.
    float turnOn[10]{ 0.05f, 0.25f, 0.8f, 0.2f, 0.35f, 0, 0, 0, 0.45f, 0.7f };
    float turnUneasy = 1.5f, turnEasy = 0.5f;
    float turnWarChance = 0.2f;        // and, turned, go to war (never in a war the game's quests own)
    // Necessity: a dire threat (a brood or horde, or a foe half again as strong) lets two who'd never court ally anyway.
    float necessityRelief = 40;
    float direRatio = 1.5f;
    std::map<OutfitKind, int> maxAllies{ { OutfitKind::Army, 3 }, { OutfitKind::Order, 3 }, { OutfitKind::Guild, 2 }, { OutfitKind::Covert, 2 },
                                         { OutfitKind::Family, 2 }, { OutfitKind::Clan, 2 },  { OutfitKind::Gang, 2 },   { OutfitKind::Cult, 2 } };
};

struct AllianceData {
    std::map<std::string, Cause> causes;
    std::map<std::string, OutfitStance> outfits;   // by outfit key
    std::vector<AllianceBond> bonds;
    std::vector<std::pair<std::string, std::string>> never;  // pairs that will never stand together, whatever the numbers
    std::vector<std::pair<std::string, std::string>> rivalPowers;  // Power keys: their followers never warm to each other
    std::vector<StartPact> pacts;
    std::vector<AllianceQuestEvent> questEvents;
    AllianceRules rules;
    bool loaded = false;
};

// Loads alliances.json from the data folder. Missing file = no alliances (loaded stays false). Throws on a bad file.
AllianceData loadAllianceData(const std::filesystem::path& folder);

// ---- what is (saved) ---------------------------------------------------------------------------------------------------

// Two outfits that stand together. `of` is the one that asked.
struct Alliance {
    OutfitId of = kNoOutfit, with = kNoOutfit;
    PersonId by = kNoPerson;            // who won it: an envoy's leader, or a titled champion
    float delta = 0;                    // what it added to the relation (taken back when it ends)
    std::int64_t since = 0;
    bool outfitTied = true;             // the outfits' own pact, not one man's fame (a champion's fades with him)
    AllianceTier tier = AllianceTier::Pact;
    AllianceOrigin origin = AllianceOrigin::Envoys;
    std::string cause;                  // the shared cause it was sworn over ("undead"); "" = none in particular
    OutfitId against = kNoOutfit;       // the common enemy it was made against, if any
    bool againstPlayer = false;         // made to hunt the player
    bool secret = false;                // known only to the two (Black-Briar coin in the Ragged Flagon)
    bool revealed = false;              // a secret one that came out (allies seen fighting side by side)
    float trust = 50;                   // 0..100: help given raises it, refusals and drift wear it down; at 0 it ends
    float strength = 50;                // 0..100: how firmly it holds now (trust, affinity, tier, the threat, age; World::allianceStrength)
    float strain = 0;                   // incidents lately: taken off the strength, fading
    bool uneasy = false;                // some cause divides them, or necessity made it: easily broken, and may turn ugly
    float feudBelow = -45;              // a relation under this is blood: it ends (Feud). Set from where they started.
    std::string quest;                  // "MQ302:300": the quest event that made it
    bool held = false;                  // a quest holds it together: incidents strain it, never end it
    PersonId leaderOf = kNoPerson, leaderWith = kNoPerson;  // whose word it was: a new leader weighs it again
    int aidOf = 0, aidWith = 0;         // times each side came through
    WarId askedWar = 0;                 // the last war one side asked the other about
    static constexpr std::int64_t kNever = std::numeric_limits<std::int64_t>::min() / 4;  // hours: history runs below 0
    std::int64_t aidedStand = kNever;   // the last stand it already answered (Outfit::fate.since)
    std::int64_t lastCoin = kNever, lastWord = kNever;  // last strongbox opened, last word of the player passed on
    bool involves(OutfitId x) const { return of == x || with == x; }
    OutfitId other(OutfitId x) const { return of == x ? with : of; }
};

// Why two outfits feel the way they do about standing together (for tests, logs and the menu).
struct Affinity {
    float total = 0;
    float causes = 0, enemies = 0, powers = 0, race = 0, relation = 0, bonds = 0;
    std::string bestCause;              // the cause that binds them most
    bool uneasy = false;                // some cause divides them too
    std::string veto;                   // why they never would ("" = they might)
};

// A broken alliance is remembered for a while.
struct AllianceBreak {
    OutfitId a = kNoOutfit, b = kNoOutfit;
    std::int64_t until = 0;             // no envoys before this
    AllianceEnd why = AllianceEnd::Drift;
};

std::string_view toString(AllianceTier);
std::string_view toString(AllianceOrigin);
std::string_view toString(AllianceEnd);

}  // namespace gb
