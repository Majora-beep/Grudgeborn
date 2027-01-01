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
// People the player knows are pictured from sixteen sides in one go ("-figure.png" and "-t01.png" .. "-t15.png"), so the
// menu can turn them round while they are away. Phantasm keeps no look of someone it only took stills of.
// The papers show faces drawn from these portraits (Sketches): "<portrait>-sketch.png", made the first time a paper asks.
#include "state.h"

#include "gb/calendar.h"
#include "gb/follower.h"
#include "gb/minds.h"
#include "gb/sketch.h"

#include <wincodec.h>
#include <wrl/client.h>

#include <cmath>
#include <fstream>
#include <unordered_set>
#pragma comment(lib, "windowscodecs.lib")

namespace grudge::portraits {
namespace {

constexpr std::uint32_t kVersion = 4;  // 2: the full figure (Cutout) beside the portrait; 3: how many go round him; 4: no blood in it
constexpr std::uint32_t kWidth = 256, kHeight = 320;
constexpr std::uint32_t kFigureWidth = 400, kFigureHeight = 640;  // the shape of Phantasm's own shot
constexpr std::uint32_t kTurns = 16;  // pictures going round someone, 22.5 degrees apart
constexpr std::size_t kTurnedPeople = 80;  // people of one world whose other sides are kept on disk (some 1.5 MB each)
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
    std::uint8_t turns = 0;  // pictures round him, the figure picture the first; 0: only that one
    bool clean = false;      // taken since blood is kept out (0.1.8)
};
// Where the figure stands in his picture. empty: nobody in it; cut: he runs out of it broadside (a creature too big).
struct Box {
    std::uint32_t top = 0, bottom = 0, left = 0, right = 0;
    bool empty = true, cut = false;
};
std::unordered_map<std::string, Box> g_boxes;  // figure file -> its box
std::unordered_map<std::uint32_t, Entry> g_entries;  // by PersonId
std::unordered_map<std::string, std::string> g_urls;  // file -> data URL, read once
std::unordered_map<std::string, std::string> g_sketchUrls;  // portrait file + ink -> data URL ("": can't be drawn from)
std::unordered_map<std::uint32_t, std::chrono::steady_clock::time_point> g_backoff;  // person -> next try
bool g_inFlight = false;
std::chrono::steady_clock::time_point g_inFlightAt;
std::chrono::steady_clock::time_point g_nextMet;  // people met (minds.h) one at a time, with a pause: a town has many
// Phantasm gathers someone's whole look in one frame, which can be felt (23-70 ms, measured). So nobody is pictured twice
// where once will do: the first picture waits a little for him to stand still in the player's sight, and two people never
// come right after each other.
constexpr auto kBetween = 4s;      // from one person to the next
constexpr auto kWaitToStand = 12s; // then he is pictured as he is: nobody goes without
constexpr auto kAgain = 60s;       // the same one, at the soonest
std::chrono::steady_clock::time_point g_nextAny;
std::unordered_map<std::uint32_t, std::chrono::steady_clock::time_point> g_waiting;  // no picture yet, and not standing in sight: since when
std::uint32_t g_generation = 0;  // bumped on revert: results from before a load are dropped
int g_tick = 0;
std::unordered_set<std::uint32_t> g_caught;  // pictured on the move or at something, for want of better: again once he stands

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

// Of a 4-byte-a-pixel picture with its alpha last. Fainter than a tenth is haze, not him.
Box BoxOf(const std::vector<std::uint8_t>& px, std::uint32_t w, std::uint32_t h) {
    Box b;
    if (!w || !h || px.size() < static_cast<std::size_t>(w) * h * 4) return b;
    b.top = h, b.left = w;
    std::uint32_t onTop = 0, onLeft = 0, onRight = 0, all = 0;
    for (std::uint32_t y = 0; y < h; ++y)
        for (std::uint32_t x = 0; x < w; ++x) {
            if (px[(static_cast<std::size_t>(y) * w + x) * 4 + 3] <= 25) continue;
            ++all;
            b.top = std::min(b.top, y), b.bottom = y;
            b.left = std::min(b.left, x), b.right = std::max(b.right, x);
            onTop += y == 0, onLeft += x == 0, onRight += x + 1 == w;
        }
    b.empty = all < w * h / 200;
    b.cut = onTop * 2 > w || onLeft * 2 > h || onRight * 2 > h;  // a staff or a bow reaching the edge is not that
    return b;
}

bool EncodePng(IWICImagingFactory* factory, IStream* stream, std::uint32_t w, std::uint32_t h, const std::vector<std::uint8_t>& bgra) {
    using Microsoft::WRL::ComPtr;
    ComPtr<IWICBitmapEncoder> enc;
    ComPtr<IWICBitmapFrameEncode> frame;
    ComPtr<IPropertyBag2> props;
    if (FAILED(factory->CreateEncoder(GUID_ContainerFormatPng, nullptr, &enc)) || FAILED(enc->Initialize(stream, WICBitmapEncoderNoCache)) ||
        FAILED(enc->CreateNewFrame(&frame, &props)) || FAILED(frame->Initialize(props.Get())) || FAILED(frame->SetSize(w, h)))
        return false;
    WICPixelFormatGUID fmt = GUID_WICPixelFormat32bppBGRA;
    if (FAILED(frame->SetPixelFormat(&fmt)) || fmt != GUID_WICPixelFormat32bppBGRA) return false;
    if (FAILED(frame->WritePixels(h, w * 4, static_cast<UINT>(bgra.size()), const_cast<BYTE*>(bgra.data())))) return false;
    return SUCCEEDED(frame->Commit()) && SUCCEEDED(enc->Commit());
}

Microsoft::WRL::ComPtr<IWICImagingFactory> Wic() {
    Microsoft::WRL::ComPtr<IWICImagingFactory> factory;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory)))) return nullptr;
    return factory;
}

