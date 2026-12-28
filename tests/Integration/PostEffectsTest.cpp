#include "Renderer/PostEffects.h"
#include "Renderer/Coronas.h"
#include "Renderer/Clouds.h"
#include <iostream>

void TestMeshRender(IDirect3DDevice9* device);

namespace
{
    using Microsoft::WRL::ComPtr;

    void Check(bool ok, const char* message)
    {
        if (!ok)
            throw std::runtime_error(message);
    }

    // A uniform input removes texture filtering from the reference calculation.
    // Each GS sprite still truncates before the next one reads its result.
    DWORD ReferencePixel(const vcs::CTimeCycle::Row& row, DWORD input = 0x406890)
    {
        DWORD colour = 0;
        for (int channel = 0; channel < 3; ++channel)
        {
            int base = (input >> (16 - 8 * channel)) & 255;
            const int threshold = ((int(row[35]) / 4) * 255 + 127) / 128;
            int light = std::max(0, base - threshold);
            for (int i = 0; i < 4; ++i)
                light = std::min(255, 7 * (light * 19 / 128));
            base = std::min(255, base + light * std::min(255, 4 * int(row[36])) / 128);
            const int copy = base * 127 / 128;
            const int weight = int(row[54] * .4f) / 2;
            for (int i = 0; i < 3; ++i)
                base += ((copy * 127 / 128 - base) * weight) >> 7;
            colour = (colour << 8) | std::min(255, base + copy * (int(row[47 + channel]) / 2) / 128);
        }
        return colour;
    }

