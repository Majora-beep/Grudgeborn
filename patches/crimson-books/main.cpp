// Grudgeborn - Crimson Books: Grudgeborn's papers and letters are read in the character's own hands with W1terr's Crimson
// Books (Nexus 205522), and Grudgeborn's questions wait until they are put away.
//
// A plugin of its own, so that Grudgeborn knows nothing of Crimson Books. Crimson Books has no interface for others: it takes
// over the game's own book opener, so a paper goes to it by being opened as any book is. Without it, or when its hands
// aren't free (riding, swimming, sneaking), the game's book menu shows the same text.
#include "../../plugin/api/GrudgebornReaderAPI.h"

#include <RE/Skyrim.h>
#include <SKSE/SKSE.h>

#include <spdlog/sinks/basic_file_sink.h>

#include <Windows.h>

#include <atomic>
#include <chrono>
#include <fstream>
#include <string>
#include <thread>

using namespace std::literals;

namespace {

using Clock = std::chrono::steady_clock;

constexpr RE::FormID kHostNote = 0x0010F766;  // AtrFrgRecipe00 (Skyrim.esm): a plain sheet with no script and in no quest. Lends its look only

bool g_papers = true, g_letters = true;  // GrudgebornCrimsonBooks.ini
bool g_crimson = false;                  // it is installed
std::atomic_bool g_busy{ false };        // a pass is on its way to the game's thread

// Game thread only.
std::string g_text;             // waiting to be opened
Clock::time_point g_since;      // ...since when
Clock::time_point g_openedAt;   // a book was last opened, ours or any other
bool g_reading = false;
Clock::time_point g_toldAt;

void OpenInHand(const std::string& text) {
    auto* dh = RE::TESDataHandler::GetSingleton();
    auto* note = dh ? dh->LookupForm<RE::TESObjectBOOK>(kHostNote, "Skyrim.esm") : nullptr;
    if (!note) {
        spdlog::error("the host note {:08X} is missing: nothing opened", kHostNote);
        return;
    }
    // The game's book opener (the one every book goes through), given the text to show.
    using func_t = void(const RE::BSString&, const RE::ExtraDataList*, RE::TESObjectREFR*, RE::TESObjectBOOK*, const RE::NiPoint3&, const RE::NiMatrix3&, float, bool);
    static REL::Relocation<func_t> open{ RELOCATION_ID(50122, 51053) };
    RE::BSString body(text.c_str());
    RE::NiMatrix3 rot{};
    rot.SetEulerAnglesXYZ(-0.05f, -0.05f, 1.50f);
    open(body, nullptr, nullptr, note, RE::NiPoint3(), rot, 1.0f, true);
    g_openedAt = Clock::now();
    spdlog::info("opened ({} letters of text)", text.size());
}

// Something is in his hands. Crimson Books tells nobody, but it shows: shortly after a book was opened with no book menu up,
// looking, fighting and jumping are switched off while the movement controls stay on and only their handler is silenced.
bool InHands(bool was) {
    if (!was && Clock::now() - g_openedAt > 5s) return false;
    auto* controls = RE::ControlMap::GetSingleton();
    auto* player = RE::PlayerControls::GetSingleton();
    if (!controls || !player || !player->movementHandler) return false;
    using Flag = RE::UserEvents::USER_EVENT_FLAG;
    return !controls->AreControlsEnabled(Flag::kLooking) && !controls->AreControlsEnabled(Flag::kFighting) && !controls->AreControlsEnabled(Flag::kJumping) &&
           !player->movementHandler->IsInputEventHandlingEnabled();
}

void Pass() {  // the game's thread, five times a second
    const auto now = Clock::now();
    auto* ui = RE::UI::GetSingleton();
    if (!ui) return;
    if (!g_text.empty() && !ui->GameIsPaused() && !ui->IsMenuOpen(RE::DialogueMenu::MENU_NAME)) OpenInHand(std::exchange(g_text, {}));
    if (!g_text.empty() && now - g_since > 60s) g_text.clear();  // whatever holds the game up, he has forgotten it
    // (A question of another mod's over the page pauses the game: still reading.)
    const bool reading = g_reading && ui->GameIsPaused() ? true : InHands(g_reading);
    const bool waiting = !g_text.empty() || now - g_openedAt < 1s;
    const bool on = reading || waiting;
    if (reading != g_reading) spdlog::info("{}", reading ? "reading" : "put away");
    g_reading = reading;
    static bool told = false;
    if (on != told || (on && now - g_toldAt > 1s)) {
        GrudgebornReader::Reading msg{ .on = on };
        SKSE::GetMessagingInterface()->Dispatch(GrudgebornReader::kReading, &msg, sizeof(msg), "Grudgeborn");
        told = on;
        g_toldAt = now;
    }
}

class BookSink final : public RE::BSTEventSink<RE::TESBookReadEvent> {
public:
    RE::BSEventNotifyControl ProcessEvent(const RE::TESBookReadEvent*, RE::BSTEventSource<RE::TESBookReadEvent>*) override {
        if (auto* tasks = SKSE::GetTaskInterface()) tasks->AddTask([] { g_openedAt = Clock::now(); });
        return RE::BSEventNotifyControl::kContinue;
    }
};

void OnGrudgeborn(SKSE::MessagingInterface::Message* msg) {
    if (!g_crimson || !msg || msg->type != GrudgebornReader::kShow || !msg->data || msg->dataLen < sizeof(GrudgebornReader::Show)) return;
    auto* show = static_cast<GrudgebornReader::Show*>(msg->data);
    if (show->version != GrudgebornReader::kVersion || !show->text || !*show->text) return;
    if (!(show->kind == GrudgebornReader::Kind::Letter ? g_letters : g_papers)) return;
    g_text = show->text;
    g_since = Clock::now();
    show->taken = true;
}

void ReadIni() {
    std::ifstream in("Data/SKSE/Plugins/GrudgebornCrimsonBooks.ini");
    for (std::string line; std::getline(in, line);) {
        if (line.starts_with("bPapers=")) g_papers = line.size() > 8 && line[8] != '0';
        if (line.starts_with("bLetters=")) g_letters = line.size() > 9 && line[9] != '0';
    }
}

void OnMessage(SKSE::MessagingInterface::Message* msg) {
    switch (msg->type) {
    case SKSE::MessagingInterface::kPostLoad:
        g_crimson = GetModuleHandleW(L"CrimsonBooks.dll") != nullptr;
        if (!g_crimson) {
            spdlog::info("Crimson Books isn't installed: Grudgeborn shows its papers itself");
            break;
        }
        if (!SKSE::GetMessagingInterface()->RegisterListener("Grudgeborn", OnGrudgeborn)) spdlog::warn("Grudgeborn isn't installed: nothing to do");
        break;
    case SKSE::MessagingInterface::kDataLoaded: {
        if (!g_crimson) break;
        static BookSink sink;
        if (auto* events = RE::ScriptEventSourceHolder::GetSingleton()) events->AddEventSink<RE::TESBookReadEvent>(&sink);
        std::thread([] {
            for (;;) {
                std::this_thread::sleep_for(200ms);
                auto* tasks = SKSE::GetTaskInterface();
                if (!tasks || g_busy.exchange(true)) continue;
                tasks->AddTask([] {
                    Pass();
                    g_busy = false;
                });
            }
        }).detach();
        spdlog::info("ready: papers {}, letters {}", g_papers ? "in hand" : "in the menu", g_letters ? "in hand" : "in the menu");
        break;
    }
    case SKSE::MessagingInterface::kPreLoadGame:
    case SKSE::MessagingInterface::kNewGame:
        if (auto* tasks = SKSE::GetTaskInterface()) tasks->AddTask([] { g_text.clear(); });
        break;
    default: break;
    }
}

}  // namespace

SKSEPluginLoad(const SKSE::LoadInterface* skse) {
    SKSE::Init(skse);
    if (auto dir = SKSE::log::log_directory()) {
        auto sink = std::make_shared<spdlog::sinks::basic_file_sink_mt>((*dir / "GrudgebornCrimsonBooks.log").string(), true);
        spdlog::set_default_logger(std::make_shared<spdlog::logger>("log", std::move(sink)));
        spdlog::flush_on(spdlog::level::info);
    }
    ReadIni();
    SKSE::GetMessagingInterface()->RegisterListener(OnMessage);
    return true;
}
