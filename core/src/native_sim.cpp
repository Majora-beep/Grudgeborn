// NativeSimulation: the Simulation interface over this repo's World.
// The plugin talks only to Simulation, so another backend can replace this file.
#include "gb/backend.h"
#include "gb/text.h"
#include "gb/calendar.h"
#include "gb/news.h"
#include "gb/world.h"
#include "ui_views.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <format>
#include <set>
#include <unordered_map>
#include <utility>

namespace gb {
namespace {

class NativeSimulation final : public Simulation {
    LetterView view(const Letter& l) const {
        LetterView v;
        v.id = l.id;
        v.kind = toString(l.kind);
        v.fromPlayer = l.fromPlayer;
        const Person* p = world_->person(l.person);
        v.correspondent = !l.signer.empty() ? l.signer : p ? p->displayName() : std::string("the courier");
        v.subject = l.subject;
        v.body = l.body;
        v.gold = l.gold;
        v.sentOn = formatDate(l.sent);
        if (l.fromPlayer)
            v.status = !l.arrived ? std::string("on the road") : l.outcome == LetterOutcome::None ? std::string("delivered") : std::format("answered: {}", toString(l.outcome));
        v.read = l.read;
        if (p && !l.fromPlayer) {
            v.handRace = std::string(toString(p->race));
            v.handSeed = p->id;
            v.handWits = p->traits.wits;
            v.handDrunk = (p->quirks & QDrunk) != 0;
        }
        if (!l.fromPlayer) {
            OutfitId oid = kNoOutfit;
            if (l.kind == LetterKind::Summons || (l.kind == LetterKind::Ransom && l.outfit != kNoOutfit)) oid = l.outfit;
            else if (p && p->alive && (p->tier == Tier::Leader || p->tier == Tier::Captain || p->tier == Tier::Lieutenant)) oid = p->outfit;
            if (const Outfit* o = oid != kNoOutfit ? world_->outfit(oid) : nullptr) {
                v.sealOutfit = o->key;
                v.sealName = o->name;
            }
        }
        return v;
    }
    std::string playerName_;
    int eventRumourTurn_ = 0;  // every third rumour asked may be of a planned event

public:
    NativeSimulation(GameApi& api, WorldData data, WorldSettings settings) : api_(api), data_(std::move(data)), settings_(settings) {}

    const char* backendName() const override { return "native"; }

    void newWorld(std::uint64_t seed, std::int64_t nowHour) override {
        world_ = std::make_unique<World>(seed, data_, settings_);
        hook();
        quiet_ = true;  // years of history: no notifications
        world_->genesis(nowHour);
        quiet_ = false;
        api_.log(std::format("new world, seed {:#x}: {}", seed, summary()));
    }

    bool load(const std::string& blob, std::string* error) override {
        try {
            world_ = World::fromJson(blob, data_, settings_);
            hook();
            return true;
        } catch (const std::exception& e) {
            if (error) *error = e.what();
            return false;
        }
    }

    std::string save() const override { return world_ ? world_->toJson() : std::string{}; }

    void advanceTo(std::int64_t nowHour) override {
        if (world_) world_->advanceTo(nowHour);
    }

    void handle(const GameEvent& ev) override {
        if (!world_) return;
        if (ev.kind == GameEvent::Kind::QuestStage) {
            world_->questStage(ev.quest, ev.stage, ev.outfitKey);
            return;
        }
        if (ev.kind >= GameEvent::Kind::PlayerLockpick && ev.kind <= GameEvent::Kind::PlayerCourting) {
            using W = PowerIntervention::When;
            const W when = ev.kind == GameEvent::Kind::PlayerLockpick ? W::Lockpick
                         : ev.kind == GameEvent::Kind::PlayerUnlocked ? W::Unlocked
                         : ev.kind == GameEvent::Kind::PlayerOpened   ? W::Open
                         : ev.kind == GameEvent::Kind::PlayerLooted   ? W::Looted
                                                                      : W::Courting;
            if (auto iv = world_->interventionOn(when, ev.ctx.hold))
                if (const Outfit* o = world_->outfit(iv->power)) api_.intervene({ o->key, iv->action, iv->text });
            return;
        }
        if (helpsFoe(ev)) return;
        if (ev.kind == GameEvent::Kind::Rescue) return rescue(ev);
        if (ev.kind == GameEvent::Kind::MainQuest) {
            world_->mainQuestProgress(ev.quest, ev.stage, ev.with);
            return;
        }
        const bool reputation = handleReputation(ev);
        mindEvent(ev);  // after it: whoever it made one of the world's people has the wrong weighed there already
        if (reputation) return;
        // A follower concerned: register him (or refresh), and know who is to blame.
        Follower* fol = nullptr;
        if (ev.follower.gameRef) fol = &world_->follower(ev.follower.gameRef, ev.follower.gameBase, ev.follower.name, ev.follower.female);
        if (ev.kind == GameEvent::Kind::FollowerStatus) {
            if (fol) world_->setFollowerWithPlayer(fol->id, ev.with, ev.follower.where);
            return;
        }
        const bool byFollower = fol && ev.kind != GameEvent::Kind::FollowerHurt;
        const Blame blame{ !byFollower || ev.alsoPlayer, byFollower ? fol->id : kNoFollower };
        if (ev.kind == GameEvent::Kind::Shot) {
            recordShot(ev);
            return;
        }
        // A mod's own NPC (a companion called Astrid) is not the game's leader of that name. Placed ones only: a body of
        // ours (0xFF...) may be made from a mod's record.
        if (ev.actor.unique && ev.actor.modAdded && ev.actor.gameRef < 0xFF000000) world_->disownLore(ev.actor.gameRef);
        if (ev.kind == GameEvent::Kind::Talked) {  // any conversation: his outfit is known (world_discovery.cpp)
            Person* p = world_->personByGameRef(ev.actor.gameRef);
            if (!p) p = loreLeaderOf(ev.actor);
            const OutfitId o = p && p->outfit != kNoOutfit ? p->outfit : outfitFor(ev.actor);
            world_->talkedTo(o, p ? p->id : kNoPerson);
            if (const auto roads = world_->squadTalkedTo(ev.actor.gameRef, o, ev.actor.hold); !roads.empty()) api_.notify(roads);  // guards and travellers (world_squadmap.cpp)
            MindSeen seen = mindSeen(ev.actor);
            if (seen.named)
                if (const auto now = api_.mindNow(seen.ref, seen.base)) {
                    seen.bond = now->bond;
                    if (!now->name.empty()) seen.name = now->name;
                }
            if (const auto name = world_->mindTalked(seen); !name.empty() && !world_->personByGameRef(ev.actor.gameRef)) api_.setDisplayName(ev.actor.gameRef, name);
            else if (const Person* made = world_->personByGameRef(ev.actor.gameRef); made && !name.empty()) api_.setDisplayName(ev.actor.gameRef, made->displayName());
            return;
        }
        if (ev.kind == GameEvent::Kind::LocationCleared) {
            world_->locationCleared(ev.location);
            return;
        }
        if (ev.kind == GameEvent::Kind::Killed && ev.byPlayer && ev.actor.race == Race::Dragon && !ev.questKill) {  // nobody misses a dragon coming down
            AlignContext ac;
            ac.hold = ev.actor.hold;
            ac.witnesses = 1;
            world_->alignmentDeed("dragon_slain", ac);
        }
        if (ev.kind == GameEvent::Kind::Killed) world_->witnessDied(ev.actor.gameRef);  // a dead witness tells no one
        if (ev.kind >= GameEvent::Kind::CorpseLooted && ev.kind <= GameEvent::Kind::CorpseGone) {
            const Person* body = world_->personByGameRef(ev.actor.gameRef);
            if (!body || body->alive) return;
            switch (ev.kind) {
            case GameEvent::Kind::CorpseLooted: world_->corpseLooted(body->id, ev.ammo); break;
            case GameEvent::Kind::CorpsePlanted: world_->corpsePlanted(body->id, ev.item, ev.itemKeywords); break;
            case GameEvent::Kind::CorpseMoved: world_->corpseMoved(body->id); break;
            default: world_->corpseGone(body->id); break;
            }
            return;
        }
        if (ev.actor.unique && ev.kind == GameEvent::Kind::Met) {  // named game NPCs keep their own lives
            // ...but the game's own leaders and officers (Galmar, Brynjolf) are known once the player has met them.
            // No gameRef: his body stays the game's, never one the sim sends (bodies.cpp).
            if (Person* lp = loreLeaderOf(ev.actor)) lp->metPlayer = true;
            return;
        }
        Person* p = world_->personByGameRef(ev.actor.gameRef);
        if (!p && ev.kind == GameEvent::Kind::Killed && ev.byPlayer) {
            // Someone the sim never met, killed by the player or a follower. The game's own leader of an outfit (Madanach,
            // Elenwen, Harkon) is a Person here by name; anyone else in an outfit's factions is one of its men.
            p = loreLeaderOf(ev.actor);
            if (!p) {
                if (ev.actor.race == Race::Dragon) world_->dragonSlain(ev.actor.hold);  // no secret, a dragon falling out of the sky
                world_->recordUnnamedKill(outfitFor(ev.actor), ev.actor.hold, sightOf(ev));  // counted once his people know
                return;
            }
            p->gameRef = ev.actor.gameRef;
        }
        if (!p && !ev.actor.unique && (ev.kind == GameEvent::Kind::Met || ev.kind == GameEvent::Kind::Offense || ev.kind == GameEvent::Kind::Downed ||
                                                  ev.kind == GameEvent::Kind::FollowerHurt)) {
            const OutfitId remnant = remnantOf(ev.actor);
            p = &meet(ev.actor, remnant != kNoOutfit ? kNoOutfit : outfitFor(ev.actor));
            if (remnant != kNoOutfit) world_->markRemnant(*p, remnant);  // the outfit is gone: never revived by its leftovers
        }
        if (!p) return;
        // A follower who wants this man dead says so (once a day).
        for (const auto& [fid, f] : world_->followers()) {
            if (!f.withPlayer || f.nemesis != p->id) continue;
            auto& last = mentioned_[fid];
            if (last && world_->now() - last < 24) continue;
            last = world_->now();
            api_.notice(NoticeMsg{ .key = "nemesis.near", .text = std::format("{} has seen {}. {} has a score to settle.", f.displayName(), p->displayName(), f.female ? "She" : "He"), .person = p->id });
        }
        switch (ev.kind) {
        case GameEvent::Kind::Met: world_->jobMet(p->id); break;
        case GameEvent::Kind::Offense:
            world_->recordOffense(p->id, blame, ev.offense, ev.ctx);
            if (blame.player && !ev.ctx.lethal && (ev.ctx.faceSeen || world_->knowsUnderMask(*p))) world_->mindFelt(ev.actor.gameRef, Saw::StruckMe);
            break;
        case GameEvent::Kind::Killed: {
            if (ev.byPlayer) {
                world_->noteKillContext(p->id, ev.ctx);  // masked or seen, witnessed: for job agents
                if (auto back = world_->reclaimHeld(p->id, ev.actor.gameRef); !back.empty()) api_.giveItems(ev.actor.gameRef, back);  // a robber's loot is on his corpse again
            }
            world_->deathConfirmed(p->id, ev.soulTrapped, ev.burned);
            const KillSight sight = sightOf(ev);
            if (byFollower) world_->recordKill(p->id, blame, ev.actor.hold, sight);
            else world_->recordDeath(p->id, ev.byPlayer, ev.actor.hold, sight);
            break;
        }
        case GameEvent::Kind::Downed: world_->recordDowned(p->id, ev.spine); break;
        case GameEvent::Kind::PlayerSpared: world_->recordOffense(p->id, Offense::Spared, ev.ctx); break;
        case GameEvent::Kind::PlayerJailed: break;
        case GameEvent::Kind::QuestStage: break;
        case GameEvent::Kind::Defeated: world_->recordDefeat(p->id); break;
        case GameEvent::Kind::SparedPlayer: world_->recordSparedPlayer(p->id); break;
        case GameEvent::Kind::Rescue: break;
        case GameEvent::Kind::MercyResolved: {
            const std::string oldName = p->displayName();
            const bool wasNemesis = p->nemesis;
            const MercyOutcome out = world_->resolveMercy(p->id, ev.mercy);
            if (auto m = crushingDefeat(*p, oldName, wasNemesis, ev.mercy, out)) api_.notice(*m);  // a one-sided beating (notices.cpp)
            if (p->alive && p->displayName() != oldName) api_.setDisplayName(p->gameRef, p->displayName());  // a new epithet: "One-Eye"
            api_.log(std::format("mercy: {} -> {}", p->displayName(), toString(out)));
            if (!world_->lastWeigh().empty()) api_.log("mercy: " + world_->lastWeigh());
            break;
        }
        case GameEvent::Kind::LocationCleared: break;
        case GameEvent::Kind::Shot: break;
        case GameEvent::Kind::BeastSeen: world_->sawTurn(p->id, ev.ctx.hold.empty() ? ev.actor.hold : ev.ctx.hold); break;
        case GameEvent::Kind::FollowerStatus: break;
        case GameEvent::Kind::FollowerHurt:
            if (fol) world_->recordFollowerHurt(fol->id, p->id, ev.downed, ev.actor.hold);
            break;
        default: break;
        }
    }

    // As the minds see it (world_minds.cpp). His name in the game may be one we gave him: his mind knows what he is.
    MindSeen mindSeen(const ActorInfo& a) const {
        MindSeen s;
        s.ref = a.gameRef;
        s.base = a.gameBase;
        s.name = a.unique || a.role.empty() ? a.gameName : a.role;  // a nameless one: what he is, not "Male Nord", a naming mod's word for a stranger
        s.hold = a.hold;
        s.factions = a.ways;
        s.race = a.race;
        s.named = a.unique;
        s.female = a.female;
        s.modAdded = a.modAdded;
        const Person* p = world_->personByGameRef(a.gameRef);
        const OutfitId o = p ? p->outfit : outfitFor(a);
        if (const Outfit* of = world_->outfit(o)) s.outfit = of->key;
        return s;
    }
    void mindEvent(const GameEvent& ev) {
        using K = GameEvent::Kind;
        if (!mindsOn()) return;
        const std::uint32_t ref = ev.actor.gameRef;
        const bool his = !ev.follower.gameRef || ev.alsoPlayer;  // the player's own doing, not a follower's alone
        switch (ev.kind) {
        case K::Offense:
        case K::Killed: {
            const bool killed = ev.kind == K::Killed;
            if (killed ? ev.byPlayer && his : his) {
                const MindSeen v = mindSeen(ev.actor);
                const Mind* m = world_->mindByRef(ref);
                const bool own = ev.actor.unique || (m && !m->name.empty()) || world_->personByGameRef(ref);
                if (!killed && !ev.ctx.lethal && ev.ctx.faceSeen && ev.actor.unique) world_->mindFelt(ref, Saw::StruckMe);  // anyone else: once he is a Person, below
                const std::string name = own && m ? m->displayName() : v.name;
                // For the world's own people the case of the kill decides who learns of it (applyKnown).
                if (killed && !world_->personByGameRef(ref)) world_->mindsKilled(v, name, ev.ctx.witnessed && ev.ctx.faceSeen);
                world_->mindsWitness(v, name, own, killed, ev.ctx.faceSeen);
            }
            if (killed) world_->mindGone(ref);
            break;
        }
        case K::Witnessed:
            if (ev.crime != Crime::Assault && ev.crime != Crime::Murder) world_->mindsSaw(Saw::Stole, 0, ref);  // one event for each who saw
            break;
        case K::Intimidated: world_->mindFelt(ref, Saw::Threat); break;
        case K::Bribed: world_->mindFelt(ref, Saw::Bribe); break;
        case K::GoodDeed:
            if (ev.deed == Deed::Rescue) world_->mindFelt(ref, Saw::Rescue);
            else if (ev.deed == Deed::Healed) world_->mindFelt(ref, Saw::Healed);
            else if (ev.deed == Deed::Charity) world_->mindFelt(ref, Saw::Coin), world_->mindsSaw(Saw::Alms, ref);
            break;
        case K::Kindness:
            world_->mindFelt(ref, ev.offense == Offense::Drink ? Saw::Drink : ev.offense == Offense::Coin ? Saw::Coin : Saw::Gift);
            break;
        case K::CorpseLooted: world_->mindsSaw(Saw::Looted); break;
        case K::MercyResolved:
            if (!ev.mercy.killed) world_->mindFelt(ref, Saw::Spared);
            break;
        default: break;
        }
    }

