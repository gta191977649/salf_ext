#include "Entities/Weapon.h"
#include "Platform/SA/Addresses.h"
#include "Streaming/ModelInfo.h"
namespace stories
{
    namespace
    {
        struct tProjectileInfo
        {
            int weapon;
            void *creator, *victim;
            u32 expires;
            bool active;
            u8 padding[3];
            CVector lastPosition;
            void* fx;
        };
        static_assert(sizeof(tProjectileInfo) == 0x24 && offsetof(tProjectileInfo, active) == 0x10);
        struct tWeaponBinding
        {
            int model, type;
        };
        // SA action donors. Visuals and reports come from the original weapon,
        // including the silenced Ingram sharing the Micro Uzi's automatic action.
        // The M249 uses the SA automatic rifle action, with its own streamed mesh.
        constexpr tWeaponBinding weapons[] = {
            {0, 0},    {331, 1},  {321, 10}, {333, 2},  {334, 3},  {335, 4},  {336, 5},  {337, 6},
            {338, 7},  {326, 15}, {339, 8},  {341, 9},  {342, 16}, {342, 16}, {363, 39}, {-1, -1},
            {343, 17}, {344, 18}, {-1, -1},  {346, 22}, {348, 24}, {349, 25}, {351, 27}, {350, 26},
            {372, 32}, {352, 28}, {352, 28}, {353, 29}, {356, 31}, {355, 30}, {358, 34}, {357, 33},
            {359, 35}, {361, 37}, {360, 31}, {362, 38}, {364, 40}, {360, 31}, {367, 43}, {323, 12}};
        constexpr int LibertyWeaponIndex(int weapon)
        {
            if (weapon < 0 || weapon > 36)
                return -1;
            return weapon <= 13 ? weapon : weapon + 2;
        }
        static_assert(weapons[LibertyWeaponIndex(17)].type == 22 && weapons[LibertyWeaponIndex(26)].type == 31 &&
                      weapons[LibertyWeaponIndex(27)].type == 30);
    } // namespace

    bool CWeapon::RemoveInSlot(CModelInfo& models, int actor, int sourceSlot)
    {
        using namespace sa::addr;
        auto ped = reinterpret_cast<u8*(__cdecl*)(int)>(GetPed)(actor);
        if (!ped || unsigned(sourceSlot) >= 10)
            return false;
        // SLUS 4192E4 indexes the PS2 array directly. A VCS slot can map
        // to several SA slots, and several weapons can share an SA action.
        std::array<int, 13> remove{};
        const auto native = models.m_Elements.Game() == eStory::LCS ? FromLiberty : ToNative;
        for (int slot = 0; slot < int(remove.size()); ++slot)
        {
            const int type = *reinterpret_cast<const int*>(ped + PedWeapons + slot * WeaponSize);
            if (!type)
                continue;
            const auto source = models.m_Elements.Source({eElement::Weapon, actor, slot}, type);
            bool other = false;
            for (const auto& [id, definition] : models.m_SourceWeapons)
            {
                if (source ? id != *source : native(id) != type)
                    continue;
                if (definition.slot == sourceSlot)
                    remove[slot] = type;
                else
                    other = true;
            }
            if (remove[slot] && other)
                return false; // Unknown provenance, two possible source slots.
        }
        for (int slot = 0; slot < int(remove.size()); ++slot)
        {
            if (!remove[slot])
                continue;
            reinterpret_cast<void(__thiscall*)(void*, int)>(ClearWeapon)(ped, remove[slot]);
            models.m_Elements.Release({eElement::Weapon, actor, slot});
        }
        return true;
    }

    bool CWeapon::SetActiveClip(int actor, int rounds)
    {
        using namespace sa::addr;
        auto ped = reinterpret_cast<u8*(__cdecl*)(int)>(GetPed)(actor);
        if (!ped || ped[PedActiveWeaponSlot] >= 13)
            return false;
        // SLUS-21590 0x2D56F8 writes +0x0C of the selected weapon only
        // for nonzero operands. Fire decrements this before total ammo.
        if (rounds)
            *reinterpret_cast<int*>(ped + PedWeapons + ped[PedActiveWeaponSlot] * WeaponSize + WeaponClip) =
                rounds;
        return true;
    }

