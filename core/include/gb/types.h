#pragma once
// Grudgeborn core types. Nothing here knows about Skyrim: the plugin maps
// game objects onto these ids.
#include <array>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace gb {

using PersonId = std::uint32_t;
using OutfitId = std::uint16_t;
using WarId = std::uint32_t;
constexpr PersonId kNoPerson = 0;
constexpr OutfitId kNoOutfit = 0xFFFF;

// ---- who a person is --------------------------------------------------------

enum class Race : std::uint8_t { Nord, Imperial, Breton, Redguard, Dunmer, Altmer, Bosmer, Orsimer, Khajiit, Argonian, Dragon, Falmer, Riekling, Count };

// Decides how he fights, whether he backs down, whether he talks, whether he forgives.
enum class Temper : std::uint8_t { Hothead, Proud, Cold, Coward, Greedy, Loyal, Drifter, Count };

// Each axis is -1..+1.
struct Traits {
    float warmth = 0;    // surly .. friendly
    float violence = 0;  // slow .. quick to violence
    float wits = 0;      // dim .. sharp
    float piety = 0;     // godless .. devout
};

enum Quirk : std::uint32_t {
    QDrunk = 1u << 0,
    QGambler = 1u << 1,
    QBraggart = 1u << 2,
    QTraitor = 1u << 3,
    QHonest = 1u << 4,
    QSuperstitious = 1u << 5,
    QSadist = 1u << 6,
    QFamily = 1u << 7,
    QSkoomaFiend = 1u << 8,
};

enum class BondKind : std::uint8_t { Sibling, Parent, Child, Cousin, Spouse, Friend, Rival };
struct Bond {
    BondKind kind;
    PersonId other;
};

// Rises over time; met by visiting the right place or doing the right thing.
struct Needs {
    float drink = 0, company = 0, worship = 0, coin = 0, violence = 0;  // 0..1
};

enum class GoalKind : std::uint8_t { None, Revenge, Rise, GetOut, Riches, Protect };
struct Goal {
    GoalKind kind = GoalKind::None;
    PersonId target = kNoPerson;  // for Revenge / Protect
};

struct Memory {
    std::int64_t hour;   // absolute game hour
    std::string what;
    float weight;        // fades toward 0; big ones stay
};

struct LifeEvent {
    int year;            // 4E year
    std::string text;
};

// ---- grudges against the player --------------------------------------------

enum class Hate : std::uint8_t { None, Resentful, Vengeful, Murderous };

enum class Offense : std::uint8_t {
    Insult, Brawl, Assault, ShotAt, Robbery, Theft, Pickpocket, Intimidate,
    HorseAttacked, HorseStolen, KilledFriend, KilledKin, KilledComrade, Spared,
    // kindness lowers the score
    Greeting, Gift, Help, Defused, Mercy,
    // a beaten man at the player's feet (world_mercy.cpp)
    KickedWhileDown, LootedWhileDown, Healed,
    Count
};

// ---- mercy: a beaten nemesis at the player's feet (world_mercy.cpp) ---------------

enum class HealKind : std::uint8_t { None, Spell, Potion };
enum class BeatenBy : std::uint8_t { Blade, Blunt, Arrow, Fire, Frost, Shock, Unarmed, Count };

// Marks for life a spared man may carry (Person::injuries, bit flags). Order matches rules::kInjuryWeights.
enum Injury : std::uint32_t {
    IScarredFace = 1u << 0, IOneEye = 1u << 1, ILimp = 1u << 2, IMaimedHand = 1u << 3, IBrokenJaw = 1u << 4, IBurned = 1u << 5,
};
constexpr int kInjuryKinds = 6;

// Everything the player did while he lay beaten. One report per defeat.
struct MercyReport {
    bool killed = false;       // finished off where he lay
    HealKind heal = HealKind::None;
    bool robbed = false;       // took anything from him
    int robbedValue = 0;       // septims' worth taken
    bool tookWeapon = false;   // took his weapon
    int strikes = 0;           // hit again without killing him (a kick, a punch)
    bool witnessed = false;    // his own people saw it
    // how the fight went
    BeatenBy beatenBy = BeatenBy::Blade;  // what put him down
    float playerHealth = 1.0f;            // the player's health share when he went down (low = a close fight)
    float fightSeconds = 30;              // from the first blow to his fall
};

enum class MercyOutcome : std::uint8_t {
    Killed,        // finished off
    Softened,      // the grudge fell
    Rested,        // barely moved, but he needs time before he can come again
    Humiliated,    // being spared fed his hatred
    Enraged,       // robbed or kicked while down: worse than before
    LifeDebt,      // owes his life and means it: he's done hunting you
    ResentedDebt,  // owes his life and hates you for it: honour holds his blade for a while
    Broken,        // a coward who has had enough: leaves the life
    Forgiven,      // let it go entirely
    // utterly beaten in a one-sided fight, rarely he abandons hope of ever harming the player himself:
    GaveUp,        // stops coming after you
    Devoted,       // in awe: worships you
    Schemer,       // won't face you again, pays others to (bounty hunters, gangs, assassins)
};

// What a nemesis does about the player after abandoning hope (Person::resolve).
enum class Resolve : std::uint8_t { Hunts, GaveUp, Devoted, Schemer };

