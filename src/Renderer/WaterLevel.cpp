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

    void CWaterLevel::UpdateLiberty(const CTimeCycle::Row& row, CVector eye, float wind, uint32_t ms)
    {
        // SLUS-21423 0x20DE28 and 0x20EBA0 submit opaque water independently of timecyc alpha.
        // Use SA's matching split only to recognise its second copy of each surface.
        m_nAlpha = 255;
        m_nHostDetail = m_nAlpha / 2;
        m_nHostBase = 256 * m_nHostDetail / (256 - m_nHostDetail);
        auto channel = [](float value) { return uint32_t(value) & 0xfeu; };
        m_nBaseColour = (channel(row[50]) << 16) | (channel(row[51]) << 8) | channel(row[52]);
        m_Eye = eye;
        const float frames = std::min(ms - m_nPrevious, 100u) * .03f;
        if (m_nPrevious)
            m_fScroll = std::fmod(m_fScroll + frames * (.0006f + wind * .0005f), 1.f);
        m_nPrevious = ms;
        const float phase = float(ms & 4095) * .0015339355f;
        for (unsigned i = 0; i < m_aWaves.size(); ++i)
        {
            m_aWaves[i] = (wind * .4f + .2f) * std::sin(phase + float(i) * .3926875f);
            m_aCrossWaves[i] = (wind * .1f + .05f) * std::sin(phase + (float(i) - 17.f) * .3926875f);
        }
    }

    float CWaterLevel::LibertyWave(float x, float y) const
    {
        // 0x20FAC8. The 17th sample is a copy of the first on both axes of a 32-unit tile.
        const auto sample = [](float p) { return int(std::floor(p * .5f)) & 15; };
        const int i = sample(x), j = sample(y);
        return m_aWaves[i + j] + m_aCrossWaves[17 + j - i];
    }

    bool CWaterLevel::IsDetail(const tVertex& vertex) const
    {
        return (vertex.colour >> 24) == m_nHostDetail;
    }

    unsigned CWaterLevel::ShadeLiberty(std::span<tVertex> vertices, bool reflection) const
    {
        unsigned count = 0;
        for (auto& vertex : vertices)
        {
            const float x = vertex.position[0], y = vertex.position[1];
            const float dx = x - m_Eye.x, dy = y - m_Eye.y;
            const float distance = std::sqrt(dx * dx + dy * dy);
            // Transition to the flat mesh over one tile around the PS2 120-unit cutoff.
            const float near = std::clamp((LibertyFlatDistance - distance) / 32.f, 0.f, 1.f);
            if (!reflection)
            {
                if (IsDetail(vertex))
                    continue;
                const auto alpha = vertex.colour >> 24;
                vertex.colour = m_nBaseColour | ((alpha == m_nHostBase ? 255u : alpha) << 24);
                vertex.u = x / 32.f + m_fScroll;
                vertex.v = y / 32.f + m_fScroll;
                if (near > 0.f)
                    vertex.position[2] += near * LibertyWave(x, y);
            }
            else
            {
                // Approximate the PS2 second texture stage with the displaced surface normal.
                vertex.colour = m_nBaseColour | (uint32_t(near * 255.f) << 24);
                if (near == 0.f)
                    continue;
                const float dz = m_Eye.z - vertex.position[2];
                const float inv = .5f / std::max(.01f, std::sqrt(distance * distance + dz * dz));
                vertex.u = .5f + dx * inv + .25f * (LibertyWave(x - 2.f, y) - LibertyWave(x + 2.f, y));
                vertex.v = .5f + dy * inv + .25f * (LibertyWave(x, y - 2.f) - LibertyWave(x, y + 2.f));
            }
            ++count;
        }
        return count;
    }
} // namespace stories
