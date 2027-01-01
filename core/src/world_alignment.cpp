// Reputation: the player's true standing, what each hold believes of him, and how the world answers it
// (docs/DESIGN.md "Reputation: what the player is known for"; tables in data/alignment.json).
//
// A deed changes the truth at once. Belief is per hold and per deed: a deed seen in a hold is believed there (more
// witnesses, more firmly); a deed nobody saw is hidden until it comes out (a daily chance per kind: a body found, a
// witness talks; or the game says so: a report reaching the guards). Word of a known deed travels by road, each hop
// keeping hopFalloff of the belief, at a pace set by the player's fame (gb/renown.h): strangers where he has never been
// know only what fame carried there. Old deeds fold into each hold's settled belief.
#include "gb/world.h"

#include "gb/calendar.h"
#include "gb/news.h"
#include "gb/notices.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <format>
#include <nlohmann/json.hpp>

namespace gb {

std::string_view toString(Attitude a) {
    static constexpr std::array<std::string_view, 6> n{ "neutral", "admire", "trust", "fear", "dislike", "scorn" };
    return n[static_cast<std::size_t>(a) % n.size()];
}
std::string_view alignCrimeKey(Crime c) {
    static constexpr std::array<std::string_view, 6> n{ "assault", "murder", "theft", "pickpocket", "trespass", "horse_theft" };
    return n[static_cast<std::size_t>(c) % n.size()];
}
std::string_view toString(RemarkKind k) {
    static constexpr std::array<std::string_view, 4> n{ "greet", "threat", "persuade", "barter" };
    return n[static_cast<std::size_t>(k) % n.size()];
}

namespace {
float clampAlign(float v) { return std::clamp(v, -kAlignMax, kAlignMax); }
bool has(const std::vector<std::string>& v, std::string_view s) { return std::ranges::find(v, s) != v.end(); }
}  // namespace

// ---- reading the score ---------------------------------------------------------------------------------------------

float World::alignmentOverall() const {
    float hidden = 0;
    for (const auto& d : align_.deeds)
        if (d.hidden) hidden += d.delta;
    return clampAlign(align_.truth - hidden - align_.buried);
}

// What he did in this hold itself, beyond what all Skyrim knows: the known deeds done there (as firmly as the hold
// believes them), its standing, and its people who think well of him. At most areaMaxShift either way.
float World::areaShift(const std::string& hold) const {
    if (hold.empty() || !alignmentOn()) return 0;
    const AlignData& a = data_.align;
    float deeds = 0;
    if (auto it = align_.local.find(hold); it != align_.local.end()) deeds = it->second;
    for (const auto& d : align_.deeds) {
        if (d.hidden || d.hold != hold) continue;
        if (auto it = d.reach.find(hold); it != d.reach.end()) deeds += d.delta * it->second;
    }
    float standing = 0;
    if (auto it = player_.places.find(hold); it != player_.places.end()) standing = it->second.net();
    int liked = 0;
    for (const auto& [id, p] : people_) {
        if (!p.active() || p.regard < a.areaLikedRegard) continue;
        if ((!p.lastSeenHold.empty() ? p.lastSeenHold : p.homeHold) == hold) ++liked;
    }
    const float s = a.areaDeedWeight * deeds + a.areaStandingWeight * standing + a.areaLikedWeight * static_cast<float>(liked);
    return std::clamp(s, -a.areaMaxShift, a.areaMaxShift);
}

// A hold or faction never sees him in another tier than his overall name: a man with a bad name (below Neutral) has a bad name
// everywhere, at best Ruthless; a good one good everywhere, at worst Decent. Only a Neutral name lets one hold think
// him good and another bad (within areaMaxShift). The Neutral band is neutralBand either side of 0.
float World::alignLimit(float base, float v) const {
    const float n = data_.align.neutralBand;
    if (base < -n) v = std::min(v, -n - 0.01f);
    else if (base >= n) v = std::max(v, n);
    return clampAlign(v);
}

float World::believedIn(const std::string& hold) const {
    const float all = alignmentOverall();
    return alignLimit(all, all + areaShift(hold));
}

std::string World::areaNotice(const std::string& hold) const {
    if (hold.empty()) return {};
    std::string where = holdTitle(hold);
    if (!where.empty()) where[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(where[0])));
    const std::string here = rankOf(believedIn(hold)).name, all = rankOf(alignmentOverall()).name;
    return here == all ? std::format("{}: here you are {}, as everywhere.", where, here)
                       : std::format("{}: here you are {} (across Skyrim, {}).", where, here, all);
}

