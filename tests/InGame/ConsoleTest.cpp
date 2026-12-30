#include "Core/GameResources.h"
#include "Core/Game.h"
#include "Game/VCS/ScriptCommands.h"
#include "Platform/SA/Host.h"
namespace stories
{
    using enum stories::vcs::eScriptCommands;
    // Use a private script image so the exercised mission remains unloaded in the live VM.
    static void CheckScriptAudio(std::ostream& log)
    {
        scm::CScriptImage image;
        image.LoadFiles(ResourcePath("MAIN_SCM"), ResourcePath("MISSION_INDEX"), true, eStory::VCS);
        image.LoadMission(44);
        auto scripts = std::make_unique<scm::CTheScripts>(image, log, scm::eScriptMode::Gameplay);
        auto radio = std::make_unique<CAERadioTrackManager>(*scripts);
        scm::CRunningScript thread;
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
            Require(issue(0x18635, 0x356) == (i >= 0 && i < 20) && radio->m_nNews == (i == 0 ? 33 : 52),
                    "news selection");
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
            scm::CRunningScript scratch;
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
                         << " inverted=" << inverted << "\n"
                         << std::flush;
                Require(upright && !inverted, "grounded vehicle upright test");
                vehicleTested = true;

                // Leave the command unbound in a separate VM to exercise the
                // gameplay policy without disabling any real engine handlers.
                std::ostringstream diagnostics;
                auto isolated =
                    std::make_unique<scm::CTheScripts>(vm.m_Image, diagnostics, scm::eScriptMode::Gameplay);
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
                            !isolated->m_bEnded && isolated->m_Failure.empty(),
                        "worker interrupted gameplay");
                m_Output << "SCM_TEST isolated worker suspended, main advanced, console=" << m_View.m_bConsole
                         << "\n"
                         << std::flush;
                // Replay real resident calls against the host with private locals.
                // These diagnostics must not pollute the strict session's counts.
                isolated->m_Dispatch = [&](scm::CRunningScript& t, const scm::tScriptCommand& d)
                { return world.ProcessScriptCommand(t, d); };
                for (const auto [ip, op] : {std::pair{0x37931, 0x142}, {0x354e6, 0x143}, {0x3893a, 0x41f}})
                {
                    for (int repeat = 0; repeat < 2; ++repeat)
                    {
                        root.m_nCurrentIP = ip;
                        root.m_bCondition = true;
                        root.m_nLogic = 3;
                        const auto expected = isolated->m_VM.ReadCommand(root);
                        Require(expected.op == unsigned(op) &&
                                    isolated->m_VM.ProcessNextCommand(root) == scm::CScriptVM::Continue &&
                                    root.m_nCurrentIP == expected.next && root.m_bCondition &&
                                    root.m_nLogic == 3 && isolated->m_Status == scm::eOpcodeStatus::Missing &&
                                    isolated->m_Severity ==
                                        (op == 0x41f ? scm::eScriptSeverity::Info : scm::eScriptSeverity::Warning),
                                "optional call interrupted the worker or changed its comparison");
                    }
                    m_Output << "SCM_TEST gameplay op=" << std::hex << op << std::dec
                             << " hits=" << isolated->m_Unsupported.at(op)
                             << " severity=" << scm::CScriptOpcodePolicy::Name(isolated->m_Severity)
                             << " advanced=1 console=" << m_View.m_bConsole << "\n";
                }
                Require(isolated->m_Reported.size() == 3 && !m_View.m_bConsole,
                        "optional call spam or console interruption");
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