bool WritePng(const std::filesystem::path& path, std::uint32_t w, std::uint32_t h, const std::vector<std::uint8_t>& bgra) {
    const auto factory = Wic();
    Microsoft::WRL::ComPtr<IWICStream> stream;
    return factory && SUCCEEDED(factory->CreateStream(&stream)) && SUCCEEDED(stream->InitializeFromFilename(path.c_str(), GENERIC_WRITE)) &&
           EncodePng(factory.Get(), stream.Get(), w, h, bgra);
}

// The same as a data: URL, without a file.
std::string PngUrl(std::uint32_t w, std::uint32_t h, const std::vector<std::uint8_t>& bgra) {
    const auto factory = Wic();
    Microsoft::WRL::ComPtr<IStream> mem;
    STATSTG st{};
    if (!factory || FAILED(CreateStreamOnHGlobal(nullptr, TRUE, &mem)) || !EncodePng(factory.Get(), mem.Get(), w, h, bgra) ||
        FAILED(mem->Stat(&st, STATFLAG_NONAME)) || FAILED(mem->Seek({}, STREAM_SEEK_SET, nullptr)))
        return {};
    std::string bytes(static_cast<std::size_t>(st.cbSize.QuadPart), '\0');
    ULONG got = 0;
    if (FAILED(mem->Read(bytes.data(), static_cast<ULONG>(bytes.size()), &got)) || got != bytes.size()) return {};
    return "data:image/png;base64," + Base64(bytes);
}

struct Picture {
    std::uint32_t width = 0, height = 0;
    std::vector<std::uint8_t> bgra;  // straight alpha; empty: not there, or not whole
};
Picture ReadPng(const std::filesystem::path& path) {
    using Microsoft::WRL::ComPtr;
    std::error_code ec;
    if (!std::filesystem::exists(path, ec)) return {};
    const auto factory = Wic();
    ComPtr<IWICBitmapDecoder> dec;
    ComPtr<IWICBitmapFrameDecode> frame;
    ComPtr<IWICFormatConverter> conv;
    Picture p;
    if (!factory || FAILED(factory->CreateDecoderFromFilename(path.c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnDemand, &dec)) ||
        FAILED(dec->GetFrame(0, &frame)) || FAILED(factory->CreateFormatConverter(&conv)) ||
        FAILED(conv->Initialize(frame.Get(), GUID_WICPixelFormat32bppBGRA, WICBitmapDitherTypeNone, nullptr, 0.0, WICBitmapPaletteTypeCustom)) ||
        FAILED(conv->GetSize(&p.width, &p.height)) || !p.width || !p.height || p.width > 4096 || p.height > 4096)
        return {};
    p.bgra.resize(static_cast<std::size_t>(p.width) * p.height * 4);
    if (FAILED(conv->CopyPixels(nullptr, p.width * 4, static_cast<UINT>(p.bgra.size()), p.bgra.data()))) return {};
    return p;
}

