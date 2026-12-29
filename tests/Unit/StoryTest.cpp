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

static void CheckImage(eStory story, const fs::path& path)
{
    CScriptImage full, split;
    full.Load(path, false, story);
    split.Load(path, true, story);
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
