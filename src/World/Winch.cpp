#include "World/Winch.h"
#include "World/World.h"

namespace stories
{
    namespace
    {
        using namespace sa::addr;

        u8* FindRope(uintptr_t key)
        {
            const int index = reinterpret_cast<int(__cdecl*)(uintptr_t)>(FindRopeById)(key);
            return index >= 0 && index < 8 ? reinterpret_cast<u8*>(RopeArray + index * RopeSize) : nullptr;
        }

        u8* Entity(int ref, bool car)
        {
            return reinterpret_cast<u8*(__cdecl*)(int)>(car ? GetVehicle : GetObjectFromPool)(ref);
        }

        u8* Attachment(u8* rope, unsigned offset)
        {
            return rope ? *reinterpret_cast<u8**>(rope + offset) : nullptr;
        }

        bool InReach(u8* hook, u8* entity, bool car)
        {
            auto matrix = reinterpret_cast<u8*(__thiscall*)(void*)>(GetPlaceableMatrix);
            auto bounds = reinterpret_cast<const CVector*(__thiscall*)(void*)>(GetEntityColModel)(entity);
            auto pose = matrix(entity);
            auto tip = matrix(hook);
            if (!bounds || !pose || !tip)
                return false;
            const auto delta = *reinterpret_cast<CVector*>(tip + MatrixPosition) -
                               *reinterpret_cast<CVector*>(pose + MatrixPosition);
            const auto up = *reinterpret_cast<CVector*>(pose + MatrixUp);
            // SLUS-21590 0x227008 and 0x227E80 test the transformed
            // collision bounds. Inverted crates can be lifted from either end.
            const auto nearEnd = [&](float z)
            {
                const auto d = delta - up * z;
                return d.x * d.x + d.y * d.y + d.z * d.z < 1.5f;
            };
            return nearEnd(bounds[1].z) || (!car && nearEnd(bounds[0].z));
        }
    } // namespace

    bool CWinch::Create(CWorld& world, int vehicle, int type, uint64_t owner)
    {
        if (type != 2 || !world.IsVehicleValid(vehicle))
            return false;
        const int magnet = world.m_ModelInfo.GetModelId(7392);
        if (magnet < 0)
            return false;
        Remove(world, vehicle);
        auto& engine = world.m_ScriptEngine;
        engine.ExecuteCommand(sa::COMMAND_REQUEST_MODEL, magnet);
        engine.ExecuteCommand(sa::COMMAND_LOAD_ALL_MODELS_NOW);
        auto* car = Entity(vehicle, true);
        if (!car || !engine.ExecuteCommand(sa::COMMAND_HAS_MODEL_LOADED, magnet))
        {
            engine.ExecuteCommand(sa::COMMAND_MARK_MODEL_AS_NO_LONGER_NEEDED, magnet);
            return false;
        }
        const auto key = reinterpret_cast<uintptr_t>(car) + RopeIdOffset;
        const auto init = reinterpret_cast<void(__thiscall*)(void*, int)>(InitWinch);
        // VCS type 2 is a magnet. SA uses type 2 for a harness.
        // UpdateWinch constructs the hook synchronously, before the SCM query.
        init(car, 1);
        auto& model = *reinterpret_cast<uint16_t*>(CraneMagnetModel);
        const auto previous = std::exchange(model, uint16_t(magnet));
        reinterpret_cast<void(__thiscall*)(void*)>(UpdateWinch)(car);
        model = previous;
        auto* rope = FindRope(key);
        auto* hook = Attachment(rope, RopeHook);
        engine.ExecuteCommand(sa::COMMAND_MARK_MODEL_AS_NO_LONGER_NEEDED, magnet);
        if (!hook || *reinterpret_cast<uint16_t*>(hook + EntityModelOffset) != magnet)
        {
            init(car, 0);
            if (rope)
                reinterpret_cast<void(__thiscall*)(void*)>(RemoveRope)(rope);
            return false;
        }
        const int ref = reinterpret_cast<int(__cdecl*)(void*)>(GetObjectRef)(hook);
        // The US rope table at 0x486EA0 specifies four metres for type 2.
        // SA retracts new vehicle winches by 90%, leaving this model inside
        // the fuselage. Extend the cable and let the rope solver move the tip.
        constexpr float length = 4.f;
        *reinterpret_cast<float*>(rope + RopeLength) = length;
        *reinterpret_cast<float*>(rope + RopeStep) = length / 31.f;
        *reinterpret_cast<float*>(rope + RopeRetracted) = .01f;
        // CPhysical applies gravity only with collision enabled. Ignore
        // the carrier specifically, so the free hook still falls and lands.
        *reinterpret_cast<void**>(hook + IgnoredCollisionEntity) = car;
        world.m_Objects.m_Objects.Register(ref, 0);
        rope[RopePickupDelay] = 2;
        m_Winches.emplace(vehicle, tWinch{key, owner, ref});
        world.m_Scripts.m_Log << "WINCH created vehicle=" << vehicle << " hook=" << ref << " model=" << magnet << "\n";
        return true;
    }

