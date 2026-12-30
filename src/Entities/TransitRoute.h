#pragma once
#include "Core/Vector.h"

namespace stories
{
    class CTransitRoute
    {
    public:
        struct tNode
        {
            CVector position;
            float distance;
        };
        struct tInterval
        {
            float time, distance, speed, acceleration;
            bool Stopped() const { return speed == 0 && acceleration == 0; }
        };
        struct tSample
        {
            float distance, speed;
            bool stopped;
            float door;
        };
        void Load(std::istream& input, unsigned stops);
        float Wrap(float distance) const;
        unsigned Index(float distance) const;
        CVector Point(float distance) const;
        tSample Sample(unsigned clock, unsigned period) const;
        unsigned StopTime(unsigned stop, unsigned period) const;
        float m_fLength = 0, m_fDuration = 0;
        std::vector<tNode> m_Nodes;
        std::vector<tInterval> m_Intervals;
    };
}
