#include "Debug/Probe.h"
#include "Scripts/CommandsShared.h"
#include "Platform/SA/Host.h"
#include "Frontend/Frontend.h"
#include "Frontend/LoadingScreen.h"

namespace stories::host::probe
{
    static unsigned attempt, shown;
    void DiagnosticInput(bool& esc, bool& f10)
    {
        auto& screen = setup::GetLoadingScreen();
        if (!attempt)
        {
            screen.m_Cancel = true;
            return;
        }
        if (screen.m_Phase == setup::Results)
        {
            ++shown;
            f10 = shown == 5;
            if (shown == 10)
                LogLine("LCS TEST attempt=%u opcodes=%d lines=%u", attempt, screen.m_bOpcodes,
                        unsigned(screen.m_Lines.size()));
            esc = shown == 16;
        }
    }

    void RepeatDiagnostic()
    {
        using namespace setup;
        if (attempt >= 3 || GetLoadingScreen().m_Phase != Idle || screen != 7 || lcsRow < 2)
            return;
        ++attempt;
        shown = 0;
        if (attempt == 3)
        {
            LogLine("LCS TEST complete booted=%d selected=%d pack=%d", booted, selected, packId);
            return;
        }
        row = lcsRow;
        bool cancel = false;
        OnOption(menu, nullptr, 0, &cancel, 1);
    }

    void TestScriptCommands(const scm::CScriptImage& image, std::ostream& log)
    {
        using enum scm::eOperation;
        // Isolated readback only. The running VM and its instruction pointer are never exposed here.
        auto vm = std::make_unique<scm::CScriptVM>(image);
        scm::CRunningScript thread;
        sa::CScriptEngine engine;
        bool pause = false;
        auto read = [&](u32 pc, scm::eOperation expected)
        {
            thread.m_nCurrentIP = pc;
            auto d = vm->ReadCommand(thread);
            Require(d.operation == expected, "unexpected isolated command boundary");
            return d;
        };
        auto execute = [&](const scm::tScriptCommand& d)
        {
            Require(scm::ProcessSharedCommand(engine, pause, thread, d), "no shared handler");
            log << "ISOLATED " << Describe(thread, d) << " ";
        };
        const bool lcs = image.Profile().story == eStory::LCS;
        u32 clockIp = 0xc6c0; // Verified by the full VCS scan.
        if (lcs)
        {
            // Confirm both LCS targets via the original fade loops and their outgoing branches.
            auto clockBranch = read(read(0x17980, IsFading).next, JumpIfFalse);
            clockIp = vm->GetBranchTarget(thread, clockBranch.args.at(0).AsInt());
            Require(clockIp == 0x17993, "unexpected clock target");
            auto fade = read(0x7b11, Fade);
            auto condition = read(fade.next, IsFading);
            auto branch = read(condition.next, JumpIfFalse);
            auto wait = read(branch.next, Wait);
            auto loop = read(wait.next, Jump);
            Require(vm->GetBranchTarget(thread, loop.args[0].AsInt()) == condition.pc &&
                        vm->GetBranchTarget(thread, branch.args[0].AsInt()) == loop.next, "unexpected fade loop");
            // A second original predicate is preceded and followed by matching mission-local branches.
            auto preceding = read(0x10dcb6, JumpIfFalse);
            auto inverted = read(preceding.next, IsFading);
            auto after = read(inverted.next, JumpIfFalse);
            Require(inverted.neg && after.args.at(0).AsInt() == preceding.args.at(0).AsInt(),
                    "negated fade predicate boundary");
            auto verify = [&]
            {
                const bool fading = *reinterpret_cast<const u8*>(sa::addr::Fading) != 0;
                execute(condition);
                Require(thread.m_bCondition == (fading != condition.neg), "fade comparison mismatch");
                vm->ProcessOneCommand(thread, branch);
                Require(thread.m_nCurrentIP == (thread.m_bCondition ? branch.next : loop.next), "fade branch");
                log << "camera=" << fading << " condition=" << thread.m_bCondition << " branch="
                    << std::hex << thread.m_nCurrentIP << std::dec << "\n";
                execute(inverted);
                Require(thread.m_bCondition != fading, "inverted fade comparison mismatch");
                log << "camera=" << fading << " condition=" << thread.m_bCondition << "\n";
            };
            verify();
            execute(fade);
            log << "fading=" << int(*reinterpret_cast<const u8*>(sa::addr::Fading)) << "\n";
            verify();
        }
        auto clock = read(clockIp, GetTime);
        Require(clock.args.size() == 2 && clock.args[0].ptr && clock.args[1].ptr &&
                    clock.args[0].ptr != clock.args[1].ptr, "bad clock outputs");
        // A zero-valued frontend clock must still produce two writes, even at midnight.
        scm::SCRIPT_VAR hour(-1), minute(-1);
        clock.args[0].ptr = &hour;
        clock.args[1].ptr = &minute;
        execute(clock);
        auto h = clock.args[0].ptr->AsInt(), m = clock.args[1].ptr->AsInt();
        Require(h == *reinterpret_cast<const u8*>(sa::addr::ClockHours) &&
                    m == *reinterpret_cast<const u8*>(sa::addr::ClockMinutes), "SA clock disagreement");
        log << "clock=" << h << ":" << m << " verified=1\n" << std::flush;
    }
} // namespace stories::host::probe
