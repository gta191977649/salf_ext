#pragma once
#include "Scripts/ScriptResources.h"

#include "Platform/SA/ScriptEngine.h"
#include "Entities/PlayerInfo.h"
#include "Core/Vector.h"
#include <array>
#include <optional>
#include <vector>
namespace stories
{
    class CWorld;
    class CPed
    {
    public:
        // Preserve the independent retail flag words. SA uses different bit
        // layouts, so only translated properties are written to its CPed.
        struct tScriptState
        {
            uint64_t entityFlags{}, pedFlags[3]{}, combatFlags{}, playerFlags{};
            uint16_t gangMask{}, damageGangs = 0xffff;
            u32 ceaseAttackDelay = 0;
            uint64_t attackStarted = 0;
            bool AllowsGangDamage(int type) const;
            bool canBeGrabbed = true;
            std::optional<float> frozenHeight;
            int streamedMoveGroup = -1, overrideMoveGroup = -1;
            unsigned moveClipMask = 0;
            int waitState = 0, waitDuration = -1;
            uint64_t waitUntil = 0;
            std::string waitPose;
            void EndWaitPose(int actor);
            int attackInterval = 0, burstDuration = 0, combatMode = 0;
            int leader = -1, followTask = -1;
            uint64_t nextFollow = 0, duckUntil = 0, chatUntil = 0;
            int vehicleTarget = -1, destroyVehicle = -1, speechProfile = -1;
            int destroyObject = -1;
            bool onlyRearSeat = false, onlyFrontSeat = false;
            int scriptType = -1, driveByTarget = -1;
            int driveByCar = -1, driveByClip = -1;
            bool canBeShotInVehicle = true;
            bool knockedOff = false, suspendReentry = false;
            uint64_t deathCheck = 0;
            u32 threats = 0, boardingThreats = 0;
            void SetBoarding(int ped, bool boarding);
            uint64_t nextScan = 0, driveByBurstEnd = 0, driveByResume = 0;
            CVector minArea{}, maxArea{}, destination{};
            bool seekingCoordinate = false;
            int coordinateSpeed = 0;
            int pathTask = 0;
            int routeId = -1, routeMode = 0, routePoint = 0, routeStep = 1;
            int formationTarget = -1, formation = 0;
            uint64_t nextFormation = 0;
            float guardRadius = -1.f;
            bool guarding = false, guardPending = false;
            std::int8_t pathSearchRadius = 0;
            void StartMovement(float x, float y);
            bool ShouldUsePathNodes(CVector position) const;
            void ClearMovement();
            unsigned footprintBudget = 0;
            uint64_t footprintTime = 0;
            bool landing = false;
            void ProcessFootprints(u8* actor, uint64_t now);
            void CheckArrival(CVector position);
            std::string outfit;
            int attackTarget = -1, preferredTarget = -1, goToTarget = -1;
            uint64_t burstEnd = 0, nextAttack = 0;
            unsigned colourSet = 0;
        };
        // SLUS-21590 script collectives use four lists sharing 32 nodes.
        struct tCollective
        {
            std::vector<int> members;
            int opponents = -1;
            float radius = 0.f;
            uint64_t owner = 0;
        };
        std::array<tCollective, 4> m_Collectives;
        struct tPedRoute
        {
            uint64_t owner{};
            std::vector<CVector> points;
        };
        struct tAreaMember
        {
            int group = -1, ped = -1;
            uint64_t owner = 0;
            int fleeTarget = -1;
            bool fleePoint = false, fleeAlways = false;
        };
        std::map<int, tPedRoute> m_Routes;
        std::array<tAreaMember, 32> m_AreaMembers;
        int m_nNextAreaGroup = 0;
        int CollectAreaPeds(CVector centre, float radius, uint64_t owner);
        void ProcessFormation(CWorld& world, int ped, tScriptState& state);
        void ProcessRoute(CWorld& world, int ped, tScriptState& state);
        uint64_t m_nCollectiveFrame = 0;
        bool m_bRefreshCollectives = false;
        bool AddToCollective(int group, int ped, uint64_t owner);
        void RemoveFromCollectives(int ped);
        void ProcessCollectives(CWorld& world, uint64_t now);
        std::map<int, tScriptState> m_State;
        std::map<int, u32> m_TypeThreats, m_OriginalThreats;
        int m_nThreatRange = 1;
        int16_t m_nEnterCarRange = 1;
        bool CanReachCar(CWorld& world, int ped, int vehicle) const;
        ~CPed();
        bool ControlHeliGun(CWorld& world, int actor, bool vehicle, int target, bool aim);
        struct tGrab
        {
            int attacker = -1, victim = -1;
            uint64_t started{};
            bool holding{};
        } m_Grab;
        bool m_bGrabDown{};
        bool IsGrabbed(CWorld& world, int victim) const;
        void ProcessGrab(CWorld& world, uint64_t now);
        void ProcessCombat(CWorld& world, uint64_t now);
        void ProcessObjectAttack(CWorld& world, int ped, tScriptState& state);
        void ProcessPassenger(CWorld& world, int ped, tScriptState& state, uint64_t now);
        bool SetTypeThreats(int type, u32 threats);
        CScriptHandles m_Peds;
        int m_nLastRandomPed = -1;
        std::set<int> m_Attached, m_Running;
        bool IsValid(sa::CScriptEngine& sa, const CPlayerPed& user, int h) const;
    };
} // namespace stories
