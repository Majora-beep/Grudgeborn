// World: vampire hunger. Each vampire thirsts by the day; well fed he lies low, starving he grows reckless. Some nights
// he hunts: a traveller on the road, a drunk leaving the inn, a farmstead, a sleeper at home reached under invisibility.
// A feeding leaves the victim weak (sometimes carrying Sanguinare Vampiris), dead and bled white, or given the blood; the
// infected turn in three days unless cured, and join the coven with their story, kin and grudges. Holds grow afraid,
// bar their doors and call hunters; kin swear vengeance. Tuning: rules_vampires.h; data: data/vampires.json.
#include "gb/calendar.h"
#include "gb/world.h"
#include "rules.h"
#include "rules_vampires.h"

#include <algorithm>
#include <array>
#include <format>
#include <nlohmann/json.hpp>

namespace gb {

using nlohmann::json;
namespace vr = rules::vamp;

namespace {
const char* he(const Person& p) { return p.female ? "she" : "he"; }
const char* his(const Person& p) { return p.female ? "her" : "his"; }
const char* him(const Person& p) { return p.female ? "her" : "him"; }
std::string cap(std::string s) {
    if (!s.empty() && s[0] >= 'a' && s[0] <= 'z') s[0] = static_cast<char>(s[0] - 'a' + 'A');
    return s;
}
// What the victim was to his kin q, from the bond in the victim's own list ({kind, q}: q is the victim's <kind>).
std::string kinWord(BondKind k, const Person& victim) {
    switch (k) {
    case BondKind::Sibling: return victim.female ? "sister" : "brother";
    case BondKind::Parent: return victim.female ? "daughter" : "son";
    case BondKind::Child: return victim.female ? "mother" : "father";
    case BondKind::Spouse: return victim.female ? "wife" : "husband";
    case BondKind::Cousin: return "cousin";
    default: return "friend";
    }
}
std::string keyOf(const World& w, OutfitId id) {
    const Outfit* o = w.outfit(id);
    return o ? o->key : std::string{};
}
}  // namespace

// ---- who is a vampire, who is prey ---------------------------------------------------------------------

bool World::covenOutfit(OutfitId id) const {
    const Outfit* o = outfit(id);
    return o && std::ranges::find(data_.vampires.covens, o->key) != data_.vampires.covens.end();
}

bool World::isVampire(const Person& p) const { return p.blood.vampire || covenOutfit(p.outfit); }

BloodKind World::bloodOf(const Person& p) const { return isVampire(p) ? BloodKind::Vampire : p.calling.blood; }

OutfitId World::bloodFromOf(const Person& p) const {
    if (!isVampire(p)) return p.calling.bloodFrom;
    if (p.blood.infectedBy != kNoOutfit) return p.blood.infectedBy;
    if (const Person* s = person(p.blood.sire); s && s->outfit != kNoOutfit) return s->outfit;
    return covenOutfit(p.outfit) ? p.outfit : kNoOutfit;  // born to a coven (seeded members carry infectedBy)
}

bool World::preyable(const Person& p) const {
    if (!p.active() || isVampire(p) || !p.civilized() || p.blood.infectedAt) return false;
    if (p.age(dateOf(now_).year) < vr::kMinPreyAge) return false;  // children never
    if (untouchable(p) || shieldedFromSim(p)) return false;
    if (p.lore) return false;  // the game's own officers too (world_lore.cpp)
    for (const auto& o : outfits_)  // the game's own named leaders, locked or not, belong to the game's stories
        if (!o.loreLeader.empty() && p.first == o.loreLeader && p.last.empty()) return false;
    const Outfit* o = outfit(p.outfit);
    if (o && (o->power() || o->away())) return false;
    if (o && std::ranges::find(data_.vampires.hunters, o->key) != data_.vampires.hunters.end()) return false;  // warded and watchful
    return true;
}

std::string World::feedTown(const std::string& hold) {
    auto it = data_.holdTowns.find(hold);
    return it != data_.holdTowns.end() && !it->second.empty() ? rng_.pick(it->second) : hold;
}

void World::frighten(const std::string& hold, OutfitId coven, float by) {
    if (hold.empty()) return;
    HoldDread& d = dread_[hold];
    d.fear = std::clamp(d.fear + by, 0.0f, 1.0f);
    if (coven != kNoOutfit) d.coven = coven;
}

Feeding& World::noteFeeding(Feeding f) {
    f.id = nextFeeding_++;
    f.hour = now_;
    HoldDread& d = dread_[f.hold];
    ++d.feedings;
    d.drained += f.outcome == FeedOutcome::Drained;
    feedings_.push_back(std::move(f));
    if (static_cast<int>(feedings_.size()) > vr::kKeepFeedings) feedings_.erase(feedings_.begin(), feedings_.end() - vr::kKeepFeedings);
    return feedings_.back();
}

const Feeding* World::feeding(std::uint32_t id) const {
    for (const auto& f : feedings_)
        if (f.id == id) return &f;
    return nullptr;
}

// ---- the daily round ----------------------------------------------------------------------------------------

void World::vampiresDaily() {
    if (!data_.vampires.loaded || !settings_.vampires.enabled) return;
    turningsDaily();
    thirstAndHunts();
    followersFedOn();
    avengersDaily();
    dreadDaily();
}

void World::thirstAndHunts() {
    const VampireRules& R = settings_.vampires;
    std::vector<PersonId> vampires;
    for (const auto& [id, p] : people_)
        if (p.active() && isVampire(p)) vampires.push_back(id);
    std::ranges::sort(vampires);
    for (PersonId id : vampires) {
        Person& v = people_.at(id);
        if (!v.active()) continue;  // a hunt earlier tonight went badly for him
        const Outfit* o = outfit(v.outfit);
        if (o && (!o->alive || o->away())) continue;  // gone from Skyrim: feeds elsewhere
        float per = vr::kThirstDefault;
        if (o)
            if (auto it = data_.vampires.thirstPerDay.find(o->key); it != data_.vampires.thirstPerDay.end()) per = it->second;
        if (v.hasQuirk(QSadist)) per *= 1.2f;
        if (v.temper == Temper::Hothead) per *= 1.15f;
        if (v.temper == Temper::Cold) per *= 0.9f;
        v.blood.thirst = std::min(1.0f, v.blood.thirst + per);
        if (v.blood.thirst < vr::kLieLow) continue;  // well fed: lies low
        float chance = (v.blood.thirst - vr::kLieLow) * vr::kHuntSlope * R.huntRate * (o ? surgeOf(o->id, &Surge::hunts) : 1.0f);
        if (v.temper == Temper::Coward) chance *= 0.7f;
        if (v.temper == Temper::Hothead) chance *= 1.3f;
        if (v.temper == Temper::Cold) chance *= 0.85f;  // patient
        if (o && o->lastStand()) chance *= 0.4f;         // gone to ground
        if (auto d = dread_.find(v.lastSeenHold); d != dread_.end() && d->second.barredUntil > now_) chance *= vr::kBarredHuntScale;
        if (!rng_.chance(chance)) continue;
        // Most hungry nights are met at home: thralls and captives in the lair, the Volkihar's cattle.
        float lair = vr::kLairFeedDefault;
        if (o)
            if (auto it = data_.vampires.lairFeed.find(o->key); it != data_.vampires.lairFeed.end()) lair = it->second;
        if (historyMode_) lair = 1.0f - (1.0f - lair) * vr::kHistoryHuntScale;
        if (o && !o->lastStand() && v.blood.thirst < vr::kReckless + 0.15f && rng_.chance(lair)) {  // the starving go out anyway
            v.blood.thirst = vr::kAfterLair;
            v.blood.lastFed = now_;
            continue;
        }
        if (historyMode_) hunt(id);  // the years before the player came: nobody to watch, settled at once
        else planHunt(id);           // a real place and tonight's window: the player may be there
    }
}

std::string World::huntHold(const Person& v, const Person* prey) {
    const Outfit* coven = covenOutfit(v.outfit) ? outfit(v.outfit) : nullptr;
    std::string hold = prey ? prey->lastSeenHold : v.lastSeenHold;
    if (!prey && coven && !coven->holds.empty() &&
        (hold.empty() || std::ranges::find(coven->holds, hold) == coven->holds.end() || (v.blood.thirst >= vr::kReckless && rng_.chance(0.3f))))
        hold = rng_.pick(coven->holds);
    return hold;
}

// What kind of place. Starving ones go into towns and homes; doors barred keep them out of homes.
FeedPlace World::huntPlace(const Person& v, const std::string& hold) {
    const bool barred = dread_[hold].barredUntil > now_;
    const float thirst = v.blood.thirst;
    const bool starving = thirst >= vr::kReckless;
    std::array<float, 5> w{ 3.0f, starving ? 3.0f : 1.6f, 2.4f, 0.0f, 0.6f };
    if (settings_.vampires.homeIntrusion && !barred) w[3] = 0.5f + 3.0f * std::max(0.0f, thirst - 0.5f) + (v.traits.wits > 0.3f ? 0.5f : 0.0f);
    if (barred) w[1] *= 0.5f;
    return static_cast<FeedPlace>(rng_.weighted(w));
}

// Now and then someone the world has a name for; mostly folk nobody does (nullptr).
Person* World::huntPrey(const std::string& hold, FeedPlace place) {
    if (!rng_.chance(vr::kNamedPrey)) return nullptr;
    {
        std::vector<PersonId> pool;
        std::vector<float> weights;
        for (const auto& [id, q] : people_) {
            if (q.lastSeenHold != hold || !preyable(q)) continue;
            const Outfit* qo = outfit(q.outfit);
            if (place == FeedPlace::Camp && !qo) continue;  // a camp asleep: men of some outfit
            float wgt = !qo ? 3.0f : (qo->kind == OutfitKind::Army || qo->kind == OutfitKind::Order) ? 0.5f : qo->kind == OutfitKind::Cult ? 1.0f : 1.5f;
            if (place == FeedPlace::Inn && (q.hasQuirk(QDrunk) || q.needs.drink > 0.5f)) wgt *= 3.0f;
            pool.push_back(id);
            weights.push_back(wgt);
        }
        // the map is unordered: sort the pool so the same world picks the same prey
        std::vector<std::size_t> order(pool.size());
        for (std::size_t i = 0; i < order.size(); ++i) order[i] = i;
        std::ranges::sort(order, [&](std::size_t a, std::size_t b) { return pool[a] < pool[b]; });
        std::vector<PersonId> sp;
        std::vector<float> sw;
        for (std::size_t i : order) {
            sp.push_back(pool[i]);
            sw.push_back(weights[i]);
        }
        if (!sp.empty()) return &people_.at(sp[rng_.weighted(sw)]);
    }
    return nullptr;
}

const Feeding* World::hunt(PersonId vid, std::optional<FeedPlace> forcedPlace, PersonId forcedPrey, std::optional<FeedOutcome> forcedOutcome,
                           const std::string& forcedHold, PlannedId plan) {
    Person* v = person(vid);
    if (!v || !v->active() || !isVampire(*v)) return nullptr;
    Outfit* coven = covenOutfit(v->outfit) ? outfit(v->outfit) : nullptr;
    const OutfitId covenId = coven ? coven->id : kNoOutfit;
    const VampireRules& R = settings_.vampires;
    const VampireData& D = data_.vampires;
    const PlannedEvent* pe = plan ? plannedEvent(plan) : nullptr;

    // Where: his own ground, or (starving) wherever the coven roams.
    Person* prey = forcedPrey ? person(forcedPrey) : nullptr;
    if (forcedPrey && (!prey || !preyable(*prey))) return nullptr;
    const std::string hold = !forcedHold.empty() ? forcedHold : huntHold(*v, prey);
    if (hold.empty()) return nullptr;
    const bool barred = dread_[hold].barredUntil > now_;
    const float thirst = v->blood.thirst;
    const bool starving = thirst >= vr::kReckless;
    const FeedPlace place = forcedPlace ? *forcedPlace : huntPlace(*v, hold);
    const bool invisible = place == FeedPlace::Home;  // slips in under the vampire's own invisibility
    const std::string town = pe && !pe->spot.town.empty() ? pe->spot.town
                           : prey && !prey->lastSeenHold.empty() ? feedTown(prey->lastSeenHold)
                                                                 : feedTown(hold);
    if (!prey && !forcedPrey && !pe) prey = huntPrey(hold, place);

    // How it goes.
    FeedOutcome out = FeedOutcome::Quiet;
    if (forcedOutcome) {
        out = *forcedOutcome;
    } else {
        const auto wIt = D.watch.find(hold);
        const float watch = (wIt != D.watch.end() ? wIt->second : 0.5f) + (barred ? 0.4f : 0.0f);
        float placeRisk = place == FeedPlace::Inn ? 1.0f : place == FeedPlace::Home ? 0.5f : place == FeedPlace::Camp ? 0.8f : place == FeedPlace::Farm ? 0.4f : 0.25f;
        float risk = vr::kInterruptWatch * watch * placeRisk;
        if (v->temper == Temper::Cold || v->traits.wits > 0.3f) risk *= 0.7f;
        if (v->temper == Temper::Hothead) risk *= 1.3f;
        if (starving) risk *= 1.4f;
        if (rng_.chance(risk)) {
            out = FeedOutcome::Interrupted;
        } else {
            float kill = vr::kKillBase + (starving ? vr::kKillStarving * (thirst - vr::kReckless) / (1.0f - vr::kReckless) : 0.0f);
            if (v->hasQuirk(QSadist)) kill += vr::kKillSadist;
            if (v->temper == Temper::Hothead) kill += vr::kKillHothead;
            if (v->temper == Temper::Cold || v->temper == Temper::Loyal) kill += vr::kKillCold;
            kill = std::clamp(kill, 0.02f, 0.6f);
            float embrace = 0;
            if (coven && !coven->lastStand()) {
                int named = 0;
                for (PersonId id : sortedIds(people_)) {  // id order (world.h)
                    const auto& q = people_.at(id);
                    named += q.outfit == coven->id && q.active() && q.tier == Tier::Soldier;
                }
                const int roster = static_cast<int>(this->roster(coven->id).size());
                const int full = (coven->seatCaptains + coven->seatLieutenants + coven->namedSoldiers + 1) * 3 / 2;
                const bool takesMore = prey ? roster < full : coven->men < coven->menCap;
                embrace = takesMore ? vr::kEmbraceBase * R.turningRate * (named < coven->namedSoldiers ? 2.0f : 1.0f) : 0.0f;
                if (prey && (prey->temper == Temper::Cold || prey->temper == Temper::Proud || prey->traits.violence > 0.3f)) embrace *= 1.5f;  // worth the blood
            }
            const float r = rng_.unit();
            out = r < kill ? FeedOutcome::Drained
                : r < kill + embrace ? FeedOutcome::Embraced
                : rng_.chance(vr::kInfect * R.turningRate) ? FeedOutcome::Infected
                                                           : FeedOutcome::Quiet;
        }
    }

    // The record.
    Feeding f;
    f.vampire = v->id;
    f.coven = covenId;
    f.hold = hold;
    f.town = town;
    f.place = place;
    f.outcome = out;
    f.invisible = invisible;
    if (prey) {
        f.victim = prey->id;
        f.who = prey->displayName();
        f.race = prey->race;
        f.female = prey->female;
    } else if (pe && !pe->targetWho.empty()) {  // the victim the plan had in mind
        f.who = pe->targetWho;
        f.race = pe->targetRace;
        f.female = pe->targetFemale;
    } else {
        const auto& names = D.unnamed[static_cast<int>(place)];
        f.who = names.empty() ? std::string("a traveller") : rng_.pick(names);
        static constexpr Race kFolk[]{ Race::Nord, Race::Nord, Race::Nord, Race::Nord, Race::Nord, Race::Imperial, Race::Breton, Race::Redguard, Race::Dunmer };
        f.race = kFolk[rng_.range(0, static_cast<int>(std::size(kFolk)) - 1)];
        if (hold == "Eastmarch" && rng_.chance(0.25f)) f.race = Race::Dunmer;
        if (hold == "Reach" && rng_.chance(0.35f)) f.race = Race::Breton;
        if (hold == "Haafingar" && rng_.chance(0.25f)) f.race = Race::Imperial;
        f.female = f.who.find("wife") != std::string::npos || f.who.find("widow") != std::string::npos || f.who.find("woman") != std::string::npos ||
                   (f.who.find("his ") == std::string::npos && rng_.chance(0.35f));
    }
    const auto innIt = D.inns.find(town);
    const std::string inn = innIt != D.inns.end() ? innIt->second : std::string("a tavern");
    std::string farm;
    if (pe && pe->spot.kind == SpotKind::Farm) farm = pe->spot.name;
    else if (auto fm = D.farms.find(hold); fm != D.farms.end() && !fm->second.empty()) farm = rng_.pick(fm->second);
    const std::string atFarm = farm.empty() ? std::format("at a farmstead near {}", town) : std::format("at {}, near {}", farm, town);
    const char* hisV = prey ? his(*prey) : (f.female ? "her" : "his");
    const std::string house = pe && pe->spot.kind == SpotKind::Home && !pe->spot.location.empty() ? pe->spot.name : std::string{};
    switch (place) {
    case FeedPlace::Road: f.where = std::format("on the road outside {}", town); break;
    case FeedPlace::Inn: f.where = std::format("outside {} in {}", inn, town); break;
    case FeedPlace::Farm: f.where = atFarm; break;
    case FeedPlace::Home: f.where = house.empty() ? std::format("in {} own bed in {}", hisV, town) : std::format("asleep in {} in {}", house, town); break;
    default: f.where = std::format("in a camp outside {}", town); break;
    }
    f.plan = plan;
    const std::string N = prey ? std::format("{}{}", prey->displayName(), outfit(prey->outfit) ? " of " + outfit(prey->outfit)->name : std::string{}) : cap(f.who);
    const std::vector<PersonId> who = prey ? std::vector<PersonId>{ prey->id, v->id } : std::vector<PersonId>{ v->id };

    // What it did to the vampire, his patron, the hold.
    Outfit* mb = data_.vampires.patron.empty() ? nullptr : outfitByKey(data_.vampires.patron);
    auto favour = [&](float by) {
        if (mb && v->patron == mb->id) v->patronFavour = std::min(100.0f, v->patronFavour + by);
    };
    if (out != FeedOutcome::Interrupted) {
        v->blood.lastFed = now_;
        v->blood.thirst = out == FeedOutcome::Drained ? vr::kAfterDrained : out == FeedOutcome::Embraced ? vr::kAfterEmbrace : vr::kAfterQuiet;
        if (out == FeedOutcome::Drained) ++v->blood.drained;
        else ++v->blood.fed;
        favour(out == FeedOutcome::Drained ? vr::kPatronDrain : out == FeedOutcome::Embraced ? vr::kPatronTurn : vr::kPatronFeed);
        v->lastSeenHold = hold;
    }

    switch (out) {
    case FeedOutcome::Quiet:
    case FeedOutcome::Infected: {
        frighten(hold, covenId, out == FeedOutcome::Infected ? vr::kFearInfected : vr::kFearQuiet);
        std::string text;
        switch (place) {
        case FeedPlace::Road: text = std::format("{} was found at dawn on the road outside {}, weak and pale, with two marks on {} neck.", N, town, hisV); break;
        case FeedPlace::Inn: text = std::format("{} staggered out of {} in {} and woke in the street, weak and pale, with two marks on {} neck.", N, inn, town, hisV); break;
        case FeedPlace::Farm: text = std::format("{} woke {} weak and pale, with two marks on {} neck.", N, atFarm, hisV); break;
        case FeedPlace::Home: text = std::format("{} woke in {} own bed in {} weak and pale, two marks on {} neck and the door still barred.", N, hisV, town, hisV); break;
        default: text = std::format("{} woke in a camp outside {} weak and pale, with two marks on {} neck.", N, town, hisV); break;
        }
        if (prey) {
            ++prey->blood.fedOn;
            prey->blood.weakUntil = now_ + 48;
            prey->stress = std::min(1.0f, prey->stress + 0.12f);
            prey->memories.push_back({ now_, "woke weak, with two marks on the neck", 1.5f });
            if (prey->blood.fedOn == 1) prey->story.push_back({ dateOf(now_).year, std::format("Fed on by a vampire {}.", f.where) });
            if (out == FeedOutcome::Infected) {
                prey->blood.infectedAt = now_;
                prey->blood.infectedBy = covenId;
                prey->blood.infector = v->id;
                prey->blood.embraced = false;
            }
            log(EventKind::Fed, text, who, covenId, prey->outfit, hold);
        } else {
            if (out == FeedOutcome::Infected) turnings_.push_back({ hold, town, f.who, covenId, v->id, now_ + vr::kTurnHours, false });
            if (rng_.chance(0.2f)) log(EventKind::Fed, text, who, covenId, kNoOutfit, hold);
        }
        break;
    }
    case FeedOutcome::Embraced: {
        frighten(hold, covenId, vr::kFearEmbraced);
        std::string from;
        switch (place) {
        case FeedPlace::Road: from = std::format("on the road outside {}", town); break;
        case FeedPlace::Inn: from = std::format("after leaving {} in {}", inn, town); break;
        case FeedPlace::Farm: from = farm.empty() ? std::format("from a farmstead near {}", town) : std::format("from {}", farm); break;
        case FeedPlace::Home: from = std::format("from {} own bed in {}", hisV, town); break;
        default: from = std::format("from a camp outside {}", town); break;
        }
        if (prey) {
            ++prey->blood.fedOn;
            prey->blood.infectedAt = now_;
            prey->blood.infectedBy = covenId;
            prey->blood.infector = v->id;
            prey->blood.embraced = true;
            prey->memories.push_back({ now_, "taken in the night, and given the blood", 3.0f });
            log(EventKind::Fed, std::format("{} vanished in the night {}.", N, from), who, covenId, prey->outfit, hold);
        } else {
            turnings_.push_back({ hold, town, f.who, covenId, v->id, now_ + vr::kTurnHours, true });
            if (rng_.chance(0.5f)) log(EventKind::Fed, std::format("{} vanished in the night {}.", N, from), who, covenId, kNoOutfit, hold);
        }
        break;
    }
    case FeedOutcome::Drained: {
        frighten(hold, covenId, vr::kFearDrained);
        std::string at;
        switch (place) {
        case FeedPlace::Road: at = std::format("on the road outside {}", town); break;
        case FeedPlace::Inn: at = std::format("in the alley behind {} in {}", inn, town); break;
        case FeedPlace::Farm: at = farm.empty() ? std::format("at a farmstead near {}", town) : std::format("at {}", farm); break;
        case FeedPlace::Home: at = std::format("in {} own bed in {}, the door still barred", hisV, town); break;
        default: at = std::format("in a camp outside {}", town); break;
        }
        if (prey && patronSaves(*prey)) {  // his own patron turned the death away: he only woke weak
            ++prey->blood.fedOn;
            prey->blood.weakUntil = now_ + 72;
            f.outcome = FeedOutcome::Quiet;
            break;
        }
        if (prey || !historyMode_) log(EventKind::Drained, std::format("{} was found bled white {}.", N, at), who, covenId, prey ? prey->outfit : kNoOutfit, hold);
        if (prey) {
            prey->blood.fedOn += 1;
            prey->story.push_back({ dateOf(now_).year, std::format("Found bled white {}.", at) });
            recordDeath(prey->id, false, hold);
            if (!prey->alive) kinOfVictim(*prey, *v, false);
        }
        break;
    }
    case FeedOutcome::Interrupted: {
        frighten(hold, covenId, vr::kFearInterrupted);
        const std::string townName = town;
        if (!forcedOutcome && rng_.chance(vr::kSlainWhenCaught) && !shieldedFromSim(*v) && !patronSaves(*v)) {
            log(EventKind::Dread, std::format("The guards of {} caught {}{} feeding {} and put {} to the torch.", townName, v->displayName(),
                                              coven ? " of " + coven->name : std::string{}, f.where, him(*v)),
                who, covenId, kNoOutfit, hold);
            recordDeath(v->id, false, hold);
        } else if (!historyMode_ && rng_.chance(0.3f)) {
            log(EventKind::Dread, std::format("Someone saw a pale figure bent over {} {} and raised the alarm; it fled into the dark.", prey ? prey->displayName() : f.who, f.where),
                who, covenId, kNoOutfit, hold);
        }
        break;
    }
    default: break;
    }
    return &noteFeeding(std::move(f));
}

// ---- the kin of the fed-on ---------------------------------------------------------------------------------

void World::kinOfVictim(const Person& victim, const Person& vampire, bool turned) {
    const Outfit* hunters = nullptr;
    for (const auto& key : data_.vampires.hunters)
        for (const auto& o : outfits_)
            if (!hunters && o.key == key && o.present()) hunters = &o;
    for (const auto& b : victim.bonds) {
        if (b.kind == BondKind::Rival) continue;
        Person* q = person(b.other);
        if (!q || !q->active() || isVampire(*q) || q->blood.hunting) continue;
        const std::string what = kinWord(b.kind, victim);
        float chance = vr::kKinVengeance * (b.kind == BondKind::Friend ? 0.5f : 1.0f);
        if (q->temper == Temper::Loyal || q->temper == Temper::Hothead || q->temper == Temper::Proud) chance *= 1.5f;
        if (q->temper == Temper::Coward) chance *= 0.4f;
        q->stress = std::min(1.0f, q->stress + 0.2f);
        if (!rng_.chance(chance)) {
            q->memories.push_back({ now_, turned ? std::format("{} was turned", victim.displayName()) : std::format("{} was drained", victim.displayName()), 2.0f });
            continue;
        }
        const PersonId target = turned ? victim.id : vampire.id;
        q->blood.hunting = target;
        if (turned) {
            q->story.push_back({ dateOf(now_).year, std::format("Swore to put down {} {} {}, who walks with the vampires now.", his(*q), what, victim.first) });
            log(EventKind::Dread, std::format("{} has sworn to put down {} {} {}, who walks with the vampires now.", q->displayName(), his(*q), what, victim.displayName()),
                { q->id, victim.id }, q->outfit, victim.outfit, q->lastSeenHold);
        } else {
            q->story.push_back({ dateOf(now_).year, std::format("Swore over {} {}'s grave to destroy the vampire who drained {}.", his(*q), what, him(victim)) });
            log(EventKind::Dread, std::format("{} swore over {} {} {}'s grave to find the thing that drained {}.", q->displayName(), his(*q), what, victim.first, him(victim)),
                { q->id, victim.id }, q->outfit, kNoOutfit, q->lastSeenHold);
        }
        // ...and some pay those who hunt vampires for a living (a family that lost a daughter to the night).
        if (hunters && rng_.chance(vr::kKinCommission)) commission(q->id, hunters->id, "hunt_vampire", target);
    }
}

// ---- the turning ----------------------------------------------------------------------------------------------

bool World::cureBlood(PersonId who, const std::string& how) {
    Person* p = person(who);
    if (!p || !p->alive || !p->blood.infectedAt) return false;
    p->blood.infectedAt = 0;
    p->blood.embraced = false;
    p->blood.infectedBy = kNoOutfit;
    ++p->blood.cured;
    p->story.push_back({ dateOf(now_).year, std::format("Cured of Sanguinare Vampiris {}, before the change.", how) });
    log(EventKind::Cured, std::format("{} caught Sanguinare Vampiris from a vampire's bite and was cured {} before the change took {}.", p->displayName(), how, him(*p)),
        { p->id }, p->outfit, kNoOutfit, p->lastSeenHold);
    return true;
}

void World::joinOutfit(Person& p, OutfitId to, JoinCause cause, PersonId sponsor) {
    const OutfitId from = p.outfit;
    if (from == to) return;
    if (Outfit* o = outfit(from); o && o->leader == p.id) o->leader = kNoPerson;  // the seat is filled at the next shake-up
    p.outfit = to;
    p.tier = to == kNoOutfit ? Tier::None : Tier::Soldier;  // rank resets on joining
    if (p.goal.kind == GoalKind::Rise) p.goal = {};
    if (const Outfit* o = outfit(to); o && !o->holds.empty() && std::ranges::find(o->holds, p.lastSeenHold) == o->holds.end()) p.lastSeenHold = o->holds.front();
    if (onJoined) onJoined(p.id, from, to, cause, sponsor);
}

void World::personTurned(PersonId who, OutfitId by, PersonId sire) {
    Person* p = person(who);
    if (!p || !p->alive) return;
    const OutfitId from = p->outfit;
    const std::string oldName = from != kNoOutfit && outfit(from) ? " of " + outfit(from)->name : std::string{};
    const std::string hold = p->lastSeenHold;
    p->blood.vampire = true;
    p->blood.turnedAt = now_;
    p->blood.sire = sire;
    p->blood.infectedAt = 0;
    p->blood.embraced = false;
    p->blood.thirst = 0.5f;
    if (by != kNoOutfit) joinOutfit(*p, by, JoinCause::Turned, sire);
    Person* s = person(sire);
    if (s) ++s->blood.turned;
    const Outfit* coven = outfit(by);
    p->story.push_back({ dateOf(now_).year, s ? std::format("Turned by {}{}.", s->displayName(), coven ? " of " + coven->name : std::string{})
                                              : std::string("Turned by the vampires.") });
    p->memories.push_back({ now_, "the blood took", 3.0f });
    if (Outfit* mb = data_.vampires.patron.empty() ? nullptr : outfitByKey(data_.vampires.patron)) {
        p->patron = mb->id;
        p->patronFavour = std::max(p->patronFavour, vr::kTurnedFavour);
    }
    std::vector<PersonId> people{ p->id };
    if (s) people.push_back(s->id);
    log(EventKind::Turned, std::format("{}{} has turned. {} walks with {} now.", p->displayName(), oldName, cap(he(*p)), coven ? coven->name : "the vampires"), people, by,
        from, hold);
    frighten(hold, by, vr::kFearTurned);
    if (HoldDread* d = hold.empty() ? nullptr : &dread_[hold]) ++d->turned;
    kinOfVictim(*p, s ? *s : *p, true);
    if (from != kNoOutfit && by != kNoOutfit && from != by) {  // his old comrades hear what he has become
        Relation& r = relation(from, by);
        r.value -= 8;
        r.grievance += 4;
    }
}

void World::turningsDaily() {
    const VampireData& D = data_.vampires;
    auto huntersIn = [&](const std::string& hold) -> const Outfit* {
        auto it = dread_.find(hold);
        return it != dread_.end() && it->second.huntersUntil > now_ ? outfit(it->second.hunters) : nullptr;
    };
    auto temple = [&](const std::string& hold) -> std::string {
        auto it = D.temples.find(hold);
        return it != D.temples.end() && !it->second.empty() ? it->second.front() : std::string{};
    };
    std::vector<PersonId> infected;
    for (const auto& [id, p] : people_)
        if (p.blood.infectedAt) infected.push_back(id);
    std::ranges::sort(infected);
    for (PersonId id : infected) {
        Person& p = people_.at(id);
        if (!p.alive) {
            p.blood.infectedAt = 0;
            continue;
        }
        if (now_ >= p.blood.infectedAt + vr::kTurnHours) {
            personTurned(id, p.blood.infectedBy, p.blood.infector);
            continue;
        }
        const Outfit* h = huntersIn(p.lastSeenHold);
        const std::string t = temple(p.lastSeenHold);
        float c = vr::kCureBase + (p.traits.piety > 0.3f ? vr::kCurePious : 0.0f) + (!t.empty() ? vr::kCureTemple : 0.0f) + (h ? vr::kCureHunters : 0.0f);
        if (p.blood.embraced) c *= vr::kCureEmbraced;
        if (!rng_.chance(c)) continue;
        const float r = rng_.unit();
        const std::string how = h && r < 0.5f ? std::format("by {}", h->name)
                              : !t.empty() && (p.traits.piety > 0.3f || r < 0.75f) ? std::format("at the temple in {}", t)
                                                                                   : std::string("with a potion of Cure Disease");
        cureBlood(id, how);
    }
    // Unnamed victims carrying the blood.
    for (std::size_t i = 0; i < turnings_.size();) {
        Turning& t = turnings_[i];
        if (now_ >= t.due) {
            Outfit* coven = outfit(t.coven);
            if (coven && coven->alive && coven->men < coven->menCap) ++coven->men;
            frighten(t.hold, t.coven, vr::kFearTurned);
            ++dread_[t.hold].turned;
            if (!historyMode_ && rng_.chance(0.6f))
                log(EventKind::Turned, std::format("{} from {}, missing these three nights, has been seen walking with {}.", cap(t.who), t.town, coven ? coven->name : "the vampires"),
                    {}, t.coven, kNoOutfit, t.hold);
            turnings_.erase(turnings_.begin() + static_cast<std::ptrdiff_t>(i));
            continue;
        }
        float c = vr::kUnnamedCure * (t.embraced ? vr::kCureEmbraced : 1.0f) + (huntersIn(t.hold) ? vr::kCureHunters : 0.0f);
        if (rng_.chance(c)) {
            if (rng_.chance(0.3f)) {
                const std::string where = temple(t.hold);
                log(EventKind::Cured, std::format("{} in {} took a fever after a bite in the night, and was cured {} in time.", cap(t.who), t.town,
                                                  where.empty() ? std::string("with a potion of Cure Disease") : "at the temple in " + where),
                    {}, kNoOutfit, kNoOutfit, t.hold);
            }
            turnings_.erase(turnings_.begin() + static_cast<std::ptrdiff_t>(i));
            continue;
        }
        ++i;
    }
}

// ---- holds and families answer --------------------------------------------------------------------------------

void World::dreadDaily() {
    for (auto& [hold, d] : dread_) {
        const std::string town = feedTown(hold);
        if (d.fear >= vr::kBarAt && d.barredUntil <= now_) {
            d.barredUntil = now_ + std::int64_t{ vr::kBarDays } * kHoursPerDay;
            if (!historyMode_)
                log(EventKind::Dread, std::format("Fear has come to {}: the guard is doubled at night, and folk bar their doors after dark.", town), {}, d.coven, kNoOutfit, hold);
        }
        if (d.fear >= vr::kHuntersAt && d.huntersUntil <= now_) {
            // The first hunters on that ground, else the first anywhere in Skyrim.
            const Outfit* h = nullptr;
            for (const auto& key : data_.vampires.hunters)
                for (const auto& o : outfits_)
                    if (!h && o.key == key && o.present() && std::ranges::find(o.holds, hold) != o.holds.end()) h = &o;
            for (const auto& key : data_.vampires.hunters)
                for (const auto& o : outfits_)
                    if (!h && o.key == key && o.present()) h = &o;
            if (h) {
                d.hunters = h->id;
                d.huntersUntil = now_ + std::int64_t{ vr::kHuntersDays } * kHoursPerDay;
                if (!historyMode_) log(EventKind::Dread, std::format("{} has sent for {}: too many have been found pale and cold.", town, h->name), {}, h->id, d.coven, hold);
                // The Jarl's steward pays to be rid of them (jobs: hunt_vampire), and may ask the player too.
                for (const auto& o : outfits_)
                    if (o.key.starts_with("hold_") && o.holds.size() == 1 && o.holds[0] == hold) {
                        hire(o.id, h->id, "hunt_vampire");
                        if (rng_.chance(0.5f)) offerPlayerJob(o.id, "hunt_vampire");
                        break;
                    }
            }
        }
        // Hunters on the ground track the coven to its lair.
        if (d.huntersUntil > now_ && rng_.chance(vr::kLairChance)) {
            Outfit* h = outfit(d.hunters);
            OutfitId covenId = d.coven;
            if (!covenOutfit(covenId) || !outfit(covenId)->present()) {
                covenId = kNoOutfit;
                for (const auto& o : outfits_)
                    if (covenOutfit(o.id) && o.present() && std::ranges::find(o.holds, hold) != o.holds.end()) { covenId = o.id; break; }
            }
            Outfit* coven = outfit(covenId);
            if (h && h->present() && coven) {
                std::string lair;
                for (const auto& c : camps_)
                    if (c.holder == coven->id && (lair.empty() || c.hold == hold)) lair = c.name;
                std::vector<PersonId> fallen;
                killMembers(coven->id, rng_.range(1, 2), nullptr, &fallen);
                killMembers(h->id, rng_.range(0, 1), nullptr, nullptr);
                std::string names;
                for (PersonId id : fallen)
                    if (const Person* f = person(id)) names += (names.empty() ? "" : " and ") + f->displayName();
                if (!historyMode_ || !fallen.empty())
                    log(EventKind::Battle, std::format("{} tracked {} to {} and put them to the torch{}.", cap(h->name), coven->name,
                                                       lair.empty() ? "a lair in the hills" : lair, names.empty() ? std::string{} : "; " + names + " burned with it"),
                        fallen, h->id, coven->id, hold);
                Relation& r = relation(h->id, coven->id);
                r.value -= 5;
                r.grievance += 3;
                d.fear = std::max(0.0f, d.fear - vr::kRaidRelief);
                if (rng_.chance(0.5f)) d.huntersUntil = now_;  // the job is done: they go home
            }
        }
        d.fear = std::max(0.0f, d.fear - vr::kFearFade);
    }
}

void World::avengersDaily() {
    std::vector<PersonId> hunters;
    for (PersonId id : sortedIds(people_)) {  // id order: a loaded world walks it the same (world.h)
        const auto& p = people_.at(id);
        if (p.blood.hunting) hunters.push_back(id);
    }
    std::ranges::sort(hunters);
    for (PersonId id : hunters) {
        Person& h = people_.at(id);
        if (!h.active()) continue;
        Person* t = person(h.blood.hunting);
        if (!t || !t->alive || !isVampire(*t)) {  // someone else finished it (or it was never a vampire)
            h.blood.hunting = kNoPerson;
            continue;
        }
        if (!t->active() || isVampire(h)) continue;
        const bool near = t->lastSeenHold == h.lastSeenHold;
        if (!rng_.chance(vr::kAvengerFinds * (near ? 2.0f : 0.5f))) continue;
        float win = vr::kAvengerWins + h.traits.violence * 0.2f + 0.05f * static_cast<float>(h.might - t->might);
        if (const Outfit* ho = outfit(h.outfit); ho && std::ranges::find(data_.vampires.hunters, ho->key) != data_.vampires.hunters.end()) win += 0.2f;
        const std::string hold = t->lastSeenHold;
        if (rng_.chance(win)) {
            if (shieldedFromSim(*t) || patronSaves(*t)) {
                log(EventKind::Dread, std::format("{} found {} at last, but the vampire slipped away into the dark.", h.displayName(), t->displayName()), { h.id, t->id },
                    h.outfit, t->outfit, hold);
                continue;
            }
            h.story.push_back({ dateOf(now_).year, std::format("Tracked down {} and put {} to rest with fire and a stake.", t->displayName(), him(*t)) });
            log(EventKind::Dread, std::format("{} tracked down {} and put {} to rest with fire and a stake.", h.displayName(), t->displayName(), him(*t)), { h.id, t->id },
                h.outfit, t->outfit, hold);
            h.blood.hunting = kNoPerson;
            recordDeath(t->id, false, hold);
        } else {
            if (shieldedFromSim(h) || patronSaves(h)) continue;
            log(EventKind::Drained, std::format("{} went looking for {} and was found bled white.", h.displayName(), t->displayName()), { h.id, t->id }, t->outfit, h.outfit,
                hold);
            ++t->blood.drained;
            t->blood.thirst = vr::kAfterDrained;
            recordDeath(h.id, false, hold);
        }
    }
}

void World::followersFedOn() {
    if (!settings_.vampires.followers) return;
    for (auto& [fid, f] : followers_) {
        if (f.withPlayer || f.home.empty()) continue;
        std::string hold = f.home;
        for (const auto& [h, towns] : data_.holdTowns)
            if (std::ranges::find(towns, f.home) != towns.end()) hold = h;
        // the hungriest vampire of a coven holding that ground
        Person* v = nullptr;
        std::vector<PersonId> ids;
        for (PersonId id : sortedIds(people_)) {  // id order: a loaded world walks it the same (world.h)
            const auto& p = people_.at(id);
            if (p.active() && isVampire(p) && p.blood.thirst >= vr::kLieLow) ids.push_back(id);
        }
        std::ranges::sort(ids);
        for (PersonId id : ids) {
            Person& p = people_.at(id);
            const Outfit* o = outfit(p.outfit);
            if (!o || !o->present() || std::ranges::find(o->holds, hold) == o->holds.end()) continue;
            if (!v || p.blood.thirst > v->blood.thirst) v = &p;
        }
        if (!v || !rng_.chance(vr::kFollowerFed)) continue;
        const bool infected = rng_.chance(vr::kInfect * settings_.vampires.turningRate);
        Feeding fd;
        fd.vampire = v->id;
        fd.coven = v->outfit;
        fd.follower = fid;
        fd.who = f.displayName();
        fd.female = f.female;
        fd.hold = hold;
        fd.town = f.home;
        fd.place = FeedPlace::Home;
        fd.outcome = infected ? FeedOutcome::Infected : FeedOutcome::Quiet;  // never killed or turned off-screen
        fd.invisible = true;
        fd.where = std::format("asleep in {}", f.home);
        v->blood.thirst = vr::kAfterQuiet;
        v->blood.lastFed = now_;
        ++v->blood.fed;
        f.woundedUntil = std::max(f.woundedUntil, now_ + 24);
        frighten(hold, v->outfit, vr::kFearQuiet);
        log(EventKind::Fed, std::format("Word reached you from {}: a vampire fed on {} in the night. {} woke weak{}.", f.home, f.displayName(), f.female ? "She" : "He",
                                        infected ? ", with a fever coming on" : ""),
            { v->id }, v->outfit, kNoOutfit, hold, true);
        noteFeeding(std::move(fd));
    }
}

// ---- night hunts as planned events (gb/planned.h, kind "night_hunt") -------------------------------------------------
// A hunt is planned at midnight for the coming night: a real place (a road stretch, an inn's street, a named farmstead
// or house), a window (dusk to the small hours) and the vampire (sometimes two). If the player is there inside the
// window it plays live with real actors; if the window passes with him elsewhere, or while he waits, sleeps or travels,
// the sim settles it (World::hunt) and leaves evidence where it happened.

namespace {
FeedPlace placeOf(const Spot& s) {
    switch (s.kind) {
    case SpotKind::Inn: return FeedPlace::Inn;
    case SpotKind::Farm: return FeedPlace::Farm;
    case SpotKind::Home: return FeedPlace::Home;
    case SpotKind::Field: return FeedPlace::Camp;
    default: return FeedPlace::Road;
    }
}
const char* placeWords(FeedPlace p) {
    switch (p) {
    case FeedPlace::Road: return "the roads";
    case FeedPlace::Inn: return "the streets outside the inns";
    case FeedPlace::Farm: return "the outlying farms";
    case FeedPlace::Home: return "the houses, slipping in unseen";
    default: return "the camps";
    }
}
const char* preyWords(FeedPlace p) {
    switch (p) {
    case FeedPlace::Road: return "travellers";
    case FeedPlace::Inn: return "drunks leaving the inn";
    case FeedPlace::Farm: return "farmhands";
    case FeedPlace::Home: return "sleepers";
    default: return "men asleep by their fires";
    }
}
}  // namespace

void World::registerVampires() {
    PlannedHandler h;
    h.resolve = [this](PlannedEvent& e, const PlannedReport* r) { resolveHunt(e, r); };
    h.scene = [this](const PlannedEvent& e, PlannedScene& sc) { huntScene(e, sc); };
    h.still = [this](const PlannedEvent& e) { return huntStill(e); };
    h.stageable = [this](const PlannedEvent& e) { return huntStageable(e); };
    h.hint = [this](const PlannedEvent& e) { return huntHint(e); };
    addPlannedHandler("night_hunt", std::move(h));
}

Spot World::huntSpot(FeedPlace place, const std::string& hold, const std::string& town, const Person* prey) {
    const VampireData& D = data_.vampires;
    Spot s;
    s.hold = hold;
    s.town = town;
    auto pickPlace = [&](const std::vector<HuntPlace>& from) -> const HuntPlace* {
        std::vector<const HuntPlace*> here;
        for (const auto& p : from)
            if (p.hold == hold) here.push_back(&p);
        return here.empty() ? nullptr : here[static_cast<std::size_t>(rng_.range(0, static_cast<int>(here.size()) - 1))];
    };
    switch (place) {
    case FeedPlace::Road:
        s.kind = SpotKind::Road;
        s.town.clear();
        s.name = std::format("the road outside {}", town);
        break;
    case FeedPlace::Inn: {
        s.kind = SpotKind::Inn;  // the street outside: anywhere in the town counts
        const auto it = D.inns.find(town);
        s.name = it != D.inns.end() ? std::format("outside {} in {}", it->second, town) : std::format("the taverns of {}", town);
        break;
    }
    case FeedPlace::Farm:
        s.kind = SpotKind::Farm;
        if (const HuntPlace* p = pickPlace(D.farmPlaces)) {
            s.name = p->name;
            s.town = p->town;
            s.location = p->location;
            s.form = p->form;
        } else {  // no farmstead the game names here: the open country around the town
            s.kind = SpotKind::Road;
            s.town.clear();
            s.name = std::format("the farmsteads around {}", town);
        }
        break;
    case FeedPlace::Home:
        s.kind = SpotKind::Home;
        if (prey) {
            s.name = std::format("{}'s home in {}", prey->displayName(), town);  // "his home in X": anywhere in that town
        } else if (const HuntPlace* p = pickPlace(D.homePlaces)) {
            s.name = p->name;
            s.town = p->town;
            s.location = p->location;
            s.form = p->form;
        } else {
            s.name = std::format("a house in {}", town);
        }
        break;
    default:
        s.kind = SpotKind::Field;
        s.town.clear();
        s.name = std::format("a camp outside {}", town);
        break;
    }
    return s;
}

std::optional<PlannedId> World::planHunt(PersonId vid, std::optional<FeedPlace> forcedPlace, PersonId forcedPrey, const std::string& forcedHold) {
    if (!data_.vampires.loaded || !settings_.vampires.enabled) return std::nullopt;
    Person* v = person(vid);
    if (!v || !v->active() || !isVampire(*v)) return std::nullopt;
    for (const auto& e : planned_)  // one hunt at a time
        if (e.kind == "night_hunt" && (e.state == PlannedState::Planned || e.state == PlannedState::Live) && std::ranges::find(e.actors, vid) != e.actors.end())
            return std::nullopt;
    Person* prey = forcedPrey ? person(forcedPrey) : nullptr;
    if (forcedPrey && (!prey || !preyable(*prey))) return std::nullopt;
    const std::string hold = !forcedHold.empty() ? forcedHold : huntHold(*v, prey);
    if (hold.empty()) return std::nullopt;
    const FeedPlace place = forcedPlace ? *forcedPlace : huntPlace(*v, hold);
    // Barred doors and a doubled guard keep the feeders out of homes.
    if (place == FeedPlace::Home && (!settings_.vampires.homeIntrusion || dread_[hold].barredUntil > now_)) return std::nullopt;
    if (!prey && !forcedPrey) prey = huntPrey(hold, place);
    const std::string town = prey && !prey->lastSeenHold.empty() ? feedTown(prey->lastSeenHold) : feedTown(hold);
    Outfit* coven = covenOutfit(v->outfit) ? outfit(v->outfit) : nullptr;

    PlannedEvent e;
    e.kind = "night_hunt";
    e.outfit = coven ? coven->id : kNoOutfit;
    e.actors.push_back(vid);
    // On the road a second of his coven sometimes comes along.
    if (place == FeedPlace::Road && coven && rng_.chance(vr::kPairHunt)) {
        std::vector<PersonId> mates;
        for (PersonId id : roster(coven->id))
            if (id != vid && people_.at(id).active() && people_.at(id).blood.thirst >= vr::kLieLow) mates.push_back(id);
        std::ranges::sort(mates);
        bool busy = false;
        if (!mates.empty()) {
            const PersonId m = rng_.pick(mates);
            for (const auto& x : planned_)
                busy |= x.kind == "night_hunt" && (x.state == PlannedState::Planned || x.state == PlannedState::Live) && std::ranges::find(x.actors, m) != x.actors.end();
            if (!busy) e.actors.push_back(m);
        }
    }
    e.spot = huntSpot(place, hold, town, prey);
    if (prey) {
        e.target = prey->id;
        e.targetWho = prey->displayName();
        e.targetRace = prey->race;
        e.targetFemale = prey->female;
        e.against = prey->outfit;
    } else {
        const auto& names = data_.vampires.unnamed[static_cast<int>(place)];
        e.targetWho = names.empty() ? std::string("a traveller") : rng_.pick(names);
        if (place == FeedPlace::Home && !e.spot.location.empty()) e.targetWho = rng_.chance(0.5f) ? "a guest asleep in the house" : "a servant asleep by the hearth";
        static constexpr Race kFolk[]{ Race::Nord, Race::Nord, Race::Nord, Race::Nord, Race::Nord, Race::Imperial, Race::Breton, Race::Redguard, Race::Dunmer };
        e.targetRace = kFolk[rng_.range(0, static_cast<int>(std::size(kFolk)) - 1)];
        e.targetFemale = e.targetWho.find("wife") != std::string::npos || e.targetWho.find("widow") != std::string::npos ||
                         e.targetWho.find("woman") != std::string::npos || (e.targetWho.find("his ") == std::string::npos && rng_.chance(0.35f));
    }
    // Tonight's window: from dusk (21:00-23:00) to the small hours (04:00); or what is left of it.
    const std::int64_t h = now_ % kHoursPerDay, day = now_ - h;
    if (h < vr::kWindowEnd) {
        e.from = now_;
        e.until = day + vr::kWindowEnd;
    } else if (h >= vr::kWindowStart) {
        e.from = now_;
        e.until = day + kHoursPerDay + vr::kWindowEnd;
    } else {
        e.from = day + vr::kWindowStart + rng_.range(0, 2);
        e.until = day + kHoursPerDay + vr::kWindowEnd;
    }
    e.verb = std::format("feed {}", e.spot.kind == SpotKind::Road || e.spot.kind == SpotKind::Field ? "on " + e.spot.name : "at " + e.spot.name);
    return planEvent(std::move(e)).id;
}

bool World::huntStill(const PlannedEvent& e) const {
    if (!settings_.vampires.enabled || e.actors.empty()) return false;
    const Person* v = person(e.actors.front());
    if (!v || !v->active() || !isVampire(*v)) return false;
    if (e.target) {
        const Person* t = person(e.target);
        if (!t || !preyable(*t)) return false;
    }
    return true;
}

bool World::huntStageable(const PlannedEvent& e) const {
    if (!settings_.vampires.nightHunts) return false;
    if (e.spot.kind == SpotKind::Home) {
        auto d = dread_.find(e.spot.hold);
        if (!settings_.vampires.homeIntrusion || (d != dread_.end() && d->second.barredUntil > now_)) return false;
    }
    return true;
}

void World::huntScene(const PlannedEvent& e, PlannedScene& sc) const {
    const Person* v = e.actors.empty() ? nullptr : person(e.actors.front());
    const float thirst = v ? v->blood.thirst : 0.5f;
    sc.minutes = vr::kSceneMinutes;
    switch (e.spot.kind) {
    case SpotKind::Home:
        sc.steps = { "goto:spot", "wait:dark", "cast:InvisibilityVampiric", "enter:home", "find:sleeper", "feed:sleeper", "leave" };
        sc.text = "Something moves in the dark of the house.";
        break;
    case SpotKind::Inn:
        sc.steps = { "goto:spot", "wait:dark", "follow:target", "feed:target", "leave" };
        break;
    case SpotKind::Farm:
        sc.steps = { "goto:spot", "wait:dark", "sneak", "enter:home", "find:sleeper", "feed:sleeper", "leave" };
        break;
    default:
        sc.steps = { "goto:spot", "wait:dark", "hunt:target", "feed:target", "leave" };
        sc.hostile = thirst >= vr::kSceneHostile;  // a starving one falls on whoever comes down the road
        break;
    }
}

std::string World::huntHint(const PlannedEvent& e) const {
    auto d = dread_.find(e.spot.hold);
    const float fear = d != dread_.end() ? d->second.fear : 0.0f;
    if (fear < vr::kHintFear) return {};
    const std::string town = e.spot.town.empty() ? e.spot.hold : e.spot.town;
    return std::format("Folk in {} bar their doors early tonight; something pale was seen near {} after dark.", town, e.spot.name);
}

void World::resolveHunt(PlannedEvent& e, const PlannedReport* r) {
    Person* v = e.actors.empty() ? nullptr : person(e.actors.front());
    const FeedPlace place = placeOf(e.spot);
    const std::string& hold = e.spot.hold;
    auto done = [&](const Feeding* f) {
        if (!f) {
            e.state = PlannedState::Void;
            e.outcome = "It never happened.";
            return;
        }
        e.state = f->outcome == FeedOutcome::Interrupted ? PlannedState::Foiled : PlannedState::Done;
        e.outcome = std::format("{}: {} {}", toString(f->outcome), f->who, f->where);
        if (f->outcome == FeedOutcome::Drained) e.result |= RKilled;
        if (f->outcome == FeedOutcome::Quiet || f->outcome == FeedOutcome::Infected) e.result |= RHurt;
        if (f->outcome == FeedOutcome::Embraced) e.result |= RTaken;
    };
    if (!r || r->playerLeft) {  // missed (or the player walked away): the sim settles it and leaves what it left
        const Feeding* f = v ? hunt(v->id, place, e.target, std::nullopt, hold, e.id) : nullptr;
        done(f);
        if (f && f->outcome == FeedOutcome::Drained && place != FeedPlace::Home) {
            Evidence ev;
            ev.event = e.id;
            ev.kind = EvidenceKind::Body;
            ev.spot = e.spot;
            ev.person = f->victim;
            ev.race = f->race;
            ev.female = f->female;
            if (const Person* q = person(f->victim)) ev.gameBase = q->gameBase;
            ev.text = std::format("{} lies here, pale and bled white.", f->victim ? f->who : cap(f->who));
            ev.until = now_ + vr::kBodyHours;
            leaveEvidence(std::move(ev));
        } else if (f && (f->outcome == FeedOutcome::Embraced || (place == FeedPlace::Home && f->outcome == FeedOutcome::Drained))) {
            Evidence ev;
            ev.event = e.id;
            ev.kind = f->outcome == FeedOutcome::Embraced ? EvidenceKind::Missing : EvidenceKind::Fear;
            ev.spot = e.spot;
            ev.person = f->victim;
            ev.text = f->outcome == FeedOutcome::Embraced ? std::format("{}'s bed is empty and the door stands open.", cap(f->who))
                                                          : std::format("The house is shut and the household in mourning: {} was found bled white.", f->who);
            leaveEvidence(std::move(ev));
        }
        return;
    }
    // Live, in front of the player.
    if (r->interrupted) {
        e.state = PlannedState::Foiled;
        e.foiledByPlayer = r->byPlayer;
        e.outcome = r->byPlayer ? "The player drove it off." : "The guards drove it off.";
        if (r->actorsKilled > 0) e.result |= RCaught;
        if (!v || !v->alive) {  // killed in the act: the hold breathes easier
            dread_[hold].fear = std::max(0.0f, dread_[hold].fear - 0.1f);
            return;
        }
        Feeding f;
        f.vampire = v->id;
        f.coven = covenOutfit(v->outfit) ? v->outfit : kNoOutfit;
        f.victim = e.target;
        f.who = e.targetWho;
        f.race = e.targetRace;
        f.female = e.targetFemale;
        f.hold = hold;
        f.town = e.spot.town.empty() ? feedTown(hold) : e.spot.town;
        f.where = e.spot.name;
        f.place = place;
        f.outcome = FeedOutcome::Interrupted;
        f.invisible = place == FeedPlace::Home;
        f.inGame = true;
        f.plan = e.id;
        frighten(hold, f.coven, vr::kFearInterrupted);
        if (r->byPlayer) {
            log(EventKind::Dread, std::format("You drove {} off {} prey at {}.", v->displayName(), his(*v), e.spot.name), { v->id }, f.coven, kNoOutfit, hold, true);
            deed(Deed::Rescue, f.town, kNoPerson);
        }
        noteFeeding(std::move(f));
        return;
    }
    if (r->completed && v && v->active()) {
        // In front of the player the game's own sleepers only wake weak; a man the sim knows may be drained or infected.
        FeedOutcome out = r->targetDead ? FeedOutcome::Drained : FeedOutcome::Quiet;
        if (out == FeedOutcome::Quiet && e.target && rng_.chance(vr::kInfect * settings_.vampires.turningRate)) out = FeedOutcome::Infected;
        const Feeding* f = hunt(v->id, place, e.target, out, hold, e.id);
        if (f) const_cast<Feeding*>(f)->inGame = true;
        done(f);
        return;
    }
    e.state = PlannedState::Done;
    e.outcome = "Nothing came of it.";
}

std::vector<VampirePattern> World::vampirePatterns() const {
    std::map<std::tuple<OutfitId, std::string, int>, int> counts;
    for (const auto& f : feedings_)
        if (!f.follower && f.coven != kNoOutfit) ++counts[{ f.coven, f.hold, static_cast<int>(f.place) }];
    std::vector<VampirePattern> out;
    for (const auto& [k, n] : counts) {
        if (n < vr::kPatternMin) continue;
        VampirePattern p;
        p.coven = std::get<0>(k);
        p.hold = std::get<1>(k);
        p.place = static_cast<FeedPlace>(std::get<2>(k));
        p.count = n;
        p.prey = preyWords(p.place);
        const Outfit* o = outfit(p.coven);
        p.text = std::format("{} hunt {} of {}, most often {}.", o ? cap(o->name) : std::string("Vampires"), placeWords(p.place), p.hold, p.prey);
        out.push_back(std::move(p));
    }
    std::ranges::sort(out, [](const VampirePattern& a, const VampirePattern& b) { return a.count != b.count ? a.count > b.count : a.text < b.text; });
    return out;
}

// ---- the menu ------------------------------------------------------------------------------------------------------

BloodView World::bloodView(PersonId id) const {
    BloodView b;
    const Person* p = person(id);
    if (!p) return b;
    const Blood& x = p->blood;
    b.vampire = isVampire(*p);
    b.turned = x.vampire;
    b.infected = x.infectedAt != 0;
    b.weak = x.weakUntil > now_;
    b.thirst = b.vampire ? x.thirst : 0.0f;
    if (b.vampire)
        if (const Outfit* o = outfit(p->outfit)) b.coven = o->name;
    if (const Person* s = person(x.sire)) b.sire = s->displayName();
    if (const Person* h = person(x.hunting)) b.hunting = h->displayName();
    b.fed = x.fed;
    b.drained = x.drained;
    b.turnedOthers = x.turned;
    b.fedOn = x.fedOn;
    b.cured = x.cured;
    auto times = [](int n) { return n == 1 ? std::string("once") : n == 2 ? std::string("twice") : std::format("{} times", n); };
    if (x.vampire) b.facts.push_back(b.sire.empty() ? std::format("turned in 4E {}", dateOf(x.turnedAt).year) : std::format("turned by {} in 4E {}", b.sire, dateOf(x.turnedAt).year));
    if (b.vampire && x.thirst >= vr::kReckless) b.facts.push_back("starving");
    else if (b.vampire && x.thirst < vr::kLieLow) b.facts.push_back("well fed, lying low");
    if (x.fed) b.facts.push_back(std::format("has fed {}", times(x.fed)));
    if (b.vampire) {  // his habit, as folk could learn it: where he hunts most
        std::map<std::pair<std::string, int>, int> where;
        for (const auto& f : feedings_)
            if (f.vampire == id && !f.follower) ++where[{ f.hold, static_cast<int>(f.place) }];
        const auto best = std::ranges::max_element(where, {}, [](const auto& kv) { return kv.second; });
        if (best != where.end() && best->second >= vr::kPatternMin)
            b.facts.push_back(std::format("feeds in {} of {}", placeWords(static_cast<FeedPlace>(best->first.second)), best->first.first));
    }
    if (x.drained) b.facts.push_back(std::format("has drained {} dry", x.drained == 1 ? std::string("one") : std::to_string(x.drained)));
    if (x.turned) b.facts.push_back(std::format("has given the blood {}", times(x.turned)));
    if (x.fedOn) b.facts.push_back(std::format("fed on {}", times(x.fedOn)));
    if (b.infected) b.facts.push_back("carries Sanguinare Vampiris");
    if (x.cured) b.facts.push_back("cured of Sanguinare Vampiris");
    if (!b.hunting.empty()) b.facts.push_back(std::format("hunts {}", b.hunting));
    return b;
}

// ---- saves ----------------------------------------------------------------------------------------------------------

void World::vampiresToJson(json& root) const {
    json people = json::object();
    std::vector<const Person*> sorted;
    for (const auto& [id, p] : people_)
        if (p.blood.any()) sorted.push_back(&p);
    std::ranges::sort(sorted, [](const Person* a, const Person* b) { return a->id < b->id; });
    for (const Person* p : sorted) {
        const Blood& x = p->blood;
        people[std::to_string(p->id)] = { { "v", x.vampire }, { "th", x.thirst }, { "lf", x.lastFed }, { "n", { x.fed, x.drained, x.turned } }, { "s", x.sire },
                                          { "ta", x.turnedAt }, { "fo", x.fedOn }, { "wu", x.weakUntil }, { "ia", x.infectedAt }, { "ib", keyOf(*this, x.infectedBy) },
                                          { "if", x.infector }, { "em", x.embraced }, { "cu", x.cured }, { "hu", x.hunting } };
    }
    json feeds = json::array();
    for (const auto& f : feedings_)
        feeds.push_back({ { "id", f.id }, { "h", f.hour }, { "v", f.vampire }, { "c", keyOf(*this, f.coven) }, { "vi", f.victim }, { "fl", f.follower }, { "who", f.who },
                          { "r", static_cast<int>(f.race) }, { "fe", f.female }, { "hold", f.hold }, { "town", f.town }, { "where", f.where },
                          { "pl", static_cast<int>(f.place) }, { "o", static_cast<int>(f.outcome) }, { "inv", f.invisible }, { "ig", f.inGame }, { "bp", f.bodyPlaced }, { "pn", f.plan } });
    json dread = json::object();
    for (const auto& [hold, d] : dread_)
        dread[hold] = { { "fear", d.fear }, { "barred", d.barredUntil }, { "hunt", d.huntersUntil }, { "hunters", keyOf(*this, d.hunters) }, { "coven", keyOf(*this, d.coven) },
                        { "n", { d.feedings, d.drained, d.turned } } };
    json turnings = json::array();
    for (const auto& t : turnings_)
        turnings.push_back({ { "hold", t.hold }, { "town", t.town }, { "who", t.who }, { "c", keyOf(*this, t.coven) }, { "s", t.sire }, { "due", t.due }, { "em", t.embraced } });
    root["vampires"] = { { "people", people }, { "feedings", feeds }, { "dread", dread }, { "turnings", turnings }, { "next", nextFeeding_ } };
}

void World::vampiresFromJson(const json& root, const std::vector<OutfitId>& remap) {
    (void)remap;  // outfits are saved by key here
    auto it = root.find("vampires");
    if (it == root.end()) return;  // older saves: nobody has any blood yet
    const json& v = *it;
    auto byKey = [&](const json& j, const char* field) {
        const std::string key = j.value(field, "");
        const Outfit* o = key.empty() ? nullptr : outfitByKey(key);
        return o ? o->id : kNoOutfit;
    };
    for (auto& [idText, j] : v.value("people", json::object()).items()) {
        Person* p = person(static_cast<PersonId>(std::stoul(idText)));
        if (!p) continue;
        Blood& x = p->blood;
        x.vampire = j.value("v", false);
        x.thirst = j.value("th", 0.0f);
        x.lastFed = j.value("lf", std::int64_t{ 0 });
        if (auto n = j.find("n"); n != j.end() && n->size() == 3) {
            x.fed = (*n)[0];
            x.drained = (*n)[1];
            x.turned = (*n)[2];
        }
        x.sire = j.value("s", PersonId{ 0 });
        x.turnedAt = j.value("ta", std::int64_t{ 0 });
        x.fedOn = j.value("fo", 0);
        x.weakUntil = j.value("wu", std::int64_t{ 0 });
        x.infectedAt = j.value("ia", std::int64_t{ 0 });
        x.infectedBy = byKey(j, "ib");
        x.infector = j.value("if", PersonId{ 0 });
        x.embraced = j.value("em", false);
        x.cured = j.value("cu", 0);
        x.hunting = j.value("hu", PersonId{ 0 });
    }
    for (const auto& j : v.value("feedings", json::array())) {
        Feeding f;
        f.id = j.value("id", 0u);
        f.hour = j.value("h", std::int64_t{ 0 });
        f.vampire = j.value("v", PersonId{ 0 });
        f.coven = byKey(j, "c");
        f.victim = j.value("vi", PersonId{ 0 });
        f.follower = j.value("fl", FollowerId{ 0 });
        f.who = j.value("who", "");
        f.race = static_cast<Race>(j.value("r", 0));
        f.female = j.value("fe", false);
        f.hold = j.value("hold", "");
        f.town = j.value("town", "");
        f.where = j.value("where", "");
        f.place = static_cast<FeedPlace>(j.value("pl", 0));
        f.outcome = static_cast<FeedOutcome>(j.value("o", 0));
        f.invisible = j.value("inv", false);
        f.inGame = j.value("ig", false);
        f.bodyPlaced = j.value("bp", false);
        f.plan = j.value("pn", 0u);
        feedings_.push_back(std::move(f));
    }
    for (auto& [hold, j] : v.value("dread", json::object()).items()) {
        HoldDread& d = dread_[hold];
        d.fear = j.value("fear", 0.0f);
        d.barredUntil = j.value("barred", std::int64_t{ 0 });
        d.huntersUntil = j.value("hunt", std::int64_t{ 0 });
        d.hunters = byKey(j, "hunters");
        d.coven = byKey(j, "coven");
        if (auto n = j.find("n"); n != j.end() && n->size() == 3) {
            d.feedings = (*n)[0];
            d.drained = (*n)[1];
            d.turned = (*n)[2];
        }
    }
    for (const auto& j : v.value("turnings", json::array()))
        turnings_.push_back({ j.value("hold", ""), j.value("town", ""), j.value("who", ""), byKey(j, "c"), j.value("s", PersonId{ 0 }), j.value("due", std::int64_t{ 0 }),
                              j.value("em", false) });
    nextFeeding_ = v.value("next", 1u);
}

}  // namespace gb
