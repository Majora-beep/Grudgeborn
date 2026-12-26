// The meeting: a nemesis comes for the player (docs/DESIGN.md "The meeting").
//
//   * Out of combat: a camera shot. Time slows, black bars close in, the edges darken, a deep note sounds and the camera
//     goes to him (his face, from low down, the whole of him, or over his shoulder at the player), his title card and his
//     line ("You burned me. I still smell it when I sleep."), then back, and the fight is the player's. Once per encounter.
//   * Already fighting: a big rival gets a glimpse of about a second, now and then; everyone else takes neither camera nor
//     controls: his title card comes in small at the top, with his line as a shout across the field.
//   * In the fight: a line when he is first badly hurt, when he is beaten down, and his last words.
//
// The camera is the game's own free camera (PlayerCamera::ToggleFreeCameraMode), moved every frame from a hook on
// FreeCameraState::Update, and given back as it was. The bars, the dark, the card and the lines are painted by the HUD
// view (Magelight UI); without it the card and lines go to the game's notifications and there are no bars.
// Settings: Grudgeborn.ini [Intro].
#include "state.h"

#include "plugin_forms.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <fstream>
#include <map>
#include <numbers>
#include <optional>
#include <random>
#include <string_view>

namespace grudge::intro {
namespace {

using Clock = std::chrono::steady_clock;

enum class Look { Face, Low, Wide, Behind, Count };
constexpr std::string_view kLooks[]{ "face", "low", "wide", "behind" };

struct Settings {
    bool enabled = true;          // bEnabled: 0 = only the plain title card, as before
    bool cinematic = true;        // bCinematic: the camera shot out of combat
    bool fightLines = true;       // bFightLines: hurt / beaten / last words
    float timeScale = 0.3f;       // fTimeScale: how slow the world runs during the shot (Slow Time is 0.3-ish)
    float approach = 0.9f;        // fApproachSeconds (real time)
    float hold = 2.8f;            // fHoldSeconds
    float back = 0.6f;            // fReturnSeconds
    float distance = 150.0f;      // fCameraDistance: units in front of his face
    float side = 0.35f;           // fCameraSide: sideways, as a share of the distance (a three-quarter view)
    float height = -12.0f;        // fCameraHeight: below his eyes (a slightly low, heroic angle)
    float maxRange = 3500.0f;     // fMaxDistance: farther than this, no shot (the card still shows)
    float cooldown = 30.0f;       // fCooldownSeconds between two shots
    int look = -1;                // sShot: -1 = auto, else always this Look (when there is room for it)
    bool cut = false;             // sMove: "cut" = through black instead of gliding
    float edge = 0.6f;            // fEdgeDarkness: how dark the edges of the picture go, 0..1
    bool sound = true;            // bSound: the deep note as he comes
    float volume = 0.8f;          // fSoundVolume
    bool fightShot = true;        // bFightShot: the glimpse of a big rival in the middle of a fight
    float fightSeconds = 1.0f;    // fFightSeconds: all of it, there and back
    float fightCooldown = 300.0f; // fFightCooldownSeconds between two glimpses
    float fightHealth = 0.4f;     // fFightMinHealth: none with less of his health left than this
    bool swapRotation = false;    // bSwapRotation / bInvertPitch: the free camera's angle order, if a runtime differs
    bool invertPitch = false;
} g_set;

std::string Trim(std::string v) {
    const auto a = v.find_first_not_of(" \t\r\n");
    const auto b = v.find_last_not_of(" \t\r\n");
    return a == std::string::npos ? std::string{} : v.substr(a, b - a + 1);
}

// ---- the shot -------------------------------------------------------------------------------------------

// Where the camera stands for the hold, measured from him. In front: from the way he faces; behind: from the player.
struct Place {
    Look look = Look::Face;
    float ang = 0;   // to one side, radians
    float dist = 0;  // level distance
    float up = 0;    // over his eyes (negative: under)
    float aim = 1;   // where it looks, as a share of his eye height
};

struct Shot {
    bool on = false, quick = false, cut = false, black = false, leaving = false, haveFrom = false;
    RE::ActorHandle actor;
    Clock::time_point began, lastFrame{};
    float t = 0;                         // seconds shown: a pause doesn't count
    float approach = 0, hold = 0, back = 0;
    float leftAt = 0, leftW = 1;         // the way back: when it began, and how far in the camera was
    Place place;
    float eye = 120;                     // how high his eyes are, taken once: a bobbing head must not shake the picture
    RE::NiPoint3 ground;                 // where he stands, smoothed
    float base = 0;                      // the way the place is measured from, smoothed
    float room = 1;                      // how much of the distance is free of walls, smoothed
    RE::NiPoint3 foe;                    // Behind: the player, whom it looks at past him
    RE::NiPoint3 from, at;               // where the camera was, and is
    float yawFrom = 0, pitchFrom = 0, yaw = 0, pitch = 0;
    std::uint32_t locked = 0, stored = 0;  // the controls taken, to give back
    float timeWas = 1, timeReads = 1;
    float health = 0;
    bool savingWasOff = false;
    std::atomic_bool hit{ false }, endQueued{ false };
} g_shot;

Clock::time_point g_lastShot{}, g_lastQuick{}, g_strayUntil{};
std::map<std::uint32_t, Clock::time_point> g_quickOf;  // person -> his last glimpse
int g_lastLook = -1;
constexpr float kDark = 0.22f, kDarkQuick = 0.1f;      // seconds to black
constexpr float kQuickAgain = 900.0f;                  // the same rival: seconds before another glimpse
constexpr float kQuickNear = 180.0f, kQuickFar = 1500.0f;
constexpr float kPi = std::numbers::pi_v<float>;

// The lines he still has to say in this fight.
struct Fighter {
    RE::ActorHandle actor;
    std::string name, hurt, yield, last;
    bool saidHurt = false, saidYield = false;
};
std::vector<Fighter> g_fighters;

constexpr std::uint32_t kLocked = static_cast<std::uint32_t>(RE::UserEvents::USER_EVENT_FLAG::kMovement) |
                                  static_cast<std::uint32_t>(RE::UserEvents::USER_EVENT_FLAG::kLooking) |
                                  static_cast<std::uint32_t>(RE::UserEvents::USER_EVENT_FLAG::kActivate) |
                                  static_cast<std::uint32_t>(RE::UserEvents::USER_EVENT_FLAG::kPOVSwitch) |
                                  static_cast<std::uint32_t>(RE::UserEvents::USER_EVENT_FLAG::kFighting) |
                                  static_cast<std::uint32_t>(RE::UserEvents::USER_EVENT_FLAG::kSneaking) |
                                  static_cast<std::uint32_t>(RE::UserEvents::USER_EVENT_FLAG::kJumping) |
                                  static_cast<std::uint32_t>(RE::UserEvents::USER_EVENT_FLAG::kWheelZoom) |
                                  static_cast<std::uint32_t>(RE::UserEvents::USER_EVENT_FLAG::kVATS);
// With any of these gone already, a scene or another mod has the controls: no shot.
constexpr std::uint32_t kNeeded = static_cast<std::uint32_t>(RE::UserEvents::USER_EVENT_FLAG::kMovement) |
                                  static_cast<std::uint32_t>(RE::UserEvents::USER_EVENT_FLAG::kLooking) |
                                  static_cast<std::uint32_t>(RE::UserEvents::USER_EVENT_FLAG::kFighting);

float Seconds(Clock::time_point since) { return std::chrono::duration<float>(Clock::now() - since).count(); }
bool Within(Clock::time_point last, float seconds) { return last != Clock::time_point{} && Seconds(last) < seconds; }
float Ease(float t) {
    t = std::clamp(t, 0.0f, 1.0f);
    return t * t * (3 - 2 * t);
}
float Turn(float from, float to) { return std::remainder(to - from, 2.0f * kPi); }  // the short way round
RE::NiPoint3 Lerp(const RE::NiPoint3& a, const RE::NiPoint3& b, float t) { return a + (b - a) * t; }
std::mt19937& Dice() {
    static std::mt19937 rng{ std::random_device{}() };
    return rng;
}

float EyeHeight(RE::Actor* a) {
    float h = a->GetLookingAtLocation().z - a->GetPositionZ();
    if (h <= 10.0f) h = a->GetHeight() * 0.92f;
    return std::clamp(h, 40.0f, 400.0f);
}

RE::NiPoint3 Up(const RE::NiPoint3& p, float z) { return p + RE::NiPoint3{ 0, 0, z }; }

RE::NiPoint3 CameraAt(const Place& p, const RE::NiPoint3& ground, float base, float eye, float room) {
    const float yaw = base + p.ang;
    const RE::NiPoint3 head = Up(ground, eye);
    return head + RE::NiPoint3{ std::sin(yaw) * p.dist, std::cos(yaw) * p.dist, p.up } * room;
}

// How much of the way from his head to there is free of walls and ground, 0..1 (a little short of what it meets). Measured
// with his own collision group, so his body is not in the way of it.
float FreeWay(RE::Actor* a, const RE::NiPoint3& head, const RE::NiPoint3& to) {
    auto* cell = a->GetParentCell();
    auto* world = cell ? cell->GetbhkWorld() : nullptr;
    const float len = head.GetDistance(to);
    if (!world || len < 1.0f) return 1.0f;
    RE::bhkPickData pick;
    const float k = RE::bhkWorld::GetWorldScale();
    pick.rayInput.from = head * k;
    pick.rayInput.to = to * k;
    RE::CFilter filter;
    a->GetCollisionFilterInfo(filter);
    filter.filter = (filter.filter & ~0x7Fu) | static_cast<std::uint32_t>(RE::COL_LAYER::kLOS);
    pick.rayInput.filterInfo = filter;
    RE::BSReadLockGuard lock(world->worldLock);
    world->PickObject(pick);
    if (!pick.rayOutput.HasHit()) return 1.0f;
    return std::clamp(pick.rayOutput.hitFraction - 20.0f / len, 0.0f, 1.0f);
}

Place MakePlace(Look look, float eye) {
    const float k = std::clamp(eye / 120.0f, 0.7f, 3.0f);  // giants from farther off
    const float d = g_set.distance * std::sqrt(1.0f + g_set.side * g_set.side) * k, ang = std::atan(g_set.side);
    switch (look) {
    case Look::Low: return { look, ang * 0.7f, d * 0.9f, -0.6f * eye, 0.93f };
    case Look::Wide: return { look, ang * 1.3f, d * 2.2f, -0.35f * eye, 0.55f };
    case Look::Behind: return { look, 0.38f, d * 0.85f, 14.0f * k, 1.0f };
    default: return { Look::Face, ang, d, g_set.height * k, 1.0f };
    }
}

// Which shot suits him, best first: his temper weights them, chance settles it, and never the same one twice running.
std::vector<Look> LooksFor(const std::string& temper, bool behind) {
    // face, low, wide, behind
    static const std::map<std::string, std::array<float, 4>, std::less<>> kByTemper{
        { "Hothead", { 4, 2, 1, 1 } }, { "Proud", { 1, 5, 2, 1 } },  { "Cold", { 2, 1, 1, 4 } },   { "Coward", { 2, 0.5f, 4, 2 } },
        { "Greedy", { 4, 1, 2, 2 } },  { "Loyal", { 3, 2, 3, 1 } }, { "Drifter", { 2, 1, 4, 3 } },
    };
    std::array<float, 4> w{ 2, 2, 2, 2 };
    if (const auto it = kByTemper.find(temper); it != kByTemper.end()) w = it->second;
    if (!behind) w[static_cast<int>(Look::Behind)] = 0;
    const int last = g_lastLook;
    std::vector<Look> out;
    if (g_set.look >= 0) {
        if (g_set.look != static_cast<int>(Look::Behind) || behind) out.push_back(static_cast<Look>(g_set.look));
        w[static_cast<std::size_t>(g_set.look)] = 0;
    } else if (last >= 0) {
        w[static_cast<std::size_t>(last)] = 0;
    }
    for (float total; (total = w[0] + w[1] + w[2] + w[3]) > 0;) {
        float roll = std::uniform_real_distribution<float>(0.0f, total)(Dice());
        std::size_t i = 0;
        while (i < 3 && (w[i] <= 0 || roll >= w[i])) roll -= w[i++];
        if (w[i] <= 0) break;
        out.push_back(static_cast<Look>(i));
        w[i] = 0;
    }
    if (g_set.look < 0 && last >= 0 && (last != static_cast<int>(Look::Behind) || behind)) out.push_back(static_cast<Look>(last));  // better than none
    return out;
}

struct Picked {
    Place place;
    float eye, base, room;
};

// A place with room for the camera: clear of walls, and not in the player's own back.
std::optional<Picked> Choose(RE::Actor* a, RE::PlayerCharacter* player, const std::string& temper, bool thirdPerson) {
    const RE::NiPoint3 ground = a->GetPosition(), foe = player->GetPosition();
    const float eye = EyeHeight(a), apart = std::hypot(foe.x - ground.x, foe.y - ground.y);
    const float facing = a->GetAngleZ(), away = std::atan2(ground.x - foe.x, ground.y - foe.y);
    // In first person the player has no body to show; far off he is a speck, near by he is hidden behind him.
    const bool behind = thirdPerson && apart > 220.0f && apart < 1400.0f;
    std::optional<Picked> tight;
    for (const Look look : LooksFor(temper, behind)) {
        const bool back = look == Look::Behind;
        const float base = back ? away : facing;
        for (const float side : { 1.0f, -1.0f, 2.2f, -2.2f }) {
            Place p = MakePlace(look, eye);
            p.ang *= side;
            const RE::NiPoint3 at = CameraAt(p, ground, base, eye, 1.0f);
            if (std::hypot(at.x - foe.x, at.y - foe.y) < 80.0f) continue;
            const float room = FreeWay(a, Up(ground, eye), at);
            if (room >= 0.75f) return Picked{ p, eye, base, room };
            if (!back && room * p.dist >= 75.0f && (!tight || room * p.dist > tight->room * tight->place.dist)) tight = Picked{ p, eye, base, room };
        }
    }
    return tight;  // a narrow place: pulled in as far as it must; nothing: no shot at all
}

// The first thing that means the shot can't go on; nullptr = nothing.
const char* Broken() {
    auto* player = RE::PlayerCharacter::GetSingleton();
    auto* cam = RE::PlayerCamera::GetSingleton();
    auto* ui = RE::UI::GetSingleton();
    if (!player || !cam || !ui) return "no player";
    if (!cam->IsInFreeCameraMode()) return "the camera was taken";
    if (player->IsDead() || player->AsActorState()->IsBleedingOut()) return "the player is down";
    if (player->IsInKillMove()) return "a killing blow";
    if (ui->IsMenuOpen(RE::LoadingMenu::MENU_NAME) || ui->IsMenuOpen(RE::MainMenu::MENU_NAME)) return "another place";
    if (ui->IsMenuOpen(RE::DialogueMenu::MENU_NAME)) return "a conversation";
    auto a = g_shot.actor.get();
    if (!a || a->IsDisabled() || !a->Is3DLoaded()) return "he is gone";
    if (a->IsDead() || a->IsInKillMove()) return "he is dead";
    return nullptr;
}

void Paint(bool on) { ui::ShotFrame(on, on && !g_shot.quick, on ? g_set.edge : 0.0f, on && g_shot.black, g_shot.quick ? kDarkQuick : kDark); }

void Dark(bool on) {
    if (g_shot.black == on) return;
    g_shot.black = on;
    Paint(true);
}

// Gives everything back: the camera, the time, the controls, saving. Main thread; harmless when no shot runs.
void EndShot() {
    if (!g_shot.on) return;
    g_shot.on = false;
    if (auto* cam = RE::PlayerCamera::GetSingleton(); cam && cam->IsInFreeCameraMode()) cam->ToggleFreeCameraMode(false);
    // Only what is still ours: a slow-time power that set in or ran out meanwhile has set its own.
    if (auto* timer = RE::BSTimer::GetSingleton(); timer && std::abs(RE::BSTimer::QGlobalTimeMultiplierTarget() - g_shot.timeReads) < 0.005f)
        timer->SetGlobalTimeMultiplier(g_shot.timeWas, true);
    if (auto* cm = RE::ControlMap::GetSingleton()) {
        std::uint32_t now = 0, stored = 0;
        cm->GetControlsState(now, stored);
        if (stored != g_shot.stored) stored |= g_shot.locked;  // stored during the shot: without what we had taken
        cm->SetControlsState(now | g_shot.locked, stored);
    }
    if (auto* player = RE::PlayerCharacter::GetSingleton(); player && !g_shot.savingWasOff)
        player->GetGameStatsData().byCharGenFlag.reset(RE::PlayerCharacter::ByCharGenFlag::kDisableSaving);
    defeat::Guard(false);
    g_shot.black = false;
    Paint(false);
    spdlog::info("intro: shot over after {:.2f}s", g_shot.t);
    g_shot.actor.reset();
}

void QueueEnd(const char* why) {
    if (g_shot.endQueued.exchange(true)) return;
    if (why) spdlog::info("intro: shot broken off: {}", why);
    SKSE::GetTaskInterface()->AddTask(EndShot);
}

// Back to the player, from wherever the camera is by now.
void Leave(float w) {
    if (g_shot.leaving) return;
    g_shot.leaving = true;
    g_shot.leftAt = g_shot.t;
    g_shot.leftW = w;
}

// Every frame while the free camera is up. Only touches it while one of our shots runs.
struct FreeCamHook {
    static void Update(RE::FreeCameraState* self, RE::BSTSmartPointer<RE::TESCameraState>& next) {
        update(self, next);
        if (skyshot::Frame(self)) return;
        if (g_shot.on) Frame(self);
    }

