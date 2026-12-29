#pragma once
// On-screen notices (docs/DESIGN.md "Notices"): what is worth telling the player, how loud, and when.
//
//   * Every notice has a category key ("nemesis.near", "job.done", "rumour"...). data/notices.json says what each key
//     looks like (label, icon, accent colour), how loud it is, whether it still shows when the player picks
//     "important only", whether it may interrupt a fight, and how repeats are merged ("3 more rumours").
//   * NoticeQueue keeps the rules: the player's settings, the gap between two lines, merging, stale lines, nothing
//     during dialogue or menus, and in combat only urgent ones. It is pure (time is passed in), so tests drive it.
//   * noticeFor() decides which chronicle entries touch the player at all.
#include "gb/ui.h"

#include <cstdint>
#include <deque>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace gb {

class World;
struct ChronicleEntry;
struct Person;

struct NoticeCategory {
    std::string key = "general", group = "Word", label, icon = "mark", accent = "#cdbf9e";
    std::string section;  // the menu section a history row opens when it names no person ("" = none)
    std::string more;     // how merged repeats read: "{n} more rumours" ("" = never merged)
    std::string when;     // who sends it (documentation)
    Notice level = Notice::Normal;
    bool important = false;  // kept by "important only"
    bool urgent = false;     // may show in combat
};

class NoticeCatalogue {
public:
    NoticeCatalogue();  // only "general" and "system"
    // data/notices.json; false (and the catalogue unchanged) if it does not parse.
    bool load(std::string_view json, std::string* error = nullptr);
    // The key, else its prefix ("lead.x" -> "lead"), else "general".
    const NoticeCategory& find(std::string_view key) const;
    bool has(std::string_view key) const;
    const std::vector<NoticeCategory>& all() const { return cats_; }

private:
    std::vector<NoticeCategory> cats_;
};

// His reputation moved (the slider, -1000..1000): shown at once on a gauge of its own, in a fight too, not in the queue of
// lines. That one waits out a fight and throws away what waited 45 s, and reputation moves in fights: the player had never
// seen it (user, 2026-12-28).
struct RepShift {
    float from = 0, to = 0;
    std::string rank;     // what he is now
    bool risen = false, fallen = false;  // a rank up or down by this
    bool slight = false;  // under noticeMin: the gauge only, not the history
};

// One notice, as a sender gives it. Only key and text are needed.
struct NoticeMsg {
    std::string key = "general";
    std::string text;
    std::string title;             // "" = the category's label
    std::string sub;               // a second, smaller line under the text ("" = none)
    std::optional<Notice> level;   // unset = the category's
    std::uint32_t person = 0;      // the page it opens in the menu (0 = none)
    std::string section;           // "" = the category's
    std::optional<RepShift> rep;   // set: the gauge, not a line
};

// What the HUD paints, and what the history page lists.
struct NoticeShown {
    NoticeCategory cat;
    NoticeMsg msg;
    Notice level = Notice::Normal;
    int more = 0;                  // merged repeats
    std::string when;              // game date and time, as the sender's layer gave it
    double at = 0;                 // when it was queued (seconds, caller's clock)
    bool shown = false;            // reached the screen (history only)
    std::string title() const { return msg.title.empty() ? cat.label : msg.title; }
    std::string moreText() const;  // "and 2 more rumours" ("" = none)
    std::string section() const { return msg.section.empty() ? cat.section : msg.section; }
};

// Where the world is. The game layer fills it each tick.
struct NoticeContext {
    bool world = true;    // no menu, no dialogue, no loading screen
    bool combat = false;  // the player is fighting
};

class NoticeQueue {
public:
    enum class Push { Dropped, Hidden, Queued, Merged, Now, Gauge };
    static constexpr std::size_t kMaxQueued = 5, kHistory = 60;
    static constexpr double kStaleSeconds = 45, kStaleMajorSeconds = 120;

    // Dropped: empty, minor, a category the player switched off, or the same line already waiting. Hidden: in the
    // history only (the player's "important only" / "off" / quiet). Now: a prompt, to be shown at once (shown()).
    // Gauge: a RepShift, for the caller to show (repJson).
    Push push(const NoticeCatalogue& cat, NoticeMsg m, const ui::Settings& s, double now, std::string when = {});
    // The next line to paint, if the gap has passed and the world allows it.
    std::optional<NoticeShown> next(const ui::Settings& s, NoticeContext ctx, double now);
    // The prompt the last push() returned Now for.
    const NoticeShown& prompt() const { return prompt_; }
    const std::deque<NoticeShown>& history() const { return history_; }  // newest first
    std::size_t waiting() const { return queue_.size(); }
    void clear();

private:
    std::deque<NoticeShown> queue_, history_;
    NoticeShown prompt_;
    double last_ = -1e9;
    std::uint64_t serial_ = 0;
    void record(const NoticeShown& n);
};

// Which chronicle entries the player hears about, and under which key (nullopt = the Chronicle only). The rules:
// his own grudges, nemeses, titles, jobs and defeats; deaths of people he knows; wars, alliances and new leaders of
// outfits tied to him (heat 10+ or owing him); wipe-outs, last stands and omens always.
std::optional<NoticeMsg> noticeFor(const World& w, const ChronicleEntry& e);

// The player beat a nemesis in a one-sided fight (the closeness rules::kAbandonCloseness calls utterly one-sided:
// most of his health kept, over quickly): "nemesis.crushed", a banner. `name` as he was called before the fight
// (a new epithet may follow it); nullopt for anything closer, or a man who was not a nemesis.
std::optional<NoticeMsg> crushingDefeat(const Person& p, const std::string& name, bool wasNemesis, const MercyReport& r, MercyOutcome out);

std::string_view toString(ui::NoticeShow s);

namespace ui {
// The settings as the menu and GrudgebornUI.json hold them, and back (unknown or bad values are ignored).
std::string settingsText(const Settings& s);
void applySettings(Settings& s, std::string_view json);
// What the HUD paints: {key, title, text, more, icon, accent, level, seconds, pos}.
std::string noticeJson(const NoticeShown& n, const Settings& s);
// The reputation gauge: {delta, from, to, rank, turn: 1 | 0 | -1, text, sub, right, seconds}.
std::string repJson(const NoticeMsg& m, const Settings& s);
// The menu's Notices page: {history: [...], categories: [{key, group, label, icon, accent, important, on}]}.
std::string noticesJson(const NoticeQueue& q, const NoticeCatalogue& c, const Settings& s);
}  // namespace ui
std::optional<Notice> noticeFromString(std::string_view s);

}  // namespace gb
