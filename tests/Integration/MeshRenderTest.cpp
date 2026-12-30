#include "Renderer/CarFXRenderer.h"
#include "Renderer/CustomBuildingRenderer.h"
#include "Streaming/ModelBindings.h"
#include <iostream>

namespace
{
    using Microsoft::WRL::ComPtr;
    struct tVertex
    {
        float x, y, z;
        float nx, ny, nz;
        DWORD colour;
        float u, v;
    };

    void Require(bool ok, const char* operation)
    {
        if (!ok)
            throw std::runtime_error(operation);
    }
} // namespace

void TestMeshRender(IDirect3DDevice9* device)
{
    using namespace stories;
    ComPtr<IDirect3DStateBlock9> saved;
    ComPtr<IDirect3DSurface9> target, pixels;
    D3DSURFACE_DESC desc{};
    Require(SUCCEEDED(device->CreateStateBlock(D3DSBT_ALL, &saved)) &&
                SUCCEEDED(device->GetRenderTarget(0, &target)) && SUCCEEDED(target->GetDesc(&desc)) &&
                SUCCEEDED(device->CreateOffscreenPlainSurface(desc.Width, desc.Height, desc.Format,
                                                              D3DPOOL_SYSTEMMEM, &pixels, nullptr)),
            "mesh readback surface");

    ComPtr<IDirect3DTexture9> base;
    D3DLOCKED_RECT lock{};
    Require(SUCCEEDED(device->CreateTexture(1, 1, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, &base, nullptr)) &&
                SUCCEEDED(base->LockRect(0, &lock, nullptr, 0)),
            "mesh texture");
    *static_cast<DWORD*>(lock.pBits) = 0xff8040c0;
    base->UnlockRect(0);

    ComPtr<IDirect3DVertexBuffer9> buffer;
    ComPtr<IDirect3DIndexBuffer9> indices;
    constexpr DWORD format = D3DFVF_XYZ | D3DFVF_NORMAL | D3DFVF_DIFFUSE | D3DFVF_TEX1;
    constexpr WORD triangle[] = {0, 1, 2};
    void* data;
    Require(
        SUCCEEDED(device->CreateVertexBuffer(3 * sizeof(tVertex), 0, format, D3DPOOL_MANAGED, &buffer, nullptr)) &&
            SUCCEEDED(device->CreateIndexBuffer(sizeof(triangle), 0, D3DFMT_INDEX16, D3DPOOL_MANAGED, &indices,
                                                nullptr)) &&
            SUCCEEDED(indices->Lock(0, 0, &data, 0)),
        "mesh buffers");
    std::memcpy(data, triangle, sizeof(triangle));
    indices->Unlock();
    const float sentinel[] = {1.f, 2.f, 3.f, 4.f};
    Require(SUCCEEDED(device->SetFVF(format)) &&
                SUCCEEDED(device->SetStreamSource(0, buffer.Get(), 0, sizeof(tVertex))) &&
                SUCCEEDED(device->SetIndices(indices.Get())) && SUCCEEDED(device->SetTexture(0, base.Get())) &&
                SUCCEEDED(device->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE)) &&
                SUCCEEDED(device->SetRenderState(D3DRS_ZENABLE, FALSE)) &&
                SUCCEEDED(device->SetRenderState(D3DRS_FOGENABLE, TRUE)) &&
                SUCCEEDED(device->SetRenderState(D3DRS_FOGSTART, std::bit_cast<DWORD>(2.f))) &&
                SUCCEEDED(device->SetRenderState(D3DRS_FOGEND, std::bit_cast<DWORD>(3.f))) &&
                SUCCEEDED(device->SetSamplerState(1, D3DSAMP_ADDRESSU, D3DTADDRESS_CLAMP)) &&
                SUCCEEDED(device->SetTexture(1, base.Get())) &&
                SUCCEEDED(device->SetVertexShaderConstantF(14, sentinel, 1)) &&
                SUCCEEDED(device->SetPixelShaderConstantF(1, sentinel, 1)),
            "mesh setup");

    CCustomBuildingRenderer building;
    CCarFXRenderer car;
    CTimeCycle::Row row{};
    CPipelineCommon::tMesh mesh{D3DPT_TRIANGLELIST, true, true, 0, 3, 0, 1, {255, 255, 255, 255}};
    auto readPixel = [&]()
    {
        Require(SUCCEEDED(device->GetRenderTargetData(target.Get(), pixels.Get())) &&
                    SUCCEEDED(pixels->LockRect(&lock, nullptr, D3DLOCK_READONLY)),
                "mesh readback");
        const DWORD rgb =
            static_cast<const DWORD*>(lock.pBits)[desc.Height / 2 * (lock.Pitch / 4) + desc.Width / 2] & 0xffffff;
        pixels->UnlockRect();
        return rgb;
    };
    auto upload = [&](DWORD colour, float z)
    {
        const tVertex vertices[] = {{-1, -1, z, 0, 0, 1, colour, 0, 0},
                                    {0, 1, z, 0, 0, 1, colour, 0, 0},
                                    {1, -1, z, 0, 0, 1, colour, 0, 0}};
        Require(SUCCEEDED(buffer->Lock(0, 0, &data, 0)), "vertex lock");
        std::memcpy(data, vertices, sizeof(vertices));
        buffer->Unlock();
    };
    auto draw = [&](auto& renderer, DWORD colour, DWORD expected, auto... pipe)
    {
        upload(colour, .5f);
        Require(SUCCEEDED(device->ColorFill(target.Get(), nullptr, 0)) && SUCCEEDED(device->BeginScene()),
                "mesh start");
        const bool ok = renderer.Render(device, mesh, row, pipe...);
        Require(SUCCEEDED(device->EndScene()) && ok, "mesh draw");
        DWORD fog, address;
        float vs[4], ps[4];
        ComPtr<IDirect3DBaseTexture9> current;
        ComPtr<IDirect3DVertexShader9> vertex;
        ComPtr<IDirect3DPixelShader9> pixel;
        Require(SUCCEEDED(device->GetTexture(1, &current)) && current.Get() == base.Get() &&
                    SUCCEEDED(device->GetSamplerState(1, D3DSAMP_ADDRESSU, &address)) &&
                    address == D3DTADDRESS_CLAMP && SUCCEEDED(device->GetVertexShader(&vertex)) && !vertex &&
                    SUCCEEDED(device->GetPixelShader(&pixel)) && !pixel &&
                    SUCCEEDED(device->GetRenderState(D3DRS_FOGENABLE, &fog)) && fog &&
                    SUCCEEDED(device->GetVertexShaderConstantF(14, vs, 1)) &&
                    !std::memcmp(vs, sentinel, sizeof(vs)) &&
                    SUCCEEDED(device->GetPixelShaderConstantF(1, ps, 1)) && !std::memcmp(ps, sentinel, sizeof(ps)),
                "mesh state restoration");
        const DWORD rgb = readPixel();
        if (rgb != expected)
            std::cerr << "mesh rgb " << std::hex << rgb << " expected " << expected << std::dec << '\n';
        Require(rgb == expected, "mesh pixel");
    };

    // RGB555 (31, 0, 15) gives (120, 10, 75) before texture modulation.
    row[0] = 100.5f;
    row[1] = 64;
    row[2] = 145;
    row[6] = 40;
    row[7] = 20;
    row[8] = 10;
    draw(building, 0xffff007b, 0x780570);
    draw(building, 0xffff007b, 0x780570, eVisualStyle::LcsPS2);
    // A constant UV would always select the red base level with D3D derivatives.
    // Force a distant GS sample and clamp it to the green authored level.
    ComPtr<IDirect3DTexture9> mips;
    Require(SUCCEEDED(device->CreateTexture(4, 4, 3, 0, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, &mips, nullptr)),
            "sector mips");
    constexpr DWORD levels[] = {0xff800000, 0xff008000, 0xff000080};
    for (unsigned i = 0; i < 3; ++i)
    {
        Require(SUCCEEDED(mips->LockRect(i, &lock, nullptr, 0)), "mip lock");
        for (unsigned y = 0; y < (4u >> i); ++y)
            std::fill_n(static_cast<DWORD*>(lock.pBits) + y * lock.Pitch / 4, 4u >> i, levels[i]);
        mips->UnlockRect(i);
    }
    Require(SUCCEEDED(device->SetTexture(0, mips.Get())) &&
                SUCCEEDED(device->SetSamplerState(0, D3DSAMP_ADDRESSU, D3DTADDRESS_WRAP)) &&
                SUCCEEDED(device->SetSamplerState(0, D3DSAMP_MIPFILTER, D3DTEXF_NONE)), "sector sampler");
    tBuildingSampler sampler{216, 1, 1};
    const auto state = [device](D3DSAMPLERSTATETYPE type)
    {
        DWORD value{};
        Require(SUCCEEDED(device->GetSamplerState(0, type, &value)), "read building filter");
        return value;
    };
    const auto oldMin = state(D3DSAMP_MINFILTER), oldMag = state(D3DSAMP_MAGFILTER);
    const auto oldV = state(D3DSAMP_ADDRESSV), oldAniso = state(D3DSAMP_MAXANISOTROPY);
    const auto oldBias = state(D3DSAMP_MIPMAPLODBIAS);
    {
        CBuildingFilter filter(device, sampler);
        Require(filter.Ready() && state(D3DSAMP_ADDRESSU) == D3DTADDRESS_CLAMP &&
                    state(D3DSAMP_ADDRESSV) == D3DTADDRESS_WRAP && state(D3DSAMP_MINFILTER) == D3DTEXF_LINEAR &&
                    state(D3DSAMP_MAGFILTER) == D3DTEXF_LINEAR && state(D3DSAMP_MIPFILTER) == D3DTEXF_LINEAR &&
                    state(D3DSAMP_MAXANISOTROPY) == 1 && !state(D3DSAMP_MIPMAPLODBIAS),
                "LCS map filter on the native draw");
        CBuildingFilter single(device, tBuildingSampler{64, 0, 2});
        Require(single.Ready() && state(D3DSAMP_ADDRESSV) == D3DTADDRESS_CLAMP &&
                    state(D3DSAMP_MIPFILTER) == D3DTEXF_NONE, "single-level sector filter");
    }
    Require(state(D3DSAMP_MINFILTER) == oldMin && state(D3DSAMP_MAGFILTER) == oldMag &&
                state(D3DSAMP_ADDRESSV) == oldV && state(D3DSAMP_MAXANISOTROPY) == oldAniso &&
                state(D3DSAMP_MIPMAPLODBIAS) == oldBias, "native sampler restored");
    draw(building, 0xffff007b, 0x000a00, eVisualStyle::LcsPS2, &sampler);
    sampler.k = 64;
    draw(building, 0xffff007b, 0x780000, eVisualStyle::LcsPS2, &sampler);
    DWORD address{}, mip{};
    Require(SUCCEEDED(device->GetSamplerState(0, D3DSAMP_ADDRESSU, &address)) && address == D3DTADDRESS_WRAP &&
                SUCCEEDED(device->GetSamplerState(0, D3DSAMP_MIPFILTER, &mip)) && mip == D3DTEXF_NONE &&
                SUCCEEDED(device->SetTexture(0, base.Get())), "sector sampler restoration");
    draw(building, 0xffff007b, 0x8d0a78, eVisualStyle::LcsPSP);
    draw(building, 0xffff007b, 0x8d0a78, eVisualStyle::VcsPSP);
    Require(!building.Render(device, mesh, row, eVisualStyle::SaPC) &&
                !car.Render(device, mesh, row, CGraphicsSettings::Preset(eVisualStyle::SaPC)),
            "SA draws stay on the host");
    mesh.textured = false;
    draw(building, 0xff113355, 0x113355);
    mesh.textured = true;
    row[9] = row[10] = row[11] = 100;
    draw(car, 0xffffffff, 0x502878);
    Require(SUCCEEDED(device->ColorFill(target.Get(), nullptr, 0xffd0a8f8)) && car.Capture(device),
            "MatFX snapshot");
    mesh.reflection = 1.f;
    draw(car, 0xffffffff, 0x8f67b7);
    draw(car, 0xffffffff, 0xb67bf2, CGraphicsSettings::Preset(eVisualStyle::LcsPS2));
    // The foreground must blend once. A more distant wall detects which pixels wrote depth.
    mesh.reflection = 0.f;
    row[0] = 255;
    row[6] = 0;
    auto testCoverage = [&](const tGraphicsOptions& graphics, bool vehicle, bool dual, DWORD alpha,
                            DWORD reference, bool write, bool test, bool fading, u8 material = 255)
    {
        const DWORD src = fading ? D3DBLEND_ONE : D3DBLEND_SRCALPHA;
        Require(SUCCEEDED(base->LockRect(0, &lock, nullptr, 0)), "alpha texture lock");
        *static_cast<DWORD*>(lock.pBits) = ((fading ? 255 : alpha) << 24) | 0x800000;
        base->UnlockRect(0);
        mesh.textured = true;
        mesh.colour[3] = fading ? u8(alpha) : material;
        const DWORD finalAlpha = (alpha * material + 127) / 255;
        upload(0xffff0001, .25f);
        Require(SUCCEEDED(device->SetRenderState(D3DRS_ZENABLE, TRUE)) &&
                    SUCCEEDED(device->SetRenderState(D3DRS_ZWRITEENABLE, write)) &&
                    SUCCEEDED(device->SetRenderState(D3DRS_ALPHABLENDENABLE, TRUE)) &&
                    SUCCEEDED(device->SetRenderState(D3DRS_SRCBLEND, src)) &&
                    SUCCEEDED(device->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_INVSRCALPHA)) &&
                    SUCCEEDED(device->SetRenderState(D3DRS_ALPHATESTENABLE, test)) &&
                    SUCCEEDED(device->SetRenderState(D3DRS_ALPHAFUNC, D3DCMP_GREATER)) &&
                    SUCCEEDED(device->SetRenderState(D3DRS_ALPHAREF, reference)) &&
                    SUCCEEDED(device->Clear(0, nullptr, D3DCLEAR_TARGET | D3DCLEAR_ZBUFFER, 0, 1.f, 0)),
                "alpha state setup");
        Require(SUCCEEDED(device->BeginScene()), "alpha pass start");
        const bool drawn = vehicle ? car.Render(device, mesh, row, graphics)
                                   : building.Render(device, mesh, row, graphics.m_Buildings);
        Require(SUCCEEDED(device->EndScene()) && drawn, "alpha pass");
        auto unchanged = [&](D3DRENDERSTATETYPE state, DWORD expected)
        {
            DWORD value{};
            return SUCCEEDED(device->GetRenderState(state, &value)) && value == expected;
        };
        Require(unchanged(D3DRS_ALPHATESTENABLE, test) && unchanged(D3DRS_ALPHAFUNC, D3DCMP_GREATER) &&
                    unchanged(D3DRS_ALPHAREF, reference) && unchanged(D3DRS_ZWRITEENABLE, write) &&
                    unchanged(D3DRS_SRCBLEND, src) && unchanged(D3DRS_DESTBLEND, D3DBLEND_INVSRCALPHA) &&
                    unchanged(D3DRS_ALPHABLENDENABLE, TRUE),
                "alpha state restoration");
        const bool visible = dual || !test || finalAlpha > reference;
        // The vehicle receives 100 ambient, scaled to 80 by the rigid lighting shader.
        const DWORD red = vehicle ? (80 * finalAlpha + 127) / 255 : finalAlpha;
        const DWORD expected = visible ? red << 16 : 0;
        Require(readPixel() == expected, "opacity applied once");
        mesh.textured = false;
        mesh.colour[3] = 255;
        upload(0xff112233, .75f);
        Require(SUCCEEDED(device->SetRenderState(D3DRS_ALPHABLENDENABLE, FALSE)) &&
                    SUCCEEDED(device->SetRenderState(D3DRS_ALPHATESTENABLE, FALSE)) &&
                    SUCCEEDED(device->BeginScene()) && building.Render(device, mesh, row) &&
                    SUCCEEDED(device->EndScene()),
                "wall behind alpha surface");
        const bool covered = write && (dual ? finalAlpha >= 128 : visible);
        Require(readPixel() == (covered ? expected : 0x112233), "alpha coverage depth");
    };
    for (auto style : {eVisualStyle::LcsPS2, eVisualStyle::VcsPS2})
    {
        auto options = CGraphicsSettings::Preset(style);
        for (bool vehicle : {false, true})
        {
            testCoverage(options, vehicle, true, 0, 0, true, false, false);
            testCoverage(options, vehicle, true, 1, 0, true, true, false);
            testCoverage(options, vehicle, true, 127, 140, true, true, false);
            testCoverage(options, vehicle, true, 128, 140, true, true, false);
            testCoverage(options, vehicle, true, 255, 100, true, true, false);
            // Texture and material are both above 128. Their product crosses the threshold.
            testCoverage(options, vehicle, true, 155, 0, true, true, false, 204);
            testCoverage(options, vehicle, true, 160, 140, true, true, false, 204);
            testCoverage(options, vehicle, true, 64, 0, true, true, true);
            testCoverage(options, vehicle, true, 96, 140, false, true, false);
            testCoverage(options, vehicle, true, 180, 0, false, true, false);
        }
        options.m_Vehicles = style == eVisualStyle::LcsPS2 ? eVehiclePipe::VCS : eVehiclePipe::LCS;
        options.m_Filter = eColourFilter::Off;
        options.m_bTrails = options.m_bBlur = false;
        testCoverage(options, true, true, 127, 0, true, true, false);
        testCoverage(options, true, true, 128, 140, true, true, true);
    }
    for (auto style : {eVisualStyle::LcsPSP, eVisualStyle::VcsPSP})
    {
        const auto options = CGraphicsSettings::Preset(style);
        for (bool vehicle : {false, true})
        {
            testCoverage(options, vehicle, false, 127, 0, true, true, false);
            testCoverage(options, vehicle, false, 128, 140, true, true, false);
        }
    }
    auto mixed = CGraphicsSettings::Preset(eVisualStyle::SaPC);
    mixed.m_Vehicles = eVehiclePipe::LCS;
    testCoverage(mixed, true, false, 128, 140, true, true, false);
    // An additive glow must still use the host's test and blend factors.
    mesh.textured = true;
    Require(SUCCEEDED(device->SetRenderState(D3DRS_ZENABLE, FALSE)) &&
                SUCCEEDED(device->SetRenderState(D3DRS_ALPHABLENDENABLE, TRUE)) &&
                SUCCEEDED(device->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_ONE)) &&
                SUCCEEDED(device->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_ONE)) &&
                SUCCEEDED(device->SetRenderState(D3DRS_ALPHATESTENABLE, TRUE)) &&
                SUCCEEDED(device->SetRenderState(D3DRS_ALPHAREF, 200)),
            "additive state setup");
    draw(building, 0xffff0001, 0);
    car.Close();
    building.Close();
    Require(SUCCEEDED(saved->Apply()), "mesh teardown");
    std::cout << "PASS LCS/VCS PS2 dual alpha, PSP native tests, vehicle pixels, reflection and state "
              << desc.Width << "x" << desc.Height << '\n';
}
