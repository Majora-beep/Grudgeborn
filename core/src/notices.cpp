// On-screen notices (gb/notices.h, docs/DESIGN.md "Notices").
#include "gb/notices.h"
#include "gb/text.h"

#include "gb/outfit.h"
#include "gb/person.h"
#include "gb/world.h"
#include "rules.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <format>

namespace gb {

std::optional<Notice> noticeFromString(std::string_view s) {
    if (s == "minor") return Notice::Minor;
    if (s == "normal") return Notice::Normal;
    if (s == "major") return Notice::Major;
    if (s == "prompt") return Notice::Prompt;
    return std::nullopt;
}

std::string_view toString(ui::NoticeShow s) {
    switch (s) {
    case ui::NoticeShow::All: return "all";
    case ui::NoticeShow::Important: return "important";
    case ui::NoticeShow::Off: return "off";
    }
    return "all";
}

bool ui::Settings::shows(const NoticeCategory& c, Notice n) const {
    if (noticeOff.contains(c.key)) return false;
    if (n == Notice::Prompt) return true;  // the player must act on it
    if (n == Notice::Minor || quiet) return false;
    switch (noticeShow) {
    case NoticeShow::All: return true;
    case NoticeShow::Important: return c.important || n == Notice::Major;
    case NoticeShow::Off: return false;
    }
    return true;
}

// ---- the catalogue ---------------------------------------------------------------------------------

NoticeCatalogue::NoticeCatalogue() {
    cats_.push_back(NoticeCategory{});
    NoticeCategory sys;
    sys.key = "system", sys.level = Notice::Prompt, sys.important = true, sys.accent = "#e8e3d6";
    cats_.push_back(sys);
}

bool NoticeCatalogue::load(std::string_view text, std::string* error) {
    std::vector<NoticeCategory> cats;
    try {
        const auto j = nlohmann::json::parse(text, nullptr, true, true);
        for (const auto& c : j.at("categories")) {
            NoticeCategory n;
            n.key = c.at("key").get<std::string>();
            n.group = c.value("group", n.group);
            n.label = c.value("label", n.label);
            n.icon = c.value("icon", n.icon);
            n.accent = c.value("accent", n.accent);
            n.section = c.value("section", n.section);
            n.more = c.value("more", n.more);
            n.when = c.value("when", n.when);
            n.important = c.value("important", false);
            n.urgent = c.value("urgent", false);
            if (auto l = noticeFromString(c.value("level", std::string("normal")))) n.level = *l;
            cats.push_back(std::move(n));
        }
    } catch (const std::exception& e) {
        if (error) *error = e.what();
        return false;
    }
    for (const char* must : { "general", "system" })  // always there, whatever the file says
        if (std::ranges::none_of(cats, [&](const NoticeCategory& c) { return c.key == must; }))
            cats.push_back(*std::ranges::find_if(cats_, [&](const NoticeCategory& c) { return c.key == must; }));
    cats_ = std::move(cats);
    return true;
}

bool NoticeCatalogue::has(std::string_view key) const {
    return std::ranges::any_of(cats_, [&](const NoticeCategory& c) { return c.key == key; });
}

const NoticeCategory& NoticeCatalogue::find(std::string_view key) const {
    for (std::string_view k = key; !k.empty();) {
        for (const auto& c : cats_)
            if (c.key == k) return c;
        const auto dot = k.rfind('.');
        if (dot == std::string_view::npos) break;
        k = k.substr(0, dot);
    }
    for (const auto& c : cats_)
        if (c.key == "general") return c;
    return cats_.front();
}

// ---- the queue -------------------------------------------------------------------------------------

std::string NoticeShown::moreText() const {
    if (more <= 0 || cat.more.empty()) return {};
    std::string t = cat.more;
    if (const auto pos = t.find("{n}"); pos != std::string::npos) t.replace(pos, 3, std::to_string(more));
    return "and " + t;
}

void NoticeQueue::record(const NoticeShown& n) {
    history_.push_front(n);
    while (history_.size() > kHistory) history_.pop_back();
}

NoticeQueue::Push NoticeQueue::push(const NoticeCatalogue& catalogue, NoticeMsg m, const ui::Settings& s, double now, std::string when) {
    if (m.text.empty()) return Push::Dropped;
    NoticeShown n;
    n.cat = catalogue.find(m.key);
    n.level = m.level.value_or(n.cat.level);
    n.msg = std::move(m);
    n.when = std::move(when);
    n.at = now;
    if (n.msg.rep && !s.noticeOff.contains(n.cat.key)) {
        const bool show = s.showsRepGauge();
        n.shown = show;
        if (!n.msg.rep->slight) record(n);
        return show ? Push::Gauge : Push::Hidden;
    }
    if (n.level == Notice::Minor || s.noticeOff.contains(n.cat.key)) return Push::Dropped;  // the log only
    if (n.level != Notice::Prompt) {
        if (std::ranges::any_of(queue_, [&](const NoticeShown& q) { return q.msg.text == n.msg.text; })) return Push::Dropped;
        if (!n.cat.more.empty()) {  // a repeat of what is already waiting: one line, "and 2 more rumours"
            auto same = std::ranges::find_if(queue_, [&](const NoticeShown& q) { return q.cat.key == n.cat.key; });
            if (same != queue_.end()) {
                ++same->more;
                record(n);
                return Push::Merged;
            }
        }
    }
    const bool show = s.shows(n.cat, n.level);
    n.shown = show && n.level == Notice::Prompt;
    record(n);
    if (!show) return Push::Hidden;
    if (n.level == Notice::Prompt) {
        prompt_ = n;
        return Push::Now;
    }
    if (n.level == Notice::Major) {
        auto at = std::ranges::find_if(queue_, [](const NoticeShown& q) { return q.level != Notice::Major; });
        queue_.insert(at, std::move(n));
    } else {
        queue_.push_back(std::move(n));
    }
    while (queue_.size() > kMaxQueued) {
        auto oldest = std::ranges::find_if(queue_, [](const NoticeShown& q) { return q.level == Notice::Normal; });
        queue_.erase(oldest != queue_.end() ? oldest : queue_.begin());
    }
    return Push::Queued;
}

std::optional<NoticeShown> NoticeQueue::next(const ui::Settings& s, NoticeContext ctx, double now) {
    std::erase_if(queue_, [&](const NoticeShown& q) {  // old news: the history keeps it
        return now - q.at > (q.level == Notice::Major ? kStaleMajorSeconds : kStaleSeconds);
    });
    if (!ctx.world || queue_.empty() || now - last_ < s.noticeGap) return std::nullopt;
    auto it = ctx.combat ? std::ranges::find_if(queue_, [](const NoticeShown& q) { return q.cat.urgent; }) : queue_.begin();
    if (it == queue_.end()) return std::nullopt;  // a fight: the rest waits
    NoticeShown n = std::move(*it);
    queue_.erase(it);
    n.shown = true;
    for (auto& h : history_)  // the history row it came from
        if (h.at == n.at && h.msg.text == n.msg.text) {
            h.shown = true;
            break;
        }
    last_ = now;
    return n;
}

void NoticeQueue::clear() {
    queue_.clear();
    history_.clear();
    last_ = -1e9;
}

// ---- what touches the player -----------------------------------------------------------------------

std::optional<NoticeMsg> noticeFor(const World& w, const ChronicleEntry& e) {
    auto knows = [&](PersonId id) {
        const Person* p = w.person(id);
        return p && (p->metPlayer || w.known(*p) != Known::No);
    };
    auto tied = [&](OutfitId o) {
        if (o == kNoOutfit) return false;
        const Outfit* x = w.outfit(o);
        return x && (x->playerHeat >= 10 || w.standing(o, Party::player()) > 0.5f);
    };
    NoticeMsg m;
    m.text = e.text;
    m.person = e.people.empty() ? 0 : e.people.front();
    auto as = [&](const char* key) -> std::optional<NoticeMsg> {
        m.key = key;
        return m;
    };
    switch (e.kind) {
    case EventKind::Nemesis: return as(e.player ? "nemesis.made" : "nemesis.companion");
    case EventKind::Omen: return as("omen");
    case EventKind::WipedOut: return as("faction.wiped");
    case EventKind::LastStand: return as("faction.laststand");
    case EventKind::Title: return e.player || (m.person && knows(m.person)) ? as("title.earned") : std::nullopt;
    case EventKind::WarDeclared:
    case EventKind::Truce:
    case EventKind::Peace: return tied(e.a) || tied(e.b) ? as("war") : std::nullopt;
    case EventKind::Alliance: return e.player || tied(e.a) || tied(e.b) ? as("alliance") : std::nullopt;
    case EventKind::NewLeader: return tied(e.a) ? as("faction.leader") : std::nullopt;
    case EventKind::Discovered: return as("faction.found");  // world_discovery.cpp
    case EventKind::Level: return m.person && knows(m.person) ? as("level.up") : std::nullopt;  // someone you know grew more dangerous
    case EventKind::Kidnapped: return e.player ? as("kidnap") : std::nullopt;  // world_kidnap.cpp: one of the player's own
    case EventKind::Killed:
    case EventKind::Death:
        if (e.player) return std::nullopt;  // he was there
        for (PersonId id : e.people)
            if (knows(id)) {
                m.person = id;
                return as("known.killed");
            }
        return std::nullopt;
    default: break;
    }
    if (!e.player) return std::nullopt;  // the world's daily life: the Chronicle tab, not the screen
    switch (e.kind) {
    case EventKind::Grudge: return as("grudge.made");
    case EventKind::Hired: return as("job.taken");
    case EventKind::JobDone: return as("job.done");
    case EventKind::JobFailed: return as("job.failed");
    case EventKind::Betrayal: return as("job.betrayed");
    case EventKind::PlayerDefeated: return as("defeat");
    case EventKind::Gear: return as("gear.trophy");
    case EventKind::Birth:
    case EventKind::Drunk:
    case EventKind::Sick:
    case EventKind::Battle: return std::nullopt;
    default: return as("deed");
    }
}

// ---- JSON for the HUD, the menu and GrudgebornUI.json -------------------------------------------------

namespace ui {
namespace {
constexpr const char* kPositions[] = { "topleft", "topright", "top", "bottomleft", "bottomright" };
constexpr const char* kTalkPositions[] = { "topleft", "topright", "top", "bottomleft", "bottomright", "bottom" };
}

std::string settingsText(const Settings& s) {
    nlohmann::json off = nlohmann::json::array();
    for (const auto& k : s.noticeOff) off.push_back(k);
    const nlohmann::json j{ { "nameCard", s.nameCard },       { "titleCard", s.titleCard },          { "repGauge", s.repGauge }, { "quiet", s.quiet },
                            { "noticeShow", toString(s.noticeShow) }, { "noticePos", s.noticePos }, { "noticeSeconds", s.noticeSeconds },
                            { "talkPos", s.talkPos },         { "talkSeconds", s.talkSeconds },
                            { "noticeOff", off },             { "noticeGap", s.noticeGap },          { "menuKey", s.menuKey },
                            { "gamepadHold", s.gamepadHold }, { "holdSeconds", s.holdSeconds }, { "theme", s.theme }, { "mapHide", s.mapHide } };
    return dumpText(j);
}

void applySettings(Settings& s, std::string_view text) {
    const auto j = nlohmann::json::parse(text, nullptr, false, true);
    if (!j.is_object()) return;
    auto flag = [&](const char* k, bool& v) { if (j.contains(k) && j[k].is_boolean()) v = j[k].get<bool>(); };
    auto num = [&](const char* k, float& v, float lo, float hi) { if (j.contains(k) && j[k].is_number()) v = std::clamp(j[k].get<float>(), lo, hi); };
    flag("nameCard", s.nameCard);
    flag("titleCard", s.titleCard);
    flag("repGauge", s.repGauge);
    flag("quiet", s.quiet);
    flag("gamepadHold", s.gamepadHold);
    num("noticeGap", s.noticeGap, 1.0f, 30.0f);
    num("noticeSeconds", s.noticeSeconds, 2.0f, 20.0f);
    num("talkSeconds", s.talkSeconds, 2.0f, 20.0f);
    num("holdSeconds", s.holdSeconds, 0.2f, 3.0f);
    if (j.contains("notices") && j["notices"].is_boolean())  // the old switch (GrudgebornUI.json from before)
        s.noticeShow = j["notices"].get<bool>() ? NoticeShow::All : NoticeShow::Off;
    if (j.contains("noticeShow") && j["noticeShow"].is_string()) {
        const auto v = j["noticeShow"].get<std::string>();
        if (v == "all") s.noticeShow = NoticeShow::All;
        else if (v == "important") s.noticeShow = NoticeShow::Important;
        else if (v == "off") s.noticeShow = NoticeShow::Off;
    }
    if (j.contains("noticePos") && j["noticePos"].is_string()) {
        const auto v = j["noticePos"].get<std::string>();
        if (std::ranges::find(kPositions, v) != std::end(kPositions)) s.noticePos = v;
    }
    if (j.contains("talkPos") && j["talkPos"].is_string()) {
        const auto v = j["talkPos"].get<std::string>();
        if (std::ranges::find(kTalkPositions, v) != std::end(kTalkPositions)) s.talkPos = v;
    }
    if (j.contains("mapHide") && j["mapHide"].is_array()) {
        s.mapHide.clear();
        for (const auto& k : j["mapHide"])
            if (k.is_string() && std::ranges::find(Settings::kMapFilters, k.get<std::string>()) != std::end(Settings::kMapFilters)) s.mapHide.insert(k.get<std::string>());
    }
    if (j.contains("theme") && j["theme"].is_string()) {  // a theme's folder name: a-z, 0-9, '-' and '_' only (it becomes a path)
        const auto v = j["theme"].get<std::string>();
        if (!v.empty() && v.size() <= 32 && std::ranges::all_of(v, [](char c) { return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' || c == '_'; }))
            s.theme = v;
    }
    if (j.contains("noticeOff") && j["noticeOff"].is_array()) {
        s.noticeOff.clear();
        for (const auto& k : j["noticeOff"])
            if (k.is_string()) s.noticeOff.insert(k.get<std::string>());
    }
    if (j.contains("notice") && j["notice"].is_object()) {  // one category switched: {"notice": {"key": "rumour", "on": false}}
        const auto key = j["notice"].value("key", std::string());
        if (!key.empty()) {
            if (j["notice"].value("on", true)) s.noticeOff.erase(key);
            else s.noticeOff.insert(key);
        }
    }
    if (j.contains("menuKey") && j["menuKey"].is_number_unsigned()) {
        const auto key = j["menuKey"].get<std::uint32_t>();
        if (key > 0 && key < 0xEE && key != 0x01 && key != 0x0F) s.menuKey = key;  // never Esc or Tab (they close the menu)
    }
}

namespace {
nlohmann::json shownJson(const NoticeShown& n) {
    return { { "key", n.cat.key },      { "title", n.title() },    { "text", n.msg.text },    { "sub", n.msg.sub },      { "more", n.moreText() },
             { "icon", n.cat.icon },    { "accent", n.cat.accent }, { "level", toString(n.level) }, { "person", n.msg.person },
             { "section", n.section() }, { "when", n.when },        { "shown", n.shown } };
}
}  // namespace

std::string noticeJson(const NoticeShown& n, const Settings& s) {
    auto j = shownJson(n);
    float secs = s.noticeSeconds;
    if (n.level == Notice::Major) secs *= 1.5f;
    if (n.level == Notice::Prompt) secs = std::max(secs, 8.0f);  // or until answered (gbNoticeDone)
    j["seconds"] = secs;
    j["pos"] = s.noticePos;
    return j.dump(-1, ' ', false, nlohmann::json::error_handler_t::replace);
}

std::string repJson(const NoticeMsg& m, const Settings& s) {
    const RepShift r = m.rep.value_or(RepShift{});
    const int from = static_cast<int>(std::lround(r.from)), to = static_cast<int>(std::lround(r.to));
    return nlohmann::json{ { "delta", static_cast<int>(std::lround(r.to - r.from)) }, { "from", from }, { "to", to }, { "rank", r.rank },
                           { "turn", r.risen ? 1 : r.fallen ? -1 : 0 }, { "text", m.text }, { "sub", m.sub.starts_with("Your name across") ? "" : m.sub },
                           { "right", !s.noticePos.ends_with("left") }, { "seconds", s.noticeSeconds + 1 } }
        .dump(-1, ' ', false, nlohmann::json::error_handler_t::replace);
}

std::string noticesJson(const NoticeQueue& q, const NoticeCatalogue& c, const Settings& s) {
    nlohmann::json h = nlohmann::json::array(), cats = nlohmann::json::array();
    for (const auto& n : q.history()) h.push_back(shownJson(n));
    for (const auto& k : c.all()) {
        if (k.key == "general" || k.key == "system" || k.level == Notice::Minor) continue;  // nothing to switch
        cats.push_back({ { "key", k.key }, { "group", k.group }, { "label", k.label }, { "icon", k.icon }, { "accent", k.accent },
                         { "important", k.important }, { "urgent", k.urgent }, { "on", !s.noticeOff.contains(k.key) } });
    }
    return nlohmann::json{ { "history", h }, { "categories", cats } }.dump(-1, ' ', false, nlohmann::json::error_handler_t::replace);
}

}  // namespace ui

std::optional<NoticeMsg> crushingDefeat(const Person& p, const std::string& name, bool wasNemesis, const MercyReport& r, MercyOutcome out) {
    if (!wasNemesis || rules::closeness(r) >= rules::kAbandonCloseness) return std::nullopt;
    const char* He = p.female ? "She" : "He";
    const char* he = p.female ? "she" : "he";
    const char* him = p.female ? "her" : "him";
    const char* his = p.female ? "her" : "his";
    const int secs = std::max(1, static_cast<int>(std::lround(r.fightSeconds)));
    const int health = std::clamp(static_cast<int>(std::lround(r.playerHealth * 100)), 0, 100);
    std::string text = std::format("You crushed your nemesis {}: it was over in {} second{}, and you kept {}% of your health.", name, secs, secs == 1 ? "" : "s", health);
    switch (out) {
    case MercyOutcome::Killed: text += std::format(" You finished {} where {} lay.", him, he); break;
    case MercyOutcome::Broken: text += std::format(" {} has given up the sword.", He); break;
    case MercyOutcome::GaveUp: text += std::format(" {} will not come after you again.", He); break;
    case MercyOutcome::Devoted: text += std::format(" {} is in awe of you.", He); break;
    case MercyOutcome::Schemer: text += std::format(" {} will not face you again, but {} may pay others to.", He, he); break;
    case MercyOutcome::LifeDebt:
    case MercyOutcome::ResentedDebt: text += std::format(" {} owes you {} life.", He, his); break;
    case MercyOutcome::Softened:
    case MercyOutcome::Forgiven: text += std::format(" {} has let the grudge go.", He); break;
    case MercyOutcome::Humiliated:
    case MercyOutcome::Enraged: text += std::format(" {} will hate you all the more for it.", He); break;
    default: break;
    }
    return NoticeMsg{ .key = "nemesis.crushed", .text = std::move(text), .person = p.id };
}

}  // namespace gb
