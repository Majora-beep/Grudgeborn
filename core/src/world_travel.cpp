// Travelling to the player: nobody who comes for him is put beside him. An encounter becomes a journey from where
// the man is to the hold the player is in; he follows the player if he moves on, waits if he is indoors, gives up when
// his patience runs out, and is handed to the game (GameApi::approach) when he gets there. Some men ride.
// Tuning: rules_travel.h. Design: docs/DESIGN.md "Travelling to the player".
#include "gb/world.h"

#include "gb/calendar.h"
#include "rules.h"
#include "rules_travel.h"

#include <algorithm>
#include <cmath>
#include <format>
#include <limits>
#include <nlohmann/json.hpp>

namespace gb {

using nlohmann::json;
namespace T = rules::travel;

namespace {

// The five vanilla saddled horses (Skyrim.esm, checked with tools/list_records.py NPC_): EncHorseSaddledBlack 068CFA,
// EncHorseSaddledBlackAndWhite 068D02, EncHorseSaddledGrey 068D03, EncHorseSaddledPalomino 068D04,
// EncHorseSaddledBrown 023AB2. The plugin maps these editor IDs to the forms.
constexpr const char* kHorses[]{ "EncHorseSaddledBlack", "EncHorseSaddledBlackAndWhite", "EncHorseSaddledGrey", "EncHorseSaddledPalomino",
                                 "EncHorseSaddledBrown" };

// A stable number in [0, 1) from two values: the same man always gets the same answer in the same world.
float unitHash(std::uint64_t a, std::uint64_t b) {
    std::uint64_t x = a ^ (b * 0x9E3779B97F4A7C15ull) ^ 0xD1B54A32D192ED03ull;
    x ^= x >> 30;
    x *= 0xBF58476D1CE4E5B9ull;
    x ^= x >> 27;
    x *= 0x94D049BB133111EBull;
    x ^= x >> 31;
    return static_cast<float>(x >> 40) / static_cast<float>(1ull << 24);
}

bool neverRides(const Person& p, const Outfit* o) {
    if (p.race == Race::Dragon || p.race == Race::Falmer || p.race == Race::Riekling) return true;
    if (!o) return false;
    if (o->kind == OutfitKind::Brood || o->kind == OutfitKind::Horde || o->kind == OutfitKind::Power) return true;
    static constexpr std::string_view never[]{ "falmer", "rieklings", "thirsk", "dragons", "forsworn", "skaal" };
    return std::ranges::find(never, std::string_view(o->key)) != std::end(never);
}

float hoursLeft(std::int64_t from, std::int64_t to) { return static_cast<float>(std::max<std::int64_t>(0, to - from)); }

std::int64_t ceilHours(float h) { return static_cast<std::int64_t>(std::ceil(std::max(0.0f, h) - 1e-4f)); }

}  // namespace

// ---- the map ----------------------------------------------------------------------------------------------------------

std::optional<std::pair<float, float>> World::seat(const std::string& hold) const {
    auto it = data_.holdMap.find(hold);
    if (it == data_.holdMap.end()) return std::nullopt;
    return it->second;
}

std::string World::nearestHold(float x, float y) const {
    std::string best;
    float bestD = std::numeric_limits<float>::max();
    for (const auto& [hold, xy] : data_.holdMap) {
        const float d = std::hypot(xy.first - x, xy.second - y);
        if (d < bestD) {
            bestD = d;
            best = hold;
        }
    }
    return best;
}

float World::travelHours(const std::string& from, const std::string& to, bool mounted, bool limp) const {
    const float slow = !mounted && limp ? T::kLimpFactor : 1.0f;
    const float setOut = mounted ? T::kRideSetOutHours : T::kWalkSetOutHours;
    const float local = (mounted ? T::kRideLocalHours : T::kWalkLocalHours) * slow;
    float road = 0;
    if (from != to || from.empty()) {
        auto a = seat(from), b = seat(to);
        if (a && b) road = std::hypot(a->first - b->first, a->second - b->second) * (mounted ? T::kRideHoursPerUnit : T::kWalkHoursPerUnit) * slow;
        else road = mounted ? T::kUnknownRideHours : T::kUnknownWalkHours * slow;
    }
    auto island = [&](const std::string& h) { return std::ranges::find(data_.islandHolds, h) != data_.islandHolds.end(); };
    if (!from.empty() && !to.empty() && island(from) != island(to)) road += T::kSeaCrossingHours;
    return setOut + road + local;
}

// One leg: from a point (or a hold off the map) to the seat of toHold, starting at `start` (set-out already done).
void World::plotLeg(Journey& j, float fx, float fy, bool fromMapped, const std::string& fromHold, const std::string& toHold, std::int64_t start,
                    bool limp) const {
    const bool mounted = j.mounted;
    const float slow = !mounted && limp ? T::kLimpFactor : 1.0f;
    const auto b = seat(toHold);
    j.toHold = toHold;
    j.x0 = fx;
    j.y0 = fy;
    j.mapped = fromMapped && b.has_value();
    j.x1 = b ? b->first : fx;
    j.y1 = b ? b->second : fy;
    float road = 0;
    if (j.mapped) road = std::hypot(j.x1 - fx, j.y1 - fy) * (mounted ? T::kRideHoursPerUnit : T::kWalkHoursPerUnit) * slow;
    else if (fromHold != toHold) road = mounted ? T::kUnknownRideHours : T::kUnknownWalkHours * slow;
    auto island = [&](const std::string& h) { return std::ranges::find(data_.islandHolds, h) != data_.islandHolds.end(); };
    if (!fromHold.empty() && !toHold.empty() && island(fromHold) != island(toHold)) road += T::kSeaCrossingHours;
    j.legStart = start;
    j.legEnd = start + ceilHours(road);
    j.arrives = j.legEnd + ceilHours((mounted ? T::kRideLocalHours : T::kWalkLocalHours) * slow);
}

// Where he is on the map now: part of the way along his leg.
std::pair<float, float> World::whereNow(const Journey& j) const {
    if (j.legEnd <= j.legStart || now_ >= j.legEnd) return { j.x1, j.y1 };
    if (now_ <= j.legStart) return { j.x0, j.y0 };
    const float t = static_cast<float>(now_ - j.legStart) / static_cast<float>(j.legEnd - j.legStart);
    return { j.x0 + (j.x1 - j.x0) * t, j.y0 + (j.y1 - j.y0) * t };
}

bool World::partyLimps(const Journey& j) const {
    if (j.mounted) return false;
    auto limps = [&](PersonId id) { const Person* p = person(id); return p && (p->injuries & ILimp); };
    return limps(j.req.lead) || std::ranges::any_of(j.req.crew, limps);
}

// ---- where he sets out from ---------------------------------------------------------------------------------------

std::string World::outfitStart(OutfitId o, const std::string& toward, std::string* location) const {
    const Outfit* of = outfit(o);
    if (!of) return {};
    const auto target = seat(toward);
    auto distTo = [&](const std::string& hold) {
        if (hold == toward) return 0.0f;
        auto s = seat(hold);
        return s && target ? std::hypot(s->first - target->first, s->second - target->second) : 1000.0f;
    };
    // The nearest camp of theirs that stands (not cleared), then the nearest hold they claim.
    const Camp* best = nullptr;
    for (const auto& c : camps_)
        if (c.holder == o && c.clearedUntil <= now_ && (!best || distTo(c.hold) < distTo(best->hold))) best = &c;
    if (best) {
        if (location) *location = !best->form.empty() ? best->form : best->location;
        return best->hold;
    }
    std::string hold;
    for (const auto& h : of->holds)
        if (hold.empty() || distTo(h) < distTo(hold)) hold = h;
    return hold;
}

std::string World::startHold(const Person& p, const std::string& toward, std::string* location) const {
    if (!p.lastSeenHold.empty()) {
        // His outfit's camp in that hold, if there is one: he sets out from there.
        for (const auto& c : camps_)
            if (c.holder == p.outfit && p.outfit != kNoOutfit && c.hold == p.lastSeenHold && c.clearedUntil <= now_) {
                if (location) *location = !c.form.empty() ? c.form : c.location;
                break;
            }
        return p.lastSeenHold;
    }
    if (auto h = outfitStart(p.outfit, toward, location); !h.empty()) return h;
    if (!p.homeHold.empty()) return p.homeHold;
    return data_.holds.empty() ? std::string{} : data_.holds.front();
}

// ---- mounts ----------------------------------------------------------------------------------------------------------

float World::mountChance(const Person& p, EncounterKind kind) const {
    const Outfit* o = outfit(p.outfit);
    if (neverRides(p, o)) return 0;
    float c = 0.1f;  // a man of no outfit: sometimes
    if (o) {
        const bool officer = p.tier == Tier::Leader || p.tier == Tier::Captain || p.tier == Tier::Lieutenant;
        if (o->key == "thalmor") {
            c = officer ? T::kThalmorOfficer : T::kThalmorSoldier;
        } else if (o->key == "caravans") {
            c = officer ? 0.7f : T::kCaravanGuard;
        } else {
            const auto r = T::rideChances(o->kind);
            switch (p.tier) {
            case Tier::Leader: c = r.leader; break;
            case Tier::Captain: c = r.captain; break;
            case Tier::Lieutenant: c = r.lieutenant; break;
            default: c = r.soldier; break;
            }
        }
        if (static_cast<float>(o->money) >= T::kRichMoney && c > 0) c += officer ? T::kRichBonus : T::kRichBonus * 0.25f;  // mostly the officers' horses
    }
    if (kind == EncounterKind::BountyHunters) c += T::kHunterBonus;
    return std::clamp(c, 0.0f, 1.0f);
}

const std::string& World::horseOf(PersonId id, EncounterKind kind) {
    static const std::string none;
    Person* p = person(id);
    if (!p) return none;
    const int rank = static_cast<int>(p->tier);
    if (p->horseRank >= 0 && rank >= p->horseRank) return p->horse;  // decided at this rank or higher
    p->horseRank = rank;
    if (!p->horse.empty()) return p->horse;  // risen in rank: he keeps the horse he has
    const Outfit* o = outfit(p->outfit);
    if (neverRides(*p, o) || unitHash(seed_ ^ (static_cast<std::uint64_t>(id) << 8), static_cast<std::uint64_t>(rank) + 1) >= mountChance(*p, kind))
        return p->horse;
    const std::string key = o ? o->key : std::string{};
    if (key == "thalmor") p->horse = "EncHorseSaddledBlack";
    else if (key == "legion" || key == "penitus") p->horse = "EncHorseSaddledPalomino";
    else if (key == "stormcloaks") p->horse = "EncHorseSaddledBrown";
    else p->horse = kHorses[static_cast<std::size_t>(unitHash(seed_ + 7, id) * std::size(kHorses)) % std::size(kHorses)];
    return p->horse;
}

// ---- setting out --------------------------------------------------------------------------------------------------

bool World::onJourney(PersonId id) const {
    if (id == kNoPerson) return false;
    for (const auto& j : journeys_)
        if (j.req.lead == id || std::ranges::find(j.req.crew, id) != j.req.crew.end()) return true;
    return false;
}

int World::hunting() const {
    return static_cast<int>(std::ranges::count_if(journeys_, [](const Journey& j) { return !j.ally; }));
}

const Journey* World::setOut(const EncounterRequest& req, const PlayerContext& ctx) { return depart(req, ctx, false, {}); }

const Journey* World::setOutAlly(PersonId debtor, const PlayerContext& ctx, const std::string& toward) {
    const Person* p = person(debtor);
    if (!p || !p->active()) return nullptr;
    EncounterRequest r{};
    r.lead = debtor;
    r.outfit = p->outfit;
    r.reason = std::format("{} comes to your side", p->displayName());
    return depart(r, ctx, true, toward);
}

const Journey* World::depart(const EncounterRequest& req, const PlayerContext& ctx, bool ally, const std::string& toward) {
    Journey j;
    j.req = req;
    j.ally = ally;
    auto usable = [&](PersonId id) { const Person* p = person(id); return p && p->active(); };
    if (!usable(j.req.lead)) j.req.lead = kNoPerson;
    std::erase_if(j.req.crew, [&](PersonId id) { return !usable(id) || id == j.req.lead; });
    if (j.req.lead == kNoPerson && j.req.crew.empty()) return nullptr;

    const Person* lead = person(j.req.lead);
    const PersonId first = lead ? lead->id : j.req.crew.front();
    const Person* who = person(first);
    const OutfitId of = who->outfit != kNoOutfit ? who->outfit : j.req.outfit;
    j.tracker = j.req.kind == EncounterKind::BountyHunters || j.req.kind == EncounterKind::HitSquad || (lead && tracks(*lead)) ||
                std::ranges::any_of(j.req.crew, [&](PersonId id) { return tracks(*person(id)); });
    // Where does he think the player is? Only a meeting kept and a debtor told where to come know for sure.
    std::string toHold;
    std::string ashore;  // a hit squad's port: where it sets out from, whoever of it is left to lead
    if (j.req.here) {
        toHold = !ctx.hold.empty() ? ctx.hold : who->lastSeenHold;
        j.mode = JourneyMode::Known;
    } else if (ally) {
        toHold = !toward.empty() ? toward : ctx.hold;
        j.mode = JourneyMode::Known;
    } else {
        if (j.req.kind == EncounterKind::HitSquad) {
            // Sent from abroad: they come ashore at a port (Solitude, Windhelm, Dawnstar), the one nearest the latest word
            // of the player there is, else Solitude, and take the road from there.
            std::string port = "Haafingar";
            if (const TrailStop* heard = trailStop(wordOf(of, port))) {
                float best = 1e9f;
                for (const char* h : { "Haafingar", "Eastmarch", "Pale" }) {
                    const float d = travelHours(h, heard->hold, false);
                    if (d < best) {
                        best = d;
                        port = h;
                    }
                }
            }
            if (Person* p = person(j.req.lead)) p->lastSeenHold = port;
            for (PersonId id : j.req.crew)
                if (Person* p = person(id)) p->lastSeenHold = port;
            ashore = port;
        }
        const std::string at = !ashore.empty() ? ashore : lead ? startHold(*lead, {}) : outfitStart(j.req.outfit, {});
        if (at.empty()) return nullptr;
        j.clue = wordOf(of, at);
        // With no word of the player yet he waits where he is until some reaches him (patience still runs).
        toHold = j.clue ? trailStop(j.clue)->hold : at;
        j.mode = j.tracker ? JourneyMode::Track : JourneyMode::Chase;
    }
    if (toHold.empty()) return nullptr;
    // No one is on two journeys: he leaves the old one (a meeting kept beats an ambush on the way).
    auto leave = [&](PersonId id) {
        for (auto& o : journeys_) {
            if (o.req.lead == id) o.req.lead = kNoPerson;
            std::erase(o.req.crew, id);
        }
    };
    leave(j.req.lead);
    for (PersonId id : j.req.crew) leave(id);
    std::erase_if(journeys_, [](const Journey& o) { return o.req.lead == kNoPerson && o.req.crew.empty(); });

    std::string location;
    std::string from = j.req.here         ? toHold
                       : !ashore.empty() ? ashore
                       : lead            ? startHold(*lead, toHold, &location)
                                         : outfitStart(j.req.outfit, toHold, &location);
    if (from.empty()) from = toHold;
    j.fromHold = from;
    j.fromLocation = from == toHold ? location : std::string{};  // only a camp in the hold he is going to is any use to the game
    bool all = true;
    if (j.req.lead) all &= !horseOf(j.req.lead, j.req.kind).empty();
    for (PersonId id : j.req.crew) all &= !horseOf(id, j.req.kind).empty();
    j.mounted = all;
    j.id = nextJourneyId_++;
    j.setOut = now_;
    const bool limp = partyLimps(j);
    if (j.req.here) {
        const auto s = seat(toHold);
        j.toHold = toHold;
        j.x0 = j.x1 = s ? s->first : 0;
        j.y0 = j.y1 = s ? s->second : 0;
        j.mapped = s.has_value();
        j.legStart = j.legEnd = j.arrives = now_;
    } else {
        const auto s = seat(from);
        const std::int64_t start = now_ + ceilHours(j.mounted ? T::kRideSetOutHours : T::kWalkSetOutHours);
        plotLeg(j, s ? s->first : 0, s ? s->second : 0, s.has_value(), from, toHold, start, limp);
    }
    // Patience: hate and temper; never before he could have got there and waited.
    float patience = T::kAllyPatienceHours;
    if (!ally) patience = (T::kPatienceBaseHours + T::kPatiencePerHate * static_cast<float>(who->hate)) * T::patienceScale(who->temper);
    j.givesUp = std::max(now_ + ceilHours(patience), j.arrives + ceilHours(T::kWaitHours));
    journeys_.push_back(std::move(j));
    const Journey& out = journeys_.back();
    if (onTravelNote) {
        onTravelNote(std::format("{}{} set{} out from {} for {}{} ({}): there {}", who->displayName(),
                                 out.req.crew.empty() ? std::string{} : std::format(" and {} men", out.req.crew.size()), out.req.crew.empty() ? "s" : "",
                                 out.fromHold.empty() ? std::string("somewhere") : out.fromHold, out.toHold, out.mounted ? " on horseback" : "",
                                 out.mode == JourneyMode::Known ? "knows where" : !out.clue ? "waiting there for word of you" : out.tracker ? "a tracker, on word of you" : "on word of you",
                                 formatDate(out.arrives)));
    }
    return &out;
}

// ---- what they know --------------------------------------------------------------------------------------------------

const char* toString(JourneyMode m) {
    static constexpr const char* n[]{ "chase", "track", "investigate", "ambush", "known" };
    return n[static_cast<int>(m)];
}

void World::notePlayer(const PlayerContext& ctx) {
    if (ctx.hold.empty()) return;
    if (trail_.empty() || trail_.back().hold != ctx.hold) {
        if (!trail_.empty()) trail_.back().left = now_;
        trail_.push_back({ nextStopId_++, ctx.hold, now_, 0, {} });
        if (static_cast<int>(trail_.size()) > T::kMaxTrail) trail_.erase(trail_.begin());
    }
    if (!ctx.bound.empty() && ctx.bound != ctx.hold) trail_.back().bound = ctx.bound;
}

const TrailStop* World::trailStop(std::uint32_t id) const {
    for (const auto& s : trail_)
        if (s.id == id) return &s;
    return nullptr;
}

float World::notoriety(const std::string& hold) const {
    float n = 0;
    auto add = [&](const std::string& place) {
        if (auto it = player_.places.find(place); it != player_.places.end()) n += it->second.renown + it->second.infamy + it->second.fear;
    };
    add(hold);
    if (auto t = data_.holdTowns.find(hold); t != data_.holdTowns.end())
        for (const auto& town : t->second) add(town);
    return n;
}

float World::wordHours(OutfitId of, const std::string& stopHold, const std::string& listener) const {
    if (stopHold == listener) return T::kWordSameHoldHours;
    float factor = T::kWordGossip;
    if (const Outfit* o = outfit(of)) {
        bool ground = std::ranges::find(o->holds, stopHold) != o->holds.end();
        for (const auto& c : camps_) ground |= c.holder == of && c.hold == stopHold;
        if (ground) factor = std::min(factor, T::kWordOwnGround);
        if (o->kind == OutfitKind::Covert) factor = std::min(factor, T::kWordCovert);
    }
    if (notoriety(stopHold) >= T::kNotorious) factor = std::min(factor, T::kWordNotorious);
    return static_cast<float>(courierHours(stopHold, listener)) * factor;
}

std::uint32_t World::wordOf(OutfitId of, const std::string& listener) const {
    for (auto it = trail_.rbegin(); it != trail_.rend(); ++it)
        if (now_ >= it->arrived + ceilHours(wordHours(of, it->hold, listener))) return it->id;
    return 0;
}

bool World::tracks(const Person& p) const {
    if (p.trade == "hunter") return true;
    const Outfit* o = outfit(p.outfit);
    static constexpr std::string_view trackers[]{ "forsworn", "silverhand", "companions", "skaal", "dawnguard", "alikr", "hircine" };
    return o && std::ranges::find(trackers, std::string_view(o->key)) != std::end(trackers);
}

std::vector<std::pair<std::string, int>> World::haunts() const {
    std::map<std::string, int> visits;
    const std::int64_t since = now_ - std::int64_t{ T::kHauntWindowDays } * 24;
    for (const auto& s : trail_)
        if (s.arrived >= since || s.left == 0 || s.left >= since) ++visits[s.hold];
    std::vector<std::pair<std::string, int>> out;
    for (const auto& [hold, n] : visits)
        if (n >= T::kHauntVisits) out.emplace_back(hold, n);
    std::ranges::stable_sort(out, [](const auto& a, const auto& b) { return a.second > b.second; });
    return out;
}

// He goes to (or stays in) a hold and lies in wait there for so many hours after he gets there.
void World::lieInWait(Journey& j, const std::string& hold, float hours) {
    j.mode = JourneyMode::Ambush;
    if (hold != j.toHold || now_ < j.arrives) turnToward(j, hold);
    j.busyUntil = std::max(now_, j.arrives) + ceilHours(hours);
    j.givesUp = std::max(j.givesUp, j.busyUntil + 1);
    j.rounds = 0;
}

// A hold to lie in wait at: one on the way from where the player was to where he is bound (nearest the hunter), else
// the destination itself.
std::string World::waylay(const std::string& fromHold, const std::string& bound, const std::string& hunterHold) const {
    const auto a = seat(fromHold), b = seat(bound), h = seat(hunterHold);
    if (!a || !b) return bound;
    std::string best = bound;
    float bestD = h ? std::hypot(b->first - h->first, b->second - h->second) : 0.0f;
    for (const auto& [hold, xy] : data_.holdMap) {
        if (hold == fromHold || hold == bound) continue;
        const float vx = b->first - a->first, vy = b->second - a->second, len2 = vx * vx + vy * vy;
        const float t = len2 > 0 ? std::clamp(((xy.first - a->first) * vx + (xy.second - a->second) * vy) / len2, 0.0f, 1.0f) : 0.0f;
        if (t <= 0.05f || t >= 0.95f) continue;  // on the way, not behind him or past the end
        const float off = std::hypot(a->first + vx * t - xy.first, a->second + vy * t - xy.second);
        if (off > T::kWaylayNear) continue;
        const float d = h ? std::hypot(xy.first - h->first, xy.second - h->second) : off;
        if (d < bestD) {
            bestD = d;
            best = hold;
        }
    }
    return best;
}

// From wherever he has got to, he heads for another hold (the set-out isn't done again, patience isn't renewed).
void World::turnToward(Journey& j, const std::string& hold) {
    const bool posKnown = j.mapped || (now_ >= j.legEnd && seat(j.toHold).has_value());
    auto [x, y] = j.mapped ? whereNow(j) : std::pair{ j.x1, j.y1 };
    const std::string here = now_ >= j.legEnd ? j.toHold : posKnown ? nearestHold(x, y) : j.fromHold;
    if (!posKnown) {
        if (auto s = seat(j.fromHold)) std::tie(x, y) = *s;
    }
    plotLeg(j, x, y, posKnown || seat(j.fromHold).has_value(), here, hold, std::max(now_, j.legStart), partyLimps(j));
    j.waitingSince = 0;
    ++j.retargets;
}

// One round of asking after the player where he was: the innkeeper, the guards, the stable hand.
void World::investigate(Journey& j, std::vector<std::string>& notes) {
    const Person* who = person(j.req.lead != kNoPerson ? j.req.lead : j.req.crew.front());
    const Outfit* o = outfit(who->outfit != kNoOutfit ? who->outfit : j.req.outfit);
    const bool covert = o && o->kind == OutfitKind::Covert;
    const float roundHours = covert || who->traits.wits > 0.3f ? T::kInvestigateSharpHours : T::kInvestigateHours;
    const TrailStop* last = nullptr;  // the player's latest visit here
    for (const auto& s : trail_)
        if (s.hold == j.toHold) last = &s;
    if (!last) {
        j.givesUp = now_;
        return;
    }
    // Where the player is feared or hated, folk give him up; where he is liked, they cover for him.
    float feared = 0, liked = 0;
    auto standing = [&](const std::string& place) {
        if (auto it = player_.places.find(place); it != player_.places.end()) {
            feared += it->second.infamy + it->second.fear;
            liked += it->second.renown;
        }
    };
    standing(j.toHold);
    if (auto t = data_.holdTowns.find(j.toHold); t != data_.holdTowns.end())
        for (const auto& town : t->second) standing(town);
    float c = T::kInvestigateBase + who->traits.wits * T::kInvestigateWits + (covert ? T::kInvestigateCovert : 0.0f) +
              (who->temper == Temper::Greedy ? T::kInvestigateGreedy : 0.0f) + std::min(1.0f, feared / 100.0f) * T::kInvestigateFeared -
              std::min(1.0f, liked / 100.0f) * T::kInvestigateLiked;
    const float ageDays = last->left ? static_cast<float>(now_ - last->left) / 24.0f : 0.0f;
    c = std::clamp(c - ageDays * T::kInvestigateAgePerDay, 0.05f, 0.9f);
    const TrailStop* next = nullptr;
    for (const auto& s : trail_)
        if (s.id > last->id) {
            next = &s;
            break;
        }
    if (!next) {  // he is still about here (indoors, or the game can't say where): keep at it
        j.busyUntil = now_ + ceilHours(roundHours);
        return;
    }
    if (!rng_.chance(c)) {
        // Nobody talks: an outfit with coin hires someone who can read the trail from here.
        Outfit* purse = outfit(who->outfit != kNoOutfit ? who->outfit : j.req.outfit);
        if (!j.tracker && purse && purse->money >= T::kTrackerMinPurse && rng_.chance(T::kHireTrackerChance)) {
            purse->money -= T::kTrackerFee;
            j.tracker = true;
            j.mode = JourneyMode::Track;
            j.clue = last->id;
            j.rounds = 0;
            notes.push_back(std::format("nobody in {} would talk, so {} hired a tracker", j.toHold, who->displayName()));
            return;
        }
        // Folk here say he is often about: he stays and waits for the player to come back.
        const auto hs = haunts();
        if (std::ranges::any_of(hs, [&](const auto& h) { return h.first == j.toHold; }) && rng_.chance(T::kStakeOutChance)) {
            lieInWait(j, j.toHold, T::kHauntWaitHours);
            notes.push_back(std::format("folk in {} told {} you come by often: {} stays and lies in wait", j.toHold, who->displayName(), who->female ? "she" : "he"));
            return;
        }
        if (++j.rounds >= T::kInvestigateRounds) {
            notes.push_back(std::format("{} found nothing in {} and went home", who->displayName(), j.toHold));
            j.givesUp = now_;
        } else {
            j.busyUntil = now_ + ceilHours(roundHours);
        }
        return;
    }
    j.rounds = 0;
    j.clue = next->id;
    const std::string asked = j.toHold;
    if (!last->bound.empty() && last->bound != asked && rng_.chance(T::kInformantChance + (covert ? T::kInformantCovert : 0.0f))) {
        const std::string at = waylay(next->hold, last->bound, asked);
        lieInWait(j, at, T::kAmbushWaitHours);
        notes.push_back(std::format("someone in {} told {} you were bound for {}: {} lies in wait in {}", asked, who->displayName(), last->bound,
                                    who->female ? "she" : "he", at));
        return;
    }
    // Or they tell him where else the player is often seen: rather than chase him, he waits for him there.
    for (const auto& [haunt, visits] : haunts()) {
        if (haunt == asked || haunt == next->hold) continue;
        if (!rng_.chance(T::kHauntTell + (covert ? T::kHauntTellCovert : 0.0f))) break;
        lieInWait(j, haunt, T::kHauntWaitHours);
        notes.push_back(std::format("someone in {} told {} you are often in {}: {} lies in wait there", asked, who->displayName(), haunt, who->female ? "she" : "he"));
        return;
    }
    j.mode = j.tracker ? JourneyMode::Track : JourneyMode::Chase;
    turnToward(j, next->hold);
    notes.push_back(std::format("{} learned in {} that you went on to {}", who->displayName(), asked, next->hold));
}

// ---- on the road ----------------------------------------------------------------------------------------------------

std::optional<Arrival> World::pollArrival(const PlayerContext& ctx) {
    // Those who can't come any more drop out (dead, jailed, gone); an empty party is no journey.
    auto usable = [&](PersonId id) { const Person* p = person(id); return p && p->active(); };
    for (auto& j : journeys_) {
        if (j.req.lead != kNoPerson && !usable(j.req.lead)) j.req.lead = kNoPerson;
        std::erase_if(j.req.crew, [&](PersonId id) { return !usable(id); });
    }
    std::erase_if(journeys_, [](const Journey& j) { return j.req.lead == kNoPerson && j.req.crew.empty(); });

    auto nameOf = [&](const Journey& j) {
        const Person* p = person(j.req.lead != kNoPerson ? j.req.lead : j.req.crew.front());
        return p ? p->displayName() : std::string("someone");
    };
    auto outfitOfJ = [&](const Journey& j) {
        const Person* p = person(j.req.lead != kNoPerson ? j.req.lead : j.req.crew.front());
        return p && p->outfit != kNoOutfit ? p->outfit : j.req.outfit;
    };
    auto currentHold = [&](const Journey& j) {
        if (!j.mapped) return now_ >= j.legEnd ? j.toHold : j.fromHold;
        const auto [x, y] = whereNow(j);
        return now_ >= j.legEnd ? j.toHold : nearestHold(x, y);
    };
    auto island = [&](const std::string& h) { return std::ranges::find(data_.islandHolds, h) != data_.islandHolds.end(); };
    // Where the player is: the game's word, else the last stop of his trail (indoors, the game may not say).
    const std::string playerHold = !ctx.hold.empty() ? ctx.hold : trail_.empty() ? std::string{} : trail_.back().hold;
    std::vector<std::string> notes;
    std::optional<Arrival> out;
    for (auto it = journeys_.begin(); it != journeys_.end();) {
        Journey& j = *it;
        if (now_ >= j.givesUp) {
            if (Person* p = person(j.req.lead); p && !j.ally) p->restUntil = std::max(p->restUntil, now_ + ceilHours(T::kGiveUpRestHours));
            notes.push_back(std::format("{} gave up looking for you{}", nameOf(j), now_ >= j.arrives ? std::format(" in {}", j.toHold) : std::string{}));
            it = journeys_.erase(it);
            continue;
        }
        // Word that reaches him on the road (or while he asks around) of a newer stop turns him toward it.
        if (!j.ally && j.mode != JourneyMode::Known && j.mode != JourneyMode::Ambush) {
            if (const std::uint32_t id = wordOf(outfitOfJ(j), currentHold(j)); id > j.clue) {
                j.clue = id;
                const std::string& hold = trailStop(id)->hold;
                if (hold != j.toHold) {
                    turnToward(j, hold);
                    notes.push_back(std::format("word reached {} that you were seen in {}: there {}", nameOf(j), hold, formatDate(j.arrives)));
                }
                j.mode = j.tracker ? JourneyMode::Track : JourneyMode::Chase;
                j.rounds = 0;
            }
        }
        if (now_ < j.arrives) {
            ++it;
            continue;
        }
        if (!playerHold.empty() && j.toHold == playerHold) {
            // He is in the player's hold: he finds him as soon as the player is outdoors.
            if (!out && !ctx.hold.empty() && ctx.outdoors && !ctx.inQuestScene) {
                Arrival a;
                a.req = j.req;
                a.journey = j.id;
                a.ally = j.ally;
                a.mounted = j.mounted;
                a.ambush = j.mode == JourneyMode::Ambush;
                a.fromHold = j.fromHold;
                a.fromLocation = j.fromLocation;
                a.hoursOnRoad = hoursLeft(j.setOut, now_);
                const float dx = j.x0 - j.x1, dyNorth = -(j.y0 - j.y1);  // map y runs south
                if (j.mapped && std::hypot(dx, dyNorth) > 0.5f) {
                    a.bearing = std::atan2(dx, dyNorth);
                    a.bearingKnown = true;
                }
                for (PersonId id : j.req.crew)
                    if (Person* p = person(id)) p->lastSeenHold = j.toHold;
                if (Person* p = person(j.req.lead)) {
                    p->lastSeenHold = j.toHold;
                    p->threatMet = threatened(*p);  // what he promised, he has done
                }
                notes.push_back(std::format("{} {} {} after {:.0f} hours", nameOf(j), a.ambush ? "sprang an ambush in" : "found you in", j.toHold, a.hoursOnRoad));
                out = std::move(a);
                it = journeys_.erase(it);
                continue;
            }
            if (!j.waitingSince) {
                j.waitingSince = now_;
                j.givesUp = std::min(j.givesUp, std::max(now_ + ceilHours(T::kWaitHours), j.mode == JourneyMode::Ambush ? j.busyUntil : 0));
                notes.push_back(std::format("{} is in {} and waits for you to show yourself", nameOf(j), j.toHold));
            }
            ++it;
            continue;
        }
        j.waitingSince = 0;
        if (j.ally || j.mode == JourneyMode::Known) {  // came where he was told; the player isn't here: he waits a while
            if (!j.busyUntil) {
                j.busyUntil = now_;
                j.givesUp = std::min(j.givesUp, now_ + ceilHours(T::kWaitHours));
            }
            ++it;
            continue;
        }
        if (!j.clue) {  // no word of the player has reached him yet: he waits for some
            ++it;
            continue;
        }
        // Not where he thought: he is here asking (the innkeepers notice) or lying in wait.
        for (PersonId id : j.req.crew)
            if (Person* p = person(id)) p->lastSeenHold = j.toHold;
        if (Person* p = person(j.req.lead)) p->lastSeenHold = j.toHold;
        const float roundHours = T::kInvestigateHours;
        switch (j.mode) {
        case JourneyMode::Ambush:
            if (now_ >= j.busyUntil) {
                notes.push_back(std::format("{} waited for you in {} in vain and asks around", nameOf(j), j.toHold));
                j.mode = JourneyMode::Investigate;
                j.busyUntil = now_ + ceilHours(roundHours);
            }
            break;
        case JourneyMode::Track: {
            const TrailStop* next = nullptr;
            for (const auto& s : trail_)
                if (s.id > j.clue) {
                    next = &s;
                    break;
                }
            if (next && island(next->hold) == island(j.toHold)) {
                j.clue = next->id;
                turnToward(j, next->hold);
                notes.push_back(std::format("{} picked up your trail in {} toward {}", nameOf(j), j.fromHold, next->hold));
                break;
            }
            j.mode = JourneyMode::Investigate;  // the trail breaks (the sea): ask like anyone else
            j.busyUntil = now_ + ceilHours(roundHours);
            break;
        }
        case JourneyMode::Chase:
            j.mode = JourneyMode::Investigate;
            j.rounds = 0;
            j.busyUntil = now_ + ceilHours(roundHours);
            notes.push_back(std::format("{} reached {} and asks after you", nameOf(j), j.toHold));
            break;
        case JourneyMode::Investigate:
            if (now_ >= j.busyUntil) investigate(j, notes);
            break;
        case JourneyMode::Known: break;
        }
        ++it;
    }
    if (onTravelNote)
        for (const auto& n : notes) onTravelNote(n);
    return out;
}

// ---- saving ----------------------------------------------------------------------------------------------------------

void World::journeysToJson(json& root) const {
    if (!trail_.empty()) {
        json tr = json::array();
        for (const auto& t : trail_) tr.push_back({ t.id, t.hold, t.arrived, t.left, t.bound });
        root["trail"] = tr;
        root["nextStop"] = nextStopId_;
    }
    if (journeys_.empty() && nextJourneyId_ == 1) return;  // older saves simply lack the keys
    json js = json::array();
    for (const auto& j : journeys_) {
        const Outfit* o = outfit(j.req.outfit);
        js.push_back({ { "id", j.id }, { "kind", static_cast<int>(j.req.kind) }, { "lead", j.req.lead }, { "crew", j.req.crew },
                       { "outfit", o ? o->key : std::string{} }, { "why", j.req.reason }, { "tf", j.req.targetFollower }, { "here", j.req.here },
                       { "ally", j.ally }, { "from", j.fromHold }, { "loc", j.fromLocation }, { "to", j.toHold },
                       { "leg", { j.x0, j.y0, j.x1, j.y1 } }, { "mapped", j.mapped }, { "setOut", j.setOut }, { "legStart", j.legStart },
                       { "legEnd", j.legEnd }, { "arrives", j.arrives }, { "givesUp", j.givesUp }, { "waiting", j.waitingSince },
                       { "mounted", j.mounted }, { "retargets", j.retargets }, { "mode", static_cast<int>(j.mode) }, { "tracker", j.tracker },
                       { "clue", j.clue }, { "busy", j.busyUntil }, { "rounds", j.rounds } });
    }
    root["journeys"] = js;
    root["nextJourney"] = nextJourneyId_;
}

void World::journeysFromJson(const json& root) {
    for (const auto& t : root.value("trail", json::array()))
        trail_.push_back({ t[0].get<std::uint32_t>(), t[1].get<std::string>(), t[2].get<std::int64_t>(), t[3].get<std::int64_t>(), t[4].get<std::string>() });
    nextStopId_ = root.value("nextStop", std::uint32_t{ 1 });
    nextJourneyId_ = root.value("nextJourney", std::uint32_t{ 1 });
    for (const auto& jj : root.value("journeys", json::array())) {
        Journey j;
        j.id = jj.at("id");
        j.req.kind = static_cast<EncounterKind>(jj.value("kind", 0));
        j.req.lead = jj.value("lead", kNoPerson);
        j.req.crew = jj.value("crew", std::vector<PersonId>{});
        const Outfit* o = outfitByKey(jj.value("outfit", std::string{}));
        j.req.outfit = o ? o->id : kNoOutfit;
        j.req.reason = jj.value("why", std::string{});
        j.req.targetFollower = jj.value("tf", kNoFollower);
        j.req.here = jj.value("here", false);
        j.ally = jj.value("ally", false);
        j.fromHold = jj.value("from", std::string{});
        j.fromLocation = jj.value("loc", std::string{});
        j.toHold = jj.value("to", std::string{});
        if (auto leg = jj.find("leg"); leg != jj.end() && leg->size() == 4) {
            j.x0 = (*leg)[0];
            j.y0 = (*leg)[1];
            j.x1 = (*leg)[2];
            j.y1 = (*leg)[3];
        }
        j.mapped = jj.value("mapped", false);
        j.setOut = jj.value("setOut", std::int64_t{ 0 });
        j.legStart = jj.value("legStart", std::int64_t{ 0 });
        j.legEnd = jj.value("legEnd", std::int64_t{ 0 });
        j.arrives = jj.value("arrives", std::int64_t{ 0 });
        j.givesUp = jj.value("givesUp", std::int64_t{ 0 });
        j.waitingSince = jj.value("waiting", std::int64_t{ 0 });
        j.mounted = jj.value("mounted", false);
        j.retargets = jj.value("retargets", 0);
        j.mode = static_cast<JourneyMode>(jj.value("mode", 0));
        j.tracker = jj.value("tracker", false);
        j.clue = jj.value("clue", std::uint32_t{ 0 });
        j.busyUntil = jj.value("busy", std::int64_t{ 0 });
        j.rounds = jj.value("rounds", 0);
        nextJourneyId_ = std::max(nextJourneyId_, j.id + 1);
        journeys_.push_back(std::move(j));
    }
}

}  // namespace gb
