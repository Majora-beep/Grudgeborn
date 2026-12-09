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
    LetterView view(const Letter& l) const {
        LetterView v;
        v.id = l.id;
        v.kind = toString(l.kind);
        v.fromPlayer = l.fromPlayer;
        const Person* p = world_->person(l.person);
        v.correspondent = p ? p->displayName() : std::string("the courier");
        v.subject = l.subject;
        v.body = l.body;
        v.gold = l.gold;
        v.sentOn = formatDate(l.sent);
        if (l.fromPlayer)
            v.status = !l.arrived ? std::string("on the road") : l.outcome == LetterOutcome::None ? std::string("delivered") : std::format("answered: {}", toString(l.outcome));
        v.read = l.read;
        return v;
    }
    std::string playerName_;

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
            s.hostile = req->kind == EncounterKind::Meeting ? false : lead ? p->hate >= Hate::Vengeful : true;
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
        if (mail.gold > 0) api_.giveGold(mail.gold);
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

    void setPlayerName(const std::string& name) override {
        playerName_ = name;
        if (world_ && !name.empty()) world_->setPlayerName(name);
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
    void hook() {
        if (!playerName_.empty()) world_->setPlayerName(playerName_);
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
