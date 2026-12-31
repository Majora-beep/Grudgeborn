// Recruitment: people joining, leaving and changing outfits, within each outfit's own strict rules (data/recruitment.json).
//
// Admission is the hard rule, checked first: the Thalmor take Altmer, the families take kin and in-laws, the covens take
// those they turned, the Brotherhood takes killers. Only those who pass are weighed by the soft side: what pushes a man
// (poverty, grief, revenge, crime, faith, being lost, a grudge) and how well he suits an outfit (race, hold, faith, trade,
// temper, traits, kin inside, pay). Drives seek men out, harder in wartime; the poor drift into banditry; the bereaved
// and the devout seek out an order; the losing side of a war bleeds deserters. Ranks can carry a power (the Circle's
// werewolf blood), and some outfits turn every recruit (the Frostmoon pack).
#include "gb/calendar.h"
#include "gb/world.h"
#include "rules.h"
#include "rules_recruit.h"

#include <algorithm>
#include <format>
#include <nlohmann/json.hpp>

namespace gb {

namespace R = rules;
using nlohmann::json;

namespace {

const RecruitDef kNoDef = [] {
    RecruitDef d;
    d.admit.never = true;
    d.admit.neverWhy = "no rule for it";
    return d;
}();

bool has(const std::vector<std::string>& v, std::string_view s) { return std::ranges::find(v, s) != v.end(); }
template <class T>
bool has(const std::vector<T>& v, T x) {
    return std::ranges::find(v, x) != v.end();
}

// A stable per-person roll in -1..1 (an innate gift, a rare exception): the same answer every time it is asked.
float innate(PersonId id, std::string_view salt) {
    std::uint64_t h = 1469598103934665603ull ^ (static_cast<std::uint64_t>(id) * 0x9E3779B97F4A7C15ull);
    for (char c : salt) h = (h ^ static_cast<unsigned char>(c)) * 1099511628211ull;
    h ^= h >> 29;
    return static_cast<float>(h % 20001) / 10000.0f - 1.0f;
}

bool kinBond(BondKind k) { return k != BondKind::Friend && k != BondKind::Rival; }
const char* his(const Person& p) { return p.female ? "her" : "his"; }

std::string beastName(BloodKind b) { return b == BloodKind::Werebear ? "werebear" : b == BloodKind::Vampire ? "vampire" : "werewolf"; }

}  // namespace

// ---- the rules ---------------------------------------------------------------------------------------------------

const RecruitDef& World::recruitDef(OutfitId id) const {
    const Outfit* o = outfit(id);
    if (!o) return kNoDef;
    if (auto it = data_.recruit.outfits.find(o->key); it != data_.recruit.outfits.end()) return it->second;
    if (auto it = data_.recruit.kinds.find(o->kind); it != data_.recruit.kinds.end()) return it->second;
    return kNoDef;
}

namespace {

bool faithIn(const WorldData& d, const std::vector<std::string>& list, const std::string& faith) {
    for (const auto& f : list) {
        if (f == faith) return true;
        if (f == "divines" && has(d.divines, faith)) return true;
        if (f == "princes" && has(d.princes, faith)) return true;
    }
    return false;
}

// One admission rule set against a person. outfitId: whose members count as kin, sponsors and spouses.
bool passes(const World& w, const Admission& a, const Person& p, OutfitId outfitId, bool approached, std::string* why) {
    auto no = [&](const std::string& reason) {
        if (why) *why = reason.empty() ? "refused" : reason;
        return false;
    };
    if (a.never) return no(a.neverWhy);
    if (!a.gate.empty() && !w.questReached(a.gate)) return no(a.gateWhy.empty() ? "not yet" : a.gateWhy);
    if (!p.civilized()) return no("not a man to join anything");

    auto members = [&](auto pred) {
        for (const auto& b : p.bonds) {
            if (!pred(b.kind)) continue;
            const Person* q = w.person(b.other);
            if (q && q->outfit == outfitId && q->alive && !q->quit) return true;
        }
        return false;
    };
    const bool kinInside = members(kinBond);
    const bool spouseInside = members([](BondKind k) { return k == BondKind::Spouse; });
    const bool friendInside = members([](BondKind k) { return k == BondKind::Friend; });

    // Transformation only: the covens take those they turned, and nothing else about him matters.
    if (a.turnedOnly != BloodKind::None) {
        if (w.bloodOf(p) == a.turnedOnly && w.bloodFromOf(p) == outfitId) return true;
        return no(a.turnedWhy.empty() ? "only those it turned" : a.turnedWhy);
    }
    if (const BloodKind pb = w.bloodOf(p); pb != BloodKind::None && has(a.bloodNot, pb)) return no(a.bloodNotWhy.empty() ? "his blood bars him" : a.bloodNotWhy);
    if (has(a.racesNot, p.race)) return no(a.racesNotWhy.empty() ? a.racesWhy : a.racesNotWhy);
    if (!a.races.empty() && !has(a.races, p.race)) {
        const bool wife = a.spouseAnyRace && spouseInside;
        const bool rare = has(a.rareRaces, p.race) && !a.rareFaith.empty() && p.faith == a.rareFaith && p.traits.piety > 0.3f &&
                          (innate(p.id, "rare") + 1.0f) * 0.5f < a.rareChance;
        if (!wife && !rare) return no(a.racesWhy.empty() ? "not of its people" : a.racesWhy);
    }
    if (auto rh = a.raceHolds.find(p.race); rh != a.raceHolds.end() && !has(rh->second, p.homeHold)) return no(a.racesWhy);
    if (!a.homeHolds.empty() && !has(a.homeHolds, p.homeHold)) return no(a.homeWhy.empty() ? "not born to its ground" : a.homeWhy);
    if (a.bloodOnly && !kinInside) return no(a.bloodWhy.empty() ? "kin and in-laws only" : a.bloodWhy);
    if (!a.faiths.empty()) {
        const bool keeps = faithIn(w.data(), a.faiths, p.faith) && p.traits.piety >= a.minPiety;
        const bool devoutElsewhere = p.traits.piety > 0.3f && !p.faith.empty() && p.faith != "none" && !faithIn(w.data(), a.faiths, p.faith);
        const bool lost = p.stress > 0.55f || p.calling.want > 0.6f;
        if (!keeps && !(a.converts && lost && !devoutElsewhere)) return no(a.faithWhy.empty() ? "not of its faith" : a.faithWhy);
    }
    if (!a.faithsNot.empty() && faithIn(w.data(), a.faithsNot, p.faith) && p.traits.piety >= a.faithNotDevout)
        return no(a.faithNotWhy.empty() ? "his faith bars him" : a.faithNotWhy);
    if (a.deeds && !(p.calling.deeds & a.deeds)) return no(a.deedWhy.empty() ? "nothing to show for himself" : a.deedWhy);
    if (a.sponsor && !kinInside && !friendInside && !approached) return no(a.sponsorWhy.empty() ? "no one to vouch for him" : a.sponsorWhy);
    if (!a.test.empty() && w.talent(p, a.test) < a.testBar) return no(a.testWhy.empty() ? "failed the test" : "failed " + a.testWhy);
    if (a.lawful) {
        const bool stained = p.calling.outlaw || p.calling.deserter || (p.calling.deeds & DOutlaw) || p.jailed || w.outlawOutfit(p.outfit);
        if (stained && !(a.pardons && p.jailed && !p.calling.deserter)) return no("a price on his head");
    }
    return true;
}

}  // namespace

bool World::admits(const Person& p, OutfitId o, std::string* why, bool approached) const {
    const Outfit* to = outfit(o);
    if (!to || !to->present()) {
        if (why) *why = "not in Skyrim";
        return false;
    }
    if (remnantFull(*to)) {  // a beaten army stays small
        if (why) *why = std::format("{} hide, and take nobody in", to->name);
        return false;
    }
    // Solstheim's outfits take only those on the island.
    const std::string& here = p.lastSeenHold.empty() ? p.homeHold : p.lastSeenHold;
    if (!onGround(*to, here)) {
        if (why) *why = std::format("{} keeps to {}", to->name, to->island);
        return false;
    }
    return passes(*this, recruitDef(o).admit, p, o, approached, why);
}

bool World::rankAllows(const Person& p, OutfitId o, Tier t, std::string* why) const {
    for (const auto& r : recruitDef(o).ranks) {
        if (t > r.tier) continue;  // a lower rank than the rule's
        Admission needs = r.needs;
        if (!passes(*this, needs, p, o, true, why)) return false;
    }
    return true;
}

float World::talent(const Person& p, const std::string& test) const {
    const Traits& t = p.traits;
    if (test == "magic") {
        static constexpr float race[]{ -0.15f, 0.1f, 0.35f, -0.1f, 0.25f, 0.45f, 0.1f, -0.2f, 0.05f, 0.05f, 0, 0, 0 };
        float s = t.wits * 0.5f + race[static_cast<int>(p.race)] + t.piety * 0.1f + innate(p.id, "magic") * 0.3f;
        if (p.trade == "clerk") s += 0.1f;
        return std::clamp(s, -1.0f, 1.0f);
    }
    if (test == "voice") {
        float s = t.warmth * 0.5f + t.wits * 0.3f + innate(p.id, "voice") * 0.35f;
        if (p.hasQuirk(QBraggart)) s += 0.1f;
        return std::clamp(s, -1.0f, 1.0f);
    }
    // honour: a worthy fighter
    static constexpr float temper[]{ 0.15f, 0.3f, 0.0f, -0.6f, -0.1f, 0.3f, 0.0f };
    float s = t.violence * 0.4f + temper[static_cast<int>(p.temper)] + innate(p.id, "honour") * 0.15f + 0.05f * static_cast<float>(p.might);
    if (p.hasQuirk(QHonest)) s += 0.2f;
    if (p.hasQuirk(QTraitor)) s -= 0.4f;
    if (p.hasQuirk(QSadist)) s -= 0.2f;
    if (p.crippled) s -= 0.5f;
    return std::clamp(s, -1.0f, 1.0f);
}

// The game's questline guilds (recruitment.json "keepsOriginals": the Companions, the College, the Thieves Guild, the
// Dark Brotherhood, the Bards College) keep the members they started with until the player has finished their
// questline, so no one a quest needs has walked out (user, 2026-12-14). Men who joined since are free as ever.
bool World::keptByQuestline(const Person& p) const {
    if (!p.alive || p.calling.joinedAt != 0 || p.calling.formerOutfit != kNoOutfit) return false;
    const RecruitDef& d = recruitDef(p.outfit);
    if (d.keepsOriginals.empty()) return false;
    return std::ranges::none_of(d.keepsOriginals, [&](const QuestGate& g) { return questReached(g); });
}

bool World::movable(const Person& p) const {
    if (!p.active() || untouchable(p) || !p.civilized() || keptByQuestline(p)) return false;
    if (isVampire(p) && covenOutfit(p.outfit)) return false;  // a vampire keeps to his coven (world_vampires.cpp seats the turned)
    if (const Outfit* o = outfit(p.outfit)) {
        if (o->leader == p.id || o->power()) return false;  // an outfit's head never walks out; Psijic monks keep to Artaeum
        if (o->wipeable && shieldedFromSim(p)) return false;  // one of a wipeable outfit's last seats
    }
    return true;
}

// ---- war -----------------------------------------------------------------------------------------------------------

bool World::atWar(OutfitId id) const {
    const Outfit* o = outfit(id);
    if (!o || !o->present()) return false;
    for (const auto& w : wars_)
        if (w.running() && (w.attacker == id || w.defender == id)) return true;
    if (o->storyWar.empty()) return false;
    for (const auto& other : outfits_)
        if (other.id != id && other.present() && other.storyWar == o->storyWar && relationValue(id, other.id) < -40) return true;
    return false;
}

float World::warFortune(OutfitId o) const {
    auto it = fortune_.find(o);
    return it == fortune_.end() ? 0.0f : it->second;
}

void World::noteBattle(OutfitId winner, OutfitId loser) {
    if (winner != kNoOutfit) fortune_[winner] = std::clamp(warFortune(winner) + R::kFortuneSwing, -1.0f, 1.0f);
    if (loser != kNoOutfit) fortune_[loser] = std::clamp(warFortune(loser) - R::kFortuneSwing, -1.0f, 1.0f);
    lastBattle_[winner] = now_;
    lastBattle_[loser] = now_;
}

void World::warTurn(OutfitId winner, OutfitId loser, const std::string& hold, const std::string& text) {
    if (!outfit(winner) || !outfit(loser)) return;
    noteBattle(winner, loser);
    Outfit& l = outfits_[loser];
    l.men = std::max(0, l.men - rng_.range(R::kBattleLossMin, R::kBattleLossMax));
    Outfit& v = outfits_[winner];
    v.men = std::max(0, v.men - rng_.range(0, R::kBattleLossMin));
    if (!text.empty()) log(EventKind::Battle, text, {}, winner, loser, hold);
}

void World::recruitQuestStage(const std::string& quest, int stage) {
    for (const auto& e : data_.recruit.warEvents) {
        if (e.quest != quest || e.stage != stage) continue;
        for (const auto& s : e.sides) {
            if (!questReached(s.joined)) continue;
            Outfit* w = outfitByKey(s.winner);
            Outfit* l = outfitByKey(s.loser);
            if (!w || !l) continue;
            std::string text = e.text;
            auto put = [&](std::string_view key, const std::string& v) {
                if (auto at = text.find(key); at != std::string::npos) text.replace(at, key.size(), v);
            };
            std::string wn = w->name, ln = l->name;
            if (!wn.empty()) wn[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(wn[0])));
            put("{winner}", wn);
            put("{loser}", ln);
            warTurn(w->id, l->id, "", text);
            break;
        }
    }
}

