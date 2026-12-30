// What the squads want of the player (docs/DESIGN.md "A-Life: squads that react"): someone runs to him from a fight that
// is still on, others go after the work he took, and what of all that is heard and seen from afar.
//
// What is asked goes through one place (talk_): the game shows it as a box once the speaker is near him and he is calm.
// Rolls are A-Life's own, and none is made in a poll: the world must not depend on how often the game asks.
#include "gb/world.h"

#include "gb/calendar.h"
#include "rules_alife.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <format>

namespace gb {

using json = nlohmann::json;
namespace A = rules::alife;

namespace {

float dist2d(const GraphPoint& a, const GraphPoint& b) { return std::hypot(a.x - b.x, a.y - b.y); }

std::string cap(std::string s) {
    if (!s.empty()) s[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(s[0])));
    return s;
}

std::uint32_t mix(std::uint32_t a, std::uint32_t b) {
    std::uint32_t h = (a + 0x9E3779B9u) * 2654435761u ^ (b + 0x7F4A7C15u) * 2246822519u;
    h ^= h >> 15;
    h *= 3266489917u;
    return h ^ (h >> 13);
}

bool isTown(const GraphSite& s) { return s.kind == "city" || s.kind == "town" || s.kind == "settlement"; }

}  // namespace

// ---- one word at a time ----------------------------------------------------------------------------------------------------

void World::roadTalk(RoadTopic topic, SquadId squad, std::uint32_t about, std::string line, std::string text, std::vector<std::string> buttons) {
    RoadTalk t;
    t.id = nextTalk_++;
    t.topic = topic;
    t.squad = squad;
    t.about = about;
    t.at = now_;
    t.ask = { t.id, squad, std::move(line), std::move(text), std::move(buttons) };
    talk_ = std::move(t);
}

std::optional<RoadAsk> World::roadAsk() {
    if (!talk_ || talk_->given) return std::nullopt;
    talk_->given = true;
    return talk_->ask;
}

std::optional<Messenger> World::messenger() { return std::exchange(messenger_, std::nullopt); }

void World::roadsPoll(const AlifeContext& ctx) {
    if (talk_ && now_ - talk_->at > 3) talk_.reset();  // the game never got to it
    tagPoll(ctx);
    callsPoll(ctx);
    if (talk_ || !ctx.calm || !ctx.outdoors) return;
    for (const auto& l : ctx.live) {
        if (!l.valid || !l.seen || dist2d({ l.x, l.y, l.z }, { ctx.x, ctx.y, ctx.z }) > A::kHail) continue;
        Squad* s = squadMut(l.squad);
        if (!s || s->battle || s->members.empty()) continue;
        if (Rival* r = rivalOf(s->id); r && (!r->met || (r->state == 3 && !r->sawProof))) return rivalMet(*s);
    }
}

