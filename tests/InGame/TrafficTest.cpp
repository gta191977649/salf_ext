#include "Core/Game.h"

namespace stories
{
    void CGame::TrafficTest(unsigned ms)
    {
        if (!m_nTrafficSample)
        {
            const auto& paths = m_pWorld->m_PathFind;
            Bytes closure;
            for (unsigned i = 0; i < paths.NodeCount(); ++i)
                closure.push_back(paths.Closed(i));
            const auto& zones = m_pWorld->m_Zones.m_Records;
            const auto first = reinterpret_cast<const u8*>(zones.data());
            // Script gang membership overrides a model's civilian default type.
            for (unsigned i = 0; i < sa::CTraffic::Gangs{}.size(); ++i)
            {
                const auto& gang = m_pWorld->m_Zones.m_Gangs[i];
                m_Output << "TRAFFIC_GANG type=" << i + 7 << " models=" << gang.model[0] << "," << gang.model[1]
                         << " car=" << gang.car << "\n";
            }
            m_Output << "TRAFFIC_PS2 closures=" << Hash256(closure);
            if (paths.HasTrafficData())
                m_Output << " population=" << Hash256(Bytes(first, first + sizeof(zones)));
            else
                m_Output << " LCS zones=" << m_pWorld->m_Zones.m_Densities.size();
            m_Output << "\n" << std::flush;
        }
        // Only the dedicated WorldTest parks the VM. A normal probe observes
        // the live world without moving anything or changing any flags.
        if (m_bTestWorld)
        {
            auto& world = *m_pWorld;
            auto& population = world.m_Population;
            if (!m_bWorldStarted || ms >= m_nDoorDue)
            {
                population.Clear();
                if (m_bWorldStarted)
                {
                    const auto p = world.GetPosition(world.m_Player.m_nActor);
                    for (auto op : {sa::COMMAND_CLEAR_AREA_OF_CARS, sa::COMMAND_CLEAR_AREA_OF_CHARS})
                        world.m_ScriptEngine.ExecuteCommand(op, p.x - 350, p.y - 350, p.z - 80,
                                                             p.x + 350, p.y + 350, p.z + 80);
                }
                if (!m_bWorldStarted)
                {
                    m_bWorldStarted = true;
                    m_nDoorStep = world.m_Zones.m_bGenerateBoats;
                }
                // Look across the lanes and along the channel. SA checks the
                // camera frustum before accepting a distant water spawn.
                struct tSite
                {
                    unsigned node, lookAt;
                    bool coast;
                };
                constexpr tSite sites[] = {{4709, 4709, false}, {7344, 3068, false},
                                           {4590, 1183, true}, {4633, 1180, true}};
                if (m_nDoorIndex == std::size(sites))
                {
                    world.m_Zones.m_bGenerateBoats = m_nDoorStep != 0;
                    world.m_ScriptEngine.ExecuteCommand(sa::COMMAND_RESTORE_CAMERA_JUMPCUT);
                    m_bWorldDone = true;
                    population.m_Traffic.SyncClosures(world.m_PathFind, world.m_Zones.m_bGenerateBoats);
                    m_Output << "TRAFFIC_TEST end active=" << population.m_Traffic.Active()
                             << " restoredBoats=" << int(world.m_Zones.m_bGenerateBoats) << "\n"
                             << std::flush;
                    return;
                }
                const auto [node, lookAt, coast] = sites[m_nDoorIndex++];
                if (coast)
                    world.m_Zones.m_bGenerateBoats = true;
                auto p = world.m_PathFind.Position(node);
                world.SelectArea(0, p);
                world.PlacePed(world.m_Player.m_nActor, p, true);
                world.m_ScriptEngine.ExecuteCommand(sa::COMMAND_RESTORE_CAMERA_JUMPCUT);
                if (lookAt != node)
                {
                    const auto aim = world.m_PathFind.Position(lookAt) + CVector{0, 0, 1};
                    world.m_Camera.Aim(world.m_ScriptEngine, {p + CVector{0, 0, coast ? 4.f : 6.f}, aim});
                }
                m_nDoorDue = ms + 22000;
                m_nTrafficSample = ms;
                m_Output << "TRAFFIC_TEST node=" << node << " boatOverride=" << coast << "\n" << std::flush;
            }
            population.Process(world, world.GetPosition(world.m_Player.m_nActor));
        }
        if (ms < m_nTrafficSample)
            return;
        m_nTrafficSample = ms + 1000;
        using namespace sa::addr;
        auto& world = *m_pWorld;
        const auto& traffic = world.m_Population.m_Traffic;
        const auto p = world.GetPosition(world.m_Player.m_nActor);
        world.m_ScriptEngine.ExecuteCommand(sa::COMMAND_GET_TIME_OF_DAY, sa::tScriptOutput{0}, sa::tScriptOutput{1});
        const auto info = world.m_Zones.PopulationAt(p, world.m_ScriptEngine.GetResult());
        auto targets = reinterpret_cast<const float*>(CarTargets);
        const auto boats = reinterpret_cast<const int16_t*>(LoadedBoats);
        m_Output << "TRAFFIC ms=" << ms << " nodes=" << traffic.ResidentNodes() << " native=" << traffic.Active() << " group=" << info[35]
                 << " density=" << *reinterpret_cast<float*>(PedDensity) << "," << *reinterpret_cast<float*>(CarDensity)
                 << " targets=" << targets[0] << "," << targets[1] << "," << targets[2] << "," << targets[4]
                 << "," << targets[5] << "," << targets[6] << " boats=" << int(*reinterpret_cast<u8*>(BoatsNeeded))
                 << " boatModels=" << boats[0] << "," << boats[1]
                 << " gangs=" << *reinterpret_cast<uint16_t*>(StreamGangs) << " streamed=";
        const int* streamed = nullptr;
        // SALF relocates CStreaming::ms_pedsLoaded.
        Require(*reinterpret_cast<u8*>(StreamedPedTableOperand - 1) == 0xbe, "unknown SA ped slots");
        std::memcpy(&streamed, reinterpret_cast<void*>(StreamedPedTableOperand), sizeof(streamed));
        for (int i = 0; i < 8; ++i)
            m_Output << streamed[i] << ",";
        m_Output << "\n";
        for (bool vehicle : {false, true})
        {
            auto pool = *reinterpret_cast<u8**>(vehicle ? VehiclePool : PedPool);
            if (!pool)
                continue;
            auto flags = *reinterpret_cast<u8**>(pool + PoolFlags);
            for (int i = 0; i < *reinterpret_cast<int*>(pool + PoolCapacity); ++i)
            {
                if (flags[i] & 0x80)
                    continue;
                const int handle = (i << 8) | flags[i];
                auto ptr = reinterpret_cast<u8*(__cdecl*)(int)>(vehicle ? GetVehicle : GetPed)(handle);
                if (!ptr || ptr[vehicle ? VehicleCreatedBy : PedCreatedByOffset] != 1 ||
                    (!vehicle && world.m_ScriptEngine.ExecuteCommand(sa::COMMAND_IS_CHAR_IN_ANY_CAR, handle)))
                    continue;
                const int model = *reinterpret_cast<uint16_t*>(ptr + EntityModelOffset);
                const auto pos = world.GetPosition(handle, vehicle);
                const auto& models = world.m_ModelInfo.m_Models;
                auto it = std::find_if(models.begin(), models.end(), [model](auto& row) { return row.second == model; });
                int vcs = it == models.end() ? -1 : it->first;
                const bool boat = vehicle && world.m_ScriptEngine.ExecuteCommand(sa::COMMAND_IS_THIS_MODEL_A_BOAT, model);
                m_Output << "TRAFFIC_SAMPLE " << (vehicle ? boat ? "boat" : "car" : "ped") << " h=" << handle
                         << " sa=" << model << (world.IsVcs() ? " vcs=" : " lcs=") << vcs << " pos=" << pos.x << "," << pos.y << "," << pos.z;
                if (vehicle)
                {
                    const auto& ap = sa::CTraffic::AutoPilot(ptr);
                    const auto current = ap.current, next = ap.next, previous = ap.previous;
                    const auto index = ap.nextLink;
                    const auto nav = traffic.Link(index);
                    const auto lane = int(ap.nextLane);
                    const auto from = traffic.Node(current), to = traffic.Node(next);
                    int lanes = -1;
                    if (from && to && nav && (nav->anchor == current || nav->anchor == next))
                        lanes = (nav->lanes >> (nav->anchor == current ? 3 : 0)) & 7;
                    m_Output << " mission=" << int(ptr[VehicleCarMission]) << " link=" << index
                             << " prev=" << previous.area << "," << previous.id
                             << " from=" << current.area << "," << current.id << " to=" << next.area << "," << next.id
                             << " lane=" << lane << " lanes=" << lanes << " sign=" << int(ap.nextDirection);
                    if (world.IsLcs())
                    {
                        // CVehicle stores the driver followed by eight passenger pointers.
                        static_assert(VehicleDriver + 9 * sizeof(void*) == VehiclePassengerCount);
                        const auto seats = reinterpret_cast<const u8* const*>(ptr + VehicleDriver);
                        m_Output << " seats=";
                        for (unsigned seat = 0; seat < 9; ++seat)
                        {
                            const auto ped = seats[seat];
                            if (!ped || ped[PedCreatedByOffset] != 1)
                                continue;
                            const int id = *reinterpret_cast<const uint16_t*>(ped + EntityModelOffset);
                            m_Output << seat << ":" << id << ",";
                        }
                    }
                }
                else
                    m_Output << " type=" << CPopulation::ScriptType(handle);
                m_Output << "\n";
            }
        }
        m_Output << std::flush;
    }
}
