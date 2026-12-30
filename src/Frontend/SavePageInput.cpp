#include "Frontend/SavePageInput.h"
#include <cmath>

namespace stories::host::setup
{
    int CSavePageInput::Next(int title, int direction)
    {
        return (title + direction + Count) % Count;
    }

    int CSavePageInput::TitleHit(float x, float y, float arrowX, int current)
    {
        // SALF draws its arrows and dots in 448-height units about the screen centre.
        constexpr float half = 4.5f * Count;
        if (std::abs(y - 121.f) <= 5.f && x >= -half && x < half)
            return int((x + half) / 9.f);
        if (arrowX > 0 && std::abs(y - 108.4f) <= 7.f && std::abs(std::abs(x) - arrowX) <= 7.f)
            return Next(current, x < 0.f ? -1 : 1);
        return -1;
    }

    int CSavePageInput::BackRow(const tSaveMenuEntry* entries)
    {
        for (int i = 9; i < 12; ++i)
            if (entries[i].action == 2 || entries[i].action == 15)
                return i;
        return 9;
    }

    int CSavePageInput::RowHit(const tSaveMenuEntry* entries, float y, bool list)
    {
        int hit = 0;
        for (int i = 1; i < 12; ++i)
        {
            const auto& e = entries[i];
            if (!e.action || e.y <= 0 || y < e.y || y >= e.y + 26)
                continue;
            // Adjacent slots can be only 20 units apart. The later row wins.
            // SALF's spacer and autosave must never resolve to manual slots.
            if (!list)
                hit = i;
            else if (i <= 8 && (e.action == 13 || e.action == 18))
                hit = i;
            else
                hit = i == BackRow(entries) ? 9 : 0;
        }
        return hit;
    }

    bool CSavePageInput::Click(int item, bool down)
    {
        if (down == m_bHeld)
            return false;
        m_bHeld = down;
        if (down)
        {
            m_nPressed = item;
            return false;
        }
        const bool activate = item >= 0 && item == m_nPressed;
        m_nPressed = -1;
        return activate;
    }

    void CSavePageInput::Reset(bool held)
    {
        m_bHeld = held;
        m_nPressed = -1;
    }
} // namespace stories::host::setup
