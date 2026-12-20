#pragma once
// Letters between the player and the people of the world, carried by courier.
//
// The player writes from an inn or a town (where a courier can be hired): a peace offer, a threat, a pay-off, or a
// plain letter to someone he has met. Letters take game time to travel between holds; the recipient answers by
// temper, hate and traits (world_letters.cpp, tuning in rules_letters.h), and the answer comes back the same way.
// Friendly correspondents become pen pals who send their own news, nemeses sometimes write first, and other systems
// (favours, debts, faction standing) can post letters through LetterHooks without this file knowing about them.
#include "gb/types.h"

#include <functional>

namespace gb {

using LetterId = std::uint32_t;

enum class LetterKind : std::uint8_t {
    // the player writes
    Peace,    // an apology, gold optional
    Threat,
    PayOff,   // gold for a grudge
    Note,     // a plain letter to someone met
    // the world writes
    Reply,    // an answer to one of the player's letters
    News,     // a pen pal's news
    Taunt,    // a nemesis writes first
    Summons,  // an outfit that thinks well of the player asks for him
    Debt,     // a reminder of something owed (posted through LetterHooks)
    Ransom,   // a captor writes about a follower he holds (world_kidnap.cpp)
    Count
};
const char* toString(LetterKind k);

// How a recipient took one of the player's letters.
enum class LetterOutcome : std::uint8_t {
    None,       // not answered yet
    Accepted,   // peace made / gold taken and the grudge bought down
    Refused,    // gold, if any, sent back
    Insulted,   // refused, and angrier for it (the proud and money)
    Meeting,    // agrees to meet: an honest truce, or a trap
    BackedOff,  // a threat worked
    Angered,    // a threat made it worse
    QuitLife,   // frightened out of the life
    Warmed,     // a plain letter landed well; maybe a pen pal
    Cold,       // a plain letter to someone who wants nothing to do with you
    Silent,     // no answer at all (dead, gone, or won't write)
    Count
};
const char* toString(LetterOutcome o);

// What an answer does once it reaches the player (carried on the reply, so the courier tells it first).
struct LetterEffect {
    bool pending = false;
    LetterOutcome outcome = LetterOutcome::None;
    float grudge = 0;                 // + angrier, - bought down
    float regard = 0;                 // pen pal warmth
    float outfitHeat = 0;             // shown to his captain
    bool quitLife = false;
    bool meeting = false, trap = false;
    std::string meetHold, meetTown;
};

struct Letter {
    LetterId id = 0;
    LetterKind kind = LetterKind::Note;
    bool fromPlayer = false;
    PersonId person = kNoPerson;      // the other party (writer of a world letter, recipient of the player's)
    OutfitId outfit = kNoOutfit;      // Summons: which outfit
    int gold = 0;                     // sent with it (player letters) or enclosed (returned gold)
    std::string fromHold, toHold;
    std::int64_t sent = 0;
    std::int64_t arrives = 0;         // when the courier reaches the recipient's hold
    bool arrived = false;             // reached the recipient (an NPC answered it / it waits for the player's courier)
    bool collected = false;           // a world letter the player's courier has handed over
    bool read = false;
    LetterId replyTo = 0;             // a Reply: the player's letter it answers
    LetterOutcome outcome = LetterOutcome::None;  // player letters: how it was taken
    std::string subject;
    std::string body;
    LetterEffect effect;              // a Reply: what the answer does when it arrives
    std::string signer;               // who signs when no person writes ("the Broken Tusk gang"); "" = the writer
};

// An agreed meeting from a peace offer: honest (a truce while he waits) or a trap (an ambush where he named).
struct LetterMeeting {
    PersonId person = kNoPerson;
    std::string hold, town;
    std::int64_t until = 0;           // he waits until this hour
    bool trap = false;
    bool done = false;
};

// Someone who writes back now and then.
struct PenPal {
    PersonId person = kNoPerson;
    float regard = 0;                 // 0..100: how much he likes writing to the player
    std::int64_t lastLetter = 0;      // last letter either way
    std::int64_t lastNews = 0;        // newest chronicle hour already told
};

// What other systems may post or answer through the courier. Every hook is optional.
struct DebtNotice {
    PersonId creditor = kNoPerson;    // who writes
    int amount = 0;                   // coin owed (0 = a favour, not coin)
    std::string what;                 // "the room he paid for in Riften", "the loan of 300 septims"
};
struct LetterHooks {
    std::function<float(OutfitId)> standing;            // an outfit's standing with the player, -100..100 (summonses past rules)
    std::function<std::vector<DebtNotice>()> debtsOwed;  // what the player owes, for reminder letters
};

}  // namespace gb
