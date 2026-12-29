#pragma once
#include "Renderer/PipelineCommon.h"

namespace stories::host::mesh
{
    // SA 1.0 US RxD3D9ResEntryHeader prefix and RxD3D9InstanceData.
    constexpr uintptr_t MeshDraw = 0x5DA6A0;
    constexpr u32 Textured = 0x84, Prelit = 8, Normals = 16, Light = 32;
    struct tMaterial
    {
        void* texture;
        std::array<u8, 4> colour;
        void* pipeline;
        float ambient, specular, diffuse;
    };
    struct tHeader
    {
        u32 serialNumber, numMeshes;
        IDirect3DIndexBuffer9* indexBuffer;
        D3DPRIMITIVETYPE primitive;
    };
    struct tInstance
    {
        u32 numIndex, minVert;
        tMaterial* material;
        int vertexAlpha;
        void* vertexShader;
        u32 baseIndex, numVertices, startIndex, numPrimitives;
    };
    static_assert(offsetof(tMaterial, ambient) == 0xC && sizeof(tHeader) == 0x10);
    static_assert(offsetof(tInstance, baseIndex) == 0x14 && sizeof(tInstance) == 0x24);

    using DrawFn = void(__cdecl*)(tHeader*, tInstance*, u32, void*);

    bool Active();
    IDirect3DDevice9* Device();
    CPipelineCommon::tMesh Bind(tHeader* header, tInstance* instance, void* texture);
} // namespace stories::host::mesh
