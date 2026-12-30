#pragma once
#include "Audio/Adpcm.h"
#include <atomic>

namespace stories
{
    // The stream thread can outlive its world. No engine or VM pointers cross this boundary.
    struct tRadioPlayback
    {
        fs::path path;
        u32 size{}, offset{}, requestedAt{};
        bool news{}, displayed{};
        float hostDb{-100.f}, mixDb{-100.f}; // Game thread mixer diagnostics.
        std::atomic<int> peak{}, reads{}, cursors{};
        std::atomic<bool> failed{}, cancelled{}, ended{};
        std::atomic<int> carrier{-1};
    };

    class CStoriesDecoder
    {
    public:
        static constexpr u32 Pair = 16384, Frames = 14336, Rate = 32000;
        explicit CStoriesDecoder(std::shared_ptr<tRadioPlayback> source);
        bool Open();
        void Seek(u32 ms);
        u32 Read(void* output, u32 bytes);
        u32 Time() const;
        u32 Length() const;
        std::shared_ptr<tRadioPlayback> m_Source;

    private:
        std::ifstream m_File;
        std::array<u8, Pair> m_Data{};
        std::array<short, 56> m_Block{};
        CADPCMDecoder m_History[2]{};
        u32 m_Cursor{}, m_Loaded = UINT32_MAX, m_Available{};
        bool Load(u32 pair);
        void Decode(u32 block);
    };
} // namespace stories
