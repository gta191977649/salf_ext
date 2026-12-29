#pragma once
#include "Scripts/Script.h"
#include "Streaming/ModelStore.h"
namespace stories
{
    class CModelInfo
    {
        std::unique_ptr<lcs::CModelStore> m_pStore;

    public:
        std::map<std::string, int> m_SpecialCharacters;
        bool IsTwoSidedPed(int id) const
        {
            return m_TwoSidedPeds.contains(id);
        }
        std::set<int> m_TwoSidedPeds;
        void MountArchive(const fs::path& root);
        const lcs::CModelStore& Store() const;

        struct tWeaponData
        {
            int fire, interval, reload, clip, damage, model, slot;
            float range;
        };
        struct tHandlingData
        {
            float mass, turn, acceleration, inertia, maxSpeed, flatSpeed, reverse;
            float brake, brakeBias, steer, loss, bias, traction, collision;
            int drive, engine, gears;
            std::array<float, 18> ratios;
        };
        struct tVehicleData
        {
            std::string name;
            int chassis, wheel, frequency, vehicleClass;
            float front, rear;
            tHandlingData handling;
        };
        std::map<int, tWeaponData> m_Weapons;
        std::map<int, tVehicleData> m_Vehicles;
        void ApplyHandling(int handle);
        void UpdateVehicles();
        void LoadConfig(std::ostream& log);
        std::map<int, int> m_Models;
        std::map<u32, int> m_Keys;
        std::map<std::pair<int, int>, std::array<u32, 4>> m_Colours, m_CarColours;
        std::map<u32*, u32> m_CustomColours;
        ~CModelInfo();
        int CarColour(u32 rgb);
        int FindModel(const std::string& name) const;
        int m_nSaveModel = 0;
        void Initialise(scm::CTheScripts& r);
        int GetModelId(int vcs) const;
        int GetPickupModel(int vcs) const;

    private:
        struct tHandlingBinding
        {
            int handle;
            u8* original;
            u8* applied;
            float mass, turn;
        };
        std::map<int, tHandlingBinding> m_Bindings;
        std::vector<u8> m_PoolFlags;
        std::map<int, std::vector<u32>> m_Handling;
        std::map<u8*, std::pair<u32, u32>> m_WeaponChanges;
    };
} // namespace stories
