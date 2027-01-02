#include "Core/GameResources.h"
#include "Platform/SA/Addresses.h"
#include "Platform/SA/Host.h"
#include "Core/Game.h"
#include "Debug/Probe.h"
#include "Platform/SA/PedDamage.h"
namespace stories
{
    CGame::CGame(eStory story, const fs::path& report)
        : m_Profile(GetStoryProfile(story)),
          m_LogFile(report.empty() && story == eStory::VCS ? fs::path(CFileMgr::Build) / "runtime.log" : report)
    {
    }

    // Identify the loaded build, even when Ninja has already linked a newer copy.
    void CGame::LogBuild(const fs::path& scriptPath)
    {
        auto& output = m_Output;
        try
        {
            wchar_t path[MAX_PATH];
            const auto module = GetModuleHandleW(L"SASR.asi");
            const auto length = module ? GetModuleFileNameW(module, path, MAX_PATH) : 0;
            if (!length || length >= MAX_PATH)
                return;
            const auto digest = [](const fs::path& file)
            {
                Bytes data(fs::file_size(file));
                std::ifstream stream(file, std::ios::binary);
                Require(bool(stream.read(reinterpret_cast<char*>(data.data()), data.size())), "build identity");
                return Hash256(data);
            };
            const auto plugin = digest(path);
            const auto script = digest(scriptPath);
            output << "BUILD asi=" << plugin << " scm=" << script << "\n";
        }
        catch (const std::exception&)
        {
            output << "BUILD unavailable\n";
        }
    }

    void CGame::ProcessKey(unsigned k)
    {
        if (m_pScripts && (k == VK_SPACE || k == VK_RETURN))
            for (auto& script : m_pScripts->m_VM.m_Active)
                if (script->m_bSkipWakeTime && script->m_nWake > m_pScripts->m_VM.m_nClock)
                    script->m_nWake = m_pScripts->m_VM.m_nClock;
        if (m_View.ProcessKey(k))
            return;
        if (m_pWorld && (k == VK_OEM_4 || k == VK_OEM_6))
        {
            m_pWorld->m_Radio.Rotate(k == VK_OEM_4 ? -1 : 1);
            return;
        }
        if (!m_pScripts || !m_pWorld || !m_pWorld->m_Player.m_bSpawned || m_nOfficeAt >= 0 ||
            (m_pWorld->m_bHandedOff && !m_pWorld->m_CutsceneMgr.m_bPlaying && !m_pWorld->m_bHudHidden))
            return;
        if (k == VK_SPACE || k == VK_RETURN)
            m_bSkipOnce = true;
        if (k == VK_BACK)
            m_bSkipAll = true;
    }

    void CGame::Input()
    {
        if (m_bTestMission)
            MissionTest();
        if (m_bTestConsole)
            ConsoleTest();
        if (m_bTestDebugger)
            DebuggerTest();
        if (m_bTestPager)
            PagerTest();
        auto& b = *m_pWorld;
        if (m_bSmoke)
            SmokeTest();
        if (m_View.ProcessInput())
            m_bSkipOnce = true;
        if (m_bSkipOnce || m_bSkipAll)
        {
            b.SkipCutscene();
            m_bSkipOnce = false;
        }
        if (b.m_bHandedOff)
            m_bSkipAll = false;
    }

    void CGame::UpdateCutscene()
    {
        auto& scene = m_pWorld->m_CutsceneMgr;
        if (m_bCutsceneUpdated || !scene.m_bPlaying || scene.m_bSkipped || scene.m_bPaused)
            return;
        if (host::probe::enabled)
            host::probe::TraceAnimation(scene);
        scene.UpdateCutscene();
        m_bCutsceneUpdated = true;
    }

