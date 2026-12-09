// What the game's own quests do to the outfits: leaving Skyrim, coming back, scattering.
#include "gb/world.h"

#include "gb/calendar.h"

#include "rules.h"

#include <algorithm>
#include <format>

namespace gb {

void World::questStage(const std::string& quest, int stage) {
    noteQuestStage(quest, stage);  // job gates (world_jobs.cpp)
    const std::string tag = std::format("{}:{}", quest, stage);
    for (auto& o : outfits_) {
        if (std::ranges::find(o.questsDone, tag) != o.questsDone.end()) continue;
        for (const auto& r : o.questRules) {
            if (r.quest != quest || r.stage != stage) continue;
            o.questsDone.push_back(tag);
            if (!o.alive) break;
            if (r.effect == QuestRule::Effect::Leave) leave(o, r);
            else breakUp(o, r);
            break;
        }
    }
}

// Sided with them: they go home with what they came for, owe the player nothing, and come back in time.
void World::leave(Outfit& o, const QuestRule& r) {
    for (auto& w : wars_)
        if (w.running() && (w.attacker == o.id || w.defender == o.id)) endWar(w, std::format("{} left Skyrim", o.name));
    const int days = r.awayDaysMax > 0 ? rng_.range(r.awayDaysMin, r.awayDaysMax) : 0;
    o.awayUntil = days > 0 ? now_ + std::int64_t{ days } * kHoursPerDay : -1;
    o.awayTo = r.awayTo;
    o.playerHeat = 0;
    std::vector<PersonId> who = roster(o.id);
    for (PersonId id : who) {
        Person& p = people_.at(id);
        p.lastSeenHold = r.awayTo;
        p.grudge = 0;  // the player did them a service
        updateHate(p);
    }
    log(EventKind::History, r.text.empty() ? std::format("{} left Skyrim for {}.", o.name, r.awayTo) : r.text, who, o.id, kNoOutfit, {}, true);
}

void World::returns() {
    for (auto& o : outfits_) {
        if (!o.alive || o.awayUntil <= 0 || now_ < o.awayUntil) continue;
        const QuestRule* rule = nullptr;
        for (const auto& r : o.questRules)
            if (r.effect == QuestRule::Effect::Leave && std::ranges::find(o.questsDone, std::format("{}:{}", r.quest, r.stage)) != o.questsDone.end())
                rule = &r;
        o.awayUntil = 0;
        o.awayTo.clear();
        if (rule && !rule->returnHolds.empty()) o.holds = rule->returnHolds;
        o.lastShakeup = 0;  // seats refilled at the next shake-up: some stayed home, new blades came along
        std::vector<PersonId> who = roster(o.id);
        for (PersonId id : who)
            if (!o.holds.empty()) people_.at(id).lastSeenHold = rng_.pick(o.holds);
        log(EventKind::History, rule && !rule->returnText.empty() ? rule->returnText : std::format("{} are back in Skyrim.", o.name), who, o.id, kNoOutfit,
            o.holds.empty() ? std::string{} : o.holds.front(), false);
    }
}

// Their leader beaten (usually by the player): the band in Skyrim is finished. Some fell with him, the rest scatter home,
// and sometimes one of them stays behind with a score to settle.
void World::breakUp(Outfit& o, const QuestRule& r) {
    for (auto& w : wars_)
        if (w.running() && (w.attacker == o.id || w.defender == o.id)) endWar(w, std::format("{} broke", o.name));
    std::vector<PersonId> who = roster(o.id);
    std::vector<PersonId> survivors;
    for (PersonId id : who) {
        Person& p = people_.at(id);
        if (id == o.leader || rng_.chance(0.5f)) {  // the leader and about half fell where he did
            p.alive = false;
            p.deathHour = now_;
            p.goal = {};
        } else {
            survivors.push_back(id);
        }
    }
    o.alive = false;
    o.leader = kNoPerson;
    o.men = 0;
    log(EventKind::Death, r.text.empty() ? std::format("{} in Skyrim are no more.", o.name) : r.text, who, o.id, kNoOutfit, {}, true);

    PersonId avenger = kNoPerson;
    if (!survivors.empty() && rng_.chance(r.avengerChance)) {
        // The one most likely to hold a grudge: hotheads and the proud first, then rank.
        std::ranges::sort(survivors, [&](PersonId a, PersonId b) {
            auto score = [&](const Person& p) {
                return (p.temper == Temper::Hothead || p.temper == Temper::Proud ? 10 : 0) + (p.temper == Temper::Coward ? -10 : 0) - static_cast<int>(p.tier);
            };
            return score(people_.at(a)) > score(people_.at(b));
        });
        avenger = survivors.front();
    }
    for (PersonId id : survivors) {
        Person& p = people_.at(id);
        if (id == avenger) {
            p.metPlayer = true;
            p.grudge = std::max(p.grudge, rules::breakingPoint(p.temper) + 45);
            p.story.push_back({ dateOf(now_).year, std::format("Swore to avenge {} on the one who broke {}.", o.loreLeader.empty() ? "his captain" : o.loreLeader, o.name) });
            updateHate(p);
        } else {
            p.quit = true;  // went home
            p.lastSeenHold = r.awayTo;
        }
    }
}

}  // namespace gb
