#include "Platform/SA/PlacementPool.h"
#include "Platform/SA/Addresses.h"

namespace stories::sa
{
    CPlacementPool::CPlacementPool(eElement kind) : m_Kind(kind)
    {
        using namespace addr;
        if (kind != eElement::Building && kind != eElement::Object && kind != eElement::Dummy)
            return;
        const auto address = kind == eElement::Building ? BuildingPool :
                             kind == eElement::Object ? ObjectPool : DummyPool;
        m_nStride = kind == eElement::Building ? BuildingStride : kind == eElement::Object ? ObjectStride : DummyStride;
        const auto pool = *reinterpret_cast<u8**>(address);
        if (!pool)
            return;
        m_Base = *reinterpret_cast<u8**>(pool);
        m_Flags = *reinterpret_cast<const u8**>(pool + PoolFlags);
        const auto capacity = *reinterpret_cast<const int*>(pool + PoolCapacity);
        if (m_Base && m_Flags && capacity > 0 && capacity < 500000)
            m_nCapacity = capacity;
    }

    int CPlacementPool::Capacity() const
    {
        return m_nCapacity;
    }

    int CPlacementPool::Handle(int index) const
    {
        if (unsigned(index) >= unsigned(m_nCapacity) || (m_Flags[index] & 0x80))
            return -1;
        return (index << 8) | m_Flags[index];
    }

    int CPlacementPool::HandleOf(const void* address) const
    {
        const auto offset = reinterpret_cast<uintptr_t>(address) - reinterpret_cast<uintptr_t>(m_Base);
        if (offset >= m_nCapacity * m_nStride || offset % m_nStride)
            return -1;
        return Handle(int(offset / m_nStride));
    }

    u8* CPlacementPool::Resolve(int handle) const
    {
        if (handle < 0 || Handle(handle >> 8) != handle)
            return nullptr;
        return m_Base + (handle >> 8) * m_nStride;
    }

    std::optional<CElementStore::tBinding> CPlacementPool::Identify(int handle, eStory game,
                                                                  const CModelBindings& models) const
    {
        auto item = Resolve(handle);
        if (!item)
            return std::nullopt;
        const int native = *reinterpret_cast<const uint16_t*>(item + addr::EntityModelOffset);
        const int source = models.PlacementSource(native);
        if (source < 0)
            return std::nullopt;
        return CElementStore::tBinding{{game, m_Kind, source}, native};
    }
} // namespace stories::sa
