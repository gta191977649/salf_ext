#pragma once
#include "Renderer/WaterLevel.h"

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
        void Render(void(__cdecl* original)(), const CTimeCycle::Row& row, float& alpha, float cameraZ);
        void Shade(std::span<CWaterLevel::tVertex> vertices);
        static void Install();

    private:
        CWaterLevel m_Level;
        void* m_pDictionary = nullptr;
        void* m_pSurface = nullptr;
        void* m_pWake = nullptr;
        bool m_bReported = false;
        unsigned m_nShaded = 0;
    };
} // namespace stories::host