enum class Debt : std::uint8_t { None, Sworn, Resented };

// ---- favours and debts between the player, people and outfits (world_favors.cpp) -----------------

// A side of a debt. Follower is reserved for the followers work (follower records).
enum class PartyKind : std::uint8_t { Player, Person, Outfit, Follower };
struct Party {
    PartyKind kind = PartyKind::Player;
    std::uint32_t id = 0;  // PersonId / OutfitId / follower id; 0 for the player
    static Party player() { return {}; }
    static Party person(PersonId p) { return { PartyKind::Person, p }; }
    static Party outfit(OutfitId o) { return { PartyKind::Outfit, o }; }
    bool isPlayer() const { return kind == PartyKind::Player; }
    bool operator==(const Party&) const = default;
};

// What the debt is for. Life: saved from death (and the mercy debts: sworn, resented).
enum class FavourKind : std::uint8_t { Life, Rescue, Bail, Gift, Healing, Service, Count };

// How a debtor pays the player back.
enum class Repayment : std::uint8_t {
    Hospitality,  // in the same inn: pays for your room or drink
    Information,  // warns you of an ambush, or tells you where a nemesis was seen
    Muscle,       // comes to your aid when you're ambushed nearby
    Influence,    // has standing in the hold: pays off your bounty, talks the guards down
    Coin,         // a gift
    Life,         // pulls you out of a fight you were losing
    Count
};

// One debt: debtor owes creditor `favour` points (0..200). Entries of the same pair and kind merge.
struct LedgerEntry {
    std::uint32_t id = 0;
    Party debtor, creditor;
    FavourKind kind = FavourKind::Service;
    float favour = 0;
    std::string origin;           // "saved him from the Forsworn near Markarth"
    std::int64_t made = 0;        // absolute hour
    std::int64_t lastRepaid = 0;  // 0 = never
    int repaid = 0;               // times paid back in part
    bool resented = false;        // owed, and hated for it (the proud spared): clears by saving the player once
};

// Moments the game asks debtors about (Simulation::moment).
enum class Moment : std::uint8_t { Inn, Arrest, NearDeath, Town };
struct MomentInfo {
    Moment kind = Moment::Inn;
    std::string hold;
    std::vector<std::uint32_t> nearby;  // game refs of the people around the player
    int bounty = 0;                     // Arrest: the player's bounty in this hold
};

// A coward who saw the player in his town paid a guard to name him for a crime he didn't commit.
struct FalseAccusation {
    PersonId by = kNoPerson;
    int bounty = 0;
    std::string text;
};

// A debtor paying the player back, for the game to carry out.
struct RepayAction {
    Repayment kind = Repayment::Coin;
    PersonId debtor = kNoPerson;
    std::uint32_t debtorRef = 0;  // his actor, if he is in the world
    std::string debtorName;
    std::string text;             // what the player is told
    int gold = 0;                 // Coin / Hospitality: septims for the player
    bool cancelAmbush = false;    // Information: the ambush is called off
};

struct OffenseContext {
    bool faceSeen = true;    // masked/hooded/unseen: no grudge
    bool witnessed = false;  // someone else saw it (word spreads)
    std::string hold;
};

// ---- outfits ------------------------------------------------------------------

enum class OutfitKind : std::uint8_t { Army, Gang, Clan, Cult, Order, Covert, Guild, Brood, Horde, Family };  // Brood: Alduin's dragons; Horde: Falmer, Rieklings; Family: Battle-Born...

enum class Tier : std::uint8_t { Leader = 0, Captain = 1, Lieutenant = 2, Soldier = 3, None = 255 };

enum class Agenda : std::uint8_t { Hold, Expand, Revenge, Riches, HuntPlayer, Purge };

enum class Notoriety : std::uint8_t { Unknown, Noticed, Wanted, Hunted, BloodFeud };

struct Camp {
    std::string name;
    std::string hold;
    std::string location;   // Skyrim Location editor ID, resolved by the plugin
    OutfitId holder = kNoOutfit;
    std::int64_t clearedUntil = 0;  // absolute hour; empty until then
    bool treasury = false;
    bool supplies = false;
};

// ---- the record of everything -------------------------------------------------

enum class EventKind : std::uint8_t {
    History, Birth, Death, Killed, Duel, Marriage, Jailed, Sick, Drunk, Robbery,
    Promotion, Shakeup, NewLeader, Feud, Flashpoint, WarDeclared, Battle, Truce, Peace,
    CampTaken, CampCleared, Grudge, Nemesis, Forgiven, PlayerDeed, Funeral, QuitLife,
    Rescue, Favour,
};

struct ChronicleEntry {
    std::int64_t hour;
    EventKind kind;
    std::string text;
    std::vector<PersonId> people;
    OutfitId a = kNoOutfit, b = kNoOutfit;
    std::string hold;
    bool player = false;
};

std::string_view toString(Race);
std::string_view toString(Temper);
std::string_view toString(Hate);
std::string_view toString(MercyOutcome);
std::string_view toString(FavourKind);
std::string_view toString(Repayment);
std::string_view toString(Notoriety);
std::string_view toString(Tier);
std::string_view toString(Offense);
std::string_view toString(EventKind);
std::string_view toString(OutfitKind);
std::string_view toString(Agenda);

}  // namespace gb
