#pragma once
#include "Installer/TextureConverter.h"
#include "Audio/Adpcm.h"
namespace stories::install
{
    inline constexpr char SpeechLookup[] = ".install/mission-audio.dat";
    inline constexpr char speechDir[] = "audio/";
    std::string SpeechName(const std::string& key);
    bool SpeechKey(std::string_view key);
    u32 SoundId(std::string_view key);
    std::set<std::string> SpeechKeys(View scm, View lookup, int mission);
    Bytes PcmWave(const std::vector<short>& pcm, u32 rate, u32 channels);
    struct tFrontendSample
    {
        const char* name;
        unsigned index;
        bool stereo;
        unsigned bank = 0;
    };
    inline constexpr tFrontendSample frontendSamples[] = {
        {"highlight", 3, false, 3}, {"gateopen", 163, false}, {"gatestop", 164, false}, {"pager", 230, false},
        {"partmission", 222, true}, {"go", 173, true},        {"armbomb", 6, false},    {"beep", 12, false},
        {"weapon", 289, true},      {"weaponlow", 289, true},
    };
    std::map<std::string, Bytes> FrontendSounds(CISOReader& disc);
    std::vector<short> DecodeStereoStream(View data, const std::function<void()>& poll = {});
    Bytes CutDialogue(CISOReader& disc, const tSceneStream& stream, const std::function<void()>& poll);
    class CSpeechBank
    {
    public:
        CISOReader& m_Disc;
        Bytes m_Names, m_Index;
        tDiscExtent m_Bank;
        explicit CSpeechBank(CISOReader& iso);
        Bytes MissionLookup();
        Bytes ReadCommand(const std::string& key);
    };
} // namespace stories::install
