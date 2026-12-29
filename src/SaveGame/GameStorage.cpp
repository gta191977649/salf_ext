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
        Require(b.m_nMissionFlag >= 0, "No VCS mission flag");
        for (auto& thread : m_pScripts->m_VM.m_Active)
            Require(thread->m_nMissionId < 0, "Mission in progress");
        auto at = b.GetPosition(b.m_Player.m_nActor);
        p.x = at.x;
        p.y = at.y;
        p.z = at.z;
        p.area = b.m_nArea;
        p.rooms = b.m_States;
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
        sa.ExecuteCommand(sa::COMMAND_GET_FLOAT_STAT, 0, sa::tScriptOutput{0});
        p.progress = sa.GetFloatResult(0);
        sa.ExecuteCommand(sa::COMMAND_GET_FLOAT_STAT, 1, sa::tScriptOutput{0});
        p.total = sa.GetFloatResult(0);
        auto name = reinterpret_cast<const char*>(sa::addr::LastMissionPassedName);
        p.lastMission.assign(name, strnlen(name, 7));
        sa.ExecuteCommand(sa::COMMAND_GET_CURRENT_CHAR_WEAPON, b.m_Player.m_nActor, sa::tScriptOutput{0});
        p.selected = sa.GetResult();
        for (int i = 0; i < 13; i++)
        {
            sa.ExecuteCommand(sa::COMMAND_GET_CHAR_WEAPON_IN_SLOT, b.m_Player.m_nActor, i + 1, sa::tScriptOutput{0},
                              sa::tScriptOutput{1}, sa::tScriptOutput{2});
            auto& gun = p.weapons[i];
            gun.id = sa.GetResult();
            gun.ammo = gun.id ? sa.GetResult(1) : 0;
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
                auto p = save::Unpack(CGenericGameStorage::ms_PendingWrite);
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
                // SAVE_01 in the PS2 GXT documents a six hour time advance.
                if (p.hour >= 18)
                {
                    Require(p.days < 0x7fffffff, "VCS day count overflow");
                    ++p.days;
                }
                p.hour = (p.hour + 6) % 24;
                m_Output << "SAVE capture mission=" << p.lastMission << " cash=" << p.cash << " area=" << p.area
                         << " hp=" << p.hp << " progress=" << p.progress << " weapon=" << p.selected
                         << " time=" << p.hour << "," << p.minute << "\n"
                         << std::flush;
                CGenericGameStorage::ms_PendingWrite = save::Pack(p, m_pScripts->m_VM);
                CGenericGameStorage::Validate(CGenericGameStorage::ms_PendingWrite);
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
        sa.ExecuteCommand(sa::COMMAND_SET_CHAR_HEALTH, b.m_Player.m_nActor, p.hp);
        sa.ExecuteCommand(sa::COMMAND_GET_CHAR_ARMOUR, b.m_Player.m_nActor, sa::tScriptOutput{0});
        sa.ExecuteCommand(sa::COMMAND_ADD_ARMOUR_TO_CHAR, b.m_Player.m_nActor, p.armour - sa.GetResult());
        if (!p.lastMission.empty())
            sa.ExecuteCommand(sa::COMMAND_REGISTER_MISSION_PASSED, p.lastMission.c_str());
        sa.ExecuteCommand(sa::COMMAND_SET_INT_STAT, 147, p.passed);
        sa.ExecuteCommand(sa::COMMAND_SET_INT_STAT, sa::addr::StatDaysPassed, p.days);
        b.m_Player.m_nLargestEmpireEarning = p.largestEmpireEarning;
        b.m_Player.m_nEmpireEarnings = p.empireEarnings;
        b.m_Player.m_Driving = p.driving;
        b.m_Player.m_Empire = p.empire;
        sa.ExecuteCommand(sa::COMMAND_SET_FLOAT_STAT, 0, p.progress);
        sa.ExecuteCommand(sa::COMMAND_SET_FLOAT_STAT, 1, p.total);
        sa.ExecuteCommand(sa::COMMAND_SET_TIME_OF_DAY, p.hour, p.minute);
        sa.ExecuteCommand(sa::COMMAND_ALTER_WANTED_LEVEL, b.m_Player.m_nPlayer, p.wanted);
        sa.ExecuteCommand(sa::COMMAND_REMOVE_ALL_CHAR_WEAPONS, b.m_Player.m_nActor);
        for (auto& gun : p.weapons)
            if (gun.id)
            {
                sa.ExecuteCommand(sa::COMMAND_GET_WEAPONTYPE_MODEL, gun.id, sa::tScriptOutput{0});
                int model = sa.GetResult();
                if (model > 0 && model < 20000)
                {
                    sa.ExecuteCommand(sa::COMMAND_REQUEST_MODEL, model);
                    sa.ExecuteCommand(sa::COMMAND_LOAD_ALL_MODELS_NOW);
                    Require(sa.ExecuteCommand(sa::COMMAND_HAS_MODEL_LOADED, model), "weapon model unavailable");
                }
                sa.ExecuteCommand(sa::COMMAND_GIVE_WEAPON_TO_CHAR, b.m_Player.m_nActor, gun.id, gun.ammo);
            }
        sa.ExecuteCommand(sa::COMMAND_SET_CURRENT_CHAR_WEAPON, b.m_Player.m_nActor, p.selected);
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
                 << " mission=" << p.lastMission << " control=" << b.m_bHandedOff
                 << " opening=" << m_pScripts->GetMissionRequests(7) << "\n"
                 << std::flush;
    }
} // namespace stories
