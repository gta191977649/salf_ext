#pragma once

#include <cstddef>
#include <cstdint>
#include "Animation/AnimBlendAssociation.h"

namespace stories::sa
{
    // SA 1.0 US RenderWare ABI. Only the prefix of RtAnimInterpolatorInfo is needed.
    inline constexpr std::uint32_t AnimBlendPlugin = 0x0253F2FB;

    struct tAnimCallbacks
    {
        std::uintptr_t apply, blend;
        void(__cdecl* interpolate)(void*, void*, void*, float, void*);
        std::uintptr_t add;
    };

    struct tAnimScheme
    {
        std::uint32_t type;
        std::int32_t poseStride, keyStride;
        tAnimCallbacks callbacks;
    };

    struct tAnimClip
    {
        const tAnimScheme* scheme;
        std::int32_t frames;
        std::uint32_t flags;
        float duration;
        void* keys;
        void* custom;
    };

    struct tAnimInterpolator
    {
        tAnimClip* clip;
        float time;
        void* next;
        std::byte events[0x14];
        std::int32_t maxStride, poseStride, keyStride, nodes;
        std::byte parent[0xC];
        tAnimCallbacks callbacks;
        // One inline pose per hierarchy node follows this header.
    };

    static_assert(sizeof(tAnimCallbacks) == 0x10 && offsetof(tAnimScheme, callbacks) == 0xC);
    static_assert(sizeof(tAnimClip) == 0x18 && offsetof(tAnimClip, keys) == 0x10);
    static_assert(sizeof(tAnimInterpolator) == 0x4C && offsetof(tAnimInterpolator, nodes) == 0x2C &&
                  offsetof(tAnimInterpolator, callbacks) == 0x3C);

    bool InitialiseAnimBlend(tAnimInterpolator& interpolator, tAnimClip& clip);
    void InterpolateCutsceneRotations(tAssociationState& animation);
    bool SeekCutsceneAnimation(int handle, const char* name, float progress);
} // namespace stories::sa
