#pragma once
#include "Core/Vector.h"

namespace vcs
{
    class CPathFind
    {
    public:
        struct tRoad
        {
            CVector first, second;
            float heading = 0.f;
        };
        void Initialise(std::ostream& log);
        CVector FindPedNode(CVector point, unsigned rank) const;
        tRoad FindRoad(CVector point, unsigned rank, float minLength, float maxDistance) const;
        std::vector<CVector> FindRoute(CVector start, CVector destination) const;
        static bool IsStraightRoute(CVector start, CVector destination, const std::vector<CVector>& nodes);

    private:
        struct tPathNode
        {
            CVector pos;
            bool water = false;
            std::vector<std::pair<unsigned, unsigned>> links;
        };
        std::vector<tPathNode> m_Nodes;
        std::vector<CVector> m_PedNodes;
        unsigned Closest(CVector point) const;
    };
} // namespace vcs
