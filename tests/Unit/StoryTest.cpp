#include "Scripts/Script.h"
#include <iostream>

using namespace stories;
using namespace stories::scm;

template <class F> static void ExpectError(F test)
{
    try
    {
        test();
    }
    catch (const std::exception&)
    {
        return;
    }
    throw std::runtime_error("invalid script accepted");
}

static void CheckVcsMessages(const CScriptImage& full)
{
    auto vm = std::make_unique<CScriptVM>(full);
    CRunningScript thread;
    auto read = [&](u32 ip, u32 next, eOperation operation)
    {
        thread.m_nCurrentIP = ip;
        auto d = vm->ReadCommand(thread);
        Require(d.operation == operation && d.next == next && !d.neg, "VCS text command boundary");
        return d;
    };
    const auto queued = read(0x354e6, 0x354f4, eOperation::PrintBigQ);
    const auto clear = read(0x382c8, 0x382d2, eOperation::ClearThisBigPrint);
    Require(queued.args[0].val.str == "USJ_P" && queued.args[1].AsInt() == 2000 && queued.args[2].AsInt() == 8 &&
                clear.args[0].val.str == "NUMBER",
            "VCS title queue and cancellation keys");
    const auto two = read(0x9ef3f, 0x9ef53, eOperation::PrintWith2NumbersBig);
    const auto three = read(0x32715, 0x32728, eOperation::PrintWith3Numbers);
    Require(two.args[1].ptr == &vm->m_aScriptSpace[5813] && two.args[2].ptr == &vm->m_aScriptSpace[5812] &&
                two.args[3].AsInt() == 5000 && two.args[4].AsInt() == 8 && three.args[1].index == 8 &&
                three.args[2].index == 50 && three.args[3].index == 47 && three.args[4].AsInt() == 3000,
            "VCS number order and display durations");
    const auto inserted = read(0x31937, 0x31948, eOperation::PrintStringInStringNow);
    const auto length = read(0x3ab88, 0x3ab8e, eOperation::GetLengthOfTextEntry);
    Require(inserted.args[1].ptr == &thread.m_aLocalVars[58] && length.args[0].ptr == &thread.m_aLocalVars[0] &&
                length.args[1].ptr == &thread.m_aLocalVars[18],
            "VCS dynamic GXT labels and writable length");
    const auto plain = read(0x90e8a, 0x90e97, eOperation::PrintNowNoBrief);
    const auto numbered = read(0x63257, 0x63267, eOperation::PrintWithNumberNowNoBrief);
    Require(CScriptVM::IsFrameBrief(plain.args[1].AsInt()) && CScriptVM::IsFrameBrief(numbered.args[2].AsInt()),
            "VCS transient activity captions");
    const auto audio = read(0x24368, 0x2436f, eOperation::SetMissionAudioPosition);
    Require(audio.args[0].ptr == &vm->m_aScriptSpace[3435] && audio.args[3].ptr == &thread.m_aLocalVars[3],
            "VCS positioned voice slot and vector");
    Require(read(0x384d3, 0x384d5, eOperation::DoesGameWantToDrawHud).args.empty() &&
                read(0x85fbb, 0x85fbf, eOperation::SetTextRightJustify).args[0].AsInt() == 1 &&
                read(0x86f26, 0x86f29, eOperation::SetTextJustify).args[0].AsInt() == 0,
            "VCS HUD query and alignment flags");
}

