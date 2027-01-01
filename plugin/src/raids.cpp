// Raids between outfits in the game (gb/raids.h): signs of a raid to come (a word, scouts, a courier on the road), a
// target's call for help in a message box, warning the target or riding with the raiders when the player speaks to one
// of them, and the raid itself played live when the player is at the place in its window (or waits on the road for the
// raiders on the march). Both sides are placed: the raiders behind him, the defenders who were ready by him; the place's
// own people defend too. The game runs the fight; the sim is told who fell and to whom.
// The finer steps (torches on the roofs, carrying off the strongbox) belong to the action layer (branch action-layer).
#include "state.h"

#include <deque>
#include <filesystem>
#include <fstream>
#include <map>
#include <mutex>
#include <set>

namespace grudge::raids {
namespace {

// ---- settings ----------------------------------------------------------------------------------------------------------

std::string Trim(std::string s) {
    const auto a = s.find_first_not_of(" \t\r\n");
    const auto b = s.find_last_not_of(" \t\r\n");
    return a == std::string::npos ? std::string{} : s.substr(a, b - a + 1);
}

// ---- where the player is ------------------------------------------------------------------------------------------------

RE::TESForm* FormOf(const std::string& s) {
    const auto colon = s.rfind(':');
    auto* dh = RE::TESDataHandler::GetSingleton();
    if (colon == std::string::npos || !dh) return nullptr;
    return dh->LookupForm(static_cast<RE::FormID>(std::strtoul(s.c_str() + colon + 1, nullptr, 16)), s.substr(0, colon));
}

// Locations keep no editor IDs at runtime: the raid places and camps by form -> their editor ID.
std::map<RE::BGSLocation*, std::string> g_places;
bool g_placesBuilt = false;

void BuildPlaces() {
    g_placesBuilt = true;
    g_places.clear();
    for (const auto& [loc, form] : S().sim->raidPlaces()) {
        if (form.empty()) continue;
        if (auto* f = FormOf(form); f && f->As<RE::BGSLocation>()) g_places[f->As<RE::BGSLocation>()] = loc;
    }
    spdlog::info("raids: {} places resolved", g_places.size());
}

gb::PlanContext Context(RE::PlayerCharacter* player) {
    gb::PlanContext ctx;
    ctx.hold = people::HoldOf(player);
    if (people::InTown(player)) ctx.town = people::PlaceOf(player);
    auto* cell = player->GetParentCell();
    ctx.outdoors = !(cell && cell->IsInteriorCell());
    if (auto* cal = RE::Calendar::GetSingleton()) {
        const float h = cal->GetHour();
        ctx.night = h >= 20.0f || h < 6.0f;
    }
    auto* ui = RE::UI::GetSingleton();
    ctx.inQuestScene = ui && ui->IsMenuOpen(RE::DialogueMenu::MENU_NAME);
    ctx.inCombat = player->IsInCombat();
    for (auto* loc = player->GetCurrentLocation(); loc; loc = loc->parentLoc) {
        if (auto it = g_places.find(loc); it != g_places.end()) ctx.locations.push_back(it->second);
        else if (const char* id = loc->GetFormEditorID(); id && *id) ctx.locations.emplace_back(id);
    }
    return ctx;
}

// Is this actor one of the outfit's (outfits.json gameFactions / alsoFactions)?
bool OfOutfit(RE::Actor* a, const std::string& key) {
    if (!a || key.empty()) return false;
    const auto keys = factions::KeysOf(a);
    for (const auto& def : S().data.outfits) {
        if (def.outfit.key != key) continue;
        bool in = false;
        for (const auto& f : def.outfit.gameFactions) in |= std::ranges::find(keys, f) != keys.end();
        for (const auto& must : def.outfit.alsoFactions) in &= std::ranges::find(keys, must) != keys.end();
        return in;
    }
    return false;
}

bool Outlaw(const std::string& key) { return std::ranges::find(S().data.outlaws, key) != S().data.outlaws.end(); }

float GameHours() {
    auto* cal = RE::Calendar::GetSingleton();
    return cal ? cal->GetHoursPassed() : 0.0f;
}

// Placed `metres` from the player, `turn` radians from where he faces, give or take half of `spread`.
RE::Actor* PlaceAt(RE::TESBoundObject* base, RE::PlayerCharacter* player, float metres, float turn, float spread) {
    if (!base || !player) return nullptr;
    auto placed = player->PlaceObjectAtMe(base, false);
    auto* a = placed ? placed->As<RE::Actor>() : nullptr;
    if (!a) return nullptr;
    const float angle = player->GetAngleZ() + turn + (static_cast<float>(std::rand() % 1000) / 1000.0f - 0.5f) * spread;
    auto pos = player->GetPosition();
    pos.x += std::sin(angle) * metres * 70.0f;
    pos.y += std::cos(angle) * metres * 70.0f;
    if (!ground::Indoors(player)) pos = ground::Under(pos);
    else pos = ground::Inside(player, angle, metres * 70.0f).value_or(player->GetPosition());  // never past the walls
    a->SetPosition(pos, true);
    return a;
}

RE::Actor* Place(RE::TESBoundObject* base, RE::PlayerCharacter* player, float metres, bool behind) {
    return PlaceAt(base, player, metres, behind ? RE::NI_PI : 0.0f, behind ? 1.6f : 6.0f);
}

// ---- a raid in progress ---------------------------------------------------------------------------------------------------

// Somebody still to come in at a door, one at a time: a new man of `key`, a named one (`req`), or one who was left on the
// other side of it when the player went through (`there`).
struct Arrival {
    bool raider = true;
    std::string key;
    std::optional<gb::SpawnRequest> req;
    RE::ActorHandle there;
};

struct Scene {
    gb::RaidStage st;
    std::vector<RE::ActorHandle> raiders, defenders;  // the lead first among the raiders (named before unnamed)
    std::vector<RE::ActorHandle> placed;              // what we placed (unnamed men, extra defenders): removed once out of sight
    std::set<RE::FormID> byPlayer;                    // fell to the player or his side
    float endsAt = 0;
    bool active = false;
    // crowd-engine-compat: a Field battle's warbands come onto the field a few at a time, from either side of the player
    int waitRaiders = 0, waitDefenders = 0;           // unnamed men still to come
    int sentRaiders = 0, sentDefenders = 0;           // ...and how many came (their place in the line)
    std::deque<Arrival> arrivals;                     // through the door they come in by
    std::optional<ground::Gate> gate;
    RE::FormID space = 0;                             // where the player is: an interior, or 0 for the open world
    int passes = 0, arrivedAt = 0, away = 0;          // passes of the ticker: in all, when the arrivals began, out of it
    std::set<std::uint32_t> dead;                     // handles seen dead (a body may be gone by the end)
    // Those the game won't let die, once they have been down: beaten, whatever they do after. (Jorrvaskr could not be won while
    // the Circle got up again and again: a player's report, 2027-01-01.)
    std::set<std::uint32_t> beaten;
    int settled = 0;                                  // passes since the last defender was out of it
};
Scene g_scene;
bool g_staging = false;                      // spawnNear for this scene's named men come back through OnSpawned now
std::vector<RE::ActorHandle> g_leftovers;    // placed men still standing after a scene: gone once the player is away
std::mutex g_deathMutex;
std::vector<std::pair<RE::FormID, bool>> g_deaths;  // (dead, by the player's side), from the death sink

struct Courier {
    std::uint32_t raid = 0;
    RE::ActorHandle actor;
};
std::vector<Courier> g_couriers;
bool g_courierStaging = false;
std::uint32_t g_courierRaid = 0;

bool g_boxOpen = false;
std::set<std::uint32_t> g_asked;             // raids the player was already asked about in dialogue this session
int g_poll = 0;

bool Beaten(const RE::ActorHandle& h) { return g_scene.beaten.contains(h.native_handle()); }

void Engage(RE::Actor* a, const std::vector<RE::ActorHandle>& foes) {
    if (!a || a->IsDead()) return;
    RE::Actor* best = nullptr;
    float bestD = 1e30f;
    for (auto& h : foes)
        if (auto f = h.get(); f && !f->IsDead() && !Beaten(h)) {
            const float d = f->GetPosition().GetDistance(a->GetPosition());
            if (d < bestD) bestD = d, best = f.get();
        }
    if (best) a->StartCombat(best);
}

constexpr int kArriveWait = 12;       // passes (6 s) the first of them waits for the player to step away from the door
constexpr int kAwayHired = 120;       // passes (60 s) out of it before it goes on without him, if he is on a side...
constexpr int kAwayOther = 20;        // ...and if he only happened by
constexpr int kSettled = 10;          // passes (5 s) after the last of them is out: over, though a beaten one may still be after the player
constexpr int kMeetWithin = 60;       // passes (30 s) for somebody to come and meet them before the place counts as empty

bool Field() { return g_scene.st.kind == gb::RaidTarget::Field; }

// Whose side he is on decides who stands with him (teammates do not turn on him, nor he on them).
void Side(RE::Actor* a, bool raider) {
    if (!a || a->IsDead()) return;
    const bool his = raider ? g_scene.st.defendersHostile : g_scene.st.withDefenders;
    if (his) people::Lend(a, true);
}

// The next few of a Field battle's unnamed men onto the field: raiders from his right, defenders from his left, each
// band in a loose line some 70 m apart, so he stands between them or off to one side as he chooses.
constexpr int kWave = 8;
void FieldWave(RE::PlayerCharacter* player) {
    const auto& st = g_scene.st;
    std::vector<RE::ActorHandle> newR, newD;
    for (int n = 0; n < kWave && g_scene.waitRaiders > 0; ++n, --g_scene.waitRaiders) {
        const int i = g_scene.sentRaiders++;
        const std::string& key = !st.raiderAllyKeys.empty() && i % 3 == 2 ? st.raiderAllyKeys[static_cast<std::size_t>(i / 3) % st.raiderAllyKeys.size()] : st.raidersKey;
        if (auto* a = PlaceAt(camps::SpawnBaseFor(key), player, 34.0f + 2.0f * static_cast<float>(i % 4), RE::NI_HALF_PI, 0.5f)) {
            if (Outlaw(key)) camps::MakeOutlaw(a, key);
            g_scene.raiders.push_back(a->GetHandle());
            g_scene.placed.push_back(a->GetHandle());
            newR.push_back(a->GetHandle());
        }
    }
    for (int n = 0; n < kWave && g_scene.waitDefenders > 0; ++n, --g_scene.waitDefenders) {
        const int i = g_scene.sentDefenders++;
        const std::string& key = !st.defenderAllyKeys.empty() && i % 3 == 2 ? st.defenderAllyKeys[static_cast<std::size_t>(i / 3) % st.defenderAllyKeys.size()] : st.targetKey;
        if (auto* a = PlaceAt(camps::SpawnBaseFor(key), player, 34.0f + 2.0f * static_cast<float>(i % 4), -RE::NI_HALF_PI, 0.5f)) {
            if (Outlaw(key)) camps::MakeOutlaw(a, key);
            g_scene.defenders.push_back(a->GetHandle());
            g_scene.placed.push_back(a->GetHandle());
            newD.push_back(a->GetHandle());
        }
    }
    for (auto& h : newR) Side(h.get().get(), true), Engage(h.get().get(), g_scene.defenders);
    for (auto& h : newD) Side(h.get().get(), false), Engage(h.get().get(), g_scene.raiders);
}

bool Fights(const RE::ActorHandle& h) {
    auto a = h.get();
    return a && !a->IsDead() && !Beaten(h) && !people::GaveUp(a.get());
}

bool WithHim(RE::Actor* a, RE::PlayerCharacter* player) { return ground::Space(a) == ground::Space(player); }

// The next one in at the door, once the player has stepped away from it (or stood there long enough).
void Arrive(RE::PlayerCharacter* player) {
    if (g_scene.arrivals.empty()) return;
    const auto& st = g_scene.st;
    const auto gate = g_scene.gate;
    if (gate && gate->at.GetDistance(player->GetPosition()) < 300.0f && g_scene.passes - g_scene.arrivedAt < kArriveWait) return;
    Arrival in = std::move(g_scene.arrivals.front());
    g_scene.arrivals.pop_front();
    RE::NiPoint3 at = gate ? gate->at : player->GetPosition();
    at.x += static_cast<float>(std::rand() % 80) - 40.0f;
    at.y += static_cast<float>(std::rand() % 80) - 40.0f;
    auto door = gate ? gate->door.get() : RE::TESObjectREFRPtr{};
    RE::ActorHandle who;
    if (in.there) {
        auto a = in.there.get();
        if (!a || a->IsDead() || WithHim(a.get(), player)) return;
        a->MoveTo(door ? door.get() : player);
        a->SetPosition(at, true);
        who = in.there;
    } else if (in.req) {
        auto& side = in.raider ? g_scene.raiders : g_scene.defenders;
        const std::size_t before = side.size();
        g_staging = true;
        S().game->spawnNear(*in.req, 2.0f, 4.0f);
        g_staging = false;
        if (side.size() == before) return;
        who = side.back();
        if (auto a = who.get()) a->SetPosition(at, true);
    } else {
        auto placed = player->PlaceObjectAtMe(in.raider ? camps::SpawnBaseFor(in.key) : camps::AnyoneFor(in.key), false);
        auto* a = placed ? placed->As<RE::Actor>() : nullptr;
        if (!a) return;
        a->SetPosition(at, true);
        if (Outlaw(in.key)) camps::MakeOutlaw(a, in.key);
        who = a->GetHandle();
        (in.raider ? g_scene.raiders : g_scene.defenders).push_back(who);
        g_scene.placed.push_back(who);
    }
    auto a = who.get();
    if (!a) return;
    if (in.raider && st.defendersHostile) people::Lend(a.get(), true);
    Engage(a.get(), in.raider ? g_scene.defenders : g_scene.raiders);
    for (auto& h : in.raider ? g_scene.defenders : g_scene.raiders)  // whoever stood idle for want of a foe
        if (auto f = h.get(); f && !f->IsDead() && !f->IsInCombat() && WithHim(f.get(), player)) f->StartCombat(a.get());
    if (g_scene.arrivals.empty()) spdlog::info("raids: everyone is in ({} raiders, {} defenders)", g_scene.raiders.size(), g_scene.defenders.size());
}

// He went through a door and is still at the place: the fight comes after him.
void Follow(RE::PlayerCharacter* player, const gb::PlanContext& ctx) {
    const RE::FormID space = ground::Space(player);
    if (space == g_scene.space) return;
    g_scene.space = space;
    if (g_scene.st.march || Field()) return;
    std::erase_if(g_scene.arrivals, [](const Arrival& a) { return static_cast<bool>(a.there); });
    g_scene.gate = ground::GateNear(player, 6000.0f);
    g_scene.arrivedAt = g_scene.passes;
    if (!g_scene.gate || g_scene.st.location.empty() || std::ranges::find(ctx.locations, g_scene.st.location) == ctx.locations.end()) return;
    std::size_t n = 0;
    const auto& r = g_scene.raiders;
    const auto& d = g_scene.defenders;
    for (std::size_t i = 0; i < std::max(r.size(), d.size()); ++i) {  // from both sides by turns
        if (i < r.size() && Fights(r[i]) && !WithHim(r[i].get().get(), player)) g_scene.arrivals.push_back({ true, {}, std::nullopt, r[i] }), ++n;
        if (i < d.size() && Fights(d[i]) && !WithHim(d[i].get().get(), player)) g_scene.arrivals.push_back({ false, {}, std::nullopt, d[i] }), ++n;
    }
    spdlog::info("raids: he went through a door at {}; {} come after him", g_scene.st.place, n);
}

// One who fell through the world (a hillside, a missing floor): back to where the others are.
void Rescue(RE::Actor* a, RE::PlayerCharacter* player) {
    if (!WithHim(a, player) || a->GetPosition().z > player->GetPosition().z - 3500.0f) return;
    a->SetPosition(g_scene.gate ? g_scene.gate->at : ground::Under(player->GetPosition()), true);
    spdlog::info("raids: {:08X} had fallen out of the world, put back", a->GetFormID());
}

void Stage(const gb::RaidStage& st, const std::vector<gb::SpawnRequest>& raiders, const std::vector<gb::SpawnRequest>& defenders,
           RE::PlayerCharacter* player) {
    g_scene = {};
    g_scene.st = st;
    g_scene.active = true;
    g_scene.endsAt = GameHours() + std::max(0.1f, st.minutes * (1.0f - st.progress * 0.7f)) / 60.0f;
    g_scene.space = ground::Space(player);
    // Under a roof they come in by the door, as he did: there is no "35 m behind him" in a hall.
    const bool byDoor = !Field() && !st.march && ground::Indoors(player) && (g_scene.gate = ground::GateNear(player, 10000.0f)).has_value();
    g_staging = true;
    for (const auto& req : raiders)
        if (byDoor) g_scene.arrivals.push_back({ true, {}, req, {} });
        else S().game->spawnNear(req, 30.0f, 50.0f);
    for (const auto& req : defenders) S().game->spawnNear(req, Field() ? 30.0f : 6.0f, Field() ? 50.0f : 14.0f);
    g_staging = false;
    if (Field()) {  // both warbands, in waves; the named men are already out
        g_scene.waitRaiders = st.unnamedRaiders;
        g_scene.waitDefenders = st.extraDefenders;
        FieldWave(player);
        if (g_scene.raiders.empty() || g_scene.defenders.empty()) {  // one side could not be placed: the sim settles it
            for (auto& h : g_scene.placed)
                if (auto a = h.get()) bodies::Dismiss(a.get());
            for (auto& h : g_scene.raiders) bodies::Release(h.get().get());
            for (auto& h : g_scene.defenders) bodies::Release(h.get().get());
            gb::RaidReport r;
            r.staged = false;
            S().sim->raidEnded(st.id, r);
            g_scene = {};
            spdlog::info("raids: battle of {} and {} at {} could not be staged", st.raidersKey, st.targetKey, st.place);
            return;
        }
        for (auto& h : g_scene.raiders) Side(h.get().get(), true), Engage(h.get().get(), g_scene.defenders);
        for (auto& h : g_scene.defenders) Side(h.get().get(), false), Engage(h.get().get(), g_scene.raiders);
        if (!st.text.empty()) RE::SendHUDMessage::ShowHUDMessage(st.text.c_str());
        spdlog::info("raids: staged battle of {} and {} at {} ({}+{} raiders, {}+{} defenders to come, progress {:.2f})", st.raidersKey, st.targetKey,
                     st.place, g_scene.raiders.size(), g_scene.waitRaiders, g_scene.defenders.size(), g_scene.waitDefenders, st.progress);
        return;
    }
    // The rest of the raiders, from their outfit's (and their allies') actor bases.
    for (int i = 0; i < st.unnamedRaiders; ++i) {
        const std::string& key = !st.raiderAllyKeys.empty() && i % 3 == 2 ? st.raiderAllyKeys[static_cast<std::size_t>(i / 3) % st.raiderAllyKeys.size()] : st.raidersKey;
        if (byDoor) {
            if (camps::SpawnBaseFor(key)) g_scene.arrivals.push_back({ true, key, std::nullopt, {} });
        } else if (auto* a = Place(camps::SpawnBaseFor(key), player, 35.0f + 3.0f * static_cast<float>(i % 5), true)) {
            if (Outlaw(key)) camps::MakeOutlaw(a, key);
            g_scene.raiders.push_back(a->GetHandle());
            g_scene.placed.push_back(a->GetHandle());
        }
    }
    if (g_scene.raiders.empty() && g_scene.arrivals.empty()) {  // no one to place: the sim settles it off-screen
        gb::RaidReport r;
        r.staged = false;
        r.march = st.march;
        S().sim->raidEnded(st.id, r);
        g_scene = {};
        spdlog::info("raids: {} at {} could not be staged", st.raidersKey, st.place);
        return;
    }
    if (!st.march) {
        for (int i = 0; i < st.extraDefenders; ++i) {
            const std::string& key = !st.defenderAllyKeys.empty() && i >= 3 ? st.defenderAllyKeys[static_cast<std::size_t>(i - 3) / 3 % st.defenderAllyKeys.size()] : st.targetKey;
            if (auto* a = Place(camps::AnyoneFor(key), player, 8.0f + static_cast<float>(i % 4) * 2.0f, false)) {
                if (Outlaw(key)) camps::MakeOutlaw(a, key);
                g_scene.defenders.push_back(a->GetHandle());
                g_scene.placed.push_back(a->GetHandle());
            }
        }
        // The place's own people defend it: whoever of the target outfit is loaded near the player.
        if (auto* lists = RE::ProcessLists::GetSingleton())
            for (auto& h : lists->highActorHandles) {
                auto a = h.get();
                if (!a || a->IsDead() || a.get() == player || a->GetPosition().GetDistance(player->GetPosition()) > 5000.0f) continue;
                if (std::ranges::find(g_scene.defenders, a->GetHandle()) != g_scene.defenders.end()) continue;
                if (OfOutfit(a.get(), st.targetKey)) g_scene.defenders.push_back(a->GetHandle());
            }
        // Too few of them about, the rest down in the ruin: some come out at its door to meet them, or stand on the way in.
        int lacking = st.minDefenders - static_cast<int>(std::ranges::count_if(g_scene.defenders, Fights));
        if (lacking > 0 && !byDoor) g_scene.gate = ground::GateNear(player, 5000.0f);
        for (int i = 0; lacking > 0; --lacking, ++i) {
            if (g_scene.gate && !byDoor) {
                if (camps::AnyoneFor(st.targetKey)) g_scene.arrivals.push_back({ false, st.targetKey, std::nullopt, {} });
            } else if (auto* a = PlaceAt(camps::AnyoneFor(st.targetKey), player, byDoor ? 5.0f + static_cast<float>(i % 4) : 22.0f + 2.0f * static_cast<float>(i % 4), 0.0f, byDoor ? 4.0f : 1.4f)) {
                if (Outlaw(st.targetKey)) camps::MakeOutlaw(a, st.targetKey);
                g_scene.defenders.push_back(a->GetHandle());
                g_scene.placed.push_back(a->GetHandle());
            }
        }
        for (auto& h : g_scene.raiders) Engage(h.get().get(), g_scene.defenders);
        for (auto& h : g_scene.defenders) Engage(h.get().get(), g_scene.raiders);
    }
    // He rides with them: the raiders are his side for this fight. He defends: they know him for an enemy.
    for (auto& h : g_scene.raiders)
        if (auto a = h.get(); a && !a->IsDead()) {
            if (st.defendersHostile) people::Lend(a.get(), true);
            else if (st.raidersHostile && st.march) a->StartCombat(player);
        }
    if (!st.text.empty()) RE::SendHUDMessage::ShowHUDMessage(st.text.c_str());
    spdlog::info("raids: staged {} {} at {} ({} raiders, {} defenders, {} to come in at the door, progress {:.2f})", st.raidersKey, st.march ? "march" : "raid",
                 st.place, g_scene.raiders.size(), g_scene.defenders.size(), g_scene.arrivals.size(), st.progress);
}

// Who can't die and has gone down is out of the fight: he lets it be, and those who were on him turn to somebody else.
void StandDown() {
    const auto state = [](RE::Actor* a) { return a->AsActorState()->GetLifeState(); };
    for (const auto* side : { &g_scene.raiders, &g_scene.defenders })
        for (const auto& h : *side) {
            auto a = h.get();
            if (!a || a->IsDead()) continue;
            if (!Beaten(h)) {
                if (!(a->IsEssential() || a->IsProtected()) || people::GaveUp(a.get())) continue;
                if (!a->AsActorState()->IsBleedingOut() && state(a.get()) != RE::ACTOR_LIFE_STATE::kEssentialDown && state(a.get()) != RE::ACTOR_LIFE_STATE::kBleedout) continue;
                g_scene.beaten.insert(h.native_handle());
                spdlog::info("raids: {:08X} can't die and went down: out of the fight", a->GetFormID());
            }
            if (a->IsInCombat()) a->StopCombat();
            const auto& foes = side == &g_scene.raiders ? g_scene.defenders : g_scene.raiders;
            for (const auto& f : foes)
                if (auto b = f.get(); b && !b->IsDead() && b->GetActorRuntimeData().currentCombatTarget.get().get() == a.get()) {
                    b->StopCombat();
                    if (!Beaten(f)) Engage(b.get(), *side);
                }
        }
}

void Finish(gb::RaidReport r) {
    r.march = g_scene.st.march;
    r.raidersPlaced = static_cast<int>(g_scene.raiders.size());
    r.defendersPlaced = static_cast<int>(g_scene.defenders.size());
    const auto lost = [](const RE::ActorHandle& h) { return !h.get() && !g_scene.dead.contains(h.native_handle()); };  // gone, and nobody saw him die
    r.raidersPlaced -= static_cast<int>(std::ranges::count_if(g_scene.raiders, lost));
    r.defendersPlaced -= static_cast<int>(std::ranges::count_if(g_scene.defenders, lost));
    for (std::size_t i = 0; i < g_scene.raiders.size(); ++i)
        if (auto a = g_scene.raiders[i].get(); a ? a->IsDead() || Beaten(g_scene.raiders[i]) : !lost(g_scene.raiders[i])) {
            ++r.raidersKilled;
            if (a && g_scene.byPlayer.contains(a->GetFormID())) {
                ++r.raidersKilledByPlayer;
                if (i == 0) r.leaderKilledByPlayer = true;
            }
        }
    for (auto& h : g_scene.defenders)
        if (auto a = h.get(); a ? a->IsDead() || Beaten(h) : !lost(h)) {
            ++r.defendersKilled;
            if (a && g_scene.byPlayer.contains(a->GetFormID())) ++r.defendersKilledByPlayer;
        }
    for (const auto* side : { &g_scene.raiders, &g_scene.defenders })
        for (const auto& h : *side) people::Lend(h.get().get(), false);
    S().sim->raidEnded(g_scene.st.id, r);
    for (auto& h : g_scene.placed)
        if (auto a = h.get(); a && !a->IsDead()) g_leftovers.push_back(h);
    spdlog::info("raids: {} ended (raiders {}/{} dead or beaten, {} by the player; defenders {}/{} dead or beaten, {} by the player; left {}, time up {})", g_scene.st.place,
                 r.raidersKilled, r.raidersPlaced, r.raidersKilledByPlayer, r.defendersKilled, r.defendersPlaced, r.defendersKilledByPlayer, r.playerLeft,
                 r.timeUp);
    g_scene = {};
}

void Watch(RE::PlayerCharacter* player, const gb::PlanContext& ctx) {
    gb::RaidReport r;
    if (Field() && (g_scene.waitRaiders > 0 || g_scene.waitDefenders > 0)) FieldWave(player);
    ++g_scene.passes;
    Follow(player, ctx);
    Arrive(player);
    const bool coming = g_scene.waitRaiders > 0 || g_scene.waitDefenders > 0 || !g_scene.arrivals.empty();
    for (const auto* side : { &g_scene.raiders, &g_scene.defenders })
        for (const auto& h : *side)
            if (auto a = h.get(); a && a->IsDead()) g_scene.dead.insert(h.native_handle());
            else if (a) Rescue(a.get(), player);
    StandDown();
    int raidersUp = 0, defendersUp = 0;
    bool close = false;
    for (auto& h : g_scene.raiders)
        if (auto a = h.get(); Fights(h)) {
            ++raidersUp;
            // Same cell, or both out in the open world (men 35 m off are often in the next exterior cell).
            const auto* cell = a->GetParentCell();
            const auto* mine = player->GetParentCell();
            const bool sameSpace = cell == mine || (cell && mine && cell->IsExteriorCell() && mine->IsExteriorCell());
            if (a->GetPosition().GetDistance(player->GetPosition()) < 6000.0f && sameSpace) close = true;
        }
    for (auto& h : g_scene.defenders)
        if (Fights(h)) ++defendersUp;
    g_scene.settled = defendersUp == 0 && !coming ? g_scene.settled + 1 : 0;
    if (raidersUp == 0 && !coming) return Finish(r);
    if (coming) close = true;
    if (!close || (!g_scene.st.hold.empty() && ctx.hold != g_scene.st.hold)) {
        // A step too far, or a door: he has a while to come back before it goes on without him.
        if (!g_scene.st.march && !Field() && ++g_scene.away < (g_scene.st.withDefenders || g_scene.st.defendersHostile ? kAwayHired : kAwayOther)) return;
        r.playerLeft = true;
        return Finish(r);
    }
    g_scene.away = 0;
    if (!g_scene.st.march && defendersUp == 0 && !coming && !g_scene.st.withDefenders && (!player->IsInCombat() || g_scene.settled > kSettled) &&
        (!g_scene.defenders.empty() || g_scene.passes > kMeetWithin)) {  // he stands with them: he is left
        r.timeUp = true;  // nobody left to stop them
        return Finish(r);
    }
    if (GameHours() >= g_scene.endsAt && !player->IsInCombat()) {
        r.timeUp = true;
        Finish(r);
    }
}

// ---- the call for help, and a word in dialogue ------------------------------------------------------------------------------

void Box(const std::string& body, const char* yes, const char* no, std::uint32_t id, gb::RaidAct yesAct, std::optional<gb::RaidAct> noAct) {
    ui::Prompt q;
    q.title = "A raid";
    q.text = body;
    q.buttons = { yes, no };
    if (!noAct) q.cancel = 1;
    q.then = [id, yesAct, noAct](int button) {
        g_boxOpen = false;
        const std::optional<gb::RaidAct> act = button == 0 ? std::optional{ yesAct } : noAct;
        if (auto& s = S(); act && s.sim && s.worldReady) {
            const bool ok = s.sim->raidAct(id, *act);
            spdlog::info("raids: act {} on raid {}: {}", static_cast<int>(*act), id, ok);
        }
    };
    g_boxOpen = true;
    ui::Ask(std::move(q));
}

// Speaking to one of the raided (warn them) or one of the raiders (ride with them), about a raid the player knows of.
std::mutex g_speakerMutex;
RE::ActorHandle g_speaker;

struct DialogueSink : RE::BSTEventSink<RE::MenuOpenCloseEvent> {
    RE::BSEventNotifyControl ProcessEvent(const RE::MenuOpenCloseEvent* e, RE::BSTEventSource<RE::MenuOpenCloseEvent>*) override {
        if (!e || !e->opening || e->menuName != RE::DialogueMenu::MENU_NAME) return RE::BSEventNotifyControl::kContinue;
        // Noted when the talk opens, asked once it has ended (Tick waits for the menu to close), so the box never
        // covers the game's own dialogue.
        if (auto* topics = RE::MenuTopicManager::GetSingleton())
            if (auto sp = topics->speaker.get(); sp && sp->As<RE::Actor>()) {
                std::lock_guard lock(g_speakerMutex);
                g_speaker = sp->As<RE::Actor>()->GetHandle();
            }
        return RE::BSEventNotifyControl::kContinue;
    }
};
DialogueSink g_dialogue;

void AskSpeaker() {
    RE::ActorHandle h;
    {
        std::lock_guard lock(g_speakerMutex);
        h = std::exchange(g_speaker, {});
    }
    auto a = h.get();
    if (!a || a->IsDead() || g_boxOpen) return;
    for (const auto& v : S().sim->raids(true)) {
        if (g_asked.contains(v.id)) continue;
        if (v.canWarn && OfOutfit(a.get(), v.targetKey)) {
            g_asked.insert(v.id);
            Box(std::format("Warn {} that {} mean to {}?", v.target, v.raiders, v.verb), "Warn them", "Say nothing", v.id, gb::RaidAct::Warn, std::nullopt);
            return;
        }
        if (v.canJoin && OfOutfit(a.get(), v.raidersKey)) {
            g_asked.insert(v.id);
            Box(std::format("{} mean to {}. Ride with them?", v.raiders, v.verb), "Ride with them", "Not my fight", v.id, gb::RaidAct::Join, std::nullopt);
            return;
        }
    }
}

// Crowd Engine's test keys (Right Ctrl + 1..7 spawn up to 1100 NPCs in front of you, 0 deletes them) are on by default.
// In a living world that one stray key would wreck a save, so Grudgeborn sets [TestKit] bEnabled=0 in Crowd Engine's own
// INI, through the same Windows calls Crowd Engine uses for its own in-game toggles. Crowd Engine loads before us and
// reads its INI once at its start, so this counts from the next launch. Only the one key is written, only when it is
// on; [Raids] bCrowdEngineTestKeysOff=0 leaves it alone.
void TurnOffCrowdTestKeys() {
    const auto ini = (std::filesystem::current_path() / L"Data" / L"SKSE" / L"Plugins" / L"CrowdEngine.ini").wstring();
    if (!std::filesystem::exists(ini)) return;
    if (GetPrivateProfileIntW(L"TestKit", L"bEnabled", 1, ini.c_str()) == 0) return;
    if (WritePrivateProfileStringW(L"TestKit", L"bEnabled", L"0", ini.c_str()))
        spdlog::info("raids: Crowd Engine's test keys turned off in CrowdEngine.ini (from the next launch)");
    else
        spdlog::warn("raids: could not turn off Crowd Engine's test keys (error {})", GetLastError());
}

}  // namespace

void LoadSettings(gb::RaidRules& r) {
    int menMax = r.battleMenMax, menMaxCrowd = 30;
    bool crowdTestKeysOff = true;
    auto in = config::Open();
    std::string line, section;
    while (std::getline(in, line)) {
        if (auto c = line.find(';'); c != std::string::npos) line.erase(c);
        line = Trim(line);
        if (line.empty()) continue;
        if (line.front() == '[') {
            section = Trim(line.substr(1, line.find(']') - 1));
            continue;
        }
        const auto eq = line.find('=');
        if (section != "Raids" || eq == std::string::npos) continue;
        const std::string k = Trim(line.substr(0, eq)), v = Trim(line.substr(eq + 1));
        const bool on = v == "1" || v == "true";
        if (k == "bEnabled") r.enabled = on;
        else if (k == "bLive") r.live = on;
        else if (k == "fRate") r.rate = std::clamp(static_cast<float>(std::atof(v.c_str())), 0.0f, 5.0f);
        else if (k == "bSigns") r.signs = on;
        else if (k == "bAskHelp") r.askHelp = on;
        else if (k == "bLawfulRaids") r.lawful = on;
        else if (k == "bBattles") r.battles = on;
        else if (k == "bSkirmishes") r.skirmishes = on;
        else if (k == "iBattleMenMax") menMax = std::clamp(std::atoi(v.c_str()), 2, 60);
        else if (k == "iBattleMenMaxCrowd") menMaxCrowd = std::clamp(std::atoi(v.c_str()), 2, 150);
        else if (k == "bCrowdEngineTestKeysOff") crowdTestKeysOff = on;
    }
    // Crowd Engine (Nexus 202730) lifts the engine's limits on crowds: only then may a rare big clash be bigger.
    const bool crowd = GetModuleHandleW(L"CrowdEngine.dll") != nullptr;
    r.battleMenMax = crowd ? std::max(menMax, menMaxCrowd) : menMax;
    if (crowd && crowdTestKeysOff) TurnOffCrowdTestKeys();
    spdlog::info("raids: {} (live {}, rate {:.2f}, signs {}, ask {}, lawful {}; battles {}, skirmishes {}, at most {} men a side{})", r.enabled ? "on" : "off",
                 r.live, r.rate, r.signs, r.askHelp, r.lawful, r.battles, r.skirmishes, r.battleMenMax, crowd ? ", Crowd Engine loaded" : "");
}

void Install() {
    if (auto* ui = RE::UI::GetSingleton()) ui->AddEventSink<RE::MenuOpenCloseEvent>(&g_dialogue);
}

void OnSpawned(RE::Actor* a, const gb::SpawnRequest& req) {
    if (!a || !req.role.starts_with("raid:")) return;
    if (g_courierStaging && req.role == "raid:courier") {
        g_couriers.push_back({ g_courierRaid, a->GetHandle() });
        return;
    }
    if (!g_staging) return;
    if (req.role == "raid:raider") g_scene.raiders.push_back(a->GetHandle());
    else if (req.role == "raid:defender") g_scene.defenders.push_back(a->GetHandle());
}

void OnDeath(RE::Actor* dying, bool byPlayerSide) {
    if (!dying) return;
    std::lock_guard lock(g_deathMutex);
    g_deaths.emplace_back(dying->GetFormID(), byPlayerSide);
}

void Tick() {
    auto& s = S();
    auto* player = RE::PlayerCharacter::GetSingleton();
    auto* ui = RE::UI::GetSingleton();
    if (!s.worldReady || !s.sim || !player || !ui || (!s.sim->raidsOn() && !g_scene.active)) return;  // one underway is seen through
    if (!g_placesBuilt) BuildPlaces();
    {
        std::lock_guard lock(g_deathMutex);
        for (auto [id, mine] : g_deaths) {
            if (mine) g_scene.byPlayer.insert(id);
            // A courier killed: the orders on his body.
            for (auto it = g_couriers.begin(); it != g_couriers.end();)
                if (auto a = it->actor.get(); a && a->GetFormID() == id) {
                    if (mine) s.sim->raidCourierKilled(it->raid);
                    it = g_couriers.erase(it);
                } else {
                    ++it;
                }
        }
        g_deaths.clear();
    }
    if (++g_poll % 4 != 0 && !g_scene.active) return;  // every couple of seconds; every pass while a raid runs
    const gb::PlanContext ctx = Context(player);
    if (g_scene.active) {
        Watch(player, ctx);
        return;
    }
    // Placed men left over from a raid, and couriers who rode on: gone once the player is well away.
    std::erase_if(g_leftovers, [&](RE::ActorHandle& h) {
        auto a = h.get();
        if (!a) return true;
        if (a->IsDead() || a->GetPosition().GetDistance(player->GetPosition()) < 5000.0f) return false;
        bodies::Dismiss(a.get());  // a named man's body is kept, only hidden
        return true;
    });
    for (auto it = g_couriers.begin(); it != g_couriers.end();) {
        auto a = it->actor.get();
        if (!a || (!a->IsDead() && a->GetPosition().GetDistance(player->GetPosition()) > 8000.0f)) {
            if (a) bodies::Dismiss(a.get());
            it = g_couriers.erase(it);
        } else {
            ++it;
        }
    }
    for (const auto& text : s.sim->raidNews()) RE::SendHUDMessage::ShowHUDMessage(text.c_str());
    const bool busy = ui->GameIsPaused() || ui->IsMenuOpen(RE::DialogueMenu::MENU_NAME) || ui::Asking();
    if (!busy && !g_boxOpen) {
        AskSpeaker();
        if (!g_boxOpen && !player->IsInCombat())
            if (auto offer = s.sim->raidOffer())
                Box(offer->text, "Stand with them", "Not my fight", offer->id, gb::RaidAct::AcceptHelp, gb::RaidAct::RefuseHelp);
    }
    std::optional<gb::SpawnRequest> courier;
    if (auto sign = s.sim->raidSign(ctx, &courier)) {
        if (!sign->text.empty()) RE::SendHUDMessage::ShowHUDMessage(sign->text.c_str());
        if (courier) {
            g_courierStaging = true;
            g_courierRaid = sign->id;
            s.game->spawnNear(*courier, 40.0f, 60.0f);
            g_courierStaging = false;
        }
    }
    std::vector<gb::SpawnRequest> raiders, defenders;
    if (auto st = s.sim->pollRaid(ctx, &raiders, &defenders)) Stage(*st, raiders, defenders, player);
}

void Reset() {
    g_scene = {};  // a load mid-raid: the sim settles it when its window passes
    g_leftovers.clear();
    g_couriers.clear();
    g_asked.clear();
    g_placesBuilt = false;
    g_boxOpen = false;
    std::lock_guard lock(g_deathMutex);
    g_deaths.clear();
}

}  // namespace grudge::raids
