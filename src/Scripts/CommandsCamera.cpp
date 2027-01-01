#include "World/World.h"
namespace stories
{
    bool CWorld::ProcessCameraCommands(scm::CRunningScript& t, const scm::tScriptCommand& d)
    {
        auto& a = d.args;
        int h = a.empty() ? 0 : a[0].AsInt();
        auto I = [&](int i) { return a.at(i).AsInt(); };
        auto F = [&](int i) { return a.at(i).AsFloat(); };
        auto xyz = [&](int i) { return CVector{F(i), F(i + 1), F(i + 2)}; };
        switch (d.operation)
        {
        case scm::eOperation::SetCameraZoom:
            // SA 0x48161D selects the follow-ped or vehicle script zoom by active mode.
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_CAMERA_ZOOM, h);
            break;
        case scm::eOperation::HasPhotographBeenTaken:
        case scm::eOperation::SetPhotographHasNotBeenTaken:
        {
            // SA 0x73C252 sets the shutter flag. SLUS 0x2D4658 reads it once.
            // Resetting the shutter must not clear individual actors' flags.
            auto& taken = *reinterpret_cast<bool*>(sa::addr::PhotographTaken);
            if (d.operation == scm::eOperation::HasPhotographBeenTaken)
                t.UpdateCompareFlag(taken, d.neg);
            taken = false;
            break;
        }
        case scm::eOperation::UnknownCommand7264:
            // SLUS 0x4062E8 collects two operands but only reads the first.
            m_Hud.m_nBinocularOwner = h ? t.m_nOwnerId : 0;
            break;
        case scm::eOperation::GetDebugCameraPosition:
        case scm::eOperation::GetDebugCameraPointAt:
        {
            // 0x333D80 reads the camera source. 0x333DD0 adds the front vector
            // once. Use the live CCam, since SA has no separate PS2 debug view.
            const auto index = *reinterpret_cast<const u8*>(sa::addr::ActiveCam);
            if (index >= 3 || a.size() != 3)
                return false;
            for (const auto& output : a)
                if (!output.ptr || output.ptr == &m_Scripts.m_VM.m_Invalid)
                    return false;
            const auto offset = index * sa::addr::CamSize;
            auto point = *reinterpret_cast<const CVector*>(sa::addr::CamSource + offset);
            if (d.operation == scm::eOperation::GetDebugCameraPointAt)
                point = point + *reinterpret_cast<const CVector*>(sa::addr::CamFront + offset);
            if (!std::isfinite(point.GetLength()))
                return false;
            a[0].Set(scm::SCRIPT_VAR::FromFloat(point.x));
            a[1].Set(scm::SCRIPT_VAR::FromFloat(point.y));
            a[2].Set(scm::SCRIPT_VAR::FromFloat(point.z));
            break;
        }
        case scm::eOperation::GetCameraVehicleZoomBase:
        case scm::eOperation::SetCameraVehicleZoomBase:
        {
            // SLUS 00287EB8 returns -1 unless the active camera is in mode 18.
            const int index = *reinterpret_cast<const u8*>(sa::addr::ActiveCam);
            if (index >= 3)
                return false;
            auto mode = *reinterpret_cast<const uint16_t*>(sa::addr::CameraMode + index * sa::addr::CamSize);
            auto& zoom = *reinterpret_cast<int*>(sa::addr::CarZoom);
            if (d.operation == scm::eOperation::GetCameraVehicleZoomBase)
                a.at(0).Set(mode == 18 ? zoom : -1);
            else if (h != -1)
            {
                if (unsigned(h) > 3)
                    return false;
                zoom = h;
            }
            break;
        }
        case scm::eOperation::UnknownCameraCommand6e11:
        case scm::eOperation::UnknownCameraCommand7521:
        {
            // SLUS 0x287DD8 and 0x287E50 only access the zoom for the active follow-ped camera.
            const int index = *reinterpret_cast<const u8*>(sa::addr::ActiveCam);
            if (index >= 3)
                return false;
            auto mode = *reinterpret_cast<const uint16_t*>(sa::addr::CameraMode + index * sa::addr::CamSize);
            auto& zoom = *reinterpret_cast<int*>(sa::addr::PedZoom);
            if (d.operation == scm::eOperation::UnknownCameraCommand6e11)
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
        case scm::eOperation::CameraLookAtEntity:
        {
            // SLUS 0x288050 gives the vehicle precedence over the ped. On release
            // the entity may have left its pool. Do not resolve stale handles.
            if (!I(2))
            {
                m_Camera.CancelPan();
                m_ScriptEngine.ExecuteCommand(sa::COMMAND_RESTORE_CAMERA_JUMPCUT);
                break;
            }
            const bool car = I(1) > 0;
            if (car ? !IsVehicleValid(I(1)) : h <= 0 || !IsPedValid(h))
                return false;
            auto target = reinterpret_cast<void*(__cdecl*)(int)>(car ? sa::addr::GetVehicle
                                                                     : sa::addr::GetPed)(car ? I(1) : h);
            m_Camera.CancelPan();
            // Bind through SA so the camera holds a registered entity reference.
            constexpr int followPed = 4, followCar = 18, jumpCut = 2;
            reinterpret_cast<void(__thiscall*)(void*, void*, int, int, int)>(sa::addr::TakeControl)(
                reinterpret_cast<void*>(sa::addr::TheCamera), target, car ? followCar : followPed, jumpCut, 1);
            break;
        }
        case scm::eOperation::ShakeCam:
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_SHAKE_CAM, h);
            break;
        case scm::eOperation::VcsSetNearClip:
            m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_NEAR_CLIP, F(0));
            break;
        case scm::eOperation::SetInterpolationParameters:
            if (IsLcs())
            {
                // LCS 0465 supplies the percentage spent stopping the previous
                // camera and the total transition time, including entity shots.
                const float stop = F(0);
                reinterpret_cast<void(__thiscall*)(void*, float, float, unsigned)>(
                    sa::addr::SetParametersForScriptInterpolation)(reinterpret_cast<void*>(sa::addr::TheCamera),
                                                                  stop, 100.f - stop, I(1));
                break;
            }
            m_Camera.m_nBlend = I(1);
            break;
        case scm::eOperation::SetFixedCameraPosition:
            m_Camera.m_Eye = xyz(0);
            // 00B9 can be followed by a moving entity target as well as
            // 00BA. SA needs the new fixed source before it takes control.
            if (IsLcs() || HasExplicitHeight(m_Camera.m_Eye))
            {
                const auto up = xyz(3);
                reinterpret_cast<void(__thiscall*)(void*, const CVector&, const CVector&)>(
                    sa::addr::SetCamPositionForFixedMode)(reinterpret_cast<void*>(sa::addr::TheCamera),
                                                          m_Camera.m_Eye, up);
            }
            else
                m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_FIXED_CAMERA_POSITION, F(0), F(1), F(2), F(3), F(4),
                                              F(5));
            break;
        case scm::eOperation::PointCameraAtPoint:
            if (IsLcs())
            {
                // Let the host blend from the actual active camera. Repeated
                // jump cuts lose the previous entity shot and its up vector.
                m_Camera.CancelPan();
                m_Camera.m_Current = {m_Camera.m_Eye, xyz(0)};
                m_ScriptEngine.ExecuteCommand(sa::COMMAND_POINT_CAMERA_AT_POINT, F(0), F(1), F(2), I(3));
                break;
            }
            m_Scripts.m_Log << "SHOT at " << m_Scripts.m_VM.m_nClock << " eye=" << m_Camera.m_Eye.x << ","
                            << m_Camera.m_Eye.y << "," << m_Camera.m_Eye.z << " blend=" << m_Camera.m_nBlend
                            << "\n"
                            << std::flush;
            m_Camera.m_Origin = m_Camera.m_Current;
            m_Camera.m_Dest = {m_Camera.m_Eye, xyz(0)};
            if (I(3) == 1)
                m_Camera.m_bPendingPan = true;
            else
            {
                m_Camera.CancelPan();
                m_Camera.Aim(m_ScriptEngine, m_Camera.m_Dest);
            }
            break;

        default:
            return false;
        }
        return true;
    }
} // namespace stories
