#include "Core/GameResources.h"
#include "Audio/ScriptSound.h"
#include "Core/FileMgr.h"
#include "Installer/SoundBank.h"
#include "Platform/SA/Addresses.h"
#include "Platform/SA/Host.h"

namespace stories
{
    CScriptSound::~CScriptSound()
    {
        Close();
    }

    void CScriptSound::Close()
    {
        if (!m_Device)
            return;
        waveOutReset(m_Device);
        for (auto& b : m_Buffers)
        {
            if (b.header.dwFlags & WHDR_PREPARED)
                waveOutUnprepareHeader(m_Device, &b.header, sizeof(b.header));
            b.header = {};
        }
        waveOutClose(m_Device);
        m_Device = nullptr;
    }

    bool CScriptSound::Create(int sound, CVector position, uint64_t owner)
    {
        // SLUS-21590 0x1C4DF8 indexes a separate table for continuous
        // script objects. The installed SFX bank keeps the original IDs.
        unsigned id;
        m_nVolume = 90;
        m_fRange = 40.f;
        switch (sound)
        {
        case 0:
            id = 4;
            m_fRange = 80.f;
            break;
        case 41:
            id = 68;
            break;
        case 43:
            id = 132;
            break;
        case 67:
            id = 77;
            m_nVolume = 35;
            break;
        default:
            return false;
        }
        install::tSoundBank bank{};
        std::ifstream file(ResourcePath("EFFECTS"), std::ios::binary);
        if (!file.read(reinterpret_cast<char*>(&bank), sizeof(bank)) || bank.count > std::size(bank.entries) ||
            id + 1 >= bank.count)
            return false;
        const auto entry = bank.entries[id];
        const auto bytes = bank.entries[id + 1].offset - entry.offset;
        if (bytes < 2 || bytes % 2 || bytes > 2000000 || entry.rate < 6400 || entry.loop < 0 ||
            unsigned(entry.loop) >= bytes / 2)
            return false;
        m_Samples.resize(bytes / 2);
        file.seekg(sizeof(bank) + entry.offset);
        if (!file.read(reinterpret_cast<char*>(m_Samples.data()), bytes))
            return false;
        m_nOwner = owner;
        m_Position = position;
        m_nLoop = unsigned(entry.loop);
        m_nRate = sound == 67 ? 0x6dffu : entry.rate;
        return true;
    }

    void CScriptSound::Pause(bool paused)
    {
        if (m_Device)
            (paused ? waveOutPause : waveOutRestart)(m_Device);
    }

    void CScriptSound::Update(CVector listener)
    {
        const auto distance = (listener - m_Position).GetLength();
        const int volume = std::min(64, int(*reinterpret_cast<const u8*>(sa::addr::SfxVolume)));
        if (!volume || !(distance < m_fRange) || CFileMgr::HasArgument(" -stories-background-test"))
        {
            Close();
            return;
        }
        if (!m_Device)
        {
            WAVEFORMATEX fmt{WAVE_FORMAT_PCM, 1, m_nRate, m_nRate * 2, 2, 16, 0};
            if (waveOutOpen(&m_Device, WAVE_MAPPER, &fmt, 0, 0, CALLBACK_NULL) != MMSYSERR_NOERROR)
            {
                host::LogLine("WARNING script sound output unavailable");
                m_Device = nullptr;
                return;
            }
        }
        const float gain = float(volume * m_nVolume) / (64.f * 127.f) * (1.f - distance / m_fRange);
        for (auto& b : m_Buffers)
        {
            auto& header = b.header;
            if (header.dwFlags & WHDR_INQUEUE)
                continue;
            if (!(header.dwFlags & WHDR_PREPARED))
            {
                header.lpData = reinterpret_cast<char*>(b.pcm.data());
                header.dwBufferLength = sizeof(b.pcm);
                if (waveOutPrepareHeader(m_Device, &header, sizeof(header)))
                {
                    Close();
                    return;
                }
            }
            for (auto& sample : b.pcm)
            {
                sample = int16_t(float(m_Samples[m_nCursor++]) * gain);
                if (m_nCursor == m_Samples.size())
                    m_nCursor = m_nLoop;
            }
            if (waveOutWrite(m_Device, &header, sizeof(header)))
            {
                Close();
                return;
            }
        }
    }
} // namespace stories
