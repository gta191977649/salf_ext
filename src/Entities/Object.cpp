#include "Entities/Object.h"
#include "Entities/Weapon.h"
#include "Platform/SA/PedRender.h"
#include "Platform/SA/VehicleFeatures.h"
namespace stories
{
    void CObject::RestoreScenery()
    {
        using namespace sa::addr;
        const auto get = reinterpret_cast<u8*(__cdecl*)(int)>(GetObjectFromPool);
        for (const auto& [ref, entry] : m_Scenery)
            if (auto item = get(ref); item && *reinterpret_cast<void**>(item + ObjectDummy) == entry.dummy)
                item[0x1C] = (item[0x1C] & ~0x81u) | entry.flags;
        m_Scenery.clear();
        m_nSceneryDelay = 0;
    }

    void CObject::UpdateScenery(int area, int sharedArea, unsigned dt, std::ostream& log)
    {
        using namespace sa::addr;
        // Map furniture is streamed between CDummyObject and CObject. Use
        // generation-checked handles so recycling a slot cannot hide a new prop.
        const auto get = reinterpret_cast<u8*(__cdecl*)(int)>(GetObjectFromPool);
        for (auto it = m_Scenery.begin(); it != m_Scenery.end();)
        {
            const auto& entry = it->second;
            auto item = get(it->first);
            if (!item || *reinterpret_cast<void**>(item + ObjectDummy) != entry.dummy)
                it = m_Scenery.erase(it);
            else if (!m_State.contains(entry.owner) || !get(entry.owner) || m_State.at(entry.owner).sceneryArea != area)
            {
                item[0x1C] = (item[0x1C] & ~0x81u) | entry.flags;
                it = m_Scenery.erase(it);
            }
            else
                ++it;
        }
        if (m_nSceneryDelay > dt)
        {
            m_nSceneryDelay -= dt;
            return;
        }
        m_nSceneryDelay = 150;
        if (!area || std::none_of(m_State.begin(), m_State.end(), [area](const auto& row)
                                  { return row.second.sceneryArea == area; }))
            return;
        auto pool = *reinterpret_cast<u8**>(ObjectPool);
        if (!pool)
            return;
        const auto base = *reinterpret_cast<u8**>(pool);
        const auto slots = *reinterpret_cast<const u8**>(pool + 4);
        const auto size = *reinterpret_cast<const int*>(pool + 8);
        if (!base || !slots || size <= 0 || size > 100000)
            return;
        for (int i = 0; i < size; ++i)
        {
            auto item = base + i * ObjectStride;
            if ((slots[i] & 128) || item[ObjectSource] != 1 || !(item[0x1C] & 0x81))
                continue;
            if (item[EntityAreaOffset] != area && !(area == sharedArea && item[EntityAreaOffset] == 13))
                continue;
            const auto dummy = *reinterpret_cast<void**>(item + ObjectDummy);
            if (!dummy)
                continue;
            for (const auto& [owner, state] : m_State)
            {
                if (state.sceneryArea != area || state.scenerySlot != *reinterpret_cast<uint16_t*>(item + 0x22))
                    continue;
                auto matrix = *reinterpret_cast<u8**>(item + 0x14);
                CVector position;
                std::memcpy(&position, matrix ? matrix + 0x30 : item + 4, sizeof position);
                if ((state.sceneryPosition - position).GetLength() > .1f || !get(owner))
                    continue;
                const int ref = (i << 8) | slots[i];
                if (m_Scenery.emplace(ref, tScenery{owner, u8(item[0x1C] & 0x81), dummy}).second)
                    log << "SCENERY replaced=" << ref << " owner=" << owner << " area=" << area << "\n";
                item[0x1C] &= ~0x81u;
                break;
            }
        }
    }

