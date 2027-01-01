// Grudgeborn's own UI in game (docs/DESIGN.md "The UI"). The content comes from the core (gb/ui.h); this file only
// decides when and where it is painted.
//
//   * Nothing stays on the HUD. Aiming at someone the world knows: a small nameplate over his head (rank, name and
//     level, and any grudge or debt).
//   * A styled notice when something touches the player, one every few seconds (ui::Notice; the rules are in the core,
//     gb/notices.h, and what each category looks like in data/notices.json).
//   * A nemesis leading an encounter: his title card once, when he comes into view (like the location-discovered card).
//   * Everything else in one menu, opened with the menu key (Grudgeborn.ini [UI] iMenuKey, default K).
//
// Painted by Magelight UI (HTML/CSS pages for SKSE; magelight.h) when it is installed: two views of the mod
// "Grudgeborn", Data/Magelight/Grudgeborn/hud.html (a click-through HUD view, always there) and menu.html (a fullscreen
// panel that takes UI mode while open). Without Magelight the lines and the title card fall back to the game's
// notifications and the menu opens in the game's Book Menu, so nothing is lost but the look.
//
// Threads (MagelightUI_API.h's contract): the pages' calls (JS listeners) and DOM-ready arrive on Magelight's render or
// page thread. They only copy their argument and post the work to the game thread with PostGameTask (never SKSE's
// AddTask there). Magelight's events (UI mode entered / left, a page reloaded) come as SKSE tasks on the game thread.
#include "state.h"

#include "../api/GrudgebornReaderAPI.h"

#include "magelight.h"

#include "gb/notices.h"

#include <nlohmann/json.hpp>

#include <Windows.h>
#include <Xinput.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <thread>
#include <cmath>
#include <fstream>
#include <set>
#include <utility>
#include <unordered_set>

