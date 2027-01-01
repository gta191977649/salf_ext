#pragma once
#include "Platform/SA/Transit.h"

namespace stories
{
    class CTrain
    {
    public:
        struct tCameraNode
        {
            CVector eye, aim, minimum, maximum;
            float fov, nearClip;
        };
        struct tLine
        {
            CTransitRoute route;
            sa::CTrack track;
            std::array<int, 8> cars{};
            std::vector<tCameraNode> cameras;
            size_t currentCamera = 0;
            unsigned period = 0, clock = 0;
        };
        void Load(std::istream& input);
        void Process(CWorld& world, unsigned dt);
        void Clear(CWorld& world);
        bool Use(CWorld& world);
        bool Boarding() const { return m_nBoardingCar != 0; }
        void CycleView();
        CVector Platform(CWorld& world, const sa::tPose& pose) const;
        std::array<tLine, 2> m_Lines;
        int m_nPassengerCar = 0;

    private:
        void PlayDoorAnimation(CWorld& world, const char* clip, CVector direction);
        void UpdateView(CWorld& world, bool riding);
        int m_nBoardingCar = 0, m_nSeat = 0, m_nView = 0;
        unsigned m_nBoardingTime = 0;
        bool m_bPlaying = false;
        int m_nModel = 0;
        float m_fSide = 1;
    };
}
