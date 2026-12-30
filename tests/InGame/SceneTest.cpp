#include "Core/GameResources.h"
#include "Core/Game.h"
#include "Cutscenes/CutsceneAssets.h"

namespace stories
{
    void CGame::PrepareSceneTest()
    {
        constexpr auto flag = " -stories-scene=";
        auto arg = strstr(GetCommandLineA(), flag);
        if (!arg)
            return;
        std::string first(arg + strlen(flag));
        first = first.substr(0, first.find(' '));
        const bool sweep = CFileMgr::HasArgument(" -stories-sweep");
        for (auto& item : ReadCutsceneIndex(ResourcePath("CUTSCENES")))
        {
            if (first == "ALL" || first == item.key || !m_SceneQueue.empty())
                m_SceneQueue.push_back(item.key);
            if (!sweep && !m_SceneQueue.empty())
                break;
        }
        Require(!m_SceneQueue.empty(), "unknown scene preview");
        m_nOfficeAt = 0;
        m_Output << "PREVIEW isolated scenes=" << m_SceneQueue.size()
                 << " skip=" << CFileMgr::HasArgument(" -stories-skip-scenes") << "\n"
                 << std::flush;
    }

    void CGame::SceneTest()
    {
        if (m_nSample < 6 || m_nScene >= m_SceneQueue.size())
            return;
        auto& b = *m_pWorld;
        auto& sa = b.m_ScriptEngine;
        auto& scene = b.m_CutsceneMgr;
        const auto& key = m_SceneQueue[m_nScene];
        const bool skip = CFileMgr::HasArgument(" -stories-skip-scenes");
        if (!scene.m_bPlaying)
        {
            Require(b.m_Player.m_bSpawned, "no preview player");
            m_Output << "PREVIEW load=" << key << "\n" << std::flush;
            sa.ExecuteCommand(sa::COMMAND_SET_PLAYER_CONTROL, b.m_Player.m_nPlayer, 0);
            sa.ExecuteCommand(sa::COMMAND_SWITCH_WIDESCREEN, 1);
            sa.ExecuteCommand(sa::COMMAND_DISPLAY_HUD, 0);
            sa.ExecuteCommand(sa::COMMAND_DISPLAY_RADAR, 0);
            m_nMissingAnimations = 0;
            scene.LoadCutsceneData(key);
            scene.StartCutscene();
            sa.ExecuteCommand(sa::COMMAND_SET_FADING_COLOUR, 0, 0, 0);
            sa.ExecuteCommand(sa::COMMAND_DO_FADE, 100, 1);
            return;
        }
        if (CFileMgr::HasArgument(" -stories-probe"))
        {
            for (auto second : {1u, 3u, 6u, 10u, 20u, 40u, 65u})
            {
                auto id = 500000u + unsigned(m_nScene) * 1000 + second;
                if (scene.m_nIndex >= second * 60 && m_Captures.insert(id).second)
                    VcsSnapshot(id);
            }
        }
        unsigned skinned = 0;
        for (auto& a : scene.m_aCast)
            skinned += a.IsPed();
        if (scene.m_nIndex > 10 && scene.m_nValidClips != skinned)
            ++m_nMissingAnimations;
        if (skip && scene.m_nIndex > 60)
            scene.SkipCutscene();
        if (!scene.HasCutsceneFinished())
            return;
        const bool ended = scene.m_Voice.Done();
        scene.DeleteCutsceneData();
        Require(!scene.m_bPlaying && !scene.m_bLoaded && !scene.m_Voice.m_Device, "scene cleanup");
        m_Output << "PREVIEW cleared=" << key << " skip=" << scene.m_bSkipped << " frame=" << scene.m_nIndex << "/"
                 << scene.m_Track.size() - 1 << " skin=" << scene.m_nValidClips << "/" << skinned
                 << " missed=" << m_nMissingAnimations << " audio_end=" << ended
                 << " captions=" << scene.m_nNextCue << "/" << scene.m_Cues.size()
                 << " area=" << scene.m_nSceneArea << "\n"
                 << std::flush;
        if (++m_nScene == m_SceneQueue.size())
        {
            sa.ExecuteCommand(sa::COMMAND_RESTORE_CAMERA_JUMPCUT);
            sa.ExecuteCommand(sa::COMMAND_SWITCH_WIDESCREEN, 0);
            sa.ExecuteCommand(sa::COMMAND_DISPLAY_HUD, 1);
            sa.ExecuteCommand(sa::COMMAND_DISPLAY_RADAR, 1);
            sa.ExecuteCommand(sa::COMMAND_SET_PLAYER_CONTROL, b.m_Player.m_nPlayer, 1);
            m_Output << "PREVIEW complete=" << m_nScene << "\n" << std::flush;
            if (CFileMgr::HasArgument(" -stories-background-test"))
                PostQuitMessage(0);
        }
    }
} // namespace stories
