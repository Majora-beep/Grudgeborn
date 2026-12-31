// What the game's own quests do to the outfits: leaving Skyrim, coming back, scattering.
#include "gb/world.h"

#include "gb/calendar.h"

#include "rules.h"

#include <algorithm>
#include <format>

namespace gb {

// The leader a quest kills: the game's own (Madanach, Harkon, Miraak) while he still leads; never his successor, when a
// later stage of the same quest comes round again.
Person* World::questLeader(Outfit& o) {
    Person* l = person(o.leader);
    if (!l || !l->alive) return nullptr;
    return o.loreLeader.empty() || l->first == o.loreLeader ? l : nullptr;
}

void World::questStage(const std::string& quest, int stage, std::string_view onlyOutfit) {
    noteQuestStage(quest, stage);  // job gates (world_jobs.cpp)
    recruitQuestStage(quest, stage);  // battles the game's quests won (world_recruit.cpp)
    const std::string tag = std::format("{}:{}", quest, stage);
    for (auto& o : outfits_) {
        if (!onlyOutfit.empty() && o.key != onlyOutfit) continue;
        if (std::ranges::find(o.questsDone, tag) != o.questsDone.end()) continue;
        for (const auto& r : o.questRules) {
            if (r.quest != quest || r.stage != stage) continue;
            if (!r.global.empty() && onlyOutfit.empty()) continue;  // conditional: only when the game says it held
            o.questsDone.push_back(tag);
            if (!o.alive) break;
            switch (r.effect) {
            case QuestRule::Effect::Leave: leave(o, r); break;
            case QuestRule::Effect::Break: breakUp(o, r); break;
            case QuestRule::Effect::LeaderDies:
                if (Person* l = questLeader(o)) {
                    if (r.byPlayer) recordDeath(l->id, true, {});
                    else leaderFell(o, *l, r);
                }
                break;
            case QuestRule::Effect::LastStand:
                if (r.leaderDies)
                    if (Person* l = questLeader(o)) recordDeath(l->id, true, {});  // may already finish them
                if (o.alive && o.wipeable && o.fate.stage == WipeStage::Standing) enterLastStand(o, r.text);
                else if (o.alive && !r.text.empty()) log(EventKind::History, r.text, {}, o.id, kNoOutfit, {}, true);
                break;
            case QuestRule::Effect::Wipe:
                if (o.wipeable) wipeOut(o, false, r.text, 0.8f);  // the quest was the massacre (DBDestroy: kill everyone)
                else breakUp(o, r);  // not wipeable in the data: the quest still breaks the band in Skyrim
                break;
            }
            break;
        }
    }
    surgesCheck();  // world_surges.cpp
    powersQuestStage(quest, stage);
    if (onlyOutfit.empty()) allianceQuestStage(quest, stage);  // world_alliances.cpp: armistices and the like
}

// He fell in his own quest, and the game says who comes after him (Yamarz at the giants' grove; Gularzob). Nobody's blame.
void World::leaderFell(Outfit& o, Person& l, const QuestRule& r) {
    l.alive = false;
    l.deathHour = now_;
    l.goal = {};
    o.leader = kNoPerson;
    Person* next = nullptr;
    for (PersonId id : sortedIds(people_))
        if (Person& q = people_.at(id); !r.successor.empty() && q.first == r.successor && q.last.empty() && q.outfit == o.id && q.active()) next = &q;
    if (next) {
        next->tier = Tier::Leader;
        next->story.push_back({ dateOf(now_).year, std::format("Leads {}, after {}.", o.name, l.displayName()), now_ });
        o.leader = next->id;
    }
    log(EventKind::Death, r.text.empty() ? std::format("{} is dead.", l.displayName()) : r.text, { l.id }, o.id, kNoOutfit, l.lastSeenHold);
    kinHearOfDeath(l, false);
    titleHolderDied(l, false);
    jobsOnDeath(l.id, false);
    raidsOnDeath(l.id, false);
    membershipOnDeath(l.id, false);
    chainOfCommand(o);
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
    if (!survivors.empty() && rng_.chance(r.avengerChance)) avenger = pickAvenger(survivors);
    for (PersonId id : survivors) {
        Person& p = people_.at(id);
        if (id == avenger) {
            swearVengeance(p, o);
        } else {
            p.quit = true;  // went home
            p.lastSeenHold = r.awayTo;
        }
    }
}

}  // namespace gb