    bool mindsOn() const override { return world_ && settings_.minds.enabled && data_.minds.loaded; }
    void maskOff(std::uint32_t gameRef) override {
        if (Person* p = world_ ? world_->personByGameRef(gameRef) : nullptr) world_->unmasked(p->id, p->female ? "she saw your face" : "he saw your face");
    }
    void mindForget(std::uint32_t gameRef) override { world_->mindGone(gameRef); }
    std::vector<MindAct> mindsTick(const MindScene& scene) override {
        if (!mindsOn()) return {};
        MindScene s = scene;
        for (auto& x : s.around) {
            const Mind* m = world_->mindByRef(x.ref);
            if (m && m->base == x.base) {  // already known: his outfit doesn't change by being looked at
                x.outfit = m->outfit;
                continue;
            }
            ActorInfo a;
            a.gameRef = x.ref;
            a.gameBase = x.base;
            a.gameName = x.name;
            a.hold = x.hold;
            a.factions = x.outfitFactions;
            a.race = x.race;
            a.unique = x.named;
            a.female = x.female;
            a.modAdded = x.modAdded;
            x.outfit = mindSeen(a).outfit;
        }
        auto acts = world_->mindsTick(s);
        for (auto& note : world_->takeStreetNotes()) api_.notice(NoticeMsg{ .key = "street", .text = std::move(note) });
        for (const auto& a : acts) {
            if (const Person* p = world_->personByGameRef(a.ref); p && !p->lore) api_.log(std::format("minds: {} is one of the world's people", p->displayName()));
        }
        return acts;
    }
    const MindGesture* mindGesture(const std::string& key) const override {
        const auto it = data_.minds.gestures.find(key);
        return it == data_.minds.gestures.end() ? nullptr : &it->second;
    }
    StreetRules streetRules() const override { return settings_.street; }
    TownStreet townStreet(const std::string& town) const override { return world_ ? world_->townStreet(town) : TownStreet{}; }
    StreetAnswer streetAnswer(std::uint32_t ask, int choice) override { return world_ ? world_->streetAnswer(ask, choice) : StreetAnswer{}; }
    StreetAnswer brawlEnded(std::uint32_t id, bool won) override { return world_ ? world_->brawlEnded(id, won) : StreetAnswer{}; }
    std::optional<PyreView> pyreTonight() const override { return world_ ? world_->pyreTonight() : std::nullopt; }
    std::vector<RiteView> ritesAt(const std::string& hallTown) const override { return world_ ? world_->ritesAt(hallTown) : std::vector<RiteView>{}; }
    std::vector<RiteStep> riteSteps(const RiteView& v, const std::vector<PersonId>& there, bool priest) const override { return world_ ? world_->riteSteps(v, there, priest) : std::vector<RiteStep>{}; }
    std::vector<Hideout> hideouts() const override { return world_ ? world_->hideouts() : std::vector<Hideout>{}; }
    std::string pyreLine() override {
        const auto it = data_.minds.lines.find("pyre");
        return it == data_.minds.lines.end() || it->second.empty() ? std::string{} : it->second[static_cast<std::size_t>(pyreLines_++) % it->second.size()];
    }
    std::optional<Messenger> messenger() override { return world_ ? world_->messenger() : std::nullopt; }
    std::optional<RoadAsk> roadAsk() override { return world_ ? world_->roadAsk() : std::nullopt; }
    RoadAnswer roadAnswer(std::uint32_t id, int choice) override { return world_ ? world_->roadAnswer(id, choice) : RoadAnswer{}; }
    std::optional<FarSign> farSign() const override { return world_ ? world_->farSign() : std::nullopt; }
    std::vector<SmokeView> smokes() const override { return world_ ? world_->smokes() : std::vector<SmokeView>{}; }
    std::optional<FindView> findView() const override { return world_ ? world_->findView() : std::nullopt; }
    void findTaken(std::uint32_t id) override { if (world_) world_->findTaken(id); }
    SquadCommand squadCommand() const override { return world_ ? world_->squadCommand() : SquadCommand{}; }
    RoadAnswer squadOrder(SquadTask task, const std::string& where) override { return world_ ? world_->squadOrder(task, where) : RoadAnswer{}; }
    std::optional<StandoffView> standoff() const override { return world_ ? world_->standoff() : std::nullopt; }
    StandoffStep standoffTick(const StandoffNow& s) override { return world_ ? world_->standoffTick(s) : StandoffStep{}; }
    StandoffStep standoffAnswer(int choice) override { return world_ ? world_->standoffAnswer(choice) : StandoffStep{}; }
    int pyreLines_ = 0;

    std::vector<TownFight> townFights(const std::string& town) override {
        if (!world_) return {};
        auto fights = world_->townFights(town);
        std::erase_if(fights, [&](const TownFight& f) { return world_->standDown(f.id, true); });  // the player is in the street with them, on one side
        for (auto& f : fights) {
            f.aLine = world_->townFightLine(true, f.blades);
            f.bLine = world_->townFightLine(false, f.blades);
        }
        return fights;
    }
    void townFightBegan(std::uint32_t id) override {
        if (world_) world_->townFightBegan(id);
    }
    void townFightEnded(std::uint32_t id, std::uint32_t winnerRef, bool killed) override {
        if (world_) world_->townFightEnded(id, winnerRef, killed);
    }
    std::vector<ui::TalkRow> townTalk() const override { return world_ ? ui::talkRows(*world_) : std::vector<ui::TalkRow>{}; }
    std::vector<ui::MetRow> metRows() const override {
        if (!world_) return {};
        // How the game has them now: a name since learned, a friendship since made, wherever they are.
        std::vector<std::tuple<MindId, std::uint32_t, std::uint32_t>> named;
        for (const auto& [id, m] : world_->minds())
            if (m.named && m.meetings) named.emplace_back(id, m.ref, m.base);
        for (const auto& [id, ref, base] : named)
            if (const auto now = api_.mindNow(ref, base)) world_->mindIsNow(id, now->name, now->bond);
        return ui::metRows(*world_);
    }

    // Witnesses, intimidation, bribes, good deeds and kindness (world_reputation.cpp). True if handled.
    bool handleReputation(const GameEvent& ev) {
        using K = GameEvent::Kind;
        if (ev.kind != K::Witnessed && ev.kind != K::Intimidated && ev.kind != K::Bribed && ev.kind != K::GoodDeed && ev.kind != K::Kindness) return false;
        const std::string place = !ev.place.empty() ? ev.place : !ev.ctx.hold.empty() ? ev.ctx.hold : ev.actor.hold;
        // The person concerned: a Grudgeborn person (made on first meeting), or a named game NPC who stays the game's.
        Person* p = ev.actor.gameRef ? world_->personByGameRef(ev.actor.gameRef) : nullptr;
        if (!p && ev.actor.gameRef && !ev.actor.unique) {
            p = &meet(ev.actor, outfitFor(ev.actor));
        }
        Witness w;
        w.gameRef = ev.actor.gameRef;
        w.name = ev.actor.gameName;
        w.temper = static_cast<Temper>((ev.actor.gameRef * 2654435761u >> 16) % static_cast<std::uint32_t>(Temper::Count));  // stable per NPC
        if (p) {
            w.person = p->id;
            w.temper = p->temper;
            w.name = p->displayName();
        }
        switch (ev.kind) {
        case K::Witnessed: {
            const WitnessReaction r = world_->rollWitness(w, ev.crime);
            world_->witnessed(w, ev.crime, r, place, ev.ctx.hold.empty() ? ev.actor.hold : ev.ctx.hold);
            api_.log(std::format("witness: {} saw your {} at {}: {}", w.name, toString(ev.crime), place, toString(r)));
            break;
        }
        case K::Intimidated: world_->intimidated(w, place); break;
        case K::Bribed: world_->bribed(w); break;
        case K::GoodDeed: world_->deed(ev.deed, place, p ? p->id : kNoPerson, ev.campName, ev.worth); break;
        case K::Kindness: world_->kindness(p ? p->id : kNoPerson, ev.offense, place); break;
        default: break;
        }
        return true;
    }

    void tickPlayer(const PlayerState& st, float dtHours) override {
        if (!world_) return;
        if (st.inTown) world_->playerSeenIn(st.hold);  // townsfolk will remember the stranger was about
        printDuePaper(*world_);
        if (!st.hall.empty()) funeral(st.hall);
        if (st.inn >= 0) evening(st.inn);
        world_->visit(st.hold);  // the menu's Chronicle shows news from holds the player has been to
        world_->membershipTick();  // the leader's jobs that ended since the last poll
        PlayerContext ctx{ st.hold, st.inTown, st.inQuestScene, st.night, st.speed, st.health, st.inCombat, st.inDialogue, st.outdoors, st.undeadNear };
        ctx.bound = st.bound;
        world_->notePlayer(ctx);  // his trail: what hunters can come to know (world_travel.cpp)
        lateArrivals(st, dtHours);  // shield-brothers and rival nemeses coming into a fight (world_chain.cpp)
        auto iv = world_->pollIntervention(ctx, dtHours);
        if (!iv) iv = world_->pollInvocation(ctx, dtHours);
        if (iv) {
            const Outfit* power = world_->outfit(iv->power);
            api_.log(std::format("intervention: {} -> {}", power ? power->key : std::string{ "?" }, iv->action));
            api_.intervene({ power ? power->key : std::string{}, iv->action, iv->text });
        }
        // Someone on the road got here: the game brings him in from out of sight (world_travel.cpp).
        if (auto arrival = world_->pollArrival(ctx)) {
            dispatch(*arrival);
            return;
        }
        auto req = world_->pollCollectors(st.hold);  // an overdue loan comes first
        const bool collecting = req.has_value();
        if (!req) {
            req = world_->pollEncounter(ctx, dtHours);
            // A great man sends others, or brings his best; but a job is about the man himself.
            if (req && req->kind != EncounterKind::JobMark) world_->shapeEncounter(*req);
            if (req) world_->bringSworn(*req);      // his bodyguards ride with him; a shield-brother or a rival may follow
        }
        if (!req) req = world_->pollWipeout(ctx, dtHours);  // last stands, hit squads from abroad
        if (!req) return;
        api_.log(std::format("encounter: {}", req->reason));
        // Someone who owes the player may hear of it and come to warn him off it, or to fight at his side.
        std::optional<RepayAction> help = collecting || req->kind == EncounterKind::JobMark ? std::nullopt : world_->ambushFavour(*req, st.hold);
        if (help) api_.log(std::format("favour: {} ({})", help->text, toString(help->kind)));
        if (help && help->cancelAmbush) {
            world_->setOutAlly(help->debtor, ctx);  // he comes to tell you in person (he knows where: he heard them plan it)
            return;
        }
        // Nobody is placed now: they set out from where they are and travel to the player.
        const Journey* hunt = world_->setOut(*req, ctx);
        if (!hunt) return;
        if (help && help->bringIn) world_->setOutAlly(help->debtor, ctx, hunt->toHold);  // the sword at your side goes where they go
    }

    std::vector<JourneyView> journeys() const override {
        std::vector<JourneyView> out;
        if (!world_) return out;
        for (const auto& j : world_->journeys()) {
            JourneyView v;
            v.id = j.id;
            const Person* p = world_->person(j.req.lead != kNoPerson ? j.req.lead : j.req.crew.empty() ? kNoPerson : j.req.crew.front());
            v.who = p ? p->displayName() : std::string{};
            v.why = j.req.reason;
            v.fromHold = j.fromHold;
            v.toHold = j.toHold;
            v.mounted = j.mounted;
            v.ally = j.ally;
            v.waiting = j.waitingSince != 0;
            v.mode = toString(j.mode);
            v.setOut = j.setOut;
            v.arrives = j.arrives;
            v.givesUp = j.givesUp;
            v.people = static_cast<int>(j.req.crew.size()) + (j.req.lead != kNoPerson ? 1 : 0);
            out.push_back(std::move(v));
        }
        return out;
    }

    StandingPerks perksFor(const ActorInfo& a) const override {
        if (!world_) return {};
        const Person* p = world_->personByGameRefConst(a.gameRef);
        const OutfitId o = p ? p->outfit : outfitFor(a);
        return o != kNoOutfit ? world_->perks(o) : StandingPerks{};
    }

    StandingPerks holdPerks(const std::string& hold) const override { return world_ ? world_->holdPerks(hold) : StandingPerks{}; }

    OutfitId outfitOf(const ActorInfo& a) const {
        if (!world_ || (!a.gameRef && a.factions.empty())) return kNoOutfit;
        const Person* p = world_->personByGameRefConst(a.gameRef);
        return p && p->alive ? p->outfit : outfitFor(a);
    }

    AidVerdict aidFor(const ActorInfo& helper, const ActorInfo& attacker, const AidFacts& f) const override {
        const OutfitId o = outfitOf(helper);
        return o != kNoOutfit ? world_->aid(o, outfitOf(attacker), f) : AidVerdict{};
    }

    bool isOfficer(std::uint32_t gameRef) const override {
        const Person* p = world_ ? world_->personByGameRefConst(gameRef) : nullptr;
        return p && p->alive && (p->tier == Tier::Leader || p->tier == Tier::Captain || p->tier == Tier::Lieutenant);
    }

    void patrolHelped(const PatrolReport& r) override {
        if (!world_) return;
        if (const Outfit* o = world_->outfitByKey(r.outfitKey)) world_->patrolHelped(o->id, r);
    }

    bool turnsOnPlayer(std::uint32_t gameRef, const TurnFacts& f) override {
        const Person* p = world_ ? world_->personByGameRefConst(gameRef) : nullptr;
        return p && world_->turnsOnPlayer(*p, f);
    }
    bool turncoat(std::uint32_t gameRef, const std::string& hold) override {
        const Person* p = world_ ? world_->personByGameRefConst(gameRef) : nullptr;
        return p && world_->turncoat(p->id, hold);
    }
    bool turncoatSurvived(std::uint32_t gameRef) override {
        const Person* p = world_ ? world_->personByGameRefConst(gameRef) : nullptr;
        return p && world_->turncoatSurvived(p->id);
    }