    bool CGame::ProcessSessionCommand(scm::CRunningScript& thread, const scm::tScriptCommand& d)
    {
        using enum scm::eOperation;
        auto& log = m_Output;
        if (d.operation == ClockWarning)
        {
            auto& event = m_ClockWarning;
            int minutes = d.args.at(2).AsInt();
            if (event.warningMinutes || minutes)
                event = {d.args.at(0).AsInt(), d.args.at(1).AsInt(), minutes, 0};
            log << "SESSION clockWarning=" << event.warningMinutes << "\n";
            return true;
        }
        if (d.operation == IsFinalGame)
        {
            thread.UpdateCompareFlag(m_Profile.build == eStoryBuild::Retail, d.neg);
            return true;
        }
        if (d.operation == SetDeveloper)
        {
            m_bDeveloper = d.args.at(0).AsInt() != 0;
            return true;
        }
        if (d.operation == IsDeveloper || d.operation == IsGermanGame)
        {
            const bool developer = m_bDeveloper || m_SessionType == eSessionType::Multiplayer;
            thread.UpdateCompareFlag(d.operation == IsDeveloper ? developer : m_Profile.germanGame, d.neg);
            return true;
        }
        if (d.operation == IsE3Build || d.operation == IsMultiplayer)
        {
            const bool value = d.operation == IsE3Build ? m_Profile.build == eStoryBuild::E3
                                                        : m_SessionType == CGame::eSessionType::Multiplayer;
            thread.UpdateCompareFlag(value, d.neg);
            log << "SESSION op=" << std::hex << std::uppercase << std::setfill('0') << std::setw(4) << d.op
                << std::dec << std::nouppercase << std::setfill(' ') << " value=" << value
                << " condition=" << thread.m_bCondition << "\n";
            return true;
        }
        return false;
    }

    void CGame::InitialiseWorld(scm::eScriptMode mode)
    {
        Require(host::InstallGunThreatFilter(), "Stories gun threat response");
        const auto* overrides = CGameResources::Active().m_Manifest.Find("DEBUG_DATA");
        m_View.Initialise(m_Image, m_Output, CFileMgr::Build, overrides ? overrides->absolute : "");
        m_Image.m_OnSegment = [this](u32 id, u32 offset, u32 size, const std::string& hash)
        {
            m_Output << "SEGMENT id=" << id << " offset=" << offset << " size=" << size << " sha256=" << hash
                     << "\n"
                     << std::flush;
            if (m_Resumed && !m_bRestored)
                m_pWorld->m_Garages.RestoreDefinitions(m_pScripts->m_VM, id, m_Output);
        };
        m_pScripts = std::make_unique<scm::CTheScripts>(m_Image, m_Output, mode);
        m_pScripts->m_CanSuspendWorker = [this]()
        {
            return m_pWorld && m_pWorld->m_bHandedOff && !m_pWorld->m_CutsceneMgr.m_bPlaying &&
                   (!m_Resumed || m_bRestored);
        };
        m_pScripts->m_Observe = [this](auto& t, auto& d, auto status)
        {
            m_View.m_Debugger.After(t, d, status);
            m_View.Record(t, d, status, m_pScripts->m_Severity);
            if (m_PadTest.enabled && (status == scm::eOpcodeStatus::Host || status == scm::eOpcodeStatus::VM))
                ObservePadTest(t, d);
            if (m_bTestLiberty && !m_bTestLibertyCamera && status == scm::eOpcodeStatus::Host &&
                t.m_nMissionId >= 0)
                TestLiberty(t, d);
            if (d.operation == scm::eOperation::Fade && status == scm::eOpcodeStatus::Host &&
                CFileMgr::HasArgument(" -stories-verify-commands"))
            {
                m_Output << "SA fade " << Describe(t, d)
                         << " fading=" << int(*reinterpret_cast<u8*>(sa::addr::Fading)) << "\n"
                         << std::flush;
                if (m_Profile.story == eStory::VCS && !m_bCheckedClock)
                {
                    m_bCheckedClock = true;
                    host::probe::TestScriptCommands(m_Image, m_Output);
                }
            }
            if (m_bTestMission)
                AuditMission(t, d, status);
        };
        m_pWorld = std::make_unique<CWorld>(*m_pScripts);
        // The PS2 frame owns transient draws. SA may render it several times.
        m_pScripts->m_BeginFrame = [this]()
        {
            m_pWorld->m_CutsceneMgr.ReleaseFrameBrief();
            m_pWorld->m_Markers.BeginFrame();
            m_pWorld->m_DisplayText.clear();
            m_pWorld->m_TextStyle = {};
        };
        m_pScripts->m_Dispatch = [this](scm::CRunningScript& t, const scm::tScriptCommand& d)
        {
            if (m_Resumed && !m_bRestored && d.operation == scm::eOperation::SetPlayerControl &&
                (m_Profile.story == eStory::LCS || t.m_nMissionId < 0) && d.args.at(1).AsInt() == 1)
                m_pWorld->m_bControlReady = true;
            return ProcessSessionCommand(t, d) || m_pWorld->ProcessScriptCommand(t, d);
        };
        m_View.m_pWorld = m_pWorld.get();
        m_View.m_Debugger.Start(*m_pScripts, CFileMgr::Build);
        m_bTestDebugger = CFileMgr::HasArgument(" -stories-scm-test") &&
                          CFileMgr::HasArgument(" -stories-background-test");
        m_View.m_Debugger.Attach(*m_pWorld);
        m_View.m_Debugger.m_OnOpen = [this]()
        {
            m_View.CloseQuick();
            m_View.m_bConsole = m_View.m_bShowDebugger = m_View.m_bSelectTab = true;
            m_View.m_bShowOpcodes = false;
        };
        m_View.m_Debugger.m_OnHold = [this]() { m_View.InspectStop(); };
        m_pWorld->m_Radar.m_OnError = [this](const std::string& line)
        {
            debug::CDebugLog::Error(line);
            if (m_View.m_Ui)
                m_View.m_Ui->Line(csys::ERROR, line);
            else
                m_View.m_Error += line + "\n";
        };
    }

