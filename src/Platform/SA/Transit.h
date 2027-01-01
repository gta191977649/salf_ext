#pragma once
#include "Entities/TransitRoute.h"
#include "Entities/ElementStore.h"

namespace stories
{
    class CWorld;
    namespace sa
    {
        struct tPose
        {
            CVector position, forward;
            CVector Right() const { return {forward.y, -forward.x, 0}; }
            CVector ToWorld(CVector local) const;
            CVector ToLocal(CVector point) const;
        };

        class CTrack
        {
        public:
            void Mount(unsigned index, const CTransitRoute& route);
            void Restore();
            int Create(CWorld& world, int model, float distance);
            void Advance(int handle, float distance, float speed, bool stopped, float door);

        private:
            struct tNode
            {
                int16_t x, y, z;
                uint16_t distance;
                u8 lighting, found;
            };
            static_assert(sizeof(tNode) == 10);
            std::vector<tNode> m_Nodes;
            unsigned m_nIndex = 0;
            int m_nCount = 0;
            float m_fLength = 0;
            tNode* m_pPrevious = nullptr;
            bool m_bRandomDisabled = false;
        };

        class CTransit
        {
        public:
            static void InstallAircraft();
            static void ResetAircraft();
            static void Fly(int handle, const tPose& pose, CVector right, float speed);
            static u8* Vehicle(int handle);
            static bool IsModel(int handle, int model);
            static int Load(CWorld& world, eChassis chassis);
            static void Destroy(CWorld& world, int& handle, int model);
            static tPose Pose(int handle);
            static void Move(int handle, const tPose& pose, CVector velocity);
            static void Lights(int handle, void* texture, bool front, bool rear);
            static void SetRamp(int handle, bool front, float fraction);
            static bool EnterPressed();
            static bool CameraPressed();
            static int Attached(int handle);
            static void CarryPlayer(CVector delta, float floor);
            static void PositionCargo(int car, int ferry);
            static std::vector<int> RoadVehicles();
            void SetDeck(int handle, bool open);

        private:
            std::array<u8, 112> m_SavedBoxes{};
            std::array<uint16_t, 3> m_Counts{};
            u8* m_pCollision = nullptr;
        };
    }
}
