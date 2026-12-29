#include "World/PathFind.h"
#include "Core/FileMgr.h"
#include <queue>

namespace stories
{
    void CPathFind::Initialise(std::ostream& log)
    {
        m_Data = tTrafficData::Read(fs::path(rootDir) / tTrafficData::FileName);
        m_Nodes.assign(FirstPed, {});
        m_Edges.clear();
        m_Edges.reserve(m_Data->connections.size());
        m_PedNodes.clear();
        m_Closed.clear();
        ++m_nGeneration;
        for (unsigned id = 0; id < m_Data->nodes.size(); ++id)
        {
            const auto& n = m_Data->nodes[id];
            const CVector pos{n.x / 8.f, n.y / 8.f, float(n.z < 0 ? n.z - 100 : n.z)};
            m_Closed.push_back((n.flags & 0x20) != 0);
            if (id < FirstPed)
            {
                m_Nodes[id].pos = pos;
                m_Nodes[id].water = Water(id);
            }
            else
                m_PedNodes.push_back(pos);
            for (unsigned j = n.first; j < n.first + (n.flags & 15); ++j)
            {
                const unsigned word = m_Data->connections[j];
                tEdge edge{id, word & 0x3fff, j, 0, 0, 0, bool(word & 0x8000), bool(word & 0x4000)};
                if (id < FirstPed)
                {
                    const auto& lane = m_Data->lanes[m_Data->laneIndices[j]];
                    const bool anchor = (lane.anchorAndSignal & 0x3fff) == id;
                    edge.lanes = (lane.flags >> (anchor ? 3 : 0)) & 7;
                    edge.opposite = (lane.flags >> (anchor ? 0 : 3)) & 7;
                    if (anchor == bool(lane.flags & 0x40))
                        edge.signal = lane.anchorAndSignal >> 14;
                    if (edge.lanes)
                        m_Nodes[id].links.emplace_back(edge.to, std::max(1u, unsigned(m_Data->weights[j])));
                }
                m_Edges.push_back(edge);
            }
        }
        log << "PATHS nodes=" << m_Nodes.size() << " edges=" << m_Data->laneIndices.size()
            << " pedestrians=" << m_PedNodes.size() << " pedEdges=" << m_Edges.size() - m_Data->laneIndices.size()
            << " source=data/paths/traffic.dat version=1\n";
    }

    std::span<const CPathFind::tEdge> CPathFind::Edges(unsigned id) const
    {
        const auto& n = m_Data->nodes.at(id);
        return std::span<const tEdge>(m_Edges).subspan(n.first, n.flags & 15);
    }

    CVector CPathFind::Position(unsigned id) const
    {
        return id < FirstPed ? m_Nodes.at(id).pos : m_PedNodes.at(id - FirstPed);
    }

    void CPathFind::SwitchRoads(CVector a, CVector b, bool pedestrians, bool off)
    {
        // SLUS 26A388 / 26A530 select by inclusive bounds. 26AB80 then
        // follows the original adjacency, even against traffic and outside the box.
        const unsigned end = pedestrians ? unsigned(m_Closed.size()) : FirstPed;
        std::vector<unsigned> stack;
        auto inside = [](float n, float x, float y) { return n >= std::min(x, y) && n <= std::max(x, y); };
        for (unsigned id = pedestrians ? FirstPed : 0; id < end; ++id)
        {
            const auto p = Position(id);
            if (Closed(id) != off && inside(p.x, a.x, b.x) && inside(p.y, a.y, b.y) && inside(p.z, a.z, b.z))
                stack.push_back(id);
        }
        if (!stack.empty())
            ++m_nGeneration;
        while (!stack.empty())
        {
            const auto id = stack.back();
            stack.pop_back();
            if (Closed(id) == off)
                continue;
            m_Closed[id] = off;
            if (Edges(id).size() < 3)
                for (auto& edge : Edges(id))
                    if (Closed(edge.to) != off && Edges(edge.to).size() < 3)
                        stack.push_back(edge.to);
        }
    }

    unsigned CPathFind::Nearest(CVector p, bool pedestrian, bool water, bool allowClosed) const
    {
        // SLUS 0x43B98C passes 100.0 to the road search (0x266E80).
        // A car in an off-road lot must join the lane graph before
        // heading for its destination, even when the nearest node is distant.
        float distance = 100.f;
        unsigned best = Invalid;
        const unsigned end = pedestrian ? unsigned(m_Closed.size()) : FirstPed;
        for (unsigned id = pedestrian ? FirstPed : 0; id < end; ++id)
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
        auto cell = [](float coord, float origin)
        {
            return std::clamp(int(coord * .0125f + origin), 0, 49);
        };
        for (const float range : {100.f, 800.f})
        {
            unsigned best = Invalid;
            float distance = range * range;
            const int left = cell(point.x - range, 30.f), right = cell(point.x + range, 30.f);
            const int bottom = cell(point.y - range, 25.f), top = cell(point.y + range, 25.f);
            for (unsigned i = 0; i < m_Nodes.size(); ++i)
            {
                if (!m_Nodes[i].water || (m_Data->nodes[i].flags & 0x240))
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
            const auto width = m_Data->nodes[best].width;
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

    CVector CPathFind::FindPedNode(CVector point, unsigned rank) const
    {
        Require(rank < m_PedNodes.size(), "pedestrian path node unavailable");
        std::vector<std::pair<float, unsigned>> candidates;
        candidates.reserve(m_PedNodes.size());
        for (unsigned i = 0; i < m_PedNodes.size(); ++i)
        {
            const auto d = m_PedNodes[i] - point;
            candidates.emplace_back(std::abs(d.x) + std::abs(d.y) + 3.f * std::abs(d.z), i);
        }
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
        return node == Invalid ? FirstPed : node;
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
