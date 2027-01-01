// The player joining outfits the base game never let him join, and climbing their ranks (data/membership.json).
//
// Admission is the outfit's own rule from data/recruitment.json, the one every NPC faces, read for the player: his race
// (with the data's ways round it: Madanach freed, the Code of Malacath), his blood, his faith (the Powers' favour, an
// Amulet of Talos worn), his deeds and bounty, a member's word, his skills for an entrance test. On top of it come the
// player's own factors: his reputation band (the true record for outfits with spies, else what their ground believes),
// standing, the members he has killed, membership of a rival (here or in the game's own questlines), level and skills.
// Where a sponsor is wanted, or a cult must win him over, the leader sets a trial: one of his own jobs.
//
// Members climb a rank ladder by the leader's jobs done, standing and the outfit's enemies killed; better ranks bring
// harder, better-paid work, gifts, a stipend, and more standing with the outfit (perks, patrol aid). Failing the leader
// demotes him and then throws him out; so do crimes against the outfit (its heat) and joining a rival; killing one of
// his own is betrayal, out for good. At the top he may take the leader's seat where the outfit's ways allow it: orc
// chiefs by duel, bandit chiefs by force (the leader is marked for him), the rest by appointment when the seat falls empty.
#include "gb/calendar.h"
#include "gb/world.h"
#include "rules.h"
#include "rules_jobs.h"
#include "rules_membership.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <format>
#include <nlohmann/json.hpp>

namespace gb {

namespace M = rules::member;
using nlohmann::json;

namespace {

bool has(const std::vector<std::string>& v, std::string_view s) { return std::ranges::find(v, s) != v.end(); }
template <class T>
bool has(const std::vector<T>& v, T x) {
    return std::ranges::find(v, x) != v.end();
}

std::string cap(std::string s) {
    if (!s.empty()) s[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(s[0])));
    return s;
}

bool active(MemberState s) { return s == MemberState::Member || s == MemberState::Leader; }

// The top rank a member can earn by work (a last rank that asks 999 jobs is the leader's own seat).
int topRank(const MembershipDef& d) {
    const int n = static_cast<int>(d.ranks.size());
    return n > 1 && d.ranks.back().jobs >= 999 ? n - 2 : n - 1;
}

const std::string kNone;

// Work that does its target good (deliveries, orders), not harm: the same test as world_jobs.cpp's.
bool helps(const JobType& t) { return t.effect == JobEffect::Profit || t.effect == JobEffect::Intel || t.effect == JobEffect::Recover; }

}  // namespace

// ---- the player's reputation ----------------------------------------------------------------------------------------

int World::playerAlignment() const {
    if (membershipHooks_.trueAlignment) return std::clamp(membershipHooks_.trueAlignment(), -1000, 1000);
    // Fallback until the player-reputation branch: what he did, good and bad, whether anyone saw it or not.
    const PlayerRecord& r = player_;
    float good = r.rescues * M::kRescue + r.charity * M::kCharity + r.heals * M::kHeal + r.campsCleared * M::kCampCleared + r.kindnesses * M::kKindness;
    float bad = profile_.murders * M::kMurder + profile_.assaults * M::kAssault + profile_.thefts * M::kTheft + profile_.pockets * M::kPocket +
                profile_.bounty / M::kBountyPer;
    for (const auto& [place, s] : r.places) {
        good += s.renown * M::kRenownWeight;
        bad += s.infamy * M::kInfamyWeight;
    }
    return static_cast<int>(std::lround(1000.0f * std::tanh((good - bad) / M::kTrueScale)));
}

int World::knownAlignment(const std::vector<std::string>& holds) const {
    if (membershipHooks_.knownAlignment) return std::clamp(membershipHooks_.knownAlignment(holds), -1000, 1000);
    // What a place believes: its own renown, infamy and fear of him; a place that knows nothing hears a little of the rest.
    auto worth = [](const Standing& s) { return s.renown - s.infamy - s.fear * M::kFearWeight; };
    float here = 0, elsewhere = 0;
    bool known = false;
    for (const auto& [place, s] : player_.places) {
        const bool local = holds.empty() || has(holds, place);
        (local ? here : elsewhere) += worth(s);
        known = known || (local && !s.empty());
    }
    const float pts = known ? here : elsewhere * M::kElsewhereShare;
    return static_cast<int>(std::lround(1000.0f * std::tanh(pts / M::kKnownScale)));
}

const std::string& World::reputationBand(int score) const {
    for (const auto& b : data_.membership.bands)
        if (score >= b.min) return b.name;
    return data_.membership.bands.empty() ? kNone : data_.membership.bands.back().name;
}

// ---- the rules ------------------------------------------------------------------------------------------------------

const MembershipDef* World::membershipDef(const std::string& key) const {
    auto it = data_.membership.defs.find(key);
    return it == data_.membership.defs.end() ? nullptr : &it->second;
}

OutfitId World::membershipOutfit(const std::string& key) const {
    const MembershipDef* d = membershipDef(key);
    if (!d || d->outfit.empty()) return kNoOutfit;
    for (const auto& o : outfits_)
        if (o.key == d->outfit) return o.id;
    return kNoOutfit;
}

