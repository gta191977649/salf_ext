#pragma once
#include "Platform/SA/ScriptEngine.h"
namespace vcs
{
    class CWeapon
    {
    public:
        static void ApplyModel(int actor, int weapon);
        static int ToNative(int weapon);
        static int DamageType(int weapon);
        static int ToScript(int type, int model = -1);
        static int Resolve(CScriptEngine& sa, int w);
    };
} // namespace vcs