static void CheckImage(eStory story, const fs::path& path)
{
    CScriptImage full, split;
    full.Load(path, false, story);
    split.Load(path, true, story);
    if (story == eStory::VCS)
        CheckVcsMessages(full);
    const auto& profile = full.Profile();
    Require(full.m_Checksum == profile.digest && split.m_Checksum == profile.residentDigest &&
                full.m_Offsets.size() == profile.count + 1 && full.m_Offsets == split.m_Offsets &&
                split.m_Bytes.size() == profile.resident &&
                std::equal(split.m_Bytes.begin(), split.m_Bytes.end(), full.m_Bytes.begin()),
            "resident mismatch");
    ExpectError([&] { split.Read<u8>(profile.resident); });
    for (u32 i = 0; i < profile.count; ++i)
    {
        split.LoadMission(i);
        auto& chunk = split.m_Segments[i];
        Require(std::equal(chunk.begin(), chunk.end(), full.m_Bytes.begin() + full.m_Offsets[i],
                           full.m_Bytes.begin() + full.m_Offsets[i + 1]),
                "segment mismatch");
        ExpectError([&] { split.Read<u32>(split.m_Offsets[i + 1] - 1); });
    }
    ExpectError([&] { split.LoadMission(profile.count); });
    ExpectError([&] { full.Load(path, false, story == eStory::VCS ? eStory::LCS : eStory::VCS); });
    Require(full.m_Checksum == profile.digest, "failed load changed image");
    Bytes raw(8 + profile.resident);
    std::ifstream stream(path / "main.scm", std::ios::binary);
    Require(bool(stream.read(reinterpret_cast<char*>(raw.data()), raw.size())), "fixture read");
    ExpectError([&] { ReadLayout(std::span(raw).first(7), profile); });
    const auto table = full.Read<u32>(full.m_nModelTable + 3);
    const auto modelCount = story == eStory::LCS ? 297u : 105u;
    Require(full.GetModelCount() == modelCount && split.GetModelCount() == modelCount,
            "unexpected model table length");
    for (int i = 1; i < int(modelCount); ++i)
        Require(full.GetModelName(-i) == split.GetModelName(-i), "model reference mismatch");
    Require(story == eStory::LCS ? split.GetModelName(-203) == "CHNABANKDOOR"
                                 : split.GetModelName(-1) == "PICKUPSAVE",
            "wrong model name");
    for (int invalid : {0, 1, -int(modelCount), std::numeric_limits<int>::min()})
        ExpectError([&] { split.GetModelName(invalid); });
    const auto names = table - 24 * modelCount;
    auto unterminated = raw;
    std::fill_n(unterminated.begin() + 8 + names + 24, 24, 'x');
    ExpectError([&] { ReadLayout(unterminated, profile); });
    for (u32 at :
         {8u, 11u, 8 + full.m_nModelTable + 8, 8 + names - 4, 8 + table + 16, 8 + table + 20, 8 + table + 24})
    {
        auto invalid = raw;
        std::fill_n(invalid.begin() + at, 4, 0xff);
        ExpectError([&] { ReadLayout(invalid, profile); });
    }
    std::ostringstream log;
    // Host frames must not consume a latched input event until the VM ticks.
    {
        auto scheduler = std::make_unique<CTheScripts>(full, log, eScriptMode::Strict);
        scheduler->m_VM.m_Active.front()->m_bSuspended = true;
        int frames = 0;
        scheduler->m_BeginFrame = [&] { ++frames; };
        for (int i = 0; i < 4; ++i)
            Require(!scheduler->ProcessFrame(8), "subframe consumed an input event");
        Require(scheduler->ProcessFrame(1) && !scheduler->ProcessFrame(8) && scheduler->ProcessFrame(25),
                "scheduler must consume input once per 30 Hz update");
        Require(frames == 2 && CScriptVM::IsFrameBrief(1) && !CScriptVM::IsFrameBrief(0) &&
                    !CScriptVM::IsFrameBrief(6000),
                "subframes must preserve transient script output");
    }
    for (unsigned fps : {30, 60, 75, 120, 144, 240})
    {
        auto scheduler = std::make_unique<CTheScripts>(full, log, eScriptMode::Strict);
        scheduler->m_VM.m_Active.front()->m_bSuspended = true;
        unsigned previous = 0, ticks = 0;
        scheduler->m_BeginFrame = [&] { ++ticks; };
        for (unsigned i = 1; i <= 2 * fps; ++i)
        {
            const unsigned now = i * 1000 / fps;
            scheduler->ProcessFrame(now - previous);
            Require(ticks == (now * CScriptVM::FramesPerSecond + CScriptVM::FramesPerSecond - 1) / 1000,
                    "frame output expired between script ticks");
            previous = now;
        }
    }
    auto run = std::make_unique<CTheScripts>(full, log, eScriptMode::Strict);
    std::vector<u32> ips;
    run->m_Observe = [&](const auto&, const auto& d, auto) { ips.push_back(d.pc); };
    ExpectError([&] { run->Process(0); });
    const bool lcs = story == eStory::LCS;
    const u32 firstHost = lcs ? 0x6664 : 0x7814;
    Require(ips == std::vector<u32>{0, full.m_nModelTable, table, full.m_nEntry, firstHost} &&
                run->m_Status == eOpcodeStatus::Missing && run->m_VM.m_Active.front()->m_nCurrentIP == firstHost,
            "strict startup crossed a missing host operation");
    Require(full.Lookup(lcs ? 0xbf : 0x5a).operation == eOperation::GetTime &&
                full.Lookup(lcs ? 0x16f : 0xc9).operation == eOperation::Fade,
            "shared mapping");
    std::cout << profile.release << " full and split matched " << profile.count << " segments, startup verified\n";
}

