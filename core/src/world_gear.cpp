// Gear progression (docs/DESIGN.md "Gear"). An outfit's armoury is the standard its men wear: coin buys it up a little
// at a time, kit wears out, poverty and burned stores take it down. Each person rides above or below that standard by
// his own luck: paid jobs, a good haul, the player's own things taken off him (trophies), a rival's helmet off a corpse
// (spoils), a patron's gift; being robbed takes him down. Rank lifts the cap: officers and leaders wear better.
// Lore limits: nobody climbs another line, and a strict uniform (the Legion, the Thalmor...) wears only its own armour.
#include "gb/calendar.h"
#include "gb/world.h"
#include "rules_gear.h"

#include <algorithm>
#include <cmath>
#include <format>
#include <nlohmann/json.hpp>

namespace gb {

using nlohmann::json;

namespace {

std::uint32_t mix(std::uint64_t a, std::uint64_t b) {
    std::uint64_t x = a * 0x9E3779B97F4A7C15ULL ^ (b + 0x632BE59BD9B4E019ULL);
    x ^= x >> 31;
    x *= 0xBF58476D1CE4E5B9ULL;
    x ^= x >> 29;
    return static_cast<std::uint32_t>(x ^ (x >> 32));
}

std::vector<std::string> alternatives(const std::string& piece) {
    std::vector<std::string> out;
    std::size_t start = 0;
    for (auto at = piece.find('|'); ; at = piece.find('|', start)) {
        out.push_back(piece.substr(start, at == std::string::npos ? std::string::npos : at - start));
        if (at == std::string::npos) break;
        start = at + 1;
    }
    return out;
}

int rankBonus(Tier t) {
    switch (t) {
    case Tier::Leader: return 2;
    case Tier::Captain: case Tier::Lieutenant: return 1;
    default: return 0;
    }
}

const char* he(const Person& p) { return p.female ? "she" : "he"; }
const char* him(const Person& p) { return p.female ? "her" : "him"; }

bool notable(const Person& p) { return p.metPlayer || p.nemesis || p.tier == Tier::Leader || p.tier == Tier::Captain || p.tier == Tier::Lieutenant; }

int floorTier(float armoury) { return static_cast<int>(std::floor(armoury + 1e-4f)); }

}  // namespace

bool GearLine::hasItem(std::string_view item) const {
    auto in = [&](const std::vector<std::string>& pieces) {
        for (const auto& piece : pieces)
            for (const auto& alt : alternatives(piece))
                if (alt == item) return true;
        return false;
    };
    for (const auto& t : tiers) {
        if (in(t.items)) return true;
        for (const auto& [race, pieces] : t.byRace)
            if (in(pieces)) return true;
    }
    return false;
}

// ---- rules and tiers ------------------------------------------------------------------------------------------------

namespace {
const GearRule* ruleForOutfit(const GearData& g, const Outfit* o) {
    const GearRule* r = nullptr;
    if (!o) r = &g.loner;
    else if (auto it = g.outfits.find(o->key); it != g.outfits.end()) r = &it->second;
    else if (o->key.starts_with("hold_")) r = &g.holdGuards;
    else if (auto k = g.kinds.find(o->kind); k != g.kinds.end()) r = &k->second;
    return r && !r->none ? r : nullptr;
}
}  // namespace

const GearRule* World::gearRule(const Person& p) const {
    if (!data_.gear.loaded || !settings_.gearEnabled) return nullptr;
    if (p.race == Race::Dragon || p.race == Race::Riekling) return nullptr;
    const GearRule* r = ruleForOutfit(data_.gear, outfit(p.outfit));
    if (r && !data_.gear.lines.contains(r->races.contains(p.race) ? r->races.at(p.race) : r->line)) return nullptr;
    return r;
}

const GearLine* World::gearLine(const Person& p) const {
    const GearRule* r = gearRule(p);
    if (!r) return nullptr;
    auto race = r->races.find(p.race);
    auto it = data_.gear.lines.find(race != r->races.end() ? race->second : r->line);
    return it != data_.gear.lines.end() ? &it->second : nullptr;
}

int World::gearCap(const Person& p) const {
    const GearRule* r = gearRule(p);
    const GearLine* line = gearLine(p);
    if (!r || !line) return -1;
    const int officer = r->officerCap >= 0 ? r->officerCap : r->cap;
    const int leader = r->leaderCap >= 0 ? r->leaderCap : officer;
    const int cap = p.tier == Tier::Leader ? leader : (p.tier == Tier::Captain || p.tier == Tier::Lieutenant) ? officer : r->cap;
    return std::clamp(cap, 0, static_cast<int>(line->tiers.size()) - 1);
}

int World::gearStandard(const Outfit& o) const {
    if (!data_.gear.loaded || !settings_.gearEnabled) return -1;
    const GearRule* r = ruleForOutfit(data_.gear, &o);
    if (!r) return -1;
    const float a = o.gear.armoury >= 0 ? o.gear.armoury : r->start;
    auto it = data_.gear.lines.find(r->line);
    const int top = it != data_.gear.lines.end() ? static_cast<int>(it->second.tiers.size()) - 1 : 0;
    return std::clamp(floorTier(a), 0, std::min(r->cap, top));
}

int World::gearTier(const Person& p) const {
    const GearRule* r = gearRule(p);
    if (!r || !p.alive) return -1;
    const Outfit* o = outfit(p.outfit);
    const float a = o && o->gear.armoury >= 0 ? o->gear.armoury : r->start;
    const int t = floorTier(a) + rankBonus(p.tier) + p.gear.edge;
    return std::clamp(t, 0, gearCap(p));
}

// ---- what he wears --------------------------------------------------------------------------------------------------

Loadout World::loadout(const Person& p) const {
    Loadout l;
    const GearLine* line = gearLine(p);
    const int t = gearTier(p);
    if (!line || t < 0) return l;
    const GearTier& tier = line->tiers[static_cast<std::size_t>(t)];
    l.tier = t;
    l.rank = tier.rank;
    l.line = line->key;
    l.tierName = tier.name;
    l.weaponsOnly = line->weaponsOnly;
    l.uniform = line->uniform;
    l.seed = mix(seed_, p.id);
    const auto race = tier.byRace.find(p.race);
    const auto& pieces = race != tier.byRace.end() ? race->second : tier.items;
    for (std::size_t i = 0; i < pieces.size(); ++i) {
        const auto alts = alternatives(pieces[i]);
        l.items.push_back(alts[mix(l.seed, i) % alts.size()]);  // the same man always wears the same pieces
    }
    if (!line->uniform) l.materials = tier.materials;
    else
        for (const auto& tr : line->tiers) {
            for (const auto& piece : tr.items)
                for (auto& alt : alternatives(piece)) l.uniformItems.push_back(alt);
            for (const auto& [rc, ps] : tr.byRace)
                for (const auto& piece : ps)
                    for (auto& alt : alternatives(piece)) l.uniformItems.push_back(alt);
        }
    for (const auto& s : p.gear.spoils) l.spoils.push_back(s.item);
    for (const auto& h : p.held)
        if (h.worn) l.trophies.push_back(h.form);
    const GearRule* r = gearRule(p);
    const Outfit* o = outfit(p.outfit);
    l.downgrade = p.gear.edge < 0 || (r && o && o->gear.armoury >= 0 && o->gear.armoury < r->start - 0.5f);
    std::uint64_t rev = static_cast<std::uint64_t>(t) * 31 + static_cast<std::uint64_t>(p.gear.edge + 8);
    for (const auto& s : l.spoils) rev = mix(rev, std::hash<std::string>{}(s));
    for (auto f : l.trophies) rev = mix(rev, f);
    l.revision = mix(rev, l.downgrade ? 1 : 0);
    return l;
}

GearView World::gearView(const Person& p) const {
    GearView v;
    const GearLine* line = gearLine(p);
    const int t = gearTier(p);
    if (!line || t < 0) return v;
    v.line = line->name;
    v.tier = line->tiers[static_cast<std::size_t>(t)].name;
    v.tierIndex = t;
    v.maxTier = gearCap(p);
    if (const Outfit* o = outfit(p.outfit); o)
        if (const int s = gearStandard(*o); s >= 0) {
            const GearRule* r = ruleForOutfit(data_.gear, o);
            auto it = r ? data_.gear.lines.find(r->line) : data_.gear.lines.end();
            if (it != data_.gear.lines.end()) v.standard = it->second.tiers[static_cast<std::size_t>(s)].name;
        }
    for (const auto& h : p.held)
        if (h.worn) v.trophies.push_back("your " + h.name);
    for (const auto& s : p.gear.spoils) v.spoils.push_back(std::format("{} (off {})", s.look, s.from));
    if (p.gear.blessed) {
        const Outfit* patron = outfit(p.patron);
        v.note = std::format("armed by {} favour", patron ? (patron->deity.empty() ? patron->name : patron->deity) + "'s" : std::string{ "a patron's" });
    } else if (p.gear.edge > 0) {
        v.note = "better armed than most of the outfit";
    } else if (p.gear.edge < 0) {
        v.note = "worse armed than the rest: robbed, or down on luck";
    }
    return v;
}

// ---- gains and losses -----------------------------------------------------------------------------------------------

void World::gearShow(Person& p, const std::string& why) {
    const int t = gearTier(p);
    if (t < 0) return;
    if (p.gear.shown < 0 || !notable(p) || historyMode_) {
        p.gear.shown = t;
        return;
    }
    if (t == p.gear.shown) return;
    const GearLine* line = gearLine(p);
    const Outfit* o = outfit(p.outfit);
    const std::string of = o ? " of " + o->name : std::string{};
    const std::string& name = line->tiers[static_cast<std::size_t>(t)].name;
    const bool up = t > p.gear.shown;
    log(EventKind::Gear,
        up ? std::format("{}{} wears {} now{}.", p.displayName(), of, name, why) : std::format("{}{} is down to {}{}.", p.displayName(), of, name, why),
        { p.id }, p.outfit, kNoOutfit, p.lastSeenHold, false);
    p.gear.shown = t;
}

void World::gearGain(Person& p, float xp, const std::string& why) {
    if (!gearRule(p) || !p.active()) return;
    p.gear.xp = std::min(1.5f, p.gear.xp + xp * settings_.gearPace);
    // A step up at once if he's due one; the daily round catches up with gains made while he wasn't.
    if (p.gear.xp >= 1.0f && now_ - p.gear.lastUp >= std::int64_t{ rules::kGearStepDays } * kHoursPerDay && p.gear.edge < rules::kMaxEdge &&
        gearTier(p) < gearCap(p)) {
        ++p.gear.edge;
        p.gear.xp -= 1.0f;
        p.gear.lastUp = now_;
        gearShow(p, why);
    }
}

void World::gearLoss(Person& p, int steps, const std::string& why) {
    if (!gearRule(p)) return;
    p.gear.edge = std::max(rules::kMinEdge, p.gear.edge - steps);
    p.gear.xp = 0;
    if (!p.gear.spoils.empty()) p.gear.spoils.pop_back();  // the newest piece goes with the rest
    gearShow(p, why);
}

void World::gearJobPaid(PersonId worker, int pay, bool loot) {
    Person* p = person(worker);
    if (!p) return;
    gearGain(*p, static_cast<float>(std::max(0, pay)) * rules::kJobPayXp + (loot ? rules::kJobLootXp : 0.0f), ", paid for out of a job's wages");
}

void World::gearContractPaid(OutfitId id, int coin) {
    if (Outfit* o = outfit(id); o && coin > 0) o->gear.fund += static_cast<int>(static_cast<float>(coin) * rules::kContractShare);
}

void World::gearArmouryLoss(Outfit& o, float tiers, const std::string& why) {
    const GearRule* r = ruleForOutfit(data_.gear, &o);
    if (!r || !settings_.gearEnabled || !data_.gear.loaded) return;
    if (o.gear.armoury < 0) o.gear.armoury = r->start;
    o.gear.armoury = std::max(0.0f, o.gear.armoury - tiers);
    const int s = gearStandard(o);
    if (o.gear.shown >= 0 && s < o.gear.shown && !historyMode_) {
        auto it = data_.gear.lines.find(r->line);
        log(EventKind::Gear, std::format("{} are short of arms{}: their men make do with {}.", o.name, why, it->second.tiers[static_cast<std::size_t>(s)].name), {},
            o.id, kNoOutfit, o.holds.empty() ? std::string{} : o.holds.front());
    }
    o.gear.shown = s;
}

void World::gearSpoils(Person& killer, const Person& dead, const std::string& hold) {
    const GearLine* mine = gearLine(killer);
    const GearLine* theirs = gearLine(dead);
    if (!mine || !killer.active()) return;
    const int deadTier = gearTier(dead) >= 0 ? gearTier(dead) : 0;
    // Strict uniforms and weapons-only lines strip the dead for coin, never wear their armour; nor does anyone wear his own line's.
    if (!theirs || theirs == mine || theirs->spoils.empty() || mine->uniform || mine->weaponsOnly || !gearRng_.chance(rules::kSpoilChance)) {
        gearGain(killer, rules::kBattleWinXp, ", bought with what was stripped off the dead");
        return;
    }
    const GearSpoilDef& def = theirs->spoils[std::min<std::size_t>(static_cast<std::size_t>(deadTier), theirs->spoils.size() - 1)];
    if (std::ranges::any_of(killer.gear.spoils, [&](const GearSpoil& s) { return s.item == def.item; })) return;
    const Outfit* deadOutfit = outfit(dead.outfit);
    GearSpoil s{ def.item, def.look, dead.displayName() + (deadOutfit ? " of " + deadOutfit->name : std::string{}), now_ };
    if (static_cast<int>(killer.gear.spoils.size()) >= rules::kMaxSpoils) killer.gear.spoils.erase(killer.gear.spoils.begin());
    killer.gear.spoils.push_back(s);
    if (notable(killer) && !historyMode_) {
        const Outfit* ko = outfit(killer.outfit);
        log(EventKind::Gear,
            std::format("{}{} took {} off the body of {}{} and wears it now, for all to see.", killer.displayName(), ko ? " of " + ko->name : std::string{}, def.look,
                        s.from, hold.empty() ? std::string{} : " in " + hold),
            { killer.id, dead.id }, killer.outfit, dead.outfit, hold);
    }
}

void World::gearTookFromPlayer(Person& victor, const std::vector<HeldItem>& taken) {
    if (!gearRule(victor)) return;
    float xp = rules::kBeatPlayerXp;
    const GearLine* line = gearLine(victor);
    for (const auto& it : taken) {
        if (it.kind == ItemKind::Gold) xp += static_cast<float>(it.count) * rules::kPlayerGoldXp;
        if (it.kind != ItemKind::Weapon && it.kind != ItemKind::Armor) continue;
        for (auto& h : victor.held) {
            if (h.form != it.form || h.worn) continue;
            // A weapon is anyone's. Armour only if his line lets him: a strict uniform wears its own faction's armour only.
            bool wears = it.kind == ItemKind::Weapon;
            if (it.kind == ItemKind::Armor && !line->weaponsOnly) {
                if (!line->uniform) wears = true;
                else if (auto lf = data_.gear.lineForms.find(line->key); lf != data_.gear.lineForms.end())
                    wears = std::ranges::find(lf->second, it.form) != lf->second.end();
            }
            if (!wears) break;
            h.worn = true;
            xp += rules::kTrophyXp;
            const Outfit* o = outfit(victor.outfit);
            log(EventKind::Gear,
                std::format("{}{} wears your {} now. Anyone who sees {} knows whose it was.", victor.displayName(), o ? " of " + o->name : std::string{}, h.name,
                            him(victor)),
                { victor.id }, victor.outfit, kNoOutfit, victor.lastSeenHold, true);
            victor.story.push_back({ dateOf(now_).year, std::format("Took the stranger's own {} and wears it as a trophy.", h.name) });
            break;
        }
    }
    gearGain(victor, xp, ", bought with what was taken off you");
}

// ---- the daily round ------------------------------------------------------------------------------------------------

void World::gearGenesis() {
    gearRng_ = Rng(seed_ ^ 0x6765617221ULL, 0x2545F4914F6CDD1DULL);
    if (!data_.gear.loaded || !settings_.gearEnabled) return;
    for (auto& o : outfits_) {
        const GearRule* r = ruleForOutfit(data_.gear, &o);
        if (!r) continue;
        o.gear.armoury = std::clamp(r->start + gearRng_.range(-0.2f, 0.3f), 0.0f, static_cast<float>(r->cap) + 0.99f);
        o.gear.shown = gearStandard(o);
    }
    std::vector<PersonId> ids;
    for (PersonId id : sortedIds(people_)) {  // id order (world.h)
        const auto& p = people_.at(id);
        ids.push_back(id);
    }
    std::ranges::sort(ids);
    for (PersonId id : ids) {
        Person& p = people_.at(id);
        if (!gearRule(p)) continue;
        if (gearRng_.chance(0.1f)) p.gear.edge = std::max(p.gear.edge, 1);  // a veteran with better kit than most
        p.gear.shown = gearTier(p);
    }
}

void World::gearDaily() {
    // The years before the player don't buy or wear kit (gearGenesis arms everyone when he arrives), so the world's
    // purses come out of history as they always did.
    if (!data_.gear.loaded || !settings_.gearEnabled || historyMode_) return;
    for (auto& o : outfits_) {
        if (!o.present()) continue;
        const GearRule* r = ruleForOutfit(data_.gear, &o);
        if (!r) continue;
        auto& g = o.gear;
        if (g.armoury < 0) g.armoury = r->start;
        const float top = static_cast<float>(r->cap) + 0.99f;
        g.armoury -= rules::kWearPerDay;  // kit wears out, is lost or sold
        if (o.money < rules::kPoorMoney) g.armoury -= rules::kPovertyPerDay;
        const int heads = std::max(0, o.men) + static_cast<int>(roster(o.id).size());
        if (!o.lastStand() && g.armoury < top && now_ - g.lastRefit >= std::int64_t{ rules::kRefitDays } * kHoursPerDay) {
            const int cost = heads * rules::kRefitCostPerHead * (floorTier(g.armoury) + 1);
            const int fromFund = std::min(g.fund, cost);
            const int fromChest = cost - fromFund;
            if (o.money - fromChest >= rules::kRefitReserve + heads * rules::kRefitReservePerHead) {
                o.money = std::max(0, o.money - cost);  // the earmarked fund is coin in the chest too
                g.fund -= fromFund;
                g.spent += cost;
                g.armoury += rules::kRefitStep * settings_.gearPace;
                g.lastRefit = now_;
            }
        }
        g.fund = std::min(g.fund, std::max(0, o.money));  // the earmark can't outlive the coin
        g.armoury = std::clamp(g.armoury, 0.0f, top);
        const int s = gearStandard(o);
        if (g.shown >= 0 && s != g.shown && !historyMode_) {
            const auto& tierName = data_.gear.lines.at(r->line).tiers[static_cast<std::size_t>(s)].name;
            log(EventKind::Gear,
                s > g.shown ? std::format("{} have been buying arms; their men wear {} now.", o.name, tierName)
                            : std::format("{} can't keep their men in kit; they make do with {} now.", o.name, tierName),
                {}, o.id, kNoOutfit, o.holds.empty() ? std::string{} : o.holds.front());
        }
        g.shown = s;
    }
    std::vector<PersonId> ids;
    for (PersonId id : sortedIds(people_)) {  // id order: a loaded world walks it the same (world.h)
        const auto& p = people_.at(id);
        if (p.active() && (p.gear.xp > 0 || p.patron != kNoOutfit || notable(p))) ids.push_back(id);
    }
    std::ranges::sort(ids);  // id order: the rolls don't depend on hash order
    for (PersonId id : ids) {
        Person& p = people_.at(id);
        if (!gearRule(p)) continue;
        // A patron's gift, once.
        const Outfit* patron = outfit(p.patron);
        if (!p.gear.blessed && patron && patron->awake && p.patronFavour >= rules::kBlessFavour && gearRng_.chance(rules::kBlessChance)) {
            p.gear.blessed = true;
            p.gear.edge = std::min(rules::kMaxEdge + 1, p.gear.edge + 1);
            const std::string deity = patron->deity.empty() ? patron->name : patron->deity;
            auto text = data_.gear.blessings.contains(deity) ? data_.gear.blessings.at(deity) : data_.gear.blessings.contains("default") ? data_.gear.blessings.at("default")
                                                                                                                                      : std::string{ "{} has been armed by a patron's favour." };
            if (auto at = text.find("{}"); at != std::string::npos) text.replace(at, 2, p.displayName());
            if (!historyMode_) log(EventKind::Gear, text, { p.id }, p.outfit, kNoOutfit, p.lastSeenHold);
            p.story.push_back({ dateOf(now_).year, std::format("Armed by {}'s favour.", deity) });
            p.gear.shown = gearTier(p);
            continue;
        }
        if (p.gear.xp >= 1.0f) gearGain(p, 0.0f, " after a good season");
        gearShow(p, "");  // promotions and the outfit's standard move what he wears too
    }
}

// ---- persistence: one "gear" block, absent in older saves -----------------------------------------------------------

void World::gearToJson(json& root) const {
    json outfits = json::array();
    for (const auto& o : outfits_)
        if (o.gear.armoury >= 0) outfits.push_back({ o.key, o.gear.armoury, o.gear.lastRefit, o.gear.spent, o.gear.shown, o.gear.fund });
    json people = json::array();
    std::vector<const Person*> sorted;
    for (PersonId id : sortedIds(people_)) {  // id order: a loaded world walks it the same (world.h)
        const auto& p = people_.at(id);
        const PersonGear blank;
        if (p.gear.edge != blank.edge || p.gear.xp != blank.xp || p.gear.lastUp != blank.lastUp || p.gear.blessed || !p.gear.spoils.empty() ||
            p.gear.shown != blank.shown)
            sorted.push_back(&p);
    }
    std::ranges::sort(sorted, {}, &Person::id);
    for (const Person* p : sorted) {
        json spoils = json::array();
        for (const auto& s : p->gear.spoils) spoils.push_back({ s.item, s.look, s.from, s.hour });
        people.push_back({ p->id, p->gear.edge, p->gear.xp, p->gear.lastUp, p->gear.blessed, p->gear.shown, spoils });
    }
    root["gear"] = { { "rng", { gearRng_.state(), gearRng_.inc() } }, { "outfits", outfits }, { "people", people } };
}

void World::gearFromJson(const json& root) {
    auto g = root.find("gear");
    if (g == root.end()) {  // an older save: armouries start where the data says, people at their outfit's standard
        gearGenesis();
        return;
    }
    gearRng_.restore((*g)["rng"][0], (*g)["rng"][1]);
    for (const auto& oj : g->value("outfits", json::array()))
        if (Outfit* o = outfitByKey(oj[0].get<std::string>()))
            o->gear = { oj[1].get<float>(), oj[2].get<std::int64_t>(), oj[3].get<int>(), oj.size() > 5 ? oj[5].get<int>() : 0, oj[4].get<int>() };
    for (const auto& pj : g->value("people", json::array())) {
        Person* p = person(pj[0].get<PersonId>());
        if (!p) continue;
        p->gear.edge = pj[1];
        p->gear.xp = pj[2];
        p->gear.lastUp = pj[3];
        p->gear.blessed = pj[4];
        p->gear.shown = pj[5];
        for (const auto& s : pj[6]) p->gear.spoils.push_back({ s[0], s[1], s[2], s[3] });
    }
}

}  // namespace gb
