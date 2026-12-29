#include "World/Population.h"
#include "World/World.h"

namespace stories
{
    namespace
    {
        bool Visible(CVector p)
        {
            return reinterpret_cast<bool(__thiscall*)(void*, const CVector&, float)>(sa::addr::IsSphereVisible)(
                reinterpret_cast<void*>(sa::addr::TheCamera), p, 2.f);
        }

        float Distance(CVector a, CVector b)
        {
            return std::hypot(a.x - b.x, a.y - b.y);
        }

        bool HasRoom(uintptr_t address)
        {
            auto pool = *reinterpret_cast<const u8**>(address);
            if (!pool)
                return false;
            const auto flags = *reinterpret_cast<const u8* const*>(pool + sa::addr::PoolFlags);
            auto count = *reinterpret_cast<const unsigned*>(pool + sa::addr::PoolCapacity);
            return flags && std::count_if(flags, flags + count, [](u8 f) { return f & 0x80; }) > 8;
        }

        bool Place(CVector& p, bool boat, bool walker)
        {
            float height = 0;
            if (boat)
            {
                if (!reinterpret_cast<bool(__cdecl*)(float, float, float, float&, u8, CVector*)>(
                        sa::addr::GetWaterLevel)(p.x, p.y, p.z, height, 0, nullptr) ||
                    std::abs(height - p.z) > 7.f)
                    return false;
            }
            else
            {
                bool hit = false;
                height = reinterpret_cast<float(__cdecl*)(float, float, float, bool*, u8**)>(
                    sa::addr::FindGroundZFor3DCoord)(p.x, p.y, p.z + 2.f, &hit, nullptr);
                if (!hit || std::abs(height - p.z) > (walker ? 3.f : 7.f))
                    return false;
            }
            p.z = height;
            return true;
        }

        // Creating a SA cop/medic through SCM substitutes an SA service model.
        // Use the installed VCS slot and retain the PS2 role separately.
        int NativeType(int type)
        {
            if (type == 6 || type == 16 || type == 17)
                return 4;
            if (type == 18 || type == 20)
                return type + 2;
            return type >= 4 && type <= 15 ? type : 4;
        }

        constexpr int PoliceCars[] = {0, 1, 2, 3, 3, 4, 4};
        constexpr int PolicePeds[] = {0, 2, 3, 4, 6, 8, 10};
    } // namespace

    void CPopulation::Refresh(const CPathFind& paths)
    {
        if (!m_Nearby[0].empty() && Distance(m_CacheCentre, m_Centre) < 10.f)
            return;
        m_CacheCentre = m_Centre;
        for (auto& list : m_Nearby)
            list.clear();
        for (unsigned id = 0; id < paths.Data().nodes.size(); ++id)
        {
            const bool ped = id >= CPathFind::FirstPed;
            auto& list = m_Nearby[ped];
            if (Distance(paths.Position(id), m_Centre) > (ped ? 160.f : 310.f))
                continue;
            list.push_back(id);
            std::swap(list.back(), list[paths.Draw(m_nSeed, list.size())]);
        }
        for (unsigned i = 0; i < 2; ++i)
        {
            auto& list = m_Nearby[i];
            if (list.size() > (i ? 240 : 250))
                list.resize(i ? 240 : 250);
            m_Cursor[i] = 0;
        }
    }