    bool CObject::GetAttachmentPoint(int actor, int bone, CVector offset, CVector& result, bool firstAttachment)
    {
        const auto ped = reinterpret_cast<u8*(__cdecl*)(int)>(sa::addr::GetPed)(actor);
        if (!ped)
            return false;
        auto clump = *reinterpret_cast<void**>(ped + sa::addr::EntityClump);
        // CPlaceable can still be using its compact transform off screen.
        auto matrix = reinterpret_cast<u8*(__thiscall*)(void*)>(sa::addr::GetPlaceableMatrix)(ped);
        if (!clump || !matrix)
            return false;
        auto hierarchy = reinterpret_cast<void*(__cdecl*)(void*)>(sa::addr::GetAnimHierarchyFromSkinClump)(clump);
        if (!hierarchy || reinterpret_cast<int(__cdecl*)(void*, int)>(sa::addr::RpHAnimIDGetIndex)(hierarchy, bone) < 0)
            return false;
        host::ResolvePedPose(ped, clump, firstAttachment);
        reinterpret_cast<void(__thiscall*)(void*, CVector&, int, bool)>(sa::addr::GetTransformedBonePosition)(
            ped, offset, bone, true);
        // SA attaches in ped space. Project the animated point onto the ped axes.
        auto delta = offset - *reinterpret_cast<CVector*>(matrix + 0x30);
        auto project = [&](unsigned pos)
        {
            const auto& v = *reinterpret_cast<CVector*>(matrix + pos);
            return delta.x * v.x + delta.y * v.y + delta.z * v.z;
        };
        result = {project(0), project(16), project(32)};
        return std::isfinite(result.GetLength());
    }

    void CObject::ProcessForklift(sa::CScriptEngine& engine, u8* car)
    {
        // Frozen Leeds props never generate the damage event that SA uses
        // to put loose objects on a rising fork. Test the support surface
        // in vehicle space, then let SA own movement and release on lowering.
        const auto angle = *reinterpret_cast<uint16_t*>(car + sa::addr::MiscComponentAngleOffset);
        const auto prev = *reinterpret_cast<uint16_t*>(car + sa::addr::PrevMiscComponentAngleOffset);
        if (angle <= prev)
            return;
        struct tTransform
        {
            CVector right;
            u32 flags;
            CVector forward;
            u32 pad1;
            CVector up;
            u32 pad2;
            CVector pos;
        };
        auto matrix = reinterpret_cast<tTransform*(__thiscall*)(void*)>(sa::addr::GetPlaceableMatrix);
        auto frame = matrix(car);
        if (!frame || frame->up.z < .85f)
            return;
        float heel, toe, halfWidth, blade;
        if (!sa::CVehicleFeatures::ForkSupport(car, heel, toe, halfWidth, blade))
            return;
        blade += angle * .0006f;
        for (auto& [h, state] : m_State)
        {
            if (!m_Objects.Contains(h))
                continue;
            auto obj = reinterpret_cast<u8*(__cdecl*)(int)>(sa::addr::GetObjectFromPool)(h);
            if (!obj)
                continue;
            auto attached = *reinterpret_cast<void**>(obj + sa::addr::AttachedToOffset);
            if (attached == car)
                return;
            if (attached || !state.frozen || state.health <= 0.f || state.actor >= 0)
                continue;
            auto bounds = reinterpret_cast<const CVector*(__thiscall*)(void*)>(sa::addr::GetEntityColModel)(obj);
            if (!bounds || bounds[1].x - bounds[0].x > 4 * halfWidth || bounds[1].y - bounds[0].y > 2 * (toe - heel))
                continue;
            auto pose = matrix(obj);
            if (!pose)
                continue;
            auto delta = pose->pos - frame->pos;
            auto project = [&](CVector axis) { return delta.x * axis.x + delta.y * axis.y + delta.z * axis.z; };
            const float y = project(frame->forward);
            const float height = blade - project(frame->up);
            if (std::abs(project(frame->right)) > halfWidth || y < heel || y > toe ||
                height < bounds[0].z - .05f || height > std::min(bounds[1].z, bounds[0].z + .45f))
                continue;
            engine.ExecuteCommand(sa::COMMAND_FREEZE_OBJECT_POSITION, h, 0);
            reinterpret_cast<void(__thiscall*)(void*, void*, void*, void*)>(sa::addr::AttachPhysicalAtCurrentPose)(
                obj, car, nullptr, nullptr);
            if (*reinterpret_cast<void**>(obj + sa::addr::AttachedToOffset) == car)
                state.frozen = false;
            else
                engine.ExecuteCommand(sa::COMMAND_FREEZE_OBJECT_POSITION, h, 1);
            return;
        }
    }

