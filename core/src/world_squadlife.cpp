// Living among the squads (docs/DESIGN.md "A-Life: living among them"): walking with one, work from one, what they go out
// to gather, a trader in a camp they took, and men of the player's own.
// Rolls are A-Life's own; none in a poll. What must not depend on how often the game asks goes by a hash.
#include "gb/world.h"

#include "gb/calendar.h"
#include "rules_alife.h"
#include "rules_jobs.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <format>
#include <map>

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
bool isRuin(const GraphSite& s) { return s.kind == "ruin" || s.kind == "crypt"; }

std::string listed(const std::vector<std::string>& v) {
    std::string out;
    for (std::size_t i = 0; i < v.size(); ++i) out += (i == 0 ? "" : i + 1 == v.size() ? " and " : ", ") + v[i];
    return out;
}

}  // namespace

// ---- a word with a squad ------------------------------------------------------------------------------------------------

float World::squadRoad(const Squad& s) const {
    const WorldGraph& g = data_.alife.graphs[s.world];
    GraphPoint at = squadPos(s);
    float d = 0;
    for (const std::uint32_t n : s.path) d += dist2d(at, g.nodes[n].p), at = g.nodes[n].p;
    return d;
}

std::string World::squadBound(const Squad& s) const {
    const WorldGraph& g = data_.alife.graphs[s.world];
    if (s.target >= 0 && !g.sites[static_cast<std::size_t>(s.target)].name.empty()) return g.sites[static_cast<std::size_t>(s.target)].name;
    return s.path.empty() ? squadPlace(s.world, squadPos(s)) : "a spot " + squadPlace(s.world, g.nodes[s.path.back()].p);
}

void World::squadTalk(Squad& s) {
    const SquadKind* k = data_.alife.kind(s.kind);
    if (!k || (talk_ && !talk_->given) || !squadPeople(s) || s.battle || s.members.empty() || rivalOf(s.id)) return;
    const std::string who = squadName(s);
    if (k->role == SquadRole::Traders) {
        if (!alifeAtHome(s)) return;
        roadTalk(RoadTopic::Trader, s.id, 0, "Have a look. Out here you won't find better.", std::format("A trader has set up at {}.", squadPlace(s.world, squadPos(s))), { "Show me your wares", "Not now" });
        return;
    }
    if (squadSide(s) == "foe" && !(command_ && command_->squad == s.id)) return;
    std::vector<std::pair<RoadAct, std::string>> acts;
    std::vector<std::string> buttons;
    const auto add = [&](RoadAct a, std::string text, std::string what = {}) {
        acts.emplace_back(a, std::move(what));
        buttons.push_back(std::move(text));
    };
    std::string line = "Well met.", text = std::format("{}. {} of them, {}.", cap(who), s.members.size(), squadDoing(s));
    if (command_ && command_->squad == s.id) {
        line = "Say the word.";
        text = std::format("Your men, {} of them, {}.", s.members.size(), squadDoing(s));
        if (command_->task != SquadTask::Follow) add(RoadAct::Follow, "Come with me");
        else add(RoadAct::Patrol, "Patrol the roads");
    } else if (tag_ && tag_->squad == s.id) {
        line = "Still with us?";
        text = std::format("You are walking with {} to {}.", who, squadBound(s));
        add(RoadAct::Part, "I'll go my own way");
    } else {
        const bool moving = !s.path.empty() && s.goal != SquadGoal::Help && s.goal != SquadGoal::Hunt;
        const float road = moving ? squadRoad(s) : 0;
        if (settings_.alife.tagAlong && !tag_ && road > A::kTagRoad) {
            add(RoadAct::Walk, std::format("I'll walk with you to {}", squadBound(s)));
            if (k->role == SquadRole::Travellers && road > A::kEscortRoad) {
                const int pay = A::kEscortPay + static_cast<int>(road / A::kEscortPer);
                add(RoadAct::Escort, std::format("I'll see you there safely, for {} gold", pay), std::to_string(pay));
            }
        }
        if (settings_.alife.squadWork && !squadHasWork(s.id)) {
            const std::uint32_t h = mix(s.id, static_cast<std::uint32_t>(now_ / kHoursPerDay)) % 4;  // what they need done differs by the day, and may be nothing
            if (h == 0 && workLost(s)) add(RoadAct::Lost, "Is anyone missing?");
            else if (h < 3 && workCamp(s) >= 0) add(RoadAct::Camp, "Any work for me?");
        }
        if (settings_.alife.gathering) {
            const auto goods = squadGoods(s);
            for (std::size_t i = 0; i < goods.size() && i < 2; ++i)
                add(RoadAct::Buy, std::format("Buy {} ({} gold)", goodsText(goods[i].form, goods[i].count), static_cast<int>(static_cast<float>(goods[i].count * goods[i].value) * A::kGoodsPrice)), goods[i].form);
            if (find_ && !find_->known && find_->world == s.world && mix(s.id, find_->id) % 3 == 0) add(RoadAct::News, "Heard anything?");
        }
    }
    if (acts.empty()) return;
    add(RoadAct::Nothing, "Safe travels");
    roadTalk(RoadTopic::Squad, s.id, 0, std::move(line), std::move(text), std::move(buttons));
    talk_->acts = std::move(acts);
}

