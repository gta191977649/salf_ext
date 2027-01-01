#include "Core/GameResources.h"
#include "Platform/SA/Addresses.h"
#include "Audio/Audio.h"
#include "Installer/UsDisc.h"
#include "Installer/SoundBank.h"
#include <cstdlib>
#include "Platform/SA/Host.h"
#include "Core/FileMgr.h"
namespace stories
{
    CAudioVoice::~CAudioVoice()
    {
        Close();
    }

    void CAudioVoice::Close()
    {
        if (m_Device)
        {
            waveOutReset(m_Device);
            waveOutUnprepareHeader(m_Device, &m_Header, sizeof m_Header);
            waveOutClose(m_Device);
        }
        m_Device = nullptr;
        m_Header = {};
        m_bPlayed = false;
    }

    void CAudioVoice::Load(const fs::path& path)
    {
        Close();
        std::ifstream f(path, std::ios::binary);
        char magic[12];
        Require(f.read(magic, 12) && !memcmp(magic, "RIFF", 4) && !memcmp(magic + 8, "WAVE", 4),
                "invalid dialogue");
        m_Format = {};
        for (;;)
        {
            char id[4];
            u32 n;
            Require(f.read(id, 4) && f.read((char*)&n, 4) && n <= 20000000, "bad wav chunk");
            if (!memcmp(id, "fmt ", 4))
            {
                Require(n == 16 && f.read((char*)&m_Format, 16) && m_Format.wFormatTag == 1 &&
                            m_Format.wBitsPerSample == 16 && m_Format.nSamplesPerSec >= 6400 &&
                            m_Format.nSamplesPerSec <= 48000 && m_Format.nBlockAlign > 0 &&
                            m_Format.nAvgBytesPerSec == m_Format.nSamplesPerSec * m_Format.nBlockAlign,
                        "not PCM16");
            }
            else if (!memcmp(id, "data", 4))
            {
                m_Bytes.resize(n);
                Require(n && m_Format.nBlockAlign && n % m_Format.nBlockAlign == 0 && n % 2 == 0 &&
                            f.read(m_Bytes.data(), n),
                        "missing sound data");
                break;
            }
            else
                f.seekg(n + (n % 2), std::ios::cur);
        }
        Prepare();
    }

    void CAudioVoice::LoadStereo(const std::vector<short>& samples, unsigned rate)
    {
        Require(!samples.empty() && samples.size() % 2 == 0 && rate >= 6400 && rate <= 48000,
                "Invalid stereo PCM");
        Close();
        m_Format = {WAVE_FORMAT_PCM, 2, rate, 4 * rate, 4, 16, 0};
        m_Bytes.resize(samples.size() * sizeof(short));
        memcpy(m_Bytes.data(), samples.data(), m_Bytes.size());
        Prepare();
    }

    void CAudioVoice::LoadEffect(unsigned id, unsigned frequency)
    {
        auto path = ResourcePath("EFFECTS");
        if (auto it = host::activeMods.find(path.filename().string()); it != host::activeMods.end())
            path = fs::path(CFileMgr::Lab) / it->second;
        LoadBankEntry(path, id, frequency);
    }
    void CAudioVoice::LoadBankEntry(const fs::path& path, unsigned id, unsigned frequency)
    {
        Close();
        std::ifstream file(path, std::ios::binary | std::ios::ate);
        const auto bytes = file.tellg();
        file.seekg(0);
        install::tSoundBank bank{};
        Require(file.read(reinterpret_cast<char*>(&bank), sizeof(bank)) && bank.count <= std::size(bank.entries) &&
                    id < bank.count && bytes >= std::streamoff(sizeof(bank)) &&
                    bytes <= std::streamoff(UINT32_MAX),
                "invalid effects bank");
        const auto& entry = bank.entries[id];
        const auto limit = id + 1 < bank.count ? bank.entries[id + 1].offset : u32(bytes) - u32(sizeof(bank));
        Require(limit > entry.offset && limit <= u32(bytes) - sizeof(bank), "invalid PCM offsets");
        const auto size = limit - entry.offset;
        const auto rate = frequency ? frequency : entry.rate;
        // LCS police speech includes 5200 Hz clips and 5486 Hz radio noise.
        Require(size && !(size % 2) && size <= 2000000 && rate >= 5200 && rate <= 48000, "invalid effect");
        m_Format = {WAVE_FORMAT_PCM, 1, rate, 2 * rate, 2, 16, 0};
        m_Bytes.resize(size);
        file.seekg(sizeof(bank) + entry.offset);
        Require(bool(file.read(m_Bytes.data(), size)), "missing effect data");
        Prepare();
    }

    void CAudioVoice::Prepare()
    {
        Require(waveOutOpen(&m_Device, WAVE_MAPPER, &m_Format, 0, 0, CALLBACK_NULL) == MMSYSERR_NOERROR,
                "audio output unavailable");
        m_Header.lpData = m_Bytes.data();
        m_Header.dwBufferLength = DWORD(m_Bytes.size());
        Require(!waveOutPrepareHeader(m_Device, &m_Header, sizeof m_Header), "PCM header");
    }