// The drawing of one portrait, in this ink, as a data: URL: from its file, or drawn now and written there. "" when the
// portrait is gone or nothing can be drawn from it. Off the game thread (a drawing takes most of a second).
std::string SketchUrl(const std::string& file, std::uint32_t person, bool scaly, std::uint32_t ink) {
    const auto path = Root() / (file + "-sketch.png");
    Picture p = ReadPng(path);
    if (p.bgra.empty()) {
        const Picture face = ReadPng(Root() / (file + ".png"));
        if (face.bgra.empty()) return {};
        const auto s = gb::drawSketch(face.bgra, static_cast<int>(face.width), static_cast<int>(face.height), person, { .scaly = scaly });
        if (s.ink.empty()) return {};
        p.width = static_cast<std::uint32_t>(s.width);
        p.height = static_cast<std::uint32_t>(s.height);
        p.bgra.assign(s.ink.size() * 4, 0);  // the file holds black: how much charcoal lies there is its alpha
        for (std::size_t i = 0; i < s.ink.size(); ++i) p.bgra[i * 4 + 3] = s.ink[i];
        if (!WritePng(path, p.width, p.height, p.bgra)) spdlog::warn("portrait: could not write {}-sketch.png", file);
        else spdlog::info("portrait: person {} drawn for the papers -> {}-sketch.png", person, file);
    }
    for (std::size_t i = 0; i + 3 < p.bgra.size(); i += 4) {
        p.bgra[i] = static_cast<std::uint8_t>(ink);
        p.bgra[i + 1] = static_cast<std::uint8_t>(ink >> 8);
        p.bgra[i + 2] = static_cast<std::uint8_t>(ink >> 16);
    }
    return PngUrl(p.width, p.height, p.bgra);
}

// One capture: the portrait and the full figure, asked for together (Phantasm shoots one actor's stills in a row
// from one loaded look) and written once both are in.
struct Capture {
    std::uint32_t person = 0;
    Entry next;
    std::uint32_t generation = 0;
    std::string name;
    phantasm::Portrait head, figure;
    std::array<phantasm::Portrait, kTurns - 1> round;  // his other sides
    int pending = 2;
    bool turned = false;  // his other sides were asked for
    bool figureOnly = false;  // someone met in the street: the menu shows him standing, never his face alone or blacked out
    Box box;
    std::string failed;  // why a shot failed, "" if none
};

// The other sides are the bulk of what is on disk: a world keeps those of the people pictured last. Whoever loses them
// still has his one picture, and is taken again when the player next stands near him.
void Prune(const std::filesystem::path& dir) {
    std::error_code ec;
    std::vector<std::pair<std::filesystem::file_time_type, std::string>> sets;
    for (const auto& f : std::filesystem::directory_iterator(dir, ec))
        if (const auto n = f.path().filename().string(); n.ends_with("-t01.png")) sets.emplace_back(f.last_write_time(ec), n.substr(0, n.size() - 8));
    if (sets.size() <= kTurnedPeople) return;
    std::ranges::sort(sets);
    for (std::size_t i = 0; i + kTurnedPeople < sets.size(); ++i)
        for (std::uint32_t t = 1; t < kTurns; ++t) std::filesystem::remove(dir / fmt::format("{}-t{:02}.png", sets[i].second, t), ec);
}

void GiveUp(const Capture& c) {
    g_backoff[c.person] = std::chrono::steady_clock::now() + (c.box.cut ? 60min : 1min);
    spdlog::info("portrait: {} not taken ({})", c.name, c.failed.empty() ? "empty" : c.failed);
}