    bool patrolCall(const ActorInfo& attacker, const AidFacts& f, bool onRoad) override {
        if (!world_) return false;
        auto a = world_->patrolArrives(f.hold, onRoad, outfitOf(attacker), f);
        if (!a) return false;
        const Outfit* o = world_->outfit(a->outfit);
        std::uint32_t base = 0;
        for (PersonId m : a->members) {
            const Person* p = world_->person(m);
            if (!p) continue;
            base = base ? base : p->gameBase;
            SpawnRequest s;
            s.requestId = nextRequest_++;
            s.person = m;
            s.gameBase = p->gameBase;
            s.outfitKey = o ? o->key : std::string{};
            s.displayName = p->displayName();
            s.race = p->race;
            s.female = p->female;
            s.aid = true;
            s.existingRef = p->gameRef;
            s.gear = world_->loadout(*p);
            s.horse = p->horse;
            pending_[s.requestId] = m;
            approach(s, urgentApproach());  // they come up the road, never out of thin air
        }
        for (int i = 0; i < a->extra && base; ++i) {  // unnamed men from the same actor base, the game's own name
            SpawnRequest s;
            s.requestId = nextRequest_++;
            s.gameBase = base;
            s.outfitKey = o ? o->key : std::string{};
            s.aid = true;
            approach(s, urgentApproach());
        }
        return true;
    }

    int borrow(std::uint32_t lenderRef, int gold) override {
        if (!world_) return 0;
        Person* p = world_->personByGameRef(lenderRef);
        LedgerEntry* e = p ? world_->borrow(Party::person(p->id), gold) : nullptr;
        if (!e) return 0;
        const int lent = std::min(gold, e->gold);
        api_.giveGold(lent);
        return lent;
    }

    int payDebt(std::uint32_t creditorRef, int gold) override {
        if (!world_) return 0;
        Person* p = world_->personByGameRef(creditorRef);
        if (!p) return 0;
        int used = world_->payDebt(Party::person(p->id), gold);
        if (used < gold && p->outfit != kNoOutfit) used += world_->payDebt(Party::outfit(p->outfit), gold - used);  // the house's loans
        return used;
    }

    std::optional<FalseAccusation> townSighting(const MomentInfo& m) override {
        if (!world_) return std::nullopt;
        auto a = world_->townSighting(m);
        if (a) api_.log(std::format("framed: {} gold ({})", a->bounty, a->text));
        return a;
    }

    std::optional<RepayAction> moment(const MomentInfo& m) override {
        if (!world_) return std::nullopt;
        auto a = world_->repayAt(m);
        if (a && a->gold > 0) api_.giveGold(a->gold);
        if (a && a->bringIn) bringIn(a->debtor);
        if (a) api_.log(std::format("favour: {} ({})", a->text, toString(a->kind)));
        return a;
    }

    void actorStatsSeen(std::uint32_t person, std::uint32_t gameRef, const ActorStats& s) override {
        if (!world_) return;
        Person* p = person ? world_->person(static_cast<PersonId>(person)) : world_->personByGameRef(gameRef);
        if (!p) return;
        if (s.bodyKnown && !p->lore && (p->race != s.race || p->female != s.female)) {
            api_.log(std::format("people: {} is {} {} in the game, not {} {}", p->displayName(), toString(s.race), s.female ? "female" : "male",
                                 toString(p->race), p->female ? "female" : "male"));
            p->race = s.race;
            p->female = s.female;
        }
        world_->actorStatsSeen(*p, s);
    }
    void equipmentSeen(std::uint32_t gameRef, const EquipSeen& seen) override {
        if (Person* p = world_ ? world_->personByGameRef(gameRef) : nullptr) world_->equipmentSeen(*p, seen);
    }
    void heirloomResolved(std::uint32_t person, std::uint32_t form, const std::string& effect) override {
        if (world_) world_->heirloomResolved(static_cast<PersonId>(person), form, effect);
    }

    // Every spawn and approach goes through these: his kit rides along for the game to equip.
    void withKit(SpawnRequest& s) {
        if (Person* p = world_ ? world_->person(s.person) : nullptr) {
            world_->ensureKit(*p);
            if (p->blood.vampire) s.vampire = true;  // turned since the game last placed him
            if (const HuntMark* m = world_->huntMark(p->id); m && m->briarheart) s.ability = data_.hunts.briarAbility;  // raised with a briar heart
            s.traits = world_->combatTraitKeys(*p);
            if (!s.ally && !s.aid && !s.corpse) s.secondWind = world_->secondWind(*p);  // only a foe rallies against the player
            s.style = p->style;
            s.arm = p->arm;
            s.growth = world_->growth(*p);  // his skills and level since the world began (world_levels.cpp)
            if (!p->heirloom.name.empty() && !p->heirloom.lost) {
                s.heirloomName = p->heirloom.name;
                s.heirloomForm = p->heirloom.form;
            }
        }
        dress(s);  // recruitment: a new outfit's colours and factions, the beast blood
    }
    void spawn(SpawnRequest s, float minDist, float maxDist) {
        withKit(s);
        api_.spawnNear(s, minDist, maxDist);
    }
    void approach(SpawnRequest s, const Approach& how) {  // travel: they come up the road, never out of thin air
        withKit(s);
        api_.approach(s, how);
    }

    std::vector<LoreRef> loreRefs() const override {
        std::vector<LoreRef> out;
        for (const auto& w : world_->loreWatch()) out.push_back({ w.person, w.plugin, w.ref });
        return out;
    }
    void loreDead(std::uint32_t person) override { world_->loreDied(person); }
    std::vector<std::uint32_t> bodiesToCheck() const override { return world_ ? world_->bodiesToCheck() : std::vector<std::uint32_t>{}; }
    std::vector<std::pair<std::uint32_t, std::string>> namedRefs() const override {
        std::vector<std::pair<std::uint32_t, std::string>> out;
        if (world_)
            for (const auto& [id, p] : world_->people())
                if (p.gameRef && p.alive) out.emplace_back(p.gameRef, p.displayName());
        return out;
    }
    void bodySevered(std::uint32_t gameRef, std::uint32_t lost) override {
        if (world_) world_->bodySevered(gameRef, lost);
    }
    void onSpawned(std::uint32_t requestId, std::uint32_t gameRef) override {
        auto it = pending_.find(requestId);
        if (it == pending_.end() || !world_) return;
        if (Person* p = world_->person(it->second)) {
            p->gameRef = gameRef;
            api_.setDisplayName(gameRef, p->displayName());
            if (auto held = world_->heldToPlace(p->id, gameRef); !held.empty()) api_.giveItems(gameRef, held);  // he still has the player's things
        }
        pending_.erase(it);
    }

    DefeatPlan playerDefeated(const DefeatContext& ctx) override {
        if (!world_) return {};
        // A stranger who beat the player is someone now: a name, a life, and the fame of it.
        OutfitId killerOutfit = kNoOutfit;
        if (ctx.hasKiller && ctx.killerRef) {
            ActorInfo ai;
            ai.gameRef = ctx.killerRef;
            ai.gameBase = ctx.killerBase;
            ai.gameName = ctx.killerName;
            ai.role = ctx.killerRole;
            ai.factions = ctx.killerFactions;
            ai.race = ctx.killerRace;
            ai.female = ctx.killerFemale;
            ai.unique = ctx.killerUnique;
            ai.hold = ctx.hold;
            Person* p = world_->personByGameRef(ctx.killerRef);
            killerOutfit = p ? p->outfit : outfitFor(ai);
            if (!p && !ai.unique && ctx.kind == KillerKind::Person) {
                p = &meet(ai, killerOutfit);
            }
        }
        DefeatPlan plan = world_->playerDefeated(ctx, killerOutfit);
        api_.log(std::format("defeat: {} by {} ({}) - {}", toString(plan.outcome), plan.victorName.empty() ? std::string(toString(ctx.kind)) : plan.victorName,
                             plan.why, plan.text));
        return plan;
    }

    std::optional<Captivity> captivity() const override {
        if (!world_ || !world_->captivity().active) return std::nullopt;
        return world_->captivity();
    }

    void endCaptivity(CaptivityEnd how) override {
        if (world_) world_->endCaptivity(how);
    }

    CaptiveResult captiveAct(CaptiveAct act, const CaptiveFacts& facts) override {
        if (!world_) return {};
        CaptiveResult r = world_->captiveAct(act, facts);
        api_.log(std::format("captivity: {} -> {}{}", toString(act), r.ok ? "worked" : "no", r.ended ? std::format(" ({})", toString(r.how)) : std::string{}));
        return r;
    }

    void captivityStaged(std::uint32_t jailerRef, const std::vector<std::uint32_t>& waiting) override {
        if (world_) world_->captivityStaged(jailerRef, waiting);
    }

    std::optional<CaptivityAftermath> captivityAftermath() const override {
        if (!world_ || !world_->captivityAftermath().pending) return std::nullopt;
        return world_->captivityAftermath();
    }

    void captivityAftermathDone() override {
        if (world_) world_->captivityAftermathDone();
    }

    void foesSent(const std::vector<std::uint32_t>& refs, float hoursOut) override {
        if (world_) world_->foesSent(refs, hoursOut);
    }

    std::optional<FoesSent> foesSent() const override {
        if (!world_ || std::as_const(*world_).foesSent().refs.empty()) return std::nullopt;
        return std::as_const(*world_).foesSent();
    }

    void foesSentDone() override {
        if (world_) world_->foesSentDone();
    }

    void playerRenown(const PlayerRenown& r) override {
        if (!world_) return;
        const bool gate = world_->titleGate();
        world_->playerRenown(r);
        if (gate != world_->titleGate()) api_.log(std::format("renown: the title's gate is {} (renown x{:.2f})", world_->titleGate() ? "open" : "closed", world_->renownFactor()));
    }

    std::vector<FellowCaptive> captivesAt(const std::string& location) const override {
        std::vector<FellowCaptive> out;
        if (!world_) return out;
        for (const auto& h : world_->hiveCaptives())
            if (h.location == location)
                if (const Person* p = world_->person(h.who)) out.push_back({ p->id, p->displayName(), p->gameBase, p->female });
        return out;
    }

    void freeCaptivesAt(const std::string& location) override {
        if (world_) world_->freeCaptivesAt(location, false);
    }

    const NightData* nightData() const override { return world_ ? &world_->data().night : nullptr; }
    bool risen(std::uint32_t person) const override { return world_ && world_->isThrall(person); }
    std::vector<TakenView> takenAt(const std::string& location) const override {
        std::vector<TakenView> out;
        if (!world_) return out;
        for (const Taken& t : world_->takenAt(location)) {
            TakenView v;
            v.who = t.who;
            v.name = t.desc;
            v.race = t.race;
            v.female = t.female;
            v.changed = t.fate == Taken::Fate::Changed;
            if (const Person* p = world_->person(t.who)) {
                v.name = p->displayName();
                v.gameBase = p->gameBase;
            }
            out.push_back(std::move(v));
        }
        return out;
    }
    std::vector<NightPattern> nightPatterns() const override { return world_ ? world_->nightPatterns() : std::vector<NightPattern>{}; }
    std::optional<NightView> nightView(std::uint32_t person) const override {
        if (!world_) return std::nullopt;
        NightView v = world_->nightView(person);
        if (v.facts.empty()) return std::nullopt;
        return v;
    }

    std::optional<RaidStage> pollRaid(const PlanContext& ctx, std::vector<SpawnRequest>* raiders, std::vector<SpawnRequest>* defenders) override {
        if (!world_) return std::nullopt;
        std::vector<PersonId> a, d;
        auto st = world_->raidStage(ctx, &a, &d);
        if (!st) return st;
        if (raiders)
            for (PersonId id : a)
                if (const Person* p = world_->person(id)) raiders->push_back(request(*p, "raid:raider", st->raidersHostile));
        if (defenders)
            for (PersonId id : d)
                if (const Person* p = world_->person(id)) defenders->push_back(request(*p, "raid:defender", st->defendersHostile));
        api_.log(std::format("raid {} live: {} at {}{}", st->id, st->raidersKey, st->place, st->march ? " (on the march)" : ""));
        return st;
    }
    void raidEnded(std::uint32_t id, const RaidReport& r) override {
        if (world_) world_->raidEnded(id, r);
    }
    std::optional<RaidSign> raidSign(const PlanContext& ctx, std::optional<SpawnRequest>* courier) override {
        if (!world_) return std::nullopt;
        auto s = world_->raidSign(ctx);
        if (s && courier && s->source == RaidSource::Courier) {
            if (const Person* p = world_->person(s->courier)) {
                *courier = request(*p, "raid:courier", false);
                (*courier)->hostile = false;
            } else {
                SpawnRequest q;
                q.requestId = nextRequest_++;
                q.outfitKey = s->outfitKey;
                q.displayName = "Courier";
                q.outlaw = world_->outlaw(world_->outfitByKey(s->outfitKey) ? world_->outfitByKey(s->outfitKey)->id : kNoOutfit);
                q.role = "raid:courier";
                *courier = q;
            }
        }
        return s;
    }
    void raidCourierKilled(std::uint32_t id) override {
        if (world_) world_->raidCourierKilled(id);
    }
    std::vector<std::string> raidNews() override { return world_ ? world_->takeRaidNews() : std::vector<std::string>{}; }
    std::optional<RaidOffer> raidOffer() override { return world_ ? world_->raidOffer() : std::nullopt; }
    bool raidAct(std::uint32_t id, RaidAct act) override { return world_ && world_->raidAct(id, act); }
    std::vector<RaidView> raids(bool knownOnly) const override { return world_ ? world_->raidViews(knownOnly) : std::vector<RaidView>{}; }
    bool raidsOn() const override { return world_ && world_->raidsOn(); }
    std::vector<std::pair<std::string, std::string>> raidPlaces() const override {
        std::vector<std::pair<std::string, std::string>> out;
        for (const auto& p : data_.raids.places)
            if (!p.location.empty()) out.emplace_back(p.location, p.form);
        for (const auto& c : data_.camps)
            if (!c.location.empty()) out.emplace_back(c.location, c.form);
        return out;
    }

    std::optional<std::string> nameFor(std::uint32_t gameRef) const override {
        if (!world_) return std::nullopt;
        for (const auto& [id, p] : world_->people())
            if (p.gameRef == gameRef) return p.displayName();
        return std::nullopt;
    }

