#pragma once
#include "Core/General.h"
namespace stories::sa::addr
{
    inline constexpr unsigned PedWeaponAudio = 0x394, WeaponFireEvent = 145;
    inline constexpr std::uintptr_t PedWeaponAudioEvent = 0x4E69F0;
    inline constexpr std::uintptr_t SoundManager = 0xB62CB0, AudioHardware = 0xB5F8B8;
    inline constexpr std::uintptr_t SoundInitialise = 0x4EFE50, SoundRequest = 0x4EFB10, SoundForget = 0x4EF850;
    inline constexpr std::uintptr_t BankLoaded = 0x4D88C0;
    inline constexpr std::uintptr_t ReportCollision = 0x506EB0;
} // namespace stories::sa::addr

namespace stories
{
    class CModelInfo;
    class CGameAudio
    {
    public:
        static void Install();
        static void ServiceTimes(int16_t* lengths, int16_t* loops);
        static void Open(const CModelInfo& models, std::ostream& log);
        static void Close(const CModelInfo& models);
        static void ReleaseBanks();
    };
} // namespace stories
