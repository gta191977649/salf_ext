#include "Entities/Vehicle.h"
#include "World/World.h"
namespace stories
{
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
        using namespace sa::addr;
        auto car = reinterpret_cast<u8*(__cdecl*)(int)>(GetVehicle)(handle);
        if (!car)
            return;
        if (world.m_Vehicles.m_Boats.contains(handle))
        {
            world.m_ScriptEngine.ExecuteCommand(sa::COMMAND_BOAT_GOTO_COORDS, handle, to.x, to.y, to.z);
            return;
        }
        // SA's native GOTO controller selects the path, mission, steering and
        // physics status. Keep a script-issued temporary action across rejoining.
        const auto action = car[VehicleTempAction];
        if (car[VehicleCarMission])
            world.m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_CAR_MISSION, handle, 0);
        // CAutoPilot::bCantGoAgainstTraffic is passed as sameLaneOnly to
        // DoPathSearch when the destination mission joins the road network.
        car[VehicleRouteFlags] |= 0x40;
        car[VehicleCruiseSpeed] = u8(std::clamp(cruise, 1.f, 255.f));
        const auto control = accurate ? DriveAccurate : (to - here).GetLength() <= directDistance ? DriveStraight : DriveTo;
        using GoTo = float(__cdecl*)(void*, const CVector&, int, bool);
        reinterpret_cast<GoTo>(control)(car, to, car[VehicleDrivingStyle], false);
        car[VehicleTempAction] = action;
        world.m_Scripts.m_Log << "ROUTE vehicle=" << handle << " native=" << int(car[VehicleCarMission])
                              << " destination=" << to.x << "," << to.y << "," << to.z << "\n";
    }

    bool CVehicle::StartCruise(CWorld& world, int handle)
    {
        using namespace sa::addr;
        auto car = reinterpret_cast<u8*(__cdecl*)(int)>(GetVehicle)(handle);
        if (!car || m_Boats.contains(handle))
            return false;
        const int type = *reinterpret_cast<int*>(car + VehicleType);
        if (type != 0 && type != 2 && type != 9 && type != 10)
            return false;
        auto& route = m_Routes[handle];
        if (route.cruising && car[VehicleCarMission] == 1)
            return true;
        route.here = world.GetPosition(handle, true);
        if (world.m_PathFind.Nearest(route.here, false, false, route.useClosedRoads) == CPathFind::Invalid)
            return false;
        reinterpret_cast<void(__cdecl*)(void*)>(JoinRoadSystem)(car);
        world.m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_CAR_MISSION, handle, 1);
        route.moving = route.cruising = car[VehicleCarMission] == 1;
        return route.moving;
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
            if (!path.moving || !world.IsVehicleValid(h))
                continue;
            const auto car = reinterpret_cast<u8*(__cdecl*)(int)>(sa::addr::GetVehicle)(h);
            if (!car)
                continue;
            path.here = world.GetPosition(h, true);
            const auto& velocity = *reinterpret_cast<const CVector*>(car + sa::addr::MoveSpeedOffset);
            path.speed = std::hypot(velocity.x, velocity.y) * 50.f;
            const auto mission = car[sa::addr::VehicleCarMission];
            if (path.cruising ? mission != 1 : (mission == 0 || mission == 11))
                path.moving = path.cruising = false;
        }
    }
} // namespace stories