    void CGame::InitialiseSky()
    {
        m_WaterRender.Initialise();
        constexpr const char* clouds[] = {"cloud1", "cloud2", "cloud3", "cloudhilit", "cloudmasked"};
        for (unsigned i = 0; i < std::size(clouds); ++i)
            m_Clouds.m_apRasters[i] = m_WaterRender.ParticleRaster(clouds[i]);
        // SLUS-21590 at 0x487780 and SLUS-21423 at 0x392D80 spell the last entry "streek".
        constexpr const char* coronas[] = {
            "coronastar",          "corona",    "coronamoon",   "coronareflect",
            "coronaheadlightline", "coronahex", "coronacircle", "coronaringa", "streek"};
        static_assert(std::size(coronas) == std::tuple_size_v<decltype(m_pWorld->m_apCoronaTextures)>);
        for (size_t i = 0; i < std::size(coronas); ++i)
            m_pWorld->m_apCoronaTextures[i] = m_WaterRender.ParticleTexture(coronas[i]);
        m_pWorld->m_pExplosionShadow = m_WaterRender.ParticleTexture("shad_exp");
        m_pWorld->m_pDollarRaster = m_WaterRender.ParticleRaster("dollar");
        m_pSunRaster = m_WaterRender.ParticleRaster("coronastar");
        m_Output << "SUN coronastar="
                 << (m_pSunRaster ? (m_pWorld->IsVcs() ? "vcparticle" : "lcparticle") : "SA fallback") << '\n';
    }

