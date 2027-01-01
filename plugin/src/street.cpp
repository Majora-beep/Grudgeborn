// The life of the street in the game (gb/street.h, core/src/world_street.cpp and world_standoffs.cpp, docs/DESIGN.md "What
// happens around you"): the fist fights people pick with the player or the player picks for them, rival bands facing each
// other on a road (alife.cpp has their men), the Companions' pyre on the Skyforge at night, the stalls of a market day,
// and the extra guards of a frightened town. What people say, ask and do with their hands is minds.cpp's.
//
// Everything put down here is taken away again; what a save keeps of it is listed in the co-save ('STRT') and undone
// after a load. Main thread only, but for Fights(), which the hit sink asks.
#include "state.h"

#include <atomic>
#include <fstream>

namespace grudge::street {
namespace {

using Clock = std::chrono::steady_clock;
using namespace std::chrono_literals;

const Clock::time_point g_t0 = Clock::now();
double Seconds() { return std::chrono::duration<double>(Clock::now() - g_t0).count(); }

std::vector<RE::FormID> g_undoThings, g_undoPeople;  // from a save: to be deleted, to be given back to their own AI

RE::PlayerCharacter* Player() { return RE::PlayerCharacter::GetSingleton(); }

RE::Actor* Living(RE::FormID ref) {
    auto* a = ref ? RE::TESForm::LookupByID<RE::Actor>(ref) : nullptr;
    return a && !a->IsDead() && !a->IsDisabled() && !a->IsDeleted() && a->Is3DLoaded() ? a : nullptr;
}

void Remove(RE::ObjectRefHandle& h) {
    if (auto r = h.get(); r && !r->IsDeleted()) {
        removal::Take(r);
    }
    h = {};
}

RE::TESObjectREFR* Put(const std::string& form, const RE::NiPoint3& at, float angle) {
    auto* base = alife::BaseOf(form);
    auto placed = base && Player() ? Player()->PlaceObjectAtMe(base, false) : RE::NiPointer<RE::TESObjectREFR>{};
    if (!placed) return nullptr;
    placed->SetPosition(at);
    placed->SetAngle({ 0, 0, angle });
    return placed.get();
}

// ---- fists -------------------------------------------------------------------------------------------------------------

struct Brawl {
    std::uint32_t id = 0;
    RE::ActorHandle foe;
    double since = 0;
    bool begun = false;
};
std::optional<Brawl> g_brawl;
std::atomic<RE::FormID> g_foe{ 0 };

constexpr double kBrawlLasts = 90, kWords = 1.8;
constexpr float kEnough = 0.3f;

void PlayerFights(bool on) {
    auto* p = Player();
    townsfolk::Brawls(p, on);
    static bool ours = false;  // the mark may be the defeat's, or another death mod's: then it stays
    auto& flags = p->GetActorRuntimeData().boolFlags;
    if (on && !flags.any(RE::Actor::BOOL_FLAGS::kEssential)) {
        flags.set(RE::Actor::BOOL_FLAGS::kEssential);
        ours = true;
    } else if (!on && std::exchange(ours, false)) {
        flags.reset(RE::Actor::BOOL_FLAGS::kEssential);
    }
}

void AtLeast(RE::Actor* a, float share) {  // nobody goes home dying of it
    auto* av = a->AsActorValueOwner();
    const float full = av->GetPermanentActorValue(RE::ActorValue::kHealth), now = av->GetActorValue(RE::ActorValue::kHealth);
    if (now < full * share) av->RestoreActorValue(RE::ActorValue::kHealth, full * share - now);
}

void TickBrawl() {
    if (!g_brawl) return;
    auto* player = Player();
    auto foe = g_brawl->foe.get();
    const auto end = [&](bool won, const char* why) {
        const auto id = g_brawl->id;
        if (foe) {
            foe->StopCombat();
            townsfolk::Fists(foe.get(), false);
            AtLeast(foe.get(), 0.5f);
            foe->EvaluatePackage(true, false);
        }
        player->StopCombat();
        PlayerFights(false);
        AtLeast(player, 0.4f);
        g_brawl.reset();
        g_foe = 0;
        spdlog::info("street: the fist fight is over ({}), {}", why, won ? "won" : "lost");
        minds::Answered(S().sim->brawlEnded(id, won));
    };
    if (!foe || foe->IsDeleted() || foe->IsDead() || !foe->Is3DLoaded()) return end(false, "he is gone");
    const double took = Seconds() - g_brawl->since;
    if (took < kWords) return;  // the words come first
    if (!g_brawl->begun) {
        g_brawl->begun = true;
        foe->StartCombat(player);
        return;
    }
    if (people::HealthFraction(foe.get()) < kEnough || foe->AsActorState()->IsBleedingOut()) return end(true, "he has had enough");
    if (people::HealthFraction(player) < kEnough || player->AsActorState()->IsBleedingOut()) return end(false, "the player has had enough");
    if (took > kBrawlLasts || foe->GetPosition().GetDistance(player->GetPosition()) > 3000.0f) return end(false, "it came to nothing");
    if (took > kWords + 3 && player->AsActorState()->IsWeaponDrawn())
        for (const bool left : { false, true })
            if (auto* f = player->GetEquippedObject(left); f && (f->Is(RE::FormType::Weapon) || f->Is(RE::FormType::Spell)) && !(f->Is(RE::FormType::Weapon) && f->As<RE::TESObjectWEAP>()->IsHandToHandMelee())) {
                ui::Notice("street", "Fists were agreed on. The fight is off.");
                return end(false, "the player drew");
            }
    if (!foe->IsInCombat()) foe->StartCombat(player);
}

// ---- two bands on a road -------------------------------------------------------------------------------------------------

struct Facing {
    std::uint32_t id = 0;
    double look = 0;
} g_facing;

std::vector<RE::Actor*> Men(gb::SquadId squad) {
    auto men = alife::MenOf(squad);
    std::erase_if(men, [](RE::Actor* a) { return !a || a->IsDead() || !a->Is3DLoaded(); });
    return men;
}

void Clash(const std::vector<RE::Actor*>& a, const std::vector<RE::Actor*>& b) {
    for (std::size_t i = 0; i < a.size(); ++i)
        if (!b.empty()) a[i]->StartCombat(b[i % b.size()]);
    for (std::size_t i = 0; i < b.size(); ++i)
        if (!a.empty()) b[i]->StartCombat(a[i % a.size()]);
}

void Play(const gb::StandoffStep& st, const gb::StandoffView& v) {
    using K = gb::StandoffStep::Kind;
    if (st.kind == K::None) return;
    const auto a = Men(v.a), b = Men(v.b);
    auto* lead = st.first ? (a.empty() ? nullptr : a.front()) : (b.empty() ? nullptr : b.front());
    auto* other = st.first ? (b.empty() ? nullptr : b.front()) : (a.empty() ? nullptr : a.front());
    if (lead) minds::Says(lead, st.kind == K::Ask ? static_cast<RE::TESObjectREFR*>(Player()) : other, st.first ? v.aName : v.bName, st.line, st.gesture);
    if (!st.notice.empty()) ui::Notice("street", st.notice);
    if (st.kind == K::Ask) {
        minds::AskPlayer(0, st.ask.text, st.ask.buttons, [v](int choice) {
            if (S().sim) Play(S().sim->standoffAnswer(choice), v);
        });
    } else if (st.kind == K::Fight) {
        spdlog::info("street: {} and {} come to blows{}", v.aName, v.bName, st.with ? ", the player in it" : "");
        alife::Truce(v.a, st.with == v.a);  // those he stands with keep their steel off him
        alife::Truce(v.b, st.with == v.b);
        Clash(a, b);
        if (st.with)
            if (const auto& foes = st.with == v.a ? b : a; !foes.empty()) foes.back()->StartCombat(Player());
    } else if (st.kind == K::Leaves) {
        spdlog::info("street: {}", st.both ? std::string("both bands go home") : (st.first ? v.aName : v.bName) + " back down");
    }
}

void TickStandoff() {
    const auto v = S().sim->standoff();
    if (!v) return;
    const auto a = Men(v->a), b = Men(v->b);
    if (a.empty() || b.empty()) return;
    if (g_facing.id != v->id) {
        g_facing = { v->id, 0 };
        spdlog::info("street: {} ({}) and {} ({}) face each other", v->aName, a.size(), v->bName, b.size());
    }
    gb::StandoffNow n;
    n.seconds = Seconds();
    n.metres = Player()->GetPosition().GetDistance({ v->spot.x, v->spot.y, v->spot.z }) / 70.0f;
    n.aMen = static_cast<int>(a.size());
    n.bMen = static_cast<int>(b.size());
    for (const auto* side : { &a, &b })
        for (auto* m : *side) n.fighting = n.fighting || m->IsInCombat();
    if (n.seconds >= g_facing.look) {
        g_facing.look = n.seconds + 4;
        for (std::size_t i = 0; i < a.size(); ++i) minds::Looks(a[i], b[i % b.size()], 5);
        for (std::size_t i = 0; i < b.size(); ++i) minds::Looks(b[i], a[i % a.size()], 5);
    }
    Play(S().sim->standoffTick(n), *v);
}

// ---- burned on the Skyforge ------------------------------------------------------------------------------------------------

constexpr RE::FormID kWhiterun = 0x01A26F;                         // WhiterunWorld
const RE::NiPoint3 kPyreAt{ 29293.37f, -1999.05f, -2106.50f };     // where the game's own pyre for Kodlak stands (000B8322)
const RE::NiPoint3 kBodyAt{ 29278.0f, -2001.0f, -1985.0f }, kFireAt{ 29285.0f, -2000.0f, -2050.0f };
constexpr float kPyreTurn = 5.48f;
constexpr RE::FormID kKodlaksPyre = 0x0B8322;
constexpr const char *kPyre = "Skyrim.esm:0B8321", *kFire = "Skyrim.esm:0153C8";  // WRBurialPyre01, C06FXfireBlueWithEmbersHeavy
constexpr RE::FormID kStands[]{ 0x0E30E8, 0x0E30EA, 0x0E30EF, 0x0E30F0, 0x0E30F1, 0x0E30F2, 0x0E30F3, 0x0E30F4 };  // C06FuneralObserverMarker
constexpr float kAtPyre = 1700.0f, kPyreSeen = 1300.0f;
constexpr double kLightAfter = 30, kWordsEvery = 11, kBodyGone = 75;

struct Pyre {
    gb::PersonId dead = gb::kNoPerson;
    RE::ObjectRefHandle pyre, fire;
    RE::ActorHandle body;
    std::vector<std::pair<RE::FormID, RE::FormID>> mourners;       // who, and the marker he stands at
    std::vector<RE::FormID> standing;
    double seen = 0, lit = 0, next = 0;
    std::size_t turn = 0;
};
std::optional<Pyre> g_pyre;

bool InWhiterun() {
    auto* ws = Player()->GetWorldspace();
    return ws && ws->GetFormID() == kWhiterun;
}

void PyreOut() {
    if (!g_pyre) return;
    for (const auto& [ref, to] : g_pyre->mourners)
        if (auto* a = RE::TESForm::LookupByID<RE::Actor>(ref)) actions::Done(a, std::ranges::find(g_pyre->standing, ref) != g_pyre->standing.end() ? 0 : to);
    Remove(g_pyre->pyre);
    Remove(g_pyre->fire);
    if (auto b = g_pyre->body.get()) {
        removal::Take(b);
    }
    g_pyre.reset();
}

void TickPyre() {
    if (g_pyre && (!InWhiterun() || !Player()->GetParentCell() || Player()->GetParentCell()->IsInteriorCell())) return PyreOut();
    if (!g_pyre && !InWhiterun()) return;
    const auto view = S().sim->pyreTonight();
    if (!view || (g_pyre && g_pyre->dead != view->dead)) return PyreOut();
    const double now = Seconds();
    if (!g_pyre) {
        auto* his = RE::TESForm::LookupByID<RE::TESObjectREFR>(kKodlaksPyre);
        if ((his && !his->IsDisabled()) || !alife::InLoadedArea(kPyreAt)) return;  // the old man's own funeral comes first
        Pyre p;
        p.dead = view->dead;
        auto* pyre = Put(kPyre, kPyreAt, kPyreTurn);
        if (!pyre) return;
        p.pyre = pyre->GetHandle();
        gb::SpawnRequest req;
        req.person = view->dead;
        req.gameBase = view->gameBase;
        if (!req.gameBase)
            if (auto* b = camps::SpawnBaseFor(view->outfitKey)) req.gameBase = b->GetFormID();
        req.outfitKey = view->outfitKey;
        req.race = view->race;
        req.female = view->female;
        req.displayName = view->name;
        req.corpse = true;
        req.role = "body";
        if (auto* a = people::Create(req, Player())) {
            a->SetPosition(kBodyAt, true);
            a->SetAngle({ 0, 0, kPyreTurn });
            a->KillImmediate();
            p.body = a->GetHandle();
        }
        spdlog::info("street: the pyre for {} stands on the Skyforge", view->name);
        g_pyre = std::move(p);
        return;
    }
    auto& p = *g_pyre;
    const float d = Player()->GetPosition().GetDistance(kPyreAt);
    if (d < kPyreSeen && p.seen == 0) p.seen = now;
    // Those who came take their places around it.
    for (const auto ref : view->mourners) {
        auto* a = Living(ref);
        if (!a || std::ranges::any_of(p.mourners, [&](const auto& m) { return m.first == ref; }) || a->GetPosition().GetDistance(kPyreAt) > 3000.0f || a->IsInCombat() || a->IsHostileToActor(Player())) continue;
        const std::size_t i = p.mourners.size();
        if (i >= std::size(kStands)) break;
        auto* at = RE::TESForm::LookupByID<RE::TESObjectREFR>(kStands[i]);
        if (at && actions::Send(a, at, false)) p.mourners.push_back({ ref, at->GetFormID() });
    }
    for (const auto& [ref, to] : p.mourners) {
        auto* a = Living(ref);
        auto* at = RE::TESForm::LookupByID<RE::TESObjectREFR>(to);
        if (!a || !at || std::ranges::find(p.standing, ref) != p.standing.end() || a->GetPosition().GetDistance(at->GetPosition()) > 200.0f) continue;
        actions::Done(a, to);
        if (actions::Stay(a)) p.standing.push_back(ref);
    }
    if (p.lit == 0 && p.seen > 0 && (now - p.seen > kLightAfter || (!p.mourners.empty() && p.standing.size() == p.mourners.size() && now - p.seen > 8))) {
        if (auto* f = Put(kFire, kFireAt, 0)) p.fire = f->GetHandle();
        p.lit = now;
        p.next = now + 4;
    }
    if (p.lit > 0 && now - p.lit > kBodyGone)
        if (auto b = p.body.get(); b && !b->IsDisabled()) b->Disable();  // the fire has had its due
    if (p.lit > 0 && now >= p.next && d < kAtPyre && !p.standing.empty() && p.turn < p.standing.size() * 2) {
        p.next = now + kWordsEvery;
        const auto ref = p.standing[p.turn++ % p.standing.size()];
        if (auto* a = Living(ref)) minds::Says(a, p.pyre.get().get(), people::Shown(a), S().sim->pyreLine(), p.turn % 2 ? "salute" : "mourn");
    }
}

// ---- market stalls, and more of the watch --------------------------------------------------------------------------------

struct Town {
    std::string name;
    double since = 0, next = 0;
    int tried = 0;
    std::vector<RE::ObjectRefHandle> stalls;     // and what stands beside them
    int up = 0;
    std::vector<RE::ActorHandle> watch;
};
Town g_town;

struct Hit {
    bool hit = false;
    RE::NiPoint3 at;
};

// The first solid thing between two points.
Hit Ray(RE::bhkWorld* world, const RE::NiPoint3& from, const RE::NiPoint3& to) {
    Hit out;
    RE::bhkPickData pick;
    const float k = RE::bhkWorld::GetWorldScale();
    pick.rayInput.from = from * k;
    pick.rayInput.to = to * k;
    RE::CFilter filter;
    Player()->GetCollisionFilterInfo(filter);
    filter.filter = (filter.filter & ~0x7Fu) | static_cast<std::uint32_t>(RE::COL_LAYER::kLOS);
    pick.rayInput.filterInfo = filter;
    RE::BSReadLockGuard lock(world->worldLock);
    world->PickObject(pick);
    if (pick.rayOutput.HasHit()) out = { true, from + (to - from) * pick.rayOutput.hitFraction };
    return out;
}

// Room for a stall here, its back to a wall: the ground's height, and which way it faces.
std::optional<std::pair<RE::NiPoint3, float>> Room(RE::bhkWorld* world, const RE::NiPoint3& about) {
    const auto ground = [&](float x, float y) { return Ray(world, { x, y, about.z + 230.0f }, { x, y, about.z - 260.0f }); };
    const Hit mid = ground(about.x, about.y);
    if (!mid.hit || std::abs(mid.at.z - about.z) > 130.0f) return std::nullopt;
    float wall = 1e9f, back = 0;
    for (int i = 0; i < 12; ++i) {
        const float ang = static_cast<float>(i) * 0.5235988f, s = std::sin(ang), c = std::cos(ang);
        const Hit g = ground(mid.at.x + s * 150.0f, mid.at.y + c * 150.0f);
        if (!g.hit || std::abs(g.at.z - mid.at.z) > 20.0f) return std::nullopt;
        for (const float up : { 45.0f, 130.0f }) {
            const Hit h = Ray(world, { mid.at.x, mid.at.y, mid.at.z + up }, { mid.at.x + s * 480.0f, mid.at.y + c * 480.0f, mid.at.z + up });
            if (!h.hit) continue;
            const float d = std::hypot(h.at.x - mid.at.x, h.at.y - mid.at.y);
            if (d < 185.0f) return std::nullopt;
            if (up > 100.0f && d < wall) wall = d, back = ang;
        }
    }
    if (wall > 470.0f) return std::nullopt;  // the middle of the street: people walk there
    return std::pair{ mid.at, back + 3.1415927f };
}

RE::TESObjectREFR* SpotDoor(const gb::TownDef& t, std::initializer_list<std::string_view> tags) {
    for (const auto tag : tags)
        for (const auto& s : t.spots)
            if (std::ranges::find(s.tags, tag) != s.tags.end()) {
                const auto colon = s.door.rfind(':');
                auto* dh = RE::TESDataHandler::GetSingleton();
                auto* f = colon == std::string::npos || !dh ? nullptr : dh->LookupForm(static_cast<RE::FormID>(std::strtoul(s.door.c_str() + colon + 1, nullptr, 16)), s.door.substr(0, colon));
                if (auto* r = f ? f->As<RE::TESObjectREFR>() : nullptr; r && r->Is3DLoaded()) return r;
            }
    return nullptr;
}

void PutStall(const gb::TownDef& t, bool may) {
    const auto& data = S().data.street;
    const auto it = data.stalls.contains(t.town) ? data.stalls.find(t.town) : data.stalls.find("");
    auto* door = SpotDoor(t, { "market", "square", "shop", "inn" });
    auto* cell = Player()->GetParentCell();
    auto* world = cell ? cell->GetbhkWorld() : nullptr;
    if (it == data.stalls.end() || it->second.empty() || !door || !world) return;
    ++g_town.tried;
    const auto from = door->GetPosition();
    for (int i = 0; i < 26; ++i) {
        const int n = i + g_town.tried * 7;
        const float ang = static_cast<float>(n) * 2.39996f, r = 480.0f + static_cast<float>((n * 137) % 900);
        const RE::NiPoint3 at{ from.x + std::sin(ang) * r, from.y + std::cos(ang) * r, from.z };
        if (!may && alife::InSight(at)) continue;  // not before his eyes
        const auto room = Room(world, at);
        if (!room) continue;
        bool taken = false;
        RE::TES::GetSingleton()->ForEachReferenceInRange(door, 2200.0f, [&](RE::TESObjectREFR* ref) {
            const auto* b = ref ? ref->GetBaseObject() : nullptr;
            if (b && !ref->IsDisabled() && (b->Is(RE::FormType::Door) || b->Is(RE::FormType::Furniture) || b->Is(RE::FormType::Container)) && ref->GetPosition().GetDistance(room->first) < 260.0f) taken = true;
            return taken ? RE::BSContainer::ForEachResult::kStop : RE::BSContainer::ForEachResult::kContinue;
        });
        if (taken) continue;
        const auto& [p, turn] = *room;
        auto* stall = Put(it->second[static_cast<std::size_t>(g_town.up) % it->second.size()], p, turn);
        if (!stall) return;
        g_town.stalls.push_back(stall->GetHandle());
        for (int k = 0; k < 2 && !data.wares.empty(); ++k) {  // what is for sale, at either end of it
            const float side = turn + (k ? 1.5708f : -1.5708f);
            if (auto* w = Put(data.wares[static_cast<std::size_t>(n + k) % data.wares.size()], { p.x + std::sin(side) * 125.0f, p.y + std::cos(side) * 125.0f, p.z }, turn + static_cast<float>(n % 5) * 0.2f)) g_town.stalls.push_back(w->GetHandle());
        }
        ++g_town.up;
        spdlog::info("street: a stall up in {} at ({:.0f}, {:.0f}, {:.0f})", t.town, p.x, p.y, p.z);
        return;
    }
}

void StallsDown() {
    for (auto& h : g_town.stalls) Remove(h);
    g_town.stalls.clear();
    g_town.up = g_town.tried = 0;
}

void WatchHome() {
    for (auto& h : g_town.watch)
        if (auto a = h.get(); a && !a->IsDeleted() && !a->IsDead()) {
            actions::Free(a.get());
            removal::Take(a);
        }
    g_town.watch.clear();
}

void TickTown() {
    auto* cell = Player()->GetParentCell();
    const std::string town = cell && !cell->IsInteriorCell() ? people::PlaceOf(Player()) : std::string{};
    const double now = Seconds();
    if (town != g_town.name) {
        StallsDown();
        WatchHome();
        g_town = {};
        g_town.name = town;
        g_town.since = now;
        g_town.next = now + 1;
    }
    const auto* def = town.empty() ? nullptr : S().data.townsfolk.town(town);
    if (!def || now < g_town.next) return;
    g_town.next = now + 4;
    const gb::TownStreet st = S().sim->townStreet(town);
    if (st.stalls == 0 && g_town.up > 0 && std::ranges::none_of(g_town.stalls, [](auto& h) { auto r = h.get(); return r && alife::InSight(r->GetPosition()); })) StallsDown();
    if (g_town.up < st.stalls && g_town.tried < 12) PutStall(*def, now - g_town.since < 6);  // just come through the gate: they were up already
    // A frightened town: more of the guard about, by the gate, the market and the keep.
    std::erase_if(g_town.watch, [](auto& h) { auto a = h.get(); return !a || a->IsDead() || a->IsDeleted(); });
    const int want = std::min(3, st.watch);
    if (want == 0 && !g_town.watch.empty() && std::ranges::none_of(g_town.watch, [](auto& h) { auto a = h.get(); return a && (a->IsInCombat() || alife::InSight(a->GetPosition())); })) WatchHome();
    if (static_cast<int>(g_town.watch.size()) >= want || now - g_town.since > 60) return;
    static constexpr std::string_view kPosts[]{ "gate", "market", "keep" };
    auto* post = SpotDoor(*def, { kPosts[g_town.watch.size()], "square", "inn" });
    std::string key = def->hold;
    std::ranges::transform(key, key.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    if (key.starts_with("the ")) key.erase(0, 4);
    auto* base = camps::AnyoneFor("hold_" + key);
    if (!post || !base || (now - g_town.since > 6 && alife::InSight(post->GetPosition()))) return;
    auto placed = post->PlaceObjectAtMe(base, false);
    auto* a = placed ? placed->As<RE::Actor>() : nullptr;
    if (!a) return;
    actions::Patrol(a, post);
    g_town.watch.push_back(a->GetHandle());
    spdlog::info("street: one more guard in {} ({})", town, st.why);
}

// ---- hiding from a debt, in the wilds ------------------------------------------------------------------------------------

struct Camp {
    std::uint32_t debt = 0;
    gb::PersonId who = gb::kNoPerson;
    RE::ObjectRefHandle marker, fire, bed;
    RE::ActorHandle man;
    bool sought = false;
};
std::vector<Camp> g_camps;
constexpr const char *kMarker = "Skyrim.esm:00003B", *kCampfire = "Skyrim.esm:035F47", *kBedroll = "Skyrim.esm:0189AD";  // XMarker, Campfire01LandBurning, BedrollHay01F
constexpr float kCampSeen = 6500.0f, kCampLeft = 9500.0f;

void Strike(Camp& c, bool marker) {
    if (auto a = c.man.get(); a && !a->IsDeleted() && !a->IsDead() && !a->IsPlayerTeammate() && S().sim->townsfolkGone(c.who)) {
        removal::Take(a);
    }
    c.man = {};
    Remove(c.fire);
    Remove(c.bed);
    if (marker) Remove(c.marker);
}

void TickHideouts() {
    static int pass = 0;
    if (++pass % 3) return;
    const auto where = alife::Where();
    const auto all = where.world.empty() ? std::vector<gb::Hideout>{} : S().sim->hideouts();
    if (where.world.empty()) return;  // indoors, or in a walled city: they stay as they are
    std::erase_if(g_camps, [&](Camp& c) {
        if (std::ranges::any_of(all, [&](const gb::Hideout& h) { return h.debt == c.debt && h.world == where.world; })) return false;
        if (auto a = c.man.get(); a && alife::InSight(a->GetPosition()) && a->GetPosition().GetDistance(Player()->GetPosition()) < kCampLeft) return false;  // not before his eyes
        Strike(c, true);
        return true;
    });
    for (const auto& h : all) {
        if (h.world != where.world) continue;
        const RE::NiPoint3 at{ h.x, h.y, h.z };
        const float d = std::hypot(at.x - where.x, at.y - where.y);
        auto it = std::ranges::find(g_camps, h.debt, &Camp::debt);
        if (it == g_camps.end()) {
            if (!h.sought && d > kCampSeen) continue;
            Camp c;
            c.debt = h.debt;
            c.who = h.who.person;
            auto* base = alife::BaseOf(kMarker);
            auto m = base ? Player()->PlaceObjectAtMe(base, true) : RE::NiPointer<RE::TESObjectREFR>{};  // kept: the journal points at it from anywhere
            if (!m) return;
            m->SetPosition(at);
            c.marker = m->GetHandle();
            g_camps.push_back(std::move(c));
            it = g_camps.end() - 1;
        }
        it->sought = h.sought;
        auto man = it->man.get();
        if (man && d > kCampLeft) Strike(*it, false);
        if (it->man.get() || it->fire.get() || d > kCampSeen || !alife::InLoadedArea(at) || alife::InSight(at)) continue;
        auto marker = it->marker.get();
        if (!marker) continue;
        auto* a = townsfolk::Settle(h.who, marker.get());
        if (!a) continue;
        a->SetPosition({ at.x + 90.0f, at.y + 40.0f, at.z + 10.0f }, true);
        it->man = a->GetHandle();
        const auto grounded = [&](float x, float y) {
            float z = at.z;
            if (auto* tes = RE::TES::GetSingleton()) tes->GetLandHeight({ x, y, at.z + 500.0f }, z);
            return RE::NiPoint3{ x, y, std::abs(z - at.z) > 200.0f ? at.z : z };
        };
        if (auto* f = Put(kCampfire, grounded(at.x, at.y), 0)) it->fire = f->GetHandle();
        if (auto* b = Put(kBedroll, grounded(at.x - 150.0f, at.y + 60.0f), 1.2f)) it->bed = b->GetHandle();
        spdlog::info("street: {} camps at ({:.0f}, {:.0f}), hiding from a debt", h.who.name, at.x, at.y);
    }
}

std::string Trim(std::string v) {
    constexpr const char* kSpace = " \t\r";
    const auto a = v.find_first_not_of(kSpace);
    const auto b = v.find_last_not_of(kSpace);
    return a == std::string::npos ? std::string{} : v.substr(a, b - a + 1);
}

}  // namespace

void LoadSettings(gb::StreetRules& r) {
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
        if (section != "Street" || eq == std::string::npos) continue;
        const std::string k = Trim(line.substr(0, eq)), v = Trim(line.substr(eq + 1));
        const bool on = v == "1" || v == "true";
        if (k == "bAftermath") r.aftermath = on;
        else if (k == "bStandoffs") r.standoffs = on;
        else if (k == "bPleas") r.pleas = on;
        else if (k == "bDebts") r.debts = on;
        else if (k == "bMoods") r.moods = on;
        else if (k == "bMarkets") r.markets = on;
        else if (k == "bStalls") r.stalls = on;
        else if (k == "bInns") r.inns = on;
        else if (k == "bKindness") r.kindness = on;
        else if (k == "bCopycats") r.copycats = on;
        else if (k == "bPyre") r.pyre = on;
        else if (k == "bFunerals") r.funerals = on;
    }
    spdlog::info("ini: Street aftermath {} standoffs {} pleas {} debts {} moods {} markets {} stalls {} inns {} kindness {} copycats {} pyre {} funerals {}", r.aftermath, r.standoffs, r.pleas, r.debts,
                 r.moods, r.markets, r.stalls, r.inns, r.kindness, r.copycats, r.pyre, r.funerals);
}

bool StartBrawl(RE::Actor* foe, std::uint32_t id) {
    if (!foe || g_brawl || foe->IsDead()) return false;
    auto* player = Player();
    townsfolk::Fists(foe, true);
    PlayerFights(true);
    townsfolk::Unarm(player);
    g_brawl = Brawl{ id, foe->GetHandle(), Seconds(), false };
    g_foe = foe->GetFormID();
    spdlog::info("street: {:08X} and the player fight with their fists", foe->GetFormID());
    return true;
}

bool Brawling() { return g_foe.load() != 0; }
bool Fights(RE::Actor* a, RE::Actor* b) {
    const auto foe = g_foe.load();
    return foe && a && b && ((a->GetFormID() == foe && b->IsPlayerRef()) || (b->GetFormID() == foe && a->IsPlayerRef()));
}

bool Watches(RE::Actor* a) {
    return std::ranges::any_of(g_town.watch, [&](auto& h) { return h.get().get() == a; }) || (g_pyre && std::ranges::any_of(g_pyre->mourners, [&](const auto& m) { return a && m.first == a->GetFormID(); }));
}

void Tick() {
    if (!S().sim || !S().worldReady || !Player()) return;
    for (const auto id : std::exchange(g_undoThings, {}))
        if (auto* r = RE::TESForm::LookupByID<RE::TESObjectREFR>(id); r && !r->IsDeleted()) {
            removal::Take(r);
        }
    for (const auto id : std::exchange(g_undoPeople, {}))
        if (auto* a = RE::TESForm::LookupByID<RE::Actor>(id)) {
            if (a->IsPlayerRef()) PlayerFights(false);
            else townsfolk::Fists(a, false), actions::Done(a, 0), actions::Done(a, 0xFFFFFFFF);
        }
    TickBrawl();
    static int pass = 0;
    if (++pass % 2) return;  // once a second
    TickStandoff();
    TickPyre();
    TickTown();
    TickHideouts();
}

RE::TESObjectREFR* HideoutOf(gb::PersonId who) {
    for (auto& c : g_camps)
        if (c.who == who)
            if (auto m = c.marker.get()) return m.get();
    return nullptr;
}

void Reset() {  // a new game or a load: what we put down is in the save, and listed there
    g_brawl.reset();
    g_foe = 0;
    g_facing = {};
    g_pyre.reset();
    g_town = {};
    g_camps.clear();
}

void Save(SKSE::SerializationInterface* s) {
    std::vector<RE::FormID> things = g_undoThings, people = g_undoPeople;
    const auto add = [&](auto& h) { if (auto r = h.get()) things.push_back(r->GetFormID()); };
    for (auto& h : g_town.stalls) add(h);
    for (auto& h : g_town.watch) add(h);
    for (auto& c : g_camps) add(c.marker), add(c.fire), add(c.bed), add(c.man);
    if (g_pyre) {
        add(g_pyre->pyre);
        add(g_pyre->fire);
        add(g_pyre->body);
        for (const auto& m : g_pyre->mourners) people.push_back(m.first);
    }
    if (g_brawl) {
        people.push_back(0x14);
        if (auto a = g_brawl->foe.get()) people.push_back(a->GetFormID());
    }
    if ((things.empty() && people.empty()) || !s->OpenRecord(kRecord, 1)) return;
    for (const auto* list : { &things, &people }) {
        const auto n = static_cast<std::uint32_t>(list->size());
        s->WriteRecordData(&n, sizeof(n));
        for (const auto id : *list) s->WriteRecordData(&id, sizeof(id));
    }
}

bool Load(SKSE::SerializationInterface* s, std::uint32_t type, std::uint32_t version, std::uint32_t) {
    if (type != kRecord) return false;
    if (version != 1) return true;
    for (auto* list : { &g_undoThings, &g_undoPeople }) {
        std::uint32_t n = 0;
        if (!s->ReadRecordData(&n, sizeof(n))) break;
        for (std::uint32_t i = 0; i < n && i < 256; ++i) {
            RE::FormID id = 0, now = 0;
            if (!s->ReadRecordData(&id, sizeof(id))) return true;
            if ((id >> 24) == 0xFF) list->push_back(id);  // made in the game: it keeps its ID across saves
            else if (s->ResolveFormID(id, now)) list->push_back(now);
        }
    }
    return true;
}

void Revert() {
    Reset();
    g_undoThings.clear();
    g_undoPeople.clear();
}

}  // namespace grudge::street