bool World::heardOfIn(const std::string& hold) const {
    if (auto it = align_.settled.find(hold); it != align_.settled.end() && std::abs(it->second) > 1) return true;
    for (const auto& d : align_.deeds)
        if (!d.hidden)
            if (auto it = d.reach.find(hold); it != d.reach.end() && it->second > 0.02f) return true;
    return false;
}

float World::outfitBelief(OutfitId id) const {
    const Outfit* o = outfit(id);
    if (!o) return believedIn(alignHold_);
    const AlignData& a = data_.align;
    // His overall reputation, moved by how the faction itself feels about him (its regard: work done for it, harm done
    // to it) and half what he did in the holds it holds, at most areaMaxShift.
    const auto& holds = o->holds.empty() ? data_.holds : o->holds;
    float local = 0;
    for (const auto& h : holds) local += areaShift(h);
    if (!holds.empty()) local /= static_cast<float>(holds.size());
    // Some hear of every bad deed, seen or not: the Night Mother's children know every murder.
    float base = alignmentOverall();
    if (has(a.seesHidden, o->key))
        for (const auto& d : align_.deeds)
            if (d.hidden && d.delta < 0) base += d.delta;
    // A faction that likes him sees him as it would have him: the decent better, the wicked (bandits, vampires,
    // cults: leaning < 0) worse, one of their own.
    const float regard = a.factionRegardWeight * o->regard * (leaningOf(id) < 0 ? -1.0f : 1.0f);
    return alignLimit(base, base + std::clamp(regard + 0.5f * local, -a.areaMaxShift, a.areaMaxShift));
}

const AlignRank& World::rankOf(float score) const {
    static const AlignRank none{ 0, "Unknown", "" };
    const auto& r = data_.align.ranks;
    if (r.empty()) return none;
    for (const auto& k : r)
        if (score >= k.min) return k;
    return r.back();
}

int World::bandOf(float score) const {
    const auto& r = data_.align.ranks;
    if (r.empty()) return 0;
    const AlignRank* k = &rankOf(score);
    const int i = static_cast<int>(k - r.data());
    return static_cast<int>(r.size()) / 2 - i;
}

float World::leaningOf(OutfitId id) const {
    const Outfit* o = outfit(id);
    if (!o) return 0;
    if (auto it = data_.align.leaning.find(o->key); it != data_.align.leaning.end()) return it->second;
    if (auto it = data_.align.kindLeaning.find(std::string(toString(o->kind))); it != data_.align.kindLeaning.end()) return it->second;
    return 0;
}

// The player's fame, 0..1: how fast and how far word of him travels.
float World::alignFame() const {
    const float cap = std::max(1.5f, data_.renown.renownCap);
    const float f = (renownFactor() - 1.0f) / (cap - 1.0f);
    const float lo = data_.align.minFame;
    return std::clamp(lo + f * (1.0f - lo), lo, 1.0f);
}

// Sticky: bad deeds count in full; good ones less, and against a bad name only a little a day.
float World::alignWeigh(float weight, bool atonement) {
    const AlignData& a = data_.align;
    if (weight <= 0) return weight * a.badScale;
    if (align_.truth >= 0) return weight * a.goodScale;
    const std::int64_t day = now_ / kHoursPerDay;
    if (day != align_.atoneDay) {
        align_.atoneDay = day;
        align_.atonedToday = 0;
    }
    const float want = weight * (atonement ? a.goodScale : a.atoneScale);
    const float got = std::clamp(a.atoneCapPerDay - align_.atonedToday, 0.0f, want);
    align_.atonedToday += got;
    return got;
}

// ---- deeds ------------------------------------------------------------------------------------------------------

void World::alignLog(const AlignDeed& d, bool known) {
    if (std::abs(d.delta) < 0.5f) return;  // a kindness the day's atonement cap no longer counts moved nothing: not "what moved it"
    align_.recent.push_back({ d.hour, d.what, d.hold, d.delta, known, d.id });
    while (align_.recent.size() > data_.align.keepRecent) align_.recent.erase(align_.recent.begin());
}

// A notice for a deed that moved his name: "Reputation +10", what and where, then what the world now calls him or
// that no one knows. It shows on the gauge (RepShift), small ones too; those under noticeMin leave no history. Old deeds known by rumour (an old
// save's catch-up) send nothing.
void World::alignNotice(const AlignDeed& d, bool rumour) {
    if (!onNotice || rumour || std::abs(d.delta) < 0.5f) return;
    const int pts = static_cast<int>(std::lround(d.delta));
    if (pts == 0) return;
    NoticeMsg m;
    m.key = pts > 0 ? "rep.up" : "rep.down";
    m.title = std::format("Reputation {:+}", pts);
    m.text = d.what;
    if (!m.text.empty()) m.text[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(m.text[0])));
    if (!d.hold.empty()) m.text += ", " + holdTitle(d.hold);
    m.sub = d.masked ? "Seen, but no one knew it was you." : d.hidden ? "No one knows. Only you."
                                                                   : "Your name across Skyrim: " + rankOf(alignmentOverall()).name;
    RepShift r;
    r.to = align_.truth;
    r.from = clampAlign(r.to - d.delta);
    r.rank = rankOf(r.to).name;
    const bool turned = r.rank != rankOf(r.from).name;
    r.risen = turned && d.delta > 0;
    r.fallen = turned && d.delta < 0;
    r.slight = std::abs(d.delta) < data_.align.noticeMin;
    m.rep = r;
    onNotice(m);
}

