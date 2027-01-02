#pragma once
#include "Platform/SA/ScriptEngine.h"
#include "Core/Vector.h"
namespace stories
{
    class CModelInfo;
    class CWeapon
    {
    public:
        static void SetCurrent(sa::CScriptEngine& engine, int actor, int type);
        static bool SetActiveClip(int actor, int rounds);
        static bool RemoveInSlot(CModelInfo& models, int actor, int sourceSlot);
        static void FireAtEntity(const CModelInfo& models, int actor, u8* ped, bool vehicle, int target, CVector at);
        static bool ProjectileAlive(int slot, int native, u32 expires);
        static int FireRocket(CModelInfo& models, int source, int handle, bool byPed, float force, CVector from, CVector to);
        static int ToNative(int weapon);
        static int FromLiberty(int weapon);
        static int ToLiberty(int type);
        static int DamageType(int weapon, bool liberty = false);
        static int ToScript(int type, int model = -1);
        static int Resolve(sa::CScriptEngine& sa, const CModelInfo& models, int w);
    };
} // namespace stories
