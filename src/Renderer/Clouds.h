#pragma once
#include "Renderer/TimeCycle.h"

namespace stories
{
    class CClouds
    {
    public:
        struct tSunLight
        {
            float strength, angle;
            bool blocked;
            u8 red;
        };
        static tSunLight SunLight(float dx, float dy, float roll, float cloudiness);
        void Update(float wind, float heading, float ticks);
        void Render(const CTimeCycle::Row& time, float coverage) const;
        std::array<void*, 5> m_apRasters{};

    private:
        double m_fRotation = 0, m_fIndividual = 0;
    };
} // namespace stories