    static void Frame(RE::FreeCameraState* self) {
        auto& s = g_shot;
        const auto now = Clock::now();
        const float dt = std::min(std::chrono::duration<float>(now - s.lastFrame).count(), 0.1f);
        s.lastFrame = now;
        if (!s.haveFrom) {
            s.from = s.at = self->translation;
            s.yaw = s.yawFrom;
            s.pitch = s.pitchFrom;
            s.haveFrom = true;
        }
        const auto stay = [&] {
            self->translation = s.at;
            AimFreeCam(self, s.pitch, s.yaw);
        };
        if (s.endQueued) return stay();
        if (const char* why = Broken()) {
            stay();
            return QueueEnd(why);
        }
        if (RE::UI::GetSingleton()->GameIsPaused()) return stay();
        s.t += dt;
        auto a = s.actor.get();
        auto* player = RE::PlayerCharacter::GetSingleton();

        // Where he is now, followed softly.
        const auto soft = [dt](float tau) { return 1.0f - std::exp(-dt / tau); };
        const RE::NiPoint3 pos = a->GetPosition();
        s.ground = pos.GetDistance(s.ground) > 400.0f ? pos : Lerp(s.ground, pos, soft(0.15f));
        if (s.place.look != Look::Behind) s.base += std::clamp(Turn(s.base, a->GetAngleZ()) * soft(0.9f), -dt, dt);  // he turns: at most a radian a second
        const RE::NiPoint3 head = Up(s.ground, s.eye);
        const float free = FreeWay(a.get(), head, CameraAt(s.place, s.ground, s.base, s.eye, 1.0f));
        s.room += (free - s.room) * soft(free < s.room ? 0.06f : 0.7f);

        // How far in the camera is, 0..1.
        const float dark = s.quick ? kDarkQuick : kDark;
        float w = s.cut ? (s.t < dark ? 0.0f : 1.0f) : Ease(s.t / s.approach);
        // A blow: a glimpse stops there, a shot turns back at once.
        const bool struck = s.hit.exchange(false) || player->AsActorValueOwner()->GetActorValue(RE::ActorValue::kHealth) < s.health - 1.0f;
        if (struck && s.quick) {
            stay();
            return QueueEnd("the player was hit");
        }
        if (struck || s.t >= s.approach + s.hold) Leave(w);
        bool over = false;
        if (s.leaving) {
            const float out = s.t - s.leftAt;
            w = s.cut ? s.leftW : s.leftW * (1.0f - Ease(out / s.back));
            over = out >= (s.cut ? dark : s.back);
            if (over) w = 0.0f;
        }
        if (s.cut) Dark(s.t < dark + 0.05f || s.leaving);

        const float slow = 1.0f - 0.07f * std::clamp((s.t - s.approach) / std::max(s.hold, 0.1f), 0.0f, 1.0f);  // still creeping closer while it holds
        const RE::NiPoint3 hold = CameraAt(s.place, s.ground, s.base, s.eye, s.room * slow);
        const RE::NiPoint3 look = s.place.look == Look::Behind ? s.foe : Up(s.ground, s.eye * s.place.aim);
        const RE::NiPoint3 d = look - hold;
        const float yaw = std::atan2(d.x, d.y), pitch = std::atan2(-d.z, std::sqrt(d.x * d.x + d.y * d.y));  // positive looks down, as an actor's angle X
        s.at = Lerp(s.from, hold, w);
        s.yaw = s.yawFrom + Turn(s.yawFrom, yaw) * w;
        s.pitch = s.pitchFrom + (pitch - s.pitchFrom) * w;
        stay();
        if (over) QueueEnd(nullptr);
    }
    static inline REL::Relocation<decltype(Update)> update;
    static inline bool installed = false;

