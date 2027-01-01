#pragma once
#include "Core/Vector.h"
#include <set>
#include <string_view>
#include "Scripts/Script.h"

namespace stories
{
    class CWorld;
    class CBuilding
    {
    public:
        void Initialise(std::ostream& log);
        void BindBuildings(std::ostream& log);
        void BindExteriorSwaps(CWorld& world);
        void SetInteriorView(bool inside);
        int FindBuildingModel(std::string_view name) const;
        bool StreamSwaps(CWorld& world, bool request);
        void CommitSwaps(CWorld& world);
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
            int handle;
            u8 flags;
        };
        std::map<int, std::vector<tBuildingVariant>> m_Variants;
        std::map<int, int> m_SwapStates, m_PendingSwaps;
        std::set<int> m_StreamingModels;
        std::map<u32, int> m_BuildingModels;
        std::vector<int> m_Buildings;
        std::vector<int> m_CulledFacades;
        void SwapBuildings(int group, int state);
        struct tPlacement
        {
            u32 hash;
            int state, entity, model, group;
            CVector axis[4];
            int original = -1;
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
