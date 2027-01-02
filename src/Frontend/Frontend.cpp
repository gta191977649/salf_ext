#include "Platform/SA/Addresses.h"
#include "Frontend/Frontend.h"
#include "Platform/SA/VehicleFeatures.h"
#include "Frontend/DisplaySettings.h"
#include "Platform/SA/Callbacks.h"
#include "Frontend/SavePages.h"
#include "Frontend/LoadingScreen.h"
#include "Debug/Probe.h"
namespace stories::host::setup
{
    MenuCallback startProcess, pauseProcess, startDraw, pauseDraw;
    using Option = void(__thiscall*)(void*, int, bool*, int);
    using List = void(__thiscall*)(void*, bool);
    Option originalOption;
    List originalList;
    bool confirming = false, fromPause = false;
    int vcsRow = -1, lcsRow = -1;
    static BYTE diagnosticToken;
    static constexpr char VcsTitle[] = "Grand Theft Auto: Vice City Stories";
    static constexpr char VcsPackTitle[] = "Vice City Stories";
    static constexpr char LcsTitle[] = "Grand Theft Auto: Liberty City Stories";
    unsigned mapProbe = 0;
    bool reloadProbe = false;
    void AppendTitle()
    {
        if (screen != 7)
            return;
        vcsRow = lcsRow = -1;
        std::array<bool, 256> used{};
        bool conflict = false;
        for (int i = 0; i < 10; ++i)
        {
            auto* slot = menu + 0x161 + 261 * i;
            if (!slot[0])
                continue;
            used[slot[0]] = true;
            if (slot[0] == vcsPack)
            {
                if (!memcmp(slot + 1, VcsPackTitle, sizeof VcsPackTitle))
                    memcpy(slot + 1, VcsTitle, sizeof VcsTitle);
                if (memcmp(slot + 1, VcsTitle, sizeof VcsTitle))
                    conflict = true;
                else
                    vcsRow = i + 2;
            }
            if (slot[0] == diagnosticToken && !memcmp(slot + 1, LcsTitle, sizeof LcsTitle))
                lcsRow = i + 2;
        }
        if (conflict)
            vcsRow = -1;
        auto append = [&](BYTE id, const char* name)
        {
            for (int i = 0; i < 10; ++i)
            {
                auto* slot = menu + 0x161 + 261 * i;
                auto* item = reinterpret_cast<BYTE*>(sa::addr::MenuScreens + 226 * 7 + 10 + (i + 2) * 18);
                if (slot[0] || item[9] != 9 || memcmp(item + 1, "FEN_MPX", 7))
                    continue;
                slot[0] = id;
                memcpy(slot + 1, name, strlen(name) + 1);
                item[0] = 11;
                return i + 2;
            }
            return -1;
        };
        if (!conflict && vcsRow < 0)
            vcsRow = append(vcsPack, VcsTitle);
        if (lcsRow < 0)
        {
            // A temporary list token only. Never set packId or launch an MPACK for a diagnostic.
            diagnosticToken = 99;
            while (used[diagnosticToken])
                --diagnosticToken;
            lcsRow = append(diagnosticToken, LcsTitle);
        }
        static bool warned;
        if ((vcsRow < 0 || lcsRow < 0) && !warned)
        {
            warned = true;
            LogLine("MENU unavailable story row VCS=%d LCS=%d conflict=%d", vcsRow, lcsRow, conflict);
        }
    }
    void __fastcall Titles(void* self, void*, bool title)
    {
        AppendTitle();
        originalList(self, title);
        if (screen == 7 && probe::enabled && strstr(GetCommandLineA(), " -stories-menu-test"))
        {
            static int frames = 0;
            if (++frames == 6)
            {
                auto dev = *reinterpret_cast<IDirect3DDevice9**>(sa::addr::D3DDevice);
                IDirect3DSurface9* target = nullptr;
                if (dev && SUCCEEDED(dev->GetRenderTarget(0, &target)))
                {
                    reinterpret_cast<void(__cdecl*)()>(sa::addr::DrawFonts)();
                    probe::requested = 610000;
                    probe::Capture(target, dev);
                    target->Release();
                    probe::requested = 0;
                }
            }
        }
    }
    static void CancelStart()
    {
        confirming = false;
        GetLoadingScreen().DiscardCandidate();
        CGenericGameStorage::ms_PendingLoad.clear();
    }