bool World::playerAdmissible(const std::string& key, std::string* reasonOut, std::string* whyOut, bool* needsTrial) const {
    std::string reason, why;
    bool trial = false;
    auto no = [&](std::string r, std::string w) {
        reason = std::move(r);
        why = std::move(w);
        return false;
    };
    const bool ok = [&] {
        const MembershipDef* d = membershipDef(key);
        if (!d) return no("never", "no one takes you there");
        const OutfitId oid = membershipOutfit(key);
        const Outfit* o = outfit(oid);
        if (!d->outfit.empty()) {
            if (!o || !o->alive) return no("away", "they are no more");
            if (o->away()) return no("away", std::format("they are gone to {}", o->awayTo.empty() ? std::string("far away") : o->awayTo));
        }
        if (auto it = memberships_.find(key); it != memberships_.end()) {
            const Membership& m = it->second;
            if (active(m.state)) return no("member", "you are one of them already");
            if (m.state == MemberState::Trial) return no("trial", "your trial stands");
            if (m.barredUntil < 0 || m.barredUntil > now_) return no("barred", m.why.empty() ? std::string("they threw you out") : m.why);
        }
        if (!d->block.empty() && questReached(d->block)) return no("block", d->blockWhy);
        if (!profile_.known) return no("unknown", "they cannot place you yet");
        const PlayerProfile& pp = profile_;
        const Admission& a = d->outfit.empty() ? recruitDef(kNoOutfit).admit : recruitDef(oid).admit;
        const bool bandits = d->outfit.empty();

        // The ways round the race (and home) rule: a quest outcome, a spouse inside, the game's blood-kin, a blood.
        const Person* spouse = pp.spouseRef ? personByGameRefConst(pp.spouseRef) : nullptr;
        const bool spouseInside = spouse && spouse->alive && !spouse->quit && oid != kNoOutfit && spouse->outfit == oid;
        bool kin = false;
        for (const auto& k : d->kin) {
            if (!k.gate.empty() && questReached(k.gate)) kin = true;
            if (k.spouse && spouseInside) kin = true;
            if (k.bloodKin && pp.bloodKin) kin = true;
            if (k.blood != BloodKind::None && pp.blood == k.blood) kin = true;
        }

        // The outfit's own admission (recruitment.json), field by field as for anyone; plain bandits have none.
        if (!bandits) {
            if (a.never) return no("never", a.neverWhy);
            if (!a.gate.empty() && !questReached(a.gate)) return no("gate", a.gateWhy.empty() ? "not yet" : a.gateWhy);
            if (a.turnedOnly != BloodKind::None && pp.blood != a.turnedOnly)
                return no("blood", a.turnedWhy.empty() ? "only those it turned" : a.turnedWhy);
            if (pp.blood != BloodKind::None && has(a.bloodNot, pp.blood)) return no("blood", a.bloodNotWhy.empty() ? "your blood bars you" : a.bloodNotWhy);
            if (!kin) {
                if (has(a.racesNot, pp.race)) return no("race", a.racesNotWhy.empty() ? a.racesWhy : a.racesNotWhy);
                if (!a.races.empty() && !has(a.races, pp.race)) {
                    const bool wife = a.spouseAnyRace && spouseInside;
                    // A rare exception (Galmar's outlanders) only for one deep in that faith's favour.
                    bool rare = false;
                    if (has(a.rareRaces, pp.race) && !a.rareFaith.empty())
                        for (const auto& p : outfits_)
                            if (p.power() && p.deity == a.rareFaith && p.awake && p.favour >= 50) rare = true;
                    if (!wife && !rare) return no("race", a.racesWhy.empty() ? "not of its people" : a.racesWhy);
                }
                if (!d->waives("homeHolds") && (!a.homeHolds.empty() || a.raceHolds.contains(pp.race)))
                    return no("home", a.homeWhy.empty() ? (a.racesWhy.empty() ? "not born to its ground" : a.racesWhy) : a.homeWhy);
            }
            if (a.bloodOnly && !d->waives("bloodOnly") && !spouseInside) return no("kin", a.bloodWhy.empty() ? "kin and in-laws only" : a.bloodWhy);
            // Faith: the Powers' favour stands for worship. A cult that converts the lost sets a trial instead.
            auto deityIn = [&](const std::vector<std::string>& list, const Outfit& p) {
                for (const auto& f : list) {
                    if (f == p.deity) return true;
                    if (f == "divines" && has(data_.divines, p.deity)) return true;
                    if (f == "princes" && has(data_.princes, p.deity)) return true;
                }
                return false;
            };
            // First what he keeps that they won't have, then whether he keeps what they want: two different refusals.
            if (!a.faithsNot.empty()) {
                const float bar = std::max(M::kDevotionBars, a.faithNotDevout * 100.0f);
                for (const auto& p : outfits_)
                    if (p.power() && p.awake && deityIn(a.faithsNot, p) && !has(d->faithsFine, p.deity) && p.favour >= bar) return no("faith", a.faithNotWhy.empty() ? "your faith bars you" : a.faithNotWhy);
                if (pp.talosAmulet && has(a.faithsNot, std::string("Talos"))) return no("faith", a.faithNotWhy.empty() ? "your faith bars you" : a.faithNotWhy);
            }
            if (!a.faiths.empty()) {
                bool keeps = false, devoutElsewhere = false;
                for (const auto& p : outfits_) {
                    if (!p.power() || p.deity.empty() || !p.awake) continue;
                    if (deityIn(a.faiths, p) && p.favour >= std::max(M::kWorship, a.minPiety * 100.0f)) keeps = true;
                    else if (!deityIn(a.faiths, p) && p.favour >= M::kDevotionBars) devoutElsewhere = true;
                }
                if (!keeps) {
                    if (!(a.converts && !devoutElsewhere && !d->trial.empty())) return no("devotion", a.faithWhy.empty() ? "not of its faith" : a.faithWhy);
                    trial = true;
                }
            }
            if (a.deeds) {
                std::uint32_t mine = 0;
                int kills = banditKills_;
                for (const auto& [id, n] : playerKillsOf_) kills += n;
                if (pp.murders > 0 || kills > 0) mine |= DKilled;
                if (pp.thefts + pp.pockets > 0) mine |= DTheft;
                if (pp.bounty > 0) mine |= DOutlaw;
                if (!(mine & a.deeds)) return no("deeds", a.deedWhy.empty() ? "nothing to show for yourself" : a.deedWhy);
            }
            if (a.sponsor) {
                // A member's word: one who thinks well of him, or owes him.
                bool vouched = false;
                for (PersonId id : roster(oid)) {
                    const Person& q = people_.at(id);
                    if (q.regard >= 30 || owed(Party::person(id), Party::player()) >= 20) vouched = true;
                }
                if (!vouched) {
                    if (d->trial.empty()) return no("sponsor", a.sponsorWhy.empty() ? "no one to vouch for you" : a.sponsorWhy);
                    trial = true;
                }
            }
            if (!a.test.empty()) {
                auto t = data_.membership.tests.find(a.test);
                if (t != data_.membership.tests.end()) {
                    int best = 0;
                    for (const auto& sk : t->second.skills)
                        if (auto it = pp.skills.find(sk); it != pp.skills.end()) best = std::max(best, it->second);
                    const float need = t->second.atBar0 + a.testBar * t->second.perBar;
                    if (best < need) return no("skills", a.testWhy.empty() ? "failed the test" : "failed " + a.testWhy);
                }
            }
            if (a.lawful) {
                bool stained = pp.bounty > 0;
                for (const auto& [k, m] : memberships_)
                    if (active(m.state) && outlawOutfit(membershipOutfit(k))) stained = true;
                if (stained) return no("lawful", "a price on your head");
            }
        }

        // The player's own factors.
        if (!d->bandMin.empty() || !d->bandMax.empty()) {
            const int score = d->trueScore || o == nullptr ? playerAlignment() : knownAlignment(o->holds);
            const auto& bands = data_.membership.bands;
            auto floorOf = [&](const std::string& n) {
                for (const auto& b : bands)
                    if (b.name == n) return b.min;
                return -1000;
            };
            auto ceilOf = [&](const std::string& n) {  // the next band up's floor, less one
                int above = 1001;
                for (const auto& b : bands) {
                    if (b.name == n) return above - 1;
                    above = b.min;
                }
                return 1000;
            };
            const bool low = !d->bandMin.empty() && score < floorOf(d->bandMin);
            const bool high = !d->bandMax.empty() && score > ceilOf(d->bandMax);
            if (low || high)
                return no("reputation", std::format("{} ({}: {})", d->bandWhy.empty() ? std::string("your reputation") : d->bandWhy, reputationBand(score), score));
        }
        if (o) {
            const float s = standing(oid, Party::player()) - o->playerHeat * 0.5f;
            if (s < d->minStanding) return no("standing", "they do not trust you");
        }
        const int kills = bandits ? banditKills_ : (playerKillsOf_.contains(oid) ? playerKillsOf_.at(oid) : 0);
        if (kills > d->maxKills) return no("kills", d->killsWhy.empty() ? "you have killed their own" : d->killsWhy);
        for (const auto& r : d->rivals) {
            bool in = has(pp.inFactions, r);
            if (auto it = memberships_.find(r); it != memberships_.end() && active(it->second.state)) in = true;
            for (const auto& [k, m] : memberships_)
                if (active(m.state) && membershipDef(k) && membershipDef(k)->outfit == r) in = true;
            const Outfit* ro = nullptr;
            for (const auto& x : outfits_)
                if (x.key == r) ro = &x;
            if (ro && !jobsOf(ro->id).playerGate.empty() && playerGateOpen(ro->id)) in = true;  // the game's questline
            if (in) {
                return no("rival", std::format("{} ({})", d->rivalWhy.empty() ? std::string("you serve a rival") : d->rivalWhy, ro ? ro->name : r));
            }
        }
        if (pp.level < d->minLevel) return no("level", std::format("level {} at least", d->minLevel));
        for (const auto& [sk, need] : d->skills) {
            auto it = pp.skills.find(sk);
            if (it == pp.skills.end() || it->second < need) return no("skills", d->skillsWhy.empty() ? std::format("{} {} at least", sk, need) : d->skillsWhy);
        }
        // A trial is set wherever the data names one and no sponsor spoke for him (or a cult must win him over).
        if (!d->trial.empty() && !bandits) {
            bool vouched = false;
            for (PersonId id : roster(oid)) {
                const Person& q = people_.at(id);
                if (q.regard >= 30 || owed(Party::person(id), Party::player()) >= 20) vouched = true;
            }
            if (!vouched) trial = true;
        }
        return true;
    }();
    if (reasonOut) *reasonOut = reason;
    if (whyOut) *whyOut = why;
    if (needsTrial) *needsTrial = ok && trial;
    return ok;
}

