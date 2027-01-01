#include "Platform/SA/Addresses.h"
#include "Renderer/Camera.h"
#include "World/World.h"
namespace stories
{
    void CCamera::SampleVehicle(int car, CVector position, uint64_t now)
    {
        // A script may follow one horizontal axis and clamp the other at
        // the edge of a room. Only extrapolate axes moving with the target.
        const auto eye = m_Eye - m_ScriptEye;
        const bool continuous = car == m_nFixedVehicle && now - m_nSampleTime < 150;
        if (!continuous)
            m_LastTarget = m_PriorTarget = position;
        // Global player coordinates can be written by another thread after
        // this shot. Match the displacement to either SCM sample. Keep a
        // constant offset only for as long as the script continues to follow.
        const auto sample = [continuous](float change, float current, float last, float prior, bool& follows) {
            const float live = std::abs(change - (current - last));
            const float delayed = std::abs(change - (last - prior));
            follows = continuous && change != 0.f && std::abs(change) < 2.f &&
                      std::min(live, delayed) <= .0002f;
            return delayed < live ? last : current;
        };
        m_ScriptTarget.x = sample(eye.x, position.x, m_LastTarget.x, m_PriorTarget.x, m_bTrackX);
        m_ScriptTarget.y = sample(eye.y, position.y, m_LastTarget.y, m_PriorTarget.y, m_bTrackY);
        m_PriorTarget = m_LastTarget;
        m_LastTarget = position;
        m_ScriptEye = m_Eye;
        m_nSampleTime = now;
        m_nFixedVehicle = car;
    }

    void CCamera::Aim(sa::CScriptEngine& sa, tCameraShot s)
    {
        m_nFixedVehicle = -1;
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

    void CCamera::CancelPan()
    {
        m_nFixedVehicle = -1;
        m_bPendingPan = false;
        m_nBlend = 0;
        m_nDuration = 0;
    }

    void CCamera::Process(sa::CScriptEngine& sa, uint64_t now)
    {
        // A script can issue 02B4 on either side of 00BA before the next
        // camera update. Consume the parameters once, after the VM yields.
        if (m_bPendingPan)
        {
            m_bPendingPan = false;
            m_nDuration = std::max(0, m_nBlend);
            m_nBlend = 0;
            m_nStart = now;
            if (!m_nDuration)
                Aim(sa, m_Dest);
        }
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
} // namespace stories
