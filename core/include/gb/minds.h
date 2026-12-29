#pragma once
// Minds (docs/DESIGN.md "Everyone you meet has a mind"): the small brain of anyone the player has come near, the game's
// named people included. His nature, what he needs, what he has seen the player do or heard of him, and so whether he
// likes or fears him. Whoever comes to matter becomes a Person of the world and keeps it all. The sim is
// core/src/world_minds.cpp, the game plugin/src/minds.cpp, the words data/minds.json.
#include "gb/street.h"
#include "gb/types.h"

#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace gb {

using MindId = std::uint32_t;
inline constexpr std::uint32_t kMindFigure = 0x40000000u;  // whom the menu's 3D figure shows: kMindFigure | MindId (as gb/follower.h)

// What he saw the player do, or heard of. Saved as numbers: append only.
enum class Saw : std::uint8_t {
    Met, Talked,
    Blade,           // walked about with a weapon drawn
    Beast,           // a werewolf, a vampire lord
    Sneak, Hurt,     // crept about; was badly wounded
    KilledFoe, KilledInnocent, KilledFriend, Dragon,
    Struck, StruckMe, Stole, Threat, Bribe,
    Coin, Gift, Drink, Healed, Rescue, Alms, Looted, Spared,
    Count
};
std::string_view toString(Saw s);  // the key in data/minds.json ("killed_foe")

struct MindMemory {
    Saw what = Saw::Met;
    std::int64_t hour = 0;
    float weight = 0;                   // fades; below a little it is forgotten
    int count = 1;                      // the same again within a day
    std::string place, who;             // where; to whom
    std::string from;                   // who told him ("" = he saw it himself)
};

// Someone he is close to, or can't stand: from the game's own records (a wife, a friend, a foe), or grown since.
struct MindTie {
    std::uint32_t ref = 0, base = 0;    // whichever is known
    float value = 0;                    // -100 hates him .. 100
    std::string word, name;             // "wife", "friend"; who
};

struct Mind {
    MindId id = 0;
    std::uint32_t ref = 0, base = 0;    // the game's reference and base (a reference made while playing can become someone else)
    std::string role;                   // the game's name for him: "Whiterun Guard", "Belethor"
    std::string name;                   // the name he gave the player ("" = not yet; never for the game's named people)
    bool named = false;                 // one of the game's (or a mod's) named people: keeps his name and his own life
    bool female = false, guard = false, child = false;
    Race race = Race::Nord;
    std::string outfit;                 // outfit key, "" none
    std::string hold, place;            // where he was last seen
    Temper temper = Temper::Drifter;
    Traits traits;
    std::uint32_t quirks = 0;
    Needs needs;
    float stress = 0;
    float moral = 0, courage = 0.5f;    // -1 wicked .. +1 good; 0 coward .. 1 foolhardy
    float regard = 0;                   // -100..100
    float fear = 0;                     // 0..100
    std::vector<MindMemory> memories;   // at most kMindMemories
    std::int64_t firstMet = 0, lastSeen = 0, thought = 0, spoke = -100000, gaveAt = -100000;
    int meetings = 0, talks = 0;
    std::vector<MindTie> ties;
    std::string work;                   // what the game has him do: "keeps an inn" ("" = nothing known)
    bool avenged = false;               // he has already paid someone to come for the player
    int bond = 0;                       // a named one: the game's own relationship rank with the player, -4 archnemesis .. 4 lover
    PersonId person = kNoPerson;        // he is this Person of the world (then his grudge and regard are the Person's)

    std::string displayName() const { return name.empty() ? role : name; }
};

// How the game has a named one stand to the player now: the menu asks, for everyone he met (Backend::mindNow).
struct MindNow {
    std::string name;                   // what the game shows for him ("" = he isn't to be found)
    int bond = 0;
};

std::string mindClause(const Mind& m, const MindMemory& x);  // "saw you cut down a bandit in Riverwood"

// Grudgeborn.ini [Minds]
struct MindRules {
    bool enabled = true;
    bool greetings = true;              // they speak to you, and of you, as you pass
    bool behaviour = true;              // gestures; the nameless walk up to you, back away, visit each other
    bool names = true;                  // a nameless one you talk to gives you his name
    bool gossip = true;                 // what they saw goes round
    bool titles = true;                 // they speak of the title you wear, and some do something about it; and of the others, not knowing they are yours
    bool moraBlessing = true;           // Hermaeus Mora helps his champion in a big fight, once a day, while that title is worn
    bool avenge = true;                 // who was close to someone the player killed holds it against him, once it comes out
    float chatter = 1.0f;               // how often something happens around you
};

