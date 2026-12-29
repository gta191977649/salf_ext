#pragma once
#include "Platform/SA/ScriptEngine.h"
#include "Core/Vector.h"
namespace stories
{
    class CModelInfo;
    class CWeapon
    {
    public:
        static bool SetActiveClip(int actor, int rounds);
        static void ApplyModel(int actor, int weapon);
        static void FireAtEntity(const CModelInfo& models, u8* ped, bool vehicle, int target, CVector at);
        static int FireRocket(int handle, bool byPed, float force, CVector from, CVector to);
        static int ToNative(int weapon);
        static int FromLiberty(int weapon);
        static int ToLiberty(int type);
        static int DamageType(int weapon);
        static int ToScript(int type, int model = -1);
        static int Resolve(sa::CScriptEngine& sa, int w);
    };
} // namespace stories
