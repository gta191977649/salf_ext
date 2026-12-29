#include "Platform/SA/Addresses.h"
#include "World/World.h"
#include "Core/FileMgr.h"
namespace stories
{
    void CWorld::CreatePlayer(const std::vector<scm::tScriptParam>& a)
    {
        Require(!m_Player.m_bSpawned && a.at(0).AsInt() == 0, "duplicate player");
        float x = a.at(1).AsFloat(), y = a.at(2).AsFloat(), z = a.at(3).AsFloat();
        m_Scripts.m_Log << "HOST create player " << x << " " << y << " " << z << "\n" << std::flush;
        m_ScriptEngine.ExecuteCommand(sa::COMMAND_REGISTER_INT_STAT, 181, 2);
        m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_DISABLE_MILITARY_ZONES, 1);
        m_ScriptEngine.ExecuteCommand(sa::COMMAND_DISPLAY_RADAR, 0);
        m_ScriptEngine.ExecuteCommand(sa::COMMAND_REQUEST_COLLISION, x, y);
        m_Scripts.m_Log << "HOST collision refreshed\n" << std::flush;
        m_ScriptEngine.ExecuteCommand(sa::COMMAND_LOAD_SCENE, x, y, z);
        m_Scripts.m_Log << "HOST scene loaded\n" << std::flush;
        m_ScriptEngine.ExecuteCommand(sa::COMMAND_CREATE_PLAYER, 0, x, y, z, sa::tScriptOutput{0});
        m_Player.m_nPlayer = m_ScriptEngine.GetResult();
        m_ScriptEngine.ExecuteCommand(sa::COMMAND_GET_PLAYER_CHAR, m_Player.m_nPlayer, sa::tScriptOutput{0});
        m_Player.m_nActor = m_ScriptEngine.GetResult();
        m_Scripts.m_Log << "HOST player=" << m_Player.m_nPlayer << " actor=" << m_Player.m_nActor << "\n"
                        << std::flush;
        Require(m_Player.m_nActor > 0, "invalid ped");
        a.at(4).Set(m_Player.m_nActor);
        m_Player.m_bSpawned = true;
        m_ScriptEngine.ExecuteCommand(sa::COMMAND_REQUEST_MODEL, 9);
        m_ScriptEngine.ExecuteCommand(sa::COMMAND_LOAD_ALL_MODELS_NOW);
        Require(m_ScriptEngine.ExecuteCommand(sa::COMMAND_HAS_MODEL_LOADED, 9), "Victor did not stream");
        m_Scripts.m_Log << "HOST Victor streamed\n" << std::flush;
        m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_PLAYER_MODEL, m_Player.m_nPlayer, 9);
        m_ScriptEngine.ExecuteCommand(sa::COMMAND_GET_PLAYER_CHAR, m_Player.m_nPlayer, sa::tScriptOutput{0});
        m_Player.m_nActor = m_ScriptEngine.GetResult();
        a.at(4).Set(m_Player.m_nActor);
        m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_CAMERA_BEHIND_PLAYER);
        m_ScriptEngine.ExecuteCommand(sa::COMMAND_RESTORE_CAMERA_JUMPCUT);
        m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_PLAYER_CONTROL, m_Player.m_nPlayer, 0);
        m_Scripts.m_Log << "HOST Victor model="
                        << *reinterpret_cast<short*>(*reinterpret_cast<uintptr_t*>(sa::addr::PlayerPed) + 0x22)
                        << " actor=" << m_Player.m_nActor << "\n"
                        << std::flush;
    }
} // namespace stories

namespace stories
{
    bool CWorld::IsScriptPlayer(int handle) const
    {
        // The VCS player operand is a ped reference. LCS passes the player slot.
        return m_Player.m_bSpawned && handle == (IsVcs() ? m_Player.m_nActor : m_Player.m_nPlayer);
    }

