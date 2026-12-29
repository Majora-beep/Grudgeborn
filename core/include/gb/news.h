#pragma once
// Word of mouth and the printed word: innkeepers' rumours and the regional broadsheets.
//
// Both are told from the chronicle. Nothing here invents events: a rumour or an article is a
// chronicle entry (or a living nemesis's whereabouts) retold with a teller's flavour. Picking
// weighs how recent, how notable and how close to the listener's hold an event is, and whether
// the player was in it. The player is rarely named: mostly "a stranger", "some sellsword".
//
// Determinism: every pick draws from an Rng seeded from the world seed and what is being asked
// (hold, issue number, how many rumours were told), never from the world's own Rng, so asking
// for news never changes how the world unfolds.
#include "gb/book_text.h"
#include "gb/jobs.h"
#include "gb/types.h"

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace gb {

class World;

// ---- the papers -----------------------------------------------------------------------------

struct Paper {
    const char* key;      // "bellman"
    const char* name;     // "The Eastmarch Bellman"
    const char* town;     // printed in
    const char* motto;
    std::vector<std::string> holds;  // the hold it covers (one each since 0.1.7)
};
const std::vector<Paper>& papers();
const Paper& paperFor(const std::string& hold);   // the paper sold in this hold (Whiterun's if unknown)
int issueNumber(std::int64_t hour);               // the issue on sale at this hour
std::int64_t issueHour(int number);               // when an issue came off the press
constexpr int kDaysPerIssue = 3;
constexpr int kBroadsheetPrice = 5;               // septims
constexpr int kIssuesKept = 6;                    // of each paper: what a courier still has in his bundle, eighteen days

// ---- rumours --------------------------------------------------------------------------------

struct Rumour {
    std::string text;
    EventKind kind = EventKind::History;
    std::int64_t hour = 0;            // when it happened
    std::string hold;                 // where
    float score = 0;
    bool aboutPlayer = false;
    bool namesPlayer = false;
    bool sighting = false;            // a nemesis seen nearby, not a chronicle entry
    std::size_t entry = static_cast<std::size_t>(-1);  // index into the chronicle (not a sighting)
    PersonId person = kNoPerson;      // the nemesis, for a sighting
};

// How worth telling an entry is to someone in `hold` at `now` (0 = not at all).
float rumourScore(const World& w, const ChronicleEntry& e, const std::string& hold, std::int64_t now);
// Every tellable thing for this hold, best first (chronicle entries and nemesis sightings), unphrased.
std::vector<Rumour> rumourCandidates(const World& w, const std::string& hold, std::int64_t now);
// One rumour for an innkeeper in `hold` to tell now. Avoids repeating the last few; remembers what it told.
std::optional<Rumour> tellRumour(World& w, const std::string& hold);

// Hops between holds by road (0 same hold, 1 neighbours...); 9 for unknown.
int holdDistance(const std::string& a, const std::string& b);
std::string holdTitle(const std::string& hold);   // "the Pale", "Whiterun Hold"

// ---- the broadsheet -------------------------------------------------------------------------

struct Article {
    EventKind kind = EventKind::History;
    std::string headline, dateline, body, quote;
    std::int64_t hour = 0;
    std::string hold;
    bool aboutPlayer = false;
    bool namesPlayer = false;
    std::vector<PersonId> people;     // who the story is about (the chronicle entry's people)
};

struct WantedNotice {
    PersonId person = kNoPerson;
    std::string name, outfit, deeds, lastSeen, postedBy;
    int reward = 0;
    bool nemesis = false;
};

struct FuneralNotice {
    PersonId dead = kNoPerson;
    std::string name, outfit;
    std::string hall;                 // "the Hall of the Dead in Whiterun"
    std::string hallTown;             // "Whiterun": the plugin matches the player's location against this
    std::int64_t hour = 0;            // rites begin (midday); they last until dusk
    std::vector<PersonId> mourners;   // kin and friends living when the notice was printed
    bool killedByPlayer = false;
    bool killed = false;              // not in his bed
    std::int64_t died = 0;            // 0 in issues printed before 0.1.6
};
constexpr int kFuneralFromHour = 12, kFuneralToHour = 20;
// The Companions' dead (docs/DESIGN.md "Burned on the Skyforge"): hallTown is kSkyforgeTown, and the rites begin at nightfall
// (kPyreFromHour) and last as long as the others, until the fire is down.
inline constexpr const char* kSkyforgeTown = "Skyforge";
constexpr int kPyreFromHour = 20;

struct Issue {
    std::string paper;                // key
    int number = 0;
    std::int64_t hour = 0;            // off the press
    std::string masthead;             // "THE EASTMARCH BELLMAN"
    std::string edition;              // "No. 1347. Middas, 19th of Last Seed, 4E 201. Five septims."
    std::vector<Article> headlines;   // the front page
    std::vector<Article> deeds;       // "The Stranger on the Roads": the player's doings
    std::vector<Article> seen;        // "Seen and Reported": one person each, by name, and what he was seen doing
    std::vector<Article> war;         // "From the Fronts"
    std::vector<Article> gossip;      // "Overheard in the Taverns"
    std::vector<WantedNotice> wanted;
    std::vector<FuneralNotice> funerals;
    std::vector<JobNotice> notices;   // "Work Offered" (World::postNotices)
};

// Builds an issue from the chronicle as it stood when the issue came off the press. Pure.
Issue makeIssue(const World& w, const Paper& paper, int number);
// The issue on sale in `hold` now; printed (and kept, so it reads the same later) on first ask.
const Issue& currentIssue(World& w, const std::string& hold);
// Prints one paper that has come off the press since it was last asked for, whether anybody buys it or not, and what was
// missed in between (a long journey, a long wait); true if there was one. Called every tick, so a back issue tells what was
// known on its day.
bool printDuePaper(World& w);
const Issue* findIssue(const World& w, const std::string& paper, int number);
BookText renderIssue(const Issue& issue, const World& w);
// The same issue as JSON for the broadsheet page (Magelight UI, menu.html gbPaper): masthead, motto, edition, the
// sections' stories, and the wanted and funeral notices worded as the book words them.
std::string issueJson(const Issue& issue, const World& w);

// The player heard a rumour / bought an issue: the officers named in it become known to him (World::heardOf). Kept
// apart from tellRumour and makeIssue, which never change the world.
void learnFromRumour(World& w, const Rumour& r, const std::string& hold);
void learnFromIssue(World& w, const Issue& issue);

// ---- funerals the player can attend ---------------------------------------------------------

struct FuneralGathering {
    FuneralNotice notice;
    std::vector<PersonId> mourners;   // who stands in the hall now (active, in Skyrim)
    PersonId nemesis = kNoPerson;     // a mourner who hates the player enough to make a scene
    std::vector<PersonId> softened;   // mourners whose grudge eased because the player paid respects
};
// The player is at the Hall of the Dead in `hallTown` at the world's current hour: if a printed
// funeral is under way there and has not played out, it plays out now (once).
// One of the Companions to be burned on the Skyforge this hour, printed or not.
std::optional<FuneralNotice> skyforgeRites(const World& w);
std::optional<FuneralGathering> attendFuneral(World& w, const std::string& hallTown);

// ---- saved state --------------------------------------------------------------------------------

struct NewsDesk {
    std::vector<Issue> issues;              // the last few per paper
    std::vector<std::string> bought;        // "bellman:1347"
    std::vector<PersonId> funeralsHeld;     // funerals that already played out
    std::vector<std::uint64_t> toldRecently;  // rumour keys, newest last
    std::uint32_t told = 0;                 // rumours told so far (salts the next pick)
    std::string playerName;                 // not saved: the plugin sets it each load ("" = never name)

    bool owns(const std::string& paper, int number) const;
};

}  // namespace gb
