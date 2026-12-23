// The hours he lay there, seen (docs/DESIGN.md "Where he wakes"): out of doors after a defeat the camera rises from him to
// the sky, the sky runs through the hours, and it comes back down to him. The idea is the OoT bridge's Sun's Song.
//
// The clock is the game's own: its timescale is raised for a few seconds, so sun, moons, stars and weather move as they
// always do, and put back after. The camera is the game's free camera, moved from intro.cpp's hook on
// FreeCameraState::Update. No saving and no menus meanwhile: a save would keep the raced timescale.
// Whatever goes wrong (a fight, the camera not coming up, no frames), End() passes the hours left at once.
#include "state.h"

#include <numbers>

namespace grudge::skyshot {
namespace {

using Clock = std::chrono::steady_clock;

constexpr float kUp = 1.6f, kDown = 1.6f;          // seconds
constexpr float kLift = 560.0f;                    // units the camera rises (8 m)
constexpr float kPitch = -70.0f * std::numbers::pi_v<float> / 180.0f;  // up at the sky (an actor's angle X: negative = up)
constexpr float kLapseCap = 12.0f;                 // seconds: then the rest at once

struct Shot {
    bool on = false, over = false, haveFrom = false;
    float hours = 0, lapse = 5;        // game hours to pass, over this many seconds
    float t = 0;                       // seconds shown (frames only: a pause doesn't count)
    float downAt = -1;                 // when the way back began
    float startHours = 0;              // GetHoursPassed at the start
    float scaleWas = -1;               // the timescale to give back, < 0 = not raised
    RE::NiPoint3 from;
    float yawFrom = 0, pitchFrom = 0, yawTo = 0;
    std::uint32_t controls = 0, stored = 0;
    bool savingWasOff = false;
    Clock::time_point lastFrame{};
} g;

float Ease(float t) {
    t = std::clamp(t, 0.0f, 1.0f);
    return t * t * (3 - 2 * t);
}

float Passed() {
    auto* cal = RE::Calendar::GetSingleton();
    return cal ? cal->GetHoursPassed() - g.startHours : g.hours;
}

void Scale(float v) {
    auto* cal = RE::Calendar::GetSingleton();
    if (!cal || !cal->timeScale) return;
    if (g.scaleWas < 0) g.scaleWas = cal->timeScale->value;
    cal->timeScale->value = v;
}

void ScaleBack() {
    auto* cal = RE::Calendar::GetSingleton();
    if (g.scaleWas >= 0 && cal && cal->timeScale) cal->timeScale->value = g.scaleWas;
    g.scaleWas = -1;
}

// Toward the sun, if the sky has one; else where he was looking.
float SkyYaw(float yaw) {
    auto* sky = RE::Sky::GetSingleton();
    auto* cam = RE::PlayerCamera::GetSingleton();
    if (!sky || !sky->sun || !sky->sun->sunBaseNode || !cam || !cam->cameraRoot) return yaw;
    const auto d = sky->sun->sunBaseNode->world.translate - cam->cameraRoot->world.translate;
    return std::hypot(d.x, d.y) < 1.0f ? yaw : std::atan2(d.x, d.y);
}

}  // namespace

bool Begin(float hours) {
    auto* player = RE::PlayerCharacter::GetSingleton();
    auto* cam = RE::PlayerCamera::GetSingleton();
    auto* cal = RE::Calendar::GetSingleton();
    auto* cell = player ? player->GetParentCell() : nullptr;
    if (g.on || hours < 0.5f || !cam || !cam->cameraRoot || !cal || !cal->timeScale || !cell || !cell->IsExteriorCell()) return false;
    if (cam->IsInFreeCameraMode() || player->IsOnMount() || player->IsInCombat() || !intro::FreeCamReady()) return false;
    g = {};
    const auto& m = cam->cameraRoot->world.rotate;  // its forward (y) axis in the world
    g.yawFrom = std::atan2(m.entry[0][1], m.entry[1][1]);
    g.pitchFrom = std::asin(std::clamp(-m.entry[2][1], -1.0f, 1.0f));
    g.yawTo = SkyYaw(g.yawFrom);
    cam->ToggleFreeCameraMode(false);
    if (!cam->IsInFreeCameraMode()) {
        spdlog::warn("sky: the free camera didn't come up");
        return false;
    }
    g.on = true;
    g.hours = hours;
    g.lapse = std::clamp(2.5f + 0.3f * hours, 3.0f, 6.5f);
    g.startHours = cal->GetHoursPassed();
    g.lastFrame = Clock::now();
    if (auto* cm = RE::ControlMap::GetSingleton()) {
        using F = RE::UserEvents::USER_EVENT_FLAG;
        std::uint32_t locked = 0;
        for (const auto f : { F::kMovement, F::kLooking, F::kActivate, F::kMenu, F::kConsole, F::kPOVSwitch, F::kFighting, F::kSneaking, F::kMainFour,
                              F::kWheelZoom, F::kJumping, F::kVATS })
            locked |= static_cast<std::uint32_t>(f);
        cm->GetControlsState(g.controls, g.stored);
        cm->SetControlsState(g.controls & ~locked, g.stored);
    }
    using Gen = RE::PlayerCharacter::ByCharGenFlag;
    auto& flags = player->GetGameStatsData().byCharGenFlag;
    g.savingWasOff = flags.any(Gen::kDisableSaving);
    flags.set(Gen::kDisableSaving);
    spdlog::info("sky: {:.1f} hours over {:.1f} s", hours, g.lapse);
    return true;
}

// Every frame of the free camera (intro.cpp's hook). True = ours.
bool Frame(RE::FreeCameraState* self) {
    if (!g.on) return false;
    const auto now = Clock::now();
    const float dt = std::min(std::chrono::duration<float>(now - g.lastFrame).count(), 0.1f);
    g.lastFrame = now;
    g.t += dt;
    if (!g.haveFrom) {
        g.from = self->translation;
        g.haveFrom = true;
    }
    float w = 1.0f;  // 0 = the way it was, 1 = up on the sky
    if (g.downAt >= 0) {
        w = 1.0f - Ease((g.t - g.downAt) / kDown);
        if (g.t - g.downAt >= kDown) g.over = true;
    } else if (g.t < kUp) {
        w = Ease(g.t / kUp);
    } else {
        // The hours left over the seconds left, eased in; it stops on the hour.
        const float left = g.hours - Passed(), secs = g.t - kUp;
        if (left <= 0.01f || secs > kLapseCap) {
            ScaleBack();
            g.downAt = g.t;
        } else {
            const float rest = std::max(g.lapse - secs, 0.3f);
            Scale(std::max(left * 3600.0f / rest * std::clamp(secs / 0.6f, 0.15f, 1.0f), 20.0f));
        }
    }
    const float turn = std::remainder(g.yawTo - g.yawFrom, 2.0f * std::numbers::pi_v<float>);
    self->translation = g.from + RE::NiPoint3{ 0, 0, kLift * w };
    intro::AimFreeCam(self, g.pitchFrom + (kPitch - g.pitchFrom) * w, g.yawFrom + turn * w);
    return true;
}

float End() {
    if (!g.on) return 0;
    const float left = std::max(0.0f, g.hours - Passed());
    ScaleBack();
    if (auto* cam = RE::PlayerCamera::GetSingleton(); cam && cam->IsInFreeCameraMode()) cam->ToggleFreeCameraMode(false);
    if (auto* cm = RE::ControlMap::GetSingleton()) cm->SetControlsState(g.controls, g.stored);
    if (auto* player = RE::PlayerCharacter::GetSingleton(); player && !g.savingWasOff)
        player->GetGameStatsData().byCharGenFlag.reset(RE::PlayerCharacter::ByCharGenFlag::kDisableSaving);
    spdlog::info("sky: over after {:.1f} s, {:.2f} hours left to pass", g.t, left);
    g = {};
    return left;
}

bool Running() {
    if (!g.on) return false;
    auto* player = RE::PlayerCharacter::GetSingleton();
    auto* cam = RE::PlayerCamera::GetSingleton();
    auto* ui = RE::UI::GetSingleton();
    if (ui && ui->GameIsPaused()) return true;
    if (g.over || !cam || !cam->IsInFreeCameraMode() || !player || player->IsInCombat() || player->IsDead()) return false;
    return Clock::now() - g.lastFrame < std::chrono::seconds(3);
}

}  // namespace grudge::skyshot
