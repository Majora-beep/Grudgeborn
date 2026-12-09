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

const Journey* World::setOut(const EncounterRequest& req, const PlayerContext& ctx) { return depart(req, ctx, false); }

const Journey* World::setOutAlly(PersonId debtor, const PlayerContext& ctx) {
    const Person* p = person(debtor);
    if (!p || !p->active()) return nullptr;
    EncounterRequest r{};
    r.lead = debtor;
    r.outfit = p->outfit;
    r.reason = std::format("{} comes to your side", p->displayName());
    return depart(r, ctx, true);
}

const Journey* World::depart(const EncounterRequest& req, const PlayerContext& ctx, bool ally) {
    Journey j;
    j.req = req;
    j.ally = ally;
    auto usable = [&](PersonId id) { const Person* p = person(id); return p && p->active(); };
    if (!usable(j.req.lead)) j.req.lead = kNoPerson;
    std::erase_if(j.req.crew, [&](PersonId id) { return !usable(id) || id == j.req.lead; });
    if (j.req.lead == kNoPerson && j.req.crew.empty()) return nullptr;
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

    const Person* lead = person(j.req.lead);
    const PersonId first = lead ? lead->id : j.req.crew.front();
    const std::string toHold = !ctx.hold.empty() ? ctx.hold : person(first)->lastSeenHold;
    std::string location;
    std::string from = j.req.here ? toHold : lead ? startHold(*lead, toHold, &location) : outfitStart(j.req.outfit, toHold, &location);
    if (from.empty()) from = toHold;
    j.fromHold = from;
    j.fromLocation = from == toHold ? location : std::string{};  // only a camp in the player's hold is any use to the game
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
    if (!ally) {
        const Person* who = person(first);
        patience = (T::kPatienceBaseHours + T::kPatiencePerHate * static_cast<float>(who->hate)) * T::patienceScale(who->temper);
    }
    j.givesUp = std::max(now_ + ceilHours(patience), j.arrives + ceilHours(T::kWaitHours));
    journeys_.push_back(std::move(j));
    const Journey& out = journeys_.back();
    if (onTravelNote) {
        const Person* who = person(first);
        onTravelNote(std::format("{}{} set{} out from {} for {}{}: there {}", who ? who->displayName() : std::string("someone"),
                                 out.req.crew.empty() ? std::string{} : std::format(" and {} men", out.req.crew.size()), out.req.crew.empty() ? "s" : "",
                                 out.fromHold.empty() ? std::string("somewhere") : out.fromHold, out.toHold, out.mounted ? " on horseback" : "",
                                 formatDate(out.arrives)));
    }
    return &out;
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
    std::optional<Arrival> out;
    for (auto it = journeys_.begin(); it != journeys_.end();) {
        Journey& j = *it;
        if (now_ >= j.givesUp) {
            if (Person* p = person(j.req.lead); p && !j.ally) p->restUntil = std::max(p->restUntil, now_ + ceilHours(T::kGiveUpRestHours));
            if (onTravelNote) onTravelNote(std::format("{} gave up looking for you{}", nameOf(j), j.waitingSince ? std::format(" in {}", j.toHold) : std::string{}));
            it = journeys_.erase(it);
            continue;
        }
        const bool known = !ctx.hold.empty();
        if (known && ctx.hold != j.toHold) {
            // The player moved on: from wherever he has got to, he heads for the new hold.
            const bool posKnown = j.mapped || (now_ >= j.legEnd && seat(j.toHold).has_value());
            auto [x, y] = j.mapped ? whereNow(j) : std::pair{ j.x1, j.y1 };
            std::string here = now_ >= j.legEnd ? j.toHold : posKnown ? nearestHold(x, y) : j.fromHold;
            if (!posKnown) {
                if (auto s = seat(j.fromHold)) std::tie(x, y) = *s;
            }
            plotLeg(j, x, y, posKnown || seat(j.fromHold).has_value(), here, ctx.hold, std::max(now_, j.legStart), partyLimps(j));
            j.waitingSince = 0;
            ++j.retargets;
            if (onTravelNote) onTravelNote(std::format("{} heard you went to {} and follows: there {}", nameOf(j), j.toHold, formatDate(j.arrives)));
            ++it;
            continue;
        }
        if (now_ < j.arrives) {
            ++it;
            continue;
        }
        if (!out && known && ctx.outdoors && !ctx.inQuestScene) {
            Arrival a;
            a.req = j.req;
            a.journey = j.id;
            a.ally = j.ally;
            a.mounted = j.mounted;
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
            if (Person* p = person(j.req.lead)) p->lastSeenHold = j.toHold;
            if (onTravelNote) onTravelNote(std::format("{} reached {} after {:.0f} hours on the road", nameOf(j), j.toHold, a.hoursOnRoad));
            out = std::move(a);
            it = journeys_.erase(it);
            continue;
        }
        if (!j.waitingSince) {
            // In the player's hold, but he is indoors (an inn, a cave) or busy: wait for him to step out.
            j.waitingSince = now_;
            j.givesUp = std::min(j.givesUp, now_ + ceilHours(T::kWaitHours));
            if (onTravelNote) onTravelNote(std::format("{} is in {} and waits for you to show yourself", nameOf(j), j.toHold));
        }
        ++it;
    }
    return out;
}

// ---- saving ----------------------------------------------------------------------------------------------------------

void World::journeysToJson(json& root) const {
    if (journeys_.empty() && nextJourneyId_ == 1) return;  // older saves simply lack the keys
    json js = json::array();
    for (const auto& j : journeys_) {
        const Outfit* o = outfit(j.req.outfit);
        js.push_back({ { "id", j.id }, { "kind", static_cast<int>(j.req.kind) }, { "lead", j.req.lead }, { "crew", j.req.crew },
                       { "outfit", o ? o->key : std::string{} }, { "why", j.req.reason }, { "tf", j.req.targetFollower }, { "here", j.req.here },
                       { "ally", j.ally }, { "from", j.fromHold }, { "loc", j.fromLocation }, { "to", j.toHold },
                       { "leg", { j.x0, j.y0, j.x1, j.y1 } }, { "mapped", j.mapped }, { "setOut", j.setOut }, { "legStart", j.legStart },
                       { "legEnd", j.legEnd }, { "arrives", j.arrives }, { "givesUp", j.givesUp }, { "waiting", j.waitingSince },
                       { "mounted", j.mounted }, { "retargets", j.retargets } });
    }
    root["journeys"] = js;
    root["nextJourney"] = nextJourneyId_;
}

void World::journeysFromJson(const json& root) {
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
        nextJourneyId_ = std::max(nextJourneyId_, j.id + 1);
        journeys_.push_back(std::move(j));
    }
}

}  // namespace gb
