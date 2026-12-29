#include "Audio/Adpcm.h"
namespace stories
{
    void CADPCMDecoder::Block(const u8* src, short* dst, int gain, int channels)
    {
        static constexpr int coef[][2] = {{0, 0}, {60, 0}, {115, -52}, {98, -55}, {122, -60}};
        int shift = src[0] & 15, filter = src[0] >> 4;
        if (filter > 4 || shift > 12 || src[1] == 7)
        {
            for (int i = 0; i < 28; i++)
                dst[channels * i] = 0;
            m_nLast = m_nOlder = 0;
            return;
        }
        for (int i = 0; i < 28; i++)
        {
            int v = (src[2 + i / 2] >> (4 * (i & 1))) & 15;
            if (v >= 8)
                v -= 16;
            int sample =
                ((v * 4096) >> shift) + ((m_nLast * coef[filter][0] + m_nOlder * coef[filter][1] + 32) >> 6);
            m_nOlder = m_nLast;
            m_nLast = std::clamp(sample, -32768, 32767);
            dst[channels * i] = short(m_nLast * gain / 1024);
        }
    }
} // namespace stories
