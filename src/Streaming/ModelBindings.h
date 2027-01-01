#pragma once
#include "Core/ResourceManifest.h"
#include <bitset>
namespace stories
{
    struct tBuildingSampler
    {
        int k;
        unsigned maximum, clamp;
        unsigned sectorMask{};
    };

    class CModelBindings
    {
    public:
        // SALF reserves 31815..31999 for its own definitions on the supported build.
        static constexpr int ExtendedStart = 20000, ReservedStart = 31815;
        bool m_bExtended = false;
        void Load(const CResourceManifest& manifest);
        std::string Member(const std::string& key) const;
        bool IsBuilding(std::string_view name) const;
        bool IsAdditiveBuilding(std::string_view name) const;
        int PlacementSource(int model) const;
        int LegacySlot(int model) const;
        std::map<int, int> m_Models, m_WeaponModels;
        std::map<int, std::string> m_WeaponIcons;
        std::map<std::string, std::vector<tBuildingSampler>, std::less<>> m_BuildingSamplers;
        std::vector<std::bitset<40 * 46>> m_SectorVisibility;
        // Stories source -> (independent stream slot, original SA donor).
        std::map<int, std::pair<int, int>> m_VehicleSlots;
        int VehicleRole(int model) const;

    private:
        std::map<int, int> m_VehicleRoles;
        std::map<int, int> m_LegacySlots;
        std::vector<std::pair<int, int>> m_PlacementSources;
        std::map<std::string, std::string> m_Aliases;
        std::set<std::string, std::less<>> m_Buildings, m_AdditiveBuildings;
    };
} // namespace stories