    bool CAudioVoice::PlayEffect(int sound, float distance)
    {
        // SLUS 00366500 routes these SCM sounds to the frontend mixer.
        // The pager draw path at 00322D44 requests the same event (0x65) as sound 34.
        std::string sample = install::EffectsBank;
        unsigned bankId = 0, frequency = 0;
        float gain = 1.f;
        auto vary = [](int base, int spread)
        {
            const int delta = std::rand() % spread;
            return unsigned(base + ((std::rand() & 1) ? delta : -delta));
        };
        const bool liberty = CGameResources::Active().m_Manifest.m_Story == eStory::LCS;
        if (liberty)
        {
            // SLUS-21423 effect and frontend banks. For multi-channel events use the centre
            // channel in this mono voice. The PCM table omits headerless samples.
            sample = "lcs0_0";
            switch (sound)
            {
            case 1:
            case 7:
            case 8:
            case 9:
                bankId = 233;
                break;
            case 3:
                // SLUS-21423 0x1B2964. SFX_COL_GATE, bank 0. Use the source
                // index here, since the installed PCM table omits some entries.
                bankId = 116;
                frequency = vary(10600, 331);
                gain = (60.f / 127.f) * std::clamp(1.f - distance / 40.f, 0.f, 1.f);
                break;
            case 10:
                bankId = 193;
                break;
            case 13:
            case 14:
                bankId = 307;
                break;
            case 16:
                bankId = 9;
                break;
            case 19:
            case 20:
                // SLUS-21423 0x1B28FC / 0x1B2930 -> 0x1A8618. The
                // positional ambulance events use the male/female pain sets.
                bankId = sound == 19 ? 0xA37 + std::rand() % 51 : 0x5C8 + std::rand() % 34;
                gain = std::clamp(1.f - distance / 40.f, 0.f, 1.f);
                break;
            case 52:
            case 53:
            case 54:
            case 55:
            case 56:
            case 57:
            case 58:
            case 59:
            case 60:
            case 61:
            case 62:
            case 63:
            {
                // SLUS-21423 dispatch 0x3B26C0, cases 0x1B1EEC..0x1B21D8.
                // The final pair are the alternating DOCK_BA / DOCK_BB voices.
                static constexpr unsigned samples[] = {6, 7, 8, 155, 156, 157, 158, 159, 157, 160, 161, 162};
                bankId = samples[sound - 52];
                frequency = 12000;
                gain = std::clamp(1.f - distance / 40.f, 0.f, 1.f);
                break;
            }
            case 66:
                // SLUS-21423 0x1B22F4 selects the Throwpizza VAG at SDT 241.
                bankId = 241;
                frequency = 0x4EBF;
                gain = (70.f / 127.f) * std::clamp(1.f - distance / 40.f, 0.f, 1.f);
                break;
            case 68:
            case 69:
                bankId = 184 + sound - 68;
                gain = std::clamp(1.f - distance / 40.f, 0.f, 1.f);
                break;
            case 70:
                sample = "lcs3_0";
                bankId = 3;
                break;
            case 71:
                bankId = 13;
                break;
            default:
                return false;
            }
        }
        else
            switch (sound)
            {
            case 1:
            case 7:
            case 8:
            case 9:
                sample = "partmission.wav";
                break;
            case 10:
                sample = "go.wav";
                break;
            case 13:
                sample = "weapon.wav";
                break;
            case 14:
                sample = "weaponlow.wav";
                break;
            case 16:
                sample = "armbomb.wav";
                break;
            case 34:
                sample = "pager.wav";
                break;
            // SLUS 0x1C3D70 dispatches positional one-shots by script ID.
            case 17:
                bankId = 261;
                frequency = vary(0x6380, 0x31c);
                gain = float(115 + std::rand() % 10) / 127.f * std::max(0.f, 1.f - distance / 120.f);
                break;
            case 37:
                bankId = 2;
                frequency = vary(0x994b, 300);
                gain = (75.f / 127.f) * std::max(0.f, 1.f - distance / 30.f);
                break;
            case 38:
                bankId = 195;
                frequency = vary(16000, 300);
                gain = std::max(0.f, 1.f - distance / 50.f);
                break;
            case 42:
                bankId = 170;
                gain = std::max(0.f, 1.f - distance / 50.f);
                break;
            case 55:
            case 56:
            case 57:
            case 58:
            case 59:
            case 60:
            case 61:
            case 62:
            case 63:
            case 64:
            {
                // SLUS 0x1C3DC0..0x1C4044, 0x1C453C. Only the last
                // event overrides the original sample's playback rate.
                constexpr unsigned samples[] = {131, 97, 104, 105, 121, 122, 123, 121, 122, 91};
                bankId = samples[sound - 55];
                if (sound == 64)
                    frequency = 0x4ebf;
                gain = (70.f / 127.f) * std::max(0.f, 1.f - distance / 40.f);
                break;
            }
            // SLUS 001C4668 and 001C46B4 give the range and base volume.
            case 68:
                sample = "gateopen.wav";
                gain = (100.f / 127.f) * std::max(0.f, 1.f - distance / 70.f);
                break;
            case 69:
                sample = "gatestop.wav";
                gain = (50.f / 127.f) * std::max(0.f, 1.f - distance / 40.f);
                break;
            case 70:
                sample = "highlight.wav";
                break;
            case 71:
                sample = "beep.wav";
                break;
            default:
                return false;
            }
        try
        {
            if (liberty)
            {
                const auto root = ResourcePath("SFX");
                std::ifstream slots(root / "pcm.tsv");
                std::string header, path;
                std::getline(slots, header);
                const unsigned bank = sound == 70 ? 3 : (sound == 19 || sound == 20) ? 2 : 0;
                if (bank == 2)
                {
                    const auto base = (fs::file_size(root / "bank0.sdt") + fs::file_size(root / "bank1.sdt")) / 12;
                    if (base > bankId)
                        return false;
                    bankId -= unsigned(base);
                }
                unsigned group, index, id;
                while (slots >> group >> index >> path >> id && (group != bank || index != bankId))
                {
                }
                if (bank == 2)
                {
                    if (!path.starts_with("audio/sfx/lcs2_") || path.size() <= 15 ||
                        path.find_first_not_of("0123456789", 15) != std::string::npos)
                        return false;
                    sample = fs::path(path).filename().string();
                }
                if (!slots || path != "audio/sfx/" + sample)
                    return false;
                LoadBankEntry(root / sample, id, frequency);
            }
            else if (bankId)
                LoadEffect(bankId, frequency);
            else
            {
                auto path = ResourcePath("SFX") / sample;
                if (auto it = host::activeMods.find(sample); it != host::activeMods.end())
                    path = fs::path(CFileMgr::Lab) / it->second;
                Load(path);
            }
            const auto volume = std::min(64, int(*reinterpret_cast<const u8*>(sa::addr::SfxVolume)));
            for (size_t off = 0; off < m_Bytes.size(); off += 2)
            {
                short value;
                memcpy(&value, m_Bytes.data() + off, sizeof(value));
                value = short(value * gain * volume / 64.f);
                memcpy(m_Bytes.data() + off, &value, sizeof(value));
            }
            Play();
            host::LogLine("%s sound=%d sample=%s rate=%u duration=%u volume=%d bankId=%u",
                          sound == 34 ? "PAGER activate" : "SFX", sound, sample.c_str(), unsigned(m_Format.nSamplesPerSec),
                          GetLength(), volume, bankId);
            return true;
        }
        catch (const std::exception& e)
        {
            Close();
            host::LogLine("WARNING SFX %s unavailable: %s", sample.c_str(), e.what());
            return false;
        }
    }

