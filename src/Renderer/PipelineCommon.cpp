#include "Renderer/PipelineCommon.h"

namespace stories
{
    namespace
    {
        // Per-material passes must not keep a state block alive across
        // streaming or reset. Save just the registers and bindings we touch.
        struct tMeshState
        {
            Microsoft::WRL::ComPtr<IDirect3DVertexShader9> vertex;
            Microsoft::WRL::ComPtr<IDirect3DPixelShader9> pixel;
            Microsoft::WRL::ComPtr<IDirect3DBaseTexture9> texture;
            float vs[24 * 4], ps[2 * 4];
            static constexpr D3DSAMPLERSTATETYPE samplers[] = {D3DSAMP_ADDRESSU, D3DSAMP_ADDRESSV,
                                                               D3DSAMP_MINFILTER, D3DSAMP_MAGFILTER};
            DWORD values[std::size(samplers)];

            bool Save(IDirect3DDevice9* device, bool reflection, unsigned count)
            {
                if (FAILED(device->GetVertexShader(&vertex)) || FAILED(device->GetPixelShader(&pixel)) ||
                    FAILED(device->GetVertexShaderConstantF(0, vs, count)) ||
                    FAILED(device->GetPixelShaderConstantF(0, ps, 2)))
                    return false;
                if (!reflection)
                    return true;
                for (unsigned i = 0; i < std::size(samplers); ++i)
                    if (FAILED(device->GetSamplerState(1, samplers[i], values + i)))
                        return false;
                return SUCCEEDED(device->GetTexture(1, &texture));
            }

            void Restore(IDirect3DDevice9* device, bool reflection, DWORD fog, unsigned count) const
            {
                device->SetVertexShader(vertex.Get());
                device->SetPixelShader(pixel.Get());
                device->SetVertexShaderConstantF(0, vs, count);
                device->SetPixelShaderConstantF(0, ps, 2);
                device->SetRenderState(D3DRS_FOGENABLE, fog);
                if (!reflection)
                    return;
                device->SetTexture(1, texture.Get());
                for (unsigned i = 0; i < std::size(samplers); ++i)
                    device->SetSamplerState(1, samplers[i], values[i]);
            }
        };

        using tMesh = CPipelineCommon::tMesh;

        bool Submit(IDirect3DDevice9* device, const tMesh& mesh)
        {
            return SUCCEEDED(
                mesh.indexed ? device->DrawIndexedPrimitive(mesh.primitive, mesh.baseIndex, 0, mesh.numVertices,
                                                            mesh.startIndex, mesh.numPrimitives)
                             : device->DrawPrimitive(mesh.primitive, mesh.baseIndex, mesh.numPrimitives));
        }