    bool goesDown(std::uint32_t gameRef, const DownContext& c) const override { return world_ && world_->goesDown(gameRef, c); }
    std::optional<float> grudgeOf(std::uint32_t gameRef) const override {
        const Person* p = world_ ? world_->personByGameRefConst(gameRef) : nullptr;
        return p ? std::optional<float>(p->grudge) : std::nullopt;
    }
    std::optional<PortraitKey> portraitKey(std::uint32_t gameRef) const override {
        const Person* p = world_ && gameRef ? world_->personByGameRefConst(gameRef) : nullptr;
        if (!p || !p->alive) return std::nullopt;
        return PortraitKey{p->id, static_cast<std::uint8_t>(p->tier), static_cast<std::uint32_t>(p->outfit), p->scars,
                           p->metPlayer || p->encounters > 0};
    }
    std::optional<PortraitKey> followerKey(std::uint32_t gameRef) const override {
        if (!world_ || !gameRef) return std::nullopt;
        for (const auto& [id, f] : world_->followers())
            if (f.gameRef == gameRef) return PortraitKey{ kFollowerFigure | id, 0, 0, static_cast<std::uint32_t>(f.scars), true };
        return std::nullopt;
    }
    std::optional<PortraitKey> mindKey(std::uint32_t gameRef) const override {
        const Mind* m = world_ && gameRef ? std::as_const(*world_).mindByRef(gameRef) : nullptr;
        if (!m || m->meetings == 0 || world_->person(m->person)) return std::nullopt;  // ui::metRows' own rule
        return PortraitKey{ kMindFigure | m->id, 0, 0, 0, true };
    }
    std::uint64_t worldSeed() const override { return world_ ? world_->seed() : 0; }
    std::uint32_t gameBaseOf(std::uint32_t person) const override {
        if (!world_) return 0;
        if (person & kFollowerFigure) {
            const Follower* f = std::as_const(*world_).followerById(static_cast<FollowerId>(person & ~kFollowerFigure));
            return f ? f->gameBase : 0;
        }
        if (person & kMindFigure) {
            const Mind* m = world_->mind(person & ~kMindFigure);
            return m ? m->base : 0;
        }
        const auto& people = world_->people();
        const auto it = people.find(person);
        return it != people.end() && it->second.alive ? it->second.gameBase : 0;
    }
    std::optional<FigureBody> figureBody(std::uint32_t person) const override {
        if (!world_ || (person & (kFollowerFigure | kMindFigure))) return std::nullopt;
        const auto it = world_->people().find(person);
        if (it == world_->people().end()) return std::nullopt;
        const Person& p = it->second;
        const Outfit* o = world_->outfit(p.outfit);
        FigureBody b{ .outfitKey = o ? o->key : std::string{}, .race = p.race, .female = p.female, .gear = world_->loadout(p) };
        for (const auto& d : data_.outfits) {  // by name, as the game's own are known (World::isLore); from the data, not the save
            if (p.last.empty() && !d.outfit.loreLeader.empty() && p.first == d.outfit.loreLeader && b.base.empty()) b.base = d.outfit.loreLeaderBase;
            if (p.lore)
                for (const auto& r : d.outfit.loreRanks)
                    if (r.name == p.first)
                        for (const auto& [plugin, ref] : r.refs) b.refs.push_back({ person, plugin, ref });
        }
        return b;
    }
    std::uint32_t gameRefOf(std::uint32_t person) const override {
        if (!world_) return 0;
        if (person & kFollowerFigure) {
            const Follower* f = std::as_const(*world_).followerById(static_cast<FollowerId>(person & ~kFollowerFigure));
            return f ? f->gameRef : 0;
        }
        if (person & kMindFigure) {
            const Mind* m = world_->mind(person & ~kMindFigure);
            return m ? m->ref : 0;
        }
        const auto& people = world_->people();
        const auto it = people.find(person);
        return it != people.end() && it->second.alive ? it->second.gameRef : 0;
    }
    bool personFallen(std::uint32_t person) const override {
        if (!world_ || (person & (kFollowerFigure | kMindFigure))) return false;
        const auto it = world_->people().find(person);
        return it != world_->people().end() && !it->second.alive;
    }
    std::uint32_t injuriesOf(std::uint32_t person) const override {
        if (!world_ || (person & (kFollowerFigure | kMindFigure))) return 0;
        const auto it = world_->people().find(person);
        return it != world_->people().end() ? it->second.injuries : 0;
    }
    bool personAlive(std::uint32_t person) const override {
        if (!world_) return true;
        const auto it = world_->people().find(person);
        return it != world_->people().end() && it->second.alive;
    }

    bool isNemesis(std::uint32_t gameRef) const override {
        const Person* p = world_ ? world_->personByGameRefConst(gameRef) : nullptr;
        return p && p->alive && p->nemesis;
    }
    std::optional<YieldAnswer> demandYield(std::uint32_t gameRef, const YieldAsk& c) const override {
        return world_ ? world_->demandYield(gameRef, c) : std::nullopt;
    }
    DownRules downRules() const override { return world_ ? world_->downRules() : DownRules{ settings_.downedMode }; }

    std::optional<std::string> downedLine(std::uint32_t gameRef, int kick) const override {
        if (!world_) return std::nullopt;
        for (const auto& [id, p] : world_->people())
            if (p.gameRef == gameRef && p.alive) return world_->downedLine(p, kick);
        return std::nullopt;
    }

    // ---- letters ----
    bool sendLetter(const std::string& kind, std::uint32_t person, int gold, const std::string& fromHold, std::string* why) override {
        if (!world_) return false;
        static const std::unordered_map<std::string, LetterKind> kinds{ { "peace", LetterKind::Peace }, { "threat", LetterKind::Threat },
                                                                       { "payoff", LetterKind::PayOff }, { "note", LetterKind::Note } };
        auto k = kinds.find(kind);
        if (k == kinds.end()) {
            if (why) *why = "unknown letter";
            return false;
        }
        auto r = world_->sendLetter(k->second, person, gold, fromHold);
        if (!r.ok && why) *why = r.why;
        return r.ok;
    }

    std::vector<LetterView> collectMail() override {
        if (!world_) return {};
        auto mail = world_->collectMail();
        if (mail.gold > 0) api_.courierGold(mail.gold);
        std::vector<LetterView> out;
        for (LetterId id : mail.letters)
            if (const Letter* l = world_->letter(id)) out.push_back(view(*l));
        return out;
    }

    int mailWaiting() const override { return world_ ? static_cast<int>(world_->mailWaiting().size()) : 0; }

    std::vector<LetterView> letters() const override {
        std::vector<LetterView> out;
        if (!world_) return out;
        const auto& all = world_->letters();
        for (auto it = all.rbegin(); it != all.rend(); ++it)
            if (it->fromPlayer || it->collected) out.push_back(view(*it));  // letters still on the road to the player stay hidden
        return out;
    }

    std::vector<Correspondent> correspondents() const override {
        std::vector<Correspondent> out;
        if (!world_) return out;
        for (PersonId id : world_->correspondents()) {
            const Person& p = *world_->person(id);
            Correspondent c;
            c.person = id;
            c.name = p.displayName();
            const Outfit* o = world_->outfit(p.outfit);
            c.outfit = o ? o->name : std::string{};
            c.hold = p.lastSeenHold.empty() ? p.homeHold : p.lastSeenHold;
            c.standing = p.nemesis ? std::format("nemesis ({})", toString(p.hate)) : world_->penPal(id) ? "pen pal" : p.grudge > 0 ? "holds a grudge" : "acquaintance";
            out.push_back(std::move(c));
        }
        return out;
    }

    std::string courierEstimate(std::uint32_t person, const std::string& fromHold) const override {
        const Person* p = world_ ? world_->person(person) : nullptr;
        if (!p) return {};
        const std::string to = p->lastSeenHold.empty() ? p->homeHold : p->lastSeenHold;
        const auto hours = world_->courierHours(fromHold, to);
        return hours < 24 ? std::format("about {} hours to {}", hours, to) : std::format("about {} days to {}", (hours + 12) / 24, to);
    }

    void markLetterRead(std::uint32_t id) override {
        if (world_) world_->markRead(id);
    }

    void wearTitle(const std::string& shown) override {
        if (world_) world_->wearTitle(shown);
    }

    bool moraReady() const override { return world_ && world_->moraReady(); }
    void moraUsed() override {
        if (world_) world_->moraUsed();
    }

    void setPlayerName(const std::string& name) override {
        playerName_ = utf8(name);
        if (world_ && !name.empty()) world_->setPlayerName(playerName_);
    }
    // ---- the UI's views (ui_views.cpp) ----
    std::optional<ui::NameCard> nameCard(std::uint32_t gameRef) const override { return world_ ? ui::nameCard(*world_, gameRef) : std::nullopt; }
    std::optional<ui::TitleCard> titleCard(std::uint32_t gameRef) const override { return world_ ? ui::titleCard(*world_, gameRef) : std::nullopt; }
    std::string taunt(std::uint32_t gameRef, TauntMoment m) const override {
        const Person* p = world_ && gameRef ? world_->personByGameRefConst(gameRef) : nullptr;
        return p ? world_->taunt(p->id, m) : std::string{};
    }
    std::vector<ui::NemesisRow> nemesisList() const override { return world_ ? ui::nemesisList(*world_) : std::vector<ui::NemesisRow>{}; }
    std::optional<ui::PersonPage> personPage(std::uint32_t person) const override { return world_ ? ui::personPage(*world_, person) : std::nullopt; }
    std::vector<ui::FactionRow> factionList() const override { return world_ ? ui::factionList(*world_) : std::vector<ui::FactionRow>{}; }
    std::vector<ui::ChronicleRow> chronicleRows(std::size_t max) const override {
        return world_ ? ui::chronicleRows(*world_, max) : std::vector<ui::ChronicleRow>{};
    }
    std::vector<ui::ChronicleRow> logRows(std::size_t max) const override {
        return world_ ? ui::logRows(*world_, max) : std::vector<ui::ChronicleRow>{};
    }
    std::vector<ui::HistoryRow> historyRows() const override { return world_ ? ui::historyRows(*world_) : std::vector<ui::HistoryRow>{}; }
    std::vector<ui::LedgerRow> ledgerRows() const override { return world_ ? ui::ledgerRows(*world_) : std::vector<ui::LedgerRow>{}; }
    std::vector<ui::FollowerRow> followerRows() const override { return world_ ? ui::followerRows(*world_) : std::vector<ui::FollowerRow>{}; }
    ui::PlayerPage playerPage() const override { return world_ ? ui::playerPage(*world_) : ui::PlayerPage{}; }
    std::uint32_t alignmentDeed(const std::string& key, const AlignContext& ctx) override { return world_ ? world_->alignmentDeed(key, ctx) : 0; }
    Reaction reactionTo(const Nature& n, RemarkKind kind) override {
        if (!world_) return {};
        Reaction r = world_->reaction(n, kind);
        if (n.ref && world_->alignmentOn()) world_->mindShapes(n.ref, kind, r);
        return r;
    }
    std::optional<Nature> natureOfRef(std::uint32_t gameRef) const override {
        const Person* p = world_ ? world_->personByGameRefConst(gameRef) : nullptr;
        if (!p) return std::nullopt;
        return world_->natureOf(*p);
    }
    void alignmentFoundOut(std::uint32_t victimRef, const std::string& hold) override {
        if (!world_) return;
        if (const Person* p = world_->personByGameRefConst(victimRef)) world_->alignmentFoundOutVictim(p->id, hold);
    }
    bool alignmentOn() const override { return world_ && world_->alignmentOn(); }

    std::string xrayText(std::size_t lastN) const override { return world_ ? xray::format(world_->xrayLog(), lastN) : std::string{}; }

    std::string summary() const override {
        if (!world_) return "no world";
        int alive = 0, nemeses = 0, wars = 0;
        for (const auto& [id, p] : world_->people()) {
            alive += p.alive ? 1 : 0;
            nemeses += p.nemesis && p.alive ? 1 : 0;
        }
        for (const auto& w : world_->wars()) wars += w.running() ? 1 : 0;
        std::string out = std::format("{} | {} people alive, {} nemeses, {} wars running, {} chronicle entries", formatDate(world_->now()), alive, nemeses, wars,
                                      world_->chronicle().size());
        const auto st = standings();
        for (std::size_t i = 0; i < st.size() && i < 4; ++i)
            out += std::format("{}{}: {} ({:+.0f}{})", i == 0 ? " | standing: " : ", ", st[i].place, st[i].word, st[i].renown - st[i].infamy,
                               st[i].fear >= 1 ? std::format(", fear {:.0f}", st[i].fear) : std::string{});
        const auto& pr = world_->player();
        if (pr.mainQuestIndex >= 0 && pr.mainQuestIndex < static_cast<int>(world_->data().mainQuest.size()))
            out += std::format(" | main quest: {}{}", world_->data().mainQuest[static_cast<std::size_t>(pr.mainQuestIndex)].title, pr.mainQuestDone ? " (done)" : "");
        return out;
    }

    std::vector<PlaceStanding> standings() const override {
        std::vector<PlaceStanding> out;
        if (!world_) return out;
        for (const auto& [place, s] : world_->player().places)
            out.push_back({ place, s.renown, s.infamy, s.fear, std::string(describe(s)) });
        std::ranges::sort(out, [](const PlaceStanding& a, const PlaceStanding& b) {
            return std::abs(a.renown - a.infamy) + a.fear > std::abs(b.renown - b.infamy) + b.fear;
        });
        return out;
    }

    // ---- news ----
    std::optional<std::string> rumour(const std::string& hold) override {
        if (!world_) return std::nullopt;
        // Talk of something planned (a speech tomorrow, a wagon on the road) comes first when there is any; then the news;
        // then a verse of whatever the bards are singing there.
        if (auto planned = world_->plannedRumour(hold)) {
            api_.log(std::format("rumour in {} (planned): {}", hold, *planned));
            return planned;
        }
        // Now and then, talk of what an outfit is about to do here, or always does (planned events: signs, patterns).
        if (++eventRumourTurn_ % 3 == 0)
            if (auto e = world_->eventRumour(hold)) {
                api_.log(std::format("rumour in {} (planned event): {}", hold, *e));
                return *e;
            }
        if (eventRumourTurn_ % 3 == 2)  // or of what lies in some ruin for the first to come (world_squadlife.cpp)
            if (const auto find = world_->findRumour(); !find.empty()) {
                api_.log(std::format("rumour in {} (a find): {}", hold, find));
                return find;
            }
        if (eventRumourTurn_ % 3 == 1)  // or of who is out on the roads: the squad map has it then (world_squadmap.cpp)
            if (const auto roads = world_->squadRumour(hold); !roads.empty()) {
                api_.log(std::format("rumour in {} (the roads): {}", hold, roads));
                return roads;
            }
        auto r = tellRumour(*world_, hold);
        if (!r) {
            if (auto verse = world_->songVerse(hold)) return verse;
            return std::nullopt;
        }
        api_.log(std::format("rumour in {} ({}, score {:.2f}{}): {}", hold, toString(r->kind), r->score, r->namesPlayer ? ", names you" : "", r->text));
        learnFromRumour(*world_, *r, hold);  // the player heard it: the officers in it become known to him
        return r->text;
    }

    std::optional<BroadsheetInfo> broadsheet(const std::string& hold) override {
        if (!world_) return std::nullopt;
        return broadsheetOf(currentIssue(*world_, hold));
    }

    BroadsheetInfo broadsheetOf(const Issue& is) const {
        BroadsheetInfo b;
        b.paper = is.paper;
        b.name = is.masthead;
        for (const auto& p : papers())
            if (is.paper == p.key) b.name = p.name;
        b.number = is.number;
        b.price = kBroadsheetPrice;
        b.owned = world_->news().owns(is.paper, is.number);
        b.edition = is.edition;
        b.pageJson = issueJson(is, *world_);
        const BookText text = renderIssue(is, *world_);
        b.bookText = text.str(BookText::Format::Skyrim);
        b.plainText = text.str(BookText::Format::Plain);
        return b;
    }