    bool CPopulation::PickPoint(CWorld& world, tSpawn& request, bool walker)
    {
        auto& paths = world.m_PathFind;
        const auto& nearby = m_Nearby[walker];
        if (nearby.empty())
            return false;
        auto& cursor = m_Cursor[walker];
        const unsigned gate = paths.Random(m_nSeed) & 15;
        const auto& nodes = paths.Data().nodes;
        const unsigned tries = std::min<unsigned>(nearby.size(), walker ? 15 : 100);
        for (unsigned i = 0; i < tries; ++i)
        {
            const unsigned id = nearby[cursor++ % nearby.size()];
            const bool boat = paths.Water(id);
            if (boat && (!world.m_Zones.m_bGenerateBoats || request.car >= 0))
                continue;
            for (auto& edge : paths.Edges(id))
            {
                if (!paths.AllowsSpawn(edge, gate))
                    continue;
                CVector p;
                unsigned lane = 0;
                if (walker)
                {
                    const auto a = paths.Position(id), b = paths.Position(edge.to);
                    const auto bits = paths.Random(m_nSeed);
                    const float width = std::min(nodes[id].width, nodes[edge.to].width) * .00775f;
                    p = a + (b - a) * ((bits & 255) / 256.f);
                    p.x += (int((bits >> 8) & 15) - 7) * width;
                    p.y += (int((bits >> 12) & 15) - 7) * width;
                    const auto dist = Distance(p, m_Centre);
                    if (dist < 10.f || dist > 60.f || (Visible(p) ? dist < 35.f : dist > 20.f))
                        continue;
                }
                else
                {
                    float fraction;
                    lane = paths.Draw(m_nSeed, edge.lanes);
                    bool found = false;
                    for (float r : {110.f, 40.f})
                    {
                        if (!paths.IntersectSpawnRing(edge, m_Centre, r, fraction))
                            continue;
                        p = paths.LanePoint(edge.index, lane, fraction);
                        if (Visible(p) == (r > 40.f))
                        {
                            found = true;
                            break;
                        }
                    }
                    if (!found)
                        continue;
                    if (std::any_of(m_Cars.begin(), m_Cars.end(), [&](auto& pair)
                                    { return Distance(pair.second.position, p) < (boat ? 40.f : 10.f); }))
                        continue;
                }
                if (!Place(p, boat, walker))
                    continue;
                request.pos = p;
                request.edge = edge.index;
                request.lane = lane;
                request.boat = boat;
                return true;
            }
        }
        return false;
    }

    unsigned CPopulation::CountType(bool cars, int type) const
    {
        if (cars)
            return std::count_if(m_Cars.begin(), m_Cars.end(),
                                 [&](auto& item) { return item.second.type == type; });
        return std::count_if(m_Walkers.begin(), m_Walkers.end(),
                             [&](auto& item) { return item.second.type == type; });
    }

    bool CPopulation::PickModels(CWorld& world, tSpawn& request, bool walker)
    {
        const auto& paths = world.m_PathFind;
        const auto& tables = paths.Data();
        const auto info = world.m_Zones.PopulationAt(request.boat ? m_Centre : request.pos, m_nHour);
        const auto group = info[35];
        if (group >= tables.pedestrians.size())
            return false;
        const unsigned draw = paths.Draw(m_nSeed, 1000);
        const unsigned cop = info[walker ? 34 : 23], start = walker ? 25 : 14;
        bool police = !request.boat && draw < cop;
        if (!request.boat && m_nWanted)
        {
            if (m_nWanted >= 3 || (m_nWanted == 2 && (paths.Random(m_nSeed) & 65535) % 31 > 15))
                police = true;
            const auto cars = CountType(true, 6);
            if (cars + CountType(false, 6) >= unsigned(PolicePeds[m_nWanted]) ||
                (!walker && cars >= unsigned(PoliceCars[m_nWanted])))
                police = false;
        }
        if (police)
        {
            request.type = 6;
            if (walker)
                request.ped = 8;
            else if (m_nWanted == 6)
                request.car = paths.Draw(m_nSeed, 2) ? 218 : 246;
            else if (m_nWanted == 5)
                request.car = 193;
            else if (m_nWanted == 4 && paths.Draw(m_nSeed, 3) == 0)
                request.car = 234;
            else
                request.car = 207;
        }
        else if (!request.boat && draw >= cop)
        {
            for (int i = 0; i < 9; ++i)
            {
                if (draw >= info[start + i])
                    continue;
                if (walker && info[start + i] != 1000 && !paths.Draw(m_nSeed, 2))
                    break;
                const auto& gang = world.m_Zones.m_Gangs[i];
                int ped = gang.model[paths.Draw(m_nSeed, 2)];
                if (ped > 0 && (walker || gang.car >= 170))
                {
                    request.type = 7 + i;
                    request.ped = ped;
                    if (!walker)
                        request.car = gang.car;
                }
                break;
            }
        }
        if (walker)
        {
            if (request.ped < 0)
                request.ped = tables.pedestrians[group][paths.Draw(m_nSeed, 16)];
        }
        else
        {
            if (request.car < 0)
                request.car = paths.ChooseCar(info, request.boat, m_nSeed);
            if (unsigned(request.car - tTrafficData::FirstVehicle) >= tables.vehicleInfo.size())
                return false;
            if (request.ped < 0)
                request.ped = paths.ChooseDriver(group, request.car, m_nSeed);
        }
        if (request.ped <= 0 || unsigned(request.ped) >= tables.types.size())
            return false;
        if (request.type < 0)
            request.type = tables.types[request.ped];
        return request.type >= 4 && request.type < 23;
    }