    void CGame::TestEnemyCommand(unsigned frame)
    {
        auto& world = *m_pWorld;
        auto& engine = world.m_ScriptEngine;
        if (frame == 418)
        {
            // Disposable SA actors only. Leave the original script, locals and objectives untouched.
            const auto& scripts = world.m_Scripts.m_VM.m_Active;
            auto active = std::find_if(scripts.begin(), scripts.end(), [](const auto& t)
                                       { return t->m_bMissionScoped && !t->m_bFinished && !t->m_bSuspended; });
            Require(active != scripts.end(), "console test needs an active mission");
            const auto owner = (*active)->m_nOwnerId;
            const auto at = world.GetPosition(world.m_Player.m_nActor);
            const int model = world.m_ModelInfo.GetModelId(11);
            engine.ExecuteCommand(sa::COMMAND_REQUEST_MODEL, model);
            engine.ExecuteCommand(sa::COMMAND_LOAD_ALL_MODELS_NOW);
            Require(engine.ExecuteCommand(sa::COMMAND_HAS_MODEL_LOADED, model), "console test actor model");
            for (unsigned i = 0; i < m_aConsolePeds.size(); ++i)
            {
                auto& [ped, blip] = m_aConsolePeds[i];
                engine.ExecuteCommand(sa::COMMAND_CREATE_CHAR, 4, model, at.x + 2.f * i, at.y + 4.f, at.z,
                                      sa::tScriptOutput{0});
                ped = engine.GetResult();
                Require(ped > 0 && engine.ExecuteCommand(sa::COMMAND_DOES_CHAR_EXIST, ped), "console test ped");
                world.m_Peds.m_Peds.Register(ped, owner);
                engine.ExecuteCommand(sa::COMMAND_TASK_STAND_STILL, ped, -1);
                engine.ExecuteCommand(sa::COMMAND_ADD_BLIP_FOR_CHAR, ped, sa::tScriptOutput{0});
                blip = engine.GetResult();
                Require(blip != -1, "console test blip");
                world.m_Markers.AddPedBlip(blip, owner, ped);
                m_Output << "ENEMY_TEST index=" << i << " ped=" << ped << "\n";
            }
            engine.ExecuteCommand(sa::COMMAND_MARK_MODEL_AS_NO_LONGER_NEEDED, model);
            const int hidden = m_aConsolePeds[2].blip, friendly = m_aConsolePeds[3].blip;
            world.m_Markers.SetDisplay(hidden, 0);
            engine.ExecuteCommand(sa::COMMAND_CHANGE_BLIP_DISPLAY, hidden, 0);
            world.m_Markers.BlipStyle(friendly).colour = 2;
            engine.ExecuteCommand(sa::COMMAND_CHANGE_BLIP_COLOUR, friendly, 3);
            return;
        }

        const bool quick = frame == 1020;
        for (unsigned i = 0; i < m_aConsolePeds.size(); ++i)
        {
            const auto [ped, blip] = m_aConsolePeds[i];
            Require(world.IsPedValid(ped), "console test lost actor");
            const bool dead = engine.ExecuteCommand(sa::COMMAND_IS_CHAR_DEAD, ped);
            m_Output << "ENEMY_TEST input=" << (quick ? "T" : "F10") << " index=" << i << " dead=" << dead << "\n";
            Require(dead == (i < (quick ? 3u : 2u)), "console enemy selection or death task");
            if (quick)
            {
                world.m_Markers.RemoveBlip(blip);
                engine.ExecuteCommand(sa::COMMAND_REMOVE_BLIP, blip);
                world.m_Peds.m_Peds.Remove(ped);
                engine.ExecuteCommand(sa::COMMAND_DELETE_CHAR, ped);
            }
        }
        if (!quick)
        {
            const int blip = m_aConsolePeds[2].blip;
            world.m_Markers.SetDisplay(blip, 3);
            engine.ExecuteCommand(sa::COMMAND_CHANGE_BLIP_DISPLAY, blip, 3);
        }
    }