    std::vector<BackIssue> backIssues(const std::string& hold) const override {
        std::vector<BackIssue> out;
        if (!world_) return out;
        const std::string here = paperFor(hold).key;
        auto place = [&](const std::string& key) {
            if (key == here) return -1;  // this hold's first, then the nearest
            const auto it = std::ranges::find_if(papers(), [&](const Paper& p) { return key == p.key; });
            return (it == papers().end() ? 99 : holdDistance(it->holds[0], hold)) * 100 + static_cast<int>(it - papers().begin());
        };
        for (const auto& is : world_->news().issues) {
            BackIssue b{ .paper = is.paper, .name = is.masthead, .number = is.number, .price = kBroadsheetPrice, .owned = world_->news().owns(is.paper, is.number) };
            for (const auto& p : papers())
                if (is.paper == p.key) b.name = p.name;
            b.date = formatDate(is.hour);
            if (!is.headlines.empty()) b.lead = is.headlines[0].headline;
            out.push_back(std::move(b));
        }
        std::ranges::stable_sort(out, [&](const BackIssue& a, const BackIssue& b) { return a.paper != b.paper ? place(a.paper) < place(b.paper) : a.number > b.number; });
        return out;
    }
    std::optional<BroadsheetInfo> issue(const std::string& paper, int number) const override {
        const Issue* is = world_ ? findIssue(*world_, paper, number) : nullptr;
        return is ? std::optional(broadsheetOf(*is)) : std::nullopt;
    }

    std::vector<BroadsheetInfo> broadsheetsOwned() const override {
        std::vector<BroadsheetInfo> out;
        if (!world_) return out;
        for (const auto& is : world_->news().issues)  // in the order they were first asked for
            if (world_->news().owns(is.paper, is.number)) out.push_back(broadsheetOf(is));
        std::ranges::stable_sort(out, [](const BroadsheetInfo& a, const BroadsheetInfo& b) { return a.number > b.number; });  // numbers run by date, the same for every paper
        return out;
    }

    void broadsheetBought(const std::string& paper, int number) override {
        if (!world_ || world_->news().owns(paper, number)) return;
        world_->news().bought.push_back(std::format("{}:{}", paper, number));
        if (const Issue* is = findIssue(*world_, paper, number)) learnFromIssue(*world_, *is);
        if (world_->news().bought.size() > 160) world_->news().bought.erase(world_->news().bought.begin());
    }

    // ---- camps ----
    // ---- alliances ----
    std::string allianceBound(const Alliance& a) const {
        if (a.againstPlayer) return "against you";
        if (const Outfit* x = world_->outfit(a.against)) return std::format("against {}", x->name);
        const auto& d = world_->data().alliances;
        auto c = d.causes.find(a.cause);
        if (c == d.causes.end()) return {};
        const Outfit* of = world_->outfit(a.of);
        auto st = of ? d.outfits.find(of->key) : d.outfits.end();
        const int stance = st != d.outfits.end() && st->second.causes.contains(a.cause) ? st->second.causes.at(a.cause) : 1;
        return std::format("bound by {}", stance < 0 ? c->second.againstText : c->second.forText);
    }
    std::vector<AllianceView> alliances() const override {
        std::vector<AllianceView> out;
        if (!world_) return out;
        for (const auto& a : world_->alliances()) {
            if (a.secret && !a.revealed) continue;
            const Outfit* x = world_->outfit(a.of);
            const Outfit* y = world_->outfit(a.with);
            if (!x || !y) continue;
            AllianceView v;
            v.a = x->key;
            v.b = y->key;
            v.aName = x->name;
            v.bName = y->name;
            v.tier = std::string(toString(a.tier));
            v.origin = std::string(toString(a.origin));
            v.bound = allianceBound(a);
            v.since = formatDate(a.since);
            v.days = static_cast<int>((world_->now() - a.since) / kHoursPerDay);
            v.trust = a.trust;
            v.strength = std::clamp(a.strength - a.strain, 0.0f, 100.0f);
            v.uneasy = a.uneasy;
            v.againstPlayer = a.againstPlayer;
            out.push_back(std::move(v));
        }
        return out;
    }
    FactionTies factionTies(const std::string& key) const override {
        FactionTies t;
        if (!world_) return t;
        auto it = std::ranges::find(world_->outfits(), key, &Outfit::key);
        if (it == world_->outfits().end()) return t;
        const Outfit* o = &*it;
        for (const auto& a : world_->alliances()) {
            if (!a.involves(o->id) || (a.secret && !a.revealed)) continue;
            const Outfit* y = world_->outfit(a.other(o->id));
            if (!y) continue;
            const std::string bound = allianceBound(a);
            t.allies.push_back(std::format("{} ({}{})", y->name, toString(a.tier), bound.empty() ? "" : ", " + bound));
        }
        std::vector<std::pair<float, std::string>> rivals;
        for (const auto& y : world_->outfits()) {
            if (y.id == o->id || !y.present()) continue;
            const bool war = std::ranges::any_of(world_->wars(), [&](const War& w) {
                return w.running() && ((w.attacker == o->id && w.defender == y.id) || (w.attacker == y.id && w.defender == o->id));
            });
            const float r = world_->relationValue(o->id, y.id);
            if (!war && r > -50) continue;
            rivals.emplace_back(war ? -1000.0f : r, std::format("{} ({})", y.name, war ? "at war" : r <= -80 ? "blood feud" : "bad blood"));
        }
        std::ranges::sort(rivals, {}, &std::pair<float, std::string>::first);
        for (std::size_t i = 0; i < rivals.size() && i < 6; ++i) t.rivals.push_back(rivals[i].second);
        for (const auto& b : world_->allianceBreaks()) {
            if ((b.a != o->id && b.b != o->id) || b.why == AllianceEnd::Refused) continue;
            if (const Outfit* y = world_->outfit(b.a == o->id ? b.b : b.a)) t.broken.push_back(std::format("{} ({})", y->name, toString(b.why)));
        }
        return t;
    }
    TurnAllyResult turnAlly(const std::string& target, const std::string& ally, int gold) override {
        Outfit* t = world_ ? world_->outfitByKey(target) : nullptr;
        Outfit* y = world_ ? world_->outfitByKey(ally) : nullptr;
        if (!t || !y) return { false, gold, "There is no such alliance to break." };
        const auto r = world_->turnAlly(t->id, y->id, gold);
        return { r.broke, r.refund, r.text };
    }

    std::vector<CampView> camps() const override {
        std::vector<CampView> out;
        if (!world_) return out;
        const auto& cs = world_->camps();
        // Nemeses by outfit and the ground they were last seen on, once (camps() runs twice a second).
        std::set<std::pair<OutfitId, std::string>> nemesisGround;
        for (const auto& [id, p] : world_->people())
            if (p.nemesis && p.active()) nemesisGround.insert({ p.outfit, p.lastSeenHold });
        for (std::size_t i = 0; i < cs.size(); ++i) {
            const Camp& c = cs[i];
            CampView v;
            v.index = static_cast<int>(i);
            v.name = c.name;
            v.hold = c.hold;
            v.location = c.location;
            v.form = c.form;
            v.strongbox = c.strongbox;
            const Outfit* o = world_->outfit(c.holder);
            v.holderKey = o ? o->key : std::string{};
            v.holderName = o ? o->name : std::string{};
            v.lastStand = o && o->lastStand();
            v.outlaw = o && world_->outlaw(o->id);
            v.dweller = o && world_->dweller(o->id);
            v.dark = c.dark;
            v.gateQuest = c.gateQuest;
            v.gateForm = c.gateForm;
            v.gateStage = c.gateStage;
            v.hostile = o && (o->playerHeat >= 30 || nemesisGround.contains({ o->id, c.hold }));  // same rule as World::campHostile
            v.treasury = c.treasury;
            v.supplies = c.supplies;
            v.suppliesBurned = o && world_->suppliesBurned(o->id);
            v.treasuryCoin = o ? world_->treasuryCoin(o->id) : 0;
            v.stocked = c.stocked;
            v.strongboxRef = c.strongboxRef;
            v.gameCleared = c.gameCleared;
            out.push_back(std::move(v));
        }
        return out;
    }

    void campEvent(const CampEvent& ev) override {
        if (!world_) return;
        switch (ev.kind) {
        case CampEvent::Kind::Seen: world_->campSeen(ev.camp, ev.cleared); break;
        case CampEvent::Kind::Cleared:
            world_->campSeen(ev.camp, true);
            world_->campCleared(ev.camp, ev.byPlayer);
            break;
        case CampEvent::Kind::Reset: world_->campReset(ev.camp); break;
        case CampEvent::Kind::Taken: world_->campCleared(ev.camp, true); break;
        case CampEvent::Kind::CoinStocked: world_->treasuryStocked(ev.camp, ev.amount, ev.ref); break;
        case CampEvent::Kind::CoinTaken: world_->robTreasury(ev.camp, ev.amount); break;
        case CampEvent::Kind::SuppliesDestroyed: world_->destroySupplies(ev.camp, ev.share); break;
        case CampEvent::Kind::CaravanRaided: world_->raidCaravan(ev.caravan, ev.byPlayer); break;
        }
    }

    std::optional<CartOffer> cartPoll(const AlifeContext& ctx) override { return world_ ? world_->cartPoll(ctx) : std::nullopt; }

    std::optional<CaravanEncounter> cartPlace(std::uint32_t caravan, const CartSpot& at, double hours, bool attacks) override {
        const Caravan* k = world_ ? world_->cartPlace(caravan, at.along, hours, attacks) : nullptr;
        if (!k) return std::nullopt;
        CaravanEncounter enc;
        enc.caravan = k->id;
        const Outfit* o = world_->outfit(k->outfit);
        enc.outfitKey = o ? o->key : std::string{};
        enc.name = o ? o->name : std::string{};
        enc.from = k->from.empty() ? k->fromTown : k->from;
        enc.to = k->to;
        enc.trade = k->trade;
        if (auto g = world_->data().carts.goods.find(k->goods); g != world_->data().carts.goods.end()) enc.goods = g->second.name;
        enc.outlaw = world_->outlaw(k->outfit);
        enc.hostile = o && o->playerHeat >= 30;
        enc.coin = static_cast<int>(static_cast<float>(k->coin) * (1.0f - k->taken));
        enc.items = world_->cartItems(*k);
        for (float back = 900.0f; back > 0; back -= 60.0f)
            if (at.along - back >= 0) enc.trail.push_back(world_->cartAt(*k, at.along - back));
        enc.trail.push_back(world_->cartAt(*k, at.along));
        for (PersonId id : k->guards)
            if (const Person* p = world_->person(id); p && p->active()) enc.riders.push_back(request(*p, "caravan", enc.hostile));
        api_.log(std::format("cart: {} of {} from {} to {} on the road, {:.0f} of {:.0f} units of the way", enc.goods, enc.outfitKey, enc.from, enc.to, at.along, k->length));
        return enc;
    }

    CartStep cartStep(std::uint32_t caravan, const GraphPoint& horse, double hours) override { return world_ ? world_->cartStep(caravan, horse, hours) : CartStep{}; }
    std::optional<CartAttack> cartAttack(std::uint32_t caravan) override { return world_ ? world_->cartAttack(caravan) : std::nullopt; }
    void cartEvent(const CartEvent& ev) override {
        if (world_) world_->cartEvent(ev);
    }
    std::vector<CartView> carts(double hours) const override { return world_ ? world_->cartViews(hours) : std::vector<CartView>{}; }

    std::optional<Loadout> loadoutFor(std::uint32_t gameRef) const override {
        const Person* p = world_ ? world_->personByGameRefConst(gameRef) : nullptr;
        if (!p || !p->alive) return std::nullopt;
        Loadout l = world_->loadout(*p);
        if (l.tier < 0) return std::nullopt;
        return l;
    }

    std::optional<GearView> gearView(std::uint32_t person) const override {
        const Person* p = world_ ? world_->person(static_cast<PersonId>(person)) : nullptr;
        if (!p) return std::nullopt;
        GearView v = world_->gearView(*p);
        if (v.tierIndex < 0) return std::nullopt;
        return v;
    }

    std::vector<SpawnRequest> campGuards(int camp, int count) override {
        std::vector<SpawnRequest> out;
        if (!world_) return out;
        for (PersonId id : world_->campGarrison(camp, count))
            if (const Person* p = world_->person(id)) out.push_back(request(*p, "guard", world_->campHostile(camp)));
        return out;
    }

    std::vector<SearchParty> searchParties(const std::string& hold) override {
        std::vector<SearchParty> out;
        if (!world_) return out;
        for (const auto& v : world_->searchParties(hold)) {
            SearchParty sp;
            sp.caseId = v.caseId;
            sp.bodyRef = v.bodyRef;
            sp.outfitKey = v.outfitKey;
            sp.victimName = v.victimName;
            sp.hold = v.hold;
            sp.foundAt = v.foundAt;
            const Outfit* o = world_->outfit(world_->person(v.victim) ? world_->person(v.victim)->outfit : kNoOutfit);
            for (PersonId id : v.men)
                if (const Person* p = world_->person(id)) sp.men.push_back(request(*p, "search", o && o->playerHeat >= 60));
            out.push_back(std::move(sp));
        }
        return out;
    }
    void searchPlaced(std::uint32_t caseId) override {
        if (world_) world_->searchInGame(caseId);
    }
    std::string searchArrived(std::uint32_t caseId, bool playerAtBody) override {
        if (!world_) return {};
        std::string text = world_->searchArrived(caseId, playerAtBody);
        if (!text.empty()) api_.log(std::format("search: {}", text));
        return text;
    }

    std::vector<CheckpointView> checkpoints() const override { return world_ ? world_->checkpointViews() : std::vector<CheckpointView>{}; }
    CheckpointOffer checkpointStop(std::uint32_t post, const CheckpointFacts& f) override {
        if (!world_) return Simulation::checkpointStop(post, f);
        return world_->checkpointStop(post, f);
    }
    CheckpointOutcome checkpointChoice(std::uint32_t post, CheckpointOption choice, const CheckpointFacts& f) override {
        if (!world_) return Simulation::checkpointChoice(post, choice, f);
        return world_->checkpointChoice(post, choice, f);
    }
    void checkpointEvent(const CheckpointEvent& ev) override {
        if (world_) world_->checkpointEvent(ev);
    }
    std::string guardBase(const std::string& outfitKey) const override { return world_ ? world_->guardBase(outfitKey) : std::string{}; }
    std::vector<SpawnRequest> checkpointGuards(std::uint32_t post, int count) override {
        std::vector<SpawnRequest> out;
        if (!world_) return out;
        const CheckpointPost* cp = world_->post(post);
        const Outfit* o = cp ? world_->outfit(cp->outfit) : nullptr;
        const bool hostile = o && o->playerHeat >= 60.0f;
        for (PersonId id : world_->postGarrison(post))
            if (static_cast<int>(out.size()) < count)
                if (const Person* p = world_->person(id)) out.push_back(request(*p, "checkpoint", hostile));
        return out;
    }
    std::vector<SpawnRequest> checkpointRaiders(std::uint32_t post) override {
        std::vector<SpawnRequest> out;
        if (!world_) return out;
        for (PersonId id : world_->raidLeaders(post))
            if (const Person* p = world_->person(id)) out.push_back(request(*p, "raider", false));
        return out;
    }

private:
    // The game's look at a kill, in the world's terms: witnesses get their outfit (and person, if known).
    KillSight sightOf(const GameEvent& ev) const {
        KillSight k;
        k.scanned = ev.sightScanned;
        k.clues = ev.clues;
        for (const auto& o : ev.seenBy) {
            KillWitness w;
            w.gameRef = o.who.gameRef;
            w.name = o.who.gameName;
            w.temper = static_cast<Temper>((o.who.gameRef * 2654435761u >> 16) % static_cast<std::uint32_t>(Temper::Count));  // stable per NPC
            w.outfit = outfitFor(o.who);
            if (const Person* p = world_->personByGameRefConst(o.who.gameRef)) {
                w.person = p->id;
                w.name = p->displayName();
                w.temper = p->temper;
                w.outfit = p->outfit;
            }
            w.metres = o.metres;
            w.sawKill = o.sawKill;
            const Person* seer = world_->person(w.person);
            w.sawFace = o.sawFace && (!o.masked || (seer && world_->knowsUnderMask(*seer)));
            if (!w.sawFace) {
                w.wore = ev.killerWore;
                w.woreKeywords = ev.killerWoreKeywords;
            }
            k.witnesses.push_back(std::move(w));
        }
        return k;
    }

