// Live 3D views of people in the Magelight menu page, drawn by Phantasm, keyed and framed by Grudgeborn.
//
// Each figure slot on the page is a Magelight texture image of ours (RegisterTextureImageEx, MagelightUI_API.h v2/v4
// "Texture images"): a D3D11 texture on the game's device, one per slot name, kept for the session. The page shows
// its URL in an <img> that fills the slot (gbFigureState "shown" carries it) and reports the slot's size in device
// pixels (SetStage), which is the texture's size. Phantasm's views are opened hostless: it hands us the SRV of its
// offscreen, and an engine menu of ours draws that into the slot's texture from its PostDisplay (the game thread,
// during the UI render, where Magelight wants texture images rendered), then InvalidateImage. Magelight composites
// the page afterwards, in its Present, with the fresh picture.
//
// The locked-character look: someone the player has not seen yet is drawn as a black figure. Phantasm's live views come
// on an opaque backdrop (one flat clear colour per lighting preset; no floor drawn), so the shader takes the backdrop
// colour from the offscreen's top corners and paints every pixel that differs from it as a black shape, dilated by a
// texel to close pinholes where the figure is as dark as the backdrop. Live: his idles move.
//
// Everyone else is keyed the same way and keeps his colours: Phantasm's backdrop is a dark brown it has no setting for.
// Its floor is brown too, so it stays off. Round the figure the image is see-through (user, 2026-12-28): the page draws
// what he stands before (scenes/scenes.css). Phantasm has lighting presets but no light of one's own to place, so the
// light from above is made here, from the keyed picture: what has nothing of the figure right above it (a helmet, the
// shoulders, a shield's rim) is open to the light and keeps its colours, the rest falls into a cool shadow, darker to
// the feet. menu.html's lightStill does the same to a stored picture; keep the two alike.
#include "state.h"

#include "magelight.h"

#include <d3d11.h>
#include <d3dcompiler.h>
#include <wrl/client.h>

#include <algorithm>
#include <atomic>
#include <charconv>
#include <cmath>
#include <filesystem>
#include <format>
#include <array>
#include <fstream>
#include <map>
#include <set>
#include <span>
#pragma comment(lib, "d3dcompiler.lib")

