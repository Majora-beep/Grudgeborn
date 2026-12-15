#pragma once
// People changing outfits: who an outfit will take at all (admission, strict per outfit), what pushes a man to leave
// his life and what pulls him toward an outfit, and the powers some ranks bring (the Circle's werewolf blood).
// The table is data/recruitment.json; the rules are core/src/world_recruit.cpp, tuning core/src/rules_recruit.h.
#include "gb/jobs.h"
#include "gb/types.h"

#include <filesystem>
#include <functional>
#include <map>
#include <optional>

namespace gb {

// A blood a person can carry: given by an outfit (the Circle, the Frostmoon pack, a coven), kept for life unless cured.
enum class BloodKind : std::uint8_t { None, Werewolf, Werebear, Vampire };
std::string_view toString(BloodKind);
std::optional<BloodKind> bloodFromString(std::string_view);

// Deeds that open some doors (CallDeed bits in Calling::deeds).
enum CallDeed : std::uint32_t {
    DKilled = 1u << 0,      // has killed a man (a duel to the death, a murder, a battle)
    DSacrament = 1u << 1,   // performed the Black Sacrament
    DSought = 1u << 2,      // sought out by the Brotherhood (a killing that was noticed)
    DTheft = 1u << 3,       // light fingers: robbery, theft
    DOutlaw = 1u << 4,      // has a price on his head somewhere
};

// What recruitment keeps on a person (saved in the "recruit" block, by person id).
struct Calling {
    BloodKind blood = BloodKind::None;
    OutfitId bloodFrom = kNoOutfit;     // who gave it (the Circle's outfit, the pack, the coven)
    int bloodYear = 0;
    bool bloodKnown = false;            // seen turning: the secret is out
    bool cured = false;                 // carried the blood once and was cleansed of it
    std::uint32_t deeds = 0;            // CallDeed bits
    float want = 0;                     // 0..1: poverty and debt, a lost trade or home (pushes toward banditry)
    OutfitId formerOutfit = kNoOutfit;  // the outfit he left last
    std::int64_t joinedAt = 0;          // hour he joined his present outfit (0 = born to it)
    bool deserter = false;              // walked out on an outfit that hunts its deserters
    bool spy = false;                   // still reports to formerOutfit
    bool outlaw = false;                // took to banditry with no outfit (plain bandits have none)
    std::string lair;                   // ...and where ("Valtheim Towers")
    bool newLook = false;               // his outfit is not the one his game base was made for: every spawn wears the new one
    std::int64_t lastTurned = -100000;  // last time he turned into the beast where someone could see
    bool any() const {
        return blood != BloodKind::None || cured || deeds || want > 0 || formerOutfit != kNoOutfit || joinedAt || deserter || spy || outlaw || newLook;
    }
};

// Who an outfit (or a rank in it) takes at all. Every field that is set must pass; the soft factors only decide among
// those who do. Each rule carries its lore reason ("why") for the data, the logs and the tests.
struct Admission {
    bool never = false;                         // a people, not a membership (the Falmer), or ranks the game fixes
    std::string neverWhy;
    std::vector<Race> races;                    // allowed races (empty = any)
    std::string racesWhy;
    std::vector<Race> racesNot;                 // never these races
    std::string racesNotWhy;
    std::map<Race, std::vector<std::string>> raceHolds;  // that race only if born in one of these holds
    std::vector<Race> rareRaces;                // rare exceptions, only for the devout of rareFaith (Stormcloak non-Nords)
    std::string rareFaith;
    float rareChance = 0;
    bool spouseAnyRace = false;                 // a member's spouse passes the race rule (orc wives)
    std::vector<std::string> homeHolds;         // must be born in one of these holds (any race)
    std::string homeWhy;
    bool bloodOnly = false;                     // kin or in-law of a member, never a stranger
    std::string bloodWhy;
    BloodKind turnedOnly = BloodKind::None;             // only those it turned itself (covens: through World::turnedBy)
    std::string turnedWhy;
    BloodKind turns = BloodKind::None;                  // joining is being turned (the Frostmoon pack): every recruit gets it
    float werebearShare = 0;                    // ...and this share of them a werebear instead
    std::string turnsWhy;
    std::vector<BloodKind> bloodNot;                // carriers of these bloods are refused
    std::string bloodNotWhy;
    std::vector<std::string> faiths;            // allowed faiths: names, "divines", "princes"
    float minPiety = -1;                        // ...and at least this devout
    std::string faithWhy;
    bool converts = false;                      // the lost (low piety, high stress or want) may be won over to faiths[0]
    std::vector<std::string> faithsNot;         // never these faiths...
    float faithNotDevout = -1;                  // ...held at least this devoutly (-1: at all)
    std::string faithNotWhy;
    std::uint32_t deeds = 0;                    // any one of these CallDeed bits
    std::string deedWhy;
    bool sponsor = false;                       // a member's word: kin or a friend inside
    std::string sponsorWhy;
    std::string test;                           // "magic", "voice", "honour": an entrance test against testBar
    float testBar = 0;
    std::string testWhy;
    QuestGate gate;                             // closed until this quest stage
    std::string gateWhy;
    bool lawful = false;                        // no outlaws, deserters or men with a price on their head
    bool pardons = false;                       // ...but a jailed man may serve instead of the block (the Legion)
    bool open() const { return !never; }
};

// A rank's own rule: who may reach it, and what reaching it gives (the Circle's blood).
struct RankRule {
    Tier tier = Tier::Captain;                  // reaching this tier or above
    Admission needs;
    BloodKind grants = BloodKind::None;
    std::string grantText;                      // story line: "Took the blood of the Circle in {year}."
    std::string why;
};

// How an outfit seeks people out (the soft side). Kind defaults in "kinds", per outfit in "outfits".
struct RecruitDef {
    Admission admit;
    std::vector<RankRule> ranks;
    float drive = 0;                            // effort per day to seek men out (0: they come, or not at all)
    bool warDrives = false;                     // drives harder in wartime (the civil war armies)
    bool pays = false;                          // a wage: pulls the poor
    bool huntsDeserters = false;
    bool takesOutlaws = true;                   // gangs, the Guild: a price on a man's head is no bar
    std::vector<std::string> holds;             // drive ground (empty = the outfit's own holds)
    std::map<Race, float> races;                // soft preference by race (x weight)
    std::map<std::string, float> faiths;        // soft preference by faith
    std::map<std::string, float> trades;        // soft preference by former trade
    std::map<Temper, float> tempers;            // soft preference by temper
    float violence = 0, wits = 0, piety = 0, warmth = 0;  // soft preference along each trait axis
    std::map<std::string, float> pushes;        // which pushes draw men here: want, grief, revenge, crime, faith, lost, grudge
    QuestGate boost;                            // after this quest stage its drive is multiplied by boostMult (the Guild's luck)
    std::vector<QuestGate> keepsOriginals;      // its original members never leave until one of these stages (its questline done)
    std::string keepWhy;
    float boostMult = 1;
    std::uint32_t seeksDeed = 0;                // its drive approaches only men with one of these deeds (the Brotherhood)
    std::string verb = "joined";                // "enlisted in", "was admitted to", "took up with"
    std::vector<std::string> lines;             // chronicle lines; {name} {outfit} {town} {from}
    std::string why;                            // the lore reason for the whole entry
    bool set = false;                           // the data named this outfit or kind
};

// A game quest stage that means one side won a battle (a fort taken in the civil war). The winner is the side the
// player fought for, read from his own joining quest.
struct WarEvent {
    std::string quest;
    int stage = 0;
    struct Side { QuestGate joined; std::string winner, loser; };
    std::vector<Side> sides;
    std::string text;                           // {winner} {loser}
};

struct RecruitData {
    std::map<OutfitKind, RecruitDef> kinds;
    std::map<std::string, RecruitDef> outfits;  // by outfit key
    std::map<std::string, std::vector<std::string>> lairs;  // hold -> bandit lairs (outlaws with no outfit)
    std::vector<std::string> poorTrades;        // trades that leave a man poor
    std::map<std::string, std::string> gear;    // outfit key (or "bandits") -> BGSOutfit editor ID for a recruit's new look
    std::vector<std::string> banditFactions;    // game factions of a man who took to banditry
    std::vector<WarEvent> warEvents;
    std::vector<QuestGate> gates() const;       // every quest stage the rules read (the plugin polls them)
};

// outfitKinds: every outfit's kind by key, so an outfit's entry can be laid over its kind's defaults.
RecruitData loadRecruitData(const std::filesystem::path& file, const std::map<std::string, OutfitKind>& outfitKinds);

// One person changing outfits (World::recruitHooks().onJoin, the chronicle, the tests).
struct JoinRecord {
    PersonId who = kNoPerson;
    OutfitId from = kNoOutfit, to = kNoOutfit;  // to == kNoOutfit with outlaw: took to banditry
    bool outlaw = false;
    std::string how;                            // "drive", "poverty", "sought", "marriage", "turned", "defected", "sponsor", "test"
    PersonId sponsor = kNoPerson;
    std::int64_t hour = 0;
};

struct RecruitHooks {
    std::function<void(const JoinRecord&)> onJoin;
    std::function<void(PersonId, BloodKind)> onBlood;   // given the blood (or cured: BloodKind::None)
};

}  // namespace gb
