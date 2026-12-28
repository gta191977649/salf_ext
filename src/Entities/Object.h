#pragma once
#include "Scripts/ScriptResources.h"
#include "Core/Vector.h"

#include "Platform/SA/ScriptEngine.h"
namespace vcs
{
    class CObject
    {
    public:
        struct tState
        {
            int actor = -1, bone = -1;
            int scenerySlot = -1, sceneryArea = 0;
            CVector sceneryPosition{};
            CVector boneOffset{};
            float health = 0.f, targetRadius = 0.f;
            bool acknowledged = false, frozen = false;
            uint64_t vcsFlags = 0;
        };
        std::map<int, tState> m_State;
        CScriptHandles m_Objects;
        void UpdateScenery(int area, unsigned dt, std::ostream& log);
        void RestoreScenery();
        void ProcessAttachments();
        void ProcessForklift(CScriptEngine& engine, u8* car);
        static bool GetAttachmentPoint(int actor, int bone, CVector offset, CVector& result);
        bool IsValid(CScriptEngine& sa, int h) const;

    private:
        struct tScenery
        {
            int owner;
            u8 flags;
            const void* dummy;
        };
        std::map<int, tScenery> m_Scenery;
        unsigned m_nSceneryDelay = 0;
    };
} // namespace vcs