namespace grudge::liveview {
namespace {

using Microsoft::WRL::ComPtr;

namespace ML = MAGELIGHT_API;

constexpr const char* kMenuName = "GrudgebornLiveView";
constexpr std::int8_t kDepth = 5;  // only its PostDisplay matters: it draws into our textures, not onto the screen
constexpr std::uint32_t kMaxSide = 4096;
constexpr float kCloseUp = 1.5f;      // someone's own page: from Phantasm's head to knee to the hips up
constexpr float kHeadroom = 0.075f;   // of the slot's height left free over his head there

struct Slot {
    std::uint32_t w = 0, h = 0;                    // the slot on the page in device pixels: its image's size
    float radius = 0;                              // corner radius, device pixels
    float top = 1;                                 // how far he stands in shadow under a light from above, 0..1 (SetStage "top:")
    float back[3]{};                               // or the colour of the glow behind him (sRGB 0..1; "back:#rrggbb")
    bool lit = false;                              // back is meant, not top
    bool silhouette = false;
    bool closeUp = false;                          // his own page ("near:"): only a part of the offscreen is shown, from over his head
    float crop = kCloseUp;                         // how much nearer than the offscreen that is; the wheel takes it back to 1
    float camera = 0;                              // notches Phantasm's own camera has been moved by, up = closer
    float headTop = 0;                             // where his head begins in the offscreen, 0..1, as the probe saw it
    bool logged = false;                           // its first Shown has been logged
    bool fixed = false;                            // not to be turned: his face is not known
    ComPtr<ID3D11ShaderResourceView> srv;  // Phantasm's offscreen: AddRef'd from Shown, dropped at Waiting / Ended / close
    std::uint32_t texW = 0, texH = 0;
};

// A slot's texture image. Made on first use and kept for the session under its slot name ("grudgeborn.figure.card0"):
// Magelight wants an image unregistered only once no page shows it, and the slot names are a small fixed set.
struct Image {
    ML::ImageId id = 0;
    std::string url;
    std::uint32_t w = 0, h = 0;
    ComPtr<ID3D11Texture2D> tex;
    ComPtr<ID3D11RenderTargetView> rtv;
    ComPtr<ID3D11ShaderResourceView> srv;
    ComPtr<ID3D11ShaderResourceView> previous;  // the texture before the last resize, in case Magelight still reads it
};

std::mutex g_mutex;
bool g_shown = false;
std::atomic<bool> g_drawLogged{ false };  // diagnostic: the first draw after a Show(true) is logged
std::map<std::string, Slot, std::less<>> g_slots;
std::map<std::string, Image, std::less<>> g_images;
StatusFn g_status;
bool g_registered = false;

constexpr const char* kShader = R"(
cbuffer Params : register(b0)
{
    float4 rect;    // x, y, w, h in target pixels
    float4 target;  // target w, h, corner radius, mode (0 nothing, 1 lit from above, 2 silhouette, 3 against a glow)
    float4 light;   // mode 1: x how much shadow; mode 3: the glow's colour
    float4 tex;     // 1/offscreen w, 1/offscreen h, key tolerance, dilation in texels
    float4 view;    // the part of the offscreen shown: left, top, width, height (0..1)
};
Texture2D    pic  : register(t0);
SamplerState samp : register(s0);

struct VOut { float4 pos : SV_Position; float2 uv : TEXCOORD0; };

VOut VS(uint id : SV_VertexID)
{
    float2 c  = float2(id & 1, (id >> 1) & 1);
    float2 px = rect.xy + c * rect.zw;
    VOut o;
    o.pos = float4(px.x / target.x * 2.0 - 1.0, 1.0 - px.y / target.y * 2.0, 0.0, 1.0);
    o.uv  = c;
    return o;
}

// Phantasm's clear colour: the darker of the two top corners, in case hair or a horn reaches one of them.
float3 Backdrop()
{
    float3 a = pic.SampleLevel(samp, tex.xy * 0.5, 0).rgb;
    float3 b = pic.SampleLevel(samp, float2(1.0 - tex.x * 0.5, tex.y * 0.5), 0).rgb;
    return dot(a, 1.0) < dot(b, 1.0) ? a : b;
}

// 1 where the offscreen shows the figure, 0 where it shows the backdrop. Compared on square roots, roughly
// perceptual whether the view hands out linear or encoded values, so dark backdrops keep a usable margin.
float Figure(float2 uv, float3 key)
{
    float3 c = pic.SampleLevel(samp, uv, 0).rgb;
    float3 d = abs(sqrt(max(c, 0.0)) - sqrt(max(key, 0.0)));
    return smoothstep(tex.z, tex.z * 2.0, max(d.x, max(d.y, d.z)));
}

float4 PS(VOut i) : SV_Target
{
    // rounded-corner coverage, premultiplied out
    float2 halfSize = rect.zw * 0.5;
    float  r = target.z;
    float2 q = abs(i.uv * rect.zw - halfSize) - (halfSize - r);
    float  cov = saturate(0.5 - (length(max(q, 0.0)) + min(max(q.x, q.y), 0.0) - r));
    if (target.w < 0.5) return 0.0;
    float2 at = i.uv;             // on the slot; from here on i.uv is on the offscreen
    i.uv = view.xy + at * view.zw;
    if (any(i.uv < 0.0) || any(i.uv > 1.0)) return 0.0;
    float3 key = Backdrop();
    float  m = Figure(i.uv, key);
    float3 c = pic.Sample(samp, i.uv).rgb;
    if (target.w > 2.5) {  // the player against his name's glow: it catches his edges
        float round = 0.0;
        [unroll] for (int k = 0; k < 8; ++k) {
            float a = k * 0.7853982;
            round += Figure(i.uv + float2(cos(a) * rect.w / rect.z, sin(a)) * 0.011, key);
        }
        float rim = pow(saturate(1.0 - round / 8.0), 1.2);
        return float4((c * 0.9 + light.rgb * rim * 0.55) * m, m) * cov;
    }
    // Open to the light: how little of him is within a tenth of the picture's height right above.
    float over = 0.0;
    [unroll] for (int y = 1; y <= 8; ++y)
        [unroll] for (int x = -1; x <= 1; ++x)
            over += Figure(i.uv - float2(x * 0.009 * rect.w / rect.z, y * 0.0115), key);
    float open = pow(saturate(1.0 - over / 24.0), 1.7);
    float fall = 1.0 - 0.78 * smoothstep(0.12, 1.0, i.uv.y);
    if (target.w > 1.5) {
        float2 s = tex.xy * tex.w;
        m = max(m, Figure(i.uv + float2(s.x, 0), key));
        m = max(m, Figure(i.uv - float2(s.x, 0), key));
        m = max(m, Figure(i.uv + float2(0, s.y), key));
        m = max(m, Figure(i.uv - float2(0, s.y), key));
        float3 shape = float3(0.012, 0.020, 0.031) + float3(0.227, 0.306, 0.361) * (open * open * fall);
        // What shines on him (a helmet, a shoulder, a shield's rim) still glints where the light falls; nothing of his face.
        float glint = pow(saturate(dot(sqrt(max(c, 0.0)), float3(0.3, 0.59, 0.11)) - 0.35), 1.5) * open * fall;
        shape += float3(0.42, 0.52, 0.60) * glint;
        return float4(shape * m, m) * cov;
    }
    float3 up = pic.SampleLevel(samp, i.uv - float2(0, 0.006), 0).rgb;
    const float3 w = float3(0.3, 0.59, 0.11);
    float  l = dot(c, w), edge = saturate((l - dot(up, w) * Figure(i.uv - float2(0, 0.006), key)) * 7.0);
    float  catches = (open * 1.75 + edge * 0.55) * fall;
    float3 cool = lerp(l.xxx, c, 0.62);
    float3 shade = cool * (float3(0.13, 0.19, 0.28) + catches * float3(0.94, 1.0, 1.14));
    float4 col = float4(lerp(c * 1.05, shade, light.x) * m, m);
    // Seen clearly, on his own page, he is drawn near and cut off at the knees: let him fade there, not end in a line.
    if (light.x < 0.6) col *= 1.0 - smoothstep(0.86, 1.0, at.y);
    return col * cov;
}
)";

struct Params {
    float rect[4];
    float target[4];
    float light[4];
    float tex[4];
    float view[4];
};
static_assert(sizeof(Params) % 16 == 0);

struct Gpu {
    ID3D11Device* device = nullptr;
    ComPtr<ID3D11VertexShader> vs;
    ComPtr<ID3D11PixelShader> ps;
    ComPtr<ID3D11Buffer> cb;
    ComPtr<ID3D11BlendState> blend;
    ComPtr<ID3D11RasterizerState> raster;
    ComPtr<ID3D11DepthStencilState> depth;
    ComPtr<ID3D11SamplerState> sampler;
};
Gpu g_gpu;  // main thread (the draw) only
bool g_gpuFailed = false;

bool Fail(const char* what, HRESULT hr) {
    spdlog::error("liveview: {} failed ({:#x}); live views are not drawn in the menu", what, static_cast<std::uint32_t>(hr));
    g_gpuFailed = true;
    return false;
}

bool EnsureGpu(ID3D11Device* device) {
    if (g_gpuFailed) return false;
    if (g_gpu.device == device && g_gpu.ps) return true;
    g_gpu = {};
    g_gpu.device = device;
    ComPtr<ID3DBlob> vsb, psb, err;
    HRESULT hr = D3DCompile(kShader, std::strlen(kShader), "GrudgebornLiveView", nullptr, nullptr, "VS", "vs_5_0", D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &vsb, &err);
    if (FAILED(hr)) {
        if (err) spdlog::error("liveview: {}", static_cast<const char*>(err->GetBufferPointer()));
        return Fail("vertex shader compile", hr);
    }
    hr = D3DCompile(kShader, std::strlen(kShader), "GrudgebornLiveView", nullptr, nullptr, "PS", "ps_5_0", D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &psb, &err);
    if (FAILED(hr)) {
        if (err) spdlog::error("liveview: {}", static_cast<const char*>(err->GetBufferPointer()));
        return Fail("pixel shader compile", hr);
    }
    if (FAILED(hr = device->CreateVertexShader(vsb->GetBufferPointer(), vsb->GetBufferSize(), nullptr, &g_gpu.vs))) return Fail("vertex shader", hr);
    if (FAILED(hr = device->CreatePixelShader(psb->GetBufferPointer(), psb->GetBufferSize(), nullptr, &g_gpu.ps))) return Fail("pixel shader", hr);
    D3D11_BUFFER_DESC bd{};
    bd.ByteWidth = sizeof(Params);
    bd.Usage = D3D11_USAGE_DYNAMIC;
    bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    if (FAILED(hr = device->CreateBuffer(&bd, nullptr, &g_gpu.cb))) return Fail("constant buffer", hr);
    D3D11_BLEND_DESC bl{};
    auto& rt = bl.RenderTarget[0];
    rt.BlendEnable = TRUE;
    rt.SrcBlend = rt.SrcBlendAlpha = D3D11_BLEND_ONE;
    rt.DestBlend = rt.DestBlendAlpha = D3D11_BLEND_INV_SRC_ALPHA;
    rt.BlendOp = rt.BlendOpAlpha = D3D11_BLEND_OP_ADD;
    rt.RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
    if (FAILED(hr = device->CreateBlendState(&bl, &g_gpu.blend))) return Fail("blend state", hr);
    D3D11_RASTERIZER_DESC rd{};
    rd.FillMode = D3D11_FILL_SOLID;
    rd.CullMode = D3D11_CULL_NONE;
    rd.DepthClipEnable = TRUE;
    if (FAILED(hr = device->CreateRasterizerState(&rd, &g_gpu.raster))) return Fail("rasterizer state", hr);
    D3D11_DEPTH_STENCIL_DESC dd{};
    if (FAILED(hr = device->CreateDepthStencilState(&dd, &g_gpu.depth))) return Fail("depth state", hr);
    D3D11_SAMPLER_DESC sd{};
    sd.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
    sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    sd.MaxLOD = D3D11_FLOAT32_MAX;
    if (FAILED(hr = device->CreateSamplerState(&sd, &g_gpu.sampler))) return Fail("sampler", hr);
    spdlog::info("liveview: ready");
    return true;
}

// Every piece of pipeline state the draw touches, put back afterwards: the frame goes on drawing other menus.
struct SavedState {
    D3D11_PRIMITIVE_TOPOLOGY topology{};
    ComPtr<ID3D11InputLayout> layout;
    ComPtr<ID3D11VertexShader> vs;
    ComPtr<ID3D11PixelShader> ps;
    ComPtr<ID3D11GeometryShader> gs;
    ComPtr<ID3D11HullShader> hs;
    ComPtr<ID3D11DomainShader> ds;
    ComPtr<ID3D11Buffer> vsCb, psCb;
    ComPtr<ID3D11ShaderResourceView> psSrv;
    ComPtr<ID3D11SamplerState> psSampler;
    ComPtr<ID3D11BlendState> blend;
    float blendFactor[4]{};
    UINT sampleMask = 0;
    ComPtr<ID3D11DepthStencilState> depth;
    UINT stencilRef = 0;
    ComPtr<ID3D11RasterizerState> raster;
    UINT viewportCount = D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE;
    D3D11_VIEWPORT viewports[D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE]{};
    ComPtr<ID3D11DepthStencilView> dsv;
    ID3D11RenderTargetView* rtvs[D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT]{};  // AddRef'd by OMGetRenderTargets

