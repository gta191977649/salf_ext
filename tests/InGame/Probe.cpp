#include "Platform/SA/Addresses.h"
#include "Platform/SA/Host.h"
#include "Platform/SA/TxdStore.h"
#include "Debug/Probe.h"
#include "Frontend/Frontend.h"
#include "Frontend/SavePages.h"
#include "Platform/SALF/Offsets.h"
#include "Platform/SALF/Settings.h"
#include "World/World.h"
#include <psapi.h>
namespace stories::host
{
    // Optional regression harness. Only read our own RenderWare back buffer.
    // The overlay shares the presentation callback. Capture and simulated input are opt-in.
    namespace probe
    {
        using Show = void*(__cdecl*)(void*);
        Show original = nullptr;
        bool enabled = false;
        unsigned requested = 0, actual = 0, testEnd = 0;
        std::size_t next = 0;

        static void ReportNativeMemory(int cycle)
        {
            PROCESS_MEMORY_COUNTERS_EX memory{};
            memory.cb = sizeof(memory);
            DWORD handles = 0;
            const auto process = GetCurrentProcess();
            if (!GetProcessHandleCount(process, &handles) ||
                !K32GetProcessMemoryInfo(process, reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&memory),
                                         sizeof(memory)))
                Stop("Switch test memory counters");

            // Count busy allocations separately from memory retained by the allocator.
            const auto heap = GetProcessHeap();
            PROCESS_HEAP_ENTRY entry{};
            DWORD busy = 0, blocks = 0;
            if (HeapLock(heap))
            {
                while (HeapWalk(heap, &entry))
                    if (entry.wFlags & PROCESS_HEAP_ENTRY_BUSY)
                    {
                        busy += entry.cbData;
                        ++blocks;
                    }
                HeapUnlock(heap);
            }
            LogLine("SWITCH TEST native ready cycle=%d privateKB=%lu handles=%lu defaultHeapKB=%lu blocks=%lu",
                    cycle, static_cast<DWORD>(memory.PrivateUsage / 1024), handles, busy / 1024, blocks);
        }

        void TestTitleSwitch(bool pause)
        {
            using namespace setup;
            static const char* option = strstr(GetCommandLineA(), " -stories-switch=");
            static const char* fromVcs = strstr(GetCommandLineA(), " -stories-from-vcs=");
            static unsigned step = 0, ticks = 0;
            static int completed = 0;
            static DWORD started = 0;
            if (!option || (fromVcs ? (!pause || (step < 2 && (!booted || !menu[0x5c]))) : selected))
                return;
            if (step >= 6)
                return;
            auto openTitles = []()
            {
                const auto site = sa::addr::FrontEndStartCall;
                reinterpret_cast<MenuCallback>(site + 5 + *reinterpret_cast<int*>(site + 1))(menu);
            };
            auto accept = [](int choice)
            {
                row = choice;
                bool cancel = false;
                OnOption(menu, nullptr, 0, &cancel, 1);
            };
            if (++ticks < 10)
                return;
            ticks = 0;
            if (pause && (step == 2 || step == 3) && *reinterpret_cast<bool*>(sa::addr::CutsceneRunning))
            {
                if (!*reinterpret_cast<bool*>(sa::addr::CutsceneSkipped))
                    reinterpret_cast<void(__cdecl*)()>(sa::addr::SkipCutscene)();
                return;
            }
            if (step == 3 && !menu[0x5c])
            {
                menu[0x33] = 1;
                return;
            }
            if (fromVcs && step == 2 && !menu[0x5c] && !selected)
            {
                if (!started)
                    started = GetTickCount();
                if (GetTickCount() - started < 7000)
                    return;
                started = 0;
                CTxdStore::ReportUsage();
                ReportNativeMemory(++completed);
                if (completed >= atoi(fromVcs + sizeof(" -stories-from-vcs=") - 1))
                {
                    step = 6;
                    return;
                }
            }
            LogLine("SWITCH TEST phase=%u pause=%d screen=%u active=%d pack=%u", step, pause, screen, menu[0x5c],
                    packId);
            if (step == 0 && (!pause || fromVcs))
            {
                openTitles();
                ++step;
            }
            else if (step == 1 && screen == 7)
            {
                Inspect();
                const int title = atoi(option + sizeof(" -stories-switch=") - 1);
                int choice = 1;
                if (title)
                {
                    for (int i = 0; i < 10; ++i)
                        if (menu[0x161 + 261 * i] == 0xfd + title)
                            choice = i + 2;
                    if (choice == 1)
                        Stop("Missing switch test title");
                }
                ++step;
                accept(choice);
            }
            else if (step == 2 && (!pause || (fromVcs && menu[0x5c])) && (screen == 6 || screen == 8))
            {
                static bool checkedCancel = false;
                if (fromVcs && !checkedCancel)
                {
                    accept(1);
                    if (menu[0x5d] || !booted || !selected || packId != vcsPack || screen == 6 || screen == 8)
                        Stop("Cancelling the native title changed the active VCS game");
                    checkedCancel = true;
                    step = 0;
                    LogLine("SWITCH TEST cancelled native start pack=%u screen=%u", packId, screen);
                    return;
                }
                if (fromVcs)
                    CTxdStore::ReportUsage();
                accept(2);
                LogLine("SWITCH TEST confirmed loading=%u pack=%u", menu[0x5d], packId);
            }
            else if (step == 2 && pause && !menu[0x5c] && *reinterpret_cast<void**>(sa::addr::PlayerPed))
            {
                menu[0x33] = 1;
                ++step;
            }
            else if (step == 3 && pause && menu[0x5c])
            {
                if (CGenericGameStorage::Probe(" -stories-save-"))
                {
                    reinterpret_cast<void(__thiscall*)(void*, int)>(sa::addr::SwitchToNewScreen)(menu, 9);
                    step = 6;
                    return;
                }
                openTitles();
                ++step;
            }
            else if (step == 4 && screen == 7 && vcsRow >= 2)
            {
                ++step;
                accept(vcsRow);
            }
            else if (step == 5 && confirming && screen == 6)
            {
                step = fromVcs ? 0 : 6;
                accept(2);
            }
        }