// Off the game thread: encode and write the four PNGs, then hand the result back to the game thread.
void WriteAsync(std::shared_ptr<Capture> c) {
    std::thread([c] {
        SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);  // sixteen pictures to pack, while the game runs
        const HRESULT co = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        bool ok = false;
        c->box = BoxOf(c->figure.rgba, c->figure.width, c->figure.height);
        if (c->box.empty) c->failed = "no one in the picture";  // he was not drawn yet, or unseen by magic
        else if (c->box.cut) c->failed = "too big for the picture";
        if (c->failed.empty()) try {
            const auto base = (Root() / c->next.file).string();
            std::filesystem::create_directories(std::filesystem::path(base).parent_path());
            const auto& h = c->head;
            const auto& f = c->figure;
            if (c->figureOnly) ok = WritePng(base + "-figure.png", f.width, f.height, ToBgra(f.rgba, false));
            else ok = WritePng(base + ".png", h.width, h.height, ToBgra(h.rgba, false)) && WritePng(base + "-s.png", h.width, h.height, ToBgra(h.rgba, true)) &&
                 WritePng(base + "-figure.png", f.width, f.height, ToBgra(f.rgba, false)) &&
                 WritePng(base + "-figure-s.png", f.width, f.height, ToBgra(f.rgba, true));
            // His other sides, all or none: a gap would jump.
            if (ok && c->turned && std::ranges::all_of(c->round, [&](const auto& p) { return p.width == f.width && p.height == f.height && !p.rgba.empty(); })) {
                bool all = true;
                for (std::size_t i = 0; all && i < c->round.size(); ++i)
                    all = WritePng(base + fmt::format("-t{:02}.png", i + 1), f.width, f.height, ToBgra(c->round[i].rgba, false));
                if (all) c->next.turns = static_cast<std::uint8_t>(kTurns);
                Prune(std::filesystem::path(base).parent_path());
            }
        } catch (const std::exception& ex) {
            spdlog::warn("portrait: {}", ex.what());
        }
        if (SUCCEEDED(co)) CoUninitialize();
        auto done = [c, ok] {
            g_inFlight = false;
            if (c->generation != g_generation) return;
            if (!c->failed.empty()) return GiveUp(*c);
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
            g_urls.erase(cur.file + ".png"), g_urls.erase(cur.file + "-figure.png");  // taken twice in one hour: the same names
            g_urls.erase(cur.file + "-s.png"), g_urls.erase(cur.file + "-figure-s.png");
            g_boxes[cur.file + "-figure.png"] = c->box;
            g_waiting.erase(c->person);
            g_backoff[c->person] = std::chrono::steady_clock::now() + (c->turned && !cur.turns ? std::chrono::seconds(10min) : kAgain);
            spdlog::info("portrait: {} (person {}) -> {}.png and -figure.png{}{}", c->name, c->person, c->next.file, cur.turns ? ", from every side" : "",
                         seen ? "" : ", unseen: silhouette");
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
    if (!c->failed.empty() || (c->head.rgba.empty() && !c->figureOnly) || c->figure.rgba.empty()) {
        g_inFlight = false;
        GiveUp(*c);
        return;
    }
    WriteAsync(c);
}

// A picture from before 0.1.8 with a man's blood on him, by its red: nothing else in the game is so red, bar a dyed
// kilt, whose wearer waits for a new picture too. Of 628 pictures looked at, 44 were over the line (2026-12-26).
bool ShowsBlood(const std::string& file) {
    static std::unordered_map<std::string, bool> known;
    if (const auto it = known.find(file); it != known.end()) return it->second;
    const HRESULT co = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    const Picture p = ReadPng(Root() / file);
    if (SUCCEEDED(co)) CoUninitialize();
    std::size_t him = 0, red = 0;
    for (std::size_t i = 0; i + 3 < p.bgra.size(); i += 4) {
        const int b = p.bgra[i], g = p.bgra[i + 1], r = p.bgra[i + 2];
        if (p.bgra[i + 3] <= 128) continue;
        ++him;
        if (r > 60 && g * 5 < r && b * 10 < r * 3) ++red;
    }
    return known[file] = red * 500 > him;
}
bool Spoiled(const Entry& e) { return !e.clean && !e.file.empty() && (ShowsBlood(e.file + ".png") || ShowsBlood(e.file + "-figure.png")); }

// The figure picture's box; read from the file once for pictures of an earlier session.
const Box& BoxFor(const Entry& e) {
    const std::string file = e.file + "-figure.png";
    if (const auto it = g_boxes.find(file); it != g_boxes.end()) return it->second;
    const HRESULT co = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    const Picture p = ReadPng(Root() / file);
    if (SUCCEEDED(co)) CoUninitialize();
    Box b = BoxOf(p.bgra, p.width, p.height);
    if (p.bgra.empty() && e.figW && e.figH) b = { 0, e.figH - 1, 0, e.figW - 1, false, false };  // not read: all of it, so none of him is cut
    return g_boxes[file] = b;
}

}  // namespace

bool TooBig(const RE::Actor* a) {
    constexpr RE::FormID kActorTypeDragon = 0x00035D59;
    const auto* race = a ? a->GetRace() : nullptr;
    return race && (race->HasKeywordID(kActorTypeDragon) || race->data.raceSize == RE::RACE_SIZE::kExtraLarge);
}

void Tick() {
    if (++g_tick % 2) return;  // the ticker runs twice a second
    const auto& set = phantasm::GetSettings();
    auto& s = S();
    auto* player = RE::PlayerCharacter::GetSingleton();
    auto* lists = RE::ProcessLists::GetSingleton();
    if (!set.portraits || !phantasm::Available() || !s.worldReady || !s.sim || !player || !lists) return;
    const auto now = std::chrono::steady_clock::now();
    if (g_inFlight && now - g_inFlightAt > 60s) g_inFlight = false;  // a still that never answered
    const float range = set.portraitRange * kUnitsPerMetre, seenRange = set.seenRange * kUnitsPerMetre;
    const std::int64_t hour = NowHour();
    RE::Actor* best = nullptr;
    gb::PortraitKey bestKey{};
    float bestDist = range;
    bool bestMet = false, bestTurned = false;
    const bool peace = !player->IsInCombat();
    const bool metToo = now >= g_nextMet && peace;
    for (auto& handle : lists->highActorHandles) {
        auto a = handle.get();
        if (!a || a->IsPlayerRef() || a->IsDead() || !a->Is3DLoaded()) continue;
        const float d = a->GetPosition().GetDistance(player->GetPosition());
        if (d > range) continue;
        auto key = s.sim->portraitKey(a->GetFormID());
        if (!key) key = s.sim->followerKey(a->GetFormID());  // the Followers tab: his picture when he is too far to draw live
        bool met = false;
        if (!key && metToo) met = (key = s.sim->mindKey(a->GetFormID())).has_value();  // "People you've met": the same
        if (!key || !key->person || TooBig(a.get())) continue;
        // The look he is drawn with when he is far away, or dead. In a fight too, the first time: he may not live to the end of it.
        if (peace || !standins::Knows(key->person)) standins::Learn(key->person, a.get());
        auto& e = g_entries[key->person];
        bool los = false;
        if (!e.seen && (key->met || (d < seenRange && player->HasLineOfSight(a.get(), los)))) e.seen = true;
        // Phantasm shows his live pose when it finds no idle of his to play: a man in mid-step stayed so in the menu for good.
        const bool up = liveview::Standing(a.get());
        if (!up && !e.file.empty() && e.tier == key->tier && e.outfit == key->outfit) continue;  // he has a picture: wait till he stands
        const bool stale = e.file.empty() || e.tier != key->tier || e.outfit != key->outfit || e.scars != key->scars ||
                           e.figW == 0 || (up && g_caught.contains(key->person)) || (peace && e.seen && !e.turns) || hour - e.taken > kRetakeHours ||
                           (!e.clean && peace);  // (up, or he had been passed over above)
        if (!stale || (best && met && !bestMet) || (d >= bestDist && !(bestMet && !met))) continue;  // the world's own people first
        if (auto b = g_backoff.find(key->person); b != g_backoff.end() && now < b->second) continue;
        // In a fight he is taken as he is: he may not live to the end of it.
        if (peace && e.file.empty() && !(up && e.seen) && now - g_waiting.try_emplace(key->person, now).first->second < kWaitToStand) continue;
        if (e.clean && !e.file.empty() && phantasm::Bloody(a->GetFormID())) continue;  // he has one: wait till he is clean, not wipe him in the player's sight
        best = a.get();
        bestKey = *key;
        bestDist = d;
        bestMet = met;
        bestTurned = peace && e.seen;  // someone still black in the menu does not turn
    }
    if (!best || g_inFlight || now < g_nextAny) return;
    g_nextAny = now + kBetween;

    auto c = std::make_shared<Capture>();
    c->person = bestKey.person;
    if (liveview::Standing(best)) g_caught.erase(c->person);
    else g_caught.insert(c->person);
    c->next.tier = bestKey.tier;
    c->next.outfit = bestKey.outfit;
    c->next.scars = bestKey.scars;
    c->next.taken = hour;
    c->next.clean = true;
    c->next.seen = g_entries[bestKey.person].seen;
    c->next.file = fmt::format("{:016X}/{}-{}", s.sim->worldSeed(), bestKey.person, hour);
    c->generation = g_generation;
    c->name = s.sim->nameFor(best->GetFormID()).value_or(people::Shown(best));
    auto take = [c](phantasm::Portrait& slot) {
        return [c, &slot](const phantasm::Portrait& p) {
            if (p.ok && !p.rgba.empty()) slot = p;
            else if (c->failed.empty()) c->failed = p.reason.empty() ? "failed" : p.reason;
            Landed(c);
        };
    };
    c->figureOnly = bestMet;
    // His other sides, after the pictures that matter: Phantasm shoots one actor's stills in a row from one loaded look,
    // a frame or two each. One that fails costs him only the turning.
    const auto round = [&] {
        if (!bestTurned) return;
        c->turned = true;
        for (std::uint32_t i = 1; i < kTurns; ++i) {
            ++c->pending;
            if (!phantasm::RequestCutout(best->GetFormID(), kFigureWidth, kFigureHeight, [c, i](const phantasm::Portrait& p) {
                    if (p.ok) c->round[i - 1] = p;
                    Landed(c);
                }, 360.0f / kTurns * i)) {
                --c->pending;
                break;
            }
        }
    };
    if (bestMet) {
        c->pending = 1;
        g_nextMet = now + 4s;
        if (!phantasm::RequestCutout(best->GetFormID(), kFigureWidth, kFigureHeight, take(c->figure))) {
            g_backoff[c->person] = now + 60s;
            return;
        }
        g_inFlight = true;
        g_inFlightAt = now;
        round();
        return;
    }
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
        return;
    }
    round();
}

