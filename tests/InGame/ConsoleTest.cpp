#include "Core/Game.h"
#include "Platform/SA/Host.h"
namespace vcs
{
    // Use a private script image so the exercised mission remains unloaded in the live VM.
    static void CheckScriptAudio(std::ostream& log)
    {
        CScriptImage image;
        image.Load(fs::path(rootDir) / "data", true);
        image.LoadMission(44);
        auto scripts = std::make_unique<CTheScripts>(image, log, eScriptMode::Gameplay);
        auto radio = std::make_unique<CAERadioTrackManager>(*scripts);
        CRunningScript thread;
        auto issue = [&](u32 pc, unsigned id)
        {
            thread.m_nCurrentIP = pc;
            const auto d = scripts->m_VM.ReadCommand(thread);
            Require(d.op == id, "unexpected US audio opcode");
            return radio->ProcessAudioCommand(d, false);
        };
        const CVector centre{}, half{20.f, 0.f, 0.f}, edge{0.f, 0.f, 40.f};
        Require(issue(0xbfdd9, 0x417) && issue(0xc0830, 0x417), "audio zone registration");
        radio->UpdateZone(&half);
        Require(radio->m_nZone == 2 && radio->m_fZoneGain == .5f, "zone attenuation and priority");
        radio->UpdateZone(&edge);
        Require(radio->m_nZone == -1, "zone boundary");
        Require(issue(0xc048b, 0x418), "audio zone removal");
        radio->UpdateZone(&centre);
        Require(radio->m_nZone == 7 && radio->m_fZoneGain == 1.f, "second zone masked");
        Require(issue(0xc0a72, 0x418) && issue(0xc0a72, 0x418) && radio->m_AudioZones.empty(),
                "repeated zone cleanup");
        for (int i : {0, 19, 20, -1})
        {
            thread.m_aLocalVars[0] = i;
            Require(issue(0x18635, 0x356) == (i >= 0 && i < 20) &&
                        radio->m_nNews == (i == 0 ? 33 : 52), "news selection");
        }
        log << "AUDIO_TEST passed 0417 0418 0356 zones=2,7 news=33,52\n" << std::flush;
    }

