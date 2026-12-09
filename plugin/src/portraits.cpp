// Portraits of the people Grudgeborn knows, taken during play with Phantasm and kept per save.
//
// When a known person (a sim Person linked to a loaded actor) is within fPortraitRange of the player, Phantasm takes a
// head-and-shoulders still of him. It is written as two PNGs under My Games/.../SKSE/Grudgeborn/Portraits/<world>/:
// the picture and his black silhouette. The save's co-save record names the files each person has, so every save
// shows the portraits taken by the time it was made. A new portrait replaces the old one when his tier, outfit or
// scars change, or after 30 game days.
// The player has *seen* someone once he met him (sim: metPlayer or an encounter) or had him in line of sight within
// fSeenRange. Until then the menu gets his silhouette, the look of a locked character, and a generic black silhouette
// when no picture of him exists (never near the player while loaded, only heard of).
#include "state.h"

#include "gb/calendar.h"

#include <wincodec.h>
#include <wrl/client.h>

#include <cmath>
#include <fstream>
#pragma comment(lib, "windowscodecs.lib")

namespace grudge::portraits {
namespace {

constexpr std::uint32_t kVersion = 1;
constexpr std::uint32_t kWidth = 256, kHeight = 320;
constexpr std::int64_t kRetakeHours = 24 * 30;
constexpr float kUnitsPerMetre = 70.0f;

struct Entry {
    std::string file;  // "<world>/<person>-<hour>" without ".png" / "-s.png"; empty: no picture yet
    std::uint8_t tier = 255;
    std::uint32_t outfit = 0;
    std::uint32_t scars = 0;
    std::int64_t taken = 0;
    bool seen = false;
};
std::unordered_map<std::uint32_t, Entry> g_entries;  // by PersonId
std::unordered_map<std::string, std::string> g_urls;  // file -> data URL, read once
std::unordered_map<std::uint32_t, std::chrono::steady_clock::time_point> g_backoff;  // person -> next try
bool g_inFlight = false;
std::chrono::steady_clock::time_point g_inFlightAt;
std::uint32_t g_generation = 0;  // bumped on revert: results from before a load are dropped
int g_tick = 0;

std::filesystem::path Root() {
    auto dir = SKSE::log::log_directory();
    if (!dir) return {};
    return *dir / "Grudgeborn" / "Portraits";
}

std::int64_t NowHour() {
    auto* cal = RE::Calendar::GetSingleton();
    return gb::fromSkyrimHours(cal ? cal->GetHoursPassed() : 0.0f);
}

std::string Base64(const std::string& in) {
    static constexpr char k[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    out.reserve((in.size() + 2) / 3 * 4);
    std::size_t i = 0;
    for (; i + 2 < in.size(); i += 3) {
        const auto n = (std::uint8_t(in[i]) << 16) | (std::uint8_t(in[i + 1]) << 8) | std::uint8_t(in[i + 2]);
        out += k[n >> 18 & 63], out += k[n >> 12 & 63], out += k[n >> 6 & 63], out += k[n & 63];
    }
    if (i + 1 == in.size()) {
        const auto n = std::uint8_t(in[i]) << 16;
        out += k[n >> 18 & 63], out += k[n >> 12 & 63], out += "==";
    } else if (i + 2 == in.size()) {
        const auto n = (std::uint8_t(in[i]) << 16) | (std::uint8_t(in[i + 1]) << 8);
        out += k[n >> 18 & 63], out += k[n >> 12 & 63], out += k[n >> 6 & 63], out += '=';
    }
    return out;
}

const std::string& GenericSilhouette() {
    // Head and shoulders, flat black on transparent: someone only heard of.
    static const std::string url = "data:image/svg+xml;base64," +
        Base64("<svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 256 320'>"
               "<ellipse cx='128' cy='118' rx='54' ry='66' fill='#000'/>"
               "<path d='M20 320 C24 238 70 204 128 204 C186 204 232 238 236 320 Z' fill='#000'/></svg>");
    return url;
}

float ToLinear(float c) { return c <= 0.04045f ? c / 12.92f : std::pow((c + 0.055f) / 1.055f, 2.4f); }
float ToSrgb(float c) { return c <= 0.0031308f ? c * 12.92f : 1.055f * std::pow(c, 1.0f / 2.4f) - 0.055f; }

// Phantasm's Portrait: sRGB of (linear colour x alpha) on transparent black. PNG wants straight alpha, so divide the
// alpha out in linear light. Returns BGRA for WIC; `black` keeps only the alpha (the silhouette).
std::vector<std::uint8_t> ToBgra(const std::vector<std::uint8_t>& rgba, bool black) {
    static const auto lut = [] {
        std::array<float, 256> t{};
        for (int i = 0; i < 256; ++i) t[i] = ToLinear(i / 255.0f);
        return t;
    }();
    std::vector<std::uint8_t> out(rgba.size());
    for (std::size_t i = 0; i + 3 < rgba.size(); i += 4) {
        const std::uint8_t a = rgba[i + 3];
        out[i + 3] = a;
        if (black || a == 0) {
            out[i] = out[i + 1] = out[i + 2] = 0;
            continue;
        }
        const float inv = 255.0f / a;
        for (int c = 0; c < 3; ++c) {
            const float lin = std::min(1.0f, lut[rgba[i + c]] * inv);
            out[i + 2 - c] = static_cast<std::uint8_t>(std::lround(ToSrgb(lin) * 255.0f));  // RGB -> BGR
        }
    }
    return out;
}

bool WritePng(const std::filesystem::path& path, std::uint32_t w, std::uint32_t h, const std::vector<std::uint8_t>& bgra) {
    using Microsoft::WRL::ComPtr;
    ComPtr<IWICImagingFactory> factory;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory)))) return false;
    ComPtr<IWICStream> stream;
    ComPtr<IWICBitmapEncoder> enc;
    ComPtr<IWICBitmapFrameEncode> frame;
    ComPtr<IPropertyBag2> props;
    if (FAILED(factory->CreateStream(&stream)) || FAILED(stream->InitializeFromFilename(path.c_str(), GENERIC_WRITE)) ||
        FAILED(factory->CreateEncoder(GUID_ContainerFormatPng, nullptr, &enc)) || FAILED(enc->Initialize(stream.Get(), WICBitmapEncoderNoCache)) ||
        FAILED(enc->CreateNewFrame(&frame, &props)) || FAILED(frame->Initialize(props.Get())) || FAILED(frame->SetSize(w, h)))
        return false;
    WICPixelFormatGUID fmt = GUID_WICPixelFormat32bppBGRA;
    if (FAILED(frame->SetPixelFormat(&fmt)) || fmt != GUID_WICPixelFormat32bppBGRA) return false;
    if (FAILED(frame->WritePixels(h, w * 4, static_cast<UINT>(bgra.size()), const_cast<BYTE*>(bgra.data())))) return false;
    return SUCCEEDED(frame->Commit()) && SUCCEEDED(enc->Commit());
}

