#include "Platform/SA/MeshRender.h"
#include "Core/Game.h"
#include "Platform/SA/Addresses.h"
#include "Platform/SA/Host.h"

namespace stories::host::mesh
{
    IDirect3DDevice9* Device()
    {
        return *reinterpret_cast<IDirect3DDevice9**>(sa::addr::D3DDevice);
    }

    bool Active()
    {
        if (!booted || (!selected && !lcsSelected) || *reinterpret_cast<const bool*>(sa::addr::MenuActive) ||
            *reinterpret_cast<const bool*>(sa::addr::NightVision) ||
            *reinterpret_cast<const bool*>(sa::addr::InfraredVision))
            return false;
        const auto& game = Current();
        return game && !game->m_bStopped && game->m_pWorld && game->m_pWorld->m_Weather.m_bUpdated;
    }

    CPipelineCommon::tMesh Bind(tHeader* header, tInstance* instance, void* texture)
    {
        // Commit RW's pending alpha and blend changes before the shader pass.
        constexpr uintptr_t SetTexture = 0x7FDE70, FlushCache = 0x7FC200;
        reinterpret_cast<int(__cdecl*)(void*, unsigned)>(SetTexture)(texture, 0);
        reinterpret_cast<void(__cdecl*)()>(FlushCache)();
        return {header->primitive,       header->indexBuffer != nullptr, texture != nullptr,
                instance->baseIndex,     instance->numVertices,          instance->startIndex,
                instance->numPrimitives, instance->material->colour};
    }
} // namespace stories::host::mesh
