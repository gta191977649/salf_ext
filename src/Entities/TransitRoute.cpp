#include "Entities/TransitRoute.h"

namespace stories
{
    void CTransitRoute::Load(std::istream& input, unsigned stops)
    {
        unsigned nodes, intervals;
        Require(input >> m_fLength >> m_fDuration >> nodes >> intervals && m_Nodes.empty() &&
                    nodes > 1 && nodes < 4096 && intervals == (stops ? 4 * stops + 1 : 5) &&
                    m_fLength > 0 && m_fLength < 20000 && m_fDuration > 0,
                "Invalid transit route");
        for (unsigned i = 0; i < nodes; ++i)
        {
            tNode node;
            auto& p = node.position;
            Require(input >> p.x >> p.y >> p.z >> node.distance && std::abs(p.x) < 4096 &&
                        std::abs(p.y) < 4096 && std::abs(p.z) < 4096 &&
                        (i ? node.distance > m_Nodes.back().distance : node.distance == 0) &&
                        node.distance <= m_fLength, "Invalid transit node");
            // The subway includes a duplicate first point at the exact lap
            // length. SA closes tracks implicitly, so omit only this sentinel.
            if (node.distance == m_fLength)
            {
                Require(i + 1 == nodes && i > 1 && (p - m_Nodes.front().position).GetLength() < .01f,
                        "Invalid transit loop closure");
                continue;
            }
            m_Nodes.push_back(node);
        }
        for (unsigned i = 0; i < intervals; ++i)
        {
            tInterval row;
            Require(input >> row.time >> row.distance >> row.speed >> row.acceleration &&
                        (i ? row.time > m_Intervals.back().time : row.time == 0) && row.time < m_fDuration &&
                        row.distance >= 0 && row.distance < m_fLength && row.Stopped() == (stops && i % 4 == 2),
                    "Invalid transit timetable");
            m_Intervals.push_back(row);
        }
    }

    float CTransitRoute::Wrap(float distance) const
    {
        const float d = std::fmod(distance, m_fLength);
        return d < 0 ? d + m_fLength : d;
    }

    unsigned CTransitRoute::Index(float distance) const
    {
        return unsigned(std::ranges::upper_bound(m_Nodes, Wrap(distance), {}, &tNode::distance) - m_Nodes.begin() - 1);
    }

    CVector CTransitRoute::Point(float distance) const
    {
        const auto i = Index(distance);
        const auto& a = m_Nodes[i];
        const auto& b = m_Nodes[(i + 1) % m_Nodes.size()];
        const float end = b.distance ? b.distance : m_fLength;
        return a.position + (b.position - a.position) * ((Wrap(distance) - a.distance) / (end - a.distance));
    }

    CTransitRoute::tSample CTransitRoute::Sample(unsigned clock, unsigned period) const
    {
        const float time = m_fDuration * (clock % period) / period;
        const auto next = std::ranges::upper_bound(m_Intervals, time, {}, &tInterval::time);
        const auto& r = *std::prev(next);
        const float t = time - r.time;
        // Leeds sliding doors take one second to open and one to close.
        const float door = r.Stopped() ? std::clamp(std::min(t, next->time - time) * period /
                                                        (m_fDuration * 1000.f), 0.f, 1.f) : 0.f;
        return {Wrap(r.distance + t * (r.speed + t * r.acceleration)),
                (r.speed + 2 * t * r.acceleration) * m_fDuration * 1000 / period, r.Stopped(), door};
    }

    unsigned CTransitRoute::StopTime(unsigned stop, unsigned period) const
    {
        return unsigned(std::ceil(m_Intervals.at(2 + stop * 4).time * period / m_fDuration));
    }
}