// ---- the soft side ------------------------------------------------------------------------------------------------

namespace {

float pushValue(const World& w, const Person& p, const std::string& key) {
    if (key == "want") return p.calling.want;
    if (key == "grief") {
        float g = 0;
        for (const auto& m : p.memories)
            if (m.what.ends_with(" died") && m.hour > w.now() - 120 * kHoursPerDay) g += m.weight;
        return std::min(1.0f, g / 2.0f);
    }
    if (key == "revenge") return p.goal.kind == GoalKind::Revenge ? 1.0f : 0.0f;
    if (key == "crime") {
        float c = (p.calling.deeds & (DTheft | DOutlaw)) ? 1.0f : p.trade == "convict" ? 0.6f : 0.0f;
        if (p.hasQuirk(QTraitor)) c += 0.2f;
        return std::min(1.0f, c);
    }
    if (key == "faith") return std::max(0.0f, p.traits.piety);
    if (key == "lost") {
        float l = p.stress * 0.8f + p.calling.want * 0.4f - std::max(0.0f, p.traits.piety) * 0.3f;
        if (p.hasQuirk(QSkoomaFiend)) l += 0.2f;
        if (p.hasQuirk(QDrunk)) l += 0.1f;
        return std::clamp(l, 0.0f, 1.0f);
    }
    if (key == "grudge") return std::clamp(p.grudge / 80.0f, 0.0f, 1.0f);
    return 0;
}

}  // namespace

