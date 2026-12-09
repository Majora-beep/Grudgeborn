// NativeSimulation: the Simulation interface over this repo's World.
// The plugin talks only to Simulation, so another backend can replace this file.
#include "gb/backend.h"
#include "gb/calendar.h"
#include "gb/world.h"

#include <algorithm>
#include <format>
#include <unordered_map>

namespace gb {
namespace {

class NativeSimulation final : public Simulation {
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
            world_->questStage(ev.quest, ev.stage);
            return;
        }
        if (ev.kind == GameEvent::Kind::Rescue) return rescue(ev);
        if (ev.actor.unique && ev.kind == GameEvent::Kind::Met) return;  // named game NPCs keep their own lives
        Person* p = world_->personByGameRef(ev.actor.gameRef);
        if (!p && !ev.actor.unique && (ev.kind == GameEvent::Kind::Met || ev.kind == GameEvent::Kind::Offense || ev.kind == GameEvent::Kind::Downed)) {
            p = &world_->meetStranger(ev.actor.race, ev.actor.female, outfitFor(ev.actor), ev.actor.hold, ev.actor.gameRef, ev.actor.gameBase);
            api_.setDisplayName(p->gameRef, p->displayName());
        }
        if (!p) return;
        switch (ev.kind) {
        case GameEvent::Kind::Met: break;
        case GameEvent::Kind::Offense: world_->recordOffense(p->id, ev.offense, ev.ctx); break;
        case GameEvent::Kind::Killed: world_->recordDeath(p->id, ev.byPlayer, ev.actor.hold); break;
        case GameEvent::Kind::Downed: world_->recordDowned(p->id, ev.spine); break;
        case GameEvent::Kind::PlayerSpared: world_->recordOffense(p->id, Offense::Spared, ev.ctx); break;
        case GameEvent::Kind::PlayerJailed: break;
        case GameEvent::Kind::QuestStage: break;
        case GameEvent::Kind::Defeated: world_->recordDefeat(p->id); break;
        case GameEvent::Kind::SparedPlayer: world_->recordSparedPlayer(p->id); break;
        case GameEvent::Kind::Rescue: break;
        case GameEvent::Kind::MercyResolved: {
            const std::string oldName = p->displayName();
            const MercyOutcome out = world_->resolveMercy(p->id, ev.mercy);
            if (p->alive && p->displayName() != oldName) api_.setDisplayName(p->gameRef, p->displayName());  // a new epithet: "One-Eye"
            api_.log(std::format("mercy: {} -> {}", p->displayName(), toString(out)));
            break;
        }
        }
    }

