// The marks a man carries for life, on his face in the menu (user, 2026-12-28: "Hishams bio says hes scarred but the npc
// doesnt show any visible scars").
//
// In the world Procedural Combat Scars draws them, in the game's own lighting shader, which Phantasm's views do not use; and
// without that mod nobody draws them. So while a view of him is open, his face wears a copy of its colour map with the marks
// painted in: a cut across the face, a cut through the eye, burns. Everyone made from one base shares one material, so his
// face gets one of its own first. When the view closes, the map he came with is put back.
//
// The copy hangs on a texture of ours (textures/Grudgeborn/face*.dds, 4x4, one for each figure on the page): the game makes
// the object, we put our picture in it. Put and Off: main thread. Paint: inside liveview's draw, where the pipeline is saved.
#include "state.h"

#include <d3d11.h>
#include <d3dcompiler.h>
#include <wrl/client.h>

#include <algorithm>
#include <array>
#include <filesystem>
#include <map>

namespace grudge::facepaint {
namespace {

using Microsoft::WRL::ComPtr;

constexpr std::uint32_t kShown = gb::IScarredFace | gb::IOneEye | gb::IBurned;
constexpr std::uint32_t kMaxSide = 2048;

// The human face map (elves and orcs share it, and the high poly heads): the nose at (0.5, 0.47), an eye at (0.655, 0.33),
// a cheek at (0.64, 0.48). The beasts' eyes lie closer to the nose and lower.
constexpr const char* kShader = R"(
cbuffer Params : register(b0)
{
    float4 size;   // 1/w, 1/h, seed 0..1, 1: a beast's map
    float4 marks;  // cut across the face, cut through the eye, burns; w: 1 when the map is read as linear light
};
Texture2D    face : register(t0);
SamplerState samp : register(s0);

struct VOut { float4 pos : SV_Position; float2 uv : TEXCOORD0; };

VOut VS(uint id : SV_VertexID)
{
    float2 c = float2(id & 1, (id >> 1) & 1);
    VOut o;
    o.pos = float4(c.x * 2.0 - 1.0, 1.0 - c.y * 2.0, 0.0, 1.0);
    o.uv = c;
    return o;
}

float Hash(float2 p) { return frac(sin(dot(p, float2(127.1, 311.7)) + size.z * 43.7) * 43758.5453); }
float Noise(float2 p)
{
    float2 i = floor(p), f = frac(p);
    f = f * f * (3.0 - 2.0 * f);
    return lerp(lerp(Hash(i), Hash(i + float2(1, 0)), f.x), lerp(Hash(i + float2(0, 1)), Hash(i + 1.0), f.x), f.y);
}
float Cloud(float2 p) { return Noise(p) * 0.5 + Noise(p * 2.1 + 7.0) * 0.3 + Noise(p * 4.3 + 19.0) * 0.2; }

// A cut from a to b bent through m: x across it (0 its middle, 1 its lips; below 0 on its upper side), y along it (0..1).
float2 Cut(float2 p, float2 a, float2 m, float2 b, float wide)
{
    p += (float2(Cloud(p * 16.0), Cloud(p * 16.0 + 31.0)) - 0.5) * 0.014 + (float2(Noise(p * 90.0), Noise(p * 90.0 + 5.0)) - 0.5) * 0.0022;
    float2 ab = m - a, bc = b - m;
    float s = saturate(dot(p - a, ab) / dot(ab, ab)), t = saturate(dot(p - m, bc) / dot(bc, bc));
    float2 v1 = p - a - ab * s, v2 = p - m - bc * t;
    bool first = dot(v1, v1) < dot(v2, v2);
    float2 v = first ? v1 : v2, dir = first ? ab : bc;
    float along = first ? s * 0.5 : 0.5 + t * 0.5;
    float w = wide * (0.25 + 0.75 * pow(sin(3.14159 * clamp(along, 0.03, 0.97)), 0.6)) * (0.55 + 0.9 * Noise(float2(along * 11.0, 3.0)));
    return float2(length(v) / w * (dir.x * v.y - dir.y * v.x < 0.0 ? -1.0 : 1.0), along);
}

float3 Scar(float3 c, float2 cut)
{
    float x = abs(cut.x), ends = smoothstep(0.0, 0.10, cut.y) * smoothstep(1.0, 0.90, cut.y);
    float worn = 0.55 + 0.45 * smoothstep(0.25, 0.6, Noise(float2(cut.y * 23.0, 9.0)));      // time has closed it better here than there
    float seam = 1.0 - smoothstep(0.25, 1.05, x);           // healed skin: smooth, paler, tight
    float fold = (1.0 - smoothstep(0.0, 0.75, abs(cut.x + 1.05))) * 0.42 + (1.0 - smoothstep(0.0, 0.7, abs(cut.x - 1.05))) * 0.16;  // deeper on its upper side
    float flush = 1.0 - smoothstep(0.8, 6.0, x);
    float tug = Noise(float2(cut.y * 70.0, 2.0)) * (1.0 - smoothstep(1.0, 3.2, x)) * smoothstep(0.7, 1.2, x);  // the skin drawn in towards it
    float l = dot(c, float3(0.3, 0.59, 0.11));
    c *= lerp(1.0.xxx, float3(1.03, 0.90, 0.87), flush * 0.8 * ends);
    c *= 1.0 - (fold * worn + tug * 0.10) * ends;
    float3 healed = lerp(l.xxx, c, 0.62) * float3(1.36, 1.24, 1.19) + float3(0.030, 0.020, 0.018);
    return lerp(c, healed, seam * worn * ends * 0.80);
}

float3 Burn(float3 c, float2 p, float2 q)
{
    float edge = Cloud(p * 13.0) * 0.6 + Cloud(p * 34.0 + 3.0) * 0.4;
    float burnt = smoothstep(0.0, 0.42, 1.0 - length(q) + (edge - 0.5) * 1.15);
    float2 b = p + (float2(Cloud(p * 21.0), Cloud(p * 21.0 + 11.0)) - 0.5) * 0.05;
    float tight = smoothstep(0.38, 0.66, Cloud(b * 24.0 + 5.0));                       // tight, pale skin between darker, redder folds
    float fold = pow(max(0.0, 1.0 - abs(Cloud(b * float2(30.0, 17.0)) * 2.0 - 1.0)), 7.0);
    float l = dot(c, float3(0.3, 0.59, 0.11));
    float3 raw = lerp(l.xxx, c, 0.75) * lerp(float3(0.98, 0.74, 0.69), float3(1.24, 1.05, 0.99), tight);
    raw *= 1.0 - fold * 0.26;
    return lerp(c, raw, burnt * 0.9);
}

float4 PS(VOut i) : SV_Target
{
    float4 src = face.SampleLevel(samp, i.uv, 0);
    float3 c = marks.w > 0.5 ? pow(max(src.rgb, 0.0), 1.0 / 2.2) : src.rgb;
    float2 p = i.uv;
    if (size.z > 0.5) p.x = 1.0 - p.x;                     // which side of the face
    if (size.w > 0.5) p = float2(0.5 + (p.x - 0.5) * 1.9, p.y - 0.09);
    float slip = (frac(size.z * 17.0) - 0.5) * 0.03;
    if (marks.z > 0.5) {
        c = Burn(c, p, (p - float2(0.70, 0.49 + slip)) / float2(0.125, 0.19));
    }
    if (marks.x > 0.5) c = Scar(c, Cut(p, float2(0.415, 0.255 + slip), float2(0.505, 0.385 + slip), float2(0.655, 0.505 + slip), 0.0058));
    if (marks.y > 0.5) c = Scar(c, Cut(p, float2(0.625, 0.175), float2(0.655, 0.330), float2(0.640, 0.490), 0.0055));
    c = saturate(c);
    return float4(marks.w > 0.5 ? pow(c, 2.2) : c, src.a);
}
)";

struct Params {
    float size[4];
    float marks[4];
};

struct Gpu {
    ID3D11Device* device = nullptr;
    ComPtr<ID3D11VertexShader> vs;
    ComPtr<ID3D11PixelShader> ps;
    ComPtr<ID3D11Buffer> cb;
    ComPtr<ID3D11BlendState> blend;
    bool failed = false;
};
Gpu g_gpu;

struct Painted {
    RE::NiPointer<RE::BSGeometry> face;
    RE::NiPointer<RE::NiSourceTexture> before, ours;
    ComPtr<ID3D11ShaderResourceView> from;  // the map he came with
    ComPtr<ID3D11RenderTargetView> to;
    ComPtr<ID3D11ShaderResourceView> copy;
    std::uint32_t w = 0, h = 0;
    Params params{};
    bool drawn = false;
};
std::map<std::string, Painted, std::less<>> g_painted;  // by figure on the page; main thread only

ID3D11Device* Device() {
    auto* r = RE::BSGraphics::Renderer::GetSingleton();
    return r ? reinterpret_cast<ID3D11Device*>(r->GetRuntimeData().forwarder) : nullptr;
}

RE::BSLightingShaderProperty* Shading(RE::BSGeometry* g) {
    return g ? netimmerse_cast<RE::BSLightingShaderProperty*>(g->GetGeometryRuntimeData().shaderProperty.get()) : nullptr;
}

RE::BSLightingShaderMaterialBase* Material(RE::BSGeometry* g) {
    auto* p = Shading(g);
    return p ? static_cast<RE::BSLightingShaderMaterialBase*>(p->material) : nullptr;
}

// His face: the biggest skin of the face's own kind of shading.
RE::BSGeometry* FaceOf(RE::Actor* a) {
    RE::BSGeometry* best = nullptr;
    float size = 0;
    auto* root = a ? a->Get3D(false) : nullptr;
    if (!root) return nullptr;
    RE::BSVisit::TraverseScenegraphGeometries(root, [&](RE::BSGeometry* g) {
        const auto* m = Material(g);
        if (m && m->GetType() == RE::BSShaderMaterial::Type::kLighting && m->GetFeature() == RE::BSShaderMaterial::Feature::kFaceGen && m->diffuseTexture &&
            g->worldBound.radius > size) {
            best = g;
            size = g->worldBound.radius;
        }
        return RE::BSVisit::BSVisitControl::kContinue;
    });
    return best;
}

int IndexOf(std::string_view slot) {
    static constexpr std::array<std::string_view, 6> kSlots{ "person", "card0", "card1", "card2", "card3", "follower" };
    const auto it = std::ranges::find(kSlots, slot);
    return it == kSlots.end() ? -1 : static_cast<int>(it - kSlots.begin());
}

// Our own small texture, as the game loads it. Never asked for when the file is missing: the game would hand out the one it
// uses for every missing texture, and our picture would be on all of them.
RE::NiPointer<RE::NiSourceTexture> Holder(int index) {
    static std::array<RE::NiPointer<RE::NiSourceTexture>, 6> kept;
    auto& mine = kept[static_cast<std::size_t>(index)];
    if (mine) return mine;
    const auto name = fmt::format("textures\\Grudgeborn\\face{}.dds", index);
    std::error_code ec;
    if (!std::filesystem::exists(std::filesystem::path("Data") / name, ec)) {
        spdlog::info("facepaint: {} is not installed; no marks on faces in the menu", name);
        return nullptr;
    }
    RE::NiPointer<RE::NiTexture> t;
    RE::BSShaderManager::GetTexture(name.c_str(), true, t, false);
    auto* s = t ? netimmerse_cast<RE::NiSourceTexture*>(t.get()) : nullptr;
    if (!s || !s->rendererTexture || !s->rendererTexture->resourceView || s->rendererTexture->width != 4) {
        spdlog::warn("facepaint: {} could not be loaded; no marks on faces in the menu", name);
        return nullptr;
    }
    mine = RE::NiPointer(s);
    return mine;
}

bool IsSrgb(DXGI_FORMAT f) {
    return f == DXGI_FORMAT_R8G8B8A8_UNORM_SRGB || f == DXGI_FORMAT_B8G8R8A8_UNORM_SRGB || f == DXGI_FORMAT_BC1_UNORM_SRGB || f == DXGI_FORMAT_BC2_UNORM_SRGB ||
           f == DXGI_FORMAT_BC3_UNORM_SRGB || f == DXGI_FORMAT_BC7_UNORM_SRGB;
}

bool EnsureGpu(ID3D11Device* device) {
    if (g_gpu.device == device && (g_gpu.ps || g_gpu.failed)) return !g_gpu.failed;
    g_gpu = {};
    g_gpu.device = device;
    g_gpu.failed = true;
    ComPtr<ID3DBlob> vs, ps, err;
    for (auto [entry, target, out] : { std::tuple{ "VS", "vs_5_0", std::addressof(vs) }, std::tuple{ "PS", "ps_5_0", std::addressof(ps) } })
        if (FAILED(D3DCompile(kShader, std::strlen(kShader), "GrudgebornFacePaint", nullptr, nullptr, entry, target, D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, out->GetAddressOf(), &err))) {
            spdlog::error("facepaint: {}", err ? static_cast<const char*>(err->GetBufferPointer()) : "the shader does not compile");
            return false;
        }
    D3D11_BUFFER_DESC bd{ sizeof(Params), D3D11_USAGE_DEFAULT, D3D11_BIND_CONSTANT_BUFFER, 0, 0, 0 };
    D3D11_BLEND_DESC bl{};
    bl.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
    if (FAILED(device->CreateVertexShader(vs->GetBufferPointer(), vs->GetBufferSize(), nullptr, &g_gpu.vs)) ||
        FAILED(device->CreatePixelShader(ps->GetBufferPointer(), ps->GetBufferSize(), nullptr, &g_gpu.ps)) || FAILED(device->CreateBuffer(&bd, nullptr, &g_gpu.cb)) ||
        FAILED(device->CreateBlendState(&bl, &g_gpu.blend)))
        return false;
    g_gpu.failed = false;
    return true;
}

// The game's texture object shows our picture from now on: it owns one reference to each, as it did of its own.
void Fill(RE::NiSourceTexture& t, ID3D11Texture2D* tex, ID3D11ShaderResourceView* srv, std::uint32_t w, std::uint32_t h, std::uint32_t mips) {
    auto& r = *t.rendererTexture;
    auto* oldTex = reinterpret_cast<ID3D11Resource*>(r.texture);
    auto* oldSrv = reinterpret_cast<ID3D11ShaderResourceView*>(r.resourceView);
    tex->AddRef();
    srv->AddRef();
    r.texture = reinterpret_cast<decltype(r.texture)>(static_cast<ID3D11Resource*>(tex));
    r.resourceView = reinterpret_cast<decltype(r.resourceView)>(srv);
    r.width = static_cast<std::uint16_t>(w);
    r.height = static_cast<std::uint16_t>(h);
    r.mips = static_cast<std::uint8_t>(mips);
    if (oldSrv) oldSrv->Release();
    if (oldTex) oldTex->Release();
}

}  // namespace