    void CWinch::Remove(CWorld& world, int vehicle)
    {
        auto entry = m_Winches.extract(vehicle);
        if (!entry)
            return;
        const auto& winch = entry.mapped();
        if (auto* car = Entity(vehicle, true))
            reinterpret_cast<void(__thiscall*)(void*, int)>(InitWinch)(car, 0);
        auto* rope = FindRope(winch.ropeId);
        // SA's unused RemoveWinch indexes the array by ID instead of slot.
        if (rope && Attachment(rope, RopeHook) == Entity(winch.hook, false))
            reinterpret_cast<void(__thiscall*)(void*)>(RemoveRope)(rope);
        world.m_Objects.m_Objects.Remove(winch.hook);
        world.m_Objects.m_State.erase(winch.hook);
    }

    void CWinch::Clear(CWorld& world, uint64_t owner)
    {
        for (auto it = m_Winches.begin(); it != m_Winches.end();)
        {
            const auto& [car, winch] = *it++;
            if (!owner || owner == winch.owner)
                Remove(world, car);
        }
        if (!owner)
            m_Eligible.clear();
    }

    int CWinch::GetHook(int vehicle) const
    {
        const auto it = m_Winches.find(vehicle);
        if (it == m_Winches.end())
            return -1;
        const auto& w = it->second;
        auto* hook = Attachment(FindRope(w.ropeId), RopeHook);
        return hook && hook == Entity(w.hook, false) ? w.hook : -1;
    }

    int CWinch::GetCargo(CWorld& world, int vehicle, bool car) const
    {
        auto it = m_Winches.find(vehicle);
        if (it == m_Winches.end())
            return -1;
        auto* cargo = Attachment(FindRope(it->second.ropeId), RopeCargo);
        if (!cargo || (cargo[EntityTypeOffset] & 7) != (car ? 2 : 4))
            return -1;
        const int ref = reinterpret_cast<int(__cdecl*)(void*)>(car ? GetVehicleRef : GetObjectRef)(cargo);
        return (car ? world.IsVehicleValid(ref) : world.IsObjectValid(ref)) ? ref : -1;
    }

    void CWinch::SetEligible(int ref, bool car, bool enabled)
    {
        if (enabled)
            m_Eligible.emplace(ref, car);
        else
            m_Eligible.erase({ref, car});
    }

