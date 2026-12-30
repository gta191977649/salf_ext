#pragma once
#include "Entities/ElementStore.h"
#include "Streaming/HandlingDataMgr.h"

namespace stories
{
    // Each live boat owns the table installed in SA's CBoat. Its address
    // must remain stable until the corresponding pool generation is released.
    class CBoat
    {
    public:
        CBoat(eChassis chassis, const tBoatProfile& profile);
        CBoat(const CBoat&) = delete;
        CBoat& operator=(const CBoat&) = delete;

        static bool TryBoard(class CWorld& world);
        static void FilterRiderInput(CWorld& world);
        static bool Supports(eChassis chassis);
        static bool IsBoat(const u8* vehicle);
        static bool IsInWater(const u8* vehicle);
        static bool CanBind(const u8* vehicle);
        static void WriteHandling(u8* handling, const tBoatProfile& profile);
        static float TurnMass(float turn);
        static bool FerryWake(u8* vehicle, bool reverse, float speed);

        void Bind(u8* vehicle);
        void Restore(u8* vehicle);
        void ProcessControl(u8* vehicle);
        std::array<float, 3> UpdateCentreOfMass(bool driver, int steer, int pitch, float timeStep);

    private:
        struct tBoatHandling
        {
            int id;
            std::array<float, 14> dynamics;
        };
        static_assert(sizeof(tBoatHandling) == 0x3C);
        tBoatHandling m_Handling{};
        void* m_pOriginal = nullptr;
        float m_fOriginalBuoyancy = 0.f;
        std::array<float, 3> m_OriginalCentre{}, m_AppliedCentre{};
        const tBoatProfile& m_Profile;
        eChassis m_Chassis;
        float m_fPitch = 0.f;
        float m_fSteer = 0.f;
        float m_fSprayDistance = 0.f;
        void ProcessPlaning(u8* vehicle, float timeStep);
        void ProcessWaterEffects(u8* vehicle, float timeStep);
    };
} // namespace stories