RoadAnswer World::squadTalkAnswer(const RoadTalk& t, int choice) {
    RoadAnswer out;
    Squad* s = squadMut(t.squad);
    if (!s || s->members.empty() || choice < 0) return out;
    if (t.topic == RoadTopic::Trader) {
        out.trade = choice == 0;
        return out;
    }
    if (static_cast<std::size_t>(choice) >= t.acts.size()) return out;
    const auto& [act, what] = t.acts[static_cast<std::size_t>(choice)];
    const std::string who = squadName(*s);
    switch (act) {
    case RoadAct::Follow: out.line = "Lead on."; squadOrder(SquadTask::Follow, {}); break;
    case RoadAct::Patrol: out.line = "We'll keep the roads."; squadOrder(SquadTask::Patrol, {}); break;
    case RoadAct::Part: out.line = "Safe roads to you."; tagOver(s, TagEnd::Left); break;
    case RoadAct::Walk:
    case RoadAct::Escort: {
        if (s->path.empty()) break;
        tag_ = Tag{ .squad = s->id, .name = who, .to = squadBound(*s), .since = now_, .seen = alifePlayer_.hours, .loot = s->loot, .size = static_cast<int>(s->members.size()),
                    .pay = act == RoadAct::Escort ? std::atoi(what.c_str()) : 0 };
        out.line = act == RoadAct::Escort ? "Done. Half of us have never held a sword, so stay close." : "Another blade is welcome. Keep up.";
        out.notice = std::format("You walk with {} to {}. Stay near them.", who, tag_->to);
        break;
    }
    case RoadAct::Camp:
    case RoadAct::Lost: {
        const JobId id = act == RoadAct::Camp ? squadClearJob(*s) : squadLostJob(t.squad);
        const PlayerJob* j = playerJobMut(id);
        if (!j) {
            out.line = "No. Not any more.";
            break;
        }
        out.line = act == RoadAct::Camp ? "There is a camp we'd sooner see empty." : "One of ours never came back. Find him.";
        out.notice = std::format("New work: {}, for {} septims.", jobText(*j), j->reward);
        break;
    }
    case RoadAct::Buy: {
        int count = 0, value = 0;
        for (const auto& m : s->members)
            for (const auto& it : m.items)
                if (it.loot && it.form == what) count += it.count, value = std::max(value, it.value);
        const int price = static_cast<int>(static_cast<float>(count * value) * A::kGoodsPrice);
        if (!count) break;
        if (alifePlayer_.gold < price) {
            out.line = "Not for that, friend.";
            break;
        }
        for (auto& m : s->members) std::erase_if(m.items, [&](const SquadItem& it) { return it.loot && it.form == what; });
        s->members.front().gold += price;
        squadWorth(*s);
        if (tag_ && tag_->squad == s->id) tag_->loot = std::min(tag_->loot, s->loot);
        out.gold = -price;
        out.gives.emplace_back(what, count);
        out.line = "Yours. It spares my back.";
        break;
    }
    case RoadAct::News:
        if (find_) {
            find_->known = true;
            out.line = std::format("They say there's {} at {}. We won't be the only ones who heard.", find_->name, findPlace());
            out.notice = std::format("{} is marked on your squad map.", cap(findPlace()));
        }
        break;
    default: break;
    }
    return out;
}

// ---- walking with one --------------------------------------------------------------------------------------------------

void World::tagPoll(const AlifeContext& ctx) {
    if (!tag_) return;
    Squad* s = squadMut(tag_->squad);
    if (!s || s->members.empty()) return tagOver(nullptr, TagEnd::Dead);
    GraphPoint at = squadPos(*s);
    for (const auto& l : ctx.live)
        if (l.squad == s->id && l.valid) at = { l.x, l.y, l.z };
    if (ctx.outdoors && data_.alife.graphIndex(ctx.world) == s->world && dist2d(at, { ctx.x, ctx.y, ctx.z }) < A::kTagNear) tag_->seen = ctx.hours;
    else if (ctx.hours - tag_->seen > A::kTagApart) return tagOver(s, TagEnd::Apart);
    if (s->path.empty() && s->arrived && !s->battle) tagOver(s, TagEnd::There);
}

void World::tagOver(Squad* s, TagEnd end) {
    if (!tag_) return;
    const Tag t = *std::exchange(tag_, std::nullopt);
    const std::string hold = s ? data_.alife.graphs[s->world].holdOf(s->at) : std::string{};
    if (end == TagEnd::Dead) {
        raidNews_.push_back(std::format("None of {} are left.", t.name));
        log(EventKind::PlayerDeed, std::format("You walked with {}, and not one of them lived to see {}.", t.name, t.to), {}, kNoOutfit, kNoOutfit, hold, true);
        return;
    }
    if (end == TagEnd::Apart) {
        raidNews_.push_back(std::format("{} went on without you.", cap(t.name)));
        return;
    }
    const int men = static_cast<int>(s->members.size());
    const int share = static_cast<int>(static_cast<float>(std::max(0, s->loot - t.loot)) * A::kSellShare / static_cast<float>(men + 1));
    const bool there = end == TagEnd::There;
    const bool safe = there && t.pay > 0 && men * 2 >= t.size;
    const int gold = share + (safe ? t.pay : 0);
    if (gold > 0) payouts_.push_back({ 0, gold, {}, safe ? std::format("{} reached {}, and pay you {} septims.", cap(t.name), t.to, gold) : std::format("{} give you your share: {} septims.", cap(t.name), gold) });
    else if (there) raidNews_.push_back(t.pay > 0 ? std::format("{} reached {}, but too few of them to thank you.", cap(t.name), t.to) : std::format("{} have reached {}.", cap(t.name), t.to));
    if (!there) return;
    if (s->outfit != kNoOutfit) raidStandingMove(s->outfit, kNoOutfit, A::kTagFavour, 0, std::format("walked with their men to {}", t.to));
    if (safe) {
        AlignContext ac;
        ac.hold = hold;
        ac.witnesses = 1;
        alignmentDeed("kept_word", ac);
    }
    log(EventKind::PlayerDeed, gold > 0 ? std::format("You walked with {} to {}, and came away with {} septims.", t.name, t.to, gold) : std::format("You walked with {} to {}.", t.name, t.to), {}, s->outfit, kNoOutfit, hold, true);
}

// ---- work from one -------------------------------------------------------------------------------------------------------

bool World::squadHasWork(SquadId id) const {
    return std::ranges::any_of(playerJobs_, [&](const PlayerJob& j) { return j.state == JobState::Active && j.fromSquad == id; });
}