    // Healed or "saved" in the middle of a fight with the player (a healing aura that reaches everyone, his enemy's enemy
    // cut down): no kindness, and nobody owes for it. A beaten man on the ground is another matter.
    bool helpsFoe(const GameEvent& ev) const {
        std::uint32_t ref = 0;
        if (ev.kind == GameEvent::Kind::GoodDeed && (ev.deed == Deed::Healed || ev.deed == Deed::Rescue) && !ev.downed) ref = ev.actor.gameRef;
        else if (ev.kind == GameEvent::Kind::Rescue && ev.rescuerIsPlayer) ref = ev.other.gameRef;
        else if (ev.kind == GameEvent::Kind::Rescue && ev.rescuedIsPlayer) ref = ev.actor.gameRef;
        const Person* p = ref ? world_->personByGameRefConst(ref) : nullptr;
        return p && world_->inFight(*p);
    }

    // Who saved whom from whom. Strangers become people (they can hold a debt); the attacker, if he is nobody the world
    // knows, stands for his outfit.
    void rescue(const GameEvent& ev) {
        auto partyOf = [&](const ActorInfo& a, bool isPlayer, bool makePerson) -> std::optional<Party> {
            if (isPlayer) return Party::player();
            if (!a.gameRef) return std::nullopt;
            if (Person* p = world_->personByGameRef(a.gameRef)) return Party::person(p->id);
            if (!makePerson || a.unique) {
                const OutfitId o = outfitFor(a);
                return o != kNoOutfit ? std::optional<Party>(Party::outfit(o)) : std::nullopt;
            }
            return Party::person(meet(a, outfitFor(a)).id);
        };
        const auto rescuer = partyOf(ev.actor, ev.rescuerIsPlayer, true);
        const auto rescued = partyOf(ev.other, ev.rescuedIsPlayer, true);
        if (!rescuer || !rescued || (!rescuer->isPlayer() && !rescued->isPlayer() && rescuer->kind == PartyKind::Outfit)) return;
        const auto attacker = ev.attackerKnown ? partyOf(ev.third, false, false) : std::nullopt;
        const std::string hold = !ev.actor.hold.empty() ? ev.actor.hold : ev.other.hold;
        world_->recordRescue(*rescuer, *rescued, attacker, ev.lifeSaved, hold, ev.witnessed);
    }

    // A debtor near enough to step in (an inn, an arrest, a fight being lost): the game brings him in by the nearest way
    // out of sight (he walks over if he's in the world already); never placed beside the player.
    void bringIn(PersonId id) {
        const Person* p = world_->person(id);
        if (!p) return;
        SpawnRequest s;
        s.requestId = nextRequest_++;
        s.person = id;
        s.gameBase = p->gameBase;
        s.displayName = p->displayName();
        s.race = p->race;
        s.female = p->female;
        s.ally = true;
        s.existingRef = p->gameRef;
        s.gear = world_->loadout(*p);
        s.horse = p->horse;
        pending_[s.requestId] = id;
        approach(s, urgentApproach());
    }

    static Approach urgentApproach() {
        Approach a;
        a.urgent = true;
        a.lead = true;
        return a;
    }

    // A journey got there: everyone in it is brought in by the game from out of sight, on the side they came from.
    void dispatch(const Arrival& arr) {
        const EncounterRequest& req = arr.req;
        std::vector<OutfitId> crewOutfits;  // allied outfits riding together (world_alliances.cpp)
        for (PersonId id : req.crew)
            if (const Person* p = world_->person(id); p && p->outfit != kNoOutfit && std::ranges::find(crewOutfits, p->outfit) == crewOutfits.end())
                crewOutfits.push_back(p->outfit);
        if (const Person* p = world_->person(req.lead); p && p->outfit != kNoOutfit && std::ranges::find(crewOutfits, p->outfit) == crewOutfits.end())
            crewOutfits.push_back(p->outfit);
        if (crewOutfits.size() < 2) crewOutfits.clear();
        auto send = [&](PersonId id, bool lead) {
            const Person* p = world_->person(id);
            if (!p) return;
            SpawnRequest s;
            s.requestId = nextRequest_++;
            s.person = id;
            s.gameBase = p->gameBase;
            s.existingRef = p->gameRef;  // still in the world (his camp, the road): that very man comes
            const Outfit* o = world_->outfit(p->outfit);
            if (!o) o = world_->outfit(req.outfit);  // outfitless people sent in an outfit's colours (hit squads)
            s.outfitKey = o ? o->key : std::string{};
            s.race = p->race;
            s.female = p->female;
            s.displayName = p->displayName();
            s.hate = p->hate;
            s.injuries = p->injuries;
            s.might = p->might;
            s.horse = p->horse;
            s.gear = world_->loadout(*p);  // what he wears now: his tier, spoils, the player's things as trophies
            if (arr.ally) {
                s.ally = true;
            } else {
                s.hostile = req.kind == EncounterKind::Meeting ? false : lead ? p->hate >= Hate::Vengeful : true;
                if (req.kind == EncounterKind::JobMark) s.hostile = false;     // the player's job decides what happens to him
                if (req.kind == EncounterKind::HiredBlades || req.kind == EncounterKind::JobAmbush) s.hostile = true;  // paid to kill; come to free him
                if (const Follower* target = world_->followerById(req.targetFollower)) {
                    s.targetRef = target->gameRef;
                    const FollowerGrudge* g = world_->grudgeAgainst(*p, target->id);
                    s.hate = g ? g->hate : Hate::Resentful;
                    s.hostile = true;  // he came for blood; the player can still step in
                }
                for (const auto& [fid, f] : world_->followers())
                    if (f.withPlayer && f.nemesis == id) s.avengerRef = f.gameRef;
                const MortalAid aid = world_->aidFor(id);
                s.blessing = aid.blessing;
                s.blessingText = aid.blessingText;
                s.rescue = aid.rescue;
                s.rescueText = aid.rescueText;
                s.outlaw = world_->outlaw(p->outfit);
                s.titleCard = lead && p->nemesis;  // his title card when he comes into view (gb/ui.h)
                // A joint crew: he joins the other outfits' game factions so allies don't fall on each other (guards never).
                for (OutfitId other : crewOutfits)
                    if (const Outfit* x = world_->outfit(other); x && other != p->outfit && x->alsoFactions.empty() && !x->gameFactions.empty())
                        s.bandFactions.push_back(x->gameFactions.front());
            }
            Approach how;
            how.journey = arr.journey;
            how.fromHold = arr.fromHold;
            how.fromLocation = arr.fromLocation;
            how.bearing = arr.bearing;
            how.bearingKnown = arr.bearingKnown;
            how.lead = lead;
            how.hoursOnRoad = arr.hoursOnRoad;
            how.ambush = arr.ambush;
            pending_[s.requestId] = id;
            approach(s, how);
        };
        api_.log(std::format("arrival: {} ({} from {}, {:.0f} h on the road{})", req.reason, arr.ally ? "ally" : "hunt", arr.fromHold, arr.hoursOnRoad,
                             arr.mounted ? ", mounted" : ""));
        if (req.lead) send(req.lead, true);
        for (PersonId id : req.crew) send(id, !req.lead && id == req.crew.front());
        for (const auto& l : req.late) late_.push_back({ l, req.lead, l.afterHours });  // nemesis-intro: those who join the fight under way
    }

    // A printed funeral under way where the player stands: the mourners gather, and a nemesis among them makes a scene.
    // The player walked into an inn on a man's evening there: he is at a table (once a day; a Murderous man draws
    // steel, anyone else just drinks).
    void evening(int inn) {
        const std::int64_t now = world_->now();
        for (PersonId id : world_->drinkersAt(inn, now)) {
            Person* p = world_->person(id);
            if (!p || drankOn_[id] == now / 24) continue;
            drankOn_[id] = now / 24;
            SpawnRequest s = request(*p, "drinker", p->hate >= Hate::Murderous);
            s.hostile = p->hate >= Hate::Murderous;
            api_.log(std::format("evening: {} at {}", p->displayName(), kInns[static_cast<std::size_t>(inn)].name));
            if (world_->knowsFact(*p, Fact::Routine) || p->metPlayer)
                api_.notice(NoticeMsg{ .key = "nemesis.drinking", .text = std::format("{} is drinking at {}, as you were told.", p->displayName(), kInns[static_cast<std::size_t>(inn)].name), .person = p->id });
            spawn(s, 3.0f, 8.0f);
        }
    }

    void funeral(const std::string& hallTown) {
        auto g = attendFuneral(*world_, hallTown);
        if (!g) return;
        api_.notice(NoticeMsg{ .key = "funeral", .text = std::format("Mourners have gathered for {}.", g->notice.name) });
        api_.log(std::format("funeral: {} in {}, {} mourners, {} softened{}", g->notice.name, g->notice.hall, g->mourners.size(), g->softened.size(),
                             g->nemesis ? ", a nemesis among them" : ""));
        for (PersonId id : g->mourners) {
            const Person* p = world_->person(id);
            if (!p) continue;
            SpawnRequest s;
            s.requestId = nextRequest_++;
            s.person = id;
            s.gameBase = p->gameBase;
            const Outfit* o = world_->outfit(p->outfit);
            s.outfitKey = o ? o->key : std::string{};
            s.race = p->race;
            s.female = p->female;
            s.displayName = p->displayName();
            s.hate = p->hate;
            s.hostile = id == g->nemesis && p->hate >= Hate::Murderous;  // a Vengeful nemesis glares; a Murderous one draws steel
            s.gear = world_->loadout(*p);
            pending_[s.requestId] = id;
            spawn(s, 3.0f, 8.0f);  // inside the hall
        }
    }

    std::optional<JobView> pollJobOffer(const PlayerState& st) override {
        if (!world_) return std::nullopt;
        PlayerContext ctx{ st.hold, st.inTown, st.inQuestScene, st.night, st.speed };
        auto offer = world_->nextJobOffer(ctx);
        if (!offer) return std::nullopt;
        // The member who brings it walks up, if the game can place him; otherwise a runner brings word.
        if (offer->giverBase && !offer->giverPresent) {
            for (const auto& j : world_->playerJobs())
                if (j.id == offer->id)
                    if (const Person* g = world_->person(j.giver)) {
                        SpawnRequest s;
                        s.requestId = nextRequest_++;
                        s.person = g->id;
                        s.gameBase = g->gameBase;
                        s.outfitKey = offer->employerKey;
                        s.race = g->race;
                        s.female = g->female;
                        s.displayName = g->displayName();
                        s.hostile = false;
                        pending_[s.requestId] = g->id;
                        spawnNear(s, 6.0f, 12.0f);
                    }
        }
        api_.log(std::format("job offer {}: {} ({}) {}", offer->id, offer->employer, offer->typeName, offer->text));
        return offer;
    }
    bool answerJob(std::uint32_t id, bool accept) override { return world_ && world_->answerJob(id, accept); }
    std::vector<JobView> jobs() const override { return world_ ? world_->jobViews() : std::vector<JobView>{}; }
    std::vector<JobWatch> jobWatches() const override { return world_ ? world_->jobWatches() : std::vector<JobWatch>{}; }
    std::vector<JobView> jobJournal() override { return world_ ? world_->jobJournal() : std::vector<JobView>{}; }
    std::vector<JobPayout> collectJobPayouts() override { return world_ ? world_->takeJobPayouts() : std::vector<JobPayout>{}; }
    PostedAnswer takeNotice(std::uint32_t job) override {
        if (!world_) return {};
        PostedAnswer a = world_->takePostedJob(job);
        api_.log(std::format("notice {}: {} ({})", job, a.ok ? "taken" : "not taken", a.text));
        return a;
    }
    bool trackJob(std::uint32_t job, bool on) override { return world_ && world_->trackJob(job, on); }
    std::vector<HuntPack> huntPacks() const override { return world_ ? world_->huntPacks() : std::vector<HuntPack>{}; }
    void packCounted(std::uint32_t job, int left) override { if (world_) world_->packCounted(job, left); }
    void jobGoods(std::uint32_t job, bool ready) override { if (world_) world_->jobGoods(job, ready); }
    std::vector<CaptiveSpawn> jobCaptives(const std::string& location) override {
        std::vector<CaptiveSpawn> out;
        if (!world_) return out;
        for (const auto& c : world_->jobCaptives(location))
            if (const Person* p = world_->person(c.person)) out.push_back({ c.id, c.agent, c.holder, p->gameRef, request(*p, "captive", false) });
        for (auto& c : out) c.who.hostile = false;
        return out;
    }
    std::string escortStruck(std::uint32_t gameRef) override {
        const Person* p = world_ ? world_->personByGameRef(gameRef) : nullptr;
        return p ? world_->escortStruck(p->id) : std::string{};
    }
    std::string creatureForm(const std::string& key) const override {
        const CreatureKind* c = data_.jobs.creature(key);
        return c ? c->form : std::string{};
    }
    std::vector<QuestGate> jobGates() const override {
        auto gates = data_.jobs.gates();
        for (const auto& q : data_.politics.peaceQuests)   // the civil war's end shuts the wartime behaviours
            if (const auto colon = q.find(':'); colon != std::string::npos)
                gates.push_back(QuestGate{ q.substr(0, colon), { std::atoi(q.c_str() + colon + 1) }, false });
        for (auto& r : data_.recruit.gates()) gates.push_back(std::move(r));      // recruitment's quest gates ride the same poll
        for (auto& r : data_.membership.gates()) gates.push_back(std::move(r));   // ...and membership's (kin and block stages)
        for (const auto& d : data_.outfits)  // an island outfit's exceptions that wait on a quest (Miraak's cult)
            if (!d.outfit.abroadQuest.empty()) gates.push_back(QuestGate{ d.outfit.abroadQuest, { d.outfit.abroadStage }, false });
        if (world_)
            for (auto& r : world_->surgeGates()) gates.push_back(std::move(r));   // what stirs the factions up (world_surges.cpp)
        return gates;
    }

