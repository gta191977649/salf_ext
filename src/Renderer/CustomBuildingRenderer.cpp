#include "Renderer/CustomBuildingRenderer.h"
#include "Shader/BuildingShaders.h"
#include "Streaming/ModelBindings.h"

namespace stories
{
    bool CCustomBuildingRenderer::Render(IDirect3DDevice9* device, const tMesh& mesh, const CTimeCycle::Row& time,
                                         eVisualStyle pipe, const tBuildingSampler* sampler, bool trails, float daylight)
    {
        if (pipe == eVisualStyle::SaPC)
            return false;
        tTransform transform{};
        tPixel pixel{};
        if (!Open(device, shaders::BuildingVS, shaders::BuildingPS) || !Prepare(mesh, transform, pixel))
            return false;

        // SLUS-21423 0x200EA8 -> 0x23E388 / 0x23E428 and SLUS-21590
        // 0x23EE10 use byte truncation, 255/248 correction and half scene ambient.
        // LCS 0x184280 -> 0x1841D8 selects Amb instead of AmbBL with Trails off.
        const bool psp = pipe == eVisualStyle::LcsPSP || pipe == eVisualStyle::VcsPSP;
        const int ambient = pipe == eVisualStyle::LcsPS2 && !trails ? 0 : 6;
        tVector constants[3]{};
        for (unsigned i = 0; i < 4; ++i)
            constants[0][i] = mesh.colour[i];
        for (unsigned i = 0; i < 3; ++i)
        {
            if (psp)
            {
                // Leeds handheld path uses the full emissive coefficient.
                constants[1][i] = time[i] / 255.f;
                constants[2][i] = time[6 + i];
                continue;
            }
            constants[1][i] = std::floor(std::clamp(time[i], 0.f, 255.f)) * (1.f / 255.f) * (255.f / 248.f);
            constants[2][i] = std::floor(std::clamp(time[ambient + i], 0.f, 255.f)) * .5f;
        }
        constants[1][3] = psp ? 1.f : 0.f;
        // The GS texture product divides by 128. Half the PC fill gives
        // the same contribution after texture modulation.
        constants[2][3] = pipe == eVisualStyle::LcsPS2 ? 16.f * std::clamp(daylight, 0.f, 1.f) : 0.f;
        if (!sampler || pipe != eVisualStyle::LcsPS2 || !mesh.textured || transform.projection._11 <= 0.f)
            return Draw(mesh, transform, constants, std::size(constants), pixel, pipe);

        // SLUS-21423 0x1003E8, 0x2B5968 and 0x29EE08. The GS adds a signed
        // 4-fractional-bit K to log2(1/Q). The camera scale uses a 640-wide target.
        const float scale = 1.f / (640.f * transform.projection._11);
        pixel.flags[1] = 1.f;
        pixel.flags[2] = (sampler->k + std::trunc(std::log2(scale) * 16.f)) / 16.f;
        pixel.flags[3] = float(sampler->maximum);

        CBuildingFilter filter(device, *sampler);
        return filter.Ready() && Draw(mesh, transform, constants, std::size(constants), pixel, pipe);
    }

    CBuildingFilter::CBuildingFilter(IDirect3DDevice9* device, const tBuildingSampler& sampler) : m_pDevice(device)
    {
        // SLUS-21423 0x1003E8 sets TEX1 MMAG=1 and MMIN=5. D3D9
        // additionally needs mip filtering disabled on a single-level raster.
        const tState states[] = {
            {D3DSAMP_ADDRESSU, sampler.clamp & 1 ? D3DTADDRESS_CLAMP : D3DTADDRESS_WRAP},
            {D3DSAMP_ADDRESSV, sampler.clamp & 2 ? D3DTADDRESS_CLAMP : D3DTADDRESS_WRAP},
            {D3DSAMP_MINFILTER, D3DTEXF_LINEAR},
            {D3DSAMP_MAGFILTER, D3DTEXF_LINEAR},
            {D3DSAMP_MIPFILTER, sampler.maximum ? D3DTEXF_LINEAR : D3DTEXF_NONE},
            {D3DSAMP_MAXANISOTROPY, 1},
            {D3DSAMP_MIPMAPLODBIAS, 0},
        };
        static_assert(std::size(states) == std::tuple_size_v<decltype(m_Saved)>);
        for (const auto& [type, value] : states)
        {
            DWORD old;
            if (FAILED(device->GetSamplerState(0, type, &old)) ||
                (old != value && FAILED(device->SetSamplerState(0, type, value))))
            {
                Restore();
                return;
            }
            if (old != value)
                m_Saved[m_nChanged++] = {type, old};
        }
        m_bReady = true;
    }

    CBuildingFilter::~CBuildingFilter()
    {
        Restore();
    }

    void CBuildingFilter::Restore()
    {
        while (m_nChanged)
        {
            const auto& state = m_Saved[--m_nChanged];
            m_pDevice->SetSamplerState(0, state.type, state.value);
        }
    }
} // namespace stories
