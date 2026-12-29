#include "Entities/Vehicle.h"
#include "World/World.h"
namespace stories
{
    namespace
    {
        // SA 1.0 US eVehicleType. All four supported VCS road chassis
        // use CVehicle's autopilot and physical speed, including riders.
        bool UsesRoadRoute(const u8* vehicle)
        {
            const int type = *reinterpret_cast<const int*>(vehicle + sa::addr::VehicleType);
            return type == 0 || type == 2 || type == 9 || type == 10;
        }

        struct tRouteHit
        {
            CVector position;
            float padding;
            CVector normal;
            u8 material[16];
        };
        static_assert(sizeof(tRouteHit) == 0x2C && offsetof(tRouteHit, normal) == 0x10);

        // Test the physical driving corridor without modifying the PS2 path,
        // its script-visible nodes or the destination. A ramp is traversable
        // from its slope, but a vertical end needs lateral clearance.
        CVector SteerPastObjects(CVehicle::tRoute& route, CVector delta, unsigned dt)
        {
            const auto project = [](CVector a, CVector b) { return a.x * b.x + a.y * b.y; };
            if (route.avoiding)
            {
                auto offset = route.clearancePoint - route.here;
                offset.z = 0.f;
                if (project(offset, route.clearanceAxis) > 1.f)
                    return offset;
                route.avoiding = false;
            }
            if (route.probeDelay > dt)
            {
                route.probeDelay -= dt;
                return delta;
            }
            route.probeDelay = 90;
            const float length = std::hypot(delta.x, delta.y);
            if (length < 4.f)
                return delta;
            auto axis = delta * (1.f / length);
            axis.z = 0.f;
            const CVector right{axis.y, -axis.x, 0.f};
            auto trace = reinterpret_cast<bool(__cdecl*)(const CVector&, const CVector&, tRouteHit*, u8**,
                bool, bool, bool, bool, bool, bool, bool, bool)>(sa::addr::ProcessLineOfSight);
            const auto clear = reinterpret_cast<bool(__cdecl*)(const CVector&, const CVector&, bool, bool,
                bool, bool, bool, bool, bool)>(sa::addr::GetIsLineOfSightClear);
            const float look = std::min(std::hypot(route.to.x - route.here.x, route.to.y - route.here.y),
                                        std::clamp(route.speed * 1.25f, 12.f, 30.f));
            for (float lateral : {0.f, .85f, -.85f})
            {
                const auto start = route.here + right * lateral;
                tRouteHit hit{};
                u8* obstacle = nullptr;
                if (!trace(start, start + axis * look, &hit, &obstacle, true, false, false, true, false,
                           false, false, false) || !obstacle || std::abs(hit.normal.z) > .45f)
                    continue;
                const float ahead = project(hit.position - start, axis);
                if (ahead < 1.f)
                    continue;
                for (float lane : {3.f, -3.f, 4.5f, -4.5f})
                {
                    const auto entry = route.here + axis * std::max(1.f, ahead - 5.f) + right * lane;
                    const auto exit = route.here + axis * (ahead + 7.f) + right * lane;
                    bool open = true;
                    for (float edge : {0.f, -1.f, 1.f})
                    {
                        const auto side = right * edge;
                        if (!clear(route.here + side, entry + side, true, false, false, true, true, false, false) ||
                            !clear(entry + side, exit + side, true, false, false, true, true, false, false))
                        {
                            open = false;
                            break;
                        }
                    }
                    if (!open)
                        continue;
                    route.avoiding = true;
                    route.clearanceAxis = axis;
                    route.clearancePoint = exit;
                    return entry - route.here;
                }
            }
            return delta;
        }
    } // namespace

    bool CVehicle::IsValid(sa::CScriptEngine& sa, int h) const
    {
        return m_Cars.Contains(h) && sa.ExecuteCommand(sa::COMMAND_DOES_VEHICLE_EXIST, h);
    }

