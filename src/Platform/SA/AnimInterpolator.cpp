#include "Platform/SA/AnimInterpolator.h"

namespace stories::sa
{
    bool InitialiseAnimBlend(tAnimInterpolator& interpolator, tAnimClip& clip)
    {
        // CClumpModelInfo::CreateInstance attaches an empty RpAnimBlend clip with two
        // nominal keys per bone. Its callback constructs the initial pose without
        // reading those keys. As in SilentPatch, leave that pose intact. RenderWare's
        // generic keyFrame1/2 header would overwrite the quaternion's X and Y.
        const auto* scheme = clip.scheme;
        const auto nodes = interpolator.nodes;
        if (!scheme || scheme->type != AnimBlendPlugin || scheme->poseStride != 0x1C ||
            scheme->keyStride != 0x24 || !scheme->callbacks.interpolate || !clip.keys ||
            interpolator.maxStride < scheme->poseStride || nodes <= 0 || nodes > clip.frames / 2)
            return false;

        const auto keys = reinterpret_cast<std::uintptr_t>(clip.keys);
        const auto poses = reinterpret_cast<std::uintptr_t>(&interpolator + 1);
        const auto count = static_cast<std::uintptr_t>(nodes);
        if (count > (UINTPTR_MAX - keys) / (2 * scheme->keyStride) ||
            count > (UINTPTR_MAX - poses) / scheme->poseStride)
            return false;

        interpolator.clip = &clip;
        interpolator.time = 0.f;
        interpolator.poseStride = scheme->poseStride;
        interpolator.keyStride = scheme->keyStride;
        interpolator.callbacks = scheme->callbacks;
        const auto span = count * scheme->keyStride;
        for (std::uintptr_t i = 0; i < count; ++i)
        {
            const auto key = keys + i * scheme->keyStride;
            auto* pose = reinterpret_cast<void*>(poses + i * scheme->poseStride);
            scheme->callbacks.interpolate(pose, reinterpret_cast<void*>(key), reinterpret_cast<void*>(key + span),
                                          0.f, clip.custom);
        }
        interpolator.next = reinterpret_cast<void*>(keys + 2 * span);
        return true;
    }
} // namespace stories::sa
