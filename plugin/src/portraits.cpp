// Portraits of the people Grudgeborn knows, taken during play with Phantasm and kept per save.
//
// When a known person (a sim Person linked to a loaded actor) is within fPortraitRange of the player, Phantasm takes a
// head-and-shoulders still and a full standing figure (Cutout) of him, for the menu's character lineup when he is too
// far for a live view. Each is written as two PNGs under My Games/.../SKSE/Grudgeborn/Portraits/<world>/: the picture
// and the same picture blacked out. The save's co-save record names the files each person has, so every save
// shows the portraits taken by the time it was made. A new portrait replaces the old one when his tier, outfit or
// scars change, or after 30 game days.
// The player has *seen* someone once he met him (sim: metPlayer or an encounter) or had him in line of sight within
// fSeenRange. Until then the menu gets his silhouette (his own picture from Phantasm, blacked out), the look of a locked
// character. No picture of him (never near the player while loaded, only heard of): nothing; Grudgeborn draws no
// stand-in of its own.
#include "state.h"

#include "gb/calendar.h"

#include <wincodec.h>
#include <wrl/client.h>

#include <cmath>
#include <fstream>
#pragma comment(lib, "windowscodecs.lib")

namespace grudge::portraits {
namespace {

constexpr std::uint32_t kVersion = 2;  // 2: the full figure (Cutout) beside the portrait
constexpr std::uint32_t kWidth = 256, kHeight = 320;
constexpr std::uint32_t kFigureWidth = 320, kFigureHeight = 640;
constexpr std::int64_t kRetakeHours = 24 * 30;
constexpr float kUnitsPerMetre = 70.0f;

struct Entry {
    std::string file;  // "<world>/<person>-<hour>" without ".png" / "-s.png"; empty: no picture yet
    std::uint8_t tier = 255;
    std::uint32_t outfit = 0;
    std::uint32_t scars = 0;
    std::int64_t taken = 0;
    bool seen = false;
    std::uint32_t figW = 0, figH = 0;  // the figure picture ("-figure.png"); 0: none yet (a v1 save)
    float standingPx = 0;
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

// One capture: the portrait and the full figure, asked for together (Phantasm shoots one actor's stills in a row
// from one loaded look) and written once both are in.
struct Capture {
    std::uint32_t person = 0;
    Entry next;
    std::uint32_t generation = 0;
    std::string name;
    phantasm::Portrait head, figure;
    int pending = 2;
    std::string failed;  // why a shot failed, "" if none
};

// Off the game thread: encode and write the four PNGs, then hand the result back to the game thread.
void WriteAsync(std::shared_ptr<Capture> c) {
    std::thread([c] {
        const HRESULT co = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        bool ok = false;
        try {
            const auto base = (Root() / c->next.file).string();
            std::filesystem::create_directories(std::filesystem::path(base).parent_path());
            const auto& h = c->head;
            const auto& f = c->figure;
            ok = WritePng(base + ".png", h.width, h.height, ToBgra(h.rgba, false)) && WritePng(base + "-s.png", h.width, h.height, ToBgra(h.rgba, true)) &&
                 WritePng(base + "-figure.png", f.width, f.height, ToBgra(f.rgba, false)) &&
                 WritePng(base + "-figure-s.png", f.width, f.height, ToBgra(f.rgba, true));
        } catch (const std::exception& ex) {
            spdlog::warn("portrait: {}", ex.what());
        }
        if (SUCCEEDED(co)) CoUninitialize();
        auto done = [c, ok] {
            g_inFlight = false;
            if (c->generation != g_generation) return;
            if (!ok) {
                spdlog::warn("portrait: could not write {} ({})", c->next.file, c->name);
                g_backoff[c->person] = std::chrono::steady_clock::now() + 5min;
                return;
            }
            auto& cur = g_entries[c->person];
            const bool seen = cur.seen || c->next.seen;
            cur = c->next;
            cur.seen = seen;
            cur.figW = c->figure.width;
            cur.figH = c->figure.height;
            cur.standingPx = c->figure.standingPx;
            spdlog::info("portrait: {} (person {}) -> {}.png and -figure.png{}", c->name, c->person, c->next.file, seen ? "" : ", unseen: silhouette");
        };
        if (auto* tasks = SKSE::GetTaskInterface()) tasks->AddTask(done);
        else g_inFlight = false;
    }).detach();
}

// A shot came back (or could not be asked for): once both are in, write them or give up for a while.
void Landed(const std::shared_ptr<Capture>& c) {
    if (--c->pending > 0) return;
    if (c->generation != g_generation) {
        g_inFlight = false;
        return;
    }
    if (!c->failed.empty() || c->head.rgba.empty() || c->figure.rgba.empty()) {
        g_inFlight = false;
        g_backoff[c->person] = std::chrono::steady_clock::now() + 60s;
        spdlog::info("portrait: {} not taken ({})", c->name, c->failed.empty() ? "empty" : c->failed);
        return;
    }
    WriteAsync(c);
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
        auto key = s.sim->portraitKey(a->GetFormID());
        if (!key) key = s.sim->followerKey(a->GetFormID());  // the Followers tab: his picture when he is too far to draw live
        if (!key || !key->person) continue;
        auto& e = g_entries[key->person];
        bool los = false;
        if (!e.seen && (key->met || (d < seenRange && player->HasLineOfSight(a.get(), los)))) e.seen = true;
        const bool stale = e.file.empty() || e.tier != key->tier || e.outfit != key->outfit || e.scars != key->scars ||
                           e.figW == 0 || hour - e.taken > kRetakeHours;
        if (!stale || d >= bestDist) continue;
        if (auto b = g_backoff.find(key->person); b != g_backoff.end() && now < b->second) continue;
        best = a.get();
        bestKey = *key;
        bestDist = d;
    }
    if (!best || g_inFlight) return;

