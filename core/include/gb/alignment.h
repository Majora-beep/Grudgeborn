#pragma once
// The player's reputation, revered to reviled (docs/DESIGN.md "Reputation: what the player is known for").
//
// Two numbers, like KOTOR's gauge and more: his true alignment (what he really did, -1000 reviled .. +1000 revered; the
// menu's slider shows it) and his reputation, what each hold believes. A deed nobody saw moves the truth only, until
// it comes out (a body found, a witness talks); word of a known deed travels hold to hold by road, further and faster
// the more famous he is. Fame (gb/renown.h) is how widely he is known; this is what he is known for.
// People, outfits, merchants and speech checks answer what they believe, each by his own nature. Tables and tuning are
// data (data/alignment.json); every quest, stage and stat name there was checked against the masters.
#include "gb/types.h"

#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace gb {

constexpr float kAlignMax = 1000.0f;

// A step on the slider, good (+) to bad (-). Ranks are kept highest `min` first.
struct AlignRank {
    float min = 0;
    std::string name;   // "Paragon", "Dreaded"
    std::string line;   // one sentence for the menu ("Mothers name their sons after you.")
    // How his figure stands on the Reputation page at this rank: an animation file under Data\meshes (Phantasm's
    // idle hint, file:<path>), one for a man and one for a woman; "" stands him in his own idles.
    std::string stanceMale, stanceFemale;
};

// A kind of deed and what it weighs.
struct AlignDeedType {
    std::string key;
    float weight = 0;          // + good, - bad, before stickiness
    std::string what;          // "murdered someone": the menu's list and the chronicle
    bool atonement = false;    // weighs fully against a bad name (Stendarr's temple, the Vigilants, a cure)
    bool loud = false;         // the whole province hears of it at once (quest outcomes, a Prince's bargain)
    bool secret = false;       // starts hidden even when someone was there (contracts, cult rites)
    float discover = 0;        // a day: the chance an unseen deed comes out (a body found, a witness talks); 0 = never
    int discoverDays = 30;     // ...for this many days, then it stays buried
};

// A quest outcome that moves the needle. The plugin reports the keys of those that happened.
// exact: the stage itself must have run (Papyrus GetStageDone): choice outcomes are sibling stages, and a later stage
// often follows the choice, so "current stage >= stage" would match both branches. global/globalValue: also needs
// that global at that value (Vaermina's quest ends at 200 either way; DA16ErandurDead says which).
struct AlignQuest {
    std::string key, quest, plugin = "Skyrim.esm";
    int stage = 0;
    bool exact = false;
    // Was read as "current stage >= stage" before 0.2.1: a save may have counted it for another ending (quest mods add
    // their own, House of Horrors ends at 210 when Tyranus is saved). Such a one is taken back (alignmentTakeBack).
    bool recheck = false;
    std::string global;
    int globalValue = 0;
    std::string deed;          // AlignDeedType key; weight/what below override it when set
    float weight = 0;
    std::string what;
    std::string hold;          // where it was done; "" = wherever he is when it is seen
    std::vector<std::string> story;  // instead of a quest: player_story.json keys, all of them seen (what he said counts so)
};

// A misc stat (Game.QueryStat). The first time a save reports it, its count is the player's past (catch-up for saves
// made before this version); afterwards each increment is a deed, unless `live` is false (the crime witnesses handle
// those as they happen: Murders, Assaults, Items Stolen...).
struct AlignStat {
    std::string stat;          // exact name as SkyrimSE.exe has it ("Necks Bitten")
    std::string deed;
    float perCount = 0;        // catch-up weight per count (sign included)
    int cap = 0;               // counts beyond this add nothing to the catch-up
    bool live = true;
    bool once = false;         // any rise counts as one deed (a sum of gold, not a count)
};

// What people at large know of the player besides his name (world_public.cpp, docs/DESIGN.md "What people know of you").
struct PublicSkill {
    std::string key, what;     // the game's skill ("OneHanded"), what folk call it ("One-handed arms")
    // Seen: known once enough have watched him use it. Trade: once the work is good enough to be talked about. Thief:
    // once he is known for a thief.
    enum class How : std::uint8_t { Seen, Trade, Thief } how = How::Seen;
};
struct PublicCrime {
    std::vector<std::string> keys;  // deed keys counted together
    int min = 1;               // this many came out
    std::string what;          // "Murder"
};
struct PublicRules {           // data/alignment.json "known"
    float seenNeeded = 3;      // sights before people speak of it
    float memory = 200;        // past this many sights the counts are halved: what he does now outweighs the past
    float catchUp = 20;        // most sights an older save's X-ray log is worth
    int tradeMin = 50, thiefMin = 3;
    std::size_t maxSkills = 4, maxDeeds = 3;
    std::map<std::string, std::string> arms;           // "sword" -> "The sword"
    std::vector<PublicSkill> skills;
    std::vector<std::pair<int, std::string>> words;    // skill at least -> "Master", highest first
    std::vector<std::pair<std::string, std::string>> deeds;  // renown.json quest key -> "Slew Alduin", greatest first
    std::vector<PublicCrime> crimes;
    std::vector<std::string> thiefCrimes;
};

