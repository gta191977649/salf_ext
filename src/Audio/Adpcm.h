#pragma once
#include "Core/General.h"
namespace stories
{
    class CADPCMDecoder
    {
    public:
        int m_nLast = 0, m_nOlder = 0;
        void Block(const u8* src, short* dst, int gain, int channels = 2);
    };
} // namespace stories
