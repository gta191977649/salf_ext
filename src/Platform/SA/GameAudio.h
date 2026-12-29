#pragma once
#include "Core/General.h"
namespace stories::sa::addr
{
    inline constexpr unsigned PedWeaponAudio = 0x394, WeaponFireEvent = 145;
    inline constexpr std::uintptr_t PedWeaponAudioEvent = 0x4E69F0;
} // namespace stories::sa::addr

namespace stories
{
    class CModelInfo;
    class CGameAudio
    {
    public:
        static void Install();
        static void Open(const CModelInfo& models, std::ostream& log);
        static void Close(const CModelInfo& models);
    };
} // namespace stories