    void CPopulation::Request(CWorld& world, tSpawn request)
    {
        auto& engine = world.m_ScriptEngine;
        auto& models = world.m_ModelInfo;
        request.models[0] = models.GetModelId(request.ped);
        if (request.car >= 0)
            request.models[1] = models.GetModelId(request.car);
        if (request.models[0] <= 0 || (request.car >= 0 && request.models[1] < 400))
            return;
        request.requested = m_nTime;
        for (unsigned i = 0; i < 2; ++i)
        {
            int model = request.models[i];
            if (model < 0 || engine.ExecuteCommand(sa::COMMAND_HAS_MODEL_LOADED, model))
                continue;
            request.owned[i] = !world.m_MissionModels.contains(model);
            engine.ExecuteCommand(sa::COMMAND_REQUEST_MODEL, model);
        }
        m_Request = request;
    }

    void CPopulation::Release(CWorld& world)
    {
        for (unsigned i = 0; i < 2; ++i)
        {
            int model = m_Request.models[i];
            if (m_Request.owned[i] && !world.m_MissionModels.contains(model))
                world.m_ScriptEngine.ExecuteCommand(sa::COMMAND_MARK_MODEL_AS_NO_LONGER_NEEDED, model);
        }
        m_Request = {};
    }

    void CPopulation::Create(CWorld& world)
    {
        auto& engine = world.m_ScriptEngine;
        auto& paths = world.m_PathFind;
        const auto r = m_Request;
        const auto& edge = paths.Edge(r.edge);
        if (!paths.AllowsSpawn(edge, 0) || !HasRoom(sa::addr::PedPool) ||
            ((r.type == 16 || r.type == 17) && (!m_bServices || m_nWanted >= 4)))
            return;
        const auto p = r.pos;
        const bool walking = r.car < 0;
        float radius = walking ? .7f : r.boat ? 5.f : 2.8f;
        if (Distance(m_Centre, p) < (walking ? 9.f : 30.f) ||
            engine.ExecuteCommand(sa::COMMAND_IS_AREA_OCCUPIED, p.x - radius, p.y - radius, p.z + .2f,
                                  p.x + radius, p.y + radius, p.z + 3.f, 0, 1, 1, 1, 0))
            return;
        const auto heading = (paths.Position(edge.to) - paths.Position(edge.from)).Heading();
        const int type = NativeType(r.type);
        if (walking)
        {
            engine.ExecuteCommand(sa::COMMAND_CREATE_CHAR, type, r.models[0], p.x, p.y, p.z, sa::tScriptOutput{0});
            const int h = engine.GetResult();
            if (h <= 0 || !engine.ExecuteCommand(sa::COMMAND_DOES_CHAR_EXIST, h))
                return;
            engine.ExecuteCommand(sa::COMMAND_SET_CHAR_HEADING, h, heading);
            m_Walkers.emplace(h, tWalker{r.ped, r.type, r.edge, p});
            ++m_Counts.pedestrians;
            return;
        }
        if (!HasRoom(sa::addr::VehiclePool))
            return;
        engine.ExecuteCommand(sa::COMMAND_CREATE_CAR, r.models[1], p.x, p.y, p.z + .15f, sa::tScriptOutput{0});
        const int h = engine.GetResult();
        if (h <= 0 || !engine.ExecuteCommand(sa::COMMAND_DOES_VEHICLE_EXIST, h))
            return;
        world.m_ModelInfo.ApplyHandling(h);
        engine.ExecuteCommand(sa::COMMAND_SET_CAR_HEADING, h, heading);
        engine.ExecuteCommand(sa::COMMAND_CREATE_CHAR_INSIDE_CAR, h, type, r.models[0], sa::tScriptOutput{0});
        const int driver = engine.GetResult();
        if (driver <= 0 || !engine.ExecuteCommand(sa::COMMAND_DOES_CHAR_EXIST, driver))
        {
            engine.ExecuteCommand(sa::COMMAND_DELETE_CAR, h);
            ++m_Counts.failures;
            return;
        }
        if (r.boat)
            engine.ExecuteCommand(sa::COMMAND_ANCHOR_BOAT, h, 0);
        else
            engine.ExecuteCommand(sa::COMMAND_SET_CAR_MISSION, h, 0);
        if (r.type == 16 || r.type == 17 || (r.type == 6 && m_nWanted))
            engine.ExecuteCommand(sa::COMMAND_SWITCH_CAR_SIREN, h, 1);
        // SLUS 43118C / 4311EC. Keep the rolled cruise speed for this car.
        const int rating = paths.Data().vehicleInfo.at(r.car - tTrafficData::FirstVehicle).rating;
        unsigned speed = 9 + paths.Draw(m_nSeed, 5);
        if (r.type == 6)
            speed = 12 + paths.Draw(m_nSeed, 4);
        else if (rating == 3)
            speed = 12 + paths.Draw(m_nSeed, 6);
        else if (rating == 1)
            speed = 7 + paths.Draw(m_nSeed, 3);
        else if (rating == 5)
            speed = speed * 3 / 4;
        m_Cars.emplace(h, tCar{r.car, driver, r.type, r.edge, r.lane, r.boat, p, r.incident, float(speed)});
        if (r.boat)
            ++m_Counts.boats;
        else
            ++m_Counts.cars;
    }