    ~SavedState() {
        for (auto* r : rtvs)
            if (r) r->Release();
    }
    void Save(ID3D11DeviceContext* c) {
        c->IAGetPrimitiveTopology(&topology);
        c->IAGetInputLayout(&layout);
        c->VSGetShader(&vs, nullptr, nullptr);
        c->PSGetShader(&ps, nullptr, nullptr);
        c->GSGetShader(&gs, nullptr, nullptr);
        c->HSGetShader(&hs, nullptr, nullptr);
        c->DSGetShader(&ds, nullptr, nullptr);
        c->VSGetConstantBuffers(0, 1, &vsCb);
        c->PSGetConstantBuffers(0, 1, &psCb);
        c->PSGetShaderResources(0, 1, &psSrv);
        c->PSGetSamplers(0, 1, &psSampler);
        c->OMGetBlendState(&blend, blendFactor, &sampleMask);
        c->OMGetDepthStencilState(&depth, &stencilRef);
        c->RSGetState(&raster);
        c->RSGetViewports(&viewportCount, viewports);
    }
    void Restore(ID3D11DeviceContext* c) {
        c->IASetPrimitiveTopology(topology);
        c->IASetInputLayout(layout.Get());
        c->VSSetShader(vs.Get(), nullptr, 0);
        c->PSSetShader(ps.Get(), nullptr, 0);
        c->GSSetShader(gs.Get(), nullptr, 0);
        c->HSSetShader(hs.Get(), nullptr, 0);
        c->DSSetShader(ds.Get(), nullptr, 0);
        ID3D11Buffer* vb = vsCb.Get();
        ID3D11Buffer* pb = psCb.Get();
        c->VSSetConstantBuffers(0, 1, &vb);
        c->PSSetConstantBuffers(0, 1, &pb);
        ID3D11ShaderResourceView* srv = psSrv.Get();
        c->PSSetShaderResources(0, 1, &srv);
        ID3D11SamplerState* smp = psSampler.Get();
        c->PSSetSamplers(0, 1, &smp);
        c->OMSetBlendState(blend.Get(), blendFactor, sampleMask);
        c->OMSetDepthStencilState(depth.Get(), stencilRef);
        c->RSSetState(raster.Get());
        c->RSSetViewports(viewportCount, viewports);
        c->OMSetRenderTargets(D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT, rtvs, dsv.Get());
    }
};

ID3D11Device* GameDevice() {
    auto* renderer = RE::BSGraphics::Renderer::GetSingleton();
    return renderer ? reinterpret_cast<ID3D11Device*>(renderer->GetRuntimeData().forwarder) : nullptr;
}

// The slot's image at w x h, made or resized; its URL, "" when Magelight can't take it. Caller holds g_mutex.
std::string EnsureImage(const std::string& name, std::uint32_t w, std::uint32_t h) {
    auto* ml = magelight::Api();
    auto* device = GameDevice();
    if (!ml || !device || !ml->IsGpuAccelerated()) return {};
    w = std::clamp(w, 1u, kMaxSide);
    h = std::clamp(h, 1u, kMaxSide);
    auto& img = g_images[name];
    if (img.id && img.w == w && img.h == h) return img.url;
    // sRGB-encoded bytes behind a UNORM view, premultiplied alpha: what Magelight's texture images expect.
    D3D11_TEXTURE2D_DESC td{};
    td.Width = w;
    td.Height = h;
    td.MipLevels = 1;
    td.ArraySize = 1;
    td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_DEFAULT;
    td.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
    ComPtr<ID3D11Texture2D> tex;
    ComPtr<ID3D11RenderTargetView> rtv;
    ComPtr<ID3D11ShaderResourceView> srv;
    HRESULT hr = device->CreateTexture2D(&td, nullptr, &tex);
    if (SUCCEEDED(hr)) hr = device->CreateRenderTargetView(tex.Get(), nullptr, &rtv);
    if (SUCCEEDED(hr)) hr = device->CreateShaderResourceView(tex.Get(), nullptr, &srv);
    if (FAILED(hr)) {
        spdlog::warn("liveview: no {}x{} texture for {} ({:#x})", w, h, name, static_cast<std::uint32_t>(hr));
        return {};
    }
    if (!img.id) {
        const std::string imageName = "grudgeborn.figure." + name;
        ML::ImageId id = 0;
        if (const auto r = ml->RegisterTextureImageEx(magelight::Mod(), imageName.c_str(), srv.Get(), w, h, &id); r != ML::Result::Ok || !id) {
            spdlog::warn("liveview: Magelight refused the image {} (result {}: {})", imageName, static_cast<int>(r), magelight::LastError());
            g_images.erase(name);
            return {};
        }
        const char* url = ml->ImageUrl(id);
        img.id = id;
        img.url = url ? url : "";
    } else {
        ml->UpdateTextureImage(img.id, srv.Get());  // re-point the image at the new size
        img.previous = img.srv;
    }
    img.w = w, img.h = h;
    img.tex = tex;
    img.rtv = rtv;
    img.srv = srv;
    spdlog::info("liveview: image {} at {}x{}", name, w, h);
    return img.url;
}

// ---- diagnostic (2026-12-18, person page shows only a flat backdrop): a view's first frames saved as pictures -------
// Phantasm's offscreen and the slot's own image are read back when the probe below gives up on someone, written to
// SKSE\Grudgeborn\liveview-*.bmp, and summed up in the log: the backdrop colour at the corner, how many pixels differ
// from it, and their bounding box. Twice a session at most.
std::atomic<int> g_dumpCountdown{ -1 };  // draws left until the next dump; -1 none pending
std::atomic<int> g_dumps{ 0 };

float Half(std::uint16_t h) {
    const std::uint32_t s = (h >> 15) & 1, e = (h >> 10) & 31, m = h & 1023;
    float v = e == 0 ? std::ldexp(static_cast<float>(m), -24) : e == 31 ? 65504.0f : std::ldexp(static_cast<float>(m | 1024), static_cast<int>(e) - 25);
    return s ? -v : v;
}
std::uint8_t Byte(float f, bool encode) {
    f = std::clamp(f, 0.0f, 1.0f);
    if (encode) f = f <= 0.0031308f ? f * 12.92f : 1.055f * std::pow(f, 1.0f / 2.4f) - 0.055f;
    return static_cast<std::uint8_t>(f * 255.0f + 0.5f);
}

// The figure pixels in a texture (those that differ from its top-left corner, the backdrop), -1 when it cannot be read;
// with save, also written to SKSE\Grudgeborn\liveview-<n>-<what>.bmp and summed up in the log.
long long DumpTexture(ID3D11Device* device, ID3D11DeviceContext* ctx, ID3D11ShaderResourceView* srv, const char* what, bool save = true, float* headTop = nullptr) {
    if (!srv) return -1;
    ComPtr<ID3D11Resource> res;
    srv->GetResource(&res);
    ComPtr<ID3D11Texture2D> tex;
    if (!res || FAILED(res.As(&tex))) {
        spdlog::info("liveview dump: {} is not a 2D texture", what);
        return -1;
    }
    D3D11_TEXTURE2D_DESC d{};
    tex->GetDesc(&d);
    D3D11_SHADER_RESOURCE_VIEW_DESC vd{};
    srv->GetDesc(&vd);
    const auto fmt = vd.Format != DXGI_FORMAT_UNKNOWN ? vd.Format : d.Format;
    ComPtr<ID3D11Texture2D> src = tex;
    if (d.SampleDesc.Count > 1) {  // resolve first
        D3D11_TEXTURE2D_DESC rd = d;
        rd.SampleDesc = { 1, 0 };
        rd.BindFlags = 0;
        rd.MiscFlags = 0;
        rd.Format = fmt;
        ComPtr<ID3D11Texture2D> resolved;
        if (FAILED(device->CreateTexture2D(&rd, nullptr, &resolved))) return -1;
        ctx->ResolveSubresource(resolved.Get(), 0, tex.Get(), 0, fmt);
        src = resolved;
    }
    D3D11_TEXTURE2D_DESC sd = d;
    sd.SampleDesc = { 1, 0 };
    sd.Usage = D3D11_USAGE_STAGING;
    sd.BindFlags = 0;
    sd.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    sd.MiscFlags = 0;
    sd.MipLevels = 1;
    sd.ArraySize = 1;
    ComPtr<ID3D11Texture2D> staging;
    if (FAILED(device->CreateTexture2D(&sd, nullptr, &staging))) {
        spdlog::info("liveview dump: {} - no staging copy ({}x{} format {})", what, d.Width, d.Height, static_cast<int>(d.Format));
        return -1;
    }
    ctx->CopySubresourceRegion(staging.Get(), 0, 0, 0, 0, src.Get(), 0, nullptr);
    D3D11_MAPPED_SUBRESOURCE m{};
    if (FAILED(ctx->Map(staging.Get(), 0, D3D11_MAP_READ, 0, &m))) return -1;
    const bool srgbView = fmt == DXGI_FORMAT_R8G8B8A8_UNORM_SRGB || fmt == DXGI_FORMAT_B8G8R8A8_UNORM_SRGB;
    std::vector<std::uint8_t> rgb(static_cast<std::size_t>(d.Width) * d.Height * 3);
    bool known = true;
    const UINT stride = save ? 1 : 4;  // the probe looks at every fourth pixel each way: it runs as a page opens
    for (UINT y = 0; y < d.Height && known; y += stride) {
        const auto* row = static_cast<const std::uint8_t*>(m.pData) + static_cast<std::size_t>(y) * m.RowPitch;
        for (UINT x = 0; x < d.Width; x += stride) {
            std::uint8_t* o = &rgb[(static_cast<std::size_t>(y) * d.Width + x) * 3];
            switch (d.Format) {
            case DXGI_FORMAT_R8G8B8A8_TYPELESS: case DXGI_FORMAT_R8G8B8A8_UNORM: case DXGI_FORMAT_R8G8B8A8_UNORM_SRGB:
                o[0] = row[x * 4], o[1] = row[x * 4 + 1], o[2] = row[x * 4 + 2];
                break;
            case DXGI_FORMAT_B8G8R8A8_TYPELESS: case DXGI_FORMAT_B8G8R8A8_UNORM: case DXGI_FORMAT_B8G8R8A8_UNORM_SRGB:
                o[0] = row[x * 4 + 2], o[1] = row[x * 4 + 1], o[2] = row[x * 4];
                break;
            case DXGI_FORMAT_R16G16B16A16_TYPELESS: case DXGI_FORMAT_R16G16B16A16_FLOAT: {
                const auto* h = reinterpret_cast<const std::uint16_t*>(row) + x * 4;
                for (int c = 0; c < 3; ++c) o[c] = Byte(Half(h[c]), true);
                break;
            }
            case DXGI_FORMAT_R10G10B10A2_TYPELESS: case DXGI_FORMAT_R10G10B10A2_UNORM: {
                const std::uint32_t v = reinterpret_cast<const std::uint32_t*>(row)[x];
                for (int c = 0; c < 3; ++c) o[c] = static_cast<std::uint8_t>(((v >> (10 * c)) & 1023) * 255 / 1023);
                break;
            }
            default:
                known = false;
            }
        }
    }
    ctx->Unmap(staging.Get(), 0);
    if (!known) {
        spdlog::info("liveview dump: {} - {}x{} format {} (view {}), not read", what, d.Width, d.Height, static_cast<int>(d.Format), static_cast<int>(fmt));
        return -1;
    }
    const std::uint8_t* k = rgb.data();  // the top-left corner: the backdrop
    std::size_t differ = 0, aboveFloor = 0;  // the floor and its shadow fill the bottom eighth or so: not a figure
    const UINT floorTop = d.Height * 4 / 5;
    UINT x0 = d.Width, y0 = d.Height, x1 = 0, y1 = 0;
    for (UINT y = 0; y < d.Height; y += stride)
        for (UINT x = 0; x < d.Width; x += stride) {
            const std::uint8_t* p = &rgb[(static_cast<std::size_t>(y) * d.Width + x) * 3];
            if (std::abs(p[0] - k[0]) + std::abs(p[1] - k[1]) + std::abs(p[2] - k[2]) > 6) {
                ++differ;
                if (y < floorTop) ++aboveFloor;
                x0 = std::min(x0, x), y0 = std::min(y0, y), x1 = std::max(x1, x), y1 = std::max(y1, y);
            }
        }
    if (headTop) {  // the first row that holds more than a blade's width of him, in the middle where his head is
        const UINT left = d.Width * 2 / 5 / stride * stride, right = d.Width * 3 / 5;
        const UINT enough = std::max(2u, (right - left) / stride / 12);
        for (UINT y = 0; y < floorTop; y += stride) {
            UINT n = 0;
            for (UINT x = left; x < right; x += stride) {
                const std::uint8_t* p = &rgb[(static_cast<std::size_t>(y) * d.Width + x) * 3];
                n += std::abs(p[0] - k[0]) + std::abs(p[1] - k[1]) + std::abs(p[2] - k[2]) > 6;
            }
            if (n < enough) continue;
            *headTop = static_cast<float>(y) / d.Height;
            break;
        }
    }
    if (!save) return static_cast<long long>(aboveFloor) * stride * stride;  // the probe: the figure itself
    const auto path = SKSE::log::log_directory().value_or(std::filesystem::path(".")) / "Grudgeborn" /
                      std::format("liveview-{}-{}.bmp", g_dumps.load(), what);
    {
        std::ofstream f(path, std::ios::binary);
        const std::uint32_t pitch = (d.Width * 3 + 3) & ~3u, size = 54 + pitch * d.Height;
        std::uint8_t h[54]{ 'B', 'M' };
        auto put = [&](int at, std::uint32_t v, int n) { for (int i = 0; i < n; ++i) h[at + i] = static_cast<std::uint8_t>(v >> (8 * i)); };
        put(2, size, 4), put(10, 54, 4), put(14, 40, 4), put(18, d.Width, 4), put(22, d.Height, 4), put(26, 1, 2), put(28, 24, 2);
        f.write(reinterpret_cast<const char*>(h), 54);
        std::vector<std::uint8_t> line(pitch);
        for (UINT y = d.Height; y-- > 0;) {
            for (UINT x = 0; x < d.Width; ++x) {
                const std::uint8_t* p = &rgb[(static_cast<std::size_t>(y) * d.Width + x) * 3];
                line[x * 3] = p[2], line[x * 3 + 1] = p[1], line[x * 3 + 2] = p[0];
            }
            f.write(reinterpret_cast<const char*>(line.data()), pitch);
        }
    }
    spdlog::info("liveview dump: {} {}x{} format {} (view {}, {} samples, srgb view {}): corner #{:02x}{:02x}{:02x}, {} of {} pixels differ{} -> {}",
                 what, d.Width, d.Height, static_cast<int>(d.Format), static_cast<int>(fmt), d.SampleDesc.Count, srgbView, k[0], k[1], k[2], differ,
                 static_cast<std::size_t>(d.Width) * d.Height,
                 differ ? std::format(" (box {},{} to {},{})", x0, y0, x1, y1) : std::string(), path.string());
    return static_cast<long long>(differ);
}

// ---- the figure finds a setting Phantasm draws (2026-12-19: Ralof's live view came out as the bare backdrop, every
// pixel the clear colour, floor and all, while his stills drew fine) ------------------------------------------------
// While a live view is up, its offscreen is read back now and then; as long as it holds nothing above the floor, one
// more hint goes back to Phantasm's plainest setting (cumulative), and the log says after which one he showed.
// Found in game 2026-12-19: motion off brings him (Ralof sat in a chair; with motion on, Phantasm 1.3.0 played his chair
// idle with the game paused and drew nothing of him, floor shadow aside), so it goes first; the rest stay as fallbacks.
// 0.1.6: the page hears of a live view only once the figure is seen in it, so his picture stands until then and an empty
// view never takes its place; when every step fails the page is told "not-drawn". What helped someone is set at once the
// next time he is shown, until the menu closes.
struct ProbeStep {
    const char* key;
    const char* value;  // null: the other aim than the one he was opened with
    const char* what;
};
constexpr ProbeStep kProbeSteps[] = {
    { "motion", "off", "motion off" },
    { "aim", nullptr, "the other aim (face or figure)" },
    { "hostless", "", "hostless off" },
    { "lighting", "studio", "studio light" },
    { "pose", "classic", "the classic pose" },
};
constexpr int kProbeSettle = 3;  // looks (the first draw, then every kProbeLook) before the first hint: he may still be settling
constexpr int kProbeLook = 4;
constexpr int kProbeEvery = 8;   // draws a hint gets to show itself
struct Probe {
    std::uint32_t person = 0;
    RE::FormID ref = 0;
    bool faceOn = false;
    int draws = 0, next = 1, looks = 0;
    std::size_t step = 0;
    bool done = false;     // the figure was seen, or every step failed
    bool seen = false;     // ...the figure was seen: the page may show the live view
    std::string applied;
    std::string state, url;  // Phantasm's last Shown, held back until then
};
// Game thread only (Draw, OpenPerson, Phantasm's events).
std::map<std::string, Probe, std::less<>> g_probes;
std::map<std::pair<std::string, std::uint32_t>, std::size_t> g_helped;  // slot, person -> how many steps it took, while the menu is open
std::set<RE::FormID> g_drawn;                   // drawn live since the last load: Phantasm keeps their look for when they are away

const char* StepValue(const ProbeStep& st, bool faceOn) { return st.value ? st.value : faceOn ? "figure" : "face"; }

void Report(const std::string& slot, const std::string& state, const std::string& url);

// The part of the offscreen a slot shows: left, top, width, height. All of it, unless he is seen close: then his head and
// body to the hips, with a little room over his head when the offscreen has it whole.
std::array<float, 4> ViewOf(const Slot& s) {
    if (!s.closeUp || s.crop <= 1.001f) return { 0, 0, 1, 1 };
    const float part = 1 / s.crop, near01 = std::min(1.0f, (s.crop - 1) / (kCloseUp - 1));
    const float top = s.headTop > 0.004f ? std::min(s.headTop - kHeadroom * part, 1 - part) : 0.0f;  // his head cut off by the edge: keep to it
    return { 0.5f - part / 2, top * near01, part, part };
}

void Draw() {
    struct Job {
        std::string name;
        Slot slot;
        ComPtr<ID3D11RenderTargetView> rtv;
        ML::ImageId id = 0;
        float w = 0, h = 0;
    };
    std::vector<Job> jobs;
    {
        std::lock_guard lock(g_mutex);
        if (!g_shown) return;
        for (const auto& [name, s] : g_slots) {
            const auto it = g_images.find(name);
            if (it == g_images.end() || !it->second.rtv) continue;
            jobs.push_back({ name, s, it->second.rtv, it->second.id, static_cast<float>(it->second.w), static_cast<float>(it->second.h) });
        }
    }
    if (!jobs.empty() && !g_drawLogged.exchange(true))
        spdlog::info("liveview: drawing {} figure image(s) ({} with a picture)", jobs.size(),
                     std::ranges::count_if(jobs, [](const Job& j) { return j.slot.srv != nullptr; }));
    auto* ml = magelight::Api();
    if (jobs.empty() || !ml) return;
    auto* renderer = RE::BSGraphics::Renderer::GetSingleton();
    if (!renderer) return;
    auto* device = reinterpret_cast<ID3D11Device*>(renderer->GetRuntimeData().forwarder);
    auto* ctx = reinterpret_cast<ID3D11DeviceContext*>(renderer->GetRuntimeData().context);
    if (!device || !ctx || !EnsureGpu(device)) return;

    SavedState saved;
    ctx->OMGetRenderTargets(D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT, saved.rtvs, &saved.dsv);
    saved.Save(ctx);
    ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
    ctx->IASetInputLayout(nullptr);
    ctx->VSSetShader(g_gpu.vs.Get(), nullptr, 0);
    ctx->PSSetShader(g_gpu.ps.Get(), nullptr, 0);
    ctx->GSSetShader(nullptr, nullptr, 0);
    ctx->HSSetShader(nullptr, nullptr, 0);
    ctx->DSSetShader(nullptr, nullptr, 0);
    ID3D11Buffer* cb = g_gpu.cb.Get();
    ctx->VSSetConstantBuffers(0, 1, &cb);
    ctx->PSSetConstantBuffers(0, 1, &cb);
    ID3D11SamplerState* smp = g_gpu.sampler.Get();
    ctx->PSSetSamplers(0, 1, &smp);
    const float zero[4]{};
    ctx->OMSetBlendState(g_gpu.blend.Get(), zero, 0xFFFFFFFF);
    ctx->OMSetDepthStencilState(g_gpu.depth.Get(), 0);
    ctx->RSSetState(g_gpu.raster.Get());
    facepaint::Paint(device, ctx);
    ctx->VSSetShader(g_gpu.vs.Get(), nullptr, 0);
    ctx->PSSetShader(g_gpu.ps.Get(), nullptr, 0);
    ctx->PSSetConstantBuffers(0, 1, &cb);
    ctx->OMSetBlendState(g_gpu.blend.Get(), zero, 0xFFFFFFFF);

    std::vector<ML::ImageId> drawn;
    for (const auto& j : jobs) {
        const auto& s = j.slot;
        const D3D11_VIEWPORT vp{ 0, 0, j.w, j.h, 0, 1 };
        ctx->RSSetViewports(1, &vp);
        ID3D11RenderTargetView* rtv = j.rtv.Get();
        ctx->OMSetRenderTargets(1, &rtv, nullptr);
        ctx->ClearRenderTargetView(rtv, zero);  // the rounded corners stay transparent
        Params p{};
        p.rect[0] = 0, p.rect[1] = 0, p.rect[2] = j.w, p.rect[3] = j.h;
        p.target[0] = j.w, p.target[1] = j.h, p.target[2] = s.radius;
        p.target[3] = !s.srv ? 0.0f : s.silhouette ? 2.0f : s.lit ? 3.0f : 1.0f;
        if (s.lit) std::copy_n(s.back, 3, p.light);
        else p.light[0] = s.top;
        p.tex[0] = s.texW ? 1.0f / s.texW : 0.0f;
        p.tex[1] = s.texH ? 1.0f / s.texH : 0.0f;
        p.tex[2] = 0.008f;  // backdrop tolerance, on square roots: the backdrop is one exact clear colour
        std::ranges::copy(ViewOf(s), p.view);
        p.tex[3] = 1.5f;   // dilation in offscreen texels (supersampled ~2x: under a screen pixel)
        D3D11_MAPPED_SUBRESOURCE m{};
        if (FAILED(ctx->Map(g_gpu.cb.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &m))) continue;
        std::memcpy(m.pData, &p, sizeof(p));
        ctx->Unmap(g_gpu.cb.Get(), 0);
        ID3D11ShaderResourceView* srv = s.srv.Get();
        ctx->PSSetShaderResources(0, 1, &srv);
        ctx->Draw(4, 0);
        drawn.push_back(j.id);
    }
    ID3D11ShaderResourceView* none = nullptr;
    ctx->PSSetShaderResources(0, 1, &none);
    std::vector<std::pair<std::string, const ProbeStep*>> hints;  // set once the pipeline is back
    std::vector<std::string> told;                                 // the page hears of these then
    for (const auto& j : jobs) {
        if (!j.slot.srv) continue;
        auto& pr = g_probes[j.name];
        if (pr.done) continue;
        if (++pr.draws < pr.next) continue;
        float headTop = 0;
        const auto figure = DumpTexture(device, ctx, j.slot.srv.Get(), "probe", false, &headTop);
        const long long total = static_cast<long long>(j.slot.texW) * j.slot.texH;
        if (figure < 0) {
            pr.done = pr.seen = true;
            told.push_back(j.name);
            spdlog::info("liveview probe: {} - Phantasm's offscreen can't be read back; no probe", j.name);
        } else if (figure > total / 500) {
            pr.done = pr.seen = true;
            told.push_back(j.name);
            {
                std::lock_guard lock(g_mutex);
                if (const auto it = g_slots.find(j.name); it != g_slots.end()) it->second.headTop = headTop;
            }
            if (!standins::Is(pr.ref)) g_drawn.insert(pr.ref);
            if (pr.step) g_helped[{ j.name, pr.person }] = pr.step;
            spdlog::info("liveview probe: {} shows the figure ({} of {} pixels, his head from {:.3f}) at draw {} {}", j.name, figure, total, headTop, pr.draws,
                         pr.applied.empty() ? std::string("as opened") : "after: " + pr.applied);
        } else if (pr.looks < kProbeSettle) {
            ++pr.looks;
            pr.next = pr.draws + kProbeLook;
        } else if (pr.step >= std::size(kProbeSteps)) {
            pr.done = true;
            pr.state = "ended:not-drawn";
            pr.url.clear();
            told.push_back(j.name);
            if (g_dumps < 2) g_dumpCountdown = 1;
            spdlog::warn("liveview probe: {} is still the bare backdrop after: {} - Phantasm draws nothing of him", j.name, pr.applied);
        } else {
            const auto& st = kProbeSteps[pr.step++];
            spdlog::info("liveview probe: {} is the bare backdrop ({} figure pixels of {}) after {} draws; trying {}", j.name, figure,
                         total, pr.draws, st.what);
            pr.applied += pr.applied.empty() ? st.what : std::string(", ") + st.what;
            pr.next = pr.draws + kProbeEvery;
            hints.emplace_back(j.name, &st);
        }
    }
    if (const int left = g_dumpCountdown.load(); left > 0 && (g_dumpCountdown = left - 1) == 0) {  // Draw: main thread only
        const auto j = std::ranges::find_if(jobs, [](const Job& x) { return x.slot.srv != nullptr; });
        if (j != jobs.end()) {
            ComPtr<ID3D11ShaderResourceView> mine;
            {
                std::lock_guard lock(g_mutex);
                for (const auto& [name, img] : g_images)
                    if (img.id == j->id) mine = img.srv;
            }
            spdlog::info("liveview dump {}: slot {}x{}, mode {}, top {:.2f}", g_dumps.load(), j->w, j->h,
                         j->slot.lit ? "against a glow" : j->slot.silhouette ? "silhouette" : "lit from above", j->slot.top);
            DumpTexture(device, ctx, j->slot.srv.Get(), "phantasm");
            DumpTexture(device, ctx, mine.Get(), "slot");
        }
        g_dumpCountdown = -1;
        ++g_dumps;
    }
    saved.Restore(ctx);
    for (const auto id : drawn) ml->InvalidateImage(id);  // the page picks up the new picture
    for (const auto& [slot, st] : hints) phantasm::Hint(slot, st->key, StepValue(*st, g_probes[slot].faceOn));
    for (const auto& slot : told) Report(slot, g_probes[slot].state, g_probes[slot].url);
}

class LiveViewMenu final : public RE::IMenu {
public:
    LiveViewMenu() {
        depthPriority = kDepth;
        menuFlags.set(RE::UI_MENU_FLAGS::kCustomRendering, RE::UI_MENU_FLAGS::kRendersUnderPauseMenu, RE::UI_MENU_FLAGS::kAdvancesUnderPauseMenu,
                      RE::UI_MENU_FLAGS::kAllowSaving, RE::UI_MENU_FLAGS::kDontHideCursorWhenTopmost);
        // Phantasm's blank movie (Interface/phantasm.swf, shipped with Phantasm): the engine expects a menu to have one.
        if (auto* sm = RE::BSScaleformManager::GetSingleton()) sm->LoadMovie(this, uiMovie, "phantasm");
    }
    static RE::IMenu* Create() { return new LiveViewMenu(); }
    RE::UI_MESSAGE_RESULTS ProcessMessage(RE::UIMessage& msg) override {
        if (msg.type == RE::UI_MESSAGE_TYPE::kUserEvent) return RE::UI_MESSAGE_RESULTS::kPassOn;  // the page has input
        return RE::IMenu::ProcessMessage(msg);
    }
    void PostDisplay() override { Draw(); }
};

float Hex(std::string_view s, std::size_t at) {
    auto nib = [](char c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : 0; };
    return (nib(s[at]) * 16 + nib(s[at + 1])) / 255.0f;
}

void Report(const std::string& slot, const std::string& state, const std::string& url) {
    StatusFn fn;
    {
        std::lock_guard lock(g_mutex);
        fn = g_status;
    }
    if (fn) fn(slot, state, url);
}

}  // namespace

