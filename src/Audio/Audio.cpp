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
        auto path = fs::path(rootDir) / install::EffectsBank;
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
        Require(size && !(size % 2) && size <= 2000000 && rate >= 6400 && rate <= 48000, "invalid effect");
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
        const char* sample = install::EffectsBank;
        unsigned bankId = 0, frequency = 0;
        float gain = 1.f;
        auto vary = [](int base, int spread)
        {
            const int delta = std::rand() % spread;
            return unsigned(base + ((std::rand() & 1) ? delta : -delta));
        };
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
            if (bankId)
                LoadEffect(bankId, frequency);
            else
            {
                auto path = fs::path(rootDir) / "audio/sfx" / sample;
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
                          sound == 34 ? "PAGER activate" : "SFX", sound, sample, unsigned(m_Format.nSamplesPerSec),
                          GetLength(), volume, bankId);
            return true;
        }
        catch (const std::exception& e)
        {
            Close();
            host::LogLine("WARNING SFX %s unavailable: %s", sample, e.what());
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

    CAERadioTrackManager::CAERadioTrackManager(scm::CTheScripts& owner) : m_Scripts(owner) {}

    CAERadioTrackManager::~CAERadioTrackManager()
    {
        Stop();
    }

    void CAERadioTrackManager::UpdateZone(const CVector* listener)
    {
        // SLUS 0018C430 selects the first containing sphere. 0018C650
        // scales its volume by 1 - distance / radius.
        m_nZone = -1;
        m_fZoneGain = 0.f;
        if (!listener)
            return;
        for (const auto& zone : m_AudioZones)
        {
            const auto d = (*listener - zone.centre).GetLength();
            if (d < zone.radius)
            {
                m_nZone = zone.type;
                m_fZoneGain = 1.f - d / zone.radius;
                break;
            }
        }
    }

    void CAERadioTrackManager::LoadStations()
    {
        const auto root = fs::path(rootDir);
        if (!m_aStations[0].size)
        {
            std::ifstream table(root / "audio/radio.tsv");
            std::ifstream names(root / "text/radio-names.txt");
            for (auto& label : m_aLabels)
                Require(getline(names, label) && !label.empty() && label.size() < 40, "station label");
            for (int i = 0; i < 9; i++)
            {
                auto& s = m_aStations[i];
                int id;
                Require(table >> id >> s.name >> s.size && id == i && s.size && !(s.size % pairBytes) &&
                            s.name.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZ") == std::string::npos,
                        "station index");
            }
            for (const auto& stream : install::scriptStreams)
                m_aStations[stream.id] = {stream.name, stream.size, m_aStations[stream.id].offset};
        }
        auto& s = m_aStations[m_nStream];
        auto path = root / "audio/streams" / (s.name + ".vb");
        if (m_Stream.is_open())
            m_Stream.close();
        m_Stream.clear();
        m_Stream.open(path, std::ios::binary);
        Require(m_Stream && fs::file_size(path) == s.size, "invalid local station " + s.name);
    }

    unsigned CAERadioTrackManager::GetPosition()
    {
        if (m_nChannel == 9)
            return 0;
        if (!m_Device || m_nStream != m_nChannel || m_bPlayingZone)
            return m_aStations[m_nChannel].offset;
        return StreamPosition();
    }

    bool CAERadioTrackManager::IsStreamPlaying(int id) const
    {
        // SLUS 0x189078 requires both an active output and a matching stream ID.
        return m_Device && m_nStream == id && m_nQueued > m_nCompleted;
    }

    bool CAERadioTrackManager::SetStreamPosition(int id, int offset)
    {
        // 0x188F80 writes the stream's saved position without starting it.
        if (id < 0 || id >= int(std::size(m_aStations)) || offset < 0)
            return false;
        m_aStations[id].offset = ToDisc(offset);
        return true;
    }

    unsigned CAERadioTrackManager::ActiveStreamPosition()
    {
        return m_nStream >= 0 && m_Device ? StreamPosition() : 0;
    }

    unsigned CAERadioTrackManager::StreamPosition()
    {
        auto& s = m_aStations[m_nStream];
        if (!m_Device || !s.size)
            return s.offset;
        MMTIME mt{};
        mt.wType = TIME_SAMPLES;
        uint64_t sample = uint64_t(m_nCompleted) * frames;
        if (!waveOutGetPosition(m_Device, &mt, sizeof mt) && mt.wType == TIME_SAMPLES)
            sample = mt.u.sample;
        return unsigned((m_nStart + sample * 8 / 7) % s.size);
    }

    void CAERadioTrackManager::Stop()
    {
        if (!m_Device)
            return;
        auto& s = m_aStations[m_nStream];
        s.offset = StreamPosition();
        waveOutReset(m_Device);
        for (auto& b : m_aRing)
        {
            if (b.header.dwFlags & WHDR_PREPARED)
                waveOutUnprepareHeader(m_Device, &b.header, sizeof(WAVEHDR));
            b.header = {};
        }
        waveOutClose(m_Device);
        m_Device = nullptr;
        m_bPaused = false;
        m_Scripts.m_Log << "RADIO stop " << s.name << " played=" << m_nCompleted << " offset=" << s.offset << "\n"
                        << std::flush;
    }

    void CAERadioTrackManager::Tune(int id, int offset, bool script)
    {
        Stop();
        m_nChannel = id;
        if (id < 9 && offset >= 0)
            m_aStations[id].offset = ToDisc(offset);
        m_bForced = script;
        m_nNoticeUntil = script ? 0 : GetTickCount() + 2400;
    }

    const char* CAERadioTrackManager::Notice() const
    {
        if (!m_bInCar || int(m_nNoticeUntil - GetTickCount()) <= 0)
            return nullptr;
        return m_aLabels[m_nChannel].c_str();
    }

    void CAERadioTrackManager::Rotate(int delta)
    {
        if (m_bInCar && !m_bForced && m_bEnabled)
            Tune((m_nChannel + 10 + delta) % 10, -1, false);
    }

    void CAERadioTrackManager::Fill(Buffer& b)
    {
        auto& s = m_aStations[m_nStream];
        u8 bytes[pairBytes];
        Require(bool(m_Stream.seekg(m_nCursor).read((char*)bytes, sizeof bytes)), "station read");
        if (!m_nCursor)
            m_aHistory[0] = m_aHistory[1] = {};
        // US Compact CMenuManager::m_nRadioVolume, 0..64. PCM gain is local.
        int volume = std::min(64, int(*reinterpret_cast<const u8*>(sa::addr::MusicVolume)));
        int gain = volume * (m_bForced ? 4 : 7);
        if (m_bPlayingZone)
            gain = int(gain * m_fZoneGain);
        for (unsigned ch = 0; ch < 2; ch++)
            for (unsigned j = 0; j < 512; j++)
                m_aHistory[ch].Block(bytes + 8192 * ch + 16 * j, b.pcm.data() + 56 * j + ch, gain);
        if (!m_nQueued)
        {
            int peak = 0;
            for (auto v : b.pcm)
                peak = std::max(peak, std::abs(int(v)));
            m_Scripts.m_Log << "RADIO start " << s.name << " channel=" << m_nStream << " source="
                            << (m_bPlayingZone    ? "zone"
                                : m_nStream >= 33 ? "news"
                                : m_bForced       ? "SCM"
                                                  : "vehicle")
                            << " label=\"" << (m_nStream < 9 ? m_aLabels[m_nStream] : s.name)
                            << "\" offset=" << m_nCursor << " volume=" << volume << " peak=" << peak << "\n"
                            << std::flush;
        }
        m_nCursor = (m_nCursor + pairBytes) % s.size;
        if (CFileMgr::HasArgument(" -stories-background-test"))
            b.pcm.fill(0);
        Require(!waveOutWrite(m_Device, &b.header, sizeof(WAVEHDR)), "station playback");
        ++m_nQueued;
    }

    void CAERadioTrackManager::StartStream()
    {
        LoadStations();
        WAVEFORMATEX fmt{WAVE_FORMAT_PCM, 2, rate, 4 * rate, 4, 16, 0};
        Require(!waveOutOpen(&m_Device, WAVE_MAPPER, &fmt, 0, 0, CALLBACK_NULL), "station output");
        auto& s = m_aStations[m_nStream];
        m_nStart = m_nCursor = s.offset % s.size / pairBytes * pairBytes;
        m_nQueued = m_nCompleted = m_nSlot = 0;
        m_aHistory[0] = m_aHistory[1] = {};
        for (auto& b : m_aRing)
        {
            b.header.lpData = (char*)b.pcm.data();
            b.header.dwBufferLength = sizeof b.pcm;
            Require(!waveOutPrepareHeader(m_Device, &b.header, sizeof(WAVEHDR)), "station buffer");
            Fill(b);
        }
    }

    void CAERadioTrackManager::Update(sa::CScriptEngine& sa, int actor, bool control, bool pause)
    {
        // Keep the host music bus silent inside this mission pack, including
        // vehicle auto-tune and pause-menu reinitialisation. Never change prefs.
        reinterpret_cast<void(__thiscall*)(void*, int)>(sa::addr::SetMusicMasterVolume)(
            reinterpret_cast<void*>(sa::addr::AudioEngine), 0);
        if (m_bFailed)
            return;
        if (pause)
        {
            if (m_Device && !m_bPaused)
                waveOutPause(m_Device);
            m_bPaused = true;
            return;
        }
        if (m_Device && m_bPaused)
            waveOutRestart(m_Device);
        m_bPaused = false;
        bool car = control && actor > 0 && sa.ExecuteCommand(sa::COMMAND_IS_CHAR_IN_ANY_CAR, actor);
        if (car && !m_bInCar)
        {
            sa.ExecuteCommand(sa::COMMAND_SET_RADIO_CHANNEL, 13);
            m_nNoticeUntil = GetTickCount() + 2400;
        }
        m_bInCar = car;
        const bool vehicle = m_bEnabled && (m_bInCar || m_bForced) && m_nChannel != 9;
        const bool zone = !m_bInCar && !m_bForced && m_nZone >= 0;
        const bool news = vehicle && !m_bForced && m_nNews >= 0;
        const int stream = news ? m_nNews : vehicle ? m_nChannel : zone ? m_nZone : -1;
        if (stream != m_nStream || zone != m_bPlayingZone)
        {
            Stop();
            m_nStream = stream;
            m_bPlayingZone = zone;
        }
        if (stream < 0)
            return;
        try
        {
            if (!m_Device)
                StartStream();
            for (int k = 0; k < 3 && (m_aRing[m_nSlot].header.dwFlags & WHDR_DONE); ++k)
            {
                ++m_nCompleted;
                // Drain a finite bulletin exactly once, then resume the saved station.
                if (news && m_nCompleted == m_nQueued)
                {
                    Stop();
                    m_aStations[stream].offset = 0;
                    m_nNews = -1;
                    break;
                }
                if (!news || m_nCursor)
                    Fill(m_aRing[m_nSlot]);
                m_nSlot = (m_nSlot + 1) % 3;
                if (m_nCompleted == 2 || m_nCompleted % 40 == 0)
                    m_Scripts.m_Log << "RADIO active " << m_aStations[m_nStream].name << " played=" << m_nCompleted
                                    << " position=" << StreamPosition() << "\n"
                                    << std::flush;
            }
        }
        catch (const std::exception& e)
        {
            Stop();
            if (news)
                m_nNews = -1;
            else if (zone)
                std::erase_if(m_AudioZones, [stream](const auto& z) { return z.type == stream; });
            else
                m_bFailed = true;
            m_Scripts.m_Log << "RADIO error " << e.what() << "\n" << std::flush;
        }
    }

    bool CAERadioTrackManager::ProcessAudioCommand(const scm::tScriptCommand& d, bool attachedToVehicle)
    {
        const auto& a = d.args;
        switch (d.operation)
        {
        case scm::eOperation::UnknownAudioCommand7532:
        {
            const int stream = a.at(4).AsInt();
            if (stream < 0 || (stream > 8 && (stream < 21 || stream > 29)))
                return false;
            m_AudioZones.push_back({{a[0].AsFloat(), a[1].AsFloat(), a[2].AsFloat()}, a[3].AsInt(), stream});
            m_Scripts.m_Log << "RADIO zone add stream=" << stream << " radius=" << a[3].AsInt() << "\n"
                            << std::flush;
            break;
        }
        case scm::eOperation::UnknownAudioCommand8451:
        {
            const auto centre = CVector{a.at(0).AsFloat(), a.at(1).AsFloat(), a.at(2).AsFloat()};
            // SLUS 0018CA28 erases only the first exact XYZ match.
            for (auto it = m_AudioZones.begin(); it != m_AudioZones.end(); ++it)
                if (it->centre.x == centre.x && it->centre.y == centre.y && it->centre.z == centre.z)
                {
                    m_Scripts.m_Log << "RADIO zone remove stream=" << it->type << "\n" << std::flush;
                    m_AudioZones.erase(it);
                    break;
                }
            break;
        }
        case scm::eOperation::PlayBridgeStatusMp3:
        {
            const int bulletin = a.at(0).AsInt();
            if (bulletin < 0 || bulletin >= 20)
                return false;
            // 00366DD0 and 0018B638 queue stream 33 + index unless news is playing.
            if (!m_Device || m_nStream < 33)
            {
                m_nNews = 33 + bulletin;
                m_aStations[m_nNews].offset = 0;
                m_Scripts.m_Log << "RADIO news queued stream=" << m_nNews << "\n" << std::flush;
            }
            break;
        }
        case scm::eOperation::SwitchCarRadio:
            m_bEnabled = a[0].AsInt() != 0;
            break;
        case scm::eOperation::GetRadioChannelAllValues:
            a[0].Set(m_nChannel);
            a[1].Set(ToScript(GetPosition()));
            break;
        case scm::eOperation::SetRadioChannel:
        {
            int id = a[0].AsInt();
            if (id < 0 || id > 9)
                return false;
            // Attached passengers are outside SA's built-in in-car state.
            // A subsequent channel restore after detach is silent on foot.
            Tune(id, a[1].AsInt(), attachedToVehicle);
            break;
        }
        case scm::eOperation::GetRadioChannel:
            a[0].Set(m_nChannel);
            break;
        default:
            return false;
        }
        return true;
    }
} // namespace stories