    void Start()
    {
        confirming = false;
        // SA retains the current IPLs on an in-game restart, but opens SCR.SCM again.
        auto& loading = GetLoadingScreen();
        const bool lcs = loading.m_Story == eStory::LCS;
        const bool reuseWorld =
            !lcs && booted && selected && worldOpened && packId == vcsPack && CGameResources::Current() &&
            loading.m_Candidate && activeMods == loading.m_NextMods &&
            CGameResources::Active().m_Manifest.m_Signature == loading.m_Candidate->m_Manifest.m_Signature;
        if (!reuseWorld && *reinterpret_cast<int*>(sa::addr::GameState) != 7 && !RequestStoryWorld())
        {
            LogLine("MENU world switch refused, keeping current game");
            CancelStart();
            reinterpret_cast<void(__thiscall*)(void*, int)>(sa::addr::SwitchToNewScreen)(menu, 7);
            return;
        }
        if (booted)
            EndStorySession(reuseWorld ? eSessionEnd::Restart : eSessionEnd::Switch);
        scrOpened = false;
        worldOpened = reuseWorld;
        CGameResources::Activate(std::move(loading.m_Candidate));
        sa::CVehicleFeatures::Bind(&CGameResources::Active().m_Bindings);
        activeMods = std::move(loading.m_NextMods);
        lcsSelected = lcs;
        selected = !lcs;
        packId = lcs ? lcsPack : vcsPack;
        if (!CGenericGameStorage::ms_PendingLoad.empty())
        {
            Slots().m_nPage = 0;
            screen = 7;
            row = 1;
        }
        LogLine("FRONTEND select MPACK%u %s", packId, lcs ? "Liberty City Stories" : VcsPackTitle);
        reinterpret_cast<MenuCallback>(sa::addr::DoSettingsBeforeStartingAGame)(menu);
    }
    void __fastcall OnOption(void* self, void*, int lr, bool* cancel, int accept)
    {
        if (CDisplaySettings::Option(lr, accept))
            return;
        if (screen == 7 && row == lcsRow && row >= 2)
        {
            auto* slot = menu + 0x161 + 261 * (row - 2);
            if (!lr && slot[0] == diagnosticToken && !memcmp(slot + 1, LcsTitle, sizeof LcsTitle))
            {
                const bool diagnostic = CFileMgr::HasArgument(" -stories-lcs-test");
                LogLine("MENU select LCS %s row=%d", diagnostic ? "verification" : "installation", row);
                confirming = false;
                fromPause = *reinterpret_cast<int*>(sa::addr::GameState) != 7;
                const bool repair = !diagnostic && CFileMgr::HasArgument(" -stories-lcs-install") &&
                                    CFileMgr::HasArgument(" -stories-backup-and-repair");
                GetLoadingScreen().Begin(eStory::LCS, repair);
            }
            return;
        }
        if (screen == 7 && row == vcsRow && row >= 2 && menu[0x161 + 261 * (row - 2)] == vcsPack)
        {
            LogLine("MENU select VCS screen=%u row=%d accept=%d", screen, row, accept);
            if (!lr)
            {
                fromPause = *reinterpret_cast<int*>(sa::addr::GameState) != 7;
                GetLoadingScreen().Begin();
            }
            return;
        }
        if (confirming && screen == 6 && !lr)
        {
            if (row == 2)
            {
                Start();
                return;
            }
            CancelStart();
        }
        originalOption(self, lr, cancel, accept);
    }
    bool Down(int key)
    {
        DWORD pid = 0;
        return GetWindowThreadProcessId(GetForegroundWindow(), &pid) && pid == GetCurrentProcessId() &&
               (GetAsyncKeyState(key) & 0x8000);
    }

