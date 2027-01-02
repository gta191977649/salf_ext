#include "Platform/SA/Addresses.h"
#include "Core/Game.h"
#include "Core/FileMgr.h"
namespace stories
{
    save::CPedSaveStructure CGame::CapturePlayer()
    {
        auto& b = *m_pWorld;
        auto& sa = b.m_ScriptEngine;
        save::CPedSaveStructure p;
        Require(b.m_Player.m_bSpawned && b.IsPedValid(b.m_Player.m_nActor) && !b.m_CutsceneMgr.m_bPlaying &&
                    !sa.ExecuteCommand(sa::COMMAND_IS_CHAR_IN_ANY_CAR, b.m_Player.m_nActor),
                "Save on foot");
        Require(b.m_nMissionFlag >= 0, "No script mission flag");
        for (auto& thread : m_pScripts->m_VM.m_Active)
            Require(thread->m_nMissionId < 0, "Mission in progress");
        auto at = b.GetPosition(b.m_Player.m_nActor);
        p.x = at.x;
        p.y = at.y;
        p.z = at.z;
        p.area = b.m_nArea;
        p.rooms = b.m_States;
        p.ferryEnabled = b.m_Ferry.m_bEnabled;
        p.ferryClock = b.m_Ferry.m_nClock;
        p.collectedImports = b.m_Garages.m_nCollectedImports;
        p.entrance = b.m_EntryExitMgr.m_LastEntrance;
        sa.ExecuteCommand(sa::COMMAND_GET_CHAR_HEADING, b.m_Player.m_nActor, sa::tScriptOutput{0});
        p.heading = sa.GetFloatResult(0);
        sa.ExecuteCommand(sa::COMMAND_GET_CHAR_HEALTH, b.m_Player.m_nActor, sa::tScriptOutput{0});
        p.hp = sa.GetResult();
        sa.ExecuteCommand(sa::COMMAND_GET_CHAR_ARMOUR, b.m_Player.m_nActor, sa::tScriptOutput{0});
        p.armour = sa.GetResult();
        sa.ExecuteCommand(sa::COMMAND_STORE_SCORE, b.m_Player.m_nPlayer, sa::tScriptOutput{0});
        p.cash = sa.GetResult();
        sa.ExecuteCommand(sa::COMMAND_GET_TIME_OF_DAY, sa::tScriptOutput{0}, sa::tScriptOutput{1});
        p.hour = sa.GetResult();
        p.minute = sa.GetResult(1);
        sa.ExecuteCommand(sa::COMMAND_STORE_WANTED_LEVEL, b.m_Player.m_nPlayer, sa::tScriptOutput{0});
        p.wanted = sa.GetResult();
        sa.ExecuteCommand(sa::COMMAND_GET_INT_STAT, 147, sa::tScriptOutput{0});
        p.passed = sa.GetResult();
        sa.ExecuteCommand(sa::COMMAND_GET_INT_STAT, sa::addr::StatDaysPassed, sa::tScriptOutput{0});
        p.days = sa.GetResult();
        p.largestEmpireEarning = b.m_Player.m_nLargestEmpireEarning;
        p.empireEarnings = b.m_Player.m_nEmpireEarnings;
        p.driving = b.m_Player.m_Driving;
        p.empire = b.m_Player.m_Empire;
        p.activities = b.m_Player.m_Activities;
        p.maxHealth = b.m_PlayerRules.MaxHealth();
        p.maxArmour = b.m_PlayerRules.MaxArmour();
        if (b.IsVcs())
        {
            p.mapBlips = b.m_Radar.m_MapBlips;
            sa.ExecuteCommand(sa::COMMAND_GET_INT_STAT, sa::addr::StatKillsSinceLastCheckpoint,
                              sa::tScriptOutput{0});
            p.pendingKills = sa.GetResult();
            sa.ExecuteCommand(sa::COMMAND_GET_INT_STAT, sa::addr::StatTotalLegitimateKills, sa::tScriptOutput{0});
            p.legitimateKills = sa.GetResult();
        }
        sa.ExecuteCommand(sa::COMMAND_GET_FLOAT_STAT, 0, sa::tScriptOutput{0});
        p.progress = sa.GetFloatResult(0);
        sa.ExecuteCommand(sa::COMMAND_GET_FLOAT_STAT, 1, sa::tScriptOutput{0});
        p.total = sa.GetFloatResult(0);
        auto name = reinterpret_cast<const char*>(sa::addr::LastMissionPassedName);
        p.lastMission.assign(name, strnlen(name, 7));
        sa.ExecuteCommand(sa::COMMAND_GET_CURRENT_CHAR_WEAPON, b.m_Player.m_nActor, sa::tScriptOutput{0});
        const auto actor = b.m_Player.m_nActor;
        const auto ped = reinterpret_cast<u8*(__cdecl*)(int)>(sa::addr::GetPed)(actor);
        Require(ped != nullptr, "Player not available");
        p.selected = b.m_ModelInfo.WeaponSource(actor, sa.GetResult());
        Require(p.selected >= 0, "Cannot save an unidentified equipped weapon");
        for (int i = 0; i < 13; i++)
        {
            sa.ExecuteCommand(sa::COMMAND_GET_CHAR_WEAPON_IN_SLOT, b.m_Player.m_nActor, i + 1, sa::tScriptOutput{0},
                              sa::tScriptOutput{1}, sa::tScriptOutput{2});
            auto& gun = p.weapons[i];
            const int type = sa.GetResult();
            gun.id = b.m_ModelInfo.WeaponSource(actor, type, i);
            if (gun.id < 0)
                throw std::runtime_error("Unidentified weapon in slot " + std::to_string(i) +
                                         " (type=" + std::to_string(type) + " model=" +
                                         std::to_string(sa.GetResult(2)) + ")");
            gun.ammo = gun.id ? sa.GetResult(1) : 0;
            if (gun.id)
                gun.clip = *reinterpret_cast<const int*>(ped + sa::addr::PedWeapons +
                                                        i * sa::addr::WeaponSize + sa::addr::WeaponClip);
        }
        p.weather = b.m_Weather.m_State;
        p.stored = b.m_Weather.m_Saved;
        p.hasStored = b.m_Weather.m_bStored;
        p.palette = b.m_Weather.m_nExtra;
        p.blend = b.m_Weather.m_fExtraBlend;
        p.extraOn = b.m_Weather.m_bExtraOn;
        p.freeze = b.m_bFreezeClock;
        p.station = b.m_Radio.m_nChannel;
        return p;
    }