// The bandit camp nearest to them that somebody holds and nobody else is about to clear.
int World::workCamp(const Squad& s) const {
    const WorldGraph& g = data_.alife.graphs[s.world];
    int best = -1;
    float bestD = A::kWorkRange;
    for (const auto& [key, sh] : siteHolds_) {
        if (key.first != s.world || !sh.squad || sh.squad == s.id) continue;
        const GraphSite& st = g.sites[static_cast<std::size_t>(key.second)];
        const Squad* gar = squad(sh.squad);
        if (st.kind != "bandit_camp" || st.location.empty() || !gar || gar->members.empty() || squadSide(*gar) != "foe" || alifeSiteBusy(s.world, key.second)) continue;
        if (std::ranges::any_of(playerJobs_, [&](const PlayerJob& j) { return j.state == JobState::Active && j.location == st.location; })) continue;
        if (const float d = dist2d(g.nodes[st.node].p, squadPos(s)); d < bestD) best = key.second, bestD = d;
    }
    return best;
}

JobId World::squadClearJob(const Squad& s) {
    const int site = workCamp(s);
    if (site < 0 || !data_.jobs.type("clear_camp")) return 0;
    const GraphSite& st = data_.alife.graphs[s.world].sites[static_cast<std::size_t>(site)];
    const Squad* gar = squad(siteHolds_[{ s.world, site }].squad);
    PlayerJob j;
    j.id = nextJobId_++;
    j.type = "clear_camp";
    j.employer = s.outfit;
    j.from = squadName(s);
    j.fromSquad = s.id;
    j.targetOutfit = gar ? gar->outfit : kNoOutfit;
    j.location = st.location;
    j.place = st.name;
    j.hold = st.hold;
    j.reward = A::kWorkPay + A::kWorkPayMan * static_cast<int>(gar ? gar->members.size() : 3);
    j.difficulty = 0.55f;
    j.offered = now_;
    j.deadline = now_ + std::int64_t{ A::kWorkDays } * kHoursPerDay;
    j.presented = true;
    j.state = JobState::Active;
    playerJobs_.push_back(std::move(j));
    log(EventKind::PlayerDeed, std::format("You told {} you would clear {}.", squadName(s), st.name), {}, s.outfit, kNoOutfit, st.hold, true);
    return playerJobs_.back().id;
}

// Someone of theirs who never came back.
bool World::workLost(const Squad& s) const {
    const SquadKind* k = data_.alife.kind(s.kind);
    return lost_.empty() && k && s.members.size() >= 2 && (k->role == SquadRole::Travellers || k->role == SquadRole::Patrol) && data_.jobs.type("creature_hunt") && data_.jobs.creature("wolf") && data_.jobs.creature("icewolf");
}

JobId World::squadLostJob(SquadId of) {
    const Squad* s = squad(of);
    if (!s || !workLost(*s)) return 0;
    const SquadKind* k = data_.alife.kind(s->kind);
    const WorldGraph& g = data_.alife.graphs[s->world];
    const GraphPoint here = squadPos(*s);
    std::uint32_t node = kNoNode;
    for (int tries = 0; tries < 12 && node == kNoNode; ++tries) {
        const std::uint32_t n = alifePickNode(s->world, here, A::kLostMax, NodeKind::Wild, {});
        if (n == kNoNode || dist2d(g.nodes[n].p, here) < A::kLostMin) continue;
        if (std::ranges::any_of(g.sites, [&](const GraphSite& o) { return dist2d(g.nodes[o.node].p, g.nodes[n].p) < 5000.0f; })) continue;
        node = n;
    }
    if (node == kNoNode) return 0;
    const std::string who = squadName(*s), hold = g.holdOf(node);
    const std::uint8_t world = s->world;
    const OutfitId outfit = s->outfit;
    const int home = s->home;
    Squad* m = alifeSpawn(*k, world, -1, node, outfit, 1);  // `s` may have moved
    if (!m) return 0;
    const auto clime = data_.jobs.climes.find(hold);
    const CreatureKind* c = data_.jobs.creature(clime != data_.jobs.climes.end() && clime->second == "cold" ? "icewolf" : "wolf");
    PlayerJob j;
    j.id = nextJobId_++;
    j.type = "creature_hunt";
    j.employer = outfit;
    j.from = who;
    j.fromSquad = of;
    j.creature = c->key;
    j.pack = j.packLeft = alifeRng_.range(2, 3);
    j.world = g.key;
    j.nearTown = squadPlace(world, g.nodes[node].p);
    j.x = g.nodes[node].p.x;
    j.y = g.nodes[node].p.y;
    j.z = g.nodes[node].p.z;
    j.hold = hold;
    j.reward = A::kLostPay;
    j.difficulty = 0.2f;
    j.offered = now_;
    j.deadline = now_ + std::int64_t{ A::kLostDays } * kHoursPerDay;
    j.presented = true;
    j.state = JobState::Active;
    lost_.push_back({ j.id, m->id, m->members.front().name.empty() ? std::string("their man") : m->members.front().name });
    m->lair = kNoNode;
    m->home = home;
    alifeSetGoal(*m, SquadGoal::Hold, -1, kNoNode, A::kLostDays * kHoursPerDay);
    playerJobs_.push_back(std::move(j));
    log(EventKind::PlayerDeed, std::format("You told {} you would look for {}, who never came back.", who, lost_.back().name), {}, outfit, kNoOutfit, hold, true);
    return playerJobs_.back().id;
}

const World::Lost* World::lostOf(SquadId id) const {
    for (const auto& l : lost_)
        if (l.squad == id) return &l;
    return nullptr;
}
const World::Lost* World::lostFor(JobId id) const {
    for (const auto& l : lost_)
        if (l.job == id) return &l;
    return nullptr;
}

