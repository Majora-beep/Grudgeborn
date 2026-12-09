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
    Count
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
    // From the data (tools/resolve_forms.py), not saved:
    std::string form;        // "Skyrim.esm:01916F": the Location by plugin + local id (when editor IDs aren't loaded)
    std::string strongbox;   // the location's boss container ref, same notation ("" = the plugin looks for one)
    bool proposed = false;   // added by the resolver from the location's LocType keyword
    std::string dark;        // under the earth: "hive" (Falmer hive) or "ruin" (Dwemer ruin); "" = the surface
    std::string gateQuest, gateForm;  // a questline seals the place: closed until that quest is done ("" = always open)
    int gateStage = 0;                // the quest's "Complete Quest" stage (from the masters)
    // Saved (world_camps.cpp):
    OutfitId formerHolder = kNoOutfit;  // who held it before it was cleared or taken
    std::int64_t clearedAt = 0;         // when it was last emptied (0 = never)
    std::int8_t gameCleared = -1;       // the game's own cleared flag when the plugin last looked (-1 = not seen yet)
    std::vector<PersonId> knowers;      // treasury: the officers who know it is kept here
    int stocked = 0;                    // treasury: septims the plugin put in the strongbox and still in it
    int taken = 0;                      // treasury: septims the player took since it was stocked
    std::uint32_t strongboxRef = 0;     // treasury: the container the coin went into
    float suppliesLost = 0;             // share of the supply cache destroyed on this visit (0..1)
};

// A supply run between an outfit's camps (or from a town market to its supply camp), along the roads.
struct Caravan {
    std::uint32_t id = 0;
    OutfitId outfit = kNoOutfit;
    std::string from, to;               // camp names ("" from = a town market)
    std::string fromHold, toHold, fromTown;
    std::int64_t departs = 0, arrives = 0;
    int cargo = 0;                      // supplies it carries
    int coin = 0;                       // septims for the camp
    std::vector<PersonId> guards;
    enum class State : std::uint8_t { Underway, Arrived, Raided } state = State::Underway;
    OutfitId ambusher = kNoOutfit;      // a rival waiting on the road (decided when it sets out)
    bool encountered = false;           // the game put it in front of the player
    bool raidedByPlayer = false;
};

// ---- the record of everything -------------------------------------------------

enum class EventKind : std::uint8_t {
    History, Birth, Death, Killed, Duel, Marriage, Jailed, Sick, Drunk, Robbery,
    Promotion, Shakeup, NewLeader, Feud, Flashpoint, WarDeclared, Battle, Truce, Peace,
    CampTaken, CampCleared, Grudge, Nemesis, Forgiven, PlayerDeed, Funeral, QuitLife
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
std::string_view toString(Notoriety);
std::string_view toString(Tier);
std::string_view toString(Offense);
std::string_view toString(EventKind);
std::string_view toString(OutfitKind);
std::string_view toString(Agenda);

}  // namespace gb
