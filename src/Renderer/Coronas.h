#pragma once
#include "Core/Vector.h"
#include "Renderer/TimeCycle.h"

namespace vcs
{
    struct tSunRadii
    {
        float core, halo;
    };

    struct tSunIntensity
    {
        u8 core, halo;
    };

    class CCoronas
    {
    public:
        static tSunRadii SunRadii(const CTimeCycle::Row& time, float altitude);
        struct tProjection
        {
            float x, y;
        };
        static tProjection SkyProjection();
        static float SunScale(float extent, float field, float adjusted, float depth);
        static void RenderSun(const CTimeCycle::Row& time, tSunIntensity intensity, void* raster);
        static void HideSun();
        static CVector CameraPosition();
        static bool Project(const CVector& position, CVector& screen, float& scale, bool checkFar);

        CCoronas() = default;
        CCoronas(const CCoronas&) = delete;
        CCoronas& operator=(const CCoronas&) = delete;
        ~CCoronas();
        bool Begin(unsigned texture, bool depthTest, void* raster = nullptr, bool alphaBlend = false);

    private:
        uintptr_t m_aPrevious[7]{};
        bool m_bActive = false;
    };
} // namespace vcs
