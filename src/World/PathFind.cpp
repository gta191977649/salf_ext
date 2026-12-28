#include "World/PathFind.h"
#include "Core/FileMgr.h"
#include <queue>

namespace vcs
{
    void CPathFind::Initialise(std::ostream& log)
    {
        std::ifstream in(fs::path(rootDir) / "data/paths/roads.dat");
        unsigned count = 0;
        m_Nodes.clear();
        m_Nodes.resize(3079);
        for (unsigned i = 0; i < m_Nodes.size(); ++i)
        {
            int x, y, z;
            unsigned index, flags;
            Require((in >> index >> x >> y >> z >> flags) && index == i, "invalid VCS road node");
            auto& node = m_Nodes[i];
            node.pos = {x / 8.f, y / 8.f, float(z)};
            node.water = (flags & 0x100) != 0;
            for (unsigned j = 0; j < (flags & 15); ++j)
            {
                unsigned target, cost, lanes;
                Require((in >> target >> cost >> lanes) && target < m_Nodes.size() && lanes < 8 && cost <= 255,
                        "invalid VCS road connection");
                if (lanes && !node.water)
                    node.links.emplace_back(target, std::max(1u, cost));
                ++count;
            }
        }
        Require(count == 6354, "incomplete VCS road graph");
        m_PedNodes.clear();
        std::ifstream pedestrians(fs::path(rootDir) / "data/paths/ped.dat");
        if (pedestrians)
        {
            for (unsigned i = 3079; i < 8387; ++i)
            {
                unsigned id, flags;
                int x, y, z;
                Require((pedestrians >> id >> x >> y >> z >> flags) && id == i && !(flags & 0x100),
                        "invalid pedestrian path node");
                m_PedNodes.push_back({x / 8.f, y / 8.f, float(z)});
            }
        }
        log << "PATHS nodes=" << m_Nodes.size() << " edges=" << count << " pedestrians=" << m_PedNodes.size() << "\n";
    }

    CVector CPathFind::FindPedNode(CVector point, unsigned rank) const
    {
        Require(rank < m_PedNodes.size(), "pedestrian path node unavailable, check data/paths/ped.dat");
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
        std::stable_sort(candidates.begin(), candidates.end(),
                         [](auto& a, auto& b) { return a.first < b.first; });
        return candidates[rank].second;
    }

    unsigned CPathFind::Closest(CVector point) const
    {
        unsigned best = m_Nodes.size();
        float distance = 55.f;
        for (unsigned i = 0; i < m_Nodes.size(); ++i)
        {
            const auto& node = m_Nodes[i];
            if (node.water)
                continue;
            auto delta = node.pos - point;
            delta.z *= 2.f;
            if (float d = delta.GetLength(); d < distance)
            {
                distance = d;
                best = i;
            }
        }
        return best;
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

    std::vector<CVector> CPathFind::FindRoute(CVector start, CVector destination) const
    {
        const unsigned count = m_Nodes.size(), from = Closest(start), to = Closest(destination);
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
                if (cost[next] <= total + weight || m_Nodes[next].water)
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
            return along > 0.f && along < lengthSq &&
                   (offset - edge * (along / lengthSq)).GetLength() <= radius;
        };
        std::vector<CVector> path;
        unsigned next = count;
        for (unsigned i = to; i != count; next = i, i = prev[i])
        {
            auto point = m_Nodes[i].pos;
            if ((i == from && onLink(start, point, m_Nodes[next].pos)) ||
                (i == to && onLink(destination, point, m_Nodes[prev[i]].pos)))
                continue;
            if ((point - start).GetLength() > radius && (point - destination).GetLength() > radius)
                path.push_back(point);
        }
        std::reverse(path.begin(), path.end());
        return path;
    }
} // namespace vcs
