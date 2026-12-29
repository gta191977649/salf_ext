#pragma once
#include "Core/Vector.h"
namespace stories::sa
{
    // SA 1.0 US FxSystem_c and FxSystemBP_c use intrusive lists. These
    // prefixes describe only the fields needed to expire world particles.
    struct tFxSystem;
    struct tFxParticle
    {
        tFxParticle *prev, *next;
        float life, elapsed;
        CVector position, velocity;
        tFxSystem* system;
    };
    struct tFxPrimitive
    {
        u8 prefix[0x20];
        tFxParticle *head, *tail;
        unsigned count;
    };
    struct tFxBlueprint
    {
        u8 prefix[0x1b], count;
        tFxPrimitive** primitives;
        void* sphere;
    };
    struct tFxSystem
    {
        tFxSystem *prev, *next;
        tFxBlueprint* blueprint;
    };
    static_assert(sizeof(tFxParticle) == 0x2c && offsetof(tFxParticle, position) == 0x10);
    static_assert(offsetof(tFxPrimitive, head) == 0x20 && sizeof(tFxBlueprint) == 0x24);
    static_assert(offsetof(tFxSystem, blueprint) == 8);
} // namespace stories::sa