    void CAudioVoice::Play(unsigned startMs, bool loop)
    {
        if (startMs)
        {
            size_t skip = (uint64_t(startMs) * m_Format.nSamplesPerSec / 1000) * m_Format.nBlockAlign;
            Require(!m_bPlayed && skip < m_Header.dwBufferLength &&
                        !waveOutUnprepareHeader(m_Device, &m_Header, sizeof m_Header),
                    "voice seek");
            m_Header.lpData += skip;
            m_Header.dwBufferLength -= DWORD(skip);
            m_Header.dwFlags = 0;
            Require(!waveOutPrepareHeader(m_Device, &m_Header, sizeof m_Header), "seeked header");
        }
        if (CFileMgr::HasArgument(" -stories-background-test"))
            std::fill(m_Bytes.begin(), m_Bytes.end(), 0);
        if (loop)
        {
            m_Header.dwFlags |= WHDR_BEGINLOOP | WHDR_ENDLOOP;
            m_Header.dwLoops = MAXDWORD;
        }
        Require(m_Device && !m_bPlayed && !waveOutWrite(m_Device, &m_Header, sizeof m_Header), "play sound");
        m_bPlayed = true;
    }

    unsigned CAudioVoice::GetLength() const
    {
        return unsigned(m_Bytes.size() * 1000ull / m_Format.nAvgBytesPerSec);
    }

    bool CAudioVoice::Done() const
    {
        return m_bPlayed && (m_Header.dwFlags & WHDR_DONE);
    }

    unsigned CAudioVoice::GetPosition() const
    {
        if (Done())
            return GetLength();
        MMTIME mt{};
        mt.wType = TIME_SAMPLES;
        Require(!waveOutGetPosition(m_Device, &mt, sizeof mt), "voice clock failed");
        if (mt.wType == TIME_MS)
            return mt.u.ms;
        if (mt.wType == TIME_BYTES)
            return unsigned(mt.u.cb * 1000ull / m_Format.nAvgBytesPerSec);
        Require(mt.wType == TIME_SAMPLES, "unsupported sound clock");
        return unsigned(mt.u.sample * 1000ull / m_Format.nSamplesPerSec);
    }
} // namespace stories
