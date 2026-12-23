// Hunts and beasts (gb/hunts.h) on the shared planned events (gb/planned.h, world_planned.cpp):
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

bool finished(PlannedState s) { return s == PlannedState::Done || s == PlannedState::Foiled || s == PlannedState::Void; }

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
        } else if (data_.hunts.circleBlood && o->key == data_.hunts.companions &&
                   (p.tier == Tier::Captain || (p.tier == Tier::Lieutenant && !p.lore)))  // Athis, Njada, Ria, Torvar: not of the Circle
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

void World::leaveEvidence(PlannedEvent& e, EvidenceKind kind, std::string text, PersonId who) {
    Evidence v;
    v.event = e.id;
    v.kind = kind;
    v.spot = e.spot;
    v.text = std::move(text);
    v.person = who;
    if (const Person* p = person(who)) {
        v.race = p->race;
        v.female = p->female;
        v.gameBase = p->gameBase;
    }
    v.from = now_;
    v.until = now_ + std::int64_t{ H::kEvidenceDays } * kDay;
    leaveEvidence(std::move(v));
}

void World::leaveBody(PlannedEvent& e, const Person& p, const std::string& text) { leaveEvidence(e, EvidenceKind::Body, text, p.id); }

bool World::eventPlanned(const std::string& behaviour, OutfitId o, std::int64_t after) const {
    for (const auto& e : planned_)
        if (e.kind == behaviour && (o == kNoOutfit || e.outfit == o) && !finished(e.state) && e.until > after) return true;
    return false;
}

// The shared model keeps one `target`: the first of the marks.
PlannedId World::planHunt(PlannedEvent e) {
    if (!e.targets.empty()) e.target = e.targets.front();
    return planEvent(std::move(e)).id;
}

PlannedEvent World::huntEvent(const std::string& behaviour, OutfitId o, std::int64_t start, int hours) const {
    PlannedEvent e;
    e.kind = behaviour;
    e.outfit = o;
    e.from = start;
    e.until = start + hours;
    return e;
}