// The player fighting or casting before others, as the game saw it.
struct PublicSight {
    std::string kind;          // PublicRules::arms key ("bow", "fire"); "" none (a ward, a healing spell)
    std::string name;          // the weapon's own name
    std::string skill, armour; // the skills it shows ("Archery", "HeavyArmor"); "" none
    int witnesses = 0;
    bool masked = false;       // his face was covered: they saw someone
    bool voice = false;        // a Shout
};
struct PublicArm {
    float seen = 0;
    std::map<std::string, float> names;
};
struct PublicState {
    std::map<std::string, PublicArm> arms;
    std::map<std::string, float> skills;
    std::map<std::string, int> crimes;         // deed key -> how many came out
    float voice = 0;
    bool caughtUp = false;
};
struct PublicView {
    struct Arm { std::string key, what, name; };           // key: PublicRules::arms (its icon)
    struct Skill { std::string key, what, word; int level = 0; };
    bool heard = false;        // anyone knows anything
    std::string who;           // "A Nord woman"
    bool dragonborn = false, voice = false;
    std::vector<Arm> arms;
    std::vector<Skill> skills;
    std::vector<std::string> deeds, crimes, standsWith;
    std::vector<std::pair<std::string, int>> wanted;  // hold, gold
};

struct AlignData {
    bool loaded = false;
    PublicRules known;
    std::vector<AlignRank> ranks;                      // highest min first
    std::map<std::string, AlignDeedType> deeds;
    std::vector<AlignQuest> quests;
    std::vector<AlignStat> stats;
    std::map<std::string, float> leaning;              // outfit key -> -1 wicked .. +1 good
    std::map<std::string, float> kindLeaning;          // OutfitKind name ("Cult") -> default for outfits not named
    std::map<std::string, float> faithLeaning;         // deity ("Molag Bal", "Stendarr") -> -1..1
    std::vector<std::string> seesHidden;               // outfits that hear of every unseen bad deed (the Brotherhood)
    std::map<std::string, float> jobs;                 // job type -> weight when the player does it
    std::map<std::string, std::vector<std::string>> remarks;  // "<attitude>.<kind>" -> lines ("fear.threat")
    // stickiness and atonement
    float noticeMin = 5;             // a deed moving him this much or more is a notice; less: the notice history only
    float badScale = 1.0f;           // bad deeds count in full
    float goodScale = 0.8f;          // good deeds a little less
    float atoneScale = 0.35f;        // ...and a good deed against a bad name only this much (atonement deeds: goodScale)
    float atoneCapPerDay = 45;       // most a bad name can climb back in one day
    // word travelling
    float witnessReach = 0.75f;      // how firmly a hold believes a deed seen there (more witnesses: up to 1)
    float rumourReach = 0.35f;       // a deed known only by rumour (catch-up, a witness's tale)
    float hopFalloff = 0.6f;         // each road hop keeps this much of the belief
    float spreadPerDay = 0.18f;      // how far belief moves toward its target a day, at full fame
    float minFame = 0.25f;           // the least fame there is (a nobody's deeds still travel, slowly)
    int foldDays = 40;               // known deeds this old are folded into the holds' settled belief
    std::size_t keepRecent = 14;     // deeds kept for the menu's list
    float neutralBand = 150;         // |belief| below this: nobody has an opinion
    // the world's answer
    float priceSwing = 0.3f;         // largest markup or discount at full strength
    float speechSwing = 25;          // largest speech change (skill points) at full strength
    float hunterHeatPerDay = 2.5f;   // good outfits' heat toward a believed monster, a day at full strength
    float repeatBounty = 1.0f;       // extra bounty share at Dreaded (scaled by how bad his name is)
    // a hold's and a faction's own reputation: his overall reputation, moved at most areaMaxShift by what he has done
    // there (docs/DESIGN.md "Overall and area reputation")
    float areaMaxShift = 300;        // about one rank either way
    float areaDeedWeight = 1.5f;     // a known deed done in the hold counts this much more there
    float areaStandingWeight = 3.0f; // the hold's own standing (renown less infamy) per point
    float areaLikedWeight = 12;      // each of its people who think well of him (regard >= areaLikedRegard)
    float areaLikedRegard = 30;
    float factionRegardWeight = 3.0f;// a faction's regard for him (-100..100) per point
    float areaNoticeHours = 6;       // entering a hold again this soon after the last notice for it: no notice
};

