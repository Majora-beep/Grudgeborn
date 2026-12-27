// The gameplay settings of the menu's Settings tab (gb/game_settings.h).
#include "gb/game_settings.h"

#include <cctype>
#include <cstdlib>

#include <nlohmann/json.hpp>

namespace gb {

using nlohmann::json;

namespace {

std::string_view trimmed(std::string_view v) {
    const auto a = v.find_first_not_of(" \t\r");
    return a == std::string_view::npos ? std::string_view{} : v.substr(a, v.find_last_not_of(" \t\r") - a + 1);
}

// Where the value stands in the text, or where a new line of that section would go.
struct Spot {
    std::size_t from = std::string_view::npos, to = 0;    // the value
    std::size_t sectionEnd = std::string_view::npos;      // after the section's last line that says anything
};

Spot spotOf(std::string_view text, std::string_view section, std::string_view key) {
    Spot s;
    bool in = false;
    for (std::size_t at = 0; at < text.size();) {
        const std::size_t nl = text.find('\n', at), end = nl == std::string_view::npos ? text.size() : nl;
        const std::string_view line = text.substr(at, end - at), code = line.substr(0, line.find_first_of(";#"));
        if (const auto t = trimmed(code); !t.empty() && t.front() == '[') {
            in = trimmed(t.substr(1, t.find(']') - 1)) == section;
            if (in) s.sectionEnd = nl == std::string_view::npos ? text.size() : nl + 1;
        } else if (in && !t.empty()) {
            s.sectionEnd = nl == std::string_view::npos ? text.size() : nl + 1;
            if (const auto eq = code.find('='); eq != std::string_view::npos && trimmed(code.substr(0, eq)) == key) {
                const auto raw = code.substr(eq + 1);
                const auto lead = raw.find_first_not_of(" \t\r");
                s.from = at + eq + 1 + (lead == std::string_view::npos ? 0 : lead);
                s.to = s.from + trimmed(raw).size();  // the last line of a key counts, as in the loaders
            }
        }
        at = end + 1;
    }
    return s;
}

std::optional<double> number(std::string_view v) {
    const std::string s(trimmed(v));
    char* end = nullptr;
    const double d = std::strtod(s.c_str(), &end);
    return !s.empty() && end == s.c_str() + s.size() ? std::optional(d) : std::nullopt;
}

}  // namespace

std::optional<std::string> iniGet(std::string_view text, std::string_view section, std::string_view key) {
    const Spot s = spotOf(text, section, key);
    return s.from == std::string_view::npos ? std::nullopt : std::optional(std::string(text.substr(s.from, s.to - s.from)));
}

std::string iniSet(std::string_view text, std::string_view section, std::string_view key, std::string_view value) {
    const Spot s = spotOf(text, section, key);
    std::string out(text);
    if (s.from != std::string_view::npos) return out.replace(s.from, s.to - s.from, value);
    const std::string line = std::string(key) + "=" + std::string(value) + "\n";
    if (s.sectionEnd != std::string_view::npos) {
        const bool open = s.sectionEnd > 0 && out[s.sectionEnd - 1] != '\n';  // the text ends without a line break
        return out.insert(s.sectionEnd, (open ? "\n" : "") + line);
    }
    if (!out.empty() && out.back() != '\n') out += '\n';
    return out + "[" + std::string(section) + "]\n" + line;
}

bool sameValue(std::string_view a, std::string_view b) {
    a = trimmed(a), b = trimmed(b);
    if (const auto x = number(a), y = number(b); x && y) return *x - *y < 1e-6 && *y - *x < 1e-6;
    return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(), [](unsigned char x, unsigned char y) { return std::tolower(x) == std::tolower(y); });
}