void World::debugReputation(float delta) {
    if (alignmentOn()) align_.truth = clampAlign(align_.truth + delta);
}

std::uint32_t World::alignmentDeed(const std::string& key, const AlignContext& ctx) {
    if (!alignmentOn()) return 0;
    const auto it = data_.align.deeds.find(key);
    if (it == data_.align.deeds.end()) return 0;
    const AlignDeedType& t = it->second;
    const float delta = alignWeigh(t.weight * ctx.scale, t.atonement);
    // (Atonement spent for today: delta is 0; it still happened and the menu shows it.)
    align_.truth = clampAlign(align_.truth + delta);
    AlignDeed d;
    d.id = align_.nextId++;
    d.key = key;
    d.what = ctx.what.empty() ? t.what : ctx.what;
    d.hold = ctx.hold.empty() ? alignHold_ : ctx.hold;
    d.delta = delta;
    d.hour = now_;
    d.victim = ctx.victim;
    d.loud = t.loud;
    const AlignData& a = data_.align;
    if (ctx.rumour) {
        // The past, known by rumour: everywhere a little, as far as fame carried it.
        const float f = alignFame();
        for (const auto& h : data_.holds) d.reach[h] = a.rumourReach * f;
    } else if (t.loud) {
        // The province hears of it: firm where it happened, by road elsewhere, sooner the more famous he is.
        if (!d.hold.empty()) d.reach[d.hold] = 1.0f;
        const float f = alignFame();
        for (const auto& h : data_.holds) {
            if (h == d.hold) continue;
            const int hops = d.hold.empty() ? 2 : holdDistance(d.hold, h);
            d.reach[h] = std::max(d.reach[h], (0.5f + 0.4f * f) * std::pow(a.hopFalloff, 0.5f * static_cast<float>(std::min(hops, 6))));
        }
    } else if (ctx.witnesses > 0 && !ctx.faceHidden && !t.secret && !d.hold.empty()) {
        d.reach[d.hold] = std::min(1.0f, a.witnessReach + 0.05f * static_cast<float>(ctx.witnesses - 1));
    } else {
        d.hidden = true;
        d.masked = ctx.faceHidden && ctx.witnesses > 0;
    }
    if (!d.hidden && (key == "murder") && !ctx.place.empty()) ++align_.placeKills[ctx.place];
    publicCrime(d, ctx.scale);
    alignLog(d, !d.hidden);
    alignNotice(d, ctx.rumour);
    align_.deeds.push_back(std::move(d));
    return align_.deeds.back().id;
}

bool World::alignmentFoundOut(std::uint32_t deedId, const std::string& hold, float firmness) {
    for (auto& d : align_.deeds) {
        if (d.id != deedId) continue;
        const std::string h = hold.empty() ? d.hold : hold;
        const bool was = d.hidden;
        d.hidden = false;
        d.masked = false;
        if (!h.empty()) d.reach[h] = std::max(d.reach[h], std::min(1.0f, data_.align.witnessReach * firmness));
        for (auto& r : align_.recent)
            if (r.id == d.id) r.known = true;
        if (was) publicCrime(d, 1);
        if (was && d.key == "murder" && !d.hold.empty()) ++align_.placeKills[d.hold];
        return was;
    }
    return false;
}

bool World::alignmentFoundOutVictim(PersonId victim, const std::string& hold, float firmness) {
    if (victim == kNoPerson) return false;
    for (auto it = align_.deeds.rbegin(); it != align_.deeds.rend(); ++it)
        if (it->victim == victim) return alignmentFoundOut(it->id, hold, firmness);
    return false;
}

void World::alignmentOutcome(const AlignQuest& q, bool rumour) {
    const AlignData& a = data_.align;
    if (has(align_.quests, q.key)) return;
    align_.quests.push_back(q.key);
    std::string deed = q.deed;
    float scale = 1;
    if (deed.empty()) {
        deed = q.weight >= 0 ? "quest_good" : "quest_bad";
        scale = std::abs(q.weight);
    } else if (q.weight != 0) {
        const float base = a.deeds.at(deed).weight;
        scale = base != 0 ? q.weight / base : 1;
    }
    AlignContext ctx;
    ctx.hold = q.hold.empty() ? alignHold_ : q.hold;
    ctx.scale = scale;
    ctx.what = q.what;
    ctx.witnesses = 1;
    ctx.rumour = rumour;
    alignmentDeed(deed, ctx);
}