    bool CWorld::ProcessPlayerCommand(scm::CRunningScript& thread, const scm::tScriptCommand& command)
    {
        using enum scm::eOperation;
        const auto& a = command.args;
        auto& log = m_Scripts.m_Log;
        auto actor = [&]
        {
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_GET_PLAYER_CHAR, m_Player.m_nPlayer, sa::tScriptOutput{0});
            const int ped = m_ScriptEngine.GetResult();
            Require(ped > 0, "Invalid LCS player character");
            return ped;
        };
        switch (command.operation)
        {
        case LoadSpecialCharacter:
        {
            const auto& name = a.at(1).val.str;
            const auto index = a[0].AsInt();
            if (index < 1 || index > 21 || !m_ModelInfo.m_SpecialCharacters.contains(name))
                return false;
            constexpr int FirstSpecial = 109;
            const int id = m_ModelInfo.m_SpecialCharacters.at(name);
            m_ModelInfo.m_Models[FirstSpecial + index - 1] = id;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_REQUEST_MODEL, id);
            if (thread.m_bMissionScoped)
                m_MissionModels[id].insert(thread.m_nOwnerId);
            log << "MODEL special " << name << " slot=" << index << " model=" << id << std::endl;
            return true;
        }
        case ChangeCharClothes:
            if (!m_Player.m_bSpawned || a[0].AsInt() != m_Player.m_nActor ||
                !m_OutfitModels.contains(a[1].val.str))
                return false;
            m_nPlayerModel = m_OutfitModels.at(a[1].val.str);
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_REQUEST_MODEL, m_nPlayerModel);
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_CHAR_VISIBLE, m_Player.m_nActor, 0);
            return true;
        case DressChar:
            if (!m_Player.m_bSpawned || a[0].AsInt() != m_Player.m_nActor || m_nPlayerModel < 0 ||
                !m_ScriptEngine.ExecuteCommand(sa::COMMAND_HAS_MODEL_LOADED, m_nPlayerModel))
                return false;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_PLAYER_MODEL, m_Player.m_nPlayer, m_nPlayerModel);
            m_Player.m_nActor = actor();
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_CHAR_VISIBLE, m_Player.m_nActor, 1);
            log << "PLAYER dressed model=" << m_nPlayerModel << " actor=" << m_Player.m_nActor << std::endl;
            return true;
        case LoadSpecialModel:
        {
            const auto& name = a.at(1).val.str;
            if (a[0].AsInt() != 0 || !m_OutfitModels.contains(name))
                return false;
            m_nPlayerModel = m_OutfitModels.at(name);
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_REQUEST_MODEL, m_nPlayerModel);
            log << "PLAYER request outfit=" << name << " model=" << m_nPlayerModel << "\n" << std::flush;
            return true;
        }
        case StorePlayerOutfit:
            m_Player.m_Outfit = a.at(0).val.str;
            return true;
        case LoadAllModels:
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_LOAD_ALL_MODELS_NOW);
            return true;
        case CreatePlayer:
        {
            Require(!m_Player.m_bSpawned && a[0].AsInt() == 0 && a.at(4).ptr, "Invalid LCS player request");
            Require(m_nPlayerModel > 0 &&
                        m_ScriptEngine.ExecuteCommand(sa::COMMAND_HAS_MODEL_LOADED, m_nPlayerModel),
                    "LCS player model not loaded");
            const float x = a[1].AsFloat(), y = a[2].AsFloat(), z = a[3].AsFloat();
            log << "PLAYER request position=" << x << "," << y << "," << z << "\n" << std::flush;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_REQUEST_COLLISION, x, y);
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_LOAD_SCENE, x, y, z);
            m_Zones.UpdateLevel({x, y, z});
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_CREATE_PLAYER, a[0].AsInt(), x, y, z, sa::tScriptOutput{0});
            m_Player.m_nPlayer = m_ScriptEngine.GetResult();
            Require(m_Player.m_nPlayer == a[0].AsInt(), "LCS player slot mismatch");
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_PLAYER_MODEL, m_Player.m_nPlayer, m_nPlayerModel);
            m_Player.m_nActor = actor();
            // Establish the native camera before scene streaming uses its FOV
            // to compute the spawn radius for the first generator update.
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_CAMERA_BEHIND_PLAYER);
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_RESTORE_CAMERA_JUMPCUT);
            m_Player.m_bSpawned = true;
            a[4].Set(m_Player.m_nPlayer);
            log << "PLAYER created index=" << m_Player.m_nPlayer << " actor=" << m_Player.m_nActor << "\n"
                << std::flush;
            return true;
        }
        case IsPlayerPlaying:
            thread.UpdateCompareFlag(
                m_Player.m_bSpawned && m_Player.m_nPlayer == a.at(0).AsInt() &&
                    m_ScriptEngine.ExecuteCommand(sa::COMMAND_IS_PLAYER_PLAYING, m_Player.m_nPlayer),
                command.neg);
            return true;
        case IsCharInModel:
        {
            const int handle = a.at(0).AsInt();
            thread.UpdateCompareFlag(
                handle > 0 && m_ScriptEngine.ExecuteCommand(sa::COMMAND_DOES_CHAR_EXIST, handle) &&
                    m_ScriptEngine.ExecuteCommand(sa::COMMAND_IS_CHAR_IN_ANY_CAR, handle) &&
                    m_ScriptEngine.ExecuteCommand(sa::COMMAND_IS_CHAR_IN_MODEL, handle,
                                                  m_ModelInfo.Store().GetVehicleModel(a[1].AsInt())),
                command.neg);
            return true;
        }
        case IsCharOnBike:
        {
            const int handle = a.at(0).AsInt();
            thread.UpdateCompareFlag(IsPedValid(handle) &&
                                         m_ScriptEngine.ExecuteCommand(sa::COMMAND_IS_CHAR_ON_ANY_BIKE, handle),
                                     command.neg);
            return true;
        }
        case IsCharAlive:
        {
            const int handle = a.at(0).AsInt();
            thread.UpdateCompareFlag(IsPedValid(handle) &&
                                         !m_ScriptEngine.ExecuteCommand(sa::COMMAND_IS_CHAR_DEAD, handle),
                                     command.neg);
            return true;
        }
        case GetPlayerStoredWeapon:
        case GetCurrentPlayerWeapon:
        case SetCurrentPlayerWeapon:
        case WarpPlayerFromCarToCoord:
        case TurnPlayerToFaceChar:
        case StopPlayerLooking:
        case IsPlayerInCar:
        case ClearWantedLevel:
        case IsPlayerInAngledArea3D:
        case LocatePlayerAnyMeans2D:
        case StoreWantedLevel:
        case IsPlayerInTaxi:
        case IsPlayerInBoat:
        case IsPlayerFlying:
        case IsPlayerOnFoot:
        case CanPlayerStartMission:
        case IsPlayerInArea2D:
        case IsPlayerInAreaOnFoot2D:
        case IsPlayerInZone:
        case GetPlayerHeading:
        case IsPlayerInModel:
        case IsPlayerOnBike:
        case StorePlayerCarNoSave:
        case LocatePlayerAnyMeans3D:
        case IsPlayerInAreaInCar3D:
        case IsPlayerInArea3D:
        case IsPlayerInAreaOnFoot3D:
        case LocatePlayerInCar3D:
        case LocatePlayerOnFoot3D:
        case PoliceIgnorePlayer:
        case IsPlayerInAnyCar:
        case GetPlayerCoordinates:
        case SetPlayerCoordinates:
        case GetPlayerChar:
        case SetPlayerHeading:
        case SetPlayerVisible:
        case EveryoneIgnorePlayer:
            if (!m_Player.m_bSpawned || m_Player.m_nPlayer != a[0].AsInt())
                return false;
            break;
        default:
            return false;
        }
        switch (command.operation)
        {
        case GetPlayerStoredWeapon:
        case GetCurrentPlayerWeapon:
        {
            int type;
            if (command.operation == GetPlayerStoredWeapon)
            {
                auto ped = reinterpret_cast<u8*(__cdecl*)(int)>(sa::addr::GetPed)(m_Player.m_nActor);
                if (!ped)
                    return false;
                type = *reinterpret_cast<const int*>(ped + sa::addr::PedSavedWeapon);
            }
            else
            {
                m_ScriptEngine.ExecuteCommand(sa::COMMAND_GET_CURRENT_CHAR_WEAPON, m_Player.m_nActor,
                                              sa::tScriptOutput{0});
                type = m_ScriptEngine.GetResult();
            }
            const int weapon = CWeapon::ToLiberty(type);
            if (weapon < 0)
                return false;
            a[1].Set(weapon);
            break;
        }
        case SetCurrentPlayerWeapon:
        {
            const int type = CWeapon::FromLiberty(a[1].AsInt());
            if (type < 0 || type == 55)
                return false;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_CURRENT_CHAR_WEAPON, m_Player.m_nActor, type);
            break;
        }
        case WarpPlayerFromCarToCoord:
            PlacePed(m_Player.m_nActor, ResolveScriptGround({a[1].AsFloat(), a[2].AsFloat(), a[3].AsFloat()}),
                     true);
            break;
        case TurnPlayerToFaceChar:
            if (!IsPedValid(a[1].AsInt()))
                return false;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_CHAR_HEADING, m_Player.m_nActor,
                                          (GetPosition(a[1].AsInt()) - GetPosition(m_Player.m_nActor)).Heading());
            break;
        case StopPlayerLooking:
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_CLEAR_LOOK_AT, m_Player.m_nActor);
            break;
        case IsPlayerInCar:
            thread.UpdateCompareFlag(
                IsVehicleValid(a[1].AsInt()) &&
                    m_ScriptEngine.ExecuteCommand(sa::COMMAND_IS_CHAR_IN_CAR, m_Player.m_nActor, a[1].AsInt()),
                command.neg);
            break;
        case ClearWantedLevel:
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_CLEAR_WANTED_LEVEL, m_Player.m_nPlayer);
            break;
        case IsPlayerInAngledArea3D:
        {
            const float x = a[1].AsFloat(), y = a[2].AsFloat();
            const float dx = a[4].AsFloat() - x, dy = a[5].AsFloat() - y;
            const float width = a[7].AsFloat(), length = std::hypot(dx, dy);
            Require(length > 0 && width != 0 && !a[8].AsInt(), "Invalid or highlighted LCS angled area");
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_GET_CHAR_COORDINATES, m_Player.m_nActor,
                                          sa::tScriptOutput{0}, sa::tScriptOutput{1}, sa::tScriptOutput{2});
            const float px = m_ScriptEngine.GetFloatResult(0) - x, py = m_ScriptEngine.GetFloatResult(1) - y;
            const float along = (px * dx + py * dy) / length;
            const float across = (py * dx - px * dy) / length;
            const float z = m_ScriptEngine.GetFloatResult(2);
            thread.UpdateCompareFlag(along >= 0 && along <= length && across >= std::min(0.f, width) &&
                                         across <= std::max(0.f, width) &&
                                         z >= std::min(a[3].AsFloat(), a[6].AsFloat()) &&
                                         z <= std::max(a[3].AsFloat(), a[6].AsFloat()),
                                     command.neg);
            break;
        }
        case CanPlayerStartMission:
        {
            auto ped = reinterpret_cast<void*(__cdecl*)(int)>(sa::addr::GetPed)(m_Player.m_nActor);
            thread.UpdateCompareFlag(
                ped && reinterpret_cast<bool(__thiscall*)(void*)>(sa::addr::CanPlayerStartMission)(ped),
                command.neg);
            break;
        }
        case StoreWantedLevel:
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_STORE_WANTED_LEVEL, m_Player.m_nPlayer,
                                          sa::tScriptOutput{0});
            a.at(1).Set(m_ScriptEngine.GetResult());
            break;
        case IsPlayerInTaxi:
        {
            bool taxi = false;
            if (m_ScriptEngine.ExecuteCommand(sa::COMMAND_IS_CHAR_IN_ANY_CAR, m_Player.m_nActor))
            {
                m_ScriptEngine.ExecuteCommand(sa::COMMAND_STORE_CAR_CHAR_IS_IN_NO_SAVE, m_Player.m_nActor,
                                              sa::tScriptOutput{0});
                m_ScriptEngine.ExecuteCommand(sa::COMMAND_GET_CAR_MODEL, m_ScriptEngine.GetResult(),
                                              sa::tScriptOutput{0});
                taxi = m_ModelInfo.Store().IsTaxi(m_ScriptEngine.GetResult());
            }
            thread.UpdateCompareFlag(taxi, command.neg);
            break;
        }
        case IsPlayerFlying:
        case IsPlayerInBoat:
        case IsPlayerOnFoot:
        {
            const auto op = command.operation == IsPlayerFlying   ? sa::COMMAND_IS_CHAR_IN_FLYING_VEHICLE
                            : command.operation == IsPlayerInBoat ? sa::COMMAND_IS_CHAR_IN_ANY_BOAT
                                                                  : sa::COMMAND_IS_CHAR_ON_FOOT;
            thread.UpdateCompareFlag(m_ScriptEngine.ExecuteCommand(op, m_Player.m_nActor), command.neg);
            break;
        }
        case LocatePlayerAnyMeans2D:
        case IsPlayerInArea2D:
        case IsPlayerInAreaOnFoot2D:
        {
            const auto op = command.operation == LocatePlayerAnyMeans2D ? sa::COMMAND_LOCATE_CHAR_ANY_MEANS_2D
                            : command.operation == IsPlayerInArea2D     ? sa::COMMAND_IS_CHAR_IN_AREA_2D
                                                                        : sa::COMMAND_IS_CHAR_IN_AREA_ON_FOOT_2D;
            thread.UpdateCompareFlag(m_ScriptEngine.ExecuteCommand(op, m_Player.m_nActor, a[1].AsFloat(),
                                                                   a[2].AsFloat(), a[3].AsFloat(), a[4].AsFloat(),
                                                                   a[5].AsInt()),
                                     command.neg);
            break;
        }
        case IsPlayerInZone:
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_GET_CHAR_COORDINATES, m_Player.m_nActor,
                                          sa::tScriptOutput{0}, sa::tScriptOutput{1}, sa::tScriptOutput{2});
            thread.UpdateCompareFlag(
                m_Zones.InZone(a[1].val.str, {m_ScriptEngine.GetFloatResult(0), m_ScriptEngine.GetFloatResult(1),
                                              m_ScriptEngine.GetFloatResult(2)}),
                command.neg);
            break;
        case GetPlayerHeading:
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_GET_CHAR_HEADING, m_Player.m_nActor, sa::tScriptOutput{0});
            a.at(1).Set(scm::SCRIPT_VAR::FromFloat(m_ScriptEngine.GetFloatResult(0)));
            break;
        case IsPlayerInModel:
            thread.UpdateCompareFlag(
                m_ScriptEngine.ExecuteCommand(sa::COMMAND_IS_CHAR_IN_ANY_CAR, m_Player.m_nActor) &&
                    m_ScriptEngine.ExecuteCommand(sa::COMMAND_IS_CHAR_IN_MODEL, m_Player.m_nActor,
                                                  m_ModelInfo.Store().GetVehicleModel(a[1].AsInt())),
                command.neg);
            break;
        case StorePlayerCarNoSave:
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_STORE_CAR_CHAR_IS_IN_NO_SAVE, m_Player.m_nActor,
                                          sa::tScriptOutput{0});
            if (const int vehicle = m_ScriptEngine.GetResult();
                vehicle > 0 && !m_Vehicles.m_Cars.Contains(vehicle))
                m_Vehicles.m_Cars.Register(vehicle, 0);
            a.at(1).Set(m_ScriptEngine.GetResult());
            break;
        case IsPlayerOnBike:
            thread.UpdateCompareFlag(
                m_ScriptEngine.ExecuteCommand(sa::COMMAND_IS_CHAR_ON_ANY_BIKE, m_Player.m_nActor), command.neg);
            break;
        case PoliceIgnorePlayer:
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_POLICE_IGNORE_PLAYER, m_Player.m_nPlayer, a[1].AsInt());
            break;
        case IsPlayerInAnyCar:
            thread.UpdateCompareFlag(
                m_ScriptEngine.ExecuteCommand(sa::COMMAND_IS_CHAR_IN_ANY_CAR, m_Player.m_nActor), command.neg);
            break;
        case IsPlayerInArea3D:
        case IsPlayerInAreaOnFoot3D:
        case LocatePlayerInCar3D:
        case LocatePlayerOnFoot3D:
        case LocatePlayerAnyMeans3D:
        case IsPlayerInAreaInCar3D:
        {
            auto op = command.operation == LocatePlayerInCar3D      ? sa::COMMAND_LOCATE_CHAR_IN_CAR_3D
                      : command.operation == LocatePlayerAnyMeans3D ? sa::COMMAND_LOCATE_CHAR_ANY_MEANS_3D
                      : command.operation == IsPlayerInAreaInCar3D  ? sa::COMMAND_IS_CHAR_IN_AREA_IN_CAR_3D
                      : command.operation == IsPlayerInArea3D       ? sa::COMMAND_IS_CHAR_IN_AREA_3D
                      : command.operation == IsPlayerInAreaOnFoot3D ? sa::COMMAND_IS_CHAR_IN_AREA_ON_FOOT_3D
                                                                    : sa::COMMAND_LOCATE_CHAR_ON_FOOT_3D;
            thread.UpdateCompareFlag(m_ScriptEngine.ExecuteCommand(op, m_Player.m_nActor, a[1].AsFloat(),
                                                                   a[2].AsFloat(), a[3].AsFloat(), a[4].AsFloat(),
                                                                   a[5].AsFloat(), a[6].AsFloat(), a[7].AsInt()),
                                     command.neg);
            break;
        }
        case SetPlayerCoordinates:
        {
            const float x = a.at(1).AsFloat(), y = a[2].AsFloat();
            const CVector at{x, y, a[3].AsFloat()};
            if (at.z <= -100.f)
                SelectArea(m_nArea, {x, y, 0.f});
            const auto position = ResolveScriptGround(at);
            PlacePed(m_Player.m_nActor, position);
            m_Zones.UpdateLevel(position);
            break;
        }
        case GetPlayerCoordinates:
        {
            Require(a.at(1).ptr && a.at(2).ptr && a.at(3).ptr, "Missing LCS position output");
            const int handle = m_Player.m_nActor;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_GET_CHAR_COORDINATES, handle, sa::tScriptOutput{0},
                                          sa::tScriptOutput{1}, sa::tScriptOutput{2});
            for (int i = 0; i < 3; ++i)
                a[1 + i].Set(scm::SCRIPT_VAR::FromFloat(m_ScriptEngine.GetFloatResult(i)));
            break;
        }
        case GetPlayerChar:
            m_Player.m_nActor = actor();
            a.at(1).Set(m_Player.m_nActor);
            break;
        case SetPlayerHeading:
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_CHAR_HEADING, m_Player.m_nActor, a[1].AsFloat());
            break;
        case SetPlayerVisible:
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_CHAR_VISIBLE, m_Player.m_nActor, a[1].AsInt());
            break;
        case EveryoneIgnorePlayer:
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_EVERYONE_IGNORE_PLAYER, m_Player.m_nPlayer,
                                          a[1].AsInt());
            break;
        default:
            return false;
        }
        return true;
    }
} // namespace stories
