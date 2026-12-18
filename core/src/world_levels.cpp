// Skills and levels (docs/DESIGN.md "Levels"). Everyone the world knows carries the player's eighteen skills and a
// level. What he does is practice for the skills of what he carries: the weapon in his hand, a shield, the armour on his
// back, his spells, the tools of a thief's job. Practice raises a skill along the player's curve, every rise is
// experience toward his level (the new skill value, as the player's), and each level adds health, magicka or stamina by
// how he fights. Where it comes from: kills, duels, battles, jobs he carries out for others (by how hard and how bloody
// the job, the quiet skills for quiet work), hunts, raids and night work, a fight with the player, and drill with his
// outfit. The game adds what he gained since the world began to the actor it makes for him (Growth).
//
// No rolls: everything here is deterministic (the seed is a hash of the world seed and his id), so the rest of the
// world's draws stay exactly as they were.
#include "gb/calendar.h"
#include "gb/world.h"
#include "rules_levels.h"

#include <algorithm>
#include <cmath>
#include <format>
#include <nlohmann/json.hpp>

namespace gb {

using nlohmann::json;
namespace R = rules::lv;

const char* skillName(Skill s) {
    static constexpr const char* n[]{ "One-Handed", "Two-Handed", "Archery", "Block", "Smithing", "Heavy Armor", "Light Armor", "Pickpocket",
                                      "Lockpicking", "Sneak", "Alchemy", "Speech", "Alteration", "Conjuration", "Destruction", "Illusion",
                                      "Restoration", "Enchanting" };
    static_assert(std::size(n) == kSkillCount, "a name for every skill");
    const auto i = static_cast<std::size_t>(s);
    return i < kSkillCount ? n[i] : "";
}

bool Growth::any() const {
    return health || magicka || stamina || std::ranges::any_of(skills, [](int v) { return v != 0; });
}

namespace {

std::uint64_t mix(std::uint64_t a, std::uint64_t b) {
    std::uint64_t x = a * 0x9E3779B97F4A7C15ULL ^ (b + 0x632BE59BD9B4E019ULL);
    x ^= x >> 31;
    x *= 0xBF58476D1CE4E5B9ULL;
    x ^= x >> 29;
    return x ^ (x >> 32);
}

float unitOf(std::uint64_t h) { return static_cast<float>(h & 0xFFFFFF) / static_cast<float>(0x1000000); }

constexpr std::size_t ix(Skill s) { return static_cast<std::size_t>(s); }

float cost(int skill) { return R::kCostBase + std::pow(static_cast<float>(skill) / R::kCostScale, R::kCostExp); }
float need(int level) { return R::kLevelBase + R::kLevelMult * static_cast<float>(std::max(1, level) - 1); }

std::optional<Skill> armSkill(Arm a) {
    switch (a) {
    case Arm::Sword: case Arm::WarAxe: case Arm::Mace: case Arm::Dagger: return Skill::OneHanded;
    case Arm::Greatsword: case Arm::Battleaxe: case Arm::Warhammer: return Skill::TwoHanded;
    case Arm::Bow: return Skill::Archery;
    case Arm::Fire: case Arm::Frost: case Arm::Shock: return Skill::Destruction;
    case Arm::Conjure: return Skill::Conjuration;
    default: return std::nullopt;
    }
}

Skill styleSkill(Style s) {
    switch (s) {
    case Style::TwoHanded: return Skill::TwoHanded;
    case Style::Archer: return Skill::Archery;
    case Style::Mage: return Skill::Destruction;
    default: return Skill::OneHanded;
    }
}

// An armour material keyword (gear.json "materials"): light or heavy, as the game's own pieces of it are.
ArmorWeight materialWeight(std::string_view kw) {
    if (!kw.contains("ArmorMaterial")) return ArmorWeight::Unknown;
    if (kw.contains("Light") || kw.contains("Studded")) return ArmorWeight::Light;
    if (kw.contains("Heavy") || kw.contains("Plate") || kw.contains("Banded")) return ArmorWeight::Heavy;
    static constexpr std::string_view light[]{ "Hide", "Leather", "Scaled", "Elven", "Glass", "Dragonscale", "Stormcloak", "Hunter", "Vampire",
                                               "MoragTong", "Forsworn", "Shrouded", "Thieves" };
    static constexpr std::string_view heavy[]{ "Iron", "Steel", "Dwarven", "Orcish", "Ebony", "Dragonplate", "Daedric", "Dawnguard", "Falmer",
                                               "Imperial", "Nordic", "Stalhrim", "Bonemold" };
    for (auto w : light)
        if (kw.contains(w)) return ArmorWeight::Light;
    for (auto w : heavy)
        if (kw.contains(w)) return ArmorWeight::Heavy;
    return ArmorWeight::Unknown;
}

ArmorWeight weightWord(std::string_view w) {
    if (w == "heavy") return ArmorWeight::Heavy;
    if (w == "light") return ArmorWeight::Light;
    if (w == "clothes" || w == "robes" || w == "cloth") return ArmorWeight::Clothes;
    return ArmorWeight::Unknown;
}

bool notable(const Person& p) { return p.metPlayer || p.nemesis || p.tier == Tier::Leader || p.tier == Tier::Captain || p.tier == Tier::Lieutenant; }

void addShare(std::vector<std::pair<Skill, float>>& v, Skill s, float share) {
    for (auto& [k, w] : v)
        if (k == s) {
            w = std::max(w, share);
            return;
        }
    v.push_back({ s, share });
}

}  // namespace

// ---- what his kit trains --------------------------------------------------------------------------------------------

bool World::levelsOn(const Person& p) const { return settings_.levelsEnabled && p.race != Race::Dragon; }

ArmorWeight World::armorOf(const Person& p) const {
    if (p.skills.armor != ArmorWeight::Unknown) return p.skills.armor;  // the game saw him dressed
    if (const GearLine* line = gearLine(p); line && !line->weaponsOnly) {
        const int t = std::clamp(gearTier(p), 0, static_cast<int>(line->tiers.size()) - 1);
        const GearTier& tier = line->tiers[static_cast<std::size_t>(t)];
        if (auto w = weightWord(tier.armor); w != ArmorWeight::Unknown) return w;
        for (const auto& kw : tier.materials)
            if (auto w = materialWeight(kw); w != ArmorWeight::Unknown) return w;
        if (auto w = weightWord(line->armor); w != ArmorWeight::Unknown) return w;
    }
    return p.style == Style::Mage ? ArmorWeight::Clothes : ArmorWeight::Light;
}

std::vector<std::pair<Skill, float>> World::kitSkills(const Person& p) const {
    std::vector<std::pair<Skill, float>> v;
    // The weapon in his hand: what the game saw, else his kit (world_kit.cpp), else his style.
    Skill weapon = styleSkill(p.style);
    if (p.skills.weapon >= 0 && p.skills.weapon < static_cast<int>(kSkillCount)) weapon = static_cast<Skill>(p.skills.weapon);
    else if (auto a = armSkill(p.arm)) weapon = *a;
    addShare(v, weapon, R::kShareWeapon);
    // A shield on his arm.
    if (p.skills.shield == 1 || (p.skills.shield < 0 && p.style == Style::OneHandShield)) addShare(v, Skill::Block, R::kShareShield);
    // His armour.
    switch (armorOf(p)) {
    case ArmorWeight::Heavy: addShare(v, Skill::HeavyArmor, R::kShareArmor); break;
    case ArmorWeight::Light: addShare(v, Skill::LightArmor, R::kShareArmor); break;
    case ArmorWeight::Clothes:
        if (p.style == Style::Mage || weapon == Skill::Destruction || weapon == Skill::Conjuration) addShare(v, Skill::Alteration, R::kShareSecond);  // a mage's armour is a spell
        break;
    default: break;
    }
    // Second skills: the spells he carries, a sidearm, the other hand.
    for (std::size_t i = 0; i < kSkillCount; ++i)
        if (p.skills.schools & (1u << i)) addShare(v, static_cast<Skill>(i), R::kShareSecond);
    switch (p.style) {
    case Style::Mage:
        addShare(v, Skill::Restoration, R::kShareSecond);
        addShare(v, weapon == Skill::Conjuration ? Skill::Destruction : Skill::Conjuration, R::kShareSecond);
        break;
    case Style::Archer:
        addShare(v, Skill::OneHanded, R::kShareSecond);
        addShare(v, Skill::Sneak, R::kShareSecond);
        break;
    case Style::DualWield: addShare(v, Skill::OneHanded, R::kShareWeapon); break;
    default: break;
    }
    return v;
}

// ---- seeding: where a man starts -------------------------------------------------------------------------------------

PersonSkills World::levelSeed(const Person& p) const {
    PersonSkills s = p.skills;  // what the game saw on him stays
    const std::uint64_t h = mix(seed_ ^ 0x6C6576656C73ULL, p.id);
    const int* range = p.tier == Tier::Leader ? R::kStartLeader : p.tier == Tier::Captain ? R::kStartCaptain : p.tier == Tier::Lieutenant ? R::kStartLieutenant
                     : p.outfit == kNoOutfit                    ? R::kStartLoner
                                                                : R::kStartSoldier;
    int level = range[0] + static_cast<int>(h % static_cast<std::uint64_t>(range[1] - range[0] + 1));
    if (const int age = p.age(dateOf(now_).year); age > R::kStartAgeFrom)
        level += std::min(R::kStartAgeCap, static_cast<int>(static_cast<float>(age - R::kStartAgeFrom) * R::kStartPerYear));
    level = std::clamp(level, 1, R::kMaxLevel);
    s.level = s.startLevel = s.shown = level;
    s.levelXp = unitOf(h >> 24) * need(level) * 0.9f;
    s.health = s.magicka = s.stamina = 0;  // the game made him for this level: only what comes after is added
    s.practice = {};
    const float L = static_cast<float>(level);
    auto at = [&](float per) { return static_cast<std::uint8_t>(std::clamp(static_cast<int>(static_cast<float>(R::kSkillFloor) + per * L), R::kSkillFloor, 100)); };
    s.skill.fill(at(R::kStartOther));
    for (const auto& [sk, share] : kitSkills(p)) {
        const std::uint8_t v = at(share >= R::kShareWeapon ? R::kStartMain : R::kStartSecond);
        s.skill[ix(sk)] = std::max(s.skill[ix(sk)], v);
    }
    // A little of his own: one skill a few points better or worse than the rest of his kind.
    s.skill[(h >> 40) % kSkillCount] = static_cast<std::uint8_t>(std::clamp(static_cast<int>(s.skill[(h >> 40) % kSkillCount]) + static_cast<int>((h >> 48) % 9) - 2,
                                                                            R::kSkillFloor, 100));
    s.start = s.skill;
    return s;
}

PersonSkills World::skillsOf(const Person& p) const { return p.skills.seeded() || !levelsOn(p) ? p.skills : levelSeed(p); }

void World::levelEnsure(Person& p) {
    if (!p.skills.seeded() && levelsOn(p)) p.skills = levelSeed(p);
}

int World::levelOf(const Person& p) const { return p.skills.seeded() ? p.skills.level : levelsOn(p) ? levelSeed(p).level : 0; }

// Only once he is seeded (the player's arrival, or his first practice): the years before the player are the world's
// back-story, and the levels people start with already tell what those years made of them.
int World::fightingSkill(const Person& p) const {
    const PersonSkills& s = p.skills;
    if (!s.seeded() || !levelsOn(p)) return 0;
    int best = 0;
    for (Skill k : { Skill::OneHanded, Skill::TwoHanded, Skill::Archery, Skill::Destruction, Skill::Conjuration }) best = std::max(best, static_cast<int>(s.skill[ix(k)]));
    return best + s.level / 2;
}

// ---- practice and level-ups -----------------------------------------------------------------------------------------

void World::practise(Person& p, Skill sk, float uses) {
    PersonSkills& s = p.skills;
    const std::size_t i = ix(sk);
    if (uses <= 0 || s.skill[i] >= 100) return;
    s.practice[i] += std::min(uses * settings_.levelPace, R::kMaxPractice * cost(s.skill[i]));  // one day never makes a master
    while (s.skill[i] < 100 && s.practice[i] >= cost(s.skill[i])) {
        s.practice[i] -= cost(s.skill[i]);
        ++s.skill[i];
        s.levelXp += static_cast<float>(s.skill[i]);  // as the player: a rise is worth its new value
    }
    if (s.skill[i] >= 100) s.practice[i] = 0;
    while (s.level < R::kMaxLevel && s.levelXp >= need(s.level)) {
        s.levelXp -= need(s.level);
        ++s.level;
        s.lastUp = now_;
        // His choice at the level-up, as the player's: by how he fights, and a little of each over the years.
        const int n = s.level % 3;
        switch (p.style) {
        case Style::Mage: (n == 0 ? s.health : s.magicka) += R::kAttrPerLevel; break;
        case Style::Archer: (n == 0 ? s.health : s.stamina) += R::kAttrPerLevel; break;
        case Style::TwoHanded: case Style::DualWield: (n == 0 ? s.stamina : n == 1 ? s.health : s.stamina) += R::kAttrPerLevel; break;
        default: (n == 0 ? s.stamina : s.health) += R::kAttrPerLevel; break;
        }
    }
}

void World::train(Person& p, float uses, const std::string& why) {
    if (!levelsOn(p) || !p.active() || historyMode_ || uses <= 0) return;
    levelEnsure(p);
    const int before = p.skills.level;
    for (const auto& [sk, share] : kitSkills(p)) practise(p, sk, uses * share);
    levelShow(p, before, why);
}

void World::trainSkills(Person& p, std::initializer_list<Skill> skills, float uses, const std::string& why) {
    if (!levelsOn(p) || !p.active() || historyMode_ || uses <= 0) return;
    levelEnsure(p);
    const int before = p.skills.level;
    for (Skill sk : skills) practise(p, sk, uses);
    levelShow(p, before, why);
}

void World::levelKill(Person& killer, const Person& dead, const std::string& why) {
    train(killer, R::kKill + R::kKillPerLevel * static_cast<float>(levelOf(dead)), why);
}

void World::levelShow(Person& p, int before, const std::string& why) {
    PersonSkills& s = p.skills;
    if (s.level == before) return;
    const bool every = p.nemesis || p.metPlayer;
    const bool milestone = s.level / R::kShowEvery > s.shown / R::kShowEvery;
    if (notable(p) && (every || milestone)) {
        // His best skill of what he fights with: what people say of him.
        Skill best = Skill::OneHanded;
        for (const auto& [sk, share] : kitSkills(p))
            if (share >= R::kShareWeapon && s.skill[ix(sk)] >= s.skill[ix(best)]) best = sk;
        const Outfit* o = outfit(p.outfit);
        log(EventKind::Level,
            std::format("{}{} has grown more dangerous{}: level {} now, {} {}.", p.displayName(), o ? " of " + o->name : std::string{}, why, s.level,
                        skillName(best), s.skill[ix(best)]),
            { p.id }, p.outfit, kNoOutfit, p.lastSeenHold);
    }
    if (s.level / 10 > before / 10)
        p.story.push_back({ dateOf(now_).year, std::format("Had grown into a seasoned fighter (level {}).", s.level / 10 * 10), now_ });
    s.shown = s.level;
}

// ---- where practice comes from --------------------------------------------------------------------------------------

void World::levelsBattle(OutfitId winner, OutfitId loser, const std::string& hold) {
    if (!settings_.levelsEnabled || historyMode_) return;
    // Those who were there: the outfit's people in that hold, else its officers (they lead the fighting).
    auto fought = [&](OutfitId o) {
        std::vector<PersonId> here, officers;
        for (PersonId id : roster(o)) {
            const Person& p = people_.at(id);
            if (p.lastSeenHold == hold) here.push_back(id);
            if (p.tier != Tier::Soldier && p.tier != Tier::None) officers.push_back(id);
        }
        return here.empty() ? officers : here;
    };
    const std::string why = std::format(" after the fighting in {}", hold);
    for (PersonId id : fought(winner)) train(people_.at(id), R::kBattleWon, why);
    for (PersonId id : fought(loser)) train(people_.at(id), R::kBattleLost, why);
}

void World::levelsJob(const Contract& c, const JobType& t, JobEffect effect, bool bloody, bool success, int cut, const std::string& boss) {
    if (!settings_.levelsEnabled || historyMode_) return;
    const float share = success ? 1.0f : R::kJobFailed;
    const float fight = bloody ? R::kJobFight + R::kJobFightDifficulty * t.difficulty : 0.0f;
    const float quiet = R::kJobQuiet + static_cast<float>(std::max(0, cut)) * R::kJobPayUses;
    const std::string why = std::format(" on a {} for {}", t.name, boss);
    bool killed = false;
    for (PersonId a : c.agents) {
        Person* p = person(a);
        if (!p || !p->active()) continue;
        // The mark's death is the first man's kill; the rest fought beside him.
        if (success && effect == JobEffect::Kill && !killed)
            if (const Person* mark = person(c.targetPerson)) {
                levelKill(*p, *mark, why);
                killed = true;
                continue;
            }
        train(*p, fight * share, why);
        switch (effect) {
        case JobEffect::Steal: trainSkills(*p, { Skill::Sneak, Skill::Lockpicking, Skill::Pickpocket }, quiet * share, why); break;
        case JobEffect::Tribute: case JobEffect::Profit: trainSkills(*p, { Skill::Speech }, quiet * share, why); break;
        case JobEffect::Intel: trainSkills(*p, { Skill::Sneak, Skill::Speech }, quiet * share, why); break;
        case JobEffect::Recover: trainSkills(*p, { Skill::Sneak, Skill::Lockpicking }, quiet * share, why); break;
        case JobEffect::Weaken: if (!bloody) trainSkills(*p, { Skill::Sneak }, quiet * share, why); break;
        default: if (!bloody) train(*p, quiet * share * 0.5f, why); break;  // an escort, an arrest without blood: still a day under arms
        }
    }
}

void World::levelsPlanned(const PlannedEvent& e) {
    if (!settings_.levelsEnabled || historyMode_ || e.state == PlannedState::Void) return;
    if (e.contract != 0) return;  // a job carried out live: its men were paid in practice by the job (levelsJob)
    const bool blood = (e.result & (RKilled | RHurt | RCaught)) != 0 || e.won != 0 || e.kind == "raid" || e.kind == "checkpoint_raid";
    const bool quiet = (e.result & (RStolen | RTaken)) != 0;
    if (!blood && !quiet) return;
    const std::string why = e.verb.empty() ? std::string{} : std::format(" after they went to {}", e.verb);
    const Person* mark = (e.result & RKilled) ? person(e.target) : nullptr;
    for (PersonId a : e.actors) {
        Person* p = person(a);
        if (!p || !p->active()) continue;
        if (mark && mark->id != a) {
            levelKill(*p, *mark, why);
            mark = nullptr;
        } else if (blood) {
            train(*p, R::kEventFight, why);
        }
        if (quiet) trainSkills(*p, { Skill::Sneak, Skill::Lockpicking }, R::kEventQuiet, why);
    }
}

void World::equipmentSeen(Person& p, const EquipSeen& e) {
    if (e.armor != ArmorWeight::Unknown) p.skills.armor = e.armor;
    if (e.shield >= 0) p.skills.shield = static_cast<std::int8_t>(e.shield);
    if (e.weapon >= 0 && e.weapon < static_cast<int>(kSkillCount)) p.skills.weapon = static_cast<std::int8_t>(e.weapon);
    for (int s : e.schools)
        if (s >= 0 && s < static_cast<int>(kSkillCount)) p.skills.schools |= 1u << s;
    levelEnsure(p);  // a man the world never seeded starts from what he really carries
}

// His actor as the game made it: its level and skills become where he started, and everything he gained in the world
// rides on top of them, so his card says what the console says plus what the world taught him. Reported every time the
// game makes him (a leveled actor follows the player's level), so the start follows the game; the gains never change.
void World::actorStatsSeen(Person& p, const ActorStats& a) {
    if (!levelsOn(p) || a.level <= 0) return;
    levelEnsure(p);
    PersonSkills& s = p.skills;
    const int gained = std::max(0, s.level - s.startLevel);
    s.startLevel = std::clamp(a.level, 1, R::kMaxLevel);
    s.level = std::clamp(s.startLevel + gained, 1, R::kMaxLevel);
    s.levelXp = std::min(s.levelXp, need(s.level) - 1.0f);
    s.shown = std::max(s.shown, s.level);  // a new start is not news
    if (std::ranges::any_of(a.skills, [](int v) { return v > 0; }))
        for (std::size_t i = 0; i < kSkillCount; ++i) {
            const int gain = std::max(0, static_cast<int>(s.skill[i]) - static_cast<int>(s.start[i]));
            s.start[i] = static_cast<std::uint8_t>(std::clamp(a.skills[i], 0, 100));
            s.skill[i] = static_cast<std::uint8_t>(std::min(100, static_cast<int>(s.start[i]) + gain));
            if (s.skill[i] >= 100) s.practice[i] = 0;
        }
    s.based = true;
}

// ---- the daily round: drill ------------------------------------------------------------------------------------------

void World::levelsDaily() {
    if (!settings_.levelsEnabled || historyMode_) return;
    const int year = dateOf(now_).year;
    for (PersonId id : sortedIds(people_)) {  // id order: a loaded world walks it the same (world.h)
        Person& p = people_.at(id);
        if (!p.active() || !levelsOn(p)) continue;
        levelEnsure(p);  // newcomers since yesterday
        if (p.age(year) > R::kDrillAgeStop) continue;
        const Outfit* o = outfit(p.outfit);
        if (o && o->power()) continue;
        float drill = R::kDrillLoner;
        if (o) {
            switch (o->kind) {
            case OutfitKind::Army: case OutfitKind::Order: drill = R::kDrillArmy; break;
            case OutfitKind::Family: case OutfitKind::Guild: drill = R::kDrillLoner; break;
            default: drill = R::kDrillOther; break;
            }
            if (atWar(o->id)) drill *= R::kDrillWar;
        }
        if (p.tier == Tier::Leader || p.tier == Tier::Captain || p.tier == Tier::Lieutenant) drill *= R::kDrillOfficer;
        train(p, drill, "");
    }
}

void World::levelsGenesis() {
    if (!settings_.levelsEnabled) return;
    for (PersonId id : sortedIds(people_)) levelEnsure(people_.at(id));
}

// ---- views ------------------------------------------------------------------------------------------------------------

Growth World::growth(const Person& p) const {
    Growth g;
    if (!levelsOn(p) || !p.skills.seeded()) return g;
    const PersonSkills& s = p.skills;
    g.level = s.level;
    for (std::size_t i = 0; i < kSkillCount; ++i) g.skills[i] = std::max(0, static_cast<int>(s.skill[i]) - static_cast<int>(s.start[i]));
    g.health = s.health;
    g.magicka = s.magicka;
    g.stamina = s.stamina;
    return g;
}

LevelView World::levelView(const Person& p) const {
    LevelView v;
    if (!levelsOn(p)) return v;
    const PersonSkills s = skillsOf(p);
    v.level = s.level;
    v.gained = s.gained();
    v.progress = std::clamp(s.levelXp / need(s.level), 0.0f, 1.0f);
    std::vector<std::size_t> order(kSkillCount);
    for (std::size_t i = 0; i < kSkillCount; ++i) order[i] = i;
    std::ranges::stable_sort(order, [&](std::size_t a, std::size_t b) { return s.skill[a] > s.skill[b]; });
    for (std::size_t k = 0; k < 4 && k < order.size(); ++k)
        if (s.skill[order[k]] > R::kSkillFloor) v.skills.push_back({ skillName(static_cast<Skill>(order[k])), s.skill[order[k]] });
    for (const auto& [sk, share] : kitSkills(p)) v.trains += (v.trains.empty() ? "" : ", ") + std::string(skillName(sk));
    return v;
}

// ---- persistence: one "levels" block, absent in older saves -----------------------------------------------------------

void World::levelsToJson(json& root) const {
    json people = json::array();
    for (PersonId id : sortedIds(people_)) {  // id order (world.h)
        const PersonSkills& s = people_.at(id).skills;
        if (!s.seeded()) continue;
        // Practice saved exactly, never rounded: a loaded world must go on the same as the one that was saved.
        people.push_back({ id, s.level, s.startLevel, s.levelXp, s.skill, s.start, s.practice, { s.health, s.magicka, s.stamina }, s.lastUp, s.shown,
                           static_cast<int>(s.armor), s.shield, s.weapon, s.schools, s.based });
    }
    root["levels"] = { { "people", people } };
}

void World::levelsFromJson(const json& root) {
    auto l = root.find("levels");
    if (l == root.end()) {  // an older save: everyone starts where his rank and years put him
        levelsGenesis();
        return;
    }
    for (const auto& pj : l->value("people", json::array())) {
        Person* p = person(pj[0].get<PersonId>());
        if (!p || pj.size() < 14) continue;
        PersonSkills& s = p->skills;
        s.level = pj[1];
        s.startLevel = pj[2];
        s.levelXp = pj[3];
        for (std::size_t i = 0; i < kSkillCount && i < pj[4].size(); ++i) s.skill[i] = pj[4][i];
        for (std::size_t i = 0; i < kSkillCount && i < pj[5].size(); ++i) s.start[i] = pj[5][i];
        for (std::size_t i = 0; i < kSkillCount && i < pj[6].size(); ++i) s.practice[i] = pj[6][i];
        s.health = pj[7][0];
        s.magicka = pj[7][1];
        s.stamina = pj[7][2];
        s.lastUp = pj[8];
        s.shown = pj[9];
        s.armor = static_cast<ArmorWeight>(pj[10].get<int>());
        s.shield = pj[11];
        s.weapon = pj[12];
        s.schools = pj[13];
        s.based = pj.size() > 14 && pj[14].get<bool>();
    }
}

}  // namespace gb