namespace grudge::ui {
namespace {

using Clock = std::chrono::steady_clock;
constexpr const char* kOverrides = "Data/SKSE/Plugins/Grudgeborn/GrudgebornUI.json";
constexpr const char* kNoticeCatalogue = "Data/SKSE/Plugins/Grudgeborn/notices.json";
constexpr float kTitleWatchSeconds = 600;  // an encounter's nemesis who never came into view
constexpr float kTitleRange = 4200;        // units (~60 m)

gb::ui::Settings g_set;
bool g_useMagelight = true;                // [UI] bUseMagelightUI: 0 = always the game's own notifications and book

namespace ML = MAGELIGHT_API;
const ML::MagelightApi4* g_ml = nullptr;
ML::ModId g_mod = 0;
ML::ViewId g_hud = 0, g_menu = 0;
std::atomic_bool g_hudReady{ false }, g_menuReady{ false };
bool g_dead = false;       // Magelight turned its overlay off for the session (RenderDead): the fallbacks from then on
bool g_menuOpen = false;
bool g_hudShown = true;    // the HUD view is made visible
Clock::time_point g_closedAt{};  // when our page gave the game back; {} once the game was seen to go on
int g_ownReleases = 0;     // our ReleaseUIMode calls whose UIModeExited is still to come
std::atomic<bool> g_padOpen{ false };  // the menu is open: PadPoll reads the controller
std::mutex g_padFigLock;
std::string g_padFig;  // the figure slot the right stick turns and zooms ("" = none: the stick moves around the page)

std::mutex g_lineLock;          // Notice() comes from any thread
gb::NoticeCatalogue g_cat;
gb::NoticeQueue g_queue;
const Clock::time_point g_t0 = Clock::now();
double Seconds() { return std::chrono::duration<double>(Clock::now() - g_t0).count(); }

struct Watch {
    RE::ActorHandle actor;
    Clock::time_point until;
};
std::vector<Watch> g_watch;
constexpr float kFoundRange = 1400;           // units (~20 m): a nemesis the player walks up to, wherever he is
constexpr float kFoundAgainHours = 72;        // game hours before the same one is introduced again
std::unordered_map<RE::FormID, float> g_introduced;  // his last title card, in the game's hours passed

std::atomic<RE::FormID> g_aimRef{ 0 };
PortraitUrlFn g_portraitUrl = nullptr;   // SetPortraitSource
PortraitSeenFn g_portraitSeen = nullptr;
SketchFn g_sketches = nullptr;            // SetSketchSource
BeastFn g_beasts = nullptr;               // SetBeastSource
FigureSource g_fig;                       // SetFigureSource
std::map<std::string, std::pair<std::uint32_t, bool>> g_slots;  // open figure slots: person, known
std::string g_cardShown;  // the name card JSON on screen ("" = none)

bool Pages() { return g_ml && g_mod && !g_dead; }

std::string MlError() {
    const char* m = g_ml && g_mod ? g_ml->GetLastErrorMessage(g_mod) : nullptr;
    return m && *m ? std::string(" - ") + m : std::string();
}

// Work from a page's call (Magelight's render or page thread) for the game thread: boxed for PostGameTask.
void PostFromPage(std::function<void()> fn) {
    if (!g_ml) return;
    auto* box = new std::function<void()>(std::move(fn));
    const auto r = g_ml->PostGameTask(
        [](void* user) {
            std::unique_ptr<std::function<void()>> f(static_cast<std::function<void()>*>(user));
            (*f)();
        },
        box);
    if (r != ML::Result::Ok) {
        delete box;
        spdlog::warn("ui: a page call couldn't be posted to the game thread (result {})", static_cast<int>(r));
    }
}

std::string Trim(std::string v) {
    constexpr const char* kSpace = " \t\r";
    const auto a = v.find_first_not_of(kSpace);
    const auto b = v.find_last_not_of(kSpace);
    return a == std::string::npos ? std::string{} : v.substr(a, b - a + 1);
}

// ---- settings ------------------------------------------------------------------------------------

nlohmann::json SettingsJson() { return nlohmann::json::parse(gb::ui::settingsText(g_set)); }

void SaveOverrides() {
    std::ofstream out(kOverrides, std::ios::trunc);
    if (!out) {
        spdlog::warn("ui: can't write {}", kOverrides);
        return;
    }
    out << SettingsJson().dump(2);
}

void ApplySettingsJson(const nlohmann::json& j) { gb::ui::applySettings(g_set, j.dump()); }

// ---- where things can be painted ---------------------------------------------------------------------

// The world is on screen: no menu, no dialogue, no loading screen.
bool WorldOnScreen() {
    auto* ui = RE::UI::GetSingleton();
    if (!ui || g_menuOpen || ui->GameIsPaused()) return false;
    return !ui->IsMenuOpen(RE::DialogueMenu::MENU_NAME) && !ui->IsMenuOpen(RE::LoadingMenu::MENU_NAME) && !ui->IsMenuOpen(RE::MainMenu::MENU_NAME) &&
           !ui->IsMenuOpen(RE::Console::MENU_NAME);
}

// window[fn](arg) in the page. Any thread (Magelight queues it for the page; a call before DOM ready waits for it).
void Call(ML::ViewId view, const char* fn, const std::string& arg) {
    if (Pages() && view && g_ml->IsViewValid(view)) g_ml->InteropCall(view, fn, arg.c_str());
}

Clock::time_point g_remarkUntil{};  // a remark is up: the HUD view stays shown over the conversation until then
bool g_blackHeld = false;  // HoldBlack: the HUD view stays up over anything but a menu that pauses
std::string g_hudTheme;  // the theme the HUD page was last told (the menu reads its own from the settings)

void SyncHudVisibility() {
    if (!Pages() || !g_hud) return;
    if (g_hudReady && g_hudTheme != g_set.theme) {  // once the page is up, and again whenever the player picks another
        g_hudTheme = g_set.theme;
        Call(g_hud, "gbTheme", nlohmann::json(g_set.theme).dump());
    }
    auto* menus = RE::UI::GetSingleton();
    const bool talking = menus && (menus->IsMenuOpen(RE::DialogueMenu::MENU_NAME) || menus->IsMenuOpen(RE::BarterMenu::MENU_NAME));
    const bool quit = menus && menus->IsMenuOpen(RE::MainMenu::MENU_NAME);  // left for the title screen in the middle of it
    const bool want = WorldOnScreen() || (g_blackHeld && !g_menuOpen && !quit) || (talking && !g_menuOpen && Clock::now() < g_remarkUntil);
    if (want == g_hudShown) return;
    g_hudShown = want;
    g_ml->ShowView(g_hud, want);
}

// ---- lines ------------------------------------------------------------------------------------------

// Styled in the HUD view; without Magelight (or with a menu up) in the game's own notifications.
void ShowLine(const gb::NoticeShown& n, bool styled) {
    if (styled && Pages() && g_hudReady) {
        Call(g_hud, "gbNotice", gb::ui::noticeJson(n, g_set));
        return;
    }
    std::string text = n.msg.text;
    if (const auto more = n.moreText(); !more.empty()) text += " (" + more + ")";
    RE::SendHUDMessage::ShowHUDMessage(text.c_str());
}

bool InCombat() {
    auto* player = RE::PlayerCharacter::GetSingleton();
    return player && player->IsInCombat();
}

// The reputation gauge: what moved it, as soon as the world is on screen, fight or not; nothing waits too long to be told.
// Several at once go to the page one after the other, which adds them up.
std::vector<gb::NoticeMsg> g_repWaiting;  // under g_lineLock

void PumpRep() {
    if (!WorldOnScreen()) return;
    std::vector<gb::NoticeMsg> out;
    {
        std::scoped_lock lock(g_lineLock);
        out.swap(g_repWaiting);
    }
    for (const auto& m : out)
        if (Pages() && g_hudReady) Call(g_hud, "gbRep", gb::ui::repJson(m, g_set));
        else RE::SendHUDMessage::ShowHUDMessage((m.title + ": " + m.text).c_str());
    if (!out.empty()) spdlog::info("ui: reputation shown, {} change(s), now {:.0f}", out.size(), out.back().rep->to);
}

void PumpLines() {
    const gb::NoticeContext ctx{ .world = WorldOnScreen(), .combat = InCombat() };
    std::optional<gb::NoticeShown> next;
    {
        std::scoped_lock lock(g_lineLock);
        next = g_queue.next(g_set, ctx, Seconds());
    }
    if (next) ShowLine(*next, true);
}

// The game date for the history: "17 Last Seed, 20:00".
std::string GameStamp() {
    static constexpr const char* kMonths[] = { "Morning Star", "Sun's Dawn", "First Seed", "Rain's Hand", "Second Seed", "Midyear",
                                               "Sun's Height", "Last Seed", "Hearthfire", "Frostfall", "Sun's Dusk", "Evening Star" };
    auto* cal = RE::Calendar::GetSingleton();
    if (!cal || !cal->gameDay || !cal->gameMonth || !cal->gameHour) return {};
    const auto month = std::clamp(static_cast<int>(cal->gameMonth->value), 0, 11);
    const auto hour = static_cast<int>(cal->gameHour->value);
    const auto minute = static_cast<int>((cal->gameHour->value - static_cast<float>(hour)) * 60.0f);
    return std::format("{} {}, {:02}:{:02}", static_cast<int>(cal->gameDay->value), kMonths[month], hour, minute);
}

void SendNotices() {
    if (!g_menuOpen) return;
    std::string j;
    {
        std::scoped_lock lock(g_lineLock);
        j = gb::ui::noticesJson(g_queue, g_cat, g_set);
    }
    Call(g_menu, "gbNotices", j);
}

// ---- the name card -------------------------------------------------------------------------------------

// Who the player aims at: SKSE's crosshair event, or else the game's crosshair pick, which selection mods (Better
// Third Person Selection) may fill without the event naming an actor.
RE::FormID AimedActor() {
    if (const RE::FormID ref = g_aimRef) return ref;
    auto* pick = RE::CrosshairPickData::GetSingleton();
    if (!pick) return 0;
    for (const auto& h : { pick->targetActor, pick->target })
        if (const auto r = h.get(); r && r->Is(RE::FormType::ActorCharacter)) {
            static bool told = false;
            if (!std::exchange(told, true)) spdlog::info("ui: the name card follows the game's crosshair pick (no crosshair event named an actor)");
            return r->GetFormID();
        }
    return 0;
}

// Where the card sits: over the head of the one it names, like an MMO nameplate (user, 2026-12-19, after Simple MMO
// Nameplates: a little above the head, the role over the name, the level beside it). The 0.5 s tick is far too slow
// for a turning camera, so the spot is followed every frame from the player's Update (main thread) and the page is
// told only when it moved by about a pixel. The page shows the card only once it has a spot (gbCardAt).
std::atomic<RE::FormID> g_cardRef{ 0 };  // the one the card names (0 = no card)
bool g_cardPlaced = false;               // the page has a spot for the current card
float g_cardX = -1.0f, g_cardY = -1.0f;  // that spot (0..1 of the screen, y down)

// The point the card's foot sits on: a little over the top of the head (the head bone is mid-skull).
bool CardAnchor(RE::Actor* a, RE::NiPoint3& at) {
    const float scale = std::clamp(a->GetScale(), 0.3f, 3.0f);
    if (auto* root = a->Get3D())
        if (auto* head = root->GetObjectByName("NPC Head [Head]")) {
            at = head->world.translate;
            at.z += 24.0f * scale;
            return true;
        }
    at = a->GetPosition();  // creatures without the human head bone
    at.z += std::clamp(a->GetHeight(), 30.0f, 1500.0f) + 12.0f * scale;
    return a->Is3DLoaded();
}

void PlaceCard() {
    const RE::FormID ref = g_cardRef;
    if (!ref || !Pages() || !g_hudReady) return;
    auto* a = RE::TESForm::LookupByID<RE::Actor>(ref);
    auto* cam = RE::Main::WorldRootCamera();
    RE::NiPoint3 at;
    float x = 0, y = 0, z = 0;
    const bool on = a && cam && CardAnchor(a, at) && cam->WorldPtToScreenPt3(at, x, y, z, 1e-5f) && z > 0.0f && x > -0.05f && x < 1.05f &&
                    y > -0.05f && y < 1.1f;
    if (!on) {
        if (g_cardPlaced) Call(g_hud, "gbCardAt", "");
        g_cardPlaced = false;
        return;
    }
    y = 1.0f - y;  // the projection's y runs up
    if (g_cardPlaced && std::abs(x - g_cardX) < 0.0005f && std::abs(y - g_cardY) < 0.0008f) return;
    g_cardPlaced = true;
    g_cardX = x;
    g_cardY = y;
    Call(g_hud, "gbCardAt", std::format("[{:.4f},{:.4f}]", x, y));
}

struct CardFollow {
    static inline REL::Relocation<void(RE::PlayerCharacter*, float)> update;
    static void Update(RE::PlayerCharacter* self, float dt) {
        update(self, dt);
        PlaceCard();
        mercy::Frame();
    }
    static void Install() {
        REL::Relocation<std::uintptr_t> vtbl{ RE::VTABLE_PlayerCharacter[0] };
        update = vtbl.write_vfunc(0xAD, Update);
        spdlog::info("ui: the name card follows its actor's head (PlayerCharacter::Update hooked)");
    }
};

void RefreshCard() {
    std::string json;
    const RE::FormID ref = AimedActor();
    if (Pages() && g_hudReady && g_set.showsNameCard() && WorldOnScreen() && ref && S().worldReady && S().sim) {
        auto* a = RE::TESForm::LookupByID<RE::Actor>(ref);
        if (a && !a->IsDead() && !a->IsPlayerRef())
            if (auto card = S().sim->nameCard(ref)) json = gb::ui::cardJson(*card);
    }
    const RE::FormID shownRef = json.empty() ? 0 : ref;
    if (json == g_cardShown && shownRef == g_cardRef) return;
    if (shownRef != g_cardRef) {  // someone else (or no one): the page waits for the new spot
        g_cardRef = shownRef;
        g_cardPlaced = false;
        Call(g_hud, "gbCardAt", "");
    }
    g_cardShown = json;
    Call(g_hud, "gbNameCard", json);
    PlaceCard();
}

class CrosshairSink final : public RE::BSTEventSink<SKSE::CrosshairRefEvent> {
public:
    RE::BSEventNotifyControl ProcessEvent(const SKSE::CrosshairRefEvent* e, RE::BSTEventSource<SKSE::CrosshairRefEvent>*) override {
        RE::FormID id = 0;
        if (e && e->crosshairRef && e->crosshairRef->Is(RE::FormType::ActorCharacter)) id = e->crosshairRef->GetFormID();
        if (g_aimRef.exchange(id) != id)
            if (auto* tasks = SKSE::GetTaskInterface()) tasks->AddTask(RefreshCard);
        return RE::BSEventNotifyControl::kContinue;
    }
};

// ---- the title card --------------------------------------------------------------------------------------

void ShowTitle(RE::FormID ref) {
    if (!S().sim || !g_set.showsTitleCard()) return;
    auto card = S().sim->titleCard(ref);
    if (!card) return;
    spdlog::info("ui: title card {} ({})", card->display, card->subtitle);
    if (auto* cal = RE::Calendar::GetSingleton()) g_introduced[ref] = cal->GetHoursPassed();
    if (auto* a = RE::TESForm::LookupByID<RE::Actor>(ref); a && intro::Begin(a, *card)) return;
    if (Pages() && g_hudReady) {
        Call(g_hud, "gbTitle", gb::ui::cardJson(*card));
        return;
    }
    RE::SendHUDMessage::ShowHUDMessage(std::format("{} - {}", card->display, card->subtitle).c_str());
    RE::SendHUDMessage::ShowHUDMessage(card->line.c_str());
}

// A nemesis the player comes upon himself (his camp, his town): introduced like one who came for him.
void LookForNemeses() {
    static Clock::time_point last{};
    const auto now = Clock::now();
    if (now - last < std::chrono::seconds(1)) return;
    last = now;
    auto* player = RE::PlayerCharacter::GetSingleton();
    auto* lists = RE::ProcessLists::GetSingleton();
    auto* cal = RE::Calendar::GetSingleton();
    if (!S().sim || !S().worldReady || !player || !lists || !cal || !WorldOnScreen() || !g_set.showsTitleCard() || defeat::Staging()) return;
    const float hours = cal->GetHoursPassed();
    for (auto& h : lists->highActorHandles) {
        auto ptr = h.get();
        RE::Actor* a = ptr.get();
        if (!a || a == player || a->IsDead() || a->IsDisabled() || !a->Is3DLoaded() || a->GetPosition().GetDistance(player->GetPosition()) > kFoundRange) continue;
        if (const auto it = g_introduced.find(a->GetFormID()); it != g_introduced.end() && hours >= it->second && hours - it->second < kFoundAgainHours) continue;
        if (std::ranges::any_of(g_watch, [&](const Watch& w) { return w.actor == a->GetHandle(); })) continue;
        if (people::OnPlayerSide(a) || !S().sim->titleCard(a->GetFormID())) continue;
        spdlog::info("ui: a nemesis found where he is: {:08X}", a->GetFormID());
        g_watch.push_back({ a->GetHandle(), now + std::chrono::seconds(20) });
    }
}

void PumpTitles() {
    LookForNemeses();
    if (g_watch.empty()) return;
    auto* player = RE::PlayerCharacter::GetSingleton();
    const auto now = Clock::now();
    std::erase_if(g_watch, [&](const Watch& w) {
        auto a = w.actor.get();
        if (!a || a->IsDead() || now > w.until) return true;
        if (!player || !WorldOnScreen() || !a->Is3DLoaded() || a->GetPosition().GetDistance(player->GetPosition()) > kTitleRange) return false;
        bool unused = false;
        if (!player->HasLineOfSight(a.get(), unused)) return false;
        ShowTitle(a->GetFormID());
        return true;  // once per encounter
    });
}

// ---- the menu ---------------------------------------------------------------------------------------------

void CloseMenu();
void OpenMenu(bool pad, const std::string& paperJson = {});

// ---- figures (the character lineup and the person page) ------------------------------------------------------------

bool HasFigures() { return g_fig.open || g_fig.still; }
bool FigureSlot(const std::string& s) { return s == "person" || s == "card0" || s == "card1" || s == "card2" || s == "card3" || s == "you" || s == "follower"; }  // "you": the Reputation page

// His stored full figure, or word that there is none (the page then shows his name only).
// why: what kept him from being drawn live (Phantasm's reason, or "unplaced"). Most of those pass (Phantasm: "open it
// again to retry"), so the page asks again while it shows him; before 0.1.6 his picture stood in until the page was left.
std::unordered_set<std::string> g_liveSlots;  // the slots whose live view the page shows now

nlohmann::json StillJson(const std::string& slot, std::uint32_t person, const FigureStill& f) {
    return { { "slot", slot }, { "person", person }, { "state", "still" }, { "url", f.url }, { "width", f.width }, { "height", f.height },
             { "top", f.top }, { "bottom", f.bottom }, { "left", f.left }, { "right", f.right }, { "turns", f.turns }, { "silhouette", f.silhouette } };
}

void SendStill(const std::string& slot, const std::string& why) {
    const auto it = g_slots.find(slot);
    if (it == g_slots.end()) return;
    g_liveSlots.erase(slot);
    nlohmann::json j{ { "slot", slot }, { "person", it->second.first }, { "state", "none" } };
    if (g_fig.still && !(why == "coming" && S().sim && S().sim->personFallen(it->second.first)))
        if (const auto f = g_fig.still(it->second.first, it->second.second); f && !f->url.empty())
            j = StillJson(slot, it->second.first, *f);
    j["why"] = why;
    static std::map<std::string, std::string> logged;  // the page asks again every few seconds: a line only for news
    if (const auto what = std::format("{} {}", it->second.first, why); logged[slot] != what) {
        logged[slot] = what;
        spdlog::info("ui: figure {} of {:#x} is not drawn live ({}): {}", slot, it->second.first, why, j["state"].get<std::string>());
    }
    Call(g_menu, "gbFigureState", j.dump(-1, ' ', false, nlohmann::json::error_handler_t::replace));
}

// The menu's data, with what only the game knows of the followers: "followersLive": { "<figure>": { level, race... } }.
std::string MenuJson() {
    auto& sim = *S().sim;
    std::string out = gb::ui::menuJson(sim, g_set);
    nlohmann::json live = nlohmann::json::object();
    for (const auto& f : sim.followerRows()) {
        auto* a = RE::TESForm::LookupByID<RE::Actor>(sim.gameRefOf(f.figure));
        if (!a) continue;
        nlohmann::json j{ { "level", a->GetLevel() }, { "dead", a->IsDead() } };
        if (const auto* race = a->GetRace()) j["race"] = race->GetFullName() ? race->GetFullName() : "";
        if (const auto* base = a->GetActorBase(); base && base->npcClass) j["class"] = base->npcClass->GetFullName() ? base->npcClass->GetFullName() : "";
        if (auto* av = a->AsActorValueOwner(); av && a->Is3DLoaded()) {
            j["health"] = std::lround(std::max(0.0f, av->GetActorValue(RE::ActorValue::kHealth)));
            j["healthMax"] = std::lround(av->GetPermanentActorValue(RE::ActorValue::kHealth));
        }
        if (const auto* held = a->GetEquippedObject(false)) j["weapon"] = held->GetName();
        live[std::to_string(f.figure)] = std::move(j);
    }
    if (out.ends_with('}')) {
        out.pop_back();
        out += ",\"game\":" + config::PageJson();
        if (!live.empty()) out += ",\"followersLive\":" + live.dump(-1, ' ', false, nlohmann::json::error_handler_t::replace);
        out += '}';
    }
    return out;
}

// ---- a mod that shows papers its own way ------------------------------------------------------------------------------

std::atomic<std::int64_t> g_readingUntil{ 0 };  // GetTickCount64

// ---- questions (Ask) ------------------------------------------------------------------------------------------------

std::mutex g_askLock;
struct Asked { Prompt p; bool plain = false; };   // plain: our page could not show it, so the game's box does
std::deque<Asked> g_asks;                         // waiting for the world to be on screen
std::atomic_int g_asksWaiting{ 0 };
std::optional<Prompt> g_ask;                      // on our page now

class PlainAnswer final : public RE::IMessageBoxCallback {
public:
    explicit PlainAnswer(std::function<void(int)> then) : then_(std::move(then)) {}
    void Run(std::uint8_t button) override {
        if (auto* tasks = SKSE::GetTaskInterface(); tasks && then_) tasks->AddTask([then = then_, button] { then(button); });
    }

private:
    std::function<void(int)> then_;
};

void AskPlain(Prompt p) {
    std::string body = p.text;
    if (!p.sub.empty()) body = p.sub + ".\n\n" + body;
    if (!p.facts.empty()) body += "\n";
    for (const auto& [k, v] : p.facts) body += std::format("\n{}: {}", k, v);
    if (!p.note.empty()) body += "\n\n" + p.note;
    auto* box = RE::UIMessageDataFactory::Create<RE::MessageBoxData>();
    if (!box) {
        spdlog::warn("ui: no message box for a question; left unanswered");
        return;
    }
    if (!p.rows.empty()) {  // the rows go first, as buttons of their own; one that is not to be had is left out
        std::vector<std::string> all;
        std::vector<int> means;
        for (std::size_t i = 0; i < p.rows.size() && all.size() < 8; ++i)
            if (const auto& r = p.rows[i]; !r.off) all.push_back(std::format("{}{}{} ({})", r.group, r.group.empty() ? "" : ", ", r.text, r.right)), means.push_back(Prompt::kRow + static_cast<int>(i));
        for (std::size_t i = 0; i < p.buttons.size(); ++i) all.push_back(p.buttons[i]), means.push_back(static_cast<int>(i));
        p.buttons = std::move(all);
        p.then = [then = std::move(p.then), means](int b) { if (then) then(b >= 0 && b < static_cast<int>(means.size()) ? means[static_cast<std::size_t>(b)] : b); };
    }
    box->bodyText = RE::BSString(body.c_str());
    for (const auto& b : p.buttons) box->buttonText.push_back(RE::BSString(b.c_str()));
    box->callback = RE::BSTSmartPointer<RE::IMessageBoxCallback>(new PlainAnswer(std::move(p.then)));
    box->isCancellable = p.cancel == kLeave;
    box->cancelButtonIndex = -1;
    box->warningType = 25;
    box->menuDepth = 4;
    RE::MessageBoxMenu::QueueMessage(box);
}

std::string AskJson(const Prompt& p, bool pad) {
    nlohmann::json j{ { "title", p.title }, { "sub", p.sub }, { "text", p.text }, { "note", p.note }, { "name", p.person ? p.name : std::string{} },
                      { "buttons", p.buttons }, { "cancel", p.cancel }, { "theme", g_set.theme }, { "pad", pad }, { "facts", nlohmann::json::array() } };
    for (const auto& [k, v] : p.facts) j["facts"].push_back({ k, v });
    for (const auto& r : p.rows) j["rows"].push_back({ { "group", r.group }, { "text", r.text }, { "sub", r.sub }, { "right", r.right }, { "off", r.off } });
    j["focus"] = p.focus;
    j["face"] = p.person && g_portraitUrl ? g_portraitUrl(p.person, true) : std::string{};  // he stands before him: no silhouette
    return j.dump(-1, ' ', false, nlohmann::json::error_handler_t::replace);
}

bool PadInUse() {
    auto* dev = RE::BSInputDeviceManager::GetSingleton();
    return dev && dev->IsGamepadEnabled();
}

void PumpAsks() {
    if (!g_asksWaiting || g_ask || g_menuOpen || Reading()) return;
    auto* menus = RE::UI::GetSingleton();
    if (!WorldOnScreen() || (menus && (menus->IsMenuOpen(RE::MessageBoxMenu::MENU_NAME) || menus->IsItemMenuOpen()))) return;
    Asked a;
    {
        std::scoped_lock lock(g_askLock);
        if (g_asks.empty()) return;
        a = std::move(g_asks.front());
        g_asks.pop_front();
        g_asksWaiting = static_cast<int>(g_asks.size());
    }
    if (a.plain || !Pages() || !g_menu || !g_menuReady) return AskPlain(std::move(a.p));
    g_ask = std::move(a.p);
    g_menuOpen = true;
    g_padOpen = true;
    SyncHudVisibility();
    Call(g_menu, "gbAsk", AskJson(*g_ask, PadInUse()));
    g_ml->ShowView(g_menu, true);
    if (const auto r = g_ml->RequestUIMode(g_menu, ML::kUIModeFlagPause); r != ML::Result::Ok) {
        spdlog::warn("ui: a question can't take UI mode (result {}{}); the game's box instead", static_cast<int>(r), MlError());
        CloseMenu();
    }
}

void JsAnswer(const std::string& arg) {
    if (!g_ask) return;
    const int b = std::atoi(arg.c_str());
    auto then = std::move(g_ask->then);
    spdlog::info("ui: \"{}\" answered: {}", g_ask->title.empty() ? g_ask->text.substr(0, 60) : g_ask->title,
                 b >= 0 && b < static_cast<int>(g_ask->buttons.size()) ? g_ask->buttons[static_cast<std::size_t>(b)] : std::string("left"));
    g_ask.reset();
    CloseMenu();
    if (then) SKSE::GetTaskInterface()->AddTask([then = std::move(then), b] { then(b); });  // the page is gone by then: it may open a menu, or ask again
}

// The menu key or Start with a question up: Back, if it can be left.
void LeaveMenu() {
    if (!g_ask) return CloseMenu();
    if (g_ask->cancel >= 0) JsAnswer(std::to_string(g_ask->cancel));
}

void CloseFigures() {
    if (g_fig.close)
        for (const auto& [slot, who] : g_slots) g_fig.close(slot);
    g_slots.clear();
}

// The menu's opening state, sent again when Magelight reloads the page while it is open (ViewReloaded).
void SendMenuState() {
    if (!S().sim) return;
    CloseFigures();  // a reloaded page has no slots: it asks again
    Call(g_menu, "gbFigures", HasFigures() ? "1" : "0");
    Call(g_menu, "gbOpen", MenuJson());
    SendNotices();
}

// pad: opened from the gamepad (holding Start), so the page starts with the pad's button names. paperJson: a
// broadsheet (ShowBroadsheet), shown alone before the view is.
void OpenMenu(bool pad, const std::string& paperJson) {
    auto& s = S();
    if (!s.worldReady || !s.sim || g_menuOpen || g_asksWaiting) return;
    if (!Pages() || !g_menu || !g_menuReady) {
        news::OpenBook(gb::ui::menuBook(*s.sim).str(gb::BookText::Format::Skyrim));
        return;
    }
    g_menuOpen = true;
    g_padOpen = true;
    SyncHudVisibility();
    if (g_fig.show) g_fig.show(true);
    Call(g_menu, "gbInput", nlohmann::json{ { "pad", pad } }.dump());
    SendMenuState();
    if (!paperJson.empty()) Call(g_menu, "gbPaper", paperJson);
    // UI mode: the view is shown and gets the cursor and the keyboard (the pad: PadPoll); the game pauses.
    g_ml->ShowView(g_menu, true);
    if (const auto r = g_ml->RequestUIMode(g_menu, ML::kUIModeFlagPause); r != ML::Result::Ok) {
        spdlog::warn("ui: the menu can't take UI mode (result {}{}); not opened", static_cast<int>(r), MlError());
        CloseMenu();
        return;
    }
    spdlog::info("ui: menu opened");
}

void ShowPaper(const std::string& pageJson, const std::string& bookText) {
    auto& s = S();
    if (!s.worldReady || !s.sim) return;
    if (!g_menuOpen && OfferToReader(bookText, false)) return;  // (from the open menu it stays a page: its notices are answered there)
    if (pageJson.empty() || !Pages() || !g_menu || !g_menuReady) {
        news::OpenBook(bookText);
        return;
    }
    if (g_menuOpen) {  // read from the open menu: over whatever it shows
        Call(g_menu, "gbPaper", pageJson);
        return;
    }
    OpenMenu(false, pageJson);
    if (!g_menuOpen) news::OpenBook(bookText);  // the menu couldn't take UI mode
}

void CloseMenu() {
    if (!g_menuOpen) return;
    g_menuOpen = false;
    g_padOpen = false;
    CloseFigures();  // every way out comes here (B, Esc, Tab, the menu key, Start, UI mode ended): open views must stop drawing
    if (g_fig.show) g_fig.show(false);
    if (Pages() && g_menu) {
        g_ml->CancelUIModeRequest(g_mod);  // an entry not run yet (before the release: a release would forget it)
        if (g_ml->GetUIModeOwner() == g_mod && g_ml->ReleaseUIMode(g_mod) == ML::Result::Ok) ++g_ownReleases;
        g_ml->ShowView(g_menu, false);  // a release doesn't hide
    }
    g_closedAt = Clock::now();
    SyncHudVisibility();
    if (g_ask) {  // taken from the screen without an answer (another mod's page, Magelight stopped): the game's box asks it
        std::scoped_lock lock(g_askLock);
        g_asks.push_front({ std::move(*g_ask), true });
        g_ask.reset();
        g_asksWaiting = static_cast<int>(g_asks.size());
    }
}

// Our page is gone, and the game still stands still: which menus hold it, for the log, and our hold on it given back again if
// Magelight still has us down for it. (A player's game stopped for good on "Finish it", 2026-12-31.)
void CheckPause() {
    auto* menus = RE::UI::GetSingleton();
    if (g_closedAt == Clock::time_point{} || !menus) return;
    if (g_menuOpen || !menus->GameIsPaused()) {
        g_closedAt = {};
        return;
    }
    if (Clock::now() - g_closedAt < std::chrono::seconds(3)) return;
    g_closedAt = {};
    std::string held;
    for (const auto& [name, entry] : menus->menuMap)
        if (entry.menu && entry.menu->OnStack() && entry.menu->PausesGame()) held += (held.empty() ? "" : ", ") + std::string(name.c_str());
    const bool ours = Pages() && g_ml->GetUIModeOwner() == g_mod;
    spdlog::info("ui: the game still stands still 3 s after our page closed (menus: {}{})", held.empty() ? "none" : held, ours ? "; UI mode is still ours, given back again" : "");
    if (ours && g_ml->ReleaseUIMode(g_mod) == ML::Result::Ok) ++g_ownReleases;
}

// Our own entry points (the input sink, the Start hook) post their work as SKSE tasks, as always.
void Task(std::function<void()> fn) {
    if (auto* tasks = SKSE::GetTaskInterface()) tasks->AddTask(std::move(fn));
}

// ---- the menu's calls back into the game ---------------------------------------------------------------------------
// Each runs on the game thread, posted there by OnPageCall with a copy of the page's argument.

void JsClose(const std::string&) { LeaveMenu(); }

void JsRefresh(const std::string&) {
    if (g_ask) return;
    if (g_menuOpen && S().sim) Call(g_menu, "gbOpen", MenuJson());
    SendNotices();
}

void JsPage(const std::string& arg) {
    const std::uint32_t id = static_cast<std::uint32_t>(std::strtoul(arg.c_str(), nullptr, 10));
    if (!S().sim) return;
    auto page = S().sim->personPage(id);
    if (!page) {
        Call(g_menu, "gbShowPage", "{}");
        return;
    }
    auto j = nlohmann::json::parse(gb::ui::pageJson(*page));
    if (g_portraitUrl) {  // his face: seen, or a black silhouette (one URL, cached by the portrait source)
        j["portrait"] = g_portraitUrl(id, page->known);  // met, or known by sight (Ulfric)
        const bool seen = g_portraitSeen && g_portraitSeen(id);
        j["seen"] = seen;
        j["cutout"] = !page->known && !seen;  // a black shape: the page draws it grey
    }
    Call(g_menu, "gbShowPage", j.dump(-1, ' ', false, nlohmann::json::error_handler_t::replace));
}

void JsSetting(const std::string& text) {
    try {
        ApplySettingsJson(nlohmann::json::parse(text));
        SaveOverrides();
        RefreshCard();
        Call(g_menu, "gbSettings", SettingsJson().dump());
        SendNotices();
        spdlog::info("ui: settings {}", SettingsJson().dump());
    } catch (const std::exception& e) {
        spdlog::warn("ui: bad setting from the menu: {}", e.what());
    }
}

// The Nemeses rows ask for their faces once drawn: [{"id":12,"known":true},...]. One answer per face, so a long list
// never travels as one multi-megabyte call.
void JsPortraits(const std::string& text) {
    if (!g_portraitUrl) return;
    try {
        std::set<std::uint32_t> sent;
        for (const auto& e : nlohmann::json::parse(text)) {
            const std::uint32_t id = e.value("id", 0u);
            if (!id || sent.contains(id) || sent.size() >= 80) continue;
            sent.insert(id);
            const bool known = e.value("known", false), seen = g_portraitSeen && g_portraitSeen(id);
            const nlohmann::json out{ { "person", id }, { "url", g_portraitUrl(id, known) }, { "seen", seen },
                                      { "cutout", !known && !seen } };  // a black shape: the page draws it grey
            Call(g_menu, "gbPortrait", out.dump());
        }
    } catch (const std::exception& ex) {
        spdlog::warn("ui: bad portrait request: {}", ex.what());
    }
}

// The paper being read asks for its notices' faces, drawn in its own ink: {"ink":"#24201b","people":[{"id":12,"scaly":false},...]}.
// One answer per face, as it is ready ("url" empty: no picture of him; the notice stands without one).
void JsSketches(const std::string& text) {
    if (!g_sketches) return;
    try {
        const auto j = nlohmann::json::parse(text);
        const std::string ink = j.value("ink", std::string("#24201b"));
        std::vector<SketchAsk> people;
        for (const auto& e : j.at("people"))
            if (const std::uint32_t id = e.value("id", 0u); id && people.size() < 40) people.push_back({ id, e.value("scaly", false) });
        g_sketches(people, static_cast<std::uint32_t>(std::strtoul(ink.c_str() + (ink.starts_with('#') ? 1 : 0), nullptr, 16)) & 0xFFFFFF,
                   [ink](std::uint32_t person, const std::string& url) {
                       if (g_menuOpen) Call(g_menu, "gbSketch", nlohmann::json{ { "person", person }, { "ink", ink }, { "url", url } }.dump());
                   });
    } catch (const std::exception& ex) {
        spdlog::warn("ui: bad sketch request: {}", ex.what());
    }
}

// The creature of a hunting notice: {"beast":"troll","ink":"#24201b"}. "coming": it is being drawn, the page asks again.
void JsBeast(const std::string& text) {
    const auto j = nlohmann::json::parse(text, nullptr, false);
    if (!g_beasts || !g_menuOpen || !j.is_object()) return;  // asked as the paper closed: nothing may stand for it now
    const std::string key = j.value("beast", std::string{}), ink = j.value("ink", std::string("#24201b"));
    if (key.empty()) return;
    g_beasts(key, static_cast<std::uint32_t>(std::strtoul(ink.c_str() + (ink.starts_with('#') ? 1 : 0), nullptr, 16)) & 0xFFFFFF,
             [key, ink](const std::string& url, bool coming) {
                 if (g_menuOpen) Call(g_menu, "gbSketch", nlohmann::json{ { "beast", key }, { "ink", ink }, { "url", url }, { "coming", coming } }.dump());
             });
}

// A notice in the paper being read, answered: {"job": 12}. The page is told how it went, and the Jobs tab has it.
void JsTakeJob(const std::string& text) {
    const auto j = nlohmann::json::parse(text, nullptr, false);
    if (!j.is_object() || !S().sim) return;
    const std::uint32_t job = j.value("job", 0u);
    const auto a = S().sim->takeNotice(job);
    Call(g_menu, "gbData", MenuJson());
    Call(g_menu, "gbTaken", gb::dumpText(nlohmann::json{ { "job", job }, { "ok", a.ok }, { "text", a.text } }));
}

// A job put into the game's quest log, or taken out of it, from the Jobs tab: {"job": 12, "on": true}.
void JsTrackJob(const std::string& text) {
    const auto j = nlohmann::json::parse(text, nullptr, false);
    if (!j.is_object() || !S().sim) return;
    const std::uint32_t job = j.value("job", 0u);
    const bool on = j.value("on", false), ok = S().sim->trackJob(job, on);
    spdlog::info("ui: job {} {} the quest log{}", job, on ? "into" : "out of", ok ? "" : " (no room, or it is over)");
    Call(g_menu, "gbData", MenuJson());
    Call(g_menu, "gbTracked", nlohmann::json{ { "job", job }, { "on", on }, { "ok", ok } }.dump());
}

void Stage(const std::string& slot, const nlohmann::json& st) {
    g_fig.stage(slot, std::max(1u, st.value("w", 1u)), std::max(1u, st.value("h", 1u)), st.value("radius", 0.0f),
                st.value("fill", std::string("top:1")));
}

// A figure slot on the page: {"slot":"card0","person":12,"w":300,"h":600 (device px),"radius":0 (device px),
// "fill":"top:1" (his light: liveview::SetStage),"faceOn":false,"known":true}. The live view if it can draw him (FigureStatus then hands the page
// its image); else his stored figure; else "none".
void JsFigure(const std::string& text) {
    if (!g_menuOpen) return;
    try {
        const auto j = nlohmann::json::parse(text);
        const std::string slot = j.value("slot", "");
        const std::uint32_t person = j.value("person", 0u);
        if (!FigureSlot(slot) || !person) return;
        const bool known = j.value("known", false);
        if (const auto it = g_slots.find(slot); it == g_slots.end() || it->second.first != person) g_liveSlots.erase(slot);
        g_slots[slot] = { person, known };
        // His stored picture at once: the live one takes its place when it is drawn (Phantasm may need a few frames).
        const bool fallen = S().sim && S().sim->personFallen(person);  // his picture is of him alive, often in a fight: not even for a moment
        if (g_fig.still && g_fig.open && !fallen)
            if (const auto f = g_fig.still(person, known); f && !f->url.empty())
            {
                auto s = StillJson(slot, person, *f);
                s["pending"] = true;
                Call(g_menu, "gbFigureState", gb::dumpText(s));
            }
        bool live = false;
        if (g_fig.open && g_fig.stage) {
            live = g_fig.open(slot, person, std::max(1u, j.value("w", 1u)), std::max(1u, j.value("h", 1u)), j.value("faceOn", false), known);
            if (live) Stage(slot, j);
        }
        if (!live) SendStill(slot, g_fig.coming && g_fig.coming(person) ? "coming" : "unplaced");  // the status sink reports a live one ("shown...", or "ended:..." -> the still)
    } catch (const std::exception& ex) {
        spdlog::warn("ui: bad figure request: {}", ex.what());
    }
}

// A slot changed size: [{"slot":"card0","w":..,"h":.. (device px),"radius":0,"fill":"top:1"},...]
void JsStage(const std::string& text) {
    if (!g_fig.stage) return;
    try {
        for (const auto& st : nlohmann::json::parse(text)) {
            const std::string slot = st.value("slot", "");
            if (g_slots.contains(slot)) Stage(slot, st);
        }
    } catch (const std::exception& ex) {
        spdlog::warn("ui: bad stage: {}", ex.what());
    }
}

// "card0" closes one slot, "*" every slot (the page left the lineup or the person page).
void JsFigureClose(const std::string& slot) {
    if (slot == "*") return CloseFigures();
    if (!g_slots.erase(slot) || !g_fig.close) return;
    g_fig.close(slot);
}

// Dragging on the person page: {"slot":"person","yaw":degrees,"pitch":pixels} or {"slot":..,"wheel":..,"u":..,"v":..}.
void JsOrbit(const std::string& text) {
    try {
        const auto j = nlohmann::json::parse(text);
        const std::string slot = j.value("slot", "");
        if (!g_slots.contains(slot)) return;
        if (j.contains("wheel")) {
            if (g_fig.zoom) g_fig.zoom(slot, j.value("wheel", 0.0f), j.value("u", 0.5f), j.value("v", 0.5f));
        } else if (g_fig.orbit) {
            g_fig.orbit(slot, j.value("yaw", 0.0f), j.value("pitch", 0.0f));
        }
    } catch (const std::exception&) {}
}

// The page shows someone's picture where he can be turned: his other sides, "gbFigureSides" {slot, person, urls}.
void JsFigureRound(const std::string& slot) {
    const auto it = g_slots.find(slot);
    if (it == g_slots.end() || !g_fig.turns) return;
    g_fig.turns(it->second.first, [slot, person = it->second.first](std::vector<std::string> urls) {
        if (const auto now = g_slots.find(slot); !g_menuOpen || now == g_slots.end() || now->second.first != person) return;
        Call(g_menu, "gbFigureSides", nlohmann::json{ { "slot", slot }, { "person", person }, { "urls", std::move(urls) } }.dump());
    });
}

// The page's one live figure, which the right stick turns and zooms ("" = none).
void JsPadFigure(const std::string& slot) {
    const std::scoped_lock lock(g_padFigLock);
    g_padFig = slot;
}

void JsMarkRead(const std::string& arg) {
    const std::uint32_t id = static_cast<std::uint32_t>(std::strtoul(arg.c_str(), nullptr, 10));
    if (S().sim && id) S().sim->markLetterRead(id);
}

void JsWearTitle(const std::string& title) {
    if (!S().sim) return;
    S().sim->wearTitle(title);
    spdlog::info("ui: the player wears {}", title.empty() ? "no title" : title);
}

// Out of an outfit for good, from the You page (asked twice there), or in and out of one from the debug page: its key.
void JsLeave(const std::string& key) {
    if (!S().sim) return;
    spdlog::info("ui: the player leaves {}: {}", key, S().sim->leaveMembership(key) ? "done" : "was not one of them");
    Call(g_menu, "gbData", MenuJson());
}

// The debug page: {"join": "thalmor"} or {"rep": -50}.
void JsDebug(const std::string& text) {
    const auto j = nlohmann::json::parse(text, nullptr, false);
    if (!j.is_object() || !S().sim) return;
    if (const auto key = j.value("join", std::string{}); !key.empty())
        spdlog::info("debug page: the player put in {}: {}", key, S().sim->debugJoin(key) ? "done" : "refused");
    if (const float rep = std::clamp(j.value("rep", 0.0f), -1000.0f, 1000.0f); rep != 0) {
        S().sim->debugReputation(rep);
        spdlog::info("debug page: reputation {:+.0f}", rep);
    }
    Call(g_menu, "gbData", MenuJson());
}

void JsWrite(const std::string&) {
    CloseMenu();
    letters::Open();  // the courier's own menus decide where a letter can be sent from
}

// The Settings tab's gameplay part: {"id": "Raids.bEnabled", "value": "0"}, or {"reset": true}.
void JsGameSetting(const std::string& text) {
    const auto j = nlohmann::json::parse(text, nullptr, false);
    if (!j.is_object()) return;
    bool done = false;
    if (j.contains("reset")) config::ClearPicks(), done = true;
    else if (j.contains("id") && j["id"].is_string() && j.contains("value") && j["value"].is_string())
        done = config::Pick(j["id"].get<std::string>(), j["value"].get<std::string>());
    if (done) ApplySettings();
    Call(g_menu, "gbGame", config::PageJson());
}

// Orders to the player's own men, from World > Squads: {"task": "hold", "at": "HalldirsCairnLocation"}.
void JsSquadOrder(const std::string& text) {
    const auto j = nlohmann::json::parse(text, nullptr, false);
    if (!j.is_object() || !S().sim) return;
    constexpr const char* kTask[]{ "muster", "follow", "patrol", "hold", "raid", "dismiss" };
    const auto task = std::ranges::find_if(kTask, [&](const char* t) { return j.value("task", "") == t; });
    if (task == std::end(kTask)) return;
    roads::Order(static_cast<gb::SquadTask>(task - std::begin(kTask)), j.value("at", ""));
    Call(g_menu, "gbData", MenuJson());
}

struct PageCall {
    const char* name;
    void (*fn)(const std::string& arg);
};
constexpr PageCall kPageCalls[] = {
    { "gbClose", JsClose },       { "gbRefresh", JsRefresh },   { "gbPage", JsPage },   { "gbSetting", JsSetting },
    { "gbMarkRead", JsMarkRead }, { "gbPortraits", JsPortraits }, { "gbSketches", JsSketches }, { "gbWrite", JsWrite }, { "gbFigure", JsFigure },
    { "gbStage", JsStage },       { "gbFigureClose", JsFigureClose }, { "gbOrbit", JsOrbit }, { "gbFigureRound", JsFigureRound },
    { "gbPadFigure", JsPadFigure }, { "gbAnswer", JsAnswer }, { "gbWearTitle", JsWearTitle }, { "gbLeave", JsLeave }, { "gbDebug", JsDebug },
    { "gbGameSetting", JsGameSetting }, { "gbBeast", JsBeast }, { "gbTakeJob", JsTakeJob }, { "gbTrackJob", JsTrackJob }, { "gbSquadOrder", JsSquadOrder },
};

// Magelight's render or page thread: no game state here. Copy the argument, post the call to the game thread.
void OnPageCall(ML::ViewId, const char* arg, void* user) {
    const auto* call = static_cast<const PageCall*>(user);
    PostFromPage([fn = call->fn, text = std::string(arg ? arg : "")] { fn(text); });
}

// Render / page thread too: atomics only (and the log, which is thread-safe).
void OnHudReady(ML::ViewId) {
    g_hudReady = true;
    spdlog::info("ui: HUD view ready");
}
void OnMenuReady(ML::ViewId) {
    g_menuReady = true;
    spdlog::info("ui: menu view ready");
}

// Magelight's events for our mod, as SKSE tasks on the game thread (ModDesc.callbackThread = GameThread).
void OnMagelightEvent(const ML::EventData* ev, void*) {
    if (!ev) return;
    using E = ML::Event;
    const char* detail = ev->detail ? ev->detail : "";
    const char* which = ev->view == g_hud ? "HUD" : ev->view == g_menu ? "menu" : "?";
    switch (ev->type) {
    case E::ViewLoadFailed:
        spdlog::warn("ui: the {} page failed to load: {}", which, detail);
        break;
    case E::ViewReloaded:  // the page was replaced (a reload, or the low-memory guard let it go): its state again
        spdlog::info("ui: the {} page reloaded", which);
        if (ev->view == g_hud) {
            g_cardShown.clear();
            RefreshCard();
        } else if (ev->view == g_menu && g_ask) {
            Call(g_menu, "gbAsk", AskJson(*g_ask, PadInUse()));
        } else if (ev->view == g_menu && g_menuOpen) {
            Call(g_menu, "gbInput", nlohmann::json{ { "pad", false } }.dump());
            SendMenuState();
        }
        break;
    case E::UIModeExited:  // every way UI mode ends: ours (counted), Escape not taken by the page, a load, render death
        if (ev->view && ev->view != g_menu) break;  // another mod's page
        if (g_ownReleases > 0) {
            --g_ownReleases;
        } else if (g_menuOpen) {
            spdlog::info("ui: UI mode ended ({}): menu closed", detail);
            CloseMenu();
        }
        break;
    case E::UIModeRefused:
        if (ev->view == g_menu && g_menuOpen) {
            spdlog::warn("ui: the menu was refused UI mode ({})", detail);
            CloseMenu();
        }
        break;
    case E::FocusDenied:
        spdlog::info("ui: another mod ({}) asked for UI mode while the menu has it", detail);
        break;
    case E::RenderDead:
        spdlog::warn("ui: Magelight turned its pages off for this session: notifications and the Book Menu from now on");
        CloseMenu();
        g_dead = true;
        break;
    case E::ConsoleMessage:
        if (ev->x >= 2) spdlog::warn("ui: {} page error (line {}): {}", which, ev->y, detail);
        break;
    default:
        break;
    }
}

// ---- the controller while the menu is open -------------------------------------------------------------------------
// Read straight from XInput on a thread of its own, 120 times a second, only while the menu is open: while the page
// holds Magelight's UI mode the game's own input events don't reach us (2026-12-13 log: none while the menu was open).
// Magelight's own gamepad layer stays off for the menu, so this is the pad's only way to the page (no double presses). Buttons go to the page on press as W3C button numbers (gbPad); the d-pad
// and either stick are one direction (gbStick), which the page steps and repeats while held. Start closes the menu.
// While the page shows one live figure (gbPadFigure) the right stick is its own: left and right turn him, up and down
// zoom, at a rate set by how far it is pushed, sent straight to Phantasm like the mouse's drag and wheel.
// Buttons already down when the menu opens (the Start that opened it) count only once let go and pressed again.
struct PadPoll {
    static void Run(std::stop_token stop) {
        using GetStateFn = DWORD(WINAPI*)(DWORD, XINPUT_STATE*);
        HMODULE lib = ::LoadLibraryW(L"xinput1_4.dll");
        if (!lib) lib = ::LoadLibraryW(L"xinput9_1_0.dll");
        const auto get = lib ? reinterpret_cast<GetStateFn>(::GetProcAddress(lib, "XInputGetState")) : nullptr;
        if (!get) {
            spdlog::warn("ui: no XInput: the controller can't move around the menu");
            return;
        }
        bool was = false, logged = false;
        WORD held = 0;
        std::string dir = "0,0";
        auto lastTurn = std::chrono::steady_clock::now();
        while (!stop.stop_requested()) {
            std::this_thread::sleep_for(std::chrono::milliseconds(8));
            const bool now = g_padOpen.load();
            if (!now) {
                was = false;
                continue;
            }
            XINPUT_STATE st{};
            bool any = false;
            for (DWORD i = 0; i < 4 && !any; ++i) any = get(i, &st) == ERROR_SUCCESS;
            if (!any) continue;
            const auto& g = st.Gamepad;
            WORD buttons = g.wButtons;
            const bool lt = g.bLeftTrigger > 128, rt = g.bRightTrigger > 128;
            constexpr WORD kLT = 0x0400, kRT = 0x0800;  // unused XInput bits stand in for the triggers
            buttons = static_cast<WORD>((buttons & ~(kLT | kRT)) | (lt ? kLT : 0) | (rt ? kRT : 0));
            if (!was) {  // just opened: what is down now is old
                was = true;
                held = buttons;
                dir = "0,0";
                logged = false;
                continue;
            }
            const WORD pressed = buttons & ~held;
            held = buttons;
            static constexpr std::pair<WORD, int> kMap[] = { { XINPUT_GAMEPAD_A, 0 }, { XINPUT_GAMEPAD_B, 1 }, { XINPUT_GAMEPAD_X, 2 },
                { XINPUT_GAMEPAD_Y, 3 }, { XINPUT_GAMEPAD_LEFT_SHOULDER, 4 }, { XINPUT_GAMEPAD_RIGHT_SHOULDER, 5 }, { kLT, 6 }, { kRT, 7 },
                { XINPUT_GAMEPAD_BACK, 8 } };
            for (const auto& [bit, w3c] : kMap) {
                if (!(pressed & bit)) continue;
                if (!std::exchange(logged, true)) spdlog::info("ui: the controller reaches the menu (button {})", w3c);
                Task([w3c] { if (g_menuOpen) Call(g_menu, "gbPad", std::to_string(w3c)); });
            }
            if (pressed & XINPUT_GAMEPAD_START) {
                Task([] {
                    LeaveMenu();
                    g_padOpen = g_menuOpen;
                });
                continue;
            }
            std::string fig;
            {
                const std::scoped_lock lock(g_padFigLock);
                fig = g_padFig;
            }
            const auto tick = std::chrono::steady_clock::now();
            if (!fig.empty()) {
                const auto axis = [](SHORT v) {  // past a 20% dead zone, 0..1 beyond it
                    const float f = std::clamp(v / 32767.0f, -1.0f, 1.0f), a = std::abs(f);
                    return a < 0.2f ? 0.0f : std::copysign((a - 0.2f) / 0.8f, f);
                };
                const float rx = axis(g.sThumbRX), ry = axis(g.sThumbRY);
                const float dt = std::chrono::duration<float>(tick - lastTurn).count();
                if ((rx != 0.0f || ry != 0.0f) && dt >= 0.016f) {
                    lastTurn = tick;
                    const float t = std::min(dt, 0.05f);
                    const float yaw = rx * std::abs(rx) * 220.0f * t;  // degrees: up to 220 a second, gentle near the middle
                    const float wheel = ry * std::abs(ry) * 4.0f * t;  // wheel notches: up to 4 a second, up = closer
                    Task([fig, yaw, wheel] {
                        if (!g_menuOpen || !g_slots.contains(fig)) return;
                        if (!g_liveSlots.contains(fig))  // his picture: the page turns it
                            return Call(g_menu, "gbTurnStill", nlohmann::json{ { "slot", fig }, { "yaw", yaw }, { "wheel", wheel } }.dump());
                        if (yaw != 0.0f && g_fig.orbit) g_fig.orbit(fig, yaw, 0.0f);
                        if (wheel != 0.0f && g_fig.zoom) g_fig.zoom(fig, wheel, 0.5f, 0.25f);  // towards his face
                    });
                } else if (rx == 0.0f && ry == 0.0f) {
                    lastTurn = tick;
                }
            }
            // One direction: the d-pad first, then whichever stick is pushed (past 60%, let go under 35%); the right
            // stick only while no figure has it.
            std::string d = "0,0";
            if (buttons & XINPUT_GAMEPAD_DPAD_UP) d = "0,-1";
            else if (buttons & XINPUT_GAMEPAD_DPAD_DOWN) d = "0,1";
            else if (buttons & XINPUT_GAMEPAD_DPAD_LEFT) d = "-1,0";
            else if (buttons & XINPUT_GAMEPAD_DPAD_RIGHT) d = "1,0";
            else {
                const float need = dir == "0,0" ? 0.6f : 0.35f;
                const bool rightFree = fig.empty();
                for (const auto [sx, sy] : { std::pair{ g.sThumbLX, g.sThumbLY }, std::pair{ rightFree ? g.sThumbRX : SHORT{}, rightFree ? g.sThumbRY : SHORT{} } }) {
                    const float x = sx / 32767.0f, y = sy / 32767.0f, ax = std::abs(x), ay = std::abs(y);
                    if (std::max(ax, ay) < need) continue;
                    d = ax >= ay ? (x > 0 ? "1,0" : "-1,0") : (y > 0 ? "0,-1" : "0,1");  // stick up = up the page
                    break;
                }
            }
            if (d == dir) continue;
            dir = d;
            if (d != "0,0" && !std::exchange(logged, true)) spdlog::info("ui: the controller reaches the menu (direction {})", d);
            Task([d] { if (g_menuOpen) Call(g_menu, "gbStick", d); });
        }
    }
    static inline std::jthread thread;
    static void Start() { thread = std::jthread(Run); }
};

class InputSink final : public RE::BSTEventSink<RE::InputEvent*> {
public:
    RE::BSEventNotifyControl ProcessEvent(RE::InputEvent* const* events, RE::BSTEventSource<RE::InputEvent*>*) override {
        for (auto* e = events ? *events : nullptr; e; e = e->next) {
            // The controller in the menu is read from XInput (PadPoll): while the page holds Magelight's UI mode no
            // gamepad event comes here (2026-12-13 log: none while the menu was open).
            if (e->GetEventType() != RE::INPUT_EVENT_TYPE::kButton) continue;
            auto* b = static_cast<RE::ButtonEvent*>(e);
            if (e->GetDevice() != RE::INPUT_DEVICE::kKeyboard) continue;
            if (b->GetIDCode() != g_set.menuKey || !b->IsDown()) continue;
            if (g_menuOpen) {
                Task(LeaveMenu);
                continue;
            }
            auto* ui = RE::UI::GetSingleton();
            if (!ui || ui->GameIsPaused() || ui->IsMenuOpen(RE::Console::MENU_NAME) || ui->IsMenuOpen(RE::DialogueMenu::MENU_NAME)) continue;
            Task([] { OpenMenu(false); });
        }
        return RE::BSEventNotifyControl::kContinue;
    }

};

// ---- another mod's box while our scenes have the controls ----------------------------------------------------------
// A gamepad's A and B in a box are the menu mode's Accept and Cancel, and those belong to the game's "menu" controls
// (controlmap.txt, group 0x8). The telling of a defeat takes those, so a box another mod put up meanwhile (SunHelm, as
// the hours ran by) could only be answered on the keyboard, and the scene waited for it. So: given back while a box, or
// anything else that stops the game, is up, and taken again after it if the scene still runs.
struct BoxKeys {
    static inline bool given = false;

