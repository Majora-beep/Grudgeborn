// The meeting: a nemesis comes for the player (docs/DESIGN.md "The meeting").
//
//   * Out of combat: a camera shot. Time slows, black bars close in, the camera glides to his face, his title card and
//     his line ("You burned me. I still smell it when I sleep."), then the camera glides back and the fight is the
//     player's. About three seconds of real time, once per encounter.
//   * Already fighting: nothing takes the camera or the controls. His title card comes in small at the top, his line as
//     a shout across the field, a horn-like sting. The fight goes on.
//   * In the fight: a line when he is first badly hurt, when he is beaten down, and his last words.
//
// The camera is the game's own free camera (PlayerCamera::ToggleFreeCameraMode), moved every frame from a hook on
// FreeCameraState::Update, and given back as it was. The bars, the card and the lines are painted by the HUD view
// (Magelight UI); without it the card and lines go to the game's notifications and there are no bars.
// Settings: Grudgeborn.ini [Intro].
#include "state.h"

#include <fstream>
#include <numbers>

namespace grudge::intro {
namespace {

using Clock = std::chrono::steady_clock;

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
    bool swapRotation = false;    // bSwapRotation / bInvertPitch: the free camera's angle order, if a runtime differs
    bool invertPitch = false;
} g_set;

std::string Trim(std::string v) {
    const auto a = v.find_first_not_of(" \t\r\n");
    const auto b = v.find_last_not_of(" \t\r\n");
    return a == std::string::npos ? std::string{} : v.substr(a, b - a + 1);
}

// ---- the shot -------------------------------------------------------------------------------------------

enum class Phase { None, In, Hold, Out };

struct Shot {
    Phase phase = Phase::None;
    RE::ActorHandle actor;
    Clock::time_point t0;
    RE::NiPoint3 from;          // where the camera was
    bool haveFrom = false;
    float yawFrom = 0, pitchFrom = 0;
    std::uint32_t controls = 0, stored = 0;  // ControlMap state to give back
    float timeWas = 1.0f;
    bool camOwned = false;
    std::atomic_bool endQueued{ false };
} g_shot;

Clock::time_point g_lastShot{};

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

float Seconds(Clock::time_point since) { return std::chrono::duration<float>(Clock::now() - since).count(); }
float Ease(float t) {
    t = std::clamp(t, 0.0f, 1.0f);
    return t * t * (3 - 2 * t);
}
RE::NiPoint3 Lerp(const RE::NiPoint3& a, const RE::NiPoint3& b, float t) { return a + (b - a) * t; }

RE::NiPoint3 HeadOf(RE::Actor* a) {
    RE::NiPoint3 p = a->GetLookingAtLocation();
    if (p.z <= a->GetPositionZ() + 10.0f) p = a->GetPosition() + RE::NiPoint3{ 0, 0, a->GetHeight() * 0.92f };
    return p;
}

// Where the camera sits for the hold: in front of him, on the player's side, a little to one side and low.
RE::NiPoint3 HoldPoint(RE::Actor* a) {
    auto* player = RE::PlayerCharacter::GetSingleton();
    const RE::NiPoint3 head = HeadOf(a);
    RE::NiPoint3 dir = player ? player->GetPosition() - a->GetPosition() : RE::NiPoint3{ 0, 1, 0 };
    dir.z = 0;
    if (dir.Length() < 1.0f) dir = { std::sin(a->GetAngleZ()), std::cos(a->GetAngleZ()), 0 };
    dir.Unitize();
    const RE::NiPoint3 side{ dir.y, -dir.x, 0 };
    return head + dir * g_set.distance + side * (g_set.distance * g_set.side) + RE::NiPoint3{ 0, 0, g_set.height };
}

void Aim(RE::FreeCameraState* cam, const RE::NiPoint3& at, const RE::NiPoint3& target) {
    const RE::NiPoint3 d = target - at;
    const float yaw = std::atan2(d.x, d.y);
    const float pitch = std::atan2(-d.z, std::sqrt(d.x * d.x + d.y * d.y));  // positive looks down, as an actor's angle X
    AimFreeCam(cam, pitch, yaw);
}

void EndShot();

// Every frame while the free camera is up. Only touches it while one of our shots runs.
struct FreeCamHook {
    static void Update(RE::FreeCameraState* self, RE::BSTSmartPointer<RE::TESCameraState>& next) {
        update(self, next);
        if (skyshot::Frame(self)) return;
        if (g_shot.phase == Phase::None || !g_shot.camOwned) return;
        auto a = g_shot.actor.get();
        if (!a) {
            if (!g_shot.endQueued.exchange(true)) SKSE::GetTaskInterface()->AddTask(EndShot);
            return;
        }
        if (!g_shot.haveFrom) {
            g_shot.from = self->translation;
            g_shot.haveFrom = true;
        }
        const RE::NiPoint3 hold = HoldPoint(a.get()), head = HeadOf(a.get());
        const float t = Seconds(g_shot.t0);
        RE::NiPoint3 at = hold;
        if (t < g_set.approach) {
            g_shot.phase = Phase::In;
            at = Lerp(g_shot.from, hold, Ease(t / g_set.approach));
        } else if (t < g_set.approach + g_set.hold) {
            g_shot.phase = Phase::Hold;
        } else if (t < g_set.approach + g_set.hold + g_set.back) {
            g_shot.phase = Phase::Out;
            at = Lerp(hold, g_shot.from, Ease((t - g_set.approach - g_set.hold) / g_set.back));
        } else {
            at = g_shot.from;
            if (!g_shot.endQueued.exchange(true)) SKSE::GetTaskInterface()->AddTask(EndShot);
        }
        self->translation = at;
        // Looking at him going in and holding; turning back toward the player's view on the way out.
        Aim(self, at, g_shot.phase == Phase::Out ? Lerp(head, RE::PlayerCharacter::GetSingleton()->GetPosition() + RE::NiPoint3{ 0, 0, 120 },
                                                         Ease((t - g_set.approach - g_set.hold) / g_set.back))
                                                  : head);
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

void EndShot() {
    if (g_shot.phase == Phase::None) return;
    if (g_shot.camOwned)
        if (auto* cam = RE::PlayerCamera::GetSingleton(); cam && cam->IsInFreeCameraMode()) cam->ToggleFreeCameraMode(false);
    if (auto* timer = RE::BSTimer::GetSingleton()) timer->SetGlobalTimeMultiplier(g_shot.timeWas, true);
    if (auto* cm = RE::ControlMap::GetSingleton()) cm->SetControlsState(g_shot.controls, g_shot.stored);
    ui::Bars(false);
    spdlog::info("intro: shot over after {:.2f}s", Seconds(g_shot.t0));
    g_shot.phase = Phase::None;
    g_shot.camOwned = false;
    g_shot.haveFrom = false;
    g_shot.endQueued = false;
    g_shot.actor.reset();
}

bool CanShoot(RE::Actor* a) {
    auto* player = RE::PlayerCharacter::GetSingleton();
    auto* cam = RE::PlayerCamera::GetSingleton();
    auto* ui = RE::UI::GetSingleton();
    if (!g_set.cinematic || !player || !cam || !ui || g_shot.phase != Phase::None) return false;
    if (player->IsInCombat() || player->IsDead() || cam->IsInFreeCameraMode() || player->IsOnMount()) return false;
    if (ui->GameIsPaused() || ui->IsMenuOpen(RE::DialogueMenu::MENU_NAME)) return false;
    if (g_lastShot != Clock::time_point{} && Seconds(g_lastShot) < g_set.cooldown) return false;
    return a->GetPosition().GetDistance(player->GetPosition()) <= g_set.maxRange;
}

void StartShot(RE::Actor* a) {
    g_shot.actor = a->GetHandle();
    g_shot.t0 = Clock::now();
    g_shot.phase = Phase::In;
    g_shot.haveFrom = false;
    g_shot.endQueued = false;
    g_lastShot = g_shot.t0;
    if (auto* cm = RE::ControlMap::GetSingleton()) {
        cm->GetControlsState(g_shot.controls, g_shot.stored);
        cm->SetControlsState(g_shot.controls & ~kLocked, g_shot.stored);
    }
    g_shot.timeWas = RE::BSTimer::QGlobalTimeMultiplierTarget();
    if (g_shot.timeWas <= 0.01f) g_shot.timeWas = 1.0f;
    if (auto* timer = RE::BSTimer::GetSingleton()) timer->SetGlobalTimeMultiplier(g_set.timeScale, true);
    if (auto* cam = RE::PlayerCamera::GetSingleton()) {
        cam->ToggleFreeCameraMode(false);
        g_shot.camOwned = cam->IsInFreeCameraMode();
    }
    if (!g_shot.camOwned) spdlog::warn("intro: the free camera didn't come up; bars and card only");
    ui::Bars(true);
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
            else if (key == "bSwapRotation") g_set.swapRotation = std::stoi(v) != 0;
            else if (key == "bInvertPitch") g_set.invertPitch = std::stoi(v) != 0;
        } catch (const std::exception&) {
            spdlog::warn("intro: bad value for {}: {}", key, v);
        }
    }
    spdlog::info("intro: {}, camera shot {} ({}x time, {}+{}+{}s, {} units), fight lines {}", g_set.enabled ? "on" : "off", g_set.cinematic,
                 g_set.timeScale, g_set.approach, g_set.hold, g_set.back, g_set.distance, g_set.fightLines);
}

void Install() {
    FreeCamHook::Install();  // also the sky after a defeat (skyshot.cpp)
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
    if (CanShoot(a)) {
        spdlog::info("intro: camera shot on {}", card.display);
        StartShot(a);
        ui::ShowTitleCard(card, ui::TitleStyle::Cinematic);
        if (!card.taunt.empty()) voice::Line(a, card.display, card.taunt, true);
        return true;
    }
    spdlog::info("intro: {} joins a fight (or no shot now)", card.display);
    ui::ShowTitleCard(card, ui::TitleStyle::Compact);
    const std::string& line = RE::PlayerCharacter::GetSingleton()->IsInCombat() ? card.join : card.taunt;
    if (!line.empty()) voice::Line(a, card.display, line, false);
    RE::PlaySound("UIQuestNew");
    return true;
}

void Tick() {
    if (g_shot.phase != Phase::None) {
        // A watchdog: the frame hook ends the shot; if it can't (the camera never came up, a menu took over), end it here.
        const float total = g_set.approach + g_set.hold + g_set.back;
        auto* ui = RE::UI::GetSingleton();
        if (Seconds(g_shot.t0) > total + (g_shot.camOwned ? 1.5f : 0.0f) || (ui && ui->IsMenuOpen(RE::DialogueMenu::MENU_NAME))) EndShot();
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
    g_lastShot = {};
}

}  // namespace grudge::intro
