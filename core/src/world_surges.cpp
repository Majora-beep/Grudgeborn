// What the game's quests do to how present a faction is (data/alife.json "surges"): while one lasts, its outfits send out
// more squads, raid more, and vampires hunt more by night. Its men, coin and losses stay its own: nobody is made out of
// nothing, and what keeps towns alive holds as ever. Also who goes out with animals, who on horseback, and what is left
// of the army that loses the civil war.
#include "gb/world.h"

#include "gb/calendar.h"

#include "rules.h"
#include "rules_alife.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <format>

namespace gb {
namespace A = rules::alife;
using json = nlohmann::json;

namespace {
float roll(std::uint64_t a, std::uint64_t b) {  // the same for the same squad, always: no dice of the world's
    std::uint64_t x = a * 0x9E3779B97F4A7C15ull ^ (b + 0x632BE59BD9B4E019ull);
    x = (x ^ (x >> 30)) * 0xBF58476D1CE4E5B9ull;
    x = (x ^ (x >> 27)) * 0x94D049BB133111EBull;
    return static_cast<float>((x ^ (x >> 31)) >> 40) / static_cast<float>(1u << 24);
}
}  // namespace

bool World::anyReached(const std::vector<QuestGate>& gates) const {
    return std::ranges::any_of(gates, [&](const QuestGate& g) { return questReached(g); });
}

float World::surgeOf(OutfitId id, float Surge::* what) const {
    float most = 1.0f;
    const Outfit* o = outfit(id);
    if (!o || !settings_.alife.surges) return most;
    for (const auto& s : data_.alife.surges) {
        const auto it = surges_.find(s.key);
        if (it == surges_.end() || it->second.ended >= 0 || std::ranges::find(s.outfits, o->key) == s.outfits.end()) continue;
        most = std::max(most, s.*what);
    }
    return most;
}

// Hourly and at every quest stage. One that lasts so many days, and whose quest was long over when this world first asked
// (a save from before), is not begun now.
void World::surgesCheck() {
    if (historyMode_) return;
    const bool first = surgesSince_ < 0;
    if (first) surgesSince_ = now_;
    const bool old = now_ - surgesSince_ <= 1;
    for (const auto& s : data_.alife.surges) {
        auto it = surges_.find(s.key);
        if (it == surges_.end()) {
            if (!anyReached(s.from)) continue;
            const bool over = anyReached(s.until) || (s.days > 0 && old);
            surges_[s.key] = { now_, over ? now_ : -1 };
            if (!over && settings_.alife.surges && !s.text.empty()) log(EventKind::History, s.text, {}, surgeOutfit(s), kNoOutfit, {}, true);
            continue;
        }
        if (it->second.ended >= 0) continue;
        if (!anyReached(s.until) && (s.days <= 0 || now_ - it->second.began < std::int64_t{ s.days } * kHoursPerDay)) continue;
        it->second.ended = now_;
        if (settings_.alife.surges && !s.endText.empty()) log(EventKind::History, s.endText, {}, surgeOutfit(s), kNoOutfit, {}, true);
    }
}

OutfitId World::surgeOutfit(const Surge& s) {
    const Outfit* o = s.outfits.empty() ? nullptr : outfitByKey(s.outfits.front());
    return o ? o->id : kNoOutfit;
}

std::vector<QuestGate> World::surgeGates() const {
    std::vector<QuestGate> out;
    for (const auto& s : data_.alife.surges) {
        out.insert(out.end(), s.from.begin(), s.from.end());
        out.insert(out.end(), s.until.begin(), s.until.end());
    }
    for (const auto& a : data_.alife.animals)
        if (!a.needs.empty()) out.push_back(a.needs);
    return out;
}

// ---- on horseback ----------------------------------------------------------------------------

// A small patrol, all of them or nobody; decided once, by who they are. Men who turn up with too many ride no more.
bool World::squadRides(const Squad& s) const {
    if (!settings_.alife.riders || s.startSize > A::kRidersMost || s.members.empty() || static_cast<int>(s.members.size()) > A::kRidersMost) return false;
    const SquadKind* k = data_.alife.kind(s.kind);
    if (!k || k->beast || k->ownAi || (k->role != SquadRole::Patrol && k->role != SquadRole::WarBand)) return false;
    const Outfit* o = outfit(s.outfit);
    auto it = data_.alife.riders.find(k->key);
    if (it == data_.alife.riders.end() && o) it = data_.alife.riders.find(o->key);
    return it != data_.alife.riders.end() && roll(seed_ + 41, s.id) < it->second;
}

std::string World::squadHorse(const Squad& s) const {  // the game's own saddled horses, as world_travel.cpp gives them out
    if (!squadRides(s)) return {};
    const Outfit* o = outfit(s.outfit);
    const std::string key = o ? o->key : std::string{};
    if (key == "thalmor") return "EncHorseSaddledBlack";
    if (key == "legion") return "EncHorseSaddledPalomino";
    if (key == "stormcloaks") return "EncHorseSaddledBrown";
    static constexpr const char* kAny[]{ "EncHorseSaddledBlackAndWhite", "EncHorseSaddledGrey", "EncHorseSaddledBrown" };
    return kAny[static_cast<std::size_t>(roll(seed_ + 43, s.id) * 3.0f) % 3];
}

// ---- their animals ---------------------------------------------------------------------------

std::vector<std::string> World::squadAnimals(const Squad& s) const {
    std::vector<std::string> out;
    const SquadKind* k = data_.alife.kind(s.kind);
    if (!settings_.alife.animals || !k || k->beast || k->ownAi || squadRides(s)) return out;  // none keeps up with a horse
    const Outfit* o = outfit(s.outfit);
    std::uint64_t n = 0;
    for (const auto& a : data_.alife.animals) {
        ++n;
        if (std::ranges::find(a.with, k->key) == a.with.end() && !(o && std::ranges::find(a.with, o->key) != a.with.end())) continue;
        if (!a.needs.empty() && !questReached(a.needs)) continue;
        if (roll(seed_ + 47 + n, s.id) >= a.chance) continue;
        const int count = a.min + static_cast<int>(roll(seed_ + 53 + n, s.id) * static_cast<float>(a.max - a.min + 1));
        for (int i = s.animalsLost; i < std::min(count, a.max); ++i) out.push_back(a.base);
        break;  // one sort with one squad
    }
    return out;
}

int World::squadBodies(const Squad& s) const {  // actors it takes in the game: men, their animals or their horses
    const int men = static_cast<int>(s.members.size());
    return men + (squadRides(s) ? men : static_cast<int>(squadAnimals(s).size()));
}

// ---- what is left of the army that lost the war ----------------------------------------------

void World::asRemnant(Outfit& o) {
    o.remnant = true;
    if (!o.remnantRule.name.empty()) o.name = o.remnantRule.name;
    o.menCap = std::min(o.menCap, A::kRemnantCap);
    o.seatCaptains = 1;
    o.seatLieutenants = 1;
    o.namedSoldiers = std::max(1, rules::kRemnantNamed - 2);
}

void World::remnantsDaily() {
    if (!settings_.alife.remnants || historyMode_) return;
    for (auto& o : outfits_)
        if (!o.remnant && !o.remnantRule.name.empty() && o.present() && lostCivilWar(o)) armyScatters(o);
}

// The loyal, the proud and the hotheads fight on under whoever is highest; the timid go home, the rest to whoever will
// have them. The game's own officers stay where the game has them. It never grows back: its seats, men and ground are
// capped (asRemnant), and no help comes from home (backing).
// Everyone alive counts, the wounded and the captured too: they come back.
bool World::remnantFull(const Outfit& o) const {
    return o.remnant && std::ranges::count_if(people_, [&](const auto& kv) { return kv.second.outfit == o.id && kv.second.alive && !kv.second.lore; }) >= rules::kRemnantNamed;
}

void World::armyScatters(Outfit& o) {
    const std::string was = o.name;
    for (auto& w : wars_)
        if (w.running() && (w.attacker == o.id || w.defender == o.id)) endWar(w, std::format("{} were beaten", was));
    QuestGate side{ o.remnantRule.joined, { 200 }, false };
    const bool byPlayer = !side.empty() && questReached(side);
    int stay = 0, swore = 0;
    const int year = dateOf(now_).year;
    for (PersonId id : roster(o.id)) {  // the highest first
        Person& p = people_.at(id);
        if (untouchable(p)) continue;  // the game's own
        if (id == o.leader || p.nemesis) {
            ++stay;
            continue;
        }
        const bool fighter = p.temper == Temper::Loyal || p.temper == Temper::Proud || p.temper == Temper::Hothead;
        if (fighter && stay < rules::kRemnantNamed) {
            ++stay;
            p.story.push_back({ year, std::format("Would not lay down arms when {} were beaten.", was), now_ });
            if (byPlayer && swore < 2 && p.temper != Temper::Proud) {
                swearVengeance(p, o);
                ++swore;
            }
            continue;
        }
        p.outfit = kNoOutfit;
        p.tier = Tier::None;
        p.goal = {};
        p.calling.formerOutfit = o.id;
        const bool paid = p.temper == Temper::Greedy || p.temper == Temper::Drifter || p.temper == Temper::Cold;
        p.story.push_back({ year, paid ? std::format("Served {} until the end, and looks for someone who pays.", was) : std::format("Served {} until the end, then went back to an ordinary life.", was), now_ });
        if (paid) recruitRemnant(p);  // the bands take in who they want (world_recruit.cpp)
    }
    asRemnant(o);
    o.men = std::min(o.men, A::kRemnantMen);
    o.money = std::min(o.money, A::kRemnantMoney);
    o.supplies = std::min(o.supplies, 40);
    const Outfit* win = outfitByKey(o.remnantRule.winner);
    bool kept = false;
    for (std::size_t i = 0; win && i < camps_.size(); ++i) {
        Camp& c = camps_[i];
        if (c.holder != o.id) continue;
        if (!kept && c.clears && std::ranges::find(o.remnantRule.holds, c.hold) != o.remnantRule.holds.end()) {
            kept = true;
            continue;
        }
        c.holder = win->id;
        campTaken(c, o.id, win->id);
    }
    if (!o.remnantRule.holds.empty()) o.holds = o.remnantRule.holds;
    bool band = false;  // one band stays out; the others are gone from the roads
    for (auto& s : squads_)
        if (s.outfit == o.id && !s.online && !s.battle && !s.raid) {
            if (band) s.members.clear();
            band = true;
        }
    ensureCampDuties();  // both sides' strongboxes and stores, where they are now
    chainOfCommand(o);
    log(EventKind::History, o.remnantRule.text.empty() ? std::format("{} are beaten. A few fight on.", was) : o.remnantRule.text, {}, o.id, kNoOutfit,
        o.holds.empty() ? std::string{} : o.holds.front(), true);
}

void World::surgesToJson(json& alife) const {
    json list = json::object();
    for (const auto& [key, s] : surges_) list[key] = { s.began, s.ended };
    alife["surges"] = list;
    alife["surgesSince"] = surgesSince_;
}

void World::surgesFromJson(const json& alife) {
    surges_.clear();
    surgesSince_ = alife.value("surgesSince", std::int64_t{ -1 });
    for (const auto& [key, v] : alife.value("surges", json::object()).items()) surges_[key] = { v.at(0).get<std::int64_t>(), v.at(1).get<std::int64_t>() };
}

}  // namespace gb