    static void Set(bool on) {
        auto* cm = RE::ControlMap::GetSingleton();
        if (!cm) return;
        constexpr auto kMenu = static_cast<std::uint32_t>(RE::UserEvents::USER_EVENT_FLAG::kMenu);
        std::uint32_t now = 0, stored = 0;
        cm->GetControlsState(now, stored);
        cm->SetControlsState(on ? now | kMenu : now & ~kMenu, stored);
    }

    static void Sync() {
        auto* ui = RE::UI::GetSingleton();
        auto* cm = RE::ControlMap::GetSingleton();
        if (!ui || !cm) return;
        const bool scene = defeat::Staging() || intro::Filming();
        const bool box = ui->IsMenuOpen(RE::MessageBoxMenu::MENU_NAME) || (ui->GameIsPaused() && !g_menuOpen);
        if (scene && box) {
            if (cm->IsMenuControlsEnabled()) return;
            Set(true);
            if (!std::exchange(given, true)) spdlog::info("ui: a box is up in one of our scenes: the menu controls are back until it is answered");
        } else if (std::exchange(given, false) && scene) {
            Set(false);
        }
    }
};

// A game menu opening or closing: hide the HUD view at once instead of at the next tick.
class MenuSink final : public RE::BSTEventSink<RE::MenuOpenCloseEvent> {
public:
    RE::BSEventNotifyControl ProcessEvent(const RE::MenuOpenCloseEvent*, RE::BSTEventSource<RE::MenuOpenCloseEvent>*) override {
        Task([] {
            BoxKeys::Sync();
            SyncHudVisibility();
            RefreshCard();
            PumpAsks();
        });
        return RE::BSEventNotifyControl::kContinue;
    }
};

// ---- holding Start on a gamepad ----------------------------------------------------------------------------
// The game opens its Journal on Start through MenuControls' MenuOpenHandler. Its two virtuals are hooked: while the
// game would take a Start press (CanProcess said yes on the press), every Start event of that press comes to us
// instead. Held past holdSeconds: the Grudgeborn menu, once. Let go sooner: the Journal, as a tap always did. So a tap
// is never eaten and a hold never opens both. A release that comes after the hold time (no held events seen) also
// counts as a hold.
struct StartHold {
    static inline bool tracking = false, fired = false;
    static inline REL::Relocation<bool(RE::MenuOpenHandler*, RE::InputEvent*)> canProcess;
    static inline REL::Relocation<bool(RE::MenuOpenHandler*, RE::ButtonEvent*)> processButton;