RoadAnswer World::roadAnswer(std::uint32_t id, int choice) {
    RoadAnswer out;
    if (!talk_ || talk_->id != id) return out;
    const RoadTalk t = *std::exchange(talk_, std::nullopt);
    switch (t.topic) {
    case RoadTopic::Squad:
    case RoadTopic::Trader: return squadTalkAnswer(t, choice);
    case RoadTopic::Help: {
        SquadBattle* f = alifeBattleOf(t.about);
        if (!f || f->met) {
            out.line = "It's over. They're all... it's over.";
            return out;
        }
        if (choice != 0) {
            out.line = choice < 0 ? "" : "Then they're dead. All of them.";
            return out;
        }
        f->promised = true;
        const double now = std::max(static_cast<double>(now_), alifePlayer_.hours);
        f->next = std::max(f->next, now + A::kCallHours);
        const std::string place = squadPlace(f->world, f->p);
        for (const SquadId q : { f->a, f->b })
            if (const Squad* s = squad(q)) {
                squadHeard(*s, SquadSource::Traveller, 0, true, true, "a survivor");
            }
        out.line = "Hurry! They can't hold much longer!";
        out.notice = std::format("The fight is {}. It is on your squad map.", place);
        log(EventKind::PlayerDeed, std::format("Someone ran to you for help: {} were fighting {} {}. You said you would come.", f->forA ? f->aName : f->bName,
                                              f->forA ? f->bName : f->aName, place), {}, kNoOutfit, kNoOutfit,
            data_.alife.graphs[f->world].holdOf(data_.alife.graphs[f->world].nearest(f->p.x, f->p.y)), true);
        return out;
    }
    case RoadTopic::Rival: {
        Rival* r = rivalOf(t.squad);
        Squad* s = squadMut(t.squad);
        PlayerJob* j = r ? playerJobMut(r->job) : nullptr;
        if (!r || !s || !j) return out;
        if (choice == 0) {
            r->shared = true;
            r->pay = j->reward;
            j->reward = std::max(1, static_cast<int>(static_cast<float>(j->reward) * A::kRivalShare));
            out.line = "Fair enough. More blades, less blood. We'll see you there.";
            out.notice = std::format("You share the work with {}. Your part of the pay is {} septims.", r->name, j->reward);
            log(EventKind::PlayerDeed, std::format("You agreed with {} to do the {} together and share the pay.", r->name, data_.jobs.type(j->type)->name), {}, j->employer, kNoOutfit, j->hold, true);
        } else if (choice == 1) {
            const float odds = std::min(A::kRivalScareMax, A::kRivalScare + A::kRivalScarePerLevel * static_cast<float>(profile_.level));
            if (alifeRng_.chance(odds)) {
                out.line = "No job is worth dying for. It's yours.";
                out.notice = std::format("{} give it up.", cap(r->name));
                std::erase_if(rivals_, [&](const Rival& x) { return x.squad == t.squad; });
                rivalGoal(*s);
            } else {
                out.line = "You don't scare us. May the best one win.";
            }
        } else if (choice > 1) {
            out.line = "And to you. You'll need it.";
        }
        return out;
    }
    case RoadTopic::RivalProof: {
        Rival* r = rivalOf(t.squad);
        Squad* s = squadMut(t.squad);
        PlayerJob* j = r ? playerJobMut(r->job) : nullptr;
        if (!r || !s || !j) return out;
        const int price = std::max(10, static_cast<int>(static_cast<float>(j->reward) * A::kRivalPrice));
        const auto handOver = [&] {
            const std::string who = r->name;
            std::erase_if(rivals_, [&](const Rival& x) { return x.squad == t.squad; });
            rivalGoal(*s);
            playerObjectiveDone(*j);
            return who;
        };
        if (choice == 0) {
            if (alifePlayer_.gold < price) {
                out.line = "Come back when you have the coin.";
                r->sawProof = false;
                return out;
            }
            out.gold = -price;
            out.line = "Pleasure doing business. Tell them you did it alone, for all I care.";
            const std::string who = handOver();
            log(EventKind::PlayerDeed, std::format("You bought the proof from {} for {} septims.", who, price), {}, kNoOutfit, kNoOutfit, j->hold, true);
        } else if (choice == 1) {
            const float odds = std::min(A::kRivalScareMax, A::kRivalScare + A::kRivalScarePerLevel * static_cast<float>(profile_.level)) * 0.7f;
            if (alifeRng_.chance(odds)) {
                out.line = "Take it, then. Take it and go.";
                const std::string who = handOver();
                log(EventKind::PlayerDeed, std::format("You made {} hand over the proof of their work.", who), {}, kNoOutfit, kNoOutfit, j->hold, true);
            } else {
                out.line = "You want it? Come and take it!";
                out.fights = t.squad;
            }
        } else if (choice > 1) {
            out.line = "Better luck next time.";
        }
        return out;
    }
    }
    return out;
}

// ---- calls for help ----------------------------------------------------------------------------------------------------------