bool GameSettings::load(const std::string& text, std::string* error) {
    groups_.clear();
    try {
        for (const auto& g : json::parse(text, nullptr, true, true).at("groups")) {
            Group group{ g.at("name").get<std::string>(), {} };
            for (const auto& e : g.at("settings")) {
                Entry entry;
                entry.id = e.at("id").get<std::string>();
                const auto dot = entry.id.find('.');
                if (dot == std::string::npos) throw std::runtime_error(entry.id + ": not Section.Key");
                entry.section = entry.id.substr(0, dot);
                entry.key = entry.id.substr(dot + 1);
                entry.label = e.at("label").get<std::string>();
                entry.hint = e.value("hint", "");
                entry.standard = e.at("default").get<std::string>();
                if (e.contains("choices"))
                    for (const auto& c : e["choices"]) entry.choices.emplace_back(c.at(0).get<std::string>(), c.at(1).get<std::string>());
                group.entries.push_back(std::move(entry));
            }
            groups_.push_back(std::move(group));
        }
        return true;
    } catch (const std::exception& e) {
        groups_.clear();
        if (error) *error = e.what();
        return false;
    }
}

const GameSettings::Entry* GameSettings::find(std::string_view id) const {
    for (const auto& g : groups_)
        for (const auto& e : g.entries)
            if (e.id == id) return &e;
    return nullptr;
}

void GameSettings::loadPicks(const std::string& text) {
    picks_.clear();
    const json j = json::parse(text, nullptr, false, true);
    if (!j.is_object()) return;
    for (const auto& [id, p] : j.items())
        if (find(id) && p.is_object() && p.contains("value") && p["value"].is_string() && p.contains("was") && p["was"].is_string())
            picks_[id] = { p["value"].get<std::string>(), p["was"].get<std::string>() };
}

std::string GameSettings::picksText() const {
    json j = json::object();
    for (const auto& [id, p] : picks_) j[id] = { { "value", p.value }, { "was", p.was } };
    return j.dump(2);
}

const GameSettings::Pick* GameSettings::live(std::string_view ini, const Entry& e) const {
    const auto it = picks_.find(e.id);
    return it != picks_.end() && sameValue(iniGet(ini, e.section, e.key).value_or(e.standard), it->second.was) ? &it->second : nullptr;
}

bool GameSettings::pick(std::string_view ini, std::string_view id, const std::string& value) {
    const Entry* e = find(id);
    if (!e) return false;
    bool offered = e->choices.empty() && (value == "0" || value == "1");
    for (const auto& c : e->choices) offered |= c.first == value;
    if (!offered) return false;
    const std::string own = iniGet(ini, e->section, e->key).value_or(e->standard);
    if (sameValue(own, value)) picks_.erase(e->id);
    else picks_[e->id] = { value, own };
    return true;
}

std::string GameSettings::laidOver(std::string_view ini) const {
    std::string out(ini);
    for (const auto& g : groups_)
        for (const auto& e : g.entries)
            // A line the INI lacks is written too: whoever read a pick before has to hear that it is over.
            if (const Pick* p = live(ini, e); p || !iniGet(ini, e.section, e.key)) out = iniSet(out, e.section, e.key, p ? p->value : e.standard);
    return out;
}

std::string GameSettings::pageText(std::string_view ini) const {
    json groups = json::array();
    int changed = 0;
    for (const auto& g : groups_) {
        json list = json::array();
        for (const auto& e : g.entries) {
            const std::string own = iniGet(ini, e.section, e.key).value_or(e.standard);
            const Pick* p = live(ini, e);
            const std::string value = p ? p->value : own;
            changed += p != nullptr;
            json j{ { "id", e.id }, { "label", e.label }, { "hint", e.hint }, { "changed", p != nullptr } };
            if (e.choices.empty()) {
                j["on"] = !value.empty() && !sameValue(value, "0") && !sameValue(value, "false");
            } else {
                json c = json::array();
                bool known = false;
                for (const auto& [v, words] : e.choices) {
                    const bool on = !known && sameValue(v, value);
                    known |= on;
                    c.push_back({ { "value", v }, { "label", words }, { "on", on } });
                }
                // A number of the player's own in the INI: shown as it is, and there to be picked back.
                if (!known) c.push_back({ { "value", value }, { "label", value }, { "on", true }, { "own", true } });
                j["choices"] = std::move(c);
            }
            list.push_back(std::move(j));
        }
        groups.push_back({ { "name", g.name }, { "settings", std::move(list) } });
    }
    return json{ { "groups", std::move(groups) }, { "changed", changed } }.dump(-1, ' ', false, json::error_handler_t::replace);
}

}  // namespace gb
