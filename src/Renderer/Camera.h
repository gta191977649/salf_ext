#pragma once
#include "Platform/SA/ScriptEngine.h"
#include "Core/Vector.h"
namespace vcs
{
    class CCamera
    {
    public:
        tCameraShot m_Current{}, m_Origin{}, m_Dest{};
        CVector m_Eye;
        unsigned m_nDuration = 0;
        uint64_t m_nStart = 0;
        int m_nBlend = 0;
        void Aim(CScriptEngine& sa, tCameraShot s);
        void Process(CScriptEngine& sa, uint64_t now);
    };
} // namespace vcs