std::string World::refusalText(const std::string& key, const std::string& reason, const std::string& why) const {
    const MembershipDef* d = membershipDef(key);
    if (d)
        if (auto it = d->says.find(reason); it != d->says.end() && !it->second.empty()) return it->second;
    if (d && reason == "devotion")
        if (auto it = d->says.find("faith"); it != d->says.end() && !it->second.empty()) return it->second;
    const Outfit* o = outfit(membershipOutfit(key));
    const std::string name = o ? o->name : std::string("the bandits");
    return std::format("{} will not have you: {}.", cap(name), why.empty() ? std::string("they say no") : why);
}

// ---- joining ------------------------------------------------------------------------------------------------------

PersonId World::memberLeader(const Membership& m) const {
    if (m.chief != kNoPerson) return m.chief;
    const Outfit* o = outfit(membershipOutfit(m.key));
    return o ? o->leader : kNoPerson;
}

// Plain bandits: the chief of a lair in the player's hold (one of the world's outlaws, or a new one).
PersonId World::banditChief(Membership& m) {
    if (const Person* c = person(m.chief); c && c->active()) return m.chief;
    std::string hold = jobPlayerHold_;
    if (hold.empty() || hold == "Solstheim") hold = "Whiterun";
    std::vector<PersonId> pool;
    for (PersonId id : sortedIds(people_)) {  // id order: a loaded world walks it the same (world.h)
        const auto& p = people_.at(id);
        if (p.active() && p.calling.outlaw && p.outfit == kNoOutfit && (p.lastSeenHold == hold || p.homeHold == hold)) pool.push_back(id);
    }
    std::ranges::sort(pool);
    if (!pool.empty()) {
        m.chief = pool[static_cast<std::size_t>(memberRng_.range(0, static_cast<int>(pool.size()) - 1))];
    } else {
        static constexpr Race races[]{ Race::Nord, Race::Nord, Race::Imperial, Race::Breton, Race::Redguard, Race::Dunmer, Race::Orsimer };
        Person& c = createPerson(races[memberRng_.range(0, 6)], memberRng_.chance(0.2f), kNoOutfit, Tier::None, hold);
        c.calling.outlaw = true;
        c.lastSeenHold = hold;
        m.chief = c.id;
    }
    Person& c = people_.at(m.chief);
    if (c.calling.lair.empty())
        if (auto it = data_.recruit.lairs.find(hold); it != data_.recruit.lairs.end() && !it->second.empty())
            c.calling.lair = it->second[static_cast<std::size_t>(memberRng_.range(0, static_cast<int>(it->second.size()) - 1))];
    m.lair = c.calling.lair;
    return m.chief;
}

void World::memberJoin(Membership& m, const MembershipDef& d, const std::string& how) {
    m.state = MemberState::Member;
    m.rank = 0;
    m.since = m.rankSince = m.lastStipend = now_;
    m.giftsUpTo = 0;
    m.jobsDone = m.jobsFailed = m.failStreak = m.deeds = 0;
    m.trialJob = 0;
    m.barredUntil = 0;
    m.why.clear();
    m.alreadyIn = profile_.heldFactions;  // the game's own blood-kin, say: leaving never strips it
    const OutfitId oid = membershipOutfit(d.key);
    Outfit* o = outfit(oid);
    if (d.outfit.empty()) banditChief(m);
    std::string name = o ? o->name : std::string("the bandits");
    if (o) {
        o->playerHeat = std::min(o->playerHeat, M::kHeatCapOnJoin);
        // The outfit's foes hear of it: those at war with it, and those who hate it.
        std::vector<std::string> foes;
        for (auto& x : outfits_) {
            if (x.id == oid || !x.present()) continue;
            bool war = false;
            for (const auto& w : wars_)
                if (w.running() && ((w.attacker == oid && w.defender == x.id) || (w.attacker == x.id && w.defender == oid))) war = true;
            if (!war && jobFeeling(oid, x.id) > M::kEnemyRelation) continue;
            x.playerHeat = std::min(100.0f, x.playerHeat + M::kEnemyHeatOnJoin);
            if (foes.size() < 3) foes.push_back(x.name);
        }
        if (!foes.empty()) {
            std::string list = foes.front();
            for (std::size_t i = 1; i < foes.size(); ++i) list += (i + 1 == foes.size() ? " and " : ", ") + foes[i];
            log(EventKind::Grudge, std::format("Word went round that you joined {}: {} count you among their enemies now.", name, list), {}, oid, kNoOutfit, {}, true);
        }
    }
    const MemberRank& r = d.ranks.front();
    log(EventKind::Joined, std::format("You joined {} ({}){}.", name, r.title, how.empty() ? "" : ", " + how), { m.sponsor, m.chief }, oid, kNoOutfit,
        jobPlayerHold_, true);
    if (membershipHooks_.onChange) membershipHooks_.onChange(m.key, m);
}

JoinAnswer World::askToJoin(const std::string& key, PersonId recruiter) {
    JoinAnswer ans;
    const MembershipDef* d = membershipDef(key);
    if (!d || !data_.membership.loaded) {
        ans.refused = true;
        ans.reason = "never";
        ans.text = "No one here takes on outsiders.";
        return ans;
    }
    std::string reason, why;
    bool trial = false;
    if (!settings_.membershipEnabled) {
        ans.refused = true;
        ans.reason = "never";
        ans.text = "No one here takes on outsiders.";
        return ans;
    }
    if (!playerAdmissible(key, &reason, &why, &trial)) {
        ans.refused = true;
        ans.reason = reason;
        ans.text = reason == "member" ? std::string("You are one of them already.")
                   : reason == "trial" ? std::string("Your trial stands. See it done.")
                                       : refusalText(key, reason, why);
        log(EventKind::PlayerDeed, std::format("{} turned you away: {}.", cap(outfit(membershipOutfit(key)) ? outfit(membershipOutfit(key))->name : std::string("the bandits")), why),
            { recruiter }, membershipOutfit(key), kNoOutfit, jobPlayerHold_, false);
        return ans;
    }
    Membership& m = memberships_[key];
    m.key = key;
    m.sponsor = recruiter;
    if (trial && settings_.memberTrials) {
        // The leader's own test: one of the trial jobs, against a real target.
        std::vector<std::string> types = d->trial;
        while (!types.empty()) {
            const auto i = static_cast<std::size_t>(memberRng_.range(0, static_cast<int>(types.size()) - 1));
            m.state = MemberState::Trial;  // offerMemberJob reads the trial's rank (0)
            m.rank = 0;
            if (auto id = offerMemberJob(key, types[i], true)) {
                m.trialJob = *id;
                ans.trial = true;
                ans.trialJob = *id;
                for (auto& j : playerJobs_)
                    if (j.id == *id) {
                        // Set in person, by whoever he asked: it starts now.
                        j.state = JobState::Active;
                        j.presented = true;
                        j.inPerson = true;
                        j.deadline = now_ + std::int64_t{ rules::jobs::kJobDeadlineDays } * kHoursPerDay;
                        const JobType* t = data_.jobs.type(j.type);
                        if (t && !t->carry.empty()) payouts_.push_back({ j.id, 0, t->carry, std::format("You are handed {}.", t->carryName), t->carryCount });
                        ans.text = std::format("{}\n\nYour trial: {}.", d->trialWhy.empty() ? std::string("Prove yourself first.") : cap(d->trialWhy), jobText(j));
                    }
                log(EventKind::PlayerDeed, std::format("You asked to join {}; the trial set for you: {}.", outfit(membershipOutfit(key)) ? outfit(membershipOutfit(key))->name : std::string("the bandits"),
                                                       ans.text.substr(ans.text.rfind(": ") + 2)),
                    { recruiter }, membershipOutfit(key), kNoOutfit, jobPlayerHold_, true);
                return ans;
            }
            types.erase(types.begin() + static_cast<std::ptrdiff_t>(i));
        }
        // No task to be had now (no target the game could place): ask again later.
        memberships_.erase(key);
        ans.refused = true;
        ans.reason = "notask";
        ans.text = "There is no task to prove you on just now. Come back in a few days.";
        return ans;
    }
    memberJoin(m, *d, recruiter != kNoPerson && person(recruiter) ? std::format("taken on by {}", person(recruiter)->displayName()) : std::string{});
    ans.joined = true;
    ans.text = d->welcome.empty() ? std::format("You are one of them now: {}.", d->ranks.front().title) : d->welcome;
    return ans;
}