    void CPopulation::Walk(CWorld& world, int h, tWalker& ped, bool shooting)
    {
        auto& paths = world.m_PathFind;
        auto& engine = world.m_ScriptEngine;
        auto& tables = paths.Data();
        const auto& stats = tables.stats[tables.statIndex[ped.model]];
        const float distance = Distance(ped.position, m_Centre);
        if (!ped.reaction && shooting && distance < 60.f && (tables.relations[ped.type].threats & 0x100000))
            ped.reaction = m_nTime + 250 + paths.Draw(m_nSeed, 750);
        if (ped.reaction && m_nTime >= ped.reaction)
        {
            ped.reaction = 0;
            if (stats.fear > stats.law)
            {
                const int duration = distance < 30.f ? 10000 : 5000;
                engine.ExecuteCommand(sa::COMMAND_TASK_SMART_FLEE_POINT, h, m_Centre.x, m_Centre.y, m_Centre.z,
                                      60.f, duration);
                ped.next = m_nTime + duration;
                ped.waiting = false;
                return;
            }
        }
        if (m_nTime < ped.next)
            return;
        // 4342D8 measures the danger corridor along the actual velocity.
        // A moving vehicle can interrupt a walk, even on an unmarked link.
        for (const auto& [handle, car] : m_Cars)
        {
            if (car.boat || Distance(car.position, ped.position) > 60.f)
                continue;
            const auto offset = ped.position - car.position;
            if (std::abs(offset.z) >= 4.f)
                continue;
            auto vehicle = reinterpret_cast<const u8*(__cdecl*)(int)>(sa::addr::GetVehicle)(handle);
            if (!vehicle)
                continue;
            const auto v = *reinterpret_cast<const CVector*>(vehicle + sa::addr::MoveSpeedOffset);
            const float speed = std::hypot(v.x, v.y);
            if (speed < .01f)
                continue;
            const float ahead = (offset.x * v.x + offset.y * v.y) / speed;
            if (ahead <= 0.f || ahead >= 200.f * speed ||
                std::abs(offset.x * v.y - offset.y * v.x) >= 1.5f * speed)
                continue;
            engine.ExecuteCommand(sa::COMMAND_TASK_STAND_STILL, h, 500);
            ped.next = m_nTime + 500;
            ped.waiting = true;
            ++m_Counts.stops;
            return;
        }
        const auto& current = paths.Edge(ped.edge);
        if (ped.next && !ped.waiting && Distance(ped.position, paths.Position(current.to)) < 1.8f)
        {
            auto next = paths.NextEdge(ped.edge, 0, m_nSeed);
            if (next == CPathFind::Invalid)
            {
                ped.next = m_nTime + 1000;
                return;
            }
            ped.edge = next;
            ++m_Counts.walkLinks;
            const auto& e = paths.Edge(next);
            if (e.pedestrianSignal || e.crossing)
            {
                ped.waiting = true;
                ped.next = m_nTime + (e.pedestrianSignal ? 500 : 1000);
                engine.ExecuteCommand(sa::COMMAND_TASK_STAND_STILL, h, -1);
                ++m_Counts.stops;
                return;
            }
        }
        else if (ped.next && !ped.waiting && m_nTime - ped.next < 2500)
            return;
        const auto& e = paths.Edge(ped.edge);
        if (ped.waiting && e.pedestrianSignal && paths.Light(3, m_nTime) != 0)
            return;
        ped.waiting = false;
        auto mayChat = [&](const tWalker& p)
        {
            return p.type != 10 && p.model != 54 && (p.model < 66 || p.model > 68) && !p.waiting &&
                   !paths.Edge(p.edge).crossing && p.chat <= m_nTime;
        };
        if (mayChat(ped))
        {
            for (auto& [other, b] : m_Walkers)
            {
                if (other == h || !mayChat(b) || (ped.position - b.position).GetLength() >= 1.8f ||
                    !engine.ExecuteCommand(sa::COMMAND_DOES_CHAR_EXIST, other) ||
                    engine.ExecuteCommand(sa::COMMAND_IS_CHAR_DEAD, other))
                    continue;
                auto aDir = paths.Position(e.to) - paths.Position(e.from);
                auto& link = paths.Edge(b.edge);
                auto bDir = paths.Position(link.to) - paths.Position(link.from);
                if (aDir.x * bDir.x + aDir.y * bDir.y <=
                    .5f * std::hypot(aDir.x, aDir.y) * std::hypot(bDir.x, bDir.y))
                    continue;
                const unsigned duration = 10000 + (paths.Random(m_nSeed) & 0xffff) % 4000;
                engine.ExecuteCommand(sa::COMMAND_TASK_CHAT_WITH_CHAR, h, other, 1, 1);
                engine.ExecuteCommand(sa::COMMAND_TASK_CHAT_WITH_CHAR, other, h, 0, 1);
                b.next = ped.next = m_nTime + duration;
                b.chat = ped.chat = ped.next + 30000;
                return;
            }
        }
        auto p = paths.Position(e.to);
        engine.ExecuteCommand(sa::COMMAND_TASK_GO_STRAIGHT_TO_COORD, h, p.x, p.y, p.z, 4, -1);
        ped.next = m_nTime + 150;
    }