    static bool IsStart(RE::InputEvent* e) {
        if (!e || e->GetEventType() != RE::INPUT_EVENT_TYPE::kButton || e->GetDevice() != RE::INPUT_DEVICE::kGamepad) return false;
        return static_cast<RE::ButtonEvent*>(e)->GetIDCode() == RE::BSWin32GamepadDevice::Key::kStart;
    }

    static bool CanProcess(RE::MenuOpenHandler* self, RE::InputEvent* e) {
        const bool game = canProcess(self, e);
        if (!g_set.gamepadHold || !IsStart(e) || !S().worldReady) return game;
        auto* b = static_cast<RE::ButtonEvent*>(e);
        if (b->IsDown()) {
            tracking = game;  // only presses the game itself would have taken
            fired = false;
            return game;
        }
        return tracking ? true : game;  // the rest of a tracked press: held and up events
    }

    static bool ProcessButton(RE::MenuOpenHandler* self, RE::ButtonEvent* b) {
        if (!tracking || !IsStart(b)) return processButton(self, b);
        if (b->IsDown()) return true;  // wait: a tap or a hold?
        if (b->IsHeld()) {
            if (!fired && b->HeldDuration() >= g_set.holdSeconds) {
                fired = true;
                spdlog::info("ui: Start held {:.1f}s: the Grudgeborn menu", b->HeldDuration());
                Task([] { OpenMenu(true); });
            }
            return true;
        }
        // Released.
        tracking = false;
        if (fired) return true;
        if (b->HeldDuration() >= g_set.holdSeconds) {
            Task([] { OpenMenu(true); });
            return true;
        }
        // A tap: the press the game was kept from, handed to it now. The Journal shown by a bare kShow message comes up
        // empty and takes no input; the handler sets its state up first.
        if (auto* press = RE::ButtonEvent::Create(b->GetDevice(), b->QUserEvent(), b->GetIDCode(), 1.0f, 0.0f)) {
            const bool took = processButton(self, press);
            press->~ButtonEvent();
            RE::free(press);
            spdlog::info("ui: Start tapped: the game's own Start ({})", took ? "taken" : "not taken");
        }
        return true;
    }