// Off the game thread: encode and write both PNGs, then hand the result back to the game thread.
void WriteAsync(phantasm::Portrait pic, std::uint32_t person, Entry e, std::uint32_t generation, std::string name) {
    std::thread([pic = std::move(pic), person, e = std::move(e), generation, name = std::move(name)]() mutable {
        const HRESULT co = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        bool ok = false;
        try {
            const auto base = Root() / e.file;
            std::filesystem::create_directories(base.parent_path());
            ok = WritePng(base.string() + ".png", pic.width, pic.height, ToBgra(pic.rgba, false)) &&
                 WritePng(base.string() + "-s.png", pic.width, pic.height, ToBgra(pic.rgba, true));
        } catch (const std::exception& ex) {
            spdlog::warn("portrait: {}", ex.what());
        }
        if (SUCCEEDED(co)) CoUninitialize();
        auto done = [person, e, generation, ok, name] {
            g_inFlight = false;
            if (generation != g_generation) return;
            if (!ok) {
                spdlog::warn("portrait: could not write {} ({})", e.file, name);
                g_backoff[person] = std::chrono::steady_clock::now() + 5min;
                return;
            }
            auto& cur = g_entries[person];
            const bool seen = cur.seen || e.seen;
            cur = e;
            cur.seen = seen;
            spdlog::info("portrait: {} (person {}) -> {}.png{}", name, person, e.file, seen ? "" : ", unseen: silhouette");
        };
        if (auto* tasks = SKSE::GetTaskInterface()) tasks->AddTask(done);
        else g_inFlight = false;
    }).detach();
}

}  // namespace

