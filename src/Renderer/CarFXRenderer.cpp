#include "Renderer/CarFXRenderer.h"
#include "Shader/VehicleShaders.h"

namespace stories
{
    namespace
    {
        using tVector = std::array<float, 4>;

        // Slots 13..23 match VehicleVS. Keep the sun and the strongest three
        // extra directional colours, retaining earlier slots on equal peaks.
        struct tVehicleLight
        {
            tVector material, ambient;
            tVector direction[4], colour[4];
            tVector right;
        };
        static_assert(sizeof(tVehicleLight) == 11 * sizeof(tVector));
        static_assert(offsetof(tVehicleLight, direction) == 2 * sizeof(tVector));

        void GetLights(IDirect3DDevice9* device, tVehicleLight& output)
        {
            std::array<int, 4> peaks{};
            unsigned used = 0;
            for (unsigned i = 0; i < 8; ++i)
            {
                BOOL enabled = FALSE;
                D3DLIGHT9 light{};
                if (FAILED(device->GetLightEnable(i, &enabled)) || !enabled ||
                    FAILED(device->GetLight(i, &light)) || light.Type != D3DLIGHT_DIRECTIONAL)
                    continue;
                auto channel = [](float x) { return std::floor(std::clamp(x, 0.f, 1.f) * 255.f); };
                auto& c = light.Diffuse;
                tVector rgb{channel(c.r), channel(c.g), channel(c.b)};
                int peak = int(*std::max_element(rgb.begin(), rgb.end()));
                unsigned index = used ? 1u : 0u;
                while (index < used && peak <= peaks[index])
                    ++index;
                if (index == peaks.size())
                    continue;
                if (used < peaks.size())
                    ++used;
                for (unsigned j = used - 1; j > index; --j)
                {
                    peaks[j] = peaks[j - 1];
                    output.direction[j] = output.direction[j - 1];
                    output.colour[j] = output.colour[j - 1];
                }
                if (index)
                    for (float& value : rgb)
                        value = std::floor(value * .5f);
                const auto& d = light.Direction;
                peaks[index] = peak;
                output.direction[index] = {d.x, d.y, d.z};
                output.colour[index] = rgb;
            }
        }
    } // namespace

    float CCarFXRenderer::ReflectionAlpha(float coefficient)
    {
        if (!std::isfinite(coefficient))
            return 0.f;
        return float(int(std::clamp(.5f * coefficient, 0.f, 1.f) * 255.f) >> 1) / 128.f;
    }

    void CCarFXRenderer::Close()
    {
        m_Reflection.Reset();
        m_Resolve.Reset();
        CPipelineCommon::Close();
        m_bCaptured = false;
    }

    bool CCarFXRenderer::Open(IDirect3DDevice9* device)
    {
        if (device != m_pDevice)
            Close();
        return CPipelineCommon::Open(device, shaders::VehicleVS, shaders::VehiclePS);
    }

    bool CCarFXRenderer::Capture(IDirect3DDevice9* device)
    {
        m_bCaptured = false;
        if (!Open(device))
            return false;
        // The PS2 copies the whole scene before post-processing. Never include the HUD.
        constexpr unsigned size = 128;
        Microsoft::WRL::ComPtr<IDirect3DSurface9> scene, target;
        D3DSURFACE_DESC desc{};
        if (FAILED(device->GetRenderTarget(0, &scene)) || FAILED(scene->GetDesc(&desc)))
            return false;
        if (!m_Reflection && FAILED(device->CreateTexture(size, size, 1, D3DUSAGE_RENDERTARGET, D3DFMT_A8R8G8B8,
                                                          D3DPOOL_DEFAULT, &m_Reflection, nullptr)))
            return false;
        if (FAILED(m_Reflection->GetSurfaceLevel(0, &target)))
            return false;
        if (desc.MultiSampleType != D3DMULTISAMPLE_NONE)
        {
            D3DSURFACE_DESC previous{};
            if (m_Resolve && (FAILED(m_Resolve->GetDesc(&previous)) || previous.Width != desc.Width ||
                              previous.Height != desc.Height || previous.Format != desc.Format))
                m_Resolve.Reset();
            if (!m_Resolve &&
                FAILED(device->CreateRenderTarget(desc.Width, desc.Height, desc.Format, D3DMULTISAMPLE_NONE, 0,
                                                  FALSE, &m_Resolve, nullptr)))
                return false;
            if (FAILED(device->StretchRect(scene.Get(), nullptr, m_Resolve.Get(), nullptr, D3DTEXF_NONE)))
                return false;
            scene = m_Resolve;
        }
        m_bCaptured = SUCCEEDED(device->StretchRect(scene.Get(), nullptr, target.Get(), nullptr, D3DTEXF_NONE));
        return m_bCaptured;
    }

    bool CCarFXRenderer::Render(IDirect3DDevice9* device, const tMesh& mesh, const CTimeCycle::Row& time,
                                const tGraphicsOptions& graphics)
    {
        const auto pipe = graphics.m_Vehicles;
        if (pipe == eVehiclePipe::SaPC)
            return false;
        if (!Open(device))
            return false;
        tVehicleLight light{};
        tTransform transform{};
        tPixel pixel{};
        DWORD lighting{};
        if (FAILED(device->GetRenderState(D3DRS_LIGHTING, &lighting)) || !lighting ||
            !Prepare(mesh, transform, pixel))
            return false;
        // Level camera basis removes pitch and roll from the reflected horizon.
        const float x = transform.view._13, y = transform.view._23;
        const float length = std::hypot(x, y);
        light.right = length > .0001f ? tVector{y / length, -x / length} : tVector{1.f, 0.f};
        for (unsigned i = 0; i < 4; ++i)
            light.material[i] = mesh.colour[i];
        light.ambient = {time[9], time[10], time[11]};
        GetLights(device, light);
        const float weight = m_bCaptured ? ReflectionAlpha(mesh.reflection) : 0.f;
        pixel.flags[1] = weight;
        pixel.flags[2] = pipe == eVehiclePipe::LCS ? 1.f : 0.f;
        return Draw(mesh, transform, &light.material, 11, pixel, graphics.m_Buildings,
                    weight > 0.f ? m_Reflection.Get() : nullptr);
    }
} // namespace stories
