#pragma once
#include <string>
#include <cstdint>
namespace vcs
{
    class CPlayerPed
    {
    public:
        int m_nPlayer = -1, m_nActor = -1;
        unsigned m_nOutfitChanges = 0;
        std::uint16_t m_nUnlockedCostumes = 0;
        std::string m_Outfit = "PLR";
        bool m_bSpawned = false;
    };
} // namespace vcs
