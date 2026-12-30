#include "Audio/StoriesDecoder.h"

namespace stories
{
    CStoriesDecoder::CStoriesDecoder(std::shared_ptr<tRadioPlayback> source) : m_Source(std::move(source)) {}

    bool CStoriesDecoder::Open()
    {
        m_File.open(m_Source->path, std::ios::binary | std::ios::ate);
        return m_File && m_Source->size && !(m_Source->size % Pair) &&
               m_File.tellg() == std::streamoff(m_Source->size);
    }

    bool CStoriesDecoder::Load(u32 pair)
    {
        if (m_Loaded == pair)
            return true;
        if (m_Source->cancelled || !m_File.seekg(uint64_t(pair) * Pair).read((char*)m_Data.data(), Pair))
        {
            if (!m_Source->cancelled)
                m_Source->failed = true;
            return false;
        }
        m_Loaded = pair;
        return true;
    }

    u32 CStoriesDecoder::Time() const
    {
        return m_Cursor / (Rate / 1000);
    }

    u32 CStoriesDecoder::Length() const
    {
        return m_Source->size / Pair * (Frames / (Rate / 1000));
    }

    void CStoriesDecoder::Decode(u32 block)
    {
        for (unsigned ch = 0; ch < 2; ++ch)
            m_History[ch].Block(m_Data.data() + ch * (Pair / 2) + block * 16, m_Block.data() + ch, 1024);
    }

    void CStoriesDecoder::Seek(u32 ms)
    {
        // A predictor-zero block establishes both history samples. Search
        // backwards per channel, then replay just the required prefix.
        const auto first = m_Source->cursors.fetch_add(1) == 0;
        const u32 target = first ? u32(uint64_t(m_Source->offset % m_Source->size) * 7 / 8)
                                 : (ms <= 1 ? 0 : (ms % Length()) * (Rate / 1000));
        m_Cursor = target;
        m_Available = 0;
        m_History[0] = m_History[1] = {};
        u32 start = target / 28;
        unsigned mask = 0;
        while (start && mask != 3)
        {
            --start;
            if (!Load(start / 512))
                return;
            for (unsigned ch = 0; ch < 2; ++ch)
            {
                const auto* p = m_Data.data() + (start % 512) * 16 + ch * (Pair / 2);
                if (p[0] < 16 || p[1] == 7)
                    mask |= 1u << ch;
            }
        }
        for (; start < target / 28; ++start)
        {
            if (!Load(start / 512))
                return;
            Decode(start % 512);
        }
    }

    u32 CStoriesDecoder::Read(void* output, u32 bytes)
    {
        auto dest = static_cast<short*>(output);
        u32 done = 0;
        int peak = 0;
        while (done + 4 <= bytes && m_Cursor < Length() * (Rate / 1000))
        {
            if (!m_Available)
            {
                if (!Load(m_Cursor / Frames))
                    break;
                Decode(m_Cursor % Frames / 28);
                m_Available = 28 - m_Cursor % 28;
            }
            const auto frames = std::min(m_Available, (bytes - done) / 4);
            const auto src = m_Block.data() + (28 - m_Available) * 2;
            std::memcpy(dest + done / 2, src, frames * 4);
            for (u32 i = 0; i < frames * 2; ++i)
                peak = std::max(peak, std::abs(int(src[i])));
            m_Cursor += frames;
            m_Available -= frames;
            done += frames * 4;
        }
        if (done < bytes && (m_Source->failed || m_Source->cancelled || m_Source->news))
        {
            // Never return an empty buffer to a looping SA stream on an I/O failure.
            std::memset(static_cast<u8*>(output) + done, 0, bytes - done);
            // Keep the stream clock advancing through the silent tail so
            // Service can distinguish prefetch from audible bulletin EOF.
            if (m_Source->news)
                m_Cursor += (bytes - done) / 4;
            m_Source->ended = true;
            done = bytes;
        }
        if (peak > m_Source->peak)
            m_Source->peak = peak;
        ++m_Source->reads;
        return done;
    }
} // namespace stories