// A fight somewhere off that someone could run from: his own side or honest folk in it, and the player within reach.
void World::callsPoll(const AlifeContext& ctx) {
    if (!settings_.alife.helpCalls || !settings_.alife.midFight || !ctx.outdoors || !ctx.calm || talk_ || messenger_ || now_ - lastCall_ < A::kCallQuiet) return;
    const int wi = data_.alife.graphIndex(ctx.world);
    if (wi < 0) return;
    const GraphPoint me{ ctx.x, ctx.y, ctx.z };
    for (auto& f : battles_) {
        if (f.world != wi || f.met || f.asked || f.round >= A::kRounds + f.extra) continue;
        if (std::ranges::find(callLooked_, f.id) != callLooked_.end()) continue;
        const float d = dist2d(f.p, me);
        if (d < A::kCallMin || d > A::kCallMax) continue;
        const Squad *a = squad(f.a), *b = squad(f.b);
        if (!a || !b || a->members.empty() || b->members.empty() || !squadPeople(*a) || (!squadPeople(*b) && data_.alife.kind(b->kind)->role == SquadRole::Dragons)) {
            callLooked_.push_back(f.id);
            continue;
        }
        const auto weigh = [&](const Squad& s) {  // 2: his own side; 1: honest folk he has nothing against; 0: nobody of his
            if (!squadPeople(s)) return 0;
            const std::string side = squadSide(s);
            if (side == "friend") return 2;
            const SquadRole r = data_.alife.kind(s.kind)->role;
            return side == "neutral" && (r == SquadRole::Travellers || r == SquadRole::Patrol) ? 1 : 0;
        };
        const int wa = weigh(*a), wb = weigh(*b);
        callLooked_.push_back(f.id);
        if (callLooked_.size() > 64) callLooked_.erase(callLooked_.begin());
        if (wa == wb || static_cast<int>(mix(f.id, 0x63616C6Cu) % 100) >= A::kCallOdds) continue;
        f.asked = true;
        f.forA = wa > wb;
        f.next = std::max(f.next, ctx.hours + A::kCallWaits);
        lastCall_ = now_;
        const Squad &ours = f.forA ? *a : *b, &foe = f.forA ? *b : *a;
        const std::string us = f.forA ? f.aName : f.bName, them = f.forA ? f.bName : f.aName, place = squadPlace(f.world, f.p);
        Messenger m;
        m.id = f.id;
        const auto bases = alifeBases(ours);
        if (!bases.empty()) m.base = bases[mix(f.id, 3) % bases.size()];
        if (const Outfit* o = outfit(ours.outfit)) m.outfitKey = o->key;
        m.from = f.p;
        m.line = "Help! Please, you have to help us!";
        messenger_ = std::move(m);
        const bool beasts = !squadPeople(foe);
        roadTalk(RoadTopic::Help, 0, f.id, beasts ? std::format("It's {}! They're tearing us apart!", them) : std::format("{} have fallen on us! They're still fighting!", cap(them)),
                 std::format("A wounded man has run to find help. {} {} fighting {} {}, and cannot hold out much longer. Will you go?", cap(us), us.starts_with("a ") ? "is" : "are", them, place),
                 { "I'll come", "Not my fight" });
        return;
    }
}

