#include "Entities/Ferry.h"
#include "Streaming/ModelInfo.h"
namespace stories
{
    void CFerry::EnableFerryPath(int path, const fs::path& root, CModelInfo& models)
    {
        Require(path == 0, "Invalid ferry path");
        if (m_Nodes.empty())
        {
            std::ifstream input(root / "data/maps/ferry.dat");
            float length;
            unsigned nodes, intervals;
            Require(input >> length >> m_fDuration >> nodes >> intervals && nodes > 1 && nodes < 1024 &&
                        intervals > 0 && intervals < 64 && length > 0 && m_fDuration > 0,
                    "Invalid ferry route");
            for (unsigned i = 0; i < nodes; ++i)
            {
                tNode node;
                auto& p = node.position;
                Require(input >> p.x >> p.y >> p.z >> node.distance &&
                            (i ? node.distance > m_Nodes.back().distance : node.distance == 0) &&
                            node.distance < length,
                        "Invalid ferry node");
                m_Nodes.push_back(node);
            }
            m_Nodes.push_back({m_Nodes.front().position, length});
            for (unsigned i = 0; i < intervals; ++i)
            {
                tInterval row;
                Require(input >> row.time >> row.distance >> row.speed >> row.acceleration &&
                            (i ? row.time > m_Intervals.back().time : row.time == 0) && row.time < m_fDuration,
                        "Invalid ferry timetable");
                m_Intervals.push_back(row);
            }
            const auto& store = models.Store();
            auto asset = store.Read(store.FindModel("ferry"));
            for (auto& boat : m_Boats)
                boat.Load(asset.dff, asset.txd);
        }
        m_nClock = 0;
        Process(0);
    }
    void CFerry::Process(unsigned dt)
    {
        if (m_Nodes.empty())
            return;
        constexpr unsigned period = 0x40000;
        m_nClock = (m_nClock + dt) % period;
        for (unsigned i = 0; i < m_Boats.size(); ++i)
        {
            const float time = m_fDuration * ((m_nClock + i * period / 2) % period) / period;
            const auto& curve =
                *std::prev(std::upper_bound(m_Intervals.begin(), m_Intervals.end(), time,
                                            [](float t, const tInterval& row) { return t < row.time; }));
            const float t = time - curve.time;
            const float distance = std::clamp(curve.distance + t * (curve.speed + t * curve.acceleration), 0.f,
                                              m_Nodes.back().distance);
            const auto next = std::upper_bound(m_Nodes.begin(), m_Nodes.end() - 1, distance,
                                               [](float d, const tNode& n) { return d < n.distance; });
            const auto& last = next[-1];
            const auto delta = next->position - last.position;
            const float length = std::hypot(delta.x, delta.y);
            Require(length > 0, "Degenerate ferry leg");
            m_Boats[i].Place(last.position +
                                 delta * ((distance - last.distance) / (next->distance - last.distance)),
                             {delta.x / length, delta.y / length, 0});
        }
    }
    void CFerry::Render() const
    {
        if (!m_Nodes.empty())
            for (auto& boat : m_Boats)
                boat.Render();
    }
} // namespace stories