void Put(std::string_view slot, RE::Actor* a, std::uint32_t injuries, std::uint32_t person) {
    Off(slot);
    const int index = IndexOf(slot);
    auto* device = Device();
    if (index < 0 || !a || !device || !(injuries & kShown)) return;
    auto* face = FaceOf(a);
    auto* material = Material(face);
    const auto* had = material && material->diffuseTexture ? material->diffuseTexture->rendererTexture : nullptr;
    if (!had || !had->resourceView) {
        spdlog::info("facepaint: {:08X} shows no face to mark", a->GetFormID());
        return;
    }
    const auto ours = Holder(index);
    if (!ours) return;

    Painted p;
    p.from = reinterpret_cast<ID3D11ShaderResourceView*>(had->resourceView);
    D3D11_SHADER_RESOURCE_VIEW_DESC view{};
    p.from->GetDesc(&view);
    p.w = std::clamp<std::uint32_t>(had->width, 256, kMaxSide);
    p.h = std::clamp<std::uint32_t>(had->height, 256, kMaxSide);
    const bool srgb = IsSrgb(view.Format);
    D3D11_TEXTURE2D_DESC td{};
    td.Width = p.w, td.Height = p.h, td.ArraySize = 1, td.SampleDesc.Count = 1;
    td.Format = srgb ? DXGI_FORMAT_R8G8B8A8_UNORM_SRGB : DXGI_FORMAT_R8G8B8A8_UNORM;
    td.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
    td.MiscFlags = D3D11_RESOURCE_MISC_GENERATE_MIPS;
    ComPtr<ID3D11Texture2D> tex;
    if (FAILED(device->CreateTexture2D(&td, nullptr, &tex)) || FAILED(device->CreateRenderTargetView(tex.Get(), nullptr, &p.to)) ||
        FAILED(device->CreateShaderResourceView(tex.Get(), nullptr, &p.copy))) {
        spdlog::warn("facepaint: no texture of {}x{} to be had", p.w, p.h);
        return;
    }
    tex->GetDesc(&td);
    Fill(*ours, tex.Get(), p.copy.Get(), p.w, p.h, td.MipLevels);

    const float seed = static_cast<float>((person * 2654435761u) >> 16 & 0xFFFF) / 65536.0f;
    const auto* race = a->GetRace();
    const std::string_view kind = race && race->GetFormEditorID() ? race->GetFormEditorID() : "";
    const bool beast = kind.contains("Khajiit") || kind.contains("Argonian") || a->HasKeywordString("IsBeastRace");
    p.params = { { 1.0f / p.w, 1.0f / p.h, seed, beast ? 1.0f : 0.0f },
                 { injuries & gb::IScarredFace ? 1.0f : 0.0f, injuries & gb::IOneEye ? 1.0f : 0.0f, injuries & gb::IBurned ? 1.0f : 0.0f, srgb ? 1.0f : 0.0f } };
    p.before = material->diffuseTexture;
    p.ours = ours;
    p.face = RE::NiPointer(face);

    // A material of his own, made by the game: the one he has may be on others too.
    auto* own = static_cast<RE::BSLightingShaderMaterialBase*>(material->Create());
    if (!own) return;
    own->CopyMembers(material);
    own->diffuseTexture = ours;
    auto* shading = Shading(face);
    shading->SetMaterial(own, true);
    if (shading->material != own) delete own;  // the game took a copy
    if (auto* now = Material(face); !now || now->diffuseTexture != ours) {
        spdlog::warn("facepaint: {:08X}'s face did not take the marks", a->GetFormID());
        return;
    }
    spdlog::info("facepaint: {:08X} shows what he carries for life ({:#x}) on a map of {}x{}", a->GetFormID(), injuries & kShown, p.w, p.h);
    g_painted.insert_or_assign(std::string(slot), std::move(p));
}

