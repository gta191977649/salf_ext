#pragma once
#include "Core/General.h"

namespace stories
{
    class CModelBindings;
    namespace sa
    {
        class CVehicleFeatures
        {
        public:
            static constexpr uintptr_t PoliceCheck = 0x6D2370, SirenCheck = 0x6D8470;
            static constexpr uintptr_t UpdateMovingCollision = 0x6A1460;
            static void Install();
            static void Bind(const CModelBindings* bindings);
            static int Role(int model);
            static bool ForkSupport(u8* car, float& heel, float& toe, float& halfWidth, float& blade);
        };
    }
} // namespace stories