    // Exercise the real D3D9 shader path on a hidden window without a game session.
    void Verify(IDirect3DDevice9* device, vcs::CPostEffects& post, unsigned width, unsigned height)
    {
        ComPtr<IDirect3DSurface9> target, depth, pixels;
        Check(SUCCEEDED(device->GetRenderTarget(0, &target)) &&
                  SUCCEEDED(device->GetDepthStencilSurface(&depth)) &&
                  SUCCEEDED(device->CreateOffscreenPlainSurface(width, height, D3DFMT_X8R8G8B8, D3DPOOL_SYSTEMMEM,
                                                                &pixels, nullptr)),
              "readback allocation");
        vcs::CTimeCycle::Row row{};
        bool trails = true, sanAndreas = false, grade = false;
        auto frame = [&](unsigned ms, DWORD colour, int area = 0, bool cutscene = false, bool split = false)
        {
            Check(SUCCEEDED(device->ColorFill(target.Get(), nullptr, colour)), "fill");
            RECT left{0, 0, LONG(width / 2), LONG(height)};
            if (split)
                Check(SUCCEEDED(device->ColorFill(target.Get(), &left, 0xffffffff)), "edge");
            const D3DVIEWPORT9 viewport{1, 2, width - 2, height - 4, 0, 1};
            Check(SUCCEEDED(device->SetViewport(&viewport)) &&
                      SUCCEEDED(device->SetRenderState(D3DRS_ALPHABLENDENABLE, TRUE)) &&
                      SUCCEEDED(device->BeginScene()),
                  "begin scene");
            bool rendered = sanAndreas ? post.RenderTrails(device, ms, area, cutscene)
                                       : post.Render(device, row, ms, area, cutscene, trails);
            if (grade)
                Check(post.GradeDisplay(device), "YPbPr pass");
            Check(SUCCEEDED(device->EndScene()) && rendered, "render");
            ComPtr<IDirect3DSurface9> current, z;
            D3DVIEWPORT9 view{};
            DWORD blend = 0;
            Check(SUCCEEDED(device->GetRenderTarget(0, &current)) && current.Get() == target.Get() &&
                      SUCCEEDED(device->GetDepthStencilSurface(&z)) && depth.Get() == z.Get() &&
                      SUCCEEDED(device->GetViewport(&view)) && !std::memcmp(&view, &viewport, sizeof(viewport)) &&
                      SUCCEEDED(device->GetRenderState(D3DRS_ALPHABLENDENABLE, &blend)) && blend,
                  "state restoration");
            Check(SUCCEEDED(device->GetRenderTargetData(target.Get(), pixels.Get())), "readback");
        };
        auto pixel = [&](unsigned x)
        {
            D3DLOCKED_RECT lock{};
            Check(SUCCEEDED(pixels->LockRect(&lock, nullptr, D3DLOCK_READONLY)), "lock");
            auto* data = static_cast<const DWORD*>(lock.pBits);
            auto value = data[height / 2 * (lock.Pitch / 4) + x] & 0xffffff;
            pixels->UnlockRect();
            return value;
        };
        const unsigned mid = width / 2;
        frame(10, 0x808080);
        Check(pixel(mid) == 0x808080, "neutral");
        frame(40, 0);
        Check(pixel(mid) == 0x0f0f0f, "previous frame weight");
        frame(70, 0, 1);
        Check(!pixel(mid), "interior change");
        row[47] = 64;
        frame(100, 0x808080, 1, true);
        Check(pixel(mid) == 0x9f8080, "tint and cutscene boundary");
        row[47] = 0;
        row[35] = 128;
        row[36] = 32;
        frame(400, 0x808080);
        // Four rounds of seven truncated taps take (128 - 64) through 63, 63, 63, 63.
        Check(pixel(mid) == 0xbfbfbf, "radiosity");
        frame(700, 0x202020);
        Check(pixel(mid) == 0x202020, "below threshold");
        post.ClearHistory();
        frame(710, 0, 0, false, true);
        Check(pixel(mid + 1) > 0 && !pixel(mid + width / 16), "light spread at a bright edge");
        row[36] = 0;
        post.ClearHistory();
        frame(720, 0, 0, false, true);
        Check(!pixel(mid + 1), "zero intensity");
        row[54] = 80;
        row[55] = 8;
        post.ClearHistory();
        frame(730, 0, 0, false, true);
        Check(pixel(mid + width / 160) > 0 && !pixel(mid + width / 64), "PS2 displacement");
        trails = false;
        row[36] = 32;
        row[47] = 64;
        frame(740, 0x808080);
        Check(pixel(mid) == 0x9f8080, "Trails off preserves tint without radiosity or history");
        frame(750, 0, 0, false, true);
        Check(!pixel(mid + 1), "Trails off skips displacement");
        trails = true;
        frame(760, 0);
        Check(!pixel(mid / 2), "Trails on starts with clean history");
        sanAndreas = true;
        frame(770, 0x808080);
        Check(pixel(mid) == 0x808080, "SA native colour preserved");
        frame(780, 0);
        Check(pixel(mid) == 0x101010, "SA previous frame");
        frame(790, 0, 1);
        Check(!pixel(mid), "SA area boundary");
        sanAndreas = false;
        row = {};
        grade = true;
        trails = false;
        frame(800, 0x2060a0);
        Check(pixel(mid) == 0x2060a0, "full-range YPbPr independent of Trails");
        frame(805, 0xdb6d00);
        Check(pixel(mid) == 0xdb6d00, "EXTRASUNNY halo retains its original chroma");
        frame(810, 0x808080);
        Check(pixel(mid) == 0x808080, "YPbPr neutral grey");
        trails = true;
        frame(820, 0x2060a0);
        Check(pixel(mid) == 0x2060a0, "full-range YPbPr with Trails");
        grade = false;
        frame(830, 0);
        Check(pixel(mid) == 0x030b13, "YPbPr display output excluded from history");
        post.ClearHistory();
        vcs::CTimeCycle time;
        time.LoadTimeCycle("build/sandbox/update/gtavcs/data/timecyc.dat");
        const auto& dawn = time.m_aTable[4 * 24 + 6];
        row = dawn;
        for (DWORD input : {0x501b08u, 0x905232u, 0xdb6d00u, 0xffff00u, 0xfff0c8u})
        {
            for (bool display : {false, true})
            {
                grade = display;
                post.ClearHistory();
                frame(840, input);
                Check(pixel(mid) == ReferencePixel(row, input), "06:00 GS colour and full-range output");
            }
        }
        grade = false;
        post.ClearHistory();
        const auto sun = vcs::CCoronas::SunRadii(dawn, .2722f);
        Check(std::abs(sun.core - 184.4976f) < .001f && std::abs(sun.halo - 346.8f) < .001f && dawn[21] == 255 &&
                  dawn[22] == 255 && dawn[23] == 0 && dawn[24] == 219 && dawn[25] == 109 && dawn[26] == 0,
              "SkyGfx-VCS EXTRASUNNY 06:00 coronas");
        Check(vcs::CCoronas::SunRadii(dawn, -.2f).core == 0.f && vcs::CCoronas::SunRadii(dawn, 0.f).core > 0.f &&
                  vcs::CCoronas::SunRadii(dawn, 0.f).halo == 0.f,
              "sun horizon gates");
        Check(std::abs(vcs::CCoronas::SunScale(640.f, 70.f, 70.f, 150.f) - 3.2f) < .001f &&
                  std::abs(vcs::CCoronas::SunScale(1280.f, 70.f, 86.067f, 150.f) - 4.8f) < .001f,
              "PS2 sun projection at 4:3 and 16:9");
        using vcs::CClouds;
        Check(CClouds::SunLight(63.99f, 0, 0, 1).blocked && !CClouds::SunLight(64, 0, 0, 0).blocked &&
                  CClouds::SunLight(212, 0, 0, 0).red && !CClouds::SunLight(213, 0, 0, 0).red &&
                  CClouds::SunLight(479, 0, 0, 0).strength > 0 && CClouds::SunLight(480, 0, 0, 0).strength == 0,
              "PS2 cloud mask, highlight and tint boundaries");
        const auto sunrise = time.SunDirection(300.f), morning = time.SunDirection(540.f);
        const auto noon = time.SunDirection(720.f), sunset = time.SunDirection(1140.f);
        Check((sunrise - vcs::CVector{.6912f, .7156f, .1010f}).GetLength() < .0002f &&
                  (morning - vcs::CVector{.5650f, .6305f, .5322f}).GetLength() < .0002f &&
                  (noon - vcs::CVector{0, .5812f, .8137f}).GetLength() < .0002f &&
                  (sunset - vcs::CVector{-.6912f, .7156f, .1010f}).GetLength() < .0002f,
              "PS2 solar arc");
        time.m_State.old = time.m_State.next = 4;
        const auto surface = time.Sample(6, .25f);
        for (float blend : {0.f, .001f, .01f, .5f, 1.f})
        {
            row = time.Sample(6, .25f, blend);
            for (unsigned i = 0; i < row.size(); ++i)
            {
                const float sunny = std::lerp(time.m_aTable[6][i], time.m_aTable[7][i], .25f);
                Check(std::abs(row[i] - std::lerp(surface[i], sunny, blend)) < .001f, "waterline blend");
            }
            post.ClearHistory();
            frame(800, 0x406890);
            Check(pixel(mid) == ReferencePixel(row), "waterline filter");
            frame(810, 0);
            Check(pixel(mid) != 0, "waterline history");
        }
        unsigned ms = 1000;
        for (const auto& sample : time.m_aTable)
        {
            row = sample;
            ms += 200;
            frame(ms, 0x406890);
            Check(pixel(mid) == ReferencePixel(row), "timecycle RGB mismatch");
        }
        std::cout << "PASS post effects " << width << "x" << height << " frames=" << post.FramesRendered() << "\n";
    }
} // namespace

