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
            static constexpr uintptr_t UpdateWheelMatrix = 0x6AA290, AutomobilePreRender = 0x6AAB50;
            static constexpr unsigned VehicleStructure = 0x5C;
            static constexpr unsigned OverheatParticle = 0x578, FxOffset = 0x40;
            static constexpr uintptr_t FxFrustumCenter = 0xA9AE80 + 0x34; // FxManager_c::GetFrustumInfo, 0x4A9130
            static constexpr uintptr_t DamageParticleCall = 0x6AB34B;
            static constexpr uintptr_t HeadLightEffect = 0x6E0A50, TailLightEffect = 0x6E1780;
            static constexpr uintptr_t VehicleLights = 0x6E1A60;
            static constexpr unsigned LightDamage = 0x5B0, RenderLights = 0x584;
            static void Install();
            static void Bind(const CModelBindings* bindings);
            static void SetSourceFlags(uint16_t model, bool enabled);
            static int Role(int model);
            static bool ForkSupport(u8* car, float& heel, float& toe, float& halfWidth, float& blade);
        };
    }
} // namespace stories
