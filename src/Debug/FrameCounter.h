#pragma once
#include <cstdint>
struct IDirect3DDevice9;

namespace stories::debug
{
    struct tFrameInfo
    {
        float x, y, z;
        int weather, interior;
    };

    class CFrameCounter
    {
    public:
        unsigned Sample(std::uint64_t now);
        void Draw(IDirect3DDevice9* device, std::uint64_t now, const tFrameInfo* info = nullptr);

    private:
        std::uint64_t m_nStart = 0, m_nPrevious = 0;
        unsigned m_nFrames = 0, m_nRate = 0;
    };
} // namespace stories::debug
