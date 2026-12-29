#include "Platform/SA/Clump.h"
#include "Platform/SA/Addresses.h"
#include "Platform/SA/Host.h"

namespace stories::sa
{
    CClump::~CClump()
    {
        if (m_pClump)
            reinterpret_cast<int(__cdecl*)(void*)>(addr::DestroyClump)(m_pClump);
        if (m_pDictionary)
            reinterpret_cast<int(__cdecl*)(void*)>(addr::DestroyTxd)(m_pDictionary);
    }

    void CClump::Load(Bytes& model, Bytes& texture)
    {
        Require(!m_pDictionary && !m_pClump, "Duplicate clump load");
        m_pDictionary = host::ReadStream(texture, 22, addr::ReadTxd);
        Require(m_pDictionary, "Invalid RenderWare textures");
        auto current = reinterpret_cast<void*(__cdecl*)()>(addr::CurrentTxd);
        auto select = reinterpret_cast<void*(__cdecl*)(void*)>(addr::SetCurrentTxd);
        void* previous = current();
        select(m_pDictionary);
        m_pClump = host::ReadStream(model, 16, addr::ReadClump);
        select(previous);
        Require(m_pClump && current() == previous, "Invalid RenderWare clump");
        m_pRoot = static_cast<void**>(m_pClump)[1];
    }
    void CClump::Place(CVector position, CVector forward)
    {
        // RwFrame starts with a 16-byte object header followed by its local RwMatrix.
        struct tAxis
        {
            CVector value;
            u32 flags;
        };
        const tAxis axes[4] = {{{forward.y, -forward.x, 0.f}, 3}, {forward, 0}, {{0, 0, 1}, 0}, {position, 0}};
        static_assert(sizeof(axes) == 64);
        std::memcpy(static_cast<u8*>(m_pRoot) + 16, axes, sizeof(axes));
        reinterpret_cast<void*(__cdecl*)(void*)>(addr::RwFrameUpdateObjects)(m_pRoot);
        reinterpret_cast<void*(__cdecl*)(void*)>(addr::RwFrameGetLTM)(m_pRoot);
    }
    void CClump::Render() const
    {
        reinterpret_cast<void*(__cdecl*)(void*)>(addr::RpClumpRender)(m_pClump);
    }
} // namespace stories::sa
