#pragma once
// The player's own life story (docs/DESIGN.md, "The player's story"), dated in Skyrim's calendar.
//
// Two sources. The game's quests: data/player_story.json is a table of rules (a quest stage done, a global, a dead
// reference, a house owned...) and the line each one writes, checked by the plugin every few seconds and reported in a
// StoryReport. And Grudgeborn's own chronicle: what it already writes about the player (nemeses, defeats, titles,
// wipe-outs, jobs done) is copied into the story as it is logged, never written twice.
#include "gb/types.h"

#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace gb {

// One rule of the table. The game decides whether it is true (StoryReport::done); requires / requiresAny / unless are
// decided by the world against what it has seen true before.
struct StoryRule {
    std::string key, line, text;
    std::string plugin = "Skyrim.esm";  // the master it comes from: skipped when that master is not loaded
    std::string quest;                  // quest editor ID
    std::vector<int> stages;            // any of these stages done (GetStageDone)
    int objective = -1;                 // or: this objective shown
    std::string global;                 // a game global (editor ID) ...
    float value = 0;                    // ... holding this value
    std::uint32_t deadRef = 0;          // a unique actor reference (local FormID in plugin) that is dead
    std::string cell;                   // an interior cell (editor ID, for the reader) the player owns ...
    std::uint32_t cellForm = 0;         // ... found by its local FormID in plugin (cells may not keep editor IDs in game)
    std::vector<std::uint32_t> words;   // or: all these words of power unlocked (local FormIDs in plugin)
    std::vector<std::uint32_t> said;    // or: any of these dialogue lines spoken (local FormIDs in plugin)
    std::vector<std::string> needs, needsAny, unless;  // the json keys "requires", "requiresAny", "unless"
    std::vector<std::string> met;       // the game's own leaders and officers this step brings the player face to face with
    // "history": the rule is also a canon event in Skyrim's history (the World tab's banners), told in the world's voice.
    std::string historyTitle, historyText, historyHold;
    bool history() const { return !historyText.empty(); }
    // "news": what the first papers after it print, that hold's or every one.
    std::string newsTitle, newsText, newsHold;
    bool newsEverywhere = false;
};

// One event of Skyrim's history before the game begins (data/history.json): canon, curated, never simulated.
struct LoreEvent {
    std::string date;                   // "4E 171", "3E 433", "Merethic Era"
    std::string title, text;
};

// A line when a misc stat (Game.QueryStat) first reaches a count.
struct StoryStat {
    std::string key, stat, line, text;
    int at = 0;
};

struct StoryData {
    std::vector<StoryRule> rules;
    std::vector<StoryStat> stats;
    std::vector<LoreEvent> lore;        // data/history.json, oldest first
};

// A canon event that happened in Skyrim during play: a rule with "history" first seen true (saved).
struct HistoryEntry {
    std::int64_t hour = 0;
    bool dated = true;                  // false: found already done after a load; `hour` is that day
    std::string key;                    // the rule
};

// One line of the player's story.
struct StoryEntry {
    std::int64_t hour = 0;              // absolute game hour (calendar.h)
    bool dated = true;                  // false: found already done when Grudgeborn first looked; `hour` is that day
    std::string key;                    // rule or stat key; "" for a deed copied from the chronicle
    std::string line;                   // "main", "dawnguard", ... or "grudgeborn" for the chronicle's deeds
    std::string text;                   // chronicle deeds keep the chronicle's words; storyLines() tells them in the third person
    EventKind kind = EventKind::History;  // chronicle deeds: what kind of entry it was
};

// What the plugin reports each poll: the keys whose condition holds right now, the misc stats it has answers for, the
// game's own date, and whether this is the first look since a load (quests found done then get no date of their own).
struct StoryReport {
    std::vector<std::string> done;
    std::map<std::string, int> stats;
    std::int64_t hour = 0;
    bool catchUp = false;
};

// A line as the menu shows it.
struct StoryLine {
    std::string date;                   // "17th of Last Seed, 4E 201", or "by 3rd of Hearthfire, 4E 201" when undated
    std::int64_t hour = 0;
    bool dated = true;
    std::string line;                   // the questline it belongs to ("main", "civilwar", "grudgeborn"...)
    std::string kind;                   // chronicle deeds: the EventKind ("Nemesis", "PlayerDefeated"...); "" for quests
    std::string text;
};

// data/player_story.json; a missing file gives an empty table (the story then holds only the chronicle's deeds).
StoryData loadStoryData(const std::string& file);
// data/history.json; a missing file gives none.
std::vector<LoreEvent> loadLoreHistory(const std::string& file);

// "You killed Gorm. He is now your nemesis." -> "Killed Gorm. He is now Ysolda's nemesis.": the chronicle speaks to the
// player; the story speaks of them. `name` replaces the other "you"s.
std::string storyThirdPerson(const std::string& text, const std::string& name);

}  // namespace gb
