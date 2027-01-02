#pragma once
#include "Scripts/ScriptResources.h"
#include <optional>

#include "Core/Vector.h"
#include "Platform/SA/ScriptEngine.h"
namespace stories
{
    class CWorld;
    class CVehicle
    {
    public:
        CScriptHandles m_Cars;
        std::set<int> m_Boats, m_TankDetonators;
        struct tRider
        {
            int handle = 0;
            unsigned mounted = 0;
            unsigned leaving = 0;
            bool right = false;
        } m_Rider;
        // Released script vehicles may occupy a newly requested parking spot.
        std::map<int, CVector> m_Released;
        struct tFlight
        {
            CVector target, velocity;
            float cruise;
            void Step(CVector position, float step);
        };
        struct tRoute
        {
            CVector here, to;
            std::optional<tFlight> flight;
            float directDistance = 35.f;
            float speed = 0, cruise = 0;
            bool moving = false, cruising = false, accurate = false;
            bool useClosedRoads = false;
            int colourSet = -1;
            void Rebuild(CWorld& world, int handle);
        };
        std::map<int, tRoute> m_Routes;
        std::map<int, int> m_LastCollision;
        std::map<int, int> m_HealthLimits;
        bool IsValid(sa::CScriptEngine& sa, int h) const;
        static int GetPassenger(int handle, int seat);
        int ConsumeDamageVehicle(sa::CScriptEngine& engine, int handle) const;
        bool StartCruise(CWorld& world, int handle);
        void Process(CWorld& world, unsigned dt);
    };
} // namespace stories