    void CGame::StartLcs(scm::CScriptImage&& image, unsigned ms)
    {
        Require(m_Profile.story == eStory::LCS && image.Profile().story == eStory::LCS && !m_pScripts,
                "Invalid LCS game startup");
        m_Image = std::move(image);
        LogBuild(m_Image.m_Script);
        m_Output << "PACK LCS5 strict resident_sha256=" << m_Image.m_Checksum << "\n" << std::flush;
        m_bTrafficTest = host::probe::enabled && CFileMgr::HasArgument(" -stories-traffic-test");
        m_PadTest.enabled = host::probe::enabled && CFileMgr::HasArgument(" -stories-lcs-pad") &&
                            CFileMgr::HasArgument(" -stories-private-lcs") &&
                            !std::strcmp(CFileMgr::Lab, VCS_LAB_ROOT "\\drive");
        if (m_PadTest.enabled)
        {
            constexpr char limit[] = " -stories-pad-limit=";
            if (const auto* arg = std::strstr(GetCommandLineA(), limit))
                m_PadTest.limit = unsigned(std::clamp(std::atoi(arg + sizeof(limit) - 1), 1, 1000));
            m_PadTest.failure = CFileMgr::HasArgument(" -stories-pad-failure");
            m_PadTest.approach = CFileMgr::HasArgument(" -stories-pad-approach");
            const char* mode = m_PadTest.approach ? (m_PadTest.failure ? "approach-failure" : "approach")
                                                 : (m_PadTest.failure ? "failure" : "normal");
            const bool protect = m_PadTest.approach && !m_PadTest.failure && CFileMgr::HasArgument(" -stories-pad-god");
            if (protect)
            {
                Require(host::InstallPedDamageFilter(), "Drive player damage filter");
                m_bTestGod = true;
                mode = "approach-god";
            }
            m_Output << "PAD_RUN begin mode=" << mode << std::endl;
            if (m_PadTest.approach)
                m_Output << "ASSIST approach enabled" << std::endl;
            if (protect)
                m_Output << "ASSIST god player damage filter enabled" << std::endl;
            if (protect)
                m_Output << "PAD_PROTECTION player only during host physics" << std::endl;
        }
        m_bTestLiberty = !m_PadTest.enabled && host::probe::enabled && CFileMgr::HasArgument(" -stories-lcs-story") &&
                         GetEnvironmentVariableA("STORIES_LCS_TEST", nullptr, 0);
        char probeMode[16]{};
        m_bTestLibertyCamera = m_bTestLiberty &&
                               GetEnvironmentVariableA("STORIES_LCS_TEST", probeMode, sizeof(probeMode)) == 6 &&
                               std::string_view(probeMode) == "camera";
        InitialiseWorld(scm::eScriptMode::Strict);
        InitialiseSky();
        if (!CGenericGameStorage::ms_PendingLoad.empty())
        {
            m_Resumed = save::Unpack(std::move(CGenericGameStorage::ms_PendingLoad), &m_pScripts->m_VM);
            CGenericGameStorage::ms_PendingLoad.clear();
            // A resumed game skips the opening widescreen transition.
            m_pWorld->m_bHudHidden = false;
            m_pWorld->UpdateRadar();
            m_Output << "SAVE LCS globals=" << m_Image.Read<u32>(m_Image.m_nModelTable + 8) << "\n";
        }
        m_nPrevious = ms;
        for (unsigned pass = 0; pass < 512; ++pass)
        {
            const auto nextOwner = m_pScripts->m_VM.m_nNextOwnerId;
            m_pScripts->Process(0);
            if (m_pScripts->m_VM.m_nNextOwnerId == nextOwner)
                return;
        }
        throw std::runtime_error("LCS bootstrap thread limit");
    }