    static bool FindParkingSpot(CWorld& world, int model, CVector& position, float& heading)
    {
        auto& engine = world.m_ScriptEngine;
        const int actor = world.m_Player.m_nActor;
        const auto origin = world.GetPosition(actor);
        engine.ExecuteCommand(sa::COMMAND_GET_CHAR_HEADING, actor, sa::tScriptOutput{0});
        heading = engine.GetFloatResult(0) + 90.f;
        const float angle = heading * .01745329252f;
        const CVector forward{-std::sin(angle), std::cos(angle), 0.f};
        const CVector right{forward.y, -forward.x, 0.f};

        // Use the loaded model's bounds so larger vehicles have more room.
        engine.ExecuteCommand(sa::COMMAND_GET_MODEL_DIMENSIONS, model, sa::tScriptOutput{0}, sa::tScriptOutput{1},
                              sa::tScriptOutput{2}, sa::tScriptOutput{3}, sa::tScriptOutput{4}, sa::tScriptOutput{5});
        const float halfWidth = std::max(-engine.GetFloatResult(0), engine.GetFloatResult(3)) + .35f;
        const float halfLength = std::max(-engine.GetFloatResult(1), engine.GetFloatResult(4)) + .35f;
        const float radius = std::max(halfLength, halfWidth);
        if (!std::isfinite(radius) || radius <= 0.f)
            return false;
        const float distance = std::max(7.f, radius + 4.f);
        const bool boat = engine.ExecuteCommand(sa::COMMAND_IS_THIS_MODEL_A_BOAT, model);
        const auto clear = reinterpret_cast<bool(__cdecl*)(const CVector&, const CVector&, bool, bool, bool,
            bool, bool, bool, bool)>(sa::addr::GetIsLineOfSightClear);
        for (const auto& direction : {right, forward, forward * -1.f, right * -1.f, right * 1.7f})
        {
            const auto target = origin + direction * distance;
            const float x = target.x, y = target.y, z = target.z;
            bool found = false;
            const float ground = reinterpret_cast<float(__cdecl*)(float, float, float, bool*, u8**)>(
                sa::addr::FindGroundZFor3DCoord)(x, y, z + 2.f, &found, nullptr);
            float water = 0.f;
            const bool wet = reinterpret_cast<bool(__cdecl*)(float, float, float, float&, u8, CVector*)>(
                                 sa::addr::GetWaterLevel)(x, y, z, water, 0, nullptr) && (!found || water > ground);
            const float base = wet ? water : ground;
            if (boat != wet || (!wet && !found) || std::abs(base - z) > 4.f)
                continue;
            // Check both the path from the player and the vehicle footprint.
            const CVector centre{x, y, base + 1.f};
            const auto length = forward * halfLength, width = right * halfWidth;
            if (!clear(origin, centre, true, false, false, true, true, false, false) ||
                !clear(centre - length - width, centre + length + width, true, true, true, true, true, false, false) ||
                !clear(centre - length + width, centre + length - width, true, true, true, true, true, false, false))
                continue;
            if (engine.ExecuteCommand(sa::COMMAND_IS_AREA_OCCUPIED, x - radius, y - radius, base + .25f,
                                      x + radius, y + radius, base + 3.f, 0, 1, 1, 1, 0))
                continue;
            position = {x, y, base + .15f};
            return true;
        }
        return false;
    }