float World::pushOn(const Person& p, OutfitId o) const {
    const RecruitDef& d = recruitDef(o);
    float push = 0.05f + (p.temper == Temper::Drifter ? 0.1f : 0.0f);
    for (const auto& [key, weight] : d.pushes) {
        float v = pushValue(*this, p, key);
        if (key == "faith") {  // only toward an outfit of his faith
            const bool his = faithIn(data_, d.admit.faiths, p.faith) || d.faiths.contains(p.faith);
            if (!his) v = 0;
        }
        push += weight * v;
    }
    // A man with a place already is slow to leave it.
    if (const Outfit* cur = outfit(p.outfit)) {
        float stay = p.tier == Tier::Soldier ? 0.35f : p.tier == Tier::Lieutenant ? 0.15f : 0.05f;
        if (p.temper == Temper::Loyal) stay *= 0.3f;
        if (p.temper == Temper::Drifter) stay *= 1.5f;
        if (p.hasQuirk(QTraitor)) stay *= 2.0f;
        if (atWar(cur->id) && warFortune(cur->id) < -0.2f) stay *= 1.0f - warFortune(cur->id) * 2.0f;  // losing: men slip away
        if (cur->money < 50) stay *= 1.5f;
        for (const auto& b : p.bonds) {
            const Person* q = person(b.other);
            if (q && kinBond(b.kind) && q->outfit == cur->id && q->active()) {
                stay *= 0.6f;
                break;
            }
        }
        push *= stay;
    }
    return std::clamp(push, 0.0f, 2.0f);
}

float World::fitFor(const Person& p, OutfitId oid) const {
    const Outfit* o = outfit(oid);
    if (!o) return 0;
    const RecruitDef& d = recruitDef(oid);
    float fit = 1.0f;
    if (auto it = d.races.find(p.race); it != d.races.end()) fit *= it->second;
    const auto& ground = d.holds.empty() ? o->holds : d.holds;
    fit *= (has(ground, p.homeHold) || has(ground, p.lastSeenHold)) ? 1.5f : 0.6f;
    if (auto it = d.faiths.find(p.faith); it != d.faiths.end()) fit *= it->second;
    if (auto it = d.trades.find(p.trade); it != d.trades.end()) fit *= it->second;
    if (auto it = d.tempers.find(p.temper); it != d.tempers.end()) fit *= it->second;
    fit *= 1.0f + d.violence * p.traits.violence * 0.5f;
    fit *= 1.0f + d.wits * p.traits.wits * 0.5f;
    fit *= 1.0f + d.piety * p.traits.piety * 0.5f;
    fit *= 1.0f + d.warmth * p.traits.warmth * 0.5f;
    bool kin = false, foe = false, friendIn = false;
    for (const auto& b : p.bonds) {
        const Person* q = person(b.other);
        if (!q || !q->active() || b.kind == BondKind::Rival) continue;
        if (q->outfit == oid) (kinBond(b.kind) ? kin : friendIn) = true;
        else if (kinBond(b.kind) && q->outfit != kNoOutfit && relationValue(q->outfit, oid) < -50) foe = true;  // kin on the other side
    }
    if (kin) fit *= 1.8f;
    if (friendIn) fit *= 1.3f;
    if (foe) fit *= 0.4f;
    if (p.outfit != kNoOutfit) {
        const float rel = relationValue(p.outfit, oid);
        if (rel < -50) fit *= 0.25f;  // a turncoat, rarely
        else if (rel > 30) fit *= 1.2f;
    }
    if (d.pays) fit *= 1.0f + p.calling.want;
    const bool crooked = d.takesOutlaws && (o->kind == OutfitKind::Gang || o->kind == OutfitKind::Covert || outlawOutfit(oid));
    if (crooked && p.hasQuirk(QHonest)) fit *= 0.3f;
    if (crooked && p.regard > 30) fit *= 0.5f;           // the player was kind to him once: less of a bandit in him
    if (o->playerHeat > 30 && p.grudge > 20) fit *= 1.0f + std::min(1.0f, p.grudge / 100.0f);  // they hunt the one he hates
    return std::clamp(fit, 0.0f, 5.0f);
}

float World::recruitDrive(OutfitId id) const {
    const Outfit* o = outfit(id);
    if (!settings_.recruitEnabled || !o || !o->present() || o->lastStand()) return 0;
    const RecruitDef& d = recruitDef(id);
    if (d.admit.never || (!d.admit.gate.empty() && !questReached(d.admit.gate))) return 0;
    float drive = d.drive * settings_.recruitScale;
    if (drive <= 0) return 0;
    if (o->men >= o->menCap) return 0;  // all the men it can keep: nobody new
    if (d.pays && o->money < R::kDriveMoney) drive *= 0.3f;
    if (d.warDrives && atWar(id)) {
        drive *= R::kWarDrive;
        if (auto it = lastBattle_.find(id); it != lastBattle_.end() && now_ - it->second < std::int64_t{ R::kUrgencyDays } * kHoursPerDay) drive *= R::kUrgency;
    }
    if (!d.boost.empty() && questReached(d.boost)) drive *= d.boostMult;
    return drive;
}

// ---- joining -------------------------------------------------------------------------------------------------------

bool World::join(PersonId pid, OutfitId oid, const std::string& how, PersonId sponsor, bool force) {
    Person* p = person(pid);
    Outfit* to = outfit(oid);
    if (!p || !to || p->outfit == oid || !p->alive || untouchable(*p) || keptByQuestline(*p)) return false;
    if (!force && !movable(*p) && !(how == "pardon" && p->jailed)) return false;
    const bool approached = how == "drive" || how == "kin" || how == "sponsor" || how == "pardon";
    std::string why;
    if (!force && !admits(*p, oid, &why, approached)) return false;

    const RecruitDef& d = recruitDef(oid);
    const OutfitId from = p->outfit;
    const Outfit* old = outfit(from);
    const int year = dateOf(now_).year;
    const std::string fromText = old ? std::format(" from {}", old->name) : std::string{};

    // Converted on the way in: the lost won over to the cult's Prince.
    if (!d.admit.faiths.empty() && !faithIn(data_, d.admit.faiths, p->faith)) {
        const std::string& f = d.admit.faiths.front();
        if (f != "divines" && f != "princes") {
            p->story.push_back({ year, std::format("Was won over to {}.", f) });
            p->faith = f;
            p->traits.piety = std::max(p->traits.piety, 0.3f);
        }
    }
    p->outfit = oid;
    p->tier = Tier::Soldier;  // rank resets on joining
    to->men = std::min(to->menCap, to->men + 1);  // he fills one of its places (as an admirer does, world_title.cpp)
    if (how == "pardon") {
        p->jailed = false;
        p->story.push_back({ year, std::format("Was offered service in {} instead of the block, and took it.", to->name) });
    }
    Calling& c = p->calling;
    if (from != kNoOutfit) c.formerOutfit = from;
    c.joinedAt = now_;
    c.outlaw = false;
    c.lair.clear();
    c.newLook = true;
    c.want = std::max(0.0f, c.want - (d.pays ? 0.5f : 0.2f));
    if (how == "drive" && (d.seeksDeed & DKilled)) c.deeds |= DSought;
    // Walking out on an outfit that hangs deserters.
    if (old && recruitDef(from).huntsDeserters && how != "marriage" && how != "turned") {
        c.deserter = true;
        Relation& r = relation(from, oid);
        r.value -= 3;
        r.grievance += 3;
    }
    if (old && how == "defected" && (p->temper == Temper::Loyal || p->hasQuirk(QTraitor)) && rng_.chance(R::kSpy)) c.spy = true;
    p->story.push_back({ year, std::format("{} {}{} in 4E {}.", d.verb.empty() ? "Joined" : std::string(1, static_cast<char>(std::toupper(static_cast<unsigned char>(d.verb[0])))) + d.verb.substr(1),
                                           to->name, fromText, year) });

    // The chronicle line.
    const std::string hold = p->lastSeenHold;
    const std::string town = [&] {
        auto it = data_.holdTowns.find(p->homeHold.empty() ? hold : p->homeHold);
        return it != data_.holdTowns.end() && !it->second.empty() ? it->second.front() : (p->homeHold.empty() ? hold : p->homeHold);
    }();
    std::string line;
    if (!d.lines.empty() && how != "marriage") {
        line = d.lines[static_cast<std::size_t>(rng_.range(0, static_cast<int>(d.lines.size()) - 1))];
        auto put = [&](std::string_view key, const std::string& v) {
            for (auto at = line.find(key); at != std::string::npos; at = line.find(key, at + v.size())) line.replace(at, key.size(), v);
        };
        put("{name}", p->displayName());
        put("{outfit}", to->name);
        put("{town}", town);
        put("{from}", old ? old->name : std::string("nowhere"));
        put("{race}", std::string(toString(p->race)));
        if (!p->female) {
            if (auto at = line.find("herself"); at != std::string::npos) line.replace(at, 7, "himself");
        }
    } else {
        const std::string who = old ? std::format("{} of {}", p->displayName(), old->name)
                                    : p->trade.empty() ? std::format("{} of {}", p->displayName(), town)
                                                       : std::format("{}, a {} from {},", p->displayName(), p->trade, town);
        line = std::format("{} {} {}.", who, d.verb, to->name);
    }
    if (how == "defected") line += " A turncoat.";
    if (p->nemesis || p->grudge > 50) {
        line += std::format(" {} grudge against you goes with {}.", p->female ? "Her" : "His", p->female ? "her" : "him");
        to->playerHeat = std::min(100.0f, to->playerHeat + 3.0f);
    }
    log(EventKind::Joined, line, sponsor ? std::vector<PersonId>{ pid, sponsor } : std::vector<PersonId>{ pid }, oid, from, hold);

    // Joining the pack is taking the blood.
    if (d.admit.turns != BloodKind::None && c.blood == BloodKind::None) {
        const BloodKind b = d.admit.turns == BloodKind::Werewolf && rng_.chance(d.admit.werebearShare) ? BloodKind::Werebear : d.admit.turns;
        giveBlood(*p, b, oid, std::format("Took the blood of {} in 4E {} and became a {}.", to->name, year, beastName(b)));
    }

    JoinRecord rec{ pid, from, oid, false, how, sponsor, now_ };
    joins_.push_back(rec);
    if (static_cast<int>(joins_.size()) > R::kJoinsKept) joins_.erase(joins_.begin());
    if (recruitHooks_.onJoin) recruitHooks_.onJoin(rec);

    // Brothers on opposite sides.
    for (const auto& b : p->bonds) {
        if (b.kind != BondKind::Sibling) continue;
        Person* q = person(b.other);
        if (!q || !q->active() || q->outfit == kNoOutfit || q->outfit == oid || relationValue(q->outfit, oid) > -50) continue;
        const std::string text = std::format("{} and {} are {} on opposite sides now: {} with {}, {} with {}.", p->displayName(), q->displayName(),
                                             p->female && q->female ? "sisters" : p->female || q->female ? "siblings" : "brothers", p->first, to->name, q->first,
                                             outfits_[q->outfit].name);
        p->story.push_back({ year, std::format("{} fights for {}.", q->displayName(), outfits_[q->outfit].name) });
        q->story.push_back({ year, std::format("{} went over to {}.", p->displayName(), to->name) });
        log(EventKind::Feud, text, { pid, q->id }, oid, q->outfit, hold);
        break;
    }
    if (how != "kin" && how != "marriage" && how != "turned") kinFollow(*p, oid);
    return true;
}