std::vector<PersonId> World::pickActors(OutfitId o, int count, PersonId lead, const std::vector<PersonId>& exclude) const {
    std::vector<PersonId> out;
    auto busy = [&](PersonId id) {
        if (std::ranges::find(exclude, id) != exclude.end()) return true;
        for (const auto& e : planned_)  // already out on another planned event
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
        for (const auto& e : planned_) planned += !finished(e.state) && e.outfit == sh->id;
        if (planned < H::kSilverMaxPlanned) {
            std::vector<PersonId> known;
            for (const auto& [id, m] : huntMarks_) {
                if (!m.beast || !m.exposed) continue;
                const Person* p = person(id);
                if (!p || !huntable(*p) || p->outfit == sh->id) continue;
                if ((p->lastSeenHold.empty() ? p->homeHold : p->lastSeenHold) == "Solstheim") continue;  // over the sea
                bool targeted = false;
                for (const auto& e : planned_) targeted |= !finished(e.state) && std::ranges::find(e.targets, id) != e.targets.end();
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
            for (PersonId id : sortedIds(people_)) {  // id order: a loaded world walks it the same (world.h)
                const auto& p = people_.at(id);
                if (p.outfit == fs->id && !p.alive && !p.headless && p.deathHour >= 0 && now_ - p.deathHour <= std::int64_t{ H::kRiteWindowDays } * kDay) dead.push_back(id);
            }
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

std::optional<PlannedId> World::planGreatHunt(OutfitId hunters, PersonId prey, bool player) {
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
    e.spot = rng_.pick(g->second);
    e.spot.hold = hold;
    if (player) {
        e.targetsPlayer = true;
        e.targetWho = "you";
        e.spot = Spot{ SpotKind::Field, std::format("wherever you walk in {} that night", holdTitle(hold)), hold, "", "", "" };
    } else {
        e.targets = { prey };
        e.targetWho = people_.at(prey).displayName();
    }
    e.pattern = std::format("{} hold a Great Hunt in {} on the nights Masser and Secunda are full.", o->name, holdTitle(hold));
    const std::string town = nearestTown(hold);
    e.signs.push_back(std::format("Wolves have been howling at noon near {}. The Great Hunt is coming.", town));
    e.signs.push_back(std::format("Strangers in hides were buying rope and salt in {}, and asking who is the strongest fighter about.", town));
    const PlannedId id = planHunt(std::move(e));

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
            om.spot = rng_.pick(f->second);
            om.spot.hold = hold;
            om.targetWho = rng_.pick(data_.hunts.livestock);
            om.link = id;
            om.pattern = std::format("Before {}'s Great Hunt, something tears the livestock apart at the farms of {}.", o->name, holdTitle(hold));
            om.signs.push_back(std::format("Dogs at {} won't go out after dark.", om.spot.name));
            planHunt(std::move(om));
        }
    }
    return id;
}

void World::resolveOmen(PlannedEvent& e, const HuntEnd& end) {
    const Outfit* o = outfit(e.outfit);
    if (end.live && end.foiled) {
        e.tag = "driven_off";
        e.outcome = std::format("Something was driven off from the pens at {} before it could feed.", e.spot.name);
        log(EventKind::Hunt, std::format("You drove a beast off from the livestock at {}.", e.spot.name), {}, e.outfit, kNoOutfit, e.spot.hold, true);
        return;
    }
    e.tag = "livestock";
    const std::string what = e.targetWho.empty() ? std::string("a goat") : e.targetWho;
    e.outcome = std::format("At {}, {} were found torn apart at dawn.", e.spot.name, what);
    leaveEvidence(e, EvidenceKind::Carcass, std::format("{} torn apart in the pens at {}, and tracks too big for any wolf", what, e.spot.name));
    frightenHold(e.spot.hold, H::kFearLivestock, std::format("livestock torn apart at {}", e.spot.name));
    log(EventKind::Hunt, std::format("At {}, {} were found torn apart at dawn; folk blame wolves, but the tracks are too big.", e.spot.name, what), {},
        e.outfit, kNoOutfit, e.spot.hold);
    if (PlannedEvent* hunt = plannedEvent(e.link); hunt && !finished(hunt->state))
        hunt->signs.push_back(std::format("{} lost {} to something in the night. {} hunt is close.", e.spot.name, what, o ? o->name : std::string("Hircine's")));
}

void World::resolveGreatHunt(PlannedEvent& e, const HuntEnd& end) {
    Outfit* o = outfit(e.outfit);
    const std::string who = o ? o->name : std::string("Hircine's hunters");
    const std::string& hold = e.spot.hold;
    if (e.targetsPlayer) {
        if (end.live) {
            e.tag = end.foiled ? "player_won" : "player_hunted";
            e.outcome = end.foiled ? std::format("You were the prey of {}'s Great Hunt, and the hunters fell or fled.", who)
                                   : std::format("You were the prey of {}'s Great Hunt.", who);
            log(EventKind::Hunt, std::format("{} chose you as the prey of their Great Hunt in {}{}.", who, holdTitle(hold), end.foiled ? ", and you turned the hunt on them" : ""),
                {}, e.outfit, kNoOutfit, hold, true);
            if (o && end.foiled) o->playerHeat = std::min(100.0f, o->playerHeat + 10);
        } else {
            e.tag = "no_scent";
            e.outcome = std::format("{} hunted the woods of {} for you under the full moons and found no scent.", who, holdTitle(hold));
            leaveEvidence(e, EvidenceKind::Trail, std::format("a hunters' fire still warm in {}, and a fresh hide stretched for a trophy that never came", holdTitle(hold)));
            log(EventKind::Hunt, std::format("{} hunted {} for you under the full moons and found no scent. They will try again.", who, holdTitle(hold)), {},
                e.outfit, kNoOutfit, hold);
        }
        return;
    }
    Person* prey = e.targets.empty() ? nullptr : person(e.targets.front());
    if (!prey || !huntable(*prey)) {
        e.state = PlannedState::Void;
        e.tag = "prey_gone";
        e.outcome = std::format("{} lost their prey before the full moons rose.", who);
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
            e.tag = "killed";
            e.outcome = std::format("{} ran down {} in {} under the full moons.", who, prey->displayName(), e.spot.name);
            leaveBody(e, *prey, std::format("the body of {}, torn open by claws, in {}", prey->displayName(), e.spot.name));
            leaveEvidence(e, EvidenceKind::Trail, std::format("great paw prints in a ring around the place {} fell", prey->displayName()));
            frightenHold(hold, H::kFearBody, std::format("{} found torn apart", prey->displayName()));
            log(EventKind::Hunt, std::format("{} ran down {} in {} under the full moons. Hircine has his trophy.", who, prey->displayName(), e.spot.name),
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
                if (!h->alive) leaveBody(e, *h, std::format("the body of a hunter in hides, cut down in {}", e.spot.name));
                break;
            }
    e.tag = res == R::FoughtBack ? "fought_back" : "escaped";
    prey->scars += 1;
    prey->memories.push_back({ now_, std::format("hunted by {} under the full moons", who), 0.8f });
    prey->story.push_back({ dateOf(now_).year, std::format("Was the prey of {}'s Great Hunt in {} and lived{}.", who, holdTitle(hold),
                                                           res == R::FoughtBack ? ", leaving a hunter dead" : "") });
    e.outcome = std::format("{} hunted {} in {} under the full moons; {} got away{}.", who, prey->displayName(), e.spot.name, prey->female ? "she" : "he",
                            res == R::FoughtBack ? " and left a hunter dead" : ", bleeding");
    leaveEvidence(e, EvidenceKind::Trail, std::format("a blood trail through {} and the marks of a long chase", e.spot.name));
    log(EventKind::Hunt, std::format("{} was the prey of {}'s Great Hunt in {} and lived to tell of it{}.", prey->displayName(), who, holdTitle(hold),
                                     res == R::FoughtBack ? ", leaving a hunter dead" : ""),
        { prey->id }, e.outfit, prey->outfit, hold, end.live && end.playerHelped);
    if (end.live && end.playerHelped) recordRescue(Party::player(), Party::person(prey->id), Party::outfit(e.outfit), true, hold, true);
    const bool beasts = std::ranges::any_of(e.actors, [&](PersonId a) { return isBeast(a); });
    if (beasts && rng_.chance(H::kBittenChance)) giveBeastBlood(prey->id, std::format("a bite on the night of {}'s Great Hunt", who));
}

// ---- the Silver Hand -----------------------------------------------------------------------------

namespace {

Spot roadIn(const HuntsData& d, Rng& rng, const std::string& hold) {
    if (auto r = d.roads.find(hold); r != d.roads.end() && !r->second.empty()) {
        Spot p = rng.pick(r->second);
        p.hold = hold;
        return p;
    }
    return Spot{ SpotKind::Road, std::format("the road through {}", holdTitle(hold)), hold, "", "", "" };
}

}  // namespace

std::optional<PlannedId> World::planSilverHunt(PersonId beast) {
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
    e.targetWho = b->displayName();
    e.spot = roadIn(data_.hunts, rng_, hold);
    e.pattern = "The Silver Hand ride out by night after werewolves they know by name, and nail the pelts up in their camps.";
    e.signs.push_back(std::format("Men with silver blades were asking after {} in {}.", b->displayName(), nearestTown(hold)));
    return planHunt(std::move(e));
}

std::optional<PlannedId> World::planSilverRaid() {
    const Outfit* sh = outfitByKey(data_.hunts.silverHand);
    const Outfit* co = outfitByKey(data_.hunts.companions);
    if (!sh || !sh->present() || !co || !co->present() || co->holds.empty()) return std::nullopt;
    std::vector<PersonId> pool;
    std::vector<float> weights;
    for (PersonId id : roster(co->id)) {
        const Person& p = people_.at(id);
        if (!huntable(p)) continue;
        bool targeted = false;
        for (const auto& e : planned_) targeted |= !finished(e.state) && std::ranges::find(e.targets, id) != e.targets.end();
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
    e.targetWho = people_.at(target).displayName();
    e.spot = roadIn(data_.hunts, rng_, co->holds.front());
    e.pattern = std::format("The Silver Hand lie in wait for the Companions' people on the roads of {} after dark.", holdTitle(co->holds.front()));
    e.signs.push_back(std::format("Silver Hand men were seen watching the gates of {} at dusk.", nearestTown(co->holds.front())));
    return planHunt(std::move(e));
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

void World::resolveSilverHunt(PlannedEvent& e, const HuntEnd& end) {
    Outfit* sh = outfit(e.outfit);
    Person* b = e.targets.empty() ? nullptr : person(e.targets.front());
    const std::string& hold = e.spot.hold;
    if (!b || !huntable(*b)) {
        e.state = PlannedState::Void;
        e.tag = "prey_gone";
        e.outcome = "The Silver Hand's quarry was gone before they found him.";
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
            e.tag = "killed";
            e.outcome = std::format("The Silver Hand caught {} on {} and skinned {}; the pelt hangs at {}.", b->displayName(), e.spot.name, b->female ? "her" : "him", camp);
            leaveBody(e, *b, std::format("the body of {}, flayed, silver still in the wounds, on {}", b->displayName(), e.spot.name));
            frightenHold(hold, H::kFearBody, std::format("{} found flayed", b->displayName()));
            log(EventKind::Hunt, std::format("The Silver Hand caught {} on {} and took {} pelt to {}.", b->displayName(), e.spot.name, his(*b), camp), { b->id },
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
                    leaveBody(e, *h, std::format("the body of a Silver Hand man, torn apart, on {}", e.spot.name));
                }
            }
        }
        if (dead) frightenHold(hold, H::kFearBody, "Silver Hand men found torn apart");
        markOf(b->id).beastKills += dead;
    }
    e.tag = res == R::Routed ? "routed" : "escaped";
    b->memories.push_back({ now_, "hunted by the Silver Hand", 0.7f });
    if (sh && b->outfit != kNoOutfit) relation(b->outfit, sh->id).grievance += 4;
    e.outcome = res == R::Routed ? std::format("The Silver Hand went after {} on {} and the beast tore them apart.", b->displayName(), e.spot.name)
                                 : std::format("The Silver Hand went after {} on {}, and {} slipped them.", b->displayName(), e.spot.name, b->female ? "she" : "he");
    log(EventKind::Hunt, e.outcome, { b->id }, e.outfit, b->outfit, hold, end.live && end.playerHelped);
    if (end.live && end.playerHelped) recordRescue(Party::player(), Party::person(b->id), Party::outfit(e.outfit), true, hold, true);
}

void World::resolveSilverRaid(PlannedEvent& e, const HuntEnd& end) {
    Person* t = e.targets.empty() ? nullptr : person(e.targets.front());
    const std::string& hold = e.spot.hold;
    if (!t || !huntable(*t)) {
        e.state = PlannedState::Void;
        e.tag = "prey_gone";
        e.outcome = "The Silver Hand's ambush waited for no one.";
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
            e.tag = "killed";
            e.outcome = std::format("The Silver Hand ambushed {} of {} on {} and left {} dead.", t->displayName(), co ? co->name : "the Companions", e.spot.name,
                                    t->female ? "her" : "him");
            leaveBody(e, *t, std::format("the body of {}, a Companion, cut down from ambush on {}", t->displayName(), e.spot.name));
            if (isBeast(t->id)) {
                const std::string camp = trophyCamp(*this, e.outfit, rng_);
                trophies_.push_back({ t->id, t->displayName(), camp, now_ });
                markOf(t->id).trophyAt = camp;
            }
            frightenHold(hold, H::kFearBody, std::format("{} killed on the road", t->displayName()));
            log(EventKind::Raid, e.outcome, { t->id }, e.outfit, t->outfit, hold, end.live);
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
                if (!h->alive) leaveBody(e, *h, std::format("the body of a Silver Hand man on {}", e.spot.name));
                break;
            }
    t->scars += res == R::Wounded ? 1 : 0;
    t->memories.push_back({ now_, "ambushed by the Silver Hand", 0.6f });
    e.tag = res == R::Beaten ? "beaten_off" : "wounded";
    e.outcome = res == R::Beaten ? std::format("The Silver Hand ambushed {} on {} and were beaten off.", t->displayName(), e.spot.name)
                                 : std::format("The Silver Hand ambushed {} on {}; {} got home bleeding.", t->displayName(), e.spot.name, t->female ? "she" : "he");
    log(EventKind::Raid, e.outcome, { t->id }, e.outfit, t->outfit, hold, end.live && end.playerHelped);
    if (t->outfit != kNoOutfit) relation(t->outfit, e.outfit).grievance += 5;
    if (end.live && end.playerHelped) recordRescue(Party::player(), Party::person(t->id), Party::outfit(e.outfit), true, hold, true);
}

// ---- the Companions --------------------------------------------------------------------------------

bool World::contractEventLive(JobId id) const {
    for (const auto& e : planned_)
        if (e.kind == "companions_contract" && e.contract == id && e.state == PlannedState::Live) return true;
    return false;
}

std::optional<PlannedId> World::planContractEvent(JobId contract) {
    auto it = std::ranges::find_if(contracts_, [&](const Contract& c) { return c.id == contract; });
    if (it == contracts_.end() || it->state != JobState::Active) return std::nullopt;
    const Contract& c = *it;
    for (const auto& e : planned_)
        if (e.kind == "companions_contract" && e.contract == contract) return std::nullopt;  // already planned
    const Outfit* w = outfit(c.worker);
    if (!w || !w->present()) return std::nullopt;
    const Outfit* emp = outfit(c.employer);
    PlannedEvent e = huntEvent("companions_contract", c.worker, 0, 0);
    e.contract = contract;
    if (c.targetCamp >= 0 && static_cast<std::size_t>(c.targetCamp) < camps_.size()) {
        const Camp& camp = camps_[static_cast<std::size_t>(c.targetCamp)];
        e.spot = Spot{ SpotKind::Keep, camp.name, camp.hold, "", camp.location, camp.form };
        e.targetWho = std::format("the outlaws at {}", camp.name);
    } else if (const Person* t = person(c.targetPerson)) {
        const std::string hold = t->lastSeenHold.empty() ? t->homeHold : t->lastSeenHold;
        e.spot = roadIn(data_.hunts, rng_, hold.empty() ? std::string("Whiterun") : hold);
        e.targets = { t->id };
        e.targetWho = t->displayName();
    } else {
        auto l = data_.hunts.lairs.find(c.type);
        if (l == data_.hunts.lairs.end() || l->second.empty()) return std::nullopt;
        std::vector<Spot> near;
        for (const auto& p : l->second)
            if (emp && contains(emp->holds, p.hold)) near.push_back(p);
        e.spot = rng_.pick(near.empty() ? l->second : near);
        e.targetWho = c.type == "giant_hunt" ? std::format("the giant at {}", e.spot.name) : std::format("the beasts at {}", e.spot.name);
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
    e.from = start;
    e.until = endAt;
    for (PersonId a : c.agents)
        if (const Person* p = person(a); p && p->active()) e.actors.push_back(a);
    if (e.actors.empty()) e.actors = pickActors(c.worker, 2, kNoPerson, {});
    if (e.actors.empty()) return std::nullopt;
    const JobType* t = data_.jobs.type(c.type);
    e.pattern = std::format("{} take the Jarls' coin for {}; they ride out of Jorrvaskr in the morning.", w->name, t ? t->name + "s" : std::string("monster hunts"));
    e.signs.push_back(std::format("{} paid Jorrvaskr to deal with {}.", emp ? emp->name : std::string("Someone"), e.targetWho));
    return planHunt(std::move(e));
}

void World::resolveContractEvent(PlannedEvent& e, const HuntEnd& end) {
    auto it = std::ranges::find_if(contracts_, [&](const Contract& c) { return c.id == e.contract; });
    const Outfit* w = outfit(e.outfit);
    const std::string who = w ? w->name : std::string("the Companions");
    if (it == contracts_.end()) {
        e.state = PlannedState::Void;
        e.tag = "no_contract";
        return;
    }
    Contract& c = *it;
    if (c.state == JobState::Active) {
        if (end.live) forceContract_ = end.succeeded && !end.foiled;
        resolveContract(c);
        forceContract_.reset();
    }
    const bool done = c.state == JobState::Done;
    e.tag = done ? std::string("done") : std::string(toString(c.state));
    if (done) {
        e.outcome = std::format("{} dealt with {}.", who, e.targetWho);
        if (c.type == "giant_hunt") leaveEvidence(e, EvidenceKind::Carcass, std::format("a giant dead at {}, Companion arrows in its hide and its mammoths scattered", e.spot.name));
        else if (c.type == "monster_hunt") leaveEvidence(e, EvidenceKind::Carcass, std::format("a troll and a cave bear dead at {}, skinned for their pelts", e.spot.name));
        else if (c.type == "clear_camp") leaveEvidence(e, EvidenceKind::Scorch, std::format("fresh graves and burned bedrolls at {}", e.spot.name));
        HuntAlarm& a = alarms_[e.spot.hold];
        a.fear = std::max(0.0f, a.fear - 0.1f);
    } else {
        e.outcome = std::format("{} went after {} and came back without the job done.", who, e.targetWho);
        for (PersonId a : e.actors)
            if (const Person* p = person(a); p && !p->alive && p->deathHour >= e.from)
                leaveBody(e, *p, std::format("the body of {}, a Companion, at {}", p->displayName(), e.spot.name));
    }
}

std::optional<PlannedId> World::planCircleHunt() {
    const Outfit* co = outfitByKey(data_.hunts.companions);
    if (!co || !co->present() || co->holds.empty()) return std::nullopt;
    const std::string hold = co->holds.front();
    auto g = data_.hunts.grounds.find(hold);
    if (g == data_.hunts.grounds.end() || g->second.empty()) return std::nullopt;
    std::vector<PersonId> beasts;
    // Not the game's own Circle (Skjor, Aela, Farkas, Vilkas; world_lore.cpp): the sim never sends their bodies, so the
    // hunts wait for men it raised to the Circle itself (fillSeat gives the blood). Not Kodlak, who wants the cure.
    for (PersonId id : roster(co->id))
        if (isBeast(id) && huntable(people_.at(id))) beasts.push_back(id);
    if (beasts.empty()) return std::nullopt;
    std::vector<PersonId> pack;
    const int n = std::min(static_cast<int>(beasts.size()), rng_.range(1, 3));
    for (int i = 0; i < n; ++i) {
        const PersonId b = rng_.pick(beasts);
        if (std::ranges::find(pack, b) == pack.end()) pack.push_back(b);
    }
    PlannedEvent e = huntEvent("circle_hunt", co->id, nextFullMoonNight(now_), H::kNightHours);
    e.actors = pack;
    e.spot = rng_.pick(g->second);
    e.spot.hold = hold;
    e.targetWho = "whatever crosses their path";
    e.pattern = std::format("On full-moon nights, wolves bigger than any wolf hunt the plains of {}. Folk say Jorrvaskr's lights go out early those nights.", holdTitle(hold));
    e.signs.push_back(std::format("The Circle were seen leaving {} at dusk with no torches.", nearestTown(hold)));
    return planHunt(std::move(e));
}

void World::resolveCircleHunt(PlannedEvent& e, const HuntEnd& end) {
    const std::string& hold = e.spot.hold;
    PersonId lead = kNoPerson;
    for (PersonId a : e.actors)
        if (const Person* p = person(a); p && p->active()) {
            lead = lead ? lead : a;
            ++markOf(a).beastHunts;
        }
    if (!lead) {
        e.state = PlannedState::Void;
        return;
    }
    if (end.live) {
        // The player saw them change, or fought them: they know, and word may get out.
        e.tag = end.foiled ? "driven_off" : "seen";
        e.outcome = std::format("Werewolves hunted {} under the full moons, and you saw them.", e.spot.name);
        log(EventKind::Hunt, std::format("You came upon werewolves hunting {} under the full moons.", e.spot.name), {}, e.outfit, kNoOutfit, hold, true);
        return;
    }
    const float roll = rng_.range(0.0f, 1.0f);
    float expose = H::kExposeOnGame;
    if (roll < H::kCirclePerson) {
        // An outlaw on the road: the Circle's hunts take the wicked, if anyone.
        std::vector<PersonId> pool;
        for (PersonId id : sortedIds(people_)) {  // id order: a loaded world walks it the same (world.h)
            const auto& p = people_.at(id);
            if (huntable(p) && p.civilized() && outlaw(p.outfit) && (p.lastSeenHold.empty() ? p.homeHold : p.lastSeenHold) == hold) pool.push_back(id);
        }
        std::ranges::sort(pool);
        if (!pool.empty()) {
            Person& v = people_.at(rng_.pick(pool));
            recordDeath(v.id, false, hold);
            if (!v.alive) {
                ++markOf(lead).beastKills;
                expose = H::kExposeOnPerson;
                e.tag = "person";
                e.outcome = std::format("{} was found mauled in {} after the full moon.", v.displayName(), e.spot.name);
                leaveBody(e, v, std::format("the body of {}, mauled by something huge, in {}", v.displayName(), e.spot.name));
                frightenHold(hold, H::kFearBody, std::format("{} found mauled", v.displayName()));
                log(EventKind::Hunt, std::format("{} was found mauled in {} after the full moon. The guards say wolves.", v.displayName(), e.spot.name), { v.id },
                    e.outfit, v.outfit, hold);
            }
        }
    }
    if (e.tag.empty() && roll < H::kCirclePerson + H::kCircleLivestock) {
        auto f = data_.hunts.farms.find(hold);
        if (f != data_.hunts.farms.end() && !f->second.empty()) {
            const Spot& farm = rng_.pick(f->second);
            const std::string what = rng_.pick(data_.hunts.livestock);
            expose = H::kExposeOnLivestock;
            e.tag = "livestock";
            e.outcome = std::format("{} lost {} to something in the night.", farm.name, what);
            e.spot = farm;  // the evidence is at the farm
            e.spot.hold = hold;
            leaveEvidence(e, EvidenceKind::Carcass, std::format("{} torn apart at {}", what, farm.name));
            frightenHold(hold, H::kFearLivestock, std::format("livestock torn apart at {}", farm.name));
            log(EventKind::Hunt, std::format("{} lost {} to something in the night; folk blame wolves.", farm.name, what), {}, e.outfit, kNoOutfit, hold);
        }
    }
    if (e.tag.empty()) {
        e.tag = "game";
        e.outcome = std::format("Something brought down an elk in {} under the full moons.", e.spot.name);
        leaveEvidence(e, EvidenceKind::Carcass, std::format("an elk torn open in {}, half eaten", e.spot.name));
    }
    if (rng_.chance(expose)) exposeBeast(lead, std::format("seen changing on the full moon in {}", e.spot.name));
}

// ---- the Forsworn ----------------------------------------------------------------------------------

std::optional<PlannedId> World::planBriarRite(PersonId dead) {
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
    e.targetWho = d->displayName();
    e.spot = Spot{ SpotKind::Keep, c.name, c.hold, "", c.location, c.form };
    e.pattern = "Hagravens keep covens in the Reach's redoubts; on moonless nights they put briar hearts into the Forsworn dead.";
    e.signs.push_back(std::format("{}'s body was carried off from where {} fell. The Forsworn don't leave their dead.", d->displayName(), d->female ? "she" : "he"));
    e.signs.push_back(std::format("A hagraven was seen flying toward {} at dusk.", c.name));
    lastRite_ = now_;
    markOf(dead).riteWeighed = true;
    return planHunt(std::move(e));
}

void World::raiseBriarheart(Person& p, const Spot& where) {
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

void World::resolveBriarRite(PlannedEvent& e, const HuntEnd& end) {
    Person* d = person(static_cast<PersonId>(e.link));
    if (!d || d->alive) {
        e.state = PlannedState::Void;
        e.tag = "no_body";
        return;
    }
    const bool works = end.live ? (end.succeeded && !end.foiled) : rng_.chance(H::kRiteWorks);
    if (!works) {
        markOf(d->id).riteFoiled = true;
        e.tag = end.live ? "broken" : "failed";
        e.outcome = end.live ? std::format("You broke up the hagravens' rite at {}; {} stays dead.", e.spot.name, d->displayName())
                             : std::format("The hagravens' rite at {} failed: the briar heart would not take in {}.", e.spot.name, d->displayName());
        if (end.live) log(EventKind::Raised, e.outcome, { d->id }, e.outfit, kNoOutfit, e.spot.hold, true);
        else leaveEvidence(e, EvidenceKind::Scorch, std::format("a circle of bones and blood at {}, and a body left in it to rot", e.spot.name), d->id);
        if (end.live) e.state = PlannedState::Foiled;
        return;
    }
    raiseBriarheart(*d, e.spot);
    e.tag = "raised";
    e.outcome = std::format("{} walks again: a hagraven put a briar heart in {} chest at {}.", d->displayName(), his(*d), e.spot.name);
    leaveEvidence(e, EvidenceKind::Scorch, std::format("a circle of bones, blood and briar at {}, and an empty bier", e.spot.name));
    frightenHold(e.spot.hold, H::kFearRaised, std::format("{} seen walking again", d->displayName()));
    log(EventKind::Raised, std::format("{} walks again: a hagraven put a briar heart in {} chest at {}.", d->displayName(), his(*d), e.spot.name), { d->id },
        e.outfit, kNoOutfit, e.spot.hold, end.live);
}

std::optional<PlannedId> World::planForswornRaid(int target) {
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
    e.spot = targets[static_cast<std::size_t>(target)];
    const bool mine = static_cast<std::size_t>(target) < data_.hunts.raidMine.size() && data_.hunts.raidMine[static_cast<std::size_t>(target)];
    e.targetWho = mine ? std::format("the miners of {}", e.spot.name) : std::format("the folk of {}", e.spot.name);
    e.pattern = "The Forsworn come down on Karthwasten and the Reach's mines at dusk and at dawn, for ore, food and Nord blood.";
    e.signs.push_back(std::format("Forsworn signs, bones and feathers, were found tied to a post near {}.", e.spot.name));
    if (lead) e.signs.push_back(std::format("{} has been seen in the hills above {}. The Briarheart is leading them now.", people_.at(lead).displayName(), e.spot.name));
    return planHunt(std::move(e));
}

void World::resolveForswornRaid(PlannedEvent& e, const HuntEnd& end) {
    Outfit* fs = outfit(e.outfit);
    Outfit* reach = outfitByKey("hold_reach");
    const std::string& hold = e.spot.hold;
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
                    leaveBody(e, *h, std::format("the body of a Forsworn raider at {}", e.spot.name));
                }
            }
        // No raider of the sim's own fell (the band was the game's own, Madanach's named): what's left is the watch.
        if (dead == 0 && !end.live)
            leaveEvidence(e, EvidenceKind::Guards, std::format("the watch doubled at {}, Forsworn arrows still in the doors and blood on the path where they fell back", e.spot.name));
        e.tag = "repelled";
        e.outcome = std::format("The Forsworn came down on {} and were driven back{}.", e.spot.name, guards ? " by the watchmen on the doors" : "");
        frightenHold(hold, H::kFearRaid * 0.5f, std::format("a Forsworn raid on {}", e.spot.name));
        log(EventKind::Raid, e.outcome, {}, e.outfit, reach ? reach->id : kNoOutfit, hold, end.live);
        alarm.guardsUntil = std::max(alarm.guardsUntil, now_ + std::int64_t{ H::kGuardsDays } * kDay);
        return;
    }
    // The raid goes in.
    const int victims = rng_.range(1, 3);
    for (int i = 0; i < victims; ++i) {
        Evidence v;  // unnamed: the game lays out a stand-in of this race and sex
        v.event = e.id;
        v.kind = EvidenceKind::Body;
        v.spot = e.spot;
        v.text = std::format("{} dead at {}, a Forsworn arrow in the back", rng_.pick(data_.hunts.raidVictims), e.spot.name);
        v.race = rng_.chance(0.5f) ? Race::Nord : Race::Breton;
        v.female = rng_.chance(0.3f);
        v.from = now_;
        v.until = now_ + std::int64_t{ H::kEvidenceDays } * kDay;
        leaveEvidence(std::move(v));
    }
    if (reach && rng_.chance(0.4f)) {  // one of the hold's guard, named
        std::vector<PersonId> pool;
        for (PersonId id : roster(reach->id))
            if (huntable(people_.at(id)) && people_.at(id).tier == Tier::Soldier) pool.push_back(id);
        if (!pool.empty()) {
            Person& g = people_.at(rng_.pick(pool));
            recordDeath(g.id, false, hold);
            if (!g.alive) leaveBody(e, g, std::format("the body of {}, a Reach guard, at {}", g.displayName(), e.spot.name));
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
    e.tag = "raided";
    e.outcome = std::format("The Forsworn raided {}: {} dead, the ore and stores carried off{}.", e.spot.name, victims, briarLed ? ", a Briarheart at their head" : "");
    leaveEvidence(e, EvidenceKind::Scorch, std::format("{} burned, the ore carts tipped and emptied", e.targetWho.starts_with("the miners") ? "the miners' shacks" : "a longhouse and the stores"));
    frightenHold(hold, H::kFearRaid, std::format("the Forsworn raid on {}", e.spot.name));
    alarm.guardsUntil = std::max(alarm.guardsUntil, now_ + std::int64_t{ H::kGuardsDays } * kDay);  // the Jarl puts guards on the doors
    log(EventKind::Raid, e.outcome, {}, e.outfit, reach ? reach->id : kNoOutfit, hold, end.live);
}

// ---- registering the behaviours ------------------------------------------------------------------

// One kind of hunt as the shared model runs it: the report read as a HuntEnd, the resolver, and what the old model did
// for every kind: an event whose people are all dead or gone falls through (Void), one whose resolver said nothing
// happened (Done) or was stopped live (Foiled). Each behaviour has its INI switch: off, it is never staged live.
PlannedHandler World::huntHandler(void (World::*resolve)(PlannedEvent&, const HuntEnd&), bool HuntRules::*on) {
    PlannedHandler h;
    h.resolve = [this, resolve](PlannedEvent& e, const PlannedReport* r) {
        HuntEnd end;
        if (r && r->staged && !r->playerLeft) {
            end.live = true;
            end.succeeded = r->completed;
            end.foiled = r->interrupted;
            end.playerHelped = r->byPlayer;
            end.playerJoined = r->playerJoined;
        }
        const PlannedState before = e.state;
        (this->*resolve)(e, end);
        if (e.state == before) e.state = end.live && end.foiled ? PlannedState::Foiled : PlannedState::Done;
    };
    h.still = [this](const PlannedEvent& e) {
        return e.actors.empty() || std::ranges::any_of(e.actors, [&](PersonId a) { const Person* p = person(a); return p && p->active(); });
    };
    h.stageable = [this, on](const PlannedEvent&) { return settings_.hunts.enabled && settings_.hunts.*on; };
    return h;
}

void World::registerHunts() {
    // Who a live scene puts in front of the player: the doers (the beasts in their beast form, a Briarheart with his
    // heart), their prey, and each kind's own: livestock at the pens, the coven's hagraven and the body on its altar.
    auto cast = [this](const PlannedEvent& e, PlannedScene& s) {
        for (PersonId a : e.actors) {
            PlannedCast c{ a, 0 };
            if (isBeast(a) && !data_.hunts.werewolfBase.empty()) {
                c.base = data_.hunts.werewolfBase;
                if (const Person* p = person(a)) c.name = p->displayName();
            }
            if (const HuntMark* m = huntMark(a); m && m->briarheart) c.ability = data_.hunts.briarAbility;
            s.cast.push_back(std::move(c));
        }
        for (PersonId t : e.targets) s.cast.push_back({ t, 1 });
        s.hostile = e.targetsPlayer;
        s.minutes = 120;
    };
    auto add = [this](const std::string& kind, void (World::*resolve)(PlannedEvent&, const HuntEnd&), bool HuntRules::*on,
                      std::function<void(const PlannedEvent&, PlannedScene&)> scene) {
        PlannedHandler h = huntHandler(resolve, on);
        h.scene = std::move(scene);
        addPlannedHandler(kind, std::move(h));
    };
    add("great_hunt", &World::resolveGreatHunt, &HuntRules::greatHunts, [cast](const PlannedEvent& e, PlannedScene& s) {
        cast(e, s);
        s.text = e.targetsPlayer ? std::string("Horns in the dark, and howling: you are the prey tonight.") : std::string("Horns and howling: a Great Hunt is running.");
    });
    add("hunt_omen", &World::resolveOmen, &HuntRules::omens, [this, cast](const PlannedEvent& e, PlannedScene& s) {
        cast(e, s);
        const auto& bases = data_.hunts.livestockBases;
        for (std::size_t i = 0; i < 2 && !bases.empty(); ++i) s.cast.push_back({ kNoPerson, 1, bases[i % bases.size()] });
        s.text = std::format("Something is at the livestock at {}.", e.spot.name);
    });
    add("circle_hunt", &World::resolveCircleHunt, &HuntRules::circleHunts, [cast](const PlannedEvent& e, PlannedScene& s) {
        cast(e, s);
        s.text = "Howls, close, and too deep for wolves.";
    });
    add("briar_rite", &World::resolveBriarRite, &HuntRules::briarhearts, [this, cast](const PlannedEvent& e, PlannedScene& s) {
        cast(e, s);
        if (!data_.hunts.hagravenBase.empty()) s.cast.push_back({ kNoPerson, 0, data_.hunts.hagravenBase, "Hagraven" });
        PlannedCast body{ static_cast<PersonId>(e.link), 2 };
        body.corpse = true;
        s.cast.push_back(std::move(body));
        s.minutes = 60;  // the rite is done within the hour unless someone stops it
        s.text = std::format("Chanting at {}: a hagraven bends over a body.", e.spot.name);
    });
    add("forsworn_raid", &World::resolveForswornRaid, &HuntRules::forswornRaids, [cast](const PlannedEvent& e, PlannedScene& s) {
        cast(e, s);
        s.text = std::format("Forsworn war cries from the hills above {}!", e.spot.name);
    });
    add("silver_hand_hunt", &World::resolveSilverHunt, &HuntRules::silverHand, [cast](const PlannedEvent& e, PlannedScene& s) {
        cast(e, s);
        s.text = std::format("Silver blades in the dark: the Silver Hand have found {}.", e.targetWho);
    });
    add("silver_hand_raid", &World::resolveSilverRaid, &HuntRules::silverHand, [cast](const PlannedEvent& e, PlannedScene& s) {
        cast(e, s);
        s.text = std::format("An ambush on {}: the Silver Hand!", e.spot.name);
    });
    add("companions_contract", &World::resolveContractEvent, &HuntRules::companionContracts, [cast](const PlannedEvent& e, PlannedScene& s) {
        cast(e, s);
        s.text = std::format("The Companions are here for {}.", e.targetWho);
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
    for (const PlannedEvent* e : upcomingPlanned())
        if (e->spot.hold == hold && e->from <= now_ + 72)
            for (const auto& s : e->signs) said.push_back(s);
    if (said.empty())
        for (const auto& e : planned_)
            if (finished(e.state) && e.spot.hold == hold && now_ - e.ended < 30 * kDay && !e.pattern.empty() && e.state != PlannedState::Void) said.push_back(e.pattern);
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