    const char* CVehicle::SpawnForPlayer(CWorld& world, int saModel, int& handle)
    {
        handle = -1;
        const int actor = world.m_Player.m_nActor;
        if (!world.m_bHandedOff || world.m_CutsceneMgr.m_bPlaying || !world.m_Player.m_bSpawned ||
            !world.IsPedValid(actor) || world.m_nArea != 0)
            return "Take control of the player outdoors before spawning a vehicle.";
        if (saModel < 400 || saModel > 611)
            return "No installed vehicle for that model.";

        // SA 1.0 CPool slot flags use bit 7 for free slots. Leave room for
        // script and traffic allocations even after repeated console requests.
        auto* pool = *reinterpret_cast<u8**>(sa::addr::VehiclePool);
        if (!pool)
            return "Vehicle pool unavailable.";
        const auto* flags = *reinterpret_cast<u8**>(pool + 4);
        const auto capacity = *reinterpret_cast<u32*>(pool + 8);
        if (!flags || std::count_if(flags, flags + capacity, [](u8 flag) { return flag & 0x80; }) <= 8)
            return "Vehicle pool nearly full.";

        auto& engine = world.m_ScriptEngine;
        CVector position;
        float heading = 0.f;
        const bool request = !engine.ExecuteCommand(sa::COMMAND_HAS_MODEL_LOADED, saModel);
        if (request)
        {
            engine.ExecuteCommand(sa::COMMAND_REQUEST_MODEL, saModel);
            engine.ExecuteCommand(sa::COMMAND_LOAD_ALL_MODELS_NOW);
        }
        const bool loaded = engine.ExecuteCommand(sa::COMMAND_HAS_MODEL_LOADED, saModel);
        const bool clear = loaded && FindParkingSpot(world, saModel, position, heading);
        if (clear)
        {
            engine.ExecuteCommand(sa::COMMAND_CREATE_CAR, saModel, position.x, position.y, position.z,
                                  sa::tScriptOutput{0});
            handle = engine.GetResult();
        }
        if (request && !world.m_MissionModels.contains(saModel))
            engine.ExecuteCommand(sa::COMMAND_MARK_MODEL_AS_NO_LONGER_NEEDED, saModel);
        if (loaded && !clear)
            return "No clear spawn point nearby. Try an open area or the waterfront for boats.";
        if (handle <= 0 || !engine.ExecuteCommand(sa::COMMAND_DOES_VEHICLE_EXIST, handle))
            return "Vehicle could not be loaded or created.";

        world.m_ModelInfo.ApplyHandling(handle);
        engine.ExecuteCommand(sa::COMMAND_SET_CAR_HEADING, handle, heading);
        engine.ExecuteCommand(sa::COMMAND_LOCK_CAR_DOORS, handle, 1);
        // Treat it like a parked car. A real STORE_CAR_CHAR_IS_IN will acquire
        // the handle if SCM ever needs it. No mission owns this allocation.
        engine.ExecuteCommand(sa::COMMAND_MARK_CAR_AS_NO_LONGER_NEEDED, handle);
        return nullptr;
    }

    void CVehicle::tRoute::Rebuild(CWorld& world, int handle)
    {
        avoiding = false;
        next = probeDelay = 0;
        nodes.clear();
        scriptNodes.clear();
        if (!world.m_Vehicles.m_Boats.contains(handle) && (to - here).GetLength() > directDistance)
        {
            scriptNodes = world.m_PathFind.FindRoute(here, to, useClosedRoads, &nodes);
            world.m_Scripts.m_Log << "ROUTE vehicle=" << handle << " nodes=" << nodes.size() << " destination="
                                  << to.x << "," << to.y << "," << to.z << "\n";
        }
        straight = nodes.empty() || CPathFind::IsStraightRoute(here, to, nodes);
    }

