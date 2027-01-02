#pragma once
#include "Entities/Stats.h"
#include <string>
#include <cstdint>
#include <optional>
namespace stories
{
    struct tDrivingStats
    {
        float distance{}, height{};
        int flips{}, rotation{}, jumpType{};
        uint32_t uniqueJumps{}, taxiPassengers{}, taxiEarnings{};
        bool operator==(const tDrivingStats&) const = default;
    };

    struct tEmpireStats
    {
        uint32_t attacksWon{}, attacksLost{}, defencesWon{}, defencesLost{};
        uint32_t development{}, repair{};
        bool operator==(const tEmpireStats&) const = default;
    };

    class CPlayerPed
    {
    public:
        int m_nPlayer = -1, m_nActor = -1;
        // SLUS-21590 0x254290, CPad offsets 0xCC and 0xD0.
        float m_fPadParamCC = 1.05f, m_fPadParamD0 = .5f;
        float m_fAttachedPitchUp{}, m_fAttachedPitchDown{};
        std::optional<float> m_fInitialGunnerYaw;
        std::uint16_t m_nAttachedWeaponMode{};
        uint32_t m_nLargestEmpireEarning = 0, m_nEmpireEarnings = 0;
        tDrivingStats m_Driving;
        tEmpireStats m_Empire;
        tActivityStats m_Activities;
        uint32_t m_nHitmenKilled = 0;
        int m_nMaxCarnageSecondsLeft = 0;
        int m_nIndustrialPassed{}, m_nCommercialPassed{}, m_nSuburbanPassed{};
        unsigned m_nOutfitChanges = 0;
        std::uint16_t m_nUnlockedCostumes = 0;
        std::string m_Outfit = "PLR";
        bool m_bSpawned = false;
    };
} // namespace stories