void World::kinFollow(const Person& joiner, OutfitId oid) {
    std::vector<PersonId> kin;
    for (const auto& b : joiner.bonds)
        if (b.kind == BondKind::Sibling || b.kind == BondKind::Cousin || b.kind == BondKind::Child) kin.push_back(b.other);
    for (PersonId k : kin) {
        Person* q = person(k);
        if (!q || q->outfit == oid || !movable(*q)) continue;
        const float odds = R::kKinFollow * (q->hasQuirk(QFamily) ? 1.5f : 1.0f) * pushOn(*q, oid) * 2.0f;
        if (!rng_.chance(std::min(0.8f, odds))) continue;
        join(k, oid, "kin", joiner.id);
    }
}

bool World::takeToBanditry(PersonId pid, const std::string& why) {
    Person* p = person(pid);
    if (!p || !movable(*p) || p->outfit != kNoOutfit || p->calling.outlaw) return false;
    Calling& c = p->calling;
    const std::string hold = p->lastSeenHold.empty() ? p->homeHold : p->lastSeenHold;
    auto lairs = data_.recruit.lairs.find(hold);
    c.outlaw = true;
    c.deeds |= DOutlaw;
    c.lair = lairs != data_.recruit.lairs.end() && !lairs->second.empty() ? rng_.pick(lairs->second) : std::string{};
    c.want = std::max(0.0f, c.want - 0.3f);
    c.newLook = true;
    c.joinedAt = now_;
    const int year = dateOf(now_).year;
    const std::string town = [&] {
        auto it = data_.holdTowns.find(hold);
        return it != data_.holdTowns.end() && !it->second.empty() ? rng_.pick(it->second) : hold;
    }();
    const std::string at = c.lair.empty() ? std::format("in {}", hold) : std::format("at {}", c.lair);
    p->story.push_back({ year, std::format("Took up with the bandits {} in 4E {}{}.", at, year, why.empty() ? "" : ", " + why) });
    const std::string who = p->trade.empty() ? p->displayName() : std::format("{}, a {} from {},", p->displayName(), p->trade, town);
    log(EventKind::Joined, std::format("{} took up with the bandits {}.", who, at), { pid }, kNoOutfit, kNoOutfit, hold);
    JoinRecord rec{ pid, kNoOutfit, kNoOutfit, true, "poverty", kNoPerson, now_ };
    joins_.push_back(rec);
    if (static_cast<int>(joins_.size()) > R::kJoinsKept) joins_.erase(joins_.begin());
    if (recruitHooks_.onJoin) recruitHooks_.onJoin(rec);
    return true;
}

// ---- the blood ------------------------------------------------------------------------------------------------------

void World::giveBlood(Person& p, BloodKind b, OutfitId from, const std::string& storyText) {
    if (b == BloodKind::None || bloodOf(p) == b) return;
    if (b == BloodKind::Vampire) {  // the vampires' model keeps it (world_vampires.cpp): turned, chronicled, thirsting
        p.blood.infectedBy = from;
        personTurned(p.id, covenOutfit(from) ? from : kNoOutfit, kNoPerson);  // a coven seats him (joinOutfit)
        p.blood.infectedBy = from;                 // who turned him, for "the covens take only their own"
        if (!storyText.empty()) p.story.push_back({ dateOf(now_).year, storyText });
        if (recruitHooks_.onBlood) recruitHooks_.onBlood(p.id, b);
        return;
    }
    Calling& c = p.calling;
    c.blood = b;
    c.bloodFrom = from;
    c.bloodYear = dateOf(now_).year;
    c.cured = false;
    c.bloodKnown = false;
    if (!storyText.empty()) p.story.push_back({ c.bloodYear, storyText });
    if (b == BloodKind::Werewolf || b == BloodKind::Werebear) {  // the Huntsman notices his own
        if (Outfit* h = outfitByKey("prince_hircine")) {
            if (p.patron == kNoOutfit || p.patron == h->id) {
                p.patron = h->id;
                p.patronFavour = std::min(100.0f, p.patronFavour + R::kHircineFavour);
            }
        }
    }
    const Outfit* o = outfit(from);
    if (!historyMode_)  // a secret: logged, but not talked about until someone sees him turn
        log(EventKind::Beast, std::format("{} took the {} blood{}.", p.displayName(), beastName(b), o ? " of " + o->name : std::string{}), { p.id }, from,
            kNoOutfit, p.lastSeenHold);
    if (recruitHooks_.onBlood) recruitHooks_.onBlood(p.id, b);
}

void World::turnedBy(PersonId pid, OutfitId by, BloodKind blood) {
    Person* p = person(pid);
    Outfit* o = outfit(by);
    if (!p || !o || !p->alive) return;
    giveBlood(*p, blood, by, std::format("Was turned by {} in 4E {}.", o->name, dateOf(now_).year));
    if (p->outfit != by && movable(*p)) join(pid, by, "turned");
}

