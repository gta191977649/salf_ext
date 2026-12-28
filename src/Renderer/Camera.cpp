#include "Platform/SA/Addresses.h"
#include "Renderer/Camera.h"
#include "World/World.h"
namespace vcs
{
    void CCamera::Aim(CScriptEngine& sa, tCameraShot s)
    {
        m_Current = s;
        if (CWorld::HasExplicitHeight(s.eye) || CWorld::HasExplicitHeight(s.aim))
        {
            CVector up{};
            auto camera = reinterpret_cast<void*>(sa::addr::TheCamera);
            reinterpret_cast<void(__thiscall*)(void*, const CVector&, const CVector&)>(
                sa::addr::SetCamPositionForFixedMode)(camera, s.eye, up);
            reinterpret_cast<void(__thiscall*)(void*, const CVector&, int, int)>(sa::addr::TakeControlNoEntity)(
                camera, s.aim, 2, 1);
            return;
        }
        sa.ExecuteCommand(sa::COMMAND_SET_FIXED_CAMERA_POSITION, s.eye.x, s.eye.y, s.eye.z, 0.f, 0.f, 0.f);
        sa.ExecuteCommand(sa::COMMAND_POINT_CAMERA_AT_POINT, s.aim.x, s.aim.y, s.aim.z, 2);
    }

    void CCamera::Process(CScriptEngine& sa, uint64_t now)
    {
        if (m_nDuration)
        {
            float f = std::min(1.f, float(now - m_nStart) / m_nDuration);
            if (f >= 1)
                m_nDuration = 0;
            f = f * f * (3 - 2 * f);
            Aim(sa,
                {m_Origin.eye + (m_Dest.eye - m_Origin.eye) * f, m_Origin.aim + (m_Dest.aim - m_Origin.aim) * f});
        }
    }
} // namespace vcs
