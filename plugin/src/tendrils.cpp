// Hermaeus Mora's blessing (docs/DESIGN.md "Wearing a title"): while the player wears "Champion of Hermaeus", once a day, in
// a fight against four or more, tentacles break out of the ground beside up to three of his enemies and come down on them.
//
// The tentacle is the game's own trap from Apocrypha. Its script is never started (nobody activates it), and its collision
// is off, so it touches no one: we play its strike, and do the damage ourselves, to the man it is meant for and to him only.
// What stands in the world while it lasts is listed in the co-save ('TEND') and taken away after a load. Main thread only.
#include "state.h"

#include <chrono>
#include <cmath>
#include <random>
#include <thread>

namespace grudge::tendrils {
namespace {

using Clock = std::chrono::steady_clock;

// Dragonborn.esm, every one checked against the master (editor ID, model, data).
constexpr const char* kFile = "Dragonborn.esm";
constexpr RE::FormID kTentacle = 0x035A63;   // ACTI DLC2TrapApoTentacleNoTrigger, ApoTentacleTrap02.nif: no trigger box
constexpr RE::FormID kBurst = 0x039E48;      // EXPL DLC2MkTentacleExplosion: force 0, damage 0, no enchantment, with its own sound
constexpr RE::FormID kShader = 0x03A299;     // EFSH DLC2MorasGraspFXShader
constexpr RE::FormID kRiseSound = 0x03A478;  // SNDR TRPApocryphaTentacleWindup
constexpr RE::FormID kHitSound = 0x03A477;   // SNDR TRPApocryphaTentacleHit

// Its one animation, from the model's own keys: under the ground, up by 0.6 s, down along its -Y at 1.3 s with the tip 267
// units out, gone again at 4.0 s.
constexpr const char* kStrike = "Trigger01";
constexpr double kHitAt = 1.25, kGoneAt = 4.1;
constexpr float kReach = 225.0f;

constexpr float kPi = 3.1415927f;
constexpr int kFoes = 4, kMost = 3;          // enemies it takes to wake him, and how many he takes
constexpr float kFightRange = 1750.0f;       // 25 m: the enemies that count
constexpr float kRange = 980.0f;             // 14 m: who can be taken, so that the player sees it
constexpr float kView = 0.61f;               // 35 degrees to either side of where the camera looks
constexpr double kPatience = 8;              // seconds to wait for three of them in view
constexpr double kApart = 0.4;
constexpr double kNo3D = 2;                  // the model never came: he is struck all the same
constexpr float kShare = 0.6f, kLeast = 150.0f, kRivalShare = 0.35f, kLeft = 0.08f;

struct Tentacle {
    RE::ActorHandle target;
    RE::ObjectRefHandle ref;
    double start = 0;                        // when it breaks out
    double struck = -1;                      // when its animation began
    bool out = false, hit = false;
};

std::vector<Tentacle> g_live;
std::vector<RE::FormID> g_undo;              // from a save: to be deleted
double g_now = 0;                            // seconds of the game itself, menus not counted
Clock::time_point g_last;
std::optional<Clock::time_point> g_since;    // such a fight has been on since
std::atomic_int g_run{ 0 };                  // the pulse that may go on (0: none)
std::atomic_bool g_queued{ false };

RE::PlayerCharacter* Player() { return RE::PlayerCharacter::GetSingleton(); }

template <class T>
T* Form(RE::FormID id) {
    auto* dh = RE::TESDataHandler::GetSingleton();
    return dh ? dh->LookupForm<T>(id, kFile) : nullptr;
}

void Remove(RE::ObjectRefHandle& h) {
    if (auto r = h.get(); r && !r->IsDeleted()) {
        r->Disable();
        r->SetDelete(true);
    }
    h = {};
}

void Sound(RE::FormID id, RE::TESObjectREFR* at) {
    auto* record = Form<RE::BGSSoundDescriptorForm>(id);
    auto* audio = RE::BSAudioManager::GetSingleton();
    RE::BSSoundHandle handle;
    if (!record || !audio || !at || !audio->GetSoundHandle(handle, record) || !handle.IsValid()) return;
    handle.SetPosition(at->GetPosition());
    if (auto* node = at->Get3D()) handle.SetObjectToFollow(node);
    handle.Play();
}

float Health(RE::Actor* a) { return a->AsActorValueOwner()->GetActorValue(RE::ActorValue::kHealth); }
float MaxHealth(RE::Actor* a) { return a->AsActorValueOwner()->GetPermanentActorValue(RE::ActorValue::kHealth); }

// ---- who ----------------------------------------------------------------------------------------------------------------

// Someone fighting the player: no friend, nobody who gave up or is on his knees.
bool Foe(RE::Actor* a) {
    return a && a != Player() && !a->IsDead() && !a->IsDisabled() && !a->IsDeleted() && a->Is3DLoaded() &&
           a->AsActorState()->GetLifeState() == RE::ACTOR_LIFE_STATE::kAlive && a->IsInCombat() && a->IsHostileToActor(Player()) &&
           !a->IsPlayerTeammate() && !people::IsFollower(a) && !people::GaveUp(a) && !street::Fights(a, Player());
}

// One it may take: no child, nobody in the air, nobody the game needs for a scene.
bool May(RE::Actor* a) {
    if (!Foe(a) || a->IsChild() || a->IsGhost() || a->IsInKillMove() || a->AsActorState()->IsFlying()) return false;
    return !((a->IsEssential() || a->IsProtected()) && a->GetCurrentScene());
}

bool Before(RE::Actor* a) {
    const auto me = Player()->GetPosition(), him = a->GetPosition();
    float look = Player()->GetAngleZ();
    if (auto* cam = RE::PlayerCamera::GetSingleton(); cam && cam->cameraRoot) {
        const auto& m = cam->cameraRoot->world.rotate;
        look = std::atan2(m.entry[0][1], m.entry[1][1]);  // the camera's forward (y) axis in the world
    }
    return std::abs(std::remainder(std::atan2(him.x - me.x, him.y - me.y) - look, 2 * kPi)) < kView;
}

struct Field {
    int foes = 0, seen = 0;                  // in the fight; and of `targets`, before the camera (they come first)
    std::vector<RE::Actor*> targets;
};

Field Look() {
    Field f;
    auto* lists = RE::ProcessLists::GetSingleton();
    if (!lists) return f;
    const auto me = Player()->GetPosition();
    struct Pick {
        RE::Actor* a;
        bool seen;
        float far_;
    };
    std::vector<Pick> picks;
    for (auto& h : lists->highActorHandles) {
        auto ptr = h.get();
        RE::Actor* a = ptr.get();
        if (!a) continue;
        const float dist = a->GetPosition().GetDistance(me);
        if (dist > kFightRange || !Foe(a)) continue;
        ++f.foes;
        bool los = false;
        if (dist <= kRange && May(a) && Player()->HasLineOfSight(a, los)) picks.push_back({ a, Before(a), dist });
    }
    std::ranges::sort(picks, [](const Pick& a, const Pick& b) { return a.seen != b.seen ? a.seen : a.far_ < b.far_; });
    for (const auto& p : picks) {
        f.targets.push_back(p.a);
        f.seen += p.seen ? 1 : 0;
    }
    return f;
}

// ---- where ----------------------------------------------------------------------------------------------------------------

std::optional<RE::NiPoint3> Ray(RE::bhkWorld* world, const RE::NiPoint3& from, const RE::NiPoint3& to) {
    RE::CFilter filter;
    Player()->GetCollisionFilterInfo(filter);
    filter.filter = (filter.filter & ~0x7Fu) | static_cast<std::uint32_t>(RE::COL_LAYER::kLOS);
    RE::bhkPickData pick;
    const float k = RE::bhkWorld::GetWorldScale();
    pick.rayInput.from = from * k;
    pick.rayInput.to = to * k;
    pick.rayInput.filterInfo = filter;
    RE::BSReadLockGuard lock(world->worldLock);
    world->PickObject(pick);
    if (!pick.rayOutput.HasHit()) return std::nullopt;
    return from + (to - from) * pick.rayOutput.hitFraction;
}

struct Place {
    RE::NiPoint3 at;
    float angle = 0;
};

// Beside him, or behind him as the player sees it, on ground at his height with nothing between; else right under him.
Place SpotFor(RE::Actor* a) {
    const auto him = a->GetPosition(), me = Player()->GetPosition();
    const float away = std::atan2(him.x - me.x, him.y - me.y);
    auto* cell = a->GetParentCell();
    if (auto* world = cell ? cell->GetbhkWorld() : nullptr)
        for (const float turn : { 1.9f, -1.9f, 1.2f, -1.2f, 0.5f, -0.5f, 2.5f, -2.5f }) {
            const float h = away + turn;
            const RE::NiPoint3 p{ him.x + std::sin(h) * kReach, him.y + std::cos(h) * kReach, him.z };
            if (std::hypot(p.x - me.x, p.y - me.y) < 140.0f) continue;
            const auto floor = Ray(world, { p.x, p.y, p.z + 90.0f }, { p.x, p.y, p.z - 120.0f });
            if (!floor || std::abs(floor->z - him.z) > 70.0f) continue;
            if (Ray(world, { him.x, him.y, him.z + 100.0f }, { floor->x, floor->y, floor->z + 100.0f })) continue;  // a wall
            return { *floor, h };  // it strikes along its -Y: with +Y the way from him to it, down on him
        }
    return { him, away };
}

// ---- what it does -----------------------------------------------------------------------------------------------------------

bool Rival(RE::Actor* a) { return S().sim && S().sim->isNemesis(a->GetFormID()); }

void Stagger(RE::Actor* a, const RE::NiPoint3& from, float force) {
    const auto him = a->GetPosition();
    float dir = (std::atan2(from.x - him.x, from.y - him.y) - a->GetAngleZ()) / (2 * kPi);
    dir -= std::floor(dir);
    a->SetGraphVariableFloat("staggerDirection", dir);
    a->SetGraphVariableFloat("staggerMagnitude", force);
    a->NotifyAnimationGraph("staggerStart");
}

void Burst(RE::TESObjectREFR* at) {
    if (auto* e = Form<RE::BGSExplosion>(kBurst)) at->PlaceObjectAtMe(e, false);
}

void BreakOut(Tentacle& t) {
    t.out = true;
    auto ptr = t.target.get();
    RE::Actor* a = ptr.get();
    auto* base = Form<RE::TESObjectACTI>(kTentacle);
    if (!base || !May(a)) {  // dead already, or he gave up: it doesn't come
        t.hit = true;
        return;
    }
    const Place p = SpotFor(a);
    auto placed = a->PlaceObjectAtMe(base, false);
    if (!placed) return;  // Step strikes him all the same
    placed->SetPosition(p.at);
    placed->SetAngle({ 0, 0, p.angle });
    t.ref = placed->GetHandle();
    Burst(placed.get());
    Sound(kRiseSound, a);
    if (auto* fx = Form<RE::TESEffectShader>(kShader)) a->ApplyEffectShader(fx, 3.0f);
    Stagger(a, p.at, 0.5f);  // the ground breaks beside him: he stands where he is
}

void Strike(Tentacle& t) {
    t.hit = true;
    auto ptr = t.target.get();
    RE::Actor* a = ptr.get();
    if (!May(a)) return;
    const bool rival = Rival(a);
    const float now = Health(a), most = MaxHealth(a);
    float harm = rival ? most * kRivalShare : std::max(most * kShare, kLeast);
    // Our own story decides about a rival, and the game (or mercy.cpp) about those who can't simply die.
    if (rival || a->IsEssential() || a->IsProtected()) harm = std::min(harm, now - std::max(1.0f, most * kLeft));
    auto r = t.ref.get();
    const auto from = r ? r->GetPosition() : Player()->GetPosition();
    Burst(a);
    Sound(kHitSound, a);
    // The game's own damage, by the player's hand: the kill, the loot and our death sink go the usual way.
    if (harm > 0) a->DoDamage(harm, Player(), true);
    const bool dead = a->IsDead() || Health(a) <= 0;
    spdlog::info("tendrils: {} struck for {:.0f} of {:.0f}{}{}", people::Describe(a).gameName, std::max(harm, 0.0f), now, rival ? " (a rival)" : "", dead ? ", dead" : "");
    if (dead) return;
    auto* process = a->GetActorRuntimeData().currentProcess;
    if (process && !rival && !a->IsOnMount() && a->HasKeywordString("ActorTypeNPC")) process->KnockExplosion(a, from, 2.0f);
    else Stagger(a, from, 1.0f);
}

void Step() {
    const auto real = Clock::now();
    const double passed = std::chrono::duration<double>(real - std::exchange(g_last, real)).count();
    auto* ui = RE::UI::GetSingleton();
    if (!Player() || !ui || ui->GameIsPaused() || ui->IsMenuOpen(RE::LoadingMenu::MENU_NAME)) return;
    g_now += std::min(passed, 0.2);
    for (auto& t : g_live) {
        if (g_now < t.start) continue;
        if (!t.out) BreakOut(t);
        auto r = t.ref.get();
        if (r && t.struck < 0)
            if (auto* node = r->Get3D()) {
                node->SetCollisionLayer(RE::COL_LAYER::kNonCollidable);  // it goes through everyone
                if (r->NotifyAnimationGraph(kStrike)) t.struck = g_now;
            }
        if (t.struck < 0 && g_now - t.start > kNo3D) {
            t.struck = g_now - kHitAt;
            spdlog::warn("tendrils: the tentacle didn't move");
        }
        if (!t.hit && t.struck >= 0 && g_now - t.struck >= kHitAt) Strike(t);
        if (t.struck >= 0 && g_now - t.struck >= kGoneAt) Remove(t.ref);
    }
    std::erase_if(g_live, [](const Tentacle& t) { return t.out && t.hit && !t.ref.get(); });
    if (g_live.empty()) g_run = 0;
}

// Twenty times a second while it lasts: the ticker's half seconds are too coarse for a blow.
void Pulse() {
    static int count = 0;
    const int mine = ++count;
    g_run = mine;
    g_last = Clock::now();
    std::thread([mine] {
        while (g_run == mine) {
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
            if (g_queued.exchange(true)) continue;
            auto* tasks = SKSE::GetTaskInterface();
            if (!tasks) {
                g_queued = false;
                return;
            }
            tasks->AddTask([mine] {
                g_queued = false;
                if (g_run == mine) Step();
            });
        }
    }).detach();
}

const char* Words() {
    static constexpr const char* kWords[]{
        "Hermaeus Mora is watching. You may go on.",
        "\"So many of them, my champion. I will take three.\"",
        "\"Do not thank me. I was curious how they would end.\"",
        "\"This page was written long ago. Watch it turn.\"",
        "\"They knew nothing worth keeping. Go on.\"",
    };
    static std::mt19937 rng{ std::random_device{}() };
    static std::size_t last = std::size(kWords);
    std::size_t i = last == std::size(kWords) ? 0 : std::uniform_int_distribution<std::size_t>(0, std::size(kWords) - 1)(rng);
    if (i == last) i = (i + 1) % std::size(kWords);
    return kWords[last = i];
}

// Nothing else has the player's hands or eyes just now.
bool Open() {
    auto* ui = RE::UI::GetSingleton();
    auto* cam = RE::PlayerCamera::GetSingleton();
    return ui && !ui->GameIsPaused() && !ui->IsMenuOpen(RE::DialogueMenu::MENU_NAME) && !ui->IsMenuOpen(RE::LoadingMenu::MENU_NAME) && cam && !cam->IsInFreeCameraMode() &&
           !Player()->IsDead() && !Player()->IsInKillMove() && Player()->AsActorState()->GetLifeState() == RE::ACTOR_LIFE_STATE::kAlive && !street::Brawling();
}

}  // namespace

void Tick() {
    auto& s = S();
    if (!s.sim || !s.worldReady || !Player()) return;
    for (const auto id : std::exchange(g_undo, {}))
        if (auto* r = RE::TESForm::LookupByID<RE::TESObjectREFR>(id); r && !r->IsDeleted()) {
            r->Disable();
            r->SetDelete(true);
        }
    if (!g_live.empty()) return;
    if (!Player()->IsInCombat()) {
        g_since.reset();
        return;
    }
    static int pass = 0;
    if (++pass % 2 || !Open() || !s.sim->moraReady()) return;  // once a second

    const Field f = Look();
    if (f.foes < kFoes || f.targets.empty()) {
        g_since.reset();
        return;
    }
    const auto now = Clock::now();
    if (!g_since) g_since = now;
    if (f.seen < kMost && std::chrono::duration<double>(now - *g_since).count() < kPatience) return;
    if (f.seen < 1) return;  // he would miss it: it can wait until he looks at one of them
    if (!Form<RE::TESObjectACTI>(kTentacle)) return;

    g_since.reset();
    s.sim->moraUsed();
    for (auto* a : f.targets) {
        if (static_cast<int>(g_live.size()) >= kMost) break;
        g_live.push_back({ .target = a->GetHandle(), .start = g_now + kApart * static_cast<double>(g_live.size()) });
    }
    spdlog::info("tendrils: {} enemies, {} taken ({} in view)", f.foes, g_live.size(), f.seen);
    ui::Notice(Words(), gb::Notice::Normal);
    Pulse();
}

void Reset() {  // a new game or a load: what stood there is in the save, and listed there
    g_run = 0;
    g_live.clear();
    g_since.reset();
}

void Save(SKSE::SerializationInterface* s) {
    std::vector<std::uint32_t> things = g_undo;
    for (auto& t : g_live)
        if (auto r = t.ref.get()) things.push_back(r->GetFormID());
    if (things.empty() || !s->OpenRecord(kRecord, 1)) return;
    const auto n = static_cast<std::uint32_t>(things.size());
    s->WriteRecordData(&n, sizeof(n));
    for (const std::uint32_t id : things) s->WriteRecordData(&id, sizeof(id));
}

bool Load(SKSE::SerializationInterface* s, std::uint32_t type, std::uint32_t version, std::uint32_t) {
    if (type != kRecord) return false;
    std::uint32_t n = 0;
    if (version != 1 || !s->ReadRecordData(&n, sizeof(n))) return true;
    for (std::uint32_t i = 0; i < n && i < 32; ++i) {
        std::uint32_t id = 0;
        if (!s->ReadRecordData(&id, sizeof(id))) break;
        if ((id >> 24) == 0xFF) g_undo.push_back(id);  // made in the game: it keeps its ID across saves
    }
    return true;
}

void Revert() {
    Reset();
    g_undo.clear();
}

}  // namespace grudge::tendrils
