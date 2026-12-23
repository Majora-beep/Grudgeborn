// Checkpoints in the game: where the world has a post (core/src/world_checkpoints.cpp) and the player comes near, a
// barricade, a fire and a tent go up beside the real road and the outfit's soldiers stand there; a guard stops the
// player (message box: pay, bribe, talk, submit, go back, refuse...), by who the player is to them: the enemy and those
// the outfit hates are fought, the wanted arrested by the hold's guard, everyone else mostly waved through. A planned
// raid plays out if the player is there; a garrison killed is a post overrun; walking round it unseen is noted.
//
// Everything here runs on the main thread from ticker.cpp. Switched in Data/SKSE/Plugins/Grudgeborn/Grudgeborn.ini
// ([Checkpoints]; bEnabled and fStrictness go to the world in main.cpp).
#include "plugin_forms.h"
#include "state.h"

#include <chrono>
#include <fstream>
#include <random>

namespace grudge::checkpoints {
namespace {

using Clock = std::chrono::steady_clock;

// ---- settings ----------------------------------------------------------------------------------------------------

struct Settings {
    bool place = true;           // stand posts in the game at all (off: they work off-screen only)
    bool stopPlayer = true;      // a guard stops the player
    int maxSoldiers = 6;         // at one post, named men included
    float placeDistance = 4500;  // units: the post goes up when the player comes this near
    float tidyDistance = 9000;   // ...and comes down past this
    float stopDistance = 700;    // a guard calls the player over within this of the barricade
    float stopCooldown = 180;    // real seconds before the same post stops him again
};
Settings g_ini;

void ReadIni() {
    std::ifstream in("Data/SKSE/Plugins/Grudgeborn/Grudgeborn.ini");
    std::string line, section;
    auto trim = [](std::string s) {
        s.erase(0, s.find_first_not_of(" \t\r"));
        s.erase(s.find_last_not_of(" \t\r") + 1);
        return s;
    };
    while (std::getline(in, line)) {
        if (auto c = line.find_first_of(";#"); c != std::string::npos) line.erase(c);
        line = trim(line);
        if (line.empty()) continue;
        if (line.front() == '[') {
            section = trim(line.substr(1, line.find(']') - 1));
            continue;
        }
        const auto eq = line.find('=');
        if (eq == std::string::npos || section != "Checkpoints") continue;
        const std::string key = trim(line.substr(0, eq)), val = trim(line.substr(eq + 1));
        const bool on = val == "1" || val == "true";
        if (key == "bPlacePosts") g_ini.place = on;
        else if (key == "bStopPlayer") g_ini.stopPlayer = on;
        else if (key == "iMaxSoldiers") g_ini.maxSoldiers = std::clamp(std::atoi(val.c_str()), 1, 12);
        else if (key == "fPlaceDistance") g_ini.placeDistance = std::clamp(static_cast<float>(std::atof(val.c_str())), 1500.0f, 8000.0f);
    }
    g_ini.tidyDistance = std::max(g_ini.tidyDistance, g_ini.placeDistance * 1.8f);
    spdlog::info("checkpoints: place {} stop player {} soldiers {} distance {}", g_ini.place, g_ini.stopPlayer, g_ini.maxSoldiers, g_ini.placeDistance);
}

// ---- forms -----------------------------------------------------------------------------------------------------------

RE::TESForm* LookupFormString(const std::string& s) {
    const auto colon = s.rfind(':');
    auto* dh = RE::TESDataHandler::GetSingleton();
    if (colon == std::string::npos || !dh) return nullptr;
    const auto id = static_cast<RE::FormID>(std::strtoul(s.c_str() + colon + 1, nullptr, 16));
    return dh->LookupForm(id, s.substr(0, colon));
}

RE::TESBoundObject* Bound(const std::string& s) {
    auto* f = s.empty() ? nullptr : LookupFormString(s);
    return f && f->IsBoundObject() ? static_cast<RE::TESBoundObject*>(f) : nullptr;
}

struct Forms {
    RE::TESBoundObject* barricade = nullptr;
    RE::TESBoundObject* barrier = nullptr;
    RE::TESBoundObject* fire = nullptr;
    RE::TESBoundObject* marker = nullptr;
    std::map<std::string, RE::TESBoundObject*> tents;
    std::vector<RE::FormID> skooma, talos;
    std::map<RE::FormID, std::string> colours;  // armour -> the outfit whose colours it is
    RE::TESPackage* post = nullptr;
    RE::BGSKeyword* linkTarget = nullptr;
    bool ready = false;
};
Forms g_forms;

void ResolveForms() {
    const auto& d = S().data.checkpoints;
    auto prop = [&](const char* key) {
        auto it = d.props.find(key);
        auto* b = it == d.props.end() ? nullptr : Bound(it->second);
        if (!b) spdlog::warn("checkpoints: prop {} not found", key);
        return b;
    };
    g_forms.barricade = prop("barricade");
    g_forms.barrier = prop("barrier");
    g_forms.fire = prop("fire");
    g_forms.marker = prop("marker");
    for (const auto& [key, form] : d.props)
        if (key.starts_with("tent"))
            if (auto* b = Bound(form)) g_forms.tents[key] = b;
    auto ids = [&](const char* kind, std::vector<RE::FormID>& out) {
        if (auto it = d.contraband.find(kind); it != d.contraband.end())
            for (const auto& f : it->second)
                if (auto* x = LookupFormString(f)) out.push_back(x->GetFormID());
    };
    ids("skooma", g_forms.skooma);
    ids("talos", g_forms.talos);
    for (const auto& [outfit, rule] : d.rules)
        for (const auto& c : rule.colours)
            if (auto* x = LookupFormString(c)) g_forms.colours[x->GetFormID()] = outfit;
    if (auto* dh = RE::TESDataHandler::GetSingleton()) {
        g_forms.post = dh->LookupForm<RE::TESPackage>(forms::GB_CheckpointPost, forms::kPlugin);
        g_forms.linkTarget = dh->LookupForm<RE::BGSKeyword>(forms::GB_LinkTarget, forms::kPlugin);
    }
    if (!g_forms.post || !g_forms.linkTarget) spdlog::warn("checkpoints: Grudgeborn.esp's GB_CheckpointPost / GB_LinkTarget missing: soldiers keep their own AI");
    g_forms.ready = g_forms.marker != nullptr;
    spdlog::info("checkpoints: {} colours, {} skooma, {} talos forms; posts {}", g_forms.colours.size(), g_forms.skooma.size(), g_forms.talos.size(),
                 g_forms.ready ? "on" : "off (no marker)");
}

std::mt19937& Rng() {
    static std::mt19937 r{ std::random_device{}() };
    return r;
}
float Rand(float a, float b) { return std::uniform_real_distribution<float>(a, b)(Rng()); }

// ---- a post standing in the game -------------------------------------------------------------------------------------

struct Placed {
    std::uint32_t post = 0;
    RE::ObjectRefHandle anchor;
    std::vector<RE::ObjectRefHandle> props;
    std::vector<RE::ActorHandle> men;
    std::vector<RE::ActorHandle> raiders;
    bool raid = false;            // a raid is being played
    bool overrun = false;         // reported
    bool sneaked = false;         // reported
    bool hostile = false;         // they fight the player now
    bool turnedBack = false;      // sent back: pushing on through means a fight
    Clock::time_point lastStop{};
};
std::map<std::uint32_t, Placed> g_placed;
std::uint32_t g_asking = 0;       // a message box is up for this post

RE::NiPoint3 Offset(const gb::CheckpointSite& s, float forward, float side) {
    const float c = std::cos(s.angle), n = std::sin(s.angle);
    return { s.x + n * forward + c * side, s.y + c * forward - n * side, s.z };
}

void Tidy(Placed& p) {
    for (auto& h : p.props)
        if (auto r = h.get()) {
            r->Disable();
            r->SetDelete(true);
        }
    for (auto* list : { &p.men, &p.raiders })
        for (auto& h : *list)
            if (auto a = h.get(); a && !a->IsDead()) bodies::Dismiss(a.get());  // a named man's body is kept
    if (auto r = p.anchor.get()) {
        r->Disable();
        r->SetDelete(true);
    }
    p = {};
}

RE::Actor* Spawn(RE::TESObjectREFR* anchor, RE::TESBoundObject* base, const RE::NiPoint3& at) {
    if (!anchor || !base) return nullptr;
    auto placed = anchor->PlaceObjectAtMe(base, false);
    auto* a = placed ? placed->As<RE::Actor>() : nullptr;
    if (!a) return nullptr;
    a->SetPosition(at, true);
    a->MoveToNearestNavmesh();
    return a;
}

// A named man of the sim: his own body if he has one (bodies.cpp), else his body for life.
RE::Actor* SpawnNamed(const gb::SpawnRequest& req, RE::TESObjectREFR* anchor, RE::TESBoundObject* base, const RE::NiPoint3& at) {
    if (!anchor) return nullptr;
    const auto body = bodies::Take(req, base, anchor);
    auto* a = body.actor;
    if (!a) return nullptr;
    if (!body.inView) {
        a->SetPosition(at, true);
        a->MoveToNearestNavmesh();
    }
    return a;
}

void StandWatch(RE::Actor* a, RE::TESObjectREFR* anchor) {
    if (!a || !g_forms.post || !g_forms.linkTarget) return;
    a->extraList.SetLinkedRef(anchor, g_forms.linkTarget);
    a->PutCreatedPackage(g_forms.post, true, false, true);
    a->EvaluatePackage(true, false);
}

void Place(const gb::CheckpointView& v, RE::PlayerCharacter* player) {
    Placed p;
    p.post = v.id;
    auto anchor = player->PlaceObjectAtMe(g_forms.marker, false);
    if (!anchor) return;
    anchor->SetPosition(RE::NiPoint3{ v.site.x, v.site.y, v.site.z });
    anchor->SetAngle(RE::NiPoint3{ 0, 0, v.site.angle });
    p.anchor = anchor->CreateRefHandle();
    // The barricade across the way beside the site's own reference (the gate, the signpost, the bridge's end), a fire
    // and a tent to the side. (Unverified in game: whether the barricade sits square on every road; see DESIGN.md.)
    auto prop = [&](RE::TESBoundObject* b, float fwd, float side, float turn) {
        if (!b) return;
        if (auto r = anchor->PlaceObjectAtMe(b, false)) {
            r->SetPosition(Offset(v.site, fwd, side));
            r->SetAngle(RE::NiPoint3{ 0, 0, v.site.angle + turn });
            p.props.push_back(r->CreateRefHandle());
        }
    };
    prop(g_forms.barricade, 220, 0, 0);
    if (v.site.kind != "gate") prop(g_forms.barrier, 220, 380, 0.3f);
    prop(g_forms.fire, -150, 420, 0);
    const auto* rule = [&]() -> const gb::CheckpointRule* {
        auto it = S().data.checkpoints.rules.find(v.outfitKey);
        return it == S().data.checkpoints.rules.end() ? nullptr : &it->second;
    }();
    if (rule && v.site.kind != "gate")
        if (auto t = g_forms.tents.find(rule->tent); t != g_forms.tents.end()) prop(t->second, -450, 600, 1.57f);

    // Its men: the named ones the world knows, then plain soldiers of the outfit's own kind.
    const int count = std::clamp(std::min(v.men, g_ini.maxSoldiers), 1, 12);
    auto& sim = *S().sim;
    auto ring = [&](int i) { return Offset(v.site, Rand(-80, 280), (i % 2 ? 1.0f : -1.0f) * Rand(120, 420)); };
    for (const auto& req : sim.checkpointGuards(v.id, count)) {
        auto* base = req.gameBase ? RE::TESForm::LookupByID<RE::TESBoundObject>(req.gameBase) : nullptr;
        if (!base) base = Bound(v.soldier);
        if (!base) base = camps::SpawnBaseFor(req.outfitKey);
        if (auto* a = SpawnNamed(req, anchor.get(), base, ring(static_cast<int>(p.men.size())))) {
            a->SetDisplayName(req.displayName.c_str(), true);
            if (req.outlaw) camps::MakeOutlaw(a, req.outfitKey);
            gear::Apply(a, req.gear);
            sim.onSpawned(req.requestId, a->GetFormID());
            StandWatch(a, anchor.get());
            p.men.push_back(a->CreateRefHandle());
        }
    }
    auto* plain = Bound(v.soldier);
    if (!plain) plain = camps::SpawnBaseFor(v.outfitKey);
    while (static_cast<int>(p.men.size()) < count && plain) {
        auto* a = Spawn(anchor.get(), plain, ring(static_cast<int>(p.men.size())));
        if (!a) break;
        StandWatch(a, anchor.get());
        p.men.push_back(a->CreateRefHandle());
    }
    spdlog::info("checkpoints: post {} of {} at {} ({}): {} men", v.id, v.outfitKey, v.site.name, v.site.key, p.men.size());
    g_placed[v.id] = std::move(p);
}

// Still holding the post: a man who gave up (Combat Scars) no longer does.
int Alive(const std::vector<RE::ActorHandle>& men) {
    int n = 0;
    for (const auto& h : men)
        if (auto a = h.get(); a && !a->IsDead() && !a->IsDisabled() && !people::GaveUp(a.get())) ++n;
    return n;
}

void Fight(Placed& p, RE::PlayerCharacter* player) {
    p.hostile = true;
    for (auto& h : p.men)
        if (auto a = h.get(); a && !a->IsDead()) a->StartCombat(player);
}

// ---- the player at the barricade -------------------------------------------------------------------------------------

RE::TESFaction* CrimeFaction(const std::string& hold) {
    const auto& crime = S().data.checkpoints.crime;
    auto it = crime.find(hold);
    auto* f = it == crime.end() ? nullptr : LookupFormString(it->second);
    return f ? f->As<RE::TESFaction>() : nullptr;
}

gb::CheckpointFacts Facts(const gb::CheckpointView& v, RE::PlayerCharacter* player) {
    gb::CheckpointFacts f;
    if (auto* crime = CrimeFaction(v.site.hold)) f.bounty = crime->GetCrimeGold();
    f.gold = player->GetGoldAmount();
    f.speech = player->AsActorValueOwner()->GetActorValue(RE::ActorValue::kSpeech);
    f.member = factions::KeysOf(player);
    if (auto* body = player->GetWornArmor(RE::BGSBipedObjectForm::BipedObjectSlot::kBody))
        if (auto it = g_forms.colours.find(body->GetFormID()); it != g_forms.colours.end()) f.wearing = it->second;
    if (auto* amulet = player->GetWornArmor(RE::BGSBipedObjectForm::BipedObjectSlot::kAmulet))
        f.talos = std::ranges::find(g_forms.talos, amulet->GetFormID()) != g_forms.talos.end();
    for (auto& [item, entry] : player->GetInventory()) {
        if (!item || entry.first <= 0) continue;
        if (std::ranges::find(g_forms.skooma, item->GetFormID()) != g_forms.skooma.end()) f.skooma = true;
        if (entry.second && !entry.second->IsQuestObject() && item->GetFormID() != 0xF && !entry.second->IsOwnedBy(player, true)) f.stolen += entry.first;
    }
    // f.thane: the game keeps no one flag for it; left false (DESIGN.md "Checkpoints": what only the game can verify).
    return f;
}

void Apply(Placed& p, const gb::CheckpointView& v, const gb::CheckpointOutcome& out, RE::PlayerCharacter* player) {
    if (out.goldTaken > 0)
        if (auto* gold = RE::TESForm::LookupByID<RE::TESBoundObject>(0xF))
            player->RemoveItem(gold, std::min(out.goldTaken, player->GetGoldAmount()), RE::ITEM_REMOVE_REASON::kRemove, nullptr, nullptr);
    for (const auto& kind : out.confiscate) {
        for (auto& [item, entry] : player->GetInventory()) {
            if (!item || entry.first <= 0 || !entry.second || entry.second->IsQuestObject()) continue;
            const RE::FormID id = item->GetFormID();
            const bool take = (kind == "skooma" && std::ranges::find(g_forms.skooma, id) != g_forms.skooma.end()) ||
                              (kind == "talos" && std::ranges::find(g_forms.talos, id) != g_forms.talos.end()) ||
                              (kind == "stolen" && id != 0xF && !entry.second->IsOwnedBy(player, true));
            if (take) player->RemoveItem(item, entry.first, RE::ITEM_REMOVE_REASON::kRemove, nullptr, nullptr);
        }
    }
    auto* crime = CrimeFaction(v.site.hold);
    if (out.payBounty && crime) crime->PlayerPayCrimeGold(false, false);
    if (out.jail && crime) crime->PlayerPayCrimeGold(true, true);  // the hold's jail, as when a guard arrests him
    if (out.hostile) Fight(p, player);
    p.turnedBack = out.turnedBack;
    if (!out.text.empty()) RE::SendHUDMessage::ShowHUDMessage(out.text.c_str());
}

class Choice final : public RE::IMessageBoxCallback {
public:
    Choice(std::uint32_t post, std::vector<gb::CheckpointOption> options, gb::CheckpointFacts facts)
        : post_(post), options_(std::move(options)), facts_(std::move(facts)) {}
    void Run(std::uint8_t button) override {
        g_asking = 0;
        auto it = g_placed.find(post_);
        auto& s = S();
        auto* player = RE::PlayerCharacter::GetSingleton();
        if (it == g_placed.end() || !s.sim || !player) return;
        const auto opt = button < options_.size() ? options_[button] : gb::CheckpointOption::TurnBack;
        const auto out = s.sim->checkpointChoice(post_, opt, facts_);
        for (const auto& v : s.sim->checkpoints())
            if (v.id == post_) Apply(it->second, v, out, player);
    }

private:
    std::uint32_t post_;
    std::vector<gb::CheckpointOption> options_;
    gb::CheckpointFacts facts_;
};

std::string Label(gb::CheckpointOption o, const gb::CheckpointOffer& offer) {
    using O = gb::CheckpointOption;
    switch (o) {
    case O::Pay: return std::format("Pay the toll ({})", offer.toll);
    case O::Bribe: return std::format("Bribe ({})", offer.bribe);
    case O::Persuade: return "Talk your way through";
    case O::Submit: return "Open your pack";
    case O::PayBounty: return std::format("Pay the bounty ({})", offer.bounty);
    case O::Jail: return "Go to jail";
    case O::TurnBack: return "Turn back";
    case O::Refuse: return offer.demand == gb::CheckpointDemand::Attack ? "Fight" : "Refuse";
    case O::Pass: return "Go on";
    }
    return "...";
}

void Stop(Placed& p, const gb::CheckpointView& v, RE::PlayerCharacter* player) {
    p.lastStop = Clock::now();
    const auto facts = Facts(v, player);
    const auto offer = S().sim->checkpointStop(v.id, facts);
    if (offer.demand == gb::CheckpointDemand::Wave) {
        (void)S().sim->checkpointChoice(v.id, gb::CheckpointOption::Pass, facts);
        RE::SendHUDMessage::ShowHUDMessage(std::format("{}: \"{}\"", v.outfitName, offer.line).c_str());
        return;
    }
    if (offer.demand == gb::CheckpointDemand::Attack) {
        (void)S().sim->checkpointChoice(v.id, gb::CheckpointOption::Refuse, facts);
        RE::SendHUDMessage::ShowHUDMessage(std::format("{}: \"{}\"", v.outfitName, offer.line).c_str());
        Fight(p, player);
        return;
    }
    auto* data = RE::UIMessageDataFactory::Create<RE::MessageBoxData>();
    if (!data) return;
    data->bodyText = std::format("{} ({}, {})\n\n\"{}\"", v.outfitName, v.site.name, v.site.hold, offer.line).c_str();
    for (auto o : offer.options) data->buttonText.push_back(RE::BSString(Label(o, offer).c_str()));
    data->callback = RE::BSTSmartPointer<RE::IMessageBoxCallback>(new Choice(v.id, offer.options, facts));
    data->isCancellable = false;
    data->cancelButtonIndex = -1;
    g_asking = v.id;
    RE::MessageBoxMenu::QueueMessage(data);
}

// ---- raids -------------------------------------------------------------------------------------------------------------

void StartRaid(Placed& p, const gb::CheckpointView& v) {
    auto anchor = p.anchor.get();
    if (!anchor) return;
    auto& sim = *S().sim;
    const float side = Rand(0, 1) < 0.5f ? -1.0f : 1.0f;
    auto at = [&] { return Offset(v.site, Rand(1400, 1900), side * Rand(0, 600)); };
    for (const auto& req : sim.checkpointRaiders(v.id)) {
        auto* base = req.gameBase ? RE::TESForm::LookupByID<RE::TESBoundObject>(req.gameBase) : camps::SpawnBaseFor(req.outfitKey);
        if (auto* a = SpawnNamed(req, anchor.get(), base, at())) {
            a->SetDisplayName(req.displayName.c_str(), true);
            if (req.outlaw) camps::MakeOutlaw(a, req.outfitKey);
            gear::Apply(a, req.gear);
            sim.onSpawned(req.requestId, a->GetFormID());
            p.raiders.push_back(a->CreateRefHandle());
        }
    }
    auto* plain = camps::SpawnBaseFor(v.raiderKey);
    for (int i = 0; i < std::min(v.raiders, 8) && plain; ++i)
        if (auto* a = Spawn(anchor.get(), plain, at())) p.raiders.push_back(a->CreateRefHandle());
    for (auto& rh : p.raiders)
        if (auto r = rh.get())
            for (auto& mh : p.men)
                if (auto m = mh.get(); m && !m->IsDead()) {
                    r->StartCombat(m.get());
                    break;
                }
    p.raid = true;
    sim.checkpointEvent({ gb::CheckpointEvent::Kind::RaidLive, v.id, false, false });
    RE::SendHUDMessage::ShowHUDMessage(std::format("Raiders fall on {}'s roadblock at {}!", v.outfitName, v.site.name).c_str());
}

Clock::time_point g_lastTick{};

}  // namespace

void Install() {
    ReadIni();
    ResolveForms();
}

void Reset() {
    for (auto& [id, p] : g_placed) Tidy(p);
    g_placed.clear();
    g_asking = 0;
}

void Tick(const gb::PlayerState& st) {
    auto& s = S();
    if (!s.sim || !s.worldReady || !g_forms.ready) return;
    const auto now = Clock::now();
    if (now - g_lastTick < std::chrono::milliseconds(500)) return;
    g_lastTick = now;
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (!player) return;
    const auto views = s.sim->checkpoints();
    const RE::NiPoint3 pos = player->GetPosition();
    auto* ws = player->GetWorldspace();

    // Gone from the world (lifted, overrun, abandoned), switched off, or the player is far: down it comes.
    for (auto it = g_placed.begin(); it != g_placed.end();) {
        const auto v = std::ranges::find(views, it->first, &gb::CheckpointView::id);
        auto anchor = it->second.anchor.get();
        const bool gone = !anchor || !ws || anchor->GetWorldspace() != ws || anchor->GetPosition().GetDistance(pos) > g_ini.tidyDistance;
        if (v == views.end() || gone || !g_ini.place) {
            Tidy(it->second);
            it = g_placed.erase(it);
        } else {
            ++it;
        }
    }
    if (!g_ini.place || !ws) return;

    for (const auto& v : views) {
        auto* world = LookupFormString(v.site.world);
        if (!world || world->GetFormID() != ws->GetFormID()) continue;
        const float dist = pos.GetDistance(RE::NiPoint3{ v.site.x, v.site.y, v.site.z });
        auto pit = g_placed.find(v.id);
        if (pit == g_placed.end()) {
            if (dist > g_ini.placeDistance || st.inCombat || st.inQuestScene) continue;
            // A questline at this very place (the civil war's siege at a city gate): the game's own soldiers own it.
            const bool questHere = std::ranges::any_of(v.site.quests, [](const std::string& q) {
                auto* quest = RE::TESForm::LookupByEditorID<RE::TESQuest>(q);
                return quest && (quest->IsRunning() || quest->IsStarting());
            });
            if (questHere) continue;
            Place(v, player);
            continue;
        }
        Placed& p = pit->second;
        // Overrun in the game: every man of the garrison dead, or given up.
        if (!p.overrun && !p.men.empty() && Alive(p.men) == 0) {
            p.overrun = true;
            const bool byPlayer = !p.raid || p.hostile;
            if (p.raid) s.sim->checkpointEvent({ gb::CheckpointEvent::Kind::RaidEnded, v.id, false, false });
            else s.sim->checkpointEvent({ gb::CheckpointEvent::Kind::Overrun, v.id, byPlayer, false });
            continue;
        }
        // A raid: played when its window opens with the player about; over when the raiders are dead.
        if (v.raidLive && !p.raid && dist < g_ini.placeDistance) StartRaid(p, v);
        else if (p.raid && !p.raiders.empty() && Alive(p.raiders) == 0) {
            s.sim->checkpointEvent({ gb::CheckpointEvent::Kind::RaidEnded, v.id, false, true });
            p.raid = false;
            p.raiders.clear();
        }
        // Hostile on sight: their outfit hates him.
        if (v.hostile && !p.hostile && dist < 2500 && std::ranges::any_of(p.men, [&](const RE::ActorHandle& h) {
                auto a = h.get();
                return a && !a->IsDead() && a->RequestDetectionLevel(player) > 0;
            }))
            Fight(p, player);
        if (p.hostile || p.raid) continue;
        // Round it unseen: noted once.
        if (!p.sneaked && player->IsSneaking() && dist < 500 && std::ranges::none_of(p.men, [&](const RE::ActorHandle& h) {
                auto a = h.get();
                return a && !a->IsDead() && a->RequestDetectionLevel(player) > 0;
            })) {
            p.sneaked = true;
            s.sim->checkpointEvent({ gb::CheckpointEvent::Kind::Sneaked, v.id, true, false });
            continue;
        }
        // Turned back and pushing on through the barricade anyway: steel comes out.
        if (p.turnedBack && dist < 200) {
            RE::SendHUDMessage::ShowHUDMessage(std::format("{}: \"I said turn back!\"", v.outfitName).c_str());
            Fight(p, player);
            continue;
        }
        // A guard stops him.
        if (g_ini.stopPlayer && g_asking == 0 && dist < g_ini.stopDistance && !st.inCombat && !st.inDialogue && !player->IsSneaking() &&
            now - p.lastStop > std::chrono::seconds(static_cast<int>(g_ini.stopCooldown)) && !RE::UI::GetSingleton()->IsMenuOpen(RE::MessageBoxMenu::MENU_NAME) &&
            Alive(p.men) > 0)
            Stop(p, v, player);
    }
}

}  // namespace grudge::checkpoints
