#include "Debug/FrameCounter.h"
#include <d3d9.h>
#include <algorithm>
#include <array>
#include <cstdio>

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

    void CFrameCounter::Draw(IDirect3DDevice9* device, std::uint64_t now)
    {
        // Count actual ShowRaster calls, independent of game speed and SCM ticks.
        const auto fps = Sample(now);
        D3DVIEWPORT9 view{};
        if (!fps || FAILED(device->GetViewport(&view)) || view.Width < 320 || view.Height < 240)
            return;
        constexpr unsigned char glyphs[][7] = {
            {14,17,19,21,25,17,14}, {4,12,4,4,4,4,14}, {14,17,1,2,4,8,31}, {30,1,1,14,1,1,30},
            {2,6,10,18,31,2,2}, {31,16,16,30,1,1,30}, {14,16,16,30,17,17,14}, {31,1,2,4,8,8,8},
            {14,17,17,14,17,17,14}, {14,17,17,15,1,1,14},
            {31,16,16,30,16,16,16}, {30,17,17,30,16,16,16}, {15,16,16,14,1,1,30}
        };
        char text[9];
        const int length = std::snprintf(text, sizeof(text), "%u FPS", std::min(fps, 9999u));
        const long unit = std::max(1L, long((view.Height + 112) / 225));
        const long right = long(view.X + view.Width) - long(view.Width / 50);
        const long top = long(view.Y) + unit;
        std::array<D3DRECT, 8 * 7 * 3> runs{};
        DWORD count = 0;
        for (int i = 0; i < length; ++i)
        {
            const char c = text[i];
            if (c == ' ')
                continue;
            const auto& glyph = glyphs[c == 'F' ? 10 : c == 'P' ? 11 : c == 'S' ? 12 : c - '0'];
            const long left = right - (length - i) * 6 * unit;
            for (int y = 0; y < 7; ++y)
                for (int x = 0; x < 5;)
                {
                    const int start = x++;
                    if (!(glyph[y] & (16 >> start)))
                        continue;
                    while (x < 5 && (glyph[y] & (16 >> x)))
                        ++x;
                    runs[count++] = {left + start * unit, top + y * unit, left + x * unit, top + (y + 1) * unit};
                }
        }
        // Two batches of integer pixel runs, no texture, filtering or render-state changes.
        const long offset = std::max(1L, unit / 2);
        auto shadow = runs;
        for (DWORD i = 0; i < count; ++i)
        {
            shadow[i].x1 += offset;
            shadow[i].x2 += offset;
            shadow[i].y1 += offset;
            shadow[i].y2 += offset;
        }
        device->Clear(count, shadow.data(), D3DCLEAR_TARGET, 0xff000000, 1.f, 0);
        device->Clear(count, runs.data(), D3DCLEAR_TARGET, 0xff39ff38, 1.f, 0);
    }
} // namespace stories::debug
