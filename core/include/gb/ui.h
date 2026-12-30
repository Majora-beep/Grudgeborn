#pragma once
// What Grudgeborn's own UI shows, as plain read-only data (docs/DESIGN.md "The UI").
//
//   * In the world: a small name card when the player aims at someone close who knows him (NameCard), and a
//     title card when a nemesis turns up (TitleCard). Nothing stays on the HUD.
//   * When something happens: one line top-left, rate-limited by the game layer; each line carries a Notice level
//     and Minor ones are never shown (GameApi::notice).
//   * Everything else in one menu: five tabs (Nemeses, Factions, Chronicle, Letters, You) plus Settings.
//
// The Simulation seam hands these out (backend.h); menuJson / menuBook below turn them into what the game layer
// draws, so the plugin stays a thin painter and any backend that fills the views gets the same menu.
#include "gb/book_text.h"
#include "gb/types.h"

#include <cstdint>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace gb {

class Simulation;
struct ChronicleEntry;
struct NoticeCategory;

// How loud a line is. Minor: the log only. Normal: queued, one every few seconds. Major: jumps the queue.
// Prompt: the player must act on it now (a beaten man at his feet, a letter just sent): shown at once, never dropped.
enum class Notice : std::uint8_t { Minor, Normal, Major, Prompt };
std::string_view toString(Notice n);
// How loud a chronicle entry is (player deeds and grudges are heard, the world's daily life is not).
Notice noticeLevel(const ChronicleEntry& e);

