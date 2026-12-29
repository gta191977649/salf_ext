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

    // The game owns the compressed data. Read one interleaved pair at a time from
    // the installed station file. No decoded audio is written to disk.
    class CAERadioTrackManager
    {
    public:
        static constexpr unsigned pairBytes = 16384, frames = 14336, rate = 32000;
        struct Station
        {
            std::string name;
            unsigned size = 0, offset = 0;
        };
        struct Buffer
        {
            WAVEHDR header{};
            std::array<short, frames * 2> pcm;
        };
        struct tAudioZone
        {
            CVector centre;
            int radius, type;
        };
        std::vector<tAudioZone> m_AudioZones;
        Station m_aStations[53];
        int m_nStream = -1, m_nZone = -1, m_nNews = -1;
        float m_fZoneGain = 0.f;
        bool m_bPlayingZone = false;
        void UpdateZone(const CVector* listener);
        unsigned StreamPosition();
        unsigned ActiveStreamPosition();
        bool IsStreamPlaying(int id) const;
        bool SetStreamPosition(int id, int offset);
        std::string m_aLabels[10];
        Buffer m_aRing[3];
        CADPCMDecoder m_aHistory[2];
        std::ifstream m_Stream;
        HWAVEOUT m_Device{};
        scm::CTheScripts& m_Scripts;
        int m_nChannel = 0, m_nQueued = 0, m_nCompleted = 0, m_nSlot = 0;
        bool m_bEnabled = true, m_bForced = false, m_bPaused = false, m_bInCar = false, m_bFailed = false;
        unsigned m_nStart = 0, m_nCursor = 0, m_nNoticeUntil = 0;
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
        void LoadStations();
        unsigned GetPosition();
        void Stop();
        void Tune(int id, int offset, bool script);
        const char* Notice() const;
        void Rotate(int delta);
        void Fill(Buffer& b);
        void StartStream();
        void Update(sa::CScriptEngine& sa, int actor, bool control, bool pause);
        bool ProcessAudioCommand(const scm::tScriptCommand& d, bool attachedToVehicle);
    };

} // namespace stories
