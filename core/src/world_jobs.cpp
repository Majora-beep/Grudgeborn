// Jobs: who hires whom for what, carried out off-screen; ordinary people's commissions (the Black Sacrament, an
// informant's whisper, a farmer's coin); contracts on the player; and work offered to the player. The table of who
// does what, with the lore reasons, is data/jobs.json. Tuning: rules_jobs.h.
#include "gb/calendar.h"
#include "gb/world.h"

#include "rules.h"
#include "rules_jobs.h"

#include <algorithm>
#include <format>
#include <nlohmann/json.hpp>

namespace gb {

namespace J = rules::jobs;

namespace {

const OutfitJobs kNoJobs{};

std::string_view kindName(OutfitKind k) {
    static constexpr std::string_view n[]{ "army", "gang", "clan", "cult", "order", "covert", "guild", "brood", "horde", "family" };
    return n[static_cast<int>(k)];
}

bool refMatches(const std::string& ref, const Outfit& o) {
    if (ref.starts_with("kind:")) return std::string_view(ref).substr(5) == kindName(o.kind);
    return ref == o.key;
}

std::string fill(const std::string& brief, const std::string& target) {
    std::string s = brief;
    if (auto at = s.find("{target}"); at != std::string::npos) s.replace(at, 8, target.empty() ? "them" : target);
    return s;
}

bool violent(const JobType& t) { return t.effect == JobEffect::Kill || t.effect == JobEffect::Clear || t.key.starts_with("raid"); }

}  // namespace

// ---- the lore table ----------------------------------------------------------------

const OutfitJobs& World::jobsOf(OutfitId id) const {
    const Outfit* o = outfit(id);
    if (!o) return kNoJobs;
    if (auto it = data_.jobs.byOutfit.find(o->key); it != data_.jobs.byOutfit.end()) return it->second;
    if (auto it = data_.jobs.byKind.find(o->kind); it != data_.jobs.byKind.end()) return it->second;
    return kNoJobs;
}

bool World::lawfulOutfit(OutfitId id) const {
    const Outfit* o = outfit(id);
    if (!o) return false;
    const auto& j = jobsOf(id);
    return j.lawful ? *j.lawful : (o->kind == OutfitKind::Army || o->kind == OutfitKind::Order);
}

bool World::outlawOutfit(OutfitId id) const {
    const Outfit* o = outfit(id);
    if (!o) return false;
    const auto& j = jobsOf(id);
    return j.outlaw ? *j.outlaw
                    : (o->kind == OutfitKind::Gang || o->kind == OutfitKind::Cult || o->kind == OutfitKind::Horde || o->kind == OutfitKind::Brood);
}

bool World::neverDeal(OutfitId a, OutfitId b) const {
    const Outfit* oa = outfit(a);
    const Outfit* ob = outfit(b);
    if (!oa || !ob) return false;
    const auto& ja = jobsOf(a);
    const auto& jb = jobsOf(b);
    if (ja.isolated || jb.isolated) return true;
    for (const auto& r : ja.neverWith)
        if (refMatches(r, *ob)) return true;
    for (const auto& r : jb.neverWith)
        if (refMatches(r, *oa)) return true;
    for (const auto& [x, y] : data_.jobs.noDeals)
        if ((x == oa->key && y == ob->key) || (x == ob->key && y == oa->key)) return true;
    return false;
}

bool World::canHire(OutfitId employer, OutfitId worker, const std::string& typeKey, bool* secret) const {
    if (secret) *secret = false;
    const JobType* t = data_.jobs.type(typeKey);
    const Outfit* e = outfit(employer);
    const Outfit* w = outfit(worker);
    if (!t || !e || !w || employer == worker || !e->present() || !w->present()) return false;
    if (neverDeal(employer, worker)) return false;
    const auto& je = jobsOf(employer);
    const auto& jw = jobsOf(worker);
    if (!jw.takes.contains(typeKey)) return false;
    if (!t->againstPlayer && !je.offers.contains(typeKey)) return false;  // anyone may pay for the player's death
    if (relationValue(employer, worker) < J::kMinRelationToDeal) return false;
    // Old lore enmities hold whatever the years did to the numbers; an army marches only for its own side.
    const auto lore = loreRelation(employer, worker);
    if (lore && *lore <= J::kLoreEnemy) return false;
    if (w->kind == OutfitKind::Army && (!lore || *lore < J::kAllyRelation)) return false;
    // No one takes a contract on one of their own: a Brotherhood the player has joined won't take his name.
    if (t->againstPlayer && !jw.playerGate.empty() && playerGateOpen(worker)) return false;
    for (const auto& war : wars_)
        if (war.running() && ((war.attacker == employer && war.defender == worker) || (war.attacker == worker && war.defender == employer))) return false;
    // They must be able to reach each other: shared ground, or a guild or covert outfit that works all over Skyrim.
    if (!sharesGround(*e, *w, nullptr) && w->kind != OutfitKind::Covert && w->kind != OutfitKind::Guild && !w->holds.empty() && !e->holds.empty()) return false;
    // Lawful outfits never hire outlaws or crimes openly; a few do it quietly (the Thalmor, Maven).
    if (lawfulOutfit(employer) && (outlawOutfit(worker) || t->outlaw)) {
        if (je.hiresOutlaws != HiresOutlaws::Secretly) return false;
        if (secret) *secret = true;
    }
    return true;
}

// How an outfit feels about another for picking targets: today's relation, but never warmer than the lore says
// (outfits.json, the defaults by kind, jobs.json's rivals). Years of quiet don't make the Black-Briars love anyone.
float World::jobFeeling(OutfitId a, OutfitId b) const {
    const Outfit* oa = outfit(a);
    const Outfit* ob = outfit(b);
    if (!oa || !ob) return 0;
    float f = relationValue(a, b);
    if (auto lore = loreRelation(a, b)) f = std::min(f, *lore);
    else f = std::min(f, rules::defaultRelation(*oa, *ob));
    for (const auto& [x, y] : data_.jobs.rivals)
        if ((x == oa->key && y == ob->key) || (x == ob->key && y == oa->key)) f = std::min(f, -20.0f);
    return f;
}

std::optional<float> World::loreRelation(OutfitId a, OutfitId b) const {
    const Outfit* oa = outfit(a);
    const Outfit* ob = outfit(b);
    if (!oa || !ob) return std::nullopt;
    for (const auto& [pair, value] : data_.relations)
        if ((pair.first == oa->key && pair.second == ob->key) || (pair.first == ob->key && pair.second == oa->key)) return value;
    return std::nullopt;
}

bool World::questReached(const QuestGate& g) const {
    if (g.empty()) return true;
    auto it = questSeen_.find(g.quest);
    if (it == questSeen_.end()) return false;
    for (int s : it->second) {
        if (g.exact ? std::ranges::find(g.stages, s) != g.stages.end() : s >= g.stages.front()) return true;
    }
    return false;
}

bool World::playerGateOpen(OutfitId id) const {
    const auto& j = jobsOf(id);
    if (!j.playerGate.empty() && !questReached(j.playerGate)) return false;
    if (!j.playerBlock.empty() && questReached(j.playerBlock)) return false;
    return true;
}

void World::noteQuestStage(const std::string& quest, int stage) {
    auto& v = questSeen_[quest];
    if (std::ranges::find(v, stage) == v.end()) {
        v.push_back(stage);
        std::ranges::sort(v);
    }
}

float World::outfitStrength(OutfitId id) const {
    const Outfit* o = outfit(id);
    if (!o || !o->alive) return 0;
    return (static_cast<float>(o->men) + static_cast<float>(roster(id).size()) * 2.5f) * (0.5f + o->supplies / 100.0f);
}

bool World::storyLocked(OutfitId a, OutfitId b) const {
    const Outfit* oa = outfit(a);
    const Outfit* ob = outfit(b);
    return oa && ob && !oa->storyWar.empty() && oa->storyWar == ob->storyWar;
}

// ---- targets -------------------------------------------------------------------------

std::string World::jobTargetName(const Contract& c) const {
    if (const Person* p = person(c.targetPerson)) {
        const Outfit* o = outfit(p->outfit);
        return o ? std::format("{} of {}", p->displayName(), o->name) : p->displayName();
    }
    if (c.targetCamp >= 0 && c.targetCamp < static_cast<int>(camps_.size())) return camps_[c.targetCamp].name;
    if (c.targetPlace >= 0 && c.targetPlace < static_cast<int>(data_.jobs.places.size())) return data_.jobs.places[c.targetPlace].name;
    if (const Outfit* o = outfit(c.targetOutfit)) return o->name;
    return {};
}

bool World::pickTarget(Contract& c, const JobType& t, bool forPlayer) {
    const OutfitId e = c.employer;
    const OutfitId w = c.worker;
    const Outfit* eo = outfit(e);
    const bool near = std::ranges::find(t.targets, std::string("near")) != t.targets.end();
    // Burglaries, sabotage, caravans: on ground the employer or the worker actually works.
    const bool local = t.target == JobTarget::Outfit || t.target == JobTarget::Treasury || t.target == JobTarget::Caravan;
    auto atWar = [&](OutfitId a, OutfitId b) {
        for (const auto& war : wars_)
            if (war.running() && ((war.attacker == a && war.defender == b) || (war.attacker == b && war.defender == a))) return true;
        return false;
    };
    auto matches = [&](const Outfit& x) {
        if (!x.present() || x.id == w) return false;
        // Dragons and the Falmer are no one's rival or mark for a shakedown: only jobs that name them go after them.
        const bool beast = x.kind == OutfitKind::Brood || x.kind == OutfitKind::Horde;
        if (near && eo && !eo->holds.empty() && !sharesGround(*eo, x, nullptr)) return false;
        if (local && x.id != e) {
            const Outfit* wo = outfit(w);
            const bool reach = (eo && (eo->holds.empty() || sharesGround(*eo, x, nullptr))) || (wo && sharesGround(*wo, x, nullptr)) || x.holds.empty();
            if (!reach) return false;
        }
        for (const auto& f : t.targets) {
            if (f == "near") continue;
            if (beast && (f == "enemy" || f == "rival" || f == "ally" || f == "outlaw" || f == "talos")) continue;
            if (f == "self") { if (x.id == e) return true; continue; }
            if (x.id == e) continue;
            if (f == "enemy") { if (eo && (jobFeeling(e, x.id) <= J::kEnemyRelation || atWar(e, x.id))) return true; }
            else if (f == "rival") { if (eo && jobFeeling(e, x.id) < J::kRivalRelation) return true; }
            else if (f == "ally") { if (eo && std::max(relationValue(e, x.id), loreRelation(e, x.id).value_or(-100.0f)) >= J::kAllyRelation) return true; }
            else if (f == "outlaw") { if (outlawOutfit(x.id) && (!eo || eo->holds.empty() || sharesGround(*eo, x, nullptr))) return true; }
            else if (f == "talos") return true;
            else if (refMatches(f, x)) return true;
        }
        return false;
    };
    auto taken = [&](auto pred) {
        for (const auto& k : contracts_)
            if (k.state == JobState::Active && pred(k.targetPerson, k.targetCamp, k.targetPlace)) return true;
        for (const auto& k : playerJobs_)
            if ((k.state == JobState::Active || k.state == JobState::Offered) && pred(k.targetPerson, k.targetCamp, k.targetPlace)) return true;
        return false;
    };
    const bool needsPlace = forPlayer && jobsNeedPlaceable && (t.objective == JobObjective::Kill || t.objective == JobObjective::Meet);
    const bool talos = std::ranges::find(t.targets, std::string("talos")) != t.targets.end();

    switch (t.target) {
    case JobTarget::None: return true;
    case JobTarget::Person: {
        std::vector<PersonId> pool;
        std::vector<float> weight;
        for (const auto& x : outfits_) {
            if (!matches(x)) continue;
            const bool locked = storyLocked(x.id, w) || (eo && storyLocked(x.id, e));
            for (PersonId id : roster(x.id)) {
                const Person& p = people_.at(id);
                if (untouchable(p) || (x.leader == id && !x.loreLeader.empty())) continue;  // lore leaders live in the game's quests
                if (locked && p.tier != Tier::Soldier) continue;  // a story war's officers fall only in the story
                if (talos && p.faith != "Talos") continue;
                if (needsPlace && p.gameBase == 0) continue;
                if (taken([&](PersonId tp, int, int) { return tp == id; })) continue;
                pool.push_back(id);
                weight.push_back(p.tier == Tier::Leader || p.tier == Tier::Captain ? 3.0f : p.tier == Tier::Lieutenant ? 2.0f : 1.0f);
            }
        }
        if (pool.empty()) return false;
        c.targetPerson = pool[rng_.weighted(weight)];
        c.targetOutfit = people_.at(c.targetPerson).outfit;
        return true;
    }
    case JobTarget::Outfit:
    case JobTarget::Treasury:
    case JobTarget::Caravan: {
        std::vector<OutfitId> pool;
        for (const auto& x : outfits_)
            if (matches(x) && (t.target != JobTarget::Treasury || x.money >= 100)) pool.push_back(x.id);
        if (pool.empty()) return false;
        c.targetOutfit = rng_.pick(pool);
        return true;
    }
    case JobTarget::Camp: {
        std::vector<int> pool;
        for (int i = 0; i < static_cast<int>(camps_.size()); ++i) {
            const Camp& camp = camps_[i];
            const Outfit* holder = outfit(camp.holder);
            if (!holder || !matches(*holder) || camp.clearedUntil > now_) continue;
            if (eo && !eo->holds.empty() && (camp.hold.empty() || std::ranges::find(eo->holds, camp.hold) == eo->holds.end())) continue;  // its own ground
            if (forPlayer) {
                std::string loc = camp.location;
                for (const auto& pl : data_.jobs.places)
                    if (loc.empty() && pl.kind.empty() && pl.name == camp.name) loc = pl.location;
                if (loc.empty()) continue;  // the game could not tell when it is cleared
            }
            if (taken([&](PersonId, int tc, int) { return tc == i; })) continue;
            pool.push_back(i);
        }
        if (pool.empty()) return false;
        c.targetCamp = rng_.pick(pool);
        c.targetOutfit = camps_[c.targetCamp].holder;
        return true;
    }
    case JobTarget::Place: {
        std::vector<int> pool;
        for (int i = 0; i < static_cast<int>(data_.jobs.places.size()); ++i) {
            const JobPlace& pl = data_.jobs.places[i];
            if (std::ranges::find(t.targets, pl.kind) == t.targets.end()) continue;
            if (forPlayer && pl.location.empty()) continue;
            if (taken([&](PersonId, int, int tp) { return tp == i; })) continue;
            pool.push_back(i);
        }
        if (pool.empty()) return false;
        c.targetPlace = rng_.pick(pool);
        return true;
    }
    }
    return false;
}

// ---- starting jobs ---------------------------------------------------------------------

std::optional<JobId> World::hire(OutfitId employer, OutfitId worker, const std::string& type) {
    bool secret = false;
    if (!canHire(employer, worker, type, &secret)) return std::nullopt;
    const JobType& t = *data_.jobs.type(type);
    Outfit& e = outfits_[employer];
    Outfit& w = outfits_[worker];
    Contract c;
    c.type = type;
    c.employer = employer;
    c.worker = worker;
    c.secret = secret;
    c.againstPlayer = t.againstPlayer;
    if (!t.againstPlayer && !pickTarget(c, t, false)) return std::nullopt;
    c.fee = std::min(rng_.range(t.payMin, t.payMax), e.money * 3 / 5);
    if (t.payMax > 0 && c.fee < t.payMin / 2) return std::nullopt;  // can't afford it
    c.id = nextJobId_++;
    c.started = now_;
    c.due = t.againstPlayer ? 0 : now_ + std::int64_t{ t.days } * kHoursPerDay + rng_.range(0, 23);
    const int advance = c.fee / 2;
    e.money -= advance;
    w.money += advance;
    if (!t.againstPlayer) pickAgents(c, t);
    const std::string target = jobTargetName(c);
    if (t.againstPlayer)
        log(EventKind::Hired, std::format("{} paid {} {} septims to kill you.", e.name, w.name, c.fee), {}, employer, worker);
    else
        log(EventKind::Hired, std::format("{} {}hired {} to {}.", e.name, secret ? "quietly " : "", w.name, fill(t.brief, target)), { c.targetPerson }, employer,
            worker, e.holds.empty() ? std::string{} : e.holds.front());
    contracts_.push_back(std::move(c));
    return contracts_.back().id;
}

std::optional<JobId> World::commission(PersonId clientId, OutfitId worker, const std::string& type, PersonId target) {
    const JobType* t = data_.jobs.type(type);
    Person* client = person(clientId);
    Outfit* w = outfit(worker);
    if (!t || !client || !client->active() || !client->civilized() || !w || !w->present()) return std::nullopt;
    const auto& jw = jobsOf(worker);
    if (!jw.fromPeople.contains(type) || jw.isolated) return std::nullopt;  // most outfits take no work from ordinary folk
    if (client->outfit == worker) return std::nullopt;
    if (client->outfit != kNoOutfit && neverDeal(client->outfit, worker)) return std::nullopt;  // a Vigilant never performs the Black Sacrament
    const std::string where = client->lastSeenHold.empty() ? client->homeHold : client->lastSeenHold;
    if (w->kind != OutfitKind::Covert && !w->holds.empty() && std::ranges::find(w->holds, where) == w->holds.end()) return std::nullopt;
    Contract c;
    c.type = type;
    c.client = clientId;
    c.employer = kNoOutfit;
    c.worker = worker;
    c.againstPlayer = t->againstPlayer;
    if (!t->againstPlayer) {
        if (target != kNoPerson) {
            const Person* tp = person(target);
            if (!tp || !tp->active() || untouchable(*tp) || target == clientId || tp->outfit == worker) return std::nullopt;
            c.targetPerson = target;
            c.targetOutfit = tp->outfit;
        } else {
            c.employer = client->outfit;  // "enemy" and "rival" mean his outfit's
            const bool ok = pickTarget(c, *t, false);
            c.employer = kNoOutfit;
            if (!ok) return std::nullopt;
        }
    }
    if (t->againstPlayer && !jw.playerGate.empty() && playerGateOpen(worker)) return std::nullopt;  // not on one of their own
    for (const auto& k : contracts_) {
        if (k.client != clientId) continue;
        if (k.state == JobState::Active) return std::nullopt;  // one at a time
        if (k.againstPlayer && t->againstPlayer && now_ - k.started < std::int64_t{ J::kContractCooldownDays } * kHoursPerDay) return std::nullopt;
    }
    c.fee = std::max(1, rng_.range(t->payMin, t->payMax) / 2);  // common folk pay what they have
    c.id = nextJobId_++;
    c.started = now_;
    c.due = t->againstPlayer ? 0 : now_ + std::int64_t{ t->days } * kHoursPerDay + rng_.range(0, 23);
    w->money += c.fee;
    if (!t->againstPlayer) pickAgents(c, *t);
    const std::string how = jw.fromPeople.at(type);
    if (t->againstPlayer)
        log(EventKind::Hired, std::format("{} named you to {} ({}).", client->displayName(), w->name, how), { clientId }, client->outfit, worker, where);
    else
        log(EventKind::Hired, std::format("{} went to {} to {} ({}).", client->displayName(), w->name, fill(t->brief, jobTargetName(c)), how),
            { clientId, c.targetPerson }, client->outfit, worker, where);
    contracts_.push_back(std::move(c));
    return contracts_.back().id;
}

// ---- the daily round ---------------------------------------------------------------------

void World::jobsDaily() {
    if (!data_.jobs.loaded || historyMode_) return;  // the job trade starts when the player arrives
    resolveDue();
    agentKillsDaily();
    hireDaily();
    peopleCommissions();
    contractsOnPlayer();
    playerJobsDaily();
}

void World::hireDaily() {
    int running = 0;
    for (const auto& c : contracts_) running += c.state == JobState::Active && !c.againstPlayer;
    for (auto& e : outfits_) {
        if (running >= J::kMaxRunningContracts) break;
        if (!e.present() || e.money < J::kHireMinMoney) continue;
        const auto& je = jobsOf(e.id);
        if (je.isolated || je.offers.empty()) continue;
        if (!rng_.chance(J::kHireChancePerDay)) continue;
        int mine = 0;
        for (const auto& c : contracts_) mine += c.state == JobState::Active && c.employer == e.id;
        if (mine >= J::kMaxContractsPerEmployer) continue;
        // What it needs most: its agenda, its enemies, dragons on the wing.
        bool hasEnemy = false;
        for (const auto& x : outfits_)
            if (x.present() && x.id != e.id && jobFeeling(e.id, x.id) <= J::kEnemyRelation) hasEnemy = true;
        std::vector<std::string> types;
        std::vector<float> weights;
        for (const auto& [type, why] : je.offers) {
            const JobType& t = *data_.jobs.type(type);
            if (t.againstPlayer) continue;
            float wgt = 1.0f;
            if (hasEnemy && (t.effect == JobEffect::Kill || t.effect == JobEffect::Clear || t.effect == JobEffect::Weaken)) wgt += 1.0f;
            if (e.agenda == Agenda::Purge && type.starts_with("hunt")) wgt += 3.0f;
            if (e.agenda == Agenda::Riches && (t.effect == JobEffect::Steal || t.effect == JobEffect::Profit)) wgt += 2.0f;
            if (e.agenda == Agenda::Revenge && t.effect == JobEffect::Kill) wgt += 2.0f;
            if (e.supplies < 30 && t.effect == JobEffect::Profit) wgt += 1.0f;
            types.push_back(type);
            weights.push_back(wgt);
        }
        if (types.empty()) continue;
        const std::string type = types[rng_.weighted(weights)];
        std::vector<OutfitId> workers;
        std::vector<float> ww;
        for (const auto& w : outfits_) {
            if (!canHire(e.id, w.id, type)) continue;
            workers.push_back(w.id);
            ww.push_back(std::max(0.5f, outfitStrength(w.id) / 20.0f) * (1.0f + std::max(0.0f, relationValue(e.id, w.id)) / 50.0f));
        }
        if (workers.empty()) continue;
        if (hire(e.id, workers[rng_.weighted(ww)], type)) ++running;
    }
}

// Ordinary people hire outfits too: a bitter man performs the Black Sacrament on his rival, an informant whispers a
// Talos keeper's name at the Embassy, a farmer carries coin to Jorrvaskr.
void World::peopleCommissions() {
    std::vector<PersonId> ids;
    for (const auto& [id, p] : people_) {
        const Outfit* o = outfit(p.outfit);
        if (p.active() && p.civilized() && !untouchable(p) && !(o && !o->loreLeader.empty() && p.first == o->loreLeader)) ids.push_back(id);
    }
    std::ranges::sort(ids);  // a stable order, whatever the hash map does
    auto workersFor = [&](const std::string& type) {
        std::vector<OutfitId> v;
        for (const auto& o : outfits_)
            if (o.present() && jobsOf(o.id).fromPeople.contains(type)) v.push_back(o.id);
        return v;
    };
    const auto killers = workersFor("contract");
    const auto writs = workersFor("writ");
    const OutfitId thalmor = [&] { const Outfit* t = outfitByKey("thalmor"); return t ? t->id : kNoOutfit; }();
    for (PersonId id : ids) {
        Person& p = people_.at(id);
        for (const auto& b : p.bonds) {
            if (b.kind != BondKind::Rival) continue;
            const Person* q = person(b.other);
            if (!q || !q->active() || untouchable(*q)) continue;
            // An informant: an elf, or a greedy man, with a rival who keeps Talos.
            if (thalmor != kNoOutfit && q->faith == "Talos" && p.faith != "Talos" && (p.race == Race::Altmer || p.temper == Temper::Greedy) &&
                rng_.chance(J::kDenounceChance)) {
                if (commission(id, thalmor, "talos_purge", q->id)) break;
            }
            // A Reachman's grudge against a Nord of the Reach's holds: the Forsworn raid the settlers.
            if (p.race == Race::Breton && q->race == Race::Nord && p.lastSeenHold == "Reach" && rng_.chance(J::kDenounceChance)) {
                if (const Outfit* fs = outfitByKey("forsworn"); fs && commission(id, fs->id, "raid_settlers")) break;
            }
            // The Black Sacrament: bitterness past bearing, by someone who won't do it himself.
            float odds = J::kPeopleCommissionChance;
            if (p.stress < 0.75f) continue;
            if (p.temper == Temper::Coward || p.temper == Temper::Cold || p.temper == Temper::Greedy) odds *= 2.0f;
            if (p.traits.violence < 0) odds *= 1.5f;
            if (!rng_.chance(odds)) continue;
            std::vector<std::pair<OutfitId, std::string>> options;
            for (OutfitId w : killers) options.push_back({ w, "contract" });
            if (p.race == Race::Dunmer || p.lastSeenHold == "Solstheim")
                for (OutfitId w : writs) options.push_back({ w, "writ" });
            std::vector<float> wt;
            for (const auto& [w, type] : options) wt.push_back(outfits_[w].kind == OutfitKind::Covert ? 3.0f : 1.0f);
            while (!options.empty()) {
                const std::size_t k = rng_.weighted(wt);
                if (commission(id, options[k].first, options[k].second, q->id)) break;
                options.erase(options.begin() + static_cast<std::ptrdiff_t>(k));
                wt.erase(wt.begin() + static_cast<std::ptrdiff_t>(k));
            }
            break;
        }
    }
    // Honest work for ordinary clients: beasts, escorts, a Vigilant called to a shrine.
    if (!ids.empty() && rng_.chance(J::kOrdinaryCommissionChance)) {
        const PersonId clientId = ids[static_cast<std::size_t>(rng_.range(0, static_cast<int>(ids.size()) - 1))];
        const Person& client = people_.at(clientId);
        const Outfit* co = outfit(client.outfit);
        if (!co || co->kind == OutfitKind::Family || co->kind == OutfitKind::Army || co->kind == OutfitKind::Guild) {
            std::vector<std::pair<OutfitId, std::string>> options;
            for (const auto& o : outfits_) {
                if (!o.present()) continue;
                for (const auto& [type, how] : jobsOf(o.id).fromPeople) {
                    const JobType& t = *data_.jobs.type(type);
                    if (t.effect == JobEffect::Kill || t.effect == JobEffect::Arrest || t.againstPlayer || t.outlaw) continue;
                    options.push_back({ o.id, type });
                }
            }
            if (!options.empty()) {
                const auto& [w, type] = rng_.pick(options);
                commission(clientId, w, type);
            }
        }
    }
}

// A murderous nemesis, or an outfit with a blood feud against the player, pays someone to finish it.
void World::contractsOnPlayer() {
    auto active = [&] {
        int n = 0;
        for (const auto& c : contracts_) n += c.state == JobState::Active && c.againstPlayer;
        return n;
    };
    if (active() >= J::kMaxContractsOnPlayer) return;
    std::vector<OutfitId> takers;
    for (const auto& o : outfits_)
        if (o.present() && jobsOf(o.id).takes.contains("contract_player")) takers.push_back(o.id);
    if (takers.empty()) return;
    std::vector<PersonId> ids;
    for (const auto& [id, p] : people_)
        if (p.nemesis && p.hate == Hate::Murderous && p.active() && !p.crippled && p.civilized()) ids.push_back(id);
    std::ranges::sort(ids);
    for (PersonId id : ids) {
        if (active() >= J::kMaxContractsOnPlayer) return;
        const Person& p = people_.at(id);
        bool already = false;
        for (const auto& c : contracts_) already |= c.state == JobState::Active && c.againstPlayer && c.client == id;
        if (already) continue;
        float odds = J::kNemesisContractChance;
        if (p.temper == Temper::Coward || p.temper == Temper::Cold || p.temper == Temper::Greedy || p.crippled) odds *= 2.5f;
        if (!rng_.chance(odds)) continue;
        std::vector<OutfitId> pool = takers;
        while (!pool.empty()) {
            const std::size_t k = static_cast<std::size_t>(rng_.range(0, static_cast<int>(pool.size()) - 1));
            if (commission(id, pool[k], "contract_player")) break;
            pool.erase(pool.begin() + static_cast<std::ptrdiff_t>(k));
        }
    }
    for (auto& e : outfits_) {
        if (active() >= J::kMaxContractsOnPlayer) return;
        if (!e.present() || e.playerHeat < J::kOutfitContractHeat || e.money < 1000 || e.provokedOnly) continue;
        if (jobsOf(e.id).takes.contains("contract_player")) continue;  // it sends its own men
        bool already = false;
        for (const auto& c : contracts_)
            already |= c.againstPlayer && c.employer == e.id &&
                       (c.state == JobState::Active || now_ - c.started < std::int64_t{ J::kContractCooldownDays } * kHoursPerDay);
        if (already || !rng_.chance(J::kOutfitContractChance)) continue;
        std::vector<OutfitId> pool;
        for (OutfitId w : takers)
            if (canHire(e.id, w, "contract_player")) pool.push_back(w);
        if (!pool.empty()) hire(e.id, rng_.pick(pool), "contract_player");
    }
}

// ---- carrying it out -------------------------------------------------------------------------

void World::resolveDue() {
    for (std::size_t i = 0; i < contracts_.size(); ++i)
        if (contracts_[i].state == JobState::Active && !contracts_[i].againstPlayer && contracts_[i].due <= now_) resolveContract(contracts_[i]);
    // Keep the finished ones for a while (rumours), then let them go.
    int finished = 0;
    for (auto it = contracts_.rbegin(); it != contracts_.rend(); ++it)
        if (it->state != JobState::Active) ++finished;
    while (finished > 60) {
        auto it = std::ranges::find_if(contracts_, [](const Contract& c) { return c.state != JobState::Active; });
        contracts_.erase(it);
        --finished;
    }
    std::erase_if(playerJobs_, [&](const PlayerJob& j) {
        return j.state != JobState::Active && j.state != JobState::Offered && now_ - std::max(j.offered, j.deadline) > std::int64_t{ 60 } * kHoursPerDay;
    });
}

void World::resolveContract(Contract& c) {
    const JobType* tp = data_.jobs.type(c.type);
    if (!tp) { c.state = JobState::Expired; return; }
    const JobType& t = *tp;
    Outfit& w = outfits_[c.worker];
    Outfit* e = outfit(c.employer);
    Person* client = person(c.client);
    Outfit* target = outfit(c.targetOutfit);
    const std::string boss = e ? e->name : client ? client->displayName() : std::string("someone");
    const std::string what = fill(t.brief, jobTargetName(c));
    std::string hold = e && !e->holds.empty() ? e->holds.front() : client ? client->lastSeenHold : std::string{};
    if (const Person* p = person(c.targetPerson)) hold = p->lastSeenHold.empty() ? hold : p->lastSeenHold;
    if (c.targetCamp >= 0) hold = camps_[c.targetCamp].hold;

    if (!w.present()) {
        c.state = JobState::Failed;
        log(EventKind::JobFailed, std::format("{} never did the {} for {}.", w.name, t.name, boss), {}, c.employer, c.worker, hold);
        return;
    }
    if (c.targetPerson != kNoPerson) {
        const Person* p = person(c.targetPerson);
        if (!p || !p->active()) {
            c.state = JobState::Expired;
            return;  // someone got there first
        }
    }
    if (!c.agents.empty() && std::ranges::none_of(c.agents, [&](PersonId a) { const Person* p = person(a); return p && p->active(); })) {
        c.state = JobState::Failed;  // every man on it is dead or gone
        log(EventKind::JobFailed, std::format("{} never finished the {} for {}: the men on it never came back.", w.name, t.name, boss), {}, c.worker,
            c.employer, hold);
        return;
    }
    if (target && !target->alive) { c.state = JobState::Expired; return; }

    // Betrayal: a greedy or treacherous chief sells the job to its target.
    if (target && target->id != c.employer && target->id != c.worker) {
        const Person* chief = person(w.leader);
        float odds = 0;
        if (chief && chief->temper == Temper::Greedy) odds += 0.06f;
        if (chief && chief->hasQuirk(QTraitor)) odds += 0.15f;
        if (odds > 0 && target->money > c.fee * 2 && relationValue(w.id, target->id) > -30 && rng_.chance(odds)) {
            c.state = JobState::Betrayed;
            target->money -= c.fee;
            w.money += c.fee;
            if (e) {
                Relation& r = relation(e->id, w.id);
                r.value -= 30;
                r.grievance += 25;
                Relation& rt = relation(e->id, target->id);
                rt.value -= 10;
                rt.grievance += 8;
            }
            if (client) client->stress = std::min(1.0f, client->stress + 0.2f);
            log(EventKind::Betrayal, std::format("{} took {}'s coin to {}, then sold the job to {}.", w.name, boss, what, target->name), { c.client }, c.worker,
                c.employer, hold);
            return;
        }
    }

    // The odds: their strength against the target's.
    float skill = 1.0f;
    if (w.kind == OutfitKind::Covert && (t.effect == JobEffect::Kill || t.effect == JobEffect::Arrest || t.effect == JobEffect::Steal)) skill = 1.5f;
    if ((w.kind == OutfitKind::Army || w.kind == OutfitKind::Order) && (t.effect == JobEffect::Clear || t.effect == JobEffect::Weaken)) skill = 1.3f;
    const float ws = outfitStrength(w.id) * skill;
    float ts = 25.0f * t.difficulty;
    if (const Person* p = person(c.targetPerson)) {
        static constexpr float tierBonus[]{ 12, 8, 5, 2 };
        ts = outfitStrength(p->outfit) * 0.12f + (p->tier == Tier::None ? 3.0f : tierBonus[static_cast<int>(p->tier)]);
        if (p->race == Race::Dragon) ts += 40;
    } else if (c.targetCamp >= 0) {
        ts = outfitStrength(camps_[c.targetCamp].holder) * 0.45f;
    } else if (target && target->id != c.employer) {
        ts = outfitStrength(target->id) * 0.25f;
    }
    const float chance = std::clamp(0.85f - t.difficulty * 0.5f + (ws - ts) / (ws + ts + 1.0f) * 0.35f, 0.1f, 0.92f);
    const bool success = rng_.chance(chance);
    const bool locked = target && (storyLocked(w.id, target->id) || (e && storyLocked(e->id, target->id)));
    const bool hitsTarget = target && target->id != c.employer;

    if (success) {
        JobEffect effect = t.effect;
        if (locked && (effect == JobEffect::Kill || effect == JobEffect::Clear)) effect = JobEffect::Weaken;  // the story war stays the story's
        switch (effect) {
        case JobEffect::Kill:
            if (Person* p = person(c.targetPerson)) {
                p->memories.push_back({ now_, std::format("hunted by {}", w.name), 1.0f });
                recordDeath(p->id, false, hold);
            }
            break;
        case JobEffect::Arrest:
            if (Person* p = person(c.targetPerson)) p->jailed = true;
            break;
        case JobEffect::Steal:
        case JobEffect::Tribute:
            if (target) {
                const int take = std::min(target->money, rng_.range(50, 150) + c.fee / 2);
                target->money -= take;
                w.money += take / 2;
                if (e) e->money += take - take / 2;
            }
            break;
        case JobEffect::Weaken:
            if (target) {
                target->supplies = std::max(0, target->supplies - rng_.range(8, 18));
                target->money -= std::min(target->money, rng_.range(50, 200));
                if (violent(t) || t.effect == JobEffect::Kill || t.effect == JobEffect::Clear) target->men = std::max(0, target->men - rng_.range(1, 3));
            }
            break;
        case JobEffect::Clear:
            if (c.targetCamp >= 0) {
                Camp& camp = camps_[c.targetCamp];
                camp.clearedUntil = now_ + std::int64_t{ rng_.range(7, 14) } * kHoursPerDay;
                if (target) killMembers(target->id, rng_.range(2, 4), nullptr, nullptr);
                log(EventKind::CampCleared, std::format("{} cleared {} for {}.", w.name, camp.name, boss), {}, c.worker, camp.holder, camp.hold);
            }
            break;
        case JobEffect::Profit:
            if (e) e->money += c.fee / 2 + rng_.range(50, 200);
            break;
        case JobEffect::Intel:
            if (e) e->supplies = std::min(100, e->supplies + 5);
            break;
        case JobEffect::Recover:
            if (e) e->money += rng_.range(100, 300);
            break;
        }
        if (e) {
            const int rest = std::min(e->money, c.fee - c.fee / 2);
            e->money -= rest;
            w.money += rest;
            relation(e->id, w.id).value += 6;
        }
        if (client) {
            client->stress = std::max(0.0f, client->stress - 0.2f);
            if (c.targetPerson != kNoPerson && t.effect == JobEffect::Kill)
                std::erase_if(client->bonds, [&](const Bond& b) { return b.kind == BondKind::Rival && b.other == c.targetPerson; });
        }
        if (hitsTarget && e) {
            Relation& r = relation(e->id, target->id);
            r.value -= 6;
            r.grievance += 4;
        }
        c.state = JobState::Done;
        log(EventKind::JobDone, std::format("{} finished the {} for {} ({}).", w.name, t.name, boss, what), { c.targetPerson }, c.worker, c.employer, hold);
    } else {
        if (violent(t)) killMembers(w.id, rng_.range(1, 3), nullptr, nullptr);
        if (e) relation(e->id, w.id).value -= 5;
        c.state = JobState::Failed;
        log(EventKind::JobFailed, std::format("{} botched the {} for {} ({}).", w.name, t.name, boss, what), { c.targetPerson }, c.worker, c.employer, hold);
    }
    // Word gets out: the target learns who did it, and sometimes who paid.
    if (hitsTarget && target->id != w.id) {
        float odds = success ? 0.3f : 0.6f;
        if (w.kind == OutfitKind::Covert) odds *= 0.5f;
        if (rng_.chance(odds)) {
            Relation& r = relation(w.id, target->id);
            r.value -= success ? 8 : 10;
            r.grievance += success ? 6 : 8;
            if (c.secret && e && rng_.chance(success ? 0.4f : 0.5f)) {
                Relation& re = relation(e->id, target->id);
                re.value -= 15;
                re.grievance += 10;
                log(EventKind::Feud, std::format("It came out that {} had paid {} to {}.", e->name, w.name, what), {}, e->id, target->id, hold);
            }
        }
    }
}

// ---- jobs for the player ----------------------------------------------------------------------

std::optional<JobId> World::offerPlayerJob(OutfitId employer, const std::string& type) {
    const JobType* t = data_.jobs.type(type);
    Outfit* e = outfit(employer);
    if (!t || !e || !e->present()) return std::nullopt;
    const auto& je = jobsOf(employer);
    if (je.isolated || !je.playerOffers.contains(type)) return std::nullopt;
    if (!playerGateOpen(employer)) return std::nullopt;
    Contract probe;
    probe.type = type;
    probe.employer = employer;
    if (!pickTarget(probe, *t, true)) return std::nullopt;
    const int reward = rng_.range(t->payMin, t->payMax);
    if (e->money < reward) return std::nullopt;
    PlayerJob j;
    j.id = nextJobId_++;
    j.type = type;
    j.employer = employer;
    j.targetPerson = probe.targetPerson;
    j.targetOutfit = probe.targetOutfit;
    j.targetCamp = probe.targetCamp;
    j.targetPlace = probe.targetPlace;
    j.reward = reward;
    j.offered = now_;
    if (const Person* p = person(j.targetPerson)) {
        j.hold = !p->lastSeenHold.empty() ? p->lastSeenHold : !p->homeHold.empty() ? p->homeHold : std::string{};
        if (j.hold.empty())
            if (const Outfit* o = outfit(p->outfit); o && !o->holds.empty()) j.hold = o->holds.front();
    } else if (j.targetCamp >= 0) {
        const Camp& camp = camps_[j.targetCamp];
        j.hold = camp.hold;
        j.location = camp.location;
        for (const auto& pl : data_.jobs.places)
            if (j.location.empty() && pl.kind.empty() && pl.name == camp.name) j.location = pl.location;
    } else if (j.targetPlace >= 0) {
        j.hold = data_.jobs.places[j.targetPlace].hold;
        j.location = data_.jobs.places[j.targetPlace].location;
    }
    if (!je.items.empty() && rng_.chance(J::kItemChance)) j.item = rng_.pick(je.items);
    // The one who brings it: an officer, one the game can put in front of the player if possible.
    PersonId giver = kNoPerson;
    for (PersonId id : roster(employer)) {
        const Person& p = people_.at(id);
        if (untouchable(p) || p.tier == Tier::Leader) continue;
        if (giver == kNoPerson || (p.gameBase != 0 && people_.at(giver).gameBase == 0)) giver = id;
    }
    j.giver = giver;
    offerCooldown_[employer] = now_ + std::int64_t{ J::kOfferCooldownDays } * kHoursPerDay;
    if (jobHooks_.sendByLetter && jobHooks_.sendByLetter(j)) j.byLetter = true;
    playerJobs_.push_back(std::move(j));
    return playerJobs_.back().id;
}

void World::playerJobsDaily() {
    // Lapsed offers and missed deadlines.
    for (auto& j : playerJobs_) {
        if (j.state == JobState::Offered && !j.presented && !j.byLetter && now_ - j.offered > std::int64_t{ J::kOfferLifetimeDays } * kHoursPerDay)
            j.state = JobState::Expired;
        if (j.state == JobState::Active && j.deadline && now_ > j.deadline) {
            j.state = JobState::Failed;
            Outfit& e = outfits_[j.employer];
            if (jobHooks_.standingDelta) jobHooks_.standingDelta(j.employer, J::kFailStanding);
            else e.playerHeat = std::min(100.0f, e.playerHeat + J::kFailHeat);
            log(EventKind::JobFailed, std::format("You let the {} for {} go undone.", data_.jobs.type(j.type)->name, e.name), {}, j.employer, kNoOutfit, j.hold, true);
        }
    }
    int pending = 0, activeJobs = 0;
    for (const auto& j : playerJobs_) {
        pending += j.state == JobState::Offered;
        activeJobs += j.state == JobState::Active;
    }
    if (pending > 0 || activeJobs >= J::kMaxActivePlayerJobs || !rng_.chance(J::kPlayerOfferChance)) return;
    // Who would offer: friendly by standing, or neutral and paying, past its quest gate.
    std::vector<OutfitId> pool;
    std::vector<float> weight;
    for (const auto& o : outfits_) {
        if (!o.present() || jobsOf(o.id).playerOffers.empty() || !playerGateOpen(o.id)) continue;
        if (auto it = offerCooldown_.find(o.id); it != offerCooldown_.end() && it->second > now_) continue;
        const float standing = jobHooks_.standing ? jobHooks_.standing(o.id) : 0.0f;
        const bool friendly = standing >= J::kFriendlyStanding;
        const bool neutral = o.playerHeat < J::kNeutralHeat && o.money >= J::kNeutralMinMoney && standing > -J::kFriendlyStanding;
        if (!friendly && !neutral) continue;
        pool.push_back(o.id);
        weight.push_back(friendly ? 3.0f : 1.0f);
    }
    while (!pool.empty()) {
        const std::size_t k = rng_.weighted(weight);
        std::vector<std::string> types;
        for (const auto& [type, why] : jobsOf(pool[k]).playerOffers) types.push_back(type);
        while (!types.empty()) {
            const std::size_t ti = static_cast<std::size_t>(rng_.range(0, static_cast<int>(types.size()) - 1));
            if (offerPlayerJob(pool[k], types[ti])) return;
            types.erase(types.begin() + static_cast<std::ptrdiff_t>(ti));
        }
        pool.erase(pool.begin() + static_cast<std::ptrdiff_t>(k));
        weight.erase(weight.begin() + static_cast<std::ptrdiff_t>(k));
    }
}

JobView World::viewOf(const PlayerJob& j) const {
    JobView v;
    v.id = j.id;
    const Outfit* e = outfit(j.employer);
    const JobType* t = data_.jobs.type(j.type);
    v.employer = e ? e->name : std::string{};
    v.employerKey = e ? e->key : std::string{};
    v.type = j.type;
    v.typeName = t ? t->name : j.type;
    v.objective = t ? t->objective : JobObjective::None;
    Contract probe;
    probe.targetPerson = j.targetPerson;
    probe.targetOutfit = j.targetOutfit;
    probe.targetCamp = j.targetCamp;
    probe.targetPlace = j.targetPlace;
    v.text = t ? fill(t->brief, jobTargetName(probe)) : std::string{};
    if (auto it = jobsOf(j.employer).playerOffers.find(j.type); it != jobsOf(j.employer).playerOffers.end()) v.why = it->second;
    if (const Person* g = person(j.giver)) {
        v.giver = g->displayName();
        v.giverRef = g->gameRef;
        v.giverBase = g->gameBase;
    }
    if (const Person* p = person(j.targetPerson)) v.targetRef = p->gameRef;
    v.hold = j.hold;
    v.location = j.location;
    v.item = j.item;
    v.reward = j.reward;
    v.state = j.state;
    v.deadline = j.deadline;
    return v;
}

std::optional<JobView> World::nextJobOffer(const PlayerContext& ctx) {
    if (ctx.inQuestScene) return std::nullopt;
    for (auto& j : playerJobs_) {
        if (j.state != JobState::Offered || j.presented || j.byLetter) continue;
        const Outfit& e = outfits_[j.employer];
        // In person, on the outfit's own ground (anywhere for outfits that roam).
        if (!e.holds.empty() && std::ranges::find(e.holds, ctx.hold) == e.holds.end()) continue;
        j.presented = true;
        return viewOf(j);
    }
    return std::nullopt;
}

bool World::answerJob(JobId id, bool accept) {
    for (auto& j : playerJobs_) {
        if (j.id != id || j.state != JobState::Offered) continue;
        j.presented = true;
        Outfit& e = outfits_[j.employer];
        const JobView v = viewOf(j);
        if (accept) {
            j.state = JobState::Active;
            j.deadline = now_ + std::int64_t{ J::kJobDeadlineDays } * kHoursPerDay;
            log(EventKind::PlayerDeed, std::format("You took on the {} for {}: {}, for {} septims.", v.typeName, e.name, v.text, j.reward), { j.giver }, e.id,
                kNoOutfit, j.hold, true);
        } else {
            j.state = JobState::Refused;
            if (jobHooks_.standingDelta) jobHooks_.standingDelta(e.id, J::kRefuseStanding);
            else e.playerHeat = std::min(100.0f, e.playerHeat + J::kRefuseHeat);
            log(EventKind::PlayerDeed, std::format("You turned down {}'s {}.", e.name, v.typeName), { j.giver }, e.id, kNoOutfit, j.hold, false);
        }
        return true;
    }
    return false;
}

std::vector<JobView> World::jobViews() const {
    std::vector<JobView> out;
    for (const auto& j : playerJobs_)
        if (j.state == JobState::Offered || j.state == JobState::Active) out.push_back(viewOf(j));
    return out;
}

std::vector<JobWatch> World::jobWatches() const {
    std::vector<JobWatch> out;
    for (const auto& j : playerJobs_) {
        if (j.state != JobState::Active) continue;
        const JobType* t = data_.jobs.type(j.type);
        if (!t) continue;
        JobWatch w;
        w.id = j.id;
        w.objective = t->objective;
        if (const Person* p = person(j.targetPerson)) w.targetRef = p->gameRef;
        w.location = j.location;
        out.push_back(std::move(w));
    }
    return out;
}

void World::completePlayerJob(PlayerJob& j) {
    j.state = JobState::Done;
    Outfit& e = outfits_[j.employer];
    const JobType& t = *data_.jobs.type(j.type);
    const JobView v = viewOf(j);
    e.money = std::max(0, e.money - j.reward);
    payouts_.push_back({ j.id, j.reward, j.item, std::format("{} pays you {} septims for the {}.", e.name, j.reward, t.name) });
    if (jobHooks_.standingDelta) jobHooks_.standingDelta(e.id, J::kDoneStanding);
    else e.playerHeat = std::max(0.0f, e.playerHeat - J::kDoneHeatRelief);
    Outfit* target = outfit(j.targetOutfit);
    switch (t.effect) {
    case JobEffect::Steal:
    case JobEffect::Tribute:
        if (target) {
            const int take = std::min(target->money, rng_.range(100, 250));
            target->money -= take;
            e.money += take / 2;
        }
        break;
    case JobEffect::Weaken:
        if (target) target->money -= std::min(target->money, rng_.range(50, 150));
        break;
    case JobEffect::Clear:
        if (target) target->men = std::max(0, target->men - 2);
        if (j.targetCamp >= 0) camps_[j.targetCamp].clearedUntil = now_ + std::int64_t{ 10 } * kHoursPerDay;
        break;
    case JobEffect::Recover: e.money += rng_.range(50, 150); break;
    default: break;
    }
    if (target && target->id != e.id) {
        Relation& r = relation(e.id, target->id);
        r.value -= 3;
        r.grievance += 2;
    }
    log(EventKind::PlayerDeed, std::format("You finished the {} for {}: {}.", t.name, e.name, v.text), { j.targetPerson }, e.id, j.targetOutfit, j.hold, true);
    // Taking a job against an outfit earns its hostility, if it finds out.
    if (target && target->id != e.id && target->present()) {
        std::optional<bool> seen = jobHooks_.witnessed ? jobHooks_.witnessed(j) : std::nullopt;
        const bool found = seen ? *seen : rng_.chance(J::kFoundOutChance * (t.objective == JobObjective::Meet ? 0.5f : 1.0f));
        if (found) {
            target->playerHeat = std::min(100.0f, target->playerHeat + J::kFoundOutHeat * (t.objective == JobObjective::Kill ? 1.5f : 1.0f));
            log(EventKind::Grudge, std::format("Word reached {} that you did {}'s work.", target->name, e.name), {}, target->id, e.id, j.hold, true);
        }
    }
}

void World::jobMet(PersonId who) {
    for (auto& j : playerJobs_) {
        if (j.state != JobState::Active || j.targetPerson != who) continue;
        const JobType* t = data_.jobs.type(j.type);
        if (t && t->objective == JobObjective::Meet) completePlayerJob(j);
    }
}

void World::locationCleared(const std::string& location) {
    if (location.empty()) return;
    for (auto& camp : camps_) {
        std::string loc = camp.location;
        for (const auto& pl : data_.jobs.places)
            if (loc.empty() && pl.kind.empty() && pl.name == camp.name) loc = pl.location;
        if (loc == location && camp.clearedUntil <= now_) camp.clearedUntil = now_ + std::int64_t{ 10 } * kHoursPerDay;
    }
    for (auto& j : playerJobs_) {
        if (j.state != JobState::Active || j.location != location) continue;
        const JobType* t = data_.jobs.type(j.type);
        if (t && t->objective == JobObjective::Clear) completePlayerJob(j);
    }
}

void World::jobsOnDeath(PersonId victim, bool byPlayer) {
    // A man on someone's job. The player killing him may come out (agentKillsDaily); the job dies with him.
    const OffenseContext ctx = [&] {
        auto it = killContext_.find(victim);
        OffenseContext c = it != killContext_.end() ? it->second : OffenseContext{};
        if (it != killContext_.end()) killContext_.erase(it);
        return c;
    }();
    for (auto& c : contracts_) {
        if (c.state != JobState::Active || std::ranges::find(c.agents, victim) == c.agents.end()) continue;
        std::erase(c.agents, victim);
        if (!byPlayer) continue;
        const JobType* t = data_.jobs.type(c.type);
        const Person* dead = person(victim);
        AgentKill k;
        k.agent = victim;
        k.job = c.id;
        k.type = c.type;
        k.employer = c.employer;
        k.client = c.client;
        k.worker = c.worker;
        for (PersonId a : c.agents)
            if (const Person* q = person(a); q && q->active()) k.comrades.push_back(a);
        k.hold = !ctx.hold.empty() ? ctx.hold : dead ? dead->lastSeenHold : std::string{};
        k.killed = now_;
        k.fee = c.fee;
        k.faceSeen = ctx.faceSeen;
        k.witnessed = ctx.witnessed;
        std::string targetHold;
        if (const Person* tp = person(c.targetPerson)) targetHold = tp->lastSeenHold;
        else if (c.targetCamp >= 0) targetHold = camps_[c.targetCamp].hold;
        else if (c.targetPlace >= 0) targetHold = data_.jobs.places[c.targetPlace].hold;
        else if (const Outfit* to = outfit(c.targetOutfit); to && !k.hold.empty()) k.nearTarget = std::ranges::find(to->holds, k.hold) != to->holds.end();
        if (!targetHold.empty()) k.nearTarget = targetHold == k.hold;
        agentKills_.push_back(std::move(k));
        // The job dies with him, though nobody yet knows how.
        c.state = JobState::Failed;
        const Outfit* e = outfit(c.employer);
        const Person* client = person(c.client);
        const std::string boss = e ? e->name : client ? client->displayName() : std::string("someone");
        if (dead && t)
            log(EventKind::JobFailed, std::format("The {} for {} came to nothing: {} of {} turned up dead.", t->name, boss, dead->displayName(), outfits_[c.worker].name),
                { victim }, c.worker, c.employer, agentKills_.back().hold);
    }
    for (auto& j : playerJobs_) {
        if (j.targetPerson != victim) continue;
        if (j.state == JobState::Offered) { j.state = JobState::Expired; continue; }
        if (j.state != JobState::Active) continue;
        const JobType* t = data_.jobs.type(j.type);
        if (t && t->objective == JobObjective::Kill && byPlayer) {
            completePlayerJob(j);
        } else {
            j.state = JobState::Expired;  // someone else got there first: no blame
            if (const Person* p = person(victim))
                log(EventKind::PlayerDeed, std::format("{} is dead, and the job for {} with him.", p->displayName(), outfits_[j.employer].name), { victim },
                    j.employer, kNoOutfit, j.hold, true);
        }
    }
}

// ---- agents: the men on a job, and the player killing one ---------------------------------------

std::optional<JobId> World::agentJob(PersonId who) const {
    for (const auto& c : contracts_)
        if (c.state == JobState::Active && std::ranges::find(c.agents, who) != c.agents.end()) return c.id;
    return std::nullopt;
}

bool World::markAgent(JobId job, PersonId who) {
    const Person* p = person(who);
    if (!p || !p->active() || agentJob(who)) return false;
    for (auto& c : contracts_) {
        if (c.id != job || c.state != JobState::Active || c.againstPlayer) continue;
        c.agents.push_back(who);
        return true;
    }
    return false;
}

void World::noteKillContext(PersonId victim, const OffenseContext& ctx) { killContext_[victim] = ctx; }

// The worker's men who carry the job out: one for quiet work, a few for violent work. Never the chief, never a lore
// leader, never a man already on another job.
void World::pickAgents(Contract& c, const JobType& t) {
    const Outfit* w = outfit(c.worker);
    if (!w) return;
    std::vector<PersonId> pool;
    for (PersonId id : roster(c.worker)) {
        const Person& p = people_.at(id);
        if (id == w->leader || untouchable(p) || id == c.targetPerson || id == c.client || agentJob(id)) continue;
        pool.push_back(id);
    }
    int n = violent(t) ? rng_.range(2, J::kAgentsViolent) : J::kAgentsQuiet;
    while (n-- > 0 && !pool.empty()) {
        const auto i = static_cast<std::size_t>(rng_.range(0, static_cast<int>(pool.size()) - 1));
        c.agents.push_back(pool[i]);
        pool.erase(pool.begin() + static_cast<std::ptrdiff_t>(i));
    }
}

// Each day, for each of the player's kills of a job's agent: does the employer learn who did it? The first roll is the
// day after (the body, a witness, the men who got away); later ones are rumours and informants, more likely as the story
// spreads. Masked or unseen kills are hard to pin on anyone, but spies always have a chance.
void World::agentKillsDaily() {
    for (auto& k : agentKills_) {
        if (k.state != AgentKillState::Pending) continue;
        const bool spies = k.employer != kNoOutfit && jobsOf(k.employer).spies;
        const int survivors =
            static_cast<int>(std::ranges::count_if(k.comrades, [&](PersonId a) { const Person* q = person(a); return q && q->active(); }));
        float odds;
        if (k.checks == 0) {
            odds = J::kAgentFirstBase + (k.witnessed ? J::kAgentWitnessed : 0.0f) + std::min(J::kAgentSurvivorCap, survivors * J::kAgentSurvivor) +
                   (k.nearTarget ? J::kAgentNearTarget : 0.0f) + (spies ? J::kAgentSpies : 0.0f);
        } else {
            odds = (J::kAgentDailyBase + (k.witnessed ? J::kAgentDailyWitness : 0.0f) + survivors * J::kAgentDailySurvivor +
                    (spies ? J::kAgentDailySpies : 0.0f)) *
                   (1.0f + J::kAgentRumourGrowth * static_cast<float>(k.checks));
        }
        if (!k.faceSeen) odds *= J::kAgentUnseen;
        if (spies) odds = std::max(odds, J::kAgentSpyFloor);
        const int day = k.checks++;
        if (rng_.chance(std::min(odds, 0.95f))) {
            std::string how = day == 0 ? (survivors > 0 ? "a survivor's report" : k.witnessed ? "a witness" : "what lay near the body")
                              : spies       ? "an informant"
                              : k.witnessed ? "a witness who talked at last"
                                            : "rumours";
            agentFoundOut(k, how);
        } else if (k.checks >= J::kAgentWindowDays) {
            agentUnsolved(k);
        }
    }
    std::erase_if(agentKills_, [&](const AgentKill& k) {
        return k.state != AgentKillState::Pending && now_ - k.resolved > std::int64_t{ 60 } * kHoursPerDay;
    });
}

void World::agentFoundOut(AgentKill& k, const std::string& how) {
    k.state = AgentKillState::FoundOut;
    k.resolved = now_;
    const Person* dead = person(k.agent);
    const std::string name = dead ? dead->displayName() : std::string("one of their men");
    const char* man = dead && dead->female ? "woman" : "man";
    if (Outfit* e = outfit(k.employer); e && e->present()) {
        // The employer: standing lost by how much the job mattered to it.
        const float stake = std::clamp(static_cast<float>(k.fee) / J::kAgentStakeFee, 0.5f, 2.0f);
        const float drop = J::kAgentStanding * stake;
        if (jobHooks_.standingDelta) jobHooks_.standingDelta(e->id, -drop);
        else e->playerHeat = std::min(100.0f, e->playerHeat + drop);
        log(EventKind::Grudge, std::format("{} learned who killed their {} {} ({}).", e->name, man, name, how), { k.agent }, e->id, k.worker, k.hold, true);
        // ...and hires someone else to finish the work.
        if (rng_.chance(J::kAgentRehireChance)) {
            std::vector<OutfitId> others;
            for (const auto& o : outfits_)
                if (o.id != k.worker && canHire(e->id, o.id, k.type)) others.push_back(o.id);
            if (!others.empty()) hire(e->id, others[static_cast<std::size_t>(rng_.range(0, static_cast<int>(others.size()) - 1))], k.type);
        }
    } else if (Person* client = person(k.client); client && client->active()) {
        // A commission: the man who paid for it.
        client->metPlayer = true;
        client->grudge += J::kAgentClientGrudge * settings_.grudgeScale;
        client->memories.push_back({ now_, std::format("you killed {}, who was doing his work", name), 1.0f });
        log(EventKind::Grudge, std::format("{} learned that you killed {}, who was doing his work ({}).", client->displayName(), name, how), { client->id, k.agent },
            client->outfit, k.worker, k.hold, true);
        updateHate(*client);
    }
    // The men who were with him.
    for (PersonId a : k.comrades) {
        Person* q = person(a);
        if (!q || !q->active()) continue;
        q->metPlayer = true;
        q->grudge += rules::offenseWeight(Offense::KilledComrade) * J::kAgentComradeGrudge * settings_.grudgeScale;
        q->memories.push_back({ now_, std::format("you killed {}", name), 1.0f });
        updateHate(*q);
    }
}

// Nobody ever learns who did it. The job failed for no reason anyone can see, and the employer may suspect a rival:
// a way to set two outfits at each other's throats.
void World::agentUnsolved(AgentKill& k) {
    k.state = AgentKillState::Unsolved;
    k.resolved = now_;
    Outfit* e = outfit(k.employer);
    if (!e || !e->present() || !rng_.chance(J::kAgentBlameChance)) return;
    const Outfit* suspect = nullptr;
    float worst = J::kRivalRelation;
    bool near = false;
    for (const auto& o : outfits_) {
        if (o.id == e->id || o.id == k.worker || !o.present() || o.kind == OutfitKind::Brood || o.kind == OutfitKind::Horde) continue;
        const float f = jobFeeling(e->id, o.id);
        if (f >= J::kRivalRelation) continue;
        const bool here = sharesGround(*e, o, nullptr);
        if ((here && !near) || (here == near && f < worst)) {
            suspect = &o;
            worst = f;
            near = here;
        }
    }
    if (!suspect) return;
    k.blamed = suspect->id;
    Relation& r = relation(e->id, suspect->id);
    r.value -= J::kAgentBlameRelation;
    r.grievance += J::kAgentBlameGrievance;
    const Person* dead = person(k.agent);
    const JobType* t = data_.jobs.type(k.type);
    log(EventKind::Feud,
        std::format("{} put the death of {}, who was on their {}, down to {}.", e->name, dead ? dead->displayName() : std::string("their man"),
                    t ? t->name : k.type, suspect->name),
        { k.agent }, e->id, suspect->id, k.hold);
}

std::vector<JobPayout> World::takeJobPayouts() { return std::exchange(payouts_, {}); }

// ---- encounters: hired blades and a job's mark ---------------------------------------------------

std::optional<EncounterRequest> World::jobEncounter(const PlayerContext& ctx, float dtHours) {
    // The mark of the player's job, put in his path when he is on the right ground.
    for (auto& j : playerJobs_) {
        if (j.state != JobState::Active) continue;
        const JobType* t = data_.jobs.type(j.type);
        if (!t || (t->objective != JobObjective::Kill && t->objective != JobObjective::Meet)) continue;
        const Person* p = person(j.targetPerson);
        if (!p || !p->active() || j.hold != ctx.hold) continue;
        if (t->objective == JobObjective::Kill && ctx.inTown) continue;  // not in front of the guard
        if (j.markPlaced && now_ - j.markPlaced < 12) continue;
        if (!rng_.chance(std::min(1.0f, dtHours * 0.5f))) continue;
        j.markPlaced = std::max<std::int64_t>(1, now_);
        EncounterRequest req{};
        req.kind = EncounterKind::JobMark;
        req.lead = p->id;
        req.outfit = p->outfit;
        req.reason = std::format("the {} for {}: {}", t->name, outfits_[j.employer].name, viewOf(j).text);
        if (t->objective == JobObjective::Kill && p->outfit != kNoOutfit)
            for (PersonId id : roster(p->outfit))
                if (id != p->id && people_.at(id).tier == Tier::Soldier && req.crew.size() < 2) req.crew.push_back(id);
        return req;
    }
    // Contracts on the player: the worker sends blades.
    std::vector<Contract*> open;
    for (auto& c : contracts_)
        if (c.state == JobState::Active && c.againstPlayer && outfits_[c.worker].present()) open.push_back(&c);
    if (open.empty()) return std::nullopt;
    contractTension_ += J::kContractTensionPerHour * dtHours * (ctx.night ? 1.5f : 1.0f) * static_cast<float>(open.size());
    if (contractTension_ < 1.0f) return std::nullopt;
    contractTension_ = rng_.range(-0.3f, 0.0f);
    Contract& c = *open[static_cast<std::size_t>(rng_.range(0, static_cast<int>(open.size()) - 1))];
    const Outfit& w = outfits_[c.worker];
    EncounterRequest req{};
    req.kind = EncounterKind::HiredBlades;
    req.outfit = w.id;
    for (Tier tier : { Tier::Lieutenant, Tier::Soldier }) {
        for (PersonId id : roster(w.id)) {
            const Person& p = people_.at(id);
            if (p.tier == tier && !untouchable(p) && !p.crippled) { req.lead = id; break; }
        }
        if (req.lead) break;
    }
    if (!req.lead) return std::nullopt;
    const int crew = w.kind == OutfitKind::Covert ? rng_.range(0, 1) : rng_.range(1, 3);
    for (PersonId id : roster(w.id))
        if (id != req.lead && people_.at(id).tier == Tier::Soldier && static_cast<int>(req.crew.size()) < crew) req.crew.push_back(id);
    const Person* client = person(c.client);
    const std::string boss = client ? client->displayName() : outfit(c.employer) ? outfit(c.employer)->name : std::string("someone");
    req.reason = std::format("{}, paid by {} to kill you", w.name, boss);
    ++people_.at(req.lead).encounters;
    if (++c.attempts >= J::kContractAttempts) {
        c.state = JobState::Failed;
        log(EventKind::JobFailed, std::format("{} gave up the contract on you after {} tries.", w.name, c.attempts), { c.client }, w.id, c.employer, ctx.hold, true);
    }
    return req;
}

// ---- persistence -----------------------------------------------------------------------------

void World::jobsToJson(nlohmann::json& root) const {
    using nlohmann::json;
    auto campName = [&](int i) { return i >= 0 && i < static_cast<int>(camps_.size()) ? camps_[i].name : std::string{}; };
    auto placeName = [&](int i) { return i >= 0 && i < static_cast<int>(data_.jobs.places.size()) ? data_.jobs.places[i].name : std::string{}; };
    json contracts = json::array();
    for (const auto& c : contracts_) {
        contracts.push_back({ { "id", c.id }, { "type", c.type }, { "e", c.employer }, { "cl", c.client }, { "w", c.worker }, { "tp", c.targetPerson },
                              { "to", c.targetOutfit }, { "camp", campName(c.targetCamp) }, { "place", placeName(c.targetPlace) }, { "ap", c.againstPlayer },
                              { "secret", c.secret }, { "fee", c.fee }, { "start", c.started }, { "due", c.due }, { "att", c.attempts },
                              { "ag", c.agents }, { "state", static_cast<int>(c.state) } });
    }
    json player = json::array();
    for (const auto& j : playerJobs_) {
        player.push_back({ { "id", j.id }, { "type", j.type }, { "e", j.employer }, { "g", j.giver }, { "tp", j.targetPerson }, { "to", j.targetOutfit },
                           { "camp", campName(j.targetCamp) }, { "place", placeName(j.targetPlace) }, { "loc", j.location }, { "hold", j.hold },
                           { "reward", j.reward }, { "item", j.item }, { "off", j.offered }, { "dl", j.deadline }, { "letter", j.byLetter },
                           { "pres", j.presented }, { "mark", j.markPlaced }, { "state", static_cast<int>(j.state) } });
    }
    json payouts = json::array();
    for (const auto& p : payouts_) payouts.push_back({ { "id", p.id }, { "gold", p.gold }, { "item", p.item }, { "text", p.text } });
    json cooldown = json::array();
    for (const auto& [o, h] : offerCooldown_) cooldown.push_back({ o, h });
    json kills = json::array();
    for (const auto& k : agentKills_) {
        kills.push_back({ { "agent", k.agent }, { "job", k.job }, { "type", k.type }, { "e", k.employer }, { "cl", k.client }, { "w", k.worker },
                          { "comrades", k.comrades }, { "hold", k.hold }, { "at", k.killed }, { "res", k.resolved }, { "fee", k.fee },
                          { "face", k.faceSeen }, { "wit", k.witnessed }, { "near", k.nearTarget }, { "checks", k.checks }, { "blamed", k.blamed },
                          { "state", static_cast<int>(k.state) } });
    }
    root["jobs"] = { { "next", nextJobId_ }, { "seen", questSeen_ }, { "contracts", contracts }, { "player", player }, { "payouts", payouts },
                     { "cooldown", cooldown }, { "tension", contractTension_ }, { "agentKills", kills } };
}

void World::jobsFromJson(const nlohmann::json& root, const std::vector<OutfitId>& remap) {
    auto it = root.find("jobs");
    if (it == root.end()) return;  // a save from before jobs
    const auto& jj = *it;
    auto map = [&](OutfitId old) { return old < remap.size() ? remap[old] : kNoOutfit; };
    auto campIndex = [&](const std::string& name) {
        for (int i = 0; i < static_cast<int>(camps_.size()); ++i)
            if (!name.empty() && camps_[i].name == name) return i;
        return -1;
    };
    auto placeIndex = [&](const std::string& name) {
        for (int i = 0; i < static_cast<int>(data_.jobs.places.size()); ++i)
            if (!name.empty() && data_.jobs.places[i].name == name) return i;
        return -1;
    };
    nextJobId_ = jj.value("next", JobId{ 1 });
    questSeen_ = jj.value("seen", std::map<std::string, std::vector<int>>{});
    contractTension_ = jj.value("tension", 0.0f);
    for (const auto& cj : jj.value("contracts", nlohmann::json::array())) {
        Contract c;
        c.id = cj.at("id");
        c.type = cj.value("type", "");
        c.employer = map(cj.value("e", kNoOutfit));
        c.client = cj.value("cl", kNoPerson);
        c.worker = map(cj.value("w", kNoOutfit));
        c.targetPerson = cj.value("tp", kNoPerson);
        c.targetOutfit = map(cj.value("to", kNoOutfit));
        c.targetCamp = campIndex(cj.value("camp", ""));
        c.targetPlace = placeIndex(cj.value("place", ""));
        c.againstPlayer = cj.value("ap", false);
        c.secret = cj.value("secret", false);
        c.fee = cj.value("fee", 0);
        c.started = cj.value("start", std::int64_t{ 0 });
        c.due = cj.value("due", std::int64_t{ 0 });
        c.attempts = cj.value("att", 0);
        c.agents = cj.value("ag", std::vector<PersonId>{});
        c.state = static_cast<JobState>(cj.value("state", 0));
        if (c.worker == kNoOutfit || !data_.jobs.type(c.type)) continue;  // its outfit or its job type is gone from the data
        contracts_.push_back(std::move(c));
    }
    for (const auto& pj : jj.value("player", nlohmann::json::array())) {
        PlayerJob j;
        j.id = pj.at("id");
        j.type = pj.value("type", "");
        j.employer = map(pj.value("e", kNoOutfit));
        j.giver = pj.value("g", kNoPerson);
        j.targetPerson = pj.value("tp", kNoPerson);
        j.targetOutfit = map(pj.value("to", kNoOutfit));
        j.targetCamp = campIndex(pj.value("camp", ""));
        j.targetPlace = placeIndex(pj.value("place", ""));
        j.location = pj.value("loc", "");
        j.hold = pj.value("hold", "");
        j.reward = pj.value("reward", 0);
        j.item = pj.value("item", "");
        j.offered = pj.value("off", std::int64_t{ 0 });
        j.deadline = pj.value("dl", std::int64_t{ 0 });
        j.byLetter = pj.value("letter", false);
        j.presented = pj.value("pres", false);
        j.markPlaced = pj.value("mark", std::int64_t{ 0 });
        j.state = static_cast<JobState>(pj.value("state", 0));
        if (j.employer == kNoOutfit || !data_.jobs.type(j.type)) continue;
        playerJobs_.push_back(std::move(j));
    }
    for (const auto& p : jj.value("payouts", nlohmann::json::array()))
        payouts_.push_back({ p.value("id", JobId{ 0 }), p.value("gold", 0), p.value("item", ""), p.value("text", "") });
    for (const auto& c : jj.value("cooldown", nlohmann::json::array())) {
        const OutfitId o = map(c[0].get<OutfitId>());
        if (o != kNoOutfit) offerCooldown_[o] = c[1].get<std::int64_t>();
    }
    for (const auto& kj : jj.value("agentKills", nlohmann::json::array())) {
        AgentKill k;
        k.agent = kj.value("agent", kNoPerson);
        k.job = kj.value("job", JobId{ 0 });
        k.type = kj.value("type", "");
        k.employer = map(kj.value("e", kNoOutfit));
        k.client = kj.value("cl", kNoPerson);
        k.worker = map(kj.value("w", kNoOutfit));
        k.comrades = kj.value("comrades", std::vector<PersonId>{});
        k.hold = kj.value("hold", "");
        k.killed = kj.value("at", std::int64_t{ 0 });
        k.resolved = kj.value("res", std::int64_t{ 0 });
        k.fee = kj.value("fee", 0);
        k.faceSeen = kj.value("face", true);
        k.witnessed = kj.value("wit", false);
        k.nearTarget = kj.value("near", false);
        k.checks = kj.value("checks", 0);
        k.blamed = map(kj.value("blamed", kNoOutfit));
        k.state = static_cast<AgentKillState>(kj.value("state", 0));
        if (k.agent == kNoPerson || !data_.jobs.type(k.type)) continue;
        agentKills_.push_back(std::move(k));
    }
}

}  // namespace gb