// The beasts are dead: is he?
void World::lostFound(PlayerJob& j) {
    const Lost* l = lostFor(j.id);
    if (!l) return;
    const Lost was = *l;
    std::erase_if(lost_, [&](const Lost& x) { return x.job == was.job; });
    Squad* m = squadMut(was.squad);
    const bool alive = m && std::ranges::any_of(m->members, [](const SquadMember& x) { return x.health > 0; });
    if (!alive) j.reward = std::max(1, static_cast<int>(static_cast<float>(j.reward) * A::kLostDead));
    raidNews_.push_back(alive ? std::format("{} lives, and is on his feet again.", was.name) : std::format("You came too late for {}.", was.name));
    log(EventKind::PlayerDeed, alive ? std::format("You found {} alive, and {} have him back.", was.name, j.from) : std::format("You found {} dead, and brought word to {}.", was.name, j.from), {}, j.employer, kNoOutfit, j.hold, true);
    if (alive) alifeSetGoal(*m, SquadGoal::Return);
}

// Nobody came for him in time.
void World::lostHourly() {
    std::erase_if(lost_, [&](const Lost& l) {
        if (const PlayerJob* j = playerJobMut(l.job); j && j->state == JobState::Active) return false;
        if (Squad* m = squadMut(l.squad); m && !m->online) m->members.clear();
        return true;
    });
}

// ---- what they go out for ------------------------------------------------------------------------------------------------

const SquadGood* World::goodOf(const std::string& form) const {
    const auto it = std::ranges::find(data_.alife.goods, form, &SquadGood::form);
    return it == data_.alife.goods.end() ? nullptr : &*it;
}

std::string World::goodsText(const std::string& form, int count) const {
    const SquadGood* g = goodOf(form);
    if (!g) return "goods";
    return count == 1 ? g->one : std::format("{} {}", count, g->many);
}

// What they gathered and still carry, the best first.
std::vector<SquadItem> World::squadGoods(const Squad& s) const {
    std::vector<SquadItem> out;
    for (const auto& m : s.members)
        for (const auto& it : m.items) {
            if (!it.loot || !goodOf(it.form)) continue;
            const auto have = std::ranges::find(out, it.form, &SquadItem::form);
            if (have == out.end()) out.push_back(it);
            else have->count += it.count;
        }
    std::ranges::stable_sort(out, [](const SquadItem& a, const SquadItem& b) { return a.count * a.value > b.count * b.value; });
    return out;
}

// "arms and armour off the dead", "4 wolf pelts and a ruby necklace"
std::string World::squadCargo(const Squad& s) const {
    std::vector<std::string> what;
    for (const auto& it : squadGoods(s))
        if (what.size() < 3) what.push_back(goodsText(it.form, it.count));
    int arms = 0;
    for (const auto& m : s.members)
        for (const auto& it : m.items) arms += it.loot && !goodOf(it.form);
    if (what.empty()) return "arms and armour off the dead";
    if (arms) what.push_back("arms off the dead");
    return listed(what);
}

// Somewhere worth going to: the find everyone talks of, else what grows, runs or lies about.
bool World::gatherPick(const Squad& s, int& site, std::uint32_t& node) {
    const SquadKind* k = data_.alife.kind(s.kind);
    site = -1;
    node = kNoNode;
    if (!settings_.alife.gathering || !settings_.alife.members || data_.alife.goods.empty() || !k || k->beast || s.raid || s.loot >= A::kSellWorth) return false;
    const WorldGraph& g = data_.alife.graphs[s.world];
    const GraphPoint here = squadPos(s);
    if (find_ && find_->world == s.world && !findRacing(s.id) && s.members.size() >= 2 && dist2d(g.nodes[g.sites[static_cast<std::size_t>(find_->site)].node].p, here) < A::kFindRange && alifeRng_.chance(A::kFindGo)) {
        site = find_->site;
        node = g.sites[static_cast<std::size_t>(site)].node;
        return true;
    }
    if (k->role == SquadRole::Travellers && alifeRng_.chance(0.6f)) {  // pelts and herbs, out in the wilds
        node = alifePickNode(s.world, here, A::kGatherRange, NodeKind::Wild, {});
        return node != kNoNode;
    }
    std::vector<int> places;
    for (std::size_t i = 0; i < g.sites.size(); ++i) {
        const GraphSite& st = g.sites[i];
        const bool mine = st.kind == "mine" && k->role == SquadRole::Travellers, ruin = isRuin(st) && k->role != SquadRole::Patrol && s.members.size() >= 2;
        if ((mine || ruin) && dist2d(g.nodes[st.node].p, here) < A::kGatherRange * 1.5f && !alifeSiteBusy(s.world, static_cast<int>(i))) places.push_back(static_cast<int>(i));
    }
    if (places.empty()) return false;
    site = places[static_cast<std::size_t>(alifeRng_.range(0, static_cast<int>(places.size()) - 1))];
    node = g.sites[static_cast<std::size_t>(site)].node;
    return true;
}

bool World::findRacing(SquadId but) const {  // two bands at most go for it
    int n = 0;
    for (const auto& s : squads_) n += s.id != but && s.goal == SquadGoal::Gather && s.target >= 0 && find_ && s.world == find_->world && s.target == find_->site;
    return n >= 2;
}

