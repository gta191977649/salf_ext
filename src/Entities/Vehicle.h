#pragma once
#include "Scripts/ScriptResources.h"

#include "Core/Vector.h"
#include "Platform/SA/ScriptEngine.h"
namespace vcs
{
    class CWorld;
    class CVehicle
    {
    public:
        CScriptHandles m_Cars;
        std::set<int> m_Boats;
        // Without the original VCS population manager, released ambient vehicles
        // must not occupy the exact parking spot of a newly created mission car.
        std::map<int, CVector> m_Released;
        struct tRoute
        {
            CVector here, to;
            std::vector<CVector> nodes;
            size_t next = 0;
            float directDistance = 35.f;
            float speed = 0, cruise = 0;
            bool moving = false;
            bool straight = false;
            bool ownsForwardAction = false;
        };
        std::map<int, tRoute> m_Routes;
        std::map<int, int> m_LastCollision;
        std::map<int, int> m_HealthLimits;
        bool IsValid(CScriptEngine& sa, int h) const;
        void Process(CWorld& world, unsigned dt);
    };
} // namespace vcs