static void CheckRouting()
{
    CScriptImage image;
    image.Load("build/disc/lcs", false, eStory::LCS);
    auto vm = std::make_unique<CScriptVM>(image);
    CRunningScript t;
    t.m_nCurrentIP = image.m_nEntry;
    auto name = vm->ReadCommand(t);
    Require(name.args[0].val.str == "MAIN" && name.next == 0x6664, "LCS name width");
    t.m_nCurrentIP = 0x667f;
    auto build = vm->ReadCommand(t);
    Require(build.neg && build.operation == eOperation::IsE3Build && build.next == 0x6681,
            "invalid LCS build predicate");
    t.m_nCurrentIP = 0x6c55;
    vm->ProcessNextCommand(t);
    Require(vm->m_aScriptSpace[0x19a].AsInt() == 58000 && t.m_nCurrentIP == 0x6c5e,
            "wrong global block for LCS assignment");
    const auto& vcsCommands = GetScriptFormat(eStory::VCS).commands;
    Require(vcsCommands[0x23].operation == eOperation::Terminate &&
                vcsCommands[0x29].operation == eOperation::AddInteger &&
                vcsCommands[0xbf].operation == eOperation::ChangeBlipScale,
            "VCS operation collision");
    Require(vcsCommands[0x34a].operation == GetScriptFormat(eStory::LCS).commands[0x572].operation &&
                vcsCommands[0x34a].operation == eOperation::DoesCharExist,
            "shared handle lookup");
    const auto& liberty = GetScriptFormat(eStory::LCS).commands;
    // Decode the original resident camera handoff after a skippable pan.
    t.m_nCurrentIP = 0x7c8d;
    const auto behind = vm->ReadCommand(t);
    t.m_nCurrentIP = behind.next;
    const auto restore = vm->ReadCommand(t);
    Require(behind.operation == eOperation::SetCameraBehindPlayer && behind.args.empty() &&
                behind.next == 0x7c8f && restore.operation == eOperation::RestoreCameraJumpcut &&
                restore.args.empty() && restore.next == 0x7c91 &&
                behind.operation == vcsCommands[0x221].operation &&
                restore.operation == vcsCommands[0x1cf].operation,
            "LCS camera handoff must use the shared pan-cancelling restore");
    Require(liberty[0x16b].operation == eOperation::DimBlip &&
                liberty[0x16c].operation == eOperation::AddBlipForCoordOld &&
                liberty[0x16d].operation == eOperation::ChangeBlipScale &&
                liberty[0x18c].operation == eOperation::AddBlipForChar &&
                liberty[0x18d].operation == eOperation::AddBlipForObject &&
                liberty[0x190].operation == eOperation::ChangeBlipDisplay &&
                liberty[0x2ac].operation == eOperation::AddSpriteBlipForContactPoint &&
                liberty[0x3e1].operation == eOperation::AddBlipForPickup &&
                liberty[0x586].operation == eOperation::DisplayRadar,
            "LCS radar and trace operations");
    Require(vcsCommands[0xa9].operation == eOperation::CreateCarGenerator &&
                vcsCommands[0xa9].operation == liberty[0x150].operation &&
                vcsCommands[0xaa].operation == eOperation::SwitchCarGenerator &&
                vcsCommands[0xaa].operation == liberty[0x151].operation,
            "shared parked vehicle generator operations");
    // Decode the original marker pair and its separate, negatable car check.
    // The SA opcode numbers are unrelated to the LCS stream.
    t.m_nCurrentIP = 0x4b7cd;
    const auto sphere = vm->ReadCommand(t);
    Require(sphere.operation == eOperation::AddSphere && sphere.next == 0x4b7da && sphere.args.size() == 5 &&
                sphere.args[3].AsFloat() == 5.f && sphere.args[4].ptr,
            "LCS sphere parameters");
    t.m_nCurrentIP = sphere.next;
    const auto blip = vm->ReadCommand(t);
    Require(blip.operation == eOperation::AddBlipForCoord && blip.next == 0x4b7e4 && blip.args.size() == 4 &&
                blip.args[3].ptr && blip.args[3].ptr != sphere.args[4].ptr,
            "LCS blip output aliases sphere");
    t.m_nCurrentIP = 0x4a49b;
    const auto locate = vm->ReadCommand(t);
    Require(locate.operation == eOperation::LocatePlayerInCar3D && locate.args.size() == 8 &&
                locate.args[7].AsInt() == 0 && locate.neg == bool(image.Read<uint16_t>(0x4a49b) & 0x8000),
            "LCS car location predicate");
    t.m_nCurrentIP = 0x1cf7c;
    const auto speed = vm->ReadCommand(t);
    Require(speed.operation == eOperation::GetCarSpeed && speed.next == 0x1cf80 && speed.args.size() == 2 &&
                speed.args[0].ptr && speed.args[1].ptr && speed.args[0].ptr != speed.args[1].ptr &&
                vcsCommands[0x1ca].operation == speed.operation && vcsCommands[0x2e8].operation != speed.operation,
            "LCS car speed input and output");
    t.m_nCurrentIP = 0x319a7;
    const auto stats = vm->ReadCommand(t);
    Require(stats.operation == eOperation::GetWheelieStats && stats.next == 0x319b1 && stats.args.size() == 7,
            "LCS player and wheelie outputs");
    for (size_t i = 1; i < stats.args.size(); ++i)
    {
        Require(stats.args[i].ptr != nullptr, "wheelie output is not writable");
        for (size_t j = 1; j < i; ++j)
            Require(stats.args[i].ptr != stats.args[j].ptr, "aliased wheelie outputs");
    }
    t.m_nCurrentIP = 0x319f7;
    const auto message = vm->ReadCommand(t);
    Require(message.operation == eOperation::PrintWith4Numbers && message.next == 0x31a0a &&
                message.args.size() == 7 && message.args[0].val.str == "WHEEL01",
            "LCS formatted stunt message");
    t.m_nCurrentIP = 0x4ab70;
    Require(vm->ProcessNextCommand(t) == CScriptVM::Yield && t.m_nWake == vm->m_nClock + 5000 &&
                t.m_bSkipWakeTime && t.m_nCurrentIP == 0x4ab77,
            "LCS skippable message wait");
    t.m_nCurrentIP = 0x4ab2f;
    Require(vm->ProcessNextCommand(t) == CScriptVM::Yield && t.m_nWake == vm->m_nClock + 100 && !t.m_bSkipWakeTime,
            "LCS normal wait must reset message skip");
    t.m_nCurrentIP = 0xad9b8;
    const auto timer = vm->ReadCommand(t);
    Require(timer.operation == eOperation::DisplayOnscreenTimerWithString && timer.next == 0xad9c6 &&
                timer.args[0].ptr == &vm->m_aScriptSpace[4038] && timer.args[1].AsInt() == 1 &&
                timer.args[2].val.str == "JDT3_D",
            "LCS timer label follows two tagged parameters");
    t.m_nCurrentIP = 0xb1cc2;
    const auto current = vm->ReadCommand(t);
    Require(current.operation == eOperation::IsCurrentPlayerWeapon && current.next == 0xb1cc8 &&
                current.args.size() == 2 && current.args[0].ptr == &vm->m_aScriptSpace[536] &&
                current.args[1].AsInt() == 34,
            "LCS current weapon uses the player slot and source weapon type");
    t.m_nCurrentIP = 0xb1ccf;
    const auto shot = vm->ReadCommand(t);
    Require(shot.operation == eOperation::IsPlayerShooting && shot.next == 0xb1cd3 && shot.args.size() == 1 &&
                shot.args[0].ptr == current.args[0].ptr,
            "LCS shooting query uses the same player slot");
    t.m_nCurrentIP = 0xb1e4b;
    const auto disarm = vm->ReadCommand(t);
    Require(disarm.operation == eOperation::DisarmCarBomb && disarm.next == 0xb1e4e &&
                disarm.args.size() == 1 && disarm.args[0].ptr,
            "LCS disarm takes one vehicle reference");
    t.m_nCurrentIP = 0x4b8d7;
    const auto registration = vm->ReadCommand(t);
    Require(registration.operation == eOperation::RegisterMissionPassed && registration.next == 0x4b8e1 &&
                registration.args[0].val.str == "VIC1",
            "LCS mission registration label");
    t.m_nCurrentIP = 0x1799e;
    const auto saving = vm->ReadCommand(t);
    Require(saving.operation == eOperation::HasSaveGameFinished && saving.neg && saving.next == 0x179a0,
            "LCS save dialog poll");
    t.m_nCurrentIP = 0x19d39;
    const auto shop = vm->ReadCommand(t);
    Require(shop.operation == eOperation::PrintNowNoBrief && shop.args.size() == 3 &&
                shop.args[0].val.str == "A_VIC4" && shop.args[1].AsInt() == 1000,
            "LCS shop message key");
    t.m_nCurrentIP = 0x19d6a;
    const auto cost = vm->ReadCommand(t);
    Require(cost.operation == eOperation::PrintWithNumberNowNoBrief && cost.args.size() == 4 &&
                cost.args[0].val.str == "A_COST4" && cost.args[1].AsInt() == 240,
            "LCS shop price and key");
    t.m_nCurrentIP = 0x21f09;
    const auto news = vm->ReadCommand(t);
    Require(news.operation == eOperation::PlayBridgeStatusMp3 && news.args.size() == 1 &&
                news.args[0].AsInt() == 8 && news.next == 0x21f0d,
            "LCS resident radio bulletin");
    t.m_nCurrentIP = 0x86342;
    const auto audio = vm->ReadCommand(t);
    Require(audio.operation == eOperation::SetMissionAudioPosition && audio.args.size() == 4 &&
                audio.next == 0x86348 && audio.args[0].ptr != audio.args[3].ptr,
            "LCS positioned audio slot and vector");
    t.m_nCurrentIP = 0x89b42;
    const auto emitter = vm->ReadCommand(t);
    Require(emitter.operation == eOperation::AddMovingParticleEffect && emitter.args.size() == 12 &&
                emitter.args[0].AsInt() == 10 && emitter.args[7].AsFloat() == 2.5f &&
                emitter.args[11].AsInt() == 2000 && emitter.next == 0x89b64,
            "LCS moving effect size and lifetime");
    t.m_nCurrentIP = 0x8cdc5;
    const auto crushed = vm->ReadCommand(t);
    Require(crushed.operation == eOperation::IsCarCrushed && crushed.neg && crushed.next == 0x8cdc8 &&
                crushed.args.at(0).ptr,
            "LCS negated crusher predicate");
    t.m_nCurrentIP = 0xaa908;
    const auto officer = vm->ReadCommand(t);
    Require(officer.operation == eOperation::GetRandomCopInArea && officer.args.size() == 10 &&
                officer.args[9].ptr && officer.args[8].AsInt() == 1,
            "LCS cop categories and output");
    t.m_nCurrentIP = 0xb1052;
    const auto stream = vm->ReadCommand(t);
    Require(stream.operation == eOperation::StreamBuildingSwaps && stream.neg && stream.args.empty() &&
                stream.next == 0xb1054,
            "LCS sector request with negation");
    // Synthetic decoder fixtures only. Never alter an original stream or use these for gameplay.
    CScriptImage fixture;
    fixture.Load("build/disc/lcs", false, eStory::LCS);
    fixture.m_Offsets.clear();
    auto sandbox = std::make_unique<CScriptVM>(fixture);
    for (u8 id : {0x23, 0x29})
        for (u8 neg : {0, 0x80})
        {
            fixture.m_Bytes = {id, neg, 7, 1, 7, 1};
            CRunningScript worker;
            sandbox->ProcessNextCommand(worker);
            Require(!worker.m_bFinished && worker.m_nCurrentIP == 6 &&
                        worker.m_bCondition == ((id == 0x29) != bool(neg)),
                    "wrong LCS comparison");
        }
    {
        CRunningScript arithmetic;
        // 360 - 270 degrees, followed by the original floating-point trig operations.
        fixture.m_Bytes = {0x63, 0, 12, 13, 0xfb, 2, 12, 14, 0xfc, 2, 12, 15, 0x23, 0, 2, 16};
        arithmetic.m_aLocalVars[0] = SCRIPT_VAR::FromFloat(360.f);
        arithmetic.m_aLocalVars[1] = SCRIPT_VAR::FromFloat(270.f);
        arithmetic.m_aLocalVars[4] = SCRIPT_VAR::FromFloat(-0.f);
        for (int i = 0; i < 4; ++i)
            sandbox->ProcessNextCommand(arithmetic);
        Require(arithmetic.m_aLocalVars[0].AsFloat() == 90.f &&
                    std::abs(arithmetic.m_aLocalVars[2].AsFloat() - 1.f) < .00001f &&
                    std::abs(arithmetic.m_aLocalVars[3].AsFloat()) < .00001f && !arithmetic.m_bCondition,
                "wrong LCS float arithmetic or signed zero comparison");
    }
    fixture.m_Bytes = {0xbf, 0, 0xcc, 2, 7, 1};
    sandbox->m_aScriptSpace[2] = 37;
    CRunningScript worker;
    ExpectError([&] { sandbox->ProcessNextCommand(worker); });
    Require(sandbox->m_aScriptSpace[2].AsInt() == 37 && !worker.m_nCurrentIP, "partial clock write");
    fixture.m_Bytes = {4, 0, 0xcc, 1, 1};
    ExpectError([&] { sandbox->ProcessNextCommand(worker); });
    fixture.m_Bytes = {4, 0, 0x0c, 7, 2, 4, 0, 0xe6, 8, 0, 3, 7, 33, 1, 0, 7, 5};
    sandbox->ProcessNextCommand(worker);
    sandbox->ProcessNextCommand(worker);
    Require(sandbox->m_aScriptSpace[10].AsInt() == 33, "wrong LCS array slot");
    Require(sandbox->ProcessNextCommand(worker) == CScriptVM::Yield && worker.m_nWake == 5, "bad LCS wait");
    worker.m_nCurrentIP = 0;
    fixture.m_Bytes = {0x29, 3, 'T', 'E', 'S', 'T', 0, 0, 0, 0, 7, 1, 7, 3};
    const auto group = sandbox->ReadCommand(worker);
    Require(group.operation == eOperation::ZoneGroup && group.next == fixture.m_Bytes.size() &&
                group.args.size() == 3 && group.args[0].val.str == "TEST" && group.args[1].AsInt() == 1 &&
                group.args[2].AsInt() == 3,
            "bad LCS zone parameters");
    fixture.m_Bytes.pop_back();
    ExpectError([&] { sandbox->ReadCommand(worker); });
    for (u8 call : {0xae, 0xaf})
        for (u8 result : {0xc5, 0xc6})
        {
            CRunningScript caller;
            fixture.m_Bytes = {call, 5, 0, 0, 3, 7, 7, result, 0};
            sandbox->ProcessNextCommand(caller);
            Require(caller.m_nCurrentIP == 7 && caller.m_nBase == 3 && caller.m_Stack.size() == 1,
                    "bad LCS function frame");
            sandbox->ProcessNextCommand(caller);
            Require(caller.m_nCurrentIP == 7 && !caller.m_nBase && caller.m_Stack.empty() &&
                        caller.m_bCondition == ((call == 0xae) == (result == 0xc5)),
                    "bad LCS predicate return");
        }
    fixture.m_Bytes = {0xa9, 3, 'A', 0};
    ExpectError([&] { sandbox->ReadCommand(worker); });
    std::ostringstream log;
    ExpectError([&] { auto invalid = std::make_unique<CTheScripts>(image, log, eScriptMode::Exploration); });
    fixture.m_Bytes = {0xff, 0x87};
    auto run = std::make_unique<CTheScripts>(fixture, log, eScriptMode::Strict);
    ExpectError([&] { run->Process(0); });
    Require(run->m_Status == eOpcodeStatus::Unknown && run->m_Recent[0].opcode == 0x87ff &&
                run->m_VM.m_Active.front()->m_nCurrentIP == 0,
            "unknown negated source lost");
    std::cout << "Verified title collisions, strict stops, output validation and name boundaries\n";
}

int main()
try
{
    CheckImage(eStory::VCS, "build/sandbox/update/gtavcs/data");
    CheckImage(eStory::LCS, "build/disc/lcs");
    CheckRouting();
    return 0;
}
catch (const std::exception& error)
{
    std::cerr << error.what() << '\n';
    return 1;
}
