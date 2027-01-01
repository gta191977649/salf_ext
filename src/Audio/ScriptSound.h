#pragma once
#include "Core/Vector.h"
#include <windows.h>
#include <mmsystem.h>

namespace stories
{
    class CStoriesDecoder;
    // A stable address is needed while waveOut holds these buffers.
    class CScriptSound
    {
    public:
        CScriptSound() = default;
        ~CScriptSound();
        CScriptSound(const CScriptSound&) = delete;
        CScriptSound& operator=(const CScriptSound&) = delete;
        bool Create(int sound, CVector position, uint64_t owner);
        void Update(CVector listener);
        void Stream(CStoriesDecoder* decoder, float gain);
        void Pause(bool paused);
        uint64_t m_nOwner = 0;

    private:
        struct tBuffer
        {
            WAVEHDR header{};
            std::array<int16_t, 3200> pcm{};
        };
        HWAVEOUT m_Device{};
        std::array<tBuffer, 4> m_Buffers{};
        std::vector<int16_t> m_Samples;
        unsigned m_nCursor = 0, m_nLoop = 0, m_nRate = 0;
        CVector m_Position{};
        float m_fRange = 0.f;
        unsigned m_nVolume = 0;
        void Close();
        void Queue(float gain, CStoriesDecoder* decoder);
    };
} // namespace stories