    auto c = std::make_shared<Capture>();
    c->person = bestKey.person;
    c->next.tier = bestKey.tier;
    c->next.outfit = bestKey.outfit;
    c->next.scars = bestKey.scars;
    c->next.taken = hour;
    c->next.seen = g_entries[bestKey.person].seen;
    c->next.file = fmt::format("{:016X}/{}-{}", s.sim->worldSeed(), bestKey.person, hour);
    c->generation = g_generation;
    c->name = s.sim->nameFor(best->GetFormID()).value_or(best->GetDisplayFullName());
    auto take = [c](phantasm::Portrait& slot) {
        return [c, &slot](const phantasm::Portrait& p) {
            if (p.ok && !p.rgba.empty()) slot = p;
            else if (c->failed.empty()) c->failed = p.reason.empty() ? "failed" : p.reason;
            Landed(c);
        };
    };
    const bool headAsked = phantasm::RequestPortrait(best->GetFormID(), kWidth, kHeight, true, take(c->head));
    const bool figureAsked = headAsked && phantasm::RequestCutout(best->GetFormID(), kFigureWidth, kFigureHeight, take(c->figure));
    if (!headAsked) {
        g_backoff[c->person] = now + 60s;
        return;
    }
    g_inFlight = true;
    g_inFlightAt = now;
    if (!figureAsked) {
        c->failed = "cutout refused";
        Landed(c);  // the portrait's answer still comes and finishes the capture
    }
}

std::optional<Figure> FigureFor(std::uint32_t person, bool known) {
    const auto it = g_entries.find(person);
    if (it == g_entries.end() || it->second.file.empty() || !it->second.figW) return std::nullopt;
    const auto& e = it->second;
    Figure f;
    f.silhouette = !(known || e.seen);
    const std::string file = e.file + (f.silhouette ? "-figure-s.png" : "-figure.png");
    if (const auto u = g_urls.find(file); u != g_urls.end()) f.url = u->second;
    else {
        std::ifstream in(Root() / file, std::ios::binary);
        if (!in) return std::nullopt;  // the files were deleted
        const std::string bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        f.url = g_urls[file] = "data:image/png;base64," + Base64(bytes);
    }
    f.width = e.figW;
    f.height = e.figH;
    f.standingPx = e.standingPx;
    return f;
}

std::string ImageUrl(std::uint32_t person, bool known) {
    const auto it = g_entries.find(person);
    if (it == g_entries.end() || it->second.file.empty()) return {};
    const bool seen = known || it->second.seen;
    const std::string file = it->second.file + (seen ? ".png" : "-s.png");
    if (const auto u = g_urls.find(file); u != g_urls.end()) return u->second;
    std::ifstream in(Root() / file, std::ios::binary);
    if (!in) return {};  // the files were deleted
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
        s->WriteRecordData(&e.figW, sizeof(e.figW));
        s->WriteRecordData(&e.figH, sizeof(e.figH));
        s->WriteRecordData(&e.standingPx, sizeof(e.standingPx));
    }
}

bool Load(SKSE::SerializationInterface* s, std::uint32_t type, std::uint32_t version, std::uint32_t) {
    if (type != kRecord) return false;
    std::uint32_t n = 0;
    if ((version != 1 && version != kVersion) || !s->ReadRecordData(&n, sizeof(n))) return true;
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
        if (version >= 2 && (!s->ReadRecordData(&e.figW, sizeof(e.figW)) || !s->ReadRecordData(&e.figH, sizeof(e.figH)) ||
                             !s->ReadRecordData(&e.standingPx, sizeof(e.standingPx))))
            break;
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