    void CPopulation::Drive(CWorld& world, int h, tCar& car, unsigned dt)
    {
        auto& paths = world.m_PathFind;
        auto& engine = world.m_ScriptEngine;
        auto& route = car.route;
        const bool service = car.type == 16 || car.type == 17;
        const bool chase = car.type == 6 && m_nWanted;
        if (service || chase)
        {
            const CVector dest = chase ? m_Centre : car.incident;
            if (!car.next || m_nTime >= car.next)
            {
                car.next = m_nTime + 1500;
                route.nodes = paths.FindRoute(car.position, dest);
                route.next = 0;
                route.to = dest;
                if (route.nodes.empty())
                    route.nodes.push_back(dest);
            }
            route.cruise = chase && m_nWanted == 1 ? 25.f : 34.f;
            route.moving = Distance(car.position, dest) > 9.f;
            if (!route.moving)
                route.speed = 0.f;
            if (route.moving || route.ownsForwardAction)
                world.m_Vehicles.ProcessRoute(world, dt, h, route, true);
            return;
        }
        auto target = paths.LanePoint(car.edge, car.lane, 1.f);
        auto distance = Distance(car.position, target);
        bool stop = !car.boat && paths.Light(paths.Edge(car.edge).signal, m_nTime) != 0;
        if (!stop && distance < (car.boat ? 9.f : 4.5f))
        {
            const auto next = paths.NextEdge(car.edge, car.lane, m_nSeed);
            if (next != CPathFind::Invalid)
            {
                car.edge = next;
                car.lane = std::min(car.lane, paths.Edge(next).lanes - 1);
                target = paths.LanePoint(next, car.lane, 1.f);
                distance = Distance(car.position, target);
                stop = !car.boat && paths.Light(paths.Edge(next).signal, m_nTime) != 0;
                ++m_Counts.driveLinks;
                car.next = 0;
            }
            else
                stop = true;
        }
        if (car.boat)
        {
            if (!car.next || m_nTime >= car.next)
            {
                engine.ExecuteCommand(sa::COMMAND_SET_BOAT_CRUISE_SPEED, h, stop ? 0.f : car.cruise);
                engine.ExecuteCommand(sa::COMMAND_BOAT_GOTO_COORDS, h, target.x, target.y, target.z);
                car.next = m_nTime + 5000;
            }
            return;
        }
        float limit = stop ? std::sqrt(8.f * std::max(0.f, distance - 5.f)) : car.cruise;
        const auto delta = target - car.position;
        const auto front = delta * (1.f / std::max(.01f, distance));
        auto avoid = [&](CVector other, float margin)
        {
            const auto d = other - car.position;
            const float ahead = d.x * front.x + d.y * front.y;
            if (std::abs(d.z) < 4.f && ahead > 0.f && ahead < 30.f &&
                std::abs(d.x * front.y - d.y * front.x) < 1.9f)
                limit = std::min(limit, std::sqrt(8.f * std::max(0.f, ahead - margin)));
        };
        for (auto& [other, b] : m_Cars)
            if (other != h && !b.boat)
                avoid(b.position, 7.f);
        for (auto& [other, b] : m_Walkers)
            avoid(b.position, 3.f);
        avoid(m_Centre, 5.f);
        if (limit == 0.f && route.cruise > 0.f)
            ++m_Counts.stops;
        route.cruise = std::min(car.cruise, limit);
        route.to = target;
        route.nodes.assign(1, target);
        route.next = 0;
        route.moving = true;
        world.m_Vehicles.ProcessRoute(world, dt, h, route, true);
    }