struct MindGesture {
    std::string idle;                   // "Skyrim.esm:03EA32"
    float seconds = 3;                  // then he stops
};
struct MindData {
    std::map<std::string, std::vector<std::string>> lines;  // "greet.warm", "greet.warm.proud" -> what he says
    std::map<std::string, MindGesture> gestures;            // "wave" -> the game's animation
    std::vector<std::string> villains;                      // factions whose deaths nobody mourns
    std::map<std::string, std::string> jobs;                // the game's job factions -> "keeps an inn"
    bool loaded = false;
};
MindData loadMindData(const std::filesystem::path& folder);  // data/minds.json; missing: loaded = false (no minds)

// ---- across the seam ----

// Someone near the player, as the game sees him now.
struct MindSeen {
    std::uint32_t ref = 0, base = 0;
    std::string name, hold, outfit;     // the game's name for him; outfit: filled in by the sim
    std::vector<std::string> factions;  // villains' and jobs' (MindData)
    std::vector<std::string> outfitFactions;  // ActorInfo::factions: his outfit is found by them
    std::vector<MindTie> ties;          // the game's own relationships of a named one
    Race race = Race::Nord;
    bool named = false, female = false, guard = false, child = false;
    bool modAdded = false;
    float moral = 0, courage = 0.5f;    // his own AI data
    float metres = 0;
    bool sees = false;                  // the player is in his sight
    bool free = false;                  // nothing better to do: not talking, fighting, asleep, or in a scene
    bool movable = false;               // nameless, on his feet, and no quest wants him: he may be sent about
    bool sitting = false;
    std::optional<int> bond;            // a named one: the game's relationship rank with the player, if it was looked up
    float x = 0, y = 0;
    float health = 1;                   // a wounded one is tended (gb/street.h)
};

struct MindScene {
    double seconds = 0;                 // real time
    std::string place;                  // town, or hold outside towns
    bool settled = false;               // a town or a house: a drawn blade frightens people
    bool inn = false, indoors = false;
    bool blade = false, sneaking = false, beast = false, combat = false, talking = false, faceHidden = false;
    float health = 1;
    int gold = 0;                       // in the player's purse
    std::string dress;                  // what the player looks like: "heavy", "light", "robes"
    std::vector<std::uint32_t> foes;    // who fights the player now
    std::vector<BodySeen> bodies;       // the dead lying about
    std::vector<MindSeen> around;
};

// Someone killed by the player who is nobody in the world's own books (the game's named people): those close to him
// learn who did it at knownAt, if ever (0 = never).
struct MindDeath {
    std::uint32_t ref = 0, base = 0;
    std::string name, place, from;      // from: who told
    std::int64_t hour = 0, knownAt = 0;
};

enum class MindActKind : std::uint8_t {
    Speak,      // turns to the player (or to no one) and says it, with a gesture
    Approach,   // walks up to him first
    Visit,      // walks to `other` and they talk: line, then reply
    BackAway,   // keeps his distance
    Hurry,      // runs off
    // gb/street.h
    Attend,     // walks to `other` (a body, someone hurt) and stands or kneels there for `seconds`
    Rob,        // the same, and goes through the dead one's pockets
    Tend,       // the same, and `other` is the better for it (0: the player)
    Carry,      // the same, and the body is taken away
    Room,       // everybody in `also` turns to look at the player; he says it
    Pick,       // comes up to the player, takes `gold` from his purse and is off
};
struct MindAct {
    std::uint32_t ref = 0, other = 0;
    MindActKind kind = MindActKind::Speak;
    std::string who, line, gesture;
    std::string otherWho, reply;        // Visit; Speak: said to `other`, who stands by
    bool atPlayer = true;               // he looks at the player
    bool urgent = false;                // something just happened: now, whatever else goes on
    int gold = 0;                       // he hands this over (Pick: takes it)
    // gb/street.h
    double seconds = 0;                 // Attend and the like: how long he stays
    std::string item;                   // he hands this over: "Skyrim.esm:034C5D"
    std::string itemName;
    std::vector<std::uint32_t> also;    // Room
    StreetAsk ask;                      // Approach: once he has said it he wants an answer (ask.id != 0)
};

}  // namespace gb
