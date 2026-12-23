// The player's followers in the living world: blame for what they do, reputation, titles, and the grudges that go
// both ways (people who hate a follower, and the people a follower hates).
#include "gb/world.h"

#include "gb/calendar.h"
#include "rules.h"
#include "rules_travel.h"

#include <algorithm>
#include <format>

namespace gb {
namespace {

const char* she(const Follower& f) { return f.female ? "She" : "He"; }
const char* her(const Follower& f) { return f.female ? "her" : "his"; }

}  // namespace

// ---- registry ------------------------------------------------------------------------------

Follower& World::follower(std::uint32_t gameRef, std::uint32_t gameBase, const std::string& name, bool female) {
    if (Follower* f = followerByRef(gameRef)) {
        if (gameBase) f->gameBase = gameBase;
        if (!name.empty()) f->name = name;
        f->female = female;
        f->lastSeen = now_;
        return *f;
    }
    Follower f;
    f.id = nextFollowerId_++;
    f.gameRef = gameRef;
    f.gameBase = gameBase;
    f.name = name.empty() ? std::string("a follower") : name;
    f.female = female;
    f.lastSeen = now_;
    return followers_.emplace(f.id, std::move(f)).first->second;
}

Follower* World::followerById(FollowerId id) {
    auto it = followers_.find(id);
    return it == followers_.end() ? nullptr : &it->second;
}
const Follower* World::followerById(FollowerId id) const {
    auto it = followers_.find(id);
    return it == followers_.end() ? nullptr : &it->second;
}
Follower* World::followerByRef(std::uint32_t gameRef) {
    for (auto& [id, f] : followers_)
        if (f.gameRef == gameRef) return &f;
    return nullptr;
}

void World::setFollowerWithPlayer(FollowerId id, bool with, const std::string& where) {
    Follower* f = followerById(id);
    if (!f || f->withPlayer == with) return;
    f->withPlayer = with;
    f->lastSeen = now_;
    if (with) f->backAt = f->leftAt ? now_ : 0;
    else f->leftAt = now_, f->backAt = 0;
    if (!with && !where.empty()) f->home = where;
}

const FollowerGrudge* World::grudgeAgainst(const Person& p, FollowerId id) const {
    auto it = p.followerGrudges.find(id);
    return it == p.followerGrudges.end() ? nullptr : &it->second;
}

// ---- grudges against a follower -------------------------------------------------------------

void World::updateFollowerHate(Person& p, FollowerId id) {
    Follower* f = followerById(id);
    auto it = p.followerGrudges.find(id);
    if (!f || it == p.followerGrudges.end()) return;
    FollowerGrudge& g = it->second;
    const float brk = rules::breakingPoint(p.temper);
    if (!g.nemesis && g.grudge >= brk) {
        g.nemesis = true;
        log(EventKind::Nemesis, std::format("{} will not forget what {} did. {} swore to make {} pay.", p.displayName(), f->displayName(), p.female ? "She" : "He",
                                            f->female ? "her" : "him"),
            { p.id }, p.outfit, kNoOutfit, p.lastSeenHold, f->withPlayer);
    }
    if (g.nemesis) {
        g.hate = g.grudge < brk + 25 ? Hate::Resentful : g.grudge < brk + 60 ? Hate::Vengeful : Hate::Murderous;
        if (g.grudge < brk * 0.35f) {
            g.nemesis = false;
            g.hate = Hate::None;
            log(EventKind::Forgiven, std::format("{} has let go of the grudge against {}.", p.displayName(), f->displayName()), { p.id }, p.outfit, kNoOutfit, {}, false);
        }
    } else {
        g.hate = Hate::None;
    }
    if (g.grudge <= 0 && !g.nemesis) p.followerGrudges.erase(it);
}

void World::recordOffense(PersonId victim, const Blame& blame, Offense what, const OffenseContext& ctx) {
    if (blame.follower == kNoFollower) {
        if (blame.player) recordOffense(victim, what, ctx);
        return;
    }
    Person* p = person(victim);
    Follower* f = followerById(blame.follower);
    if (!p || !p->alive || !f) return;
    const float base = rules::offenseWeight(what);
    const bool kindness = base < 0;
    if (!kindness && !ctx.faceSeen) return;
    const float share = blame.player ? rules::kSharedBlame : 1.0f;

    if (what == Offense::Robbery || what == Offense::Theft || what == Offense::Pickpocket) ++f->robberies;
    if (what == Offense::Mercy || what == Offense::Spared) ++f->mercies;

    FollowerGrudge& g = p->followerGrudges[f->id];
    g.grudge = std::clamp(g.grudge + base * share * settings_.grudgeScale * rules::temperGrudgeScale(p->temper, what), 0.0f, 200.0f);
    if (!ctx.hold.empty()) p->lastSeenHold = ctx.hold;
    p->memories.push_back({ now_, std::format("{} ({})", toString(what), f->name), std::abs(base) / 40.0f });
    if (Outfit* o = outfit(p->outfit); o && !kindness) f->outfitHeat[o->key] = std::min(100.0f, f->outfitHeat[o->key] + base * 0.15f * share);
    if (ctx.witnessed && !kindness) {
        for (const auto& b : p->bonds)
            if (Person* q = person(b.other); q && q->active() && b.kind != BondKind::Rival) {
                q->followerGrudges[f->id].grudge += base * share * 0.25f;
                updateFollowerHate(*q, f->id);
            }
    }
    updateFollowerHate(*p, f->id);

    if (blame.player) {  // the player joined in: his part of the blame
        const float keep = settings_.grudgeScale;
        settings_.grudgeScale *= rules::kSharedBlame;
        recordOffense(victim, what, ctx);
        settings_.grudgeScale = keep;
    }
    earnTitle(*f);
}

// ---- kills -----------------------------------------------------------------------------------

void World::recordKill(PersonId victim, const Blame& blame, const std::string& hold) { recordKill(victim, blame, hold, KillSight{}); }

void World::recordKill(PersonId victim, const Blame& blame, const std::string& hold, const KillSight& sight) {
    if (blame.follower == kNoFollower) {
        if (blame.player) recordDeath(victim, true, hold, sight);
        return;
    }
    Person* p = person(victim);
    Follower* f = followerById(blame.follower);
    if (!p || !p->alive || !f) return;
    const bool wasPlayerNemesis = p->nemesis;
    const FollowerGrudge* theirs = grudgeAgainst(*p, f->id);
    const bool wasHisHunter = theirs && theirs->nemesis;
    const bool wasHisNemesis = f->nemesis == p->id;

    p->alive = false;
    p->deathHour = now_;
    if (!hold.empty()) p->lastSeenHold = hold;
    const Outfit* o = outfit(p->outfit);
    const std::string of = o ? std::format(" of {}", o->name) : std::string{};
    log(EventKind::Killed,
        blame.player ? std::format("You and {} killed {}{}.", f->displayName(), p->displayName(), of)
                     : std::format("{} killed {}{}.", f->displayName(), p->displayName(), of),
        { p->id }, p->outfit, kNoOutfit, hold, f->withPlayer);
    if (Outfit* mo = outfit(p->outfit); mo && mo->leader == p->id) mo->leader = kNoPerson;

    // What the follower did (he knows it; the world's opinion of it waits until someone knows: followerKillKnown).
    ++f->kills;
    if (p->tier != Tier::None) ++f->namedKills;
    if (p->race == Race::Dragon) ++f->dragonKills;
    else if (o && rules::lawful(o->kind)) ++f->lawfulKills;
    else if (!o || rules::outlaw(o->kind)) ++f->outlawKills;
    const bool nemesisKill = wasPlayerNemesis || wasHisHunter || wasHisNemesis;
    if (nemesisKill) ++f->nemesisKills;
    const std::string where = hold.empty() ? p->lastSeenHold : hold;
    if (wasHisNemesis) {
        f->nemesis = kNoPerson;
        log(EventKind::Grudge, std::format("{} settled {} score with {}.", f->displayName(), her(*f), p->displayName()), { p->id }, p->outfit, kNoOutfit, where,
            f->withPlayer);
    }
    f->hatred.erase(p->id);
    f->deeds.push_back({ dateOf(now_).year, std::format("Killed {}{}.", p->displayName(), of), now_ });
    if (f->deeds.size() > 40) f->deeds.erase(f->deeds.begin());
    earnTitle(*f);
    openCase(*p, blame, hold, sight, nemesisKill);  // world_witness.cpp: known now, later, or never
}

// The world learns a follower killed him (certainty: how sure they are): heat with his outfit, fame or infamy in the
// hold, his kin's grudges.
void World::followerKillKnown(const Person& dead, const Blame& blame, const std::string& hold, bool nemesisKill, float certainty) {
    Follower* f = followerById(blame.follower);
    if (!f) return;
    const Outfit* o = outfit(dead.outfit);
    if (Outfit* mo = outfit(dead.outfit)) {
        mo->playerHeat = std::min(100.0f, mo->playerHeat + rules::killHeat(dead.tier) * (blame.player ? rules::kSharedBlame : 0.25f) * certainty);  // a man's follower is his
        f->outfitHeat[mo->key] = std::min(100.0f, f->outfitHeat[mo->key] + rules::killHeat(dead.tier) * (blame.player ? rules::kSharedBlame : 1.0f) * certainty);
    }
    const float rank = dead.tier == Tier::Leader ? 3.0f : dead.tier == Tier::Captain ? 2.0f : dead.tier == Tier::Lieutenant ? 1.5f : 1.0f;
    float rep = 0;  // + renown / - infamy, in the hold
    if (dead.race == Race::Dragon) rep = 25 * rank;
    else if (o && rules::lawful(o->kind)) rep = -4 * rank;
    else if (!o || rules::outlaw(o->kind)) rep = 3 * rank;
    if (nemesisKill) rep += 5;
    rep *= certainty;
    if (rep > 0) f->renown += rep;
    else f->infamy -= rep;
    const std::string where = hold.empty() ? dead.lastSeenHold : hold;
    if (!where.empty()) {
        Standing& st = f->places[where];
        if (rep > 0) st.renown += rep;
        else st.infamy -= rep;
        if (dead.race != Race::Dragon && rep < 0) st.fear += certainty;
    }
    kinHearOfKill(dead, blame, certainty);
    earnTitle(*f);
    spreadFame(*f, where);
}

// Like kinHearOfDeath, but the blood is on a follower's hands (and the player's too, when he joined in).
void World::kinHearOfKill(const Person& dead, const Blame& blame, float certainty) {
    Follower* f = followerById(blame.follower);
    for (const auto& b : dead.bonds) {
        Person* q = person(b.other);
        if (!q || !q->active() || b.kind == BondKind::Rival) continue;
        const bool kin = b.kind != BondKind::Friend;
        q->memories.push_back({ now_, std::format("{} died", dead.displayName()), kin ? 2.0f : 1.0f });
        q->stress = std::min(1.0f, q->stress + (kin ? 0.25f : 0.12f));
        const float vengeful = (q->temper == Temper::Loyal || q->temper == Temper::Hothead || q->temper == Temper::Proud) ? 0.8f : 0.45f;
        if (!rng_.chance(vengeful * certainty)) {
            log(EventKind::Funeral, std::format("{} grieves for {}.", q->displayName(), dead.displayName()), { q->id, dead.id }, q->outfit);
            continue;
        }
        const Offense what = kin ? Offense::KilledKin : Offense::KilledFriend;
        const float weight = rules::offenseWeight(what) * settings_.grudgeScale * rules::temperGrudgeScale(q->temper, what);
        const float share = blame.player ? rules::kSharedBlame : 1.0f;
        if (f) {
            FollowerGrudge& g = q->followerGrudges[f->id];
            g.grudge = std::min(200.0f, g.grudge + weight * share);
            updateFollowerHate(*q, f->id);
        }
        if (blame.player) {
            q->metPlayer = true;
            q->grudge = std::min(200.0f, q->grudge + weight * share);
            updateHate(*q);
        }
    }
}

// ---- a follower's own grudges ----------------------------------------------------------------

void World::recordFollowerHurt(FollowerId id, PersonId attacker, bool downed, const std::string& hold) {
    Follower* f = followerById(id);
    Person* p = person(attacker);
    if (!f || !p || !p->alive) return;
    float& h = f->hatred[attacker];
    h = std::min(200.0f, h + (downed ? 35.0f : 6.0f));
    if (!hold.empty()) p->lastSeenHold = hold;
    if (downed) {
        ++f->downs;
        if (rng_.chance(0.3f)) ++f->scars;
        f->deeds.push_back({ dateOf(now_).year, std::format("Beaten down by {}, and got up again.", p->displayName()), now_ });
    }
    const float current = f->nemesis != kNoPerson && f->hatred.contains(f->nemesis) ? f->hatred[f->nemesis] : 0.0f;
    if (h >= 50 && f->nemesis != attacker && h > current) {
        f->nemesis = attacker;
        log(EventKind::Nemesis, std::format("{} will not forget {}. {} wants {} dead.", f->displayName(), p->displayName(), she(*f), p->female ? "her" : "him"),
            { p->id }, p->outfit, kNoOutfit, hold, f->withPlayer);
    }
    earnTitle(*f);
}

// ---- reputation --------------------------------------------------------------------------------

void World::earnTitle(Follower& f) {
    const std::string title = rules::followerTitle(f);
    if (title.empty() || title == f.title) return;
    f.title = title;
    log(EventKind::PlayerDeed, std::format("People have started calling {} \"{}\".", f.name, f.displayName()), {}, kNoOutfit, kNoOutfit, {}, f.withPlayer);
}

void World::spreadFame(Follower& f, const std::string& hold) {
    const float fame = f.renown + f.infamy;
    while (f.fameLogged < static_cast<int>(rules::kFameSteps.size()) && fame >= rules::kFameSteps[static_cast<std::size_t>(f.fameLogged)]) {
        ++f.fameLogged;
        const bool good = f.renown >= f.infamy;
        const std::string place = hold.empty() ? std::string("the holds") : hold;
        log(EventKind::PlayerDeed,
            good ? std::format("Word of {} spreads through {}: {} is spoken of at every hearth.", f.displayName(), place, f.name)
                 : std::format("Word of {} spreads through {}: mothers warn their children about {}.", f.displayName(), place, f.female ? "her" : "him"),
            {}, kNoOutfit, kNoOutfit, hold, false);
    }
}

// ---- daily ---------------------------------------------------------------------------------------

void World::followersDaily() {
    // Grudges against followers fade like grudges against the player.
    for (auto& [pid, p] : people_) {
        if (!p.alive || p.followerGrudges.empty()) continue;
        std::vector<FollowerId> ids;
        for (auto& [fid, g] : p.followerGrudges) {
            g.grudge = std::max(0.0f, g.grudge - rules::grudgeFadePerDay(p.temper) * (g.nemesis ? 0.25f : 1.0f));
            ids.push_back(fid);
        }
        for (FollowerId fid : ids) updateFollowerHate(p, fid);
    }
    for (auto& [fid, f] : followers_) {
        if (f.withPlayer) ++f.daysWithPlayer;
        // A follower's own hatred cools slowly; the dead are let go.
        for (auto it = f.hatred.begin(); it != f.hatred.end();) {
            const Person* target = person(it->first);
            it->second -= 0.3f;
            if (!target || !target->alive || it->second <= 0) it = f.hatred.erase(it);
            else ++it;
        }
        if (f.nemesis != kNoPerson && (!f.hatred.contains(f.nemesis) || f.hatred[f.nemesis] < 15)) f.nemesis = kNoPerson;

        // Left at home, a follower can be caught by someone who hates him. Only the chronicle hears of it.
        if (f.withPlayer || now_ < f.woundedUntil || f.home.empty()) continue;
        for (PersonId pid : sortedIds(people_)) {  // id order: a loaded world walks it the same (world.h)
            auto& p = people_.at(pid);
            const FollowerGrudge* g = grudgeAgainst(p, fid);
            if (!g || !g->nemesis || !p.active() || p.crippled || !rng_.chance(rules::kAmbushAtHomePerDay)) continue;
            if (const Outfit* o = outfit(p.outfit); o && o->away()) continue;
            if (rng_.chance(0.55f)) {
                if (rng_.chance(0.3f)) {
                    p.alive = false;
                    p.deathHour = now_;
                    ++f.kills;
                    ++f.nemesisKills;
                    f.renown += 5;
                    log(EventKind::Killed, std::format("{} ambushed {} outside {}, and died for it.", p.displayName(), f.displayName(), f.home), { p.id }, p.outfit,
                        kNoOutfit, f.home, false);
                    f.deeds.push_back({ dateOf(now_).year, std::format("Killed {}, who came for {} at home.", p.displayName(), f.female ? "her" : "him"), now_ });
                } else {
                    ++p.scars;
                    log(EventKind::Duel, std::format("{} ambushed {} outside {} and was driven off, bleeding.", p.displayName(), f.displayName(), f.home), { p.id },
                        p.outfit, kNoOutfit, f.home, false);
                }
            } else {
                ++f.scars;
                f.woundedUntil = now_ + std::int64_t{ rng_.range(3, 7) } * kHoursPerDay;
                log(EventKind::Duel, std::format("{} ambushed {} outside {} and left {} wounded.", p.displayName(), f.displayName(), f.home, f.female ? "her" : "him"),
                    { p.id }, p.outfit, kNoOutfit, f.home, false);
                f.deeds.push_back({ dateOf(now_).year, std::format("Wounded by {} outside {}.", p.displayName(), f.home), now_ });
            }
            earnTitle(f);
            break;  // one ambush a day is plenty
        }
    }
}

// ---- encounters --------------------------------------------------------------------------------

std::optional<EncounterRequest> World::followerEncounter(const PlayerContext& ctx, float dtHours) {
    std::vector<PersonId> hunters;
    std::vector<FollowerId> targets;
    std::vector<float> weights;
    for (const auto& [pid, p] : people_) {
        if (p.followerGrudges.empty() || !p.active() || p.crippled || onJourney(pid)) continue;  // one road at a time (world_travel.cpp)
        if (const Outfit* o = outfit(p.outfit); o && o->away()) continue;
        for (const auto& [fid, g] : p.followerGrudges) {
            const Follower* f = followerById(fid);
            if (!g.nemesis || !f || !f->withPlayer) continue;
            hunters.push_back(pid);
            targets.push_back(fid);
            weights.push_back(1.0f + static_cast<float>(g.hate) * 1.5f + (p.lastSeenHold == ctx.hold ? 2.0f : 0.0f));
        }
    }
    if (hunters.empty()) return std::nullopt;
    followerTension_ += rules::kFollowerTensionPerHour * (ctx.night ? 1.5f : 1.0f) * (1.0f + 0.3f * static_cast<float>(hunters.size() - 1)) *
                        settings_.tensionScale * dtHours;
    if (hunting() >= rules::travel::kMaxJourneys) followerTension_ = std::min(followerTension_, 1.0f);
    if (followerTension_ < 1.0f || hunting() >= rules::travel::kMaxJourneys) return std::nullopt;
    followerTension_ = rng_.range(-0.3f, 0.1f);

    const std::size_t pick = rng_.weighted(weights);
    Person& lead = people_.at(hunters[pick]);
    Follower& f = followers_.at(targets[pick]);
    FollowerGrudge& g = lead.followerGrudges.at(f.id);
    ++g.encounters;
    EncounterRequest req{};
    req.lead = lead.id;
    req.outfit = lead.outfit;
    req.targetFollower = f.id;
    req.kind = ctx.inTown ? EncounterKind::TownGrudge : EncounterKind::RoadAmbush;
    req.reason = std::format("{} ({}) comes for {}", lead.displayName(), toString(g.hate), f.displayName());
    if (req.outfit != kNoOutfit && outfits_[req.outfit].kind != OutfitKind::Brood) {
        for (PersonId id : roster(req.outfit)) {
            if (req.crew.size() >= (g.hate >= Hate::Vengeful ? 2u : 1u)) break;
            if (id != req.lead && people_.at(id).tier == Tier::Soldier && !onJourney(id)) req.crew.push_back(id);
        }
    }
    log(EventKind::Grudge, std::format("{} has set out after {}.", lead.displayName(), f.displayName()), { lead.id }, lead.outfit, kNoOutfit, ctx.hold, true);
    return req;
}

}  // namespace gb