namespace ui {

// Aiming at someone close who knows the player. Strangers get none: the game's own name prompt shows the name
// Grudgeborn gave them.
struct NameCard {
    std::string name;                 // "Grimvar Mead-Belly"
    std::string outfit;               // "the Forsworn" ("" = none)
    std::string rank;                 // "Captain" (his place in his outfit; "" = none)
    std::string line;                 // "remembers you robbed him" ("" = nothing between him and the player)
    std::string hate;                 // "Vengeful" ("" = no hatred: a debtor, a friend)
    bool nemesis = false;
    int level = 0;                    // his level (world_levels.cpp); 0 = levels off
};

// A nemesis turns up: shown once per encounter, like the game's location-discovered card.
struct TitleCard {
    std::string name;                 // "Grimvar"  (full name without epithet)
    std::string epithet;              // "Mead-Belly", "the Bold" ("" = none)
    std::string display;              // "Grimvar Mead-Belly": how the game names him
    std::string subtitle;             // "Nemesis - Captain of the Forsworn"
    std::string line;                 // "You robbed him on the road. Third meeting."
    std::string taunt;                // what he says as he comes (data/taunts.json "intro"; "" = nothing fits)
    std::string join;                 // the same when the player is already fighting ("join")
    std::uint32_t person = 0;         // who he is (for his portrait)
    std::string temper;               // "Proud": how the camera shows him
    bool rival = false;               // a big one (murderous hate, a fourth meeting, a leader, the title's holder): shown even mid-fight
};

// One row of the Nemeses tab: someone who holds something against the player (or one of his companions).
struct NemesisRow {
    std::uint32_t person = 0;
    std::string name, outfit, rank;   // rank: "Captain" ("" = none)
    std::string hate;                 // "Murderous" .. "Resentful", or "Grudge" below hatred
    float grudge = 0;                 // 0..1 of the way to his worst
    std::string why;                  // "you robbed him"
    std::string lastSeen;             // hold or town ("" = unknown)
    std::string status;               // "hunting you", "mending", "honour-bound", "gave up", "schemes", "presumed dead", "dead", "jailed"
    bool nemesis = false, alive = true;
    bool met = false;                 // the player has met him (a companion's enemy may be only a name to him)
    bool known = false;               // met, or known by sight (a famous lore leader): his figure is never blacked out
    bool named = false;               // some facts known (World::known Named or better)
    int facts = 0, factsTotal = 0;
    int encounters = 0, defeats = 0, mercies = 0, scars = 0, threat = 1;
    std::string against;              // "" = the player; else the companion he hates ("Lydia")
    bool female = false;
};

// One thing the player may know about a man (World::knowsFact): "???" in the menu until he learns it.
struct FactRow {
    std::string key;                  // "look", "wounds", "resist", "temper", "faith", "haunt", "secrets", "kin", "style", "heirloom", "routine"
    std::string label;                // "Look"
    std::string text;                 // "" while unknown
    bool known = false;
    int tone = 0;                     // -1 a weakness to use, +1 a strength to beware, 0 neither
};

// His life story: the page behind a row.
struct PersonPage {
    std::uint32_t person = 0;
    std::string name, epithet, outfit, rank, race, temper, trade, faith, patron, home, age;
    std::string hate, status, debt;   // debt: "owes you his life" / "owes you, and hates it" / ""
    std::vector<std::string> marks;   // injuries and scars: "one eye", "a limp", "3 scars"
    std::vector<std::string> remembers;  // what he holds against the player (or for him), weightiest first
    std::vector<std::string> story;   // "4E 198: Joined the Forsworn."
    std::vector<std::string> kin;     // "brother Hrolf (dead)"
    int encounters = 0, defeats = 0, mercies = 0, scars = 0, threat = 1;
    float grudge = 0;                 // 0..1 of the way to his worst
    bool nemesis = false, alive = true, met = false, female = false;
    bool known = false;               // met, or known by sight (a famous lore leader, clues)
    bool named = false;
    std::vector<std::string> leads;   // how the player came to know of him without meeting him
    std::vector<FactRow> facts;       // everything there is to learn, known or not
    int beatPlayer = 0;               // times he left the player beaten
    std::vector<std::string> took;    // what he took from the player and still holds: "Ebony Sword", "312 gold"
    std::string title;                // the title he holds ("" = none), and its fame
    int fame = 0;
    int factsKnown = 0;
    std::string why;                  // "you robbed him" ("" = nothing)
    // his skills and level (world_levels.cpp): 0 = levels off
    int level = 0, levelGained = 0;   // gained: since the world began
    float levelProgress = 0;          // 0..1 toward the next
    std::vector<std::pair<std::string, int>> skills;  // his best skills, best first
    std::string trains;               // what his kit trains: "One-Handed, Block, Heavy Armor"
    std::vector<std::string> life;    // one of the townsfolk: his work, his evenings, just now (world_lives.cpp)
    std::vector<std::pair<std::string, std::string>> diary;  // what befell him lately: date, text (newest first)
};

// One outfit that knows the player.
// One seat in an outfit's chain of command (the Factions tab's tree).
struct ChainLink {
    std::uint32_t person = 0;         // 0: a lore leader the sim doesn't play, or an empty seat
    std::string name, rank;           // name with epithet; rank: "Leader", "Captain", "Lieutenant", "" (a sworn soldier)
    std::string fullName, epithet;    // the card's two lines: "Odilon Marchand" / "the Scarred"
    std::string hate;                 // what he holds against the player ("" = nothing he has shown)
    std::string state;                // the card's status word: the hate, else "Owes you", "Hurt", "Stranger", ""
    std::string line;                 // one line about him and the player: "remembers you robbed him" ("" = none)
    int threat = 1;                   // 1..5 stars: rank, his might from fights with the player, scars, nemesis
    bool nemesis = false, met = false, vacant = false, owes = false, female = false;
    bool known = false;  // known by sight (met, Ulfric and the jarls, or clues enough): his figure, never blacked out
    bool named = false;  // some facts known, not his look
    int facts = 0, factsTotal = 0;  // facts known of everything there is to learn
    // The chain of command (world_chain.cpp): who he answers to, whose bodyguard he is, his shield-brother.
    std::uint32_t under = 0, guardOf = 0, sworn = 0;
    std::string role;                 // "Bodyguard of Thonar", "Answers to Hroki", plus "Shield-brother of Ulf" ("" = none)
};

// Someone of the outfit who is dead.
struct FallenLink {
    std::uint32_t person = 0;
    std::string name, epithet, rank;  // rank he held when he died ("" = a sworn soldier)
    bool byPlayer = false;            // the player killed him
    std::int64_t hour = 0;            // when he died (newest first)
};

struct FactionRow {
    std::string key, name, kind;
    bool known = false;               // the player learned of them, or all Skyrim knows them (world_discovery.cpp)
    std::string standing;             // notoriety: "Unknown" .. "Blood Feud"
    float heat = 0;                   // 0..100
    std::string favour;               // "they owe you (40)", "you owe them (25)", ""
    float owesYou = 0, youOwe = 0;
    std::string leader;
    int named = 0, men = 0;
    std::string holds;                // "the Reach, Falkreath Hold"
    std::vector<std::string> wars;    // "at war with the Silver-Blood over the Reach"
    std::vector<std::string> camps;   // "Bleakwind Bluff (the Reach)"
    std::vector<std::string> perks;   // "safe haven", "guards look away", "10% off"
    std::string away;                 // "gone to Hammerfell" ("" = here)
    std::string wealth;               // "rich", "getting by", "poor"
    std::string supplies;             // "well supplied", "short of supplies", "starving"
    std::string lastStand;            // "gone to ground at Bleakwind Bluff", "cornered at ..." ("" = standing)
    bool power = false;               // a Power (Psijics, a Prince, a Divine): favour, not grudges
    int members = 0;                  // people of his the player has met
    std::vector<ChainLink> chain;     // leader, captains, lieutenants (empty seats included), then the named soldiers
    // the strength bars, 0..1 each
    std::string strengthWord;         // "Strong", "Holding", "Weakened", "Weak", "Broken"
    float strength = 0;               // men + named against what it started with
    float ground = 0, menShare = 0, money = 0, supplyShare = 0;
    std::vector<FallenLink> fallen;   // newest first, at most 24
    int fallenCount = 0;              // all of them
};

// One line of the Chronicle tab: news from the holds since the player came to Skyrim. Simulation only; never history.
struct ChronicleItem {
    std::string day, text;            // "20th", one incident of a collapsed row
};
struct ChronicleRow {
    std::int64_t hour = 0;            // the newest incident
    std::string date;                 // "Tirdas, 20th of Last Seed, 4E 201" (the book fallback)
    std::string day;                  // "20th"
    std::string month;                // "Last Seed, 4E 201": the divider it sits under
    std::string kind;                 // the EventKind
    std::string icon;                 // icons.js: skull, dagger, fang, sword, defect, flag, tower, crown, brand, star...
    std::string mark;                 // "" plain, "red" a death that matters, "gold" news that changes the map, "tan" the player's
    std::string text;                 // short: "The Imperial Legion and the Forsworn clash"
    std::string detail;               // the rest, shown when opened ("A killing in a tavern.")
    std::string hold, holdKey;        // "Falkreath Hold" / "Falkreath"; "Skyrim" / "" for news with no one place
    bool player = false;
    std::vector<ChronicleItem> items; // a collapsed row's incidents, newest first (empty for a single one)
};

// One event of Skyrim's history: the curated lore before the game (data/history.json) or a canon event of the game's
// own quests since (rules with "history" in data/player_story.json).
struct HistoryRow {
    std::int64_t hour = 0;            // 0 for the lore
    std::string date;                 // "4E 171"; "17th of Last Seed, 4E 201"; "by 3rd of Hearthfire, 4E 201"
    std::string day, month;           // during play: "17th", "Last Seed, 4E 201"
    std::string title, text, hold, holdKey;
    bool lore = false;                // before the game began
};

// One debt the player is party to.
struct LedgerRow {
    std::string debtor, creditor, kind, origin, made;
    float favour = 0;
    int gold = 0;                     // loans: septims owed
    std::string due;                  // loans: date
    bool playerOwes = false, resented = false;
};

// Someone the player met (world_minds.cpp).
struct MetRow {
    std::uint32_t figure = 0;         // kMindFigure | MindId, or his PersonId
    std::uint32_t person = 0;         // his page, if the world knows him
    std::string name, role, place, seen;   // seen: the day he last saw the player
    std::string feeling, tone;        // "likes you"; "good", "bad", "fear" or ""
    std::string temper, mood;         // "hot-headed"; "wants a drink"
    std::string bond;                 // the game's own relationship with the player: "Confidant" ("" = none)
    int opinion = 0, fear = 0, meetings = 0, talks = 0;
    bool female = false, named = false;
    struct Note { std::string date, text; };
    std::vector<Note> memories;       // what he knows of the player, strongest first
    std::vector<std::string> life;    // his work, his evenings, just now (world_lives.cpp)
    std::vector<Note> diary;          // what befell him lately
    std::vector<Note> ties;           // date: "friend", "wife", "can't stand"; text: who
};

struct TalkRow { std::string date, town, text; };  // what a town says (world_feuds.cpp)

struct FollowerRow {
    std::string name, title, display; // display: "Lydia Dragonbane"
    bool withPlayer = false;
    std::string home, standing, nemesis;
    int kills = 0, namedKills = 0, scars = 0, days = 0, downs = 0;
    // the Followers tab
    std::uint32_t figure = 0;         // whom the menu's 3D figure shows: a PersonId, or kFollowerFigure | id
    bool female = false;
    std::uint32_t nemesisPerson = 0;
    std::string held;                 // taken: "held by the Broken Tusk gang at Halted Stream Camp"
    std::string wounded;              // laid up until this day
    bool rattled = false;             // shaken after being held
    int dragonKills = 0, nemesisKills = 0, mercies = 0, robberies = 0, kidnapped = 0;
    struct Place { std::string name, word; };
    std::vector<Place> places;        // what each hold thinks of him
    struct Foe { std::uint32_t person = 0; std::string name, outfit, hate; };
    std::vector<Foe> hunters;         // who swore to make him pay
    struct Note { std::string date, text; };
    std::string awaySince, awayUntil; // the last time apart: from this day, to this ("" = he is still away)
    int awayDays = 0;
    std::vector<Note> away;           // what happened to him then, newest first
    std::vector<Note> story;          // the rest of what he did, newest first
};

// A job the player was offered or took (world_jobs.cpp), as the Jobs section shows it.
struct JobRow {
    std::uint32_t id = 0;
    std::string state;                // "offered", "active", "done", "failed", "refused", "expired", "betrayed"
    std::string kind;                 // "contract", "escort"... (the type's name)
    std::string employer;             // the outfit, or "" for a personal job
    std::string giver;                // who brought it
    std::uint32_t giverPerson = 0;
    std::string text, why, hold, item, deadline, note;  // note: "bring back what you found", "you carry six bottles..."
    int reward = 0;
    bool personal = false;
    std::string difficulty;           // "easy", "fair", "hard", "deadly"
    bool tracked = false;             // in the quest log: his to choose (World::trackJob)
    // The card: its title, what is to be done now, and what the player knows so far.
    std::string title, objective;
    std::string giverRole;            // "Steward of the Broken Tusk", "smith in Whiterun"
    int daysLeft = -1;                // whole days until the deadline (0 = today); -1 = none
    std::uint32_t mark = 0;           // the one it is about: his face, if the player knows it
    std::string markName, markRole;
    bool markKnown = false, markDead = false;
    std::vector<std::string> notes;
};

// A time the player went down (world_defeat.cpp).
struct DefeatRow {
    std::string date, what, victor, hold;  // what: "robbed and left", "taken captive"...
    std::uint32_t victorPerson = 0;
};

// Who holds the title of the one who beat the Dragonborn (world_title.cpp).
struct TitleRow {
    std::uint32_t holder = 0;         // 0 = no one
    std::string name, epithet, outfit, since;
    int fame = 0, passes = 0, admirers = 0;
    bool band = false, female = false, gateOpen = false;  // gateOpen: the Greybeards have trained the player; the title can be taken
    std::vector<std::string> knownIn;
};

// Reputation (gb/alignment.h): the KOTOR-style page beside the player's figure.
struct AlignRow {
    std::string name, rank;
    std::string word;                 // outfits: "won't hire you", "hunts you", "admires you"...
    int believed = 0;                 // -1000..1000
    bool heard = false;               // anyone there knows anything
    bool here = false;                // the hold the player is in
    int shift = 0;                    // what he did there (or the faction's own feeling), on top of the overall reputation
    bool favoursBad = false;          // a faction that favours a bad name (bandits, vampires, cults: leaning < 0)
};
struct AlignDeedRow {
    std::string date, what, hold;
    int delta = 0;                    // what it did to the true score
    bool known = false;               // anyone knows (false: only you know, so far)
};
// What people know of him, one fact. kind: who, arm, voice, skill, with, deed, crime, wanted; icon: the arm or the skill
// ("greatsword", "Smithing"); note: the weapon's name, how good he is ("Master"), "the Dragonborn".
struct KnownRow { std::string kind, icon, text, note; };
struct AlignPage {
    bool on = false;                  // the system is loaded and switched on
    int truth = 0;                    // what he really is, hidden deeds and all: -1000 reviled .. 1000 revered
    int overall = 0;                  // his overall reputation (the slider): the truth less what no one knows
    std::string rank, line;           // his overall rank and its sentence
    std::string trueRank;             // the truth's rank (shown when it differs: only he knows)
    std::string stanceMale, stanceFemale;  // his overall rank's stance for the figure (AlignRank), "" his own idles
    int band = 0;                     // -3 .. 3
    std::string hereHold, hereRank;   // what the hold he stands in believes
    int here = 0;
    bool hereHeard = false;
    std::vector<std::string> ranks;   // gauge marks, revered to reviled
    std::vector<int> rankMins;
    std::vector<AlignRow> holds, outfits;
    std::vector<AlignDeedRow> deeds;  // newest first
    std::vector<std::string> titles;  // names his deeds earned him
    std::vector<KnownRow> known;      // what people at large know of him (world_public.cpp); empty = nothing at all
    bool seenFight = false;           // enough have watched him fight to speak of it
};

struct PlayerPage {
    std::vector<JobRow> jobs;         // offered and active first, then the latest finished
    std::vector<std::string> bounties;   // contracts on the player: "the Dark Brotherhood, paid by ..., 2 crews sent"
    int jobsDone = 0, jobsFailed = 0;
    std::vector<DefeatRow> defeats;   // newest first
    int defeatCount = 0;
    std::string captive;              // "" or "Held by the Forsworn at Bard's Leap Summit since ...; ransom 500"
    TitleRow title;
    std::vector<std::string> titles;  // what the world calls the player (favours, oaths: "Oathbreaker")
    struct Wearable { std::string title, how, foe; };
    std::vector<Wearable> wearable;   // every title he can wear (gb/titles.h)
    std::string worn;                 // the one he wears ("" none)
    std::vector<std::string> earned;  // titles earned by wiping outfits out: "Shield of the Reach (in the Reach; ...)"
    std::vector<std::string> wipedOut;   // "the Forsworn, wiped out 17th of Last Seed, 4E 201 (42 fallen)"
    std::vector<std::string> openGround; // ground the wiped left: "the Reach (from the Forsworn): taken by the Silver-Blood"
    std::string mainQuest;
    int crimesSeen = 0, reported = 0, silenced = 0, rescues = 0, charity = 0, heals = 0, campsCleared = 0, kindnesses = 0;
    std::vector<std::string> visited; // holds the player has been to (the Chronicle's filter)
    AlignPage align;                  // the player's reputation
};

// The menu's settings (Grudgeborn.ini [UI], overridden by what the player changes in the menu).
enum class NoticeShow : std::uint8_t { All, Important, Off };
struct Settings {
    bool nameCard = true, titleCard = true;
    bool repGauge = true;             // the gauge that shows his reputation move ([UI] bReputation)
    bool quiet = false;               // only the nemesis title card (and prompts the player must act on)
    NoticeShow noticeShow = NoticeShow::All;  // [Notices] sShow: all | important | off (prompts always show)
    std::string noticePos = "topleft";        // [Notices] sPosition: topleft | topright | top | bottomleft | bottomright
    float noticeSeconds = 5.0f;               // [Notices] fSeconds: how long a line stays (a banner half as long again)
    std::string talkPos = "top";              // [Notices] sTalkPosition: the balloons people speak in; as noticePos, and bottom
    float talkSeconds = 5.0f;                 // [Notices] fTalkSeconds
    std::set<std::string> noticeOff;          // categories switched off ([Notices] <key>=0, or the menu)
    float noticeGap = 4.0f;           // seconds between two lines
    std::uint32_t menuKey = 0x16;     // DIK_U: bound by no vanilla control and no mod config in LoreRim (K is: two mods)
    bool gamepadHold = true;          // hold Start on a gamepad to open the menu (a tap still opens the Journal)
    float holdSeconds = 0.5f;
    std::string theme = "norden";    // [UI] sTheme: the pages' look, a folder of Data/Magelight/Grudgeborn/themes (norden, edge, nordic, oathvein, veldun, paper, dark, classic)
    // What the squad map leaves out (menu, World > Squads: the row of filters), any of kMapFilters. Beasts are most of what
    // is out there, so they start hidden.
    std::set<std::string> mapHide{ "beast" };
    static constexpr const char* kMapFilters[]{ "bandits", "guards", "warband", "travellers", "beast", "dragon", "friend", "neutral", "foe", "old" };
    bool shows(Notice n) const { return n == Notice::Prompt || (noticeShow != NoticeShow::Off && !quiet && n != Notice::Minor); }
    bool shows(const NoticeCategory& c, Notice n) const;  // notices.cpp: the category on, and loud enough for sShow
    bool showsNameCard() const { return nameCard && !quiet; }
    bool showsRepGauge() const { return repGauge && !quiet; }  // its own switch: sShow is about the lines
    bool showsTitleCard() const { return titleCard; }  // quiet keeps it
};

// The whole menu as JSON, for the HTML menu (data/ui/menu.html). Built only from the Simulation's views, so any
// backend gets the same menu. `xrayLines`: the last N X-ray entries.
std::string menuJson(const Simulation& sim, const Settings& s, std::size_t chronicleMax = 250, std::size_t xrayLines = 40);
std::string pageJson(const PersonPage& p);
std::string cardJson(const NameCard& c);
std::string cardJson(const TitleCard& c);
// Without Magelight UI the menu opens in the game's Book Menu: the same content, as pages.
BookText menuBook(const Simulation& sim, std::size_t chronicleMax = 40);

}  // namespace ui
}  // namespace gb
