#pragma once
// Witnesses and investigations (world_witness.cpp, docs/DESIGN.md "Witnesses and investigations").
//
// A kill by the player (or a follower) no longer reaches the world at once. Who saw it decides who knows:
//   * the victim's own comrades saw it  -> they know as soon as the fight is over (if one of them lives to tell);
//   * a bystander saw it                -> he walks to the victim's outfit and tells them (reports_, like crimes);
//   * nobody                            -> the man is missing; his outfit sends a search party after a while; if they
//                                          find the body they investigate, and the clues decide whom they blame.
// Everything that waited on "they know" (heat, kin, followers' blame, the town's opinion) lands when the case is
// resolved, scaled by how sure they are. Other systems (jobs, wipe-outs) listen through World::addKillHook.
#include "gb/follower.h"
#include "gb/types.h"

#include <string>
#include <vector>

namespace gb {

using KillCaseId = std::uint32_t;

// Someone the game saw looking at the kill (or at the player near it).
struct KillWitness {
    PersonId person = kNoPerson;    // a Grudgeborn person, if he is one
    std::uint32_t gameRef = 0;
    std::string name;
    Temper temper = Temper::Drifter;
    OutfitId outfit = kNoOutfit;    // his outfit (the victim's own: a comrade)
    float metres = 0;
    bool sawKill = true;            // false: saw the player nearby, not the blow (a sighting)
    bool sawFace = true;            // false: hooded, masked, at night, invisible...: a figure, not a face
    std::vector<std::string> wore;  // what the killer wore, as "Plugin.esm:LocalId" (armour forms); keywords below
    std::vector<std::string> woreKeywords;
};

// What the game measured at the moment of death: the killing weapon and how.
struct KillClues {
    std::string weaponForm;                 // "Skyrim.esm:0CADE9": weapon or spell of the killing blow ("" unknown)
    std::string ammoForm;                   // arrow or bolt that killed him
    std::vector<std::string> keywords;      // keywords of the weapon and ammo (editor IDs)
    std::string weaponName;                 // "Forsworn Sword"
    bool shout = false, spell = false, ranged = false, unarmed = false;
    bool werewolf = false, vampireLord = false;  // the killer in beast form
    bool inTown = false;                    // died inside a town (found fast, bodies not eaten)
    bool interior = false;                  // died indoors (not eaten, but searched later)
};

// The game's look at a kill. scanned = false (older code, other backends): the world knows at once, as before.
struct KillSight {
    bool scanned = false;
    std::vector<KillWitness> witnesses;
    KillClues clues;
};

enum class KillState : std::uint8_t {
    Reported,   // someone saw it and is on his way to tell (reports_); resolved when he gets there
    Missing,    // nobody saw; his people will miss him (searchAt)
    Searching,  // a search party is on its way (foundAt)
    Known,      // they know who did it (or think they do: blamedOutfit)
    Unsolved,   // body found, nobody blamed
    Lost,       // never found: missing for good
};
std::string_view toString(KillState s);

// Something left on or beside the body, or done to it, that changes what a search party finds.
enum KillMark : std::uint32_t {
    KLooted = 1u << 0,       // the player took things from the body
    KAmmoTaken = 1u << 1,    // ...including the arrows or bolts in it
    KHidden = 1u << 2,       // dragged away from where he fell
    KGone = 1u << 3,         // ash, eaten, disintegrated, deleted: nothing left to find
    KEaten = 1u << 4,        // beasts got to him (the sim decides, out in the wilds)
    KPlayerSeenThere = 1u << 5,  // the search party found the player at the body
};

// One investigation item: a clue they found and whom it pointed at.
struct CaseClue {
    std::string text;
    OutfitId outfit = kNoOutfit;  // kNoOutfit + player: the player
    bool player = false;
    float weight = 0;
};

struct KillCase {
    KillCaseId id = 0;
    PersonId victim = kNoPerson;
    OutfitId outfit = kNoOutfit;        // his outfit at death (kNoOutfit: only kin and friends will miss him)
    Blame truth;                        // who really did it
    std::string hold;
    std::int64_t killed = 0;
    KillState state = KillState::Missing;
    std::uint32_t marks = 0;            // KillMark
    KillClues clues;
    std::vector<std::string> planted;   // items the player left on/beside the body ("Plugin.esm:LocalId"), keywords mixed in
    std::vector<std::string> plantedKeywords;
    // what reached them
    std::vector<std::string> disguise, disguiseKeywords;  // what faceless witnesses saw the killer wear
    int sightings = 0;                  // people who saw the player near, not the kill
    bool facelessSeen = false;          // a witness saw the kill, not the face
    // the search
    std::int64_t searchAt = 0, foundAt = 0;
    int tries = 0;
    std::vector<PersonId> searchers;
    bool inGame = false;                // the game put the search party in the world: wait for it to arrive
    // the verdict
    std::int64_t resolved = 0;
    bool blamedPlayer = false;
    OutfitId blamedOutfit = kNoOutfit;  // another outfit took the blame (a frame, or the world got it wrong)
    float confidence = 0;               // 0..1: how sure they are (scales heat, standing, kin)
    std::string how;                    // "his comrades saw it", "a witness", "Forsworn arrows in him"...
    std::vector<CaseClue> found;        // what the investigation turned up
    bool applied = false;               // the consequences have landed
    bool townKnows = false;             // the town where he died has heard it was the player (its standing moved)
    bool nemesisKill = false;           // a follower killed his own nemesis (his fame, once known)
    bool kinTold = false;               // his kin already heard and took it up (World::cheatsDeath, before his head was off)
};

// One of an outfit's unnamed men killed by the player (World::recordUnnamedKill with sight). Counted toward its losses
// (and a wipe-out) only when his comrades tell, or when they miss him.
struct UnnamedLoss {
    OutfitId outfit = kNoOutfit;
    std::string hold;
    std::int64_t due = 0;
    bool seen = false;                       // a comrade saw the player do it (if one lives to tell: heat too)
    std::vector<PersonId> witnessPersons;
    std::vector<std::uint32_t> witnessRefs;  // dropped as they die (World::witnessDied)
};

// data/witness.json: clues that point at the player or at an outfit.
struct Signature {
    std::vector<std::string> forms;
    std::string keyword;
    std::string clue;                   // shout | spell | werewolf | vampirelord | unarmed
    bool onWeapon = true, onArmour = false, onPlanted = true;
    bool player = false;
    std::string outfit;
    float weight = 0;
    std::string text;
};
struct WitnessData {
    std::vector<Signature> signatures;
    std::vector<std::string> common;    // keywords of weapons everyone carries
};

// A search party the game may show: the men, the body, when they get there.
struct SearchView {
    KillCaseId caseId = 0;
    PersonId victim = kNoPerson;
    std::uint32_t bodyRef = 0;          // the corpse (the victim's last game reference)
    std::string outfitKey, victimName, hold;
    std::int64_t foundAt = 0;           // game hour the sim has them reach the body
    std::vector<PersonId> men;
};

}  // namespace gb