// How someone feels about what he believes of the player.
enum class Attitude : std::uint8_t { Neutral, Admire, Trust, Fear, Dislike, Scorn, Count };
std::string_view toString(Attitude a);

enum class RemarkKind : std::uint8_t { Greet, Threat, Persuade, Barter, Count };
std::string_view toString(RemarkKind k);

// Who is reacting: a Grudgeborn person (World::natureOf) or any game NPC (the plugin reads his AI data: Morality,
// Confidence; his factions give the outfit).
struct Nature {
    float moral = 0;           // -1 wicked .. +1 good
    float courage = 0.5f;      // 0 coward .. 1 foolhardy
    bool proud = false;        // the proud scorn where others fear
    std::string outfitKey;     // "" none
    bool guard = false, merchant = false, fence = false, child = false;
    std::string hold;          // where he is
    std::uint32_t ref = 0;     // his reference: what he himself thinks of the player counts too (gb/minds.h)
};

struct Reaction {
    Attitude attitude = Attitude::Neutral;
    float strength = 0;        // 0..1
    float believed = 0;        // what he believes of the player (-1000..1000)
    std::string rank;          // the rank that belief falls in
    float price = 1;           // multiply what he charges (and divide what he pays)
    float persuade = 0;        // speech skill points for persuasion with him
    float intimidate = 0;      // ...and for intimidation
    std::string remark;        // a line for the kind asked ("" = says nothing)
};

// A deed the game saw (or the world worked out).
struct AlignContext {
    std::string hold, place;
    int witnesses = 0;         // people who saw him do it
    bool faceHidden = false;   // helmet or hood over the face: seen, but nobody knows it was him
    PersonId victim = kNoPerson;
    float scale = 1;           // weight multiplier (several counts at once)
    std::string what;          // overrides the deed's text
    bool rumour = false;       // known everywhere a little, nowhere firmly (catch-up)
};

// A deed on record. reach: hold -> how firmly that hold believes it (0..1). Hidden: nobody knows yet.
struct AlignDeed {
    std::uint32_t id = 0;
    std::string key, what, hold;
    float delta = 0;           // what it did to the truth
    std::int64_t hour = 0;
    bool hidden = false;
    bool masked = false;       // seen, but not known to be him
    bool loud = false;
    PersonId victim = kNoPerson;
    std::map<std::string, float> reach;
};

// The menu's list: the last deeds that moved the needle.
struct AlignLog {
    std::int64_t hour = 0;
    std::string what, hold;
    float delta = 0;
    bool known = false;
    std::uint32_t id = 0;      // the deed (0: folded or gone)
};

struct AlignmentState {
    float truth = 0;
    std::map<std::string, float> settled;      // hold -> belief from deeds folded in
    std::vector<AlignDeed> deeds;              // deeds still travelling or still hidden
    std::vector<AlignLog> recent;              // newest last
    std::map<std::string, int> stats;          // the counts last seen (catch-up done for those present)
    std::vector<std::string> quests;           // quest outcome keys already counted
    std::vector<std::string> watched;          // outcome keys this save has looked at: one new to it and long done is the past
    float atonedToday = 0;
    std::int64_t atoneDay = -1;
    std::uint32_t nextId = 1;
    std::vector<std::string> titles;           // what his deeds earned him: "the Butcher of Whiterun"
    std::map<std::string, int> placeKills;     // known murders by place (for the Butcher)
    float buried = 0;                          // hidden deeds never found out, dropped from the list (still in the truth)
    std::map<std::string, float> local;        // hold -> folded deeds done there (the area's own memory of him)
};

// One hold's (or outfit's) belief, for the menu.
struct AlignView {
    std::string name;
    float believed = 0;
    std::string rank;
    bool heard = false;        // anyone there knows anything
    float shift = 0;           // what he has done there, on top of his overall reputation
};

}  // namespace gb
