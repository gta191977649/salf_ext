#pragma once
#include "Platform/SA/ScriptEngine.h"
#include "Scripts/Script.h"
#include "Audio/Adpcm.h"
#include "Core/Vector.h"
#include <windows.h>
#include <mmsystem.h>
namespace stories
{
    // Each PCM buffer stays at a stable address until the driver returns it.
    class CAudioVoice
    {
    public:
        CAudioVoice() = default;
        CAudioVoice(const CAudioVoice&) = delete;
        CAudioVoice& operator=(const CAudioVoice&) = delete;
        ~CAudioVoice();
        HWAVEOUT m_Device{};
        WAVEHDR m_Header{};
        WAVEFORMATEX m_Format{};
        std::vector<char> m_Bytes;
        bool m_bPlayed = false;
        void Close();
        void Load(const fs::path& path);
        void LoadStereo(const std::vector<short>& samples, unsigned rate);
        void LoadBankEntry(const fs::path& path, unsigned id, unsigned frequency = 0);
        void LoadEffect(unsigned id, unsigned frequency);
        void Prepare();
        void Play(unsigned startMs = 0, bool loop = false);
        bool PlayEffect(int sound, float distance = 0.f);
        unsigned GetLength() const;
        bool Done() const;
        unsigned GetPosition() const;
    };

    class CModelInfo;
    class CWorld;
    struct tRadioPlayback;
    class CScriptSound;
    class CStoriesDecoder;
    class CAERadioTrackManager
    {
    public:
        struct tStation
        {
            std::string name;
            fs::path path;
            unsigned size = 0, offset = 0;
            uint64_t syncedAt = 0;
            bool positioned = false;
        };
        struct tAudioZone
        {
            CVector centre;
            int radius, type;
        };
        std::vector<tAudioZone> m_AudioZones;
        std::array<tStation, 53> m_aStations{};
        std::array<std::unique_ptr<CStoriesDecoder>, 3> m_Ambience;
        std::unique_ptr<CScriptSound> m_AmbientOutput;
        float m_fWaterMix = 0.f;
        bool m_bWaterAmbience = false;
        void UpdateAmbience(const CWorld& world, bool enabled, float elapsed);
        int m_nStream = -1, m_nZone = -1, m_nNews = -1;
        float m_fZoneGain = 0.f;
        bool m_bPlayingZone = false;
        void UpdateZone(const CVector* listener);
        unsigned BroadcastPosition(int id) const;
        unsigned StreamPosition();
        unsigned ActiveStreamPosition();
        bool IsStreamPlaying(int id) const;
        bool SetStreamPosition(int id, int offset);
        std::string m_aLabels[11];
        std::shared_ptr<tRadioPlayback> m_pPlayback;
        scm::CTheScripts& m_Scripts;
        int m_nChannel = 0, m_nCompleted = 0;
        bool m_bEnabled = true, m_bForced = false, m_bInCar = false, m_bFailed = false;
        bool m_bRegistered = false, m_bAnnounced = false;
        struct tReceiver
        {
            int handle = -1, source = -1, driver = -1, channel = -1;
            bool restricted = false;
        };
        std::vector<tReceiver> m_Receivers;
        std::map<int, std::array<u8, 2>> m_Drivers;
        std::array<uint64_t, 10> m_Listened{};
        std::vector<u8> m_Defaults;
        int m_nVehicle = -1;
        bool m_bRestricted = false, m_bProfilesLoaded = false;
        uint64_t m_nLastClock = 0;
        void LoadVehicleProfiles(const CModelInfo& models);
        void ObserveVehicle(const CModelInfo& models, int handle, const u8* car);
        void SelectVehicle(const CModelInfo& models, int handle);
        void SyncVehicle(CWorld& world);
        explicit CAERadioTrackManager(scm::CTheScripts& owner);
        ~CAERadioTrackManager();
        static constexpr unsigned ToDisc(int script)
        {
            return unsigned(uint64_t(unsigned(script)) * 256 / 308);
        }
        static constexpr int ToScript(unsigned offset)
        {
            return int(uint64_t(offset) * 308 / 256);
        }
        static int RadioOff();
        unsigned GetPosition();
        void Stop();
        void Tune(int id, int offset, bool script);
        void Rotate(int delta);
        void StartStream();
        void Update(CWorld& world, bool control, bool pause);
        bool ProcessAudioCommand(const scm::tScriptCommand& d, bool attachedToVehicle);
    };

} // namespace stories
