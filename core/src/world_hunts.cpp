// Hunts and beasts (gb/hunts.h) on planned events (world_events.cpp):
//   - Great Hunts: the Hunters of Hircine and the Frostmoon pack choose prey (a nemesis, a strong warrior, sometimes the
//     player) and run it down on the night both moons are full; livestock torn apart at the farms in the nights before.
//   - the Silver Hand: hunting known werewolves by name (the Circle once the secret is out), trophies, raids on the
//     Companions' people.
//   - the Companions: the Jarls' monster-hunting contracts (world_jobs.cpp) carried out at a real lair or camp; the
//     Circle hunting in beast form on full moons.
//   - the Forsworn: hagraven covens raising a fallen chief or a nemesis the player killed as a Briarheart, and raids on
//     Karthwasten and the Reach's mines.
// Every one is planned ahead with a place, a window and its people; live when the player is there, resolved here with
// evidence when he is not.
#include "gb/calendar.h"
#include "gb/news.h"
#include "gb/world.h"
#include "rules.h"
#include "rules_hunts.h"

#include <algorithm>
#include <cmath>
#include <format>
#include <nlohmann/json.hpp>

namespace gb {

namespace H = rules::hunts;
using nlohmann::json;

namespace {

constexpr std::int64_t kDay = kHoursPerDay;

const char* his(const Person& p) { return p.female ? "her" : "his"; }

std::int64_t dayStart(std::int64_t hour) { return hour - (((hour % kDay) + kDay) % kDay); }

bool contains(const std::vector<std::string>& v, const std::string& s) { return std::ranges::find(v, s) != v.end(); }

}  // namespace

// ---- the moons ---------------------------------------------------------------------------------

// Skyrim's sky: phase = floor(GameDaysPassed / phase length) mod 8, 0 = full (RE::Moon::Phase). Masser and Secunda
// share the climate's phase length (3 days in SkyrimClimate), so both are full together.
int World::moonPhase(std::int64_t hour) const {
    const double days = static_cast<double>(hour - fromSkyrimHours(0)) / kDay + settings_.hunts.moonDayOffset;
    const auto step = static_cast<long long>(std::floor(days / std::max(1, data_.hunts.moonPhaseDays)));
    return static_cast<int>(((step % 8) + 8) % 8);
}

bool World::fullMoonNight(std::int64_t hour) const {
    const std::int64_t h = ((hour % kDay) + kDay) % kDay;
    std::int64_t night;
    if (h >= H::kNightStart) night = dayStart(hour) + H::kNightStart;
    else if (h < H::kNightStart + H::kNightHours - kDay) night = dayStart(hour) - kDay + H::kNightStart;
    else return false;
    return moonPhase(night) == 0;
}

namespace {

// The middle night of the next run of nights in `phase` whose night has not ended by `from`.
std::int64_t nextRunMiddle(const World& w, std::int64_t from, int phase) {
    const std::int64_t first = dayStart(from) - 8 * kDay + H::kNightStart;
    for (std::int64_t t = first; t < from + 40 * kDay; t += kDay) {
        if (w.moonPhase(t) != phase || w.moonPhase(t - kDay) == phase) continue;  // not the first night of a run
        int len = 1;
        while (len < 10 && w.moonPhase(t + len * kDay) == phase) ++len;
        const std::int64_t mid = t + (len / 2) * kDay;
        if (mid + H::kNightHours > from) return mid;
    }
    return dayStart(from) + H::kNightStart;  // a sky with no such phase: tonight
}

}  // namespace

std::int64_t World::nextFullMoonNight(std::int64_t from) const { return nextRunMiddle(*this, from, 0); }
std::int64_t World::nextNewMoonNight(std::int64_t from) const { return nextRunMiddle(*this, from, 4); }

// ---- beasts and marks ----------------------------------------------------------------------------

HuntMark& World::markOf(PersonId id) { return huntMarks_[id]; }

const HuntMark* World::huntMark(PersonId id) const {
    auto it = huntMarks_.find(id);
    return it == huntMarks_.end() ? nullptr : &it->second;
}

bool World::isBeast(PersonId id) const {
    const HuntMark* m = huntMark(id);
    return m && m->beast;
}

void World::giveBeastBlood(PersonId who, const std::string& from) {
    Person* p = person(who);
    if (!p || !p->alive || isBeast(who)) return;
    HuntMark& m = markOf(who);
    m.beast = true;
    m.blood = from;
    m.bloodSince = now_;
    if (!historyMode_) p->story.push_back({ dateOf(now_).year, std::format("Took the beast blood: {}.", from) });
}

void World::exposeBeast(PersonId who, const std::string& how) {
    Person* p = person(who);
    if (!p || !p->alive || !isBeast(who)) return;
    HuntMark& m = markOf(who);
    if (m.exposed) return;
    m.exposed = true;
    m.exposedAt = now_;
    m.exposedHow = how;
    const Outfit* sh = outfitByKey(data_.hunts.silverHand);
    log(EventKind::Hunt, std::format("Word has reached {} that {} carries the beast blood: {}.", sh ? sh->name : "the werewolf hunters", p->displayName(), how),
        { who }, sh ? sh->id : kNoOutfit, p->outfit, p->lastSeenHold.empty() ? p->homeHold : p->lastSeenHold);
}

bool World::huntable(const Person& p) const {
    if (!p.active() || untouchable(p) || shieldedFromSim(p)) return false;
    if (p.age(dateOf(now_).year) < 16) return false;  // children are never harmed
    const Outfit* o = outfit(p.outfit);
    if (o && o->power()) return false;
    if (o && !o->loreLeader.empty() && p.first == o->loreLeader) return false;  // the game's own leaders belong to its stories
    return true;
}

// The Frostmoon pack all carry the blood; about half the Hunters of Hircine; the Companions' Circle (their officers).
// npc-recruitment calls giveBeastBlood itself when it brings someone into the Circle; this keeps the hunts working
// until then (hunts.json "circleBlood").
void World::seedBeastBlood() {
    for (const auto& [id, p] : people_) {
        if (!p.alive || isBeast(id)) continue;
        const Outfit* o = outfit(p.outfit);
        if (!o) continue;
        if (contains(data_.hunts.beastOutfits, o->key)) giveBeastBlood(id, std::format("born to {}", o->name));
        else if (auto s = data_.hunts.beastShare.find(o->key); s != data_.hunts.beastShare.end()) {
            // Decided once per person by his id, so it costs the world's dice nothing and never changes.
            if (static_cast<float>((static_cast<std::uint64_t>(id) * 2654435761u) % 1000u) < s->second * 1000.0f)
                giveBeastBlood(id, "Hircine's gift, taken in the Hunters' rites");
        } else if (data_.hunts.circleBlood && o->key == data_.hunts.companions && (p.tier == Tier::Captain || p.tier == Tier::Lieutenant))
            giveBeastBlood(id, "the Circle's blood, taken in the Underforge");
    }
    beastBloodSeeded_ = true;
}

// The Silver Hand keep their ears open: a beast on their ground may be named to them.
void World::scoutBeasts() {
    const Outfit* sh = outfitByKey(data_.hunts.silverHand);
    if (!sh || !sh->present()) return;
    for (auto& [id, m] : huntMarks_) {
        if (!m.beast || m.exposed) continue;
        const Person* p = person(id);
        if (!p || !p->active()) continue;
        const std::string& hold = p->lastSeenHold.empty() ? p->homeHold : p->lastSeenHold;
        if (!contains(sh->holds, hold)) continue;
        if (rng_.chance(H::kScoutChance * settings_.hunts.rate)) exposeBeast(id, std::format("a Silver Hand scout followed {} into {} and saw", p->female ? "her" : "him", holdTitle(hold)));
    }
}

void World::frightenHold(const std::string& hold, float by, const std::string& why) {
    if (hold.empty()) return;
    HuntAlarm& a = alarms_[hold];
    a.fear = std::min(1.0f, a.fear + by);
    a.why = why;
}

void World::alarmsDaily() {
    for (auto it = alarms_.begin(); it != alarms_.end();) {
        it->second.fear = std::max(0.0f, it->second.fear - H::kFearDecayPerDay);
        if (it->second.fear <= 0 && it->second.guardsUntil <= now_) it = alarms_.erase(it);
        else ++it;
    }
}

std::string World::nearestTown(const std::string& hold) const {
    auto it = data_.holdTowns.find(hold);
    return it == data_.holdTowns.end() || it->second.empty() ? holdTitle(hold) : it->second.front();
}

void World::leaveEvidence(PlannedEvent& e, std::string kind, std::string text, PersonId who) {
    Evidence v;
    v.kind = std::move(kind);
    v.text = std::move(text);
    v.who = who;
    if (const Person* p = person(who)) {
        v.race = p->race;
        v.female = p->female;
    }
    v.from = now_;
    v.until = now_ + std::int64_t{ H::kEvidenceDays } * kDay;
    e.evidence.push_back(std::move(v));
}

void World::leaveBody(PlannedEvent& e, const Person& p, const std::string& text) { leaveEvidence(e, "body", text, p.id); }

bool World::eventPlanned(const std::string& behaviour, OutfitId o, std::int64_t after) const {
    for (const auto& e : events_)
        if (e.behaviour == behaviour && (o == kNoOutfit || e.outfit == o) && !finished(e.state) && e.end > after) return true;
    return false;
}

PlannedEvent World::huntEvent(const std::string& behaviour, OutfitId o, std::int64_t start, int hours) const {
    PlannedEvent e;
    e.behaviour = behaviour;
    e.outfit = o;
    e.start = start;
    e.end = start + hours;
    return e;
}

std::vector<PersonId> World::pickActors(OutfitId o, int count, PersonId lead, const std::vector<PersonId>& exclude) const {
    std::vector<PersonId> out;
    auto busy = [&](PersonId id) {
        if (std::ranges::find(exclude, id) != exclude.end()) return true;
        for (const auto& e : events_)  // already out on another planned event
            if (!finished(e.state) && std::ranges::find(e.actors, id) != e.actors.end()) return true;
        return false;
    };
    if (const Person* l = person(lead); l && l->active() && !busy(lead)) out.push_back(lead);
    const auto r = roster(o);
    // Officers lead if no one was named; then the men.
    if (out.empty())
        for (PersonId id : r)
            if (const Person& p = people_.at(id); !p.crippled && p.tier != Tier::Soldier && !busy(id)) {
                out.push_back(id);
                break;
            }
    for (auto it = r.rbegin(); it != r.rend() && static_cast<int>(out.size()) < count; ++it)
        if (!people_.at(*it).crippled && !busy(*it) && std::ranges::find(out, *it) == out.end()) out.push_back(*it);
    return out;
}

// ---- the daily round ---------------------------------------------------------------------------

void World::huntsDaily() {
    const HuntRules& r = settings_.hunts;
    if (historyMode_ || !data_.hunts.loaded || !r.enabled) return;  // the hunts start when the player arrives
    seedBeastBlood();
    alarmsDaily();
    const float rate = std::max(0.0f, r.rate);

    // Great Hunts: decided once per moon, kGreatHuntPlanDays before the middle full night.
    const std::int64_t full = nextFullMoonNight(now_);
    const std::int64_t daysToFull = (full - now_) / kDay;
    if (r.greatHunts && daysToFull == H::kGreatHuntPlanDays - 1)
        for (const auto& key : data_.hunts.greatHunters) {
            const Outfit* o = outfitByKey(key);
            if (!o || !o->present() || roster(o->id).size() < 2 || eventPlanned("great_hunt", o->id, now_)) continue;
            if (rng_.chance(H::kGreatHuntChance * rate)) planGreatHunt(o->id);
        }

    // The Silver Hand.
    if (const Outfit* sh = outfitByKey(data_.hunts.silverHand); r.silverHand && sh && sh->present()) {
        scoutBeasts();
        int planned = 0;
        for (const auto& e : events_) planned += !finished(e.state) && e.outfit == sh->id;
        if (planned < H::kSilverMaxPlanned) {
            std::vector<PersonId> known;
            for (const auto& [id, m] : huntMarks_) {
                if (!m.beast || !m.exposed) continue;
                const Person* p = person(id);
                if (!p || !huntable(*p) || p->outfit == sh->id) continue;
                if ((p->lastSeenHold.empty() ? p->homeHold : p->lastSeenHold) == "Solstheim") continue;  // over the sea
                bool targeted = false;
                for (const auto& e : events_) targeted |= !finished(e.state) && std::ranges::find(e.targets, id) != e.targets.end();
                if (!targeted) known.push_back(id);
            }
            if (!known.empty() && rng_.chance(H::kSilverHuntChance * rate)) planSilverHunt(rng_.pick(known));
            else if (rng_.chance(H::kSilverRaidChance * rate)) planSilverRaid();
        }
    }

    // The Companions: every contract they take for a lair or a camp becomes a planned outing.
    if (const Outfit* co = outfitByKey(data_.hunts.companions); r.companionContracts && co)
        for (const auto& c : contracts_)
            if (c.state == JobState::Active && c.worker == co->id && contains(data_.hunts.contractTypes, c.type)) planContractEvent(c.id);
    // ...and the Circle on the full moon (decided that morning).
    if (r.circleHunts && daysToFull == 0 && full > now_ && !eventPlanned("circle_hunt", kNoOutfit, now_) && rng_.chance(H::kCircleHuntChance * rate))
        planCircleHunt();

    // The Forsworn: the fallen raised, and raids.
    if (const Outfit* fs = outfitByKey(data_.hunts.forsworn); fs && fs->present()) {
        if (r.briarhearts && now_ - lastRite_ >= std::int64_t{ H::kRiteCooldownDays } * kDay && !eventPlanned("briar_rite", fs->id, now_)) {
            std::vector<PersonId> dead;
            for (const auto& [id, p] : people_)
                if (p.outfit == fs->id && !p.alive && p.deathHour >= 0 && now_ - p.deathHour <= std::int64_t{ H::kRiteWindowDays } * kDay) dead.push_back(id);
            std::ranges::sort(dead);
            for (PersonId id : dead) {
                const Person& p = people_.at(id);
                HuntMark& m = markOf(id);
                if (m.riteWeighed || m.briarheart || m.riteFoiled) continue;
                m.riteWeighed = true;  // one chance per fallen man
                const float odds = (p.nemesis || p.hate >= Hate::Vengeful) ? H::kRiteChanceNemesis : p.tier <= Tier::Lieutenant ? H::kRiteChanceOfficer : 0.0f;
                if (odds > 0 && rng_.chance(odds * rate) && planBriarRite(id)) break;
            }
        }
        if (r.forswornRaids && !eventPlanned("forsworn_raid", fs->id, now_) && rng_.chance(H::kRaidChance * rate)) planForswornRaid();
    }
}

// ---- Great Hunts ---------------------------------------------------------------------------------

std::optional<EventId> World::planGreatHunt(OutfitId hunters, PersonId prey, bool player) {
    const Outfit* o = outfit(hunters);
    if (!o || !o->present() || o->holds.empty()) return std::nullopt;
    const std::string hold = o->holds.front();
    auto g = data_.hunts.grounds.find(hold);
    if (g == data_.hunts.grounds.end() || g->second.empty()) return std::nullopt;
    const std::int64_t night = nextFullMoonNight(now_);

    if (prey == kNoPerson && !player && settings_.hunts.playerPrey)
        player = rng_.chance(H::kPlayerPreyChance + (o->playerHeat >= 30 ? H::kPlayerPreyHeatBonus : 0.0f));
    if (!settings_.hunts.playerPrey && prey == kNoPerson) player = false;
    if (prey == kNoPerson && !player) {
        // Worthy prey in their ground: a nemesis, a strong warrior, a soldier.
        std::vector<PersonId> pool;
        std::vector<float> weights;
        for (const auto& [id, p] : people_) {
            if (!huntable(p) || !p.civilized() || p.outfit == hunters || isBeast(id)) continue;
            const Outfit* po = outfit(p.outfit);
            if (po && contains(data_.hunts.greatHunters, po->key)) continue;
            if ((p.lastSeenHold.empty() ? p.homeHold : p.lastSeenHold) != hold) continue;
            float w = 0.5f;
            if (p.nemesis) w = 4.0f;
            else if (po && armed(*po) && (p.tier == Tier::Leader || p.tier == Tier::Captain)) w = 2.5f;
            else if (po && armed(*po)) w = 1.2f;
            w += 0.3f * static_cast<float>(std::max(0, p.might));
            pool.push_back(id);
            weights.push_back(w);
        }
        if (pool.empty()) return std::nullopt;
        // A stable order whatever the hash map does.
        std::vector<std::size_t> order(pool.size());
        for (std::size_t i = 0; i < order.size(); ++i) order[i] = i;
        std::ranges::sort(order, [&](std::size_t a, std::size_t b) { return pool[a] < pool[b]; });
        std::vector<PersonId> sp;
        std::vector<float> sw;
        for (std::size_t i : order) {
            sp.push_back(pool[i]);
            sw.push_back(weights[i]);
        }
        prey = sp[rng_.weighted(sw)];
    }
    const auto actors = pickActors(hunters, rng_.range(H::kHuntersMin, H::kHuntersMax), o->leader, { prey });
    if (actors.empty()) return std::nullopt;

    PlannedEvent e = huntEvent("great_hunt", hunters, night, H::kNightHours);
    e.actors = actors;
    e.place = rng_.pick(g->second);
    e.place.hold = hold;
    if (player) {
        e.targetsPlayer = true;
        e.targetText = "you";
        e.place.name = std::format("wherever you walk in {} that night", holdTitle(hold));
        e.place.form.clear();
        e.place.location.clear();
        e.place.marker.clear();
        e.place.kind = "wilds";
    } else {
        e.targets = { prey };
        e.targetText = people_.at(prey).displayName();
    }
    e.pattern = std::format("{} hold a Great Hunt in {} on the nights Masser and Secunda are full.", o->name, holdTitle(hold));
    const std::string town = nearestTown(hold);
    e.signs.push_back(std::format("Wolves have been howling at noon near {}. The Great Hunt is coming.", town));
    e.signs.push_back(std::format("Strangers in hides were buying rope and salt in {}, and asking who is the strongest fighter about.", town));
    const EventId id = planEvent(std::move(e));

    // Omens: livestock torn apart at the farms of the hold in the nights before.
    auto f = data_.hunts.farms.find(hold);
    if (settings_.hunts.omens && f != data_.hunts.farms.end() && !f->second.empty()) {
        const int n = rng_.range(H::kOmensMin, H::kOmensMax);
        for (int i = 1; i <= n; ++i) {
            const std::int64_t at = night - i * kDay;
            if (at + H::kNightHours <= now_) continue;
            PlannedEvent om = huntEvent("hunt_omen", hunters, at, H::kNightHours);
            om.actors = pickActors(hunters, 1, kNoPerson, actors);
            if (om.actors.empty()) om.actors = { actors.back() };
            om.place = rng_.pick(f->second);
            om.place.hold = hold;
            om.targetText = rng_.pick(data_.hunts.livestock);
            om.link = id;
            om.pattern = std::format("Before {}'s Great Hunt, something tears the livestock apart at the farms of {}.", o->name, holdTitle(hold));
            om.signs.push_back(std::format("Dogs at {} won't go out after dark.", om.place.name));
            planEvent(std::move(om));
        }
    }
    return id;
}

void World::resolveOmen(PlannedEvent& e, const EventEnd& end) {
    const Outfit* o = outfit(e.outfit);
    if (end.live && end.foiled) {
        e.outcome = "driven_off";
        e.summary = std::format("Something was driven off from the pens at {} before it could feed.", e.place.name);
        log(EventKind::Hunt, std::format("You drove a beast off from the livestock at {}.", e.place.name), {}, e.outfit, kNoOutfit, e.place.hold, true);
        return;
    }
    e.outcome = "livestock";
    const std::string what = e.targetText.empty() ? std::string("a goat") : e.targetText;
    e.summary = std::format("At {}, {} were found torn apart at dawn.", e.place.name, what);
    leaveEvidence(e, "livestock", std::format("{} torn apart in the pens at {}, and tracks too big for any wolf", what, e.place.name));
    frightenHold(e.place.hold, H::kFearLivestock, std::format("livestock torn apart at {}", e.place.name));
    log(EventKind::Hunt, std::format("At {}, {} were found torn apart at dawn; folk blame wolves, but the tracks are too big.", e.place.name, what), {},
        e.outfit, kNoOutfit, e.place.hold);
    if (PlannedEvent* hunt = plannedEvent(e.link); hunt && !finished(hunt->state))
        hunt->signs.push_back(std::format("{} lost {} to something in the night. {} hunt is close.", e.place.name, what, o ? o->name : std::string("Hircine's")));
}

void World::resolveGreatHunt(PlannedEvent& e, const EventEnd& end) {
    Outfit* o = outfit(e.outfit);
    const std::string who = o ? o->name : std::string("Hircine's hunters");
    const std::string& hold = e.place.hold;
    if (e.targetsPlayer) {
        if (end.live) {
            e.outcome = end.foiled ? "player_won" : "player_hunted";
            e.summary = end.foiled ? std::format("You were the prey of {}'s Great Hunt, and the hunters fell or fled.", who)
                                   : std::format("You were the prey of {}'s Great Hunt.", who);
            log(EventKind::Hunt, std::format("{} chose you as the prey of their Great Hunt in {}{}.", who, holdTitle(hold), end.foiled ? ", and you turned the hunt on them" : ""),
                {}, e.outfit, kNoOutfit, hold, true);
            if (o && end.foiled) o->playerHeat = std::min(100.0f, o->playerHeat + 10);
        } else {
            e.outcome = "no_scent";
            e.summary = std::format("{} hunted the woods of {} for you under the full moons and found no scent.", who, holdTitle(hold));
            leaveEvidence(e, "tracks", std::format("a hunters' fire still warm in {}, and a fresh hide stretched for a trophy that never came", holdTitle(hold)));
            log(EventKind::Hunt, std::format("{} hunted {} for you under the full moons and found no scent. They will try again.", who, holdTitle(hold)), {},
                e.outfit, kNoOutfit, hold);
        }
        return;
    }
    Person* prey = e.targets.empty() ? nullptr : person(e.targets.front());
    if (!prey || !huntable(*prey)) {
        e.state = EventState::Cancelled;
        e.outcome = "prey_gone";
        e.summary = std::format("{} lost their prey before the full moons rose.", who);
        return;
    }
    enum class R { Killed, FoughtBack, Escaped } res;
    if (end.live) {
        res = end.foiled ? R::Escaped : R::Killed;
    } else {
        int hunters = 0;
        for (PersonId a : e.actors)
            if (const Person* p = person(a); p && p->active()) hunters += p->tier == Tier::Leader ? 2 : 1;
        static constexpr float tierStrength[]{ 3.0f, 2.0f, 1.5f, 1.0f };
        const float ps = (prey->tier == Tier::None ? 0.7f : tierStrength[static_cast<int>(prey->tier)]) + 0.3f * static_cast<float>(prey->might) +
                         (prey->nemesis ? 0.5f : 0.0f) - (prey->crippled ? 0.5f : 0.0f);
        const float kill = std::clamp(H::kPreyKilled + (static_cast<float>(hunters) - ps) * 0.08f, 0.15f, 0.85f);
        const float roll = rng_.range(0.0f, 1.0f);
        res = roll < kill ? R::Killed : roll < kill + H::kPreyFightsBack ? R::FoughtBack : R::Escaped;
    }
    markOf(prey->id).hunted = true;
    if (res == R::Killed) {
        if (prey->alive) recordDeath(prey->id, false, hold);
        if (!prey->alive) {
            e.outcome = "killed";
            e.summary = std::format("{} ran down {} in {} under the full moons.", who, prey->displayName(), e.place.name);
            leaveBody(e, *prey, std::format("the body of {}, torn open by claws, in {}", prey->displayName(), e.place.name));
            leaveEvidence(e, "tracks", std::format("great paw prints in a ring around the place {} fell", prey->displayName()));
            frightenHold(hold, H::kFearBody, std::format("{} found torn apart", prey->displayName()));
            log(EventKind::Hunt, std::format("{} ran down {} in {} under the full moons. Hircine has his trophy.", who, prey->displayName(), e.place.name),
                { prey->id }, e.outfit, prey->outfit, hold, end.live);
            if (prey->outfit != kNoOutfit && prey->outfit != e.outfit) {
                Relation& rel = relation(prey->outfit, e.outfit);
                rel.value -= 10;
                rel.grievance += 8;
            }
            return;
        }
        res = R::Escaped;  // something kept him alive (the world never takes the shielded)
    }
    if (res == R::FoughtBack)
        for (PersonId a : e.actors)
            if (Person* h = person(a); h && huntable(*h) && h->tier != Tier::Leader) {
                recordDeath(a, false, hold);
                if (!h->alive) leaveBody(e, *h, std::format("the body of a hunter in hides, cut down in {}", e.place.name));
                break;
            }
    e.outcome = res == R::FoughtBack ? "fought_back" : "escaped";
    prey->scars += 1;
    prey->memories.push_back({ now_, std::format("hunted by {} under the full moons", who), 0.8f });
    prey->story.push_back({ dateOf(now_).year, std::format("Was the prey of {}'s Great Hunt in {} and lived{}.", who, holdTitle(hold),
                                                           res == R::FoughtBack ? ", leaving a hunter dead" : "") });
    e.summary = std::format("{} hunted {} in {} under the full moons; {} got away{}.", who, prey->displayName(), e.place.name, prey->female ? "she" : "he",
                            res == R::FoughtBack ? " and left a hunter dead" : ", bleeding");
    leaveEvidence(e, "tracks", std::format("a blood trail through {} and the marks of a long chase", e.place.name));
    log(EventKind::Hunt, std::format("{} was the prey of {}'s Great Hunt in {} and lived to tell of it{}.", prey->displayName(), who, holdTitle(hold),
                                     res == R::FoughtBack ? ", leaving a hunter dead" : ""),
        { prey->id }, e.outfit, prey->outfit, hold, end.live && end.playerHelped);
    if (end.live && end.playerHelped) recordRescue(Party::player(), Party::person(prey->id), Party::outfit(e.outfit), true, hold, true);
    const bool beasts = std::ranges::any_of(e.actors, [&](PersonId a) { return isBeast(a); });
    if (beasts && rng_.chance(H::kBittenChance)) giveBeastBlood(prey->id, std::format("a bite on the night of {}'s Great Hunt", who));
}

// ---- the Silver Hand -----------------------------------------------------------------------------

namespace {

EventPlace roadIn(const HuntsData& d, Rng& rng, const std::string& hold) {
    if (auto r = d.roads.find(hold); r != d.roads.end() && !r->second.empty()) {
        EventPlace p = rng.pick(r->second);
        p.hold = hold;
        return p;
    }
    EventPlace p;
    p.name = std::format("the road through {}", holdTitle(hold));
    p.hold = hold;
    p.kind = "road";
    return p;
}

}  // namespace

std::optional<EventId> World::planSilverHunt(PersonId beast) {
    const Outfit* sh = outfitByKey(data_.hunts.silverHand);
    Person* b = person(beast);
    if (!sh || !sh->present() || !b || !huntable(*b) || !isBeast(beast) || !huntMark(beast)->exposed) return std::nullopt;
    const std::string hold = b->lastSeenHold.empty() ? b->homeHold : b->lastSeenHold;
    if (hold.empty() || hold == "Solstheim") return std::nullopt;
    std::int64_t start = dayStart(now_) + std::int64_t{ rng_.range(2, 5) } * kDay + 21;
    if (fullMoonNight(start)) start += kDay;  // not when the beast is strongest
    const auto actors = pickActors(sh->id, rng_.range(3, 5), kNoPerson, {});
    if (actors.empty()) return std::nullopt;
    PlannedEvent e = huntEvent("silver_hand_hunt", sh->id, start, 7);
    e.actors = actors;
    e.targets = { beast };
    e.targetText = b->displayName();
    e.place = roadIn(data_.hunts, rng_, hold);
    e.pattern = "The Silver Hand ride out by night after werewolves they know by name, and nail the pelts up in their camps.";
    e.signs.push_back(std::format("Men with silver blades were asking after {} in {}.", b->displayName(), nearestTown(hold)));
    return planEvent(std::move(e));
}

std::optional<EventId> World::planSilverRaid() {
    const Outfit* sh = outfitByKey(data_.hunts.silverHand);
    const Outfit* co = outfitByKey(data_.hunts.companions);
    if (!sh || !sh->present() || !co || !co->present() || co->holds.empty()) return std::nullopt;
    std::vector<PersonId> pool;
    std::vector<float> weights;
    for (PersonId id : roster(co->id)) {
        const Person& p = people_.at(id);
        if (!huntable(p)) continue;
        bool targeted = false;
        for (const auto& e : events_) targeted |= !finished(e.state) && std::ranges::find(e.targets, id) != e.targets.end();
        if (targeted) continue;
        pool.push_back(id);
        weights.push_back(p.tier == Tier::Soldier ? 2.0f : isBeast(id) && huntMark(id)->exposed ? 3.0f : 0.7f);  // the Whelps on the road
    }
    if (pool.empty()) return std::nullopt;
    const PersonId target = pool[rng_.weighted(weights)];
    const auto actors = pickActors(sh->id, rng_.range(3, 4), kNoPerson, {});
    if (actors.empty()) return std::nullopt;
    const std::int64_t start = dayStart(now_) + std::int64_t{ rng_.range(1, 4) } * kDay + 20;
    PlannedEvent e = huntEvent("silver_hand_raid", sh->id, start, 6);
    e.actors = actors;
    e.targets = { target };
    e.targetText = people_.at(target).displayName();
    e.place = roadIn(data_.hunts, rng_, co->holds.front());
    e.pattern = std::format("The Silver Hand lie in wait for the Companions' people on the roads of {} after dark.", holdTitle(co->holds.front()));
    e.signs.push_back(std::format("Silver Hand men were seen watching the gates of {} at dusk.", nearestTown(co->holds.front())));
    return planEvent(std::move(e));
}

namespace {

// A werewolf's pelt goes to a Silver Hand camp.
std::string trophyCamp(const World& w, OutfitId sh, Rng& rng) {
    std::vector<std::string> camps;
    for (const auto& c : w.camps())
        if (c.holder == sh) camps.push_back(c.name);
    return camps.empty() ? std::string("a Silver Hand camp") : rng.pick(camps);
}

}  // namespace

void World::resolveSilverHunt(PlannedEvent& e, const EventEnd& end) {
    Outfit* sh = outfit(e.outfit);
    Person* b = e.targets.empty() ? nullptr : person(e.targets.front());
    const std::string& hold = e.place.hold;
    if (!b || !huntable(*b)) {
        e.state = EventState::Cancelled;
        e.outcome = "prey_gone";
        e.summary = "The Silver Hand's quarry was gone before they found him.";
        return;
    }
    enum class R { Killed, Routed, Escaped } res;
    if (end.live) res = end.foiled ? R::Routed : R::Killed;
    else {
        const float roll = rng_.range(0.0f, 1.0f);
        const float kill = std::clamp(H::kBeastKilled + 0.05f * static_cast<float>(static_cast<int>(e.actors.size()) - 3) - 0.05f * static_cast<float>(b->might), 0.2f, 0.8f);
        res = roll < kill ? R::Killed : roll < kill + H::kHuntersRouted ? R::Routed : R::Escaped;
    }
    if (res == R::Killed) {
        if (b->alive) recordDeath(b->id, false, hold);
        if (!b->alive) {
            const std::string camp = trophyCamp(*this, e.outfit, rng_);
            trophies_.push_back({ b->id, b->displayName(), camp, now_ });
            markOf(b->id).trophyAt = camp;
            e.outcome = "killed";
            e.summary = std::format("The Silver Hand caught {} on {} and skinned {}; the pelt hangs at {}.", b->displayName(), e.place.name, b->female ? "her" : "him", camp);
            leaveBody(e, *b, std::format("the body of {}, flayed, silver still in the wounds, on {}", b->displayName(), e.place.name));
            frightenHold(hold, H::kFearBody, std::format("{} found flayed", b->displayName()));
            log(EventKind::Hunt, std::format("The Silver Hand caught {} on {} and took {} pelt to {}.", b->displayName(), e.place.name, his(*b), camp), { b->id },
                e.outfit, b->outfit, hold, end.live);
            if (b->outfit != kNoOutfit && b->outfit != e.outfit) {
                Relation& rel = relation(b->outfit, e.outfit);
                rel.value -= 15;
                rel.grievance += 12;
            }
            return;
        }
        res = R::Escaped;
    }
    if (res == R::Routed) {
        int dead = 0;
        const int want = end.live ? 0 : rng_.range(1, 2);  // live: the game reports its own dead
        for (PersonId a : e.actors) {
            if (dead >= want) break;
            if (Person* h = person(a); h && huntable(*h)) {
                recordDeath(a, false, hold);
                if (!h->alive) {
                    ++dead;
                    leaveBody(e, *h, std::format("the body of a Silver Hand man, torn apart, on {}", e.place.name));
                }
            }
        }
        if (dead) frightenHold(hold, H::kFearBody, "Silver Hand men found torn apart");
        markOf(b->id).beastKills += dead;
    }
    e.outcome = res == R::Routed ? "routed" : "escaped";
    b->memories.push_back({ now_, "hunted by the Silver Hand", 0.7f });
    if (sh && b->outfit != kNoOutfit) relation(b->outfit, sh->id).grievance += 4;
    e.summary = res == R::Routed ? std::format("The Silver Hand went after {} on {} and the beast tore them apart.", b->displayName(), e.place.name)
                                 : std::format("The Silver Hand went after {} on {}, and {} slipped them.", b->displayName(), e.place.name, b->female ? "she" : "he");
    log(EventKind::Hunt, e.summary, { b->id }, e.outfit, b->outfit, hold, end.live && end.playerHelped);
    if (end.live && end.playerHelped) recordRescue(Party::player(), Party::person(b->id), Party::outfit(e.outfit), true, hold, true);
}

void World::resolveSilverRaid(PlannedEvent& e, const EventEnd& end) {
    Person* t = e.targets.empty() ? nullptr : person(e.targets.front());
    const std::string& hold = e.place.hold;
    if (!t || !huntable(*t)) {
        e.state = EventState::Cancelled;
        e.outcome = "prey_gone";
        e.summary = "The Silver Hand's ambush waited for no one.";
        return;
    }
    enum class R { Killed, Beaten, Wounded } res;
    if (end.live) res = end.foiled ? R::Beaten : R::Killed;
    else {
        const float roll = rng_.range(0.0f, 1.0f);
        res = roll < H::kRaidKilled ? R::Killed : roll < H::kRaidKilled + H::kRaidBeaten ? R::Beaten : R::Wounded;
    }
    const Outfit* co = outfit(t->outfit);
    if (res == R::Killed) {
        if (t->alive) recordDeath(t->id, false, hold);
        if (!t->alive) {
            e.outcome = "killed";
            e.summary = std::format("The Silver Hand ambushed {} of {} on {} and left {} dead.", t->displayName(), co ? co->name : "the Companions", e.place.name,
                                    t->female ? "her" : "him");
            leaveBody(e, *t, std::format("the body of {}, a Companion, cut down from ambush on {}", t->displayName(), e.place.name));
            if (isBeast(t->id)) {
                const std::string camp = trophyCamp(*this, e.outfit, rng_);
                trophies_.push_back({ t->id, t->displayName(), camp, now_ });
                markOf(t->id).trophyAt = camp;
            }
            frightenHold(hold, H::kFearBody, std::format("{} killed on the road", t->displayName()));
            log(EventKind::Raid, e.summary, { t->id }, e.outfit, t->outfit, hold, end.live);
            if (t->outfit != kNoOutfit) {
                Relation& rel = relation(t->outfit, e.outfit);
                rel.value -= 12;
                rel.grievance += 10;
            }
            return;
        }
        res = R::Wounded;
    }
    if (res == R::Beaten && !end.live)
        for (PersonId a : e.actors)
            if (Person* h = person(a); h && huntable(*h)) {
                recordDeath(a, false, hold);
                if (!h->alive) leaveBody(e, *h, std::format("the body of a Silver Hand man on {}", e.place.name));
                break;
            }
    t->scars += res == R::Wounded ? 1 : 0;
    t->memories.push_back({ now_, "ambushed by the Silver Hand", 0.6f });
    e.outcome = res == R::Beaten ? "beaten_off" : "wounded";
    e.summary = res == R::Beaten ? std::format("The Silver Hand ambushed {} on {} and were beaten off.", t->displayName(), e.place.name)
                                 : std::format("The Silver Hand ambushed {} on {}; {} got home bleeding.", t->displayName(), e.place.name, t->female ? "she" : "he");
    log(EventKind::Raid, e.summary, { t->id }, e.outfit, t->outfit, hold, end.live && end.playerHelped);
    if (t->outfit != kNoOutfit) relation(t->outfit, e.outfit).grievance += 5;
    if (end.live && end.playerHelped) recordRescue(Party::player(), Party::person(t->id), Party::outfit(e.outfit), true, hold, true);
}

// ---- the Companions --------------------------------------------------------------------------------

bool World::contractEventLive(JobId id) const {
    for (const auto& e : events_)
        if (e.behaviour == "companions_contract" && e.link == id && e.live()) return true;
    return false;
}

std::optional<EventId> World::planContractEvent(JobId contract) {
    auto it = std::ranges::find_if(contracts_, [&](const Contract& c) { return c.id == contract; });
    if (it == contracts_.end() || it->state != JobState::Active) return std::nullopt;
    const Contract& c = *it;
    for (const auto& e : events_)
        if (e.behaviour == "companions_contract" && e.link == contract) return std::nullopt;  // already planned
    const Outfit* w = outfit(c.worker);
    if (!w || !w->present()) return std::nullopt;
    const Outfit* emp = outfit(c.employer);
    PlannedEvent e = huntEvent("companions_contract", c.worker, 0, 0);
    e.link = contract;
    if (c.targetCamp >= 0 && static_cast<std::size_t>(c.targetCamp) < camps_.size()) {
        const Camp& camp = camps_[static_cast<std::size_t>(c.targetCamp)];
        e.place = { camp.name, camp.hold, "", "camp", camp.location, camp.form, "", c.targetCamp };
        e.targetText = std::format("the outlaws at {}", camp.name);
    } else if (const Person* t = person(c.targetPerson)) {
        const std::string hold = t->lastSeenHold.empty() ? t->homeHold : t->lastSeenHold;
        e.place = roadIn(data_.hunts, rng_, hold.empty() ? std::string("Whiterun") : hold);
        e.targets = { t->id };
        e.targetText = t->displayName();
    } else {
        auto l = data_.hunts.lairs.find(c.type);
        if (l == data_.hunts.lairs.end() || l->second.empty()) return std::nullopt;
        std::vector<EventPlace> near;
        for (const auto& p : l->second)
            if (emp && contains(emp->holds, p.hold)) near.push_back(p);
        e.place = rng_.pick(near.empty() ? l->second : near);
        e.targetText = c.type == "giant_hunt" ? std::format("the giant at {}", e.place.name) : std::format("the beasts at {}", e.place.name);
    }
    // By day, before the contract falls due.
    const std::int64_t latestEnd = c.due - H::kContractLeadHours;
    std::int64_t start = dayStart(now_) + kDay + 9;
    std::int64_t endAt = start + 10;
    if (endAt > latestEnd) {
        start = now_ + 1;
        endAt = latestEnd;
    }
    if (endAt - start < 2) return std::nullopt;
    e.start = start;
    e.end = endAt;
    for (PersonId a : c.agents)
        if (const Person* p = person(a); p && p->active()) e.actors.push_back(a);
    if (e.actors.empty()) e.actors = pickActors(c.worker, 2, kNoPerson, {});
    if (e.actors.empty()) return std::nullopt;
    const JobType* t = data_.jobs.type(c.type);
    e.pattern = std::format("{} take the Jarls' coin for {}; they ride out of Jorrvaskr in the morning.", w->name, t ? t->name + "s" : std::string("monster hunts"));
    e.signs.push_back(std::format("{} paid Jorrvaskr to deal with {}.", emp ? emp->name : std::string("Someone"), e.targetText));
    return planEvent(std::move(e));
}

void World::resolveContractEvent(PlannedEvent& e, const EventEnd& end) {
    auto it = std::ranges::find_if(contracts_, [&](const Contract& c) { return c.id == e.link; });
    const Outfit* w = outfit(e.outfit);
    const std::string who = w ? w->name : std::string("the Companions");
    if (it == contracts_.end()) {
        e.state = EventState::Cancelled;
        e.outcome = "no_contract";
        return;
    }
    Contract& c = *it;
    if (c.state == JobState::Active) {
        if (end.live) forceContract_ = end.succeeded && !end.foiled;
        resolveContract(c);
        forceContract_.reset();
    }
    const bool done = c.state == JobState::Done;
    e.outcome = done ? std::string("done") : std::string(toString(c.state));
    if (done) {
        e.summary = std::format("{} dealt with {}.", who, e.targetText);
        if (c.type == "giant_hunt") leaveEvidence(e, "remains", std::format("a giant dead at {}, Companion arrows in its hide and its mammoths scattered", e.place.name));
        else if (c.type == "monster_hunt") leaveEvidence(e, "remains", std::format("a troll and a cave bear dead at {}, skinned for their pelts", e.place.name));
        else if (c.type == "clear_camp") leaveEvidence(e, "burned", std::format("fresh graves and burned bedrolls at {}", e.place.name));
        HuntAlarm& a = alarms_[e.place.hold];
        a.fear = std::max(0.0f, a.fear - 0.1f);
    } else {
        e.summary = std::format("{} went after {} and came back without the job done.", who, e.targetText);
        for (PersonId a : e.actors)
            if (const Person* p = person(a); p && !p->alive && p->deathHour >= e.start)
                leaveBody(e, *p, std::format("the body of {}, a Companion, at {}", p->displayName(), e.place.name));
    }
}

std::optional<EventId> World::planCircleHunt() {
    const Outfit* co = outfitByKey(data_.hunts.companions);
    if (!co || !co->present() || co->holds.empty()) return std::nullopt;
    const std::string hold = co->holds.front();
    auto g = data_.hunts.grounds.find(hold);
    if (g == data_.hunts.grounds.end() || g->second.empty()) return std::nullopt;
    std::vector<PersonId> beasts;
    for (PersonId id : roster(co->id))
        if (isBeast(id) && huntable(people_.at(id))) beasts.push_back(id);  // Kodlak, the lore leader, wants the cure
    if (beasts.empty()) return std::nullopt;
    std::vector<PersonId> pack;
    const int n = std::min(static_cast<int>(beasts.size()), rng_.range(1, 3));
    for (int i = 0; i < n; ++i) {
        const PersonId b = rng_.pick(beasts);
        if (std::ranges::find(pack, b) == pack.end()) pack.push_back(b);
    }
    PlannedEvent e = huntEvent("circle_hunt", co->id, nextFullMoonNight(now_), H::kNightHours);
    e.actors = pack;
    e.place = rng_.pick(g->second);
    e.place.hold = hold;
    e.targetText = "whatever crosses their path";
    e.pattern = std::format("On full-moon nights, wolves bigger than any wolf hunt the plains of {}. Folk say Jorrvaskr's lights go out early those nights.", holdTitle(hold));
    e.signs.push_back(std::format("The Circle were seen leaving {} at dusk with no torches.", nearestTown(hold)));
    return planEvent(std::move(e));
}

void World::resolveCircleHunt(PlannedEvent& e, const EventEnd& end) {
    const std::string& hold = e.place.hold;
    PersonId lead = kNoPerson;
    for (PersonId a : e.actors)
        if (const Person* p = person(a); p && p->active()) {
            lead = lead ? lead : a;
            ++markOf(a).beastHunts;
        }
    if (!lead) {
        e.state = EventState::Cancelled;
        return;
    }
    if (end.live) {
        // The player saw them change, or fought them: they know, and word may get out.
        e.outcome = end.foiled ? "driven_off" : "seen";
        e.summary = std::format("Werewolves hunted {} under the full moons, and you saw them.", e.place.name);
        log(EventKind::Hunt, std::format("You came upon werewolves hunting {} under the full moons.", e.place.name), {}, e.outfit, kNoOutfit, hold, true);
        return;
    }
    const float roll = rng_.range(0.0f, 1.0f);
    float expose = H::kExposeOnGame;
    if (roll < H::kCirclePerson) {
        // An outlaw on the road: the Circle's hunts take the wicked, if anyone.
        std::vector<PersonId> pool;
        for (const auto& [id, p] : people_)
            if (huntable(p) && p.civilized() && outlaw(p.outfit) && (p.lastSeenHold.empty() ? p.homeHold : p.lastSeenHold) == hold) pool.push_back(id);
        std::ranges::sort(pool);
        if (!pool.empty()) {
            Person& v = people_.at(rng_.pick(pool));
            recordDeath(v.id, false, hold);
            if (!v.alive) {
                ++markOf(lead).beastKills;
                expose = H::kExposeOnPerson;
                e.outcome = "person";
                e.summary = std::format("{} was found mauled in {} after the full moon.", v.displayName(), e.place.name);
                leaveBody(e, v, std::format("the body of {}, mauled by something huge, in {}", v.displayName(), e.place.name));
                frightenHold(hold, H::kFearBody, std::format("{} found mauled", v.displayName()));
                log(EventKind::Hunt, std::format("{} was found mauled in {} after the full moon. The guards say wolves.", v.displayName(), e.place.name), { v.id },
                    e.outfit, v.outfit, hold);
            }
        }
    }
    if (e.outcome.empty() && roll < H::kCirclePerson + H::kCircleLivestock) {
        auto f = data_.hunts.farms.find(hold);
        if (f != data_.hunts.farms.end() && !f->second.empty()) {
            const EventPlace& farm = rng_.pick(f->second);
            const std::string what = rng_.pick(data_.hunts.livestock);
            expose = H::kExposeOnLivestock;
            e.outcome = "livestock";
            e.summary = std::format("{} lost {} to something in the night.", farm.name, what);
            Evidence v;
            v.kind = "livestock";
            v.text = std::format("{} torn apart at {}", what, farm.name);
            v.from = now_;
            v.until = now_ + std::int64_t{ H::kEvidenceDays } * kDay;
            e.evidence.push_back(v);
            e.place.name = farm.name;  // the evidence is at the farm
            e.place.form = farm.form;
            e.place.location = farm.location;
            e.place.marker = farm.marker;
            e.place.town = farm.town;
            e.place.kind = "farm";
            frightenHold(hold, H::kFearLivestock, std::format("livestock torn apart at {}", farm.name));
            log(EventKind::Hunt, std::format("{} lost {} to something in the night; folk blame wolves.", farm.name, what), {}, e.outfit, kNoOutfit, hold);
        }
    }
    if (e.outcome.empty()) {
        e.outcome = "game";
        e.summary = std::format("Something brought down an elk in {} under the full moons.", e.place.name);
        leaveEvidence(e, "remains", std::format("an elk torn open in {}, half eaten", e.place.name));
    }
    if (rng_.chance(expose)) exposeBeast(lead, std::format("seen changing on the full moon in {}", e.place.name));
}

// ---- the Forsworn ----------------------------------------------------------------------------------

std::optional<EventId> World::planBriarRite(PersonId dead) {
    const Outfit* fs = outfitByKey(data_.hunts.forsworn);
    Person* d = person(dead);
    if (!fs || !fs->present() || !d || d->alive || d->outfit != fs->id) return std::nullopt;
    if (!fs->loreLeader.empty() && d->first == fs->loreLeader) return std::nullopt;  // Madanach belongs to the game's story
    if (const HuntMark* m = huntMark(dead); m && (m->briarheart || m->riteFoiled)) return std::nullopt;
    if (d->deathHour >= 0 && now_ - d->deathHour > std::int64_t{ H::kRiteWindowDays } * kDay) return std::nullopt;
    // A coven camp the Forsworn hold.
    int camp = -1;
    for (std::size_t i = 0; i < camps_.size(); ++i)
        if (camps_[i].holder == fs->id && contains(data_.hunts.covens, camps_[i].name)) { camp = static_cast<int>(i); break; }
    if (camp < 0)
        for (std::size_t i = 0; i < camps_.size(); ++i)
            if (camps_[i].holder == fs->id) { camp = static_cast<int>(i); break; }
    if (camp < 0) return std::nullopt;
    const Camp& c = camps_[static_cast<std::size_t>(camp)];
    std::int64_t start = nextNewMoonNight(now_);
    if (start - now_ > 8 * kDay) start = dayStart(now_) + std::int64_t{ rng_.range(2, 4) } * kDay + 22;
    auto actors = pickActors(fs->id, rng_.range(2, 3), kNoPerson, {});
    if (actors.empty()) return std::nullopt;
    PlannedEvent e = huntEvent("briar_rite", fs->id, start, 6);
    e.actors = std::move(actors);
    e.link = dead;
    e.targetText = d->displayName();
    e.place = { c.name, c.hold, "", "camp", c.location, c.form, "", camp };
    e.pattern = "Hagravens keep covens in the Reach's redoubts; on moonless nights they put briar hearts into the Forsworn dead.";
    e.signs.push_back(std::format("{}'s body was carried off from where {} fell. The Forsworn don't leave their dead.", d->displayName(), d->female ? "she" : "he"));
    e.signs.push_back(std::format("A hagraven was seen flying toward {} at dusk.", c.name));
    lastRite_ = now_;
    markOf(dead).riteWeighed = true;
    return planEvent(std::move(e));
}

void World::raiseBriarheart(Person& p, const EventPlace& where) {
    const Outfit* fs = outfit(p.outfit);
    const int died = p.deathHour >= 0 ? dateOf(p.deathHour).year : dateOf(now_).year;
    p.alive = true;
    p.deathHour = -1;
    p.presumedDead = false;
    p.restUntil = now_ + 2 * kDay;
    if (p.epithet.empty()) p.epithet = "Briarheart";
    p.might = std::min(5, p.might + 2);
    p.scars += 1;
    if (p.tier == Tier::Leader && fs && fs->leader != p.id) p.tier = Tier::Captain;  // a war chief now, under whoever leads
    if (p.tier == Tier::None || p.tier == Tier::Soldier) p.tier = Tier::Lieutenant;
    p.story.push_back({ dateOf(now_).year, std::format("Died in 4E {} and was raised at {} by a hagraven, a briar heart where {} own had been.", died, where.name, his(p)) });
    p.memories.push_back({ now_, "raised with a briar heart", 1.0f });
    HuntMark& m = markOf(p.id);
    m.briarheart = true;
    m.raisedAt = now_;
    m.raisedAtPlace = where.name;
    // The grudge and hate he died with come back with him, untouched.
}

void World::resolveBriarRite(PlannedEvent& e, const EventEnd& end) {
    Person* d = person(static_cast<PersonId>(e.link));
    if (!d || d->alive) {
        e.state = EventState::Cancelled;
        e.outcome = "no_body";
        return;
    }
    const bool works = end.live ? (end.succeeded && !end.foiled) : rng_.chance(H::kRiteWorks);
    if (!works) {
        markOf(d->id).riteFoiled = true;
        e.outcome = end.live ? "broken" : "failed";
        e.summary = end.live ? std::format("You broke up the hagravens' rite at {}; {} stays dead.", e.place.name, d->displayName())
                             : std::format("The hagravens' rite at {} failed: the briar heart would not take in {}.", e.place.name, d->displayName());
        if (end.live) log(EventKind::Raised, e.summary, { d->id }, e.outfit, kNoOutfit, e.place.hold, true);
        else leaveEvidence(e, "rite", std::format("a circle of bones and blood at {}, and a body left in it to rot", e.place.name), d->id);
        if (end.live) e.state = EventState::Foiled;
        return;
    }
    raiseBriarheart(*d, e.place);
    e.outcome = "raised";
    e.summary = std::format("{} walks again: a hagraven put a briar heart in {} chest at {}.", d->displayName(), his(*d), e.place.name);
    leaveEvidence(e, "rite", std::format("a circle of bones, blood and briar at {}, and an empty bier", e.place.name));
    frightenHold(e.place.hold, H::kFearRaised, std::format("{} seen walking again", d->displayName()));
    log(EventKind::Raised, std::format("{} walks again: a hagraven put a briar heart in {} chest at {}.", d->displayName(), his(*d), e.place.name), { d->id },
        e.outfit, kNoOutfit, e.place.hold, end.live);
}

std::optional<EventId> World::planForswornRaid(int target) {
    const Outfit* fs = outfitByKey(data_.hunts.forsworn);
    const auto& targets = data_.hunts.raidTargets;
    if (!fs || !fs->present() || targets.empty()) return std::nullopt;
    if (target < 0 || static_cast<std::size_t>(target) >= targets.size()) target = rng_.range(0, static_cast<int>(targets.size()) - 1);
    // A Briarheart leads if there is one.
    PersonId lead = kNoPerson;
    for (PersonId id : roster(fs->id))
        if (const HuntMark* m = huntMark(id); m && m->briarheart) { lead = id; break; }
    auto actors = pickActors(fs->id, rng_.range(4, 6), lead, {});
    if (actors.empty()) return std::nullopt;
    const bool dawn = rng_.chance(0.5f);
    const std::int64_t start = dayStart(now_) + std::int64_t{ rng_.range(1, 3) } * kDay + (dawn ? 4 : 19);
    PlannedEvent e = huntEvent("forsworn_raid", fs->id, start, 4);
    e.actors = std::move(actors);
    e.place = targets[static_cast<std::size_t>(target)];
    e.targetText = e.place.kind == "mine" ? std::format("the miners of {}", e.place.name) : std::format("the folk of {}", e.place.name);
    e.pattern = "The Forsworn come down on Karthwasten and the Reach's mines at dusk and at dawn, for ore, food and Nord blood.";
    e.signs.push_back(std::format("Forsworn signs, bones and feathers, were found tied to a post near {}.", e.place.name));
    if (lead) e.signs.push_back(std::format("{} has been seen in the hills above {}. The Briarheart is leading them now.", people_.at(lead).displayName(), e.place.name));
    return planEvent(std::move(e));
}

void World::resolveForswornRaid(PlannedEvent& e, const EventEnd& end) {
    Outfit* fs = outfit(e.outfit);
    Outfit* reach = outfitByKey("hold_reach");
    const std::string& hold = e.place.hold;
    HuntAlarm& alarm = alarms_[hold];
    const bool guards = alarm.guardsUntil > now_;
    const bool briarLed = std::ranges::any_of(e.actors, [&](PersonId a) { const HuntMark* m = huntMark(a); const Person* p = person(a); return m && m->briarheart && p && p->active(); });
    bool repelled;
    if (end.live) repelled = end.foiled;
    else repelled = rng_.chance(std::clamp(H::kRaidRepelled + (guards ? H::kGuardsBonus : 0.0f) - (briarLed ? 0.1f : 0.0f), 0.1f, 0.85f));
    if (repelled) {
        int dead = 0;
        const int want = end.live ? 0 : rng_.range(1, 2);
        for (auto it = e.actors.rbegin(); it != e.actors.rend() && dead < want; ++it)
            if (Person* h = person(*it); h && huntable(*h) && h->tier == Tier::Soldier) {
                recordDeath(*it, false, hold);
                if (!h->alive) {
                    ++dead;
                    leaveBody(e, *h, std::format("the body of a Forsworn raider at {}", e.place.name));
                }
            }
        e.outcome = "repelled";
        e.summary = std::format("The Forsworn came down on {} and were driven back{}.", e.place.name, guards ? " by the watchmen on the doors" : "");
        frightenHold(hold, H::kFearRaid * 0.5f, std::format("a Forsworn raid on {}", e.place.name));
        log(EventKind::Raid, e.summary, {}, e.outfit, reach ? reach->id : kNoOutfit, hold, end.live);
        alarm.guardsUntil = std::max(alarm.guardsUntil, now_ + std::int64_t{ H::kGuardsDays } * kDay);
        return;
    }
    // The raid goes in.
    const int victims = rng_.range(1, 3);
    for (int i = 0; i < victims; ++i) {
        Evidence v;
        v.kind = "body";
        v.text = std::format("{} dead at {}, a Forsworn arrow in the back", rng_.pick(data_.hunts.raidVictims), e.place.name);
        v.race = rng_.chance(0.5f) ? Race::Nord : Race::Breton;
        v.female = rng_.chance(0.3f);
        v.from = now_;
        v.until = now_ + std::int64_t{ H::kEvidenceDays } * kDay;
        e.evidence.push_back(v);
    }
    if (reach && rng_.chance(0.4f)) {  // one of the hold's guard, named
        std::vector<PersonId> pool;
        for (PersonId id : roster(reach->id))
            if (huntable(people_.at(id)) && people_.at(id).tier == Tier::Soldier) pool.push_back(id);
        if (!pool.empty()) {
            Person& g = people_.at(rng_.pick(pool));
            recordDeath(g.id, false, hold);
            if (!g.alive) leaveBody(e, g, std::format("the body of {}, a Reach guard, at {}", g.displayName(), e.place.name));
        }
    }
    const int loot = rng_.range(50, 150);
    if (reach) {
        reach->money = std::max(0, reach->money - loot);
        reach->supplies = std::max(0, reach->supplies - 3);
        Relation& rel = relation(reach->id, e.outfit);
        rel.grievance += 6;
        rel.value -= 4;
    }
    if (fs) {
        fs->money += loot / 2;
        fs->supplies = std::min(100, fs->supplies + 5);
    }
    e.outcome = "raided";
    e.summary = std::format("The Forsworn raided {}: {} dead, the ore and stores carried off{}.", e.place.name, victims, briarLed ? ", a Briarheart at their head" : "");
    leaveEvidence(e, "burned", std::format("{} burned, the ore carts tipped and emptied", e.place.kind == "mine" ? "the miners' shacks" : "a longhouse and the stores"));
    frightenHold(hold, H::kFearRaid, std::format("the Forsworn raid on {}", e.place.name));
    alarm.guardsUntil = std::max(alarm.guardsUntil, now_ + std::int64_t{ H::kGuardsDays } * kDay);  // the Jarl puts guards on the doors
    log(EventKind::Raid, e.summary, {}, e.outfit, reach ? reach->id : kNoOutfit, hold, end.live);
}

// ---- registering the behaviours ------------------------------------------------------------------

void World::registerHunts() {
    setEventResolver("great_hunt", [](World& w, PlannedEvent& e, const EventEnd& x) { w.resolveGreatHunt(e, x); });
    setEventResolver("hunt_omen", [](World& w, PlannedEvent& e, const EventEnd& x) { w.resolveOmen(e, x); });
    setEventResolver("silver_hand_hunt", [](World& w, PlannedEvent& e, const EventEnd& x) { w.resolveSilverHunt(e, x); });
    setEventResolver("silver_hand_raid", [](World& w, PlannedEvent& e, const EventEnd& x) { w.resolveSilverRaid(e, x); });
    setEventResolver("companions_contract", [](World& w, PlannedEvent& e, const EventEnd& x) { w.resolveContractEvent(e, x); });
    setEventResolver("circle_hunt", [](World& w, PlannedEvent& e, const EventEnd& x) { w.resolveCircleHunt(e, x); });
    setEventResolver("briar_rite", [](World& w, PlannedEvent& e, const EventEnd& x) { w.resolveBriarRite(e, x); });
    setEventResolver("forsworn_raid", [](World& w, PlannedEvent& e, const EventEnd& x) { w.resolveForswornRaid(e, x); });

    // Who else a live scene puts in front of the player: the beasts in their beast form, the coven's hagraven and the
    // body on its altar, a Briarheart's heart.
    auto beastForm = [](const World& w, const PlannedEvent&, EventScene& s) {
        for (auto& a : s.actors)
            if (a.side == 0 && w.isBeast(a.person) && !w.data().hunts.werewolfBase.empty()) {
                a.base = w.data().hunts.werewolfBase;
                if (const Person* p = w.person(a.person)) a.name = p->displayName();
            }
    };
    setEventStager("great_hunt", beastForm);
    setEventStager("hunt_omen", [beastForm](const World& w, const PlannedEvent& e, EventScene& s) {
        beastForm(w, e, s);
        for (std::size_t i = 0; i < 2 && !w.data().hunts.livestockBases.empty(); ++i)
            s.actors.push_back({ kNoPerson, 1, w.data().hunts.livestockBases[i % w.data().hunts.livestockBases.size()] });
        s.text = std::format("Something is at the livestock at {}.", e.place.name);
    });
    setEventStager("circle_hunt", [beastForm](const World& w, const PlannedEvent& e, EventScene& s) {
        beastForm(w, e, s);
        s.text = "Howls, close, and too deep for wolves.";
    });
    setEventStager("briar_rite", [](const World& w, const PlannedEvent& e, EventScene& s) {
        if (!w.data().hunts.hagravenBase.empty()) s.actors.push_back({ kNoPerson, 0, w.data().hunts.hagravenBase, "Hagraven" });
        EventActor body{ static_cast<PersonId>(e.link), 2 };
        body.corpse = true;
        s.actors.push_back(body);
        s.text = std::format("Chanting at {}: a hagraven bends over a body.", e.place.name);
    });
    auto briarLead = [](const World& w, const PlannedEvent&, EventScene& s) {
        for (auto& a : s.actors)
            if (const HuntMark* m = w.huntMark(a.person); m && m->briarheart) a.ability = w.data().hunts.briarAbility;
    };
    setEventStager("forsworn_raid", [briarLead](const World& w, const PlannedEvent& e, EventScene& s) {
        briarLead(w, e, s);
        s.text = std::format("Forsworn war cries from the hills above {}!", e.place.name);
    });
    setEventStager("silver_hand_hunt", [](const World&, const PlannedEvent& e, EventScene& s) {
        s.text = std::format("Silver blades in the dark: the Silver Hand have found {}.", e.targetText);
    });
    setEventStager("silver_hand_raid", [](const World&, const PlannedEvent& e, EventScene& s) {
        s.text = std::format("An ambush on {}: the Silver Hand!", e.place.name);
    });
}

// ---- views, rumours, saves --------------------------------------------------------------------------

HuntView World::huntView(PersonId id) const {
    HuntView v;
    const HuntMark* m = huntMark(id);
    if (!m) return v;
    v.beast = m->beast;
    v.exposed = m->exposed;
    v.briarheart = m->briarheart;
    v.hunted = m->hunted;
    if (m->beast) v.facts.push_back(std::format("carries the beast blood ({})", m->blood));
    if (m->exposed) v.facts.push_back(std::format("known to the Silver Hand: {}", m->exposedHow));
    if (m->beastHunts) v.facts.push_back(std::format("has hunted in beast form on {} full moon{}", m->beastHunts, m->beastHunts == 1 ? "" : "s"));
    if (m->beastKills) v.facts.push_back(std::format("has taken {} {} in beast form", m->beastKills, m->beastKills == 1 ? "life" : "lives"));
    if (m->hunted) v.facts.push_back("was the prey of a Great Hunt");
    if (m->briarheart) v.facts.push_back(std::format("raised with a briar heart at {} ({})", m->raisedAtPlace, formatDate(m->raisedAt)));
    if (m->riteFoiled) v.facts.push_back("a hagraven's rite to raise him failed");
    const Person* p = person(id);
    if (!m->trophyAt.empty()) v.facts.push_back(std::format("{} pelt hangs at {}", p && p->female ? "her" : "his", m->trophyAt));
    return v;
}

// What folk say ahead of a planned event in this hold (its signs), or of what an outfit always does (a pattern from one
// lately finished). Picked by the day and the hold, never with the world's dice, so asking changes nothing.
std::optional<std::string> World::eventRumour(const std::string& hold) const {
    std::vector<std::string> said;
    for (const PlannedEvent* e : upcomingEvents(hold, 72))
        for (const auto& s : e->signs) said.push_back(s);
    if (said.empty())
        for (const auto& e : events_)
            if (finished(e.state) && e.place.hold == hold && now_ - e.end < 30 * kDay && !e.pattern.empty() && e.state != EventState::Cancelled) said.push_back(e.pattern);
    if (said.empty()) return std::nullopt;
    std::size_t h = static_cast<std::size_t>(now_ / kDay);
    for (char c : hold) h = h * 31 + static_cast<unsigned char>(c);
    return said[h % said.size()];
}

void World::huntsToJson(json& root) const {
    json marks = json::array();
    for (const auto& [id, m] : huntMarks_) {
        if (!m.any() && !m.riteWeighed) continue;
        marks.push_back({ { "id", id }, { "beast", m.beast }, { "blood", m.blood }, { "since", m.bloodSince }, { "exp", m.exposed }, { "expAt", m.exposedAt },
                          { "expHow", m.exposedHow }, { "bh", m.beastHunts }, { "bk", m.beastKills }, { "briar", m.briarheart }, { "raisedAt", m.raisedAt },
                          { "raisedPlace", m.raisedAtPlace }, { "foiled", m.riteFoiled }, { "weighed", m.riteWeighed }, { "hunted", m.hunted },
                          { "trophy", m.trophyAt } });
    }
    json alarms = json::array();
    for (const auto& [hold, a] : alarms_) alarms.push_back({ { "hold", hold }, { "fear", a.fear }, { "guards", a.guardsUntil }, { "why", a.why } });
    json trophies = json::array();
    for (const auto& t : trophies_) trophies.push_back({ { "who", t.who }, { "name", t.name }, { "camp", t.camp }, { "h", t.hour } });
    root["hunts"] = { { "seeded", beastBloodSeeded_ }, { "lastRite", lastRite_ }, { "marks", marks }, { "alarms", alarms }, { "trophies", trophies } };
}

void World::huntsFromJson(const json& root) {
    auto it = root.find("hunts");
    if (it == root.end()) return;  // a save from before the hunts: the blood is seeded on the next day
    beastBloodSeeded_ = it->value("seeded", false);
    lastRite_ = it->value("lastRite", std::int64_t{ -100000 });
    for (const auto& j : it->value("marks", json::array())) {
        HuntMark m;
        m.beast = j.value("beast", false);
        m.blood = j.value("blood", "");
        m.bloodSince = j.value("since", std::int64_t{ 0 });
        m.exposed = j.value("exp", false);
        m.exposedAt = j.value("expAt", std::int64_t{ 0 });
        m.exposedHow = j.value("expHow", "");
        m.beastHunts = j.value("bh", 0);
        m.beastKills = j.value("bk", 0);
        m.briarheart = j.value("briar", false);
        m.raisedAt = j.value("raisedAt", std::int64_t{ 0 });
        m.raisedAtPlace = j.value("raisedPlace", "");
        m.riteFoiled = j.value("foiled", false);
        m.riteWeighed = j.value("weighed", false);
        m.hunted = j.value("hunted", false);
        m.trophyAt = j.value("trophy", "");
        huntMarks_[j.value("id", kNoPerson)] = std::move(m);
    }
    for (const auto& j : it->value("alarms", json::array()))
        alarms_[j.value("hold", "")] = { j.value("fear", 0.0f), j.value("guards", std::int64_t{ 0 }), j.value("why", "") };
    for (const auto& j : it->value("trophies", json::array()))
        trophies_.push_back({ j.value("who", kNoPerson), j.value("name", ""), j.value("camp", ""), j.value("h", std::int64_t{ 0 }) });
}

}  // namespace gb
