#include "Entities/Boat.h"
#include "World/World.h"
namespace stories
{
    // SA can finish a helicopter exit with an intact door still rotated.
    // Directly creating a seated ped bypasses the normal entry/close task.
    static void CloseBoardedHeliDoor(int vehicle, int actor)
    {
        using namespace sa::addr;
        auto* car = reinterpret_cast<u8*(__cdecl*)(int)>(GetVehicle)(vehicle);
        if (!car || *reinterpret_cast<const int*>(car + VehicleSubType) != 3)
            return;
        auto* ped = reinterpret_cast<u8*(__cdecl*)(int)>(GetPed)(actor);
        if (!ped)
            return;
        // Driver, front passenger, rear left, rear right. SA eCarNodes
        // and eDoors have different indices. Leave damaged doors alone.
        constexpr int nodes[] = {10, 8, 11, 9};
        for (int seat = 0; seat < 4; ++seat)
        {
            if (*reinterpret_cast<u8**>(car + VehicleDriver + seat * sizeof(void*)) != ped)
                continue;
            const int door = 2 + seat;
            if (car[AutomobileDoorStatus + door] == 0 &&
                reinterpret_cast<float(__thiscall*)(u8*, int)>(AutomobileDoorRatio)(car, door) > 0.f)
                reinterpret_cast<void(__thiscall*)(u8*, void*, int, int, float, bool)>(AutomobileOpenDoor)(
                    car, nullptr, nodes[seat], door, 0.f, false);
            return;
        }
    }