// An outcome counted for a quest that had ended another way (AlignQuest::recheck). Its deed is taken out of the truth and
// out of what people know; one too old to be listed any more is taken out by its rule's own weight.
void World::alignmentTakeBack(const AlignQuest& q) {
    if (!std::erase(align_.quests, q.key)) return;
    const AlignData& a = data_.align;
    float delta = q.weight * (q.weight <= 0 ? a.badScale : a.goodScale);
    bool hidden = false;
    if (const auto d = std::ranges::find(align_.deeds, q.what, &AlignDeed::what); d != align_.deeds.end()) {
        delta = d->delta;
        hidden = d->hidden;
        if (const auto c = public_.crimes.find(d->key); !hidden && c != public_.crimes.end()) {
            const float base = q.deed.empty() ? 0 : a.deeds.at(q.deed).weight;
            c->second -= std::max(1, base != 0 ? static_cast<int>(std::lround(q.weight / base)) : 1);
            if (c->second <= 0) public_.crimes.erase(c);
        }
        align_.deeds.erase(d);
    } else {
        const auto r = std::ranges::find(align_.recent, q.what, &AlignLog::what);
        if (r != align_.recent.end()) {
            delta = r->delta;
            hidden = !r->known;
        } else {
            hidden = !q.deed.empty() && a.deeds.at(q.deed).secret && align_.buried <= delta + 0.5f;
        }
        if (hidden) align_.buried -= delta;
        else if (r != align_.recent.end())  // folded: the hold's own memory of it, as firm as a rumour is
            if (const auto l = align_.local.find(r->hold); l != align_.local.end()) l->second -= delta * a.rumourReach * alignFame();
    }
    std::erase_if(align_.recent, [&](const AlignLog& r) { return r.what == q.what; });
    align_.truth = clampAlign(align_.truth - delta);
}

// What only his story knows (words he said, storyReport). One not looked at yet waits for the renown poll, which can tell
// the past from the news.
void World::alignmentFromStory() {
    if (!alignmentOn()) return;
    for (const auto& q : data_.align.quests)
        if (!q.story.empty() && has(align_.watched, q.key) && std::ranges::all_of(q.story, [&](const std::string& k) { return storySeen_.contains(k); })) alignmentOutcome(q, false);
}

void World::alignmentFromRenown(const PlayerRenown& r) {
    if (!alignmentOn()) return;
    const AlignData& a = data_.align;
    // Quest outcomes, each once. One added by an update that this save finished long ago is his past (rumour, no notice).
    for (const auto& key : r.alignMisread)
        if (const auto q = std::ranges::find(a.quests, key, &AlignQuest::key); q != a.quests.end()) alignmentTakeBack(*q);
    const bool before = !align_.stats.empty() || !align_.quests.empty() || !align_.watched.empty();
    for (const auto& key : r.alignQuests)
        if (const auto q = std::ranges::find(a.quests, key, &AlignQuest::key); q != a.quests.end()) alignmentOutcome(*q, before && !has(align_.watched, key));
    for (const auto& q : a.quests) {
        if (has(align_.watched, q.key)) continue;
        if (!q.story.empty() && std::ranges::all_of(q.story, [&](const std::string& k) { return storySeen_.contains(k); })) alignmentOutcome(q, true);
        align_.watched.push_back(q.key);
    }
    // Stats: the first count a save reports is the past (rumour everywhere); later increments are deeds.
    for (const auto& s : a.stats) {
        const auto it = r.stats.find(s.stat);
        if (it == r.stats.end()) continue;
        const int count = it->second;
        auto seen = align_.stats.find(s.stat);
        if (seen == align_.stats.end()) {
            align_.stats[s.stat] = count;
            if (count <= 0 || s.perCount == 0 || s.deed.empty()) continue;
            const float base = a.deeds.at(s.deed).weight;
            if (base == 0) continue;
            AlignContext ctx;
            ctx.rumour = true;
            ctx.scale = s.perCount * static_cast<float>(s.cap > 0 ? std::min(count, s.cap) : count) / base;
            ctx.what = std::format("{} ({} on record)", a.deeds.at(s.deed).what, count);
            alignmentDeed(s.deed, ctx);
            continue;
        }
        const int before = seen->second;
        seen->second = count;
        if (count <= before || !s.live || s.deed.empty()) continue;
        AlignContext ctx;
        ctx.hold = alignHold_;
        ctx.scale = s.once ? 1.0f : static_cast<float>(count - before);
        ctx.witnesses = 1;  // the one bribed, threatened or cured knows
        alignmentDeed(s.deed, ctx);
    }
}