void Register() {
    if (g_registered || !phantasm::Available()) return;
    auto* ui = RE::UI::GetSingleton();
    if (!ui) return;
    ui->Register(kMenuName, LiveViewMenu::Create);
    g_registered = true;
    spdlog::info("liveview: menu '{}' registered", kMenuName);
}

bool Ready() {
    auto* ml = magelight::Api();
    return g_registered && phantasm::Available() && ml && ml->IsGpuAccelerated();
}

void SetStatusSink(StatusFn fn) {
    std::lock_guard lock(g_mutex);
    g_status = std::move(fn);
}

void Show(bool on) {
    std::vector<std::string> open;
    {
        std::lock_guard lock(g_mutex);
        g_shown = on;
        if (on) g_drawLogged = false;
        if (!on) {
            for (const auto& [name, s] : g_slots) open.push_back(name);
            g_slots.clear();
        }
    }
    for (const auto& name : open) phantasm::CloseView(name);
    if (!on) facepaint::AllOff();
    if (!on) g_helped.clear();
    if (!on)  // after Phantasm has let go of them: its own work runs in the same queue
        if (auto* tasks = SKSE::GetTaskInterface()) tasks->AddTask([] {
            {
                std::lock_guard lock(g_mutex);
                if (g_shown) return;  // open again already
            }
            standins::Clear();
        });
    if (!g_registered) return;
    if (auto* q = RE::UIMessageQueue::GetSingleton()) q->AddMessage(kMenuName, on ? RE::UI_MESSAGE_TYPE::kShow : RE::UI_MESSAGE_TYPE::kHide, nullptr);
}