// Their hours at the spot are over: what they have to show for it.
void World::squadGather(Squad& s) {
    const WorldGraph& g = data_.alife.graphs[s.world];
    const GraphSite* st = s.target >= 0 ? &g.sites[static_cast<std::size_t>(s.target)] : nullptr;
    const std::string source = !st ? "wild" : isRuin(*st) ? "ruin" : "mine", hold = st ? st->hold : g.holdOf(s.at);
    squadMen(s);
    const auto give = [&](const std::string& form, int count, int value) {
        const auto carried = [](const SquadMember& m) { return std::ranges::count_if(m.items, [](const SquadItem& i) { return i.loot; }); };
        std::ranges::min_element(s.members, {}, carried)->items.push_back({ form, count, value, true });
    };
    if (source == "ruin" && alifeRng_.chance(A::kRuinDeath) && s.members.size() > 1) {
        const std::string name = s.members.back().name;
        s.members.pop_back();
        if (!name.empty()) alifeNews(std::format("{} of {} went into {} and did not come out.", name, squadName(s), st->name), s.outfit, kNoOutfit, hold);
    }
    if (st && find_ && find_->world == s.world && find_->site == s.target && !findNear()) {
        give(find_->form, 1, find_->value);
        const std::string who = cap(squadName(s));
        if (find_->known) raidNews_.push_back(std::format("Too late: {} have been to {}.", squadName(s), st->name));
        alifeNotable(std::format("{} came out of {} with {}.", who, st->name, find_->name), s.outfit, hold);
        find_.reset();
    } else {
        std::vector<const SquadGood*> pool;
        for (const auto& x : data_.alife.goods)
            if (x.from == source) pool.push_back(&x);
        if (!pool.empty())
            for (int i = 0, n = alifeRng_.range(1, 2); i < n; ++i) {
                const SquadGood& x = *pool[static_cast<std::size_t>(alifeRng_.range(0, static_cast<int>(pool.size()) - 1))];
                give(x.form, alifeRng_.range(x.min, x.max), x.value);
            }
    }
    squadWorth(s);
    s.target = -1;
}

// A thing worth having, said to lie in some ruin: whoever is there first has it.
void World::findsDaily() {
    if (!settings_.alife.gathering) return;
    if (find_ && find_->until <= now_) find_.reset();
    if (find_ || !alifeRng_.chance(A::kFindChance)) return;
    std::vector<const SquadGood*> pool;
    for (const auto& x : data_.alife.goods)
        if (x.from == "find") pool.push_back(&x);
    std::vector<std::pair<std::uint8_t, int>> places;
    for (std::size_t wi = 0; wi < data_.alife.graphs.size(); ++wi) {
        const WorldGraph& g = data_.alife.graphs[wi];
        for (std::size_t i = 0; i < g.sites.size(); ++i)
            if (isRuin(g.sites[i]) && !g.sites[i].name.empty() && !alifeSiteBusy(static_cast<std::uint8_t>(wi), static_cast<int>(i))) places.emplace_back(static_cast<std::uint8_t>(wi), static_cast<int>(i));
    }
    if (pool.empty() || places.empty()) return;
    const auto [world, site] = places[static_cast<std::size_t>(alifeRng_.range(0, static_cast<int>(places.size()) - 1))];
    const SquadGood& x = *pool[static_cast<std::size_t>(alifeRng_.range(0, static_cast<int>(pool.size()) - 1))];
    find_ = Find{ nextFind_++, world, site, x.form, x.one, x.value, now_ + std::int64_t{ A::kFindDays } * kHoursPerDay, false };
}

std::string World::findPlace() const { return find_ ? data_.alife.graphs[find_->world].sites[static_cast<std::size_t>(find_->site)].name : std::string{}; }

// With the player at the door nobody is before him off-screen.
bool World::findNear() const {
    if (!find_ || !alifeHavePlayer_ || data_.alife.graphIndex(alifePlayer_.world) != find_->world) return false;
    const WorldGraph& g = data_.alife.graphs[find_->world];
    return dist2d(g.nodes[g.sites[static_cast<std::size_t>(find_->site)].node].p, { alifePlayer_.x, alifePlayer_.y, 0 }) < A::kOnlineRadius;
}

std::optional<FindView> World::findView() const {
    if (!alifeOn() || !settings_.alife.gathering || !find_ || !alifeHavePlayer_ || !alifePlayer_.outdoors || !findNear()) return std::nullopt;
    const WorldGraph& g = data_.alife.graphs[find_->world];
    return FindView{ find_->id, find_->form, find_->name, g.nodes[g.sites[static_cast<std::size_t>(find_->site)].node].p };
}

void World::findTaken(std::uint32_t id) {
    if (!find_ || find_->id != id) return;
    const GraphSite& st = data_.alife.graphs[find_->world].sites[static_cast<std::size_t>(find_->site)];
    log(EventKind::PlayerDeed, std::format("You were at {} before anyone else, and took {}.", st.name, find_->name), {}, kNoOutfit, kNoOutfit, st.hold, true);
    find_.reset();
}

std::string World::findRumour() {
    if (!settings_.alife.gathering || !find_ || find_->known) return {};
    find_->known = true;
    return std::format("They say there is {} at {}, for whoever gets there first.", find_->name, findPlace());
}

// ---- a trader in a camp that changed hands --------------------------------------------------------------------------------

// Whose camp he is at, or bound for; nullptr once it has fallen.
const Squad* World::traderHosts(const Squad& s) const {
    if (s.home < 0) return nullptr;
    const auto it = siteHolds_.find({ s.world, s.home });
    const Squad* gar = it != siteHolds_.end() && it->second.taken && it->second.squad ? squad(it->second.squad) : nullptr;
    return gar && !gar->members.empty() && squadPeople(*gar) ? gar : nullptr;
}

void World::tradersDaily() {
    for (auto& [key, sh] : siteHolds_) {
        if (!sh.taken) sh.since = 0;
        else if (!sh.since) sh.since = now_;
    }
    if (!settings_.alife.campTraders) return;
    for (const auto& [key, sh] : siteHolds_) {
        if (!sh.taken || !sh.squad || now_ - sh.since < std::int64_t{ A::kTraderDays } * kHoursPerDay) continue;
        const Squad* gar = squad(sh.squad);
        if (!gar || gar->members.empty() || !squadPeople(*gar)) continue;
        if (std::ranges::any_of(squads_, [&](const Squad& s) { return s.world == key.first && s.home == key.second && data_.alife.kind(s.kind)->role == SquadRole::Traders; })) continue;
        if (!alifeRng_.chance(A::kTraderChance)) continue;
        const WorldGraph& g = data_.alife.graphs[key.first];
        const SquadKind* k = nullptr;
        for (const auto& x : data_.alife.kinds)
            if (x.role == SquadRole::Traders && std::ranges::find(x.worlds, g.key) != x.worlds.end()) k = &x;
        int town = -1;
        float best = 0;
        const GraphPoint camp = g.nodes[g.sites[static_cast<std::size_t>(key.second)].node].p;
        for (std::size_t i = 0; i < g.sites.size(); ++i)
            if (const float d = dist2d(g.nodes[g.sites[i].node].p, camp); isTown(g.sites[i]) && (town < 0 || d < best)) town = static_cast<int>(i), best = d;
        if (!k || town < 0) continue;
        // Bound for the camp from the start: one at home in a town is done with the trade (traderGoal).
        Squad* s = alifeSpawn(*k, key.first, key.second, g.sites[static_cast<std::size_t>(town)].node, kNoOutfit, 0);
        if (!s) continue;
        return;  // one a day
    }
}