    void CGame::Process(unsigned ms)
    {
        if (m_bStopped)
            return;
        const bool vcs = m_Profile.story == eStory::VCS;
        try
        {
            if (!m_pScripts)
            {
                Require(host::SupportsExtendedModels(), "incompatible engine layout");
                auto opt = strstr(GetCommandLineA(), " -stories-office=");
                if (opt && strstr(GetCommandLineA(), " -stories-probe"))
                {
                    m_nOfficeAt = atoi(opt + 13);
                    Require(m_nOfficeAt >= 0 && m_nOfficeAt <= 139, "office seek range");
                    m_Output << "PREVIEW JERA1 at=" << m_nOfficeAt << "s (isolated animation test)\n";
                }
                PrepareSceneTest();
                m_bTestMission = strstr(GetCommandLineA(), " -stories-mission-test") &&
                                 strstr(GetCommandLineA(), " -stories-probe");
                m_bTestWorld = strstr(GetCommandLineA(), " -stories-world-test") &&
                               strstr(GetCommandLineA(), " -stories-probe");
                if (m_bTestMission)
                    m_Missing.open(fs::path(CFileMgr::Build) / "mission7-missing.tsv");
                m_bTestPager = CGenericGameStorage::Probe(" -stories-pager-test");
                m_bTestConsole = strstr(GetCommandLineA(), " -stories-console-test") &&
                                 strstr(GetCommandLineA(), " -stories-probe");
                m_bTrafficTest = strstr(GetCommandLineA(), " -stories-traffic-test") &&
                                 strstr(GetCommandLineA(), " -stories-probe");
                m_bSmoke =
                    strstr(GetCommandLineA(), " -stories-smoke") && strstr(GetCommandLineA(), " -stories-probe");
                Require(m_Profile.story == eStory::VCS, "VCS world requested by another story");
                m_Image.LoadFiles(ResourcePath("MAIN_SCM"), ResourcePath("MISSION_INDEX"), true, m_Profile.story);
                LogBuild(m_Image.m_Script);
                m_Output << "PACK MPACK4 VCS4 main=" << m_Image.m_Bytes.size()
                         << " archive=PS2.MAIN.SCM file=data/main.scm\n";
                auto mode = scm::eScriptMode::Gameplay;
                if (CFileMgr::HasArgument(" -stories-exploration"))
                    mode = scm::eScriptMode::Exploration;
                else if (CFileMgr::HasArgument(" -stories-strict") || CFileMgr::HasArgument(" -stories-probe"))
                    mode = scm::eScriptMode::Strict;
                InitialiseWorld(mode);
                InitialiseSky();
                if (m_bTestMission && CFileMgr::HasArgument(" -stories-campaign-resume"))
                {
                    Require(CGenericGameStorage::ms_PendingLoad.empty(), "unexpected second load request");
                    CGenericGameStorage::ms_PendingLoad =
                        save::Read(save::Path(fs::path(CFileMgr::Build) / "campaign-lab", 1));
                    m_Output << "TEST campaign resume\n" << std::flush;
                }
                if (!CGenericGameStorage::ms_PendingLoad.empty())
                {
                    m_Resumed = save::Unpack(std::move(CGenericGameStorage::ms_PendingLoad), &m_pScripts->m_VM);
                    CGenericGameStorage::ms_PendingLoad.clear();
                    // A loaded game skips the intro's hide/show HUD pair. Start
                    // visible so normal entrance markers and travel work too.
                    m_pWorld->m_bHudHidden = false;
                    m_pWorld->UpdateRadar();
                    m_Output << "SAVE read globals=" << m_Image.Read<u32>(m_Image.m_nModelTable + 8)
                             << " restart=MAIN\n"
                             << std::flush;
                }
                if (strstr(GetCommandLineA(), " -stories-tail") && strstr(GetCommandLineA(), " -stories-probe"))
                {
                    m_Output << "PREVIEW mission tail, office seek 138s\n";
                    m_pWorld->m_CutsceneMgr.m_nPreviewOffset = 138000;
                }
                m_nPrevious = ms;
                // Drain the init segments that do not wait; never unlock input here.
                for (int i = 0; i < 7 && !m_pWorld->m_Player.m_bSpawned; i++)
                    m_pScripts->Process(0);
            }
            m_pWorld->m_CutsceneMgr.Synchronise(*reinterpret_cast<bool*>(sa::addr::MenuActive));
            if (!*reinterpret_cast<bool*>(sa::addr::MenuActive))
            {
                unsigned dt = std::min(100u, ms - m_nPrevious);
                if (m_bTestWorld && (m_bWorldStarted || m_pWorld->m_bHandedOff))
                {
                    WorldTest(ms);
                }
                else if (!m_SceneQueue.empty())
                    SceneTest();
                else if (m_nOfficeAt < 0)
                {
                    if ((m_bTestWorld ||
                         (host::probe::enabled && strstr(GetCommandLineA(), " -stories-switch="))) &&
                        m_pScripts->GetMissionRequests(7) && m_pScripts->m_VM.m_nClock >= 2700 &&
                        !m_bRequestedSkip)
                    {
                        ProcessKey(VK_BACK);
                        m_bRequestedSkip = true;
                    }
                    Input();
                    if (m_bTestLiberty)
                        CampaignInputLiberty();
                    ++m_View.m_Debugger.m_nFrame;
                    m_pWorld->BeginPadFrame();
                    if (!vcs)
                        m_pWorld->SampleWeaponUse();
                    m_pWorld->m_CutsceneMgr.SampleAudio();
                    m_pWorld->CheckDeathArrest();
                    // The host may poll several times between 30 Hz script updates.
                    if (m_pScripts->ProcessFrame(dt))
                    {
                        m_pWorld->m_CutsceneMgr.FlushExtraMessage();
                        m_pWorld->m_bDetonatorUsed = false;
                        m_pWorld->m_bSniperTrace = false;
                    }
                    ProcessStorage();
                    RestorePlayer(ms);
                    m_pWorld->Process(dt, !m_Resumed || m_bRestored);
                    if (m_PadTest.enabled)
                        UpdatePadTest();
                    m_View.Update(dt);
                    // Some host damage paths bypass CEventDamage::AffectsPed.
                    // Apply the console's temporary player proofs only across
                    // the physics step. Trainer::Process restores them before SCM.
                    if (m_bTestGod && m_PadTest.enabled && m_PadTest.approach && !m_PadTest.failure && m_PadTest.owner)
                    {
                        auto& car = m_PadTest.protectedRemote;
                        if (car >= 0 && (m_pWorld->m_nRemoteOwner != m_PadTest.owner ||
                                         car != m_pWorld->m_nRemoteCar || car != m_pWorld->GetRemoteVehicle()))
                            car = -1;
                        m_View.m_Trainer.ProtectTestPlayer(*m_pWorld, car);
                    }
                    m_View.m_Debugger.EndFrame();
                    if (m_bTrafficTest && !m_bTestWorld && (vcs ? m_pWorld->m_bHandedOff : m_pWorld->m_bControlReady))
                        TrafficTest(ms);
                    if (!vcs && m_bTestLiberty && m_pWorld->m_bControlReady && (!m_Resumed || m_bRestored))
                        TransitTest(ms);
                    if (vcs && m_pWorld->m_bHandedOff)
                        m_pWorld->m_EntryExitMgr.Travel();
                    if ((!vcs && CGenericGameStorage::Probe(" -stories-save-store")) ||
                        (CGenericGameStorage::Probe(" -stories-save-resume") && m_bRestored) ||
                        CGenericGameStorage::Probe(" -stories-save-reload"))
                        SaveProbe(ms);
                }
                else if (m_nSample >= 6 && !m_pWorld->m_CutsceneMgr.m_bPlaying)
                {
                    auto& sa = m_pWorld->m_ScriptEngine;
                    sa.ExecuteCommand(sa::COMMAND_SET_PLAYER_CONTROL, m_pWorld->m_Player.m_nPlayer, 0);
                    sa.ExecuteCommand(sa::COMMAND_SWITCH_WIDESCREEN, 1);
                    sa.ExecuteCommand(sa::COMMAND_DISPLAY_HUD, 0);
                    sa.ExecuteCommand(sa::COMMAND_DISPLAY_RADAR, 0);
                    m_pWorld->m_CutsceneMgr.LoadCutsceneData("JERA1");
                    m_pWorld->m_CutsceneMgr.StartCutscene(unsigned(m_nOfficeAt) * 1000u);
                    sa.ExecuteCommand(sa::COMMAND_SET_FADING_COLOUR, 0, 0, 0);
                    sa.ExecuteCommand(sa::COMMAND_DO_FADE, 250, 1);
                }
                // A scene can also start here, or the optional early hook may
                // be unavailable on this host. Never advance twice in a tick.
                UpdateCutscene();
                m_pWorld->m_CutsceneMgr.UpdateOffscreenActors();
                if (vcs && !m_bTestWorld && !m_bTestConsole && !m_bTestPager && !m_bTestMission && !m_bSmoke &&
                    m_pScripts->GetMissionRequests(7) && !m_pWorld->m_bControlReady &&
                    !m_pWorld->m_CutsceneMgr.m_bPlaying && strstr(GetCommandLineA(), " -stories-probe") &&
                    !strstr(GetCommandLineA(), " -stories-trace-only"))
                {
                    for (const auto& [handle, route] : m_pWorld->m_Vehicles.m_Routes)
                        if (route.moving && m_pWorld->IsVehicleValid(handle))
                            host::probe::TraceWheels(handle, ms);
                    unsigned second = m_pScripts->m_VM.m_nClock / 1000;
                    if (second > m_nConvoyFrame && second <= 60)
                    {
                        m_nConvoyFrame = second;
                        for (auto& [h, path] : m_pWorld->m_Vehicles.m_Routes)
                            if (m_pWorld->IsVehicleValid(h))
                            {
                                auto p = m_pWorld->GetPosition(h, true);
                                m_Output << "ROUTE second=" << second << " at=" << p.x << "," << p.y << "," << p.z
                                         << " reference=" << path.here.x << "," << path.here.y << ","
                                         << path.here.z << "\n"
                                         << std::flush;
                            }
                        VcsSnapshot(620000 + second);
                    }
                }
            }
            m_bCutsceneUpdated = false;
            if (vcs || m_Profile.story == eStory::LCS)
                m_pWorld->m_Radio.Update(*m_pWorld, m_pWorld->m_bHandedOff,
                                         *reinterpret_cast<bool*>(sa::addr::MenuActive));
            if (m_nSample == 10 || m_nSample % 125 == 124 || (m_pWorld->m_bHandedOff && !m_nControlFrames))
                m_View.Dump();
            if (!m_bTestWorld && !m_bTestConsole && !m_bTestPager && !m_bTestMission && m_SceneQueue.empty())
                VcsProbe(m_pWorld->m_CutsceneMgr.m_nIndex, m_pWorld->m_CutsceneMgr.m_bPlaying,
                         m_pWorld->m_bHandedOff, ms);
            if (strstr(GetCommandLineA(), " -stories-weather-test") &&
                strstr(GetCommandLineA(), " -stories-probe"))
                ClimateProbe(ms);
            m_nPrevious = ms;
            // Suppress only the host game's own help popups during the intro.
            if (m_pWorld->m_CutsceneMgr.m_bPlaying)
                m_pWorld->m_ScriptEngine.ExecuteCommand(sa::COMMAND_CLEAR_HELP);
            if (m_pWorld->m_bHandedOff)
            {
                if (m_nControlFrames++ < 180 && m_nControlFrames % 6 == 1)
                    m_pWorld->Ground(m_pWorld->GetPosition(m_pWorld->m_Player.m_nActor), "handoff");
                auto pad = reinterpret_cast<const short*>(sa::addr::PadState);
                if (pad[0] != m_nPreviousX || pad[1] != m_nPreviousY)
                {
                    m_nPreviousX = pad[0];
                    m_nPreviousY = pad[1];
                    auto p = m_pWorld->GetPosition(m_pWorld->m_Player.m_nActor);
                    m_Output << "MOVE x=" << m_nPreviousX << " y=" << m_nPreviousY << " lock=" << pad[0x10e / 2]
                             << " player=" << p.x << "," << p.y << "," << p.z << "\n"
                             << std::flush;
                }
            }
            if (++m_nSample < 10 || m_nSample % 150 == 0)
            {
                m_Output << "TICK ms=" << ms << " threads=" << m_pScripts->m_VM.m_Active.size()
                         << " step=" << m_pScripts->m_VM.m_nSteps
                         << " padlock=" << *reinterpret_cast<const unsigned short*>(sa::addr::ControlsDisabled);
                if (m_pWorld->m_Player.m_bSpawned)
                {
                    auto& s = m_pWorld->m_ScriptEngine;
                    s.ExecuteCommand(sa::COMMAND_GET_CHAR_COORDINATES, m_pWorld->m_Player.m_nActor,
                                     sa::tScriptOutput{0}, sa::tScriptOutput{1}, sa::tScriptOutput{2});
                    m_Output << " pos=" << s.GetFloatResult(0) << "," << s.GetFloatResult(1) << ","
                             << s.GetFloatResult(2);
                    s.ExecuteCommand(sa::COMMAND_STORE_WANTED_LEVEL, m_pWorld->m_Player.m_nPlayer,
                                     sa::tScriptOutput{0});
                    m_Output << " wanted=" << s.GetResult();
                }
                m_Output << "\n" << std::flush;
            }
        }
        catch (const std::exception& e)
        {
            Halt(e);
        }
    }

