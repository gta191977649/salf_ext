#pragma once
#include "Platform/SA/ScriptEngine.h"
#include "Core/Vector.h"
namespace stories
{
    class CCamera
    {
    public:
        tCameraShot m_Current{}, m_Origin{}, m_Dest{};
        CVector m_Eye;
        unsigned m_nDuration = 0;
        uint64_t m_nStart = 0;
        int m_nBlend = 0, m_nFixedVehicle = -1;
        bool m_bPendingPan = false;
        CVector m_ScriptEye{}, m_ScriptTarget{}, m_LastTarget{}, m_PriorTarget{};
        bool m_bTrackX = false, m_bTrackY = false;
        uint64_t m_nSampleTime = 0;
        void SampleVehicle(int car, CVector position, uint64_t now);
        void CancelPan();
        void Aim(sa::CScriptEngine& sa, tCameraShot s);
        void Process(sa::CScriptEngine& sa, uint64_t now);
    };
} // namespace stories