    bool CWorld::ProcessVehicleCommands(scm::CRunningScript& t, const scm::tScriptCommand& d)
    {
        auto& a = d.args;
        int h = a.empty() ? 0 : a[0].AsInt();
        auto I = [&](int i) { return a.at(i).AsInt(); };
        auto F = [&](int i) { return a.at(i).AsFloat(); };
        auto xyz = [&](int i) { return CVector{F(i), F(i + 1), F(i + 2)}; };
        auto test = [&](bool value) { t.UpdateCompareFlag(value, d.neg); };
        // SLUS-21590 0x2BEFE8 returns a pool index (including zero).
        // Keep SA's generation bits for native queries and owner cleanup only.
        auto nativeFire = [&](int slot)
        {
            if (!IsVcs())
                return slot;
            for (const auto& [ref, owner] : m_Fires.Entries())
                if ((ref & 0xffff) == slot)
                    return ref;
            return -1;
        };
        auto saveFire = [&](int i)
        {
            const int ref = m_ScriptEngine.GetResult();
            if (ref != -1)
            {
                // A new fire on a vehicle or ped can reuse its old slot.
                if (IsVcs())
                    m_Fires.Remove(nativeFire(ref & 0xffff));
                m_Fires.Register(ref, t.m_nOwnerId);
            }
            a[i].Set(IsVcs() && ref != -1 ? ref & 0xffff : ref);
        };
        auto savePed = [&](int i, int model)
        {
            int id = m_ScriptEngine.GetResult();
            Require(id > 0, "ped allocation");
            m_Peds.m_Peds.Register(id, t.m_nOwnerId);
            m_Peds.m_State[id].scriptType = I(1);
            m_ModelInfo.m_Elements.Bind({eElement::Ped, id}, I(2), model);
            if (IsLcs())
                CloseBoardedHeliDoor(h, id);
            a[i].Set(id);
        };
        switch (d.operation)
        {
        case scm::eOperation::RemoveCarFromMissionCleanupList:
            // SLUS 003D1F98 removes only the cleanup record (type 1).
            // Keep the handle and its mission status for later script use.
            if (!IsVehicleValid(h))
                return false;
            m_Vehicles.m_Cars.Register(h, 0);
            break;
        case scm::eOperation::SetCarVisible:
            if (!IsVehicleValid(h))
                return false;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_CAR_VISIBLE, h, int(I(1) != 0));
            break;
        case scm::eOperation::MakeVehicleInvisible:
        {
            // 0x3D8FC4 calls the same alpha setter as 04EE. SA advances
            // CVehicle::UpdateClumpAlpha on subsequent frames.
            auto car = IsVehicleValid(h) ? reinterpret_cast<u8*(__cdecl*)(int)>(sa::addr::GetVehicle)(h) : nullptr;
            auto clump = car ? *reinterpret_cast<void**>(car + 0x18) : nullptr;
            if (!clump)
                return false;
            reinterpret_cast<void(__cdecl*)(void*, int)>(sa::addr::SetClumpAlpha)(clump, 0);
            break;
        }
        case scm::eOperation::DamageCar:
        {
            auto car = IsVehicleValid(h) ? reinterpret_cast<u8*(__cdecl*)(int)>(sa::addr::GetVehicle)(h) : nullptr;
            if (!car || *reinterpret_cast<int*>(car + sa::addr::VehicleType) != 0)
                return false;
            // PS2 0x3D7270 leaves an already wrecked car, with no explosion.
            reinterpret_cast<void(__thiscall*)(void*, bool)>(sa::addr::SetTotalDamage)(car, false);
            auto& flags = car[sa::addr::EntityTypeOffset];
            flags = u8((flags & 7) | (sa::addr::StatusWrecked << 3));
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_CAR_HEALTH, h, 0);
            break;
        }
        case scm::eOperation::RemoveUpsidedownCarCheck:
            // Like LCS RemoveCarFromCheck, SA 0191 searches six entries by
            // handle (0x463910). Early cleanup can precede vehicle creation.
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_REMOVE_UPSIDEDOWN_CAR_CHECK, h);
            break;
        case scm::eOperation::UnknownCarDoorCommand2714:
        {
            // SLUS 0x3D9218 selects the damage slot and matching frame from
            // two tables. SA 0x495882 looks up the frame for POP_CAR_DOOR.
            constexpr int doors[] = {3, 5, 2, 4};
            if (!IsVehicleValid(h) || unsigned(I(1)) >= std::size(doors))
                return false;
            const auto car = reinterpret_cast<const u8*(__cdecl*)(int)>(sa::addr::GetVehicle)(h);
            if (!car)
                return false;
            const auto type = *reinterpret_cast<const int*>(car + sa::addr::VehicleType);
            if (type >= 0 && type <= 4)
                m_ScriptEngine.ExecuteCommand(sa::COMMAND_POP_CAR_DOOR, h, doors[I(1)], 0);
            break;
        }
        case scm::eOperation::ProcessCarOpenDoor:
        {
            // 0x3D7830 uses van_open clips 178 and 174 on nodes 9 and
            // 11 at ratio 1. SA 08A6 takes eDoors, not frame indices.
            if (!IsVehicleValid(h))
                return false;
            constexpr int rearRight = 5, rearLeft = 4;
            for (const int door : {rearRight, rearLeft})
                m_ScriptEngine.ExecuteCommand(sa::COMMAND_OPEN_CAR_DOOR_A_BIT, h, door, 1.f);
            break;
        }
        case scm::eOperation::PopCarBootUsingPhysics:
        {
            auto car = IsVehicleValid(h) ? reinterpret_cast<u8*(__cdecl*)(int)>(sa::addr::GetVehicle)(h) : nullptr;
            if (!car || *reinterpret_cast<int*>(car + sa::addr::VehicleType) != 0)
                return false;
            reinterpret_cast<void(__thiscall*)(void*)>(sa::addr::PopBootUsingPhysics)(car);
            break;
        }
        case scm::eOperation::GetCarRotation:
            if (!IsVehicleValid(h) || !a.at(1).ptr || !a.at(2).ptr || !a.at(3).ptr)
                return false;
            return ReadRotation(reinterpret_cast<u8*(__cdecl*)(int)>(sa::addr::GetVehicle)(h), d);
        case scm::eOperation::SetCarRotation:
        {
            if (!IsVehicleValid(h))
                return false;
            // SLUS-21590 0x3D7798 supplies Y, X, Z in degrees. Compose Z * X * Y
            // using half angles for the SA quaternion in x, y, z, w order.
            constexpr float half = .00872664626f;
            const float x = F(2) * half, y = F(1) * half, z = F(3) * half;
            if (!std::isfinite(x) || !std::isfinite(y) || !std::isfinite(z))
                return false;
            const float sx = std::sin(x), sy = std::sin(y), sz = std::sin(z);
            const float cx = std::cos(x), cy = std::cos(y), cz = std::cos(z);
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_VEHICLE_QUATERNION, h, cz * sx * cy - sz * cx * sy,
                                          cz * cx * sy + sz * sx * cy, sz * cx * cy + cz * sx * sy,
                                          cz * cx * cy - sz * sx * sy);
            break;
        }
        case scm::eOperation::RemoveCarBoot:
            if (!IsVehicleValid(h))
                return false;
            // SA boot index 1. Remove it without spawning a loose door.
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_POP_CAR_DOOR, h, 1, 1);
            break;
        case scm::eOperation::DamageCarBoot:
            if (!IsVehicleValid(h))
                return false;
            // SLUS-21590 uses door index 1, the boot in both engines.
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_DAMAGE_CAR_DOOR, h, 1);
            break;
        case scm::eOperation::Car:
        {
            if (!IsVehicleValid(h) || !IsVehicleValid(I(1)) || h == I(1))
                return false;
            const auto get = reinterpret_cast<void*(__cdecl*)(int)>(sa::addr::GetVehicle);
            // VCS 0042AFD8 and SA 0041C8A0 both select MISSION_RAMCAR_FARAWAY.
            m_Vehicles.m_Routes.erase(h);
            reinterpret_cast<void(__cdecl*)(void*, void*)>(sa::addr::TellCarToRamOtherCar)(get(h), get(I(1)));
            break;
        }
        case scm::eOperation::UnknownCarPathCoordCommand6291:
        {
            if (!IsVehicleValid(h) || I(1) < 0 || !m_Vehicles.m_Routes.contains(h) || !a[2].ptr || !a[3].ptr ||
                !a[4].ptr)
                return false;
            const auto& route = m_Vehicles.m_Routes.at(h);
            // Only this VCS script query needs the original centreline. The
            // physical vehicle follows CAutoPilot's route, including detours.
            const auto here = GetPosition(h, true);
            auto point = here;
            if (I(1) > 0)
            {
                const auto& traffic = m_Population.m_Traffic;
                const auto car = reinterpret_cast<u8*(__cdecl*)(int)>(sa::addr::GetVehicle)(h);
                if (route.cruising && car)
                {
                    const auto& ap = sa::CTraffic::AutoPilot(car);
                    const auto node = traffic.Node(I(1) == 1 ? ap.current : ap.next);
                    if (node)
                        point = {node->x / 8.f, node->y / 8.f, node->z / 8.f};
                }
                else
                {
                    const auto nodes = m_PathFind.FindRoute(here, route.to, route.useClosedRoads);
                    point = unsigned(I(1)) <= nodes.size() ? nodes[I(1) - 1] : route.to;
                }
            }
            a[2].Set(scm::SCRIPT_VAR::FromFloat(point.x));
            a[3].Set(scm::SCRIPT_VAR::FromFloat(point.y));
            a[4].Set(scm::SCRIPT_VAR::FromFloat(point.z));
            break;
        }
        case scm::eOperation::GiveCarAlarm:
        {
            auto car = IsVehicleValid(h) ? reinterpret_cast<u8*(__cdecl*)(int)>(sa::addr::GetVehicle)(h) : nullptr;
            if (!car)
                return false;
            // SLUS-21590 0x3D17C0 arms the alarm without starting the countdown.
            *reinterpret_cast<uint16_t*>(car + sa::addr::VehicleAlarmState) = 0xffff;
            break;
        }
        case scm::eOperation::GetRandomCarInAreaNoSave:
        case scm::eOperation::GetRandomCarOfTypeInAreaNoSave:
        case scm::eOperation::GetRandomAliveCarOfTypeInAreaNoSave:
        {
            const bool any = d.operation == scm::eOperation::GetRandomCarInAreaNoSave;
            const int filter = any ? -1 : I(4);
            const int model = filter < 0 ? -1 : m_ModelInfo.GetModelId(filter);
            auto& result = a.at(any ? 4 : 5);
            if (!result.ptr || (filter >= 0 && model < 0))
                return false;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_GET_RANDOM_CAR_OF_TYPE_IN_AREA_NO_SAVE, F(0), F(1), F(2),
                                          F(3), model, sa::tScriptOutput{0});
            int car = m_ScriptEngine.GetResult();
            if (car <= 0 || !m_ScriptEngine.ExecuteCommand(sa::COMMAND_DOES_VEHICLE_EXIST, car) ||
                (d.operation == scm::eOperation::GetRandomAliveCarOfTypeInAreaNoSave &&
                 m_ScriptEngine.ExecuteCommand(sa::COMMAND_IS_CAR_DEAD, car)))
                car = m_Population.FindCar(*this, F(0), F(1), F(2), F(3), model,
                                           d.operation == scm::eOperation::GetRandomAliveCarOfTypeInAreaNoSave);
            if (car > 0 && !m_Vehicles.m_Cars.Contains(car))
                m_Vehicles.m_Cars.Register(car, 0);
            result.Set(car);
            break;
        }
        case scm::eOperation::StoreCarCollidedWithNoSave:
        {
            if (!a[1].ptr)
                return false;
            int other = -1;
            if (IsLcs())
                other = m_Vehicles.ConsumeDamageVehicle(m_ScriptEngine, h);
            else if (auto hit = m_Vehicles.m_LastCollision.extract(h))
            {
                if (IsVehicleValid(h) &&
                    m_ScriptEngine.ExecuteCommand(sa::COMMAND_DOES_VEHICLE_EXIST, hit.mapped()))
                    other = hit.mapped();
            }
            if (other > 0 && !m_Vehicles.m_Cars.Contains(other))
                m_Vehicles.m_Cars.Register(other, 0);
            a[1].Set(other);
            break;
        }
        case scm::eOperation::SetCarInitialRotationVelocity:
        case scm::eOperation::SetCarInitialVelocity:
        {
            auto car = IsVehicleValid(h) ? reinterpret_cast<u8*(__cdecl*)(int)>(sa::addr::GetVehicle)(h) : nullptr;
            if (!car)
                return false;
            const auto field = d.operation == scm::eOperation::SetCarInitialVelocity ? sa::addr::MoveSpeedOffset
                                                                                     : sa::addr::TurnSpeedOffset;
            *reinterpret_cast<CVector*>(car + field) = xyz(1) * .02f;
            break;
        }
        case scm::eOperation::SetTankDetonateCars:
        {
            using namespace sa::addr;
            auto* car = IsVehicleValid(h) ? reinterpret_cast<u8*(__cdecl*)(int)>(GetVehicle)(h) : nullptr;
            if (!car || *reinterpret_cast<const int*>(car + VehicleType) != 0)
                return false;
            // US 0x6AF145 requires this bit before checking the contact list.
            if (I(1))
            {
                car[AutomobileFlags] |= TankExplodesCars;
                m_Vehicles.m_TankDetonators.insert(h);
            }
            else
            {
                car[AutomobileFlags] &= ~TankExplodesCars;
                m_Vehicles.m_TankDetonators.erase(h);
            }
            break;
        }
        case scm::eOperation::SetCarRandomRouteSeed:
            if (!IsVehicleValid(h))
                return false;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_CAR_RANDOM_ROUTE_SEED, h, I(1));
            break;
        case scm::eOperation::SetCarDrivingStyle:
            if (!(IsVehicleValid(h)))
                return false;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_CAR_DRIVING_STYLE, h, I(1));
            break;
        case scm::eOperation::HeliGotoCoords:
        case scm::eOperation::SetHeliOrientation:
        case scm::eOperation::ClearHeliOrientation:
        case scm::eOperation::SetHeliStabiliser:
        case scm::eOperation::UnknownHeliCommand7314:
        {
            auto car = IsVehicleValid(h) ? reinterpret_cast<u8*(__cdecl*)(int)>(sa::addr::GetVehicle)(h) : nullptr;
            if (!car || *reinterpret_cast<const int*>(car + sa::addr::VehicleSubType) != 3)
                return false;
            switch (d.operation)
            {
            case scm::eOperation::HeliGotoCoords:
            {
                // SLUS 0x137C78 takes one altitude and a byte of cruise speed.
                // SA 0x6A2390 takes an altitude range and resets cruise to 100.
                auto point = xyz(1);
                if (!std::isfinite(point.x) || !std::isfinite(point.y) || !std::isfinite(point.z))
                    return false;
                // SA CHeli::BlowUpCar first selects MISSION_HELI_CRASH_AND_BURN.
                // Reissuing FlyToCoors before impact would reset both the mission
                // and status every frame, preventing SA from completing the crash.
                constexpr u8 crashAndBurn = 58;
                if (car[sa::addr::VehicleCarMission] == crashAndBurn ||
                    (car[sa::addr::EntityTypeOffset] >> 3) == sa::addr::StatusWrecked)
                {
                    if (auto it = m_Vehicles.m_Routes.find(h); it != m_Vehicles.m_Routes.end())
                        it->second.flight.reset();
                    break;
                }
                m_ScriptEngine.ExecuteCommand(sa::COMMAND_HELI_GOTO_COORDS, h, point.x, point.y, point.z, point.z,
                                              point.z);
                car[sa::addr::VehicleCruiseSpeed] = static_cast<u8>(I(4));
                auto& route = m_Vehicles.m_Routes[h];
                route.moving = route.cruising = false;
                if (!route.flight)
                {
                    route.flight.emplace();
                    route.flight->velocity = *reinterpret_cast<const CVector*>(car + sa::addr::MoveSpeedOffset);
                }
                route.flight->target = point;
                route.flight->cruise = static_cast<int8_t>(I(4)) * .01f;
                break;
            }
            case scm::eOperation::SetHeliOrientation:
                if (!std::isfinite(F(1)))
                    return false;
                // SLUS stores atan2(forward.y, forward.x) + pi at +0x74C
                // (0x137CD0). Its heading - 90 at +0x7E4 uses that same basis.
                // SA 0x48BCE7 converts the public heading to its own yaw basis.
                m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_HELI_ORIENTATION, h, std::fmod(F(1), 360.f));
                break;
            case scm::eOperation::ClearHeliOrientation:
                m_ScriptEngine.ExecuteCommand(sa::COMMAND_CLEAR_HELI_ORIENTATION, h);
                break;
            case scm::eOperation::SetHeliStabiliser:
                m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_HELI_STABILISER, h, I(1));
                break;
            case scm::eOperation::UnknownHeliCommand7314:
                // SLUS 0x3D7B50 and SA 0x474101 both set rotor speed to 0.22.
                m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_HELI_BLADES_FULL_SPEED, h);
                break;
            default:
                return false;
            }
            break;
        }
        case scm::eOperation::SetCarAvoidLevelTransitions:
            if (!IsVehicleValid(h))
                return false;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_CAR_AVOID_LEVEL_TRANSITIONS, h, I(1));
            break;
        case scm::eOperation::SetCarMission:
            if (!(IsVehicleValid(h)))
                return false;
            if (I(1) == 1 && m_Vehicles.StartCruise(*this, h))
                break;
            if (auto it = m_Vehicles.m_Routes.find(h); it != m_Vehicles.m_Routes.end())
                it->second.moving = it->second.cruising = false;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_CAR_MISSION, h, I(1));
            break;
        case scm::eOperation::IsCarHealthGreater:
            test(IsVehicleValid(h) && m_ScriptEngine.ExecuteCommand(sa::COMMAND_IS_CAR_HEALTH_GREATER, h, I(1)));
            break;
        case scm::eOperation::IsCarStuckOnRoof:
            test(IsVehicleValid(h) && m_ScriptEngine.ExecuteCommand(sa::COMMAND_IS_CAR_STUCK_ON_ROOF, h));
            break;
        case scm::eOperation::AddUpsidedownCarCheck:
            if (!(IsVehicleValid(h)))
                return false;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_ADD_UPSIDEDOWN_CAR_CHECK, h);
            break;
        case scm::eOperation::GetNumberOfPassengers:
            if (!(IsVehicleValid(h) && a[1].ptr))
                return false;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_GET_NUMBER_OF_PASSENGERS, h, sa::tScriptOutput{0});
            a[1].Set(m_ScriptEngine.GetResult(0));
            break;
        case scm::eOperation::GetMaximumNumberOfPassengers:
            if (!(IsVehicleValid(h) && a[1].ptr))
                return false;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_GET_MAXIMUM_NUMBER_OF_PASSENGERS, h, sa::tScriptOutput{0});
            a[1].Set(m_ScriptEngine.GetResult(0));
            break;
        case scm::eOperation::IsCarUpsidedown:
            test(IsVehicleValid(h) && m_ScriptEngine.ExecuteCommand(sa::COMMAND_IS_CAR_UPSIDEDOWN, h));
            break;
        case scm::eOperation::GetCarColours:
            if (a.size() != 3 || !a[1].ptr || !a[2].ptr || !IsVehicleValid(h))
                return false;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_GET_CAR_COLOURS, h, sa::tScriptOutput{0},
                                          sa::tScriptOutput{1});
            a[1].Set(m_ScriptEngine.GetResult(0));
            a[2].Set(m_ScriptEngine.GetResult(1));
            break;
        case scm::eOperation::ChangeCarColour:
            if (!(IsVehicleValid(h)))
                return false;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_CHANGE_CAR_COLOUR, h, I(1), I(2));
            m_Vehicles.m_Routes[h].colourSet = -1;
            break;
        case scm::eOperation::IsCarOnScreen:
            test(IsVehicleValid(h) && m_ScriptEngine.ExecuteCommand(sa::COMMAND_IS_CAR_ON_SCREEN, h));
            break;
        case scm::eOperation::GetCarForwardX:
            if (!(IsVehicleValid(h) && a[1].ptr))
                return false;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_GET_CAR_FORWARD_X, h, sa::tScriptOutput{0});
            a[1].Set(scm::SCRIPT_VAR::FromFloat(m_ScriptEngine.GetFloatResult(0)));
            break;
        case scm::eOperation::GetCarForwardY:
            if (!(IsVehicleValid(h) && a[1].ptr))
                return false;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_GET_CAR_FORWARD_Y, h, sa::tScriptOutput{0});
            a[1].Set(scm::SCRIPT_VAR::FromFloat(m_ScriptEngine.GetFloatResult(0)));
            break;
        case scm::eOperation::SetCarStatus:
            if (!(IsVehicleValid(h)))
                return false;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_CAR_STATUS, h, I(1));
            break;
        case scm::eOperation::UnknownCharSetCommand9817:
            // SLUS 003D11C8 writes vehicle flag 28. 004300E0 passes it to the
            // route search, allowing node flag 0x20 at 00268A64 and 00267078.
            if (!IsVehicleValid(h))
                return false;
            m_Vehicles.m_Routes[h].useClosedRoads = (I(1) & 1) != 0;
            break;
        case scm::eOperation::IsThisVehicleACar:
        {
            if (!IsVehicleValid(h))
            {
                test(false);
                break;
            }
            // SLUS 3D6A78 tests the signed source model against the first
            // vehicle ID. It does not distinguish cars from bikes or boats.
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_GET_CAR_MODEL, h, sa::tScriptOutput{0});
            const int source = m_ModelInfo.VehicleSource(h, m_ScriptEngine.GetResult());
            if (source < 0)
                return false;
            test(source >= 170);
            break;
        }
        case scm::eOperation::IsCarSirenOn:
        case scm::eOperation::IsVehiclePerformingWheelie:
        case scm::eOperation::IsVehiclePerformingStoppie:
        {
            using namespace sa::addr;
            auto car = IsVehicleValid(h) ? reinterpret_cast<u8*(__cdecl*)(int)>(GetVehicle)(h) : nullptr;
            if (!car)
                test(false);
            else if (d.operation == scm::eOperation::IsCarSirenOn)
                // 3D7BF8 reads the bit written by 022E, not the audio channel.
                test((car[VehicleSirenFlags] & SirenOrAlarm) != 0);
            else
            {
                // 3D8FE0 checks the supplied vehicle, then the active player's
                // current one-wheel time. GET_WHEELIE_STATS returns records.
                const auto type = *reinterpret_cast<const int*>(car + VehicleType);
                const auto counter = d.operation == scm::eOperation::IsVehiclePerformingWheelie
                                         ? BikeRearWheelCounter
                                         : BikeFrontWheelCounter;
                test((type == 9 || type == 10) && (car[EntityTypeOffset] >> 3) != StatusWrecked &&
                     *reinterpret_cast<const u32*>(counter) > 50);
            }
            break;
        }
        case scm::eOperation::SetAllTaxisHaveNitro:
            m_PlayerRules.Preserve(sa::addr::AllTaxisNitro);
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_ALL_TAXIS_HAVE_NITRO, int(h != 0));
            break;
        case scm::eOperation::IsCarModel:
        {
            const int model = m_ModelInfo.GetModelId(I(1));
            if (model < 0)
                return false;
            test(IsVehicleValid(h) && m_ScriptEngine.ExecuteCommand(sa::COMMAND_IS_CAR_MODEL, h, model) &&
                 m_ModelInfo.VehicleSource(h, model) == I(1));
            break;
        }
        case scm::eOperation::GetCarModel:
        {
            if (!IsVehicleValid(h) || !a[1].ptr)
                return false;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_GET_CAR_MODEL, h, sa::tScriptOutput{0});
            const int model = m_ScriptEngine.GetResult();
            const int source = m_ModelInfo.VehicleSource(h, model);
            if (source < 0)
                return false;
            a[1].Set(source);
            break;
        }
        case scm::eOperation::IsCarStopped:
            test(IsVehicleValid(h) && m_ScriptEngine.ExecuteCommand(sa::COMMAND_IS_CAR_STOPPED, h));
            break;
        case scm::eOperation::IsCarVisiblyDamaged:
            test(IsVehicleValid(h) && m_ScriptEngine.ExecuteCommand(sa::COMMAND_IS_CAR_VISIBLY_DAMAGED, h));
            break;
        case scm::eOperation::IsCarTyreBurst:
            test(IsVehicleValid(h) && m_ScriptEngine.ExecuteCommand(sa::COMMAND_IS_CAR_TYRE_BURST, h, I(1)));
            break;
        case scm::eOperation::SetTaxiLights:
            // SLUS 0x182A18 calls SetTaxiLight on this vehicle only.
            if (!IsVehicleValid(h))
                return false;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_TAXI_LIGHTS, h, int(I(1) != 0));
            break;
        case scm::eOperation::SetCarWatertight:
        case scm::eOperation::SwitchCarSiren:
        case scm::eOperation::SetUpsidedownCarNotDamaged:
            if (!IsVehicleValid(h))
                return false;
            m_ScriptEngine.ExecuteCommand(
                d.operation == scm::eOperation::SetCarWatertight ? sa::COMMAND_SET_CAR_WATERTIGHT
                : d.operation == scm::eOperation::SwitchCarSiren ? sa::COMMAND_SWITCH_CAR_SIREN
                                                                 : sa::COMMAND_SET_UPSIDEDOWN_CAR_NOT_DAMAGED,
                h, I(1));
            break;
        case scm::eOperation::SetCarStrong:
            if (!(IsVehicleValid(h)))
                return false;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_CAR_STRONG, h, I(1));
            break;
        case scm::eOperation::AddStuckCarCheck:
            if (!(IsVehicleValid(h)))
                return false;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_ADD_STUCK_CAR_CHECK, h, F(1), I(2));
            break;
        case scm::eOperation::RemoveStuckCarCheck:
            // SLUS 0x254AB0 and SA 0x463B80 search the check table by handle.
            // Cleanup still applies when the vehicle itself has left its pool.
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_REMOVE_STUCK_CAR_CHECK, h);
            break;
        case scm::eOperation::IsCarStuck:
            test(IsVehicleValid(h) && m_ScriptEngine.ExecuteCommand(sa::COMMAND_IS_CAR_STUCK, h));
            break;
        case scm::eOperation::SetCarTraction:
            if (!(IsVehicleValid(h)))
                return false;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_CAR_TRACTION, h, F(1));
            break;
        case scm::eOperation::IsCarPassengerSeatFree:
            test(IsVehicleValid(h) &&
                 m_ScriptEngine.ExecuteCommand(sa::COMMAND_IS_CAR_PASSENGER_SEAT_FREE, h, I(1)));
            break;
        case scm::eOperation::SetCarStayInFastLane:
            if (!(IsVehicleValid(h)))
                return false;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_CAR_STAY_IN_FAST_LANE, h, I(1));
            break;
        case scm::eOperation::ClearCarLastWeaponDamage:
            if (!(IsVehicleValid(h)))
                return false;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_CLEAR_CAR_LAST_WEAPON_DAMAGE, h);
            break;
        case scm::eOperation::SetCarStraightLineDistance:
            if (!(IsVehicleValid(h)))
                return false;
            m_Vehicles.m_Routes[h].directDistance = std::max(0, I(1));
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_CAR_STRAIGHT_LINE_DISTANCE, h, I(1));
            break;
        case scm::eOperation::PopCarBoot:
            if (!(IsVehicleValid(h)))
                return false;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_POP_CAR_BOOT, h);
            break;
        case scm::eOperation::CloseAllCarDoors:
            if (!(IsVehicleValid(h)))
                return false;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_CLOSE_ALL_CAR_DOORS, h);
            break;
        case scm::eOperation::SetCanBurstCarTyres:
            if (!(IsVehicleValid(h)))
                return false;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_CAN_BURST_CAR_TYRES, h, I(1));
            break;
        case scm::eOperation::ClearCarLastDamageEntity:
            if (!(IsVehicleValid(h)))
                return false;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_CLEAR_CAR_LAST_DAMAGE_ENTITY, h);
            break;
        case scm::eOperation::SetVehicleToFadeIn:
            if (!(IsVehicleValid(h)))
                return false;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_VEHICLE_TO_FADE_IN, h, I(1));
            break;
        case scm::eOperation::PopCarBonnet:
            if (!(IsVehicleValid(h)))
                return false;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_POP_CAR_DOOR, h, 0, 1);
            break;
        case scm::eOperation::StartScriptFire:
            if (!a.at(3).ptr)
                return false;
            {
                const auto pos = IsVcs() ? ResolveScriptGround(xyz(0)) : xyz(0);
                m_ScriptEngine.ExecuteCommand(sa::COMMAND_START_SCRIPT_FIRE, pos.x, pos.y, pos.z, 0, 1,
                                              sa::tScriptOutput{0});
                saveFire(3);
            }
            break;
        case scm::eOperation::IsScriptFireExtinguished:
        {
            const int ref = nativeFire(h);
            test(!m_Fires.Contains(ref) ||
                 m_ScriptEngine.ExecuteCommand(sa::COMMAND_IS_SCRIPT_FIRE_EXTINGUISHED, ref));
            break;
        }
        case scm::eOperation::RemoveAllScriptFires:
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_REMOVE_ALL_SCRIPT_FIRES);
            m_Fires = {};
            break;
        case scm::eOperation::CreateCharAsPassenger:
        {
            const int model = ResolveScriptModel(I(2));
            if (!IsVehicleValid(h) || !a.at(4).ptr || model <= 0)
                return false;
            CStreaming::CModelRequest request(m_ScriptEngine, model, !IsVcs());
            if (!m_ScriptEngine.ExecuteCommand(sa::COMMAND_HAS_MODEL_LOADED, model))
                return false;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_CREATE_CHAR_AS_PASSENGER, h, m_Zones.PedType(I(1), I(2)),
                                          model, I(3), sa::tScriptOutput{0});
            savePed(4, model);
            break;
        }
        case scm::eOperation::HasCarBeenDamagedByWeapon:
        {
            int weapon = I(1) < 0 ? I(1) : CWeapon::DamageType(I(1), IsLcs());
            if (weapon < 0 && I(1) >= 0)
                return false;
            test(IsVehicleValid(h) &&
                 m_ScriptEngine.ExecuteCommand(sa::COMMAND_HAS_CAR_BEEN_DAMAGED_BY_WEAPON, h, weapon));
            break;
        }
        case scm::eOperation::GetCarMaxHealth:
            if (!IsVehicleValid(h) || !a.at(1).ptr)
                return false;
            a[1].Set(m_Vehicles.m_HealthLimits.contains(h) ? m_Vehicles.m_HealthLimits.at(h) : 1000);
            break;
        case scm::eOperation::IsCarDead:
            test(!IsVehicleValid(h) || m_ScriptEngine.ExecuteCommand(sa::COMMAND_IS_CAR_DEAD, h));
            break;
        case scm::eOperation::IsCarDriverBeingJacked:
        {
            // SLUS-21423 0x24FEC0 reads CVehicle::bIsBeingCarJacked.
            const auto* car = IsVehicleValid(h) ? reinterpret_cast<u8*(__cdecl*)(int)>(sa::addr::GetVehicle)(h) : nullptr;
            test(car && (*reinterpret_cast<const u32*>(car + sa::addr::VehicleControlFlags) &
                         sa::addr::VehicleBeingCarJacked));
            break;
        }
        case scm::eOperation::IsCarUpright:
        {
            // SLUS-21590 003D25C8 and SA 1.0 0047E500 both test the up vector's Z >= 0.
            // The SA handler assumes a live vehicle with an allocated matrix.
            auto pool = *reinterpret_cast<u8**>(sa::addr::VehiclePool);
            auto vehicle = pool && !(h & 0x80) && (u32(h) >> 8) < *reinterpret_cast<u32*>(pool + 8)
                               ? reinterpret_cast<u8*(__cdecl*)(int)>(sa::addr::GetVehicle)(h)
                               : nullptr;
            test(vehicle && (!*reinterpret_cast<void**>(vehicle + 0x14) ||
                             m_ScriptEngine.ExecuteCommand(sa::COMMAND_IS_CAR_UPRIGHT, h)));
            break;
        }
        case scm::eOperation::IsCarInWater:
            test(m_ScriptEngine.ExecuteCommand(sa::COMMAND_DOES_VEHICLE_EXIST, h) &&
                 m_ScriptEngine.ExecuteCommand(sa::COMMAND_IS_CAR_IN_WATER, h));
            break;
        case scm::eOperation::UnknownVehicleCommand532c:
        {
            // SLUS-21590 3D6DD0 reads CBoat + 420 bit 32. The hull loses
            // contact during a jump before the propeller necessarily clears.
            auto boat =
                IsVehicleValid(h) ? reinterpret_cast<u8*(__cdecl*)(int)>(sa::addr::GetVehicle)(h) : nullptr;
            test(CBoat::IsInWater(boat));
            break;
        }
        case scm::eOperation::CreateRopeForCar:
            return m_Winch.Create(*this, h, I(1), t.m_nOwnerId);
        case scm::eOperation::DeleteRopeFromCar:
            m_Winch.Remove(*this, h);
            break;
        case scm::eOperation::UnknownGetObjectFromCarCommand7393:
            a[1].Set(m_Winch.GetHook(h));
            break;
        case scm::eOperation::UnknownGetObjectFromCarCommand8457:
        case scm::eOperation::UnknownGetCarFromCarCommand7457:
            a[1].Set(m_Winch.GetCargo(*this, h, d.operation == scm::eOperation::UnknownGetCarFromCarCommand7457));
            break;
        case scm::eOperation::UnknownObjectSetCommand5758:
        case scm::eOperation::UnknownCarSetCommand5758:
        {
            const bool car = d.operation == scm::eOperation::UnknownCarSetCommand5758;
            if (I(1) && !(car ? IsVehicleValid(h) : IsObjectValid(h)))
                return false;
            m_Winch.SetEligible(h, car, I(1) != 0);
            break;
        }
        case scm::eOperation::UnknownCarSetCommand9338:
        {
            // SLUS 0x3D8F10 sets bit 33 at +0x588. Bike parking and lean
            // read it at 0x337BA4 and 0x33CC08. SA releases the stand itself.
            auto car = IsVehicleValid(h) ? reinterpret_cast<u8*(__cdecl*)(int)>(sa::addr::GetVehicle)(h) : nullptr;
            if (!car)
                return false;
            const int type = *reinterpret_cast<const int*>(car + sa::addr::VehicleSubType);
            constexpr int bike = 9, bmx = 10;
            if (type != bike && type != bmx)
                return false;
            auto& flags = car[sa::addr::BikeFlags];
            flags = u8((flags & ~sa::addr::BikeOnSideStand) | ((I(1) & 1) ? sa::addr::BikeOnSideStand : 0u));
            break;
        }
        case scm::eOperation::SetCarIsReward:
        {
            // SA garages exclude mission vehicles. Use the parked category for
            // prizes and let CVehicle update both population counters.
            auto* car = reinterpret_cast<u8*(__cdecl*)(int)>(sa::addr::GetVehicle)(h);
            if (!car || !IsVehicleValid(h))
                return false;
            constexpr u8 mission = 2, parked = 3;
            if (car[sa::addr::VehicleCreatedBy] == (I(1) ? mission : parked))
                reinterpret_cast<void(__thiscall*)(void*, u8)>(sa::addr::SetVehicleCreatedBy)(
                    car, I(1) ? parked : mission);
            break;
        }
        case scm::eOperation::GiveRemoteControlledCarToPlayer:
        {
            if (!IsScriptPlayer(h) || !a[5].ptr)
                return false;
            // SLUS-21423 0x110E18 supplies MI_RCBANDIT to the factory.
            constexpr int bandit = 169;
            if (m_nRemoteCar >= 0)
                RestoreRemoteDetonation();
            auto spawn = d;
            spawn.operation = scm::eOperation::CreateCar;
            scm::SCRIPT_VAR handle;
            spawn.args = {{scm::SCRIPT_VAR(bandit)}, a[1], a[2], a[3], {{}, &handle}};
            if (!ProcessVehicleCommands(t, spawn))
                return false;
            const int remote = handle.AsInt();
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_CAR_HEADING, remote, F(4));
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_TAKE_REMOTE_CONTROL_OF_CAR, m_Player.m_nPlayer, remote);
            if (GetRemoteVehicle() != remote)
                return false;
            a[5].Set(handle);
            m_nRemoteCar = remote;
            m_nRemoteOwner = t.m_nOwnerId;
            m_bPreviousDisableDetonation = *reinterpret_cast<bool*>(sa::addr::DisableRemoteDetonation);
            m_bPreviousDisableContact = *reinterpret_cast<bool*>(sa::addr::DisableRemoteDetonationOnContact);
            break;
        }
        case scm::eOperation::IsPlayerInRemoteMode:
            test(IsScriptPlayer(h) && GetRemoteVehicle() >= 0);
            break;
        case scm::eOperation::SetEnableRcDetonate:
        case scm::eOperation::SetEnableRcDetonateOnContact:
            if (m_nRemoteCar < 0)
                return false;
            *reinterpret_cast<bool*>(d.operation == scm::eOperation::SetEnableRcDetonate
                                         ? sa::addr::DisableRemoteDetonation
                                         : sa::addr::DisableRemoteDetonationOnContact) = !h;
            break;
        case scm::eOperation::BlowUpRcBuggy:
            if (m_nRemoteCar >= 0 && GetRemoteVehicle() == m_nRemoteCar)
                reinterpret_cast<void(__cdecl*)(bool)>(sa::addr::TakeRemoteControlledCarFromPlayer)(true);
            break;
        case scm::eOperation::RemoveRcBuggy:
        case scm::eOperation::CancelRemoteMode:
            RestoreRemoteDetonation();
            break;
        case scm::eOperation::OverrideCarRemoteControl:
        case scm::eOperation::UnknownCommand5271:
        {
            // SLUS 0x2D5188 takes control of an existing vehicle. SA 0715
            // assigns the RC reference, driver state and engine, then defaults
            // to chase cam. VCS selects a view and transition independently.
            if (!IsVehicleValid(h) || !m_Player.m_bSpawned)
                return false;
            auto* car = reinterpret_cast<u8*(__cdecl*)(int)>(sa::addr::GetVehicle)(h);
            const auto type = *reinterpret_cast<const int*>(car + sa::addr::VehicleType);
            constexpr int heli = 3, plane = 4, firstPerson = 16, chase = 18;
            const int view = type == heli || type == plane ? chase : firstPerson;
            m_Camera.CancelPan();
            if (!IsVcs() && m_nRemoteCar >= 0 && m_nRemoteCar != h)
                RestoreRemoteDetonation();
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_TAKE_REMOTE_CONTROL_OF_CAR, m_Player.m_nPlayer, h);
            if (*reinterpret_cast<void**>(sa::addr::RemoteVehicle) != car)
                return false;
            // SA US 0x6B4BBC detonates any remote automobile on CarGunJustDown.
            // VCS 03A7 only transfers control. Leave the pad available to SCM.
            auto& disabled = *reinterpret_cast<bool*>(sa::addr::DisableRemoteDetonation);
            if (m_nRemoteCar < 0)
            {
                m_bPreviousDisableDetonation = disabled;
                m_bPreviousDisableContact = *reinterpret_cast<bool*>(sa::addr::DisableRemoteDetonationOnContact);
            }
            m_nRemoteCar = h;
            m_nRemoteOwner = t.m_nOwnerId;
            disabled = true;
            if (!IsVcs())
            {
                // The original LCS remote is released explicitly. Protect
                // the vehicle containing the player, not the remote target.
                m_Vehicles.m_Cars.Register(h, 0);
                if (m_ScriptEngine.ExecuteCommand(sa::COMMAND_IS_CHAR_IN_ANY_CAR, m_Player.m_nActor))
                {
                    m_ScriptEngine.ExecuteCommand(sa::COMMAND_STORE_CAR_CHAR_IS_IN_NO_SAVE, m_Player.m_nActor,
                                                  sa::tScriptOutput{0});
                    const int driverCar = m_ScriptEngine.GetResult();
                    if (driverCar != h && driverCar >= 0)
                    {
                        m_nProtectedDriverCar = driverCar;
                        m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_CAR_CAN_BE_DAMAGED, driverCar, 0);
                    }
                }
            }
            reinterpret_cast<void(__thiscall*)(void*, void*, int, int, int)>(sa::addr::TakeCameraControl)(
                reinterpret_cast<void*>(sa::addr::TheCamera), car, view, I(1) ? 1 : 2, 1);
            break;
        }
        case scm::eOperation::FireHunterGun:
            if (!IsVehicleValid(h))
                return false;
            // Both SLUS 0x3D62A0 and SA 0x48D3C7 gate fire on the vehicle's
            // last shot plus 150 ms. Leave the cooldown and shot to SA.
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_FIRE_HUNTER_GUN, h);
            break;
        case scm::eOperation::IsCarInAirProper:
            // SA unloads wheel contacts while a vehicle is secured. Its load
            // is then supported by the ferry deck, not the suspension.
            test(IsVehicleValid(h) && !m_Ferry.Supports(h) &&
                 m_ScriptEngine.ExecuteCommand(sa::COMMAND_IS_CAR_IN_AIR_PROPER, h));
            break;
        case scm::eOperation::GetCarSpeed:
        case scm::eOperation::GetCarHeading:
        case scm::eOperation::GetDriverOfCar:
        {
            if (!IsVehicleValid(h) || !a[1].ptr)
                return false;
            auto op = d.operation == scm::eOperation::GetCarSpeed     ? sa::COMMAND_GET_CAR_SPEED
                      : d.operation == scm::eOperation::GetCarHeading ? sa::COMMAND_GET_CAR_HEADING
                                                                      : sa::COMMAND_GET_DRIVER_OF_CAR;
            m_ScriptEngine.ExecuteCommand(op, h, sa::tScriptOutput{0});
            const int value = m_ScriptEngine.GetResult();
            if (d.operation == scm::eOperation::GetDriverOfCar && value > 0 && value != m_Player.m_nActor &&
                !m_Peds.m_Peds.Contains(value))
            {
                if (const int type = CPopulation::ScriptType(value); type >= 0)
                {
                    m_Peds.m_Peds.Register(value, t.m_nOwnerId);
                    m_Peds.m_State[value].scriptType = type;
                }
            }
            a[1].Set(value);
            break;
        }
        case scm::eOperation::UnknownCarSetCommand2872:
        {
            // 003D2248 multiplies both original handling values, never the last scaled pair.
            // SA 0047D218 uses the same fields for SET_CAR_HEAVY.
            auto car = IsVehicleValid(h) ? reinterpret_cast<u8*(__cdecl*)(int)>(sa::addr::GetVehicle)(h) : nullptr;
            auto data = car ? *reinterpret_cast<u8**>(car + sa::addr::VehicleHandling) : nullptr;
            if (!data || !std::isfinite(F(1)) || !std::isfinite(F(2)) || F(1) <= 0.f || F(2) <= 0.f)
                return false;
            const float mass = *reinterpret_cast<float*>(data + sa::addr::HandlingMass) * F(1);
            const float turn = *reinterpret_cast<float*>(data + sa::addr::HandlingTurnMass) * F(2);
            if (!std::isfinite(mass) || !std::isfinite(turn))
                return false;
            *reinterpret_cast<float*>(car + sa::addr::PhysicalMass) = mass;
            *reinterpret_cast<float*>(car + sa::addr::PhysicalTurnMass) = turn;
            break;
        }
        case scm::eOperation::ApplyVisibleDamageToCar:
        {
            // SLUS 003D7E30 rolls once for each non-wheel component, 5 through 17.
            auto car = IsVehicleValid(h) ? reinterpret_cast<u8*(__cdecl*)(int)>(sa::addr::GetVehicle)(h) : nullptr;
            if (!car || *reinterpret_cast<int*>(car + sa::addr::VehicleType) != 0)
                return false;
            using Apply = bool(__thiscall*)(void*, void*, u8, float, float);
            for (u8 component = 5; component <= 17; ++component)
            {
                m_ScriptEngine.ExecuteCommand(sa::COMMAND_GENERATE_RANDOM_FLOAT_IN_RANGE, 0.f, 1.f,
                                              sa::tScriptOutput{0});
                if (m_ScriptEngine.GetFloatResult(0) > .6f)
                    reinterpret_cast<Apply>(sa::addr::ApplyVehicleDamage)(car + sa::addr::DamageManager, car,
                                                                          component, 128.f, F(1));
            }
            break;
        }
        case scm::eOperation::SetCarHeavy:
            if (!IsVehicleValid(h))
                return false;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_CAR_HEAVY, h, I(1));
            break;
        case scm::eOperation::LockCarDoors:
            if (!IsVehicleValid(h))
                return false;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_LOCK_CAR_DOORS, h, I(1));
            break;
        case scm::eOperation::ExplodeCar:
            if (!IsVehicleValid(h))
                return false;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_EXPLODE_CAR, h);
            // A destroyed SA boat can remain solid indefinitely at anchor, trapping the actors on deck.
            if (m_Vehicles.m_Boats.contains(h))
            {
                m_ScriptEngine.ExecuteCommand(sa::COMMAND_ANCHOR_BOAT, h, 0);
                m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_CAR_COLLISION, h, 0);
            }
            break;
        case scm::eOperation::SetCarHealth:
            if (!IsVehicleValid(h))
                return false;
            m_ScriptEngine.ExecuteCommand(
                sa::COMMAND_SET_CAR_HEALTH, h,
                m_Vehicles.m_HealthLimits.contains(h) ? std::min(m_Vehicles.m_HealthLimits.at(h), I(1)) : I(1));
            break;
        case scm::eOperation::GetCarHealth:
            if (!IsVehicleValid(h))
                return false;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_GET_CAR_HEALTH, h, sa::tScriptOutput{0});
            a[1].Set(m_ScriptEngine.GetResult());
            break;
        case scm::eOperation::BoatStop:
            if (!IsVehicleValid(h))
                return false;
            m_Vehicles.m_Routes.erase(h);
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_BOAT_STOP, h);
            break;
        case scm::eOperation::BoatGotoCoords:
            if (!IsVehicleValid(h))
                return false;
            m_Vehicles.m_Boats.insert(h);
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_BOAT_GOTO_COORDS, h, F(1), F(2), F(3));
            break;
        case scm::eOperation::SetBoatCruiseSpeed:
            if (!IsVehicleValid(h))
                return false;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_BOAT_CRUISE_SPEED, h, F(1));
            break;
        case scm::eOperation::AnchorBoat:
            if (!IsVehicleValid(h))
                return false;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_ANCHOR_BOAT, h, I(1));
            break;
        case scm::eOperation::CarWanderRandomly:
            if (!IsVehicleValid(h))
                return false;
            if (m_Vehicles.StartCruise(*this, h))
                break;
            m_Vehicles.m_Routes[h].moving = false;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_CAR_WANDER_RANDOMLY, h);
            break;
        case scm::eOperation::SetAllOccupantsOfCarLeaveCar:
        {
            if (!IsVehicleValid(h))
                return false;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_GET_MAXIMUM_NUMBER_OF_PASSENGERS, h, sa::tScriptOutput{0});
            const auto count = m_ScriptEngine.GetResult();
            if (count < 0 || count > 8)
                return false;
            for (int seat = -1; seat < count; ++seat)
            {
                if (seat == -1)
                    m_ScriptEngine.ExecuteCommand(sa::COMMAND_GET_DRIVER_OF_CAR, h, sa::tScriptOutput{0});
                const int ped = seat == -1 ? m_ScriptEngine.GetResult() : CVehicle::GetPassenger(h, seat);
                if (ped > 0 && m_ScriptEngine.ExecuteCommand(sa::COMMAND_DOES_CHAR_EXIST, ped))
                    m_ScriptEngine.ExecuteCommand(sa::COMMAND_TASK_LEAVE_ANY_CAR, ped);
            }
            break;
        }
        case scm::eOperation::StartCharFire:
        case scm::eOperation::StartCarFire:
            if (d.operation == scm::eOperation::StartCharFire ? !IsPedValid(h) : !IsVehicleValid(h))
                return false;
            m_ScriptEngine.ExecuteCommand(d.operation == scm::eOperation::StartCharFire
                                              ? sa::COMMAND_START_CHAR_FIRE
                                              : sa::COMMAND_START_CAR_FIRE,
                                          h, sa::tScriptOutput{0});
            saveFire(1);
            break;
        case scm::eOperation::RemoveScriptFire:
            if (const auto ref = nativeFire(h); m_Fires.Remove(ref))
                m_ScriptEngine.ExecuteCommand(sa::COMMAND_REMOVE_SCRIPT_FIRE, ref);
            break;

        case scm::eOperation::IsCarOnFire:
            test(IsVehicleValid(h) && m_ScriptEngine.ExecuteCommand(sa::COMMAND_IS_CAR_ON_FIRE, h));
            break;
        case scm::eOperation::SetCarCanBeDamaged:
            if (!IsVehicleValid(h))
                return false;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_CAR_CAN_BE_DAMAGED, h, int(I(1) != 0));
            break;
        case scm::eOperation::SetCarOnlyDamagedByPlayer:
            if (!IsVehicleValid(h))
                return false;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_CAR_ONLY_DAMAGED_BY_PLAYER, h, I(1));
            break;
        case scm::eOperation::SetCarMaxHealth:
            if (!IsVehicleValid(h))
                return false;
            m_Vehicles.m_HealthLimits[h] = I(1);
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_CAR_HEALTH, h, I(1));
            break;

        case scm::eOperation::MarkCarAsNoLongerNeeded:
            // SLUS 003D1F18 -> 0025B178 accepts a null pool lookup. A
            // resident monitor can release the same handle after mission cleanup.
            if (IsVehicleValid(h))
            {
                if (auto it = m_Vehicles.m_Routes.find(h); it != m_Vehicles.m_Routes.end())
                    m_Vehicles.m_Released.try_emplace(h, it->second.here);
                m_ScriptEngine.ExecuteCommand(sa::COMMAND_MARK_CAR_AS_NO_LONGER_NEEDED, h);
                m_Vehicles.m_Cars.Register(h, 0);
            }
            else
            {
                m_Vehicles.m_Released.erase(h);
                m_Vehicles.m_Cars.Remove(h);
            }
            m_Vehicles.m_Routes.erase(h);
            m_Vehicles.m_Boats.erase(h);
            m_Vehicles.m_TankDetonators.erase(h);
            m_Vehicles.m_HealthLimits.erase(h);
            break;
        case scm::eOperation::CreateCar:
        {
            int m = m_ModelInfo.GetModelId(h);
            // LCS can create ambient fleet models without a preceding REQUEST_MODEL.
            // Independent slots do not share the resident SA donor's streaming state.
            CStreaming::CModelRequest request(m_ScriptEngine, m, !IsVcs() && m_ModelInfo.Store().VehicleModels().contains(h));
            const bool loaded = m >= 0 && m_ScriptEngine.ExecuteCommand(sa::COMMAND_HAS_MODEL_LOADED, m);
            Require(loaded, (IsVcs() ? "missing VCS vehicle " : "missing LCS vehicle ") + std::to_string(h));
            for (auto it = m_Vehicles.m_Released.begin(); it != m_Vehicles.m_Released.end();)
            {
                int old = it->first;
                if ((it->second - xyz(1)).GetLength() > .05f)
                {
                    ++it;
                    continue;
                }
                if (IsVehicleValid(old) && (GetPosition(old, true) - xyz(1)).GetLength() < 2.f)
                {
                    m_ScriptEngine.ExecuteCommand(sa::COMMAND_DELETE_CAR, old);
                    m_Vehicles.m_Routes.erase(old);
                    m_Vehicles.m_Cars.Remove(old);
                    m_Scripts.m_Log << "VEHICLE removed released duplicate at mission spawn\n" << std::flush;
                }
                it = m_Vehicles.m_Released.erase(it);
            }
            // The VCS handle table is independent of SA MissionCleanUp. Load
            // the spawn sector before the first suspension or ground query.
            const auto spawn = xyz(1);
            reinterpret_cast<void(__cdecl*)(const CVector&)>(sa::addr::EnsureCollisionInMemory)(spawn);
            const auto position = ResolveScriptGround(spawn);
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_CREATE_CAR, m, position.x, position.y, position.z,
                                          sa::tScriptOutput{0});
            int v = m_ScriptEngine.GetResult();
            Require(v > 0, "vehicle allocation");
            m_ModelInfo.ApplyHandling(v, h);
            a[4].Set(v);
            m_Vehicles.m_Cars.Register(v, t.m_nOwnerId);
            auto& route = m_Vehicles.m_Routes[v];
            route = {};
            route.here = position;
            // SLUS-21590 CREATE_CAR initializes both cruise fields to 20 at
            // 0x3D04E4. A subsequent SET_CAR_CRUISE_SPEED replaces this value.
            route.cruise = 20.f;
            if (HasExplicitHeight(position))
                PlaceDeep(NativeEntity::Vehicle, v, position);
            m_Scripts.m_Log << "VEHICLE create vcs=" << h << " sa=" << m << " handle=" << v
                            << " img=" << CStreaming::StreamArchive(m) << " pos=" << position.x << ","
                            << position.y << "," << position.z << "\n"
                            << std::flush;
            break;
        }
        case scm::eOperation::DeleteCar:
            if (h == m_nRemoteCar)
                RestoreRemoteDetonation();
            m_Vehicles.m_HealthLimits.erase(h);
            m_Vehicles.m_Boats.erase(h);
            m_Vehicles.m_TankDetonators.erase(h);
            m_Vehicles.m_Released.erase(h);
            m_Vehicles.m_Routes.erase(h);
            m_Winch.Remove(*this, h);
            if (m_Vehicles.m_Cars.Remove(h) && m_ScriptEngine.ExecuteCommand(sa::COMMAND_DOES_VEHICLE_EXIST, h))
                m_ScriptEngine.ExecuteCommand(sa::COMMAND_DELETE_CAR, h);
            break;
        case scm::eOperation::CarSetIdle:
            if (!IsVehicleValid(h))
                return false;
            m_Vehicles.m_Routes[h].moving = m_Vehicles.m_Routes[h].cruising = false;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_CAR_MISSION, h, 0);
            break;
        case scm::eOperation::SetCarTempAction:
            if (!IsVehicleValid(h))
                return false;
            // SA inserted TEMPACT_EMPTYTOBEREUSED after WAIT. The Leeds
            // actions from REVERSE through SWERVERIGHT retain the VC order.
            if (I(1) < 0 || I(1) > 10)
                return false;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_CAR_TEMP_ACTION, h, I(1) + int(I(1) >= 2), I(2));
            break;
        case scm::eOperation::CarGotoCoordinatesAccurate:
        case scm::eOperation::CarGotoCoordinates:
        {
            if (!IsVehicleValid(h))
                return false;
            auto& route = m_Vehicles.m_Routes[h];
            // Reissuing a destination every frame must not reset the
            // current edge or snap the car back towards a passed junction.
            const auto destination = ResolveScriptGround(xyz(1));
            const bool accurate = d.operation == scm::eOperation::CarGotoCoordinatesAccurate;
            if (route.moving && !route.cruising && route.accurate == accurate &&
                (route.to - destination).GetLength() < .01f)
                break;
            route.cruising = false;
            route.accurate = accurate;
            route.here = GetPosition(h, true);
            route.to = destination;
            // CAR_GOTO_COORDINATES raises a stopped cruise setting to one
            // on a new destination (0x3D0AB8), after the duplicate check.
            route.cruise = std::max(route.cruise, 1.f);
            route.moving = true;
            route.Rebuild(*this, h);
            break;
        }
        case scm::eOperation::SetCarCruiseSpeed:
            if (!IsVehicleValid(h))
                return false;
            m_Vehicles.m_Routes[h].cruise = F(1);
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_CAR_CRUISE_SPEED, h, F(1));
            break;
        case scm::eOperation::SetCarForwardSpeed:
            if (!IsVehicleValid(h))
                return false;
            m_Vehicles.m_Routes[h].speed = F(1);
            // Route feedback reads the physical velocity this tick. Apply
            // the SCM impulse before it can clamp against the old speed.
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_CAR_FORWARD_SPEED, h, F(1));
            break;
        case scm::eOperation::SetCarHeading:
            if (!IsVehicleValid(h))
                return false;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_CAR_HEADING, h, F(1));
            break;
        case scm::eOperation::TurnCarToFaceCoord:
            if (!IsVehicleValid(h))
                return false;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_CAR_HEADING, h,
                                          (CVector{F(1), F(2)} - GetPosition(h, true)).Heading());
            break;
        case scm::eOperation::CreateCharInsideCar:
        {
            const int model = ResolveScriptModel(I(2));
            if (!IsVehicleValid(h) || !a.at(3).ptr || model <= 0)
                return false;
            CStreaming::CModelRequest request(m_ScriptEngine, model, !IsVcs());
            if (!m_ScriptEngine.ExecuteCommand(sa::COMMAND_HAS_MODEL_LOADED, model))
                return false;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_CREATE_CHAR_INSIDE_CAR, h, m_Zones.PedType(I(1), I(2)),
                                          model, sa::tScriptOutput{0});
            savePed(3, model);
            // LCS CREATE_CHAR_INSIDE_CAR starts the road autopilot. Subsequent
            // commands can change its speed and style without setting a mission.
            if (IsLcs())
            {
                auto* car = reinterpret_cast<u8*(__cdecl*)(int)>(sa::addr::GetVehicle)(h);
                if (car && *reinterpret_cast<void**>(car + sa::addr::VehicleDriver))
                {
                    car[sa::addr::VehicleControlFlags] |= 0x10;
                    m_Vehicles.StartCruise(*this, h);
                }
            }
            break;
        }
        case scm::eOperation::GetOffsetFromCarInWorldCoords:
        case scm::eOperation::GetOffsetFromCharInWorldCoords:
            if (d.operation == scm::eOperation::GetOffsetFromCarInWorldCoords ? !IsVehicleValid(h)
                                                                              : !IsPedValid(h))
                return false;
            m_ScriptEngine.ExecuteCommand(d.operation == scm::eOperation::GetOffsetFromCarInWorldCoords
                                              ? sa::COMMAND_GET_OFFSET_FROM_CAR_IN_WORLD_COORDS
                                              : sa::COMMAND_GET_OFFSET_FROM_CHAR_IN_WORLD_COORDS,
                                          h, F(1), F(2), F(3), sa::tScriptOutput{0}, sa::tScriptOutput{1},
                                          sa::tScriptOutput{2});
            for (int i = 0; i < 3; i++)
                a[4 + i].Set(scm::SCRIPT_VAR::FromFloat(m_ScriptEngine.GetFloatResult(i)));
            break;

        default:
            return false;
        }
        return true;
    }
} // namespace stories