std::optional<Figure> FigureFor(std::uint32_t person, bool known) {
    const auto it = g_entries.find(person);
    if (it == g_entries.end() || it->second.file.empty() || !it->second.figW) return std::nullopt;
    auto& e = it->second;
    if (Spoiled(e)) return std::nullopt;
    const auto& box = BoxFor(e);
    if (box.empty || box.cut) return std::nullopt;
    if (S().sim)
        if (const auto* a = RE::TESForm::LookupByID<RE::Actor>(S().sim->gameRefOf(person)); a && (TooBig(a) || (!e.turns && phantasm::DrawnWrong(a->GetFormID()))))
            return std::nullopt;  // a dragon's elbow, or a picture from before Phantasm was kept from painting him in blood
    Figure f;
    f.top = box.top, f.bottom = box.bottom, f.left = box.left, f.right = box.right;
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
    if (std::error_code ec; e.turns && !std::filesystem::exists(Root() / (e.file + "-t01.png"), ec)) e.turns = 0;  // cleared away: taken again when he is near
    f.turns = f.silhouette ? 0 : e.turns;
    return f;
}

void Turns(std::uint32_t person, std::function<void(std::vector<std::string>)> done) {
    const auto it = g_entries.find(person);
    if (it == g_entries.end() || !it->second.turns || Spoiled(it->second)) return;
    std::thread([base = Root() / it->second.file, n = it->second.turns, done = std::move(done)] {
        std::vector<std::string> urls;
        try {
            for (std::uint32_t i = 1; i < n; ++i) {
                auto file = base;
                file += fmt::format("-t{:02}.png", i);
                std::ifstream in(file, std::ios::binary);
                if (!in) return;
                const std::string bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
                urls.push_back("data:image/png;base64," + Base64(bytes));
            }
        } catch (const std::exception& ex) {
            spdlog::warn("portrait: {}", ex.what());
            return;
        }
        if (auto* tasks = SKSE::GetTaskInterface()) tasks->AddTask([urls = std::move(urls), done] { done(urls); });
    }).detach();
}