    void CWeapon::FireAtEntity(const CModelInfo& models, int actor, u8* ped, bool vehicle, int target, CVector at)
    {
        using namespace sa::addr;
        const auto slot = ped[PedActiveWeaponSlot];
        if (slot >= 13)
            return;
        auto gun = ped + PedWeapons + slot * WeaponSize;
        const auto type = *reinterpret_cast<const int*>(gun);
        if (type < 22 || type > 38 || *reinterpret_cast<const unsigned*>(gun + WeaponState) > 1)
            return;
        const auto next = *reinterpret_cast<const u32*>(gun + WeaponNextShot);
        const auto clock = *reinterpret_cast<const u32*>(TimeInMilliseconds);
        if (next && int(clock - next) < 0)
            return;
        const auto lookup = vehicle ? GetVehicle : GetPed;
        auto victim = reinterpret_cast<void*(__cdecl*)(int)>(lookup)(target);
        auto info = reinterpret_cast<const u8*(__cdecl*)(int, int)>(GetWeaponInfo)(type, 1);
        if (!victim || !info)
            return;
        CVector muzzle = *reinterpret_cast<const CVector*>(info + WeaponFireOffset);
        CVector hand{};
        constexpr int rightHand = 24;
        auto transform =
            reinterpret_cast<void(__thiscall*)(void*, CVector&, int, bool)>(GetTransformedBonePosition);
        transform(ped, hand, rightHand, true);
        transform(ped, muzzle, rightHand, true);
        using Fire = bool(__thiscall*)(void*, void*, CVector*, CVector*, void*, CVector*, CVector*);
        // The mounted pose supplies its own aim instead of running CTaskSimpleUseGun.
        // SA 0x73FDF2 otherwise ignores the target and leaves the endpoint at zero.
        auto& ik = ped[PedIKFlags];
        const auto saved = ik;
        ik |= GunReachedTarget;
        // SLUS 0x2C42D8 and 0x2C4684 use the ped's remaining error
        // directly. SA 0x73FC1F divides it by weapon accuracy. Cancel
        // that extra factor for this shot only, preserving SA raycasts.
        auto& accuracy = ped[PedWeaponAccuracy];
        const auto savedAccuracy = accuracy;
        const float factor = *reinterpret_cast<const float*>(info + WeaponAccuracy);
        if (factor > 0.f && savedAccuracy <= 100)
            accuracy = u8(std::round(std::max(0.f, 100.f - (100 - savedAccuracy) * factor)));
        // Without a coordinate override SA resolves the ped's spine (0x73FE4E).
        // GET_CHAR_COORDINATES returns the vehicle origin for a seated rider.
        const bool fired =
            reinterpret_cast<Fire>(WeaponFire)(gun, ped, &hand, &muzzle, victim, vehicle ? &at : nullptr, nullptr);
        accuracy = savedAccuracy;
        ik = (ik & ~GunReachedTarget) | (saved & GunReachedTarget);
        if (!fired)
            return;
        // SLUS 0x2C1994 and 0x2C1A18 use the active weapon's millisecond timers.
        const int source = models.WeaponSource(actor, type, slot);
        if (const auto entry = models.m_SourceWeapons.find(source); entry != models.m_SourceWeapons.end())
        {
            const bool reloading = *reinterpret_cast<const u32*>(gun + WeaponState) == WeaponReloading;
            *reinterpret_cast<u32*>(gun + WeaponNextShot) =
                clock + (reloading ? entry->second.reload : entry->second.interval);
        }
    }

