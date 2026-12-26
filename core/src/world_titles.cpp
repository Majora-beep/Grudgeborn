// Wearing a title (gb/titles.h, docs/DESIGN.md "Wearing a title"). What he has earned is worked out from what the world
// already knows of him (wipe-outs, milestones, the names his deeds gave him, the game's quests); only the one he wears is saved.
#include "gb/titles.h"
#include "gb/news.h"
#include "gb/world.h"
#include "gb/calendar.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <format>
#include <fstream>
#include <stdexcept>

namespace gb {

using nlohmann::json;

std::string bareTitle(std::string_view t) {
    if (t.starts_with("the ") || t.starts_with("The ")) t.remove_prefix(4);
    return std::string(t);
}

std::string PlayerTitle::shown() const { return bareTitle(title); }

TitleData loadTitleData(const std::filesystem::path& folder) {
    TitleData d;
    const auto file = folder / "titles.json";
    std::ifstream in(file, std::ios::binary);
    if (!in) return d;
    try {
        const json j = json::parse(in, nullptr, true, /*ignore_comments*/ true);
        for (const auto& s : j.at("story"))
            d.story.push_back({ s.at("keys").get<std::vector<std::string>>(), s.at("title").get<std::string>(), s.at("kind").get<std::string>(), s.value("hold", ""),
                                s.value("how", ""), s.value("also", std::vector<std::string>{}) });
        d.outfits = j.value("outfits", std::map<std::string, std::string>{});
        d.milestones = j.value("milestones", std::map<std::string, std::string>{});
        for (const auto& [k, v] : j.at("kinds").items()) d.kinds[k] = { v.value("lines", std::vector<std::string>{}), v.value("mood", ""), v.value("away", false) };
    } catch (const std::exception& e) {
        throw std::runtime_error(file.string() + ": " + e.what());
    }
    d.loaded = true;
    return d;
}

std::vector<PlayerTitle> World::ownTitles() const {
    std::vector<PlayerTitle> out;
    const auto add = [&](PlayerTitle t) {
        if (std::ranges::none_of(out, [&](const PlayerTitle& x) { return x.shown() == t.shown(); })) out.push_back(std::move(t));
    };
    // The game's own: thane, Dragonborn, the heads of the guilds.
    for (const StoryTitle& s : data_.titles.story)
        for (const auto& k : s.keys) {
            const auto done = [&](const std::string& x) { return storySeen_.contains(x) || storyHas(x); };
            if (!done(k) || !std::ranges::all_of(s.also, done)) continue;
            const auto e = std::ranges::find(story_, k, &StoryEntry::key);
            add({ s.title, s.kind, s.keys.front(), {}, s.how, s.hold.empty() ? std::vector<std::string>{} : std::vector{ s.hold }, e == story_.end() ? 0 : e->hour });
            break;
        }
    // Outfits wiped out, and the milestones.
    for (const EarnedTitle& t : earnedTitles_) {
        if (t.outfitKey.empty()) {
            const auto k = data_.titles.milestones.find(bareTitle(t.title));
            const auto rule = std::ranges::find_if(data_.wipeTitles, [&](const auto& r) { return bareTitle(r.title) == bareTitle(t.title); });
            add({ t.title, k == data_.titles.milestones.end() ? "faction" : k->second, {}, {}, rule == data_.wipeTitles.end() ? std::string{} : rule->text, {}, t.hour });
            continue;
        }
        const auto k = data_.titles.outfits.find(t.outfitKey);
        const auto w = std::ranges::find(wipeouts_, t.outfitKey, &Wipeout::key);
        add({ t.title, k == data_.titles.outfits.end() ? "faction" : k->second, t.outfitKey, t.foes.empty() ? std::string{} : t.foeTitle,
              w == wipeouts_.end() ? std::string("You ended them.") : std::format("You {} {}.", w->fled ? "drove out" : "wiped out", w->name), t.holds, t.hour });
    }
    // The names his deeds gave him.
    for (const std::string& t : titles_) {
        PlayerTitle x{ .title = t };
        const auto of = t.find(" of ");
        const std::string place = of == std::string::npos ? std::string{} : t.substr(of + 4);
        if (t == "Oathbreaker") x.kind = "oathbreaker", x.how = "You killed someone who had spared your life.";
        else if (t.starts_with("the Butcher of ")) x.kind = "butcher", x.how = "They know of your murders there.", x.holds = { place };
        else if (t.starts_with("the Saint of ") || t.starts_with("the Terror of ")) {
            const bool saint = t.starts_with("the Saint");
            x.kind = saint ? "saint" : "terror";
            x.how = saint ? "They remember the good you did there." : "They remember what you did there.";
            x.holds = { place };
            for (const auto& h : data_.holds)
                if (holdTitle(h) == place) x.holds = { h };
        } else x.kind = "faction";
        add(std::move(x));
    }
    return out;
}

std::optional<PlayerTitle> World::wornTitle() const {
    if (wornTitle_.empty()) return std::nullopt;
    for (auto& t : ownTitles())
        if (t.shown() == wornTitle_) return t;
    return std::nullopt;
}

bool World::wearTitle(const std::string& shown) {
    const std::string t = bareTitle(shown);
    if (!t.empty() && std::ranges::none_of(ownTitles(), [&](const PlayerTitle& x) { return x.shown() == t; })) return false;
    wornTitle_ = t;
    mindTitleNext_ = 0;
    return true;
}

// Hermaeus Mora's blessing: his champion's title grants it, once a day (from midnight to midnight). What happens is the
// plugin's (tendrils.cpp).
bool World::moraReady() const {
    if (!settings_.minds.titles || !settings_.minds.moraBlessing || wornTitle_.empty() || moraDay_ == now_ / kHoursPerDay) return false;
    const auto t = wornTitle();
    return t && t->kind == "mora";
}

void World::moraUsed() { moraDay_ = now_ / kHoursPerDay; }

// Everything this one could say of the title; empty = he has nothing to say of it.
std::vector<std::string> World::titleWords(const PlayerTitle& t, const Mind& m, const std::string& place, const std::string& hold) const {
    std::vector<std::string> pool;
    const auto kind = data_.titles.kinds.find(t.kind);
    if (kind == data_.titles.kinds.end()) return pool;
    const auto& all = data_.minds.lines;
    const auto add = [&](const std::string& k) {
        const auto it = all.find(k);
        if (it == all.end()) return false;
        pool.insert(pool.end(), it->second.begin(), it->second.end());
        return true;
    };
    const bool home = t.holds.empty() || std::ranges::any_of(t.holds, [&](const std::string& h) { return h == place || h == hold; });
    if (!home && !kind->second.away) return pool;
    for (const auto& l : kind->second.lines) {
        const std::string base = "greet.title." + l;
        if (m.child) {
            add(base + ".child");
            continue;
        }
        if (!m.outfit.empty() && add(base + "." + m.outfit)) return pool;  // his own people have their own word for him
        if (m.named) continue;                                             // the game's named people keep their own words
        if (m.guard && ((home && add(base + ".home.guard")) || add(base + ".guard"))) return pool;
        if (m.guard && kind->second.mood == "feared") continue;            // no guard begs
        if (m.work == "serves in a temple" && add(base + ".priest")) return pool;
        if (m.work == "keeps a shop" || m.work == "keeps a stall" || m.work == "keeps an inn") add(base + ".merchant");
        for (const std::string& k : { base, base + ".home" }) {
            if (k != base && !home) continue;
            add(k);
            add(k + "." + std::string(toString(m.temper)));
        }
    }
    return pool;
}

// ---- a title he has but does not wear: talk of someone nobody here knows is standing there ----------------------------

bool World::knowsPlayer(const Mind& m) const {
    if (m.talks >= 3 || std::abs(mindOpinion(m)) >= 30 || m.avenged) return true;
    return std::ranges::any_of(m.memories, [](const MindMemory& x) { return x.what != Saw::Met && x.what != Saw::Talked && x.weight >= 0.4f; });
}

std::vector<std::string> World::hearsay(const PlayerTitle& t, const Mind& m, const std::string& place, const std::string& hold, bool toChild) const {
    std::vector<std::string> pool;
    const auto kind = data_.titles.kinds.find(t.kind);
    if (kind == data_.titles.kinds.end() || (m.named && !m.child) || (!m.outfit.empty() && !m.guard)) return pool;
    const auto& all = data_.minds.lines;
    const auto add = [&](const std::string& k) {
        const auto it = all.find(k);
        if (it == all.end()) return false;
        pool.insert(pool.end(), it->second.begin(), it->second.end());
        return true;
    };
    const bool home = !t.holds.empty() ? std::ranges::any_of(t.holds, [&](const std::string& h) { return h == place || h == hold; }) : false;
    const auto of = [&](const std::string& l) {
        const std::string base = "hear.title." + l;
        if (m.child) return void(add(base + ".child"));
        if (toChild && !m.guard) return void(add(base + ".parent"));
        if (m.guard && ((home && add(base + ".home.guard")) || add(base + ".guard"))) return;
        add(base);
        if (home) add(base + ".home");
    };
    // The kind's own words if it has any, else those of its lines.
    const std::string own = "hear.title." + t.kind;
    if (const auto it = all.lower_bound(own); it != all.end() && (it->first == own || it->first.starts_with(own + "."))) of(t.kind);
    else for (const auto& l : kind->second.lines) of(l);
    return pool;
}

std::optional<PlayerTitle> World::hearsayTitle(const Mind& m, const std::string& place, const std::string& hold, bool toChild) {
    std::vector<PlayerTitle> can;
    for (auto& t : ownTitles())
        if (t.shown() != wornTitle_ && !hearsay(t, m, place, hold, toChild).empty()) can.push_back(std::move(t));
    if (can.empty()) return std::nullopt;
    if (std::ranges::all_of(can, [&](const PlayerTitle& t) { return mindHeard_.contains(t.shown()); }))
        for (const auto& t : can) mindHeard_.erase(t.shown());
    std::erase_if(can, [&](const PlayerTitle& t) { return mindHeard_.contains(t.shown()); });
    std::vector<float> w;
    for (const auto& t : can) w.push_back(std::ranges::any_of(t.holds, [&](const std::string& h) { return h == place || h == hold; }) ? 4.0f : 1.0f);
    PlayerTitle t = can[mindRng_.weighted(w)];
    mindHeard_.insert(t.shown());
    return t;
}

std::string World::hearsayReply(const PlayerTitle& t, const Mind& m) {
    const auto kind = data_.titles.kinds.find(t.kind);
    const std::string mood = kind == data_.titles.kinds.end() ? std::string{} : kind->second.mood;
    const auto it = data_.minds.lines.find(std::string("hear.title.reply.") + (mood.empty() || mood == "feared" || mood == "scorned" || mood == "secret" ? "bad" : "good") + (m.child ? ".child" : ""));
    return it == data_.minds.lines.end() ? std::string{} : mindSay(it->second);
}

// What the title does to him, on top of the words.
void World::titleMood(const PlayerTitle& t, const Mind& m, bool walks, MindAct& a) {
    const auto kind = data_.titles.kinds.find(t.kind);
    if (kind == data_.titles.kinds.end()) return;
    const std::string& mood = kind->second.mood;
    const bool timid = m.child || m.temper == Temper::Coward || m.courage < 0.35f;
    if (mood == "honoured") {
        a.gesture = m.guard ? "salute" : "wave";
        if (walks && mindOpinion(m) >= 30) a.kind = MindActKind::Approach;
    } else if (mood == "wonder") {
        a.gesture = m.guard ? "salute" : mindRng_.chance(0.5f) ? "applaud" : "wave";
        if (walks && !timid && mindRng_.chance(0.35f)) a.kind = MindActKind::Approach;
    } else if (mood == "saluted" || mood == "sacred") {
        a.gesture = mood == "sacred" && m.work == "serves in a temple" ? "pray" : m.guard ? "salute" : mindRng_.chance(0.5f) ? "point" : "wave";
    } else if (mood == "feared") {
        if (m.guard || m.temper == Temper::Hothead) a.gesture = "point";
        else if (walks) a.kind = timid ? MindActKind::Hurry : MindActKind::BackAway;
        else a.gesture = timid ? "cower" : "nervous";
    } else if (mood == "scorned") {
        a.gesture = timid ? "nervous" : "point";
    } else if (mood == "secret" && !m.guard && m.outfit.empty()) {
        a.gesture = "nervous";
        if (walks && timid) a.kind = MindActKind::BackAway;
    }
}

}  // namespace gb
