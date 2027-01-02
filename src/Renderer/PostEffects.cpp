#include "Renderer/PostEffects.h"
#include <array>
#include "Shader/PostEffectsShaders.h"

namespace stories
{
    namespace
    {
        constexpr unsigned LightSize = 256, ColourSize = 512;

        // State blocks omit render targets and depth surfaces. SetRenderTarget also changes the viewport.
        class CRenderState
        {
        public:
            explicit CRenderState(IDirect3DDevice9* device) : m_pDevice(device) {}
            bool Capture()
            {
                if (FAILED(m_pDevice->GetRenderTarget(0, &m_Target)) ||
                    FAILED(m_pDevice->GetViewport(&m_Viewport)))
                    return false;
                HRESULT hr = m_pDevice->GetDepthStencilSurface(&m_Depth);
                return (SUCCEEDED(hr) || hr == D3DERR_NOTFOUND) &&
                       SUCCEEDED(m_pDevice->CreateStateBlock(D3DSBT_ALL, &m_State));
            }
            ~CRenderState()
            {
                if (!m_State)
                    return;
                for (unsigned i = 0; i < 3; ++i)
                    m_pDevice->SetTexture(i, nullptr);
                m_pDevice->SetRenderTarget(0, m_Target.Get());
                m_pDevice->SetDepthStencilSurface(m_Depth.Get());
                m_State->Apply();
                m_pDevice->SetViewport(&m_Viewport);
            }
            Microsoft::WRL::ComPtr<IDirect3DSurface9> m_Target;

        private:
            IDirect3DDevice9* m_pDevice;
            Microsoft::WRL::ComPtr<IDirect3DSurface9> m_Depth;
            Microsoft::WRL::ComPtr<IDirect3DStateBlock9> m_State;
            D3DVIEWPORT9 m_Viewport{};
        };
    } // namespace

    bool CPostEffects::tRaster::Create(IDirect3DDevice9* device, unsigned width, unsigned height)
    {
        return SUCCEEDED(device->CreateTexture(width, height, 1, D3DUSAGE_RENDERTARGET, D3DFMT_A8R8G8B8,
                                               D3DPOOL_DEFAULT, &m_Texture, nullptr)) &&
               SUCCEEDED(m_Texture->GetSurfaceLevel(0, &m_Surface));
    }

    void CPostEffects::ClearHistory()
    {
        m_bHistory = false;
    }

    unsigned CPostEffects::FramesRendered() const
    {
        return m_nFrames;
    }

    void CPostEffects::Close()
    {
        ClearHistory();
        m_pDevice = nullptr;
        m_nCurrent = m_nFrames = 0;
        for (auto& shader : m_aShaders)
            shader.Reset();
        for (auto& raster : m_aLight)
            raster = {};
        for (auto& raster : m_aFrames)
            raster = {};
        m_Scene = {};
        m_ColourCopy = {};
    }

    bool CPostEffects::Open(IDirect3DDevice9* device, const D3DSURFACE_DESC& desc)
    {
        if (device == m_pDevice && m_nWidth == desc.Width && m_nHeight == desc.Height && m_ColourCopy.m_Texture)
            return true;
        Close();
        constexpr const DWORD* code[] = {shaders::Threshold,  shaders::FilterLight, shaders::AddLight,
                                         shaders::CopyColour, shaders::ApplyColour, shaders::Copy};
        static_assert(std::size(code) == unsigned(ePass::GradeDisplay));
        for (unsigned i = 0; i < std::size(code); ++i)
            if (FAILED(device->CreatePixelShader(code[i], &m_aShaders[i])))
                return false;
        m_nWidth = desc.Width;
        m_nHeight = desc.Height;
        if (!m_Scene.Create(device, m_nWidth, m_nHeight) || !m_ColourCopy.Create(device, ColourSize, ColourSize))
            return false;
        for (auto& light : m_aLight)
            if (!light.Create(device, LightSize, LightSize))
                return false;
        for (auto& frame : m_aFrames)
            if (!frame.Create(device, m_nWidth, m_nHeight))
                return false;
        m_pDevice = device;
        return true;
    }