    bool CWeapon::ProjectileAlive(int slot, int native, u32 expires)
    {
        auto info = reinterpret_cast<const tProjectileInfo*>(sa::addr::ProjectileInfo);
        return unsigned(slot) < 32 && info[slot].active && info[slot].weapon == native &&
               info[slot].expires == expires && reinterpret_cast<u8**>(sa::addr::ProjectileObjects)[slot];
    }

    int CWeapon::FireRocket(CModelInfo& models, int source, int handle, bool byPed, float force, CVector from, CVector to)
    {
        // SA 1.0 US CProjectileInfo::AddProjectile takes the origin by value.
        // The vehicle version normally uses the launcher's forward vector.
        // VCS 0x180568 builds the flight vector from two points instead.
        const auto lookup = byPed ? sa::addr::GetPed : sa::addr::GetVehicle;
        auto launcher = reinterpret_cast<u8*(__cdecl*)(int)>(lookup)(handle);
        if (!launcher)
            return -1;
        auto info = reinterpret_cast<tProjectileInfo*>(sa::addr::ProjectileInfo);
        auto objects = reinterpret_cast<u8**>(sa::addr::ProjectileObjects);
        std::array<bool, 32> occupied{};
        for (size_t i = 0; i < occupied.size(); ++i)
            occupied[i] = info[i].active;
        if (std::all_of(occupied.begin(), occupied.end(), [](bool used) { return used; }))
            return 0; // 0x180A34: the original 32-slot pool is full.

        const auto delta = to - from;
        const float length = delta.GetLength();
        const CVector forward = length > 0.f ? delta * (1.f / length) : CVector{1.f, 0.f, 0.f};
        const float horizontal = std::hypot(forward.x, forward.y);
        const CVector right = horizontal > 0.f ? CVector{forward.y / horizontal, -forward.x / horizontal, 0.f}
                                               : CVector{1.f, 0.f, 0.f};
        const CVector up{right.y * forward.z, -right.x * forward.z, right.x * forward.y - right.y * forward.x};
        using Matrix = u8*(__thiscall*)(u8*);
        auto matrix = reinterpret_cast<Matrix>(sa::addr::GetPlaceableMatrix);
        constexpr int saRocket = 19;
        using Add = bool(__cdecl*)(void*, int, CVector, float, const CVector*, void*);
        if (!reinterpret_cast<Add>(sa::addr::AddProjectile)(launcher, saRocket, from, .75f, &forward, nullptr))
            return -1;

        for (size_t i = 0; i < occupied.size(); ++i)
        {
            if (occupied[i] || !info[i].active || info[i].creator != launcher || info[i].weapon != saRocket ||
                !objects[i])
                continue;
            // 0x1807D0 adds the Hunter's planar motion to its launch speed.
            // SLUS 0x180850 scales force only for a pedestrian launcher.
            float speed = byPed ? force * .35f + .15f : .35f;
            constexpr int saHunter = 425;
            if (!byPed && *reinterpret_cast<const uint16_t*>(launcher + sa::addr::EntityModelOffset) == saHunter)
            {
                const auto velocity = *reinterpret_cast<const CVector*>(launcher + sa::addr::MoveSpeedOffset);
                auto component = [&](int offset)
                {
                    const auto axis = *reinterpret_cast<const CVector*>(matrix(launcher) + offset);
                    return std::abs(axis.x * velocity.x + axis.y * velocity.y + axis.z * velocity.z);
                };
                speed += component(0x10) + component(0x20);
            }
            auto axes = matrix(objects[i]);
            *reinterpret_cast<CVector*>(axes) = right;
            *reinterpret_cast<CVector*>(axes + 0x10) = forward;
            *reinterpret_cast<CVector*>(axes + 0x20) = up;
            *reinterpret_cast<CVector*>(objects[i] + sa::addr::MoveSpeedOffset) = forward * speed;
            info[i].expires = *reinterpret_cast<const u32*>(sa::addr::TimeInMilliseconds) + 2000;
            const CElementStore::tLaunch launch{byPed ? eElement::Ped : eElement::Vehicle, handle, info[i].expires};
            models.m_Elements.Bind({eElement::Projectile, int(i)}, source, saRocket, launch);
            return static_cast<int>(i);
        }
        return -1;
    }