    // ---- interrogation and leads (world_intel.cpp) ----
    bool interrogable(std::uint32_t gameRef) const override {
        const Person* p = world_ ? world_->personByGameRefConst(gameRef) : nullptr;
        return p && world_->interrogable(*p);
    }
    std::optional<InterrogationResult> interrogate(std::uint32_t gameRef, const InterrogationContext& ctx) override {
        Person* p = world_ ? world_->personByGameRef(gameRef) : nullptr;
        if (!p) return std::nullopt;
        InterrogationResult r = world_->interrogate(p->id, ctx);
        api_.log(std::format("interrogation: {} ({}) pressed by {}: {} (talk {:.2f}, lie {:.2f}){}", p->displayName(), toString(p->temper), toString(ctx.how),
                             toString(r.outcome), r.chance, r.lieChance, r.lead ? std::format(", lead {}", r.lead) : std::string{}));
        return r;
    }
    std::vector<LeadView> leads() const override { return world_ ? world_->leadViews() : std::vector<LeadView>{}; }
    void leadReached(std::uint32_t lead) override {
        if (!world_) return;
        auto req = world_->reachLead(lead);
        if (!req) return;
        api_.log(std::format("lead {}: {}", lead, req->reason));
        auto spawn = [&](PersonId id) {
            const Person* p = world_->person(id);
            if (!p) return;
            SpawnRequest s = request(*p, req->kind == EncounterKind::LeadAmbush ? "ambush" : "intercept", true);
            s.injuries = p->injuries;
            s.might = p->might;
            if (!world_->outfit(p->outfit))
                if (const Outfit* o = world_->outfit(req->outfit)) s.outfitKey = o->key;
            api_.spawnNear(s, 25.0f, 60.0f);
        };
        if (req->lead) spawn(req->lead);
        for (PersonId id : req->crew) spawn(id);
    }
    void leadFightOver(std::uint32_t lead, bool won) override {
        if (world_) world_->leadFightOver(lead, won);
    }
    // action plans (world_plans.cpp): the steps of planned events
    std::vector<ActionView> pollActions(const ActionContext& ctx) override { return world_ ? world_->actionsNear(ctx) : std::vector<ActionView>{}; }
    bool actionStart(std::uint32_t id) override {
        if (!world_ || !world_->actionGoLive(id)) return false;
        api_.log(std::format("action {} live", id));
        return true;
    }
    void actionSpawned(std::uint32_t id, int actor, std::uint32_t gameRef) override {
        if (!world_) return;
        world_->actionSpawned(id, actor, gameRef);
        if (const PlannedEvent* e = world_->plannedEvent(id); e && actor >= 0 && actor < static_cast<int>(e->actors.size()))
            if (const Person* p = world_->person(e->actors[static_cast<std::size_t>(actor)])) api_.setDisplayName(gameRef, p->displayName());
    }
    void actionReport(std::uint32_t id, int step, StepState st, const std::string& note, bool seen) override {
        if (world_) world_->actionReport(id, step, st, note, seen);
    }
    void actionEnd(std::uint32_t id, PlanEnd how) override {
        if (!world_) return;
        world_->actionEnded(id, how);
        const ActionPlan* a = world_->actionPlan(id);
        const PlannedEvent* e = world_->plannedEvent(id);
        api_.log(std::format("action {} ended ({}): {}", id, a ? toString(a->how) : std::string_view{ "?" }, e ? e->outcome : std::string{}));
    }
    std::optional<ActionView> action(std::uint32_t id) const override {
        const ActionPlan* a = world_ ? world_->actionPlan(id) : nullptr;
        return a ? std::optional<ActionView>(world_->actionView(*a)) : std::nullopt;
    }
    std::vector<EvidenceView> evidenceToPlace(const ActionContext& ctx) const override {
        return world_ ? world_->evidenceToPlace(ctx) : std::vector<EvidenceView>{};
    }
    void evidencePlaced(std::uint32_t evidenceId) override {
        if (world_) world_->evidencePlaced(evidenceId);
    }
    std::uint32_t planTestVisit(const std::string& placeKey) override {
        if (!world_) return 0;
        const PlannedId id = world_->planTestVisit(placeKey);
        if (const PlannedEvent* e = world_->plannedEvent(id))
            api_.log(std::format("action {}: test night visit to {} by {}, {} to {}", id, placeKey, world_->person(e->actors.front())->displayName(),
                                 formatDate(e->from), formatDate(e->until)));
        else
            api_.log(std::format("action: no test visit to {} (no such place, or no outfit with a camp to send someone from)", placeKey));
        return id;
    }
    // ---- hunts (world_hunts.cpp) ----
    void applySettings(const WorldSettings& s, const DefeatData& d) override {
        const float moon = settings_.hunts.moonDayOffset;
        settings_ = s;
        settings_.hunts.moonDayOffset = moon;
        data_.defeat = d;
        if (world_) world_->applySettings(settings_, d);
    }
    void setMoonDayOffset(float days) override {
        settings_.hunts.moonDayOffset = days;
        if (world_) world_->settings().hunts.moonDayOffset = days;
    }
    std::optional<HuntView> huntView(std::uint32_t person) const override {
        if (!world_ || !world_->person(person)) return std::nullopt;
        return world_->huntView(person);
    }
    std::vector<TownPresence> townsfolkOut(const std::string& town) override { return world_ ? world_->townsfolkOut(town) : std::vector<TownPresence>{}; }
    std::string townsfolkFace(PersonId person, const std::vector<std::string>& faces) override { return world_ ? world_->townsfolkFace(person, faces) : std::string{}; }
    void townsfolkPlaced(PersonId person, std::uint32_t gameRef) override {
        if (world_) world_->townsfolkPlaced(person, gameRef);
    }
    bool townsfolkGone(PersonId person) override { return !world_ || world_->townsfolkGone(person); }
    bool townsfolkGoneRef(std::uint32_t gameRef) override {
        const Person* p = world_ ? world_->personByGameRefConst(gameRef) : nullptr;
        return !p || world_->townsfolkGone(p->id);  // his gameRef cleared: the game will give that FF id to someone else
    }
    float townsfolkRadius() const override { return data_.townsfolk.radius; }

    std::optional<std::string> briarAbility(std::uint32_t gameRef) const override {
        const Person* p = world_ ? world_->personByGameRefConst(gameRef) : nullptr;
        const HuntMark* m = p ? world_->huntMark(p->id) : nullptr;
        if (!m || !m->briarheart || data_.hunts.briarAbility.empty()) return std::nullopt;
        return data_.hunts.briarAbility;
    }

    std::vector<std::pair<std::string, int>> warQuests() const override {
        std::vector<std::pair<std::string, int>> out;
        for (const auto& e : data_.recruit.warEvents) out.push_back({ e.quest, e.stage });
        return out;
    }

    // ---- the player's memberships ----
    void playerProfile(const PlayerProfile& p) override {
        if (!world_) return;
        world_->setPlayerProfile(p);
        world_->publicCatchUp();
    }
    void playerSeenFighting(const PublicSight& s) override {
        if (world_) world_->playerSeenFighting(s);
    }
    std::optional<MembershipPrompt> membershipPrompt(std::uint32_t gameRef, const std::string& gameName) override {
        if (!world_) return std::nullopt;
        Person* p = world_->personByGameRef(gameRef);
        if (!p && !gameName.empty()) {
            p = world_->loreLeaderNamed(gameName);  // the game's own leader, met in his hall
            if (p && !p->gameRef) p->gameRef = gameRef;
        }
        return p ? world_->membershipPrompt(p->id) : std::nullopt;
    }
    JoinAnswer askToJoin(const std::string& key, std::uint32_t recruiterRef) override {
        if (!world_) return {};
        const Person* p = world_->personByGameRefConst(recruiterRef);
        JoinAnswer a = world_->askToJoin(key, p ? p->id : kNoPerson);
        api_.log(std::format("membership: asked to join {}: {}{}", key, a.joined ? "joined" : a.trial ? "trial set" : "refused (" + a.reason + ")",
                             a.text.empty() ? "" : " - " + a.text));
        return a;
    }
    bool challengeLeader(const std::string& key) override { return world_ && world_->challengeLeader(key).has_value(); }
    bool leaveMembership(const std::string& key) override { return world_ && world_->leaveMembership(key); }
    bool debugJoin(const std::string& key) override { return world_ && world_->debugJoin(key); }
    std::vector<std::pair<std::string, std::string>> joinable() const override { return world_ ? world_->joinable() : std::vector<std::pair<std::string, std::string>>{}; }
    void debugReputation(float delta) override { if (world_) world_->debugReputation(delta); }
    std::vector<MembershipView> memberships() const override { return world_ ? world_->membershipViews() : std::vector<MembershipView>{}; }
    std::vector<MemberFaction> memberFactions() const override { return world_ ? world_->memberFactions() : std::vector<MemberFaction>{}; }
    std::vector<std::string> membershipFactionNames() const override {
        std::vector<std::string> out;
        for (const auto& [key, d] : data_.membership.defs) {
            auto add = [&](const std::string& f) {
                if (std::ranges::find(out, f) == out.end()) out.push_back(f);
            };
            for (const auto& f : d.gameFactions) add(f);
            if (d.gameFactions.empty())
                for (const auto& o : data_.outfits)
                    if (o.outfit.key == d.outfit && !o.outfit.gameFactions.empty()) add(o.outfit.gameFactions.front());
        }
        return out;
    }

    // ---- the player's story (world_story.cpp) ----
    void storyReport(const StoryReport& r) override {
        if (!world_) return;
        const std::size_t before = world_->story().size();
        world_->storyReport(r);
        for (std::size_t i = before; i < world_->story().size(); ++i) {
            const StoryEntry& e = world_->story()[i];
            api_.log(std::format("story: {} {} - {}", e.dated ? formatDay(e.hour) : "by " + formatDay(e.hour), e.key, e.text));
        }
    }
    std::vector<StoryLine> playerStory() const override { return world_ ? world_->storyLines() : std::vector<StoryLine>{}; }

    bool alifeOn() const override { return world_ && world_->alifeOn(); }
    AlifeRules alifeRules() const override { return settings_.alife; }
    std::vector<SquadOrder> alifePoll(const AlifeContext& ctx) override { return world_ ? world_->alifePoll(ctx) : std::vector<SquadOrder>{}; }
    void alifeReport(const SquadReport& r) override {
        if (world_) world_->alifeReport(r);
    }
    std::vector<RemainsView> alifeRemains(const AlifeContext& ctx) const override { return world_ ? world_->alifeRemains(ctx) : std::vector<RemainsView>{}; }
    void alifeRemainsLaid(std::uint32_t id) override {
        if (world_) world_->alifeRemainsLaid(id);
    }
    std::vector<ClearedCampView> alifeClearedCamps(const AlifeContext& ctx) const override {
        return world_ ? world_->alifeClearedCamps(ctx) : std::vector<ClearedCampView>{};
    }
    void alifeCampSettled(const std::string& location) override {
        if (world_) world_->alifeCampSettled(location);
    }
    std::vector<SquadView> alifeSquads() const override { return world_ ? world_->alifeSquads() : std::vector<SquadView>{}; }
    std::string squadManName(SquadId squad, int member) const override { return world_ ? world_->squadManName(squad, member) : std::string{}; }
    bool squadManAlive(std::uint32_t man) const override { return world_ && world_->squadManAlive(man); }
    std::vector<SquadGround> squadGround() const override { return world_ ? world_->squadGround() : std::vector<SquadGround>{}; }
    std::vector<SquadMap> squadMaps() const override { return world_ ? world_->squadMaps() : std::vector<SquadMap>{}; }
    Rankings rankings() const override {
        Rankings r = world_ ? world_->rankings() : Rankings{};
        for (auto& f : r.factions)
            if (f.known) f.news = ui::newsOf(*world_, f.id, kNoPerson, {}, 3);
        for (auto& f : r.fighters)
            if (f.known && !f.player) f.news = ui::newsOf(*world_, kNoOutfit, f.person, f.name, 3);
        return r;
    }
    // ---- kidnappings (world_kidnap.cpp) ----
    std::vector<std::uint32_t> kidnapWatch() const override { return world_ ? world_->kidnapWatch() : std::vector<std::uint32_t>{}; }
    std::optional<KidnapOrder> pollKidnap(const KidnapContext& ctx) override {
        if (!world_) return std::nullopt;
        auto order = world_->pollKidnap(ctx);
        if (order) api_.log(std::format("kidnap {}: take {} ({:08X}) to {} ({})", order->id, order->followerName, order->followerRef, order->place, toString(order->kind)));
        return order;
    }
    void kidnapPlaced(std::uint32_t id, bool ok) override {
        if (!world_) return;
        world_->kidnapPlaced(id, ok);
        api_.log(std::format("kidnap {}: {}", id, ok ? "held" : "the game could not take him; nothing happened"));
    }
    std::optional<KidnapView> kidnapView() const override { return world_ ? world_->kidnapView() : std::nullopt; }
    KidnapResult kidnapAct(std::uint32_t id, KidnapAct act, const KidnapFacts& f) override {
        if (!world_) return {};
        KidnapResult r = world_->kidnapAct(id, act, f);
        api_.log(std::format("kidnap {}: {} -> {} ({})", id, toString(act), r.ok ? "accepted" : "refused", r.text));
        return r;
    }
    void kidnapAt(std::uint32_t id, bool present, bool companions) override {
        if (!world_) return;
        auto req = world_->kidnapAt(id, present, companions);
        if (!req) return;
        api_.log(std::format("kidnap {}: {}", id, req->reason));
        auto send = [&](PersonId pid, bool lead) {
            const Person* p = world_->person(pid);
            if (!p) return;
            SpawnRequest s = request(*p, "kidnap", true);
            s.existingRef = p->gameRef;
            s.injuries = p->injuries;
            s.might = p->might;
            s.titleCard = lead && p->nemesis;
            if (!world_->outfit(p->outfit))
                if (const Outfit* o = world_->outfit(req->outfit)) s.outfitKey = o->key;
            api_.spawnNear(s, 20.0f, 45.0f);
        };
        if (req->lead) send(req->lead, true);
        for (PersonId pid : req->crew) send(pid, false);
    }
    void kidnapFollowerDied(std::uint32_t id) override {
        if (world_) world_->kidnapFollowerDied(id);
    }
    bool urgentMail() const override {
        if (!world_) return false;
        for (LetterId id : world_->mailWaiting())
            if (const Letter* l = world_->letter(id); l && l->kind == LetterKind::Ransom) return true;
        return false;
    }

    // A shot person who is one of ours (or a stranger the player just hurt) carries the wound; animals and story
    // NPCs only go in the log.
    void recordShot(const GameEvent& ev) {
        xray::Entry e = ev.shot;
        if (!e.animal) {
            Person* p = world_->personByGameRef(ev.actor.gameRef);
            if (!p && !ev.actor.unique && e.byPlayer) {
                p = &meet(ev.actor, outfitFor(ev.actor));
            }
            if (p) e.person = p->id;
        }
        if (e.target.empty()) e.target = ev.actor.gameName;
        if (e.hold.empty()) e.hold = ev.actor.hold;
        api_.xrayLogged(xray::format(world_->recordShot(std::move(e))));
    }

