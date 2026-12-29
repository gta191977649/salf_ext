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

    unsigned CPathFind::Random(u32& state)
    {
        // SLUS 408058, with a separate stream for world traffic.
        const int next = int(state % 127773) * 16807 - int(state / 127773) * 2836;
        return state = next < 1 ? next + 2147483647 : next;
    }

    unsigned CPathFind::Draw(u32& state, unsigned count)
    {
        return unsigned((uint64_t(Random(state)) * count) >> 31);
    }

    bool CPathFind::IntersectSpawnRing(const tEdge& edge, CVector centre, float radius, float& fraction) const
    {
        // 267928 uses different water scales for the squared and linear checks.
        const auto a = Position(edge.from) - centre, b = Position(edge.to) - centre;
        const float da = a.x * a.x + a.y * a.y, db = b.x * b.x + b.y * b.y;
        const float scale = Water(edge.from) ? 1.5f : 1.f, r2 = radius * radius * scale;
        if ((da - r2) * (db - r2) >= 0.f)
            return false;
        const float u = std::abs(std::sqrt(da) - radius * scale), v = std::abs(std::sqrt(db) - radius * scale);
        fraction = u / (u + v);
        return true;
    }

    int CPathFind::ChooseCar(const tTrafficData::tRecord& zone, bool boat, u32& seed) const
    {
        // 432788 / 432800 split the cumulative rating distribution at slot 9.
        const unsigned start = boat ? zone[9] : 0, end = zone[boat ? 13 : 9];
        if (end <= start)
            return -1;
        const unsigned pick = start + Draw(seed, end - start);
        unsigned group = boat ? 9 : 0;
        while (group < (boat ? 12u : 8u) && zone[group + 1] <= pick)
            ++group;
        const auto& ids = m_Data->vehicles[group];
        const auto size = m_Data->sizes[group];
        auto weight = [&](unsigned i)
        { return m_Data->vehicleInfo[ids[i] - tTrafficData::FirstVehicle].frequency; };
        unsigned total = 0;
        for (unsigned i = 0; i < size; ++i)
            total += weight(i);
        if (!total)
            return -1;
        unsigned draw = Draw(seed, total);
        for (unsigned i = 0; i < size; ++i)
        {
            if (draw < weight(i))
                return ids[i];
            draw -= weight(i);
        }
        return -1;
    }

    int CPathFind::ChooseDriver(unsigned group, int vehicle, u32& seed) const
    {
        // SLUS 2B3CA0 / 2B36C0. Dedicated drivers take precedence over the zone.
        switch (vehicle)
        {
        case 183:
        case 226:
            return 35;
        case 207:
        case 219:
        case 261:
            return 8;
        case 191:
            return 119;
        case 234:
            return 9;
        case 193:
            return 10;
        case 218:
        case 246:
            return 11;
        case 227:
            return 12;
        case 194:
            return 13;
        }
        if (group >= m_Data->pedestrians.size() ||
            unsigned(vehicle - tTrafficData::FirstVehicle) >= m_Data->vehicleInfo.size())
            return -1;
        const auto& models = m_Data->pedestrians[group];
        const auto mask = 1u << (m_Data->vehicleInfo[vehicle - tTrafficData::FirstVehicle].rating & 31);
        const unsigned start = Draw(seed, 16);
        for (unsigned i = 0; i < models.size(); ++i)
        {
            const int model = models[(i + start) & 15];
            if (model <= 0 || !(m_Data->drivers[model] & mask))
                continue;
            if ((vehicle == 231 || vehicle == 232) && m_Data->types[model] == 5)
                continue;
            return model;
        }
        return 14;
    }

    bool CPathFind::AllowsSpawn(const tEdge& e, unsigned draw) const
    {
        if (Closed(e.from) || Closed(e.to) || (e.from >= FirstPed ? e.crossing : !e.lanes))
            return false;
        auto threshold = [&](unsigned n) { return m_Data->thresholds[(m_Data->nodes[n].flags >> 12) & 3]; };
        return (draw & 15) <= std::min(threshold(e.from), threshold(e.to));
    }

    unsigned CPathFind::Light(unsigned group, unsigned timeMs)
    {
        // 3132B0, 313318, 313450. Values 0,1,2 mean green, amber and red.
        const auto k = (timeMs & 0x7fff) >> 1;
        switch (group)
        {
        case 1:
            return k < 5000 ? 0 : k < 6000 ? 1 : 2;
        case 2:
            return k < 6000 ? 2 : k < 11000 ? 0 : k < 12000 ? 1 : 2;
        case 3:
            return k < 12000 ? 2 : k < 15384 ? 0 : 1;
        default:
            return 0;
        }
    }

    CVector CPathFind::LanePoint(unsigned index, unsigned lane, float fraction) const
    {
        const auto& e = Edge(index);
        const auto delta = Position(e.to) - Position(e.from);
        const float length = std::hypot(delta.x, delta.y);
        auto p = Position(e.from) + delta * fraction;
        if (e.lanes && length > .01f && !Water(e.from))
        {
            float offset = (lane + .5f - (e.opposite ? 0.f : e.lanes * .5f)) * 3.5f;
            p = p + CVector{delta.y, -delta.x, 0} * (offset / length);
        }
        return p;
    }

    unsigned CPathFind::NextEdge(unsigned index, unsigned lane, u32& seed, bool allowClosed) const
    {
        const auto& e = Edge(index);
        const auto candidates = Edges(e.to);
        if (candidates.empty())
            return Invalid;
        const bool ped = e.to >= FirstPed;
        const auto incoming = Position(e.to) - Position(e.from);
        const auto allowed = (lane == 0 ? 4 : 0) | (lane + 1 == e.lanes ? 2 : 0) |
                             ((e.lanes < 3 || (lane > 0 && lane + 1 < e.lanes)) ? 1 : 0);
        auto usable = [&](const tEdge& option)
        {
            if (!ped && !option.lanes)
                return false;
            if (!allowClosed && !Closed(e.to) && Closed(option.to))
                return false;
            return true;
        };
        // 4361A8 and 4369D0: prefer a legal turn for the current lane.
        for (unsigned attempt = 0; attempt < 30; ++attempt)
        {
            const auto& next = candidates[(Random(seed) & 0xffff) % candidates.size()];
            if (!usable(next) || next.to == e.from)
                continue;
            if (!ped && attempt < 15)
            {
                if ((m_Data->nodes[next.to].flags & 0x10) && !(m_Data->nodes[e.to].flags & 0x10))
                    continue;
                const auto out = Position(next.to) - Position(next.from);
                const auto den = std::hypot(incoming.x, incoming.y) * std::hypot(out.x, out.y);
                if (den < .001f)
                    continue;
                const float cross = (incoming.x * out.y - incoming.y * out.x) / den;
                if (!(allowed & (cross > .77f ? 4 : cross < -.77f ? 2 : 1)))
                    continue;
            }
            return next.index;
        }
        unsigned fallback = Invalid;
        for (auto& next : candidates)
            if (usable(next))
            {
                if (next.to != e.from)
                    return next.index;
                fallback = next.index;
            }
        return fallback;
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

    std::vector<CVector> CPathFind::FindCruiseRoute(CVector start, CVector forward, bool useClosedRoads) const
    {
        // SLUS-21590 0x43B580 joins a road using position and forward vector.
        // An SA cruise mission cannot see the separate VCS lane graph.
        const unsigned count = m_Nodes.size();
        const auto usable = [&](unsigned i) { return !m_Nodes[i].water && (useClosedRoads || !Closed(i)); };
        auto dot = [](CVector a, CVector b) { return a.x * b.x + a.y * b.y; };
        float best = std::numeric_limits<float>::max();
        unsigned previous = count, current = count;
        for (unsigned i = 0; i < count; ++i)
        {
            if (!usable(i))
                continue;
            const auto origin = m_Nodes[i].pos;
            for (auto [j, cost] : m_Nodes[i].links)
            {
                if (!usable(j))
                    continue;
                const auto edge = m_Nodes[j].pos - origin;
                const float length = std::sqrt(dot(edge, edge));
                if (length < .1f)
                    continue;
                const auto direction = edge * (1.f / length);
                const float along = std::clamp(dot(start - origin, direction), 0.f, length);
                const auto diff = origin + direction * along - start;
                const auto distance = dot(diff, diff) + 9.f * diff.z * diff.z;
                if (distance > 60.f * 60.f)
                    continue;
                const float score =
                    distance + 64.f * (1.f - dot(forward, direction)) + (along >= length - 1.f ? 16.f : 0.f);
                if (score < best)
                {
                    previous = i;
                    current = j;
                    best = score;
                }
            }
        }
        std::vector<CVector> route;
        // Continue through junctions on the closest through lane. Allow
        // reversing only at a dead end. Renew this lookahead while driving.
        while (current != count && route.size() < 10)
        {
            const auto point = m_Nodes[current].pos;
            route.push_back(point);
            const auto incoming = point - m_Nodes[previous].pos;
            float alignment = -std::numeric_limits<float>::max();
            unsigned next = count;
            for (auto [j, cost] : m_Nodes[current].links)
            {
                if (!usable(j))
                    continue;
                const auto edge = m_Nodes[j].pos - point;
                const float length = std::sqrt(dot(edge, edge));
                if (length < .1f)
                    continue;
                const float score = previous == j ? -1e6f : dot(incoming, edge) / length;
                if (score > alignment)
                {
                    next = j;
                    alignment = score;
                }
            }
            previous = current;
            current = next;
        }
        return route;
    }

    std::vector<CVector> CPathFind::FindRoute(CVector start, CVector destination, bool useClosedRoads,
                                               std::vector<CVector>* steering) const
    {
        if (steering)
            steering->clear();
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
            if (!steering)
                continue;
            // The directed link owns the lane counts. A divided road can have
            // trees and barriers along the centreline returned to scripts.
            const auto lane = [&](unsigned a, unsigned b, float fraction)
            {
                if (a != count && b != count)
                    for (const auto& edge : Edges(a))
                        if (edge.to == b && edge.lanes && edge.opposite)
                        {
                            // Some boulevards have just one lane per direction.
                            // Use half of the available road width as the steering
                            // offset there. Leave unmeasured narrow roads alone.
                            const auto width = m_Data->nodes[i].width;
                            if (edge.lanes == 1 && !width)
                                continue;
                            const auto lanePoint = LanePoint(edge.index, edge.lanes / 2, fraction);
                            const auto shift = lanePoint - point;
                            const float offset = std::clamp(width / 16.f, 1.75f, 5.25f);
                            point = edge.lanes == 1 ? point + shift * (offset / 1.75f) : lanePoint;
                            return true;
                        }
                return false;
            };
            if (!lane(i, next, 0.f))
                lane(prev[i], i, 1.f);
            steering->push_back(point);
        }
        if (steering)
            std::reverse(steering->begin(), steering->end());
        std::reverse(path.begin(), path.end());
        return path;
    }
} // namespace stories
