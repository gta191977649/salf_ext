#include "Renderer/WaterLevel.h"
#include <algorithm>

namespace stories
{
    float CWaterLevel::CameraWaterHeight(float surfaceZ, float eyeZ, float probeZ)
    {
        // The caller subtracts the forward probe Z. Preserve the signed depth at the eye instead.
        return probeZ + (surfaceZ - eyeZ);
    }

    uint8_t CWaterLevel::GetWaterAlpha(uint8_t alpha, float cameraZ)
    {
        // SLUS-21590 0x270830. Truncate the timecycle byte before interpolating in world Z.
        const int minimum = std::max(200, int(alpha));
        if (cameraZ <= 15.f)
            return uint8_t(minimum);
        if (cameraZ >= 35.f)
            return 255;
        return uint8_t(minimum + int((255 - minimum) * ((cameraZ - 15.f) / 20.f)));
    }

    uint8_t CWaterLevel::GetBlendAlpha(uint8_t alpha)
    {
        // GS ALPHA_1.FIX has seven fractional bits.
        return uint8_t(((alpha >> 1) * 255 + 64) / 128);
    }

    void CWaterLevel::SetWaterColour(const CTimeCycle::Row& row, float cameraZ)
    {
        m_nAlpha = GetWaterAlpha(uint8_t(row[53]), cameraZ);
        const unsigned blend = GetBlendAlpha(m_nAlpha);
        const uint32_t rgb = (uint32_t(row[50]) << 16) | (uint32_t(row[51]) << 8) | uint32_t(row[52]);

        // SA submits two scrolling layers. Its integer split uses 256 as the denominator.
        // Keep the second layer and solve base * (1 - detail) + detail for a D3D9 UNORM target.
        m_nHostDetail = m_nAlpha / 2;
        m_nHostBase = 256 * m_nHostDetail / (256 - m_nHostDetail);
        const unsigned remaining = 255 - m_nHostDetail;
        const unsigned base = ((blend - m_nHostDetail) * 255 + remaining / 2) / remaining;
        m_nBaseColour = rgb | (base << 24);
        m_nDetailColour = rgb | (m_nHostDetail << 24);
    }

    unsigned CWaterLevel::Shade(std::span<tVertex> vertices) const
    {
        unsigned count = 0;
        for (auto& vertex : vertices)
        {
            // Leave edge fades alone. Positions, tessellation, flow and UV animation stay with SA.
            const unsigned alpha = vertex.colour >> 24;
            if (alpha == m_nHostBase)
                vertex.colour = m_nBaseColour;
            else if (alpha == m_nHostDetail)
                vertex.colour = m_nDetailColour;
            else
                continue;
            ++count;
        }
        return count;
    }
} // namespace stories