    static void Install() {
        REL::Relocation<std::uintptr_t> vtbl{ RE::VTABLE_FreeCameraState[0] };
        update = vtbl.write_vfunc(0x3, Update);
        installed = true;
        spdlog::info("intro: FreeCameraState::Update hooked");
    }
};

// Any blow at the player while a shot runs, also one that does no harm (he is shielded then).
struct HitSink : RE::BSTEventSink<RE::TESHitEvent> {
    RE::BSEventNotifyControl ProcessEvent(const RE::TESHitEvent* e, RE::BSTEventSource<RE::TESHitEvent>*) override {
        if (g_shot.on && e && e->target && e->target->IsPlayerRef() && e->cause && !e->cause->IsPlayerRef()) g_shot.hit = true;
        return RE::BSEventNotifyControl::kContinue;
    }
};

float HealthShare(RE::Actor* a) {
    auto* av = a->AsActorValueOwner();
    const float max = av->GetPermanentActorValue(RE::ActorValue::kHealth);
    return max > 0 ? av->GetActorValue(RE::ActorValue::kHealth) / max : 1.0f;
}

// quick: the glimpse in a fight.
bool CanShoot(RE::Actor* a, const gb::ui::TitleCard& card, bool quick) {
    auto* player = RE::PlayerCharacter::GetSingleton();
    auto* cam = RE::PlayerCamera::GetSingleton();
    auto* ui = RE::UI::GetSingleton();
    auto* cm = RE::ControlMap::GetSingleton();
    if (!g_set.cinematic || !FreeCamHook::installed || !player || !cam || !cam->cameraRoot || !ui || !cm || g_shot.on) return false;
    if (player->IsDead() || player->AsActorState()->IsBleedingOut() || player->IsInKillMove() || player->IsOnMount() || player->IsInMidair()) return false;
    if (a->IsDead() || a->IsInKillMove() || !a->Is3DLoaded() || cam->IsInFreeCameraMode()) return false;
    if (ui->GameIsPaused() || ui->IsMenuOpen(RE::DialogueMenu::MENU_NAME)) return false;
    std::uint32_t controls = 0, stored = 0;
    cm->GetControlsState(controls, stored);
    if ((controls & kNeeded) != kNeeded) return false;
    if (RE::BSTimer::QGlobalTimeMultiplierTarget() < 0.95f) return false;  // time is slowed already: not ours to touch
    const float apart = a->GetPosition().GetDistance(player->GetPosition());
    if (!quick) return !player->IsInCombat() && !Within(g_lastShot, g_set.cooldown) && apart <= g_set.maxRange;
    if (!g_set.fightShot || !card.rival || !player->IsInCombat() || apart < kQuickNear || apart > kQuickFar) return false;
    if (HealthShare(player) < g_set.fightHealth || Within(g_lastQuick, g_set.fightCooldown) || Within(g_lastShot, g_set.cooldown)) return false;
    const auto his = g_quickOf.find(card.person);
    return his == g_quickOf.end() || !Within(his->second, kQuickAgain);
}

// The deep note as he comes: our own record (Sound/FX/Grudgeborn/GB_NemesisIntro.wav), else the game's quest sting.
void Sound(float volume) {
    if (!g_set.sound) return;
    auto* dh = RE::TESDataHandler::GetSingleton();
    auto* record = dh ? dh->LookupForm<RE::BGSSoundDescriptorForm>(forms::GB_NemesisIntroSD, forms::kPlugin) : nullptr;
    auto* audio = RE::BSAudioManager::GetSingleton();
    RE::BSSoundHandle handle;
    if (record && audio && audio->GetSoundHandle(handle, record) && handle.IsValid()) {
        handle.SetVolume(volume);
        handle.Play();
        return;
    }
    spdlog::warn("intro: its own sound can't be played");
    RE::PlaySound("UIQuestNew");
}

bool StartShot(RE::Actor* a, const gb::ui::TitleCard& card, bool quick) {
    auto* player = RE::PlayerCharacter::GetSingleton();
    auto* cam = RE::PlayerCamera::GetSingleton();
    auto* cm = RE::ControlMap::GetSingleton();
    const auto picked = Choose(a, player, card.temper, cam->IsInThirdPerson());
    if (!picked) {
        spdlog::info("intro: no room for the camera around {}", card.display);
        return false;
    }
    const auto& m = cam->cameraRoot->world.rotate;  // its forward (y) axis in the world
    const float yaw = std::atan2(m.entry[0][1], m.entry[1][1]), pitch = std::asin(std::clamp(-m.entry[2][1], -1.0f, 1.0f));
    cam->ToggleFreeCameraMode(false);
    if (!cam->IsInFreeCameraMode()) {
        spdlog::warn("intro: the free camera didn't come up");
        g_strayUntil = Clock::now() + std::chrono::seconds(3);  // should it come late, Tick puts it away
        return false;
    }
    auto& s = g_shot;
    s.quick = quick;
    s.cut = g_set.cut && ui::CanPaint();  // without the page there is no black to cut through
    s.black = s.leaving = s.haveFrom = false;
    s.actor = a->GetHandle();
    s.began = s.lastFrame = Clock::now();
    s.t = 0;
    const bool cold = card.temper == "Cold";  // he takes his time, and makes no noise about it
    s.approach = quick ? g_set.fightSeconds * 0.25f : s.cut ? kDark * 2 : g_set.approach * (cold ? 1.6f : 1.0f);
    s.back = quick ? g_set.fightSeconds * 0.2f : g_set.back;
    s.hold = quick ? g_set.fightSeconds * 0.55f : g_set.hold;
    s.place = picked->place;
    s.eye = picked->eye;
    s.base = picked->base;
    s.room = picked->room;
    s.ground = a->GetPosition();
    s.foe = Up(player->GetPosition(), 85.0f);
    s.yawFrom = yaw;
    s.pitchFrom = pitch;
    s.health = player->AsActorValueOwner()->GetActorValue(RE::ActorValue::kHealth);
    s.hit = false;
    s.endQueued = false;
    g_lastLook = static_cast<int>(s.place.look);
    if (quick) g_lastQuick = g_quickOf[card.person] = s.began;
    else g_lastShot = s.began;

    std::uint32_t controls = 0;
    cm->GetControlsState(controls, s.stored);
    s.locked = controls & kLocked;
    cm->SetControlsState(controls & ~kLocked, s.stored);
    s.timeWas = RE::BSTimer::QGlobalTimeMultiplierTarget();
    if (auto* timer = RE::BSTimer::GetSingleton()) timer->SetGlobalTimeMultiplier(quick ? g_set.timeScale * 0.5f : g_set.timeScale, true);
    s.timeReads = RE::BSTimer::QGlobalTimeMultiplierTarget();
    // No save in the middle of it, and nothing harms him while his hands are tied.
    using Gen = RE::PlayerCharacter::ByCharGenFlag;
    auto& flags = player->GetGameStatsData().byCharGenFlag;
    s.savingWasOff = flags.any(Gen::kDisableSaving);
    flags.set(Gen::kDisableSaving);
    defeat::Guard(true);
    s.black = s.cut;
    s.on = true;
    Paint(true);
    Sound(g_set.volume * (cold ? 0.6f : 1.0f));
    spdlog::info("intro: {} on {} ({}, {:.0f} units, {:.0f}% free)", quick ? "a glimpse" : "camera shot", card.display,
                 kLooks[static_cast<int>(s.place.look)], s.place.dist, s.room * 100.0f);
    return true;
}

void Remember(RE::Actor* a, const gb::ui::TitleCard& card) {
    if (!g_set.fightLines) return;
    auto& s = S();
    const std::uint32_t ref = a->GetFormID();
    std::erase_if(g_fighters, [&](const Fighter& f) { return f.actor.get().get() == a || !f.actor.get(); });
    g_fighters.push_back({ a->GetHandle(), card.display, s.sim->taunt(ref, gb::TauntMoment::Hurt), s.sim->taunt(ref, gb::TauntMoment::Yield),
                           s.sim->taunt(ref, gb::TauntMoment::LastWords) });
}

}  // namespace

void LoadSettings() {
    std::ifstream in("Data/SKSE/Plugins/Grudgeborn/Grudgeborn.ini");
    std::string line, section;
    while (in && std::getline(in, line)) {
        line = Trim(line.substr(0, line.find_first_of(";#")));
        if (line.empty()) continue;
        if (line.front() == '[') {
            section = Trim(line.substr(1, line.find(']') - 1));
            continue;
        }
        const auto eq = line.find('=');
        if (eq == std::string::npos || section != "Intro") continue;
        const std::string key = Trim(line.substr(0, eq)), v = Trim(line.substr(eq + 1));
        try {
            if (key == "bEnabled") g_set.enabled = std::stoi(v) != 0;
            else if (key == "bCinematic") g_set.cinematic = std::stoi(v) != 0;
            else if (key == "bFightLines") g_set.fightLines = std::stoi(v) != 0;
            else if (key == "fTimeScale") g_set.timeScale = std::clamp(std::stof(v), 0.05f, 1.0f);
            else if (key == "fApproachSeconds") g_set.approach = std::clamp(std::stof(v), 0.2f, 3.0f);
            else if (key == "fHoldSeconds") g_set.hold = std::clamp(std::stof(v), 0.5f, 8.0f);
            else if (key == "fReturnSeconds") g_set.back = std::clamp(std::stof(v), 0.2f, 3.0f);
            else if (key == "fCameraDistance") g_set.distance = std::clamp(std::stof(v), 60.0f, 600.0f);
            else if (key == "fCameraSide") g_set.side = std::clamp(std::stof(v), -1.0f, 1.0f);
            else if (key == "fCameraHeight") g_set.height = std::clamp(std::stof(v), -100.0f, 100.0f);
            else if (key == "fMaxDistance") g_set.maxRange = std::clamp(std::stof(v), 500.0f, 8000.0f);
            else if (key == "fCooldownSeconds") g_set.cooldown = std::clamp(std::stof(v), 0.0f, 600.0f);
            else if (key == "sShot") {
                const auto at = std::ranges::find(kLooks, v);
                g_set.look = at == std::end(kLooks) ? -1 : static_cast<int>(at - std::begin(kLooks));
                if (g_set.look < 0 && v != "auto") spdlog::warn("intro: sShot={} is none of auto, face, low, wide, behind", v);
            } else if (key == "sMove") g_set.cut = v == "cut";
            else if (key == "fEdgeDarkness") g_set.edge = std::clamp(std::stof(v), 0.0f, 1.0f);
            else if (key == "bSound") g_set.sound = std::stoi(v) != 0;
            else if (key == "fSoundVolume") g_set.volume = std::clamp(std::stof(v), 0.0f, 1.0f);
            else if (key == "bFightShot") g_set.fightShot = std::stoi(v) != 0;
            else if (key == "fFightSeconds") g_set.fightSeconds = std::clamp(std::stof(v), 0.6f, 2.0f);
            else if (key == "fFightCooldownSeconds") g_set.fightCooldown = std::clamp(std::stof(v), 0.0f, 3600.0f);
            else if (key == "fFightMinHealth") g_set.fightHealth = std::clamp(std::stof(v), 0.0f, 1.0f);
            else if (key == "bSwapRotation") g_set.swapRotation = std::stoi(v) != 0;
            else if (key == "bInvertPitch") g_set.invertPitch = std::stoi(v) != 0;
        } catch (const std::exception&) {
            spdlog::warn("intro: bad value for {}: {}", key, v);
        }
    }
    spdlog::info("intro: {}, camera shot {} ({}x time, {}+{}+{}s, {} units, {}, {}), glimpses in a fight {}, sound {}, fight lines {}", g_set.enabled ? "on" : "off",
                 g_set.cinematic, g_set.timeScale, g_set.approach, g_set.hold, g_set.back, g_set.distance, g_set.look < 0 ? std::string_view("auto") : kLooks[g_set.look],
                 g_set.cut ? "cut" : "glide", g_set.fightShot, g_set.sound, g_set.fightLines);
}

void Install() {
    FreeCamHook::Install();  // also the sky after a defeat (skyshot.cpp)
    static HitSink hits;
    if (auto* events = RE::ScriptEventSourceHolder::GetSingleton()) events->AddEventSink<RE::TESHitEvent>(&hits);
}

bool FreeCamReady() { return FreeCamHook::installed; }

void AimFreeCam(RE::FreeCameraState* cam, float pitch, float yaw) {
    if (g_set.invertPitch) pitch = -pitch;
    if (g_set.swapRotation) cam->rotation = { yaw, pitch };
    else cam->rotation = { pitch, yaw };
}

bool Begin(RE::Actor* a, const gb::ui::TitleCard& card) {
    if (!g_set.enabled || !a) return false;
    Remember(a, card);
    const bool fighting = RE::PlayerCharacter::GetSingleton()->IsInCombat();
    if (CanShoot(a, card, false) && StartShot(a, card, false)) {
        ui::ShowTitleCard(card, ui::TitleStyle::Cinematic, g_shot.approach + g_shot.hold);
        if (!card.taunt.empty()) voice::Line(a, card.display, card.taunt, true);
        return true;
    }
    const bool glimpse = CanShoot(a, card, true) && StartShot(a, card, true);
    if (!glimpse) spdlog::info("intro: {} joins a fight (or no shot now)", card.display);
    ui::ShowTitleCard(card, ui::TitleStyle::Compact);
    const std::string& line = fighting ? card.join : card.taunt;
    if (!line.empty()) voice::Line(a, card.display, line, false);
    if (!glimpse) RE::PlaySound("UIQuestNew");
    return true;
}

void End() { EndShot(); }

bool Filming() { return g_shot.on; }

void Tick() {
    // A watchdog: the frame hook ends the shot; if it can't (no frames, a menu took over), it ends here.
    if (g_shot.on) {
        auto* ui = RE::UI::GetSingleton();
        const char* why = Broken();
        if (ui && ui->GameIsPaused()) g_shot.lastFrame = Clock::now();
        else if (!why && Seconds(g_shot.lastFrame) > 1.5f) why = "the camera stands still";
        if (why) {
            spdlog::info("intro: shot broken off: {}", why);
            EndShot();
        }
    } else if (g_strayUntil != Clock::time_point{}) {  // asked for, and it came up after we had given up on it
        if (auto* cam = RE::PlayerCamera::GetSingleton(); cam && cam->IsInFreeCameraMode() && !skyshot::Running()) {
            cam->ToggleFreeCameraMode(false);
            g_strayUntil = {};
        } else if (Clock::now() > g_strayUntil) {
            g_strayUntil = {};
        }
    }
    if (g_fighters.empty()) return;
    std::erase_if(g_fighters, [](Fighter& f) {
        auto a = f.actor.get();
        if (!a) return true;
        if (a->IsDead()) {
            if (!f.last.empty()) ui::Say(f.name, f.last, false);  // the dead can't speak: text
            return true;
        }
        auto* av = a->AsActorValueOwner();
        const float hp = av->GetActorValue(RE::ActorValue::kHealth), max = av->GetPermanentActorValue(RE::ActorValue::kHealth);
        if (!f.saidYield && a->AsActorState()->IsBleedingOut()) {
            f.saidYield = f.saidHurt = true;
            if (!f.yield.empty()) voice::Line(a.get(), f.name, f.yield, false);
        } else if (!f.saidHurt && max > 0 && hp / max < 0.34f) {
            f.saidHurt = true;
            if (!f.hurt.empty()) voice::Line(a.get(), f.name, f.hurt, false);
        }
        return false;
    });
}

void Reset() {
    EndShot();
    g_fighters.clear();
    g_lastShot = g_lastQuick = g_strayUntil = {};
    g_quickOf.clear();
}

}  // namespace grudge::intro
