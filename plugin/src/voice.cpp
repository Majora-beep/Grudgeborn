// The voice layer in game (gb/voice.h, docs/DESIGN.md "Voices"): a written line spoken in the speaker's own Skyrim voice
// type, with lip sync, through Skyrim's own dialogue.
//
// Grudgeborn.esp has one topic, GB_VoiceLine, with one INFO per catalogue line (data/voices.json), each conditioned on
// the global GB_VoicePick == its id. To speak a line the DLL sets GB_VoicePick and has the actor Say the topic
// (ObjectReference.Say, sent to the Papyrus VM like the other natives here): the engine picks the one INFO whose
// condition holds and plays Sound/Voice/Grudgeborn.esp/<his voice type>/GB_Voices_GB_VoiceLine_<INFO>_1.fuz (a
// VoiceStudio recording, or a vanilla INFO's own recording for borrowed lines). One Say is in flight at a time, so the
// global can't change under it. A line is voiced only when the catalogue and voice_clips.json say his voice type has
// it; otherwise (and, by [Voices] bTextWithVoice, also then) the text shows as before.
#include "gb/voice.h"
#include "plugin_forms.h"
#include "state.h"

#include <atomic>
#include <chrono>
#include <deque>
#include <fstream>

namespace grudge::voice {
namespace {

struct Settings {
    bool enabled = true;          // bEnabled
    bool textWithVoice = true;    // bTextWithVoice: the HUD line shows even when the line is spoken
    float cooldown = 6;           // fSpeakerCooldown: seconds before the same man is voiced again
    float repeat = 600;           // fLineRepeat: seconds before a category line is picked again while another fits
} g_set;

gb::VoiceBook g_book;
gb::VoiceMemory g_mem;
std::unordered_map<RE::FormID, std::string> g_types;  // BGSVoiceType FormID -> catalogue name ("MaleNord")
RE::TESTopic* g_topic = nullptr;
RE::TESGlobal* g_pick = nullptr;
RE::TESQuest* g_quest = nullptr;  // GB_Voices: owns the topic; its INFOs play only while it runs

struct Pending {
    RE::ActorHandle actor;
    std::uint16_t line;
};
std::deque<Pending> g_queue;
std::atomic_bool g_busy{ false };
std::chrono::steady_clock::time_point g_sentAt{};

double Now() { return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); }

// The VM ran Say (the engine has chosen the INFO): the next line may set the global.
class Sent : public RE::BSScript::IStackCallbackFunctor {
public:
    void operator()(RE::BSScript::Variable) override { g_busy = false; }
    bool CanSave() const override { return false; }
    void SetObject(const RE::BSTSmartPointer<RE::BSScript::Object>&) override {}
};

void Pump() {
    if (g_busy) {
        if (std::chrono::steady_clock::now() - g_sentAt < std::chrono::seconds(2)) return;
        spdlog::warn("voice: no answer from Say in 2 s; going on");
        g_busy = false;
    }
    auto* vm = RE::BSScript::Internal::VirtualMachine::GetSingleton();
    auto* policy = vm ? vm->GetObjectHandlePolicy() : nullptr;
    while (!g_queue.empty() && policy) {
        const Pending p = g_queue.front();
        g_queue.pop_front();
        auto a = p.actor.get();
        if (!a || a->IsDead() || a->IsDisabled() || !a->Is3DLoaded()) continue;
        const RE::VMHandle h = policy->GetHandleForObject(static_cast<RE::VMTypeID>(a->GetFormType()), a.get());
        if (h == policy->EmptyHandle()) continue;
        // Start Game Enabled (with Seq\Grudgeborn.seq), but a save made before the plugin was added may not have it
        // running: start it as actions.cpp does GB_ActionsQuest.
        if (g_quest && !quests::Running(g_quest) && !g_quest->IsStarting()) {
            g_quest->Start();
            spdlog::info("voice: started GB_Voices");
        }
        g_pick->value = static_cast<float>(p.line);
        std::unique_ptr<RE::BSScript::IFunctionArguments> args{ RE::MakeFunctionArguments(
            static_cast<RE::TESTopic*>(g_topic), static_cast<RE::Actor*>(nullptr), false) };
        RE::BSTSmartPointer<RE::BSScript::IStackCallbackFunctor> cb{ new Sent() };
        g_busy = true;
        g_sentAt = std::chrono::steady_clock::now();
        if (vm->DispatchMethodCall(h, "ObjectReference", "Say", args.get(), cb)) return;
        g_busy = false;
        spdlog::warn("voice: Say not sent for {:08X}", a->GetFormID());
    }
}

std::string TypeOf(RE::Actor* a) {
    auto* npc = a ? a->GetActorBase() : nullptr;
    auto* vt = npc ? npc->voiceType : nullptr;
    if (!vt) return {};
    const auto it = g_types.find(vt->GetFormID());
    return it == g_types.end() ? std::string{} : it->second;
}

bool Ready() { return g_set.enabled && g_topic && g_pick && !g_book.empty(); }

// urgent: a moment that must be heard (a rally): no speaker cooldown, and it goes ahead of the queue.
bool Queue(RE::Actor* a, const gb::VoiceLine& l, bool urgent = false) {
    const double now = Now();
    if (!urgent && !g_mem.ready(a->GetFormID(), now)) return false;
    g_mem.said(a->GetFormID(), l.id, now);
    if (urgent) g_queue.push_front({ a->GetHandle(), l.id });
    else g_queue.push_back({ a->GetHandle(), l.id });
    Pump();
    spdlog::info("voice: {:08X} ({}) says #{}: {}", a->GetFormID(), TypeOf(a), l.id, l.say);
    return true;
}

}  // namespace