// ---- people and their answer ---------------------------------------------------------------------------------------

Nature World::natureOf(const Person& p) const {
    Nature n;
    float m = 0.5f * leaningOf(p.outfit);
    if (auto it = data_.align.faithLeaning.find(p.faith); it != data_.align.faithLeaning.end()) m += 0.3f * it->second;
    m += 0.15f * p.traits.piety + 0.15f * p.traits.warmth - 0.2f * p.traits.violence;
    switch (p.temper) {
    case Temper::Loyal: m += 0.15f; break;
    case Temper::Greedy: m -= 0.15f; break;
    case Temper::Cold: m -= 0.1f; break;
    case Temper::Hothead: m -= 0.05f; break;
    default: break;
    }
    n.moral = std::clamp(m, -1.0f, 1.0f);
    float c = 0.5f;
    switch (p.temper) {
    case Temper::Coward: c = 0.1f; break;
    case Temper::Hothead: c = 0.9f; break;
    case Temper::Proud: c = 0.8f; break;
    case Temper::Cold: c = 0.65f; break;
    default: break;
    }
    n.courage = std::clamp(c + 0.2f * p.traits.violence, 0.0f, 1.0f);
    n.proud = p.temper == Temper::Proud || p.temper == Temper::Hothead;
    if (const Outfit* o = outfit(p.outfit)) n.outfitKey = o->key;
    n.hold = p.lastSeenHold;
    return n;
}

Reaction World::reaction(const Nature& n, RemarkKind kind) {
    Reaction r;
    if (!alignmentOn()) return r;
    const AlignData& a = data_.align;
    const std::string hold = n.hold.empty() ? alignHold_ : n.hold;
    float b = believedIn(hold);
    if (!n.outfitKey.empty()) {
        // His outfit's word counts as much as the town's.
        for (const auto& o : outfits_)
            if (o.key == n.outfitKey) {
                b = 0.5f * b + 0.5f * outfitBelief(o.id);
                break;
            }
    }
    r.believed = b;
    r.rank = rankOf(b).name;
    const float mag = std::abs(b);
    if (mag < a.neutralBand) return r;
    const float s = std::clamp((mag - a.neutralBand) / (kAlignMax - a.neutralBand), 0.0f, 1.0f);
    const bool bad = b < 0;
    const bool good = n.moral > 0.2f, wicked = n.moral < -0.2f;
    Attitude att = Attitude::Neutral;
    float st = 0;
    if (bad) {
        if (good) {
            att = n.courage < 0.4f ? Attitude::Fear : (n.proud || n.courage > 0.75f) ? Attitude::Scorn : Attitude::Dislike;
            st = s * (0.5f + 0.5f * n.moral);
        } else if (wicked) {
            att = Attitude::Admire;
            st = s * (0.5f - 0.5f * n.moral);
        } else if (s > 0.35f) {
            att = n.courage < 0.6f ? Attitude::Fear : Attitude::Dislike;
            st = s * 0.6f;
        }
    } else {
        if (good) {
            att = s < 0.55f ? Attitude::Trust : Attitude::Admire;
            st = s * (0.5f + 0.5f * n.moral);
        } else if (wicked) {
            att = n.courage < 0.3f ? Attitude::Fear : (n.proud || n.courage > 0.6f) ? Attitude::Scorn : Attitude::Dislike;
            st = s * (0.5f - 0.5f * n.moral);
        } else {
            att = Attitude::Trust;
            st = s * 0.5f;
        }
    }
    if (n.child && bad && s > 0.5f) att = Attitude::Fear;  // children run from a monster, whatever their parents say
    r.attitude = att;
    r.strength = std::clamp(st, 0.0f, 1.0f);
    const float k = r.strength;
    if (settings_.alignPrices) {
        float p = 1;
        switch (att) {
        case Attitude::Scorn: p += a.priceSwing * k; break;            // contempt: pay for it
        case Attitude::Dislike: p += a.priceSwing * k * 0.6f; break;
        case Attitude::Fear: p -= a.priceSwing * k * 0.8f; break;      // whatever keeps you happy
        case Attitude::Admire: p -= a.priceSwing * k * 0.5f; break;
        case Attitude::Trust: p -= a.priceSwing * k * 0.35f; break;    // the grateful
        default: break;
        }
        if (n.fence && !bad) p += a.priceSwing * s * 0.4f;           // a fence charges a saint for the risk
        r.price = std::clamp(p, 0.6f, 1.5f);
    }
    if (settings_.alignSpeech) {
        const float w = a.speechSwing * k;
        switch (att) {
        case Attitude::Trust:
        case Attitude::Admire: r.persuade = w; r.intimidate = bad ? w * 0.5f : 0; break;
        case Attitude::Fear: r.intimidate = w; break;
        case Attitude::Dislike: r.persuade = -w * 0.6f; r.intimidate = -w * 0.3f; break;
        case Attitude::Scorn: r.persuade = -w; r.intimidate = -w; break;  // the brave despise him
        default: break;
        }
    }
    if (settings_.alignRemarks && att != Attitude::Neutral) {
        const std::string base = std::format("{}.{}", toString(att), toString(kind));
        const std::vector<std::string>* lines = nullptr;
        if (auto it = a.remarks.find(base + (bad ? ".bad" : ".good")); it != a.remarks.end() && !it->second.empty()) lines = &it->second;
        else if (auto jt = a.remarks.find(base); jt != a.remarks.end() && !jt->second.empty()) lines = &jt->second;
        if (lines) {
            std::string line = (*lines)[static_cast<std::size_t>(alignRng_.range(0, static_cast<int>(lines->size()) - 1))];
            if (auto pos = line.find("{rank}"); pos != std::string::npos) line.replace(pos, 6, r.rank);
            if (auto pos = line.find("{title}"); pos != std::string::npos)
                line.replace(pos, 7, align_.titles.empty() ? std::string("you") : align_.titles.back());
            r.remark = std::move(line);
        }
    }
    return r;
}