    void tickPlayer(const PlayerState& st, float dtHours) override {
        if (!world_) return;
        PlayerContext ctx{ st.hold, st.inTown, st.inQuestScene, st.night, st.speed };
        auto req = world_->pollCollectors(st.hold);  // an overdue loan comes first
        const bool collecting = req.has_value();
        if (!req) {
            req = world_->pollEncounter(ctx, dtHours);
            if (req) world_->shapeEncounter(*req);  // a great man sends others, or brings his best
        }
        if (!req) return;
        api_.log(std::format("encounter: {}", req->reason));
        // Someone who owes the player may find him and warn him off it, or turn up to fight at his side.
        std::optional<RepayAction> help = collecting ? std::nullopt : world_->ambushFavour(*req, st.hold);
        if (help) api_.log(std::format("favour: {} ({})", help->text, toString(help->kind)));
        if (help && help->cancelAmbush) {
            bringIn(help->debtor);  // he came to tell you in person
            return;
        }
        auto spawn = [&](PersonId id, bool lead) {
            const Person* p = world_->person(id);
            if (!p) return;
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
            s.injuries = p->injuries;
            s.might = p->might;
            s.hostile = lead ? p->hate >= Hate::Vengeful : true;
            pending_[s.requestId] = id;
            api_.spawnNear(s, lead ? 60.0f : 50.0f, lead ? 90.0f : 110.0f);
        };
        if (req->lead) spawn(req->lead, true);
        for (PersonId id : req->crew) spawn(id, false);
        if (help && help->bringIn) bringIn(help->debtor);  // the warner or the sword at your side, in person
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
            pending_[s.requestId] = m;
            api_.spawnNear(s, 25.0f, 40.0f);
        }
        for (int i = 0; i < a->extra && base; ++i) {  // unnamed men from the same actor base, the game's own name
            SpawnRequest s;
            s.requestId = nextRequest_++;
            s.gameBase = base;
            s.outfitKey = o ? o->key : std::string{};
            s.aid = true;
            api_.spawnNear(s, 25.0f, 40.0f);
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

    void onSpawned(std::uint32_t requestId, std::uint32_t gameRef) override {
        auto it = pending_.find(requestId);
        if (it == pending_.end() || !world_) return;
        if (Person* p = world_->person(it->second)) {
            p->gameRef = gameRef;
            api_.setDisplayName(gameRef, p->displayName());
        }
        pending_.erase(it);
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
    bool isNemesis(std::uint32_t gameRef) const override {
        const Person* p = world_ ? world_->personByGameRefConst(gameRef) : nullptr;
        return p && p->alive && p->nemesis;
    }
    DownRules downRules() const override { return world_ ? world_->downRules() : DownRules{ settings_.downedMode }; }

    std::optional<std::string> downedLine(std::uint32_t gameRef, int kick) const override {
        if (!world_) return std::nullopt;
        for (const auto& [id, p] : world_->people())
            if (p.gameRef == gameRef && p.alive) return world_->downedLine(p, kick);
        return std::nullopt;
    }

    std::string summary() const override {
        if (!world_) return "no world";
        int alive = 0, nemeses = 0, wars = 0;
        for (const auto& [id, p] : world_->people()) {
            alive += p.alive ? 1 : 0;
            nemeses += p.nemesis && p.alive ? 1 : 0;
        }
        for (const auto& w : world_->wars()) wars += w.running() ? 1 : 0;
        return std::format("{} | {} people alive, {} nemeses, {} wars running, {} chronicle entries", formatDate(world_->now()), alive, nemeses, wars,
                           world_->chronicle().size());
    }

private:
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
            Person& p = world_->meetStranger(a.race, a.female, outfitFor(a), a.hold, a.gameRef, a.gameBase);
            api_.setDisplayName(p.gameRef, p.displayName());
            return Party::person(p.id);
        };
        const auto rescuer = partyOf(ev.actor, ev.rescuerIsPlayer, true);
        const auto rescued = partyOf(ev.other, ev.rescuedIsPlayer, true);
        if (!rescuer || !rescued || (!rescuer->isPlayer() && !rescued->isPlayer() && rescuer->kind == PartyKind::Outfit)) return;
        const auto attacker = ev.attackerKnown ? partyOf(ev.third, false, false) : std::nullopt;
        const std::string hold = !ev.actor.hold.empty() ? ev.actor.hold : ev.other.hold;
        world_->recordRescue(*rescuer, *rescued, attacker, ev.lifeSaved, hold, ev.witnessed);
    }

    // A debtor who isn't in the scene: the game brings him to the player (moved in if he's in the world, else placed).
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
        pending_[s.requestId] = id;
        api_.spawnNear(s, 8.0f, 15.0f);
    }

    void hook() {
        world_->onChronicle = [this](const ChronicleEntry& e) {
            if (quiet_) return;
            api_.log(std::format("[{}] {}", toString(e.kind), e.text));
            if (e.player || e.kind == EventKind::WarDeclared || e.kind == EventKind::NewLeader) api_.notify(e.text);
        };
    }

    // Several outfits can share a game faction (bandit gangs): a name hint wins ("Reaver"), then the outfit holding
    // the actor's hold, then the first member outfit.
    OutfitId outfitFor(const ActorInfo& a) const {
        OutfitId byHold = kNoOutfit, any = kNoOutfit;
        for (const auto& o : world_->outfits()) {
            if (!o.alive) continue;
            bool member = false;
            for (const auto& f : o.gameFactions)
                for (const auto& af : a.factions)
                    member |= (f == af);
            for (const auto& must : o.alsoFactions)
                member &= std::ranges::find(a.factions, must) != a.factions.end();
            if (!member) continue;
            for (const auto& hint : o.nameHints)
                if (!hint.empty() && a.gameName.find(hint) != std::string::npos) return o.id;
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
    std::uint32_t nextRequest_ = 1;
    bool quiet_ = false;
};

}  // namespace

std::unique_ptr<Simulation> makeNativeSimulation(GameApi& api, const WorldData& data, const WorldSettings& settings) {
    return std::make_unique<NativeSimulation>(api, data, settings);
}

}  // namespace gb