    void CGame::Halt(const std::exception& e)
    {
        m_Output << "HALT " << e.what() << '\n' << std::flush;
        if (m_pScripts && !m_pScripts->m_Failure.empty())
        {
            auto& scripts = *m_pScripts;
            auto commandName = [this](unsigned raw)
            {
                auto it = m_View.m_Names.find(raw & 0x7fff);
                return it == m_View.m_Names.end() ? std::string{} : " " + it->second;
            };
            const auto& last = scripts.m_Recent[(scripts.m_nTrace - 1) % scripts.m_Recent.size()];
            m_View.m_Assertion = std::string(debug::CDebugMenu::tag[int(scripts.m_Status)]) + " " +
                                 scripts.m_Failure + commandName(last.opcode) + "\n" + e.what();
            std::ofstream report(fs::path(CFileMgr::Build) /
                             (m_Profile.story == eStory::LCS ? "lcs-assertion.txt" : "assertion.txt"));
            report << m_View.m_Assertion
                   << "\nRecent instructions (mission, pc, opcode, status, severity, command)\n";
            for (unsigned n = std::min<unsigned>(scripts.m_nTrace, scripts.m_Recent.size()); n; --n)
            {
                auto& row = scripts.m_Recent[(scripts.m_nTrace - n) % scripts.m_Recent.size()];
                report << std::dec << row.mission << " 0x" << std::hex << row.pc << " 0x" << row.opcode << " "
                       << debug::CDebugMenu::tag[int(row.status)] << " "
                       << scm::CScriptOpcodePolicy::Name(row.severity) << commandName(row.opcode) << "\n";
            }
            m_Output << "ASSERT " << m_View.m_Assertion << "\n" << std::flush;
            if (m_pWorld)
            {
                m_pWorld->m_CutsceneMgr.Synchronise(true);
                m_pWorld->m_Radio.Stop();
            }
        }
        else if (m_pWorld)
            m_pWorld->m_Radio.Stop();
        swimTest = false;
        testForkAxis = testReverse = 0;
        m_bStopped = true;
        m_View.m_Error = m_View.m_Assertion.empty() ? e.what() : m_View.m_Assertion;
        m_View.m_bConsole = true;
        m_View.Dump();
    }
} // namespace stories
