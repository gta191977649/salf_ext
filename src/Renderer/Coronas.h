#pragma once
#include <span>
#include "Core/Vector.h"
#include "Renderer/TimeCycle.h"

namespace stories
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
        static void ReleaseScriptLights(std::span<void* const> textures);
        static bool RegisterScriptLight(u32 id, CVector position, float size, void* image, u8 flare,
                                        u8 red, u8 green, u8 blue, u8 alpha = 255, float farClip = 150.f);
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
} // namespace stories