// How the fight he promised to come to ended.
void World::callOver(const SquadBattle& f, bool lives) {
    const std::string us = f.forA ? f.aName : f.bName, them = f.forA ? f.bName : f.aName, place = squadPlace(f.world, f.p);
    const Squad* ours = squad(f.forA ? f.a : f.b);
    const Squad* foe = squad(f.forA ? f.b : f.a);
    const OutfitId mine = ours ? ours->outfit : kNoOutfit, theirs = foe ? foe->outfit : kNoOutfit;
    const WorldGraph& g = data_.alife.graphs[f.world];
    const std::string hold = g.holdOf(g.nearest(f.p.x, f.p.y));
    if (f.met) {
        if (!lives) {
            log(EventKind::PlayerDeed, std::format("You came when {} called for help {}, but not one of them was left alive.", us, place), {}, mine, theirs, hold, true);
            return;
        }
        if (mine != kNoOutfit) raidStandingMove(mine, kNoOutfit, A::kCallFavour, 0, std::format("came to their help {}", place));
        AlignContext ac;
        ac.hold = hold;
        ac.witnesses = 2;
        alignmentDeed("kindness", ac);
        const int gold = alifeRng_.range(A::kCallGoldMin, A::kCallGoldMax);
        payouts_.push_back({ 0, gold, {}, std::format("{} thank you for coming, and press {} septims on you.", cap(us), gold) });
        log(EventKind::PlayerDeed, std::format("You came when {} called for help {}, and they lived because of it.", us, place), {}, mine, theirs, hold, true);
        return;
    }
    if (mine != kNoOutfit) standingLoss(mine, A::kCallNoShow, "promised to help and never came");
    raidNews_.push_back(std::format("You never came. The fight {} is over.", place));
    log(EventKind::PlayerDeed, lives ? std::format("You promised {} your help {} and never came. They got through it without you.", us, place)
                                     : std::format("You promised {} your help {} and never came. None of them lived.", us, place),
        {}, mine, theirs, hold, true);
}

// ---- rivals after the same work ------------------------------------------------------------------------------------------------

PlayerJob* World::playerJobMut(JobId id) {
    for (auto& j : playerJobs_)
        if (j.id == id && j.state == JobState::Active) return &j;
    return nullptr;
}

World::Rival* World::rivalOf(SquadId squad) {
    for (auto& r : rivals_)
        if (r.squad == squad) return &r;
    return nullptr;
}

const World::Rival* World::rivalFor(JobId job) const {
    for (const auto& r : rivals_)
        if (r.job == job) return &r;
    return nullptr;
}

// Work somebody else could do, and where: a pack in the wilds, a bandit camp, a man with a price on him.
bool World::rivalSpot(const PlayerJob& j, int& world, std::uint32_t& node, int& site) const {
    const JobType* t = data_.jobs.type(j.type);
    site = -1;
    if (!t || j.state != JobState::Active || j.stage != 0 || j.kidnap || j.plea || j.raid || j.type.starts_with("plea_") || lostFor(j.id)) return false;
    if (t->objective == JobObjective::Hunt && j.pack > 0) {
        world = data_.alife.graphIndex(j.world);
        if (world < 0) return false;
        node = data_.alife.graphs[static_cast<std::size_t>(world)].nearest(j.x, j.y, 12000.0f);
        return node != kNoNode;
    }
    for (std::size_t wi = 0; wi < data_.alife.graphs.size(); ++wi) {
        const WorldGraph& g = data_.alife.graphs[wi];
        if (t->objective == JobObjective::Clear && !j.location.empty()) {
            const auto it = g.siteOf.find(j.location);
            if (it == g.siteOf.end()) continue;
            const GraphSite& st = g.sites[static_cast<std::size_t>(it->second)];
            if (st.location != j.location || st.kind != "bandit_camp") return false;
            world = static_cast<int>(wi);
            site = it->second;
            node = st.node;
            return true;
        }
        if (t->objective == JobObjective::Kill && t->plan == JobPlan::None && j.targetPerson != kNoPerson) {
            const Person* p = person(j.targetPerson);
            if (!p || !p->active() || p->nemesis || p->tier == Tier::Leader || untouchable(*p) || shieldedFromSim(*p)) return false;
            for (std::size_t i = 0; i < g.sites.size(); ++i)
                if (isTown(g.sites[i]) && g.sites[i].hold == j.hold) {
                    world = static_cast<int>(wi);
                    site = static_cast<int>(i);
                    node = g.sites[i].node;
                    return true;
                }
        }
    }
    return false;
}

