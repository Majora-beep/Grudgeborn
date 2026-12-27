// The gameplay settings of the menu's Settings tab (data/settings_page.json): which lines of Grudgeborn.ini it offers, the
// values to pick from, and what the player picked. The picks are kept in a file of their own, so an update of the mod
// doesn't take them away, and are laid over the INI's text for whoever reads it (plugin/src/config.cpp). An INI line changed
// by hand after a pick wins: each pick remembers what the INI said then.
#pragma once

#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace gb {

// One line of an INI's text. A value ends at a comment (; or #); what follows it on the line is kept.
std::optional<std::string> iniGet(std::string_view text, std::string_view section, std::string_view key);
std::string iniSet(std::string_view text, std::string_view section, std::string_view key, std::string_view value);  // added if it isn't there
bool sameValue(std::string_view a, std::string_view b);  // "1" is "1.0", "Normal" is "normal"

class GameSettings {
public:
    struct Entry {
        std::string id, section, key;  // id "Section.Key"
        std::string label, hint, standard;  // standard: what an INI without the line means
        std::vector<std::pair<std::string, std::string>> choices;  // value, words; none: on or off (1 / 0)
    };
    struct Group {
        std::string name;
        std::vector<Entry> entries;
    };

    bool load(const std::string& json, std::string* error = nullptr);
    const std::vector<Group>& groups() const { return groups_; }
    const Entry* find(std::string_view id) const;

    void loadPicks(const std::string& json);  // what of it is still offered
    std::string picksText() const;

    bool pick(std::string_view ini, std::string_view id, const std::string& value);  // false: not offered. The INI's own value: no pick
    void clearPicks() { picks_.clear(); }
    std::string laidOver(std::string_view ini) const;  // the INI's text with the picks in it
    std::string pageText(std::string_view ini) const;  // JSON for the page

private:
    struct Pick {
        std::string value, was;
    };
    const Pick* live(std::string_view ini, const Entry& e) const;
    std::vector<Group> groups_;
    std::map<std::string, Pick, std::less<>> picks_;
};

}  // namespace gb