void World::cureBeastBlood(PersonId pid, const std::string& how) {
    Person* p = person(pid);
    if (!p || p->calling.blood == BloodKind::None) return;
    const BloodKind was = p->calling.blood;
    p->calling.blood = BloodKind::None;
    p->calling.cured = true;
    p->calling.bloodKnown = false;
    const int year = dateOf(now_).year;
    p->story.push_back({ year, std::format("Was cleansed of the {} blood ({}) in 4E {}.", beastName(was), how, year) });
    if (Outfit* h = outfitByKey("prince_hircine"); h && p->patron == h->id) p->patronFavour -= R::kHircineFavour * 2;
    log(EventKind::Beast, std::format("{} was cleansed of the {} blood: {}.", p->displayName(), beastName(was), how), { pid }, p->outfit, kNoOutfit, p->lastSeenHold);
    // A pack or a coven keeps only its beasts.
    const RecruitDef& d = recruitDef(p->outfit);
    if (outfit(p->outfit) && (d.admit.turns != BloodKind::None || d.admit.turnedOnly != BloodKind::None) && movable(*p)) {
        p->outfit = kNoOutfit;
        p->tier = Tier::None;
    }
    if (recruitHooks_.onBlood) recruitHooks_.onBlood(pid, BloodKind::None);
}

void World::sawTurn(PersonId pid, const std::string& hold) {
    Person* p = person(pid);
    if (!p || p->calling.blood == BloodKind::None || p->calling.blood == BloodKind::Vampire) return;
    p->calling.lastTurned = now_;
    if (p->calling.bloodKnown) return;
    p->calling.bloodKnown = true;
    const std::string where = hold.empty() ? p->lastSeenHold : hold;
    const std::string town = [&] {
        auto it = data_.holdTowns.find(where);
        return it != data_.holdTowns.end() && !it->second.empty() ? rng_.pick(it->second) : where;
    }();
    log(EventKind::Beast, std::format("Folk near {} swear they saw {} turn into a {}.", town, p->displayName(), beastName(p->calling.blood)), { pid }, p->outfit,
        kNoOutfit, where);
}

// A new member made by the sim (genesis, a shake-up, a fresh seat): his outfit's blood, faith and ground.
void World::recruitBorn(Person& p) {
    const Outfit* o = outfit(p.outfit);
    if (!o) return;
    const RecruitDef& d = recruitDef(p.outfit);
    const Admission& a = d.admit;
    if (!a.homeHolds.empty() && !has(a.homeHolds, p.homeHold)) p.homeHold = a.homeHolds.front();
    if (!a.faithsNot.empty() && faithIn(data_, a.faithsNot, p.faith) && p.traits.piety >= a.faithNotDevout) {
        p.faith = has(data_.divines, std::string("Akatosh")) ? "Akatosh" : "none";  // Auri-El, to an Altmer
    }
    if (!a.faiths.empty() && !faithIn(data_, a.faiths, p.faith)) {
        const std::string& f = a.faiths.front();
        p.faith = f == "divines" ? (data_.divines.empty() ? "Mara" : rng_.pick(data_.divines)) : f == "princes" ? (data_.princes.empty() ? "none" : rng_.pick(data_.princes)) : f;
    }
    if (!a.faiths.empty() && p.traits.piety < a.minPiety) p.traits.piety = std::min(1.0f, a.minPiety + 0.2f);
    BloodKind b = a.turnedOnly != BloodKind::None ? a.turnedOnly : a.turns;
    if (b == BloodKind::Werewolf && a.werebearShare > 0 && rng_.chance(a.werebearShare)) b = BloodKind::Werebear;
    for (const auto& r : d.ranks)
        if (p.tier <= r.tier && r.grants != BloodKind::None) b = r.grants;
    if (b == BloodKind::Vampire) {  // born to the court or a coven: a vampire by the vampires' model
        p.blood.vampire = true;
        p.blood.infectedBy = p.outfit;
    } else if (b != BloodKind::None) {
        p.calling.blood = b;
        p.calling.bloodFrom = p.outfit;
        p.calling.bloodYear = dateOf(now_).year - rng_.range(0, 10);
    }
}

Race World::rosterRace(const Outfit& o) {
    const Admission& a = recruitDef(o.id).admit;
    std::vector<Race> pool;
    for (Race r : o.races)
        if ((a.races.empty() || has(a.races, r)) && !has(a.racesNot, r)) pool.push_back(r);
    if (!pool.empty()) return rng_.pick(pool);
    if (!a.races.empty()) return a.races.front();
    return o.races.empty() ? Race::Nord : rng_.pick(o.races);
}

// ---- ordinary folk -----------------------------------------------------------------------------------------------

Person& World::makeCommoner(const std::string& hold) {
    struct Mix { Race race; float w; };
    std::vector<Mix> mix{ { Race::Nord, 70 }, { Race::Imperial, 8 }, { Race::Breton, 6 }, { Race::Redguard, 4 }, { Race::Orsimer, 2 }, { Race::Khajiit, 2 },
                          { Race::Bosmer, 2 }, { Race::Dunmer, 3 }, { Race::Altmer, 2 }, { Race::Argonian, 1 } };
    auto bump = [&](Race r, float w) {
        for (auto& m : mix)
            if (m.race == r) m.w = w;
    };
    if (hold == "Reach") bump(Race::Breton, 40);
    if (hold == "Haafingar") { bump(Race::Imperial, 25); bump(Race::Altmer, 5); }
    if (hold == "Eastmarch") { bump(Race::Dunmer, 20); bump(Race::Argonian, 8); }
    if (hold == "Winterhold") bump(Race::Altmer, 6);
    if (hold == "Solstheim") { bump(Race::Dunmer, 90); bump(Race::Nord, 30); }
    std::vector<float> w;
    for (const auto& m : mix) w.push_back(m.w);
    const Race race = mix[rng_.weighted(w)].race;
    Person& p = createPerson(race, rng_.chance(0.45f), kNoOutfit, Tier::None, hold);
    p.lastSeenHold = hold;
    if (race == Race::Nord || race == Race::Breton || race == Race::Imperial || race == Race::Redguard || rng_.chance(0.5f)) p.homeHold = hold;
    // A little poverty to start with, more in the poor trades.
    p.calling.want = has(data_.recruit.poorTrades, p.trade) ? rng_.range(0.15f, 0.45f) : rng_.range(0.0f, 0.2f);
    const auto towns = data_.holdTowns.find(hold);
    const std::string town = towns != data_.holdTowns.end() && !towns->second.empty() ? rng_.pick(towns->second) : hold;
    p.story.push_back({ dateOf(now_).year, std::format("Makes a living in {}.", town) });
    return p;
}

void World::seedCommoners() {
    commonersSeeded_ = true;
    const int per = settings_.commonersPerHold >= 0 ? settings_.commonersPerHold : R::kCommonersPerHold;
    for (const auto& hold : data_.holds)
        for (int i = 0; i < per; ++i) makeCommoner(hold);
}

void World::refillCommoners() {
    const int per = settings_.commonersPerHold >= 0 ? settings_.commonersPerHold : R::kCommonersPerHold;
    if (per <= 0) return;
    std::map<std::string, int> count;
    for (PersonId id : sortedIds(people_)) {  // id order: a loaded world walks it the same (world.h)
        const auto& p = people_.at(id);
        if (p.outfit == kNoOutfit && p.active() && !p.calling.outlaw && p.civilized() && p.gameRef == 0) ++count[p.lastSeenHold];
    }
    for (const auto& hold : data_.holds)
        if (count[hold] < per && rng_.chance(R::kCommonerRefill))
            ensureKit(makeCommoner(hold));  // kitted now: the day's ensureKits already ran (crowd-engine-compat; hash-seeded, no world draws)
}

// ---- the daily round -----------------------------------------------------------------------------------------------

