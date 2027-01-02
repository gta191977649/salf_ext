#include "Entities/Vehicle.h"
#include "World/World.h"
namespace stories
{
    bool CVehicle::IsValid(sa::CScriptEngine& sa, int h) const
    {
        return m_Cars.Contains(h) && sa.ExecuteCommand(sa::COMMAND_DOES_VEHICLE_EXIST, h);
    }

    int CVehicle::GetPassenger(int handle, int seat)
    {
        using namespace sa::addr;
        // SA US 1.0 0432 passes even an empty slot to the ped pool at 0x489EEB.
        // VCS 029A returns -1 before requesting a reference for an empty seat.
        constexpr unsigned seats = (VehiclePassengerCount - VehiclePassengers) / sizeof(void*);
        if (unsigned(seat) >= seats)
            return -1;
        const auto* car = reinterpret_cast<const u8*(__cdecl*)(int)>(GetVehicle)(handle);
        if (!car)
            return -1;
        const auto* ped = reinterpret_cast<const u8* const*>(car + VehiclePassengers)[seat];
        return ped ? reinterpret_cast<int(__cdecl*)(const void*)>(GetPedReference)(ped) : -1;
    }

    int CVehicle::ConsumeDamageVehicle(sa::CScriptEngine& engine, int handle) const
    {
        using namespace sa::addr;
        const auto resolve = reinterpret_cast<const u8*(__cdecl*)(int)>(GetVehicle);
        const auto* car = IsValid(engine, handle) ? resolve(handle) : nullptr;
        if (!car)
            return -1;
        // SLUS-21423 0x250568 reads the last damage source once, even if
        // several bodies are still touching the vehicle on the next frame.
        const auto* source = *reinterpret_cast<const u8* const*>(car + VehicleLastDamageEntity);
        if (!source)
            return -1;
        engine.ExecuteCommand(sa::COMMAND_CLEAR_CAR_LAST_DAMAGE_ENTITY, handle);
        // The source may be a ped or a prop. Only return a live vehicle
        // reference, without dereferencing a stale or non-vehicle pointer.
        const auto* pool = *reinterpret_cast<const u8* const*>(VehiclePool);
        if (!pool || source == car)
            return -1;
        const auto* flags = *reinterpret_cast<const u8* const*>(pool + PoolFlags);
        const auto count = *reinterpret_cast<const unsigned*>(pool + PoolCapacity);
        for (unsigned i = 0; flags && count <= 65535 && i < count; ++i)
        {
            if (flags[i] & 0x80)
                continue;
            const int ref = int(i << 8) | flags[i];
            if (resolve(ref) == source)
                return ref;
        }
        return -1;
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
        world.m_ModelInfo.UpdateVehicles(&world.m_Radio);
        CBoat::TryBoard(world);
        // SA stores per-frame contacts. 03A4 consumes the latest vehicle hit
        // once, even if the VCS thread was asleep on the collision frame.
        for (auto [handle, owner] : m_Cars.Entries())
        {
            auto car = reinterpret_cast<u8*(__cdecl*)(int)>(sa::addr::GetVehicle)(handle);
            if (!car)
            {
                m_LastCollision.erase(handle);
                m_TankDetonators.erase(handle);
                continue;
            }
            // Converted tanks have title-owned model IDs. Run the native
            // speed and collision checks on vehicles armed by the script.
            if (m_TankDetonators.contains(handle))
                reinterpret_cast<void(__thiscall*)(void*)>(sa::addr::BlowUpCarsInPath)(car);
            // Keep collision near live SCM cars just as SA does in CColStore::LoadCollision.
            // This is a per-frame request. Removing the handle releases it automatically.
            const auto matrix = *reinterpret_cast<const u8**>(car + 0x14);
            const auto& point = *reinterpret_cast<const CVector*>(matrix ? matrix + 0x30 : car + 4);
            reinterpret_cast<void(__cdecl*)(const CVector&, int)>(sa::addr::SetCollisionRequired)(
                point, car[sa::addr::EntityAreaOffset]);
            if (world.IsLcs())
                continue;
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
