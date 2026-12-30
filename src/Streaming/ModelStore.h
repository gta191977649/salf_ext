#pragma once
#include "Core/GameResources.h"
#include "Core/General.h"
#include <string_view>

namespace stories::lcs
{
    class CModelStore
    {
    public:
        struct tAsset
        {
            int slot = -1, texture = -1;
            Bytes dff, txd;
        };

        explicit CModelStore(const CGameResources& resources);
        int GetObjectModel(int slot) const;
        int GetVehicleModel(int slot) const;
        const std::map<int, int>& VehicleModels() const
        {
            return m_Vehicles;
        }
        struct tVehicleConfig
        {
            int type, handling, vehicleClass, frequency;
            std::string name;
        };
        std::map<int, tVehicleConfig> m_Configs;
        bool IsTaxi(int hostModel) const;
        int FindModel(std::string_view name) const;
        tAsset Read(int slot) const;
        tAsset ReadCastModel(const std::string& name) const;

    private:
        fs::path m_Archive;
        std::map<std::string, std::pair<u32, u32>> m_Members;
        std::map<u32, int> m_Keys;
        std::map<std::string, std::pair<int, int>> m_Extras;
        std::map<int, int> m_Textures, m_ObjectModels;
        std::map<int, int> m_Vehicles;
        std::set<int> m_Taxis;
        Bytes ReadMember(const std::string& member, u32 type) const;
    };
} // namespace stories::lcs