void World::recruitDaily() {
    if (!settings_.recruitEnabled) return;
    for (auto& [o, f] : fortune_) f *= 1.0f - R::kFortuneFade;
    // Men are lost to age, wounds and drink, and to the war in the field: room for new blood.
    for (auto& o : outfits_) {
        if (!o.present() || o.men <= 0 || o.menCap <= 0) continue;
        float loss = R::kAttrition * static_cast<float>(o.men) / static_cast<float>(o.menCap);
        if (recruitDef(o.id).warDrives && atWar(o.id) && o.storyWar.size()) loss += R::kWarToll * (1.0f - std::min(0.0f, warFortune(o.id)));
        if (rng_.chance(std::min(0.9f, loss))) --o.men;
    }
    refillCommoners();
    wantDaily();
    drivesDaily();
    seekersDaily();
    leaversDaily();
    marriagesDaily();
    deserterHuntsDaily();
    bloodDaily();
}


// Poverty wears the unaffiliated down; past a point some take to the roads.
void World::wantDaily() {
    const float scale = settings_.recruitScale;
    for (PersonId id : sortedIds(people_)) {
        Person& p = people_.at(id);
        if (!p.active() || p.outfit != kNoOutfit || !p.civilized()) continue;
        Calling& c = p.calling;
        if (c.outlaw) {
            c.want = std::max(0.0f, c.want - 0.01f);  // they live off the roads
            continue;
        }
        float d = -R::kWantEase * (1.0f + std::max(0.0f, p.traits.wits));
        if (has(data_.recruit.poorTrades, p.trade)) d += R::kWantPoorTrade;
        if (p.hasQuirk(QSkoomaFiend) || p.hasQuirk(QGambler)) d += R::kWantVice;
        if (c.deserter) d += R::kWantVice;
        d += rng_.range(-0.003f, 0.003f);
        c.want = std::clamp(c.want + d, 0.0f, 1.0f);
        if (c.want < R::kBanditWant || !movable(p)) continue;
        float odds = c.want * R::kBanditRate * scale;
        if (p.hasQuirk(QHonest)) odds *= 0.2f;
        if (p.traits.piety > 0.5f) odds *= 0.5f;
        if (p.regard > 30) odds *= 0.5f;  // the player's kindness once
        if (p.temper == Temper::Greedy || p.temper == Temper::Hothead) odds *= 1.5f;
        if (!rng_.chance(odds)) continue;
        // A gang on his ground that would take him, or a bandit lair.
        std::vector<OutfitId> gangs;
        std::vector<float> w;
        for (const auto& o : outfits_) {
            if (o.kind != OutfitKind::Gang || !o.present() || o.men >= o.menCap) continue;
            if (!has(o.holds, p.lastSeenHold) || !admits(p, o.id)) continue;
            gangs.push_back(o.id);
            w.push_back(fitFor(p, o.id) * pushOn(p, o.id));
        }
        gangs.push_back(kNoOutfit);
        w.push_back(1.5f);
        const OutfitId pick = gangs[rng_.weighted(w)];
        if (pick == kNoOutfit) takeToBanditry(id, "when the coin ran out");
        else join(id, pick, "poverty");
    }
}

// Outfits seek men out on their ground.
void World::drivesDaily() {
    // Who could be approached, by hold.
    std::map<std::string, std::vector<PersonId>> byHold;
    for (PersonId id : sortedIds(people_)) {
        const Person& p = people_.at(id);
        if (!movable(p) && !(p.jailed && p.alive && p.civilized())) continue;
        byHold[p.lastSeenHold].push_back(id);
        if (!p.homeHold.empty() && p.homeHold != p.lastSeenHold) byHold[p.homeHold].push_back(id);
    }
    for (auto& o : outfits_) {
        const float drive = recruitDrive(o.id);
        if (drive <= 0) continue;
        const RecruitDef& d = recruitDef(o.id);
        const auto& ground = d.holds.empty() ? o.holds : d.holds;
        std::vector<PersonId> pool;
        for (const auto& h : ground)
            if (auto it = byHold.find(h); it != byHold.end()) pool.insert(pool.end(), it->second.begin(), it->second.end());
        if (pool.empty()) continue;
        float tries = drive * R::kApproaches;
        int attempts = static_cast<int>(tries);
        if (rng_.chance(tries - static_cast<float>(attempts))) ++attempts;
        for (int a = 0; a < attempts; ++a) {
            // A handful of people met on the road, weighed by how well they'd suit.
            std::vector<PersonId> met;
            std::vector<float> w;
            for (int s = 0; s < 12; ++s) {
                const PersonId id = pool[static_cast<std::size_t>(rng_.range(0, static_cast<int>(pool.size()) - 1))];
                const Person& p = people_.at(id);
                if (p.outfit == o.id || has(met, id)) continue;
                if (d.seeksDeed && !(p.calling.deeds & d.seeksDeed)) continue;
                if (p.jailed && !d.admit.pardons) continue;
                if (!admits(p, o.id, nullptr, true)) continue;
                met.push_back(id);
                w.push_back(fitFor(p, o.id) * pushOn(p, o.id));
            }
            if (met.empty()) continue;
            const std::size_t k = rng_.weighted(w);
            const Person& p = people_.at(met[k]);
            float accept = R::kAccept * w[k] * (1.0f + warFortune(o.id) * R::kFortuneAccept);
            if (p.temper == Temper::Proud && p.outfit != kNoOutfit) accept *= 0.6f;
            if (!rng_.chance(std::clamp(accept, 0.0f, 0.9f))) continue;
            join(met[k], o.id, p.jailed ? "pardon" : "drive");
        }
    }
}

// The bereaved, the devout and the vengeful go looking for an outfit themselves.
void World::seekersDaily() {
    const float scale = settings_.recruitScale;
    for (PersonId id : sortedIds(people_)) {
        Person& p = people_.at(id);
        if (p.outfit != kNoOutfit || p.calling.outlaw || !movable(p)) continue;
        const float strongest = std::max({ pushValue(*this, p, "grief"), pushValue(*this, p, "revenge"), pushValue(*this, p, "lost"),
                                           p.traits.piety > 0.6f ? p.traits.piety : 0.0f });
        if (strongest < R::kSeekPush || !rng_.chance(R::kSeekRate * scale)) continue;
        std::vector<OutfitId> options;
        std::vector<float> w;
        for (const auto& o : outfits_) {
            if (!o.present() || o.men >= o.menCap) continue;
            const RecruitDef& d = recruitDef(o.id);
            if (d.admit.never || d.drive <= 0) continue;
            const auto& ground = d.holds.empty() ? o.holds : d.holds;
            if (!has(ground, p.lastSeenHold) && !has(ground, p.homeHold)) continue;
            if (!admits(p, o.id)) continue;
            const float score = fitFor(p, o.id) * pushOn(p, o.id);
            if (score <= 0.05f) continue;
            options.push_back(o.id);
            w.push_back(score);
        }
        if (options.empty()) continue;
        const std::size_t k = rng_.weighted(w);
        if (rng_.chance(std::min(0.9f, R::kAccept * 2.0f * w[k]))) join(id, options[k], "sought");
    }
}

