#include "Audio/RadioCatalog.h"
#include "Audio/StoriesDecoder.h"
#include "Audio/ScriptSound.h"
#include "Core/GameResources.h"
#include "Platform/SA/Addresses.h"
#include "Platform/SA/Radio.h"
#include "Renderer/Coronas.h"
#include "Installer/Installer.h"
#include "Installer/PackageLocator.h"
#include "Installer/SoundBank.h"
#include "World/World.h"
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

    void CAERadioTrackManager::LoadVehicleProfiles(const CModelInfo& models)
    {
        m_bProfilesLoaded = true;
        const auto& manifest = CGameResources::Active().m_Manifest;
        const bool liberty = manifest.m_Story == eStory::LCS;
        const unsigned count = liberty ? 120 : 170;
        const auto& root = manifest.m_Root;
        try
        {
            Bytes profiles;
            if (fs::is_regular_file(root / install::RadioProfiles))
                profiles = install::SmallFile(root / install::RadioProfiles);
            else if (const auto iso = install::CPackageLocator::Disc(root, manifest.m_Story); !iso.empty())
            {
                // Read-only and older packages do not have the installer cache.
                install::CISOReader disc(iso, manifest.m_Story);
                profiles = install::ConvertRadioProfiles(disc, liberty);
            }
            Require(profiles.size() == count * 2 + (liberty ? 217 : 281), "missing or invalid radio profiles");
            for (unsigned i = 0; i < count; ++i)
            {
                const auto first = profiles[i * 2], second = profiles[i * 2 + 1];
                Require((first <= RadioOff() || first == install::FavouriteRadio) && second <= RadioOff(),
                        "invalid driver presets");
                const int model = models.GetModelId(i);
                if (model > 0 && models.IsStoryPed(model))
                    m_Drivers.emplace(model, std::array<u8, 2>{first, second});
            }
            for (auto it = profiles.begin() + count * 2; it != profiles.end(); ++it)
                Require(*it <= RadioOff() || *it == install::RandomRadio || *it == install::RestrictedRadio,
                        "invalid vehicle radio preset");
            m_Defaults.assign(profiles.begin() + count * 2, profiles.end());
            m_Scripts.m_Log << "RADIO profiles drivers=" << m_Drivers.size() << " models=" << m_Defaults.size()
                            << "\n";
        }
        catch (const std::exception& e)
        {
            m_Drivers.clear();
            m_Scripts.m_Log << "RADIO driver preferences unavailable " << e.what() << "\n";
        }
    }

    void CAERadioTrackManager::ObserveVehicle(const CModelInfo& models, int handle, const u8* car)
    {
        using namespace sa::addr;
        if (!m_bProfilesLoaded)
            LoadVehicleProfiles(models);
        const unsigned slot = unsigned(handle) >> 8;
        if (slot >= 65536)
            return;
        if (slot >= m_Receivers.size())
            m_Receivers.resize(slot + 1);
        auto& receiver = m_Receivers[slot];
        const auto driver = *reinterpret_cast<const u8* const*>(car + VehicleDriver);
        const int actor = driver ? reinterpret_cast<int(__cdecl*)(const void*)>(GetPedReference)(driver) : -1;
        if (receiver.handle == handle && receiver.driver == actor)
            return;
        const auto model = *reinterpret_cast<const uint16_t*>(car + EntityModelOffset);
        const int source = models.VehicleSource(handle, model);
        const bool liberty = models.m_Elements.Game() == eStory::LCS;
        const int off = liberty ? 10 : 9;
        const auto seed = *reinterpret_cast<const uint16_t*>(car + EntityRandomSeed);
        if (receiver.handle != handle || receiver.source != source)
        {
            // Use the vehicle's seed without advancing SA's gameplay RNG.
            const auto preset = unsigned(source) < m_Defaults.size() ? m_Defaults[source] : install::RandomRadio;
            const bool restricted = preset == install::RestrictedRadio;
            const int channel = restricted ? off : preset <= off ? preset : seed % off;
            receiver = {handle, source, -1, channel, restricted};
        }
        receiver.driver = actor;
        if (!driver || receiver.restricted || driver == *reinterpret_cast<const u8* const*>(PlayerPed))
            return;

        // A civilian driver's selection stays with the vehicle when it is
        // parked or taken over by the player. Never reroll it every frame.
        const auto ped = *reinterpret_cast<const uint16_t*>(driver + EntityModelOffset);
        const auto found = m_Drivers.find(ped);
        if (found == m_Drivers.end())
            return;
        if (found->second[0] == install::FavouriteRadio)
        {
            receiver.channel = int(std::max_element(m_Listened.begin(), m_Listened.begin() + off) - m_Listened.begin());
            return;
        }
        const auto& pair = found->second;
        if ((receiver.channel == pair[0] && (liberty || pair[0] != off)) ||
            (!liberty && receiver.channel == pair[1] && pair[1] != off))
            return;
        const auto choice = pair[(*reinterpret_cast<const uint16_t*>(driver + EntityRandomSeed) ^ seed) & 1];
        receiver.channel = !liberty && choice == off ? seed % off : choice;
    }

    void CAERadioTrackManager::SyncVehicle(CWorld& world)
    {
        auto& engine = world.m_ScriptEngine;
        const int actor = world.m_Player.m_nActor;
        int handle = -1;
        if (world.m_Player.m_bSpawned && actor > 0 && engine.ExecuteCommand(sa::COMMAND_IS_CHAR_IN_ANY_CAR, actor))
        {
            engine.ExecuteCommand(sa::COMMAND_STORE_CAR_CHAR_IS_IN_NO_SAVE, actor, sa::tScriptOutput{0});
            handle = engine.GetResult();
        }
        SelectVehicle(world.m_ModelInfo, handle);
    }

    void CAERadioTrackManager::SelectVehicle(const CModelInfo& models, int handle)
    {
        if (handle < 0)
        {
            m_nVehicle = -1;
            m_bRestricted = false;
            return;
        }
        if (m_bForced)
            return;
        const unsigned slot = unsigned(handle) >> 8;
        if (slot >= m_Receivers.size() || m_Receivers[slot].handle != handle)
        {
            const auto car = reinterpret_cast<const u8*(__cdecl*)(int)>(sa::addr::GetVehicle)(handle);
            if (!car || slot >= 65536)
                return;
            ObserveVehicle(models, handle, car);
        }
        const auto& receiver = m_Receivers[slot];
        if (handle == m_nVehicle && m_nChannel == receiver.channel && m_bRestricted == receiver.restricted)
            return;
        m_nVehicle = handle;
        m_bRestricted = receiver.restricted;
        m_nChannel = receiver.channel;
        m_Scripts.m_Log << "RADIO vehicle=" << handle << " source=" << receiver.source << " channel=" << m_nChannel
                        << " restricted=" << m_bRestricted << "\n";
    }

    unsigned CAERadioTrackManager::BroadcastPosition(int id) const
    {
        const auto& s = m_aStations[id];
        if (!s.size || id >= RadioOff())
            return s.offset;
        const auto now = m_Scripts.m_VM.m_nClock;
        const auto elapsed = now >= s.syncedAt ? now - s.syncedAt : 0;
        // One stereo pair contains 448 ms of audio. Retain the remainder
        // across frames by measuring from the last seek or hardware cursor.
        return unsigned((s.offset + elapsed * 256 / 7) % s.size);
    }

    unsigned CAERadioTrackManager::GetPosition()
    {
        if (m_nChannel == RadioOff())
            return 0;
        if (!m_pPlayback || m_nStream != m_nChannel || m_bPlayingZone)
            return BroadcastPosition(m_nChannel);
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
        auto& station = m_aStations[id];
        station.offset = ToDisc(offset);
        station.syncedAt = m_Scripts.m_VM.m_nClock;
        station.positioned = true;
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
        return ms < 0 ? BroadcastPosition(m_nStream) : unsigned((uint64_t(ms) * 256 / 7) % s.size);
    }

    void CAERadioTrackManager::Stop()
    {
        if (!m_pPlayback)
            return;
        auto& s = m_aStations[m_nStream];
        s.offset = StreamPosition();
        s.syncedAt = m_Scripts.m_VM.m_nClock;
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
        if (!script && m_bRestricted && !m_bForced)
            return;
        Stop();
        if (!script && m_nVehicle >= 0)
        {
            auto& receiver = m_Receivers[unsigned(m_nVehicle) >> 8];
            if (receiver.handle == m_nVehicle && !receiver.restricted)
                receiver.channel = id;
        }
        m_nChannel = id;
        if (id < RadioOff() && offset >= 0)
            SetStreamPosition(id, offset);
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
        m_pPlayback->offset = BroadcastPosition(m_nStream) % s.size;
        m_pPlayback->news = m_nStream >= 33;
        m_bAnnounced = false;
        m_nCompleted = 0;
        sa::CRadio::Start(*this);
    }

    void CAERadioTrackManager::UpdateAmbience(const CWorld& world, bool enabled, float elapsed)
    {
        // SLUS-21590 0x18A248/0x18A538 and SLUS-21423 0x168C70/0x168F48.
        // Several indoor stream IDs alias CITY in CDSTREAM.IRX.
        CStoriesDecoder* decoder = nullptr;
        const bool vcs = world.IsVcs();
        float gain = (vcs ? 40.f : 110.f) / 127.f;
        if (enabled && world.m_Player.m_bSpawned && !world.m_CutsceneMgr.m_bPlaying)
        {
            switch (world.m_nArea)
            {
            case 0:
            case 13:
            {
                // Adapt the PS2 water visibility counter to SA's camera
                // distance using reLCS SetUpCorrectAmbienceTrack's radius.
                const bool water = *reinterpret_cast<const float*>(sa::addr::CameraDistanceToWater) <= 90.f;
                const float step = elapsed * 30.f / (vcs ? 20.f : 75.f);
                m_fWaterMix = std::clamp(m_fWaterMix + (water ? step : -step), 0.f, 1.f);
                if (m_fWaterMix == 0.f || m_fWaterMix == 1.f)
                    m_bWaterAmbience = water;
                decoder = m_Ambience[m_bWaterAmbience].get();
                gain *= m_bWaterAmbience ? m_fWaterMix : 1.f - m_fWaterMix;
                break;
            }
            case 3:
                decoder = m_Ambience[2].get();
                break;
            case 1:
            case 2:
                gain *= .3f;
                [[fallthrough]];
            case 4:
            case 5:
            case 14:
            case 15:
            case 16:
            case 17:
                decoder = m_Ambience[0].get();
                break;
            }
            if (world.m_nArea != 0 && world.m_nArea != 13)
                gain *= std::clamp((90.f - CCoronas::CameraPosition().z) / 70.f, 0.f, 1.f);
        }
        if (decoder && !m_AmbientOutput)
            m_AmbientOutput = std::make_unique<CScriptSound>();
        if (m_AmbientOutput)
            m_AmbientOutput->Stream(decoder, gain);
    }

    void CAERadioTrackManager::Update(CWorld& world, bool control, bool pause)
    {
        const auto now = m_Scripts.m_VM.m_nClock;
        const auto previous = std::exchange(m_nLastClock, now);
        if (m_bFailed || pause)
        {
            UpdateAmbience(world, false, 0.f);
            return;
        }
        if (now > previous && m_bInCar && !m_bPlayingZone && m_nStream >= 0 && m_nStream < RadioOff() &&
            m_bAnnounced && m_pPlayback)
            m_Listened[m_nStream] += now - previous;
        SyncVehicle(world);
        m_bInCar = control && m_nVehicle >= 0;
        const bool vehicle = m_bEnabled && (m_bInCar || m_bForced) && m_nChannel != RadioOff();
        const bool zone = !m_bInCar && !m_bForced && m_nZone >= 0;
        const bool news = vehicle && !m_bForced && m_nNews >= 0;
        const int stream = news ? m_nNews : vehicle ? m_nChannel : zone ? m_nZone : -1;
        try
        {
            if (!m_bRegistered)
            {
                LoadRadioCatalog(*this);
                // Give each station its own initial phase. From here on the
                // game clock advances all broadcasts, including untuned ones.
                const auto seed = GetTickCount64();
                for (int id = 0; id < RadioOff(); ++id)
                {
                    auto& s = m_aStations[id];
                    if (s.size && !s.positioned)
                    {
                        s.offset = unsigned((seed * 256 / 7 + uint64_t(id) * 2654435761u) % s.size);
                        s.syncedAt = m_Scripts.m_VM.m_nClock;
                    }
                }
                sa::CRadio::Register(this);
                m_bRegistered = true;
            }
            const float elapsed = now > previous ? float(now - previous) / 1000.f : 0.f;
            UpdateAmbience(world, stream < 0 && !m_bForced, elapsed);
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
