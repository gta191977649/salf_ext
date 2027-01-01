#include "World/PathFind.h"
#include "Core/FileMgr.h"
#include <queue>

namespace stories
{
    void CPathFind::AddNode(CVector position, bool pedestrian, unsigned first, unsigned flags, unsigned width)
    {
        m_Layout.push_back({first, flags, width});
        m_Closed.push_back((flags & 0x20) != 0);
        if (pedestrian)
            m_PedNodes.push_back(position);
        else
            m_Nodes.push_back({position, bool(flags & 0x100), {}});
    }

    void CPathFind::AddEdge(unsigned from, unsigned word, unsigned cost, unsigned anchorAndSignal,
                            unsigned laneFlags)
    {
        const auto& n = m_Layout.at(from);
        const unsigned j = unsigned(m_Edges.size());
        tEdge edge{from, word & 0x3fff, j, 0, 0, 0, bool(word & 0x8000), bool(word & 0x4000), u8(cost)};
        Require(j >= n.first && j < n.first + (n.flags & 15) && edge.to < m_Layout.size() &&
                    (from < FirstPed()) == (edge.to < FirstPed()),
                "Invalid path connection");
        if (from < FirstPed())
        {
            const bool anchor = (anchorAndSignal & 0x3fff) == from;
            edge.lanes = (laneFlags >> (anchor ? 3 : 0)) & 7;
            edge.opposite = (laneFlags >> (anchor ? 0 : 3)) & 7;
            if (anchor == bool(laneFlags & 0x40))
                edge.signal = anchorAndSignal >> 14;
            if (edge.lanes)
                m_Nodes[from].links.emplace_back(edge.to, std::max(1u, cost));
        }
        m_Edges.push_back(edge);
    }

    void CPathFind::Initialise(const fs::path& paths, std::ostream& log)
    {
        Require(m_Layout.empty(), "Paths already loaded");
        ++m_nGeneration;
        if (fs::is_regular_file(paths / fs::path(tTrafficData::FileName).filename()))
        {
            m_Data = tTrafficData::Read(paths / fs::path(tTrafficData::FileName).filename());
            const auto& data = *m_Data;
            for (const auto& n : data.nodes)
                AddNode({n.x / 8.f, n.y / 8.f, float(n.z < 0 ? n.z - 100 : n.z)},
                        n.first >= data.laneIndices.size(), n.first, n.flags, n.width);
            for (unsigned id = 0; id < data.nodes.size(); ++id)
            {
                const auto& n = data.nodes[id];
                for (unsigned j = n.first; j < n.first + (n.flags & 15); ++j)
                {
                    const auto lane = id < FirstPed() ? data.lanes[data.laneIndices[j]] : tTrafficData::tLane{};
                    AddEdge(id, data.connections[j], data.weights[j], lane.anchorAndSignal, lane.flags);
                }
            }
            log << "PATHS nodes=" << m_Nodes.size() << " edges=" << data.laneIndices.size()
                << " pedestrians=" << m_PedNodes.size() << " pedEdges=" << m_Edges.size() - data.laneIndices.size()
                << " source=data/paths/traffic.dat version=1\n";
            return;
        }
        unsigned expected = 0;
        auto read = [&](const char* file, bool ped)
        {
            std::ifstream input(paths / file);
            unsigned id, first, count, width, group, flags, behavior, spawn;
            CVector p;
            while (input >> id)
            {
                Require(input >> p.x >> p.y >> p.z >> first >> count >> width >> group >> flags >> behavior >>
                                spawn &&
                            count == (flags & 15) && first == expected && id == m_Layout.size() && id < 16384 &&
                            flags <= 255 && behavior <= 255 && width <= 255 && spawn <= 255,
                        "Invalid path node");
                AddNode(p, ped, first, flags | (behavior << 8) | (spawn << 16), width);
                expected += count;
            }
            Require(input.eof(), "Incomplete path data");
        };
        read("roads.dat", false);
        read("ped.dat", true);
        Require(FirstPed() && !m_PedNodes.empty(), "Missing path nodes");
        std::ifstream lanes(paths / "lanes.bin", std::ios::binary | std::ios::ate);
        const auto bytes = std::streamoff(lanes.tellg());
        Require(bytes > 0 && bytes <= 65536 * int(sizeof(tCarLink)) && bytes % sizeof(tCarLink) == 0,
                "Invalid LCS car link table");
        m_CarLinks.resize(bytes / sizeof(tCarLink));
        Require(bool(lanes.seekg(0).read(reinterpret_cast<char*>(m_CarLinks.data()), bytes)), "Missing LCS car links");
        std::vector<u8> directions(m_CarLinks.size());
        std::vector<uint16_t> endpoints(m_CarLinks.size());
        std::ifstream edges(paths / "edges.tsv");
        unsigned from, to, flags, cost;
        int index;
        while (edges >> from)
        {
            Require(edges >> to >> flags >> cost >> index && flags < 4 && to < 16384 && cost < 256 &&
                        ((from < FirstPed()) == (index >= 0)),
                    "Invalid path link");
            if (index < 0)
            {
                AddEdge(from, to | (flags << 14), cost, 0, 0);
                continue;
            }
            Require(unsigned(index) < m_CarLinks.size() && from != to && m_CarIndices.size() == m_Edges.size(),
                    "Invalid LCS car link index");
            const auto& lane = m_CarLinks[index];
            const unsigned direction = lane.anchor == from ? 1 : 2;
            Require((lane.anchor == from || lane.anchor == to) && !(directions[index] & direction) &&
                        (lane.dx || lane.dy), "Invalid LCS navigation anchor");
            const auto other = lane.anchor == from ? to : from;
            Require(!directions[index] || endpoints[index] == other, "Mismatched LCS navigation pair");
            endpoints[index] = uint16_t(other);
            directions[index] |= u8(direction);
            m_CarIndices.push_back(uint16_t(index));
            AddEdge(from, to | (flags << 14), cost, lane.anchor | ((lane.lights & 3u) << 14), lane.lanes);
        }
        Require(std::ranges::all_of(directions, [](unsigned mask) { return mask == 3; }),
                "Incomplete LCS navigation pair");
        Require(edges.eof() && m_Edges.size() == expected, "Incomplete path links");
        // Older installations have the graph but no civilian model groups.
        if (std::ifstream groups(paths / "pedgrp.dat"); groups)
        {
            m_PedGroups.resize(37);
            for (auto& group : m_PedGroups)
                for (auto& slot : group)
                    Require(groups >> slot && slot > 0 && slot < 130, "Invalid LCS pedestrian group");
            groups >> std::ws;
            Require(groups.eof(), "Unexpected LCS pedestrian groups");
        }
        log << "PATHS nodes=" << FirstPed() << " pedestrians=" << m_PedNodes.size() << " edges=" << m_Edges.size()
            << "\n";
    }