    void OnProcess(MenuCallback original, void* self)
    {
        auto& j = GetLoadingScreen();
        auto phase = j.m_Phase.load();
        if (phase != Idle && original == pauseProcess && menu[0x5c] && menu[0x33])
        {
            // A focus notification can also arrive after the file dialog has returned.
            // The user already has a pause menu open. Reopening it would discard the pending switch.
            LogLine("STORIES keeping current pause menu after focus change");
            menu[0x33] = 0;
        }
        if (phase == Idle)
        {
            CDisplaySettings::Update();
            AppendTitle();
            if (Slots().Process())
                return;
            original(self);
            CDisplaySettings::Update();
            if (reloadProbe && menu[0x5c] && original == pauseProcess)
            {
                reloadProbe = false;
                reinterpret_cast<void(__thiscall*)(void*, int)>(sa::addr::SwitchToNewScreen)(menu, 9);
                LogLine("TEST pause load screen=%u", screen);
            }
            if (mapProbe == 1 && menu[0x5c] && original == pauseProcess)
            {
                reinterpret_cast<void(__thiscall*)(void*, int)>(sa::addr::SwitchToNewScreen)(menu, 5);
                mapProbe = 2;
            }
            if (confirming && screen != 6)
                CancelStart();
            AppendTitle();
            if (probe::enabled && menu[0x5c])
                probe::TestTitleSwitch(*reinterpret_cast<int*>(sa::addr::GameState) != 7);
            return;
        }
        if (phase == Prompt)
        {
            if (!j.ProcessMessage())
            {
                j.m_Phase = Idle;
                j.Release();
                CancelStart();
                Slots().m_bWaitRelease = true;
            }
            return;
        }
        bool esc = Down(VK_ESCAPE), enter = Down(VK_RETURN), f10 = Down(VK_F10);
        if (j.m_Story == eStory::LCS && CFileMgr::HasArgument(" -stories-lcs-test"))
            probe::DiagnosticInput(esc, f10);
        if (!enter && !esc)
            j.m_bHeld = false;
        if (phase == Working || phase == Checking)
        {
            if (!j.m_bHeld && esc)
                j.m_Cancel = true;
            return;
        }
        if (j.m_aThread.joinable())
            j.m_aThread.join();
        const bool lcs = j.m_Story == eStory::LCS;
        if (phase == Results && f10 && !j.m_bF10)
            j.m_bOpcodes = !j.m_bOpcodes;
        j.m_bF10 = f10;
        if ((phase == Results || phase == Error) && (j.m_bHeld || (!esc && !enter)))
            return;
        if (phase == Complete && !j.m_Cancel && !esc && lcs)
        {
            try
            {
                if (j.m_bDiagnostic || j.m_bAudit)
                {
                    j.RunLcsStartup();
                    j.m_Image.reset();
                    j.m_Phase = Results;
                    return;
                }
                for (int i = 0; i < 10; ++i)
                    Require(menu[0x161 + 261 * i] != lcsPack, "Mission pack slot 5 is already occupied");
            }
            catch (const std::exception& e)
            {
                j.Update(e.what(), 0);
                j.m_Phase = Error;
                j.m_Image.reset();
                return;
            }
        }
        j.Release();
        j.m_Phase = Idle;
        if (phase == Error && j.m_bNeedsConsent && enter)
        {
            j.Begin(j.m_Story, true);
            return;
        }
        j.m_Source.clear();
        if (phase == Complete && !j.m_Cancel && !esc)
        {
            // Keep the directory watch on the persistent frontend thread.
            j.WatchInstallation();
            if (fromPause)
            {
                confirming = true;
                reinterpret_cast<void(__thiscall*)(void*, int)>(sa::addr::SwitchToNewScreen)(menu, 6);
                LogLine("MENU confirm %s screen=%u", lcs ? "LCS" : "VCS", screen);
            }
            else
                Start();
            return;
        }
        CancelStart();
        if (lcs)
            LogLine("LCS return to menu cancelled=%d", int(j.m_Cancel.load()));
        else
            LogLine("INSTALL return to menu");
    }
    void __fastcall FrontendProcess(void* self)
    {
        OnProcess(startProcess, self);
    }
    void __fastcall IngameProcess(void* self)
    {
        if (!VcsPauseDisabled() || *reinterpret_cast<bool*>(sa::addr::MenuActive))
            OnProcess(pauseProcess, self);
        // DoSettingsBeforeStartingAGame sets m_bStartGameLoading only on commit.
        // Browsing a native save page or cancelling a title must keep VCS alive.
        if (booted && menu[0x5d] && packId != (lcsSelected ? lcsPack : vcsPack))
            LeaveVcsWorld();
    }
    void SnapMenu(unsigned id)
    {
        auto dev = *reinterpret_cast<IDirect3DDevice9**>(sa::addr::D3DDevice);
        IDirect3DSurface9* target = nullptr;
        if (dev && SUCCEEDED(dev->GetRenderTarget(0, &target)))
        {
            reinterpret_cast<void(__cdecl*)()>(sa::addr::DrawFonts)();
            probe::requested = id;
            probe::Capture(target, dev);
            target->Release();
            probe::requested = 0;
        }
    }
    void Draw(MenuCallback original, void* self)
    {
        auto& j = GetLoadingScreen();
        auto phase = j.m_Phase.load();
        if (phase == Idle)
        {
            auto& page = Slots();
            if (page.m_nPage)
                page.Native(original, self);
            else
                original(self);
            if (probe::enabled && (screen == 27 || screen == 33) && probe::requested >= 660000 &&
                probe::requested <= 660005)
                SnapMenu(probe::requested);
            if (mapProbe >= 2 && original == pauseDraw && probe::enabled)
            {
                if (++mapProbe == 32)
                {
                    SnapMenu(419994);
                    LogLine("TEST pause map screen=%u", unsigned(screen));
                    menu[0x32] = 1;
                    mapProbe = 0;
                }
            }
            if (page.m_nPage && probe::enabled)
            {
                if (page.m_nFrames == 5)
                    SnapMenu(650000 + page.m_nPage);
                if (page.m_nFrames == 30)
                    SnapMenu(650100 + page.m_nPage);
                if (page.m_nFrames == 50)
                    SnapMenu(650200 + page.m_nPage);
            }
            return;
        }
        if (phase == Prompt)
        {
            j.m_Message.Draw();
            return;
        }
        if (phase == Checking)
        {
            CStoriesMessageScreen::Checking();
            return;
        }
        float w = float(*reinterpret_cast<int*>(sa::addr::ScreenWidth)),
              h = float(*reinterpret_cast<int*>(sa::addr::ScreenHeight));
        auto dev = *reinterpret_cast<IDirect3DDevice9**>(sa::addr::D3DDevice);
        if (!dev)
            return;
        dev->Clear(0, nullptr, D3DCLEAR_TARGET, 0xff000000, 1, 0);
        j.Backdrop(dev, w, h);
        D3DRECT band{0, LONG(h * (phase == Error ? .77f : .885f)), LONG(w), LONG(h)};
        dev->Clear(1, &band, D3DCLEAR_TARGET, 0xff000000, 1, 0);
        std::string label;
        int progress;
        {
            std::lock_guard guard(j.m_Lock);
            label = j.m_Label;
            progress = j.m_nPercent;
        }
        auto flag = [](uintptr_t fn, int n) { reinterpret_cast<void(__cdecl*)(int)>(fn)(n); };
        flag(sa::addr::SetFontStyle, 2);
        flag(sa::addr::SetJustify, 0);
        reinterpret_cast<void(__cdecl*)(int, int)>(sa::addr::SetBackground)(0, 0);
        flag(sa::addr::SetProportional, 1);
        flag(sa::addr::SetOrientation, 0);
        flag(sa::addr::SetRightJustifyWrap, 0);
        flag(sa::addr::SetEdge, 1);
        flag(sa::addr::SetDropColor, 0xff000000);
        flag(sa::addr::SetFontColor, 0xffffffff);
        auto line = [&](float y, float size, const char* text)
        {
            reinterpret_cast<void(__cdecl*)(float, float)>(sa::addr::SetFontScale)(w / 640 * size,
                                                                                   h / 448 * size * 1.65f);
            reinterpret_cast<void(__cdecl*)(float, float, const char*)>(sa::addr::PrintString)(w / 2, h * y, text);
        };
        if (phase == Results)
        {
            line(.12f, .52f, "Liberty City Stories");
            line(.22f, .36f,
                 j.m_bOpcodes      ? "SCM Opcodes"
                 : j.m_bDiagnostic ? "Console - strict script verification"
                                   : "LCS assets verified");
            if (j.m_bOpcodes)
            {
                float y = .31f;
                for (const auto& record : j.m_Lines)
                {
                    line(y, .27f, record.c_str());
                    y += .047f;
                }
            }
            else
            {
                line(.40f, .34f, j.m_Result.c_str());
                line(.52f, .30f, "Detailed trace saved in build/reports/lcs");
            }
            line(.90f, .32f, "F10 - Console / SCM Opcodes     ESC - Back");
        }
        else if (phase != Error)
        {
            auto status = label + "    " + std::to_string(progress) + "%    ESC - Cancel";
            line(.897f, .33f, status.c_str());
            reinterpret_cast<void(__cdecl*)(float, float, int, int, float, int, int, int, unsigned, unsigned)>(
                sa::addr::DrawBarChart)(w * .23f, h * .957f, int(w * .54f), int(h * .016f), float(progress), 0, 0,
                                        1, 0xffdedede, 0);
        }
        else
        {
            if (const auto split = label.find('\n'); split != std::string::npos)
            {
                line(.781f, .31f, label.substr(0, split).c_str());
                line(.833f, .31f, label.c_str() + split + 1);
            }
            else if (label.starts_with("Missing converted files:"))
            {
                line(.781f, .31f, "VCS installation is incomplete");
                line(.833f, .31f, "See the log for missing files");
            }
            else
                line(.796f, .35f, label.c_str());
            line(.90f, .36f, j.m_bNeedsConsent ? "Enter - Back up and repair    ESC - Back" : "ESC - Back");
        }
        reinterpret_cast<void(__cdecl*)()>(sa::addr::DrawFonts)();
        if (probe::enabled && strstr(GetCommandLineA(), " -stories-menu-test") && j.m_pTexture && progress >= 1)
        {
            static bool recorded = false;
            if (!recorded)
            {
                IDirect3DSurface9* target = nullptr;
                if (SUCCEEDED(dev->GetRenderTarget(0, &target)))
                {
                    probe::requested = 610001;
                    probe::Capture(target, dev);
                    target->Release();
                    probe::requested = 0;
                    recorded = true;
                }
            }
        }
    }
    void __fastcall FrontendDraw(void* self)
    {
        Draw(startDraw, self);
    }
    void __fastcall IngameDraw(void* self)
    {
        Draw(pauseDraw, self);
    }
    void Hook()
    {
        BindNativeSlots();
        CDisplaySettings::Install();
        for (auto site : {sa::addr::FrontEndProcessCall, sa::addr::InGameProcessCall, sa::addr::FrontEndDrawCall,
                          sa::addr::InGameDrawCall, sa::addr::ProcessOptionCall, sa::addr::ProcessMenuBranch,
                          sa::addr::FrontEndStartCall})
        {
            LogLine("MENU site=%x op=%x target=%x", site, *reinterpret_cast<BYTE*>(site),
                    site + 5 + *reinterpret_cast<unsigned*>(site + 1));
        }
        originalOption =
            reinterpret_cast<Option>(OriginalCall(sa::addr::ProcessOptionCall, sa::addr::ProcessMenuOptions));
        originalList = reinterpret_cast<List>(OriginalCall(sa::addr::DrawMenusCall, sa::addr::DrawStandardMenus));
        Branch(sa::addr::ProcessOptionCall, uintptr_t(&OnOption), 0xe8);
        Branch(sa::addr::DrawMenusCall, uintptr_t(&Titles), 0xe8);
        startProcess =
            reinterpret_cast<MenuCallback>(OriginalCall(sa::addr::FrontEndProcessCall, sa::addr::ProcessMenu));
        pauseProcess =
            reinterpret_cast<MenuCallback>(OriginalCall(sa::addr::InGameProcessCall, sa::addr::ProcessMenu));
        startDraw =
            reinterpret_cast<MenuCallback>(OriginalCall(sa::addr::FrontEndDrawCall, sa::addr::DrawFrontEnd));
        pauseDraw = reinterpret_cast<MenuCallback>(OriginalCall(sa::addr::InGameDrawCall, sa::addr::DrawFrontEnd));
        Branch(sa::addr::FrontEndProcessCall, uintptr_t(&FrontendProcess), 0xe8);
        Branch(sa::addr::InGameProcessCall, uintptr_t(&IngameProcess), 0xe8);
        Branch(sa::addr::FrontEndDrawCall, uintptr_t(&FrontendDraw), 0xe8);
        Branch(sa::addr::InGameDrawCall, uintptr_t(&IngameDraw), 0xe8);
    }
    void Inspect()
    {
        LogLine("MENU screen=%u row=%d pack=%d", screen, row, packId);
        for (unsigned i = 0; i < 6; i++)
        {
            auto item = reinterpret_cast<BYTE*>(sa::addr::MenuScreens + 226 * screen + 10 + i * 18);
            auto pack = menu + 0x161 + 261 * i;
            LogLine("MENU %u action=%u key=%.8s type=%u target=%u pack=%u %.36s", i, item[0], item + 1, item[9],
                    item[10], pack[0], pack + 1);
        }
    }

} // namespace stories::host::setup