bool World::leaveMembership(const std::string& key) {
    auto it = memberships_.find(key);
    if (it == memberships_.end() || (!active(it->second.state) && it->second.state != MemberState::Trial)) return false;
    Membership& m = it->second;
    const bool wasTrial = m.state == MemberState::Trial;
    m.state = MemberState::Left;
    m.barredUntil = now_ + std::int64_t{ M::kLeftBarDays } * kHoursPerDay;
    m.why = "you walked out on them";
    for (auto& j : playerJobs_)
        for (const auto& mj : memberJobs_)
            if (mj.job == j.id && mj.key == key && (j.state == JobState::Active || j.state == JobState::Offered)) j.state = JobState::Expired;
    std::erase_if(memberJobs_, [&](const MemberJob& mj) { return mj.key == key; });
    const Outfit* o = outfit(membershipOutfit(key));
    log(EventKind::Deserted, std::format("You {} {}.", wasTrial ? "gave up your trial for" : "left", o ? o->name : std::string("the bandits")), {}, o ? o->id : kNoOutfit, kNoOutfit,
        jobPlayerHold_, true);
    if (membershipHooks_.onChange) membershipHooks_.onChange(key, m);
    return true;
}

bool World::debugJoin(const std::string& key) {
    const MembershipDef* d = membershipDef(key);
    if (!d || d->ranks.empty()) return false;
    const Outfit* o = outfit(membershipOutfit(key));
    if (!d->outfit.empty() && (!o || !o->alive || o->away())) return false;
    if (const Membership* m = membership(key); m && active(m->state)) return false;
    Membership& m = memberships_[key];
    const JobId trial = m.state == MemberState::Trial ? m.trialJob : 0;
    m.key = key;
    memberJoin(m, *d, "by the debug page");
    if (trial)  // nothing left to prove
        for (auto& j : playerJobs_)
            if (j.id == trial && (j.state == JobState::Active || j.state == JobState::Offered)) j.state = JobState::Expired;
    return true;
}

std::vector<std::pair<std::string, std::string>> World::joinable() const {
    std::vector<std::pair<std::string, std::string>> out;
    for (const auto& [key, d] : data_.membership.defs) {
        const Outfit* o = outfit(membershipOutfit(key));
        if (d.ranks.empty() || (!d.outfit.empty() && (!o || !o->alive || o->away()))) continue;
        if (const Membership* m = membership(key); m && active(m->state)) continue;
        out.emplace_back(key, o ? o->name : std::string("the bandits"));
    }
    return out;
}

// ---- standing in the outfit ---------------------------------------------------------------------------------------

const Membership* World::membership(const std::string& key) const {
    auto it = memberships_.find(key);
    return it == memberships_.end() ? nullptr : &it->second;
}

bool World::memberOf(OutfitId o) const { return memberRank(o) >= 0; }

int World::memberRank(OutfitId o) const {
    if (o == kNoOutfit) return -1;
    for (const auto& [k, m] : memberships_)
        if (active(m.state) && membershipOutfit(k) == o) return m.rank;
    return -1;
}

float World::memberStanding(OutfitId o) const {
    if (o == kNoOutfit) return 0;
    for (const auto& [k, m] : memberships_) {
        if (!active(m.state) || membershipOutfit(k) != o) continue;
        return m.state == MemberState::Leader ? M::kLeaderStanding : M::kStandingBase + M::kStandingPerRank * static_cast<float>(m.rank);
    }
    return 0;
}

std::string World::memberTitle(const std::string& key) const {
    const Membership* m = membership(key);
    const MembershipDef* d = membershipDef(key);
    if (!m || !d || !active(m->state)) return {};
    const MemberRank& r = d->ranks[static_cast<std::size_t>(std::clamp(m->rank, 0, static_cast<int>(d->ranks.size()) - 1))];
    const std::string title = profile_.female && !r.female.empty() ? r.female : r.title;
    const Outfit* o = outfit(membershipOutfit(key));
    return std::format("{} of {}", title, o ? o->name : std::string("the bandits"));
}

void World::memberPromote(Membership& m, const MembershipDef& d) {
    const int top = topRank(d);
    const OutfitId oid = membershipOutfit(m.key);
    const Outfit* o = outfit(oid);
    while (m.rank < top) {
        const MemberRank& next = d.ranks[static_cast<std::size_t>(m.rank + 1)];
        const float s = o ? standing(oid, Party::player()) - o->playerHeat * 0.5f + memberStanding(oid) - (M::kStandingBase + M::kStandingPerRank * m.rank) : 0.0f;
        if (m.jobsDone < next.jobs || m.deeds < next.deeds || (o && s < next.standing)) break;
        ++m.rank;
        m.rankSince = now_;
        m.failStreak = 0;
        const std::string title = profile_.female && !next.female.empty() ? next.female : next.title;
        const Person* lead = person(memberLeader(m));
        log(EventKind::Promotion, std::format("{} raised you to {} of {}.", lead ? lead->displayName() : cap(o ? o->name : std::string("the chief")), title,
                                              o ? o->name : std::string("the bandits")),
            { lead ? lead->id : kNoPerson }, oid, kNoOutfit, {}, true);
        if (m.giftsUpTo < m.rank) {
            for (int r = m.giftsUpTo + 1; r <= m.rank; ++r)
                if (const std::string& g = d.ranks[static_cast<std::size_t>(r)].gift; !g.empty())
                    payouts_.push_back({ 0, 0, g, std::format("{} gives you the {}'s due.", lead ? lead->displayName() : std::string("The chief"), title), 1 });
            m.giftsUpTo = m.rank;
        }
        if (membershipHooks_.onChange) membershipHooks_.onChange(m.key, m);
    }
}

void World::memberExpel(Membership& m, const std::string& why, bool forGood) {
    const OutfitId oid = membershipOutfit(m.key);
    const Outfit* o = outfit(oid);
    const bool wasLeader = m.state == MemberState::Leader;
    m.state = MemberState::Expelled;
    m.why = why;
    m.barredUntil = forGood ? -1 : now_ + std::int64_t{ M::kExpelBarDays } * kHoursPerDay;
    for (auto& j : playerJobs_)
        for (const auto& mj : memberJobs_)
            if (mj.job == j.id && mj.key == m.key && (j.state == JobState::Active || j.state == JobState::Offered)) j.state = JobState::Expired;
    std::erase_if(memberJobs_, [&](const MemberJob& mj) { return mj.key == m.key; });
    if (Outfit* x = outfit(oid); x && forGood) x->playerHeat = std::min(100.0f, x->playerHeat + 30.0f);
    log(EventKind::Betrayal, std::format("{} {} you: {}.", cap(o ? o->name : std::string("the bandits")), wasLeader ? "cast down and threw out" : "threw out", why), {}, oid, kNoOutfit,
        jobPlayerHold_, true);
    if (membershipHooks_.onChange) membershipHooks_.onChange(m.key, m);
}

