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
        const int playerModel = m_ModelInfo.GetModelId(0);
        Require(playerModel > 0, "Missing player model");
        m_ScriptEngine.ExecuteCommand(sa::COMMAND_REQUEST_MODEL, playerModel);
        m_ScriptEngine.ExecuteCommand(sa::COMMAND_LOAD_ALL_MODELS_NOW);
        Require(m_ScriptEngine.ExecuteCommand(sa::COMMAND_HAS_MODEL_LOADED, playerModel), "Victor did not stream");
        m_Scripts.m_Log << "HOST Victor streamed\n" << std::flush;
        m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_PLAYER_MODEL, m_Player.m_nPlayer, playerModel);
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
        // LCS player arguments are slots. Lower only that operand, preserving all SCM outputs.
        auto playerAsChar = [&](scm::eOperation operation, size_t index)
        {
            if (IsVcs() || !IsScriptPlayer(a.at(index).AsInt()))
                return false;
            auto translated = command;
            translated.args[index] = {scm::SCRIPT_VAR(m_Player.m_nActor)};
            translated.operation = operation;
            return ProcessWorldCommands(thread, translated);
        };
        switch (command.operation)
        {
        case EnablePlayerControlCamera:
            // SA CPad::bCamera is the low bit. Preserve script and menu locks.
            *reinterpret_cast<uint16_t*>(sa::addr::ControlsDisabled) &= ~1u;
            return true;
        case SetPlayerCanDoDriveBy:
            if (!IsScriptPlayer(a[0].AsInt()))
                return false;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_PLAYER_CAN_DO_DRIVE_BY, m_Player.m_nPlayer, a[1].AsInt());
            return true;
        case SetPlayerCurrentWeaponAmmoInClip:
        {
            using namespace sa::addr;
            auto* ped = reinterpret_cast<u8*(__cdecl*)(int)>(GetPed)(m_Player.m_nActor);
            if (!ped || ped[PedActiveWeaponSlot] > DetonatorSlot)
                return false;
            if (a[0].AsInt())
                *reinterpret_cast<int*>(ped + PedWeapons + ped[PedActiveWeaponSlot] * WeaponSize + WeaponClip) =
                    a[0].AsInt();
            return true;
        }
        case FreezeAllPlayerFollowers:
            if (!IsScriptPlayer(a[0].AsInt()))
                return false;
            for (const auto& [ped, state] : m_Peds.m_State)
                if (state.leader == m_Player.m_nActor && IsPedValid(ped))
                    m_ScriptEngine.ExecuteCommand(sa::COMMAND_FREEZE_CHAR_POSITION, ped, a[1].AsInt());
            return true;
        case IsPlayerPressingHorn:
            if (!IsScriptPlayer(a[0].AsInt()))
                return false;
            thread.UpdateCompareFlag(m_ScriptEngine.ExecuteCommand(sa::COMMAND_IS_PLAYER_PRESSING_HORN,
                                                                   m_Player.m_nPlayer), command.neg);
            return true;
        case HasSpecialCharacterLoaded:
        {
            const int slot = a[0].AsInt();
            if (slot < 1 || slot > 21)
                return false;
            const int model = m_ModelInfo.GetModelId(109 + slot - 1);
            thread.UpdateCompareFlag(model >= 0 && m_ScriptEngine.ExecuteCommand(sa::COMMAND_HAS_MODEL_LOADED, model),
                                     command.neg);
            return true;
        }
        case IsPlayerHealthGreater:
            return playerAsChar(IsCharHealthGreater, 0);
        case SetCharObjGotoPlayerOnFoot:
            return playerAsChar(SetCharObjGotoCharOnFoot, 1);
        case CharLookAtPlayerAlways:
            return playerAsChar(CharLookAtCharAlways, 1);
        case IsPlayerStopped:
            return playerAsChar(IsCharStopped, 0);
        case LocateStoppedPlayerOnFoot3D:
            return playerAsChar(LocateStoppedCharOnFoot3d, 0);
        case StoreCarPlayerIsIn:
            return playerAsChar(StoreCarCharIsIn, 0);
        case LocatePlayerAnyMeans2D:
            return playerAsChar(LocateCharAnyMeans2d, 0);
        case IsPlayerInArea2D:
            return playerAsChar(IsCharInArea2d, 0);
        case IsPlayerInAreaOnFoot2D:
            return playerAsChar(IsCharInAreaOnFoot2d, 0);
        case IsPlayerInArea3D:
            return playerAsChar(IsCharInArea3d, 0);
        case IsPlayerInAreaOnFoot3D:
            return playerAsChar(IsCharInAreaOnFoot3d, 0);
        case IsPlayerInAreaInCar3D:
            return playerAsChar(IsCharInAreaInCar3d, 0);
        case LocatePlayerOnFoot3D:
            return playerAsChar(LocateCharOnFoot3d, 0);
        case LocatePlayerInCar3D:
            return playerAsChar(LocateCharInCar3d, 0);
        case LocatePlayerAnyMeans3D:
            return playerAsChar(LocateCharAnyMeans3d, 0);
        case LocatePlayerOnFoot2D:
            return playerAsChar(LocateCharOnFoot2d, 0);
        case LocatePlayerInCar2D:
            return playerAsChar(LocateCharInCar2d, 0);
        case LocatePlayerInCarChar2D:
            return playerAsChar(LocateCharInCarChar2d, 0);
        case LocatePlayerOnFootChar3D:
            return playerAsChar(LocateCharOnFootChar3d, 0);
        case LocatePlayerInCarChar3D:
            return playerAsChar(LocateCharInCarChar3d, 0);
        case LocatePlayerAnyMeansChar2D:
            return playerAsChar(LocateCharAnyMeansChar2d, 0);
        case LocatePlayerOnFootChar2D:
            return playerAsChar(LocateCharOnFootChar2d, 0);
        case LocateStoppedPlayerInCar2D:
            return playerAsChar(LocateStoppedCharInCar2d, 0);
        case LocateStoppedPlayerInCar3D:
            return playerAsChar(LocateStoppedCharInCar3d, 0);
        case LocatePlayerAnyMeansChar3D:
            return playerAsChar(LocateCharAnyMeansChar3d, 0);
        case HasCharSpottedPlayer:
            return playerAsChar(HasCharSpottedChar, 1);
        case SetPlayerAmmo:
            return playerAsChar(SetCharAmmo, 0);
        case GiveWeaponToPlayer:
            return playerAsChar(GiveWeaponToChar, 0);
        case TurnPlayerToFaceCoord:
            return playerAsChar(TurnCharToFaceCoord, 0);
        case SetCharObjKillPlayerOnFoot:
            return playerAsChar(SetCharObjKillCharOnFoot, 1);
        case SetCharObjKillPlayerAnyMeans:
            return playerAsChar(SetCharObjKillCharAnyMeans, 1);
        case SetCharObjFleePlayerOnFootAlways:
            return playerAsChar(SetCharObjFleeCharOnFootAlways, 1);
        case TieCharToPlayer:
            return playerAsChar(TieChar, 1);
        case LocatePlayerAnyMeansCar2D:
            return playerAsChar(LocateCharAnyMeansCar2d, 0);
        case LocatePlayerInCarCar2d:
            return playerAsChar(LocateCharInCarCar2d, 0);
        case TurnCharToFacePlayer:
            return playerAsChar(TurnCharToFaceChar, 1);
        case SetPlayerHealth:
            return playerAsChar(SetCharHealth, 0);
        case PlayerLookAtCharAlways:
            return playerAsChar(CharLookAtCharAlways, 0);
        case IsCurrentPlayerWeapon:
            return playerAsChar(IsCurrentCharWeapon, 0);
        case IsPlayerShooting:
            return playerAsChar(IsCharShooting, 0);
        case WarpPlayerIntoCar:
            return playerAsChar(WarpCharIntoCar, 0);
        case GetAmmoInPlayerWeapon:
            return playerAsChar(GetAmmoInCharWeapon, 0);
        case IsPlayerSittingInAnyCar:
            return playerAsChar(IsCharSittingInAnyCar, 0);
        case IsPlayerTouchingObject:
            return playerAsChar(IsCharTouchingObject, 0);
        case IsPlayerTouchingVehicle:
            return playerAsChar(IsCharTouchingVehicle, 0);
        case LocatePlayerAnyMeansCar3D:
            return playerAsChar(LocateCharAnyMeansCar3d, 0);
        case LocateStoppedPlayerAnyMeans2D:
            return playerAsChar(LocateStoppedCharAnyMeans2d, 0);
        case GetPlayerHealth:
            return playerAsChar(GetCharHealth, 0);
        case IsPlayerSittingInCar:
            return playerAsChar(IsCharSittingInCar, 0);
        case IsPlayerTargettingChar:
            return playerAsChar(IsCharTargettingChar, 0);
        case HasPlayerGotWeapon:
            return playerAsChar(HasCharGotWeapon, 0);
        case IsPlayerStillAlive:
        case IsPlayerDead:
            if (!IsScriptPlayer(a.at(0).AsInt()))
                return false;
            thread.UpdateCompareFlag(m_ScriptEngine.ExecuteCommand(sa::COMMAND_IS_PLAYER_DEAD, m_Player.m_nPlayer)
                                         == (command.operation == IsPlayerDead),
                                     command.neg);
            return true;
        case VcsMakePlayerFireProof:
            // SLUS 2D5B50 reads only a boolean and uses the focused player.
            if (!m_Player.m_bSpawned)
                return false;
            m_PlayerRules.Preserve(sa::addr::FireProof);
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_MAKE_PLAYER_FIRE_PROOF, m_Player.m_nPlayer,
                                          int(a[0].AsInt() != 0));
            return true;
        case SetPlayerUnlimitedBreath:
            // 2D6058 sets CPlayerInfo +164. At 1F30CC this prevents the
            // water meter from reaching the drowning check (02F9, 4199B0).
            if (!IsScriptPlayer(a[0].AsInt()))
                return false;
            m_PlayerRules.SetUnlimitedBreath(a[1].AsInt() != 0);
            return true;
        case IncreasePlayerMaxHealth:
        case IncreasePlayerMaxArmour:
        {
            if (!IsScriptPlayer(a[0].AsInt()))
                return false;
            const bool health = command.operation == IncreasePlayerMaxHealth;
            // Both releases add the low byte and refill the affected attribute.
            m_PlayerRules.Preserve(health ? sa::addr::MaxHealth : sa::addr::MaxArmour);
            m_ScriptEngine.ExecuteCommand(health ? sa::COMMAND_INCREASE_PLAYER_MAX_HEALTH
                                                  : sa::COMMAND_INCREASE_PLAYER_MAX_ARMOUR,
                                          m_Player.m_nPlayer, int(u8(a[1].AsInt())));
            return true;
        }
        case MakePlayerFireProof:
        case SetPlayerNeverGetsTired:
            if (!IsScriptPlayer(a.at(0).AsInt()))
                return false;
            m_PlayerRules.Preserve(command.operation == MakePlayerFireProof ? sa::addr::FireProof
                                                                            : sa::addr::InfiniteSprint);
            m_ScriptEngine.ExecuteCommand(command.operation == MakePlayerFireProof ? sa::COMMAND_MAKE_PLAYER_FIRE_PROOF
                                                                                  : sa::COMMAND_SET_PLAYER_NEVER_GETS_TIRED,
                                          m_Player.m_nPlayer, a[1].AsInt());
            return true;
        case AddArmourToPlayer:
            return playerAsChar(AddArmourToChar, 0);
        case SetGetOutOfJailFree:
            if (!IsScriptPlayer(a.at(0).AsInt()))
                return false;
            *reinterpret_cast<bool*>(sa::addr::GetOutOfJailFree) = a[1].AsInt() != 0;
            return true;
        case RestartCriticalMission:
        {
            const auto at = ResolveScriptGround({a[0].AsFloat(), a[1].AsFloat(), a[2].AsFloat()});
            reinterpret_cast<void(__cdecl*)(const CVector&, float)>(sa::addr::OverrideNextRestart)(at, a[3].AsFloat());
            reinterpret_cast<void(__thiscall*)(void*)>(sa::addr::PlayerFailedCriticalMission)(
                reinterpret_cast<void*>(sa::addr::PlayerPed));
            return true;
        }
        case UnloadSpecialCharacter:
        {
            const auto index = a.at(0).AsInt();
            if (index < 1 || index > 21)
                return false;
            const auto slot = 109 + index - 1;
            if (auto it = m_ModelInfo.m_Models.find(slot); it != m_ModelInfo.m_Models.end())
            {
                ReleaseMissionModel(it->second, thread.m_nOwnerId);
                // SLUS-21423 0x25E0F8 releases the streaming claim. The
                // special slot still names the same model until reassigned.
                if (!IsLcs() && !m_MissionModels.contains(it->second))
                    m_ModelInfo.m_Models.erase(it);
            }
            return true;
        }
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
        {
            const int h = a[0].AsInt();
            const auto& name = a.at(1).val.str;
            if (!m_Player.m_bSpawned || !IsPedValid(h) || !m_OutfitModels.contains(name))
                return false;
            // LCS requests the outfit on the actor, including script-created
            // doubles. Keep the player's model independent of other actors.
            const int model = m_OutfitModels.at(name);
            if (h == m_Player.m_nActor)
                m_nPlayerModel = model;
            else
            {
                m_Peds.m_State[h].outfit = name;
                if (thread.m_bMissionScoped)
                    m_MissionModels[model].insert(thread.m_nOwnerId);
            }
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_REQUEST_MODEL, model);
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_CHAR_VISIBLE, h, 0);
            return true;
        }
        case DressChar:
        {
            const int h = a[0].AsInt();
            if (!m_Player.m_bSpawned || !IsPedValid(h))
                return false;
            if (h == m_Player.m_nActor)
            {
                if (m_nPlayerModel < 0 ||
                    !m_ScriptEngine.ExecuteCommand(sa::COMMAND_HAS_MODEL_LOADED, m_nPlayerModel))
                    return false;
                m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_PLAYER_MODEL, m_Player.m_nPlayer, m_nPlayerModel);
                m_Player.m_nActor = actor();
                m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_CHAR_VISIBLE, m_Player.m_nActor, 1);
                log << "PLAYER dressed model=" << m_nPlayerModel << " actor=" << m_Player.m_nActor << std::endl;
                return true;
            }
            auto& state = m_Peds.m_State[h];
            const auto outfit = m_OutfitModels.find(state.outfit);
            if (outfit == m_OutfitModels.end() ||
                !m_ScriptEngine.ExecuteCommand(sa::COMMAND_HAS_MODEL_LOADED, outfit->second))
                return false;
            auto ped = reinterpret_cast<void*(__cdecl*)(int)>(sa::addr::GetPed)(h);
            if (!ped)
                return false;
            state.ClearMovement();
            state.attackTarget = -1;
            state.burstEnd = state.nextAttack = 0;
            state.waitState = 0;
            state.waitPose.clear();
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_CLEAR_CHAR_TASKS_IMMEDIATELY, h);
            reinterpret_cast<void(__thiscall*)(void*)>(sa::addr::PedDeleteRwObject)(ped);
            reinterpret_cast<void(__thiscall*)(void*, unsigned)>(sa::addr::PedSetModelIndex)(ped, outfit->second);
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_GET_CHAR_MODEL, h, sa::tScriptOutput{0});
            if (m_ScriptEngine.GetResult() != outfit->second)
                return false;
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_CHAR_VISIBLE, h, 1);
            if (!thread.m_bMissionScoped && !m_MissionModels.contains(outfit->second))
                m_ScriptEngine.ExecuteCommand(sa::COMMAND_MARK_MODEL_AS_NO_LONGER_NEEDED, outfit->second);
            log << "OUTFIT actor=" << h << " name=" << outfit->first << " model=" << outfit->second << std::endl;
            return true;
        }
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
        case IsPlayerInAngledArea2D:
        case IsPlayerInAngledArea3D:
        case ResetHavocCausedByPlayer:
        case GetHavocCausedByPlayer:
        case StoreWantedLevel:
        case IsPlayerInTaxi:
        case IsPlayerInBoat:
        case IsPlayerFlying:
        case IsPlayerOnFoot:
        case CanPlayerStartMission:
        case IsPlayerInZone:
        case GetPlayerHeading:
        case IsPlayerInModel:
        case IsPlayerOnBike:
        case StorePlayerCarNoSave:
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
                type = CurrentWeaponType(m_Player.m_nActor);
            }
            const int weapon = type == 55 ? CWeapon::ToLiberty(type)
                                          : m_ModelInfo.WeaponSource(m_Player.m_nActor, type);
            if (weapon < 0)
                return false;
            a[1].Set(weapon);
            break;
        }
        case SetCurrentPlayerWeapon:
        {
            const int type = CWeapon::FromLiberty(a[1].AsInt());
            if (type < 0)
                return false;
            // LCS selects only an owned slot. The stored weapon can be UNIDENTIFIED after driving.
            for (int slot = 0; slot < 13; ++slot)
            {
                m_ScriptEngine.ExecuteCommand(sa::COMMAND_GET_CHAR_WEAPON_IN_SLOT, m_Player.m_nActor, slot + 1,
                                              sa::tScriptOutput{0}, sa::tScriptOutput{1}, sa::tScriptOutput{2});
                if (m_ScriptEngine.GetResult() == type && m_ModelInfo.WeaponSource(m_Player.m_nActor, type, slot) == a[1].AsInt())
                {
                    m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_CURRENT_CHAR_WEAPON, m_Player.m_nActor, type);
                    break;
                }
            }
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
        case IsPlayerInAngledArea2D:
        case IsPlayerInAngledArea3D:
        {
            const bool flat = command.operation == IsPlayerInAngledArea2D;
            const float x = a[1].AsFloat(), y = a[2].AsFloat();
            const float dx = a[flat ? 3 : 4].AsFloat() - x, dy = a[flat ? 4 : 5].AsFloat() - y;
            const float width = a[flat ? 5 : 7].AsFloat(), length = std::hypot(dx, dy);
            Require(length > 0 && width != 0 && !a[flat ? 6 : 8].AsInt(), "Invalid or highlighted LCS angled area");
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_GET_CHAR_COORDINATES, m_Player.m_nActor,
                                          sa::tScriptOutput{0}, sa::tScriptOutput{1}, sa::tScriptOutput{2});
            const float px = m_ScriptEngine.GetFloatResult(0) - x, py = m_ScriptEngine.GetFloatResult(1) - y;
            const float along = (px * dx + py * dy) / length;
            const float across = (py * dx - px * dy) / length;
            const float z = m_ScriptEngine.GetFloatResult(2);
            thread.UpdateCompareFlag(along >= 0 && along <= length && across >= std::min(0.f, width) &&
                                         across <= std::max(0.f, width) &&
                                         (flat || (z >= std::min(a[3].AsFloat(), a[6].AsFloat()) &&
                                                   z <= std::max(a[3].AsFloat(), a[6].AsFloat()))),
                                     command.neg);
            break;
        }
        case CanPlayerStartMission:
        {
            auto ped = reinterpret_cast<u8*(__cdecl*)(int)>(sa::addr::GetPed)(m_Player.m_nActor);
            bool allowed = ped && reinterpret_cast<bool(__thiscall*)(void*)>(sa::addr::CanPlayerStartMission)(ped);
            if (!allowed && ped && IsLcs())
            {
                // LCS permits PED_ANSWER_MOBILE. SA represents it as a task,
                // and its ordinary mission gate rejects that primary task.
                const auto intel = *reinterpret_cast<u8**>(ped + sa::addr::PedIntelligence);
                constexpr int useMobilePhone = 1600; // SA TASK_COMPLEX_USE_MOBILE_PHONE
                allowed = intel && reinterpret_cast<void*(__thiscall*)(void*, int)>(sa::addr::FindActiveTaskByType)(
                                       intel + sa::addr::IntelligenceTaskManager, useMobilePhone) &&
                          reinterpret_cast<bool(__thiscall*)(void*)>(sa::addr::IsPedInControl)(ped);
            }
            thread.UpdateCompareFlag(allowed, command.neg);
            break;
        }
        case ResetHavocCausedByPlayer:
        case GetHavocCausedByPlayer:
        {
            // SA still accumulates damage in the single-player info record,
            // although its corresponding script commands have no handlers.
            auto& havoc = *reinterpret_cast<u32*>(sa::addr::PlayerHavoc);
            if (command.operation == ResetHavocCausedByPlayer)
                havoc = 0;
            else
                a.at(1).Set(std::bit_cast<int>(havoc));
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