    void CWinch::Process(CWorld& world)
    {
        if (m_Eligible.empty() && m_Winches.empty())
            return;
        std::erase_if(m_Eligible, [&](const auto& item)
        {
            return item.second ? !world.IsVehicleValid(item.first) : !world.IsObjectValid(item.first);
        });
        for (auto it = m_Winches.begin(); it != m_Winches.end();)
        {
            const auto& [vehicle, w] = *it++;
            auto* rope = FindRope(w.ropeId);
            auto* hook = Attachment(rope, RopeHook);
            if (!hook || !world.IsVehicleValid(vehicle) || hook != Entity(w.hook, false))
            {
                Remove(world, vehicle);
                continue;
            }
            auto* carrier = Entity(vehicle, true);
            *reinterpret_cast<void**>(hook + IgnoredCollisionEntity) = carrier;
            // SLUS 0x226F34 releases cargo when the script clears bit 53.
            // The mission can lower a load into a trigger without a pad press.
            if (auto* held = Attachment(rope, RopeCargo))
            {
                const bool car = (held[EntityTypeOffset] & 7) == 2;
                const int ref = GetCargo(world, vehicle, car);
                if (!m_Eligible.contains({ref, car}))
                {
                    reinterpret_cast<void(__thiscall*)(void*)>(RopeRelease)(rope);
                    world.m_Scripts.m_Log << "WINCH release vehicle=" << vehicle << " ref=" << ref << "\n";
                }
            }
            // BladeColSectorList skips the physical pair filter. A loose
            // cable can swing through the rotor when heading or speed changes.
            // Keep gravity active while the hook is inside the carrier's hull.
            if (!Attachment(rope, RopeCargo))
            {
                auto matrix = reinterpret_cast<u8*(__thiscall*)(void*)>(GetPlaceableMatrix);
                auto* pose = matrix(carrier);
                const auto relative = *reinterpret_cast<CVector*>(matrix(hook) + MatrixPosition) -
                                      *reinterpret_cast<CVector*>(pose + MatrixPosition);
                const auto up = *reinterpret_cast<CVector*>(pose + MatrixUp);
                const float height = relative.x * up.x + relative.y * up.y + relative.z * up.z;
                hook[EntityFlagsOffset] |= 1;
                if (height > -2.f)
                {
                    reinterpret_cast<void(__thiscall*)(void*)>(ApplyGravity)(hook);
                    // Non-colliding objects also skip SA's normal integration.
                    reinterpret_cast<void(__thiscall*)(void*)>(ApplyMoveSpeed)(hook);
                    hook[EntityFlagsOffset] &= ~1u;
                }
            }
            // Keep SA's physical constraints and release controls. Its automatic
            // pickup uses SA model IDs and admits all ambient cars by default.
            // Gate that scan with the native delay and use VCS eligibility.
            if (Attachment(rope, RopeCargo) || rope[RopePickupDelay] > 2)
                continue;
            rope[RopePickupDelay] = 2;
            for (const auto& [ref, car] : m_Eligible)
            {
                if (car && ref == vehicle)
                    continue;
                auto* cargo = Entity(ref, car);
                if (!cargo || cargo == hook || !InReach(hook, cargo, car))
                    continue;
                if (*reinterpret_cast<u32*>(cargo + PhysicalFlags) & 0x80000000u)
                    continue;
                // SLUS 0x228248 calls the same detach routine as 03E8.
                // Release the old attachment before SA sets its rope flags.
                if (!car && *reinterpret_cast<void**>(cargo + AttachedToOffset))
                {
                    world.m_ScriptEngine.ExecuteCommand(sa::COMMAND_DETACH_OBJECT, ref, 0.f, 0.f, 0.f, 1);
                    world.m_Objects.m_State[ref].actor = -1;
                }
                reinterpret_cast<void(__thiscall*)(void*, void*)>(RopePickUp)(rope, cargo);
                if (Attachment(rope, RopeCargo) != cargo)
                    continue;
                // SA's automatic pickup also sets bCarriedByRope (0x558B43).
                *reinterpret_cast<u32*>(cargo + PhysicalFlags) |= 0x80000000u;
                world.m_Scripts.m_Log << "WINCH pickup vehicle=" << vehicle << " ref=" << ref << " car=" << car << "\n";
                break;
            }
        }
    }
} // namespace stories
