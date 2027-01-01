#pragma once
#include "Scripts/ScriptResources.h"
#include "Core/Vector.h"

#include "Platform/SA/ScriptEngine.h"
namespace stories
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

            constexpr bool IsDestroyed(float currentHealth, u32 objectFlags, u8 entityFlags) const
            {
                constexpr u32 broken = 1u << 10;
                constexpr u8 visibleOrCollidable = 0x81;
                return health > 0.f && currentHealth <= 0.f && (objectFlags & broken) &&
                       !(entityFlags & visibleOrCollidable);
            }
        };
        std::map<int, tState> m_State;
        CScriptHandles m_Objects;
        void UpdateScenery(int area, int sharedArea, unsigned dt, std::ostream& log);
        void RestoreScenery();
        static bool TouchesFlame(CVector delta)
        {
            return std::abs(delta.x) < 2.f && std::abs(delta.y) < 2.f && std::abs(delta.z) < 5.f;
        }
        static void ProcessFlameContacts();
        void ProcessAttachments();
        void ProcessForklift(sa::CScriptEngine& engine, u8* car);
        static bool GetAttachmentPoint(int actor, int bone, CVector offset, CVector& result, bool firstAttachment = false);
        bool Exists(sa::CScriptEngine& sa, int h) const;
        bool IsValid(sa::CScriptEngine& sa, int h) const;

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
} // namespace stories