int main()
{
    try
    {
        HWND window = CreateWindowA("STATIC", "VCS post effects test", WS_POPUP, 0, 0, 640, 448, nullptr, nullptr,
                                    GetModuleHandleA(nullptr), nullptr);
        Check(window != nullptr, "hidden window");
        ComPtr<IDirect3D9> api;
        api.Attach(Direct3DCreate9(D3D_SDK_VERSION));
        Check(api.Get() != nullptr, "D3D9");
        D3DPRESENT_PARAMETERS params{};
        params.Windowed = TRUE;
        params.SwapEffect = D3DSWAPEFFECT_DISCARD;
        params.BackBufferWidth = 640;
        params.BackBufferHeight = 448;
        params.BackBufferFormat = D3DFMT_X8R8G8B8;
        params.EnableAutoDepthStencil = TRUE;
        params.AutoDepthStencilFormat = D3DFMT_D16;
        params.hDeviceWindow = window;
        ComPtr<IDirect3DDevice9> device;
        Check(SUCCEEDED(api->CreateDevice(0, D3DDEVTYPE_HAL, window, D3DCREATE_HARDWARE_VERTEXPROCESSING, &params,
                                          &device)),
              "create device");
        vcs::CPostEffects post;
        TestMeshRender(device.Get());
        Verify(device.Get(), post, 640, 448);
        post.Close();
        params.BackBufferWidth = 1280;
        params.BackBufferHeight = 720;
        Check(SUCCEEDED(device->Reset(&params)), "device reset");
        TestMeshRender(device.Get());
        Verify(device.Get(), post, 1280, 720);
        post.Close();
        device.Reset();
        DestroyWindow(window);
    }
    catch (const std::exception& e)
    {
        std::cerr << "Post effects test failed at " << e.what() << "\n";
        return 1;
    }
}