void LetGo() {
    std::vector<std::string> theirs;
    for (const auto& [name, p] : g_probes)
        if (standins::Is(p.ref)) theirs.push_back(name);
    for (const auto& name : theirs) {
        Close(name);
        g_probes.erase(name);
        Report(name, "ended:saving", "");  // his picture, and the page asks for him again
    }
    standins::Clear();
}

void Reset() {
    // A game load: Phantasm ended every view itself and its Ended events are dropped (phantasm::OnGameLoad).
    facepaint::AllOff();
    g_helped.clear();
    g_drawn.clear();
    std::lock_guard lock(g_mutex);
    g_slots.clear();
}

// How the player stands on the Reputation page: his overall rank's stance (alignment.json), as Phantasm's idle hint. A
// file that is not under Data (its animation mod is not installed) stands him in his own idles, as does bStance=0.
static std::string PlayerStance() {
    auto& s = S();
    if (!s.settings.alignStance || !s.sim) return "";
    const auto a = s.sim->playerPage().align;
    const auto* base = RE::PlayerCharacter::GetSingleton() ? RE::PlayerCharacter::GetSingleton()->GetActorBase() : nullptr;
    const bool female = base && base->GetSex() == RE::SEX::kFemale;
    const std::string& file = female ? a.stanceFemale : a.stanceMale;
    if (file.empty()) return "";
    std::error_code ec;
    if (!std::filesystem::exists(std::filesystem::path("Data") / "meshes" / file, ec)) {
        spdlog::info("liveview: {}'s stance {} is not installed; his own idles", a.rank, file);
        return "";
    }
    spdlog::info("liveview: the player stands as the {} ({})", a.rank, file);
    return "file:" + file;
}

