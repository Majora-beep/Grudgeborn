// The player's defeat: choosing what happens when he goes down, and what the world remembers of it.
//
//   killer + place + relations --(data/defeat.json)--> robbed / captured / jailed / safety / wake / the real death
//
// The victor climbs a seat, takes an epithet and a line in his life story; his outfit gains renown and men; the
// chronicle (and with it the rumours and the broadsheet) hears of it. Robbed things stay with the robber until the
// player takes them back; a captive stays one until he escapes, pays or is freed.
#include "gb/calendar.h"
#include "gb/world.h"

#include "rules_defeat.h"
#include "rules_levels.h"

#include <algorithm>
#include <format>
#include <nlohmann/json.hpp>

namespace gb {

using nlohmann::json;

namespace {

bool contains(const std::vector<std::string>& v, std::string_view s) { return !s.empty() && std::ranges::find(v, s) != v.end(); }

// "near Whiterun", "in the Rift", "in the wilds"
std::string wherePhrase(const std::string& hold) {
    if (hold.empty()) return "in the wilds";
    if (hold == "Rift" || hold == "Reach" || hold == "Pale") return "in the " + hold;
    return "in " + hold;
}

std::string fill(std::string text, const std::vector<std::pair<std::string, std::string>>& with) {
    for (const auto& [key, value] : with) {
        const std::string tag = "{" + key + "}";
        for (std::size_t at = text.find(tag); at != std::string::npos; at = text.find(tag, at + value.size())) text.replace(at, tag.size(), value);
    }
    return text;
}

std::string capitalized(std::string s) {
    if (!s.empty() && s[0] >= 'a' && s[0] <= 'z') s[0] = static_cast<char>(s[0] - 'a' + 'A');
    return s;
}

std::string listOf(const std::vector<HeldItem>& items) {
    std::string out;
    for (std::size_t i = 0; i < items.size(); ++i) {
        if (i) out += i + 1 == items.size() ? " and " : ", ";
        out += items[i].count > 1 ? std::format("{} {}", items[i].count, items[i].name) : items[i].name;
    }
    return out;
}

const DefeatRule* ruleFor(const DefeatData& d, const Outfit& o) {
    if (auto it = d.byOutfit.find(o.key); it != d.byOutfit.end()) return &it->second;
    if (auto it = d.byKind.find(o.kind); it != d.byKind.end()) return &it->second;
    return nullptr;
}

void addHeld(std::vector<HeldItem>& held, const HeldItem& item) {
    for (auto& h : held)
        if (h.form == item.form && h.onRef == item.onRef) {
            h.count += item.count;
            return;
        }
    held.push_back(item);
}

}  // namespace

// ---- where captives are kept --------------------------------------------------------------------------------------

bool World::pickCamp(OutfitId captor, const DefeatRule* rule, const std::string& nearHold, std::string* campOut, std::string* locOut) {
    const DefeatData& d = data_.defeat;
    auto locationOf = [&](const std::string& name, const Camp* c) -> std::string {
        if (defeatHooks_.campLocation)
            if (std::string l = defeatHooks_.campLocation(captor, name); !l.empty()) return l;  // camps-hideouts
        if (c && !c->location.empty()) return c->location;
        auto it = d.campLocations.find(name);
        return it != d.campLocations.end() ? it->second : std::string{};
    };
    auto campNamed = [&](const std::string& name) -> const Camp* {
        for (const auto& c : camps_)
            if (c.name == name) return &c;
        return nullptr;
    };
    // Sealed by a quest not done yet: never (the plugin reports open gates with the renown; none reported = closed).
    // A camp's gate is camps.json "gate"; defeat.json "campGates" only gates his own places that are no camp (Irkngthand).
    auto sealed = [&](const std::string& name) {
        const Camp* c = campNamed(name);
        const bool gated = (c && !c->gateQuest.empty()) || d.campGates.contains(name);
        return gated && std::ranges::find(playerRenown_.openGates, name) == playerRenown_.openGates.end();
    };
    // The rule's own places first (Northwatch Keep for the Thalmor), unless another outfit holds them or they lie empty:
    // the first in his hold, else the first listed.
    if (rule) {
        std::string pickName, pickLoc;
        bool pickNear = false;
        for (const auto& name : rule->camps) {
            const Camp* c = campNamed(name);
            if (sealed(name) || (c && ((c->holder != captor && c->holder != kNoOutfit) || c->clearedUntil > now_))) continue;
            const std::string l = locationOf(name, c);
            if (l.empty()) continue;
            std::string hold = c ? c->hold : std::string{};
            if (auto h = d.campHolds.find(name); h != d.campHolds.end()) hold = h->second;
            const bool near = !nearHold.empty() && hold == nearHold;
            if (pickName.empty() || (near && !pickNear)) {
                pickName = name;
                pickLoc = l;
                pickNear = near;
            }
        }
        if (!pickName.empty()) {
            *campOut = pickName;
            *locOut = pickLoc;
            return true;
        }
    }
    // Then any camp the outfit holds, nearest hold first.
    const Camp* best = nullptr;
    std::string bestLoc;
    for (const auto& c : camps_) {
        if (c.holder != captor || c.clearedUntil > now_ || sealed(c.name)) continue;
        std::string l = locationOf(c.name, &c);
        if (l.empty()) continue;
        if (!best || (c.hold == nearHold && best->hold != nearHold)) {
            best = &c;
            bestLoc = l;
        }
    }
    if (!best) return false;
    *campOut = best->name;
    *locOut = bestLoc;
    return true;
}

// ---- the victor ---------------------------------------------------------------------------------------------------

void World::victorWins(Person& v, DefeatPlan& plan, const DefeatContext& ctx) {
    const RenownData& rd = data_.renown;
    const std::string title = ctx.dragonborn ? "the Dragonborn" : "the stranger";
    ++v.beatPlayer;
    v.metPlayer = true;
    if (!ctx.hold.empty()) v.lastSeenHold = ctx.hold;
    Outfit* o = outfit(v.outfit);
    const bool lore = untouchable(v) || (o && !o->loreLeader.empty() && v.first == o->loreLeader);

    // A seat higher in his outfit.
    if (o && !lore) {
        const Tier up = rules::promotedTier(v.tier, v.beatPlayer);
        if (up != v.tier) {
            v.tier = up;
            log(EventKind::Promotion, std::format("{} was made {} in {} for beating {}.", v.displayName(), toString(up), o->name, title), { v.id }, o->id,
                kNoOutfit, ctx.hold);
        }
    }
    // His life story. Before the Greybeards have trained the player he only bested a wandering sellsword: a boast and a
    // little fame. After, the title and its fame (world_title.cpp); a named game NPC keeps his own name and story.
    const bool gate = titleGate();
    if (!gate) {
        fame_[v.id] = std::min(rd.fameCap, fameOf(v.id) + rd.preGateFame);
        v.story.push_back({ dateOf(now_).year, fill(rd.boast, { { "where", wherePhrase(ctx.hold) } }), now_ });
        v.memories.push_back({ now_, "Bested a sellsword", 1.0f });
    }
    std::string verb;
    switch (plan.outcome) {
    case DefeatOutcome::RealDeath: verb = "killed them"; break;
    case DefeatOutcome::Robbed: verb = "robbed them"; break;
    case DefeatOutcome::Captured: verb = "dragged them to " + plan.camp; break;
    case DefeatOutcome::Jailed: verb = "saw them jailed"; break;
    case DefeatOutcome::Safety: verb = "let them be carried off"; break;
    default: verb = "left them for dead"; break;
    }
    if (gate) {
        v.story.push_back({ dateOf(now_).year, std::format("Beat {} {} and {}.", title, wherePhrase(ctx.hold), verb), now_ });
        v.memories.push_back({ now_, "Beat the player", 2.0f });
    }

    // A nemesis gloats: sated, or hating all the more.
    if (v.nemesis) {
        const float delta = rules::gloatGrudge(v);
        v.grudge = std::clamp(v.grudge + delta, 0.0f, 200.0f);
        log(EventKind::Grudge,
            delta < 0 ? std::format("{} gloated over you, beaten at {} feet. It may be enough for {}.", v.displayName(), v.female ? "her" : "his", v.female ? "her" : "him")
                      : std::format("{} gloated over you, beaten at {} feet, and hates you all the more for it.", v.displayName(), v.female ? "her" : "his"),
            { v.id }, v.outfit, kNoOutfit, ctx.hold, true);
        updateHate(v);
    }
    // Renown for the outfit: men flock to the ones who beat the stranger.
    if (o) {
        ++o->beatPlayer;
        o->men = std::min(o->menCap, o->men + rules::kRecruitsPerWin);
        o->money += plan.goldTaken;
    }
    if (gate && !lore && !ctx.killerUnique) titleWon(v, winWorth(), nullptr);
    plan.victor = v.id;
    plan.victorRef = v.gameRef;
    plan.victorName = v.displayName();
}

// ---- the defeat -----------------------------------------------------------------------------------------------------

DefeatPlan World::playerDefeated(const DefeatContext& ctx, OutfitId killerOutfit) {
    const DefeatData& d = data_.defeat;
    DefeatPlan plan;
    Person* victor = ctx.hasKiller ? personByGameRef(ctx.killerRef) : nullptr;
    if (victor && !victor->alive) victor = nullptr;
    const OutfitId oid = victor ? victor->outfit : killerOutfit;
    Outfit* o = outfit(oid);
    const bool byPerson = victor != nullptr || ctx.kind == KillerKind::Person;
    const bool ours = o != nullptr || (victor && victor->nemesis);
    plan.victorRef = ctx.killerRef;
    plan.victorName = victor ? victor->displayName() : ctx.killerName;

    // ---- not ours, or the real death ----
    if (ctx.onlyOurs && !ours) {
        plan.outcome = DefeatOutcome::PassOn;
        plan.why = "not one of Grudgeborn's (DefeatMode 2)";
        return plan;
    }
    auto real = [&](std::string why) {
        plan.outcome = DefeatOutcome::RealDeath;
        plan.why = std::move(why);
        return plan;
    };
    if (ctx.inQuestScene) return real("a scripted scene needs the death");
    if (contains(d.noDefeatLocations, ctx.location)) return real("no defeat at " + ctx.location);
    const auto recent = std::ranges::count_if(defeats_, [&](const DefeatRecord& r) { return r.hour > now_ - d.repeatWindowHours; });
    if (d.repeatMax > 0 && recent >= d.repeatMax) return real(std::format("{} defeats in {} hours already", recent, d.repeatWindowHours));
    if (d.realDeathChance > 0 && rng_.chance(d.realDeathChance)) return real("chance (realDeathChance)");

    // ---- the table: who beat him ----
    std::optional<PersonId> debtor;
    if (defeatHooks_.debtorAmong && !ctx.nearby.empty()) debtor = defeatHooks_.debtorAmong(ctx.nearby);
    const DefeatRule* rule = nullptr;
    DefeatOutcome out = DefeatOutcome::Wake;
    bool gloat = false;
    std::string camp, campLoc;
    if (byPerson) {
        if (o) {
            rule = ruleFor(d, *o);
            out = rule ? rule->outcome : DefeatOutcome::Wake;
            plan.why = std::format("{} ({})", o->key, d.byOutfit.contains(o->key) ? "its own rule" : std::string(toString(o->kind)));
        } else if (ctx.killerIsGuard) {
            out = d.guard;
            plan.why = "a guard";
        } else if (ctx.killerIsBandit) {
            out = d.bandit;
            plan.why = "a bandit";
        } else {
            out = d.stranger;
            plan.why = "a stranger";
        }
        if (victor && victor->nemesis && o && rng_.chance(d.nemesisCapture) && pickCamp(oid, rule, ctx.hold, &camp, &campLoc)) {
            out = DefeatOutcome::Captured;
            gloat = true;
            plan.why += ", a nemesis who wants him alive";
        }
    } else {
        auto it = d.byKiller.find(ctx.kind);
        out = it != d.byKiller.end() ? it->second : DefeatOutcome::Wake;
        plan.why = std::string(toString(ctx.kind));
    }

    // ---- or the real death: a chance by who did it, moved by the situation ----
    float death = d.defaultDeath;
    if (byPerson) {
        if (rule && rule->death >= 0) death = rule->death;
        else if (!o && ctx.killerIsGuard) death = d.guardDeath;
        else if (!o && ctx.killerIsBandit) death = d.banditDeath;
        else if (!o) death = d.strangerDeath;
        if (gloat) death = d.gloatDeath;
        else if (victor && victor->nemesis && victor->hate == Hate::Murderous) death = std::max(death, d.murderousNemesisDeath);
    } else if (auto it = d.deathByKiller.find(ctx.kind); it != d.deathByKiller.end()) {
        death = it->second;
    }
    const bool friends = !ctx.followers.empty() || debtor.has_value();
    float shift = 0;
    if (victor) {
        if (victor->hate == Hate::Murderous) shift += d.shifts.murderous;
        else if (victor->hate == Hate::Vengeful) shift += d.shifts.vengeful;
        if (victor->temper == Temper::Greedy) shift += d.shifts.greedy;
    }
    if (friends) shift += d.shifts.friendsNear;
    if (ctx.inTown) shift += d.shifts.inTown;
    else if (ctx.nearTown) shift += d.shifts.nearTown;
    if (ctx.inDungeon) shift += d.shifts.dungeon;
    if (ctx.wilds && !friends) shift += d.shifts.wildsAlone;
    shift += d.shifts.perRecentDefeat * static_cast<float>(recent);
    plan.deathChance = rules::shiftedChance(death, shift);
    if (out == DefeatOutcome::RealDeath || (d.situationalDeath && plan.deathChance > 0 && rng_.chance(plan.deathChance))) {
        plan.outcome = DefeatOutcome::RealDeath;
        plan.why += std::format(" (death {:.0f}%)", plan.deathChance * 100);
        if (victor) victorWins(*victor, plan, ctx);  // his promotion and his title are recorded before the game ends
        const std::string by = !plan.victorName.empty() ? plan.victorName : std::string(toString(ctx.kind));
        log(EventKind::PlayerDefeated, std::format("{} killed {} {}.", capitalized(by), ctx.dragonborn ? "the Dragonborn" : "the stranger", wherePhrase(ctx.hold)),
            victor ? std::vector<PersonId>{ victor->id } : std::vector<PersonId>{}, oid, kNoOutfit, ctx.hold, true);
        return plan;
    }

    // ---- where it happened, and who was near ----
    if (out == DefeatOutcome::Captured && camp.empty() && !(o && pickCamp(oid, rule, ctx.hold, &camp, &campLoc))) {
        out = o && o->kind == OutfitKind::Horde ? DefeatOutcome::Wake : DefeatOutcome::Robbed;
        plan.why += ", no camp with a known Location";
    }
    if (out == DefeatOutcome::Jailed) {
        // The hold's own crime faction: the hold guard outfit of that ground, else the victor's outfit's.
        auto crimeOf = [](const Outfit& f) -> std::string {
            for (const auto& g : f.gameFactions)
                if (g.starts_with("CrimeFaction")) return g;
            return {};
        };
        for (const auto& f : outfits_)
            if (plan.crimeFaction.empty() && f.kind == OutfitKind::Army && f.holds.size() == 1 && f.holds[0] == ctx.hold) plan.crimeFaction = crimeOf(f);
        if (plan.crimeFaction.empty() && o) plan.crimeFaction = crimeOf(*o);
        if (plan.crimeFaction.empty() && !ctx.killerIsGuard) {
            out = DefeatOutcome::Safety;  // no jail to take him to: carried off instead
            plan.why += ", no hold jail";
        }
    }
    if (out == DefeatOutcome::Wake) {
        if (debtor) {
            out = DefeatOutcome::Safety;
            plan.byDebtor = true;
            plan.rescuer = *debtor;
        } else if (!ctx.followers.empty() && rng_.chance(d.followerChance)) {
            out = DefeatOutcome::Safety;
            plan.byFollower = true;
            plan.rescuerRef = ctx.followers.front();
        } else if (ctx.inTown || ctx.nearTown) {
            out = DefeatOutcome::Safety;  // townsfolk found him
        }
    }
    if (out == DefeatOutcome::Safety) {
        const SafePlace* place = nullptr;
        if (auto it = d.safePlaces.find(ctx.hold); it != d.safePlaces.end()) {
            for (const auto& p : it->second)
                if (!place || (p.kind == "temple" && place->kind != "temple")) place = &p;
        }
        if (place) {
            plan.town = place->town;
            plan.safeLocation = place->location;
        } else {
            out = DefeatOutcome::Wake;  // nowhere to carry him
            plan.byDebtor = plan.byFollower = false;
            plan.rescuer = kNoPerson;
            plan.rescuerRef = 0;
            plan.why += ", no safe place in the hold";
        }
    }
    plan.outcome = out;

    // ---- what is taken, how long he lies there ----
    auto takeFromPlayer = [&](const DefeatItem& it, int count) { plan.taken.push_back({ it.form, it.name, count, it.value, ctx.killerRef, it.kind }); };
    switch (out) {
    case DefeatOutcome::Robbed: {
        plan.hours = rng_.range(d.wakeHoursMin, d.wakeHoursMax);
        plan.health = d.wakeHealth;
        const int gold = static_cast<int>(static_cast<float>(ctx.gold) * rng_.range(d.goldMin, d.goldMax) + 0.5f);
        if (gold > 0) {
            plan.taken.push_back({ 0x0000000F, "Gold", gold, 1, ctx.killerRef, ItemKind::Gold });  // Gold001
            plan.goldTaken = gold;
        }
        std::vector<const DefeatItem*> pool;
        for (const auto& it : ctx.items)
            if (it.kind == ItemKind::Valuable && !it.quest && it.value > 0 && it.count > 0) pool.push_back(&it);
        std::ranges::sort(pool, [](const DefeatItem* a, const DefeatItem* b) { return a->value != b->value ? a->value > b->value : a->form < b->form; });
        for (std::size_t i = 0; i < pool.size() && static_cast<int>(i) < d.valuables; ++i) takeFromPlayer(*pool[i], pool[i]->count);
        if (rng_.chance(d.gearChance)) {
            const DefeatItem* gear = nullptr;
            for (const auto& it : ctx.items)
                if ((it.kind == ItemKind::Weapon || it.kind == ItemKind::Armor) && !it.quest && it.count > 0 && (!gear || it.value > gear->value)) gear = &it;
            if (gear) takeFromPlayer(*gear, 1);
        }
        break;
    }
    case DefeatOutcome::Captured: {
        plan.hours = rng_.range(d.captureHoursMin, d.captureHoursMax);
        plan.health = d.captureHealth;
        plan.captor = oid;
        plan.captorKey = o->key;
        plan.captorFactions = o->gameFactions;
        plan.camp = camp;
        plan.campLocation = campLoc;
        plan.reason = gloat ? "gloat" : rule && !rule->reason.empty() ? rule->reason : "captive";
        plan.ransom = std::clamp(static_cast<int>(static_cast<float>(ctx.gold) * d.ransomFraction), d.ransomMin, d.ransomMax);
        captivity_ = {};
        captivity_.active = true;
        captivity_.captor = oid;
        captivity_.camp = camp;
        captivity_.location = campLoc;
        captivity_.reason = plan.reason;
        captivity_.captorLead = victor ? victor->id : kNoPerson;
        captivity_.ransom = plan.ransom;
        captivity_.since = now_ + static_cast<std::int64_t>(plan.hours);
        for (const auto& h : hiveCaptives_)
            if (h.location == campLoc)
                if (const Person* f = person(h.who)) plan.fellows.push_back({ f->id, f->displayName(), f->gameBase, f->female });
        if (debtor || !ctx.followers.empty()) {  // someone saw where they took him
            captivity_.rescueAt = captivity_.since + static_cast<std::int64_t>(rng_.range(d.rescueHoursMin, d.rescueHoursMax));
            captivity_.rescuer = debtor ? *debtor : kNoPerson;
            captivity_.rescuerRef = debtor ? 0 : ctx.followers.front();
        }
        break;
    }
    case DefeatOutcome::Jailed:
        plan.hours = 0;  // the game's own jail passes the time
        plan.health = 0.5f;
        plan.bounty = d.bounty;
        break;
    case DefeatOutcome::Safety:
        plan.hours = rng_.range(d.safeHoursMin, d.safeHoursMax);
        plan.health = d.safeHealth;
        break;
    default: {  // Wake
        plan.hours = rng_.range(d.wakeHoursMin, d.wakeHoursMax);
        plan.health = d.wakeHealth;
        plan.toEntrance = ctx.inDungeon && rng_.chance(d.entranceChance);
        plan.injured = ctx.kind == KillerKind::Fall || rng_.chance(d.injuryChance);  // a fall he lived through always breaks something
        if (auto it = d.diseases.find(ctx.kind); it != d.diseases.end() && !it->second.empty() && rng_.chance(d.diseaseChance)) plan.disease = rng_.pick(it->second);
        if (rng_.chance(d.scavengeChance)) {  // a scavenger took something small
            const DefeatItem* small = nullptr;
            for (const auto& it : ctx.items)
                if ((it.kind == ItemKind::Valuable || it.kind == ItemKind::Other) && !it.quest && !it.equipped && it.value > 0 && it.count > 0 &&
                    (!small || it.value < small->value))
                    small = &it;
            if (small) plan.taken.push_back({ small->form, small->name, 1, small->value, 0 });
        }
        break;
    }
    }

    // ---- the world remembers ----
    if (victor && out == DefeatOutcome::Robbed)
        for (const auto& it : plan.taken) addHeld(victor->held, it);
    if (victor) gearTookFromPlayer(*victor, out == DefeatOutcome::Robbed ? plan.taken : std::vector<HeldItem>{});  // trophies, and the means to re-arm
    if (victor) train(*victor, rules::lv::kBeatPlayer, " from beating you");  // world_levels.cpp
    if (victor) victorWins(*victor, plan, ctx);  // after: his boast is the newest line of his story

    const std::string title = ctx.dragonborn ? "the Dragonborn" : "the stranger";
    const std::string who = !plan.victorName.empty() ? plan.victorName : out == DefeatOutcome::Wake && ctx.kind == KillerKind::Fall ? "a fall" : "something";
    const std::string captors = o ? o->name : "your captors";
    const std::string debtorName = plan.rescuer ? (person(plan.rescuer) ? person(plan.rescuer)->displayName() : "a debtor") : "";
    std::string line;
    switch (out) {
    case DefeatOutcome::Robbed:
        plan.text = rule && !rule->text.empty() ? rule->text
                    : plan.taken.empty()        ? std::format("{} went through your pack and found nothing worth taking.", who)
                                                : std::format("{} took {} and left you in the dirt.", who, listOf(plan.taken));
        line = std::format("{} robbed {} {} and left them in the dirt.", capitalized(who), title, wherePhrase(ctx.hold));
        break;
    case DefeatOutcome::Captured: {
        auto it = d.reasonText.find(plan.reason);
        const std::string tmpl = rule && !rule->text.empty() && !gloat ? rule->text
                                 : it != d.reasonText.end()           ? it->second
                                                                      : "{captors} dragged you to {camp}. {ransom} gold might buy your way out.";
        plan.text = fill(tmpl, { { "captors", capitalized(captors) }, { "camp", camp }, { "ransom", std::to_string(plan.ransom) }, { "victor", who } });
        plan.text += " Your gear lies in a chest nearby, guarded.";
        if (!plan.fellows.empty()) {
            std::vector<HeldItem> names;  // listOf takes items; only the names matter here
            for (const auto& f : plan.fellows) names.push_back({ 0, f.name, 1, 0, 0 });
            plan.text += std::format(" You are not alone down here: {} {} dragged below before you.", listOf(names), plan.fellows.size() == 1 ? "was" : "were");
        }
        line = std::format("{} carried {} off to {}.", capitalized(captors), title, camp);
        break;
    }
    case DefeatOutcome::Jailed:
        plan.text = std::format("The guards of {} dragged you to jail.", ctx.hold.empty() ? "the hold" : ctx.hold);
        line = std::format("{} was beaten by the guards {} and thrown in jail.", capitalized(title), wherePhrase(ctx.hold));
        break;
    case DefeatOutcome::Safety: {
        const std::string place = plan.safeLocation.find("Temple") != std::string::npos ? "the temple" : "the inn";
        if (plan.byDebtor) plan.text = std::format("{} carried you to {} in {}. {} says that squares what is owed.", debtorName, place, plan.town, debtorName);
        else if (plan.byFollower) plan.text = std::format("Your companion dragged you to {} in {}.", place, plan.town);
        else if (place == "the temple") plan.text = std::format("A healer's note: \"They carried you into {} at the edge of death. Arkay was not ready for you. Rest.\"", plan.town);
        else plan.text = std::format("A note from the innkeeper: \"Found you half dead near {}. The bed is paid for tonight. Pay me back when you can stand.\"", plan.town);
        if (rule && !rule->text.empty()) plan.text = rule->text + " " + plan.text;
        line = std::format("{} was carried into {} half dead{}.", capitalized(title), plan.town, plan.victorName.empty() ? "" : " after a beating from " + plan.victorName);
        break;
    }
    default: {
        std::string t = rule && !rule->text.empty() ? rule->text : std::format("You wake where you fell, {} hours later.", static_cast<int>(plan.hours));
        if (plan.toEntrance) t += " You crawled back toward the way in before you passed out.";
        if (plan.injured) t += " Something is broken.";
        if (!plan.disease.empty()) t += " The wounds burn: you have caught something.";
        if (!plan.taken.empty()) t += std::format(" A scavenger took your {}.", plan.taken.front().name);
        plan.text = t;
        line = std::format("{} was left for dead {} by {}.", capitalized(title), wherePhrase(ctx.hold), who);
        break;
    }
    }
    log(EventKind::PlayerDefeated, line, victor ? std::vector<PersonId>{ victor->id } : std::vector<PersonId>{}, oid, kNoOutfit, ctx.hold, true);
    defeats_.push_back({ now_, out, victor ? victor->id : kNoPerson, ctx.hold });
    if (defeats_.size() > 64) defeats_.erase(defeats_.begin());

    // Hooks: the ledger, followers, the town.
    if (out == DefeatOutcome::Safety) {
        if (plan.byDebtor && defeatHooks_.debtRepaid) defeatHooks_.debtRepaid(plan.rescuer);
        if (plan.byFollower && defeatHooks_.followerBond) defeatHooks_.followerBond(plan.rescuerRef, rules::kFollowerDragBond);
    }
    if ((out == DefeatOutcome::Safety || out == DefeatOutcome::Jailed) && defeatHooks_.townStanding)
        defeatHooks_.townStanding(ctx.hold, rules::kTownRepLoss, rules::kTownFearLoss);
    return plan;
}

// ---- captivity --------------------------------------------------------------------------------------------------------

void World::endCaptivity(CaptivityEnd how) {
    if (!captivity_.active) return;
    const Captivity c = captivity_;
    captivity_ = {};
    Outfit* o = outfit(c.captor);
    const std::string captors = o ? o->name : "your captors";
    switch (how) {
    case CaptivityEnd::Escaped:
        freeCaptivesAt(c.location, true);
        if (o) o->playerHeat = std::min(100.0f, o->playerHeat + rules::kEscapeHeat);
        if (Person* lead = person(c.captorLead); lead && lead->alive) {
            lead->grudge = std::min(200.0f, lead->grudge + rules::kEscapeGrudge * settings_.grudgeScale);
            updateHate(*lead);
        }
        log(EventKind::PlayerDeed, std::format("You broke out of {}. {} won't forget it.", c.camp, capitalized(captors)), { c.captorLead }, c.captor, kNoOutfit, {}, true);
        break;
    case CaptivityEnd::Ransomed:
        if (o) o->money += c.ransom;
        log(EventKind::PlayerDeed, std::format("You bought your freedom from {} for {} gold.", captors, c.ransom), {}, c.captor, kNoOutfit, {}, true);
        break;
    case CaptivityEnd::Rescued: {
        freeCaptivesAt(c.location, true);
        if (c.rescuerRef && defeatHooks_.followerBond) defeatHooks_.followerBond(c.rescuerRef, rules::kFollowerRescueBond);
        if (c.rescuer && defeatHooks_.debtRepaid) defeatHooks_.debtRepaid(c.rescuer);
        const Person* r = person(c.rescuer);
        log(EventKind::PlayerDeed, std::format("{} came for you at {}. The way out is open.", r ? r->displayName() : "Your companion", c.camp),
            r ? std::vector<PersonId>{ r->id } : std::vector<PersonId>{}, c.captor, kNoOutfit, {}, true);
        break;
    }
    case CaptivityEnd::Released:
        log(EventKind::PlayerDeed, std::format("{} tired of you and threw you out of {}.", capitalized(captors), c.camp), {}, c.captor, kNoOutfit, {}, true);
        break;
    }
}

void World::captivityHourly() {
    if (!captivity_.active || now_ < captivity_.since) return;
    if (captivity_.rescueAt && now_ >= captivity_.rescueAt) endCaptivity(CaptivityEnd::Rescued);
    else if (now_ - captivity_.since >= std::int64_t{ rules::kCaptivityMaxDays } * kHoursPerDay) endCaptivity(CaptivityEnd::Released);
}

// ---- what the robber holds ----------------------------------------------------------------------------------------------

std::vector<HeldItem> World::reclaimHeld(PersonId robber, std::uint32_t corpseRef) {
    Person* p = person(robber);
    if (!p || p->held.empty()) return {};
    std::vector<HeldItem> give;
    for (const auto& h : p->held)
        if (h.onRef != corpseRef || corpseRef == 0) give.push_back({ h.form, h.name, h.count, h.value, corpseRef });
    log(EventKind::PlayerDeed, std::format("{} is dead. What {} took from you is yours again: {}.", p->displayName(), p->female ? "she" : "he", listOf(p->held)), { p->id },
        p->outfit, kNoOutfit, {}, true);
    p->held.clear();
    return give;
}

std::vector<HeldItem> World::heldToPlace(PersonId who, std::uint32_t ref) {
    Person* p = person(who);
    std::vector<HeldItem> out;
    if (!p || !ref) return out;
    for (auto& h : p->held)
        if (h.onRef != ref) {
            h.onRef = ref;
            out.push_back(h);
        }
    return out;
}

// ---- persistence: one "defeat" block, absent in old saves --------------------------------------------------------------

void World::defeatToJson(json& root) const {
    json records = json::array();
    for (const auto& r : defeats_) records.push_back({ r.hour, static_cast<int>(r.outcome), r.victor, r.hold });
    std::vector<const Person*> sorted;
    for (const auto& [id, p] : people_)
        if (!p.held.empty() || p.beatPlayer) sorted.push_back(&p);
    std::ranges::sort(sorted, [](const Person* a, const Person* b) { return a->id < b->id; });
    json people = json::array();
    for (const Person* p : sorted) {
        json items = json::array();
        for (const auto& h : p->held) items.push_back({ h.form, h.name, h.count, h.value, h.onRef, static_cast<int>(h.kind), h.worn });
        people.push_back({ { "p", p->id }, { "beat", p->beatPlayer }, { "held", items } });
    }
    json outfits = json::array();
    for (const auto& o : outfits_)
        if (o.beatPlayer) outfits.push_back({ o.key, o.beatPlayer });
    json cap = nullptr;
    if (captivity_.active) {
        const Captivity& c = captivity_;
        cap = { { "captor", c.captor }, { "camp", c.camp }, { "location", c.location }, { "reason", c.reason }, { "lead", c.captorLead }, { "ransom", c.ransom },
                { "since", c.since }, { "rescueAt", c.rescueAt }, { "rescuerRef", c.rescuerRef }, { "rescuer", c.rescuer }, { "gear", c.gearHeld } };
    }
    root["defeat"] = { { "records", records }, { "people", people }, { "outfits", outfits }, { "captivity", cap } };
    titleToJson(root["defeat"]);  // world_title.cpp: renown, title, fame, alliances, hive captives
}

void World::defeatFromJson(const json& root, const std::vector<OutfitId>& remap) {
    auto it = root.find("defeat");
    if (it == root.end() || !it->is_object()) return;  // a save from before defeats
    const json& j = *it;
    for (const auto& r : j.value("records", json::array()))
        defeats_.push_back({ r[0].get<std::int64_t>(), static_cast<DefeatOutcome>(r[1].get<int>()), r[2].get<PersonId>(), r[3].get<std::string>() });
    for (const auto& pj : j.value("people", json::array())) {
        Person* p = person(pj.at("p").get<PersonId>());
        if (!p) continue;
        p->beatPlayer = pj.value("beat", 0);
        for (const auto& h : pj.value("held", json::array()))
            p->held.push_back({ h[0].get<std::uint32_t>(), h[1].get<std::string>(), h[2].get<int>(), h[3].get<int>(), h[4].get<std::uint32_t>(),
                                h.size() > 5 ? static_cast<ItemKind>(h[5].get<int>()) : ItemKind::Other, h.size() > 6 && h[6].get<bool>() });
    }
    for (const auto& oj : j.value("outfits", json::array()))
        if (Outfit* o = outfitByKey(oj[0].get<std::string>())) o->beatPlayer = oj[1].get<int>();
    if (const auto c = j.find("captivity"); c != j.end() && c->is_object()) {
        const OutfitId saved = c->value("captor", kNoOutfit);
        captivity_.active = true;
        captivity_.captor = saved < remap.size() ? remap[saved] : kNoOutfit;
        captivity_.camp = c->value("camp", "");
        captivity_.location = c->value("location", "");
        captivity_.reason = c->value("reason", "");
        captivity_.captorLead = c->value("lead", kNoPerson);
        captivity_.ransom = c->value("ransom", 0);
        captivity_.since = c->value("since", std::int64_t{ 0 });
        captivity_.rescueAt = c->value("rescueAt", std::int64_t{ 0 });
        captivity_.rescuerRef = c->value("rescuerRef", 0u);
        captivity_.rescuer = c->value("rescuer", kNoPerson);
        captivity_.gearHeld = c->value("gear", true);
    }
    titleFromJson(j, remap);
}

}  // namespace gb
