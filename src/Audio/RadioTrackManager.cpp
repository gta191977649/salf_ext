#include "Audio/RadioCatalog.h"
#include "Audio/StoriesDecoder.h"
#include "Core/GameResources.h"
#include "Platform/SA/Addresses.h"
#include "Platform/SA/Radio.h"
namespace stories
{
    CAERadioTrackManager::CAERadioTrackManager(scm::CTheScripts& owner) : m_Scripts(owner) {}

    CAERadioTrackManager::~CAERadioTrackManager()
    {
        Stop();
        if (m_bRegistered)
            sa::CRadio::Unregister(this);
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

    int CAERadioTrackManager::RadioOff()
    {
        return CGameResources::Active().m_Manifest.m_Story == eStory::LCS ? 10 : 9;
    }

    unsigned CAERadioTrackManager::GetPosition()
    {
        if (m_nChannel == RadioOff())
            return 0;
        if (!m_pPlayback || m_nStream != m_nChannel || m_bPlayingZone)
            return m_aStations[m_nChannel].offset;
        return StreamPosition();
    }

    bool CAERadioTrackManager::IsStreamPlaying(int id) const
    {
        // SLUS 0x189078 requires both an active output and a matching stream ID.
        return m_pPlayback && m_nStream == id && m_pPlayback->reads && sa::CRadio::Time(*this) >= 0;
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
        return m_nStream >= 0 && m_pPlayback ? StreamPosition() : 0;
    }

    unsigned CAERadioTrackManager::StreamPosition()
    {
        auto& s = m_aStations[m_nStream];
        if (!m_pPlayback || !s.size)
            return s.offset;
        const int ms = sa::CRadio::Time(*this);
        return ms < 0 ? s.offset : unsigned((uint64_t(ms) * 256 / 7) % s.size);
    }

    void CAERadioTrackManager::Stop()
    {
        if (!m_pPlayback)
            return;
        auto& s = m_aStations[m_nStream];
        s.offset = StreamPosition();
        m_pPlayback->cancelled = true;
        sa::CRadio::Stop(*this);
        m_Scripts.m_Log << "RADIO stop " << s.name << " played=" << m_nCompleted << " offset=" << s.offset
                        << " reads=" << m_pPlayback->reads << " seeks=" << m_pPlayback->cursors
                        << " peak=" << m_pPlayback->peak << " carrier=" << m_pPlayback->carrier << "\n"
                        << std::flush;
        m_pPlayback.reset();
        m_nStream = -1;
    }

    void CAERadioTrackManager::Tune(int id, int offset, bool script)
    {
        if (id < 0 || id > RadioOff())
            return;
        Stop();
        m_nChannel = id;
        if (id < RadioOff() && offset >= 0)
            m_aStations[id].offset = ToDisc(offset);
        m_bForced = script;
        if (m_bRegistered && m_bInCar && id == RadioOff())
            sa::CRadio::Start(*this);
    }

    void CAERadioTrackManager::Rotate(int delta)
    {
        if (m_bInCar && !m_bForced && m_bEnabled)
            Tune((m_nChannel + RadioOff() + 1 + delta) % (RadioOff() + 1), -1, false);
    }

    void CAERadioTrackManager::StartStream()
    {
        const auto& s = m_aStations.at(m_nStream);
        Require(s.size != 0, "Missing radio stream");
        m_pPlayback = std::make_shared<tRadioPlayback>();
        m_pPlayback->requestedAt = GetTickCount();
        m_pPlayback->path = s.path;
        m_pPlayback->size = s.size;
        m_pPlayback->offset = s.offset % s.size;
        m_pPlayback->news = m_nStream >= 33;
        m_bAnnounced = false;
        m_nCompleted = 0;
        sa::CRadio::Start(*this);
    }

    void CAERadioTrackManager::Update(sa::CScriptEngine& sa, int actor, bool control, bool pause)
    {
        if (m_bFailed || pause)
            return;
        m_bInCar = control && actor > 0 && sa.ExecuteCommand(sa::COMMAND_IS_CHAR_IN_ANY_CAR, actor);
        const bool vehicle = m_bEnabled && (m_bInCar || m_bForced) && m_nChannel != RadioOff();
        const bool zone = !m_bInCar && !m_bForced && m_nZone >= 0;
        const bool news = vehicle && !m_bForced && m_nNews >= 0;
        const int stream = news ? m_nNews : vehicle ? m_nChannel : zone ? m_nZone : -1;
        try
        {
            if (!m_bRegistered)
            {
                LoadRadioCatalog(*this);
                sa::CRadio::Register(this);
                m_bRegistered = true;
            }
            if (stream != m_nStream || zone != m_bPlayingZone)
            {
                Stop();
                m_nStream = stream;
                m_bPlayingZone = zone;
            }
            if (stream < 0)
            {
                if (sa::CRadio::IsOn())
                    sa::CRadio::Stop(*this);
                return;
            }
            if (m_pPlayback && !sa::CRadio::IsOn())
            {
                // Retry only after a full stop and leave room for native
                // ambience and cutscene transitions on the shared channel.
                if (GetTickCount() - m_pPlayback->requestedAt < 1500)
                    return;
                Stop();
                m_nStream = stream;
            }
            if (!m_pPlayback)
                StartStream();
            auto& playback = *m_pPlayback;
            Require(!playback.failed, "Stream decoder failed");
            const int ms = sa::CRadio::Time(*this);
            if (ms < 0 || !playback.reads)
                return;
            const auto& s = m_aStations[stream];
            if (!m_bAnnounced && playback.peak)
            {
                m_bAnnounced = true;
                m_Scripts.m_Log << "RADIO start " << s.name << " channel=" << stream << " source="
                                << (zone        ? "zone"
                                    : news      ? "news"
                                    : m_bForced ? "SCM"
                                                : "vehicle")
                                << " label=\"" << (stream < RadioOff() ? m_aLabels[stream] : s.name)
                                << "\" offset=" << playback.offset
                                << " volume=" << int(*reinterpret_cast<const u8*>(sa::addr::MusicVolume))
                                << " peak=" << playback.peak << " backend=SA carrier=" << playback.carrier
                                << " hostDb=" << playback.hostDb << " mixDb=" << playback.mixDb << "\n"
                                << std::flush;
            }
            if (m_bAnnounced && ms != int(uint64_t(playback.offset) * 7 / 256))
            {
                if (!m_nCompleted)
                    m_Scripts.m_Log << "RADIO active " << s.name << " played=" << ms
                                    << " position=" << StreamPosition() << "\n"
                                    << std::flush;
                m_nCompleted = ms;
            }
            if (news && playback.ended && ms >= int(uint64_t(s.size) * 7 / 256))
            {
                Stop();
                m_aStations[stream].offset = 0;
                m_nNews = -1;
            }
        }
        catch (const std::exception& e)
        {
            Stop();
            if (news && m_bRegistered)
                m_nNews = -1;
            else if (zone && m_bRegistered)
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
            if (bulletin < 0 || bulletin >= (RadioOff() == 10 ? 14 : 20))
                return false;
            // 00366DD0 and 0018B638 queue stream 33 + index unless news is playing.
            if (!m_pPlayback || m_nStream < 33)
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
            if (id < 0 || id > RadioOff())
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
