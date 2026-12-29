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
        std::set<int> m_Boats;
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
            std::vector<CVector> nodes, scriptNodes;
            size_t next = 0;
            float directDistance = 35.f;
            float speed = 0, cruise = 0;
            int driver = -1;
            bool moving = false, cruising = false;
            bool straight = false;
            bool useClosedRoads = false;
            int colourSet = -1;
            bool ownsForwardAction = false;
            CVector clearancePoint, clearanceAxis;
            bool avoiding = false;
            unsigned probeDelay = 0;
            void Rebuild(CWorld& world, int handle);
        };
        std::map<int, tRoute> m_Routes;
        std::map<int, int> m_LastCollision;
        std::map<int, int> m_HealthLimits;
        bool IsValid(sa::CScriptEngine& sa, int h) const;
        const char* SpawnForPlayer(CWorld& world, int saModel, int& handle);
        bool StartCruise(CWorld& world, int handle);
        void Process(CWorld& world, unsigned dt);
        void ProcessRoute(CWorld& world, unsigned dt, int h, tRoute& path, bool ambient);
    };
} // namespace stories
