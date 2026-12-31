// A pair of shaders compiled on another thread while the game loads: compiled when the menu first opened, they held the game
// for some 130 ms (2026-12-29).
#pragma once

#include <d3dcompiler.h>
#include <wrl/client.h>

#include <cstring>
#include <future>
#include <memory>
#include <string>
#include <tuple>

namespace grudge {
struct ShaderPair {
    Microsoft::WRL::ComPtr<ID3DBlob> vs, ps;
    HRESULT hr = S_OK;
    std::string error;
};

// The source must live as long as the program does.
inline std::shared_future<ShaderPair> CompileAhead(const char* source, const char* name) {
    return std::async(std::launch::async, [source, name] {
        ShaderPair out;
        for (auto [entry, target, blob] : { std::tuple{ "VS", "vs_5_0", std::addressof(out.vs) }, std::tuple{ "PS", "ps_5_0", std::addressof(out.ps) } }) {
            Microsoft::WRL::ComPtr<ID3DBlob> err;
            out.hr = D3DCompile(source, std::strlen(source), name, nullptr, nullptr, entry, target, D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, blob->ReleaseAndGetAddressOf(), &err);
            if (SUCCEEDED(out.hr)) continue;
            out.error = err ? static_cast<const char*>(err->GetBufferPointer()) : "the shader does not compile";
            break;
        }
        return out;
    }).share();
}
}