    int CPopulation::TakePed(int handle)
    {
        auto it = m_Walkers.find(handle);
        if (it == m_Walkers.end())
            return -1;
        const int type = it->second.type;
        m_Walkers.erase(it);
        return type;
    }

    int CPopulation::FindCar(CWorld& world, float x1, float y1, float x2, float y2, int model, bool alive,
                             bool claim) const
    {
        auto& engine = world.m_ScriptEngine;
        // SLUS 0x3D3944 scans the pool backwards. A saved lookup may only
        // promote ambient vehicles, including during consecutive queries in one tick.
        for (auto it = m_Cars.rbegin(); it != m_Cars.rend(); ++it)
        {
            const auto& [h, car] = *it;
            if ((claim && (car.boat || world.m_Vehicles.m_Cars.Contains(h))) ||
                (model >= 0 && world.m_ModelInfo.GetModelId(car.model) != model) ||
                !engine.ExecuteCommand(sa::COMMAND_DOES_VEHICLE_EXIST, h) ||
                (alive && engine.ExecuteCommand(sa::COMMAND_IS_CAR_DEAD, h)))
                continue;
            auto p = world.GetPosition(h, true);
            if (p.x >= std::min(x1, x2) && p.x <= std::max(x1, x2) && p.y >= std::min(y1, y2) &&
                p.y <= std::max(y1, y2))
            {
                if (claim && world.m_Vehicles.StartCruise(world, h))
                    world.m_Vehicles.m_Routes.at(h).cruise = car.cruise;
                return h;
            }
        }
        return -1;
    }

    int CPopulation::DriverType(int car, int ped) const
    {
        auto it = m_Cars.find(car);
        return it != m_Cars.end() && it->second.driver == ped ? it->second.type : -1;
    }

    bool CPopulation::tClearArea::Contains(CVector p) const
    {
        return p.x >= std::min(a.x, b.x) && p.x <= std::max(a.x, b.x) && p.y >= std::min(a.y, b.y) &&
               p.y <= std::max(a.y, b.y) && p.z >= std::min(a.z, b.z) && p.z <= std::max(a.z, b.z);
    }

    void CPopulation::ClearArea(CWorld& world, CVector a, CVector b, bool vehicles)
    {
        const tClearArea area{a, b, vehicles};
        if (m_Request.ped >= 0 && (m_Request.car >= 0) == vehicles && area.Contains(m_Request.pos))
            Release(world);
        Update(world, 0, true, &area);
    }

