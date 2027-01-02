#pragma once
#include "Scripts/Script.h"
#include "Entities/ElementStore.h"
#include "Entities/Boat.h"
#include "Streaming/ModelStore.h"
namespace stories
{
    class CAERadioTrackManager;
    class CModelInfo
    {
        std::unique_ptr<lcs::CModelStore> m_pStore;
        std::map<int, std::array<u8, 34>> m_OriginalPaint;
        void LoadLibertyPaint(std::ostream& log);

    public:
        explicit CModelInfo(eStory game) : m_Elements(game) {}
        CElementStore m_Elements;
        int VehicleSource(int handle, int native) const;
        int WeaponSource(int actor, int type, int slot = -1) const;
        int RecordWeapon(int actor, int type, int source);
        void LoadWeapons();
        int WeaponVisual(int source) const;
        int m_nMobilePhoneModel = -1;
        void RefreshWeapon(int actor, int source) const;
        std::map<std::string, int> m_SpecialCharacters;
        bool IsTwoSidedPed(int id) const
        {
            return m_TwoSidedPeds.contains(id);
        }
        std::set<int> m_TwoSidedPeds;
        void MountArchive(std::ostream& log);
        const lcs::CModelStore& Store() const;

        struct tWeaponData
        {
            int fire, interval, reload, clip, damage, model, slot;
            float range;
            int secondModel{-1}, flags{};
            bool operator==(const tWeaponData&) const = default;
        };
        struct tVehicleData
        {
            std::string name;
            int chassis, wheel, frequency, vehicleClass;
            float front, rear;
            tHandlingData handling;
        };
        std::map<int, tWeaponData> m_SourceWeapons;
        std::map<int, int> m_VehicleSources;
        std::map<int, tVehicleData> m_Vehicles;
        void ApplyHandling(int handle, int source = -1);
        void UpdateVehicles(CAERadioTrackManager* radio = nullptr);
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
        bool IsStoryPed(int model) const;
        int GetPickupModel(int source) const;
        int GetPickupVisual(int source, int native) const;

    private:
        std::set<int> m_PedModels;
        struct tPickupModel
        {
            int native, visual;
        };
        std::map<int, tPickupModel> m_PickupEffects;
        struct tHandlingBinding
        {
            int handle;
            u8* original;
            u8* applied;
            float mass, turn;
            std::unique_ptr<CBoat> boat{};
            std::array<u32, 6> previous{}, installed{};
            unsigned count{}, specialOffset{};
            void* originalSpecial{};
            std::array<u32, 22> special{};
            void RestoreDynamics(u8* vehicle);
            void BindDynamics(u8* vehicle, const tHandlingData& h, bool water, int type, int subtype);
        };
        std::map<int, tHandlingBinding> m_Bindings;
        std::vector<u8> m_PoolFlags;
        std::map<int, tVehicleData> m_SourceVehicles;
        std::map<std::pair<int, int>, std::vector<u32>> m_Handling;
    };
} // namespace stories
