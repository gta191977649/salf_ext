#include "Debug/FrameCounter.h"
#include <d3d9.h>
#include <algorithm>
#include <array>
#include <cstdio>
#include <string_view>

namespace stories::debug
{
    unsigned CFrameCounter::Sample(std::uint64_t now)
    {
        if (!m_nPrevious || now - m_nPrevious > 1500)
        {
            m_nStart = now;
            m_nFrames = m_nRate = 0;
        }
        else
        {
            ++m_nFrames;
            const auto elapsed = now - m_nStart;
            if (elapsed >= 500)
            {
                m_nRate = unsigned((m_nFrames * 1000ull + elapsed / 2) / elapsed);
                m_nFrames = 0;
                m_nStart = now;
            }
        }
        m_nPrevious = now;
        return m_nRate;
    }

    void CFrameCounter::Draw(IDirect3DDevice9* device, std::uint64_t now, const tFrameInfo* info)
    {
        // Count actual ShowRaster calls, independent of game speed and SCM ticks.
        const auto fps = Sample(now);
        D3DVIEWPORT9 view{};
        if ((!fps && !info) || FAILED(device->GetViewport(&view)) || view.Width < 320 || view.Height < 240)
            return;
        constexpr unsigned char glyphs[][7] = {
            {14, 17, 19, 21, 25, 17, 14}, {4, 12, 4, 4, 4, 4, 14},      {14, 17, 1, 2, 4, 8, 31},
            {30, 1, 1, 14, 1, 1, 30},     {2, 6, 10, 18, 31, 2, 2},     {31, 16, 16, 30, 1, 1, 30},
            {14, 16, 16, 30, 17, 17, 14}, {31, 1, 2, 4, 8, 8, 8},       {14, 17, 17, 14, 17, 17, 14},
            {14, 17, 17, 15, 1, 1, 14},   {31, 16, 16, 30, 16, 16, 16}, {30, 17, 17, 30, 16, 16, 16},
            {15, 16, 16, 14, 1, 1, 30},   {17, 17, 10, 4, 10, 17, 17},  {17, 17, 10, 4, 4, 4, 4},
            {31, 1, 2, 4, 8, 16, 31},     {17, 17, 17, 21, 21, 21, 10}, {0, 0, 14, 17, 31, 16, 14},
            {0, 0, 14, 1, 15, 17, 15},    {14, 4, 4, 4, 4, 4, 14},      {0, 0, 22, 25, 17, 17, 17},
            {4, 4, 31, 4, 4, 4, 3},       {0, 0, 0, 14, 0, 0, 0},       {0, 0, 0, 0, 0, 6, 6}};
        constexpr std::string_view alphabet = "0123456789FPSXYZWeaInt-.";
        static_assert(std::size(glyphs) == alphabet.size());
        char pos[40]{}, stats[32]{};
        if (info)
        {
            std::snprintf(pos, sizeof(pos), "X %.2f  Y %.2f  Z %.2f", info->x, info->y, info->z);
            std::snprintf(stats, sizeof(stats), "FPS %u  Wea %d  Int %d", fps, info->weather, info->interior);
        }
        else
            std::snprintf(stats, sizeof(stats), "%u FPS", fps);

        // Fit both groups along the top edge, above SA's help box and HUD.
        const long margin = long(view.Width / 50);
        const long available = long(view.Width) - margin * 2;
        const std::string_view coordinates{pos}, readings{stats};
        const long columns = long(coordinates.size() + readings.size() + 2);
        const long unit = std::clamp(std::min(long((view.Height + 240) / 480), available / (6 * columns)), 1L, 4L);
        const long top = long(view.Y) + 2 * unit;
        std::array<D3DRECT, (sizeof(pos) + sizeof(stats)) * 7 * 3> runs;
        DWORD count = 0;
        const auto draw = [&](std::string_view text, long left, long y0)
        {
            for (char c : text)
            {
                const auto index = alphabet.find(c);
                if (index != alphabet.npos)
                {
                    const auto& glyph = glyphs[index];
                    for (int y = 0; y < 7; ++y)
                        for (int x = 0; x < 5;)
                        {
                            const int start = x++;
                            if (!(glyph[y] & (16 >> start)))
                                continue;
                            while (x < 5 && (glyph[y] & (16 >> x)))
                                ++x;
                            runs[count++] = {left + start * unit, y0 + y * unit, left + x * unit,
                                             y0 + (y + 1) * unit};
                        }
                }
                left += 6 * unit;
            }
        };
        draw(coordinates, long(view.X) + margin, top);
        draw(readings, long(view.X + view.Width) - margin - long(readings.size()) * 6 * unit,
             top + (columns * 6 > available ? 9 : 0));
        // Two batches of integer pixel runs, no texture, filtering or render-state changes.
        const long offset = std::max(1L, unit / 2);
        decltype(runs) shadow;
        for (DWORD i = 0; i < count; ++i)
        {
            shadow[i] = runs[i];
            shadow[i].x1 += offset;
            shadow[i].x2 += offset;
            shadow[i].y1 += offset;
            shadow[i].y2 += offset;
        }
        device->Clear(count, shadow.data(), D3DCLEAR_TARGET, 0xff000000, 1.f, 0);
        device->Clear(count, runs.data(), D3DCLEAR_TARGET, 0xff39ff38, 1.f, 0);
    }
} // namespace stories::debug