        bool DrawAlpha(IDirect3DDevice9* device, const tMesh& mesh, eVisualStyle pipeline)
        {
            // Bind has flushed RenderWare's texture and vertex alpha state. Only split
            // ordinary blended meshes. Additive and opaque submissions keep their own tests.
            DWORD blend, src, dst;
            if (FAILED(device->GetRenderState(D3DRS_ALPHABLENDENABLE, &blend)))
                return false;
            if (!blend)
                return Submit(device, mesh);
            if (FAILED(device->GetRenderState(D3DRS_SRCBLEND, &src)) ||
                FAILED(device->GetRenderState(D3DRS_DESTBLEND, &dst)))
                return false;
            const bool fading = mesh.colour[3] < 255 && src == D3DBLEND_ONE;
            if (dst != D3DBLEND_INVSRCALPHA || (src != D3DBLEND_SRCALPHA && !fading))
                return Submit(device, mesh);

            // Custom keeps the resolved Rendering-Pipeline even when the vehicle and sky differ.
            const bool dual = pipeline == eVisualStyle::LcsPS2 || pipeline == eVisualStyle::VcsPS2;
            if (!dual && !fading)
                return Submit(device, mesh);

            DWORD write, test, func, ref;
            if (FAILED(device->GetRenderState(D3DRS_ZWRITEENABLE, &write)) ||
                FAILED(device->GetRenderState(D3DRS_ALPHATESTENABLE, &test)) ||
                FAILED(device->GetRenderState(D3DRS_ALPHAFUNC, &func)) ||
                FAILED(device->GetRenderState(D3DRS_ALPHAREF, &ref)))
                return false;

            // Both Stories shaders return straight RGB when SA fades a premultiplied atomic.
            if (fading && FAILED(device->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_SRCALPHA)))
                return false;
            bool drawn = false;
            if (!dual)
                drawn = Submit(device, mesh);
            else if (write)
            {
                // VCSPC D3D9RenderDual. The two tests partition the final shader alpha.
                drawn = SUCCEEDED(device->SetRenderState(D3DRS_ALPHATESTENABLE, TRUE)) &&
                        SUCCEEDED(device->SetRenderState(D3DRS_ALPHAREF, 128)) &&
                        SUCCEEDED(device->SetRenderState(D3DRS_ALPHAFUNC, D3DCMP_GREATEREQUAL)) &&
                        Submit(device, mesh);
                // Once a pass has drawn, falling back to the host would blend it twice.
                if (drawn && SUCCEEDED(device->SetRenderState(D3DRS_ZWRITEENABLE, FALSE)) &&
                    SUCCEEDED(device->SetRenderState(D3DRS_ALPHAFUNC, D3DCMP_LESS)))
                    Submit(device, mesh);
                device->SetRenderState(D3DRS_ZWRITEENABLE, write);
                device->SetRenderState(D3DRS_ALPHAFUNC, func);
                device->SetRenderState(D3DRS_ALPHAREF, ref);
            }
            else
            {
                drawn = SUCCEEDED(device->SetRenderState(D3DRS_ALPHATESTENABLE, FALSE)) && Submit(device, mesh);
            }
            device->SetRenderState(D3DRS_ALPHATESTENABLE, test);
            if (fading)
                device->SetRenderState(D3DRS_SRCBLEND, src);
            return drawn;
        }
    } // namespace

    void CPipelineCommon::Close()
    {
        m_VertexShader.Reset();
        m_PixelShader.Reset();
        m_pDevice = nullptr;
    }

    bool CPipelineCommon::Open(IDirect3DDevice9* device, const DWORD* vs, const DWORD* ps)
    {
        if (!device)
            return false;
        if (m_pDevice != device)
        {
            Close();
            m_pDevice = device;
            if (FAILED(device->CreateVertexShader(vs, &m_VertexShader)) ||
                FAILED(device->CreatePixelShader(ps, &m_PixelShader)))
                return false;
        }
        return m_VertexShader && m_PixelShader;
    }

    bool CPipelineCommon::Prepare(const tMesh& mesh, tTransform& transform, tPixel& pixel)
    {
        auto* device = m_pDevice;
        DWORD start{}, end{}, fog{};
        if (FAILED(device->GetTransform(D3DTS_WORLD, &transform.world)) ||
            FAILED(device->GetTransform(D3DTS_VIEW, &transform.view)) ||
            FAILED(device->GetTransform(D3DTS_PROJECTION, &transform.projection)) ||
            FAILED(device->GetRenderState(D3DRS_FOGENABLE, &m_nFogEnabled)) ||
            FAILED(device->GetRenderState(D3DRS_FOGCOLOR, &fog)) ||
            FAILED(device->GetRenderState(D3DRS_FOGSTART, &start)) ||
            FAILED(device->GetRenderState(D3DRS_FOGEND, &end)))
            return false;
        const float from = std::bit_cast<float>(start), to = std::bit_cast<float>(end);
        if (m_nFogEnabled && to > from)
            transform.fog = {from, 1.f / (to - from)};

        pixel.fogColour = {((fog >> 16) & 255) / 255.f, ((fog >> 8) & 255) / 255.f, (fog & 255) / 255.f};
        pixel.flags[0] = mesh.textured ? 1.f : 0.f;
        return true;
    }

    bool CPipelineCommon::Draw(const tMesh& mesh, const tTransform& transform, const tVector* constants,
                               unsigned count, const tPixel& pixel, eVisualStyle pipeline,
                               IDirect3DTexture9* reflection)
    {
        static_assert(sizeof(tTransform) == 13 * sizeof(tVector) && sizeof(tPixel) == 2 * sizeof(tVector));
        if (count > 11)
            return false;
        auto* device = m_pDevice;
        tMeshState saved;
        if (!saved.Save(device, reflection != nullptr, 13 + count))
            return false;
        bool ok = SUCCEEDED(device->SetVertexShader(m_VertexShader.Get())) &&
                  SUCCEEDED(device->SetPixelShader(m_PixelShader.Get())) &&
                  SUCCEEDED(device->SetVertexShaderConstantF(0, &transform.world._11, 13)) &&
                  SUCCEEDED(device->SetVertexShaderConstantF(13, constants[0].data(), count)) &&
                  SUCCEEDED(device->SetPixelShaderConstantF(0, pixel.fogColour.data(), 2)) &&
                  SUCCEEDED(device->SetRenderState(D3DRS_FOGENABLE, FALSE));
        if (ok && reflection != nullptr)
            ok = SUCCEEDED(device->SetTexture(1, reflection)) &&
                 SUCCEEDED(device->SetSamplerState(1, D3DSAMP_ADDRESSU, D3DTADDRESS_WRAP)) &&
                 SUCCEEDED(device->SetSamplerState(1, D3DSAMP_ADDRESSV, D3DTADDRESS_WRAP)) &&
                 SUCCEEDED(device->SetSamplerState(1, D3DSAMP_MINFILTER, D3DTEXF_LINEAR)) &&
                 SUCCEEDED(device->SetSamplerState(1, D3DSAMP_MAGFILTER, D3DTEXF_LINEAR));
        if (ok)
            ok = DrawAlpha(device, mesh, pipeline);
        saved.Restore(device, reflection != nullptr, m_nFogEnabled, 13 + count);
        return ok;
    }
} // namespace stories
