#include "Core/Game.h"
#include "Frontend/Frontend.h"
namespace stories
{
    void CGame::SaveProbe(unsigned ms)
    {
        auto& b = *m_pWorld;
        if (!b.IsVcs() && (CGenericGameStorage::Probe(" -stories-save-store") ||
                           (CGenericGameStorage::Probe(" -stories-save-resume-cycle") &&
                            m_Captures.contains(650311))))
        {
            if (!m_bTestLiberty || !b.m_bHandedOff || b.m_bSavePending || b.m_SavePickups.empty() ||
                m_Captures.contains(650010) || b.m_CutsceneMgr.m_bPlaying ||
                b.m_ScriptEngine.ExecuteCommand(sa::COMMAND_IS_CHAR_IN_ANY_CAR, b.m_Player.m_nActor))
                return;
            for (const auto& thread : m_pScripts->m_VM.m_Active)
                if (thread->m_nMissionId >= 0)
                    return;
            if (!m_nSaveProbeAt)
                m_nSaveProbeAt = ms;
            if (ms - m_nSaveProbeAt < 2500)
                return;
            for (const auto& [id, point] : b.m_SavePickups)
                if (point.area == b.m_nArea)
                {
                    m_Output << "ASSIST approaching save pickup " << id << std::endl;
                    const auto at = point.at;
                    b.m_ScriptEngine.ExecuteCommand(sa::COMMAND_LOAD_SCENE, at.x, at.y, at.z);
                    b.PlacePed(b.m_Player.m_nActor, {at.x, at.y, at.z - 0.8f});
                    m_Captures.insert(650010);
                    break;
                }
            return;
        }
        if (!m_bRestored)
        {
            if (m_Resumed)
                return;
            // Keep the exterior shots for comparison, then use the normal skip input.
            if (!m_bRequestedSkip && m_pScripts->m_VM.m_nClock >= 14500)
            {
                ProcessKey(VK_BACK);
                m_bRequestedSkip = true;
            }
            if (m_bRequestedSkip && b.m_bHandedOff && !b.m_bPauseDisabled && m_Captures.insert(650310).second)
            {
                host::setup::menu[0x33] = 1;
                host::setup::reloadProbe = true;
            }
            return;
        }
        if (ms - m_nResumedAt >= 4300 && m_Captures.insert(650300).second)
        {
            if (!CFileMgr::HasArgument(" -stories-trace-only"))
                VcsSnapshot(650300);
            b.Ground(b.GetPosition(b.m_Player.m_nActor), "resume");
            auto p = CapturePlayer();
            m_Output << "SAVE verify cash=" << p.cash << " area=" << p.area << " hp=" << p.hp
                     << " progress=" << p.progress << " time=" << p.hour << "," << p.minute
                     << " armour=" << p.armour << " weapon=" << p.selected << " station=" << p.station
                     << " weather=" << p.weather.next << "\n"
                     << std::flush;
        }
        if (!b.IsVcs() || !CGenericGameStorage::Probe(" -stories-save-resume-"))
            return;
        if (CGenericGameStorage::Probe(" -stories-save-resume-cycle") && ms - m_nResumedAt >= 5200 &&
            m_Captures.insert(650301).second)
        {
            b.m_ScriptEngine.ExecuteCommand(sa::COMMAND_GIVE_WEAPON_TO_CHAR, b.m_Player.m_nActor,
                                            CWeapon::Resolve(b.m_ScriptEngine, 19), 75);
            b.m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_CURRENT_CHAR_WEAPON, b.m_Player.m_nActor, 22);
            b.m_ScriptEngine.ExecuteCommand(sa::COMMAND_ADD_ARMOUR_TO_CHAR, b.m_Player.m_nActor, 35);
            b.m_Weather.Set(b.m_ScriptEngine, 4, true);
        }
        // The resident script may register the pickup after the initial delay.
        if (!m_Captures.contains(650302))
        {
            if (ms - m_nResumedAt < 5700 || !b.m_bHandedOff)
                return;
            for (auto& [id, point] : b.m_SavePickups)
                if (b.m_nArea == point.area)
                {
                    auto at = point.at;
                    b.m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_CHAR_COORDINATES, b.m_Player.m_nActor, at.x,
                                                    at.y, at.z - 1.f);
                    m_Output << "SAVE TEST pickup=" << id << "\n" << std::flush;
                    m_Captures.insert(650302);
                    m_nSaveProbeAt = ms;
                    break;
                }
            return;
        }
        if (b.m_bSavePending)
        {
            m_Captures.insert(650305);
            return;
        }
        if (!m_Captures.contains(650305) || !b.m_bHandedOff)
            return;
        if (!m_Captures.contains(650303) && ms - m_nSaveProbeAt >= 3800)
        {
            auto p = CapturePlayer();
            m_Output << "SAVE post-menu control=" << b.m_bHandedOff << " cash=" << p.cash << " time=" << p.hour
                     << "," << p.minute << " active=" << b.m_bSavePending << "\n"
                     << std::flush;
            for (auto& g : b.m_EntryExitMgr.m_Gates)
                if (g.from == b.m_nArea && b.m_EntryExitMgr.IsEntryExitActive(g) &&
                    (b.GetPosition(b.m_Player.m_nActor) - g.entry).GetLength() < 40.f)
                {
                    b.m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_CHAR_COORDINATES, b.m_Player.m_nActor,
                                                    g.entry.x, g.entry.y, g.entry.z);
                    m_Captures.insert(650303);
                    m_nSaveProbeAt = ms;
                    break;
                }
        }
        if (m_Captures.contains(650303) && !b.m_nArea && ms - m_nSaveProbeAt >= 3000 &&
            m_Captures.insert(650304).second)
        {
            b.Ground(b.GetPosition(b.m_Player.m_nActor), "after-load-exit");
            VcsSnapshot(650304);
        }
    }
} // namespace stories
