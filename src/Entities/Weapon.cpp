#include "Entities/Weapon.h"
namespace vcs
{
    namespace
    {
        struct tWeaponBinding
        {
            int model, type;
        };
        // US PS2 CWeaponInfo entries, matched to the SA models in the converted roster.
        // The M249 uses the SA automatic rifle action, with its own streamed mesh.
        constexpr tWeaponBinding weapons[] = {
            {0, 0},    {331, 1}, {321, 10}, {333, 2}, {334, 3}, {335, 4}, {336, 5}, {337, 6},
            {338, 7},  {326, 15}, {339, 8}, {341, 9}, {342, 16}, {342, 16}, {363, 39}, {-1, -1},
            {343, 17}, {344, 18}, {-1, -1}, {346, 22}, {348, 24}, {349, 25}, {351, 27}, {350, 26},
            {372, 32}, {352, 28}, {347, 23}, {353, 29}, {356, 31}, {355, 30}, {358, 34}, {357, 33},
            {359, 35}, {361, 37}, {360, 31}, {362, 38}, {364, 40}, {360, 31}, {367, 43}, {323, 12}
        };
    }

    int CWeapon::ToNative(int weapon)
    {
        return weapon >= 0 && size_t(weapon) < std::size(weapons) ? weapons[weapon].type : -1;
    }

    int CWeapon::DamageType(int weapon)
    {
        // Damage queries do not equip weapons or stream their meshes.
        // 001370B4 stores both the collision partner and damage kind 42.
        // SA eWeaponType adds seven entries before RAMMEDBYCAR. PS2 00258E60
        // also reserves 49 and 50 for ANYMELEE and ANYWEAPON.
        if (weapon >= 42 && weapon <= 50)
            return weapon + 7;
        return ToNative(weapon);
    }

    int CWeapon::ToScript(int type, int model)
    {
        for (size_t i = 0; i < std::size(weapons); ++i)
            if (weapons[i].type == type && (model == -1 || model == weapons[i].model))
                return int(i);
        return -1;
    }

    int CWeapon::Resolve(CScriptEngine& sa, int w)
    {
        if (w == 0)
            return 0;
        if (w < 0 || size_t(w) >= std::size(weapons) || weapons[w].model < 0)
            return -1;
        auto [model, type] = weapons[w];
        for (int id : {model, model == 360 ? 356 : model})
        {
            if (!sa.ExecuteCommand(sa::COMMAND_HAS_MODEL_LOADED, id))
            {
                sa.ExecuteCommand(sa::COMMAND_REQUEST_MODEL, id);
                sa.ExecuteCommand(sa::COMMAND_LOAD_ALL_MODELS_NOW);
                if (!sa.ExecuteCommand(sa::COMMAND_HAS_MODEL_LOADED, id))
                    return -1;
            }
            if (model != 360)
                break;
        }
        return type;
    }

    void CWeapon::ApplyModel(int actor, int w)
    {
        if (w < 0 || size_t(w) >= std::size(weapons) || weapons[w].model != 360)
            return;
        auto ped = reinterpret_cast<void*(__cdecl*)(int)>(sa::addr::GetPed)(actor);
        if (ped)
            reinterpret_cast<void(__thiscall*)(void*, int)>(sa::addr::AddWeaponModel)(ped, weapons[w].model);
    }
} // namespace vcs