void LoadSettings() {
    auto in = config::Open();
    std::string line, section;
    auto trim = [](std::string v) {
        const auto a = v.find_first_not_of(" \t\r\n");
        const auto b = v.find_last_not_of(" \t\r\n");
        return a == std::string::npos ? std::string{} : v.substr(a, b - a + 1);
    };
    while (std::getline(in, line)) {
        line = trim(line.substr(0, line.find_first_of(";#")));
        if (line.empty()) continue;
        if (line.front() == '[') {
            section = trim(line.substr(1, line.find(']') - 1));
            continue;
        }
        const auto eq = line.find('=');
        if (section != "Voices" || eq == std::string::npos) continue;
        const std::string k = trim(line.substr(0, eq)), v = trim(line.substr(eq + 1));
        try {
            if (k == "bEnabled") g_set.enabled = std::stoi(v) != 0;
            else if (k == "bTextWithVoice") g_set.textWithVoice = std::stoi(v) != 0;
            else if (k == "fSpeakerCooldown") g_set.cooldown = std::max(0.0f, std::stof(v));
            else if (k == "fLineRepeat") g_set.repeat = std::max(0.0f, std::stof(v));
        } catch (...) {
            spdlog::warn("voice: bad value in Grudgeborn.ini: {}", line);
        }
    }
    g_mem.speakerCooldown = g_set.cooldown;
    g_mem.lineRepeat = g_set.repeat;
    if (g_book.empty()) try {  // read once: the settings are read again when the player changes one
        g_book = gb::loadVoiceBook("Data/SKSE/Plugins/Grudgeborn/voices.json", "Data/SKSE/Plugins/Grudgeborn/voice_clips.json");
    } catch (const std::exception& e) {
        spdlog::error("voice: {} - no voices", e.what());
        g_book = {};
    }
    std::size_t recorded = 0;
    for (const auto& l : g_book.lines) recorded += !l.types.empty();
    spdlog::info("voice: {}, {} lines, {} with recordings, text alongside {}", g_set.enabled ? "on" : "off", g_book.lines.size(), recorded,
                 g_set.textWithVoice);
}

const std::unordered_map<std::string, std::string>& Types() { return g_book.voiceTypes; }

void Install() {
    auto* dh = RE::TESDataHandler::GetSingleton();
    if (!dh) return;
    g_topic = dh->LookupForm<RE::TESTopic>(forms::GB_VoiceLine, forms::kPlugin);
    g_pick = dh->LookupForm<RE::TESGlobal>(forms::GB_VoicePick, forms::kPlugin);
    g_quest = dh->LookupForm<RE::TESQuest>(forms::GB_Voices, forms::kPlugin);
    g_types.clear();
    for (const auto& [name, ref] : g_book.voiceTypes) {
        const auto colon = ref.find(':');
        if (colon == std::string::npos) continue;
        try {
            const auto local = static_cast<RE::FormID>(std::stoul(ref.substr(colon + 1), nullptr, 16));
            if (auto* vt = dh->LookupForm<RE::BGSVoiceType>(local, ref.substr(0, colon))) g_types[vt->GetFormID()] = name;
        } catch (...) {
        }
    }
    spdlog::info("voice: topic {}, global {}, quest {}, {} of {} voice types found",
                 g_topic ? "ok" : "MISSING (Grudgeborn.esp not loaded?)", g_pick ? "ok" : "MISSING", g_quest ? "ok" : "MISSING",
                 g_types.size(), g_book.voiceTypes.size());
}

void Tick() {
    if (!g_queue.empty()) Pump();
}

void Reset() {
    g_queue.clear();
    g_busy = false;
    g_mem = { .speakerCooldown = g_set.cooldown, .lineRepeat = g_set.repeat };
}

bool Say(RE::Actor* a, const std::string& text, bool urgent) {
    if (!Ready() || !a || text.empty()) return false;
    const gb::VoiceLine* l = g_book.forText(text, TypeOf(a));
    return l && Queue(a, *l, urgent);
}

std::optional<std::string> SayCategory(RE::Actor* a, std::string_view category, const std::vector<std::string>& tags) {
    if (!Ready() || !a) return std::nullopt;
    gb::VoiceSpeaker who{ a->GetFormID(), TypeOf(a), tags };
    who.tags.push_back(a->GetActorBase() && a->GetActorBase()->IsFemale() ? "female" : "male");
    const gb::VoiceLine* l = g_book.pick(category, who, g_mem, Now(), static_cast<std::uint64_t>(Now() * 1000));
    if (!l || !Queue(a, *l)) return std::nullopt;
    return l->say;
}

bool ShowText(bool voiced) { return !voiced || g_set.textWithVoice; }

void Line(RE::Actor* a, const std::string& who, const std::string& text, bool cinematic, bool urgent) {
    if (text.empty()) return;
    if (ShowText(Say(a, text, urgent))) ui::Say(who, text, cinematic);
}

}  // namespace grudge::voice
