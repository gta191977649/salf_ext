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
        unsigned FirstPed() const
        {
            return unsigned(m_Nodes.size());
        }
        static constexpr unsigned Invalid = UINT32_MAX;
        struct tEdge
        {
            unsigned from, to, index, lanes, opposite, signal;
            bool crossing, pedestrianSignal;
            u8 cost;
        };
        bool HasTrafficData() const { return bool(m_Data); }
        unsigned NodeCount() const { return unsigned(m_Layout.size()); }
        unsigned Width(unsigned id) const { return m_Layout.at(id).width; }
        // SLUS-21423 CCarPathLink. Positions are in eighths of a metre.
        struct tCarLink
        {
            int16_t x, y;
            uint16_t anchor;
            int8_t dx, dy;
            u8 lanes, lights, width, padding;
        };
        static_assert(sizeof(tCarLink) == 12 && offsetof(tCarLink, lanes) == 8);
        unsigned Flags(unsigned id) const { return m_Layout.at(id).flags; }
        unsigned LaneCount() const { return unsigned(m_Data ? m_Data->lanes.size() : m_CarLinks.size()); }
        unsigned LaneIndex(unsigned edge) const
        {
            return m_Data ? m_Data->laneIndices.at(edge) : m_CarIndices.at(edge);
        }
        const tCarLink& CarLink(unsigned id) const { return m_CarLinks.at(id); }
        std::vector<std::array<int, 16>> m_PedGroups;
        const tTrafficData& Data() const
        {
            Require(bool(m_Data), "Missing traffic bank");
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
            return m_Closed.at(id) || (m_bBridgeLights && m_BridgeNodes.contains(id));
        }
        bool Water(unsigned id) const
        {
            return (m_Layout.at(id).flags & 0x100) != 0;
        }
        unsigned Generation() const
        {
            return m_nGeneration;
        }
        bool BridgeLights() const { return m_bBridgeLights; }
        void SetBridgeState(int state);
        void UpdateBridge(unsigned elapsed);
        unsigned SwitchRoads(CVector a, CVector b, bool pedestrians, bool off, bool betweenLevels = false,
                             float width = 0.f);
        unsigned Nearest(CVector p, bool pedestrian, bool water, bool allowClosed) const;
        void Initialise(const fs::path& paths, std::ostream& log);
        CVector FindWaterNode(CVector point) const;
        CVector FindPedNode(CVector point, unsigned rank, bool openLandOnly = false) const;
        tRoad FindRoad(CVector point, unsigned rank, float minLength, float maxDistance) const;
        std::vector<CVector> FindRoute(CVector start, CVector destination, bool useClosedRoads = false) const;
        static bool IsStraightRoute(CVector start, CVector destination, const std::vector<CVector>& nodes);

    private:
        struct tNodeInfo
        {
            unsigned first, flags, width;
        };
        std::vector<tNodeInfo> m_Layout;
        void AddNode(CVector position, bool pedestrian, unsigned first, unsigned flags, unsigned width);
        void AddEdge(unsigned from, unsigned word, unsigned cost, unsigned anchorAndSignal, unsigned laneFlags);
        struct tPathNode
        {
            CVector pos;
            bool water = false;
            std::vector<std::pair<unsigned, unsigned>> links;
        };
        std::unique_ptr<tTrafficData> m_Data;
        std::vector<tCarLink> m_CarLinks;
        std::vector<uint16_t> m_CarIndices;
        std::vector<tEdge> m_Edges;
        std::vector<u8> m_Closed;
        int m_nBridgeState = -1;
        unsigned m_nBridgeTime = 0;
        bool m_bBridgeLights = false;
        std::set<unsigned> m_BridgeNodes;
        unsigned m_nGeneration = 0;
        std::vector<tPathNode> m_Nodes;
        std::vector<CVector> m_PedNodes;
        unsigned Closest(CVector point, bool useClosedRoads) const;
    };
} // namespace stories
