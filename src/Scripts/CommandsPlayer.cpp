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
