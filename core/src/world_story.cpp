// The player's own story (gb/story.h; docs/DESIGN.md, "The player's story"): lines from the game's quests, reported by
// the plugin against data/player_story.json, and the deeds Grudgeborn's chronicle already tells about the player.
#include "gb/world.h"

#include "gb/calendar.h"

#include <algorithm>
#include <array>
#include <nlohmann/json.hpp>

namespace gb {

using nlohmann::json;

bool World::storyHas(const std::string& key) const {
    return std::ranges::any_of(story_, [&](const StoryEntry& e) { return e.key == key; });
}

void World::storyReport(const StoryReport& r) {
    const std::set<std::string> now(r.done.begin(), r.done.end());
    auto seen = [&](const std::string& k) { return now.contains(k) || storySeen_.contains(k); };
    // A step of an outfit's quest line makes it known (world_discovery.cpp), story on or off; quietly when found done.
    for (const StoryRule& rule : data_.story.rules)
        if (now.contains(rule.key) && !storySeen_.contains(rule.key)) discoverByLine(rule.line, r.catchUp);
    // Those the step brought him face to face with, he has met: also what he did before Grudgeborn came, so looked at again
    // on the first look after every load.
    for (const StoryRule& rule : data_.story.rules) {
        if (rule.met.empty() || !now.contains(rule.key) || (!r.catchUp && storySeen_.contains(rule.key))) continue;
        for (auto& [id, p] : people_)
            if (!p.metPlayer && isLore(p) && std::ranges::find(rule.met, p.first) != rule.met.end()) p.metPlayer = true;
    }
    // Skyrim's history: canon events the game's own quests say have happened, written once, story on or off.
    for (const StoryRule& rule : data_.story.rules) {
        if (!rule.history() || !now.contains(rule.key)) continue;
        if (std::ranges::any_of(history_, [&](const HistoryEntry& h) { return h.key == rule.key; })) continue;
        if (!std::ranges::all_of(rule.needs, seen)) continue;
        if (!rule.needsAny.empty() && std::ranges::none_of(rule.needsAny, seen)) continue;
        if (std::ranges::any_of(rule.unless, seen)) continue;
        history_.push_back({ r.hour, !r.catchUp, rule.key });
    }
    // News for the papers, story on or off: only what happened just now, never what was found already done after a load.
    std::erase_if(questNews_, [&](const HistoryEntry& h) { return h.hour < r.hour - 21 * kHoursPerDay; });
    for (const StoryRule& rule : data_.story.rules) {
        if (rule.newsText.empty() || r.catchUp || !now.contains(rule.key) || storySeen_.contains(rule.key)) continue;
        if (!std::ranges::all_of(rule.needs, seen) || std::ranges::any_of(rule.unless, seen)) continue;
        if (!rule.needsAny.empty() && std::ranges::none_of(rule.needsAny, seen)) continue;
        questNews_.push_back({ r.hour, true, rule.key });
    }
    if (!settings_.playerStory) {
        storySeen_.insert(now.begin(), now.end());
        alignmentFromStory();
        return;
    }
    if (storySince_ < 0) storySince_ = r.hour;
    for (const StoryRule& rule : data_.story.rules) {
        if (!now.contains(rule.key) || storyHas(rule.key)) continue;
        if (!std::ranges::all_of(rule.needs, seen)) continue;
        if (!rule.needsAny.empty() && std::ranges::none_of(rule.needsAny, seen)) continue;
        if (std::ranges::any_of(rule.unless, seen)) continue;  // a line that says it better was written instead
        story_.push_back({ r.hour, !r.catchUp, rule.key, rule.line, rule.text, EventKind::History });
    }
    storySeen_.insert(now.begin(), now.end());
    alignmentFromStory();
    storyStats(r.stats, r.hour);
}

// A count first seen past its mark is dated only if the count was seen below the mark before (an old save's ten dragon
// souls were not all taken today).
void World::storyStats(const std::map<std::string, int>& stats, std::int64_t hour) {
    for (const StoryStat& st : data_.story.stats) {
        const auto it = stats.find(st.stat);
        if (it == stats.end() || it->second < st.at || storyHas(st.key)) continue;
        const auto prev = storyStatSeen_.find(st.stat);
        story_.push_back({ hour, prev != storyStatSeen_.end() && prev->second < st.at, st.key, st.line, st.text, EventKind::History });
    }
    for (const StoryStat& st : data_.story.stats)
        if (const auto it = stats.find(st.stat); it != stats.end()) storyStatSeen_[st.stat] = it->second;
}

// What the chronicle tells about the player that belongs in a life story: grudges sworn, notable kills, defeats survived,
// titles taken, wipe-outs, rescues, jobs finished. Not the small change (a turned-down job, a witness, a scar).
bool World::storyWorthy(const ChronicleEntry& e) const {
    if (!e.player) return false;
    auto starts = [&](std::string_view p) { return e.text.starts_with(p); };
    auto contains = [&](std::string_view p) { return e.text.find(p) != std::string::npos; };
    switch (e.kind) {
    case EventKind::Nemesis:
    case EventKind::PlayerDefeated:
    case EventKind::WipedOut:
    case EventKind::Rescue:
        return true;
    case EventKind::Killed: {  // one who mattered: a nemesis, a sworn enemy, an outfit's leader or captain
        const Person* p = e.people.empty() ? nullptr : person(e.people.front());
        return p && (p->nemesis || p->hate >= Hate::Vengeful || p->tier <= Tier::Captain);
    }
    case EventKind::CampCleared:
        return e.a != kNoOutfit;  // an outfit lost ground to the player, not an empty cave
    case EventKind::Title:
    case EventKind::Alliance:
    case EventKind::LastStand:
        return starts("You ");  // the player did it (the rest is about the one who beat them)
    case EventKind::PlayerDeed: {
        static constexpr std::array<std::string_view, 9> kDeeds{ "You finished the ", "You found ", "You broke out of ", "You bought your freedom ",
                                                                 "You robbed ", "You destroyed ", "You raided ", "You saved ", "All Skyrim talks of it" };
        return std::ranges::any_of(kDeeds, starts) || contains(" came for you at ") || contains(" got out of ") || contains("started calling you");
    }
    default:
        return false;
    }
}

void World::storyFromChronicle(const ChronicleEntry& e) {
    if (!settings_.playerStory || !settings_.storyDeeds || !storyWorthy(e)) return;
    StoryEntry s{ e.hour, true, {}, "grudgeborn", e.text, e.kind };
    // Kept in time order: a deed from an older save's chronicle may come in after newer lines.
    const auto at = std::ranges::upper_bound(story_, e.hour, {}, &StoryEntry::hour);
    story_.insert(at, std::move(s));
    const auto deeds = std::ranges::count_if(story_, [](const StoryEntry& x) { return x.key.empty(); });
    if (deeds > std::max(1, settings_.storyDeedsMax))
        story_.erase(std::ranges::find_if(story_, [](const StoryEntry& x) { return x.key.empty(); }));  // the oldest deed goes first
}

std::string World::storyName() const {
    if (!playerName_.empty() && playerName_ != "traveller") return playerName_;
    return playerRenown_.dragonborn || storyHas("firstsoul") ? "the Dragonborn" : "the stranger";
}

std::vector<StoryLine> World::storyLines() const {
    std::vector<StoryLine> out;
    out.reserve(story_.size());
    const std::string name = storyName();
    for (const StoryEntry& e : story_) {
        StoryLine l;
        l.hour = e.hour;
        l.dated = e.dated;
        l.date = e.dated ? formatDay(e.hour) : "by " + formatDay(e.hour);
        l.line = e.line;
        l.kind = e.key.empty() ? std::string(toString(e.kind)) : std::string{};
        l.text = e.key.empty() ? storyThirdPerson(e.text, name) : e.text;
        out.push_back(std::move(l));
    }
    // Oldest first; on the same hour, what was found already done comes before what happened then.
    std::ranges::stable_sort(out, [](const StoryLine& a, const StoryLine& b) { return a.hour != b.hour ? a.hour < b.hour : (!a.dated && b.dated); });
    return out;
}

void World::storyToJson(json& root) const {
    root["arrived"] = arrived_;
    if (!history_.empty()) {
        json h = json::array();
        for (const HistoryEntry& e : history_) h.push_back({ e.hour, e.dated, e.key });
        root["canonHistory"] = h;
    }
    if (!questNews_.empty()) {
        json q = json::array();
        for (const HistoryEntry& e : questNews_) q.push_back({ e.hour, e.dated, e.key });
        root["questNews"] = q;
    }
    if (story_.empty() && storySeen_.empty() && storySince_ < 0) return;
    json lines = json::array();
    for (const StoryEntry& e : story_) lines.push_back({ e.hour, e.dated, e.key, e.line, e.text, static_cast<int>(e.kind) });
    root["story"] = { { "lines", lines }, { "seen", storySeen_ }, { "stats", storyStatSeen_ }, { "since", storySince_ } };
}

void World::storyFromJson(const json& root) {
    for (const auto& h : root.value("canonHistory", json::array()))
        history_.push_back({ h.at(0).get<std::int64_t>(), h.at(1).get<bool>(), h.at(2).get<std::string>() });
    for (const auto& h : root.value("questNews", json::array()))
        questNews_.push_back({ h.at(0).get<std::int64_t>(), h.at(1).get<bool>(), h.at(2).get<std::string>() });
    if (const auto a = root.find("arrived"); a != root.end()) arrived_ = a->get<std::int64_t>();
    else {
        // A save from before: the old genesis wrote "a stranger crosses into Skyrim" (a History line about the player) the
        // hour he arrived, before anything else about him. Trimmed away, all that is left came after it.
        arrived_ = chronicle_.empty() ? now_ : chronicle_.front().hour;
        for (const ChronicleEntry& e : chronicle_)
            if (e.player) {
                if (e.kind == EventKind::History) arrived_ = e.hour;
                break;
            }
    }
    const auto it = root.find("story");
    if (it == root.end()) {
        // A save from before the story: what its chronicle still holds about the player comes in with its real dates.
        for (const ChronicleEntry& e : chronicle_) storyFromChronicle(e);
        return;
    }
    for (const auto& l : it->value("lines", json::array()))
        story_.push_back({ l.at(0).get<std::int64_t>(), l.at(1).get<bool>(), l.at(2).get<std::string>(), l.at(3).get<std::string>(), l.at(4).get<std::string>(),
                           static_cast<EventKind>(l.at(5).get<int>()) });
    storySeen_ = it->value("seen", std::set<std::string>{});
    storyStatSeen_ = it->value("stats", std::map<std::string, int>{});
    storySince_ = it->value("since", std::int64_t{ -1 });
}

}  // namespace gb
