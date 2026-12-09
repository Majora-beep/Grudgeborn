// NativeSimulation: the Simulation interface over this repo's World.
// The plugin talks only to Simulation, so another backend can replace this file.
#include "gb/backend.h"
#include "gb/calendar.h"
#include "gb/world.h"

#include <algorithm>
#include <format>
#include <set>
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
        }
    }

    void tickPlayer(const PlayerState& st, float dtHours) override {
        if (!world_) return;
        PlayerContext ctx{ st.hold, st.inTown, st.inQuestScene, st.night, st.speed };
        auto req = world_->pollEncounter(ctx, dtHours);
        if (!req) return;
        api_.log(std::format("encounter: {}", req->reason));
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
            s.hostile = lead ? p->hate >= Hate::Vengeful : true;
            s.outlaw = world_->outlaw(p->outfit);
            pending_[s.requestId] = id;
            api_.spawnNear(s, lead ? 60.0f : 50.0f, lead ? 90.0f : 110.0f);
        };
        if (req->lead) spawn(req->lead, true);
        for (PersonId id : req->crew) spawn(id, false);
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

    // ---- camps ----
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
        case CampEvent::Kind::CoinStocked: world_->treasuryStocked(ev.camp, ev.amount, ev.ref); break;
        case CampEvent::Kind::CoinTaken: world_->robTreasury(ev.camp, ev.amount); break;
        case CampEvent::Kind::SuppliesDestroyed: world_->destroySupplies(ev.camp, ev.share); break;
        case CampEvent::Kind::CaravanRaided: world_->raidCaravan(ev.caravan, ev.byPlayer); break;
        }
    }

    std::optional<CaravanEncounter> pollCaravan(const PlayerState& st) override {
        if (!world_ || st.inTown || st.inQuestScene) return std::nullopt;
        const Caravan* k = world_->caravanThrough(st.hold);
        if (!k) return std::nullopt;
        CaravanEncounter enc;
        enc.caravan = k->id;
        const Outfit* o = world_->outfit(k->outfit);
        enc.outfitKey = o ? o->key : std::string{};
        enc.from = k->from.empty() ? k->fromTown : k->from;
        enc.to = k->to;
        enc.outlaw = world_->outlaw(k->outfit);
        enc.hostile = o && o->playerHeat >= 30;
        enc.cargo = k->cargo;
        enc.coin = k->coin;
        for (PersonId id : k->guards)
            if (const Person* p = world_->person(id); p && p->active()) enc.riders.push_back(request(*p, "caravan", enc.hostile));
        world_->caravanEncountered(k->id);
        api_.log(std::format("caravan: {} from {} to {} on the road in {}", enc.outfitKey, enc.from, enc.to, st.hold));
        return enc;
    }

    std::vector<SpawnRequest> campGuards(int camp, int count) override {
        std::vector<SpawnRequest> out;
        if (!world_) return out;
        for (PersonId id : world_->campGarrison(camp, count))
            if (const Person* p = world_->person(id)) out.push_back(request(*p, "guard", world_->campHostile(camp)));
        return out;
    }

private:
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
        pending_[s.requestId] = p.id;
        return s;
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
