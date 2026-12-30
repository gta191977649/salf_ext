#pragma once
#include "Installer/IsoReader.h"

namespace stories::install
{
    class CGameInstaller;
    inline constexpr char EffectsBank[] = "audio/sfx/VCS";
    inline constexpr char VehicleAudio[] = "data/vehaudio.dat";
    inline constexpr char DoorProfiles[] = ".install/source/doors.tsv";
    inline constexpr char VehicleAudioTuning[] = ".install/source/engine-v1.dat";
    Bytes ConvertVehicleAudioTuning(CISOReader& disc, bool lcs);
    Bytes ConvertDoorProfiles(CISOReader& disc, bool lcs);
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
    std::pair<Bytes, Bytes> ConvertSoundBank(CISOReader& disc);
    Bytes ConvertLcsSoundBanks(CISOReader& disc, CGameInstaller* destination);
    void InstallSoundBank(CGameInstaller& installer);
} // namespace stories::install