    void CGame::PagerTest()
    {
        auto& world = *m_pWorld;
        auto& vm = m_pScripts->m_VM;
        if (!world.m_bHandedOff)
        {
            if (!m_bRequestedSkip && m_pScripts->GetMissionRequests(7) && vm.m_nClock >= 1800)
            {
                m_bRequestedSkip = true;
                ProcessKey(VK_BACK);
            }
            return;
        }
        if (world.m_bHudHidden || world.m_CutsceneMgr.m_bPlaying || m_nControlFrames < 20)
            return;

        // Read the original US instructions with isolated locals. Do not
        // start the empire thread or change any mission variables or cash.
        auto dispatch = [&](u32 pc, unsigned opcode, unsigned slot, int value)
        {
            CRunningScript scratch;
            scratch.m_nCurrentIP = pc;
            scratch.m_aLocalVars.at(slot) = value;
            const auto command = vm.ReadCommand(scratch);
            Require(command.op == opcode && world.ProcessScriptCommand(scratch, command), "test dispatch failed");
            return scratch.m_bCondition;
        };
        auto& pager = world.m_Hud.m_Pager;
        auto checkPager = [&](bool visible)
        {
            Require(dispatch(0x1a118, COMMAND_IS_HELP_MESSAGE_BEING_DISPLAYED, 0, 0) == visible &&
                        dispatch(0x1a18e, COMMAND_IS_HELP_MESSAGE_BEING_DISPLAYED, 0, 0) != visible,
                    "pager visibility and negation");
        };
        if (m_Captures.insert(661000).second)
        {
            CheckScriptAudio(m_Output);
            Require(!pager.Count(), "pager already active");
            checkPager(false);
            dispatch(0x176b1, COMMAND_ADD_PAGER_MESSAGE_WITH_NUMBER, 3, 12500);
            Require(pager.Count() == 1, "numbered message not queued");
            m_nReportAt = vm.m_nClock + 12000;
            bool vehicleTested = false;
            for (const auto& [handle, owner] : world.m_Vehicles.m_Cars.Entries())
            {
                if (!world.IsVehicleValid(handle))
                    continue;
                const bool wet = dispatch(0x32952, COMMAND_IS_CAR_IN_WATER, 0, handle);
                const bool upright = dispatch(0x32eaa, COMMAND_IS_CAR_UPRIGHT, 0, handle);
                const bool inverted = dispatch(0x32e94, COMMAND_IS_CAR_UPRIGHT, 0, handle);
                m_Output << "PAGER_TEST vehicle=" << handle << " inWater=" << wet << " upright=" << upright
                         << " inverted=" << inverted << "\n" << std::flush;
                Require(upright && !inverted, "grounded vehicle upright test");
                vehicleTested = true;

                // Leave the command unbound in a separate VM to exercise the
                // gameplay policy without disabling any real engine handlers.
                std::ostringstream diagnostics;
                auto isolated = std::make_unique<CTheScripts>(vm.m_Image, diagnostics, eScriptMode::Gameplay);
                isolated->m_CanSuspendWorker = m_pScripts->m_CanSuspendWorker;
                auto& root = *isolated->m_VM.m_Active.front();
                root.m_nCurrentIP = 0x79c0;
                isolated->m_VM.ProcessNextCommand(root);
                Require(isolated->m_VM.m_Active.size() == 2, "worker launch");
                auto& worker = *isolated->m_VM.m_Active.back();
                worker.m_nCurrentIP = 0x32e94;
                worker.m_aLocalVars[0] = handle;
                root.m_nCurrentIP = 0x325f4;
                const auto next = isolated->m_VM.ReadCommand(root).next;
                isolated->Process(1);
                Require(worker.m_bSuspended && worker.m_nCurrentIP == 0x32e94 && root.m_nCurrentIP == next &&
                            !isolated->m_bEnded && isolated->m_Failure.empty(), "worker interrupted gameplay");
                m_Output << "SCM_TEST isolated worker suspended, main advanced, console=" << m_View.m_bConsole
                         << "\n" << std::flush;
                // Replay real resident calls against the host with private locals.
                // These diagnostics must not pollute the strict session's counts.
                isolated->m_Dispatch = [&](CRunningScript& t, const tScriptCommand& d)
                {
                    return world.ProcessScriptCommand(t, d);
                };
                for (const auto [ip, op] : {std::pair{0x37931, 0x142},
                                             {0x354e6, 0x143}, {0x3893a, 0x41f}})
                {
                    for (int repeat = 0; repeat < 2; ++repeat)
                    {
                        root.m_nCurrentIP = ip;
                        root.m_bCondition = true;
                        root.m_nLogic = 3;
                        const auto expected = isolated->m_VM.ReadCommand(root);
                        Require(expected.op == unsigned(op) && isolated->m_VM.ProcessNextCommand(root) == CScriptVM::Continue &&
                                    root.m_nCurrentIP == expected.next && root.m_bCondition && root.m_nLogic == 3 &&
                                    isolated->m_Status == eOpcodeStatus::Missing &&
                                    isolated->m_Severity == (op == 0x41f ? eScriptSeverity::Info : eScriptSeverity::Warning),
                                "optional call interrupted the worker or changed its comparison");
                    }
                    m_Output << "SCM_TEST gameplay op=" << std::hex << op << std::dec << " hits="
                             << isolated->m_Unsupported.at(op) << " severity=" << CScriptOpcodePolicy::Name(isolated->m_Severity)
                             << " advanced=1 console=" << m_View.m_bConsole << "\n";
                }
                Require(isolated->m_Reported.size() == 3 && !m_View.m_bConsole, "optional call spam or console interruption");
                break;
            }
            Require(vehicleTested, "missing vehicle for script tests");
        }
        const auto line = pager.Display();
        if (line.find("$12500") != std::string::npos && m_Captures.insert(661001).second)
        {
            checkPager(true);
            VcsSnapshot(661001);
            m_Output << "PAGER_TEST amount=[" << line << "]\n" << std::flush;
            m_nReportAt = vm.m_nClock + 400;
        }
        if (vm.m_nClock < m_nReportAt)
            return;
        Require(m_Captures.contains(661001), "pager amount timeout");
        if (m_Captures.insert(661002).second)
        {
            dispatch(0x165c4, COMMAND_CLEAR_PAGER, 0, 0);
            Require(!pager.Count() && pager.Display().empty(), "pager clear");
            m_nReportAt = vm.m_nClock + 2000;
            return;
        }
        Require(pager.Offset() == CPager::HiddenOffset, "pager did not slide out");
        checkPager(false);
        VcsSnapshot(661002);
        m_Output << "PAGER_TEST passed\n" << std::flush;
        m_bTestPager = false;
    }

