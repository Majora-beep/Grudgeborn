// World: setup, people, the player's deeds, encounters, the chronicle.
#include "gb/world.h"

#include "gb/calendar.h"
#include "gb/history.h"
#include "gb/names.h"
#include "rules.h"
#include "rules_travel.h"
#include "rules_levels.h"

#include <algorithm>
#include <format>

namespace gb {

// ---- names of enums ---------------------------------------------------------------

std::string_view toString(Race r) {
    static constexpr std::string_view n[]{ "Nord", "Imperial", "Breton", "Redguard", "Dunmer", "Altmer", "Bosmer", "Orsimer", "Khajiit", "Argonian", "Dragon", "Falmer", "Riekling" };
    return r < Race::Count ? n[static_cast<int>(r)] : "?";
}
std::string_view toString(Temper t) {
    static constexpr std::string_view n[]{ "Hothead", "Proud", "Cold", "Coward", "Greedy", "Loyal", "Drifter" };
    return t < Temper::Count ? n[static_cast<int>(t)] : "?";
}
std::string_view toString(Hate h) {
    static constexpr std::string_view n[]{ "None", "Resentful", "Vengeful", "Murderous" };
    return n[static_cast<int>(h)];
}
std::string_view toString(Notoriety v) {
    static constexpr std::string_view n[]{ "Unknown", "Noticed", "Wanted", "Hunted", "Blood Feud" };
    return n[static_cast<int>(v)];
}
std::string_view toString(Tier t) {
    switch (t) {
    case Tier::Leader: return "Leader";
    case Tier::Captain: return "Captain";
    case Tier::Lieutenant: return "Lieutenant";
    case Tier::Soldier: return "Soldier";
    default: return "None";
    }
}
std::string_view toString(MercyOutcome o) {
    static constexpr std::string_view n[]{ "Killed", "Softened", "Rested", "Humiliated", "Enraged", "LifeDebt", "ResentedDebt", "Broken", "Forgiven",
                                           "GaveUp", "Devoted", "Schemer" };
    return n[static_cast<int>(o)];
}
std::string_view toString(Offense o) {
    static constexpr std::string_view n[]{ "Insult", "Brawl", "Assault", "ShotAt", "Robbery", "Theft", "Pickpocket", "Intimidate", "HorseAttacked",
                                           "HorseStolen", "KilledFriend", "KilledKin", "KilledComrade", "Spared", "Greeting", "Gift", "Help", "Defused", "Mercy",
                                           "KickedWhileDown", "LootedWhileDown", "Healed", "Drink", "Coin" };
    static_assert(std::size(n) == static_cast<std::size_t>(Offense::Count), "a name for every offense");
    return o < Offense::Count ? n[static_cast<int>(o)] : "?";
}
std::string_view toString(EventKind k) {
    static constexpr std::string_view n[]{ "History", "Birth", "Death", "Killed", "Duel", "Marriage", "Jailed", "Sick", "Drunk", "Robbery",
                                           "Promotion", "Shakeup", "NewLeader", "Feud", "Flashpoint", "WarDeclared", "Battle", "Truce", "Peace",
                                           "CampTaken", "CampCleared", "Grudge", "Nemesis", "Forgiven", "PlayerDeed", "Funeral", "QuitLife",
                                           "Rescue", "Favour", "Omen", "LastStand", "WipedOut",
                                           "PlayerDefeated", "Title", "Alliance",
                                           "Hired", "JobDone", "JobFailed", "Betrayal", "Gear", "AllianceBroken",
                                           "Fed", "Drained", "Turned", "Cured", "Dread",
                                           "Unrest", "Ambush", "Execution", "Sabotage", "Brawl", "Challenge", "Song",
                                           "Hunt", "Raid", "Raised", "Checkpoint",
                                           "Joined", "Deserted", "Beast", "Discovered", "Level", "Roads",
                                           "Kidnapped" };
    static_assert(std::size(n) == static_cast<std::size_t>(EventKind::Kidnapped) + 1, "a name for every event kind");
    return n[static_cast<int>(k)];
}
std::string_view toString(OutfitKind k) {
    static constexpr std::string_view n[]{ "Army", "Gang", "Clan", "Cult", "Order", "Covert", "Guild", "Brood", "Horde", "Family", "Power" };
    return n[static_cast<int>(k)];
}
std::string_view toString(Agenda a) {
    static constexpr std::string_view n[]{ "Hold", "Expand", "Revenge", "Riches", "HuntPlayer", "Purge" };
    return n[static_cast<int>(a)];
}

// ---- Person ------------------------------------------------------------------------

std::string Person::fullName() const { return last.empty() ? first : first + " " + last; }
std::string Person::displayName() const {
    if (epithet.empty()) return fullName();
    return epithet.starts_with("the ") ? fullName() + " " + epithet : first + " " + epithet;
}
bool Person::kinOf(PersonId other) const {
    return std::ranges::any_of(bonds, [&](const Bond& b) { return b.other == other && b.kind != BondKind::Friend && b.kind != BondKind::Rival; });
}
bool Person::friendOf(PersonId other) const {
    return std::ranges::any_of(bonds, [&](const Bond& b) { return b.other == other && b.kind == BondKind::Friend; });
}

Notoriety Outfit::notoriety() const {
    if (playerHeat < 10) return Notoriety::Unknown;
    if (playerHeat < 30) return Notoriety::Noticed;
    if (playerHeat < 55) return Notoriety::Wanted;
    if (playerHeat < 80) return Notoriety::Hunted;
    return Notoriety::BloodFeud;
}

// ---- World -------------------------------------------------------------------------

World::World(std::uint64_t seed, WorldData data, WorldSettings settings) :
    rng_(seed), allyRng_(seed ^ 0xa11e5ULL, 0x5eed0fa11a9ce5ULL), data_(std::move(data)), settings_(settings), seed_(seed) {
    polRng_ = Rng(seed ^ 0x9E3779B97F4A7C15ULL, 0x632BE59BD9B4E019ULL);
    kidnapRng_ = Rng(seed ^ 0x6b69646e6170ULL, 0x6b69646e61707321ULL);  // world_kidnap.cpp: its own stream
    captiveRng_ = Rng(seed ^ 0x63617074ULL, 0x6361707469766521ULL);    // world_defeat.cpp: a captive's rescue and escapes
    cartRng_ = Rng(seed ^ 0x6361727473ULL, 0x6361727473726f61ULL);     // world_carts.cpp: the carts on the roads
    mindRng_ = Rng(seed ^ 0x6d696e6473ULL, 0x6d696e6473736565ULL);     // world_minds.cpp
    registerBuiltinBehaviours();  // world_plans.cpp
    registerNightCrimes();  // world_nightcrimes.cpp: the planned-event handlers (they hold this World: it is never copied)
    registerVampires();  // planned-event handlers (world_vampires.cpp: night_hunt)
    registerPolitics();  // world_politics.cpp: its planned events' handler
    registerRaids();  // world_raids.cpp: the "raid" kind on the planned-event model
    registerHunts();  // world_hunts.cpp: the hunts' planned-event resolvers
    checkpointsRegister();  // world_checkpoints.cpp: raids on roadblocks are planned events
}

Person* World::person(PersonId id) {
    auto it = people_.find(id);
    return it == people_.end() ? nullptr : &it->second;
}
const Person* World::person(PersonId id) const {
    auto it = people_.find(id);
    return it == people_.end() ? nullptr : &it->second;
}
// Asked for everyone near the player, many times a second: never a walk through all the people.
const PersonId* World::personOfRef(std::uint32_t ref) const {
    if (!ref) return nullptr;
    const std::uint64_t changes = GameRef::changes();
    if (refIndex_.seen != changes || refIndex_.people != people_.size()) {
        refIndex_.ids.clear();
        for (const auto& [id, p] : people_)
            if (p.gameRef) refIndex_.ids.emplace(p.gameRef, id);  // two with one reference: the first found, as ever
        refIndex_.seen = changes;
        refIndex_.people = people_.size();
    }
    const auto it = refIndex_.ids.find(ref);
    return it == refIndex_.ids.end() ? nullptr : &it->second;
}
Person* World::personByGameRef(std::uint32_t ref) {
    const PersonId* id = personOfRef(ref);
    return id ? person(*id) : nullptr;
}
const Person* World::personByGameRefConst(std::uint32_t ref) const {
    const PersonId* id = personOfRef(ref);
    return id ? person(*id) : nullptr;
}
Outfit* World::outfit(OutfitId id) { return id < outfits_.size() ? &outfits_[id] : nullptr; }
const Outfit* World::outfit(OutfitId id) const { return id < outfits_.size() ? &outfits_[id] : nullptr; }
Outfit* World::outfitByKey(std::string_view key) {
    for (auto& o : outfits_)
        if (o.key == key) return &o;
    return nullptr;
}

Relation& World::relation(OutfitId a, OutfitId b) { return relations_[{ std::min(a, b), std::max(a, b) }]; }
float World::relationValue(OutfitId a, OutfitId b) const {
    auto it = relations_.find({ std::min(a, b), std::max(a, b) });
    return it == relations_.end() ? 0.0f : it->second.value;
}
War* World::warBetween(OutfitId a, OutfitId b) {
    for (auto& w : wars_)
        if (w.running() && ((w.attacker == a && w.defender == b) || (w.attacker == b && w.defender == a))) return &w;
    return nullptr;
}

bool World::untouchable(const Person& p) const {
    const Outfit* o = outfit(p.outfit);
    if (o && p.lore) return o->loreLeaderLocked;  // one of the game's own officers (world_lore.cpp)
    return o && o->leader == p.id && !o->loreLeader.empty() && o->loreLeaderLocked && p.first == o->loreLeader;
}

std::vector<PersonId> World::roster(OutfitId id) const {
    std::vector<PersonId> out;
    for (const auto& [pid, p] : people_)
        if (p.outfit == id && p.active()) out.push_back(pid);
    std::ranges::sort(out, [&](PersonId a, PersonId b) {
        const auto& pa = people_.at(a);
        const auto& pb = people_.at(b);
        return pa.tier != pb.tier ? pa.tier < pb.tier : a < b;
    });
    return out;
}

void World::log(EventKind kind, std::string text, std::vector<PersonId> who, OutfitId a, OutfitId b, std::string hold, bool player) {
    if (!who.empty() && kind != EventKind::Omen) mortalDeed(who.front(), kind);  // the doer's patron notices, even in the old history
    if (!who.empty()) recruitDeed(kind, who, text);  // killings and robberies open doors (world_recruit.cpp)
    if (historyMode_) {
        switch (kind) {
        case EventKind::Joined: case EventKind::Deserted: case EventKind::Beast:
        case EventKind::Sick: case EventKind::Drunk: case EventKind::Marriage: case EventKind::Jailed:
        case EventKind::Robbery: case EventKind::Feud: case EventKind::Promotion: case EventKind::Funeral:
        case EventKind::Fed: case EventKind::Cured:  // the years before: only the dead and the turned are remembered
            return;
        default: break;
        }
    }
    chronicle_.push_back({ now_, kind, std::move(text), std::move(who), a, b, std::move(hold), player });
    if (player) storyFromChronicle(chronicle_.back());  // the player's story keeps its own copy (world_story.cpp)
    if (static_cast<int>(chronicle_.size()) > settings_.maxChronicle) {
        chronicle_.erase(chronicle_.begin(), chronicle_.begin() + (static_cast<long long>(chronicle_.size()) - settings_.maxChronicle));
    }
    if (onChronicle) onChronicle(chronicle_.back());
}

Person& World::createPerson(Race race, bool female, OutfitId outfitId, Tier tier, const std::string& hold, std::string_view given) {
    const PersonId id = nextPersonId_++;
    Person& p = people_[id];
    p.id = id;
    p.race = race;
    p.female = female;
    p.outfit = outfitId;
    p.tier = tier;
    const int year = dateOf(now_).year;
    const int minAge = tier == Tier::Leader ? 32 : tier == Tier::Captain ? 26 : 18;
    p.birthYear = year - rng_.range(minAge, minAge + 24);
    if (race == Race::Dragon) {
        p.female = false;
        p.birthYear = year - rng_.range(3000, 4000);  // Merethic Era
    }

    const Outfit* o = outfit(outfitId);
    p.temper = rules::rollTemper(rng_, o ? o->kind : OutfitKind::Gang, tier);
    p.traits = { rng_.signedUnit() * 0.7f, rng_.signedUnit() * 0.7f, rng_.signedUnit() * 0.7f, rng_.signedUnit() * 0.7f };
    if (p.temper == Temper::Hothead) p.traits.violence = std::max(p.traits.violence, 0.3f);
    if (p.temper == Temper::Coward) p.traits.violence = std::min(p.traits.violence, -0.2f);
    static constexpr std::array<std::pair<Quirk, float>, 8> quirkOdds{ { { QDrunk, 0.18f }, { QGambler, 0.12f }, { QBraggart, 0.12f }, { QTraitor, 0.05f },
                                                                         { QHonest, 0.1f }, { QSuperstitious, 0.1f }, { QSadist, 0.04f }, { QFamily, 0.15f } } };
    for (auto [q, odds] : quirkOdds)
        if (rng_.chance(odds)) p.quirks |= q;
    p.needs = { rng_.unit() * 0.5f, rng_.unit() * 0.5f, rng_.unit() * 0.5f, rng_.unit() * 0.5f, rng_.unit() * 0.5f };

    auto n = generateName(rng_, data_, race, female, {}, { tier, p.temper });
    if (!given.empty()) n = splitName(given);
    p.first = n.first;
    p.last = n.last;
    p.epithet = n.epithet;
    writeLifeStory(rng_, data_, p, year);
    if (!hold.empty()) p.lastSeenHold = hold;
    else if (o && !o->holds.empty()) p.lastSeenHold = rng_.pick(o->holds);
    if (p.homeHold.empty()) p.homeHold = p.lastSeenHold;
    recruitBorn(p);  // world_recruit.cpp: his outfit's blood, faith and ground
    assignPatron(p);
    return p;
}

Person& World::meetStranger(Race race, bool female, OutfitId outfitId, const std::string& hold, std::uint32_t gameRef, std::uint32_t gameBase,
                            std::string_view given) {
    Person& p = createPerson(race, female, outfitId, outfitId == kNoOutfit ? Tier::None : Tier::Soldier, hold, given);
    p.gameRef = gameRef;
    p.gameBase = gameBase;
    p.metPlayer = true;
    adoptMind(p);  // world_minds.cpp: someone he knew by sight is who he was
    ensureKit(p);
    return p;
}

// ---- genesis -------------------------------------------------------------------------

void World::populateOutfit(OutfitId oid) {
    // Outfit ids follow data order (genesis and fromJson both build them that way).
    const auto& def = data_.outfits[oid];
    Outfit& o = outfits_[oid];
    o.men = def.startMen;
    o.money = def.startMoney;
    o.supplies = def.startSupplies;
    o.menCap = def.startMen * 3 / 2;
    o.loreLeaderLocked = settings_.lockLoreLeaders;
    o.lastShakeup = now_;
    if (o.power()) {
        o.men = 0;
        o.money = 0;
        o.menCap = 0;
        if (o.races.empty()) return;  // a Prince or a Divine: no mortals on its roster, it acts through followers and omens
    }

    // A lore leader already leading another outfit (Ulfric: the Stormcloaks and Eastmarch) is the same person.
    if (!o.loreLeader.empty()) {
        for (const auto& other : outfits_) {
            const Person* l = person(other.leader);
            if (other.id != oid && l && l->first == o.loreLeader && l->alive) {
                outfits_[oid].leader = l->id;
                break;
            }
        }
    }
    const bool sharedLeader = outfits_[oid].leader != kNoPerson;
    // The game's own leader is who the game says; only an invented one is rolled (a player's Yamarz was a woman).
    const bool rolled = rng_.chance(0.2f);
    const bool femaleLeader = o.loreLeader.empty() ? rolled : o.loreLeaderFemale;
    const Race leaderRace = sharedLeader ? Race::Nord : rosterRace(o);
    Person& leader = sharedLeader ? people_.at(outfits_[oid].leader) : createPerson(o.loreLeader.empty() ? leaderRace : o.loreLeaderRace.value_or(leaderRace), femaleLeader, oid, Tier::Leader, {});
    if (sharedLeader) {
        leader.story.push_back({ dateOf(now_).year, "Also leads " + o.name + ".", now_ });
    } else if (!o.loreLeader.empty()) {
        // The game's own leader: keep his real name, no invented surname or epithet.
        leader.first = o.loreLeader;
        leader.last.clear();
        leader.epithet.clear();
        leader.story.insert(leader.story.begin(), { dateOf(now_).year, "Leads " + o.name + ".", now_ });
    }
    outfits_[oid].leader = leader.id;
    // The game's own officers take their seats first (Galmar under Ulfric); invented men fill the seats left over.
    seatLoreRanks(oid);
    const auto loreIn = [&](Tier t) { return static_cast<int>(std::ranges::count(o.loreRanks, t, &LoreRank::tier)); };
    // An outfit with no officers in the data (the Psijics: a leader and his monks) gets none invented.
    const int captains = def.officers > 0 ? o.seatCaptains : 0, lieutenants = def.officers > 0 ? o.seatLieutenants : 0;
    for (int c = loreIn(Tier::Captain); c < captains; ++c) createPerson(rosterRace(outfits_[oid]), rng_.chance(0.2f), oid, Tier::Captain, {});
    for (int l = loreIn(Tier::Lieutenant); l < lieutenants; ++l) createPerson(rosterRace(outfits_[oid]), rng_.chance(0.2f), oid, Tier::Lieutenant, {});
    for (int s = loreIn(Tier::Soldier); s < def.soldiers; ++s) createPerson(rosterRace(outfits_[oid]), rng_.chance(0.2f), oid, Tier::Soldier, {});

    // Kin and friends inside the outfit.
    auto members = roster(oid);
    if (outfits_[oid].power()) {  // the Psijics' monks live on Artaeum, not in Skyrim's holds
        for (PersonId m : members) people_.at(m).lastSeenHold = "Artaeum";
        return;
    }
    for (std::size_t m = 1; m < members.size(); ++m) {
        Person& a = people_.at(members[m]);
        if (!rng_.chance(0.18f)) continue;
        Person& b = people_.at(members[static_cast<std::size_t>(rng_.range(0, static_cast<int>(members.size()) - 1))]);
        if (b.id == a.id || untouchable(a) || untouchable(b)) continue;
        const bool kin = a.race == b.race && rng_.chance(0.5f);
        if (kin) {
            if (a.race == Race::Nord || a.race == Race::Imperial || a.race == Race::Breton || a.race == Race::Redguard || a.race == Race::Orsimer) a.last = b.last;
            a.bonds.push_back({ BondKind::Sibling, b.id });
            b.bonds.push_back({ BondKind::Sibling, a.id });
        } else {
            a.bonds.push_back({ BondKind::Friend, b.id });
            b.bonds.push_back({ BondKind::Friend, a.id });
        }
    }
}

void World::seedRelations(OutfitId id) {
    // Defaults by kind, then outfits.json's starting values; old hatreds come with old wrongs.
    for (OutfitId other = 0; other < outfits_.size(); ++other) {
        if (other == id) continue;
        relation(id, other).value = rules::defaultRelation(outfits_[id], outfits_[other]);
    }
    for (const auto& [pair, value] : data_.relations) {
        Outfit* a = outfitByKey(pair.first);
        Outfit* b = outfitByKey(pair.second);
        if (!a || !b || (a->id != id && b->id != id)) continue;
        Relation& r = relation(a->id, b->id);
        r.value = value;
        r.grievance = std::max(0.0f, -value * 0.3f);
    }
}

void World::genesis(std::int64_t nowHour) {
    const std::int64_t startOfHistory = nowHour - std::int64_t{ settings_.historyYears } * kDaysPerYear * kHoursPerDay;
    now_ = startOfHistory;

    // Outfits and their people.
    outfits_.clear();
    for (const auto& def : data_.outfits) {
        Outfit o = def.outfit;
        o.id = static_cast<OutfitId>(outfits_.size());
        outfits_.push_back(std::move(o));
    }
    for (OutfitId id = 0; id < outfits_.size(); ++id) populateOutfit(id);

    // Camps.
    camps_ = data_.camps;
    for (std::size_t c = 0; c < camps_.size() && c < data_.campHolders.size(); ++c) {
        if (Outfit* o = outfitByKey(data_.campHolders[c])) camps_[c].holder = o->id;
    }
    // Each outfit keeps its treasury and its supplies at one camp each (world_camps.cpp).
    ensureCampDuties();

    for (OutfitId id = 0; id < outfits_.size(); ++id) seedRelations(id);
    seedAlliances();  // the pacts that stand when the world begins (world_alliances.cpp)
    if (settings_.recruitEnabled) seedCommoners();  // the ordinary folk of each hold (world_recruit.cpp)

    // Years of history before the player arrives: one coarse step per day.
    historyMode_ = true;
    while (now_ + kHoursPerDay <= nowHour) {
        now_ += kHoursPerDay;
        daily();
        for (int i = 0; i < 3; ++i) lifeEvents();
    }
    historyMode_ = false;
    now_ = nowHour;
    townsfolkDaily();  // world_townsfolk.cpp: the towns' people, as the player finds them
    ensureKits();
    checkpointsGenesis();  // roadblocks for the wars running as the player arrives (world_checkpoints.cpp)
    gearGenesis();  // armouries and veterans as the player finds them (world_gear.cpp)
    levelsGenesis();  // everyone's skills and level by rank, years and kit (world_levels.cpp)
    caravansDaily();  // carts on the roads from the first day (world_carts.cpp)
    arrived_ = nowHour;  // the Chronicle tab starts here: the years before are the world's back-story, not history
}

// ---- time ------------------------------------------------------------------------------

void World::advanceTo(std::int64_t nowHour) {
    if (nowHour <= now_) return;
    constexpr std::int64_t kMaxStep = std::int64_t{ 30 } * kHoursPerDay;
    if (nowHour - now_ > kMaxStep) now_ = nowHour - kMaxStep;  // a very long wait: the world skips ahead
    skipping_ = nowHour - now_ > 1;  // a wait, sleep or journey: planned events settle off-screen
    while (now_ < nowHour) {
        ++now_;
        hourly();
        if (now_ % kHoursPerDay == 0) daily();
    }
    skipping_ = false;
}

// ---- the player's deeds -------------------------------------------------------------------

float World::blowShare(Person& p, float add) const {
    if (!inFight(p)) p.fightGrudge = 0;
    const float most = add * rules::kFightCap;
    if (p.fightGrudge > 0) add *= rules::kFightBlowShare;
    add = std::clamp(add, 0.0f, std::max(0.0f, most - p.fightGrudge));
    p.fightGrudge += add;
    p.fightAt = now_;
    return add;
}

// ---- behind a mask --------------------------------------------------------------------------

// One who has fought the player before, or hates him, knows his walk and his voice.
bool World::knowsUnderMask(const Person& p) const { return p.nemesis || p.grudge >= rules::kMaskKnows || p.encounters >= 2; }

void World::maskedWrong(Person& p, Offense what, const OffenseContext& ctx) {
    if (ctx.lethal) return;
    float add = rules::offenseWeight(what) * settings_.grudgeScale * rules::temperGrudgeScale(p.temper, what);
    if (ctx.blow) add = blowShare(p, add);
    p.maskGrudge = std::clamp(p.maskGrudge + add, 0.0f, 200.0f);
    p.maskedAt = now_;
    if (!ctx.hold.empty()) p.lastSeenHold = ctx.hold;
}

void World::unmasked(PersonId id, const std::string& how) {
    Person* p = person(id);
    if (!p || !p->alive || p->maskGrudge <= 0) return;
    p->grudge = std::clamp(p->grudge + p->maskGrudge, 0.0f, 200.0f);
    p->maskGrudge = 0;
    p->maskTold = false;
    p->metPlayer = true;
    p->memories.push_back({ now_, std::string(toString(Offense::Assault)), 1.0f });
    p->story.push_back({ dateOf(now_).year, std::format("Learned who the masked stranger was: {}.", how), now_ });
    log(EventKind::Grudge, std::format("{} knows it was you behind the mask: {}.", p->displayName(), how), { p->id }, p->outfit, kNoOutfit, p->lastSeenHold, true);
    updateHate(*p);
}

void World::masksDaily() {
    std::vector<PersonId> asking;
    for (const auto& [id, p] : people_)
        if (p.maskGrudge > 0) asking.push_back(id);
    if (asking.empty()) return;  // no roll unless there is someone: other worlds go on as they did
    std::ranges::sort(asking);
    const float talk = rules::kMaskTalk * static_cast<float>(std::min<std::size_t>(asking.size(), 10));  // a mask many have seen is talked about
    for (const PersonId id : asking) {
        Person& p = people_.at(id);
        if (!p.active() || inFight(p)) continue;
        p.maskGrudge -= rules::grudgeFadePerDay(p.temper) * 0.5f;
        if (p.maskGrudge <= 0) {
            p.maskGrudge = 0;
            p.maskTold = false;
            continue;
        }
        const float bent = p.maskGrudge >= rules::breakingPoint(p.temper) ? rules::kMaskHunts : rules::kMaskAsks;  // enough to hunt him down
        if (rng_.chance(std::min(0.5f, (bent + talk) * std::clamp(1.0f + p.traits.wits, 0.4f, 1.6f)))) unmasked(id, "he asked the right people");
    }
}

void World::recordOffense(PersonId victim, Offense what, const OffenseContext& ctx) {
    Person* p = person(victim);
    if (!p || !p->alive) return;
    const float base = rules::offenseWeight(what);
    const bool kindness = base < 0;
    if (!kindness && !ctx.faceSeen && !(ctx.masked && knowsUnderMask(*p))) {  // he can't put a face to it
        if (ctx.masked) maskedWrong(*p, what, ctx);
        return;
    }
    p->metPlayer = true;
    if (ctx.lethal) return;  // it killed him: the death is told by recordDeath, and the dead bear no grudge
    const float before = p->grudge;
    float add = base * settings_.grudgeScale * rules::temperGrudgeScale(p->temper, what);
    if (ctx.blow && !kindness) add = blowShare(*p, add);
    p->grudge = std::clamp(p->grudge + add, 0.0f, 200.0f);
    if (!ctx.hold.empty()) p->lastSeenHold = ctx.hold;
    p->memories.push_back({ now_, std::string(toString(what)), std::abs(base) / 40.0f });
    onPlayerDeed(*p, what);  // debts both ways (world_favors.cpp)

    // An outfit that thinks well of the player (one whose enemies he wiped out) is slower to take offence.
    if (Outfit* o = outfit(p->outfit); o && !kindness) {
        const float heatBefore = o->playerHeat;
        o->playerHeat = std::min(100.0f, o->playerHeat + base * 0.15f * std::clamp(1.0f - o->regard / 200.0f, 0.5f, 1.5f));
        alliesHearOfPlayer(o->id, o->playerHeat - heatBefore);  // a wrong to one is a wrong to its allies
    }
    if (ctx.witnessed && !kindness) {
        for (const auto& b : p->bonds)
            if (Person* q = person(b.other); q && q->active() && b.kind != BondKind::Rival) q->grudge += base * 0.25f;
    }
    if (std::abs(p->grudge - before) > 0.01f) updateHate(*p);
}

void World::updateHate(Person& p) {
    const float brk = rules::breakingPoint(p.temper);
    if (p.resolve != Resolve::Hunts) {  // abandoned hope: never comes in person again (a schemer pays others)
        p.nemesis = false;
        p.hate = p.resolve == Resolve::Schemer ? (p.grudge < brk ? Hate::None : p.grudge < brk + 25 ? Hate::Resentful : p.grudge < brk + 60 ? Hate::Vengeful : Hate::Murderous)
                                               : Hate::None;
        return;
    }
    if (biding(p) && p.grudge >= brk * 0.35f) {
        // Mending, or bound by a resented debt: the hate is kept, but he isn't hunting (wakeBiding brings him back).
        p.nemesis = false;
        p.hate = p.grudge < brk ? Hate::None : p.grudge < brk + 25 ? Hate::Resentful : p.grudge < brk + 60 ? Hate::Vengeful : Hate::Murderous;
        return;
    }
    if (!p.nemesis && inFight(p)) {  // still fighting him: a man becomes a nemesis by living through it (fightsOver)
        p.hate = Hate::None;
        return;
    }
    const Hate oldHate = p.hate;
    const bool wasNemesis = p.nemesis;
    if (!p.nemesis && p.grudge >= brk && p.temper == Temper::Coward && rng_.chance(rules::kCowardSchemes)) {
        // Too afraid to come himself: he pays others to do it (wakeBiding runs his schemes).
        p.resolve = Resolve::Schemer;
        p.schemeAt = now_ + std::int64_t{ rng_.range(1, 4) } * kHoursPerDay;
        p.goal = { GoalKind::Revenge, kNoPerson };
        p.story.push_back({ dateOf(now_).year, "Swore revenge on the player, but would never face him himself.", now_ });
        log(EventKind::Nemesis, std::format("{} hates you, but is too afraid to face you. {} will pay others to do it.", p.displayName(), p.female ? "She" : "He"),
            { p.id }, p.outfit, kNoOutfit, p.lastSeenHold, true);
        updateHate(p);  // the schemer branch: hate kept, never a nemesis in person
        return;
    }
    if (!p.nemesis && p.grudge >= brk) {
        p.nemesis = true;
        p.goal = { GoalKind::Revenge, kNoPerson };
        log(EventKind::Nemesis, std::format("{} will not forget what you did. {} is now your nemesis.", p.displayName(), p.female ? "She" : "He"), { p.id },
            p.outfit, kNoOutfit, p.lastSeenHold, true);
    }
    if (p.nemesis) {
        p.hate = p.grudge < brk + 25 ? Hate::Resentful : p.grudge < brk + 60 ? Hate::Vengeful : Hate::Murderous;
        if (p.grudge < brk * 0.35f) {  // he let it go
            p.nemesis = false;
            p.hate = Hate::None;
            if (p.goal.kind == GoalKind::Revenge) p.goal = {};
            log(EventKind::Forgiven, std::format("{} has let go of his grudge against you.", p.displayName()), { p.id }, p.outfit, kNoOutfit, {}, true);
        }
    } else {
        p.hate = Hate::None;
    }
    if (wasNemesis && p.nemesis && p.hate > oldHate) {
        log(EventKind::Grudge, std::format("{}'s hatred deepens: {}.", p.displayName(), toString(p.hate)), { p.id }, p.outfit, kNoOutfit, {}, true);
    }
}

void World::fightsOver() {
    std::vector<PersonId> done;
    for (const auto& [id, p] : people_)
        if (p.fightAt >= 0 && !inFight(p)) done.push_back(id);
    std::ranges::sort(done);  // the same order after a load
    for (const PersonId id : done) {
        Person& p = people_.at(id);
        if (p.beatenFrom >= 0 && p.alive && !p.nemesis) takesGrudge(p, MercyReport{}, false), p.beatenFrom = -1;  // the verdict never came: as if let go
        p.fightAt = -1;
        p.fightGrudge = 0;
        if (p.alive && p.maskGrudge > 0 && !p.maskTold) {
            p.maskTold = true;
            p.story.push_back({ dateOf(now_).year, "Was set upon by a masked stranger, and lived.", now_ });
            log(EventKind::Grudge, std::format("{} lived, and wants to know who the masked stranger was.", p.displayName()), { p.id }, p.outfit, kNoOutfit, p.lastSeenHold, true);
        }
        if (p.alive && !p.presumedDead) updateHate(p);
    }
}

void World::recordDowned(PersonId victim, bool spine) {
    Person* p = person(victim);
    if (!p || !p->alive) return;
    p->fightAt = -1;  // he lived through it
    ++p->scars;
    p->grudge += 20 * settings_.grudgeScale;
    if (spine && rng_.chance(0.6f)) {
        p->crippled = true;
        log(EventKind::PlayerDeed, std::format("{} lived, but will never walk right again.", p->displayName()), { p->id }, p->outfit, kNoOutfit, {}, true);
    } else {
        log(EventKind::PlayerDeed, std::format("{} survived you, scarred and angrier.", p->displayName()), { p->id }, p->outfit, kNoOutfit, {}, true);
    }
    scarWounds(*p, true);
    train(*p, rules::lv::kSurvivedPlayer, " from surviving you");  // world_levels.cpp
    updateHate(*p);
}

void World::recordDeath(PersonId victim, bool byPlayer, const std::string& hold) { recordDeath(victim, byPlayer, hold, KillSight{}); }

void World::recordDeath(PersonId victim, bool byPlayer, const std::string& hold, const KillSight& sight) {
    Person* p = person(victim);
    if (!p || !p->alive) return;
    if (!byPlayer && shieldedFromSim(*p)) return;  // the world never kills a locked lore leader or a wipeable outfit's last seats off-screen
    if (byPlayer) onKilledByPlayer(*p);          // one who spared you: Oathbreaker
    if (byPlayer) {
        const bool sure = sureDeath_.who == p->id && (sureDeath_.soul || sureDeath_.fire || sureDeath_.head);
        if (p->gameRef && !sure) {  // his head may yet be off (bodySevered, world_comeback.cpp)
            if (freshBodies_.size() >= 16) freshBodies_.erase(freshBodies_.begin());
            freshBodies_.push_back({ p->id, p->gameRef, now_, hold, sight, p->tier, p->nemesis, p->injuries, p->might, p->story.size(), p->epithet });
        }
        if (cheatsDeath(*p)) return;   // you think he's dead...
    }
    p->alive = false;
    p->deathHour = now_;
    if (!hold.empty()) p->lastSeenHold = hold;  // where he fell: where they will look for him
    leadsOnDown(p->id);  // world_intel.cpp: one of the men at a lead's place
    log(byPlayer ? EventKind::Killed : EventKind::Death,
        byPlayer ? std::format("You killed {}{}.", p->displayName(), p->outfit != kNoOutfit ? std::format(" of {}", outfits_[p->outfit].name) : "")
                 : std::format("{} is dead.", p->displayName()),
        { p->id }, p->outfit, kNoOutfit, hold, byPlayer);
    if (Outfit* o = outfit(p->outfit); o && byPlayer && o->leader == p->id) o->leader = kNoPerson;  // the seat is filled at the next shake-up
    if (p->townlife.resident()) townShock(p->townlife.town, std::format("{} was killed", p->displayName()), byPlayer ? 0.6f : 0.45f);  // world_street.cpp
    if (!byPlayer) {
        kinHearOfDeath(*p, false);
        titleHolderDied(*p, false);  // world_title.cpp: the title ends, his alliances fade
        jobsOnDeath(p->id, false);
        raidsOnDeath(p->id, false);  // world_raids.cpp: a raid's lead killed before it set out
        membershipOnDeath(p->id, false);  // world_membership.cpp: an empty seat in an outfit the player belongs to
        return;
    }
    playerKillSettled(*p, hold, sight, false);
}

void World::playerKillSettled(Person& dead, const std::string& hold, const KillSight& sight, bool kinTold) {
    Person* p = &dead;
    // Heat, the town's opinion and his kin's grudges wait until someone knows it was the player (world_witness.cpp);
    // without the game's look at the kill (sight.scanned false) that is now.
    openCase(*p, Blame{}, hold, sight, false, kinTold);
    powersNoteKill(p->outfit);  // the Powers see everything
    if (Outfit* patron = outfit(p->patron); patron && patron->awake && p->patronFavour >= 50) changeFavour(*patron, -3);
    titleHolderDied(*p, true);  // world_title.cpp: the title ends; the player takes the fame back (he knows he did it)
    jobsOnDeath(p->id, true);   // a contract on him is done whoever knows it
    raidsOnDeath(p->id, true);  // world_raids.cpp: a raid's lead killed before it set out
    membershipOnDeath(p->id, true);  // world_membership.cpp: enemies made, betrayal, an empty seat
    threatKept(*p, hold);    // world_threats.cpp: a threat letter carried out shakes his outfit
}

// ---- encounters ----------------------------------------------------------------------------

std::optional<EncounterRequest> World::pollEncounter(const PlayerContext& ctx, float dtHours) {
    if (dtHours <= 0) return std::nullopt;
    if (!ctx.inQuestScene) {
        if (auto m = meetingEncounter(ctx)) return m;  // a meeting agreed by letter (world_letters.cpp)
        if (auto forFollower = followerEncounter(ctx, dtHours)) return forFollower;  // world_followers.cpp
        if (auto j = jobEncounter(ctx, dtHours)) return j;  // hired blades, a job's mark (world_jobs.cpp)
    }
    const PersonId due = threatDue();  // he said he was coming: he sets out wherever the player is (world_threats.cpp)
    if (due == kNoPerson && ctx.inQuestScene) return std::nullopt;
    float worst = 0;
    for (const auto& o : outfits_)
        if (o.present() && (!o.provokedOnly || o.playerHeat >= 30)) worst = std::max(worst, o.playerHeat);
    auto inSkyrim = [&](const Person& p) { const Outfit* o = outfit(p.outfit); return !o || !o->away(); };
    int nemeses = 0;
    for (PersonId id : sortedIds(people_)) {  // id order: a loaded world walks it the same (world.h)
        const auto& p = people_.at(id);
        if (p.nemesis && p.active() && !p.crippled && inSkyrim(p)) ++nemeses;
    }
    if (due == kNoPerson) {
        if (nemeses == 0 && worst < 30) return std::nullopt;
        const float rate = rules::tensionPerHour(ctx.night, ctx.speed, worst, nemeses) * settings_.tensionScale;
        tension_ += rate * dtHours;
        // Enough on the road already (world_travel.cpp): the tension waits at its peak until one of them gets there.
        if (hunting() >= rules::travel::kMaxJourneys) {
            tension_ = std::min(tension_, 1.0f);
            return std::nullopt;
        }
        if (tension_ < 1.0f) return std::nullopt;
        tension_ = rng_.range(-0.3f, 0.1f);
    }

    // Who comes: a nemesis (weighted by hate) or an outfit that hunts the player.
    std::vector<PersonId> candidates;
    std::vector<float> weights;
    for (const auto& [id, p] : people_) {
        if (!p.nemesis || !p.active() || p.crippled || !inSkyrim(p) || onJourney(id)) continue;
        // A man of Solstheim's outfits crosses the sea after the player only rarely, and alone; one whose outfit hunts in
        // Skyrim only after a quest (Miraak's cult: the Cultists' Orders) does not come at all before it, and comes freely
        // after it.
        const Outfit* po = outfit(p.outfit);
        float abroad = 1.0f;
        if (po && !onGround(*po, ctx.hold) && !abroadAllows(*po, "hunt")) {
            if (!po->abroadQuest.empty()) continue;
            abroad = rules::kAbroadNemesis;
        }
        candidates.push_back(id);
        weights.push_back((1.0f + static_cast<float>(p.hate) * 1.5f + (p.lastSeenHold == ctx.hold ? 2.0f : 0.0f) + (threatened(p) ? rules::kThreatWeight : 0.0f)) * abroad);
    }
    EncounterRequest req{};
    if (due != kNoPerson || (!candidates.empty() && (worst < 55 || rng_.chance(0.6f)))) {
        req.lead = due != kNoPerson ? due : candidates[rng_.weighted(weights)];
        if (due != kNoPerson) threatTried_ = now_;
        const Person& lead = people_.at(req.lead);
        req.outfit = lead.outfit;
        req.reason = std::format("{} ({}) comes for you", lead.displayName(), toString(lead.hate));
        if (ctx.inTown) req.kind = EncounterKind::TownGrudge;
        else if (lead.temper == Temper::Coward) req.kind = EncounterKind::BountyHunters;
        else if (ctx.speed > 300) req.kind = EncounterKind::Tailing;
        else {
            static constexpr EncounterKind road[]{ EncounterKind::RoadAmbush, EncounterKind::CampByRoad, EncounterKind::Sniper };
            req.kind = road[rng_.range(0, 2)];
        }
    } else {
        // The most notorious grudge-holding outfit sends a crew.
        const Outfit* hunter = nullptr;
        for (const auto& o : outfits_)
            if (o.present() && (onGround(o, ctx.hold) || abroadAllows(o, "hunt")) && (!hunter || o.playerHeat > hunter->playerHeat) && (!o.provokedOnly || o.playerHeat >= 30)) hunter = &o;
        if (!hunter || hunter->playerHeat < 30) return std::nullopt;
        req.outfit = hunter->id;
        req.kind = ctx.inTown ? EncounterKind::TownGrudge : EncounterKind::Warband;
        req.reason = std::format("{} send men after you ({})", hunter->name, toString(hunter->notoriety()));
        auto r = roster(hunter->id);
        for (PersonId id : r)
            if (people_.at(id).tier == Tier::Lieutenant && !onJourney(id)) { req.lead = id; break; }
    }
    // Crew: men of the same outfit, more the higher the notoriety.
    if (req.outfit != kNoOutfit && outfits_[req.outfit].kind != OutfitKind::Brood &&
        (onGround(outfits_[req.outfit], ctx.hold) || abroadAllows(outfits_[req.outfit], "hunt"))) {
        const int crewSize = rules::crewSize(outfits_[req.outfit].notoriety(), req.lead ? people_.at(req.lead).hate : Hate::Resentful);
        for (PersonId id : roster(req.outfit)) {
            if (static_cast<int>(req.crew.size()) >= crewSize) break;
            if (id != req.lead && people_.at(id).tier == Tier::Soldier && !onJourney(id)) req.crew.push_back(id);
        }
    }
    shapeAlliedEncounter(req);  // allies ride together (world_alliances.cpp)
    if (req.lead) ++people_.at(req.lead).encounters;
    return req;
}

}  // namespace gb