void World::rivalsDaily() {
    if (!settings_.alife.rivals || !rivals_.empty()) return;
    std::vector<const PlayerJob*> work;
    int world = -1, site = -1;
    std::uint32_t node = kNoNode;
    for (const auto& j : playerJobs_)
        if (j.state == JobState::Active && now_ - j.offered >= A::kRivalAfter && (!j.deadline || j.deadline - now_ >= A::kRivalLeft) && rivalSpot(j, world, node, site)) work.push_back(&j);
    if (work.empty() || !alifeRng_.chance(A::kRivalChance)) return;
    const PlayerJob& j = *work[static_cast<std::size_t>(alifeRng_.range(0, static_cast<int>(work.size()) - 1))];
    if (!rivalSpot(j, world, node, site)) return;
    const WorldGraph& g = data_.alife.graphs[static_cast<std::size_t>(world)];
    const SquadKind* k = nullptr;
    for (const auto& kk : data_.alife.kinds)
        if (kk.role == SquadRole::Hunters && std::ranges::find(kk.worlds, g.key) != kk.worlds.end()) k = &kk;
    if (!k) return;
    // Out of a town some way off (the nearest beyond that; the farthest when all are near).
    int town = -1;
    float best = 0;
    for (std::size_t i = 0; i < g.sites.size(); ++i) {
        if (!isTown(g.sites[i])) continue;
        const float d = dist2d(g.nodes[g.sites[i].node].p, g.nodes[node].p);
        const bool far = d >= A::kRivalFar, had = town >= 0 && best >= A::kRivalFar;
        if (town < 0 || (far && (!had || d < best)) || (!far && !had && d > best)) town = static_cast<int>(i), best = d;
    }
    if (town < 0) return;
    Squad* s = alifeSpawn(*k, static_cast<std::uint8_t>(world), town, kNoNode, kNoOutfit, 0);
    if (!s) return;
    Rival r;
    r.job = j.id;
    r.squad = s->id;
    r.town = town;
    r.due = now_ + alifeRng_.range(A::kRivalAskMin, A::kRivalAskMax);
    const std::string lead = s->members.front().name;
    r.name = lead.empty() ? std::string("a band of hunters") : lead + "'s hunters";
    rivals_.push_back(std::move(r));
    rivalGoal(*s);
}

// What a band of them does next: about in town, to the spot, back with the proof; home when there is nothing in it any more.
void World::rivalGoal(Squad& s) {
    const Rival* r = rivalOf(s.id);
    const PlayerJob* j = r ? playerJobMut(r->job) : nullptr;
    int world = -1, site = -1;
    std::uint32_t node = kNoNode;
    if (!r || !j) {
        alifeSetGoal(s, SquadGoal::Return);
        return;
    }
    if (r->state == 0) {
        alifeSetGoal(s, SquadGoal::Hold, -1, kNoNode, static_cast<int>(std::max<std::int64_t>(1, r->due - now_)));
    } else if (r->state == 3) {
        alifeSetGoal(s, SquadGoal::Travel, r->town);
    } else if (rivalSpot(*j, world, node, site)) {
        if (dist2d(squadPos(s), data_.alife.graphs[s.world].nodes[node].p) < 4000.0f) alifeSetGoal(s, SquadGoal::Hold, -1, kNoNode, 2);
        else alifeSetGoal(s, SquadGoal::Travel, site, node);
    } else {
        alifeSetGoal(s, SquadGoal::Return);
    }
}