    void CObject::ProcessFlameContacts()
    {
        using namespace sa::addr;
        // LCS CShotInfo::Update checks each flame every fourth frame. PS2
        // CheckObjectsEffectedByFire (0x179D98) records only the weapon.
        const auto shotPosition = reinterpret_cast<bool(__cdecl*)(u8, CVector&)>(GetFlameThrowerShotPosn);
        const unsigned frame = *reinterpret_cast<const unsigned*>(FrameCounter);
        for (unsigned slot = (0u - frame) & 3u; slot < ShotCount; slot += 4)
        {
            CVector flame{};
            if (!shotPosition(u8(slot), flame))
                continue;
            const auto pool = *reinterpret_cast<u8**>(ObjectPool);
            if (!pool)
                return;
            const auto base = *reinterpret_cast<u8**>(pool);
            const auto slots = *reinterpret_cast<const u8**>(pool + 4);
            const int count = *reinterpret_cast<const int*>(pool + 8);
            if (!base || !slots || count <= 0 || count > 100000)
                return;
            const auto weapon = u8(CWeapon::FromLiberty(31));
            for (int index = 0; index < count; ++index)
            {
                if (slots[index] & 0x80)
                    continue;
                auto item = base + ObjectStride * index;
                const auto matrix = *reinterpret_cast<u8**>(item + 0x14);
                CVector position;
                std::memcpy(&position, matrix ? matrix + 0x30 : item + 4, sizeof position);
                if (TouchesFlame(position - flame))
                    item[ObjectLastWeaponDamage] = weapon;
            }
        }
    }

    void CObject::ProcessAttachments()
    {
        for (auto& [h, state] : m_State)
        {
            if (state.actor < 0)
                continue;
            auto obj = reinterpret_cast<u8*(__cdecl*)(int)>(sa::addr::GetObjectFromPool)(h);
            auto ped = reinterpret_cast<void*(__cdecl*)(int)>(sa::addr::GetPed)(state.actor);
            if (!obj || !ped || *reinterpret_cast<void**>(obj + sa::addr::AttachedToOffset) != ped)
            {
                state.actor = -1;
                continue;
            }
            CVector local;
            if (GetAttachmentPoint(state.actor, state.bone, state.boneOffset, local))
                *reinterpret_cast<CVector*>(obj + sa::addr::AttachOffset) = local;
        }
    }

    bool CObject::Exists(sa::CScriptEngine& sa, int h) const
    {
        if (!IsValid(sa, h))
            return false;
        // SLUS 0x30FBA0 queries the live object pool. SA can retain a broken
        // mission prop in its pool until DELETE_OBJECT. Keep the native handle
        // for damage queries and cleanup even after the prop is gone.
        const auto state = m_State.find(h);
        if (state == m_State.end())
            return true;
        const auto obj = reinterpret_cast<const u8*(__cdecl*)(int)>(sa::addr::GetObjectFromPool)(h);
        return obj && !state->second.IsDestroyed(*reinterpret_cast<const float*>(obj + sa::addr::ObjectHealth),
                                                  *reinterpret_cast<const u32*>(obj + sa::addr::ObjectFlags),
                                                  obj[sa::addr::EntityFlagsOffset]);
    }

    bool CObject::IsValid(sa::CScriptEngine& sa, int h) const
    {
        return m_Objects.Contains(h) && sa.ExecuteCommand(sa::COMMAND_DOES_OBJECT_EXIST, h);
    }
} // namespace stories