void World::memberLeads(Membership& m, const MembershipDef& d, const std::string& how) {
    m.state = MemberState::Leader;
    m.rank = static_cast<int>(d.ranks.size()) - 1;
    m.rankSince = now_;
    m.challengeJob = 0;
    const Outfit* o = outfit(membershipOutfit(m.key));
    if (d.outfit.empty()) m.chief = kNoPerson;  // the lair is his
    const MemberRank& r = d.ranks.back();
    log(EventKind::NewLeader, std::format("You lead {} now, {} ({}).", o ? o->name : std::string("the bandits of " + (m.lair.empty() ? std::string("the lair") : m.lair)),
                                          how, profile_.female && !r.female.empty() ? r.female : r.title),
        {}, o ? o->id : kNoOutfit, kNoOutfit, {}, true);
    if (membershipHooks_.onChange) membershipHooks_.onChange(m.key, m);
}

// ---- the leader's jobs ------------------------------------------------------------------------------------------------

std::optional<JobId> World::offerMemberJob(const std::string& key, const std::string& type, bool trial) {
    const MembershipDef* d = membershipDef(key);
    const JobType* t = data_.jobs.type(type);
    auto mit = memberships_.find(key);
    if (!d || !t || mit == memberships_.end() || t->objective == JobObjective::None || t->plan != JobPlan::None) return std::nullopt;
    if (t->objective == JobObjective::Escort && t->target == JobTarget::None) return std::nullopt;
    Membership& m = mit->second;
    const OutfitId oid = membershipOutfit(key);
    Outfit* e = outfit(oid);
    if (!d->outfit.empty() && (!e || !e->present())) return std::nullopt;
    Contract probe;
    probe.type = type;
    probe.employer = oid;
    auto heldIn = [&](const Person& p) {
        if (!p.lastSeenHold.empty()) return p.lastSeenHold;
        if (!p.homeHold.empty()) return p.homeHold;
        const Outfit* o = outfit(p.outfit);
        return o && !o->holds.empty() ? o->holds.front() : std::string{};
    };
    const std::string escortDest = t->objective == JobObjective::Escort && e && !e->holds.empty() ? e->holds.front() : std::string{};
    for (int tries = 0;; ++tries) {
        probe.targetPerson = kNoPerson;
        probe.targetOutfit = kNoOutfit;
        probe.targetCamp = probe.targetPlace = -1;
        if (!pickTarget(probe, *t, true)) return std::nullopt;
        const Person* tp = person(probe.targetPerson);
        if (escortDest.empty() || !tp || heldIn(*tp) != escortDest || tries >= 8) break;
    }
    if (oid != kNoOutfit && probe.targetOutfit == oid && !helps(*t)) return std::nullopt;  // never against his own
    if (probe.targetPerson != kNoPerson && probe.targetPerson == memberLeader(m)) return std::nullopt;
    const float mult = trial ? 1.0f : M::kPayMemberBonus * (1.0f + M::kPayPerRank * static_cast<float>(m.rank));
    const float name = jobPayScale(oid, nullptr, *t);
    int reward = static_cast<int>(static_cast<float>(memberRng_.range(t->payMin, t->payMax)) * mult * name);
    if (e) {
        if (!trial && e->money < reward / 2) return std::nullopt;  // a trial is set for honour, not coin: it pays what there is
        reward = std::min(reward, e->money);
    }
    PlayerJob j;
    j.type = type;
    j.employer = oid;
    j.difficulty = t->difficulty;
    j.targetPerson = probe.targetPerson;
    j.targetOutfit = probe.targetOutfit;
    j.targetCamp = probe.targetCamp;
    j.targetPlace = probe.targetPlace;
    j.reward = std::max(10, reward);
    j.payPct = static_cast<int>(std::lround(100.0f * name)) - 100;
    j.offered = now_;
    if (const Person* p = person(j.targetPerson)) {
        j.hold = heldIn(*p);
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
    if (t->objective == JobObjective::Escort) {
        j.escortee = j.targetPerson;
        j.dest = e && !e->holds.empty() ? e->holds.front() : std::string{};
        if (j.dest.empty() || j.hold.empty() || j.hold == j.dest) return std::nullopt;
    }
    if (e && !jobsOf(oid).items.empty() && memberRng_.chance(0.25f + 0.1f * static_cast<float>(m.rank))) j.item = jobsOf(oid).items[static_cast<std::size_t>(memberRng_.range(0, static_cast<int>(jobsOf(oid).items.size()) - 1))];
    // The leader's own job. He brings it himself when the game can put him in front of the player; a lore leader (met
    // only in the game's quests) or one the game cannot place sends an officer with his word.
    const PersonId lead = d->outfit.empty() ? banditChief(m) : memberLeader(m);
    PersonId giver = kNoPerson;
    if (const Person* L = person(lead); L && L->active() && !untouchable(*L) && (!e || e->loreLeader.empty()) && L->gameBase != 0) giver = lead;
    if (giver == kNoPerson && e)
        for (PersonId id : roster(oid)) {
            const Person& p = people_.at(id);
            if (untouchable(p) || id == lead) continue;
            if (giver == kNoPerson || (p.gameBase != 0 && people_.at(giver).gameBase == 0) || (p.tier < people_.at(giver).tier && (p.gameBase != 0) == (people_.at(giver).gameBase != 0)))
                giver = id;
        }
    if (d->outfit.empty()) {
        // Plain bandits: no outfit pays; the chief himself asks it, and pays it out of the lair's take.
        j.client = lead;
        giver = lead;
    }
    j.giver = giver;
    j.id = nextJobId_++;
    if (jobHooks_.sendByLetter && !trial && jobHooks_.sendByLetter(j)) j.byLetter = true;
    playerJobs_.push_back(std::move(j));
    memberJobs_.push_back({ playerJobs_.back().id, key, trial, false, m.rank });
    memberJobNext_[key] = now_ + std::int64_t{ M::kJobCooldownDays } * kHoursPerDay;
    return playerJobs_.back().id;
}

std::string World::memberJobWhy(JobId id) const {
    for (const auto& mj : memberJobs_) {
        if (mj.job != id) continue;
        const MembershipDef* d = membershipDef(mj.key);
        const Outfit* o = outfit(membershipOutfit(mj.key));
        const std::string name = o ? o->name : std::string("the bandits");
        if (mj.trial) return std::format("your trial for {}{}", name, d && !d->trialWhy.empty() ? ": " + d->trialWhy : "");
        if (mj.challenge) return std::format("the challenge for the leadership of {}", name);
        const Membership* m = membership(mj.key);
        const Person* lead = m ? person(memberLeader(*m)) : nullptr;
        return std::format("{}'s own orders, for a {}", lead ? lead->displayName() : std::string("the leader"), m ? memberTitle(mj.key) : name);
    }
    return {};
}

std::optional<JobId> World::challengeLeader(const std::string& key) {
    const MembershipDef* d = membershipDef(key);
    auto it = memberships_.find(key);
    if (!d || it == memberships_.end()) return std::nullopt;
    Membership& m = it->second;
    if (!settings_.memberSuccession || m.state != MemberState::Member || m.rank < topRank(*d) || m.challengeJob) return std::nullopt;
    if (d->succession != Succession::Duel && d->succession != Succession::Force) return std::nullopt;
    const OutfitId oid = membershipOutfit(key);
    const PersonId lead = d->outfit.empty() ? banditChief(m) : memberLeader(m);
    const Person* L = person(lead);
    if (!L || !L->active()) return std::nullopt;
    // The game's own chief (Burguk, Larak...) is a unique man in his own hall: the player fights him there, and his death
    // in game reaches the sim by name (loreLeaderNamed). Anyone else is put in the player's path like any job's mark.
    const bool gameChief = untouchable(*L);
    if (!gameChief && jobsNeedPlaceable && L->gameBase == 0) return std::nullopt;
    PlayerJob j;
    j.type = data_.jobs.type("contract") ? "contract" : "bounty";
    if (!data_.jobs.type(j.type)) return std::nullopt;
    j.employer = oid;
    j.targetPerson = lead;
    j.targetOutfit = oid;
    j.hold = !L->lastSeenHold.empty() ? L->lastSeenHold : L->homeHold;
    j.reward = 0;
    j.offered = now_;
    j.presented = true;
    j.inPerson = true;
    j.state = JobState::Active;
    j.deadline = now_ + std::int64_t{ M::kChallengeDays } * kHoursPerDay;
    if (gameChief) j.markPlaced = std::numeric_limits<std::int64_t>::max() / 4;  // never placed: he waits in his hall
    j.id = nextJobId_++;
    m.challengeJob = j.id;
    playerJobs_.push_back(j);
    memberJobs_.push_back({ j.id, key, false, true, m.rank });
    const Outfit* o = outfit(oid);
    log(EventKind::Duel,
        d->succession == Succession::Duel
            ? std::format("You challenged {} for the leadership of {}, by the Code of Malacath.", L->displayName(), o ? o->name : std::string("the lair"))
            : std::format("You moved against {} to take {} by force.", L->displayName(), o ? o->name : std::string("the lair")),
        { lead }, oid, kNoOutfit, j.hold, true);
    return j.id;
}

void World::membershipTick() {
    for (auto it = memberJobs_.begin(); it != memberJobs_.end();) {
        const PlayerJob* j = nullptr;
        for (const auto& pj : playerJobs_)
            if (pj.id == it->job) j = &pj;
        auto mit = memberships_.find(it->key);
        const MembershipDef* d = membershipDef(it->key);
        if (!j || mit == memberships_.end() || !d) {
            it = memberJobs_.erase(it);
            continue;
        }
        if (j->state == JobState::Offered || j->state == JobState::Active) {
            ++it;
            continue;
        }
        Membership& m = mit->second;
        const MemberJob mj = *it;
        it = memberJobs_.erase(it);
        const bool done = j->state == JobState::Done;
        const bool failed = j->state == JobState::Failed || j->state == JobState::Refused || j->state == JobState::Betrayed;
        if (mj.challenge) {
            m.challengeJob = 0;
            if (done && m.state == MemberState::Member) memberLeads(m, *d, d->succession == Succession::Duel ? "by the Code of Malacath" : "by force");
            continue;
        }
        if (mj.trial) {
            if (m.state != MemberState::Trial) continue;
            if (done) {
                memberJoin(m, *d, "after the trial");
            } else {
                m.state = MemberState::Left;
                m.barredUntil = now_ + std::int64_t{ 7 } * kHoursPerDay;
                m.why = "you failed your trial";
                log(EventKind::JobFailed, std::format("You failed your trial for {}.", outfit(membershipOutfit(m.key)) ? outfit(membershipOutfit(m.key))->name : std::string("the bandits")),
                    {}, membershipOutfit(m.key), kNoOutfit, {}, true);
            }
            continue;
        }
        if (!active(m.state)) continue;
        if (done) {
            ++m.jobsDone;
            m.failStreak = 0;
            memberPromote(m, *d);
        } else if (failed) {
            ++m.jobsFailed;
            ++m.failStreak;
            if (m.failStreak >= M::kExpelFailStreak || (m.rank == 0 && m.failStreak >= M::kDemoteFailStreak)) {
                memberExpel(m, "you failed them once too often", false);
            } else if (m.failStreak >= M::kDemoteFailStreak && m.rank > 0 && m.state == MemberState::Member) {
                --m.rank;
                m.rankSince = now_;
                const MemberRank& r = d->ranks[static_cast<std::size_t>(m.rank)];
                log(EventKind::Promotion, std::format("You were put back to {} of {} for failing them.", profile_.female && !r.female.empty() ? r.female : r.title,
                                                      outfit(membershipOutfit(m.key)) ? outfit(membershipOutfit(m.key))->name : std::string("the bandits")),
                    {}, membershipOutfit(m.key), kNoOutfit, {}, true);
                if (membershipHooks_.onChange) membershipHooks_.onChange(m.key, m);
            }
        }
    }
    // Betrayal: work finished for someone else against his own outfit.
    for (const auto& j : playerJobs_) {
        if (j.id <= jobsSeenUpTo_) continue;
        if (j.state == JobState::Offered || j.state == JobState::Active) continue;
        if (j.id == jobsSeenUpTo_ + 1) jobsSeenUpTo_ = j.id;
        if (j.state != JobState::Done || j.targetOutfit == kNoOutfit || j.employer == j.targetOutfit) continue;
        const JobType* t = data_.jobs.type(j.type);
        if (!t || helps(*t)) continue;
        for (auto& [k, m] : memberships_)
            if (active(m.state) && membershipOutfit(k) == j.targetOutfit && j.offered >= m.since)
                memberExpel(m, std::format("you did {}'s work against them", jobBoss(j)), true);
    }
}

// ---- the daily round --------------------------------------------------------------------------------------------------

void World::membershipDaily() {
    if (!data_.membership.loaded || !settings_.membershipEnabled) return;
    membershipTick();
    for (auto& [key, m] : memberships_) {
        const MembershipDef* d = membershipDef(key);
        if (!d) continue;
        if (m.state == MemberState::Trial && m.trialJob == 0) m.state = MemberState::Left;
        if (!active(m.state)) continue;
        const OutfitId oid = membershipOutfit(key);
        Outfit* o = outfit(oid);
        if (!d->outfit.empty()) {
            if (!o || !o->alive) {
                m.state = MemberState::Left;
                m.why = "they are no more";
                log(EventKind::PlayerDeed, std::format("{} is no more, and you with it are nobody's man.", o ? cap(o->name) : std::string("Your outfit")), {}, oid, kNoOutfit, {}, true);
                if (membershipHooks_.onChange) membershipHooks_.onChange(key, m);
                continue;
            }
            if (o->away()) continue;  // gone abroad: nothing asked of him, nothing paid
            if (o->playerHeat >= M::kExpelHeat) {
                memberExpel(m, "you made yourself their enemy", false);
                continue;
            }
        }
        // A rival's colours, taken in the game's own questline or here: out.
        bool rival = false;
        std::string rivalName;
        for (const auto& r : d->rivals) {
            bool in = has(profile_.inFactions, r);
            if (const Outfit* ro = outfitByKey(r); ro && !jobsOf(ro->id).playerGate.empty() && playerGateOpen(ro->id)) in = true;
            for (const auto& [k2, m2] : memberships_)
                if (k2 != key && active(m2.state) && membershipDef(k2) && membershipDef(k2)->outfit == r) in = true;
            if (in && !rival) {
                rival = true;
                const Outfit* ro = outfitByKey(r);
                rivalName = ro ? ro->name : r;
            }
        }
        if (rival) {
            memberExpel(m, std::format("you went over to {}", rivalName), true);
            continue;
        }
        memberPromote(m, *d);
        // A week's pay: the rank's stipend, or the leader's share of the coin.
        if (now_ - m.lastStipend >= std::int64_t{ M::kStipendDays } * kHoursPerDay) {
            m.lastStipend = now_;
            int pay = d->ranks[static_cast<std::size_t>(std::clamp(m.rank, 0, static_cast<int>(d->ranks.size()) - 1))].stipend;
            if (m.state == MemberState::Leader) pay = o ? std::min(M::kLeaderShareMax, static_cast<int>(static_cast<float>(o->money) * M::kLeaderShare)) : 150;
            if (o) pay = std::min(pay, o->money / 2);
            if (pay > 0) {
                if (o) o->money -= pay;
                payouts_.push_back({ 0, pay, {}, std::format("Your {} from {}: {} septims.", m.state == MemberState::Leader ? "share" : "pay", o ? o->name : std::string("the lair"), pay) });
            }
        }
        if (m.state == MemberState::Leader) continue;  // he gives the orders now
        // The leader's work: harder and better paid as he rises.
        if (auto nx = memberJobNext_.find(key); nx != memberJobNext_.end() && nx->second > now_) continue;
        bool open = false;
        for (const auto& mj : memberJobs_) open = open || mj.key == key;
        int activeJobs = 0;
        for (const auto& j : playerJobs_) activeJobs += j.state == JobState::Active;
        if (open || activeJobs >= rules::jobs::kMaxActivePlayerJobs || !memberRng_.chance(M::kJobChancePerDay * settings_.memberJobRate)) continue;
        std::vector<std::string> types;
        for (const auto& [type, least] : d->jobs)
            if (least <= m.rank) types.push_back(type);
        // The hardest work open to his rank first, now and then.
        std::ranges::sort(types, [&](const std::string& a, const std::string& b) { return d->jobs.at(a) > d->jobs.at(b) || (d->jobs.at(a) == d->jobs.at(b) && a < b); });
        while (!types.empty()) {
            const std::size_t i = memberRng_.chance(0.5f) ? 0 : static_cast<std::size_t>(memberRng_.range(0, static_cast<int>(types.size()) - 1));
            if (offerMemberJob(key, types[i])) break;
            types.erase(types.begin() + static_cast<std::ptrdiff_t>(i));
        }
    }
}

// ---- deaths --------------------------------------------------------------------------------------------------------

void World::membershipOnKill(OutfitId victimOutfit, const Person* victim) {
    if (victimOutfit != kNoOutfit) ++playerKillsOf_[victimOutfit];
    else if (victim && victim->calling.outlaw) ++banditKills_;
    for (auto& [key, m] : memberships_) {
        if (!active(m.state)) continue;
        const OutfitId oid = membershipOutfit(key);
        const bool chiefsMan = victim && m.chief != kNoPerson && victim->id == m.chief;
        if ((oid != kNoOutfit && victimOutfit == oid) || chiefsMan) {
            // One of his own: the challenge, if this is the leader he was set against; else betrayal.
            bool challenged = false;
            if (victim)
                for (const auto& j : playerJobs_)
                    if (j.id == m.challengeJob && j.targetPerson == victim->id) challenged = true;
            if (!challenged) memberExpel(m, victim ? std::format("you killed {}, one of your own", victim->displayName()) : std::string("you killed one of your own"), true);
            continue;
        }
        if (victimOutfit == kNoOutfit) continue;
        if (oid == kNoOutfit) {  // plain bandits: the law's men are the enemy
            if (!outlawOutfit(victimOutfit)) ++m.deeds;
            continue;
        }
        bool war = false;
        for (const auto& w : wars_)
            if (w.running() && ((w.attacker == oid && w.defender == victimOutfit) || (w.attacker == victimOutfit && w.defender == oid))) war = true;
        if (war || jobFeeling(oid, victimOutfit) <= M::kEnemyRelation) ++m.deeds;
    }
}

void World::membershipOnDeath(PersonId victim, bool byPlayer) {
    const Person* p = person(victim);
    if (!p) return;
    if (byPlayer) membershipOnKill(p->outfit, p);
    // The seat falls empty: an outfit that appoints its leader may name the player, if he stands at the top.
    for (auto& [key, m] : memberships_) {
        if (m.state != MemberState::Member) continue;
        const MembershipDef* d = membershipDef(key);
        if (!d || !settings_.memberSuccession || d->succession != Succession::Appointment || m.rank < topRank(*d)) continue;
        const OutfitId oid = membershipOutfit(key);
        const Outfit* o = outfit(oid);
        if (!o || p->outfit != oid || p->tier != Tier::Leader) continue;
        const float s = standing(oid, Party::player()) - o->playerHeat * 0.5f;
        if (s + M::kStandingBase < M::kAppointStanding) continue;
        memberLeads(m, *d, std::format("named to {}'s seat", p->displayName()));
    }
    // A bandit chief dead by another hand: the lair picks a new one.
    for (auto& [key, m] : memberships_)
        if (m.chief == victim && !byPlayer) m.chief = kNoPerson;
}

// ---- talking to people ------------------------------------------------------------------------------------------------

std::optional<MembershipPrompt> World::membershipPrompt(PersonId spokeTo) const {
    const Person* p = person(spokeTo);
    if (!p || !p->active() || !data_.membership.loaded || !settings_.membershipEnabled) return std::nullopt;
    for (const auto& [key, d] : data_.membership.defs) {
        const OutfitId oid = membershipOutfit(key);
        const bool bandit = d.outfit.empty();
        if (bandit ? !(p->calling.outlaw && p->outfit == kNoOutfit) : (oid == kNoOutfit || p->outfit != oid)) continue;
        const Outfit* o = outfit(oid);
        const std::string name = o ? o->name : std::string("the bandits");
        MembershipPrompt pr;
        pr.key = key;
        pr.name = name;
        pr.speaker = p->displayName();
        const Membership* m = membership(key);
        if (m && settings_.memberSuccession && m->state == MemberState::Member && m->rank >= topRank(d) && !m->challengeJob &&
            (d.succession == Succession::Duel || d.succession == Succession::Force) && spokeTo == memberLeader(*m)) {
            pr.challenge = true;
            pr.text = d.succession == Succession::Duel ? std::format("Challenge {} for the leadership of {}, by the Code of Malacath?", pr.speaker, name)
                                                       : std::format("Take {} from {} by force?", name, pr.speaker);
            return pr;
        }
        if (m && (active(m->state) || m->state == MemberState::Trial)) continue;
        // Who hears a request to join: its leader and officers (a lair's chief, for plain bandits).
        if (!bandit && p->tier > Tier::Lieutenant) continue;
        pr.text = std::format("Ask {} to take you into {}?", pr.speaker, name);
        return pr;
    }
    return std::nullopt;
}

// ---- views for the game ---------------------------------------------------------------------------------------------

std::vector<MembershipView> World::membershipViews() const {
    std::vector<MembershipView> out;
    for (const auto& [key, m] : memberships_) {
        const MembershipDef* d = membershipDef(key);
        if (!d) continue;
        MembershipView v;
        v.key = key;
        const Outfit* o = outfit(membershipOutfit(key));
        v.name = o ? o->name : std::string("the bandits");
        v.outfitKey = d->outfit;
        v.state = std::string(toString(m.state));
        if (const Person* L = person(memberLeader(m))) v.leader = L->displayName();
        if (m.state == MemberState::Leader) v.leader = "you";
        v.rank = m.rank;
        v.ranks = static_cast<int>(d->ranks.size());
        const MemberRank& r = d->ranks[static_cast<std::size_t>(std::clamp(m.rank, 0, v.ranks - 1))];
        v.rankTitle = profile_.female && !r.female.empty() ? r.female : r.title;
        v.stipend = r.stipend;
        v.jobsDone = m.jobsDone;
        v.succession = std::string(toString(d->succession));
        v.in = active(m.state);
        v.trial = m.state == MemberState::Trial;
        std::string perks;
        for (int i = 0; i <= std::min(m.rank, v.ranks - 1); ++i)
            if (!d->ranks[static_cast<std::size_t>(i)].perk.empty()) perks += (perks.empty() ? "" : "; ") + d->ranks[static_cast<std::size_t>(i)].perk;
        if (!d->safeHouses.empty() && active(m.state)) {
            std::string sh = d->safeHouses.front();
            for (std::size_t i = 1; i < d->safeHouses.size(); ++i) sh += ", " + d->safeHouses[i];
            perks += (perks.empty() ? "safe houses: " : "; safe houses: ") + sh;
        }
        v.perks = perks;
        if (m.state == MemberState::Member && m.rank < topRank(*d)) {
            const MemberRank& n = d->ranks[static_cast<std::size_t>(m.rank + 1)];
            v.nextTitle = profile_.female && !n.female.empty() ? n.female : n.title;
            v.nextNeeds = std::format("{} of the leader's jobs (done {}){}", n.jobs, m.jobsDone, n.deeds ? std::format(", {} of their enemies (killed {})", n.deeds, m.deeds) : "");
        } else if (m.state == MemberState::Member && (d->succession == Succession::Duel || d->succession == Succession::Force)) {
            v.nextTitle = d->ranks.back().title;
            v.nextNeeds = d->succession == Succession::Duel ? "challenge the leader by the Code of Malacath" : "take the leadership by force";
        } else if (m.state == MemberState::Member && d->succession == Succession::Appointment) {
            v.nextNeeds = "the leader's seat, should it fall empty";
        } else if (!active(m.state) && !m.why.empty()) {
            v.nextNeeds = m.why;
        }
        out.push_back(std::move(v));
    }
    return out;
}

std::vector<MemberFaction> World::memberFactions() const {
    std::map<std::string, MemberFaction> out;
    auto factionsOf = [&](const MembershipDef& d) {
        if (!d.gameFactions.empty()) return d.gameFactions;
        const Outfit* o = outfit(membershipOutfit(d.key));
        return o && !o->gameFactions.empty() ? std::vector<std::string>{ o->gameFactions.front() } : std::vector<std::string>{};
    };
    for (const auto& [key, m] : memberships_) {
        const MembershipDef* d = membershipDef(key);
        if (!d || m.state == MemberState::Trial) continue;
        for (const auto& f : factionsOf(*d)) {
            if (active(m.state)) {
                out[f] = { f, 0, true };
            } else if (!out.contains(f) && !has(m.alreadyIn, f)) {
                out[f] = { f, -1, false };
            }
        }
    }
    std::vector<MemberFaction> v;
    for (auto& [f, mf] : out) v.push_back(mf);
    return v;
}

// ---- persistence ---------------------------------------------------------------------------------------------------

void World::membershipToJson(json& root) const {
    json j = json::object();
    json ms = json::object();
    for (const auto& [key, m] : memberships_)
        ms[key] = { { "st", static_cast<int>(m.state) }, { "rank", m.rank }, { "done", m.jobsDone }, { "failed", m.jobsFailed }, { "streak", m.failStreak },
                    { "deeds", m.deeds }, { "since", m.since }, { "rankSince", m.rankSince }, { "stipend", m.lastStipend }, { "gifts", m.giftsUpTo },
                    { "sponsor", m.sponsor }, { "chief", m.chief }, { "lair", m.lair }, { "trial", m.trialJob }, { "challenge", m.challengeJob },
                    { "barred", m.barredUntil }, { "why", m.why }, { "had", m.alreadyIn } };
    j["members"] = std::move(ms);
    json jobs = json::array();
    for (const auto& mj : memberJobs_) jobs.push_back({ { "job", mj.job }, { "key", mj.key }, { "trial", mj.trial }, { "challenge", mj.challenge }, { "rank", mj.rank } });
    j["jobs"] = std::move(jobs);
    json kills = json::object();
    for (const auto& [o, n] : playerKillsOf_)
        if (const Outfit* x = outfit(o)) kills[x->key] = n;
    j["kills"] = std::move(kills);
    j["banditKills"] = banditKills_;
    j["next"] = memberJobNext_;
    j["seen"] = jobsSeenUpTo_;
    j["rng"] = { memberRng_.state(), memberRng_.inc() };
    const PlayerProfile& p = profile_;
    j["profile"] = { { "known", p.known }, { "race", static_cast<int>(p.race) }, { "female", p.female }, { "level", p.level }, { "skills", p.skills },
                     { "blood", static_cast<int>(p.blood) }, { "talos", p.talosAmulet }, { "bloodKin", p.bloodKin }, { "spouse", p.spouseRef },
                     { "bounty", p.bounty }, { "bounties", p.bounties }, { "murders", p.murders }, { "assaults", p.assaults }, { "thefts", p.thefts },
                     { "pockets", p.pockets }, { "in", p.inFactions }, { "held", p.heldFactions } };
    root["membership"] = std::move(j);
}

void World::membershipFromJson(const json& root) {
    auto it = root.find("membership");
    if (it == root.end() || !it->is_object()) return;  // older saves: no memberships
    const json& j = *it;
    for (auto& [key, mj] : j.value("members", json::object()).items()) {
        Membership m;
        m.key = key;
        m.state = static_cast<MemberState>(mj.value("st", 0));
        m.rank = mj.value("rank", 0);
        m.jobsDone = mj.value("done", 0);
        m.jobsFailed = mj.value("failed", 0);
        m.failStreak = mj.value("streak", 0);
        m.deeds = mj.value("deeds", 0);
        m.since = mj.value("since", std::int64_t{ 0 });
        m.rankSince = mj.value("rankSince", std::int64_t{ 0 });
        m.lastStipend = mj.value("stipend", std::int64_t{ 0 });
        m.giftsUpTo = mj.value("gifts", 0);
        m.sponsor = mj.value("sponsor", kNoPerson);
        m.chief = mj.value("chief", kNoPerson);
        m.lair = mj.value("lair", "");
        m.trialJob = mj.value("trial", JobId{ 0 });
        m.challengeJob = mj.value("challenge", JobId{ 0 });
        m.barredUntil = mj.value("barred", std::int64_t{ 0 });
        m.why = mj.value("why", "");
        m.alreadyIn = mj.value("had", std::vector<std::string>{});
        if (const MembershipDef* d = membershipDef(key)) m.rank = std::clamp(m.rank, 0, static_cast<int>(d->ranks.size()) - 1);
        memberships_[key] = std::move(m);
    }
    for (const auto& x : j.value("jobs", json::array()))
        memberJobs_.push_back({ x.value("job", JobId{ 0 }), x.value("key", ""), x.value("trial", false), x.value("challenge", false), x.value("rank", 0) });
    for (auto& [key, n] : j.value("kills", json::object()).items())
        if (const Outfit* o = outfitByKey(key)) playerKillsOf_[o->id] = n.get<int>();
    banditKills_ = j.value("banditKills", 0);
    memberJobNext_ = j.value("next", std::map<std::string, std::int64_t>{});
    jobsSeenUpTo_ = j.value("seen", JobId{ 0 });
    if (auto r = j.find("rng"); r != j.end() && r->is_array() && r->size() == 2) memberRng_.restore((*r)[0].get<std::uint64_t>(), (*r)[1].get<std::uint64_t>());
    if (auto pj = j.find("profile"); pj != j.end() && pj->is_object()) {
        PlayerProfile& p = profile_;
        p.known = pj->value("known", false);
        p.race = static_cast<Race>(pj->value("race", 0));
        p.female = pj->value("female", false);
        p.level = pj->value("level", 1);
        p.skills = pj->value("skills", std::map<std::string, int>{});
        p.blood = static_cast<BloodKind>(pj->value("blood", 0));
        p.talosAmulet = pj->value("talos", false);
        p.bloodKin = pj->value("bloodKin", false);
        p.spouseRef = pj->value("spouse", std::uint32_t{ 0 });
        p.bounty = pj->value("bounty", 0);
        p.bounties = pj->value("bounties", std::map<std::string, int>{});
        p.murders = pj->value("murders", 0);
        p.assaults = pj->value("assaults", 0);
        p.thefts = pj->value("thefts", 0);
        p.pockets = pj->value("pockets", 0);
        p.inFactions = pj->value("in", std::vector<std::string>{});
        p.heldFactions = pj->value("held", std::vector<std::string>{});
    }
}

}  // namespace gb
