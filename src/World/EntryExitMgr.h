#pragma once
#include "Core/Vector.h"
namespace stories
{
    class CWorld;
    class CEntryExitManager
    {
    public:
        CWorld& m_World;
        explicit CEntryExitManager(CWorld& owner);
        struct Gate
        {
            std::string name;
            int from;
            CVector entry;
            float width, depth, yaw;
            int to;
            CVector land;
            float heading;
        };
        std::vector<Gate> m_Gates;
        std::string m_LastEntrance;
        uint64_t m_nLastGate = 0;
        // Several shop doors use a common PS2 room. The return trip belongs to
        // the entrance used by this player. Use the same filter for rendering and use.
        bool IsEntryExitActive(const Gate& g) const;
        uint64_t m_nScriptEntryUntil = 0, m_nEnteredGateAt = 0;
        const Gate* m_pPendingGate = nullptr;
        void CheckScriptEntry(CVector target, bool inside);
        void OnScriptPlacement(CVector p);
        const Gate* m_pLandingGate = nullptr;
        static bool Contains(const Gate& g, CVector p);
        bool DrawEntrances(const Gate* watched = nullptr);
        void Travel();
        const Gate* CrossGate(CVector p, bool automatic = false, const Gate* before = nullptr);
    };
} // namespace stories
