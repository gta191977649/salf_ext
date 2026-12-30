#pragma once
#include "Platform/SA/Transit.h"

namespace stories
{
    class CFerry
    {
    public:
        static constexpr unsigned Period = 0x40000;
        struct tBoat
        {
            int handle = 0;
            sa::tPose pose{};
            bool docked = false, front = true, opening = false;
            float door = 0, wakeDistance = 0;
            unsigned wakes = 0;
            int gate = 0;
            bool pendingHorn = false;
            std::vector<int> cargo;
        };
        void Load(std::istream& input);
        void EnableFerryPath(int path, CWorld& world);
        void DisableFerryPath(int path, CWorld& world);
        void Process(CWorld& world, unsigned dt);
        void SetDoor(int id, bool open, CVector player);
        void FinishDoor(int id);
        void Skip(int id);
        int Closest(CVector at) const;
        bool Supports(int vehicle) const;
        CVector BoardingSpace(int id, int use, int style, int position) const;
        bool m_bDisabled = false, m_bDeck = false, m_bEnabled = false;
        unsigned m_nClock = 0;
        std::array<tBoat, 2> m_Boats;
        CTransitRoute m_Route;

    private:
        void Secure(CWorld& world, tBoat& boat);
        void Release(CWorld& world, tBoat& boat);
        std::array<CVector, 5> m_Spaces{};
        sa::CTransit m_Collision;
        int m_nModel = 0;
    };
}