// Members slip away: the losing side of a war bleeds deserters, some of them going over to the enemy.
void World::leaversDaily() {
    const float scale = settings_.recruitScale;
    for (PersonId id : sortedIds(people_)) {
        Person& p = people_.at(id);
        if (p.outfit == kNoOutfit || p.tier < Tier::Lieutenant || !movable(p)) continue;
        const Outfit& o = outfits_[p.outfit];
        const float fortune = warFortune(o.id);
        float odds = 0;
        if (atWar(o.id) && fortune < -0.2f) odds = R::kDesert * -fortune;
        if (o.money < 30) odds += R::kRestless * 3;
        if (odds <= 0) continue;
        if (p.temper == Temper::Coward) odds *= 2.0f;
        if (p.temper == Temper::Drifter) odds *= 1.5f;
        if (p.temper == Temper::Loyal) odds *= 0.3f;
        if (p.tier == Tier::Lieutenant) odds *= 0.4f;
        if (!rng_.chance(odds * scale)) continue;
        // Over to the other side, if it would have him; else just gone.
        std::vector<OutfitId> enemies;
        std::vector<float> w;
        for (const auto& e : outfits_) {
            if (e.id == o.id || !e.present() || relationValue(o.id, e.id) > -40) continue;
            const bool fighting = warBetween(o.id, e.id) || (!o.storyWar.empty() && o.storyWar == e.storyWar);
            if (!fighting || !admits(p, e.id, nullptr, true)) continue;
            enemies.push_back(e.id);
            w.push_back(fitFor(p, e.id));
        }
        if (!enemies.empty() && rng_.chance(0.35f)) {
            if (join(id, enemies[rng_.weighted(w)], "defected")) continue;
        }
        const OutfitId from = p.outfit;
        p.outfit = kNoOutfit;
        p.tier = Tier::None;
        p.calling.formerOutfit = from;
        p.calling.deserter = recruitDef(from).huntsDeserters;
        p.calling.want = std::min(1.0f, p.calling.want + 0.3f);
        p.calling.newLook = true;
        const int year = dateOf(now_).year;
        p.story.push_back({ year, std::format("Deserted {} in 4E {} as the war went against them.", o.name, year) });
        log(EventKind::Deserted, std::format("{} deserted {}{}.", p.displayName(), o.name, fortune < -0.2f ? " as the war went against them" : ""), { id }, from,
            kNoOutfit, p.lastSeenHold);
        JoinRecord rec{ id, from, kNoOutfit, false, "deserted", kNoPerson, now_ };
        joins_.push_back(rec);
        if (static_cast<int>(joins_.size()) > R::kJoinsKept) joins_.erase(joins_.begin());
        if (recruitHooks_.onJoin) recruitHooks_.onJoin(rec);
    }
}

// The families and clans marry outsiders: the only way a stranger ever comes in. Orc strongholds take wives.
void World::marriagesDaily() {
    for (auto& o : outfits_) {
        if (!o.present()) continue;
        const Admission& a = recruitDef(o.id).admit;
        if (!a.bloodOnly && !a.spouseAnyRace) continue;
        if (!rng_.chance(R::kFamilyWeds * settings_.recruitScale)) continue;
        const bool wives = a.spouseAnyRace;  // a stronghold: the man takes a wife
        auto married = [](const Person& p) { return std::ranges::any_of(p.bonds, [](const Bond& b) { return b.kind == BondKind::Spouse; }); };
        std::vector<PersonId> grooms;
        const int year = dateOf(now_).year;
        for (PersonId id : roster(o.id)) {
            const Person& m = people_.at(id);
            if (!married(m) && m.age(year) >= 18 && !untouchable(m) && (!wives || !m.female)) grooms.push_back(id);
        }
        if (grooms.empty()) continue;
        Person& m = people_.at(rng_.pick(grooms));
        std::vector<PersonId> brides;
        for (PersonId id : sortedIds(people_)) {
            const Person& q = people_.at(id);
            if (q.id == m.id || !movable(q) || married(q) || q.age(year) < 18 || q.lastSeenHold != m.lastSeenHold || q.female == m.female) continue;
            if (q.outfit == o.id || q.calling.outlaw) continue;
            if (q.outfit != kNoOutfit && (relationValue(q.outfit, o.id) < -30 || recruitDef(q.outfit).admit.bloodOnly)) continue;
            brides.push_back(id);
        }
        if (brides.empty()) continue;
        Person& q = people_.at(rng_.pick(brides));
        m.bonds.push_back({ BondKind::Spouse, q.id });
        q.bonds.push_back({ BondKind::Spouse, m.id });
        if (!admits(q, o.id, nullptr, true)) {  // the marriage alone doesn't make him fit (born on Solstheim, say)
            m.bonds.pop_back();
            q.bonds.pop_back();
            continue;
        }
        m.quirks |= QFamily;
        q.quirks |= QFamily;
        const std::string town = [&] {
            auto it = data_.holdTowns.find(m.lastSeenHold);
            return it != data_.holdTowns.end() && !it->second.empty() ? it->second.front() : m.lastSeenHold;
        }();
        const std::string before = q.displayName();
        if (o.kind == OutfitKind::Family && !m.last.empty()) q.last = m.last;
        m.story.push_back({ year, std::format("Married {} in 4E {}.", before, year) });
        log(EventKind::Marriage, std::format("{} of {} married {} at the Temple of Mara in {}.", m.displayName(), o.name, before, town), { m.id, q.id }, o.id,
            q.outfit, m.lastSeenHold);
        join(q.id, o.id, "marriage", m.id);
    }
}

// Outfits that hang deserters look for them on their ground.
void World::deserterHuntsDaily() {
    for (PersonId id : sortedIds(people_)) {
        Person& p = people_.at(id);
        if (!p.calling.deserter || !p.active() || shieldedFromSim(p)) continue;
        Outfit* old = outfit(p.calling.formerOutfit);
        if (!old || !old->present() || old->remnant || !recruitDef(old->id).huntsDeserters) {
            continue;
        }
        if (!has(old->holds, p.lastSeenHold) && !has(old->holds, p.homeHold)) continue;
        const float odds = R::kDeserterHunt * (p.outfit == kNoOutfit ? 1.0f : 0.5f) * settings_.recruitScale;
        if (!rng_.chance(odds)) continue;
        const std::string hold = p.lastSeenHold;
        if (rng_.chance(R::kDeserterHanged) && !patronSaves(p)) {
            log(EventKind::Deserted, std::format("{} caught {} and hanged {} as a deserter.", old->name, p.displayName(), p.female ? "her" : "him"), { id }, old->id,
                p.outfit, hold);
            recordDeath(id, false, hold);
        } else {
            p.calling.deserter = false;
            const std::string where = p.outfit == kNoOutfit ? std::string{} : std::format(" out of {}", outfits_[p.outfit].name);
            log(EventKind::Deserted, std::format("{} dragged the deserter {} back{} in chains.", old->name, p.displayName(), where), { id }, old->id, p.outfit, hold);
            p.story.push_back({ dateOf(now_).year, std::format("Was dragged back to {} in chains.", old->name) });
            p.outfit = old->id;
            p.tier = Tier::Soldier;
            p.calling.newLook = true;
        }
    }
    // Spies are found out.
    for (PersonId id : sortedIds(people_)) {
        Person& p = people_.at(id);
        if (!p.calling.spy || !p.active() || p.outfit == kNoOutfit || shieldedFromSim(p)) continue;
        if (!rng_.chance(R::kSpyCaught)) continue;
        p.calling.spy = false;
        Outfit& host = outfits_[p.outfit];
        const Outfit* master = outfit(p.calling.formerOutfit);
        const std::string hold = p.lastSeenHold;
        if (master) {
            Relation& r = relation(host.id, master->id);
            r.value -= 8;
            r.grievance += 6;
        }
        log(EventKind::Betrayal, std::format("{} found out that {} was still reporting to {}.", host.name, p.displayName(), master ? master->name : "someone"), { id },
            host.id, master ? master->id : kNoOutfit, hold);
        if (!patronSaves(p)) recordDeath(id, false, hold);
    }
}

