#pragma once
#include "Core/Vector.h"
#include "Scripts/Script.h"

namespace stories
{
    class CWorld;
    class CBuilding
    {
    public:
        void Initialise(std::ostream& log);
        void BindBuildings(const fs::path& root, std::ostream& log);
        bool HasPhysicalBuildings() const
        {
            return !m_Buildings.empty();
        }
        bool ProcessCommand(const scm::tScriptCommand& command, scm::CTheScripts& scripts);
        int SetEmpireModel(CWorld& world, int site, int type, int scale, bool damaged, CVector point, float angle);
        void RemoveEmpireModel(CWorld& world, int site);
        bool ProcessCommand(const scm::tScriptCommand& d, const std::map<u32, int>& states);

    private:
        struct tBuildingVariant
        {
            int state;
            u8* building;
            u8 flags;
        };
        std::map<int, std::vector<tBuildingVariant>> m_Variants;
        std::map<int, int> m_SwapStates;
        std::map<u32, int> m_BuildingModels;
        std::vector<u8*> m_Buildings;
        void SwapBuildings(int group, int state);
        struct tPlacement
        {
            u32 hash;
            int state, entity, model, group;
            CVector axis[4];
        };
        struct tPoint
        {
            int type, subgroup, letter;
            CVector translation;
            float angle;
        };
        struct tEmpireModel
        {
            int model = -1, group = -1;
        };
        std::array<tEmpireModel, 36> m_EmpireModels{};
        std::map<int, tPlacement> m_Exteriors;
        std::vector<tPlacement> m_Swaps;
        std::array<std::vector<tPoint>, 63> m_Groups;
    };
} // namespace stories
