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

    struct tRegisteredCorona
    {
        CVector position;
        u32 id;
        void* texture;
        u8 fields[28];
        u8 faded;
        u8 flags[11];
    };

    class CCoronas
    {
    public:
        static tSunRadii SunRadii(const CTimeCycle::Row& time, float altitude, eStory sky = eStory::VCS,
                                  u8 jitter = 128);
        struct tProjection
        {
            float x, y;
        };
        static tProjection SkyProjection();
        static float SunScale(float extent, float field, float adjusted, float depth);
        static void RenderSun(const CTimeCycle::Row& time, tSunIntensity intensity, void* raster, eStory sky,
                              u8 jitter);
        static void HideSun();
        static std::span<tRegisteredCorona> Registered();
        static void ReleaseScriptLights(std::span<void* const> textures);
        static bool RegisterScriptLight(u32 id, CVector position, float size, void* image, u8 flare,
                                        u8 red, u8 green, u8 blue, u8 alpha = 255, float farClip = 150.f,
                                        void* vehicle = nullptr);
        static CVector CameraPosition();
        static bool Project(const CVector& position, CVector& screen, float& scale, bool checkFar);

        CCoronas() = default;
        CCoronas(const CCoronas&) = delete;
        CCoronas& operator=(const CCoronas&) = delete;
        ~CCoronas();
        bool Begin(unsigned texture, bool depthTest, void* raster = nullptr, bool alphaBlend = false);
        bool BeginLines();

    private:
        bool Bind(void* raster, bool depthTest, bool alphaBlend);
        uintptr_t m_aPrevious[7]{};
        bool m_bActive = false;
    };
} // namespace stories