// Everyone on the menu's pages stands, whatever they are doing in the world (user, 2026-12-19: "the render should always
// be of them standing" - Ralof was drawn sitting in his chair, as the live pose was when his page opened - and "its ok
// if different npcs have different stances/poses"). Someone on his feet keeps his own idles; someone sitting, in
// furniture (chairs, benches, workstations, leaning spots), mounted, knocked down, sneaking or swimming loops a plain
// NPC standing idle from LoreRim's loose files (Phantasm reads loose files only) through Phantasm's idle hint while the
// view is open. None installed: his own idles, logged once.
static bool OnHisFeet(const RE::Actor* actor) {
    const auto* st = actor ? actor->AsActorState() : nullptr;
    if (!st) return true;
    return st->GetSitSleepState() == RE::SIT_SLEEP_STATE::kNormal && st->GetKnockState() == RE::KNOCK_STATE_ENUM::kNormal &&
           !st->IsSneaking() && !st->IsSwimming() && !st->IsBleedingOut() && !actor->IsOnMount();
}

// What he was doing when the game paused, "" if he just stood there. Phantasm loops the clip his body was playing, whatever
// it was: a man putting his bow away did it over and over (user, 2026-12-24: "constantly in a loop of shooting an arrow").
static std::string CaughtDoing(const RE::Actor* actor) {
    const auto* st = actor ? actor->AsActorState() : nullptr;
    if (!st) return "";
    const auto w = st->GetWeaponState();
    if (w != RE::WEAPON_STATE::kSheathed && w != RE::WEAPON_STATE::kDrawn) return "handling his weapon";
    if (st->GetAttackState() != RE::ATTACK_STATE_ENUM::kNone) return "attacking";
    if (actor->IsMoving()) return "on the move";
    const auto* cell = actor->GetParentCell();
    if (!cell || !cell->IsAttached()) return "left behind in a place no longer loaded";  // his body froze there mid-clip
    static const RE::BSFixedString kBusy[] = { "IsAttacking",   "IsBashing",     "IsBlocking",     "IsStaggering", "IsRecoiling",
                                               "IsShouting",    "IsEquipping",   "IsUnequipping",  "IsCastingLeft", "IsCastingRight",
                                               "bAnimationDriven", "bIsSynced", "bIdlePlaying",   "bInJumpState" };
    for (const auto& name : kBusy)
        if (bool on = false; actor->GetGraphVariableBool(name, on) && on) return name.c_str();
    return "";
}

