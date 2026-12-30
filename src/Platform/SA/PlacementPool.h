#pragma once
#include "Entities/ElementStore.h"
#include "Streaming/ModelBindings.h"

namespace stories::sa
{
    // A view of one live pool, valid only for the current engine callback.
    class CPlacementPool
    {
    public:
        explicit CPlacementPool(eElement kind);
        int Capacity() const;
        int Handle(int index) const;
        int HandleOf(const void* address) const;
        u8* Resolve(int handle) const;
        std::optional<CElementStore::tBinding> Identify(int handle, eStory game, const CModelBindings& models) const;

    private:
        eElement m_Kind;
        u8* m_Base = nullptr;
        const u8* m_Flags = nullptr;
        int m_nCapacity = 0;
        unsigned m_nStride = 0;
    };
} // namespace stories::sa