// ---- outfits ------------------------------------------------------------------------------------------------------

float World::alignJobWeight(OutfitId id) const {
    if (!alignmentOn()) return 1;
    const float l = leaningOf(id), b = outfitBelief(id);
    if (l > 0.3f && b <= -400) return 0;          // the decent won't hire the wicked
    if (l < -0.3f && b >= 400) return 0.35f;      // the wicked don't trust a saint
    const float agree = l * b / kAlignMax;        // + when the outfit likes what it hears
    return std::clamp(1.0f + 2.0f * agree, 0.25f, 3.0f);
}

float World::alignRewardScale(OutfitId id) const {
    if (!alignmentOn()) return 1;
    const float agree = leaningOf(id) * outfitBelief(id) / kAlignMax;
    return 1.0f + (agree > 0 ? data_.jobs.payLiked : data_.jobs.payLoathed) * std::clamp(agree, -1.0f, 1.0f);
}

float World::alignBountyScale() const {
    if (!alignmentOn()) return 1;
    const float b = believedIn(alignHold_);
    if (b > -data_.align.neutralBand) return 1;
    const float s = std::clamp((-b - data_.align.neutralBand) / (kAlignMax - data_.align.neutralBand), 0.0f, 1.0f);
    return 1.0f + data_.align.repeatBounty * s;
}

bool World::alignAidRefused(OutfitId id) const {
    if (!alignmentOn()) return false;
    const float l = leaningOf(id), b = outfitBelief(id);
    return (l > 0.3f && b <= -400) || (l < -0.3f && b >= 600);
}

std::vector<AlignView> World::alignHolds() const {
    std::vector<AlignView> out;
    const float all = alignmentOverall();
    for (const auto& h : data_.holds) {
        const float s = areaShift(h), b = alignLimit(all, all + s);
        out.push_back({ h, b, rankOf(b).name, heardOfIn(h) || std::abs(all) >= data_.align.neutralBand || std::abs(s) >= 1, b - all });
    }
    return out;
}

std::vector<AlignView> World::alignOutfits() const {
    std::vector<AlignView> out;
    for (const auto& o : outfits_) {
        if (!o.present() || o.kind == OutfitKind::Power || std::abs(leaningOf(o.id)) < 0.3f) continue;
        const float b = outfitBelief(o.id);
        if (std::abs(b) < data_.align.neutralBand && std::abs(o.regard) < 1) continue;  // no opinion of him either way
        out.push_back({ o.name, b, rankOf(b).name, true, b - alignmentOverall() });
    }
    std::ranges::sort(out, [](const AlignView& x, const AlignView& y) { return std::abs(x.believed) > std::abs(y.believed); });
    if (out.size() > 10) out.resize(10);
    return out;
}

// ---- the daily round ------------------------------------------------------------------------------------------------