std::string ImageUrl(std::uint32_t person, bool known) {
    const auto it = g_entries.find(person);
    if (it == g_entries.end() || it->second.file.empty() || Spoiled(it->second)) return {};
    const bool seen = known || it->second.seen;
    const std::string file = it->second.file + (seen ? ".png" : "-s.png");
    if (const auto u = g_urls.find(file); u != g_urls.end()) return u->second;
    std::ifstream in(Root() / file, std::ios::binary);
    if (!in) return {};  // the files were deleted
    const std::string bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    return g_urls[file] = "data:image/png;base64," + Base64(bytes);
}

void Sketches(const std::vector<ui::SketchAsk>& people, std::uint32_t ink, ui::SketchDoneFn done) {
    struct Job {
        std::uint32_t person;
        bool scaly;
        std::string file, key;
    };
    std::vector<Job> jobs;
    for (const auto& a : people) {
        const auto it = g_entries.find(a.person);
        if (it == g_entries.end() || it->second.file.empty() || Spoiled(it->second)) {
            done(a.person, {});
            continue;
        }
        const std::string key = fmt::format("{}#{:06x}", it->second.file, ink);
        if (const auto u = g_sketchUrls.find(key); u != g_sketchUrls.end()) done(a.person, u->second);
        else jobs.push_back({ a.person, a.scaly, it->second.file, key });
    }
    if (jobs.empty()) return;
    std::thread([jobs = std::move(jobs), ink, done = std::move(done)] {
        static std::mutex one;  // one at a time: a paper closed and opened again finds what the first asking drew
        std::scoped_lock lock(one);
        SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
        const HRESULT co = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        for (const auto& j : jobs) {
            std::string url;
            try {
                url = SketchUrl(j.file, j.person, j.scaly, ink);
            } catch (const std::exception& ex) {
                spdlog::warn("portrait: sketch of person {}: {}", j.person, ex.what());
            }
            if (auto* tasks = SKSE::GetTaskInterface())
                tasks->AddTask([key = j.key, person = j.person, url = std::move(url), done] {
                    g_sketchUrls[key] = url;
                    done(person, url);
                });
        }
        if (SUCCEEDED(co)) CoUninitialize();
    }).detach();
}

