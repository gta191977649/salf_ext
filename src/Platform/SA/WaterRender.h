#pragma once
#include "Renderer/WaterLevel.h"

namespace stories
{
    class CWeather;
}

namespace stories::host
{
    class CWaterRender
    {
    public:
        CWaterRender() = default;
        ~CWaterRender();
        CWaterRender(const CWaterRender&) = delete;
        CWaterRender& operator=(const CWaterRender&) = delete;
        void Initialise();
        void* ParticleTexture(const char* name) const;
        void* ParticleRaster(const char* name) const;
        void Render(void(__cdecl* original)(), const CWeather& weather, float& alpha, CVector eye);
        bool Shade(std::span<CWaterLevel::tVertex> vertices);
        static void Install();

    private:
        CWaterLevel m_Level;
        void* m_pDictionary = nullptr;
        void* m_pSurface = nullptr;
        void* m_pWake = nullptr;
        void* m_pReflection = nullptr;
        bool RenderLiberty(std::span<CWaterLevel::tVertex> vertices);
        bool m_bLiberty = false, m_bReported = false, m_bReflectionReported = false;
        unsigned m_nReflections = 0;
        unsigned m_nShaded = 0;
    };
} // namespace stories::host