    std::span<const CPathFind::tEdge> CPathFind::Edges(unsigned id) const
    {
        const auto& n = m_Layout.at(id);
        return std::span<const tEdge>(m_Edges).subspan(n.first, n.flags & 15);
    }

    CVector CPathFind::Position(unsigned id) const
    {
        return id < FirstPed() ? m_Nodes.at(id).pos : m_PedNodes.at(id - FirstPed());
    }

    void CPathFind::SetBridgeState(int state)
    {
        Require(state >= 0 && state <= 2, "Invalid bridge state");
        // LCS CBridge::ForceBridgeState controls the lift span's traffic links
        // independently from road closures requested by the script.
        if (m_BridgeNodes.empty())
        {
            for (unsigned i = 0; i < FirstPed(); ++i)
            {
                const auto p = Position(i);
                if (!Water(i) && p.x >= -330 && p.x <= -230 && p.y >= -700 && p.y <= -588)
                    m_BridgeNodes.insert(i);
            }
        }
        if (state != m_nBridgeState)
            m_nBridgeTime = m_nBridgeState == 1 ? 80000 : 0;
        m_nBridgeState = state;
        UpdateBridge(0);
    }
    void CPathFind::UpdateBridge(unsigned elapsed)
    {
        if (m_nBridgeState < 0)
            return;
        m_nBridgeTime = (m_nBridgeTime + elapsed) % 0x20000;
        const bool lights =
            m_nBridgeState == 0 || (m_nBridgeState == 2 && (m_nBridgeTime < 20000 || m_nBridgeTime >= 80000));
        if (lights != m_bBridgeLights)
        {
            m_bBridgeLights = lights;
            ++m_nGeneration;
        }
    }