void World::alignmentDaily() {
    if (!alignmentOn()) return;
    const AlignData& a = data_.align;
    const float fame = alignFame();
    // Hidden deeds come out: a body found, a witness who talks after all. A masked deed less often.
    for (auto& d : align_.deeds) {
        if (!d.hidden) continue;
        const auto t = a.deeds.find(d.key);
        if (t == a.deeds.end() || t->second.discover <= 0 || now_ - d.hour > std::int64_t{ t->second.discoverDays } * kHoursPerDay) continue;
        if (alignRng_.chance(t->second.discover * (d.masked ? 0.5f : 1.0f))) {
            alignmentFoundOut(d.id, d.hold, 0.7f);
            if (std::abs(d.delta) >= 20)
                log(EventKind::PlayerDeed, std::format("Word got out in {}: you {}.", d.hold.empty() ? std::string("town") : holdTitle(d.hold), d.what), {}, kNoOutfit,
                    kNoOutfit, d.hold, true);
        }
    }
    // Word travels by road.
    for (auto& d : align_.deeds) {
        if (d.hidden || d.reach.empty()) continue;
        const float loudness = std::clamp(std::abs(d.delta) / 60.0f, 0.3f, 1.0f);
        const float rate = std::clamp(a.spreadPerDay * fame * loudness * 3.0f, 0.0f, 1.0f);
        std::map<std::string, float> next = d.reach;
        for (const auto& h2 : data_.holds) {
            float target = 0;
            for (const auto& [h1, r1] : d.reach) target = std::max(target, r1 * std::pow(a.hopFalloff, static_cast<float>(std::min(holdDistance(h1, h2), 9))));
            // How far word goes at all depends on how famous he is.
            target *= h2 == d.hold ? 1.0f : (0.35f + 0.65f * fame);
            const float cur = d.reach.contains(h2) ? d.reach.at(h2) : 0.0f;
            if (target > cur + 0.005f) next[h2] = cur + (target - cur) * rate;
        }
        d.reach = std::move(next);
    }
    // Old news settles.
    const std::int64_t foldAge = std::int64_t{ a.foldDays } * kHoursPerDay;
    for (auto& d : align_.deeds) {
        if (d.hidden || now_ - d.hour < foldAge) continue;
        for (const auto& [h, r] : d.reach) align_.settled[h] = clampAlign(align_.settled[h] + d.delta * r);
        if (auto it = d.reach.find(d.hold); it != d.reach.end() && !d.hold.empty()) align_.local[d.hold] += d.delta * it->second;  // the hold's own memory
        d.reach.clear();
        d.key.clear();  // folded
    }
    std::erase_if(align_.deeds, [&](const AlignDeed& d) {
        if (d.key.empty()) return true;
        if (!d.hidden) return false;
        const auto t = a.deeds.find(d.key);
        const int days = t == a.deeds.end() ? 0 : (t->second.discover > 0 ? t->second.discoverDays : 0);
        if (now_ - d.hour <= std::int64_t{ std::max(days, a.foldDays) } * kHoursPerDay * 2) return false;
        align_.buried += d.delta;  // buried for good: in the truth, never in his reputation
        return true;
    });
    // Outfits answer what they hear: the good send hunters after a monster, the wicked cool toward one of their own
    // kind and take aim at a saint.
    for (auto& o : outfits_) {
        if (!o.present() || o.kind == OutfitKind::Power) continue;
        const float l = leaningOf(o.id);
        if (std::abs(l) < 0.3f) continue;
        const float b = outfitBelief(o.id);
        const float before = o.playerHeat;
        if (l > 0 && b <= -400) {
            o.playerHeat = std::min(100.0f, o.playerHeat + a.hunterHeatPerDay * l * (-b / kAlignMax));
            if (before < 30 && o.playerHeat >= 30)
                log(EventKind::PlayerDeed, std::format("{} have heard what you are, and mean to put an end to you.", o.name), {}, o.id, kNoOutfit, {}, true);
        } else if (l < 0 && b <= -400) {
            o.playerHeat = std::max(0.0f, o.playerHeat - a.hunterHeatPerDay * 0.5f * (-l));
        } else if (l < 0 && b >= 600) {
            o.playerHeat = std::min(100.0f, o.playerHeat + a.hunterHeatPerDay * 0.5f * (-l) * (b / kAlignMax));
            if (before < 30 && o.playerHeat >= 30)
                log(EventKind::PlayerDeed, std::format("{} are sick of hearing your name praised.", o.name), {}, o.id, kNoOutfit, {}, true);
        }
    }
    alignTitles();
}

