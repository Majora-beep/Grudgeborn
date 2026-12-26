#pragma once
// The titles the player can wear, one at a time (data/titles.json, core/src/world_titles.cpp, docs/DESIGN.md "Wearing a
// title"): shown under his figure, spoken of by the people he passes, and thrown in his face by those who come for him.
#include <cstdint>
#include <filesystem>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace gb {

struct StoryTitle {                     // given by the game's own quests
    std::vector<std::string> keys;      // player_story.json rules: any of them done
    std::string title, kind, hold, how;
    std::vector<std::string> also;      // and every one of these
};
struct TitleKind {
    std::vector<std::string> lines;     // minds.json "greet.title.<this>"
    std::string mood;                   // what it does to them; "" = words only
    bool away = false;                  // spoken of outside its own hold too
};
struct TitleData {
    std::vector<StoryTitle> story;
    std::map<std::string, std::string> outfits;     // outfit key -> kind of the title for wiping it out ("faction" if not here)
    std::map<std::string, std::string> milestones;  // title as shown -> kind
    std::map<std::string, TitleKind> kinds;
    bool loaded = false;
};
TitleData loadTitleData(const std::filesystem::path& folder);  // data/titles.json; missing: loaded = false

// One the player has earned.
struct PlayerTitle {
    std::string title;                  // as a sentence says it: "the Butcher of Riverwood"
    std::string kind, key;              // "thane", "thane_whiterun"; "faction", "forsworn"
    std::string foe;                    // what that outfit's friends call him instead ("" none)
    std::string how;                    // how he came by it
    std::vector<std::string> holds;     // where it is known (hold or town); empty = everywhere
    std::int64_t hour = 0;
    std::string shown() const;          // "Butcher of Riverwood"
};
std::string bareTitle(std::string_view title);  // without a leading "the "

}  // namespace gb
