#pragma once
#include "Platform/SA/Traffic.h"

namespace stories
{
    class CWorld;
    class CPopulation
    {
    public:
        sa::CTraffic m_Traffic;
        int m_nForcedPedType = -1;
        float m_fPedDensity = 1.f, m_fCarDensity = 1.f;
        void Process(CWorld& world, CVector centre);
        void Clear();
        static int ScriptType(int handle);
        static int FindCar(CWorld& world, float x1, float y1, float x2, float y2, int model, bool alive);
    };
}