    bool CVehicle::StartCruise(CWorld& world, int handle)
    {
        auto car = reinterpret_cast<u8*(__cdecl*)(int)>(sa::addr::GetVehicle)(handle);
        if (!car || !UsesRoadRoute(car))
            return false;
        auto matrix = *reinterpret_cast<const u8**>(car + 0x14);
        if (!matrix)
            return false;
        auto [entry, added] = m_Routes.try_emplace(handle);
        auto& path = entry->second;
        if (added)
            path.cruise = car[sa::addr::VehicleCruiseSpeed];
        if (path.moving && path.cruising)
            return true;
        const auto at = world.GetPosition(handle, true);
        auto nodes = world.m_PathFind.FindCruiseRoute(at, *reinterpret_cast<const CVector*>(matrix + 0x10),
                                                      path.useClosedRoads);
        if (nodes.empty())
            return false;
        world.m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_CAR_MISSION, handle, 0);
        const auto& speed = *reinterpret_cast<CVector*>(car + sa::addr::MoveSpeedOffset);
        path.speed = std::hypot(speed.x, speed.y) * 50.f;
        path.scriptNodes.clear();
        path.nodes = std::move(nodes);
        path.here = at;
        path.to = path.nodes.back();
        path.next = path.probeDelay = 0;
        path.avoiding = path.straight = false;
        path.driver = -1;
        path.moving = path.cruising = true;
        world.m_Scripts.m_Log << "CRUISE vehicle=" << handle << " pos=" << at.x << "," << at.y
                              << " next=" << path.nodes.front().x << "," << path.nodes.front().y
                              << " speed=" << path.speed << " limit=" << path.cruise << "\n";
        return true;
    }

    void CVehicle::tFlight::Step(CVector position, float step)
    {
        // SLUS-21590 0x43A72C..0x43AA60. Both games use velocity per
        // 1/50 second. The script supplies an absolute Z, even over water.
        const auto delta = target - position;
        const float range = std::hypot(delta.x, delta.y);
        const float scale = range > 100.f ? 1.f : range > 75.f ? .7f : range > 10.f ? .4f : .2f;
        const float speed = cruise * scale;
        const float decay = std::pow(.997f, step);
        velocity.x *= decay;
        velocity.y *= decay;
        const float dx = (range > 0.f ? delta.x / range * speed : 0.f) - velocity.x;
        const float dy = (range > 0.f ? delta.y / range * speed : 0.f) - velocity.y;
        const float change = std::hypot(dx, dy);
        const float limit = .002f * step * (range < 5.f ? .2f : 1.f);
        const float fraction = change > limit ? limit / change : 1.f;
        velocity.x += dx * fraction;
        velocity.y += dy * fraction;

        const float dz = delta.z * .01f - velocity.z;
        const float fall = .001f * step;
        velocity.z += std::abs(dz) < fall ? dz : dz < 0.f ? -fall : fall * 1.5f;
    }

    void CVehicle::Process(CWorld& world, unsigned dt)
    {
        world.m_ModelInfo.UpdateVehicles();
        // SA stores per-frame contacts. 03A4 consumes the latest vehicle hit
        // once, even if the VCS thread was asleep on the collision frame.
        for (auto [handle, owner] : m_Cars.Entries())
        {
            auto car = reinterpret_cast<u8*(__cdecl*)(int)>(sa::addr::GetVehicle)(handle);
            if (!car)
            {
                m_LastCollision.erase(handle);
                continue;
            }
            // Keep collision near live SCM cars just as SA does in CColStore::LoadCollision.
            // This is a per-frame request. Removing the handle releases it automatically.
            const auto matrix = *reinterpret_cast<const u8**>(car + 0x14);
            const auto& point = *reinterpret_cast<const CVector*>(matrix ? matrix + 0x30 : car + 4);
            reinterpret_cast<void(__cdecl*)(const CVector&, int)>(sa::addr::SetCollisionRequired)(
                point, car[sa::addr::EntityAreaOffset]);
            if (*reinterpret_cast<uint16_t*>(car + sa::addr::EntityModelOffset) == 530)
                world.m_Objects.ProcessForklift(world.m_ScriptEngine, car);
            auto hits = reinterpret_cast<u8**>(car + sa::addr::CollidedEntitiesOffset);
            for (int i = 0; i < std::min<int>(car[sa::addr::NumCollidedOffset], 6); ++i)
            {
                auto entity = hits[i];
                if (!entity || (entity[sa::addr::EntityTypeOffset] & 7) != 2)
                    continue;
                const auto ref = reinterpret_cast<int(__cdecl*)(void*)>(sa::addr::GetVehicleRef)(entity);
                if (ref > 0 && ref != handle)
                    m_LastCollision[handle] = ref;
            }
        }
        for (auto& [h, path] : m_Routes)
        {
            if (path.flight)
            {
                using namespace sa::addr;
                auto* car = reinterpret_cast<u8*(__cdecl*)(int)>(GetVehicle)(h);
                // Keep SA in charge of orientation, rotor spin, contacts and damage.
                // Stop at a task change, player takeover or loss of the aircraft.
                if (!car || *reinterpret_cast<int*>(car + VehicleSubType) != 3 ||
                    car[VehicleCarMission] != 20 || (car[EntityTypeOffset] >> 3) != 3)
                    path.flight.reset();
                else
                {
                    auto& speed = *reinterpret_cast<CVector*>(car + MoveSpeedOffset);
                    // SA also registers attached props as contacts. Only an
                    // external impact should reset the script's flight velocity.
                    const auto hits = reinterpret_cast<u8**>(car + CollidedEntitiesOffset);
                    const auto count = std::min<int>(car[NumCollidedOffset], 6);
                    const bool impact = std::any_of(hits, hits + count, [car](const u8* other)
                    {
                        if (!other)
                            return false;
                        const auto type = other[EntityTypeOffset] & 7;
                        return type < 2 || type > 4 || *reinterpret_cast<u8* const*>(other + AttachedToOffset) != car;
                    });
                    if (impact || *reinterpret_cast<float*>(car + HeliRotorSpeed) < .15f)
                        path.flight->velocity = speed;
                    else
                    {
                        path.flight->Step(world.GetPosition(h, true), *reinterpret_cast<const float*>(TimeStep));
                        speed = path.flight->velocity;
                    }
                    continue;
                }
            }
            if ((path.moving || path.ownsForwardAction) && world.IsVehicleValid(h))
                ProcessRoute(world, dt, h, path, false);
        }
    }

    void CVehicle::ProcessRoute(CWorld& world,unsigned dt,int h,tRoute& path,bool ambient)
    {
        auto entity = reinterpret_cast<u8*(__cdecl*)(int)>(sa::addr::GetVehicle)(h);
        if (!entity)
            return;
        const auto action = entity[sa::addr::VehicleTempAction];
        constexpr int goForward = 9; // SA TEMPACT_GOFORWARD
        if (action && !(path.ownsForwardAction && action == goForward))
        {
            // Braking, reversing and swerving are physical actions. Do not
            // advance a virtual car through a roadblock during the action.
            path.ownsForwardAction = false;
            path.here = world.GetPosition(h, true);
            world.m_ScriptEngine.ExecuteCommand(sa::COMMAND_GET_CAR_SPEED, h, sa::tScriptOutput{0});
            path.speed = world.m_ScriptEngine.GetFloatResult(0);
            return;
        }
        if (path.moving && (path.cruising || !ambient))
        {
            auto& engine = world.m_ScriptEngine;
            engine.ExecuteCommand(sa::COMMAND_GET_DRIVER_OF_CAR, h, sa::tScriptOutput{0});
            const auto driver = engine.GetResult();
            // Empty vehicles and player cars under script control can follow a route.
            // Release the task on a driver change or when SCM returns control.
            // A promoted ambient car can retain its original driver without
            // the script taking a separate reference to the pedestrian.
            const bool occupied = driver > 0 && engine.ExecuteCommand(sa::COMMAND_DOES_CHAR_EXIST, driver);
            const bool manual = occupied && driver == world.m_Player.m_nActor &&
                                engine.ExecuteCommand(sa::COMMAND_IS_PLAYER_CONTROL_ON, world.m_Player.m_nPlayer);
            if ((path.driver > 0 && driver != path.driver) || (path.cruising && !occupied) || manual ||
                (occupied && engine.ExecuteCommand(sa::COMMAND_IS_CHAR_DEAD, driver)) ||
                engine.ExecuteCommand(sa::COMMAND_IS_CAR_DEAD, h))
            {
                path.moving = path.cruising = false;
                if (path.ownsForwardAction && action == goForward)
                    engine.ExecuteCommand(sa::COMMAND_SET_CAR_TEMP_ACTION, h, 0, 0);
                path.ownsForwardAction = false;
                return;
            }
            if (occupied)
                path.driver = driver;
        }
        const bool wasMoving = path.moving;
        const bool routed = !path.nodes.empty();
        auto& velocity = *reinterpret_cast<CVector*>(entity + sa::addr::MoveSpeedOffset);
        if (routed)
        {
            // Steer from the measured position. A collision must not let
            // a virtual waypoint advance ahead of the physical car.
            path.here = world.GetPosition(h, true);
            path.speed = std::min(path.speed, std::hypot(velocity.x, velocity.y) * 50.f + .6f);
            while (path.next < path.nodes.size())
            {
                auto offset = path.nodes[path.next] - path.here;
                if (std::hypot(offset.x, offset.y) > std::clamp(path.speed * .35f, 3.f, 6.f))
                    break;
                ++path.next;
            }
        }
        if (path.cruising && path.moving && path.next > 0 && path.next + 2 >= path.nodes.size())
        {
            path.cruising = false;
            if (!StartCruise(world, h))
                path.moving = false;
        }
        // Keep advancing the original node list for script queries, even
        // when steering straight towards the destination in the same lane.
        auto delta = (!path.straight && path.next < path.nodes.size() ? path.nodes[path.next] : path.to) -
                     path.here;
        if (routed)
        {
            delta.z = 0.f;
            if (wasMoving && UsesRoadRoute(entity))
                delta = SteerPastObjects(path, delta, dt);
        }
        // Look ahead through short junction edges. At a sharp turn the
        // next waypoint may only be a few metres past the corner.
        float cruise = path.cruise, acceleration = 3.f, brake = 6.f;
        if (path.cruising || ambient)
        {
            const auto& models = world.m_ModelInfo.m_Vehicles;
            auto model = models.find(*reinterpret_cast<const uint16_t*>(entity + sa::addr::EntityModelOffset));
            if (model != models.end())
            {
                const auto& handling = model->second.handling;
                cruise = std::min(cruise, handling.maxSpeed * 50.f);
                acceleration = handling.acceleration * 2500.f;
                brake = handling.brake * 2500.f;
            }
        }
        float ahead = std::hypot(delta.x, delta.y);
        for (size_t i = path.next; !path.straight && i < path.nodes.size() && ahead < 60.f; ++i)
        {
            const auto edge = (i + 1 < path.nodes.size() ? path.nodes[i + 1] : path.to) - path.nodes[i];
            const float length = std::hypot(edge.x, edge.y);
            const float dot = delta.x * edge.x + delta.y * edge.y;
            if (length > .1f && dot < .8f * length * std::hypot(delta.x, delta.y))
            {
                cruise = std::min(cruise, std::sqrt(36.f + 2.f * brake * std::max(0.f, ahead - 5.f)));
                break;
            }
            ahead += length;
        }
        path.speed += std::clamp(cruise - path.speed, -brake * .001f * dt, acceleration * .001f * dt);
        float d = delta.GetLength(), step = dt * path.speed * .001f;
        if (!wasMoving || d <= step || d < (routed ? 1.f : .001f))
        {
            if (wasMoving && !path.straight && path.next < path.nodes.size())
                path.here = path.nodes[path.next++];
            else
            {
                if (wasMoving)
                    path.here = path.to;
                path.moving = false;
            }
        }
        else if (!routed)
            path.here = path.here + delta * (step / d);
        // 004A is a driving target, including on hills. Interpolating
        // target Z and teleporting the vehicle every frame disables wheel
        // rotation and makes the chassis float above the actual road.
        // Guide horizontal speed only. SA owns suspension, Z and pitch.
        // SA's MISSION_NONE applies the handbrake even to a moving car.
        // Give the driver a short forward action only while the route owns
        // movement. Never replace a different temporary action from SCM.
        bool drive = path.moving && path.speed > 0.f && !entity[sa::addr::VehicleCarMission] &&
                     UsesRoadRoute(entity);
        if (action != goForward)
            path.ownsForwardAction = false;
        if (drive && !action)
        {
            world.m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_CAR_TEMP_ACTION, h, goForward, 250);
            path.ownsForwardAction = true;
        }
        else if (!drive && path.ownsForwardAction)
        {
            world.m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_CAR_TEMP_ACTION, h, 0, 0);
            path.ownsForwardAction = false;
        }
        if (!wasMoving)
            return;
        const auto error = routed ? CVector{} : path.here - world.GetPosition(h, true);
        auto forward = path.moving && d > .001f ? delta * (path.speed / d) : CVector{};
        velocity.x = (forward.x + std::clamp(error.x * 5.f, -3.f, 3.f)) * .02f;
        velocity.y = (forward.y + std::clamp(error.y * 5.f, -3.f, 3.f)) * .02f;
        // Bound yaw as well as lateral drift. The next script command
        // may position a passenger relative to the rear of the vehicle.
        auto matrix = *reinterpret_cast<const u8**>(entity + 0x14);
        if (matrix && std::hypot(delta.x, delta.y) > .001f)
        {
            auto front = *reinterpret_cast<const CVector*>(matrix + 0x10);
            // Steer towards the correction. Forcing transverse velocity
            // directly into the tyres produces slip on short physics steps.
            float length = std::hypot(front.x, front.y);
            if (drive && length > .01f)
            {
                float speed = std::hypot(velocity.x, velocity.y);
                if (speed > .001f)
                {
                    delta = velocity;
                    velocity.x = front.x * speed / length;
                    velocity.y = front.y * speed / length;
                }
            }
            float yaw =
                std::atan2(front.x * delta.y - front.y * delta.x, front.x * delta.x + front.y * delta.y);
            if (routed && std::abs(yaw) > .3f)
            {
                // Reduce drive speed at tight corners, leaving suspension
                // and contact impulses on the vertical axis to SA.
                const float factor = std::clamp(1.f - std::abs(yaw) * .55f, .25f, 1.f);
                velocity.x *= factor;
                velocity.y *= factor;
            }
            reinterpret_cast<CVector*>(entity + sa::addr::TurnSpeedOffset)->z =
                std::clamp(.16f * yaw, -.03f, .03f);
        }
    }
} // namespace stories
