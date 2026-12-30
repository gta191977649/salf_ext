#include "Platform/SA/Pickup.h"
#include "Platform/SA/Addresses.h"
#include "Platform/SA/Host.h"
#include "Platform/SA/PlacementPool.h"

namespace stories::sa
{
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
