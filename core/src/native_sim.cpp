// NativeSimulation: the Simulation interface over this repo's World.
// The plugin talks only to Simulation, so another backend can replace this file.
#include "gb/backend.h"
#include "gb/calendar.h"
#include "gb/news.h"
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
        if (!st.hall.empty()) funeral(st.hall);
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

    // ---- news ----
    void setPlayerName(const std::string& name) override {
        playerName_ = name;
        if (world_) world_->news().playerName = name;
    }

    std::optional<std::string> rumour(const std::string& hold) override {
        if (!world_) return std::nullopt;
        auto r = tellRumour(*world_, hold);
        if (!r) return std::nullopt;
        api_.log(std::format("rumour in {} ({}, score {:.2f}{}): {}", hold, toString(r->kind), r->score, r->namesPlayer ? ", names you" : "", r->text));
        return r->text;
    }

    std::optional<BroadsheetInfo> broadsheet(const std::string& hold) override {
        if (!world_) return std::nullopt;
        const Issue& is = currentIssue(*world_, hold);
        BroadsheetInfo b;
        b.paper = is.paper;
        b.name = paperFor(hold).name;
        b.number = is.number;
        b.price = kBroadsheetPrice;
        b.owned = world_->news().owns(is.paper, is.number);
        const BookText text = renderIssue(is, *world_);
        b.bookText = text.str(BookText::Format::Skyrim);
        b.plainText = text.str(BookText::Format::Plain);
        return b;
    }

    void broadsheetBought(const std::string& paper, int number) override {
        if (!world_ || world_->news().owns(paper, number)) return;
        world_->news().bought.push_back(std::format("{}:{}", paper, number));
        if (world_->news().bought.size() > 64) world_->news().bought.erase(world_->news().bought.begin());
    }

private:
    // A printed funeral under way where the player stands: the mourners gather, and a nemesis among them makes a scene.
    void funeral(const std::string& hallTown) {
        auto g = attendFuneral(*world_, hallTown);
        if (!g) return;
        api_.notify(std::format("Mourners have gathered for {}.", g->notice.name));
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
            pending_[s.requestId] = id;
            api_.spawnNear(s, 3.0f, 8.0f);  // inside the hall
        }
    }

    void hook() {
        world_->news().playerName = playerName_;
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
    std::string playerName_;
};

}  // namespace

std::unique_ptr<Simulation> makeNativeSimulation(GameApi& api, const WorldData& data, const WorldSettings& settings) {
    return std::make_unique<NativeSimulation>(api, data, settings);
}

}  // namespace gb