    unsigned CPathFind::SwitchRoads(CVector a, CVector b, bool ped, bool disabled, bool betweenLevels, float width)
    {
        const CVector axis = b - a;
        const float length = std::hypot(axis.x, axis.y);
        Require(!width || length > 0, "Degenerate LCS road area");
        const auto inside = [](float v, float lo, float hi)
        { return v >= std::min(lo, hi) && v <= std::max(lo, hi); };
        std::vector<unsigned> pending;
        for (unsigned i = ped ? FirstPed() : 0; i < (ped ? m_Layout.size() : FirstPed()); ++i)
        {
            const auto p = Position(i);
            if (!inside(p.z, a.z, b.z))
                continue;
            if (width)
            {
                const auto d = p - a;
                const float along = (d.x * axis.x + d.y * axis.y) / length;
                const float across = (d.y * axis.x - d.x * axis.y) / length;
                if (!inside(along, 0, length) || !inside(across, 0, width))
                    continue;
            }
            else if (!inside(p.x, a.x, b.x) || !inside(p.y, a.y, b.y))
                continue;
            pending.push_back(i);
        }
        unsigned changed = 0;
        // The original graph propagates each change along links up to a junction.
        while (!pending.empty())
        {
            const auto id = pending.back();
            pending.pop_back();
            if (betweenLevels)
            {
                if (m_Layout[id].flags & 0x40)
                    continue;
                m_Layout[id].flags |= 0x40;
            }
            else
            {
                if (bool(m_Closed[id]) == disabled)
                    continue;
                m_Closed[id] = disabled;
            }
            ++changed;
            if (Edges(id).size() < 3)
                for (const auto& edge : Edges(id))
                    if (Edges(edge.to).size() < 3)
                        pending.push_back(edge.to);
        }
        if (changed)
            ++m_nGeneration;
        return changed;
    }

    unsigned CPathFind::Nearest(CVector p, bool pedestrian, bool water, bool allowClosed) const
    {
        // SLUS 0x43B98C passes 100.0 to the road search (0x266E80).
        // A car in an off-road lot must join the lane graph before
        // heading for its destination, even when the nearest node is distant.
        float distance = 100.f;
        unsigned best = Invalid;
        const unsigned end = pedestrian ? unsigned(m_Closed.size()) : FirstPed();
        for (unsigned id = pedestrian ? FirstPed() : 0; id < end; ++id)
        {
            if (Water(id) != water || (!allowClosed && Closed(id)))
                continue;
            auto delta = Position(id) - p;
            delta.z *= 2.f;
            if (float d = delta.GetLength(); d < distance)
            {
                best = id;
                distance = d;
            }
        }
        return best;
    }

    CVector CPathFind::FindWaterNode(CVector point) const
    {
        // SLUS-21590 268880 searches the 80 m grid twice, preferring
        // a local match before widening the search. Water ignores closures.
        auto cell = [](float coord, float origin) { return std::clamp(int(coord * .0125f + origin), 0, 49); };
        for (const float range : {100.f, 800.f})
        {
            unsigned best = Invalid;
            float distance = range * range;
            const int left = cell(point.x - range, 30.f), right = cell(point.x + range, 30.f);
            const int bottom = cell(point.y - range, 25.f), top = cell(point.y + range, 25.f);
            for (unsigned i = 0; i < m_Nodes.size(); ++i)
            {
                if (!m_Nodes[i].water || (m_Layout[i].flags & 0x240))
                    continue;
                const auto pos = Position(i);
                const int x = cell(pos.x, 30.f), y = cell(pos.y, 25.f);
                if (x < left || x > right || y < bottom || y > top)
                    continue;
                const auto d = pos - point;
                const float score = std::abs(d.x) + std::abs(d.y) + 3.f * std::abs(d.z);
                if (score < distance)
                {
                    best = i;
                    distance = score;
                }
            }
            if (best == Invalid)
                continue;
            // 26B200 uses the first stored connection, even against traffic.
            auto p = Position(best);
            const auto width = m_Layout[best].width;
            if (width && !Edges(best).empty())
            {
                auto d = Position(Edges(best).front().to) - p;
                const float length = std::hypot(d.x, d.y);
                if (length > 0.f)
                {
                    const float offset = (width / 16.f + 2.5f) * (d.x < 0.f ? -1.f : 1.f);
                    p = p + CVector{-d.y, d.x, 0.f} * (offset / length);
                }
            }
            return p;
        }
        return {};
    }

    CVector CPathFind::FindPedNode(CVector point, unsigned rank, bool openLandOnly) const
    {
        Require(rank < m_PedNodes.size(), "pedestrian path node unavailable");
        std::vector<std::pair<float, unsigned>> candidates;
        candidates.reserve(m_PedNodes.size());
        for (unsigned i = 0; i < m_PedNodes.size(); ++i)
        {
            if (openLandOnly && (Closed(FirstPed() + i) || Water(FirstPed() + i)))
                continue;
            const auto d = m_PedNodes[i] - point;
            const float distance = std::abs(d.x) + std::abs(d.y) + 3.f * std::abs(d.z);
            if (!openLandOnly || distance < 800.f)
                candidates.emplace_back(distance, i);
        }
        Require(rank < candidates.size(), "No eligible pedestrian path node in range");
        std::nth_element(candidates.begin(), candidates.begin() + rank, candidates.end());
        return m_PedNodes[candidates[rank].second];
    }