// Names that follow him: the Butcher of a town where his murders are known, the Saint or the Terror of a hold.
void World::alignTitles() {
    auto give = [&](const std::string& t, const std::string& hold, const std::string& why) {
        if (has(align_.titles, t)) return;
        align_.titles.push_back(t);
        if (!has(titles_, t)) titles_.push_back(t);
        log(EventKind::PlayerDeed, std::format("They have started calling you {} ({}).", t, why), {}, kNoOutfit, kNoOutfit, hold, true);
    };
    for (const auto& [place, n] : align_.placeKills)
        if (n >= 3) give(std::format("the Butcher of {}", place), place, std::format("{} murders they know of", n));
    // Only where he earned it himself: the hold's own memory of him (half the area shift or more), not his name alone.
    const float earned = 0.5f * data_.align.areaMaxShift;
    for (const auto& h : data_.holds) {
        const float b = believedIn(h), s = areaShift(h);
        if (b >= 600 && s >= earned) give(std::format("the Saint of {}", holdTitle(h)), h, "the good you did there");
        else if (b <= -700 && s <= -earned) give(std::format("the Terror of {}", holdTitle(h)), h, "what you did there");
    }
}

// ---- saves ----------------------------------------------------------------------------------------------------------

void World::alignToJson(void* rootPtr) const {
    auto& root = *static_cast<nlohmann::json*>(rootPtr);
    nlohmann::json deeds = nlohmann::json::array();
    for (const auto& d : align_.deeds)
        deeds.push_back({ { "id", d.id }, { "key", d.key }, { "what", d.what }, { "hold", d.hold }, { "d", d.delta }, { "h", d.hour }, { "hidden", d.hidden },
                          { "masked", d.masked }, { "loud", d.loud }, { "victim", d.victim }, { "reach", d.reach } });
    nlohmann::json recent = nlohmann::json::array();
    for (const auto& r : align_.recent)
        recent.push_back({ { "h", r.hour }, { "what", r.what }, { "hold", r.hold }, { "d", r.delta }, { "known", r.known }, { "id", r.id } });
    root["alignment"] = { { "truth", align_.truth }, { "settled", align_.settled }, { "deeds", deeds }, { "recent", recent }, { "stats", align_.stats },
                          { "quests", align_.quests }, { "watched", align_.watched }, { "atoned", align_.atonedToday }, { "atoneDay", align_.atoneDay }, { "nextId", align_.nextId },
                          { "titles", align_.titles }, { "placeKills", align_.placeKills }, { "here", alignHold_ },
                          { "buried", align_.buried }, { "local", align_.local } };
}

void World::alignFromJson(const void* rootPtr) {
    const auto& root = *static_cast<const nlohmann::json*>(rootPtr);
    const auto it = root.find("alignment");
    if (it == root.end()) return;  // a save from before reputation: the catch-up comes from the game's stats
    const auto& j = *it;
    align_ = {};
    alignHold_ = j.value("here", alignHold_);  // where he stood: the page's "what this hold believes" until he moves
    align_.truth = j.value("truth", 0.0f);
    align_.settled = j.value("settled", std::map<std::string, float>{});
    for (const auto& d : j.value("deeds", nlohmann::json::array())) {
        AlignDeed x;
        x.id = d.value("id", 0u);
        x.key = d.value("key", "");
        // Saves from before the light/dark names became good/bad (2026-12-16).
        static const std::map<std::string, std::string> kOld = { { "quest_light", "quest_good" }, { "quest_dark", "quest_bad" },
            { "job_light", "job_good" }, { "job_dark", "job_bad" }, { "secret_dark", "secret_bad" } };
        if (const auto old = kOld.find(x.key); old != kOld.end()) x.key = old->second;
        x.what = d.value("what", "");
        x.hold = d.value("hold", "");
        x.delta = d.value("d", 0.0f);
        x.hour = d.value("h", std::int64_t{ 0 });
        x.hidden = d.value("hidden", false);
        x.masked = d.value("masked", false);
        x.loud = d.value("loud", false);
        x.victim = d.value("victim", kNoPerson);
        x.reach = d.value("reach", std::map<std::string, float>{});
        align_.deeds.push_back(std::move(x));
    }
    for (const auto& r : j.value("recent", nlohmann::json::array()))
        align_.recent.push_back({ r.value("h", std::int64_t{ 0 }), r.value("what", ""), r.value("hold", ""), r.value("d", 0.0f), r.value("known", false), r.value("id", 0u) });
    align_.stats = j.value("stats", std::map<std::string, int>{});
    align_.quests = j.value("quests", std::vector<std::string>{});
    align_.watched = j.value("watched", std::vector<std::string>{});
    align_.atonedToday = j.value("atoned", 0.0f);
    align_.atoneDay = j.value("atoneDay", std::int64_t{ -1 });
    align_.nextId = j.value("nextId", 1u);
    align_.titles = j.value("titles", std::vector<std::string>{});
    align_.placeKills = j.value("placeKills", std::map<std::string, int>{});
    align_.buried = j.value("buried", 0.0f);
    align_.local = j.value("local", std::map<std::string, float>{});
}

}  // namespace gb
