#include "Core/Game.h"

namespace stories
{
    void CGame::TrafficTest(unsigned ms)
    {
        if (!m_nTrafficSample)
        {
            const auto& paths = m_pWorld->m_PathFind;
            Bytes closure;
            for (unsigned i = 0; i < paths.Data().nodes.size(); ++i)
                closure.push_back(paths.Closed(i));
            const auto& zones = m_pWorld->m_Zones.m_Records;
            const auto first = reinterpret_cast<const u8*>(zones.data());
            m_Output << "TRAFFIC_PS2 closures=" << Hash256(closure)
                     << " population=" << Hash256(Bytes(first, first + sizeof(zones))) << "\n"
                     << std::flush;
        }
        // Only the dedicated WorldTest parks the VM. A normal probe observes
        // the live world without moving anything or changing any flags.
        if (m_bTestWorld)
        {
            auto& world = *m_pWorld;
            auto& population = world.m_Population;
            if (!m_bWorldStarted || ms >= m_nDoorDue)
            {
                population.Clear(world);
                if (!m_bWorldStarted)
                {
                    m_bWorldStarted = true;
                    m_nDoorStep = world.m_Zones.m_bGenerateBoats;
                }
                if (m_nDoorIndex == 2)
                {
                    world.m_Zones.m_bGenerateBoats = m_nDoorStep != 0;
                    m_bWorldDone = true;
                    m_Output << "TRAFFIC_TEST end walkers=" << population.PedCount()
                             << " vehicles=" << population.CarCount()
                             << " restoredBoats=" << int(world.m_Zones.m_bGenerateBoats) << "\n"
                             << std::flush;
                    return;
                }
                const bool coast = m_nDoorIndex++ != 0;
                const unsigned node = coast ? 4761 : 4709;
                if (coast)
                    world.m_Zones.m_bGenerateBoats = true;
                auto p = world.m_PathFind.Position(node);
                world.SelectArea(0, p);
                world.PlacePed(world.m_Player.m_nActor, p, true);
                world.m_ScriptEngine.ExecuteCommand(sa::COMMAND_RESTORE_CAMERA_JUMPCUT);
                m_nDoorDue = ms + 22000;
                m_nTrafficSample = ms;
                m_Output << "TRAFFIC_TEST node=" << node << " boatOverride=" << coast << "\n" << std::flush;
            }
            population.Process(world, world.GetPosition(world.m_Player.m_nActor),
                               std::min(100u, ms - m_nPrevious));
        }
        if (ms < m_nTrafficSample)
            return;
        m_nTrafficSample = ms + 2000;
        const auto& pop = m_pWorld->m_Population;
        const auto& n = pop.m_Counts;
        const auto info = m_pWorld->m_Zones.PopulationAt(pop.m_Centre, pop.m_nHour);
        m_Output << "TRAFFIC ms=" << ms << " walkers=" << pop.PedCount() << " vehicles=" << pop.CarCount()
                 << " peds=" << n.pedestrians << " cars=" << n.cars << " boats=" << n.boats
                 << " walkLinks=" << n.walkLinks << " driveLinks=" << n.driveLinks << " stops=" << n.stops
                 << " released=" << n.released << " failures=" << n.failures << " wanted=" << pop.m_nWanted
                 << " pedDensity=" << info[24] * pop.m_fPedDensity << " carDensity=" << info[0] * pop.m_fCarDensity
                 << " group=" << info[35] << " nearby=" << pop.m_Nearby[0].size() << "," << pop.m_Nearby[1].size()
                 << " pending=" << pop.m_Request.ped << "," << pop.m_Request.car << "\n";
        auto sample = [&](const char* name, int handle, const auto& a)
        {
            m_Output << "TRAFFIC_SAMPLE " << name << " h=" << handle << " vcs=" << a.model << " type=" << a.type
                     << " edge=" << a.edge << " pos=" << a.position.x << "," << a.position.y << "," << a.position.z
                     << "\n";
        };
        for (auto& [handle, ped] : pop.m_Walkers)
            sample("ped", handle, ped);
        for (auto& [handle, car] : pop.m_Cars)
            sample(car.boat ? "boat" : "car", handle, car);
        m_Output << std::flush;
    }
} // namespace stories
