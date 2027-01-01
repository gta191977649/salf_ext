#include "Core/GameResources.h"
#include "Audio/ScriptSound.h"
#include "Audio/StoriesDecoder.h"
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
        const bool liberty = CGameResources::Active().m_Manifest.m_Story == eStory::LCS;
        m_nVolume = 90;
        m_fRange = 40.f;
        unsigned id;
        std::ifstream file;
        if (liberty)
        {
            // SLUS-21423 dispatches the script object's byte at 0x1B1DD8.
            // 0x1B2AA4 rejects IDs >= 52 before queuing any mixer voice.
            // The object still has a position, a script handle and an owner.
            if (sound >= 52 && sound <= 255)
            {
                m_nOwner = owner;
                m_Position = position;
                m_Samples.clear();
                return true;
            }
            unsigned sample;
            switch (sound)
            {
            case 0:
                sample = 4;
                m_fRange = 80.f;
                break;
            case 2:
            case 4:
                sample = 183;
                m_fRange = 80.f;
                m_nVolume = 127;
                break;
            case 11:
                sample = 290;
                m_nVolume = 60;
                break;
            case 51:
                sample = 18;
                m_fRange = 80.f;
                m_nVolume = 30;
                break;
            default:
                return false;
            }
            // Conversion omits headerless entries. Original SDT indices and
            // converted PCM slots need not agree even within the same bank.
            const auto root = ResourcePath("SFX");
            std::ifstream slots(root / "pcm.tsv");
            std::string header, path;
            std::getline(slots, header);
            unsigned group, index;
            while (slots >> group >> index >> path >> id && (group != 0 || index != sample))
            {
            }
            if (!slots || path != "audio/sfx/lcs0_0")
                return false;
            file.open(root / "lcs0_0", std::ios::binary);
        }
        else
        {
            // SLUS-21590 0x1C4DF8 indexes a separate table for continuous
            // script objects. The installed SFX bank keeps the original IDs.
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
            file.open(ResourcePath("EFFECTS"), std::ios::binary);
        }
        install::tSoundBank bank{};
        if (!file.read(reinterpret_cast<char*>(&bank), sizeof(bank)) || bank.count > std::size(bank.entries) ||
            bank.count < 2 || id >= bank.count - 1)
            return false;
        auto entry = bank.entries[id];
        // 0x1B2CEC plays the entire alarm sample at the building alarm rate.
        if (liberty && sound == 0 && entry.loop == -1)
            entry.loop = 0;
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
        m_nRate = liberty ? (sound == 0 ? 16000u : sound == 51 ? 0x514cu : entry.rate)
                          : (sound == 67 ? 0x6dffu : entry.rate);
        return true;
    }

    void CScriptSound::Pause(bool paused)
    {
        if (m_Device)
            (paused ? waveOutPause : waveOutRestart)(m_Device);
    }

    void CScriptSound::Update(CVector listener)
    {
        if (m_Samples.empty())
            return;
        const auto distance = (listener - m_Position).GetLength();
        Queue(float(m_nVolume) / 127.f * (1.f - distance / m_fRange), nullptr);
    }

    void CScriptSound::Stream(CStoriesDecoder* decoder, float gain)
    {
        if (!decoder || decoder->m_Source->failed)
            return Close();
        m_nRate = CStoriesDecoder::Rate;
        Queue(gain, decoder);
    }

    void CScriptSound::Queue(float gain, CStoriesDecoder* decoder)
    {
        const int volume = std::min(64, int(*reinterpret_cast<const u8*>(sa::addr::SfxVolume)));
        if (!volume || !(gain > 0.f) || CFileMgr::HasArgument(" -stories-background-test"))
        {
            Close();
            return;
        }
        if (!m_Device)
        {
            const WORD channels = decoder ? 2 : 1;
            WAVEFORMATEX fmt{WAVE_FORMAT_PCM, channels, m_nRate, m_nRate * channels * 2, WORD(channels * 2), 16, 0};
            if (waveOutOpen(&m_Device, WAVE_MAPPER, &fmt, 0, 0, CALLBACK_NULL) != MMSYSERR_NOERROR)
            {
                host::LogLine("WARNING script sound output unavailable");
                m_Device = nullptr;
                return;
            }
        }
        gain *= float(volume) / 64.f;
        for (auto& b : m_Buffers)
        {
            auto& header = b.header;
            if (header.dwFlags & WHDR_INQUEUE)
                continue;
            if (!(header.dwFlags & WHDR_PREPARED))
            {
                header.lpData = reinterpret_cast<char*>(b.pcm.data());
                header.dwBufferLength = decoder ? sizeof(b.pcm) : 1200 * sizeof(short);
                if (waveOutPrepareHeader(m_Device, &header, sizeof(header)))
                {
                    Close();
                    return;
                }
            }
            if (decoder)
            {
                const auto read = decoder->Read(b.pcm.data(), header.dwBufferLength);
                if (read < header.dwBufferLength)
                {
                    decoder->Seek(0);
                    decoder->Read(b.pcm.data() + read / 2, header.dwBufferLength - read);
                }
                for (auto& sample : b.pcm)
                    sample = int16_t(float(sample) * gain);
            }
            else
                for (unsigned i = 0; i < header.dwBufferLength / sizeof(short); ++i)
                {
                    b.pcm[i] = int16_t(float(m_Samples[m_nCursor++]) * gain);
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