    // Exercise real command dispatch and SA readback on the disposable console-test player.
    static void TestTrainer(debug::CDebugMenu& menu, int car)
    {
        using namespace sa::addr;
        auto& world = *menu.m_pWorld;
        auto& engine = world.m_ScriptEngine;
        const auto actor = world.m_Player.m_nActor;
        const auto player = world.m_Player.m_nPlayer;
        auto& trainer = menu.m_Trainer;
        const auto run = [&](const char* text)
        {
            menu.m_Ui->System().RunCommand(text);
            menu.ProcessInput();
            menu.Update(0);
        };
        const auto checkBox = [](std::string_view expected)
        { Require(reinterpret_cast<const char*>(HelpMessage) == expected, "help box: " + std::string(expected)); };
        run("feed off");
        checkBox("Debug feed off");
        run("fps off");
        checkBox("FPS off");
        run("fps on");
        checkBox("FPS on");
        run("feed on");
        checkBox("Debug feed on");
        run("vid 411");
        checkBox("Unknown VCS vehicle ID.");
        run("wea rainy");
        Require(world.m_Weather.m_State.next == 2 && world.m_Weather.m_State.forced == -1, "one-shot rain");
        run("wea 0");
        Require(!world.m_Weather.m_State.next && world.m_Weather.m_State.forced == -1, "one-shot sun");
        run("time 18");
        checkBox("Time 18:00");
        run("time 18 30");
        checkBox("Time 18:30");
        run("time 24 30");
        run("time 12 60");
        engine.ExecuteCommand(sa::COMMAND_GET_TIME_OF_DAY, sa::tScriptOutput{0}, sa::tScriptOutput{1});
        Require(engine.GetResult() == 18 && engine.GetResult(1) == 30, "invalid time changed clock");
        auto& limit = *reinterpret_cast<const int*>(MaximumWantedLevel);
        const auto previous = limit;
        const auto wanted = [&]()
        {
            engine.ExecuteCommand(sa::COMMAND_STORE_WANTED_LEVEL, player, sa::tScriptOutput{0});
            return engine.GetResult();
        };
        run("wanted 5");
        Require(wanted() == 5 && limit >= 5, "wanted 5");
        run("wanted 6");
        run("wanted 7");
        Require(wanted() == 6 && limit == 6, "wanted 6 and invalid 7");
        run("wanted 0");
        Require(!wanted() && limit == previous, "wanted limit restoration");
        run("wanted 6");
        engine.ExecuteCommand(sa::COMMAND_CLEAR_WANTED_LEVEL, player);
        menu.Update(0);
        Require(!wanted() && limit == previous, "external clear limit restoration");
        run("wanted 6");
        // A subsequent script limit wins even if it equals the temporary debug limit.
        engine.ExecuteCommand(sa::COMMAND_SET_MAX_WANTED_LEVEL, 6);
        trainer.ScriptSetWantedLimit();
        run("wanted 0");
        Require(limit == 6, "script wanted limit was overwritten");
        engine.ExecuteCommand(sa::COMMAND_SET_MAX_WANTED_LEVEL, previous);
        engine.ExecuteCommand(sa::COMMAND_SET_CHAR_HEALTH, actor, 50);
        run("heal");
        engine.ExecuteCommand(sa::COMMAND_GET_CHAR_HEALTH, actor, sa::tScriptOutput{0});
        Require(engine.GetResult() == world.m_PlayerRules.MaxHealth(), "heal");
        run("armor");
        engine.ExecuteCommand(sa::COMMAND_GET_CHAR_ARMOUR, actor, sa::tScriptOutput{0});
        Require(engine.GetResult() == world.m_PlayerRules.MaxArmour(), "armor");
        const auto position = world.GetPosition(actor);
        engine.ExecuteCommand(sa::COMMAND_GET_CHAR_HEADING, actor, sa::tScriptOutput{0});
        const float heading = engine.GetFloatResult(0);
        auto* ped = reinterpret_cast<u8*(__cdecl*)(int)>(GetPed)(actor);
        auto& physics = *reinterpret_cast<u32*>(ped + PhysicalFlags);
        const u32 oldPhysics = physics;
        const auto collision = [&]
        { return *reinterpret_cast<u32*>(ped + EntityFlagsOffset) & EntityUsesCollision; };
        const auto oldCollision = collision();
        run("fly");
        checkBox("Airbrake Enabled");
        Require(trainer.Flying() && !collision() && !(physics & PhysicalGravity), "flight physics");
        for (const auto [fast, slow, height] :
             {std::tuple{false, false, 1.f}, {true, false, 5.f}, {false, true, 5.25f}})
        {
            trainer.SetFlightInput({0.f, 0.f, 1.f}, fast, slow);
            menu.ProcessInput();
            menu.Update(10);
            Require(std::abs(world.GetPosition(actor).z - position.z - height) < .01f, "flight speed");
        }
        trainer.FilterPad(true, true);
        menu.ProcessInput();
        menu.Update(10);
        Require(std::abs(world.GetPosition(actor).z - position.z - 5.25f) < .01f, "flight hover while typing");
        const auto before = world.GetPosition(actor);
        trainer.SetFlightInput({1.f, 1.f, -1.f}, false, false);
        menu.ProcessInput();
        menu.Update(10);
        const auto delta = world.GetPosition(actor) - before;
        const auto camera = *reinterpret_cast<const u8*>(ActiveCam);
        Require(camera < 3, "active camera");
        auto front = *reinterpret_cast<const CVector*>(CamFront + camera * CamSize);
        front.z = 0.f;
        front = front * (1.f / front.GetLength());
        Require((delta - CVector{front.x + front.y, front.y - front.x, -1.f}).GetLength() < .01f,
                "camera-relative diagonal flight");
        run("fly");
        checkBox("Airbrake Disabled");
        Require(!trainer.Flying() && collision() == oldCollision &&
                    !((physics ^ oldPhysics) & (PhysicalGravity | PhysicalDontApplySpeed)),
                "flight cleanup");
        engine.ExecuteCommand(sa::COMMAND_SET_CHAR_COORDINATES_NO_OFFSET, actor, position.x, position.y,
                              position.z);

        Require(car > 0 && engine.ExecuteCommand(sa::COMMAND_DOES_VEHICLE_EXIST, car), "missing test car");
        auto* vehicle = reinterpret_cast<u8*(__cdecl*)(int)>(GetVehicle)(car);
        const auto& flags = *reinterpret_cast<u32*>(vehicle + VehicleControlFlags);
        const auto& proofs = *reinterpret_cast<u32*>(vehicle + PhysicalFlags);
        run("god");
        checkBox("God mode enabled");
        Require((physics & PhysicalDamageProofs) == PhysicalDamageProofs, "player proofs");
        engine.ExecuteCommand(sa::COMMAND_WARP_CHAR_INTO_CAR, actor, car);
        const u32 oldFlags = flags, oldProofs = proofs;
        engine.ExecuteCommand(sa::COMMAND_SET_CAR_HEALTH, car, 500);
        run("fix");
        engine.ExecuteCommand(sa::COMMAND_GET_CAR_HEALTH, car, sa::tScriptOutput{0});
        Require(engine.GetResult() >= 1000 && !(flags & VehicleCanBeDamaged) && (flags & VehicleTyresDontBurst) &&
                    (proofs & PhysicalDamageProofs) == PhysicalDamageProofs,
                "vehicle repair and protection");
        run("fly");
        Require(!trainer.Flying(), "driver entered flight");
        engine.ExecuteCommand(sa::COMMAND_WARP_CHAR_FROM_CAR_TO_COORD, actor, position.x, position.y, position.z);
        menu.ProcessInput();
        menu.Update(0);
        Require(!((flags ^ oldFlags) & (VehicleCanBeDamaged | VehicleTyresDontBurst)) &&
                    !((proofs ^ oldProofs) & PhysicalDamageProofs),
                "vehicle protection after exit");
        engine.ExecuteCommand(sa::COMMAND_WARP_CHAR_INTO_CAR_AS_PASSENGER, actor, car, 0);
        run("fix");
        checkBox("Drive a vehicle to repair it.");
        Require(engine.ExecuteCommand(sa::COMMAND_IS_CHAR_IN_ANY_CAR, actor) &&
                    !((flags ^ oldFlags) & (VehicleCanBeDamaged | VehicleTyresDontBurst)) &&
                    !((proofs ^ oldProofs) & PhysicalDamageProofs),
                "passenger vehicle protection");
        engine.ExecuteCommand(sa::COMMAND_WARP_CHAR_FROM_CAR_TO_COORD, actor, position.x, position.y, position.z);
        run("god");
        checkBox("God mode disabled");
        Require(!((physics ^ oldPhysics) & PhysicalDamageProofs), "player protection after toggle");
        run("godemode on");
        Require(trainer.Invincible(), "godemode alias");
        menu.ProcessInput();
        engine.ExecuteCommand(sa::COMMAND_SET_CHAR_PROOFS, actor, 1, 0, 0, 1, 0);
        const u32 scriptPhysics = physics;
        menu.Update(0);
        run("godmode off");
        Require(!trainer.Invincible() && !((physics ^ scriptPhysics) & PhysicalDamageProofs),
                "godmode should preserve script proofs");
        physics = (physics & ~PhysicalDamageProofs) | (oldPhysics & PhysicalDamageProofs);
        engine.ExecuteCommand(sa::COMMAND_DELETE_CAR, car);
        engine.ExecuteCommand(sa::COMMAND_SET_CHAR_COORDINATES_NO_OFFSET, actor, position.x, position.y,
                              position.z);
        engine.ExecuteCommand(sa::COMMAND_SET_CHAR_HEADING, actor, heading);
        run("vid 270");
        checkBox("Spawned infernus");
        world.m_Scripts.m_Log << "TRAINER_TEST boxes weather time wanted health flight driver vid passed\n"
                              << std::flush;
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
                if (line.tone == debug::eFeedTone::Success)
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
        case 366:
            VcsTestMessage(WM_KEYDOWN, 'T');
            VcsTestMessage(WM_CHAR, 't');
            VcsTestMessage(WM_KEYUP, 'T');
            break;
        case 208:
            m_Output << "QUICK_TEST active=" << m_View.m_bQuick << " capture=" << VcsInput(0, 0)
                     << " draft=" << m_View.m_Ui->m_QuickBuffer.size() << "\n";
            break;
        case 219:
            m_Output << "QUICK_TEST submitted=" << !m_View.m_bQuick << " lines=" << m_View.m_Feed.Lines().size()
                     << "\n";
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
            debug::CDebugLog::Enable(true);
            for (int i = 0; i < 14; ++i)
                debug::CDebugLog::Warning("Console test line " + std::to_string(i));
            for (int i = 0; i < 23; ++i)
                host::LogLine("WARNING console test host");
            // Keep the simulated error identifiable in runtime and progress reports.
            m_Output << "QUICK_TEST ERROR console test stream\n";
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
            debug::CDebugLog::Enable(m_View.m_bFeed);
            break;
        case 354:
        {
            // Exercise a real optional instruction without touching the strict
            // session's script state, opcode counters or exported TSV.
            std::ostringstream log;
            auto vm =
                std::make_unique<scm::CTheScripts>(m_pScripts->m_VM.m_Image, log, scm::eScriptMode::Gameplay);
            auto& root = *vm->m_VM.m_Active.front();
            for (int i = 0; i < 23; ++i)
            {
                root.m_nCurrentIP = 0x37931;
                auto command = vm->m_VM.ReadCommand(root);
                Require(vm->m_VM.ProcessNextCommand(root) == scm::CScriptVM::Continue &&
                            vm->m_Status == scm::eOpcodeStatus::Missing &&
                            vm->m_Severity == scm::eScriptSeverity::Warning,
                        "feed probe did not produce a warning");
                m_View.QueueOpcode(root, command, vm->m_Status, vm->m_Severity);
            }
            break;
        }
        case 360:
            for (const auto& line : m_View.m_Feed.Lines())
                if (line.tone == debug::eFeedTone::Warning)
                    m_Output << "QUICK_TEST warning=" << line.count << " " << line.text << "\n";
            VcsSnapshot(310019);
            break;
        case 365:
        {
            // The handoff faces a bike and a wall. Turn the test player toward open ground.
            auto& engine = m_pWorld->m_ScriptEngine;
            const int actor = m_pWorld->m_Player.m_nActor;
            engine.ExecuteCommand(sa::COMMAND_GET_CHAR_HEADING, actor, sa::tScriptOutput{0});
            const float heading = engine.GetFloatResult(0);
            engine.ExecuteCommand(sa::COMMAND_SET_CHAR_HEADING, actor, heading + 155.f);
            engine.ExecuteCommand(sa::COMMAND_SET_CAMERA_BEHIND_PLAYER);
            m_Output << "CAR_TEST heading=" << heading << " turned=" << heading + 155.f << "\n";
            break;
        }
        case 371:
        {
            std::set<int> ids;
            for (const auto& [name, id] : m_View.m_Ui->m_Vehicles)
                ids.insert(id);
            m_Output << "CAR_TEST mapped=" << ids.size() << "\n";
            for (auto ch : std::string("ca"))
                VcsTestMessage(WM_CHAR, ch);
            break;
        }
        case 373:
        case 378:
            tap(VK_TAB);
            break;
        case 376:
            for (auto ch : std::string("fern"))
                VcsTestMessage(WM_CHAR, ch);
            break;
        case 382:
            m_Output << "CAR_TEST completed=" << m_View.m_Ui->m_QuickBuffer << "\n";
            tap(VK_RETURN);
            break;
        case 390:
            VcsSnapshot(310020);
            break;
        case 391:
            m_Output << "CAR_TEST help=" << reinterpret_cast<const char*>(sa::addr::HelpMessage) << "\n";
            for (const auto& line : m_View.m_Feed.Lines())
                if (line.tone == debug::eFeedTone::Success)
                    m_Output << "CAR_TEST quick=" << line.text << "\n";
            tap(VK_F10);
            break;
        case 540:
            m_View.m_Ui->System().RunCommand("fly");
            break;
        case 541:
            Require(m_View.m_Trainer.Flying(), "airbrake did not start");
            m_View.m_Trainer.SetFlightInput({0.f, 0.f, 1.f}, false, false);
            break;
        case 543:
            m_Output << "TRAINER_TEST hover at " << m_View.m_PlayerPos.z << "\n";
            break;
        case 575:
            Require(m_View.m_Trainer.Flying(), "airbrake stopped during gameplay");
            m_Output << "TRAINER_TEST hover after " << m_View.m_PlayerPos.z << "\n";
            m_View.m_Ui->System().RunCommand("fly");
            break;
        case 418:
        case 1020:
            TestEnemyCommand(f);
            break;
        case 720:
            TestEnemyCommand(f);
            tap('T');
            break;
        case 424:
            tap(VK_F10);
            break;
        case 520:
        {
            auto& engine = m_pWorld->m_ScriptEngine;
            int car = -1;
            for (const auto& item : m_View.m_Ui->System().Items())
            {
                int id, model, handle;
                if (std::sscanf(item.m_Data.c_str(), "Spawned %*s (VCS %d, SA %d, handle %d)", &id, &model,
                                &handle) != 3 ||
                    !engine.ExecuteCommand(sa::COMMAND_DOES_VEHICLE_EXIST, handle))
                    continue;
                engine.ExecuteCommand(sa::COMMAND_GET_CAR_MODEL, handle, sa::tScriptOutput{0});
                const auto actual = engine.GetResult();
                const auto player = m_pWorld->GetPosition(m_pWorld->m_Player.m_nActor);
                const auto vehicle = m_pWorld->GetPosition(handle, true);
                const float distance = (vehicle - player).GetLength();
                engine.ExecuteCommand(sa::COMMAND_GET_CHAR_HEADING, m_pWorld->m_Player.m_nActor,
                                      sa::tScriptOutput{0});
                const float angle = engine.GetFloatResult(0) * .01745329252f;
                const auto delta = vehicle - player;
                const float ahead = -std::sin(angle) * delta.x + std::cos(angle) * delta.y;
                const float lateral = std::cos(angle) * delta.x + std::sin(angle) * delta.y;
                if (id == 270)
                    car = handle;
                const auto clear =
                    reinterpret_cast<bool(__cdecl*)(const CVector&, const CVector&, bool, bool, bool, bool, bool,
                                                    bool, bool)>(sa::addr::GetIsLineOfSightClear);
                const bool visible = clear(player, vehicle, true, false, false, true, true, false, false);
                m_Output << "CAR_TEST vcs=" << id << " actual=" << actual << " distance=" << distance
                         << " owned=" << m_pWorld->m_Vehicles.m_Cars.Contains(handle) << " clear=" << visible
                         << " dz=" << (vehicle.z - player.z) << " ahead=" << ahead << " lateral=" << lateral
                         << "\n"
                         << std::flush;
            }
            TestTrainer(m_View, car);
            break;
        }
        }
        if (f > 1020 && !m_Captures.contains(310018))
        {
            const auto& lines = m_View.m_Feed.Lines();
            if (!lines.empty())
            {
                const auto age = GetTickCount64() - lines.back().time;
                if (age >= debug::CDebugFeed::HoldMs + debug::CDebugFeed::FadeMs / 2 &&
                    m_Captures.insert(310017).second)
                {
                    VcsSnapshot(310017);
                    m_Output << "QUICK_TEST fading=" << debug::CDebugFeed::Alpha(age) << "\n";
                }
            }
            else if (m_Captures.insert(310018).second)
            {
                VcsSnapshot(310018);
                auto& sys = m_View.m_Ui->System();
                sys.RunCommand("god on");
                m_View.ProcessInput();
                m_View.Update(0);
                sys.RunCommand("kill");
                m_nReportAt = f + 600;
                m_Output << "QUICK_TEST expired\n" << std::flush;
            }
        }
        else if (m_Captures.contains(310018) && !m_Captures.contains(310021))
        {
            // SET_CHAR_HEALTH 0 schedules SA's die task. Check its result on subsequent frames.
            Require(f < m_nReportAt, "kill with god on");
            if (m_pWorld->IsRestartingAfterDeath() ||
                m_pWorld->m_ScriptEngine.ExecuteCommand(sa::COMMAND_IS_CHAR_DEAD, m_pWorld->m_Player.m_nActor))
            {
                m_Captures.insert(310021);
                m_Output << "TRAINER_TEST kill passed\nUI_TEST end\n" << std::flush;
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
        cmd(394, "kill all");
        cmd(398, "car invalid_vehicle");
        cmd(405, "vn SANCHZE");
        cmd(409, "car sa");
        cmd(414, "car speeder");
        cmd(420, "kill enemy");
        cmd(728, "kill enemy");
    }
} // namespace stories