void World::rivalArrive(Squad& s) {
    Rival* r = rivalOf(s.id);
    PlayerJob* j = r ? playerJobMut(r->job) : nullptr;
    if (!r || !j) {  // home, with nothing
        if (s.goal == SquadGoal::Return) s.members.clear();
        else alifeSetGoal(s, SquadGoal::Return);
        return;
    }
    if (r->state == 1 && s.goal == SquadGoal::Travel) {
        r->state = 2;
        r->due = now_ + (r->shared ? A::kRivalWaits : alifeRng_.range(A::kRivalWorkMin, A::kRivalWorkMax));
        rivalGoal(s);
    } else if (r->state == 3 && s.goal == SquadGoal::Travel) {  // paid
        const JobType* t = data_.jobs.type(j->type);
        const std::string who = r->name;
        if (r->shared) {
            const int pay = static_cast<int>(static_cast<float>(r->pay) * A::kRivalAlone);
            j->state = JobState::Done;
            payouts_.push_back({ j->id, pay, {}, std::format("{} did the {} without you. They leave you {} septims.", cap(who), t->name, pay) });
            log(EventKind::PlayerDeed, std::format("{} finished the {} for {} without you, and left you your part.", cap(who), t->name, jobBoss(*j)), {}, j->employer, kNoOutfit, j->hold, true);
        } else {
            j->state = JobState::Expired;
            payouts_.push_back({ j->id, 0, {}, std::format("{} finished the {} for {} before you did, and took the pay.", cap(who), t->name, jobBoss(*j)), 0 });
            log(EventKind::PlayerDeed, std::format("{} got to it first: the {} for {} is done, and they were paid for it.", cap(who), t->name, jobBoss(*j)), {}, j->employer, kNoOutfit, j->hold, true);
        }
        std::erase_if(rivals_, [&](const Rival& x) { return x.squad == s.id; });
        s.members.clear();
    } else {
        rivalGoal(s);
    }
}

void World::rivalsHourly() {
    for (std::size_t i = 0; i < rivals_.size();) {
        Rival& r = rivals_[i];
        Squad* s = squadMut(r.squad);
        PlayerJob* j = playerJobMut(r.job);
        if (!s || s->members.empty() || !j) {
            if (j && r.state == 3) {  // the work is done and nobody left to say so
                j->state = JobState::Expired;
                log(EventKind::PlayerDeed, std::format("Someone else did the {} for {}, and died on the road before they were paid. There is nothing left for you to do.", data_.jobs.type(j->type)->name, jobBoss(*j)), {},
                    j->employer, kNoOutfit, j->hold, true);
            }
            const SquadId id = r.squad;
            rivals_.erase(rivals_.begin() + static_cast<std::ptrdiff_t>(i));
            if (Squad* left = squadMut(id); left && !left->members.empty() && !left->battle) rivalGoal(*left);
            continue;
        }
        ++i;
        if (r.state == 0 && now_ >= r.due) {
            r.state = 1;
            if (!s->battle) rivalGoal(*s);
            continue;
        }
        if (r.state != 2 || now_ < r.due || s->online || s->battle) continue;
        int world = -1, site = -1;
        std::uint32_t node = kNoNode;
        if (!rivalSpot(*j, world, node, site)) continue;
        const WorldGraph& g = data_.alife.graphs[static_cast<std::size_t>(world)];
        const GraphPoint at = g.nodes[node].p;
        if (alifeHavePlayer_ && data_.alife.graphIndex(alifePlayer_.world) == world && dist2d(at, { alifePlayer_.x, alifePlayer_.y, 0 }) < A::kRivalNear) continue;  // he is there: it is his to see
        const JobType* t = data_.jobs.type(j->type);
        if (!alifeRng_.chance(A::kRivalWins)) {  // beaten off
            const int lost = std::min(alifeRng_.range(1, 2), static_cast<int>(s->members.size()));
            for (int n = 0; n < lost; ++n) s->members.pop_back();
            alifeNotable(std::format("{} went after the same work as you and came back beaten, {} short.", cap(r.name), lost == 1 ? "one man" : "two men"), kNoOutfit, j->hold);
            const SquadId id = r.squad;
            rivals_.erase(rivals_.begin() + static_cast<std::ptrdiff_t>(--i));
            if (Squad* left = squadMut(id); left && !left->members.empty()) rivalGoal(*left);
            continue;
        }
        r.state = 3;
        if (t->objective == JobObjective::Hunt) {
            j->packLeft = 0;  // no beasts left there
        } else if (t->objective == JobObjective::Clear && site >= 0) {
            SiteHold& sh = siteHolds_[{ static_cast<std::uint8_t>(world), site }];
            if (Squad* gar = sh.squad ? squadMut(sh.squad) : nullptr; gar && !gar->online) gar->members.clear();
            const bool shown = sh.taken;
            sh.squad = 0;
            sh.taken = false;
            sh.emptyUntil = now_ + std::int64_t{ alifeRng_.range(A::kEmptyDaysMin, A::kEmptyDaysMax) } * kHoursPerDay;
            if (!shown) sh.byGuards = settings_.alife.aftermath, sh.settled = false;  // the game's own lie dead there when he comes
        } else if (t->objective == JobObjective::Kill) {
            recordDeath(j->targetPerson, false, j->hold);  // jobsOnDeath leaves the job to them
        }
        rivalGoal(*s);
    }
}

