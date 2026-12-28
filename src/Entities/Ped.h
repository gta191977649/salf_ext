#pragma once
#include "Scripts/ScriptResources.h"

#include "Platform/SA/ScriptEngine.h"
#include "Entities/PlayerInfo.h"
#include "Core/Vector.h"
namespace vcs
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
            int waitState = 0, waitDuration = -1;
            int attackInterval = 0, burstDuration = 0, combatMode = 0;
            int leader = -1, followTask = -1;
            uint64_t nextFollow = 0, duckUntil = 0, chatUntil = 0;
            int vehicleTarget = -1, speechProfile = -1;
            int scriptType = -1, driveByTarget = -1;
            bool canBeShotInVehicle = true;
            uint64_t deathCheck = 0;
            u32 threats = 0, boardingThreats = 0;
            void SetBoarding(int ped, bool boarding);
            uint64_t nextScan = 0;
            CVector minArea{}, maxArea{};
            std::string outfit;
            int attackTarget = -1;
            uint64_t burstEnd = 0, nextAttack = 0;
            unsigned colourSet = 0;
        };
        std::map<int, tScriptState> m_State;
        std::map<int, u32> m_TypeThreats, m_OriginalThreats;
        int m_nThreatRange = 1;
        ~CPed();
        void ProcessCombat(CWorld& world, uint64_t now);
        void ProcessPassenger(CWorld& world, int ped, tScriptState& state, uint64_t now);
        bool SetTypeThreats(int type, u32 threats);
        CScriptHandles m_Peds;
        std::set<int> m_Attached, m_Running;
        bool IsValid(CScriptEngine& sa, const CPlayerPed& user, int h) const;
    };
} // namespace vcs
