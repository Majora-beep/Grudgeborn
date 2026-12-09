#pragma once
// The part of Phantasm's C ABI that Grudgeborn uses, declared here so the plugin builds and runs without Phantasm.
// Layout and meaning from Phantasm_API.h (github.com/Severause/Phantasm, api/Phantasm_API.h, version 1.3.0),
// Copyright (c) 2026 Severause, MIT License. Phantasm's own rules apply: Interface1 and its structs only grow at the
// end and carry their size, so a function or field added after the first build is read only when `size` covers it.
// Keep every member in the original order: these are binary layouts, not a wrapper.
#include <cstddef>
#include <cstdint>

struct ID3D11ShaderResourceView;

namespace grudge::phantasm::abi {

inline constexpr std::uint32_t kInterface1 = 1;
using RequestPluginAPIFn = void* (*)(std::uint32_t interfaceVersion);

using ClientId = std::uint32_t;  // 0 = none
using ViewId = std::uint32_t;    // 0 = none; never reused within a process

enum class Result : std::int32_t {
    Ok = 0,
    BadArgument = 1,
    UnknownClient = 2,
    UnknownView = 3,
    NotOwner = 4,
    NameTaken = 5,
    Unsupported = 6,
    BadThread = 7,
    TooMany = 8,
};

enum class Framing : std::uint32_t { Figure = 0, Portrait = 1, Cutout = 2 };

enum class EventKind : std::uint32_t { Shown = 1, Waiting = 2, Ended = 3, Reply = 4 };

struct Event {
    std::uint32_t size;
    EventKind kind;
    ViewId view;
    std::uint32_t actorFormId;
    const char* reason;
    const char* imageName;
    const char* imageUrl;
    ID3D11ShaderResourceView* srv;
    std::uint32_t width;
    std::uint32_t height;
    bool lastSeen;
    const char* key;
    const char* json;
};
using EventFn = void (*)(const Event* event, void* user);

struct Still {
    std::uint32_t size;
    std::uint32_t requestId;
    bool ok;
    const char* reason;
    std::uint32_t width, height;
    const std::uint8_t* rgba;
    float standingPx;
    std::uint32_t reserved0;
    bool classicPose;  // since 0.4.0
};
using StillFn = void (*)(const Still* still, void* user);

struct Interface1 {
    std::uint32_t size;
    std::uint32_t interfaceVersion;
    std::uint32_t pluginVersion;  // MAJOR*10000 + MINOR*100 + PATCH

    Result (*RegisterClient)(const char* name, EventFn onEvent, void* user, ClientId* out);
    Result (*ReleaseClient)(ClientId client);
    Result (*OpenView)(ClientId client, const char* slot, std::uint32_t actorFormId, std::uint32_t width, std::uint32_t height,
                       Framing framing, ViewId* out);
    Result (*CloseView)(ViewId view);
    Result (*ResizeView)(ViewId view, std::uint32_t width, std::uint32_t height);
    Result (*Orbit)(ViewId view, float dx, float dy);
    Result (*Zoom)(ViewId view, float dz, float u, float v);
    Result (*Refresh)(ViewId view);
    Result (*SetHint)(ViewId view, const char* key, const char* value);
    Result (*QueryHint)(ViewId view, const char* key);
    Result (*RequestStill)(ClientId client, std::uint32_t actorFormId, std::uint32_t width, std::uint32_t height, Framing framing,
                           StillFn done, void* user, std::uint32_t* requestId);
    Result (*RebuildActor3D)(std::uint32_t actorFormId, const char* who);
    // Added after the first build of Interface1: check `size` (Has()) before calling.
    Result (*OpenItemView)(ClientId client, const char* slot, std::uint32_t itemFormId, std::uint32_t width, std::uint32_t height,
                           ViewId* out);
    Result (*CancelStill)(ClientId client, std::uint32_t requestId);
    Result (*RequestStillHinted)(ClientId client, std::uint32_t actorFormId, std::uint32_t width, std::uint32_t height, Framing framing,
                                 const char* hints, StillFn done, void* user, std::uint32_t* requestId);
    Result (*RequestItemStill)(ClientId client, std::uint32_t itemFormId, std::uint32_t width, std::uint32_t height, const char* hints,
                               StillFn done, void* user, std::uint32_t* requestId);
};

// True when this Phantasm's table reaches member `m` (offset + size within its reported size).
#define GB_PHANTASM_HAS(api, m) \
    ((api)->size >= offsetof(::grudge::phantasm::abi::Interface1, m) + sizeof(::grudge::phantasm::abi::Interface1::m))

}  // namespace grudge::phantasm::abi
