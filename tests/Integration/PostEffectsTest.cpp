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

    void TestGraphics()
    {
        using namespace stories;
        CGraphicsSettings liberty(eStory::LCS), vice(eStory::VCS);
        Check(liberty.Style() == eVisualStyle::LcsPS2 && vice.Style() == eVisualStyle::VcsPS2 &&
                  liberty.Options().m_Buildings == eVisualStyle::LcsPS2 &&
                  liberty.Options().m_bTrails && liberty.Options().m_bBlur &&
                  vice.Options().m_Buildings == eVisualStyle::VcsPS2,
              "per-title PS2 defaults");
        auto mixed = liberty.Options();
        mixed.m_Buildings = eVisualStyle::VcsPSP;
        liberty.Cycle(eGraphicsRow::Buildings, 3);
        Check(liberty.Style() == eVisualStyle::Custom && liberty.Options() == mixed, "independent pipeline");
        liberty.Cycle(eGraphicsRow::Blur, -1);
        mixed.m_bBlur = false;
        liberty.Cycle(eGraphicsRow::Trails, 1);
        mixed.m_bTrails = false;
        liberty.Cycle(eGraphicsRow::Timecycle, 1);
        mixed.m_Timecycle = eTimecycleSource::VCS;
        Check(liberty.Options() == mixed, "individual options");
        auto fallback = mixed;
        fallback.m_Timecycle = eTimecycleSource::LCS;
        Check(liberty.Resolve(false) == fallback && liberty.Resolve(true) == mixed && liberty.Options() == mixed,
              "missing foreign table leaves requested pipeline and source intact");
        liberty.Select(eVisualStyle::SaPC);
        vice.Cycle(eGraphicsRow::Correction, 1);
        std::stringstream file;
        liberty.Write(file);
        vice.Write(file);
        CGraphicsSettings l(eStory::LCS), v(eStory::VCS);
        l.Read(file);
        file.clear();
        file.seekg(0);
        v.Read(file);
        Check(l.Style() == eVisualStyle::SaPC && l.Options() == CGraphicsSettings::Preset(eVisualStyle::SaPC) &&
                  v.Style() == eVisualStyle::Custom && v.Options() == vice.Options(),
              "separate active styles");
        l.Select(eVisualStyle::Custom);
        Check(l.Options() == mixed, "custom snapshot survives preset and restart");
        std::istringstream invalid("[VCS]\nVisualStyle = Custom\nBuildingPipe = Custom\nTimecycle = Bad\n");
        l.Read(invalid);
        Check(l.Style() == eVisualStyle::LcsPS2, "absent section defaults");
        invalid.clear();
        invalid.seekg(0);
        v.Read(invalid);
        Check(v.Options() == tGraphicsOptions{}, "invalid options retain title defaults");
        const auto path = "build/sandbox/update/gtalcs/data/timecyc.dat";
        if (fs::exists(path))
        {
            CTimeCycle a, b;
            a.LoadTimeCycle(path, eStory::LCS);
            b.LoadTimeCycle("build/sandbox/update/gtavcs/data/timecyc.dat");
            const auto& first = a.m_aTable.front();
            Check(first[33] == 859 && first[34] == 30 && first[37] == 1.5f && first[47] == 0 && first[49] == 206 &&
                      first[50] == 42 && first[53] == 80,
                  "52-column LCS table");
            Check(first[36] == 0 && first[54] == 64 && first[55] == .188f,
                  "LCS camera parameters without VCS radiosity");
            Check(std::any_of(a.m_aTable.begin(), a.m_aTable.end(), [](const auto& r) { return r[34] < 0; }),
                  "signed fog");
            Check(std::abs(a.Sample(5, .65f)[27] - 4.765f) < .001f &&
                      std::abs(a.Sample(18, 1.f / 3.f)[27] + 11.03333f) < .001f,
                  "LCS signed sun knots before interpolation");
            const auto low = CCoronas::SunRadii(a.Sample(18, 0.f), .14f, eStory::LCS, 0);
            Check(std::abs(low.core - 108.f) < .001f && std::abs(low.halo - 270.f) < .001f,
                  "LCS fixed sun radius bypasses sprite size");
            const auto morning = a.Sample(11, .09f);
            const auto sun = CCoronas::SunRadii(morning, .74f, eStory::LCS, 197);
            Check(std::abs(sun.halo - 231.57f) < .01f && std::abs(sun.core - 101.7519f) < .01f &&
                      std::abs(CTimeCycle::SunDirection(1080.f, eStory::LCS).z - .140028f) < .0001f,
                  "SLUS-21423 11:05 PINE registration and sunset orbit");
            b.m_State.next = 2;
            Check(b.Sample(0, 0, 0, &a, 1) == a.m_aTable[48] && b.m_State.next == 2,
                  "visual table and host weather");
            b.m_State.old = 2;
            auto local = b.Sample(19, 0);
            auto foreign = b.Sample(19, 0, 0, &a);
            Check(local[33] == 1150 && local[34] == 10 && foreign[33] == 650 && foreign[34] == -136,
                  "rain fog and far clip");
            b.m_State.old = b.m_State.next = 7;
            Check(b.Sample(19, 0, 0, &a) == b.Sample(19, 0), "title-specific weather stays local");
            b.Palette(1, false);
            Check(b.Sample(0, 0, 0, &a)[0] == b.m_aTable[145][0], "active game palette");
            std::cout << "PASS 192 LCS samples and cross-title lighting\n";
        }
        std::cout << "PASS per-game PS2 defaults, independent settings and Custom reload\n";
    }

    // A uniform input removes texture filtering from the reference calculation.
    // Each GS sprite still truncates before the next one reads its result.
    DWORD ReferencePixel(const stories::CTimeCycle::Row& row, DWORD input = 0x406890)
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
    DWORD ReferenceDisplay(DWORD colour)
    {
        const double r = colour >> 16, g = (colour >> 8) & 255, b = colour & 255;
        const double y = (.299 * r + .587 * g + .114 * b) * 219 / 255 + 16;
        const double cb = (-.168736 * r - .331264 * g + .5 * b) * 1.23;
        const double cr = (.5 * r - .418688 * g - .081312 * b) * 1.23;
        auto channel = [](double v) { return DWORD(std::round(std::clamp(v, 0., 255.))); };
        return (channel(y + 1.402 * cr) << 16) | (channel(y - .344136 * cb - .714136 * cr) << 8) |
               channel(y + 1.772 * cb);
    }

    void Verify(IDirect3DDevice9* device, stories::CPostEffects& post, unsigned width, unsigned height)
    {
        ComPtr<IDirect3DSurface9> target, depth, pixels;
        Check(SUCCEEDED(device->GetRenderTarget(0, &target)) &&
                  SUCCEEDED(device->GetDepthStencilSurface(&depth)) &&
                  SUCCEEDED(device->CreateOffscreenPlainSurface(width, height, D3DFMT_X8R8G8B8, D3DPOOL_SYSTEMMEM,
                                                                &pixels, nullptr)),
              "readback allocation");
        stories::CTimeCycle::Row row{};
        stories::tGraphicsOptions graphics;
        bool sanAndreas = false, grade = false;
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
                                       : post.Render(device, row, ms, area, cutscene, graphics);
            if (grade)
                Check(post.GradeDisplay(device), "YCbCr correction pass");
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
        auto security = [&](unsigned ms)
        {
            Check(SUCCEEDED(device->ColorFill(target.Get(), nullptr, 0x404040)) &&
                      SUCCEEDED(device->SetRenderState(D3DRS_ALPHABLENDENABLE, FALSE)) &&
                      SUCCEEDED(device->BeginScene()) && post.DrawSecurityCamera(device, ms) &&
                      SUCCEEDED(device->EndScene()),
                  "security camera render");
            DWORD blend{};
            Check(SUCCEEDED(device->GetRenderState(D3DRS_ALPHABLENDENABLE, &blend)) && !blend &&
                      SUCCEEDED(device->GetRenderTargetData(target.Get(), pixels.Get())),
                  "camera state restore");
            return pixel(mid);
        };
        const auto initial = security(0);
        const auto sweep = security(1024);
        const auto wrapped = security(2048);
        Check(((sweep >> 8) & 255) > (sweep & 255) && ((wrapped >> 8) & 255) == (wrapped & 255) &&
                  security(0) == initial,
              "security camera green sweep and field timing");
        Check(SUCCEEDED(device->ColorFill(target.Get(), nullptr, 0xffffff)) && post.GradeDisplay(device) &&
                  SUCCEEDED(device->GetRenderTargetData(target.Get(), pixels.Get())) && pixel(mid) == 0xebebeb,
              "standalone display correction without the world pipeline");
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
        graphics.m_bTrails = false;
        graphics.m_bBlur = false;
        row[36] = 32;
        row[47] = 64;
        frame(740, 0x808080);
        Check(pixel(mid) == 0x9f8080, "both switches off preserve tint");
        frame(750, 0, 0, false, true);
        Check(!pixel(mid + 1), "Blur off skips displacement");
        graphics.m_bBlur = true;
        frame(751, 0);
        Check(!pixel(mid / 2), "Blur on starts with clean history");
        frame(752, 0, 0, false, true);
        Check(pixel(mid + width / 160) > 0, "Blur without Trails displaces");
        frame(753, 0);
        Check(pixel(mid / 2) > 0, "Blur without Trails carries frame history");
        frame(753, 0x808080);
        graphics.m_bTrails = true;
        frame(754, 0);
        Check(pixel(mid) > 0, "glow change alone preserves Blur history");
        graphics.m_bBlur = false;
        graphics.m_bTrails = true;
        graphics.m_Filter = stories::eColourFilter::Off;
        frame(754, 0x808080);
        Check(pixel(mid) == 0xbfbfbf, "Trails alone adds glow");
        frame(755, 0);
        Check(!pixel(mid), "Trails without Blur has no history");
        graphics.m_bTrails = false;
        frame(756, 0x808080);
        Check(pixel(mid) == 0x808080, "filter off");
        graphics.m_Filter = stories::eColourFilter::LeedsPSP;
        frame(757, 0x808080);
        Check(pixel(mid) == 0x608080, "PSP subtractive filter");
        graphics.m_Filter = stories::eColourFilter::SaPC;
        frame(758, 0x808080);
        Check(pixel(mid) == 0x808080, "SA native filter must not be applied a second time");
        graphics = {};
        graphics.m_Timecycle = stories::eTimecycleSource::LCS;
        graphics.m_bBlur = graphics.m_bTrails = false;
        frame(759, 0x808080);
        Check(pixel(mid) == 0x9f8080, "LCS additive camera tint independent of Blur");
        graphics = stories::CGraphicsSettings::Preset(stories::eVisualStyle::LcsPS2);
        row[36] = 0;
        row[54] = 64;
        row[55] = .188f;
        post.ClearHistory();
        frame(759, 0x808080);
        const auto liberty = pixel(mid);
        Check((liberty & 255) >= 124 && (liberty & 255) <= 128 && (liberty >> 16) > 150,
              "LCS camera displaces and tints once");
        frame(760, 0);
        Check((pixel(mid) & 255) == 13, "LCS camera alpha floor");
        graphics.m_bBlur = false;
        frame(760, 0);
        Check(!pixel(mid), "LCS Trails retains no history with Blur off");
        row[47] = 149;
        row[48] = 49;
        graphics.m_Filter = stories::eColourFilter::LeedsPSP;
        frame(760, 0xff7700);
        Check(pixel(mid) == 0xef7400, "LCS sunset keeps a warm core using the PSP filter");
        row[47] = 64;
        row[48] = 0;
        graphics = {};
        frame(760, 0);
        Check(!pixel(mid / 2), "no stale history after switching");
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
        graphics.m_bTrails = graphics.m_bBlur = false;
        frame(795, 0);
        Check(pixel(mid) == 0x101010, "YCbCr black pedestal");
        frame(800, 0x2060a0);
        Check(pixel(mid) == 0x1867b6, "YCbCr independent of Trails");
        frame(805, 0xdb6d00);
        Check(pixel(mid) == 0xed6600, "YCbCr golden halo and final RGB clipping");
        frame(810, 0x808080);
        Check(pixel(mid) == 0x7e7e7e, "YCbCr neutral grey");
        graphics.m_bTrails = graphics.m_bBlur = true;
        frame(820, 0x2060a0);
        Check(pixel(mid) == 0x1867b6, "YCbCr with Trails");
        grade = false;
        frame(830, 0);
        Check(pixel(mid) == 0x030b13, "YCbCr display output excluded from history");
        post.ClearHistory();
        stories::CTimeCycle time;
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
                const DWORD world = ReferencePixel(row, input);
                Check(pixel(mid) == (display ? ReferenceDisplay(world) : world), "06:00 GS and display colour");
            }
        }
        grade = false;
        post.ClearHistory();
        const auto sun = stories::CCoronas::SunRadii(dawn, .2722f);
        Check(std::abs(sun.core - 184.4976f) < .001f && std::abs(sun.halo - 346.8f) < .001f && dawn[21] == 255 &&
                  dawn[22] == 255 && dawn[23] == 0 && dawn[24] == 219 && dawn[25] == 109 && dawn[26] == 0,
              "SkyGfx-VCS EXTRASUNNY 06:00 coronas");
        Check(stories::CCoronas::SunRadii(dawn, -.2f).core == 0.f &&
                  stories::CCoronas::SunRadii(dawn, 0.f).core > 0.f &&
                  stories::CCoronas::SunRadii(dawn, 0.f).halo == 0.f,
              "sun horizon gates");
        Check(std::abs(stories::CCoronas::SunScale(640.f, 70.f, 70.f, 150.f) - 3.2f) < .001f &&
                  std::abs(stories::CCoronas::SunScale(1280.f, 70.f, 86.067f, 150.f) - 4.8f) < .001f,
              "PS2 sun projection at 4:3 and 16:9");
        using stories::CClouds;
        Check(CClouds::SunLight(63.99f, 0, 0, 1).blocked && !CClouds::SunLight(64, 0, 0, 0).blocked &&
                  CClouds::SunLight(212, 0, 0, 0).red && !CClouds::SunLight(213, 0, 0, 0).red &&
                  CClouds::SunLight(479, 0, 0, 0).strength > 0 && CClouds::SunLight(480, 0, 0, 0).strength == 0,
              "PS2 cloud mask, highlight and tint boundaries");
        const auto sunrise = time.SunDirection(300.f), morning = time.SunDirection(540.f);
        const auto noon = time.SunDirection(720.f), sunset = time.SunDirection(1140.f);
        Check((sunrise - stories::CVector{.6912f, .7156f, .1010f}).GetLength() < .0002f &&
                  (morning - stories::CVector{.5650f, .6305f, .5322f}).GetLength() < .0002f &&
                  (noon - stories::CVector{0, .5812f, .8137f}).GetLength() < .0002f &&
                  (sunset - stories::CVector{-.6912f, .7156f, .1010f}).GetLength() < .0002f,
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
        TestGraphics();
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
        stories::CPostEffects post;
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
