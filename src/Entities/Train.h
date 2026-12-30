#pragma once
#include "Platform/SA/Transit.h"

namespace stories
{
    class CTrain
    {
    public:
        struct tLine
        {
            CTransitRoute route;
            sa::CTrack track;
            std::array<int, 8> cars{};
            unsigned period = 0, clock = 0;
        };
        void Load(std::istream& input);
        void Process(CWorld& world, unsigned dt);
        void Clear(CWorld& world);
        bool Use(CWorld& world);
        CVector Platform(CWorld& world, const sa::tPose& pose) const;
        std::array<tLine, 2> m_Lines;
        int m_nPassengerCar = 0;

    private:
        int m_nModel = 0;
        float m_fSide = 1;
    };
}