// Their last man is dead: with the proof on him, it is the player's if he did it.
void World::rivalFell(const Squad& s, bool byPlayer) {
    Rival* r = rivalOf(s.id);
    if (!r) return;
    PlayerJob* j = playerJobMut(r->job);
    if (!byPlayer || !j) return;  // rivalsHourly sees to the rest
    const Rival gone = *r;
    std::erase_if(rivals_, [&](const Rival& x) { return x.squad == s.id; });
    if (gone.state == 3) {
        raidNews_.push_back(std::format("You take the proof of the {} off {}.", data_.jobs.type(j->type)->name, gone.name));
        log(EventKind::PlayerDeed, std::format("You killed {} for the proof of work you had been hired for.", gone.name), {}, kNoOutfit, kNoOutfit, j->hold, true);
        playerObjectiveDone(*j);
    } else {
        log(EventKind::PlayerDeed, std::format("You killed {}, who were after the same work as you.", gone.name), {}, kNoOutfit, kNoOutfit, j->hold, true);
    }
}

void World::rivalMet(Squad& s) {
    Rival* r = rivalOf(s.id);
    const PlayerJob* j = r ? playerJobMut(r->job) : nullptr;
    if (!r || !j) return;
    const JobType* t = data_.jobs.type(j->type);
    r->known = r->met = true;
    if (r->state == 3) {
        r->sawProof = true;
        if (r->shared) return;
        const int price = std::max(10, static_cast<int>(static_cast<float>(j->reward) * A::kRivalPrice));
        roadTalk(RoadTopic::RivalProof, s.id, j->id, "Too late, friend. It's done, and we've got the proof.",
                 std::format("{} have already done the {} for {} and are on their way to be paid.", cap(r->name), t->name, jobBoss(*j)),
                 { std::format("Buy the proof ({} gold)", price), "Hand it over", "Let them go" });
        return;
    }
    roadTalk(RoadTopic::Rival, s.id, j->id, "You're after the same job as us, aren't you?",
             std::format("{} are after the same work: the {} for {}.", cap(r->name), t->name, jobBoss(*j)),
             { "Do it together, share the pay", "This job is mine", "Good luck" });
}

// ---- from afar ------------------------------------------------------------------------------------------------------------------

std::optional<FarSign> World::farSign() const {
    const auto& ctx = alifePlayer_;
    const int wi = alifeOn() && settings_.alife.farSigns && alifeHavePlayer_ && ctx.outdoors ? data_.alife.graphIndex(ctx.world) : -1;
    if (wi < 0) return std::nullopt;
    std::optional<FarSign> best;
    for (const auto& f : battles_) {
        if (f.world != wi || f.met) continue;
        const float d = dist2d(f.p, { ctx.x, ctx.y, ctx.z });
        if (d < A::kHeardMin || d > A::kHeardMax || (best && best->distance <= d)) continue;
        const Squad *a = squad(f.a), *b = squad(f.b);
        const SquadKind *ka = a ? data_.alife.kind(a->kind) : nullptr, *kb = b ? data_.alife.kind(b->kind) : nullptr;
        if (!ka || !kb) continue;
        const bool dragon = ka->role == SquadRole::Dragons || kb->role == SquadRole::Dragons;
        best = FarSign{ f.id, dragon ? "dragon" : ka->beast || kb->beast ? "beasts" : "men", f.p, d };
    }
    return best;
}