void Off(std::string_view slot) {
    const auto it = g_painted.find(slot);
    if (it == g_painted.end()) return;
    if (auto* m = Material(it->second.face.get()); m && m->diffuseTexture == it->second.ours) m->diffuseTexture = it->second.before;
    g_painted.erase(it);
}

void AllOff() {
    while (!g_painted.empty()) Off(std::string(g_painted.begin()->first));
}

void Paint(ID3D11Device* device, ID3D11DeviceContext* c) {
    if (std::ranges::all_of(g_painted, [](const auto& kv) { return kv.second.drawn; })) return;
    const bool ready = EnsureGpu(device);
    for (auto& [slot, p] : g_painted) {
        if (std::exchange(p.drawn, true)) continue;
        if (!ready) {  // his face as it is, not a black one
            if (auto* m = Material(p.face.get()); m && m->diffuseTexture == p.ours) m->diffuseTexture = p.before;
            continue;
        }
        const D3D11_VIEWPORT vp{ 0, 0, static_cast<float>(p.w), static_cast<float>(p.h), 0, 1 };
        ID3D11RenderTargetView* rtv = p.to.Get();
        ID3D11Buffer* cb = g_gpu.cb.Get();
        ID3D11ShaderResourceView* srv = p.from.Get();
        ID3D11ShaderResourceView* none = nullptr;
        const float zero[4]{};
        c->UpdateSubresource(cb, 0, nullptr, &p.params, 0, 0);
        c->RSSetViewports(1, &vp);
        c->OMSetRenderTargets(1, &rtv, nullptr);
        c->OMSetBlendState(g_gpu.blend.Get(), zero, 0xFFFFFFFF);
        c->VSSetShader(g_gpu.vs.Get(), nullptr, 0);
        c->PSSetShader(g_gpu.ps.Get(), nullptr, 0);
        c->PSSetConstantBuffers(0, 1, &cb);
        c->PSSetShaderResources(0, 1, &srv);
        c->Draw(4, 0);
        c->PSSetShaderResources(0, 1, &none);
        ID3D11RenderTargetView* off = nullptr;
        c->OMSetRenderTargets(1, &off, nullptr);
        c->GenerateMips(p.copy.Get());
    }
}

}  // namespace grudge::facepaint