    // faction-politics: a politics scene's people, named and not, each with a side and a role (data/politics.json spawnAs).
    void spawnCast(const PoliticsCast& cast, PlannedId id) {
        const auto& spawnAs = data_.politics.spawnAs;
        auto baseFor = [&](const std::string& key) {
            auto it = spawnAs.find(key);
            return it != spawnAs.end() ? it->second : std::string{};
        };
        for (const PoliticsMember& m : cast.members) {
            const Outfit* o = world_->outfit(m.outfit);
            const std::string outfitKey = o ? o->key : std::string{};
            SpawnRequest s;
            if (const Person* p = world_->person(m.person); p && p->active()) {
                s = request(*p, "planned", m.hostileToPlayer);
                if (!s.gameBase) s.baseForm = baseFor("outfit:" + s.outfitKey);
                if (!s.gameBase && s.baseForm.empty()) s.baseForm = baseFor(m.role);
            } else {
                s.requestId = nextRequest_++;
                s.role = "planned";
                s.outfitKey = outfitKey;
                s.race = m.race;
                s.female = m.female;
                s.displayName = m.name;
                s.hostile = m.hostileToPlayer;
                s.baseForm = baseFor(m.role);
                if (s.baseForm.empty()) s.baseForm = baseFor("outfit:" + outfitKey);
            }
            s.planned = id;
            s.scene = cast.direction;
            s.side = m.side;
            s.sceneRole = m.role;
            api_.spawnNear(s, 18.0f, 35.0f);
        }
        api_.log(std::format("planned scene {} ({}) at {}: {} actors", id, cast.direction, cast.place, cast.members.size()));
    }

    // faction-hunts: a planned scene's cast on a spawn: his side, a beast form or a hagraven's base, a spell, laid out dead.
    static void dress(SpawnRequest& s, const PlannedCast& c) {
        s.side = c.side;
        s.ability = c.ability;
        s.corpse = c.corpse;
        if (!c.base.empty()) {
            s.baseEditorId = c.base;
            s.gameBase = 0;
        }
        if (!c.name.empty()) s.displayName = c.name;
    }

    // Every spawn goes through here: a man who changed outfits wears the new one, and his blood goes with him.
    void spawnNear(SpawnRequest s, float minDist, float maxDist) { spawn(std::move(s), minDist, maxDist); }  // kit and dress (withKit)
    void dress(SpawnRequest& s) const {
        const Person* p = world_ ? world_->person(s.person) : nullptr;
        if (!p) return;
        const Calling& c = p->calling;
        if (c.blood != BloodKind::None) s.blood = std::string(toString(c.blood));
        if (!c.newLook) return;
        const auto& gear = data_.recruit.gear;
        if (c.outlaw) {
            s.joinFactions = data_.recruit.banditFactions;
            if (auto g = gear.find("bandits"); g != gear.end()) s.look = g->second;
        } else if (const Outfit* o = world_->outfit(p->outfit)) {
            s.joinFactions = o->gameFactions;
            if (auto g = gear.find(o->key); g != gear.end()) s.look = g->second;
        }
        if (const Outfit* f = world_->outfit(c.formerOutfit); f && f->id != p->outfit)
            for (const auto& fac : f->gameFactions)
                if (std::ranges::find(s.joinFactions, fac) == s.joinFactions.end()) s.leaveFactions.push_back(fac);
    }

    SpawnRequest request(const Person& p, const char* role, bool hostile) {
        SpawnRequest s;
        s.requestId = nextRequest_++;
        s.person = p.id;
        s.gameBase = p.gameBase;
        const Outfit* o = world_->outfit(p.outfit);
        s.outfitKey = o ? o->key : std::string{};
        s.race = p.race;
        s.female = p.female;
        s.displayName = p.displayName();
        s.hate = p.hate;
        s.hostile = hostile || p.hate >= Hate::Vengeful;
        s.outlaw = world_->outlaw(p.outfit);
        s.role = role;
        s.gear = world_->loadout(p);
        s.vampire = p.blood.vampire;
        pending_[s.requestId] = p.id;
        dress(s);
        return s;
    }

    // ---- planned events ----
    std::optional<PlannedScene> pollPlanned(const PlanContext& ctx) override {
        if (!world_) return std::nullopt;
        std::vector<PersonId> who;
        auto scene = world_->plannedScene(ctx, &who);
        if (!scene) return std::nullopt;
        if (scene->hint) {
            if (!scene->text.empty()) api_.notify(scene->text);
            return scene;
        }
        const bool inside = scene->spot.kind == SpotKind::Home || std::ranges::any_of(scene->steps, [](const std::string& s) { return s == "enter:home"; });
        const bool invisible = std::ranges::any_of(scene->steps, [](const std::string& s) { return s.starts_with("cast:Invisibility"); });
        int placed = 0;
        if (auto cast = world_->politicsCast(scene->id)) {
            spawnCast(*cast, scene->id);  // faction politics: its own cast (roles, sides, men without names)
            who.clear();
        }
        for (std::size_t i = 0; i < who.size(); ++i) {
            const Person* p = world_->person(who[i]);
            if (!p) continue;
            SpawnRequest s = request(*p, "planned", false);
            s.planned = scene->id;
            s.hostile = scene->hostile;
            s.vampire = world_->isVampire(*p);
            s.invisible = invisible;
            if (auto c = std::ranges::find(scene->cast, who[i], &PlannedCast::person); c != scene->cast.end()) dress(s, *c);  // faction-hunts
            // Inside a house he is already in the dark rooms; outdoors he comes in from beyond sight.
            if (inside) api_.spawnNear(s, 4.0f, 10.0f);
            else api_.spawnNear(s, i == 0 ? 45.0f : 50.0f, i == 0 ? 75.0f : 85.0f);
            ++placed;
        }
        // faction-hunts: the rest of the cast: their prey (side 1), a hagraven, livestock, a body on an altar.
        for (const PlannedCast& c : scene->cast) {
            if (std::ranges::find(who, c.person) != who.end() && c.person != kNoPerson) continue;
            const Person* p = world_->person(c.person);
            if (p && !c.corpse && !p->active()) continue;
            SpawnRequest s;
            if (p && !c.corpse) {
                s = request(*p, "planned", scene->hostile && c.side == 0);
            } else {
                s.requestId = nextRequest_++;
                s.role = "planned";
                if (p) {
                    s.person = p->id;
                    s.gameBase = p->gameBase;
                    s.race = p->race;
                    s.female = p->female;
                    s.displayName = p->displayName();
                }
                s.hostile = scene->hostile && c.side == 0;
            }
            s.planned = scene->id;
            dress(s, c);
            api_.spawnNear(s, c.corpse ? 3.0f : 30.0f, c.corpse ? 10.0f : 60.0f);
            ++placed;
        }
        api_.log(std::format("planned: {} #{} live at {} ({} placed)", scene->kind, scene->id, scene->spot.name, placed));
        if (!scene->text.empty()) api_.notify(scene->text);
        return scene;
    }
    void plannedEnded(std::uint32_t id, const PlannedReport& r) override {
        if (world_) world_->plannedEnded(id, r);
    }
    std::vector<Evidence> evidenceAt(const PlanContext& ctx) override {
        if (!world_) return {};
        auto found = world_->evidenceAt(ctx);
        for (const auto& ev : found) {
            if (ev.kind != EvidenceKind::Body) {
                if (!ev.text.empty()) api_.notify(ev.text);
                continue;
            }
            SpawnRequest s;
            s.requestId = nextRequest_++;
            const Person* p = world_->person(ev.person);
            s.person = p ? p->id : kNoPerson;
            s.gameBase = ev.gameBase;  // 0: the plugin lays out a commoner of his race and sex
            s.race = ev.race;
            s.female = ev.female;
            s.displayName = p ? p->displayName() : std::string{};
            s.corpse = true;
            s.role = "body";
            api_.spawnNear(s, 25.0f, 45.0f);
        }
        return found;
    }
    std::vector<PlannedEvent> plannedEvents() const override { return world_ ? world_->plannedEvents() : std::vector<PlannedEvent>{}; }

    // ---- vampire hunger ----
    std::vector<VampirePattern> vampirePatterns() const override { return world_ ? world_->vampirePatterns() : std::vector<VampirePattern>{}; }
    std::optional<std::string> turnedCoven(std::uint32_t gameRef) const override {
        const Person* p = world_ ? world_->personByGameRefConst(gameRef) : nullptr;
        if (!p || !p->alive || !p->blood.vampire) return std::nullopt;
        const Outfit* o = world_->outfit(p->outfit);
        return o ? o->key : std::string{};
    }
    std::optional<BloodView> bloodView(std::uint32_t person) const override {
        if (!world_ || !world_->person(person)) return std::nullopt;
        return world_->bloodView(person);
    }

    void hook() {
        if (!playerName_.empty()) world_->setPlayerName(playerName_);
        world_->onBounty = [this](const std::string& hold, int gold, bool violent) { api_.addBounty(hold, gold, violent); };
        world_->onTravelNote = [this](const std::string& line) {
            if (!quiet_) api_.log("travel: " + line);
        };
        world_->onNotice = [this](const NoticeMsg& m) { api_.notice(m); };
        world_->jobHooks().cleared = [this](const std::string& form) { return api_.locationCleared(form); };
        world_->jobHooks().fortHeld = [this](const std::string& form) { return api_.fortHeldBy(form); };
        world_->nameGiven = [this](std::uint32_t gameRef) {
            const std::string his = world_->squadManOfRef(gameRef);  // one of a squad's men: the name he has always had
            return his.empty() ? api_.nameGiven(gameRef) : his;
        };
        world_->onAreaEntered = [this](const std::string& text) { api_.notice(text, Notice::Major); };  // asked for on entering: not dropped with the small news
        world_->onGameGlobal = [this](const std::string& global, float value) { api_.setGlobal(global, value); };
        world_->onChronicle = [this](const ChronicleEntry& e) {
            if (quiet_) return;
            api_.log(std::format("[{}] {}", toString(e.kind), e.text));
            if (auto m = noticeFor(*world_, e)) api_.notice(*m);  // only what touches the player (notices.cpp)
        };
    }

    static bool memberOf(const Outfit& o, const ActorInfo& a) {
        bool member = false;
        for (const auto& f : o.gameFactions)
            for (const auto& af : a.factions)
                member |= (f == af);
        for (const auto& must : o.alsoFactions)
            member &= std::ranges::find(a.factions, must) != a.factions.end();
        return member;
    }

    // His kind's name says it ("Reaver Marauder"): the name he goes by may be another mod's ("Kharc").
    static bool hinted(const ActorInfo& a, const std::string& hint) {
        return !hint.empty() && (a.role.find(hint) != std::string::npos || a.gameName.find(hint) != std::string::npos);
    }

    // A stranger becomes someone: under the name he already goes by, if another mod gave him one.
    Person& meet(const ActorInfo& a, OutfitId outfit) {
        Person& p = world_->meetStranger(a.race, a.female, outfit, a.hold, a.gameRef, a.gameBase, world_->nameGiven(a.gameRef));
        api_.setDisplayName(p.gameRef, p.displayName());
        return p;
    }

    // An actor the game keeps spawning for an outfit the player wiped out (leveled lists, respawning dungeons): a
    // remnant, never put back into it. Outfits picked by name (the Reavers) only claim actors whose name says so.
    OutfitId remnantOf(const ActorInfo& a) const {
        for (const auto& o : world_->outfits()) {
            if (o.alive || o.fate.stage != WipeStage::Wiped || !memberOf(o, a)) continue;
            if (o.nameHints.empty()) return o.id;
            for (const auto& hint : o.nameHints)
                if (hinted(a, hint)) return o.id;
        }
        return kNoOutfit;
    }

    // Several outfits can share a game faction (bandit gangs): a name hint wins ("Reaver"), then the outfit holding
    // the actor's hold, then the first member outfit. Remnants of a wiped outfit belong to none.
    // The game's own leader or officer this actor is, by name: never a mod's NPC who only shares it.
    Person* loreLeaderOf(const ActorInfo& a) {
        if (!a.unique || a.modAdded) return nullptr;
        if (Person* p = world_->loreLeaderNamed(a.gameName)) return p;
        return world_->loreLeaderNamed(a.role);  // a naming mod hides him behind "Male Nord": the name on his record
    }

    OutfitId outfitFor(const ActorInfo& a) const {
        if (remnantOf(a) != kNoOutfit) return kNoOutfit;
        OutfitId byHold = kNoOutfit, any = kNoOutfit;
        for (const auto& o : world_->outfits()) {
            if (!o.alive) continue;
            if (!memberOf(o, a)) continue;
            for (const auto& hint : o.nameHints)
                if (hinted(a, hint)) return o.id;
            const bool holds = std::ranges::find(o.holds, a.hold) != o.holds.end();
            if (holds && byHold == kNoOutfit) byHold = o.id;
            // An outfit picked by name (Solstheim's gangs) never claims a stranger off its own ground.
            if (o.nameHints.empty() && any == kNoOutfit) any = o.id;
        }
        return byHold != kNoOutfit ? byHold : any;
    }

    GameApi& api_;
    WorldData data_;
    WorldSettings settings_;
    std::unique_ptr<World> world_;
    std::unordered_map<std::uint32_t, PersonId> pending_;

    // Those who come into a fight later (EncounterRequest::late): counted down in game hours, sent once the fight is
    // on (or after a while anyway, if the player hasn't been found yet). Not saved: a reload ends the fight.
    struct LateArrival {
        EncounterRequest::Late late;
        PersonId lead = kNoPerson;
        float dueIn = 0;
    };
    std::vector<LateArrival> late_;

    void lateArrivals(const PlayerState& st, float dtHours) {
        if (late_.empty() || !world_) return;
        std::erase_if(late_, [&](LateArrival& a) {
            a.dueIn -= dtHours;
            if (a.dueIn > 0) return false;
            const Person* lead = world_->person(a.lead);
            const bool fightOn = st.inCombat;
            if (!fightOn && a.dueIn > -0.4f) return false;               // not found the player yet: wait a little longer
            if (!fightOn && (!lead || !lead->alive)) return true;         // it's over
            const Person* p = world_->person(a.late.who);
            if (!p || !p->active()) return true;
            SpawnRequest s;
            s.requestId = nextRequest_++;
            s.person = p->id;
            s.gameBase = p->gameBase;
            const Outfit* o = world_->outfit(p->outfit);
            s.outfitKey = o ? o->key : std::string{};
            s.race = p->race;
            s.female = p->female;
            s.displayName = p->displayName();
            s.hate = p->hate;
            s.injuries = p->injuries;
            s.might = p->might;
            s.gear = world_->loadout(*p);
            s.hostile = true;
            const MortalAid aid = world_->aidFor(p->id);
            s.blessing = aid.blessing;
            s.blessingText = aid.blessingText;
            s.rescue = aid.rescue;
            s.rescueText = aid.rescueText;
            s.outlaw = world_->outlaw(p->outfit);
            s.titleCard = p->nemesis;  // a nemesis joining a fight: the small card and his shout (plugin intro.cpp)
            if (a.late.rival && lead && lead->alive && lead->gameRef) s.targetRef = lead->gameRef;  // he came for the lead too
            pending_[s.requestId] = p->id;
            api_.log(std::format("late arrival: {}", a.late.why));
            if (!a.late.why.empty()) api_.notice(a.late.why, Notice::Major);
            this->spawn(s, 40.0f, 70.0f);
            return true;
        });
    }
    std::unordered_map<PersonId, std::int64_t> drankOn_;  // the day each man last kept his evening where the player was
    std::unordered_map<FollowerId, std::int64_t> mentioned_;  // last hour a follower called out his nemesis
    std::uint32_t nextRequest_ = 1;
    bool quiet_ = false;
};

}  // namespace

std::unique_ptr<Simulation> makeNativeSimulation(GameApi& api, const WorldData& data, const WorldSettings& settings) {
    return std::make_unique<NativeSimulation>(api, data, settings);
}

}  // namespace gb
