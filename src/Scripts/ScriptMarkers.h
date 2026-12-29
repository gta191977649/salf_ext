#pragma once
#include "Core/Vector.h"
#include "Scripts/ScriptResources.h"

namespace stories
{
    // VCS requests persistent script spheres, one-frame highlights and radar blips independently.
    class CScriptMarkers
    {
    public:
        struct tCorona
        {
            uint64_t owner;
            CVector position;
            float size;
            u8 texture, flare, red, green, blue;
        };
        int CreateCorona(tCorona corona);
        void DeleteCorona(int id);
        const auto& Coronas() const { return m_Coronas; }

        struct tCylinder
        {
            CVector position;
            float radius;
            int area;
            u32 id;
            uint64_t owner;
            bool checkpoint = false;
            std::array<u8, 3> colour{255, 0, 0};
            CVector direction{};
            float arrowHeight = 0.f;
            std::array<u8, 3> arrowColour{};
        };

        tCylinder& Checkpoint(uint64_t owner, int area, CVector position);
        bool HasBlip(int id) const;
        void AddBlip(int id, uint64_t owner, const CVector* objective, int area, const CVector* position = nullptr);
        size_t MarkExteriorBlips(CVector centre, float radius);
        void AddPedBlip(int id, uint64_t owner, int ped);
        void SetPedBlipColour(int id, int colour);
        bool IsEnemyTarget(int ped, uint64_t owner, bool attackingPlayer) const;
        void SetDisplay(int id, int display);
        bool RemoveBlip(int id);
        std::vector<int> ClearBlips();
        void AddNativeSphere(int id, uint64_t owner, CVector position);
        bool RemoveNativeSphere(int id);
        int AddAreaSphere(uint64_t owner, CVector position, float radius, int area);
        void RemoveAreaSphere(int id);
        void Highlight(uint64_t owner, CVector position, float radius, int area);
        struct tReleased
        {
            std::vector<int> blips, spheres;
        };
        tReleased Release(uint64_t owner);
        const std::vector<tCylinder>& Collect(int area);

    private:
        struct tDestination
        {
            tCylinder marker;
            bool enabled = true;
            bool hasSphere = false;
        };
        std::map<int, tDestination> m_Destinations;
        struct tRadarPoint
        {
            CVector position;
            bool exterior = false;
        };
        std::map<int, tRadarPoint> m_RadarPoints;
        struct tPedBlip
        {
            int ped;
            int colour = 0;
            bool visible = true;
        };
        std::map<int, tPedBlip> m_PedBlips;
        std::map<int, CVector> m_NativePositions;
        CScriptHandles m_Blips, m_Spheres, m_AreaHandles;
        std::map<int, tCylinder> m_AreaSpheres;
        std::vector<tCylinder> m_Highlights, m_Visible;
        std::map<int, tCorona> m_Coronas;
        u32 m_nNextCorona = 0;
        u32 m_nNextId = 0;
        u32 NextId();
        static bool SamePosition(CVector a, CVector b);
        bool HasNativeSphere(CVector position, const uint64_t* owner = nullptr) const;
    };
} // namespace stories