namespace stories
{
    bool CWorld::ProcessGeneratorCommand(const scm::tScriptCommand& command)
    {
        const auto& args = command.args;
        auto integer = [&](size_t n) { return args.at(n).AsInt(); };
        if (command.operation == scm::eOperation::SwitchCarGenerator)
        {
            if (!m_CarGenerators.contains(integer(0)))
                return false;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_SWITCH_CAR_GENERATOR, integer(0), integer(1));
            return true;
        }
        if (!args.at(12).ptr)
            return false;
        const int slot = integer(4);
        const int model = slot == -1 ? -1
                          : IsVcs()  ? m_ModelInfo.GetModelId(slot)
                                     : m_ModelInfo.Store().GetVehicleModel(slot);
        if (slot != -1 && !m_ModelInfo.m_Vehicles.contains(model))
            return false;
        const CVector position{args[0].AsFloat(), args[1].AsFloat(), args[2].AsFloat()};
        const int id =
            sa::CTraffic::CreateCarGenerator(position, args[3].AsFloat(), model, integer(5), integer(6),
                                             integer(7), integer(8), integer(9), integer(10), integer(11));
        Require(id >= 0 && m_CarGenerators.insert(id).second, "car generator allocation failed");
        args.back().Set(id);
        m_Scripts.m_Log << "GENERATOR slot=" << integer(4) << " sa=" << model << " id=" << id << "\n";
        return true;
    }
} // namespace stories

namespace stories
{
    bool CWorld::ProcessVehicleCommand(scm::CRunningScript& thread, const scm::tScriptCommand& command)
    {
        using enum scm::eOperation;
        const auto& a = command.args;
        if (command.operation == GetRandomCarInArea)
        {
            Require(a.at(5).ptr, "Missing random car output");
            const int model = a[4].AsInt() < 0 ? -1 : m_ModelInfo.Store().GetVehicleModel(a[4].AsInt());
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_GET_RANDOM_CAR_OF_TYPE_IN_AREA, a[0].AsFloat(),
                                          a[1].AsFloat(), a[2].AsFloat(), a[3].AsFloat(), model,
                                          sa::tScriptOutput{0});
            const int handle = m_ScriptEngine.GetResult();
            const bool valid = handle > 0 && m_ScriptEngine.ExecuteCommand(sa::COMMAND_DOES_VEHICLE_EXIST, handle);
            if (valid && !m_Vehicles.m_Cars.Contains(handle))
                m_Vehicles.m_Cars.Register(handle, thread.m_nOwnerId);
            a[5].Set(valid ? handle : -1);
            return true;
        }
        return false;
    }
} // namespace stories
