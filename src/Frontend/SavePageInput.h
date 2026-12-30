#pragma once
#include <cstdint>

namespace stories::host::setup
{
    // The SA menu record is shared with SALF's relocated screen table.
    struct tSaveMenuEntry
    {
        std::uint8_t action;
        char key[8];
        std::uint8_t type, target, pad;
        std::int16_t x, y;
        std::uint8_t alignment, reserved;
    };
    static_assert(sizeof(tSaveMenuEntry) == 18);

    class CSavePageInput
    {
    public:
        static constexpr int VCS = 3, LCS = 4, Count = 5;
        static int Next(int title, int direction);
        static int TitleHit(float x, float y, float arrowX, int current);
        static int RowHit(const tSaveMenuEntry* entries, float y, bool list);
        static int BackRow(const tSaveMenuEntry* entries);
        bool Click(int item, bool down);
        void Reset(bool held = false);

    private:
        bool m_bHeld = false;
        int m_nPressed = -1;
    };
} // namespace stories::host::setup
