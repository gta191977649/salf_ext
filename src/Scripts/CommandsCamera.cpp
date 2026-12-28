#include "World/World.h"
namespace vcs
{
    bool CWorld::ProcessCameraCommands(CRunningScript& t, const tScriptCommand& d)
    {
        auto& a = d.args;
        int h = a.empty() ? 0 : a[0].AsInt();
        auto I = [&](int i) { return a.at(i).AsInt(); };
        auto F = [&](int i) { return a.at(i).AsFloat(); };
        auto xyz = [&](int i) { return CVector{F(i), F(i + 1), F(i + 2)}; };
        switch (d.op)
        {
        case COMMAND_UNKNOWN_CAMERA_COMMAND_6E11:
        case COMMAND_UNKNOWN_CAMERA_COMMAND_7521:
        {
            // SLUS 0x287DD8 and 0x287E50 only access the zoom for the active follow-ped camera.
            const int index = *reinterpret_cast<const u8*>(sa::addr::ActiveCam);
            if (index >= 3)
                return false;
            auto mode = *reinterpret_cast<const uint16_t*>(sa::addr::CameraMode + index * sa::addr::CamSize);
            auto& zoom = *reinterpret_cast<int*>(sa::addr::PedZoom);
            if (d.op == COMMAND_UNKNOWN_CAMERA_COMMAND_6E11)
                a.at(0).Set(mode == 4 ? zoom : -1);
            // 03B6 returns -1 outside follow mode. The mode can change
            // before 03B7 restores it. SA cannot index its zoom table with
            // that sentinel, so keep the active user setting in that case.
            else if (mode == 4 && h != -1)
            {
                if (h < 0 || h > 3)
                    return false;
                zoom = h;
            }
            break;
        }
        case COMMAND_SHAKE_CAM:
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_SHAKE_CAM, h);
            break;
        case COMMAND_SET_NEAR_CLIP:
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_NEAR_CLIP, F(0));
            break;
        case COMMAND_SET_INTERPOLATION_PARAMETERS:
            m_Camera.m_nBlend = I(1);
            break;
        case COMMAND_SET_FIXED_CAMERA_POSITION:
            m_Camera.m_Eye = xyz(0);
            break;
        case COMMAND_POINT_CAMERA_AT_POINT:
            m_Scripts.m_Log << "SHOT at " << m_Scripts.m_VM.m_nClock << " eye=" << m_Camera.m_Eye.x << ","
                            << m_Camera.m_Eye.y << "," << m_Camera.m_Eye.z << " blend=" << m_Camera.m_nBlend
                            << "\n"
                            << std::flush;
            m_Camera.m_Origin = m_Camera.m_Current;
            m_Camera.m_Dest = {m_Camera.m_Eye, xyz(0)};
            m_Camera.m_nDuration = (I(3) == 1 && m_Camera.m_nBlend > 0) ? m_Camera.m_nBlend : 0;
            m_Camera.m_nBlend = 0;
            m_Camera.m_nStart = m_Scripts.m_VM.m_nClock;
            if (!m_Camera.m_nDuration)
                m_Camera.Aim(m_ScriptEngine, m_Camera.m_Dest);
            break;

        default:
            return false;
        }
        return true;
    }
} // namespace vcs
