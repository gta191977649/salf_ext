#pragma once
#include "Core/Vector.h"
#include "World/TrafficData.h"
#include <span>

namespace stories
{
    class CPathFind
    {
    public:
        struct tRoad
        {
            CVector first, second;
            float heading = 0.f;
        };
        static constexpr unsigned FirstPed = 3079, Invalid = UINT32_MAX;
        struct tEdge
        {
            unsigned from, to, index, lanes, opposite, signal;
            bool crossing, pedestrianSignal;
        };
        const tTrafficData& Data() const
        {
            return *m_Data;
        }
        std::span<const tEdge> Edges(unsigned node) const;
        const tEdge& Edge(unsigned index) const
        {
            return m_Edges.at(index);
        }
        CVector Position(unsigned id) const;
        bool Closed(unsigned id) const
        {
            return m_Closed.at(id);
        }
        bool Water(unsigned id) const
        {
            return (m_Data->nodes.at(id).flags & 0x100) != 0;
        }
        unsigned Generation() const
        {
            return m_nGeneration;
        }
        void SwitchRoads(CVector a, CVector b, bool pedestrians, bool off);
        unsigned Nearest(CVector p, bool pedestrian, bool water, bool allowClosed) const;
        void Initialise(std::ostream& log);
        CVector FindWaterNode(CVector point) const;
        CVector FindPedNode(CVector point, unsigned rank) const;
        tRoad FindRoad(CVector point, unsigned rank, float minLength, float maxDistance) const;
        std::vector<CVector> FindRoute(CVector start, CVector destination, bool useClosedRoads = false) const;
        static bool IsStraightRoute(CVector start, CVector destination, const std::vector<CVector>& nodes);

    private:
        struct tPathNode
        {
            CVector pos;
            bool water = false;
            std::vector<std::pair<unsigned, unsigned>> links;
        };
        std::unique_ptr<tTrafficData> m_Data;
        std::vector<tEdge> m_Edges;
        std::vector<u8> m_Closed;
        unsigned m_nGeneration = 0;
        std::vector<tPathNode> m_Nodes;
        std::vector<CVector> m_PedNodes;
        unsigned Closest(CVector point, bool useClosedRoads) const;
    };
} // namespace stories