// ---- creatures (beasts.cpp) -----------------------------------------------------------------------------------------------

namespace {
std::string BeastFile(const std::string& key) {
    std::string f = "beasts/";
    for (const unsigned char c : key) f += std::isalnum(c) ? static_cast<char>(std::tolower(c)) : '_';
    return f;
}
}  // namespace

bool KeepBeast(const std::string& key, const phantasm::Portrait& pic) {
    const auto bgra = ToBgra(pic.rgba, false);
    const Box b = BoxOf(bgra, pic.width, pic.height);
    if (b.empty) return false;
    // One that stands up is cut below the chest, so its face is large enough to draw; one on all fours is shown whole.
    const float wide = static_cast<float>(b.right - b.left + 1), tall = static_cast<float>(b.bottom - b.top + 1);
    const float keep = tall > wide * 1.15f ? tall * 0.62f : tall;
    float w = wide, h = keep;
    if (w / h > static_cast<float>(kWidth) / kHeight) h = w * kHeight / kWidth;
    else w = h * kWidth / kHeight;
    w *= 1.06f, h *= 1.06f;
    const float x0 = (b.left + b.right) / 2.0f - w / 2, y0 = b.top + keep / 2 - h / 2;
    std::vector<std::uint8_t> out(static_cast<std::size_t>(kWidth) * kHeight * 4, 0);
    const float step = w / kWidth;
    for (std::uint32_t y = 0; y < kHeight; ++y)
        for (std::uint32_t x = 0; x < kWidth; ++x) {  // the mean of what falls on each point, by its cover
            const int ax = static_cast<int>(std::floor(x0 + x * step)), bx = std::max(ax + 1, static_cast<int>(std::ceil(x0 + (x + 1) * step)));
            const int ay = static_cast<int>(std::floor(y0 + y * step)), by = std::max(ay + 1, static_cast<int>(std::ceil(y0 + (y + 1) * step)));
            float sum[3]{}, cover = 0;
            for (int py = ay; py < by; ++py)
                for (int px = ax; px < bx; ++px) {
                    if (px < 0 || py < 0 || px >= static_cast<int>(pic.width) || py >= static_cast<int>(pic.height) || py > static_cast<int>(b.top + keep)) continue;
                    const auto* p = &bgra[(static_cast<std::size_t>(py) * pic.width + px) * 4];
                    for (int c = 0; c < 3; ++c) sum[c] += static_cast<float>(p[c]) * p[3];
                    cover += p[3];
                }
            auto* o = &out[(static_cast<std::size_t>(y) * kWidth + x) * 4];
            if (cover <= 0) continue;
            for (int c = 0; c < 3; ++c) o[c] = static_cast<std::uint8_t>(std::min(255.0f, sum[c] / cover));
            o[3] = static_cast<std::uint8_t>(std::min(255.0f, cover / static_cast<float>((bx - ax) * (by - ay))));
        }
    if (!gb::sketchable(out, kWidth, kHeight)) return false;
    const auto file = BeastFile(key);
    const auto path = Root() / (file + ".png");
    std::error_code ec;
    std::filesystem::create_directories(path.parent_path(), ec);
    const HRESULT co = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    const bool ok = WritePng(path, kWidth, kHeight, out);
    if (SUCCEEDED(co)) CoUninitialize();
    std::filesystem::remove(Root() / (file + "-sketch.png"), ec);  // drawn again from the new one
    std::erase_if(g_sketchUrls, [&](const auto& kv) { return kv.first.starts_with(file + "#"); });
    return ok;
}

