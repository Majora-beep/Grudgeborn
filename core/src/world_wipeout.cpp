// Wiped out by the player. Some outfits (outfits.json "wipeable") can be destroyed, but only by the player: the sim
// wears them down and never finishes them. The player's losses send one into its last stand; killing the last of
// them or clearing its last camp ends it. Then the world answers: a headline, enemies grateful and allies bitter,
// kin who swear vengeance, empty ground that rivals fight over, and whatever the data says follows (hit squads from
// Alinor, a calmer Reach, a Prince who notices). See docs/DESIGN.md "Wiped out by the player".
#include "gb/calendar.h"
#include "gb/world.h"

#include "rules.h"

#include <algorithm>
#include <cmath>
#include <format>

namespace gb {

namespace {

constexpr std::int64_t days(int n) { return std::int64_t{ n } * kHoursPerDay; }

int startStrength(const OutfitDef& d) { return d.startMen + d.officers + d.soldiers + 1; }

std::string joinHolds(const std::vector<std::string>& holds) {
    std::string s;
    for (std::size_t i = 0; i < holds.size() && i < 3; ++i) s += (i == 0 ? "" : i + 1 == std::min<std::size_t>(holds.size(), 3) ? " and " : ", ") + holds[i];
    return s.empty() ? "Skyrim" : s;
}

// Sentence case for lines that start with an outfit's name ("the Forsworn are broken" -> "The Forsworn are broken").
std::string cap(std::string s) {
    if (!s.empty() && s[0] >= 'a' && s[0] <= 'z') s[0] = static_cast<char>(s[0] - 'a' + 'A');
    return s;
}

}  // namespace

// ---- who may die, how strong -------------------------------------------------------------------

int World::strength(const Outfit& o) const { return std::max(0, o.men) + static_cast<int>(roster(o.id).size()); }

int World::lastStandAt(const Outfit& o) const {
    const int start = o.id < data_.outfits.size() ? startStrength(data_.outfits[o.id]) : 20;
    return std::max(o.wipe.floorMen + o.wipe.floorSeats + 1, static_cast<int>(std::ceil(static_cast<float>(start) * o.wipe.lastStandBelow)));
}

bool World::shieldedFromSim(const Person& p) const {
    if (untouchable(p)) return true;
    const Outfit* o = outfit(p.outfit);
    if (!o || !o->wipeable || !o->alive || !p.active()) return false;
    if (o->lastStand()) return true;  // the player broke them; only the player finishes them
    int seats = 0;
    for (const auto& [id, q] : people_)
        if (q.outfit == o->id && q.active() && ++seats > o->wipe.floorSeats) return false;
    return true;
}

// ---- the player's blows ---------------------------------------------------------------------------

void World::playerLoss(Outfit& o, int count) {
    if (!o.wipeable || !o.alive || o.away() || count <= 0) return;
    o.fate.playerLosses += count;
    if (o.fate.stage == WipeStage::Standing) {
        // Under the line, and the player did real damage (not one lucky kill on an outfit the wars had already bled).
        const int start = o.id < data_.outfits.size() ? startStrength(data_.outfits[o.id]) : 20;
        // Or only the game's own are left (Maven and her children, world_lore.cpp): the sim can take no more from them,
        // so they are as broken as they get until the player kills them himself.
        const bool onlyLore = o.men <= 0 && std::ranges::all_of(roster(o.id), [&](PersonId id) { return untouchable(people_.at(id)); });
        if ((strength(o) < lastStandAt(o) || onlyLore) && o.fate.playerLosses >= std::max(3, start / 5)) enterLastStand(o, {});
    } else if (o.lastStand() && roster(o.id).empty()) {
        // The last of the named are dead. With a base, clearing it is the last thing to do; without one, that was it.
        const int base = baseOf(o);
        if (base < 0) {
            wipeOut(o, false, {});
        } else if (!o.fate.cornered) {
            o.fate.cornered = true;
            const Camp& c = camps_[static_cast<std::size_t>(base)];
            log(EventKind::LastStand, cap(std::format("{} have no one left to lead them. What remains is holed up in {}: clear it and they are finished.", o.name, c.name)),
                {}, o.id, kNoOutfit, c.hold, true);
        }
    }
}

int World::baseOf(const Outfit& o) const {
    if (!o.lastStand() || o.fate.lastCamp.empty()) return -1;
    for (std::size_t c = 0; c < camps_.size(); ++c)
        if (camps_[c].name == o.fate.lastCamp && camps_[c].holder == o.id) return static_cast<int>(c);
    return -1;
}

void World::recordUnnamedKill(OutfitId oid, const std::string& hold) {
    Outfit* o = outfit(oid);
    if (!o || !o->alive || o->away()) return;  // a remnant of a dead outfit, or one gone from Skyrim
    const float heatBefore = o->playerHeat;
    membershipOnKill(oid, nullptr);  // world_membership.cpp: one of its men dead by the player's hand
    o->playerHeat = std::min(100.0f, o->playerHeat + rules::killHeat(Tier::Soldier) * 0.5f);
    alliesHearOfPlayer(oid, o->playerHeat - heatBefore);  // world_alliances.cpp
    notePlayerHit(oid);
    if (o->men > 0) {
        --o->men;
        playerLoss(*o, 1);
        return;
    }
    if (!o->wipeable) return;  // the endless ones always have more men somewhere
    // No unnamed men left: the dead man was one of the named. The lowest first; never a lore leader, who is a person in
    // the game and has to be killed himself.
    auto r = roster(oid);
    std::erase_if(r, [&](PersonId id) { return untouchable(people_.at(id)); });
    if (!r.empty()) recordDeath(r.back(), true, hold);
    else playerLoss(*o, 1);
}

void World::playerClearedCamp(std::size_t idx) { campCleared(static_cast<int>(idx), true); }  // world_camps.cpp does the rest

// The player cleared one of a wipeable outfit's camps (not its last base): a share of its strength fell there. Men first,
// then the named below the officers. Returns how many fell.
int World::wipeableCampLoss(Outfit& o, const std::string& hold) {
    int loss = std::max(1, static_cast<int>(std::lround(static_cast<float>(strength(o)) * o.wipe.campLoss)));
    const int men = std::min(o.men, loss);
    o.men -= men;
    loss -= men;
    int fell = men;
    const OutfitId oid = o.id;
    playerLoss(o, men);
    for (; loss > 0 && outfit(oid)->alive; --loss) {
        auto r = roster(oid);
        std::erase_if(r, [&](PersonId id) { return untouchable(people_.at(id)) || people_.at(id).tier < Tier::Soldier; });
        if (r.empty()) break;
        recordDeath(r.back(), true, hold);
        ++fell;
    }
    return fell;
}

Person* World::loreLeaderNamed(std::string_view gameName) {
    if (gameName.empty()) return nullptr;
    // The game may add a title the data leaves off: "Chief Yamarz", "Jarl Elisif"...
    // ...or the data one the game leaves off: "Skald the Elder" is plain "Skald" in the game.
    const auto same = [&](std::string_view name) {
        if (name.empty()) return false;
        if (gameName == name) return true;
        if (gameName.size() > name.size() && gameName.ends_with(name) && gameName[gameName.size() - name.size() - 1] == ' ') return true;
        return name.size() > gameName.size() && name.starts_with(gameName) && name[gameName.size()] == ' ';
    };
    for (auto& o : outfits_) {
        Person* l = person(o.leader);
        if (l && l->alive && !o.loreLeader.empty() && same(o.loreLeader) && l->first == o.loreLeader) return l;
    }
    for (PersonId id : sortedIds(people_))  // id order: a loaded world finds the same one (world.h)
        if (Person& p = people_.at(id); p.lore && p.alive && same(p.first)) return &p;
    return nullptr;
}

void World::disownLore(std::uint32_t gameRef) {
    Person* p = gameRef ? personByGameRef(gameRef) : nullptr;
    if (!p || !isLore(*p)) return;
    p->gameRef = 0;
    p->metPlayer = false;
}

// ---- the last stand ----------------------------------------------------------------------------------

void World::enterLastStand(Outfit& o, const std::string& why) {
    if (!o.wipeable || !o.alive || o.fate.stage != WipeStage::Standing) return;
    o.fate.stage = WipeStage::LastStand;
    o.fate.since = now_;
    o.fate.formerHolds = o.holds;
    for (auto& w : wars_)
        if (w.running() && (w.attacker == o.id || w.defender == o.id)) endWar(w, std::format("{} went to ground", o.name));
    o.agenda = Agenda::Hold;
    o.agendaTarget = kNoOutfit;

    // Pull back to one camp (the treasury if it still holds it) and abandon the rest.
    int last = -1;
    for (std::size_t c = 0; c < camps_.size(); ++c) {
        if (camps_[c].holder != o.id || camps_[c].clearedUntil > now_) continue;
        if (last < 0 || (camps_[c].treasury && !camps_[static_cast<std::size_t>(last)].treasury)) last = static_cast<int>(c);
    }
    std::string hold = o.holds.empty() ? std::string{} : o.holds.front();
    for (std::size_t c = 0; c < camps_.size(); ++c) {
        if (camps_[c].holder != o.id || static_cast<int>(c) == last) continue;
        camps_[c].holder = kNoOutfit;
        camps_[c].treasury = camps_[c].supplies = false;
        vacancies_.push_back({ camps_[c].hold, static_cast<int>(c), o.id, now_, kNoOutfit, false });
    }
    ensureCampDuties();  // they carry their strongbox and supplies back to the camp they keep (world_camps.cpp)
    if (last >= 0) {
        const Camp& c = camps_[static_cast<std::size_t>(last)];
        o.fate.lastCamp = c.name;
        if (!c.hold.empty()) {
            hold = c.hold;
            o.holds = { c.hold };
        }
    }
    for (PersonId id : roster(o.id))
        if (!hold.empty()) people_.at(id).lastSeenHold = hold;

    if (rng_.chance(o.wipe.strikeChance)) o.fate.strikeAt = now_ + days(rng_.range(1, 3));
    if (!o.wipe.fleeTo.empty() && rng_.chance(o.wipe.fleeChance)) o.fate.fleeAt = now_ + days(rng_.range(o.wipe.fleeDaysMin, o.wipe.fleeDaysMax));

    std::string text = !why.empty() ? why : o.wipe.lastStandText;
    if (text.empty())
        text = cap(o.fate.lastCamp.empty() ? std::format("{} are broken. What is left of them has gone to ground.", o.name)
                                           : std::format("{} are broken. What is left of them has pulled back to {}, their last hold.", o.name, o.fate.lastCamp));
    log(EventKind::LastStand, text, roster(o.id), o.id, kNoOutfit, hold, true);
}

// ---- the end of an outfit -----------------------------------------------------------------------------

PersonId World::pickAvenger(std::vector<PersonId>& survivors) {
    // The one most likely to hold a grudge: hotheads and the proud first, then rank.
    std::ranges::sort(survivors, [&](PersonId a, PersonId b) {
        auto score = [&](const Person& p) {
            return (p.temper == Temper::Hothead || p.temper == Temper::Proud ? 10 : 0) + (p.temper == Temper::Coward ? -10 : 0) - static_cast<int>(p.tier);
        };
        return score(people_.at(a)) > score(people_.at(b));
    });
    return survivors.empty() ? kNoPerson : survivors.front();
}

void World::swearVengeance(Person& p, const Outfit& o) {
    p.metPlayer = true;
    p.quit = false;
    p.grudge = std::max(p.grudge, rules::breakingPoint(p.temper) + 45);
    p.story.push_back({ dateOf(now_).year, std::format("Swore to avenge {} on the one who broke {}.", o.loreLeader.empty() ? "his captain" : o.loreLeader, o.name), now_ });
    updateHate(p);
}

void World::wipeOut(Outfit& o, bool fled, const std::string& why, float fallShare) {
    if (!o.alive) return;
    if (o.fate.formerHolds.empty()) o.fate.formerHolds = o.holds;
    o.fate.stage = WipeStage::Wiped;
    o.fate.wipedHour = now_;
    o.fate.byPlayer = true;
    o.fate.fled = fled;
    o.fate.strikeAt = o.fate.fleeAt = 0;
    for (auto& w : wars_)
        if (w.running() && (w.attacker == o.id || w.defender == o.id)) endWar(w, std::format("{} are no more", o.name));

    // The final blow: some fall (the leader with them), the rest scatter or leave.
    std::vector<PersonId> survivors;
    std::vector<PersonId> last = roster(o.id);
    for (PersonId id : last) {
        Person& p = people_.at(id);
        if (!fled && (id == o.leader || rng_.chance(fallShare))) {
            p.alive = false;
            p.deathHour = now_;
            p.goal = {};
            ++o.fate.playerLosses;
        } else {
            survivors.push_back(id);
        }
    }
    o.alive = false;
    o.leader = kNoPerson;
    o.men = 0;
    o.awayTo = fled ? o.wipe.fleeTo : std::string{};

    std::string text = !why.empty() ? why : fled ? o.wipe.fledText : o.wipe.wipedText;
    if (text.empty())
        text = fled ? std::format("What was left of {} fled Skyrim for {}. You drove them out.", o.name, o.wipe.fleeTo.empty() ? "abroad" : o.wipe.fleeTo)
                    : cap(std::format("{} are no more. You wiped them out.", o.name));
    log(EventKind::WipedOut, text, last, o.id, kNoOutfit, o.fate.formerHolds.empty() ? std::string{} : o.fate.formerHolds.front(), true);

    // Survivors quit the life; kin of the dead (inside the outfit or out) take it hard, and a few swear vengeance.
    std::vector<PersonId> mourners = fled ? std::vector<PersonId>{} : survivors;
    for (auto& [id, q] : people_) {
        if (!q.alive || q.outfit == o.id || std::ranges::find(mourners, id) != mourners.end()) continue;
        const bool kin = std::ranges::any_of(q.bonds, [&](const Bond& b) {
            const Person* d = person(b.other);
            return b.kind != BondKind::Rival && d && !d->alive && d->outfit == o.id;
        });
        if (kin) mourners.push_back(id);
    }
    for (PersonId id : mourners) {
        Person& q = people_.at(id);
        q.memories.push_back({ now_, std::format("the fall of {}", o.name), 1.5f });
        q.metPlayer = true;
        q.grudge += 10 * settings_.grudgeScale;
    }
    int avengers = 0;
    if (!mourners.empty()) {
        pickAvenger(mourners);  // sorts: the likeliest first
        for (PersonId id : mourners) {
            if (avengers >= o.wipe.maxAvengers) break;
            if (!rng_.chance(o.wipe.avengerChance)) continue;
            swearVengeance(people_.at(id), o);
            ++avengers;
        }
    }
    for (PersonId id : survivors) {
        Person& p = people_.at(id);
        if (p.nemesis && p.goal.kind == GoalKind::Revenge && !fled) continue;  // stays, for vengeance
        p.quit = true;
        if (fled) p.lastSeenHold = o.wipe.fleeTo;
    }
    alliesAvengeWipeout(o, survivors, fled);  // allies mourn, swear, and take in a few (world_alliances.cpp)

    // Its ground and camps open up.
    for (std::size_t c = 0; c < camps_.size(); ++c) {
        if (camps_[c].holder != o.id) continue;
        camps_[c].holder = kNoOutfit;
        camps_[c].treasury = camps_[c].supplies = false;
        vacancies_.push_back({ camps_[c].hold, static_cast<int>(c), o.id, now_, kNoOutfit, false });
    }
    for (const auto& h : o.fate.formerHolds) {
        const bool listed = std::ranges::any_of(vacancies_, [&](const Vacancy& v) { return !v.closed && v.from == o.id && v.hold == h; });
        if (!listed) vacancies_.push_back({ h, -1, o.id, now_, kNoOutfit, false });
    }
    if (o.wipe.resurgence) o.fate.resurgeAt = now_ + days(kDaysPerYear * rng_.range(o.wipe.resurgeYearsMin, o.wipe.resurgeYearsMax));

    Wipeout rec;
    rec.outfit = o.id;
    rec.key = o.key;
    rec.name = o.name;
    rec.hour = now_;
    rec.fled = fled;
    rec.fledTo = fled ? o.wipe.fleeTo : std::string{};
    rec.holds = o.fate.formerHolds;
    rec.prince = o.wipe.prince;
    rec.fallen = o.fate.playerLosses;
    rec.renown = std::min(100, 20 + rec.fallen);
    rec.fear = std::min(100, rec.fallen * 2);
    rec.headline = !o.wipe.headline.empty() ? o.wipe.headline
                   : fled                    ? std::format("{} DRIVEN FROM SKYRIM", o.name)
                                             : std::format("{} WIPED OUT", o.name);
    rec.rumours = o.wipe.rumours;
    if (rec.rumours.empty()) rec.rumours.push_back(std::format("They say there's not one of {} left alive in {}.", o.name, joinHolds(rec.holds)));
    worldResponds(o, rec);
    earnTitles(o, rec);
    wipeouts_.push_back(std::move(rec));
    if (onWipeout) onWipeout(wipeouts_.back());
}

// ---- the world answers ------------------------------------------------------------------------------------

void World::worldResponds(Outfit& o, Wipeout& rec) {
    // Enemies grow fond of the player by how much they hated the fallen; allies and patrons grow to hate him.
    struct Change {
        OutfitId id;
        float by;
    };
    std::vector<Change> changes;
    auto listed = [](const std::vector<std::string>& keys, const std::string& key) { return std::ranges::find(keys, key) != keys.end(); };
    // How much they hated (or loved) it: today's relation, or the old stance from the data when that runs deeper (six
    // years of quiet let relations drift toward neutral; the Reach hasn't forgotten what the Forsworn are).
    auto stance = [&](const Outfit& x) {
        float seed = rules::defaultRelation(o, x);
        for (const auto& [pair, value] : data_.relations)
            if ((pair.first == o.key && pair.second == x.key) || (pair.first == x.key && pair.second == o.key)) seed = value;
        const float live = relationValue(o.id, x.id);
        return std::abs(live) > std::abs(seed) ? live : seed;
    };
    for (auto& x : outfits_) {
        if (x.id == o.id || !x.present()) continue;
        const float r = stance(x);
        float warm = 0;
        if (r <= -15) warm = std::min(50.0f, -r * 0.5f);
        else if (r >= 20) warm = -std::min(60.0f, r * 0.6f);
        if (listed(o.wipe.grateful, x.key)) warm += 30;
        if (listed(o.wipe.patrons, x.key)) warm -= 40;
        if (warm == 0) continue;
        x.regard = std::clamp(x.regard + warm, -100.0f, 100.0f);
        if (warm > 0) x.playerHeat = std::max(0.0f, x.playerHeat - warm * 0.6f);
        else x.playerHeat = std::min(100.0f, x.playerHeat - warm * 1.3f);
        changes.push_back({ x.id, warm });
    }
    std::ranges::sort(changes, [](const Change& a, const Change& b) { return a.by > b.by; });
    for (std::size_t i = 0; i < changes.size() && i < 2 && changes[i].by > 0; ++i) {
        const Outfit& x = outfits_[changes[i].id];
        const bool hold = x.kind == OutfitKind::Army && x.holds.size() == 1;
        log(EventKind::PlayerDeed, std::format("{} {}, they drink to your name: you rid them of {}.", hold ? "In" : "Among", x.name, o.name), {}, x.id, o.id, {}, true);
    }
    for (const auto& c : changes)
        if (c.by < 0) rec.foes.push_back(outfits_[c.id].key);
    for (std::size_t i = 0, shown = 0; i < changes.size() && shown < 2; ++i) {
        const Change& c = changes[changes.size() - 1 - i];
        if (c.by >= 0) break;
        log(EventKind::Grudge, cap(std::format("{} will not forgive what you did to {}.", outfits_[c.id].name, o.name)), {}, c.id, o.id, {}, true);
        ++shown;
    }

    // The holds it preyed on: renown and fear. Their own guard thinks better of the player (town reputation reads the record).
    for (const auto& h : rec.holds) {
        for (auto& x : outfits_)
            if (x.present() && x.kind == OutfitKind::Army && x.holds.size() == 1 && x.holds[0] == h) x.regard = std::min(100.0f, x.regard + 15.0f);
    }
    if (!rec.holds.empty())
        log(EventKind::PlayerDeed, std::format("Word of it runs through {}. Some call you a hero; most are just afraid of you.", joinHolds(rec.holds)), {}, o.id,
            kNoOutfit, rec.holds.front(), true);
    if (!rec.prince.empty())
        log(EventKind::History, std::format("Somewhere beyond Mundus, {} has taken notice of what you did to {}.", rec.prince, o.name), {}, o.id, kNoOutfit, {}, true);

    // Whatever the data says follows this one in particular.
    rec.nextAt.assign(o.wipe.aftermath.size(), 0);
    rec.left.assign(o.wipe.aftermath.size(), 0);
    for (std::size_t i = 0; i < o.wipe.aftermath.size(); ++i) {
        const Aftermath& a = o.wipe.aftermath[i];
        switch (a.kind) {
        case Aftermath::Kind::Text:
            if (!a.text.empty()) log(EventKind::History, a.text, {}, o.id, kNoOutfit, {}, true);
            break;
        case Aftermath::Kind::Strengthen:
            if (Outfit* x = outfitByKey(a.outfit); x && x->present()) {
                x->men += a.men;
                x->menCap += a.men;
                x->supplies = std::clamp(x->supplies + a.supplies, 0, 100);
                if (!a.text.empty()) log(EventKind::History, a.text, {}, x->id, o.id, x->holds.empty() ? std::string{} : x->holds.front(), true);
            }
            break;
        case Aftermath::Kind::SetGlobal:
            if (onGameGlobal && !a.global.empty()) onGameGlobal(a.global, a.value);
            if (!a.text.empty()) log(EventKind::History, a.text, {}, o.id, kNoOutfit, {}, true);
            break;
        case Aftermath::Kind::HitSquads:
            rec.nextAt[i] = now_ + days(rng_.range(a.afterDaysMin, std::max(a.afterDaysMin, a.afterDaysMax)));
            rec.left[i] = a.times;
            break;
        }
    }
}

// ---- titles ------------------------------------------------------------------------------------------------

void World::earnTitles(const Outfit& o, Wipeout& rec) {
    rec.title = !o.wipe.title.empty() ? o.wipe.title : std::format("Bane of {}", o.name);
    rec.foeTitle = !o.wipe.foeTitle.empty() ? o.wipe.foeTitle : std::format("Butcher of {}", o.name);
    earnedTitles_.push_back({ rec.title, rec.foeTitle, o.key, rec.holds, rec.foes, now_ });
    log(EventKind::PlayerDeed, std::format("In {} they have started calling you {}.", joinHolds(rec.holds), rec.title), {}, o.id, kNoOutfit,
        rec.holds.empty() ? std::string{} : rec.holds.front(), true);
    if (!rec.foes.empty()) {
        const Outfit* f = outfitByKey(rec.foes.front());
        log(EventKind::Grudge, std::format("To {} and the kin of the dead, you are {}.", f ? f->name : std::string{ "its friends" }, rec.foeTitle), {}, f ? f->id : kNoOutfit,
            o.id, {}, true);
    }

    // Milestones: so many wipe-outs, or a whole kind of foe gone (every Daedric cult, every stronghold).
    int wiped = 0;
    for (const auto& x : outfits_) wiped += x.wipedByPlayer();
    for (const auto& rule : data_.wipeTitles) {
        if (std::ranges::any_of(earnedTitles_, [&](const EarnedTitle& t) { return t.outfitKey.empty() && t.title == rule.title; })) continue;
        bool earned = false;
        if (rule.count > 0) {
            earned = wiped >= rule.count;
        } else if (!rule.all.empty()) {
            int present = 0, gone = 0;
            for (const auto& key : rule.all) {
                const Outfit* x = outfitByKey(key);
                if (!x) continue;  // not in this load order
                ++present;
                gone += x->wipedByPlayer();
            }
            earned = present >= 2 && gone == present && std::ranges::find(rule.all, o.key) != rule.all.end();
        }
        if (!earned) continue;
        earnedTitles_.push_back({ rule.title, {}, {}, {}, {}, now_ });
        log(EventKind::PlayerDeed, !rule.text.empty() ? rule.text : std::format("All Skyrim talks of it: they call you {}.", rule.title), {}, o.id, kNoOutfit, {}, true);
    }
}

std::string World::titleFor(const std::string& hold, OutfitId speaker) const {
    const Outfit* sp = outfit(speaker);
    for (auto it = earnedTitles_.rbegin(); it != earnedTitles_.rend(); ++it)
        if (sp && !it->foeTitle.empty() && std::ranges::find(it->foes, sp->key) != it->foes.end()) return it->foeTitle;
    for (auto it = earnedTitles_.rbegin(); it != earnedTitles_.rend(); ++it)
        if (!it->outfitKey.empty() && std::ranges::find(it->holds, hold) != it->holds.end()) return it->title;
    for (auto it = earnedTitles_.rbegin(); it != earnedTitles_.rend(); ++it)
        if (it->outfitKey.empty()) return it->title;
    return {};
}

// ---- days after ----------------------------------------------------------------------------------------------

void World::wipeDaily() {
    for (auto& o : outfits_) {
        if (o.alive && o.lastStand()) {
            if (o.men > 0 && rng_.chance(0.3f)) --o.men;  // the unnamed slip away in the night
            if (o.fate.fleeAt && now_ >= o.fate.fleeAt) wipeOut(o, true, {});
        } else if (!o.alive && o.fate.stage == WipeStage::Wiped && o.wipe.resurgence && o.fate.resurgeAt && now_ >= o.fate.resurgeAt) {
            resurge(o);
        }
    }
}

void World::vacancyDaily() {
    for (std::size_t vi = 0; vi < vacancies_.size(); ++vi) {
        if (vacancies_[vi].closed) continue;
        const Vacancy v = vacancies_[vi];  // copy: startWar and log don't touch vacancies_, but keep it simple
        const Outfit* from = outfit(v.from);
        const std::string fromName = from ? from->name : std::string{ "the fallen" };
        const std::string place = v.camp >= 0 ? camps_[static_cast<std::size_t>(v.camp)].name : std::format("the ground in {}", v.hold);
        if (v.camp >= 0 && camps_[static_cast<std::size_t>(v.camp)].holder != kNoOutfit) {  // someone else already took it
            vacancies_[vi].closed = true;
            continue;
        }
        if (!rng_.chance(0.2f)) {
            if (now_ - v.since >= days(30)) {
                vacancies_[vi].closed = true;
                log(EventKind::CampTaken, std::format("Bandits have moved into {}, left empty by the fall of {}.", place, fromName), {}, kNoOutfit, v.from, v.hold);
            }
            continue;
        }
        // Who moves in: neighbours on that ground, the hungry, the ones who hated the fallen most.
        std::vector<OutfitId> pool;
        std::vector<float> w;
        for (const auto& x : outfits_) {
            if (!x.present() || x.lastStand() || x.id == v.from || x.kind == OutfitKind::Brood || x.kind == OutfitKind::Horde) continue;
            if (!onGround(x, v.hold)) continue;  // Solstheim's outfits keep to the island
            const bool there = std::ranges::find(x.holds, v.hold) != x.holds.end();
            // Who takes ground at all: gangs, clans, cults, the covert ones who aren't a guild in all but name, and an
            // army only on its own ground (the hold garrisons a redoubt). Guilds and families don't seize camps.
            const bool takes = x.kind == OutfitKind::Gang || x.kind == OutfitKind::Clan || x.kind == OutfitKind::Cult ||
                               (x.kind == OutfitKind::Covert && !x.provokedOnly) || (x.kind == OutfitKind::Army && there);
            if (!takes) continue;
            if (v.camp < 0 && (there || x.agenda != Agenda::Expand)) continue;  // open ground: newcomers out to grow
            if (v.camp >= 0 && !there && x.agenda != Agenda::Expand) continue;  // a camp: neighbours, or the hungry from further off
            float weight = there ? 1.5f : 0.5f;
            if (x.agenda == Agenda::Expand) weight += 1.0f;
            if (x.kind == OutfitKind::Gang || x.kind == OutfitKind::Clan || x.kind == OutfitKind::Cult) weight += 0.5f;
            if (x.kind == OutfitKind::Army && x.holds.size() == 1) weight += 0.8f;  // the hold's own guard
            weight += std::max(0.0f, -relationValue(v.from, x.id) / 100.0f);
            if (v.hold == "Solstheim" && !there) weight = 0;  // nobody crosses the sea for it
            if (weight <= 0) continue;
            pool.push_back(x.id);
            w.push_back(weight);
        }
        if (pool.empty()) continue;
        Outfit& taker = outfits_[pool[rng_.weighted(w)]];
        vacancies_[vi].takenBy = taker.id;
        vacancies_[vi].closed = true;
        if (v.camp >= 0) {
            camps_[static_cast<std::size_t>(v.camp)].holder = taker.id;
            ensureCampDuties();  // a camp changing hands gets its strongbox, supplies and the men who know (a save's load would do it otherwise)
        }
        const bool newGround = !v.hold.empty() && std::ranges::find(taker.holds, v.hold) == taker.holds.end();
        if (newGround) taker.holds.push_back(v.hold);
        log(EventKind::CampTaken, cap(std::format("{} moved into {}, left empty by the fall of {}.", taker.name, place, fromName)), {}, taker.id, v.from, v.hold);

        // Someone else on that ground who hates the newcomer may fight for it.
        for (auto& rival : outfits_) {
            if (rival.id == taker.id || !rival.present() || rival.lastStand() || rival.kind == OutfitKind::Brood || rival.kind == OutfitKind::Horde) continue;
            if (std::ranges::find(rival.holds, v.hold) == rival.holds.end()) continue;
            if (!taker.storyWar.empty() && taker.storyWar == rival.storyWar) continue;
            Relation& r = relation(taker.id, rival.id);
            if (r.value > -30 || warBetween(taker.id, rival.id) || r.truceUntil > now_ || rival.supplies < 25) continue;
            if (!rng_.chance(0.4f * warWeariness(rival.id))) continue;
            r.grievance += 10;
            startWar(rival.id, taker.id, v.hold);
            log(EventKind::Flashpoint, cap(std::format("{} won't stand for {} in {}: war over the ground {} left.", rival.name, taker.name, v.hold, fromName)), {},
                rival.id, taker.id, v.hold);
            break;
        }
    }
}

// Off unless the data turns it on: years later a new movement rises under the old name (new leader, new people).
void World::resurge(Outfit& o) {
    const OutfitDef* def = o.id < data_.outfits.size() ? &data_.outfits[o.id] : nullptr;
    o.alive = true;
    o.fate.stage = WipeStage::Standing;
    o.fate.resurgeAt = 0;
    ++o.fate.resurgences;
    o.fate.playerLosses = 0;
    o.fate.struck = false;
    o.fate.strikeAt = o.fate.fleeAt = 0;
    o.fate.lastCamp.clear();
    o.fate.fled = false;
    o.awayUntil = 0;
    o.awayTo.clear();
    if (!o.fate.formerHolds.empty()) o.holds = o.fate.formerHolds;
    o.men = std::max(o.wipe.floorMen, def ? def->startMen / 4 : 5);
    o.money = def ? def->startMoney / 4 : 100;
    o.supplies = 40;
    o.playerHeat = 40;  // they know whose work the last ones were
    o.agenda = Agenda::Revenge;
    o.lastShakeup = 0;  // officers fill at the next shake-up
    Person& l = createPerson(o.races.empty() ? Race::Nord : rng_.pick(o.races), rng_.chance(0.25f), o.id, Tier::Leader, {});
    l.story.push_back({ dateOf(now_).year, std::format("Raised {} again from the ashes, years after the stranger broke them.", o.name), now_ });
    l.metPlayer = true;
    o.leader = l.id;
    for (std::size_t c = 0; c < camps_.size(); ++c) {
        if (camps_[c].holder == kNoOutfit && std::ranges::find(o.holds, camps_[c].hold) != o.holds.end()) {
            camps_[c].holder = o.id;
            ensureCampDuties();
            break;
        }
    }
    for (const auto& a : o.wipe.aftermath)
        if (a.kind == Aftermath::Kind::SetGlobal && onGameGlobal && !a.global.empty()) onGameGlobal(a.global, a.restore);
    log(EventKind::History, !o.wipe.resurgeText.empty() ? o.wipe.resurgeText : cap(std::format("{} have risen again under {}.", o.name, l.displayName())), { l.id }, o.id,
        kNoOutfit, o.holds.empty() ? std::string{} : o.holds.front(), true);
}

void World::markRemnant(Person& p, OutfitId wiped) {
    const Outfit* o = outfit(wiped);
    if (!o) return;
    p.outfit = kNoOutfit;
    p.tier = Tier::None;
    p.story.push_back({ dateOf(now_).year, std::format("Was one of {} until the end. Drifts now, a remnant.", o->name), now_ });
    p.memories.push_back({ now_, std::format("the fall of {}", o->name), 1.5f });
    recruitRemnant(p);  // nothing left: poverty pushes (world_recruit.cpp)
    if (rng_.chance(0.5f)) {  // some know whose work it was
        p.metPlayer = true;
        p.grudge += 25 * settings_.grudgeScale;
        updateHate(p);
    }
}

// ---- encounters from wipe-outs ------------------------------------------------------------------------------

std::optional<EncounterRequest> World::pollWipeout(const PlayerContext& ctx, float dtHours) {
    if (ctx.inQuestScene || dtHours <= 0) return std::nullopt;

    // The desperate strike: once, a day or three into the last stand.
    for (auto& o : outfits_) {
        if (!o.alive || !o.lastStand() || o.fate.struck || !o.fate.strikeAt || now_ < o.fate.strikeAt) continue;
        o.fate.struck = true;
        auto r = roster(o.id);
        std::erase_if(r, [&](PersonId id) { return untouchable(people_.at(id)); });  // the game's own leader stays where the game put him
        if (r.empty()) continue;
        EncounterRequest req{ EncounterKind::DesperateStrike };
        req.outfit = o.id;
        req.lead = r.front();
        for (std::size_t i = 1; i < r.size() && req.crew.size() < 7; ++i) req.crew.push_back(r[i]);
        Person& lead = people_.at(req.lead);
        lead.metPlayer = true;
        lead.grudge = std::max(lead.grudge, rules::breakingPoint(lead.temper) + 30);
        updateHate(lead);
        ++lead.encounters;
        req.reason = std::format("the last of {} make a desperate strike", o.name);
        log(EventKind::LastStand, std::format("The last of {} have come for you, led by {}. Nothing left to lose.", o.name, lead.displayName()), r, o.id, kNoOutfit,
            ctx.hold, true);
        return req;
    }

    // Hit squads from abroad (data "aftermath": hitSquads), on the road.
    if (ctx.inTown) return std::nullopt;
    for (auto& rec : wipeouts_) {
        const Outfit* o = outfit(rec.outfit);
        if (!o) continue;
        for (std::size_t i = 0; i < rec.nextAt.size() && i < o->wipe.aftermath.size(); ++i) {
            const Aftermath& a = o->wipe.aftermath[i];
            if (a.kind != Aftermath::Kind::HitSquads || rec.left[i] <= 0 || !rec.nextAt[i] || now_ < rec.nextAt[i]) continue;
            const Outfit* look = outfitByKey(a.outfit);
            if (!look) look = o;
            EncounterRequest req{ EncounterKind::HitSquad };
            req.outfit = look->id;
            const int n = rng_.range(a.crewMin, std::max(a.crewMin, a.crewMax));
            for (int k = 0; k < n; ++k) {
                Person& p = createPerson(look->races.empty() ? Race::Nord : rng_.pick(look->races), rng_.chance(0.3f), kNoOutfit, Tier::None, ctx.hold);
                p.trade = a.name;
                p.story.push_back({ dateOf(now_).year, std::format("Sent from {} to answer for the fall of {}.", a.from.empty() ? "abroad" : a.from, o->name), now_ });
                if (k == 0) {
                    req.lead = p.id;
                    if (p.temper == Temper::Coward) p.temper = Temper::Cold;  // a killer sent to do it in person, not a schemer
                    p.metPlayer = true;
                    p.grudge = rules::breakingPoint(p.temper) + 65;  // sent to kill: Murderous from the start
                    updateHate(p);
                    ++p.encounters;
                } else {
                    req.crew.push_back(p.id);
                }
            }
            --rec.left[i];
            rec.nextAt[i] = rec.left[i] > 0 ? now_ + days(rng_.range(a.everyDaysMin, std::max(a.everyDaysMin, a.everyDaysMax))) : 0;
            req.reason = std::format("{} from {} come for the one who broke {}", a.name.empty() ? "a hit squad" : a.name, a.from.empty() ? "abroad" : a.from, o->name);
            log(EventKind::History,
                !a.text.empty() && rec.left[i] + 1 == a.times ? a.text
                                                              : std::format("{} from {} are on your trail.", a.name.empty() ? "Killers" : a.name, a.from.empty() ? "abroad" : a.from),
                { req.lead }, look->id, kNoOutfit, ctx.hold, true);
            return req;
        }
    }
    return std::nullopt;
}

}  // namespace gb