void World::bloodDaily() {
    Outfit* silver = outfitByKey("silverhand");
    Outfit* vigil = outfitByKey("vigilants");
    const bool kodlak = questReached({ "C06", { 200 }, false });     // Glory of the Dead: Kodlak cleansed
    const bool purity = questReached({ "CR13", { 100 }, false });    // Purity: a Circle member cured with the player's help
    for (PersonId id : sortedIds(people_)) {
        Person& p = people_.at(id);
        Calling& c = p.calling;
        if (c.blood == BloodKind::None || !p.active()) continue;
        const bool beast = c.blood == BloodKind::Werewolf || c.blood == BloodKind::Werebear;
        if (beast && !c.bloodKnown && rng_.chance(R::kTurnSeen)) sawTurn(id, p.lastSeenHold);
        // The Circle's wish for Sovngarde over the Hunting Grounds, once the player has shown the way.
        const Outfit* from = outfit(c.bloodFrom);
        if (beast && from && from->key == "companions" && kodlak && rng_.chance(R::kCircleCure * (purity ? 3.0f : 1.0f))) {
            cureBeastBlood(id, "a Glenmoril witch's head in the fire at Ysgramor's Tomb, as Kodlak wished");
            continue;
        }
        if (historyMode_ || !c.bloodKnown || untouchable(p) || shieldedFromSim(p)) continue;  // hunts are today's news, not genesis
        // The hunters come for the known.
        Outfit* hunter = nullptr;
        if (beast && silver && silver->present() && rng_.chance(R::kSilverHandHunt)) hunter = silver;
        else if (vigil && vigil->present() && rng_.chance(R::kSilverHandHunt * 0.5f)) hunter = vigil;
        if (!hunter || hunter->id == p.outfit) continue;
        const std::string hold = p.lastSeenHold;
        if (rng_.chance(R::kHuntKills) && !patronSaves(p)) {
            log(EventKind::Battle, std::format("{} ran {} down and took {} head.", hunter->name, p.displayName(), his(p)), { id }, hunter->id, p.outfit, hold);
            recordDeath(id, false, hold);
        } else {
            // Mostly hired blades die; now and then one of the hunters' own names.
            std::vector<PersonId> fallen;
            hunter->men = std::max(0, hunter->men - rng_.range(1, 3));
            if (rng_.chance(R::kHuntNamedFall)) killMembers(hunter->id, 1, nullptr, &fallen);
            log(EventKind::Battle, std::format("{} came for {} by name; the {} tore through them.", hunter->name, p.displayName(), beastName(c.blood)), fallen, hunter->id,
                p.outfit, hold);
        }
    }
}

// ---- hooks from elsewhere -----------------------------------------------------------------------------------------

void World::recruitRaided(const std::string& hold) {
    for (PersonId id : sortedIds(people_)) {
        Person& p = people_.at(id);
        if (p.outfit != kNoOutfit || !p.active() || p.calling.outlaw || p.lastSeenHold != hold || !rng_.chance(0.3f)) continue;
        p.calling.want = std::min(1.0f, p.calling.want + R::kWantRaided);
        p.story.push_back({ dateOf(now_).year, std::format("Lost {} home when {} was raided.", his(p), hold) });
    }
}

void World::recruitRemnant(Person& p) { p.calling.want = std::min(1.0f, p.calling.want + R::kWantRemnant); }

void World::recruitDeed(EventKind kind, const std::vector<PersonId>& who, const std::string& text) {
    if (who.empty()) return;
    Person* doer = person(who.front());
    if (!doer) return;
    switch (kind) {
    case EventKind::Duel:  // the winner comes first; a duel to the death is a killing
        if (text.find(" died ") != std::string::npos) doer->calling.deeds |= DKilled;
        break;
    case EventKind::Robbery: doer->calling.deeds |= DTheft | DOutlaw; break;
    case EventKind::Jailed: doer->calling.deeds |= DOutlaw; break;
    default: break;
    }
}

// ---- saves -----------------------------------------------------------------------------------------------------------

void World::recruitToJson(json& root) const {
    json people = json::array();
    for (PersonId id : sortedIds(people_)) {
        const Person& p = people_.at(id);
        const Calling& c = p.calling;
        if (!c.any()) continue;
        const Outfit* from = outfit(c.bloodFrom);
        const Outfit* former = outfit(c.formerOutfit);
        people.push_back({ id, static_cast<int>(c.blood), from ? from->key : std::string{}, c.bloodYear, c.bloodKnown, c.cured, c.deeds, c.want,
                           former ? former->key : std::string{}, c.joinedAt, c.deserter, c.spy, c.outlaw, c.lair, c.newLook, c.lastTurned });
    }
    json fortune = json::object();
    for (const auto& [o, f] : fortune_)
        if (const Outfit* of = outfit(o)) fortune[of->key] = f;
    json battles = json::object();
    for (const auto& [o, h] : lastBattle_)
        if (const Outfit* of = outfit(o)) battles[of->key] = h;
    json joins = json::array();
    for (const auto& j : joins_) {
        const Outfit* from = outfit(j.from);
        const Outfit* to = outfit(j.to);
        joins.push_back({ j.who, from ? from->key : std::string{}, to ? to->key : std::string{}, j.outlaw, j.how, j.sponsor, j.hour });
    }
    root["recruit"] = { { "people", people }, { "fortune", fortune }, { "battles", battles }, { "joins", joins }, { "seeded", commonersSeeded_ } };
}

void World::recruitFromJson(const json& root, const std::vector<OutfitId>& remap) {
    (void)remap;
    auto key = [&](const json& j) -> OutfitId {
        const std::string k = j.get<std::string>();
        const Outfit* o = k.empty() ? nullptr : outfitByKey(k);
        return o ? o->id : kNoOutfit;
    };
    auto block = root.find("recruit");
    if (block == root.end()) {
        // A save from before recruitment: the blood its outfits' members were born to, and the ordinary folk.
        for (PersonId id : sortedIds(people_)) {
            Person& p = people_.at(id);
            const RecruitDef& d = recruitDef(p.outfit);
            BloodKind b = d.admit.turnedOnly != BloodKind::None ? d.admit.turnedOnly : d.admit.turns;
            for (const auto& r : d.ranks)
                if (p.tier <= r.tier && r.grants != BloodKind::None) b = r.grants;
            if (b == BloodKind::Vampire && outfit(p.outfit)) {
                p.blood.vampire = true;
                p.blood.infectedBy = p.outfit;
            } else if (b != BloodKind::None && outfit(p.outfit)) {
                p.calling.blood = b;
                p.calling.bloodFrom = p.outfit;
                p.calling.bloodYear = dateOf(now_).year;
            }
        }
        if (settings_.recruitEnabled) seedCommoners();
        return;
    }
    for (const auto& e : block->value("people", json::array())) {
        Person* p = person(e[0].get<PersonId>());
        if (!p || e.size() < 16) continue;
        Calling& c = p->calling;
        c.blood = static_cast<BloodKind>(e[1].get<int>());
        c.bloodFrom = key(e[2]);
        c.bloodYear = e[3];
        c.bloodKnown = e[4];
        c.cured = e[5];
        c.deeds = e[6];
        c.want = e[7];
        c.formerOutfit = key(e[8]);
        c.joinedAt = e[9];
        c.deserter = e[10];
        c.spy = e[11];
        c.outlaw = e[12];
        c.lair = e[13];
        c.newLook = e[14];
        c.lastTurned = e[15];
        if (c.blood == BloodKind::Vampire) {  // saved by recruitment before the vampires' model owned it
            c.blood = BloodKind::None;
            p->blood.vampire = true;
            if (p->blood.infectedBy == kNoOutfit) p->blood.infectedBy = c.bloodFrom;
        }
    }
    for (auto& [k, f] : block->value("fortune", json::object()).items())
        if (const Outfit* o = outfitByKey(k)) fortune_[o->id] = f.get<float>();
    for (auto& [k, h] : block->value("battles", json::object()).items())
        if (const Outfit* o = outfitByKey(k)) lastBattle_[o->id] = h.get<std::int64_t>();
    for (const auto& j : block->value("joins", json::array())) {
        if (j.size() < 7) continue;
        joins_.push_back({ j[0].get<PersonId>(), key(j[1]), key(j[2]), j[3].get<bool>(), j[4].get<std::string>(), j[5].get<PersonId>(), j[6].get<std::int64_t>() });
    }
    commonersSeeded_ = block->value("seeded", true);
}

}  // namespace gb