    static void Install() {
        REL::Relocation<std::uintptr_t> vtbl{ RE::VTABLE_MenuOpenHandler[0] };
        canProcess = vtbl.write_vfunc(0x1, CanProcess);
        processButton = vtbl.write_vfunc(0x5, ProcessButton);
        spdlog::info("ui: hold Start {}s for the menu (MenuOpenHandler hooked)", g_set.holdSeconds);
    }
};

// ---- the pages ------------------------------------------------------------------------------------------------

// Data/Magelight/Grudgeborn/<file> as an absolute path (Magelight's own folder for a mod's pages; UTF-8).
std::string PagePath(const char* file) {
    wchar_t exe[MAX_PATH]{};
    ::GetModuleFileNameW(nullptr, exe, MAX_PATH);
    const auto p = std::filesystem::path(exe).parent_path() / L"Data" / L"Magelight" / L"Grudgeborn" / file;
    std::error_code ec;
    if (!std::filesystem::exists(p, ec)) spdlog::warn("ui: Data/Magelight/Grudgeborn/{} is missing; reinstall Grudgeborn", file);
    const auto u8 = p.u8string();
    return std::string(reinterpret_cast<const char*>(u8.data()), u8.size());
}

ML::ViewId MakeView(const char* name, const char* file, ML::Layer layer, bool hud, ML::DomReadyFn ready) {
    const std::string path = PagePath(file);
    ML::ViewDesc d{};
    d.size = sizeof(d);
    d.name = name;
    d.htmlPath = path.c_str();
    d.anchor = ML::Anchor::TopLeft;
    d.fullscreen = true;
    d.clickThrough = hud;  // the HUD never takes input
    d.startVisible = hud;  // the menu shows when it opens
    d.layer = layer;
    d.onDomReady = ready;
    ML::ViewId view = 0;
    if (const auto r = g_ml->CreateViewEx(g_mod, &d, &view); r != ML::Result::Ok) {
        if (r != ML::Result::NotReady) spdlog::warn("ui: Magelight refused the {} view (result {}{})", name, static_cast<int>(r), MlError());
        return 0;
    }
    return view;
}

// Registers the mod "Grudgeborn" and makes both views. Returns false while Magelight is not ready yet (Tick retries).
bool MakeViews() {
    if (!g_ml || (g_hud && g_menu)) return true;
    if (!g_mod) {
        const auto v = SKSE::PluginDeclaration::GetSingleton()->GetVersion();
        ML::ModDesc d{};
        d.size = sizeof(d);
        d.modId = "Grudgeborn";
        d.displayName = "Grudgeborn";
        d.modVersion = ML::PackVersion(v.major(), v.minor(), v.patch());
        d.minHostVersion = magelight::kMinHost;
        d.callbackThread = ML::CallbackThread::GameThread;
        d.onEvent = &OnMagelightEvent;
        if (const auto r = g_ml->RegisterMod(&d, &g_mod); r != ML::Result::Ok) {
            g_mod = 0;
            if (r == ML::Result::NotReady) return false;
            spdlog::warn("ui: Magelight refused the mod Grudgeborn (result {}) - notifications and the Book Menu instead", static_cast<int>(r));
            g_ml = nullptr;
            return true;
        }
    }
    if (!g_hud) g_hud = MakeView("hud", "hud.html", ML::Layer::Hud, true, OnHudReady);
    if (!g_menu) {
        g_menu = MakeView("menu", "menu.html", ML::Layer::Panel, false, OnMenuReady);
        if (g_menu) {
            for (const auto& call : kPageCalls)
                if (const auto r = g_ml->RegisterJSListenerEx(g_menu, call.name, OnPageCall, const_cast<PageCall*>(&call)); r != ML::Result::Ok)
                    spdlog::warn("ui: listener {} refused (result {}{})", call.name, static_cast<int>(r), MlError());
            g_ml->SetEscapeCapture(g_menu, true);  // Escape reaches the page: back a page, or close
            if (g_ml->QueryCapability("prepaint") == 1) g_ml->SetViewPrepaint(g_menu, true);  // opened often: no blank first frame
        }
    }
    if (g_hud && g_menu) spdlog::info("ui: Magelight views made (hud {}, menu {})", g_hud, g_menu);
    return g_hud && g_menu;
}

}  // namespace

void LoadSettings() {
    {
        auto in = config::Open();
        std::string line, section;
        while (std::getline(in, line)) {
            line = Trim(line.substr(0, line.find_first_of(";#")));
            if (line.empty()) continue;
            if (line.front() == '[') {
                section = Trim(line.substr(1, line.find(']') - 1));
                continue;
            }
            const auto eq = line.find('=');
            if (eq == std::string::npos || (section != "UI" && section != "Notices")) continue;
            const std::string key = Trim(line.substr(0, eq)), value = Trim(line.substr(eq + 1));
            try {
                if (section == "Notices") {  // sShow, sPosition, fSeconds, and <category key>=0 to switch one off
                    if (key == "sShow") gb::ui::applySettings(g_set, nlohmann::json{ { "noticeShow", value } }.dump());
                    else if (key == "sPosition") gb::ui::applySettings(g_set, nlohmann::json{ { "noticePos", value } }.dump());
                    else if (key == "fSeconds") g_set.noticeSeconds = std::clamp(std::stof(value), 2.0f, 20.0f);
                    else if (key == "sTalkPosition") gb::ui::applySettings(g_set, nlohmann::json{ { "talkPos", value } }.dump());
                    else if (key == "fTalkSeconds") g_set.talkSeconds = std::clamp(std::stof(value), 2.0f, 20.0f);
                    else if (std::stoi(value) == 0) g_set.noticeOff.insert(key);
                    else g_set.noticeOff.erase(key);
                    continue;
                }
                if (key == "bNameCard") g_set.nameCard = std::stoi(value) != 0;
                else if (key == "bNotices") g_set.noticeShow = std::stoi(value) != 0 ? g_set.noticeShow : gb::ui::NoticeShow::Off;
                else if (key == "bTitleCard") g_set.titleCard = std::stoi(value) != 0;
                else if (key == "bReputation") g_set.repGauge = std::stoi(value) != 0;
                else if (key == "bQuiet") g_set.quiet = std::stoi(value) != 0;
                else if (key == "fNoticeGapSeconds") g_set.noticeGap = std::clamp(std::stof(value), 1.0f, 30.0f);
                else if (key == "iMenuKey") g_set.menuKey = static_cast<std::uint32_t>(std::stoul(value, nullptr, 0));
                else if (key == "bGamepadHold") g_set.gamepadHold = std::stoi(value) != 0;
                else if (key == "fStartHoldSeconds") g_set.holdSeconds = std::clamp(std::stof(value), 0.2f, 3.0f);
                else if (key == "bUseMagelightUI") g_useMagelight = std::stoi(value) != 0;
                else if (key == "sTheme") gb::ui::applySettings(g_set, nlohmann::json{ { "theme", value } }.dump());
            } catch (const std::exception&) {
                spdlog::warn("ui: bad value for {}: {}", key, value);
            }
        }
    }
    try {  // what the player changed in the menu
        if (std::ifstream f(kOverrides); f) ApplySettingsJson(nlohmann::json::parse(f, nullptr, true, true));
    } catch (const std::exception& e) {
        spdlog::warn("ui: {}: {}", kOverrides, e.what());
    }
    if (std::ifstream f(kNoticeCatalogue, std::ios::binary); f) {
        const std::string text((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
        std::string err;
        if (!g_cat.load(text, &err)) spdlog::warn("ui: {}: {}", kNoticeCatalogue, err);
    } else {
        spdlog::warn("ui: {} missing - every notice looks the same", kNoticeCatalogue);
    }
    spdlog::info("ui: {} notice categories, show {}, at {}, {}s, {} off", g_cat.all().size(), gb::toString(g_set.noticeShow), g_set.noticePos,
                 g_set.noticeSeconds, g_set.noticeOff.size());
    intro::LoadSettings();
    voice::LoadSettings();
    traits::LoadSettings();
    secondwind::LoadSettings();
    spdlog::info("ui: name card {}, notices {}, title card {}, quiet {}, gap {}s, menu key {:#x}, hold Start {} ({}s), theme {}", g_set.nameCard, gb::toString(g_set.noticeShow),
                 g_set.titleCard, g_set.quiet, g_set.noticeGap, g_set.menuKey, g_set.gamepadHold, g_set.holdSeconds, g_set.theme);
}

void Install() {
    if (!g_useMagelight) {
        spdlog::info("ui: Magelight UI switched off ([UI] bUseMagelightUI=0) - lines in the game's notifications, the menu in the Book Menu");
    } else if (!(g_ml = ML::RequestApi4())) {
        spdlog::info("ui: Magelight UI not installed - lines in the game's notifications, the menu in the Book Menu");
    } else if (g_ml->hostVersionNumber < magelight::kMinHost) {
        spdlog::warn("ui: Magelight UI {} is older than 1.6.0 - lines in the game's notifications, the menu in the Book Menu",
                     g_ml->hostVersion ? g_ml->hostVersion : "?");
        g_ml = nullptr;
    } else {
        spdlog::info("ui: Magelight UI {} found", g_ml->hostVersion ? g_ml->hostVersion : "?");
        MakeViews();  // or from Tick, once Magelight can make them
    }
    intro::Install();
    voice::Install();
    traits::Install();
    PadPoll::Start();
    StartHold::Install();  // always hooked; bGamepadHold=0 (or the menu's switch) passes every Start straight through
    CardFollow::Install();
    static InputSink input;
    static CrosshairSink crosshair;
    static MenuSink menus;
    if (auto* dev = RE::BSInputDeviceManager::GetSingleton()) dev->AddEventSink(&input);
    if (auto* src = SKSE::GetCrosshairRefEventSource()) src->AddEventSink(&crosshair);
    if (auto* ui = RE::UI::GetSingleton()) ui->AddEventSink<RE::MenuOpenCloseEvent>(&menus);
}

void Reset() {
    intro::Reset();
    voice::Reset();
    traits::Reset();
    secondwind::Reset();
    {
        std::scoped_lock lock(g_lineLock);
        g_queue.clear();  // a different game: its history too
        g_repWaiting.clear();
    }
    g_watch.clear();
    g_introduced.clear();
    g_aimRef = 0;
    {
        std::scoped_lock lock(g_askLock);
        g_asks.clear();  // nobody is left to hear the answer
        g_asksWaiting = 0;
    }
    g_ask.reset();
    CloseMenu();
    g_cardRef = 0;
    g_cardPlaced = false;
    if (!g_cardShown.empty()) {
        g_cardShown.clear();
        Call(g_hud, "gbNameCard", "");
    }
}

void Tick() {
    if (g_ml && !(g_hud && g_menu)) {  // Magelight wasn't ready at kDataLoaded: try again every few seconds
        static Clock::time_point next{};
        if (Clock::now() >= next) {
            next = Clock::now() + std::chrono::seconds(3);
            MakeViews();
        }
    }
    CheckPause();
    BoxKeys::Sync();
    SyncHudVisibility();
    PumpRep();
    PumpLines();
    PumpTitles();
    PumpAsks();
    intro::Tick();
    traits::Tick();
    secondwind::Tick();
    RefreshCard();  // he died, the settings changed, the menu closed
}

void Notice(gb::NoticeMsg m) {
    if (m.text.empty()) return;
    spdlog::info("notice ({}): {}", m.key, m.text);
    const std::string when = GameStamp();
    gb::NoticeQueue::Push r;
    gb::NoticeShown prompt;
    {
        std::scoped_lock lock(g_lineLock);
        const gb::NoticeMsg rep = m.rep ? m : gb::NoticeMsg{};
        r = g_queue.push(g_cat, std::move(m), g_set, Seconds(), when);
        if (r == gb::NoticeQueue::Push::Gauge) g_repWaiting.push_back(rep);
        if (r == gb::NoticeQueue::Push::Now) prompt = g_queue.prompt();
    }
    if (r != gb::NoticeQueue::Push::Now) return;
    // The player must act on it: at once. Styled when the world is on screen, else the game's own line (a reply to
    // what he just did in a menu).
    Task([prompt] { ShowLine(prompt, WorldOnScreen()); });
}

void Notice(const std::string& key, const std::string& text, std::uint32_t person) {
    Notice(gb::NoticeMsg{ .key = key, .text = text, .person = person });
}

void Notice(const std::string& text, gb::Notice level) {
    Notice(gb::NoticeMsg{ .key = level == gb::Notice::Prompt ? "system" : "general", .text = text, .level = level });
}

void Ask(Prompt p) {
    if (p.buttons.empty()) p.buttons.emplace_back("Go on");
    if (p.buttons.size() == 1 && p.cancel < 0) p.cancel = 0;
    {
        std::scoped_lock lock(g_askLock);
        g_asks.push_back({ std::move(p), false });
        g_asksWaiting = static_cast<int>(g_asks.size());
    }
    Task(PumpAsks);
}

void Tell(const std::string& text, const std::string& title) { Ask({ .title = title, .text = text }); }

void ListenToReaders() {
    // (from any plugin: whoever shows them)
    SKSE::GetMessagingInterface()->RegisterListener(static_cast<const char*>(nullptr), [](SKSE::MessagingInterface::Message* m) {
        if (!m || m->type != GrudgebornReader::kReading || !m->data || m->dataLen < sizeof(GrudgebornReader::Reading)) return;
        const auto* r = static_cast<const GrudgebornReader::Reading*>(m->data);
        if (r->version == GrudgebornReader::kVersion) g_readingUntil = r->on ? static_cast<std::int64_t>(GetTickCount64()) + 3000 : 0;
    });
}

bool OfferToReader(const std::string& bookText, bool letter) {
    if (bookText.empty()) return false;
    GrudgebornReader::Show show{ .kind = letter ? GrudgebornReader::Kind::Letter : GrudgebornReader::Kind::Paper, .text = bookText.c_str() };
    SKSE::GetMessagingInterface()->Dispatch(GrudgebornReader::kShow, &show, sizeof(show), nullptr);
    if (show.taken) spdlog::info("ui: another mod shows the {}", letter ? "letter" : "paper");
    return show.taken;
}

bool Reading() { return static_cast<std::int64_t>(GetTickCount64()) < g_readingUntil; }

bool Asking() {
    if (g_asksWaiting || g_ask || Reading()) return true;
    auto* menus = RE::UI::GetSingleton();
    return menus && menus->IsMenuOpen(RE::MessageBoxMenu::MENU_NAME);
}

std::uint32_t PersonOf(RE::Actor* a) {
    auto& s = S();
    const auto key = a && s.sim ? s.sim->portraitKey(a->GetFormID()) : std::nullopt;
    return key ? key->person : 0;
}

void NoticeDone(const std::string& key) {
    Task([key] { Call(g_hud, "gbNoticeDone", nlohmann::json(key).dump()); });
}

void ShowBroadsheet(const std::string& pageJson, const std::string& bookText) { ShowPaper(pageJson, bookText); }  // main thread

void Remark(const std::string& speaker, const std::string& text) {
    if (text.empty()) return;
    spdlog::info("remark: {}: {}", speaker, text);
    if (Pages() && g_hudReady) {
        g_remarkUntil = Clock::now() + std::chrono::milliseconds(static_cast<int>(g_set.talkSeconds * 1000) + 500);  // and its fade
        SyncHudVisibility();
        Call(g_hud, "gbRemark", gb::dumpText(nlohmann::json{ { "speaker", speaker }, { "text", text }, { "pos", g_set.talkPos }, { "seconds", g_set.talkSeconds },
                                                               { "notices", g_set.noticePos } }));
        return;
    }
    RE::SendHUDMessage::ShowHUDMessage(std::format("{}: \"{}\"", speaker, text).c_str());
}

void WatchTitle(RE::Actor* nemesis) {
    if (!nemesis) return;
    g_watch.push_back({ nemesis->GetHandle(), Clock::now() + std::chrono::seconds(static_cast<int>(kTitleWatchSeconds)) });
}

bool MenuOpen() { return g_menuOpen; }

void ShowTitleCard(const gb::ui::TitleCard& card, TitleStyle style, float seconds) {
    if (Pages() && g_hudReady) {
        nlohmann::json j = nlohmann::json::parse(gb::ui::cardJson(card), nullptr, false);
        if (j.is_discarded()) return;
        j["style"] = style == TitleStyle::Cinematic ? "cinematic" : "compact";
        if (seconds > 0) j["seconds"] = seconds;
        Call(g_hud, "gbTitle", j.dump(-1, ' ', false, nlohmann::json::error_handler_t::replace));
        return;
    }
    RE::SendHUDMessage::ShowHUDMessage(std::format("{} - {}", card.display, card.subtitle).c_str());
    if (style == TitleStyle::Cinematic) RE::SendHUDMessage::ShowHUDMessage(card.line.c_str());
}

bool CanPaint() { return Pages() && g_hudReady; }

void ShotFrame(bool on, bool bars, float edge, bool black, float fadeSeconds) {
    Call(g_hud, "gbShot", nlohmann::json{ { "on", on }, { "bars", bars }, { "edge", edge }, { "black", black }, { "fade", fadeSeconds } }.dump());
}

void HoldBlack(bool on, float fadeSeconds) {
    if (on == g_blackHeld || (on && !CanPaint())) return;
    g_blackHeld = on;
    ShotFrame(on, false, 0.0f, on, fadeSeconds);
    SyncHudVisibility();
}

void Say(const std::string& who, const std::string& text, bool cinematic) {
    if (text.empty()) return;
    spdlog::info("say: {}: {}", who, text);
    if (Pages() && g_hudReady) {
        const nlohmann::json j{ { "who", who }, { "text", text }, { "cinematic", cinematic } };
        Call(g_hud, "gbSay", j.dump(-1, ' ', false, nlohmann::json::error_handler_t::replace));
        return;
    }
    RE::SendHUDMessage::ShowHUDMessage(std::format("{}: \"{}\"", who, text).c_str());
}

void SetFigureSource(const FigureSource& src) {
    g_fig = src;
    spdlog::info("ui: figures from {}{}", src.open ? "live views" : "", src.still ? (src.open ? " and stored stills" : "stored stills") : (src.open ? "" : "nowhere"));
}

void FigureStatus(const std::string& slot, const std::string& state, const std::string& imageUrl) {
    Task([slot, state, imageUrl] {
        if (!g_menuOpen || !g_slots.contains(slot)) return;
        if (state.starts_with("ended")) return SendStill(slot, state.size() > 6 ? state.substr(6) : std::string("ended"));  // too far to draw ("not-loaded"), or it stopped
        nlohmann::json j{ { "slot", slot }, { "person", g_slots[slot].first }, { "state", state } };
        if (state.starts_with("shown")) g_liveSlots.insert(slot);
        else g_liveSlots.erase(slot);
        if (!imageUrl.empty()) j["url"] = imageUrl;  // shown: the live view's texture image
        Call(g_menu, "gbFigureState", gb::dumpText(j));
    });
}

void SetPortraitSource(PortraitUrlFn url, PortraitSeenFn seen) {
    g_portraitUrl = url;
    g_portraitSeen = seen;
    spdlog::info("ui: portraits {}", url ? "on" : "off");
}

void SetSketchSource(SketchFn sketches) { g_sketches = sketches; }
void SetBeastSource(BeastFn beasts) { g_beasts = beasts; }

}  // namespace grudge::ui

namespace grudge::magelight {
const MAGELIGHT_API::MagelightApi4* Api() { return ui::Pages() ? ui::g_ml : nullptr; }
MAGELIGHT_API::ModId Mod() { return ui::Pages() ? ui::g_mod : 0; }
std::string LastError() {
    const char* m = ui::g_ml && ui::g_mod ? ui::g_ml->GetLastErrorMessage(ui::g_mod) : nullptr;
    return m ? m : "";
}
}  // namespace grudge::magelight
