// The X-ray in the world: the save's log, wounds on people, and survivors' scars
// and story lines.
#include "gb/calendar.h"
#include "gb/world.h"
#include "xray_json.h"

#include <algorithm>
#include <format>
#include <unordered_map>

namespace gb {

namespace {

constexpr std::size_t kMaxWounds = 16;   // per person
constexpr std::int64_t kHealHours = 12;  // alive this long after: it is a scar

std::string fill(std::string text, std::string_view key, std::string_view with) {
    for (std::size_t at = text.find(key); at != std::string::npos; at = text.find(key, at + with.size())) text.replace(at, key.size(), with);
    return text;
}

}  // namespace

std::string World::xrayPlayerName() const {
    if (playerRenown_.dragonborn || storySeen_.contains("firstsoul") || storyHas("firstsoul")) return "the Dragonborn";
    return !playerName_.empty() && playerName_ != "traveller" ? playerName_ : "the stranger";
}

void World::renameXrayPlayer() {
    const std::string name = xrayPlayerName();
    if (name == "the Dragonborn") return;  // he is one now: what was logged before can't be told apart
    for (auto& e : xray_.entries)
        if (e.byPlayer && (e.attacker == "the Dragonborn" || e.attacker == "the stranger")) e.attacker = name;
    for (auto& [id, p] : people_)
        for (auto& w : p.wounds)
            if (!w.scarred && (w.by == "the Dragonborn" || w.by == "the stranger")) w.by = name;
}

const xray::Entry& World::recordShot(xray::Entry e) {
    e.hour = now_;
    if (e.byPlayer) e.attacker = xrayPlayerName();  // the game layer doesn't know if he is the Dragonborn yet
    xray_.cap = static_cast<std::size_t>(std::max(1, settings_.xrayCap));
    if (Person* p = person(e.person)) {
        e.target = p->displayName();  // his name, not the game's "Bandit"
        if (e.kind.empty()) e.kind = std::string(toString(p->race));
        if (e.desc.severity > xray::Severity::Graze) {
            p->wounds.push_back({ now_, e.region, e.desc.vital, e.desc.severity, e.desc.wound, e.desc.story, e.attacker, false });
            if (p->wounds.size() > kMaxWounds) {
                // Forget the slightest, oldest first.
                auto worst = std::min_element(p->wounds.begin(), p->wounds.end(),
                                              [](const xray::Wound& a, const xray::Wound& b) { return a.severity != b.severity ? a.severity < b.severity : a.hour < b.hour; });
                p->wounds.erase(worst);
            }
            if (e.desc.severity >= xray::Severity::Serious && p->alive) p->memories.push_back({ now_, "wounded: " + e.desc.wound, 0.4f });
        }
        // The X-ray shows how he took it: a man who fears the element he was hit with flinches from it.
        const bool flinch = (e.weapon == xray::WeaponClass::Fire && p->fear == Fear::Fire) || (e.weapon == xray::WeaponClass::Frost && p->fear == Fear::Frost) ||
                            (e.weapon == xray::WeaponClass::Shock && p->fear == Fear::Lightning);
        if (flinch && !e.killed && e.byPlayer) learn(p->id, Fact::Fear, "the X-ray: you saw him flinch");
        if (e.desc.severity >= xray::Severity::Serious && e.byPlayer) learn(p->id, Fact::Wounds, "the X-ray log");
    }
    return xray_.add(std::move(e));
}

void World::scarWounds(Person& p, bool downed) {
    if (!p.alive) return;
    std::vector<xray::Wound*> fresh;
    for (auto& w : p.wounds)
        if (!w.scarred) fresh.push_back(&w);
    if (fresh.empty()) return;
    // The worst two of a fight make his story; the rest just heal.
    std::stable_sort(fresh.begin(), fresh.end(), [](const xray::Wound* a, const xray::Wound* b) { return a->severity > b->severity; });
    int told = 0;
    bool serious = false, spine = false;
    const int year = dateOf(now_).year;
    for (xray::Wound* w : fresh) {
        w->scarred = true;
        if (w->severity < xray::Severity::Serious) continue;
        serious = true;
        spine |= w->organ == xray::Organ::Spine;
        if (told >= 2 || w->story.empty()) continue;
        ++told;
        const std::string line = fill(fill(w->story, "{by}", w->by.empty() ? "a stranger" : w->by), "{his}", p.female ? "her" : "his");
        p.story.push_back({ year, line, now_ });
        p.memories.push_back({ now_, line, 0.8f });
        p.grudge = std::min(200.0f, p.grudge + 4 * settings_.grudgeScale);
        if (w->severity >= xray::Severity::Grievous && (p.metPlayer || p.nemesis))
            log(EventKind::PlayerDeed, std::format("{} {} - and lived.", p.displayName(), line), { p.id }, p.outfit, kNoOutfit, p.lastSeenHold, true);
    }
    if (downed) return;  // recordDowned counts the scar and rolls for crippling itself
    if (serious) ++p.scars;
    if (spine && !p.crippled && rng_.chance(0.6f)) {
        p.crippled = true;
        log(EventKind::PlayerDeed, std::format("{} lived, but will never walk right again.", p.displayName()), { p.id }, p.outfit, kNoOutfit, {}, true);
    }
    updateHate(p);
}

void World::healWounds() {
    for (auto& [id, p] : people_) {
        if (!p.alive) continue;
        const bool due = std::any_of(p.wounds.begin(), p.wounds.end(), [&](const xray::Wound& w) { return !w.scarred && now_ - w.hour >= kHealHours; });
        if (due) scarWounds(p, false);
    }
}

// ---- JSON --------------------------------------------------------------------------------------

namespace xray {

using nlohmann::json;

namespace {
json vec(Vec3 v) { return json::array({ v.x, v.y, v.z }); }
Vec3 vec(const json& j) { return j.is_array() && j.size() == 3 ? Vec3{ j[0].get<float>(), j[1].get<float>(), j[2].get<float>() } : Vec3{}; }
template <class E>
E en(const json& j, const char* key, E def) {
    return static_cast<E>(j.value(key, static_cast<int>(def)));
}
}  // namespace

json woundsToJson(const std::vector<Wound>& wounds) {
    json out = json::array();
    for (const auto& w : wounds)
        out.push_back({ { "h", w.hour }, { "r", static_cast<int>(w.region) }, { "o", static_cast<int>(w.organ) }, { "s", static_cast<int>(w.severity) },
                        { "t", w.text }, { "story", w.story }, { "by", w.by }, { "scar", w.scarred } });
    return out;
}

std::vector<Wound> woundsFromJson(const json& j) {
    std::vector<Wound> out;
    for (const auto& w : j)
        out.push_back({ w.value("h", std::int64_t{ 0 }), en(w, "r", Region::Chest), en(w, "o", Organ::None), en(w, "s", Severity::Light), w.value("t", ""),
                        w.value("story", ""), w.value("by", ""), w.value("scar", false) });
    return out;
}

json logToJson(const Log& log) {
    std::vector<std::string> names;
    std::unordered_map<std::string, int> index;
    json entries = json::array();
    for (const auto& e : log.entries) {
        json pose = json::array();
        for (const auto& b : e.pose) {
            auto [it, added] = index.try_emplace(b.name, static_cast<int>(names.size()));
            if (added) names.push_back(b.name);
            pose.insert(pose.end(), { it->second, static_cast<int>(b.parent), static_cast<int>(b.x), static_cast<int>(b.y), static_cast<int>(b.z) });
        }
        json organs = json::array();
        for (Organ o : e.organs) organs.push_back(static_cast<int>(o));
        entries.push_back({
            { "id", e.id }, { "h", e.hour }, { "animal", e.animal }, { "person", e.person }, { "ref", e.gameRef }, { "target", e.target }, { "kind", e.kind },
            { "by", e.attacker }, { "byPlayer", e.byPlayer }, { "hold", e.hold }, { "weaponName", e.weaponName }, { "weapon", static_cast<int>(e.weapon) },
            { "flags", e.flags }, { "dmg", e.damage }, { "hp", { e.healthBefore, e.healthAfter, e.healthMax } }, { "killed", e.killed }, { "dropped", e.dropped },
            { "src", e.source }, { "plan", static_cast<int>(e.plan) }, { "region", static_cast<int>(e.region) }, { "where", e.where }, { "organs", organs },
            { "broken", e.broken }, { "in", vec(e.entry) }, { "out", vec(e.exit) }, { "dir", vec(e.dir) }, { "through", e.through }, { "bone", e.bone },
            { "wound", e.desc.wound }, { "verdict", e.desc.verdict }, { "story", e.desc.story }, { "sev", static_cast<int>(e.desc.severity) },
            { "hunt", static_cast<int>(e.desc.hunt) }, { "vital", static_cast<int>(e.desc.vital) }, { "pose", pose },
        });
    }
    return { { "next", log.nextId }, { "names", names }, { "entries", entries } };
}

void logFromJson(const json& j, Log& log) {
    log.entries.clear();
    log.nextId = j.value("next", 1u);
    const auto names = j.value("names", std::vector<std::string>{});
    for (const auto& ej : j.value("entries", json::array())) {
        Entry e;
        e.id = ej.value("id", 0u);
        e.hour = ej.value("h", std::int64_t{ 0 });
        e.animal = ej.value("animal", false);
        e.person = ej.value("person", kNoPerson);
        e.gameRef = ej.value("ref", 0u);
        e.target = ej.value("target", "");
        e.kind = ej.value("kind", "");
        e.attacker = ej.value("by", "");
        e.byPlayer = ej.value("byPlayer", true);
        e.hold = ej.value("hold", "");
        e.weaponName = ej.value("weaponName", "");
        e.weapon = en(ej, "weapon", WeaponClass::Other);
        e.flags = ej.value("flags", std::uint8_t{ 0 });
        e.damage = ej.value("dmg", 0.0f);
        if (const auto& hp = ej.value("hp", json::array()); hp.size() == 3) e.healthBefore = hp[0], e.healthAfter = hp[1], e.healthMax = hp[2];
        e.killed = ej.value("killed", false);
        e.dropped = ej.value("dropped", false);
        e.source = ej.value("src", "");
        e.plan = en(ej, "plan", BodyPlan::Humanoid);
        e.region = en(ej, "region", Region::Chest);
        e.where = ej.value("where", "");
        for (const auto& o : ej.value("organs", json::array())) e.organs.push_back(static_cast<Organ>(o.get<int>()));
        e.broken = ej.value("broken", std::vector<std::string>{});
        e.entry = vec(ej.value("in", json::array()));
        e.exit = vec(ej.value("out", json::array()));
        e.dir = vec(ej.value("dir", json::array()));
        e.through = ej.value("through", false);
        e.bone = ej.value("bone", -1);
        e.desc.wound = ej.value("wound", "");
        e.desc.verdict = ej.value("verdict", "");
        e.desc.story = ej.value("story", "");
        e.desc.severity = en(ej, "sev", Severity::Light);
        e.desc.hunt = en(ej, "hunt", HuntVerdict::None);
        e.desc.vital = en(ej, "vital", Organ::None);
        const auto pose = ej.value("pose", std::vector<int>{});
        for (std::size_t i = 0; i + 4 < pose.size(); i += 5) {
            const auto ni = static_cast<std::size_t>(pose[i]);
            e.pose.push_back({ ni < names.size() ? names[ni] : std::string{}, static_cast<std::int16_t>(pose[i + 1]), static_cast<std::int16_t>(pose[i + 2]),
                               static_cast<std::int16_t>(pose[i + 3]), static_cast<std::int16_t>(pose[i + 4]) });
        }
        log.entries.push_back(std::move(e));
    }
    while (log.entries.size() > std::max<std::size_t>(log.cap, 1)) log.entries.pop_front();
}

}  // namespace xray
}  // namespace gb
