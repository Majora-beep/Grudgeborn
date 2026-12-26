// Phantasm (Nexus 197470, github.com/Severause/Phantasm): live 3D views and stills of actors, drawn into another mod's
// menu. An optional soft dependency: with Phantasm.dll absent, too old, or [Phantasm] bEnabled=0, every call here does
// nothing and returns false. Grudgeborn opens no view on its own: the menu (roster, a person's page) asks for them and
// must close them before it goes away, since an open view keeps drawing during play. See docs/DESIGN.md, Integration.
#include "state.h"

#include "phantasm_abi.h"

#include <fstream>

namespace grudge::phantasm {
namespace {

namespace abi = ::grudge::phantasm::abi;

Settings g_set;

const abi::Interface1* g_api = nullptr;
abi::ClientId g_client = 0;

struct OpenView {
    std::string slot;
    RE::FormID actor = 0;
    ViewFn onChange;
};
std::unordered_map<abi::ViewId, OpenView> g_views;  // by view id: events are matched by id, never by slot

struct PendingStill {
    PortraitFn done;
};
std::unordered_map<std::uint32_t, PendingStill> g_stills;

bool ValidName(std::string_view s) {
    if (s.empty() || s.size() > 24) return false;
    return std::ranges::all_of(s, [](char c) { return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' || c == '_'; });
}

abi::ViewId FindSlot(std::string_view slot) {
    for (const auto& [id, v] : g_views)
        if (v.slot == slot) return id;
    return 0;
}

// Phantasm calls this on the game thread, outside any render phase. Strings live for the call only.
void OnEvent(const abi::Event* e, void*) {
    if (!e) return;
    const auto it = g_views.find(e->view);
    if (it == g_views.end()) return;  // a stale Ended after a game load, or a view we already closed
    ViewState st;
    st.slot = it->second.slot;
    st.actor = e->actorFormId;
    switch (e->kind) {
    case abi::EventKind::Shown:
        st.kind = ViewState::Kind::Shown;
        st.imageUrl = e->imageUrl ? e->imageUrl : "";
        st.srv = e->srv;
        st.width = e->width;
        st.height = e->height;
        st.lastSeen = e->lastSeen;
        break;
    case abi::EventKind::Waiting:
        st.kind = ViewState::Kind::Waiting;
        st.reason = e->reason ? e->reason : "";
        break;
    case abi::EventKind::Ended:
        st.kind = ViewState::Kind::Ended;
        st.reason = e->reason ? e->reason : "";
        spdlog::info("phantasm: view {} ({}) ended: {}", e->view, st.slot, st.reason);
        break;
    default: return;  // Reply: no query is asked yet
    }
    auto fn = it->second.onChange;
    if (st.kind == ViewState::Kind::Ended) g_views.erase(it);
    if (fn) fn(st);
}

void OnStill(const abi::Still* s, void*) {
    if (!s) return;
    const auto it = g_stills.find(s->requestId);
    if (it == g_stills.end()) return;
    auto done = std::move(it->second.done);
    g_stills.erase(it);
    Portrait p;
    p.ok = s->ok;
    p.reason = s->reason ? s->reason : "";
    if (s->ok && s->rgba && s->width && s->height) {
        p.width = s->width;
        p.height = s->height;
        p.rgba.assign(s->rgba, s->rgba + static_cast<std::size_t>(s->width) * s->height * 4);
        p.standingPx = s->standingPx;
    }
    if (done) done(p);
}

}  // namespace

void LoadSettings() {
    std::ifstream in("Data/SKSE/Plugins/Grudgeborn/Grudgeborn.ini");
    std::string line, section;
    auto trim = [](std::string s) {
        const auto a = s.find_first_not_of(" \t\r\n");
        const auto b = s.find_last_not_of(" \t\r\n");
        return a == std::string::npos ? std::string{} : s.substr(a, b - a + 1);
    };
    while (std::getline(in, line)) {
        if (auto c = line.find(';'); c != std::string::npos) line.erase(c);
        line = trim(line);
        if (line.empty()) continue;
        if (line.front() == '[') {
            section = trim(line.substr(1, line.find(']') - 1));
            continue;
        }
        const auto eq = line.find('=');
        if (section != "Phantasm" || eq == std::string::npos) continue;
        const std::string k = trim(line.substr(0, eq)), v = trim(line.substr(eq + 1));
        const bool on = v == "1" || v == "true";
        auto num = [&](float def) {
            try {
                return std::stof(v);
            } catch (const std::exception&) {
                return def;
            }
        };
        if (k == "bEnabled") g_set.enabled = on;
        else if (k == "bPortraits") g_set.portraits = on;
        else if (k == "fPortraitRange") g_set.portraitRange = std::clamp(num(40.0f), 5.0f, 150.0f);
        else if (k == "fSeenRange") g_set.seenRange = std::clamp(num(25.0f), 2.0f, 150.0f);
    }
}

const Settings& GetSettings() { return g_set; }

void Connect() {
    if (g_api) return;
    if (!g_set.enabled) {
        spdlog::info("phantasm: off in the ini");
        return;
    }
    const HMODULE dll = GetModuleHandleW(L"Phantasm.dll");
    if (!dll) {
        spdlog::info("phantasm: not installed (no live portraits; nothing else changes)");
        return;
    }
    const auto get = reinterpret_cast<abi::RequestPluginAPIFn>(GetProcAddress(dll, "RequestPluginAPI"));
    const auto* api = get ? static_cast<const abi::Interface1*>(get(abi::kInterface1)) : nullptr;
    if (!api || !GB_PHANTASM_HAS(api, RebuildActor3D)) {
        spdlog::warn("phantasm: Phantasm.dll is loaded but serves no usable interface 1; leaving it alone");
        return;
    }
    abi::ClientId id = 0;
    const auto r = api->RegisterClient("grudgeborn", &OnEvent, nullptr, &id);
    if (r != abi::Result::Ok) {
        spdlog::warn("phantasm: RegisterClient failed ({})", static_cast<int>(r));
        return;
    }
    g_api = api;
    g_client = id;
    const auto v = api->pluginVersion;
    spdlog::info("phantasm: {}.{}.{} found, client 'grudgeborn' registered{}", v / 10000, v / 100 % 100, v % 100,
                 GB_PHANTASM_HAS(api, RequestStillHinted) ? "" : " (no hinted stills: portraits unavailable)");
}

void OnGameLoad() {
    // Phantasm ends every view itself on a load ("game-load"); its Ended may come after this, so forget them now and
    // let OnEvent drop the late ones. Pending stills of the old game are dropped too.
    g_views.clear();
    g_stills.clear();
}

bool Available() { return g_api != nullptr; }

std::uint32_t Version() { return g_api ? g_api->pluginVersion : 0; }

bool OpenActorView(std::string_view slot, RE::FormID actor, std::uint32_t width, std::uint32_t height, const ViewOptions& opt,
                   ViewFn onChange) {
    if (!g_api || !ValidName(slot) || !actor || !width || !height) return false;
    const std::string s(slot);
    abi::ViewId id = 0;
    const auto r = g_api->OpenView(g_client, s.c_str(), actor, width, height, abi::Framing::Figure, &id);
    if (r != abi::Result::Ok || !id) {
        spdlog::warn("phantasm: OpenView {} {:08X} failed ({})", s, actor, static_cast<int>(r));
        return false;
    }
    // Opening a held slot keeps its id and points it at the new actor; hints are set again either way.
    g_views[id] = OpenView{s, actor, std::move(onChange)};
    g_api->SetHint(id, "aim", opt.faceOn ? "face" : "figure");
    g_api->SetHint(id, "pose", opt.live ? "captured" : "classic");
    g_api->SetHint(id, "motion", opt.live && !opt.still ? "on" : "off");
    g_api->SetHint(id, "lighting", opt.lighting.empty() ? "" : opt.lighting.c_str());
    g_api->SetHint(id, "hostless", opt.hostless ? "on" : "");
    g_api->SetHint(id, "floor", opt.floor ? "" : "off");
    if (opt.idle) g_api->SetHint(id, "idle", opt.idle->c_str());
    return true;
}

void CloseView(std::string_view slot) {
    if (!g_api) return;
    if (const auto id = FindSlot(slot)) {
        g_api->CloseView(id);
        g_views.erase(id);  // its Ended is dropped by OnEvent
    }
}

void CloseAll() {
    if (!g_api) return;
    for (const auto& [id, v] : g_views) g_api->CloseView(id);
    g_views.clear();
}

void Orbit(std::string_view slot, float yawDegrees, float pitchPixels) {
    if (!g_api) return;
    if (const auto id = FindSlot(slot)) g_api->Orbit(id, yawDegrees, pitchPixels);
}

void Zoom(std::string_view slot, float wheel, float u, float v) {
    if (!g_api) return;
    // Ours: notches of the wheel, up = closer. Phantasm's: a wheel's raw deltaY, 100 to the notch, up = negative
    // (MirrorCameraCore NextZoom: distance x 1.0015^dz), so a bare notch moved the camera by 0.15 %, and the wrong way.
    if (const auto id = FindSlot(slot)) g_api->Zoom(id, wheel * -100.0f, u, v);
}

void Hint(std::string_view slot, const char* key, const char* value) {
    if (!g_api) return;
    if (const auto id = FindSlot(slot)) g_api->SetHint(id, key, value ? value : "");
}

void RefreshActor(RE::FormID actor) {
    if (!g_api) return;
    for (const auto& [id, v] : g_views)
        if (v.actor == actor) g_api->Refresh(id);
}

bool RequestPortrait(RE::FormID actor, std::uint32_t width, std::uint32_t height, bool faceOn, PortraitFn done) {
    if (!g_api || !actor || !width || !height || !GB_PHANTASM_HAS(g_api, RequestStillHinted)) return false;
    // Hearth light, a slight turn: the renderer's defaults. `aim`/`zoom` are Portrait-only hints since 1.1.0 (ignored before).
    const char* hints = faceOn ? "aim=face;zoom=1" : nullptr;
    std::uint32_t req = 0;
    const auto r = g_api->RequestStillHinted(g_client, actor, width, height, abi::Framing::Portrait, hints, &OnStill, nullptr, &req);
    if (r != abi::Result::Ok) {
        spdlog::warn("phantasm: portrait of {:08X} refused ({})", actor, static_cast<int>(r));
        return false;
    }
    g_stills[req] = PendingStill{std::move(done)};
    return true;
}

bool RequestCutout(RE::FormID actor, std::uint32_t width, std::uint32_t height, PortraitFn done) {
    if (!g_api || !actor || !width || !height || !GB_PHANTASM_HAS(g_api, RequestStillHinted)) return false;
    // The whole figure on his own: his standing idle, a neutral face, Phantasm's default light, what he carries.
    std::uint32_t req = 0;
    const auto r = g_api->RequestStillHinted(g_client, actor, width, height, abi::Framing::Cutout, "weapons=on", &OnStill, nullptr, &req);
    if (r != abi::Result::Ok) {
        spdlog::warn("phantasm: cutout of {:08X} refused ({})", actor, static_cast<int>(r));
        return false;
    }
    g_stills[req] = PendingStill{std::move(done)};
    return true;
}

}  // namespace grudge::phantasm
