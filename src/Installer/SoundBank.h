#pragma once
#include "Installer/IsoReader.h"

namespace stories::install
{
    class CGameInstaller;
    inline constexpr char EffectsBank[] = "audio/sfx/VCS";
    inline constexpr char VehicleAudio[] = "data/vcs/vehaudio.dat";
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