        void TestTrails(unsigned frame)
        {
            using namespace setup;
            using namespace salf::offset;
            static bool trails, filter, changed, saved;
            if (!salfBase || !salf::CanSaveYCbCrCorrection() || frame > 86)
                return;
            auto changeScreen = reinterpret_cast<void(__thiscall*)(void*, int)>(sa::addr::SwitchToNewScreen);
            auto open = reinterpret_cast<bool(__cdecl*)(void*)>(salfBase + OpenSettings);
            auto input =
                reinterpret_cast<bool(__cdecl*)(void*, bool, bool, bool, bool, int8_t)>(salfBase + SettingsInput);
            auto& selected = *reinterpret_cast<int*>(salfBase + SettingsSelection);
            auto& category = *reinterpret_cast<const int*>(salfBase + SettingsCategory);
            auto read = reinterpret_cast<int(__cdecl*)(bool)>(
                GetProcAddress(GetModuleHandleA("VCSDisplay.asi"), "VcsDisplaySetting"));
            if (frame == 5)
            {
                trails = salf::TrailsEnabled();
                filter = salf::YCbCrCorrectionEnabled();
                changeScreen(menu, 27);
            }
            if (frame == 10)
                requested = 660000;
            if (frame == 15)
            {
                changeScreen(menu, 33);
                auto page = reinterpret_cast<uintptr_t(__cdecl*)(int)>(salfBase + MenuPage)(33);
                auto entries = reinterpret_cast<const tSaveMenuEntry*>(page + 10);
                for (int i = 0; i < 12; ++i)
                    if (entries[i].action == 0x44 && !strncmp(entries[i].key, "SALF_ST", 8))
                        row = i;
            }
            if (frame == 18 || frame == 54)
                LogLine("TEST graphics row=%d open=%d", row, open(menu));
            if (frame == 21 || frame == 57)
            {
                selected = 1;
                input(menu, false, false, true, false, 0);
                LogLine("TEST graphics category=%d", category);
            }
            if (frame == 25 && category == 1)
                selected = 3;
            if (frame == 28)
                requested = 660001;
            if (frame == 31 && category == 1 && selected == 3)
                input(menu, false, false, false, false, 1);
            if (frame == 34 && category == 1)
                input(menu, true, false, false, false, 0);
            if (frame == 37 && category == 1 && selected == 4)
                input(menu, false, false, true, false, 0);
            if (frame == 40)
            {
                requested = 660002;
                changed = trails != salf::TrailsEnabled() && filter != salf::YCbCrCorrectionEnabled();
                LogLine("TEST graphics selection=%d changed=%d", selected, changed);
            }
            if (frame == 44 || frame == 47 || frame == 77 || frame == 80)
                input(menu, false, false, false, true, 0);
            if (frame == 51)
                saved = read && read(false) == int(!filter);
            if (frame == 63 && category == 1)
            {
                selected = 4;
                if (filter != salf::YCbCrCorrectionEnabled())
                    input(menu, false, false, false, false, -1);
            }
            if (frame == 68 && category == 1)
            {
                selected = 3;
                if (trails != salf::TrailsEnabled())
                    input(menu, false, false, true, false, 0);
            }
            if (frame == 72)
                requested = 660003;
            if (frame == 86)
            {
                const bool restored = filter == salf::YCbCrCorrectionEnabled() &&
                                      trails == salf::TrailsEnabled() && read && read(false) == int(filter);
                LogLine("TEST graphics changed=%d saved=%d restored=%d pass=%d", changed, saved, restored,
                        changed && saved && restored);
                if (!restored)
                {
                    salf::SetYCbCrCorrection(filter);
                    salf::SetTrails(trails);
                }
            }
        }
        void TraceWheels(int handle, unsigned ms)
        {
            // Only CAutomobile has these wheel fields. Check the vehicle type first.
            auto car = reinterpret_cast<const u8*(__cdecl*)(int)>(sa::addr::GetVehicle)(handle);
            if (!car || *reinterpret_cast<const int*>(car + sa::addr::VehicleType) != 0)
                return;
            auto pedals = reinterpret_cast<const float*>(car + sa::addr::VehiclePedals);
            auto spin = reinterpret_cast<const float*>(car + sa::addr::AutomobileWheelRotation);
            auto state = reinterpret_cast<const int*>(car + sa::addr::AutomobileWheelStates);
            auto v = reinterpret_cast<const CVector*>(car + 0x44);
            LogLine("WHEELS %u %d %u %u %u %u %.3f %.3f %.3f %d %d %d %d %.4f %.4f %.4f %.4f", ms, handle,
                    car[0x36] >> 3, car[sa::addr::VehicleCarMission], car[sa::addr::VehicleTempAction],
                    (car[sa::addr::VehicleControlFlags] >> 5) & 1, pedals[0], pedals[1],
                    50.f * std::hypot(v->x, v->y), state[0], state[1], state[2], state[3], spin[0], spin[1],
                    spin[2], spin[3]);
        }
        // Read the last rendered skin matrices without asking CPed to update
        // them. Query the association before the next script seek can mask drift.
        void TraceAnimation(const CCutsceneMgr& scene)
        {
            if (!scene.m_nValidClips)
                return;
            // The isolated preview holds its last pose until the window closes.
            static bool atEnd = false;
            bool final = scene.m_nIndex + 1 == scene.m_Track.size();
            if (final && atEnd)
                return;
            atEnd = final;
            // The previous seek has now gone through both SA animation and camera processing.
            LogLine("VIEW %u %u %.5f applied", *reinterpret_cast<const unsigned*>(sa::addr::TimeInMilliseconds),
                    scene.m_nIndex, *reinterpret_cast<const float*>(sa::addr::DrawFov));
            if (final)
                return;
            auto& engine = scene.m_World.m_ScriptEngine;
            for (const auto& actor : scene.m_aCast)
            {
                if (actor.mid != 17 && actor.mid != 18)
                    continue;
                auto ped = reinterpret_cast<const u8*(__cdecl*)(int)>(sa::addr::GetPed)(actor.handle);
                if (!ped)
                    continue;
                auto clump = *reinterpret_cast<void* const*>(ped + 0x18);
                if (!clump)
                    continue;
                auto hierarchy =
                    reinterpret_cast<const u8*(__cdecl*)(void*)>(sa::addr::GetAnimHierarchyFromSkinClump)(clump);
                if (!hierarchy)
                    continue;
                auto matrices = *reinterpret_cast<const u8* const*>(hierarchy + 8);
                auto index = reinterpret_cast<int(__cdecl*)(const u8*, int)>(sa::addr::RpHAnimIDGetIndex);
                int head = index(hierarchy, 5), hand = index(hierarchy, 24);
                int count = *reinterpret_cast<const int*>(hierarchy + 4);
                if (!matrices || head < 0 || head >= count || hand < 0 || hand >= count)
                    continue;
                CVector h, r;
                memcpy(&h, matrices + 64 * head + 48, sizeof h);
                memcpy(&r, matrices + 64 * hand + 48, sizeof r);
                engine.ExecuteCommand(sa::COMMAND_GET_CHAR_ANIM_CURRENT_TIME, actor.handle, actor.clip,
                                      sa::tScriptOutput{0});
                LogLine("POSE %d %.5f %.5f %.6f %.6f %.6f %.6f %.6f %.6f", actor.mid,
                        std::min(scene.m_Sample, .99998 * actor.endTick), engine.GetFloatResult(0) * actor.endTick,
                        h.x, h.y, h.z, r.x, r.y, r.z);
            }
        }
        constexpr unsigned sampleMs[] = {
            5800,  6600,  9400,   10100,  11200,  12600,  14500,  16300,  19000,  21200,  22700, 25200,
            26000, 27000, 30300,  33200,  35500,  37900,  39000,  40400,  42300,  46800,  48100, 49100,
            51600, 54300, 57200,  61200,  65000,  68000,  71500,  75000,  78400,  81900,  87100, 90200,
            94900, 98600, 101000, 105000, 109000, 113000, 115000, 120000, 125000, 130000, 133000};
        void Capture(IDirect3DSurface9* src, IDirect3DDevice9* device)
        {
            D3DSURFACE_DESC desc{};
            if (FAILED(src->GetDesc(&desc)) ||
                (desc.Format != D3DFMT_A8R8G8B8 && desc.Format != D3DFMT_X8R8G8B8) || desc.Width > 4096 ||
                desc.Height > 4096 || !desc.Width || !desc.Height || desc.Width * desc.Height > 4096u * 2160u)
            {
                LogLine("PROBE unsupported back buffer");
                return;
            }
            IDirect3DSurface9 *resolve = nullptr, *ram = nullptr;
            HRESULT hr = device->CreateOffscreenPlainSurface(desc.Width, desc.Height, desc.Format,
                                                             D3DPOOL_SYSTEMMEM, &ram, nullptr);
            if (SUCCEEDED(hr) && desc.MultiSampleType != D3DMULTISAMPLE_NONE)
            {
                hr = device->CreateRenderTarget(desc.Width, desc.Height, desc.Format, D3DMULTISAMPLE_NONE, 0,
                                                FALSE, &resolve, nullptr);
                if (SUCCEEDED(hr))
                    hr = device->StretchRect(src, nullptr, resolve, nullptr, D3DTEXF_NONE);
            }
            if (SUCCEEDED(hr))
                hr = device->GetRenderTargetData(resolve ? resolve : src, ram);
            D3DLOCKED_RECT pixels{};
            if (SUCCEEDED(hr))
                hr = ram->LockRect(&pixels, nullptr, D3DLOCK_READONLY);
            if (SUCCEEDED(hr))
            {
                BITMAPINFOHEADER bi{};
                bi.biSize = sizeof bi;
                bi.biWidth = desc.Width;
                bi.biHeight = -LONG(desc.Height);
                bi.biPlanes = 1;
                bi.biBitCount = 32;
                bi.biSizeImage = 4 * desc.Width * desc.Height;
                BITMAPFILEHEADER bf{};
                bf.bfType = 0x4d42;
                bf.bfOffBits = sizeof bf + sizeof bi;
                bf.bfSize = bf.bfOffBits + bi.biSizeImage;
                char path[MAX_PATH];
                snprintf(path, sizeof(path), TEST_ROOT "\\probe\\%06u.bmp", requested);
                HANDLE output =
                    CreateFileA(path, GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
                if (output != INVALID_HANDLE_VALUE)
                {
                    DWORD wrote;
                    WriteFile(output, &bf, sizeof bf, &wrote, nullptr);
                    WriteFile(output, &bi, sizeof bi, &wrote, nullptr);
                    for (unsigned y = 0; y < desc.Height; y++)
                        WriteFile(output, (BYTE*)pixels.pBits + y * pixels.Pitch, desc.Width * 4, &wrote, nullptr);
                    CloseHandle(output);
                    LogLine("PROBE frame ms=%u sample=%u size=%ux%u", requested, actual, desc.Width, desc.Height);
                    LogLine("DISPLAY frame=%u fix=%d size=%ux%u aspect=%.6f fov=%.5f", requested,
                            GetModuleHandleW(L"GTASA.WidescreenFix.asi") != nullptr, desc.Width, desc.Height,
                            *reinterpret_cast<const float*>(sa::addr::DrawAspectRatio),
                            *reinterpret_cast<const float*>(sa::addr::DrawFov));
                }
                ram->UnlockRect();
            }
            else
                LogLine("PROBE GPU read failed hr=0x%lx", hr);
            if (ram)
                ram->Release();
            if (resolve)
                resolve->Release();
        }
        void* __cdecl OnShow(void* camera)
        {
            auto device = *reinterpret_cast<IDirect3DDevice9**>(sa::addr::D3DDevice);
            // Read the same composed frame on either side of the real display pass.
            const bool pair =
                enabled && requested >= 630025 && requested <= 630027 && salf::CanSaveYCbCrCorrection();
            const bool saved = salf::YCbCrCorrectionEnabled();
            if (pair)
            {
                IDirect3DSurface9* surface = nullptr;
                if (device && SUCCEEDED(device->GetRenderTarget(0, &surface)))
                {
                    Capture(surface, device);
                    surface->Release();
                }
                LogLine("TEST display pair=%u trails=%d original=%d", requested, salf::TrailsEnabled(), saved);
                requested += 100;
                salf::SetYCbCrCorrection(true);
            }
            VcsDraw(device);
            if (pair)
                salf::SetYCbCrCorrection(saved);
            if (enabled && requested)
            {
                IDirect3DSurface9* surface = nullptr;
                if (device && SUCCEEDED(device->GetRenderTarget(0, &surface)))
                {
                    Capture(surface, device);
                    surface->Release();
                }
                requested = 0;
            }
            return original(camera);
        }
        void Install()
        {
            original = reinterpret_cast<Show>(OriginalCall(sa::addr::ShowCameraCall, sa::addr::ShowCamera));
            Branch(sa::addr::ShowCameraCall, uintptr_t(&OnShow), 0xe8);
            if (!strstr(GetCommandLineA(), " -stories-probe"))
                return;
            if (!RegularDirectory(TEST_ROOT "\\probe"))
                Stop("create a new probe folder");
            if (auto opt = strstr(GetCommandLineA(), " -stories-office="))
            {
                const auto seek = unsigned(atoi(opt + 13)) * 1000;
                while (next < sizeof(sampleMs) / sizeof(unsigned) && sampleMs[next] < seek)
                    ++next;
            }
            if (strstr(GetCommandLineA(), " -stories-tail") || strstr(GetCommandLineA(), " -stories-trace-only"))
                next = sizeof(sampleMs) / sizeof(unsigned);
            enabled = true;
            LogLine("PROBE game frames + simulated directional input enabled");
        }
        void Pad()
        {
            if (!enabled || !testEnd || *reinterpret_cast<unsigned short*>(sa::addr::ControlsDisabled) ||
                *reinterpret_cast<bool*>(sa::addr::MenuActive))
                return;
            auto now = *reinterpret_cast<unsigned*>(sa::addr::TimeInMilliseconds);
            const int left = int(testEnd - now);
            if (left > 0 && left <= 780)
                reinterpret_cast<short*>(sa::addr::PadState)[1] = -128;
        }
    } // namespace probe
    extern "C" void VcsSnapshot(unsigned id)
    {
        if (probe::enabled)
            probe::requested = id;
    }
    extern "C" void VcsProbe(unsigned frame, bool office, bool control, unsigned ms)
    {
        if (!probe::enabled)
            return;
        if (control && strstr(GetCommandLineA(), " -stories-from-vcs"))
        {
            if (!setup::menu[0x5c] && !VcsPauseDisabled())
                setup::menu[0x33] = 1;
            return;
        }
        static bool playing = false;
        static unsigned sequence = 0;
        if (office && !playing && strstr(GetCommandLineA(), " -stories-lcs-story"))
        {
            if (probe::next)
                ++sequence;
            probe::next = 0;
        }
        playing = office;
        if (office && probe::next < sizeof(probe::sampleMs) / sizeof(unsigned) &&
            frame * 1000 >= probe::sampleMs[probe::next] * 60)
        {
            probe::requested = sequence * 700000 + probe::sampleMs[probe::next++];
            probe::actual = frame;
        }
        if (control && !probe::testEnd)
        {
            probe::testEnd = ms + 2780;
            LogLine("PROBE schedule forward 780ms after control at ms=%u", ms);
        }
        static bool beforeInput = false;
        if (probe::testEnd && ms + 1280 >= probe::testEnd && !beforeInput &&
            !strstr(GetCommandLineA(), " -stories-trace-only"))
        {
            beforeInput = true;
            probe::requested = 199999;
            probe::actual = 0;
        }
        static bool recorded = false;
        if (probe::testEnd && ms >= probe::testEnd + 1000 && !recorded &&
            !strstr(GetCommandLineA(), " -stories-trace-only"))
        {
            recorded = true;
            probe::requested = 200000;
            probe::actual = 0;
        }
    }

} // namespace stories::host