void World::traderGoal(Squad& s) {
    s.lair = kNoNode;  // only where he set out from (tradersDaily)
    if (traderHosts(s)) {
        if (!alifeAtHome(s)) return alifeSetGoal(s, SquadGoal::Return);
        if (!s.settled) {
            s.settled = true;
            const Squad* gar = traderHosts(s);
            const GraphSite& st = data_.alife.graphs[s.world].sites[static_cast<std::size_t>(s.home)];
            alifeNotable(std::format("A trader has set up among {} at {}.", squadName(*gar), st.name), gar->outfit, st.hold);
        }
        return alifeSetGoal(s, SquadGoal::Hold, -1, kNoNode, 6);
    }
    const WorldGraph& g = data_.alife.graphs[s.world];
    if (s.home >= 0 && isTown(g.sites[static_cast<std::size_t>(s.home)])) {
        if (alifeAtHome(s)) s.members.clear();  // back in town, and out of the trade
        else alifeSetGoal(s, SquadGoal::Return);
        return;
    }
    if (s.settled && s.home >= 0) alifeNews(std::format("The trader at {} packed up: the camp has changed hands.", g.sites[static_cast<std::size_t>(s.home)].name), kNoOutfit, kNoOutfit, g.sites[static_cast<std::size_t>(s.home)].hold);
    s.settled = false;
    int town = -1;
    for (std::size_t i = 0; i < g.sites.size(); ++i)
        if (isTown(g.sites[i]) && (town < 0 || dist2d(g.nodes[g.sites[i].node].p, squadPos(s)) < dist2d(g.nodes[g.sites[static_cast<std::size_t>(town)].node].p, squadPos(s)))) town = static_cast<int>(i);
    s.home = town;
    if (town < 0) s.members.clear();
    else alifeSetGoal(s, SquadGoal::Return);
}

// ---- men of his own ---------------------------------------------------------------------------------------------------------

// The outfit that would give him men: one he leads, or holds a high enough rank in, with war bands to field.
const Outfit* World::commandOutfit() const {
    if (!settings_.alife.ownSquad || !alifeRoleOn(SquadRole::WarBand)) return nullptr;
    const Outfit* best = nullptr;
    for (const auto& [key, m] : memberships_) {
        const MembershipDef* d = membershipDef(key);
        const Outfit* o = outfit(membershipOutfit(key));
        if (!d || !o || !o->present() || std::ranges::find(data_.alife.warbandOutfits, o->key) == data_.alife.warbandOutfits.end()) continue;
        const bool high = m.state == MemberState::Leader || (m.state == MemberState::Member && !d->ranks.empty() && m.rank * 2 >= static_cast<int>(d->ranks.size()) - 1 && m.rank > 0);
        if (high && (!best || m.state == MemberState::Leader)) best = o;
    }
    return best;
}

SquadCommand World::squadCommand() const {
    SquadCommand v;
    const Outfit* o = command_ ? outfit(command_->outfit) : commandOutfit();
    if (!alifeOn() || !o) return v;
    v.can = true;
    v.outfit = o->name;
    v.outfitKey = o->key;
    v.cost = A::kMusterGold;
    const Squad* s = command_ ? squad(command_->squad) : nullptr;
    v.mustered = s != nullptr;
    if (!s) {
        if (now_ < musterAt_) v.why = std::format("{} have no one to spare for {} more.", cap(o->name), musterAt_ - now_ > 48 ? std::format("{} days", (musterAt_ - now_ + 23) / 24) : "a day or two");
        return v;
    }
    v.men = static_cast<int>(s->members.size());
    v.task = command_->task;
    v.doing = squadDoing(*s);
    v.place = squadPlace(s->world, squadPos(*s));
    for (const auto& m : s->members) v.names.push_back(m.name);
    const WorldGraph& g = data_.alife.graphs[s->world];
    const GraphPoint here = squadPos(*s);
    std::vector<std::pair<float, SquadCommand::Target>> holds, raids;
    for (std::size_t i = 0; i < g.sites.size(); ++i) {
        const GraphSite& st = g.sites[i];
        if (st.location.empty() || g.siteOf.at(st.location) != static_cast<int>(i)) continue;
        const float d = dist2d(g.nodes[st.node].p, here);
        if (d > A::kMarchRange) continue;
        const int camp = campIndex(st.location);
        const Outfit* t = camp >= 0 ? outfit(camps_[static_cast<std::size_t>(camp)].holder) : nullptr;
        if ((t && t->id == o->id) || st.kind == "bandit_camp") holds.push_back({ d, { st.location, st.name, st.hold, t && t->id == o->id ? "yours" : "bandits" } });
        else if (t && settings_.alife.marches && marchMay(*o, camp)) raids.push_back({ d, { st.location, st.name, st.hold, t->name } });
    }
    const auto nearest = [](auto& from, auto& to) {
        std::ranges::stable_sort(from, {}, [](const auto& x) { return x.first; });
        for (std::size_t i = 0; i < from.size() && i < 6; ++i) to.push_back(from[i].second);
    };
    nearest(holds, v.holds);
    nearest(raids, v.raids);
    return v;
}