void World::smokeAt(const std::string& location, int hours) {
    if (!data_.alife.loaded || location.empty() || historyMode_) return;
    for (std::size_t wi = 0; wi < data_.alife.graphs.size(); ++wi) {
        const WorldGraph& g = data_.alife.graphs[wi];
        const auto it = g.siteOf.find(location);
        if (it == g.siteOf.end() || g.sites[static_cast<std::size_t>(it->second)].location != location) continue;
        Smoke s;
        s.id = mix(static_cast<std::uint32_t>(it->second), static_cast<std::uint32_t>(now_)) | 1u;
        s.world = static_cast<std::uint8_t>(wi);
        s.p = g.nodes[g.sites[static_cast<std::size_t>(it->second)].node].p;
        s.until = now_ + hours;
        smokes_.push_back(s);
        return;
    }
}

std::vector<SmokeView> World::smokes() const {
    std::vector<SmokeView> out;
    const auto& ctx = alifePlayer_;
    const int wi = alifeOn() && settings_.alife.farSigns && alifeHavePlayer_ && ctx.outdoors ? data_.alife.graphIndex(ctx.world) : -1;
    for (const auto& s : smokes_)
        if (s.world == wi && s.until > now_ && dist2d(s.p, { ctx.x, ctx.y, ctx.z }) < A::kHeardMax) out.push_back({ s.id, s.p });
    return out;
}

// ---- saves ------------------------------------------------------------------------------------------------------------------------

void World::squadMeetToJson(json& a) const {
    if (lastCall_ > 0) a["lastCall"] = lastCall_;
    a["nextTalk"] = nextTalk_;
    for (const auto& r : rivals_)
        a["rivals"].push_back({ { "job", r.job }, { "squad", r.squad }, { "n", r.name }, { "st", r.state }, { "due", r.due }, { "town", r.town }, { "pay", r.pay },
                                { "f", (r.shared ? 1 : 0) | (r.known ? 2 : 0) | (r.met ? 4 : 0) | (r.sawProof ? 8 : 0) } });
    squadLifeToJson(a);
    for (const auto& s : smokes_)
        a["smokes"].push_back({ s.id, data_.alife.graphs[s.world].key, s.p.x, s.p.y, s.p.z, s.until });
}

void World::squadMeetFromJson(const json& a) {
    lastCall_ = a.value("lastCall", std::int64_t{ -100000 });
    nextTalk_ = a.value("nextTalk", 1u);
    squadLifeFromJson(a);
    for (const auto& j : a.value("rivals", json::array())) {
        Rival r;
        r.job = j.value("job", 0u);
        r.squad = j.value("squad", 0u);
        r.name = j.value("n", "");
        r.state = j.value("st", 0);
        r.due = j.value("due", std::int64_t{ 0 });
        r.town = j.value("town", -1);
        r.pay = j.value("pay", 0);
        const int f = j.value("f", 0);
        r.shared = f & 1, r.known = f & 2, r.met = f & 4, r.sawProof = f & 8;
        const Squad* s = squad(r.squad);
        if (!s || r.town >= static_cast<int>(data_.alife.graphs[s->world].sites.size())) continue;
        rivals_.push_back(std::move(r));
    }
    for (const auto& j : a.value("smokes", json::array())) {
        const int wi = data_.alife.graphIndex(j.at(1).get<std::string>());
        if (wi >= 0) smokes_.push_back({ j.at(0).get<std::uint32_t>(), static_cast<std::uint8_t>(wi), { j.at(2).get<float>(), j.at(3).get<float>(), j.at(4).get<float>() }, j.at(5).get<std::int64_t>() });
    }
}

}  // namespace gb
