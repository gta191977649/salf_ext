#pragma once
#include "Renderer/TimeCycle.h"
#include <windows.h>
#include <d3d9.h>
#include <wrl/client.h>

namespace stories
{
    class CPipelineCommon
    {
    public:
        struct tMesh
        {
            D3DPRIMITIVETYPE primitive;
            bool indexed, textured;
            unsigned baseIndex, numVertices, startIndex, numPrimitives;
            std::array<u8, 4> colour;
            float reflection = 0.f;
        };

        void Close();

    protected:
        enum class eAlphaMode
        {
            Native,
            DualPass
        };
        using tVector = std::array<float, 4>;
        struct tTransform
        {
            D3DMATRIX world, view, projection;
            tVector fog;
        };
        struct tPixel
        {
            tVector fogColour, flags;
        };

        IDirect3DDevice9* m_pDevice = nullptr;
        bool Open(IDirect3DDevice9* device, const DWORD* vs, const DWORD* ps);
        bool Prepare(const tMesh& mesh, tTransform& transform, tPixel& pixel);
        bool Draw(const tMesh& mesh, const tTransform& transform, const tVector* constants, unsigned count,
                  const tPixel& pixel, eAlphaMode alphaMode, IDirect3DTexture9* reflection = nullptr);

    private:
        Microsoft::WRL::ComPtr<IDirect3DVertexShader9> m_VertexShader;
        Microsoft::WRL::ComPtr<IDirect3DPixelShader9> m_PixelShader;
        DWORD m_nFogEnabled = 0;
    };
} // namespace stories