// May o go for that camp at all (the same limits as a march of its own)?
bool World::marchMay(const Outfit& a, int camp) const {
    const Camp& c = camps_[static_cast<std::size_t>(camp)];
    const Outfit* t = outfit(c.holder);
    if (!t || t->id == a.id || t->power() || c.clearedUntil > now_ || !c.gateQuest.empty() || !c.dark.empty() || c.hold.empty() || !canHold(a.id, c) || !mayRaid(a) || !mayBeRaided(a, *t)) return false;
    if (!warBetween(a.id, t->id) && relationValue(a.id, t->id) > A::kHostileRelation) return false;
    return landNow(t->id) - 1 >= std::max(1, static_cast<int>(std::ceil(static_cast<float>(landStart(t->id)) * A::kLandFloor))) && landNow(a.id) < landStart(a.id) + A::kLandOver;
}

RoadAnswer World::squadOrder(SquadTask task, const std::string& where) {
    RoadAnswer out;
    if (!alifeOn()) return out;
    Squad* s = command_ ? squadMut(command_->squad) : nullptr;
    if (task == SquadTask::Muster) {
        const Outfit* o = commandOutfit();
        if (s || !o) return out;
        const SquadCommand v = squadCommand();
        if (!v.why.empty()) return out.notice = v.why, out;
        if (alifePlayer_.gold < A::kMusterGold) return out.notice = std::format("It takes {} septims to arm and feed them.", A::kMusterGold), out;
        if (o->men - o->wipe.floorMen < A::kMusterMen) return out.notice = std::format("{} have too few left to give you any.", cap(o->name)), out;
        const SquadKind* k = data_.alife.kind("warband");
        const int here = std::max(0, data_.alife.graphIndex(alifePlayer_.world));
        const OutfitId of = o->id;
        // The nearest of its camps the player does not stand in.
        std::vector<std::tuple<float, std::uint8_t, int>> camps;
        for (std::size_t wi = 0; wi < data_.alife.graphs.size(); ++wi) {
            const WorldGraph& g = data_.alife.graphs[wi];
            for (const auto& c : camps_) {
                if (c.holder != of || !c.gateQuest.empty() || !c.dark.empty()) continue;
                const auto it = g.siteOf.find(c.location);
                if (it == g.siteOf.end()) continue;
                camps.emplace_back(static_cast<int>(wi) == here ? dist2d(g.nodes[g.sites[static_cast<std::size_t>(it->second)].node].p, { alifePlayer_.x, alifePlayer_.y, 0 }) : 1e9f, static_cast<std::uint8_t>(wi), it->second);
            }
        }
        std::ranges::sort(camps);
        for (const auto& [d, world, site] : camps) {
            if (static_cast<int>(world) != here) continue;
            s = k ? alifeSpawn(*k, world, site, kNoNode, of, A::kMusterMen) : nullptr;
            if (s) break;
        }
        if (!s) return out.notice = "There is no camp of theirs they could gather at now.", out;
        command_ = Command{ s->id, of, SquadTask::Follow, {}, now_ };
        out.gold = -A::kMusterGold;
        out.notice = std::format("{} men gather at {} and set out to find you.", A::kMusterMen, data_.alife.graphs[s->world].sites[static_cast<std::size_t>(s->home)].name);
        log(EventKind::PlayerDeed, std::format("{} gave you {} men of your own.", cap(outfit(of)->name), A::kMusterMen), {}, of, kNoOutfit, {}, true);
        commandGoal(*s);
        return out;
    }
    if (!s) return out;
    if (task == SquadTask::Dismiss) {
        out.notice = "Your men go back to their camp.";
        command_.reset();
        musterAt_ = now_ + std::int64_t{ A::kMusterDays } * kHoursPerDay;
        if (!s->battle && !s->raid) alifeSetGoal(*s, SquadGoal::Return);
        return out;
    }
    if (s->raid) return out.notice = "They are on the march already.", out;
    const WorldGraph& g = data_.alife.graphs[s->world];
    const auto it = g.siteOf.find(where);
    if (task == SquadTask::Raid) {
        const int camp = campIndex(where);
        const Outfit* o = outfit(command_->outfit);
        if (it == g.siteOf.end() || camp < 0 || !o || !marchMay(*o, camp)) return out;
        if (static_cast<int>(s->members.size()) < A::kMarchMenMin) return out.notice = "They are too few to take a camp.", out;
        if (!raidsOn() || !marchSend(*s, camp, it->second)) return out.notice = "They see no way to do it now.", out;
        out.notice = std::format("Your men march on {}. They mean to strike in the dark.", g.sites[static_cast<std::size_t>(it->second)].name);
        log(EventKind::PlayerDeed, std::format("You sent your men to take {}.", g.sites[static_cast<std::size_t>(it->second)].name), {}, command_->outfit, camps_[static_cast<std::size_t>(camp)].holder, camps_[static_cast<std::size_t>(camp)].hold, true);
    } else if (task == SquadTask::Hold) {
        if (it == g.siteOf.end()) return out;
        out.notice = std::format("Your men set out for {}, to hold it.", g.sites[static_cast<std::size_t>(it->second)].name);
    } else {
        out.notice = task == SquadTask::Follow ? "Your men are on their way to you." : "Your men will keep the roads.";
    }
    command_->task = task;
    command_->where = where;
    command_->since = now_;
    if (!s->battle && !s->raid) commandGoal(*s);
    squadHeard(*s, SquadSource::Own, 0, true, true, "your men");  // the map says so at once
    return out;
}