    bool CPostEffects::SetStates(IDirect3DDevice9* d)
    {
        if (FAILED(d->SetDepthStencilSurface(nullptr)) || FAILED(d->SetVertexShader(nullptr)) ||
            FAILED(d->SetFVF(D3DFVF_XYZRHW | D3DFVF_TEX1)))
            return false;
        for (auto state :
             {D3DRS_ZENABLE, D3DRS_ZWRITEENABLE, D3DRS_ALPHATESTENABLE, D3DRS_ALPHABLENDENABLE,
              D3DRS_SEPARATEALPHABLENDENABLE, D3DRS_SCISSORTESTENABLE, D3DRS_STENCILENABLE, D3DRS_FOGENABLE,
              D3DRS_SRGBWRITEENABLE, D3DRS_LIGHTING, D3DRS_CLIPPLANEENABLE, D3DRS_DITHERENABLE})
            if (FAILED(d->SetRenderState(state, FALSE)))
                return false;
        for (unsigned i = 0; i < 3; ++i)
            if (FAILED(d->SetSamplerState(i, D3DSAMP_ADDRESSU, D3DTADDRESS_CLAMP)) ||
                FAILED(d->SetSamplerState(i, D3DSAMP_ADDRESSV, D3DTADDRESS_CLAMP)) ||
                FAILED(d->SetSamplerState(i, D3DSAMP_MINFILTER, D3DTEXF_LINEAR)) ||
                FAILED(d->SetSamplerState(i, D3DSAMP_MAGFILTER, D3DTEXF_LINEAR)) ||
                FAILED(d->SetSamplerState(i, D3DSAMP_MIPFILTER, D3DTEXF_NONE)) ||
                FAILED(d->SetSamplerState(i, D3DSAMP_SRGBTEXTURE, FALSE)))
                return false;
        return SUCCEEDED(d->SetRenderState(D3DRS_COLORWRITEENABLE, 15)) &&
               SUCCEEDED(d->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE)) &&
               SUCCEEDED(d->SetRenderState(D3DRS_FILLMODE, D3DFILL_SOLID));
    }

    bool CPostEffects::Draw(IDirect3DSurface9* target, ePass pass, const tRaster& source, const tRaster* copy,
                            const tRaster* previous)
    {
        struct tVertex
        {
            float x, y, z, rhw, u, v;
        };
        auto* d = m_pDevice;
        D3DSURFACE_DESC desc{};
        if (FAILED(target->GetDesc(&desc)))
            return false;
        const float x = desc.Width - .5f, y = desc.Height - .5f;
        const tVertex quad[] = {
            {-.5f, -.5f, 0, 1, 0, 0}, {x, -.5f, 0, 1, 1, 0}, {-.5f, y, 0, 1, 0, 1}, {x, y, 0, 1, 1, 1}};
        // Unbind both sides of the ping-pong pair before swapping them.
        for (unsigned i = 0; i < 3; ++i)
            if (FAILED(d->SetTexture(i, nullptr)))
                return false;
        return SUCCEEDED(d->SetRenderTarget(0, target)) && SUCCEEDED(d->SetTexture(0, source.m_Texture.Get())) &&
               SUCCEEDED(d->SetTexture(1, copy ? copy->m_Texture.Get() : nullptr)) &&
               SUCCEEDED(d->SetTexture(2, previous ? previous->m_Texture.Get() : nullptr)) &&
               SUCCEEDED(d->SetPixelShader(m_aShaders[unsigned(pass)].Get())) &&
               SUCCEEDED(d->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, quad, sizeof(tVertex)));
    }

    bool CPostEffects::Radiosity(int limit, int intensity)
    {
        if (!intensity)
            return true;
        // GS FIX is 1.7 fixed point. Subtracting the white sprite rounds toward negative infinity.
        const float subtract[] = {float(((limit >> 2) * 255 + 127) / 128), 0, 0, 0};
        auto* d = m_pDevice;
        if (FAILED(d->SetPixelShaderConstantF(0, subtract, 1)) ||
            !Draw(m_aLight[0].m_Surface.Get(), ePass::Threshold, m_Scene))
            return false;
        constexpr float taps[][8] = {{-1, 0, 1, 0, 0, -1, 0, 1}, {-1, -1, 1, -1, -1, 1, 1, 1}};
        for (unsigned i = 0; i < 4; ++i)
            if (FAILED(d->SetPixelShaderConstantF(0, taps[i % 2], 2)) ||
                !Draw(m_aLight[1 - i % 2].m_Surface.Get(), ePass::Filter, m_aLight[i % 2]))
                return false;
        const float gain[] = {std::min(intensity * 4, 255) / 128.f, 0, 0, 0};
        return SUCCEEDED(d->SetPixelShaderConstantF(0, gain, 1)) &&
               SUCCEEDED(d->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_ONE)) &&
               SUCCEEDED(d->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_ONE)) &&
               SUCCEEDED(d->SetRenderState(D3DRS_BLENDOP, D3DBLENDOP_ADD)) &&
               SUCCEEDED(d->SetRenderState(D3DRS_ALPHABLENDENABLE, TRUE)) &&
               Draw(m_Scene.m_Surface.Get(), ePass::Add, m_aLight[0]) &&
               SUCCEEDED(d->SetRenderState(D3DRS_ALPHABLENDENABLE, FALSE));
    }

    bool CPostEffects::BlurOverlay(IDirect3DSurface9* target, const CTimeCycle::Row& v,
                                   eStory story, const tGraphicsOptions& graphics, bool history)
    {
        // HD LCS samples the original scene for both the tint and the optional displaced copies.
        const bool fullResolution = story == eStory::LCS && (m_nWidth > 640 || m_nHeight > 448);
        const bool liberty = graphics.m_Timecycle == eTimecycleSource::LCS;
        // SLUS-21423 0x1948C0 clamps the standard camera alpha to 28.
        constexpr float libertyBlend = 28 >> 1;
        auto tint = [&](int channel)
        {
            float value = v[47 + channel];
            switch (graphics.m_Filter)
            {
            case eColourFilter::Off:
                return 0.f;
            case eColourFilter::LeedsPS2:
                // SLUS-21423 0x1D17D8 undoes the inversion from 0x1B930C.
                // Its final GS ALPHA 0x68 adds the modulated copy at FIX 128.
                return float(int(value) >> 1);
            case eColourFilter::LeedsPSP:
                // The installed LCS table contains PS2 camera tint bytes, not
                // full-strength PSP attenuation. Preserve the camera blend weight.
                return 1.f - value / 255.f * (liberty ? libertyBlend / 128.f : 1.f);
            case eColourFilter::SaPC:
                // SA colour is applied by the host before optional Custom effects.
                return 1.f;
            }
            return 0.f;
        };
        const float args[12] = {tint(0),
                                tint(1),
                                tint(2),
                                graphics.m_bBlur ? float(int(v[54] * (liberty ? 1.f : .4f)) >> 1) : 0.f,
                                v[55] / (fullResolution ? float(m_nWidth) : 640.f),
                                v[55] / (fullResolution ? float(m_nHeight) : 448.f),
                                history ? (liberty ? libertyBlend : 16.f) : 0.f,
                                float(graphics.m_Filter),
                                fullResolution ? 1.f : 0.f};
        if (!fullResolution)
        {
            // Keep the PS2 copy at native resolution and for VCS, including mixed timecycles.
            const float nx = liberty && m_nWidth > 640 ? float((m_nWidth + ColourSize - 1) / ColourSize) : 1.f;
            const float ny = liberty ? float((m_nHeight + ColourSize - 1) / ColourSize) : 1.f;
            const float grid[] = {nx, ny, 1.f / (nx * ColourSize), 1.f / (ny * ColourSize)};
            if (FAILED(m_pDevice->SetPixelShaderConstantF(0, grid, 1)) ||
                !Draw(m_ColourCopy.m_Surface.Get(), ePass::Snapshot, m_Scene))
                return false;
        }
        auto& out = m_aFrames[m_nCurrent];
        return SUCCEEDED(m_pDevice->SetPixelShaderConstantF(0, args, 3)) &&
               Draw(out.m_Surface.Get(), ePass::Colour, m_Scene, fullResolution ? &m_Scene : &m_ColourCopy,
                    history ? &m_aFrames[1 - m_nCurrent] : &m_Scene) &&
               SUCCEEDED(m_pDevice->SetRenderState(D3DRS_COLORWRITEENABLE, 7)) && Draw(target, ePass::Copy, out);
    }

    bool CPostEffects::DrawSecurityCamera(IDirect3DDevice9* device, unsigned timeMs)
    {
        // SLUS 0x1676C8 draws untextured quads at 640 x 448 before the HUD.
        // Batch the fields, rolling band and noise without touching the game RNG.
        if (!device)
            return false;
        CRenderState saved(device);
        D3DSURFACE_DESC surface{};
        if (!saved.Capture() || FAILED(saved.m_Target->GetDesc(&surface)) || !SetStates(device))
            return false;
        const D3DVIEWPORT9 viewport{0, 0, surface.Width, surface.Height, 0, 1};
        if (FAILED(device->SetViewport(&viewport)) || FAILED(device->SetPixelShader(nullptr)) ||
            FAILED(device->SetFVF(D3DFVF_XYZRHW | D3DFVF_DIFFUSE)) || FAILED(device->SetTexture(0, nullptr)) ||
            FAILED(device->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_SELECTARG1)) ||
            FAILED(device->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_DIFFUSE)) ||
            FAILED(device->SetTextureStageState(0, D3DTSS_ALPHAOP, D3DTOP_SELECTARG1)) ||
            FAILED(device->SetTextureStageState(0, D3DTSS_ALPHAARG1, D3DTA_DIFFUSE)) ||
            FAILED(device->SetTextureStageState(0, D3DTSS_RESULTARG, D3DTA_CURRENT)) ||
            FAILED(device->SetTextureStageState(1, D3DTSS_COLOROP, D3DTOP_DISABLE)) ||
            FAILED(device->SetRenderState(D3DRS_COLORWRITEENABLE, 7)) ||
            FAILED(device->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_SRCALPHA)) ||
            FAILED(device->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_INVSRCALPHA)) ||
            FAILED(device->SetRenderState(D3DRS_BLENDOP, D3DBLENDOP_ADD)) ||
            FAILED(device->SetRenderState(D3DRS_ALPHABLENDENABLE, TRUE)))
            return false;

        struct tVertex
        {
            float x, y, z, rhw;
            DWORD colour;
        };
        constexpr int height = 448, width = 640, specks = 200;
        std::array<tVertex, (height / 4 * 2 + 1 + specks) * 6> vertices;
        unsigned count = 0;
        const float sx = float(surface.Width) / width, sy = float(surface.Height) / height;
        auto rect = [&](int x, int y, int w, int h, DWORD colour)
        {
            const float l = sx * x - .5f, r = sx * (x + w) - .5f;
            const float t = sy * y - .5f, b = sy * (y + h) - .5f;
            vertices[count++] = {l, t, 0, 1, colour};
            vertices[count++] = {r, t, 0, 1, colour};
            vertices[count++] = {l, b, 0, 1, colour};
            vertices[count++] = {l, b, 0, 1, colour};
            vertices[count++] = {r, t, 0, 1, colour};
            vertices[count++] = {r, b, 0, 1, colour};
        };
        const unsigned field = unsigned((uint64_t(timeMs) * 30) / 1000);
        for (int y = 0; y < height; y += 4)
        {
            rect(0, y + int((field ^ (y / 4)) & 1), width, 2, 0x1EC8C8C8);
            rect(0, y + 2, width, 1, 0x1E000000);
        }
        rect(0, int((timeMs & 2047) * (488.f / 2048.f)) - 40, width, 40, 0x3C006400);
        unsigned seed = field;
        auto random = [&]() { return ((seed = seed * 1664525u + 1013904223u) >> 16); };
        for (int i = 0; i < specks; ++i)
        {
            const int x = int(random() % width);
            const int y = int(random() % height);
            rect(x, y, 10, 2, 0x0AFFFFFF);
        }
        return SUCCEEDED(device->DrawPrimitiveUP(D3DPT_TRIANGLELIST, count / 3, vertices.data(), sizeof(tVertex)));
    }

    bool CPostEffects::GradeDisplay(IDirect3DDevice9* device)
    {
        // Run after the HUD even when the world pipeline was skipped. Never grade frame history.
        if (!device)
            return false;
        CRenderState saved(device);
        D3DSURFACE_DESC desc{};
        if (!saved.Capture() || FAILED(saved.m_Target->GetDesc(&desc)))
            return false;
        if (device != m_pDevice || m_nWidth != desc.Width || m_nHeight != desc.Height)
        {
            Close();
            if (!m_Scene.Create(device, desc.Width, desc.Height))
                return false;
            m_pDevice = device;
            m_nWidth = desc.Width;
            m_nHeight = desc.Height;
        }
        auto& shader = m_aShaders[unsigned(ePass::GradeDisplay)];
        if (!shader && FAILED(device->CreatePixelShader(shaders::GradeDisplay, &shader)))
            return false;
        if (FAILED(device->StretchRect(saved.m_Target.Get(), nullptr, m_Scene.m_Surface.Get(), nullptr,
                                       D3DTEXF_NONE)))
            return false;
        const HRESULT begin = device->BeginScene();
        if (FAILED(begin) && begin != D3DERR_INVALIDCALL)
            return false;
        const bool drawn = SetStates(device) && SUCCEEDED(device->SetRenderState(D3DRS_COLORWRITEENABLE, 7)) &&
                           SUCCEEDED(device->SetSamplerState(0, D3DSAMP_MINFILTER, D3DTEXF_POINT)) &&
                           SUCCEEDED(device->SetSamplerState(0, D3DSAMP_MAGFILTER, D3DTEXF_POINT)) &&
                           Draw(saved.m_Target.Get(), ePass::GradeDisplay, m_Scene);
        if (SUCCEEDED(begin))
            device->EndScene();
        return drawn;
    }

    bool CPostEffects::RenderTrails(IDirect3DDevice9* device, unsigned timeMs, int area, bool cutscene)
    {
        // SA has already applied its own colour filter. Blend a single previous frame over it.
        if (!device)
            return false;
        CRenderState saved(device);
        D3DSURFACE_DESC desc{};
        if (!saved.Capture() || FAILED(saved.m_Target->GetDesc(&desc)))
            return false;
        if (device != m_pDevice || m_nWidth != desc.Width || m_nHeight != desc.Height || m_ColourCopy.m_Texture ||
            !m_aShaders[unsigned(ePass::Copy)])
        {
            Close();
            m_nWidth = desc.Width;
            m_nHeight = desc.Height;
            if (!m_Scene.Create(device, m_nWidth, m_nHeight) ||
                FAILED(device->CreatePixelShader(shaders::Copy, &m_aShaders[unsigned(ePass::Copy)])))
                return false;
            m_pDevice = device;
        }
        if (m_bHistory && area == m_nLastArea && cutscene == m_bCutscene && timeMs - m_nLastTime < 180)
        {
            if (!SetStates(device) || FAILED(device->SetRenderState(D3DRS_COLORWRITEENABLE, 7)) ||
                FAILED(device->SetRenderState(D3DRS_BLENDFACTOR, 0x20202020)) ||
                FAILED(device->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_BLENDFACTOR)) ||
                FAILED(device->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_INVBLENDFACTOR)) ||
                FAILED(device->SetRenderState(D3DRS_BLENDOP, D3DBLENDOP_ADD)) ||
                FAILED(device->SetRenderState(D3DRS_ALPHABLENDENABLE, TRUE)) ||
                !Draw(saved.m_Target.Get(), ePass::Copy, m_Scene) || FAILED(device->SetTexture(0, nullptr)))
                return false;
        }
        m_bHistory = SUCCEEDED(
            device->StretchRect(saved.m_Target.Get(), nullptr, m_Scene.m_Surface.Get(), nullptr, D3DTEXF_NONE));
        m_nLastTime = timeMs;
        m_nLastArea = area;
        m_bCutscene = cutscene;
        return m_bHistory;
    }

    bool CPostEffects::Render(IDirect3DDevice9* device, const CTimeCycle::Row& colours, unsigned timeMs, int area,
                              bool cutscene, eStory story, const tGraphicsOptions& graphics)
    {
        const bool history = graphics.UsesFrameHistory(story);
        const bool continuous = history && m_bHistory && area == m_nLastArea && cutscene == m_bCutscene &&
                                timeMs - m_nLastTime < 180;
        ClearHistory();
        if (!device)
            return false;
        CRenderState saved(device);
        D3DSURFACE_DESC desc{};
        if (!saved.Capture() || FAILED(saved.m_Target->GetDesc(&desc)) || !Open(device, desc))
        {
            Close();
            return false;
        }
        if (!SetStates(device) ||
            FAILED(device->StretchRect(saved.m_Target.Get(), nullptr, m_Scene.m_Surface.Get(), nullptr,
                                       D3DTEXF_NONE)) ||
            (graphics.m_bTrails && !Radiosity(int(colours[35]), int(colours[36]))) ||
            !BlurOverlay(saved.m_Target.Get(), colours, story, graphics, continuous && m_nFrames))
            return false;
        m_nCurrent = 1 - m_nCurrent;
        ++m_nFrames;
        m_bHistory = history;
        m_nLastTime = timeMs;
        m_nLastArea = area;
        m_bCutscene = cutscene;
        return true;
    }
} // namespace stories
