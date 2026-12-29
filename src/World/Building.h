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
        int SetEmpireModel(CWorld& world, int site, int type, int scale, bool damaged, CVector point, float angle);
        void RemoveEmpireModel(CWorld& world, int site);
        bool ProcessCommand(const scm::tScriptCommand& d, const std::map<u32, int>& states);

    private:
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