bool Standing(const RE::Actor* actor) { return OnHisFeet(actor) && CaughtDoing(actor).empty(); }

static std::string StandingIdle(RE::FormID ref) {
    auto* actor = RE::TESForm::LookupByID<RE::Actor>(ref);
    const bool up = OnHisFeet(actor);
    const auto doing = standins::Is(ref) ? std::string("a stand-in, who has done nothing yet") : up ? CaughtDoing(actor) : std::string("not on his feet");
    if (doing.empty()) return "";
    spdlog::info("liveview: {:08X} is {}: the figure stands", ref, doing);
    // Held as he is, where no idle can be played: better than a loop of what he did. Beasts have a skeleton of their own.
    const char* held = up ? "still" : "";
    if (!actor->HasKeywordString("ActorTypeNPC")) return held;
    const auto* base = actor ? actor->GetActorBase() : nullptr;
    const char* sex = base && base->GetSex() == RE::SEX::kFemale ? "Female" : "Male";
    const std::string files[] = {
        std::format("actors\\character\\animations\\OpenAnimationReplacer\\Smooth Random idle Animation\\NPC Base\\{}\\mt_idle.hkx", sex),
        std::format("actors\\character\\animations\\OpenAnimationReplacer\\Stand\\Still\\{}\\mt_idle.hkx", sex),
    };
    for (const auto& file : files) {
        std::error_code ec;
        if (std::filesystem::exists(std::filesystem::path("Data") / "meshes" / file, ec)) return "file:" + file;
    }
    static bool logged = false;
    if (!logged) {
        logged = true;
        spdlog::info("liveview: no standing idle installed (Smooth Random idle Animation, Stand Still in RaceMenu); figures keep their own idles or hold still");
    }
    return held;
}

// His body stands somewhere else than the game says he is (one left behind in an unloaded cell: position z 0, body at 8505).
// Phantasm frames the whole figure on the position, and showed empty air; aimed at the face it follows the body itself.
static bool Adrift(const RE::Actor* actor) {
    const auto* root = actor ? actor->Get3D(false) : nullptr;
    return root && root->world.translate.GetDistance(actor->GetPosition()) > 200.0f;
}

// A body another mod drew on him with a skeleton of its own (a character from another game). An idle moves Skyrim's bones
// only: such a body hangs from one of them, so it went up and down whole with the hips' breathing, feet and all (user,
// 2026-12-23: "the render of the player will kind of float around"). Skyrim's own skins, armour and creatures included,
// hang on bones named "NPC ..." or "CME ...".
static bool OtherSkeleton(const RE::Actor* actor) {
    auto* root = actor ? actor->Get3D(false) : nullptr;
    if (!root) return false;
    const auto hidden = [root](const RE::NiAVObject* o) {
        for (; o && o != root; o = o->parent)  // not the root: it is hidden in first person
            if (o->GetAppCulled()) return true;
        return false;
    };
    int skyrims = 0, others = 0;  // visible skins
    RE::BSVisit::TraverseScenegraphGeometries(root, [&](RE::BSGeometry* g) {
        const auto* skin = g ? g->GetGeometryRuntimeData().skinInstance.get() : nullptr;
        if (!skin || !skin->bones || !skin->skinData || hidden(g)) return RE::BSVisit::BSVisitControl::kContinue;
        const std::span bones(skin->bones, skin->skinData->bones);
        const bool his = std::ranges::any_of(bones, [](const RE::NiAVObject* b) {
            const std::string_view n = b && b->name.c_str() ? b->name.c_str() : "";
            return n.starts_with("NPC ") || n.starts_with("CME ");
        });
        ++(his ? skyrims : others);
        return RE::BSVisit::BSVisitControl::kContinue;
    });
    if (others <= skyrims) return false;
    spdlog::info("liveview: {} of {} visible skins are not on Skyrim's skeleton; the figure holds its pose", others, others + skyrims);
    return true;
}

// The dead stand with their heads bowed, turned away from the player (user, 2026-12-28, with the mercenaries page of
// Assassin's Creed Odyssey: "defeated npcs should look like this"). Our own stance: tools/make_defeated_pose.py.
constexpr const char* kBowed = "Grudgeborn\\defeated.hkx";
constexpr float kBowedTurn = 155.0f;  // degrees: his back to the player, a little to the side so the bowed head still shows (user, 2026-12-28)

static std::set<std::uint32_t> g_coming;
bool Coming(std::uint32_t person) { return g_coming.contains(person); }