    void CGame::ConsoleTest()
    {
        auto tap = [](unsigned key)
        {
            VcsTestMessage(key == VK_F10 ? WM_SYSKEYDOWN : WM_KEYDOWN, key);
            VcsTestMessage(key == VK_F10 ? WM_SYSKEYUP : WM_KEYUP, key);
        };
        if (!m_pWorld->m_bHandedOff)
        {
            if (!m_bRequestedSkip && m_pScripts->GetMissionRequests(7) && m_pScripts->m_VM.m_nClock >= 1800)
            {
                m_bRequestedSkip = true;
                tap(VK_BACK);
                m_Output << "UI_TEST skip all\n" << std::flush;
            }
            return;
        }
        auto f = m_nControlFrames;
        auto cmd = [&](unsigned frame, const char* text)
        {
            if (f == frame)
            {
                m_Output << "UI_TEST enter " << text << "\n" << std::flush;
                for (auto p = text; *p; p++)
                    VcsTestMessage(WM_CHAR, unsigned(*p));
            }
            if (f == frame + 1)
                VcsTestMessage(WM_KEYDOWN, VK_RETURN);
            if (f == frame + 2)
                VcsTestMessage(WM_KEYUP, VK_RETURN);
        };
        auto check = [&](unsigned n)
        {
            VcsSnapshot(310000 + n);
            m_Output << "UI_TEST frame=" << n << " open=" << m_View.m_bConsole
                     << " tab=" << (m_View.m_bShowOpcodes ? "SCM" : "Console")
                     << " lines=" << (m_View.m_Ui ? m_View.m_Ui->System().Items().size() : 0)
                     << " rows=" << m_View.m_nVisibleRows << " frozen=" << m_View.m_bFrozen
                     << " shown=" << m_View.m_nRenderedSteps << " actual=" << m_View.m_nSteps
                     << " filter=" << m_View.m_nOnlyStatus << " op=" << m_View.m_nOnlyOp << "\n"
                     << std::flush;
        };
        switch (f)
        {
        case 1:
            for (const auto& line : m_View.m_Feed.Lines())
                if (line.tone == eFeedTone::Success)
                    m_Output << "QUICK_TEST created=" << line.count << " " << line.text << "\n";
            VcsTestMessage(WM_KEYDOWN, 'T');
            VcsTestMessage(WM_CHAR, 't');
            VcsTestMessage(WM_KEYUP, 'T');
            break;
        case 5:
            m_Output << "QUICK_TEST first=" << m_View.m_bQuick << " console=" << m_View.m_bConsole << "\n";
            tap(VK_ESCAPE);
            break;
        case 8:
            tap(VK_F10);
            break;
        case 16:
            check(1);
            break;
        case 26:
            check(2);
            break;
        case 65:
            check(3);
            break;
        case 73:
            tap(VK_F7);
            break;
        case 79:
            check(4);
            break;
        case 84:
            check(5);
            break;
        case 85:
            tap(VK_F6);
            break;
        case 91:
            check(6);
            break;
        case 99:
            check(7);
            break;
        case 100:
            tap(VK_F6);
            break;
        case 104:
            tap(VK_F7);
            break;
        case 119:
            check(8);
            break;
        case 121:
            tap(VK_F7);
            break;
        case 135:
            check(9);
            break;
        case 137:
            tap(VK_F7);
            break;
        case 151:
            check(10);
            break;
        case 153:
            tap(VK_F7);
            break;
        case 184:
            check(11);
            break;
        case 188:
            tap(VK_F8);
            break;
        case 193:
            tap(VK_F10);
            break;
        case 198:
            check(12);
            break;
        case 202:
        case 226:
        case 266:
        case 282:
        case 300:
        case 320:
        case 342:
            VcsTestMessage(WM_KEYDOWN, 'T');
            VcsTestMessage(WM_CHAR, 't');
            VcsTestMessage(WM_KEYUP, 'T');
            break;
        case 208:
            m_Output << "QUICK_TEST active=" << m_View.m_bQuick << " capture=" << VcsInput(0, 0)
                     << " draft=" << m_View.m_Ui->m_QuickBuffer.size() << "\n";
            break;
        case 219:
            m_Output << "QUICK_TEST submitted=" << !m_View.m_bQuick << " lines=" << m_View.m_Feed.Lines().size() << "\n";
            VcsSnapshot(310013);
            break;
        case 240:
            m_Output << "QUICK_TEST tracking=" << m_View.m_nWatchOp << " open=" << m_View.m_bQuick << "\n";
            VcsSnapshot(310014);
            break;
        case 260:
            VcsSnapshot(310015);
            for (const auto& line : m_View.m_Feed.Lines())
                m_Output << "QUICK_TEST repeat=" << line.count << " text=" << line.text << "\n";
            break;
        case 288:
            for (auto ch : std::string("skip"))
                VcsTestMessage(WM_CHAR, ch);
            break;
        case 292:
            VcsSnapshot(310016);
            tap(VK_ESCAPE);
            break;
        case 297:
            m_Output << "QUICK_TEST cancel=" << !m_View.m_bQuick << " capture=" << VcsInput(0, 0)
                     << " watch=" << m_View.m_nWatchOp << " console=" << m_View.m_bConsole << "\n";
            break;
        case 314:
            for (const auto& line : m_View.m_Feed.Lines())
                m_Output << "QUICK_TEST tone=" << int(line.tone) << " text=" << line.text << "\n";
            break;
        case 335:
            m_Output << "QUICK_TEST clear=" << m_View.m_Feed.Lines().empty() << "\n";
            CDebugLog::Enable(true);
            for (int i = 0; i < 14; ++i)
                CDebugLog::Warning("Console test line " + std::to_string(i));
            for (int i = 0; i < 23; ++i)
                host::LogLine("WARNING console test host");
            m_Output << "RESOURCE ERROR console test stream\n";
            break;
        case 338:
            for (const auto& line : m_View.m_Feed.Lines())
                if (line.text.ends_with("console test host") || line.text.ends_with("console test stream"))
                    m_Output << "QUICK_TEST global=" << int(line.tone) << " count=" << line.count << "\n";
            tap(VK_PRIOR);
            break;
        case 340:
            m_Output << "QUICK_TEST browsing=" << m_View.m_Feed.Browsing() << " rows=" << m_View.m_Feed.Rows()
                     << " end=" << m_View.m_Feed.ScrollEnd(GetTickCount64()) << "\n";
            tap(VK_NEXT);
            break;
        case 341:
            tap(VK_END);
            CDebugLog::Enable(m_View.m_bFeed);
            break;
        case 354:
        {
            // Exercise a real optional instruction without touching the strict
            // session's script state, opcode counters or exported TSV.
            std::ostringstream log;
            auto vm = std::make_unique<CTheScripts>(m_pScripts->m_VM.m_Image, log, eScriptMode::Gameplay);
            auto& root = *vm->m_VM.m_Active.front();
            for (int i = 0; i < 23; ++i)
            {
                root.m_nCurrentIP = 0x37931;
                auto command = vm->m_VM.ReadCommand(root);
                Require(vm->m_VM.ProcessNextCommand(root) == CScriptVM::Continue &&
                            vm->m_Status == eOpcodeStatus::Missing && vm->m_Severity == eScriptSeverity::Warning,
                        "feed probe did not produce a warning");
                m_View.QueueOpcode(root, command, vm->m_Status, vm->m_Severity);
            }
            break;
        }
        case 360:
            for (const auto& line : m_View.m_Feed.Lines())
                if (line.tone == eFeedTone::Warning)
                    m_Output << "QUICK_TEST warning=" << line.count << " " << line.text << "\n";
            VcsSnapshot(310019);
            break;
        }
        if (f > 360 && !m_Captures.contains(310018))
        {
            const auto& lines = m_View.m_Feed.Lines();
            if (!lines.empty())
            {
                const auto age = GetTickCount64() - lines.back().time;
                if (age >= CDebugFeed::HoldMs + CDebugFeed::FadeMs / 2 && m_Captures.insert(310017).second)
                {
                    VcsSnapshot(310017);
                    m_Output << "QUICK_TEST fading=" << CDebugFeed::Alpha(age) << "\n";
                }
            }
            else if (m_Captures.insert(310018).second)
            {
                VcsSnapshot(310018);
                m_Output << "QUICK_TEST expired\nUI_TEST end\n" << std::flush;
            }
        }
        cmd(28, "stats");
        cmd(32, "op 028E");
        cmd(36, "model 252");
        cmd(40, "pos");
        cmd(44, "radio");
        cmd(48, "unknown");
        cmd(52, "warnings");
        cmd(56, "errors");
        cmd(60, "fatal");
        cmd(63, "op set_radio_channel");
        cmd(66, "op COMMAND_IS_HELP_MESSAGE_BEING_DISPLAYED");
        cmd(69, "op 8474");
        cmd(110, "watch MISSING");
        cmd(127, "watch GET_PAD_STATE");
        cmd(143, "live");
        cmd(156, "threads");
        cmd(159, "warning 00D9");
        cmd(162, "strict off");
        cmd(166, "op is_pager_displayed");
        cmd(170, "warning add_one_off_sound");
        cmd(174, "clear");
        cmd(180, "stats");
        cmd(210, "op set_radio_channel");
        cmd(232, "watch 01A9");
        cmd(272, "live");
        cmd(306, "bogus_scm_command");
        cmd(326, "clear");
        cmd(348, "stats");
    }
} // namespace vcs
