#pragma once
#include <cstdint>
#include <span>
#include "Renderer/TimeCycle.h"

namespace stories
{
    class CWaterLevel
    {
    public:
        // SA's D3D9 RxObjSpace3DLitVertex uses packed ARGB and one UV pair.
        struct tVertex
        {
            float position[3], normal[3];
            uint32_t colour;
            float u, v;
        };
        static_assert(sizeof(tVertex) == 36 && offsetof(tVertex, colour) == 24);
        static float CameraWaterHeight(float surfaceZ, float eyeZ, float probeZ);
        static uint8_t GetWaterAlpha(uint8_t alpha, float cameraZ);
        static uint8_t GetBlendAlpha(uint8_t alpha);
        void SetWaterColour(const CTimeCycle::Row& row, float cameraZ);
        unsigned Shade(std::span<tVertex> vertices) const;

        static constexpr int LibertyFlatDistance = 136;
        void UpdateLiberty(const CTimeCycle::Row& row, CVector eye, float wind, uint32_t ms);
        float LibertyWave(float x, float y) const;
        unsigned ShadeLiberty(std::span<tVertex> vertices, bool reflection) const;
        bool IsDetail(const tVertex& vertex) const;

        uint8_t m_nAlpha = 0;

    private:
        uint32_t m_nBaseColour = 0, m_nDetailColour = 0;
        unsigned m_nHostBase = 0, m_nHostDetail = 0;
        CVector m_Eye{};
        uint32_t m_nPrevious = 0;
        float m_fScroll = 0.f;
        std::array<float, 33> m_aWaves{}, m_aCrossWaves{};
    };
} // namespace stories
