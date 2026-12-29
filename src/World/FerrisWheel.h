#pragma once
#include "Core/Vector.h"
#include <array>

namespace stories
{
    class CWorld;
    class CFerrisWheel
    {
    public:
        CFerrisWheel();
        void Process(CWorld& world, CVector observer, unsigned dt);
        void Remove(CWorld& world);
        void RequestStop();
        void Resume();
        int GetCabin(CWorld& world, int index) const;

    private:
        bool FindHub(int model);
        CVector GetPosition(unsigned index) const;
        std::array<int, 12> m_Cabins;
        CVector m_Centre{};
        int m_nModel = -1;
        unsigned m_nRetry = 0;
        float m_fAngle = 0.f, m_fSpeed = 0.f, m_fStopDistance = 0.f;
        bool m_bLocated = false, m_bStop = false;
    };
} // namespace stories