    void CPopulation::Update(CWorld& world, unsigned dt, bool clear, const tClearArea* area)
    {
        auto& engine = world.m_ScriptEngine;
        const bool shooting =
            !clear && engine.ExecuteCommand(sa::COMMAND_IS_CHAR_SHOOTING, world.m_Player.m_nActor);
        for (auto it = m_Walkers.begin(); it != m_Walkers.end();)
        {
            auto& [h, ped] = *it;
            if (!world.m_Peds.m_Peds.Contains(h) && engine.ExecuteCommand(sa::COMMAND_DOES_CHAR_EXIST, h))
            {
                ped.position = world.GetPosition(h);
                if (area && (area->vehicles || !area->Contains(ped.position)))
                {
                    ++it;
                    continue;
                }
                const bool inCar = engine.ExecuteCommand(sa::COMMAND_IS_CHAR_IN_ANY_CAR, h);
                const bool dead = engine.ExecuteCommand(sa::COMMAND_IS_CHAR_DEAD, h);
                if (!clear && !inCar && !dead &&
                    (Distance(ped.position, m_Centre) <= 65.f || Visible(ped.position)))
                {
                    Walk(world, h, ped, shooting);
                    ++it;
                    continue;
                }
                engine.ExecuteCommand(
                    inCar || dead ? sa::COMMAND_MARK_CHAR_AS_NO_LONGER_NEEDED : sa::COMMAND_DELETE_CHAR, h);
            }
            it = m_Walkers.erase(it);
            ++m_Counts.released;
        }
        for (auto it = m_Cars.begin(); it != m_Cars.end();)
        {
            auto& [h, car] = *it;
            const bool exists = engine.ExecuteCommand(sa::COMMAND_DOES_VEHICLE_EXIST, h);
            const bool driver = !world.m_Peds.m_Peds.Contains(car.driver) &&
                                engine.ExecuteCommand(sa::COMMAND_DOES_CHAR_EXIST, car.driver);
            const bool taken = world.m_Vehicles.m_Cars.Contains(h);
            bool occupied = true;
            if (exists)
            {
                car.position = world.GetPosition(h, true);
                if (area && (!area->vehicles || !area->Contains(car.position)))
                {
                    ++it;
                    continue;
                }
                engine.ExecuteCommand(sa::COMMAND_GET_DRIVER_OF_CAR, h, sa::tScriptOutput{0});
                const int current = engine.GetResult();
                engine.ExecuteCommand(sa::COMMAND_GET_NUMBER_OF_PASSENGERS, h, sa::tScriptOutput{0});
                occupied = engine.GetResult() != 0 || current != car.driver || !driver ||
                           (!clear && (engine.ExecuteCommand(sa::COMMAND_IS_CAR_DEAD, h) ||
                                       engine.ExecuteCommand(sa::COMMAND_IS_CHAR_DEAD, car.driver)));
                if (!taken && !occupied && !clear &&
                    (Distance(car.position, m_Centre) < (car.boat ? 200.f : 150.f) || Visible(car.position)))
                {
                    Drive(world, h, car, dt);
                    ++it;
                    continue;
                }
            }
            if (driver)
                engine.ExecuteCommand(occupied || taken ? sa::COMMAND_MARK_CHAR_AS_NO_LONGER_NEEDED
                                                        : sa::COMMAND_DELETE_CHAR,
                                      car.driver);
            if (exists && !taken)
                engine.ExecuteCommand(occupied ? sa::COMMAND_MARK_CAR_AS_NO_LONGER_NEEDED : sa::COMMAND_DELETE_CAR,
                                      h);
            it = m_Cars.erase(it);
            ++m_Counts.released;
        }
    }

    void CPopulation::Service(CWorld& world)
    {
        if ((m_nTime >> 12) == m_nServiceTick)
            return;
        m_nServiceTick = m_nTime >> 12;
        if (!m_bServices || m_nWanted >= 4)
            return;
        // SLUS 43BE00 checks available incidents each 4096 ms. Read SA's
        // live managers and leave treatment and extinguishing to the engine.
        tSpawn r;
        using namespace sa::addr;
        auto manager = *reinterpret_cast<void**>(AccidentManager);
        if (manager && m_nTime - m_nAmbulance >= 30000 && !CountType(true, 16) &&
            reinterpret_cast<int(__thiscall*)(void*)>(NumberOfFreeAccidents)(manager) >= 2)
        {
            auto accident = reinterpret_cast<void**(__thiscall*)(void*, const CVector&, bool)>(
                NearestFreeAccident)(manager, m_Centre, false);
            if (accident && *accident)
            {
                int handle = reinterpret_cast<int(__cdecl*)(void*)>(GetPedReference)(*accident);
                if (handle > 0 && world.m_ScriptEngine.ExecuteCommand(sa::COMMAND_DOES_CHAR_EXIST, handle))
                {
                    r.incident = world.GetPosition(handle);
                    r.car = 227;
                    r.type = 16;
                }
            }
        }
        if (r.car < 0 && m_nTime - m_nFire >= 35000 && !CountType(true, 17))
        {
            unsigned count = 0;
            float nearest = std::numeric_limits<float>::max();
            for (unsigned i = 0; i < FireCount; ++i)
            {
                const auto fire = reinterpret_cast<const u8*>(FireManager + i * FireStride);
                if ((fire[0] & 11) != 1)
                    continue;
                ++count;
                if (!*reinterpret_cast<const uintptr_t*>(fire + FireEntity))
                    continue;
                CVector pos = *reinterpret_cast<const CVector*>(fire + FirePosition);
                if (auto d = Distance(m_Centre, pos); d < nearest)
                {
                    nearest = d;
                    r.incident = pos;
                }
            }
            if (count >= 3 && nearest < std::numeric_limits<float>::max())
            {
                r.car = 194;
                r.type = 17;
            }
        }
        if (r.car < 0 || !PickPoint(world, r, false))
            return;
        r.ped = world.m_PathFind.ChooseDriver(0, r.car, m_nSeed);
        Request(world, r);
        if (r.type == 16)
            m_nAmbulance = m_nTime;
        else
            m_nFire = m_nTime;
    }