void World::commandGoal(Squad& s) {
    const WorldGraph& g = data_.alife.graphs[s.world];
    const auto it = g.siteOf.find(command_->where);
    switch (command_->task) {
    case SquadTask::Follow: {
        const bool here = alifeHavePlayer_ && data_.alife.graphIndex(alifePlayer_.world) == s.world;
        const std::uint32_t n = here ? g.nearest(alifePlayer_.x, alifePlayer_.y, 20000.0f) : kNoNode;
        if (n == kNoNode || n == s.at) {
            s.goal = SquadGoal::Follow;
            s.target = -1;
            s.until = 0;
            s.path.clear();
            s.arrived = true;
            return;
        }
        return alifeSetGoal(s, SquadGoal::Follow, -1, n);
    }
    case SquadTask::Raid: {  // it is over: theirs, or not
        const int camp = campIndex(command_->where);
        command_->task = camp >= 0 && camps_[static_cast<std::size_t>(camp)].holder == command_->outfit ? SquadTask::Hold : SquadTask::Patrol;
        return commandGoal(s);
    }
    case SquadTask::Hold: {
        if (it == g.siteOf.end()) break;
        const GraphSite& st = g.sites[static_cast<std::size_t>(it->second)];
        const auto sh = siteHolds_.find({ s.world, it->second });
        const Squad* gar = sh != siteHolds_.end() && sh->second.squad ? squad(sh->second.squad) : nullptr;
        if (gar && gar->id != s.id && !gar->members.empty() && gar->outfit != s.outfit) return alifeSetGoal(s, SquadGoal::Clear, it->second);
        if (s.at == st.node && s.edge == kNoNode) {
            s.home = it->second;
            const int camp = campIndex(st.location);
            if (!gar && (camp < 0 || camps_[static_cast<std::size_t>(camp)].holder != s.outfit)) alifeMoveIn(s.world, it->second, s);
            return alifeSetGoal(s, SquadGoal::Hold, -1, kNoNode, 12);
        }
        return alifeSetGoal(s, SquadGoal::Travel, it->second);
    }
    default: break;
    }
    const GraphPoint homeP = s.home >= 0 ? g.nodes[g.sites[static_cast<std::size_t>(s.home)].node].p : squadPos(s);
    const std::uint32_t road = alifePickNode(s.world, homeP, A::kRoamRange, NodeKind::Road, {});
    if (road == kNoNode) alifeSetGoal(s, SquadGoal::Hold, -1, kNoNode, 3);
    else alifeSetGoal(s, SquadGoal::Roam, -1, road, alifeRng_.range(A::kRoamHoursMin, A::kRoamHoursMax));
}

// true: seen to.
bool World::commandArrive(Squad& s) {
    if (s.goal != SquadGoal::Follow && s.goal != SquadGoal::Travel) return false;
    commandGoal(s);
    return true;
}

void World::commandHourly() {
    if (!command_) return;
    const Squad* s = squad(command_->squad);
    if (s && !s->members.empty()) {
        squadHeard(*s, SquadSource::Own, 0, true, true, "your men");
        return;
    }
    const std::string name = outfit(command_->outfit) ? outfit(command_->outfit)->name : std::string("your outfit");
    raidNews_.push_back("Word reaches you: the men you were given are dead.");
    log(EventKind::PlayerDeed, std::format("The men {} gave you are dead, to the last of them.", name), {}, command_->outfit, kNoOutfit, {}, true);
    standingLoss(command_->outfit, A::kMusterLost, "lost the men they gave him");
    musterAt_ = now_ + std::int64_t{ A::kMusterDays } * kHoursPerDay;
    command_.reset();
}

// ---- saves --------------------------------------------------------------------------------------------------------------------

void World::squadLifeToJson(json& a) const {
    if (tag_) a["tag"] = { { "s", tag_->squad }, { "n", tag_->name }, { "to", tag_->to }, { "since", tag_->since }, { "near", tag_->seen }, { "loot", tag_->loot }, { "size", tag_->size }, { "pay", tag_->pay } };
    if (find_) {
        const WorldGraph& g = data_.alife.graphs[find_->world];
        a["find"] = { { "id", find_->id }, { "w", g.key }, { "loc", g.sites[static_cast<std::size_t>(find_->site)].location }, { "form", find_->form }, { "n", find_->name }, { "v", find_->value }, { "until", find_->until }, { "known", find_->known } };
    }
    a["nextFind"] = nextFind_;
    for (const auto& l : lost_) a["lost"].push_back({ l.job, l.squad, l.name });
    if (musterAt_ > 0) a["muster"] = musterAt_;
    if (const Outfit* o = command_ ? outfit(command_->outfit) : nullptr)
        a["command"] = { { "s", command_->squad }, { "o", o->key }, { "t", static_cast<int>(command_->task) }, { "at", command_->where }, { "since", command_->since } };
}

void World::squadLifeFromJson(const json& a) {
    if (const auto it = a.find("tag"); it != a.end() && squad(it->value("s", 0u)))
        tag_ = Tag{ .squad = it->value("s", 0u), .name = it->value("n", ""), .to = it->value("to", ""), .since = it->value("since", std::int64_t{ 0 }), .seen = it->value("near", 0.0), .loot = it->value("loot", 0), .size = it->value("size", 1), .pay = it->value("pay", 0) };
    if (const auto it = a.find("find"); it != a.end())
        if (const int wi = data_.alife.graphIndex(it->value("w", "")); wi >= 0) {
            const WorldGraph& g = data_.alife.graphs[static_cast<std::size_t>(wi)];
            if (const auto st = g.siteOf.find(it->value("loc", "")); st != g.siteOf.end())
                find_ = Find{ it->value("id", 0u), static_cast<std::uint8_t>(wi), st->second, it->value("form", ""), it->value("n", ""), it->value("v", 0), it->value("until", std::int64_t{ 0 }), it->value("known", false) };
        }
    nextFind_ = a.value("nextFind", 1u);
    for (const auto& j : a.value("lost", json::array())) lost_.push_back({ j.at(0).get<JobId>(), j.at(1).get<SquadId>(), j.at(2).get<std::string>() });
    musterAt_ = a.value("muster", std::int64_t{ 0 });
    if (const auto it = a.find("command"); it != a.end())
        if (const Outfit* o = outfitByKey(it->value("o", "")))
            command_ = Command{ it->value("s", 0u), o->id, static_cast<SquadTask>(std::clamp(it->value("t", 1), 0, static_cast<int>(SquadTask::Dismiss))), it->value("at", ""), it->value("since", std::int64_t{ 0 }) };
}

}  // namespace gb
