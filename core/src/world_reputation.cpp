// The player's standing in the towns and holds, the people who saw his crimes, the good he does, and his own page.
// Followers use the same Standing model (world_followers.cpp).
#include "gb/world.h"

#include "gb/calendar.h"
#include "rules.h"

#include <algorithm>
#include <cmath>
#include <format>

namespace gb {

std::string_view describe(const Standing& s) {
    const float net = s.net();
    if (s.fear >= 25 && s.fear > s.renown) return "feared";
    if (net >= 60) return "a hero";
    if (net >= 20) return "admired";
    if (net >= 5) return "liked";
    if (net <= -60) return "hated";
    if (net <= -20) return "distrusted";
    if (net <= -5) return "looked at sideways";
    return s.empty() ? "unknown" : "known";
}
std::string_view toString(Crime c) {
    static constexpr std::array<std::string_view, 6> n{ "assault", "murder", "theft", "pickpocketing", "trespass", "horse theft" };
    return n[static_cast<std::size_t>(c) % n.size()];
}
std::string_view toString(WitnessReaction r) {
    static constexpr std::array<std::string_view, 3> n{ "report", "fear", "quiet" };
    return n[static_cast<std::size_t>(r) % n.size()];
}
std::string_view toString(Deed d) {
    static constexpr std::array<std::string_view, 5> n{ "rescue", "charity", "healing", "camp cleared", "mercy" };
    return n[static_cast<std::size_t>(d) % n.size()];
}

namespace {
bool same(const Witness& a, const Witness& b) {
    return (a.person != kNoPerson && a.person == b.person) || (a.gameRef != 0 && a.gameRef == b.gameRef);
}
}  // namespace

// ---- witnesses ------------------------------------------------------------------------------

WitnessReaction World::rollWitness(const Witness& w, Crime crime) {
    auto odds = rules::witnessOdds(w.temper);
    const float sev = rules::crimeSeverity(crime);
    odds[0] *= std::sqrt(sev);  // the worse the crime, the likelier he talks...
    odds[1] *= sev;             // ...or is scared stiff
    if (const Person* p = person(w.person)) {
        if (p->nemesis || p->grudge > 40) odds[0] *= 3;      // he has been waiting for this
        if (p->regard > 30) odds[2] *= 1 + p->regard / 30;   // a friend looks the other way
    }
    return static_cast<WitnessReaction>(rng_.weighted(std::span<const float>(odds)));
}

void World::witnessed(const Witness& w, Crime crime, WitnessReaction reaction, const std::string& place, const std::string& hold) {
    ++player_.crimesSeen;
    const float sev = rules::crimeSeverity(crime);
    Standing& st = standing(place);
    st.infamy += 2 * sev;  // whatever he does, he knows, and so will others
    if (Person* p = person(w.person)) {
        p->metPlayer = true;
        p->regard = std::max(0.0f, p->regard - 10 * sev);
        p->memories.push_back({ now_, std::format("saw the player's {}", toString(crime)), sev / 2 });
    }
    switch (reaction) {
    case WitnessReaction::Report:
        reports_.push_back({ w, crime, place, hold, now_ + rng_.range(1, 4), false });
        break;
    case WitnessReaction::Fear:
        st.fear += 2 * sev;
        break;
    case WitnessReaction::Quiet: break;
    }
}

bool World::intimidated(const Witness& w, const std::string& place) {
    bool stopped = false;
    for (auto& r : reports_)
        if (!r.silenced && same(r.witness, w)) {
            r.silenced = true;
            stopped = true;
        }
    if (stopped) ++player_.silenced;
    standing(place).fear += 1;
    if (Person* p = person(w.person)) {
        if (p->temper == Temper::Proud || p->temper == Temper::Hothead) {
            // He kept quiet. He won't forget being made to.
            OffenseContext ctx;
            ctx.hold = place;
            recordOffense(p->id, Offense::Intimidate, ctx);
            recordOffense(p->id, Offense::Intimidate, ctx);
            if (stopped) log(EventKind::Grudge, std::format("{} kept quiet, but hates you for making him.", p->displayName()), { p->id }, p->outfit, kNoOutfit, place, true);
        } else if (stopped && p->outfit != kNoOutfit) {
            // Frightened enough to keep quiet, frightened enough to talk: a coward most of all.
            const float c = talkChance(*p, MercyOutcome::Rested) * (p->temper == Temper::Coward ? 2.0f : 1.0f);
            tellAbove(*p, c, 2, std::format("{}, frightened into talking", p->displayName()), "Frightened,");
        }
    }
    return stopped;
}

bool World::bribed(const Witness& w) {
    bool stopped = false;
    for (auto& r : reports_)
        if (!r.silenced && same(r.witness, w)) {
            r.silenced = true;
            stopped = true;
        }
    if (stopped) ++player_.silenced;
    // Paid once, he may sell a little more: a greedy man most readily.
    if (Person* p = person(w.person); stopped && p && p->outfit != kNoOutfit) {
        const float c = talkChance(*p, MercyOutcome::Softened) * (p->temper == Temper::Greedy ? 1.6f : 1.0f);
        tellAbove(*p, c, 1, std::format("{}, paid", p->displayName()), "For a little more coin,");
    }
    return stopped;
}

void World::reportsHourly() {
    if (reports_.empty()) return;
    for (auto& r : reports_) {
        if (r.silenced || now_ < r.due) continue;
        const Person* p = person(r.witness.person);
        if (p && !p->active()) {  // dead, jailed or gone before he got there
            r.silenced = true;
            continue;
        }
        r.silenced = true;  // done either way
        if (r.killCase) {    // a kill seen: he tells the dead man's people, not the guards (world_witness.cpp)
            killReported(r);
            continue;
        }
        ++player_.reported;
        const float sev = rules::crimeSeverity(r.crime);
        Standing& st = standing(r.place);
        st.infamy += 2 * sev;
        // Word spreads: his kin and friends in town hear it from him.
        std::vector<PersonId> heard;
        if (p) {
            for (const auto& b : p->bonds)
                if (Person* q = person(b.other); q && q->active() && b.kind != BondKind::Rival) {
                    q->regard = std::max(0.0f, q->regard - 5 * sev);
                    st.infamy += 0.5f;
                    heard.push_back(q->id);
                }
        }
        // Reputation: the crime is out now, firmly, in that hold. Repeat offenders with a bad name pay more.
        for (auto it = align_.deeds.rbegin(); it != align_.deeds.rend(); ++it)
            if (it->hidden && it->key == alignCrimeKey(r.crime) && now_ - it->hour <= 48) {
                alignmentFoundOut(it->id, r.hold.empty() ? r.place : r.hold, 1.0f);
                break;
            }
        if (onBounty && !r.hold.empty())
            onBounty(r.hold, static_cast<int>(std::lround(static_cast<float>(rules::reportBounty(r.crime)) * alignBountyScale())), rules::violent(r.crime));
        log(EventKind::PlayerDeed, std::format("{} told the guards of {} about your {}.", r.witness.name.empty() ? std::string("A witness") : r.witness.name, r.hold.empty() ? r.place : r.hold, toString(r.crime)),
            p ? std::vector<PersonId>{ p->id } : std::vector<PersonId>{}, p ? p->outfit : kNoOutfit, kNoOutfit, r.place, true);
    }
    std::erase_if(reports_, [](const PendingReport& r) { return r.silenced; });
}

// ---- kills and deeds ------------------------------------------------------------------------

// The town hears of it: only once someone knows it was the player (world_witness.cpp), and less if it is only talk.
void World::playerKilled(const Person& victim, const std::string& hold, float certainty) {
    const std::string place = hold.empty() ? victim.lastSeenHold : hold;
    if (place.empty()) return;
    const Outfit* o = outfit(victim.outfit);
    Standing& st = standing(place);
    if (victim.race == Race::Dragon) st.renown += 25 * certainty;
    else if (o && rules::lawful(o->kind)) {
        st.infamy += 4 * certainty;
        st.fear += 1 * certainty;
    } else if (!o || rules::outlaw(o->kind)) st.renown += 1.5f * certainty;
}

void World::dragonSlain(const std::string& hold) {
    if (!hold.empty()) standing(hold).renown += rules::kDragonRenown;
}

void World::deed(Deed d, const std::string& place, PersonId helped, const std::string& campName, int worth) {
    Standing& st = standing(place);
    st.renown += rules::deedRenown(d);
    switch (d) {
    case Deed::Rescue: ++player_.rescues; break;
    case Deed::Charity: ++player_.charity; break;
    case Deed::Healed: ++player_.heals; break;
    case Deed::CampCleared: ++player_.campsCleared; break;
    case Deed::Mercy: break;
    default: break;
    }
    {
        // Reputation: the one helped saw it (and the town will hear).
        static constexpr std::array<const char*, 5> keys{ "rescue", "charity", "healed", "camp_cleared", "spared" };
        AlignContext ctx;
        ctx.place = place;
        ctx.witnesses = 1;
        ctx.victim = helped;
        if (d == Deed::CampCleared) {  // by how many were in there and how hard they were
            const auto usual = data_.align.deeds.find("camp_cleared");
            if (worth > 0 && usual != data_.align.deeds.end() && usual->second.weight > 0) ctx.scale = static_cast<float>(worth) / usual->second.weight;
            if (!campName.empty()) ctx.what = "cleared out " + campName;
        }
        alignmentDeed(keys[static_cast<std::size_t>(d) % keys.size()], ctx);
    }
    if (Person* p = person(helped)) {
        const Offense k = d == Deed::Charity ? Offense::Coin : d == Deed::Mercy ? Offense::Mercy : Offense::Help;
        OffenseContext ctx;
        ctx.hold = place;
        recordOffense(p->id, k, ctx);
        if (d == Deed::Healed) healedAfter(*p);
        p->regard = std::min(100.0f, p->regard + (d == Deed::Rescue ? 40.0f : 10.0f));
        if (d == Deed::Rescue) {
            p->story.push_back({ dateOf(now_).year, "Was saved from death by a stranger, and has not forgotten.", now_ });
            log(EventKind::PlayerDeed, std::format("You saved {} in {}. Word gets around.", p->displayName(), place), { p->id }, p->outfit, kNoOutfit, place, true);
        }
    }
    if (d == Deed::CampCleared && !campName.empty()) {
        for (auto& c : camps_) {
            if (c.name != campName) continue;
            c.clearedUntil = now_ + std::int64_t{ 30 } * kHoursPerDay;
            st.renown += 5;
            if (Outfit* o = outfit(c.holder)) {
                o->playerHeat = std::min(100.0f, o->playerHeat + 15);
                log(EventKind::CampCleared, std::format("You drove {} out of {}.", o->name, c.name), {}, o->id, kNoOutfit, c.hold, true);
            }
        }
    }
}

void World::kindness(PersonId who, Offense kind, const std::string& place) {
    ++player_.kindnesses;
    {
        AlignContext ctx;
        ctx.place = place;
        ctx.witnesses = 1;
        alignmentDeed("kindness", ctx);
    }
    standing(place).renown += -rules::offenseWeight(kind) * 0.05f;
    Person* p = person(who);
    if (!p || !p->alive) return;
    const float before = p->grudge;
    OffenseContext ctx;
    ctx.hold = place;
    recordOffense(p->id, kind, ctx);  // kindness weighs negative: it softens a grudge
    if (before <= 0) p->regard = std::min(100.0f, p->regard - rules::offenseWeight(kind) * 0.5f);
}

// ---- the player's page ----------------------------------------------------------------------

void World::mainQuestProgress(const std::string& quest, int stage, bool completed) {
    for (int i = 0; i < static_cast<int>(data_.mainQuest.size()); ++i) {
        if (data_.mainQuest[static_cast<std::size_t>(i)].quest != quest) continue;
        // As the game has it, also when that is further back: until 0.1.7.1 every save was told it was at the last step.
        player_.mainQuestIndex = i;
        player_.mainQuestStage = stage;
        player_.mainQuestDone = completed;
        return;
    }
}

}  // namespace gb

namespace gb {

void World::visit(const std::string& hold) {
    if (!hold.empty() && hold != alignHold_) {
        // Reputation: deeds without a hold of their own happen here; and he hears what this hold makes of him (not
        // the first poll of a session with nowhere remembered, nor a border crossed back and forth).
        const bool moved = !alignHold_.empty();
        alignHold_ = hold;
        if (moved && alignmentOn() && settings_.alignAreaNotice && onAreaEntered) {
            const auto last = areaNoticed_.find(hold);
            if (last == areaNoticed_.end() || static_cast<float>(now_ - last->second) >= data_.align.areaNoticeHours) {
                areaNoticed_[hold] = now_;
                onAreaEntered(areaNotice(hold));
            }
        }
    }
    if (hold.empty() || std::ranges::find(player_.visited, hold) != player_.visited.end()) return;
    player_.visited.push_back(hold);
}

}  // namespace gb