    CPathFind::tRoad CPathFind::FindRoad(CVector point, unsigned rank, float minLength, float maxDistance) const
    {
        // Script queries rank junctions by planar Manhattan distance, with
        // extra weight on height so stacked roads remain distinct.
        std::vector<std::pair<float, tRoad>> candidates;
        for (const auto& node : m_Nodes)
        {
            if (node.water)
                continue;
            auto diff = node.pos - point;
            float d = std::abs(diff.x) + std::abs(diff.y) + 3.f * std::abs(diff.z);
            if (d >= maxDistance)
                continue;
            for (auto [next, weight] : node.links)
            {
                const auto& end = m_Nodes[next];
                auto delta = end.pos - node.pos;
                if (end.water || delta.GetLength() <= minLength)
                    continue;
                candidates.emplace_back(d, tRoad{node.pos, end.pos, delta.Heading()});
                break;
            }
        }
        if (rank >= candidates.size())
            return {};
        std::stable_sort(candidates.begin(), candidates.end(), [](auto& a, auto& b) { return a.first < b.first; });
        return candidates[rank].second;
    }

    unsigned CPathFind::Closest(CVector point, bool useClosedRoads) const
    {
        auto node = Nearest(point, false, false, useClosedRoads);
        return node == Invalid ? FirstPed() : node;
    }

    bool CPathFind::IsStraightRoute(CVector start, CVector destination, const std::vector<CVector>& nodes)
    {
        // Road nodes describe the centreline. Keep the scripted lane if
        // every link advances along it, within one lane and on the same level.
        const auto axis = destination - start;
        const float length = std::hypot(axis.x, axis.y);
        if (length < .01f)
            return false;
        float previous = 0.f;
        for (const auto& node : nodes)
        {
            const auto offset = node - start;
            const float along = (offset.x * axis.x + offset.y * axis.y) / length;
            const float lateral = (offset.x * axis.y - offset.y * axis.x) / length;
            if (along <= previous || along >= length || std::abs(lateral) > 3.5f ||
                std::abs(offset.z - axis.z * along / length) > 4.f)
                return false;
            previous = along;
        }
        return true;
    }

    std::vector<CVector> CPathFind::FindRoute(CVector start, CVector destination, bool useClosedRoads) const
    {
        const unsigned count = m_Nodes.size(), from = Closest(start, useClosedRoads),
                       to = Closest(destination, useClosedRoads);
        if (from == count || to == count || from == to)
            return {};
        using tStep = std::pair<unsigned, unsigned>;
        std::priority_queue<tStep, std::vector<tStep>, std::greater<tStep>> open;
        std::vector<unsigned> cost(count, UINT32_MAX), prev(count, count);
        cost[from] = 0;
        open.emplace(0, from);
        while (!open.empty())
        {
            auto [total, id] = open.top();
            open.pop();
            if (id == to)
                break;
            if (total != cost[id])
                continue;
            for (auto [next, weight] : m_Nodes[id].links)
            {
                if (cost[next] <= total + weight || m_Nodes[next].water ||
                    (!useClosedRoads && !Closed(id) && Closed(next)))
                    continue;
                prev[next] = id;
                cost[next] = total + weight;
                open.emplace(cost[next], next);
            }
        }
        if (prev[to] == count)
            return {};
        // Closest() snaps to a node, but a car can already be partway
        // along its first link. Likewise the destination can precede the
        // final node. Trim only on that link, never across a junction.
        constexpr float radius = 8.f;
        const auto onLink = [](CVector point, CVector node, CVector neighbour)
        {
            const auto edge = neighbour - node;
            const auto offset = point - node;
            const float lengthSq = edge.x * edge.x + edge.y * edge.y;
            const float along = offset.x * edge.x + offset.y * edge.y;
            return along > 0.f && along < lengthSq && (offset - edge * (along / lengthSq)).GetLength() <= radius;
        };
        std::vector<CVector> path;
        unsigned next = count;
        for (unsigned i = to; i != count; next = i, i = prev[i])
        {
            auto point = m_Nodes[i].pos;
            if ((i == from && onLink(start, point, m_Nodes[next].pos)) ||
                (i == to && onLink(destination, point, m_Nodes[prev[i]].pos)))
                continue;
            if ((point - start).GetLength() <= radius || (point - destination).GetLength() <= radius)
                continue;
            path.push_back(point);
        }
        std::reverse(path.begin(), path.end());
        return path;
    }
} // namespace stories