void BeastSketch(const std::string& key, std::uint32_t ink, std::function<void(const std::string&, bool)> done) {
    const auto file = BeastFile(key);
    const std::string cache = fmt::format("{}#{:06x}", file, ink);
    if (const auto u = g_sketchUrls.find(cache); u != g_sketchUrls.end()) return done(u->second, false);
    std::thread([file, cache, ink, done = std::move(done)] {
        SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
        const HRESULT co = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        std::string url;
        try {
            url = SketchUrl(file, 7, false, ink);
        } catch (const std::exception& ex) {
            spdlog::warn("portrait: sketch of {}: {}", file, ex.what());
        }
        if (auto* tasks = SKSE::GetTaskInterface())
            tasks->AddTask([cache, url = std::move(url), done] {
                if (!url.empty()) g_sketchUrls[cache] = url;
                done(url, false);
            });
        if (SUCCEEDED(co)) CoUninitialize();
    }).detach();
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
    // People met and forgotten again (gb/minds.h), or not pictured yet: nothing to keep.
    std::erase_if(g_entries, [](const auto& kv) {
        return (kv.first & gb::kMindFigure) && !(kv.first & gb::kFollowerFigure) && (kv.second.file.empty() || !S().sim || !S().sim->gameRefOf(kv.first));
    });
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
        s->WriteRecordData(&e.turns, sizeof(e.turns));
        const std::uint8_t clean = e.clean ? 1 : 0;
        s->WriteRecordData(&clean, sizeof(clean));
    }
}

bool Load(SKSE::SerializationInterface* s, std::uint32_t type, std::uint32_t version, std::uint32_t) {
    if (type != kRecord) return false;
    std::uint32_t n = 0;
    if (version < 1 || version > kVersion || !s->ReadRecordData(&n, sizeof(n))) return true;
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
        if (version >= 3 && !s->ReadRecordData(&e.turns, sizeof(e.turns))) break;
        std::uint8_t clean = 0;
        if (version >= 4 && !s->ReadRecordData(&clean, sizeof(clean))) break;
        e.clean = clean != 0;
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
    g_caught.clear();
    g_waiting.clear();
}

}  // namespace grudge::portraits