    void CPopulation::Clear(CWorld& world)
    {
        if (!m_bActive)
            return;
        Release(world);
        Update(world, 0, true);
        m_bActive = false;
        for (auto& list : m_Nearby)
            list.clear();
    }

    void CPopulation::Process(CWorld& world, CVector centre, unsigned dt)
    {
        auto& engine = world.m_ScriptEngine;
        const auto& paths = world.m_PathFind;
        const auto& tables = paths.Data();
        m_nTime = *reinterpret_cast<const u32*>(sa::addr::TimeInMilliseconds);
        m_Centre = centre;
        if (!m_bActive)
        {
            m_bActive = true;
            m_nNext = m_nTime;
            m_nSeed = 1 + (m_nTime % 2147483646u);
        }
        engine.ExecuteCommand(sa::COMMAND_STORE_WANTED_LEVEL, world.m_Player.m_nPlayer, sa::tScriptOutput{0});
        m_nWanted = m_bIgnorePolice ? 0 : std::clamp(engine.GetResult(), 0, 6);
        Update(world, dt, false);
        if (m_Request.ped >= 0)
        {
            bool loaded = true;
            for (int model : m_Request.models)
                if (model >= 0 && !engine.ExecuteCommand(sa::COMMAND_HAS_MODEL_LOADED, model))
                    loaded = false;
            if (!loaded && m_nTime - m_Request.requested < 2500)
                return;
            if (loaded)
            {
                if ((m_Request.car >= 0 ? m_fCarDensity : m_fPedDensity) > 0.f &&
                    (!m_Request.boat || world.m_Zones.m_bGenerateBoats))
                    Create(world);
            }
            else
                ++m_Counts.failures;
            Release(world);
        }
        if (m_nTime < m_nNext)
            return;
        m_nNext = m_nTime + 100;
        engine.ExecuteCommand(sa::COMMAND_GET_TIME_OF_DAY, sa::tScriptOutput{0}, sa::tScriptOutput{1});
        m_nHour = engine.GetResult();
        auto info = world.m_Zones.PopulationAt(centre, m_nHour);
        const float carTarget = std::min(float(tables.carLimit), info[0] * tables.carMultiplier * m_fCarDensity);
        const float pedTarget =
            std::min(float(tables.pedLimit), (info[24] + info[0]) * tables.pedMultiplier * m_fPedDensity);
        if (m_Cars.size() >= tables.carLimit && m_Walkers.size() >= tables.pedLimit)
            return;
        Refresh(paths);
        if (m_Cars.size() < tables.carLimit && m_fCarDensity > 0.f)
            Service(world);
        if (m_Request.ped >= 0)
            return;
        const bool pedFirst = paths.Draw(m_nSeed, 2) != 0;
        for (bool walker : {pedFirst, !pedFirst})
        {
            if (walker ? m_Walkers.size() >= pedTarget : m_Cars.size() >= carTarget)
                continue;
            for (int attempt = 0; attempt < (walker ? 1 : 6); ++attempt)
            {
                tSpawn r;
                if (PickPoint(world, r, walker) && PickModels(world, r, walker))
                {
                    Request(world, r);
                    if (m_Request.ped >= 0)
                        return;
                }
            }
        }
    }
} // namespace stories
