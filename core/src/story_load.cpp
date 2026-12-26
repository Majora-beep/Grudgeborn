// data/player_story.json -> StoryData, and the chronicle's second person turned into the story's third.
#include "gb/story.h"

#include <cctype>
#include <fstream>
#include <nlohmann/json.hpp>
#include <stdexcept>

namespace gb {

using nlohmann::json;

StoryData loadStoryData(const std::string& file) {
    StoryData d;
    std::ifstream in(file, std::ios::binary);
    if (!in) return d;  // optional
    json j;
    try {
        j = json::parse(in, nullptr, true, /*ignore_comments*/ true);
    } catch (const std::exception& e) {
        throw std::runtime_error(file + ": " + e.what());
    }
    for (const auto& r : j.value("rules", json::array())) {
        StoryRule s;
        s.key = r.at("key").get<std::string>();
        s.text = r.at("text").get<std::string>();
        s.line = r.value("line", "deeds");
        s.plugin = r.value("plugin", "Skyrim.esm");
        s.quest = r.value("quest", "");
        if (auto st = r.find("stage"); st != r.end()) s.stages.push_back(st->get<int>());
        for (const auto& st : r.value("stages", json::array())) s.stages.push_back(st.get<int>());
        s.objective = r.value("objective", -1);
        s.global = r.value("global", "");
        s.value = r.value("value", 0.0f);
        if (auto x = r.find("deadRef"); x != r.end())
            s.deadRef = x->is_number() ? x->get<std::uint32_t>() : static_cast<std::uint32_t>(std::stoul(x->get<std::string>(), nullptr, 16));
        s.cell = r.value("cell", "");
        if (auto x = r.find("form"); x != r.end()) s.cellForm = static_cast<std::uint32_t>(std::stoul(x->get<std::string>(), nullptr, 16));
        if (!s.cell.empty() && !s.cellForm) throw std::runtime_error(file + ": rule " + s.key + " names a cell without its form");
        for (const auto& x : r.value("words", std::vector<std::string>{})) s.words.push_back(static_cast<std::uint32_t>(std::stoul(x, nullptr, 16)));
        for (const auto& x : r.value("said", std::vector<std::string>{})) s.said.push_back(static_cast<std::uint32_t>(std::stoul(x, nullptr, 16)));
        s.needs = r.value("requires", std::vector<std::string>{});
        s.needsAny = r.value("requiresAny", std::vector<std::string>{});
        s.unless = r.value("unless", std::vector<std::string>{});
        s.met = r.value("met", std::vector<std::string>{});
        if (auto h = r.find("history"); h != r.end()) {
            s.historyTitle = h->value("title", "");
            s.historyText = h->at("text").get<std::string>();
            s.historyHold = h->value("hold", "");
        }
        if (auto n = r.find("news"); n != r.end()) {
            s.newsTitle = n->at("title").get<std::string>();
            s.newsText = n->at("text").get<std::string>();
            s.newsHold = n->at("hold").get<std::string>();
            s.newsEverywhere = n->value("everywhere", false);
        }
        const bool any = !s.quest.empty() || !s.global.empty() || s.deadRef || !s.cell.empty() || !s.words.empty() || !s.said.empty();
        if (!any) throw std::runtime_error(file + ": rule " + s.key + " has nothing the game can check");
        if (!s.quest.empty() && s.stages.empty() && s.objective < 0) throw std::runtime_error(file + ": rule " + s.key + " names a quest but no stage or objective");
        d.rules.push_back(std::move(s));
    }
    for (const auto& r : j.value("stats", json::array()))
        d.stats.push_back({ r.at("key").get<std::string>(), r.at("stat").get<std::string>(), r.value("line", "deeds"), r.at("text").get<std::string>(), r.at("at").get<int>() });
    return d;
}

std::vector<LoreEvent> loadLoreHistory(const std::string& file) {
    std::vector<LoreEvent> out;
    std::ifstream in(file, std::ios::binary);
    if (!in) return out;  // optional
    json j;
    try {
        j = json::parse(in, nullptr, true, /*ignore_comments*/ true);
    } catch (const std::exception& e) {
        throw std::runtime_error(file + ": " + e.what());
    }
    for (const auto& e : j.value("lore", json::array()))
        out.push_back({ e.at("date").get<std::string>(), e.value("title", ""), e.at("text").get<std::string>() });
    return out;
}

namespace {

bool wordChar(char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '\''; }

std::string capFirst(std::string s) {
    if (!s.empty()) s[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(s[0])));
    return s;
}

}  // namespace

std::string storyThirdPerson(const std::string& text, const std::string& name) {
    std::string t = text;
    // A deed told as "You did X": the story leaves the subject out, like a person's story ("Killed Gorm.").
    if (t.rfind("You ", 0) == 0 && t.rfind("You and ", 0) != 0) t = capFirst(t.substr(4));
    std::string out;
    out.reserve(t.size() + 16);
    const std::string possessive = name + "'s";
    for (std::size_t i = 0; i < t.size();) {
        const bool start = i == 0 || !wordChar(t[i - 1]);
        if (start && (t[i] == 'y' || t[i] == 'Y')) {
            std::size_t j = i;
            while (j < t.size() && std::isalpha(static_cast<unsigned char>(t[j]))) ++j;
            std::string w = t.substr(i, j - i);
            for (auto& c : w) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            const bool cap = t[i] == 'Y';
            const bool atEnd = j >= t.size() || !wordChar(t[j]);
            std::string with;
            if (atEnd && (w == "you" || w == "yourself")) with = name;
            else if (atEnd && (w == "your" || w == "yours")) with = possessive;
            if (!with.empty()) {
                out += cap ? capFirst(with) : with;
                i = j;
                continue;
            }
        }
        out += t[i++];
    }
    return out;
}

}  // namespace gb