    void CWeapon::SetCurrent(sa::CScriptEngine& engine, int actor, int type)
    {
        using namespace sa::addr;
        auto* ped = reinterpret_cast<u8*(__cdecl*)(int)>(GetPed)(actor);
        if (ped && *reinterpret_cast<int*>(ped + PedWeaponModel) == ModelCellphone)
        {
            // A script may restore the weapon while PHONE_OUT still owns the
            // hand. SA 1.0 RemovePhoneModel (0x6348F0) equips this saved type.
            if (type == 0 || engine.ExecuteCommand(sa::COMMAND_HAS_CHAR_GOT_WEAPON, actor, type))
                *reinterpret_cast<int*>(ped + PedSavedWeapon) = type;
            return;
        }
        engine.ExecuteCommand(sa::COMMAND_SET_CURRENT_CHAR_WEAPON, actor, type);
    }

    int CWeapon::FromLiberty(int weapon)
    {
        // LCS and VCS have different grenade slots and firearm ranges.
        if (weapon == 45)
            return 55; // WEAPONTYPE_UNIDENTIFIED
        return ToNative(LibertyWeaponIndex(weapon));
    }
    int CWeapon::ToLiberty(int type)
    {
        for (int i = 0; i <= 36; ++i)
            if (FromLiberty(i) == type)
                return i;
        return type == 55 ? 45 : -1;
    }

    int CWeapon::ToNative(int weapon)
    {
        return weapon >= 0 && size_t(weapon) < std::size(weapons) ? weapons[weapon].type : -1;
    }

    int CWeapon::DamageType(int weapon, bool liberty)
    {
        // The missile is a projectile (SA WEAPON_ROCKET), separate from the launcher.
        if (weapon == (liberty ? 16 : 18))
            return 19;
        // LCS reserves 37 and 38 for pickups. Its damage kinds run from
        // RAMMEDBYCAR through ANYWEAPON in the same order as SA's 49..57.
        if (liberty)
            return weapon >= 39 && weapon <= 47 ? weapon + 10 : FromLiberty(weapon);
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

    int CWeapon::Resolve(sa::CScriptEngine& sa, const CModelInfo& models, int w)
    {
        // All script operands use the active title's weapon numbering,
        // including the last operand of both attachment commands.
        const int source = w;
        if (models.m_Elements.Game() == eStory::LCS)
            w = LibertyWeaponIndex(w);
        if (w == 0)
            return 0;
        if (w < 0 || size_t(w) >= std::size(weapons) || weapons[w].model < 0)
            return -1;
        auto [model, type] = weapons[w];
        if (type < 0)
            return -1;
        // SA still constructs the native action first. Stream the private
        // clump in the same batch so a draw or drive-by can use it immediately.
        const int visual = models.WeaponVisual(source);
        if (visual < CModelBindings::ExtendedStart)
            return -1;
        const int required[] = {model, model == 360 ? 356 : -1, visual};
        bool pending = false;
        for (int id : required)
        {
            if (id <= 0 || sa.ExecuteCommand(sa::COMMAND_HAS_MODEL_LOADED, id))
                continue;
            if (id == visual)
                reinterpret_cast<void(__cdecl*)(int, int)>(sa::addr::RequestModel)(id, 0);
            else
                sa.ExecuteCommand(sa::COMMAND_REQUEST_MODEL, id);
            pending = true;
        }
        if (pending)
        {
            sa.ExecuteCommand(sa::COMMAND_LOAD_ALL_MODELS_NOW);
            for (int id : required)
                if (id > 0 && !sa.ExecuteCommand(sa::COMMAND_HAS_MODEL_LOADED, id))
                    return -1;
        }
        return type;
    }

} // namespace stories
