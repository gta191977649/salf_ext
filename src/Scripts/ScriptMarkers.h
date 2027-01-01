#pragma once
#include "Core/Vector.h"
#include "Scripts/ScriptResources.h"
#include <optional>

namespace stories
{
    // VCS requests persistent script spheres, one-frame highlights and radar blips independently.
    class CScriptMarkers
    {
    public:
        // VCS keeps completed activity locations on the pause map. These
        // points are independent of transient radar handles and their owners.
        struct tMapBlips
        {
            using tPoint = std::array<float, 2>;
            static constexpr unsigned Capacity = 100;
            std::array<std::vector<tPoint>, 3> groups;
            bool Add(int group, float x, float y);
            bool operator==(const tMapBlips&) const = default;
        };

        struct tCorona
        {
            uint64_t owner;
            CVector position;
            float size;
            u8 texture, flare, red, green, blue;
        };
        int CreateCorona(tCorona corona);
        // SLUS-21423 0x151828 / 0x151890 maintain one global target,
        // independent of the per-frame checkpoint arrows.
        std::optional<CVector> m_NavigationTarget;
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
            bool ring = false;
        };

        bool DrawRing(uint64_t owner, int area, CVector position, CVector target, float radius,
                      std::array<u8, 3> colour);
        tCylinder& Checkpoint(uint64_t owner, int area, CVector position);
        bool HasBlip(int id) const;
        size_t CountOwned(uint64_t owner) const;
        void AddBlip(int id, uint64_t owner, const CVector* objective, int area, const CVector* position = nullptr);
        enum class eLcsPoint
        {
            Contact,
            Coordinate
        };
        void AddLcsPoint(int id, uint64_t owner, CVector point, int area, eLcsPoint type);
        size_t MarkExteriorBlips(CVector centre, float radius);
        void AddPedBlip(int id, uint64_t owner, int ped);
        struct tBlipStyle
        {
            std::optional<int> colour;
            bool bright = true;
            u32 Resolve(bool vcs, u32 textBlue) const;
        };
        tBlipStyle& BlipStyle(int id);
        bool IsEnemyTarget(int ped, uint64_t owner, bool attackingPlayer) const;
        int SetDisplay(int id, int display);
        std::vector<int> SetOnMission(bool onMission);
        bool RemoveBlip(int id);
        std::vector<int> ClearBlips();
        void AddNativeSphere(int id, uint64_t owner, CVector position);
        bool RemoveNativeSphere(int id);
        int AddAreaSphere(uint64_t owner, CVector position, float radius, int area);
        void RemoveAreaSphere(int id);
        void BeginFrame();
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
            int display = 3;
            bool hasSphere = false;
            std::optional<eLcsPoint> lcsPoint;
        };
        bool m_bOnMission = false;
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
            bool visible = true;
        };
        std::map<int, tPedBlip> m_PedBlips;
        std::map<int, tBlipStyle> m_Styles;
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