void Tick() {
    if (++g_tick % 2) return;  // the ticker runs twice a second
    const auto& set = phantasm::GetSettings();
    auto& s = S();
    auto* player = RE::PlayerCharacter::GetSingleton();
    auto* lists = RE::ProcessLists::GetSingleton();
    if (!set.portraits || !phantasm::Available() || !s.worldReady || !s.sim || !player || !lists) return;
    const auto now = std::chrono::steady_clock::now();
    if (g_inFlight && now - g_inFlightAt > 30s) g_inFlight = false;  // a still that never answered
    const float range = set.portraitRange * kUnitsPerMetre, seenRange = set.seenRange * kUnitsPerMetre;
    const std::int64_t hour = NowHour();
    RE::Actor* best = nullptr;
    gb::PortraitKey bestKey{};
    float bestDist = range;
    for (auto& handle : lists->highActorHandles) {
        auto a = handle.get();
        if (!a || a->IsPlayerRef() || a->IsDead() || !a->Is3DLoaded()) continue;
        const float d = a->GetPosition().GetDistance(player->GetPosition());
        if (d > range) continue;
        const auto key = s.sim->portraitKey(a->GetFormID());
        if (!key || !key->person) continue;
        auto& e = g_entries[key->person];
        bool los = false;
        if (!e.seen && (key->met || (d < seenRange && player->HasLineOfSight(a.get(), los)))) e.seen = true;
        const bool stale = e.file.empty() || e.tier != key->tier || e.outfit != key->outfit || e.scars != key->scars ||
                           hour - e.taken > kRetakeHours;
        if (!stale || d >= bestDist) continue;
        if (auto b = g_backoff.find(key->person); b != g_backoff.end() && now < b->second) continue;
        best = a.get();
        bestKey = *key;
        bestDist = d;
    }
    if (!best || g_inFlight) return;

    Entry next;
    next.tier = bestKey.tier;
    next.outfit = bestKey.outfit;
    next.scars = bestKey.scars;
    next.taken = hour;
    next.seen = g_entries[bestKey.person].seen;
    next.file = fmt::format("{:016X}/{}-{}", s.sim->worldSeed(), bestKey.person, hour);
    const auto person = bestKey.person;
    const auto generation = g_generation;
    const std::string name = s.sim->nameFor(best->GetFormID()).value_or(best->GetDisplayFullName());
    const bool asked = phantasm::RequestPortrait(best->GetFormID(), kWidth, kHeight, true, [person, next, generation, name](const phantasm::Portrait& p) {
        if (generation != g_generation) {
            g_inFlight = false;
            return;
        }
        if (!p.ok || p.rgba.empty()) {
            g_inFlight = false;
            g_backoff[person] = std::chrono::steady_clock::now() + 60s;
            spdlog::info("portrait: {} not taken ({})", name, p.reason);
            return;
        }
        WriteAsync(p, person, next, generation, name);
    });
    if (asked) {
        g_inFlight = true;
        g_inFlightAt = now;
    } else {
        g_backoff[person] = now + 60s;
    }
}

std::string ImageUrl(std::uint32_t person, bool known) {
    const auto it = g_entries.find(person);
    if (it == g_entries.end() || it->second.file.empty()) return GenericSilhouette();
    const bool seen = known || it->second.seen;
    const std::string file = it->second.file + (seen ? ".png" : "-s.png");
    if (const auto u = g_urls.find(file); u != g_urls.end()) return u->second;
    std::ifstream in(Root() / file, std::ios::binary);
    if (!in) return GenericSilhouette();  // the files were deleted: the menu falls back
    const std::string bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    return g_urls[file] = "data:image/png;base64," + Base64(bytes);
}

bool Seen(std::uint32_t person) {
    const auto it = g_entries.find(person);
    return it != g_entries.end() && it->second.seen;
}

bool HasPicture(std::uint32_t person) {
    const auto it = g_entries.find(person);
    return it != g_entries.end() && !it->second.file.empty();
}

void Save(SKSE::SerializationInterface* s) {
    if (g_entries.empty() || !s->OpenRecord(kRecord, kVersion)) return;
    const auto n = static_cast<std::uint32_t>(g_entries.size());
    s->WriteRecordData(&n, sizeof(n));
    for (const auto& [person, e] : g_entries) {
        const std::uint8_t seen = e.seen ? 1 : 0;
        const auto len = static_cast<std::uint16_t>(std::min<std::size_t>(e.file.size(), 0xFFFF));
        s->WriteRecordData(&person, sizeof(person));
        s->WriteRecordData(&e.tier, sizeof(e.tier));
        s->WriteRecordData(&e.outfit, sizeof(e.outfit));
        s->WriteRecordData(&e.scars, sizeof(e.scars));
        s->WriteRecordData(&e.taken, sizeof(e.taken));
        s->WriteRecordData(&seen, sizeof(seen));
        s->WriteRecordData(&len, sizeof(len));
        s->WriteRecordData(e.file.data(), len);
    }
}

bool Load(SKSE::SerializationInterface* s, std::uint32_t type, std::uint32_t version, std::uint32_t) {
    if (type != kRecord) return false;
    std::uint32_t n = 0;
    if (version != kVersion || !s->ReadRecordData(&n, sizeof(n))) return true;
    for (std::uint32_t i = 0; i < n; ++i) {
        std::uint32_t person = 0;
        Entry e;
        std::uint8_t seen = 0;
        std::uint16_t len = 0;
        if (!s->ReadRecordData(&person, sizeof(person)) || !s->ReadRecordData(&e.tier, sizeof(e.tier)) ||
            !s->ReadRecordData(&e.outfit, sizeof(e.outfit)) || !s->ReadRecordData(&e.scars, sizeof(e.scars)) ||
            !s->ReadRecordData(&e.taken, sizeof(e.taken)) || !s->ReadRecordData(&seen, sizeof(seen)) || !s->ReadRecordData(&len, sizeof(len)))
            break;
        e.file.resize(len);
        if (len && s->ReadRecordData(e.file.data(), len) != len) break;
        e.seen = seen != 0;
        g_entries[person] = std::move(e);
    }
    spdlog::info("portraits: {} people in this save ({} with a picture)", g_entries.size(),
                 std::ranges::count_if(g_entries, [](const auto& kv) { return !kv.second.file.empty(); }));
    return true;
}

void Revert() {
    g_entries.clear();
    g_backoff.clear();
    g_inFlight = false;
    ++g_generation;
}

}  // namespace grudge::portraits
