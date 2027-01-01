#pragma once
#include "Core/General.h"

namespace stories::sa
{
    // SA US 1.0 CPickup pool record. The object can disappear and respawn
    // while the same street pickup reference remains valid.
    struct tPickup
    {
        float revenue;
        u8* object;
        u32 ammo, regeneration;
        int16_t x, y, z;
        uint16_t money, model, reference;
        u8 type, flags, padding[2];

        static const tPickup* Resolve(int handle);
        static void InstallWeaponDrops();
        bool ApplyVisual(int visual) const;
    };
    static_assert(sizeof(tPickup) == 0x20 && offsetof(tPickup, object) == 4 &&
                  offsetof(tPickup, model) == 0x18 && offsetof(tPickup, type) == 0x1C);
} // namespace stories::sa
