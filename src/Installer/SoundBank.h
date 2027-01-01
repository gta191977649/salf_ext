#pragma once
#include "Installer/IsoReader.h"
#include <array>

namespace stories::install
{
    class CGameInstaller;
    inline constexpr char EffectsBank[] = "audio/sfx/VCS";
    inline constexpr char SurfaceBank[] = ".install/source/surfaces-v3.dat";
    struct tWeaponReport
    {
        uint16_t left, rate, spread;
    };
    using tWeaponReports = std::array<tWeaponReport, 20>;
    Bytes ConvertSurfaceBank(CISOReader& disc, bool liberty);
    inline constexpr char VehicleAudio[] = "data/vehaudio.dat";
    inline constexpr char DoorProfiles[] = ".install/source/doors.tsv";
    inline constexpr char VehicleAudioTuning[] = ".install/source/engine-v1.dat";
    Bytes ConvertVehicleAudioTuning(CISOReader& disc, bool lcs);
    Bytes ConvertDoorProfiles(CISOReader& disc, bool lcs);
    inline constexpr char RadioProfiles[] = ".install/source/radio-v2.dat";
    inline constexpr u8 RestrictedRadio = 254, RandomRadio = 255, FavouriteRadio = 255;
    Bytes ConvertRadioProfiles(CISOReader& disc, bool lcs);
    inline constexpr char LibertyEngines[] = "audio/sfx/lcs_vehicles";
    std::pair<Bytes, Bytes> ConvertLibertyEngines(CISOReader& disc);
    // PC SFX bank header. The loop point counts mono PCM samples.
    struct tSoundEntry
    {
        u32 offset;
        i32 loop;
        uint16_t rate;
        int16_t headroom;
    };
    struct tSoundBank
    {
        u32 count;
        tSoundEntry entries[400];
    };
    static_assert(sizeof(tSoundBank) == 4804);
    std::vector<short> DecodeVag(View vag, u32 rate);
    struct tVoiceSample
    {
        std::vector<short> pcm;
        int rate = 0;
        unsigned record = 0;
    };
    enum class ePlayerVoice
    {
        Death, Impact, Effort, Fire, Ground, Busted, Chased, Crash, Fight, Jacked, Jacking, Cash, PullGun, Shoot,
        MaleImpact, MaleFire, MalePanic, FemaleImpact, FemaleDeath, FemaleFire, FemalePanic, Count
    };
    using tPlayerVoices = std::array<std::vector<tVoiceSample>, unsigned(ePlayerVoice::Count)>;
    inline constexpr char PlayerVoiceBank[] = ".install/source/player-voices-v3.dat";
    tPlayerVoices ConvertPlayerVoices(CISOReader& disc, bool liberty);
    Bytes BuildPlayerVoiceBank(CISOReader& disc, bool liberty);
    tPlayerVoices ReadPlayerVoiceBank(View data, bool liberty);
    std::pair<Bytes, Bytes> ConvertSoundBank(CISOReader& disc);
    Bytes ConvertLcsSoundBanks(CISOReader& disc, CGameInstaller* destination);
    void InstallSoundBank(CGameInstaller& installer);
} // namespace stories::install