bool OpenPerson(std::string_view slot, std::uint32_t person, std::uint32_t width, std::uint32_t height, const PersonViewOptions& opt) {
    auto& s = S();
    if (!Ready() || !s.sim) return false;
    const bool isPlayer = person == kPlayerFigure;  // the Reputation page: the player himself
    const std::uint32_t own = isPlayer ? 0x14u : s.sim->gameRefOf(person);
    std::uint32_t ref = own;
    const auto* actor = RE::TESForm::LookupByID<RE::Actor>(ref);
    g_coming.erase(person);
    const bool fallen = !isPlayer && s.sim->personFallen(person);
    bool shape = false;  // not his looks, only someone like him: a shadow, however well he is known
    if (!isPlayer && !(actor && actor->Is3DLoaded() && actor->Get3D(false))) {  // too far away: another body stands in for him
        bool coming = false;
        if (const auto stand = standins::For(person, own, &coming, &shape, fallen)) {
            ref = stand;
            actor = RE::TESForm::LookupByID<RE::Actor>(ref);
        } else if (coming) {
            g_coming.insert(person);
            return false;
        }
    }
    if (!ref) return false;
    // Too far away to have a body: Phantasm would hold an empty view for four seconds before saying so. Unless it has drawn
    // him since the load, and so kept his look.
    if (!isPlayer && !g_drawn.contains(ref) && !(actor && actor->Is3DLoaded() && actor->Get3D(false))) return false;
    if (!isPlayer && portraits::TooBig(actor)) return false;
    const auto key = isPlayer ? std::nullopt : s.sim->portraitKey(own);
    const bool seen = isPlayer || fallen || !shape && (opt.known || portraits::Seen(person) || (key && key->met));
    phantasm::ViewOptions vo;
    vo.hostless = true;  // Phantasm hands us the SRV; we key it into the slot's own image
    vo.faceOn = !fallen && (opt.faceOn || (!isPlayer && Adrift(actor)));
    vo.live = true;
    vo.floor = false;  // keyed on a flat backdrop
    vo.lighting = seen && !opt.glow ? opt.lighting : "studio";  // lit from the camera: the figure stands clear of the backdrop
    vo.still = isPlayer && OtherSkeleton(RE::PlayerCharacter::GetSingleton());
    vo.idle = isPlayer && !vo.still ? PlayerStance() : "";
    if (vo.idle->empty() && !vo.still) vo.idle = StandingIdle(ref);  // the player too, when his rank has no stance of its own
    std::error_code ec;
    auto* body = fallen ? RE::TESForm::LookupByID<RE::Actor>(ref) : nullptr;
    const bool bowed = body && body->HasKeywordString("ActorTypeNPC") && std::filesystem::exists(std::filesystem::path("Data") / "meshes" / kBowed, ec);
    if (bowed) vo.idle = std::string("file:") + kBowed, vo.still = false;
    const std::string name(slot);
    if (!isPlayer && !(shape && fallen)) facepaint::Put(name, RE::TESForm::LookupByID<RE::Actor>(ref), s.sim->injuriesOf(person), person);
    else facepaint::Off(name);
    auto& probe = g_probes[name] = {};  // a fresh view: the probe starts over from the hints above
    probe.person = person;
    probe.ref = ref;
    probe.faceOn = vo.faceOn;
    {
        std::lock_guard lock(g_mutex);
        if (EnsureImage(name, width, height).empty()) return false;  // no texture images: his stored still instead
        auto& st = g_slots[name];
        st.w = width, st.h = height;
        st.silhouette = !seen;
        st.fixed = fallen && shape;
        st.crop = kCloseUp, st.camera = 0, st.headTop = 0;
        st.srv.Reset();
    }
    const bool ok = phantasm::OpenActorView(slot, ref, width, height, vo, [name](const phantasm::ViewState& v) {
        std::string state, url;
        {
            std::lock_guard lock(g_mutex);
            const auto it = g_slots.find(name);
            if (it == g_slots.end()) return;
            switch (v.kind) {
            case phantasm::ViewState::Kind::Shown:
                it->second.srv = v.srv;  // ComPtr assignment AddRefs
                it->second.texW = v.width;
                it->second.texH = v.height;
                state = v.lastSeen ? "shown:last-seen" : "shown";
                break;
            case phantasm::ViewState::Kind::Waiting:
                it->second.srv.Reset();
                state = "waiting:" + v.reason;
                break;
            case phantasm::ViewState::Kind::Ended:
                it->second.srv.Reset();
                state = "ended:" + v.reason;
                break;
            }
            if (it->second.silhouette && state.starts_with("shown")) state += ":silhouette";
            else if (it->second.fixed && state.starts_with("shown")) state += ":fixed";
            if (state.starts_with("shown")) {
                if (const auto img = g_images.find(name); img != g_images.end()) url = img->second.url;
            }
            if (v.kind != phantasm::ViewState::Kind::Shown || !it->second.logged) {
                // Diagnostic (2026-12-12, Reputation page empty): what Phantasm hands over and the slot's image.
                spdlog::info("liveview: {} {} - srv {}, {}x{}, slot {}x{}, image '{}', menu shown {}", name, state,
                             v.srv ? "yes" : "none", v.width, v.height, it->second.w, it->second.h, url, g_shown);
                if (v.kind == phantasm::ViewState::Kind::Shown) it->second.logged = true;
            }
        }
        if (v.kind == phantasm::ViewState::Kind::Shown) {
            auto& pr = g_probes[name];
            pr.state = state, pr.url = url;
            if (pr.done && !pr.seen) return;    // given up on: his picture stands
            if (!pr.seen && !g_gpuFailed) return;  // Draw tells the page once it sees him
        }
        Report(name, state, url);
    });
    if (!ok) {
        facepaint::Off(name);
        std::lock_guard lock(g_mutex);
        g_slots.erase(name);
        return false;
    }
    if (fallen) phantasm::Orbit(slot, kBowedTurn, 0.0f);
    if (const auto it = g_helped.find({ name, person }); it != g_helped.end())  // what it took to see him a moment ago
        for (; probe.step < it->second; ++probe.step) {
            const auto& st = kProbeSteps[probe.step];
            phantasm::Hint(name, st.key, StepValue(st, probe.faceOn));
            probe.applied += probe.applied.empty() ? st.what : std::string(", ") + st.what;
        }
    return true;
}

void SetStage(std::string_view slot, std::uint32_t width, std::uint32_t height, float radius, std::string_view light) {
    std::lock_guard lock(g_mutex);
    const auto it = g_slots.find(slot);
    if (it == g_slots.end()) return;
    auto& s = it->second;
    if (width != s.w || height != s.h) {  // the slot's image follows its size on the page
        if (EnsureImage(it->first, width, height).empty()) return;
        s.w = width, s.h = height;
    }
    s.radius = radius;
    if (light.starts_with("back:#") && light.size() == 12) {
        s.lit = true;
        for (int c = 0; c < 3; ++c) s.back[c] = Hex(light, 6 + c * 2);
    } else if (light.starts_with("top:") || light.starts_with("near:")) {
        s.lit = false;
        s.closeUp = light.starts_with("near:");
        float v = 1;
        if (std::from_chars(light.data() + light.find(':') + 1, light.data() + light.size(), v).ec == std::errc{}) s.top = std::clamp(v, 0.0f, 1.0f);
    }
}

void Zoom(std::string_view slot, float wheel, float u, float v) {
    {
        std::lock_guard lock(g_mutex);
        if (const auto it = g_slots.find(slot); it != g_slots.end() && it->second.closeUp) {
            auto& s = it->second;
            // Out: the camera's own way back first, then the part shown widens to all of the offscreen, then the camera
            // again. In: the same, the other way round.
            const bool ours = wheel < 0 ? s.camera <= 0.001f && s.crop > 1.001f : s.camera >= -0.001f && s.crop < kCloseUp - 0.001f;
            if (ours) {
                s.crop = std::clamp(s.crop * std::pow(1.16f, wheel), 1.0f, kCloseUp);
                return;
            }
            const auto view = ViewOf(s);
            u = view[0] + u * view[2], v = view[1] + v * view[3];
            // Never through nought in one go, so that the next notch finds the part shown again.
            wheel = s.camera > 0.001f ? std::max(wheel, -s.camera) : s.camera < -0.001f ? std::min(wheel, -s.camera) : wheel;
            s.camera += wheel;
        }
    }
    phantasm::Zoom(slot, wheel, u, std::clamp(v, 0.0f, 1.0f));
}

void Orbit(std::string_view slot, float yawDegrees, float pitchPixels) {
    {
        std::lock_guard lock(g_mutex);
        if (const auto it = g_slots.find(slot); it != g_slots.end() && it->second.fixed) return;
    }
    phantasm::Orbit(slot, yawDegrees, pitchPixels);
}

void Close(std::string_view slot) {
    facepaint::Off(slot);
    {
        std::lock_guard lock(g_mutex);
        if (const auto it = g_slots.find(slot); it != g_slots.end()) g_slots.erase(it);
    }
    phantasm::CloseView(slot);
}

}  // namespace grudge::liveview