    void CGame::ProcessStorage()
    {
        auto& b = *m_pWorld;
        if (CGenericGameStorage::ms_bSaving && CGenericGameStorage::ms_bFinished)
        {
            if (CGenericGameStorage::ms_bCommitted)
            {
                auto p = save::Unpack(CGenericGameStorage::ms_PendingWrite, nullptr, m_Profile.story);
                b.m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_TIME_OF_DAY, p.hour, p.minute);
                b.m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_INT_STAT, sa::addr::StatDaysPassed, p.days);
            }
            m_Output << "SAVE finished committed=" << CGenericGameStorage::ms_bCommitted << "\n" << std::flush;
            b.m_bSavePending = CGenericGameStorage::ms_bSaving = CGenericGameStorage::ms_bFinished =
                CGenericGameStorage::ms_bCommitted = false;
            CGenericGameStorage::ms_PendingWrite.clear();
        }
        if (b.m_bSavePending && !CGenericGameStorage::ms_bSaving)
        {
            CGenericGameStorage::ms_Failure.clear();
            CGenericGameStorage::ms_PendingWrite.clear();
            try
            {
                auto p = CapturePlayer();
                // Both PS2 games describe a six-hour advance on a successful save.
                if (p.hour >= 18)
                {
                    Require(p.days < 0x7fffffff, "Stories day count overflow");
                    ++p.days;
                }
                p.hour = (p.hour + 6) % 24;
                m_Output << "SAVE capture mission=" << p.lastMission << " cash=" << p.cash << " area=" << p.area
                         << " hp=" << p.hp << " progress=" << p.progress << " weapon=" << p.selected
                         << " time=" << p.hour << "," << p.minute << "\n"
                         << std::flush;
                CGenericGameStorage::ms_PendingWrite = save::Pack(p, m_pScripts->m_VM);
                CGenericGameStorage::Validate(CGenericGameStorage::ms_PendingWrite, m_Profile.story);
            }
            catch (const std::exception& e)
            {
                m_Output << "SAVE refused " << e.what() << "\n" << std::flush;
                CGenericGameStorage::ms_Failure = e.what();
                CGenericGameStorage::ms_PendingWrite.clear();
            }
            CGenericGameStorage::ms_bSaving = true;
            if (m_bTestMission && CFileMgr::HasArgument(" -stories-campaign-test"))
                CampaignCheckpoint();
            else
                b.m_ScriptEngine.ExecuteCommand(sa::COMMAND_ACTIVATE_SAVE_MENU);
        }
    }

    void CGame::RestorePlayer(unsigned ms)
    {
        if (!m_Resumed || m_bRestored || !m_pWorld->m_Player.m_bSpawned)
            return;
        auto& p = *m_Resumed;
        auto& b = *m_pWorld;
        auto& sa = b.m_ScriptEngine;
        // Wait for the original load script to finish placement and release control.
        if (!b.m_bHandedOff || !sa.ExecuteCommand(sa::COMMAND_IS_PLAYER_CONTROL_ON, b.m_Player.m_nPlayer))
            return;
        b.m_States = p.rooms;
        if (!b.IsVcs())
        {
            b.m_Garages.m_nCollectedImports = p.collectedImports;
            b.m_Ferry.DisableFerryPath(0, b);
            if (p.ferryEnabled)
            {
                b.m_Ferry.m_nClock = p.ferryClock;
                b.m_Ferry.EnableFerryPath(0, b);
            }
        }
        b.m_EntryExitMgr.m_LastEntrance = p.entrance;
        auto at = b.GetPosition(b.m_Player.m_nActor);
        CVector saved{p.x, p.y, p.z};
        if (b.m_nArea != p.area || (at - saved).GetLength() > 10.f || std::abs(at.z - p.z) > 2.f)
        {
            b.SelectArea(p.area, saved);
            bool found = false;
            u8* surface = nullptr;
            auto z = reinterpret_cast<float(__cdecl*)(float, float, float, bool*, u8**)>(
                sa::addr::FindGroundZFor3DCoord)(p.x, p.y, p.z + 1.f, &found, &surface);
            Require(found && std::abs(z - p.z) < 2.2f, "save point has no collision");
            b.PlacePed(b.m_Player.m_nActor, {p.x, p.y, z}, true);
            sa.ExecuteCommand(sa::COMMAND_SET_CHAR_HEADING, b.m_Player.m_nActor, p.heading);
            sa.ExecuteCommand(sa::COMMAND_SET_CAMERA_BEHIND_PLAYER);
            sa.ExecuteCommand(sa::COMMAND_RESTORE_CAMERA_JUMPCUT);
        }
        b.m_EntryExitMgr.m_pPendingGate = nullptr;
        b.m_EntryExitMgr.m_nLastGate = m_pScripts->m_VM.m_nClock;
        sa.ExecuteCommand(sa::COMMAND_STORE_SCORE, b.m_Player.m_nPlayer, sa::tScriptOutput{0});
        sa.ExecuteCommand(sa::COMMAND_ADD_SCORE, b.m_Player.m_nPlayer, p.cash - sa.GetResult());
        // SA clamps armour additions to the current limit. Restore both caps first.
        b.m_PlayerRules.SetMaxHealth(p.maxHealth);
        b.m_PlayerRules.SetMaxArmour(p.maxArmour);
        b.m_Player.m_Activities = p.activities;
        if (b.IsVcs())
            b.m_Radar.m_MapBlips = p.mapBlips;
        sa.ExecuteCommand(sa::COMMAND_SET_CHAR_HEALTH, b.m_Player.m_nActor, p.hp);
        sa.ExecuteCommand(sa::COMMAND_GET_CHAR_ARMOUR, b.m_Player.m_nActor, sa::tScriptOutput{0});
        sa.ExecuteCommand(sa::COMMAND_ADD_ARMOUR_TO_CHAR, b.m_Player.m_nActor, p.armour - sa.GetResult());
        if (!p.lastMission.empty())
            sa.ExecuteCommand(sa::COMMAND_REGISTER_MISSION_PASSED, p.lastMission.c_str());
        sa.ExecuteCommand(sa::COMMAND_SET_INT_STAT, 147, p.passed);
        if (b.IsVcs())
        {
            // 0318 rolls pending kills into the total. Restore both after restoring the story key.
            sa.ExecuteCommand(sa::COMMAND_SET_INT_STAT, sa::addr::StatKillsSinceLastCheckpoint, p.pendingKills);
            sa.ExecuteCommand(sa::COMMAND_SET_INT_STAT, sa::addr::StatTotalLegitimateKills, p.legitimateKills);
        }
        sa.ExecuteCommand(sa::COMMAND_SET_INT_STAT, sa::addr::StatDaysPassed, p.days);
        b.m_Player.m_nLargestEmpireEarning = p.largestEmpireEarning;
        b.m_Player.m_nEmpireEarnings = p.empireEarnings;
        b.m_Player.m_Driving = p.driving;
        b.m_Player.m_Empire = p.empire;
        sa.ExecuteCommand(sa::COMMAND_SET_FLOAT_STAT, 0, p.progress);
        sa.ExecuteCommand(sa::COMMAND_SET_FLOAT_STAT, 1, p.total);
        sa.ExecuteCommand(sa::COMMAND_SET_TIME_OF_DAY, p.hour, p.minute);
        sa.ExecuteCommand(sa::COMMAND_ALTER_WANTED_LEVEL, b.m_Player.m_nPlayer, p.wanted);
        const int actor = b.m_Player.m_nActor;
        auto native = [&](int id)
        {
            return b.IsVcs() ? CWeapon::ToNative(id) : CWeapon::FromLiberty(id);
        };
        sa.ExecuteCommand(sa::COMMAND_REMOVE_ALL_CHAR_WEAPONS, actor);
        b.m_ModelInfo.m_Elements.ReleaseInventory(actor);
        const auto isSmg = [](int type) { return type == 28 || type == 29 || type == 32; };
        const bool selectedSmg = isSmg(native(p.selected));
        for (const auto& gun : p.weapons)
        {
            if (!gun.id)
                continue;
            const int type = native(gun.id);
            Require(type > 0, "Missing saved weapon binding");
            // Older saves could hold an Ingram in the pistol slot alongside
            // another SMG. Keep the selected weapon when both now use slot 4.
            if (gun.id != p.selected && selectedSmg && isSmg(type))
                continue;
            sa.ExecuteCommand(sa::COMMAND_GET_WEAPONTYPE_MODEL, type, sa::tScriptOutput{0});
            const int model = sa.GetResult();
            if (model > 0)
            {
                sa.ExecuteCommand(sa::COMMAND_REQUEST_MODEL, model);
                sa.ExecuteCommand(sa::COMMAND_LOAD_ALL_MODELS_NOW);
                Require(sa.ExecuteCommand(sa::COMMAND_HAS_MODEL_LOADED, model), "weapon model unavailable");
            }
            sa.ExecuteCommand(sa::COMMAND_GIVE_WEAPON_TO_CHAR, actor, type, gun.ammo);
            const int slot = b.m_ModelInfo.RecordWeapon(actor, type, gun.id);
            auto ped = reinterpret_cast<u8*(__cdecl*)(int)>(sa::addr::GetPed)(actor);
            Require(ped && slot >= 0, "Saved weapon was not equipped");
            *reinterpret_cast<int*>(ped + sa::addr::PedWeapons + slot * sa::addr::WeaponSize +
                                    sa::addr::WeaponClip) = gun.clip;
        }
        sa.ExecuteCommand(sa::COMMAND_SET_CURRENT_CHAR_WEAPON, actor, native(p.selected));
        b.m_ModelInfo.RefreshWeapon(actor, p.selected);
        b.m_bFreezeClock = p.freeze;
        b.m_Radio.m_nChannel = p.station;
        b.m_Weather.m_Saved = p.weather;
        b.m_Weather.m_bStored = true;
        b.m_Weather.Restore(sa);
        b.m_Weather.m_Saved = p.stored;
        b.m_Weather.m_bStored = p.hasStored;
        b.m_Weather.m_nExtra = p.palette;
        b.m_Weather.m_fExtraBlend = p.blend;
        b.m_Weather.m_bExtraOn = p.extraOn;
        m_bRestored = true;
        m_nResumedAt = ms;
        sa.ExecuteCommand(sa::COMMAND_STORE_SCORE, b.m_Player.m_nPlayer, sa::tScriptOutput{0});
        m_Output << "SAVE restored cash=" << sa.GetResult() << " area=" << b.m_nArea
                 << " mission=" << p.lastMission << " control=" << b.m_bHandedOff;
        if (b.IsVcs())
            m_Output << " opening=" << m_pScripts->GetMissionRequests(7);
        else
            m_Output << " time=" << p.hour << "," << p.minute << " progress=" << p.progress;
        m_Output << std::endl;
    }
} // namespace stories
