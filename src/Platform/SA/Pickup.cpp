#include "Platform/SA/Pickup.h"
#include "Platform/SA/Addresses.h"
#include "Platform/SA/Host.h"
#include "Platform/SA/PlacementPool.h"
#include "Core/Game.h"

namespace stories::sa
{
    namespace
    {
        using namespace addr;
        using Coordinates = void(__thiscall*)(void*, float*, float*, float*);
        using Merge = bool(__cdecl*)(CVector, int, int, unsigned, bool);
        using Generate = int(__cdecl*)(CVector, int, int, unsigned, bool, char*);
        Coordinates coordinates;
        Merge merge;
        Generate generate;
        int dropActor = -1;

        void __fastcall DropCoordinates(void* ped, void*, float* x, float* y, float* z)
        {
            coordinates(ped, x, y, z);
            dropActor = reinterpret_cast<int(__cdecl*)(void*)>(GetPedReference)(ped);
        }

        CWorld* WeaponOwner(int type, int& source, int& visual)
        {
            auto& game = Current();
            if (!game || !game->m_pWorld || game->m_bStopped || dropActor < 0)
                return nullptr;
            auto& world = *game->m_pWorld;
            source = world.m_ModelInfo.WeaponSource(dropActor, type);
            visual = world.m_ModelInfo.WeaponVisual(source);
            return visual >= CModelBindings::ExtendedStart ? &world : nullptr;
        }

        bool __cdecl MergeDrop(CVector pos, int type, int kind, unsigned ammo, bool empty)
        {
            int source, visual;
            if (!WeaponOwner(type, source, visual))
                return merge(pos, type, kind, ammo, empty);
            // Same distance and ammo policy as CPickups::TryToMerge_WeaponType.
            // Two PS2 guns sharing the SA action must remain distinct.
            auto entries = reinterpret_cast<tPickup*>(PickupArray);
            for (unsigned i = 0; i < PickupCount; ++i)
            {
                auto& item = entries[i];
                if (item.type != kind || item.model != visual)
                    continue;
                const CVector at{item.x / 8.f, item.y / 8.f, item.z / 8.f};
                if ((at - pos).GetLength() < 5.5f)
                {
                    item.ammo += ammo;
                    return true;
                }
            }
            return false;
        }

        int __cdecl GenerateDrop(CVector pos, int type, int kind, unsigned ammo, bool empty, char* message)
        {
            int source, visual;
            auto* world = WeaponOwner(type, source, visual);
            if (!world)
                return generate(pos, type, kind, ammo, empty, message);
            using Create = int(__cdecl*)(CVector, int, int, unsigned, unsigned, bool, char*);
            const int ref = reinterpret_cast<Create>(0x456F20)(pos, visual, kind, ammo, 0, empty, message);
            if (const auto item = tPickup::Resolve(ref); item && item->model == visual)
            {
                world->m_DroppedWeapons[ref] = source;
                host::LogLine("DROP ped=%d source=%d model=%d handle=%d", dropActor, source, visual, ref);
            }
            return ref;
        }
    }

    void tPickup::InstallWeaponDrops()
    {
        // Only the weapon loop in US 1.0 CPed::CreateDeadPedWeaponPickups.
        // SA retains control of eligibility, lifetime, placement and rewards.
        coordinates = reinterpret_cast<Coordinates>(host::OriginalCall(0x45924A, 0x459180));
        merge = reinterpret_cast<Merge>(host::OriginalCall(0x459291, 0x4555A0));
        generate = reinterpret_cast<Generate>(host::OriginalCall(0x4592F7, 0x457380));
        host::Branch(0x45924A, uintptr_t(&DropCoordinates), 0xE8);
        host::Branch(0x459291, uintptr_t(&MergeDrop), 0xE8);
        host::Branch(0x4592F7, uintptr_t(&GenerateDrop), 0xE8);
    }

    const tPickup* tPickup::Resolve(int handle)
    {
        const unsigned slot = unsigned(handle) & 0xFFFF;
        if (slot >= addr::PickupCount)
            return nullptr;
        const auto& pickup = reinterpret_cast<const tPickup*>(addr::PickupArray)[slot];
        return pickup.type && pickup.reference == (unsigned(handle) >> 16) ? &pickup : nullptr;
    }

    bool tPickup::ApplyVisual(int visual) const
    {
        using namespace addr;
        if (!object || visual < 0 || visual == model ||
            CPlacementPool(eElement::Object).HandleOf(object) < 0 ||
            *reinterpret_cast<const uint16_t*>(object + EntityModelOffset) != model)
            return false;
        const auto instance = *reinterpret_cast<u8**>(object + EntityRwObject);
        if (!instance || *instance != 1)
            return false;
        const auto info = host::ModelInfo(visual);
        if (!info)
            return false;
        const auto source = *reinterpret_cast<u8**>(info + ModelRwObject);
        if (!source)
        {
            // No mission pin or synchronous flush. Only request a model for
            // an instantiated pickup within SA's own streaming distance.
            reinterpret_cast<void(__cdecl*)(int, int)>(RequestModel)(visual, 0);
            return false;
        }
        if (*source != 1 || source == instance)
            return false;
        const auto geometry = *reinterpret_cast<void**>(source + AtomicGeometry);
        if (!geometry || geometry == *reinterpret_cast<void**>(instance + AtomicGeometry))
            return false;
        // Change only the cloned RpAtomic. RenderWare owns the geometry
        // reference until SA destroys or replaces this instance.
        using SetGeometry = void*(__cdecl*)(void*, void*, unsigned);
        return reinterpret_cast<SetGeometry>(RpAtomicSetGeometry)(instance, geometry, 0) &&
               *reinterpret_cast<void**>(instance + AtomicGeometry) == geometry;
    }
} // namespace stories::sa
