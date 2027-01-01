#pragma once
#include "Entities/TransitRoute.h"

namespace stories
{
    class CWorld;
    class CPlane
    {
    public:
        void Load(CWorld& world);
        void Process(CWorld& world);
        void Clear(CWorld& world);
        int PoliceHeli() const { return m_nPoliceHeli; }
        const auto& Handles() const { return m_Handles; }

    private:
        CTransitRoute m_Route;
        std::array<int, 3> m_Handles{};
        int m_nSource = 0, m_nModel = 0, m_nPoliceHeli = 0;
        float m_fTakeoff = 0, m_fLanding = 0;
    };
}
