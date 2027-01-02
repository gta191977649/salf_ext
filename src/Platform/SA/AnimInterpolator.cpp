#include "Platform/SA/AnimInterpolator.h"
#include "Platform/SA/Addresses.h"

namespace stories::sa
{
    void InterpolateCutsceneRotations(tAssociationState& animation)
    {
        // ANP3 rounding can push the dot product of distinct rotations to 1.
        // SA's zero-angle Slerp copies the next key. At one quantisation unit
        // sin(t * theta) / sin(theta) rounds to t, preserving subframe motion.
        constexpr float scale = 4096.f;
        for (unsigned i = 0; i < animation.nodeCount; ++i)
        {
            auto& node = animation.nodes[i];
            if (node.sequence && node.current != node.previous && node.theta == 0.f)
            {
                node.theta = 1.f / scale;
                node.invSinTheta = scale;
            }
        }
    }

    bool SeekCutsceneAnimation(int handle, const char* name, float progress)
    {
        auto ped = reinterpret_cast<std::byte*(__cdecl*)(int)>(addr::GetPed)(handle);
        auto clump = ped ? *reinterpret_cast<void**>(ped + addr::EntityClump) : nullptr;
        if (!clump)
            return false;
        auto find = reinterpret_cast<tAssociationState*(__cdecl*)(void*, const char*)>(addr::GetAssociation);
        auto* animation = find(clump, name);
        if (!animation)
            return false;
        // The director owns the clock. SetCurrentTime rebuilds each node's
        // interpolation weights, so correct them after every seek.
        animation->speed = 0.f;
        const auto* hierarchy = static_cast<const std::byte*>(animation->hierarchy);
        const float duration = *reinterpret_cast<const float*>(hierarchy + addr::HierarchyDuration);
        reinterpret_cast<void(__thiscall*)(tAssociationState*, float)>(addr::SetAnimationTime)(
            animation, progress * duration);
        InterpolateCutsceneRotations(*animation);
        return true;
    }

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
