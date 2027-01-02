#include "Scripts/CommandsShared.h"

namespace stories::scm
{
    bool ProcessSharedCommand(sa::CScriptEngine& engine, bool& pauseDisabled, CRunningScript& thread,
                              const tScriptCommand& command, eStory story)
    {
        const auto& args = command.args;
        switch (command.operation)
        {
        case eOperation::DisablePause:
            pauseDisabled = args.at(0).AsInt() != 0;
            break;
        case eOperation::MaxWanted:
            engine.ExecuteCommand(sa::COMMAND_SET_MAX_WANTED_LEVEL, args.at(0).AsInt());
            break;
        case eOperation::MissionTotal:
            engine.ExecuteCommand(sa::COMMAND_SET_TOTAL_NUMBER_OF_MISSIONS, args.at(0).AsInt());
            break;
        case eOperation::ProgressTotal:
            engine.ExecuteCommand(sa::COMMAND_SET_PROGRESS_TOTAL, args.at(0).AsInt());
            break;
        case eOperation::Fade:
        {
            // VCS SLUS-21590 CommandDoFade treats durations up to 2 ms as immediate.
            // A negative duration reverses SA's fade step and strands GET_FADING_STATUS.
            const int ms = args.at(0).AsInt();
            engine.ExecuteCommand(sa::COMMAND_DO_FADE, story == eStory::VCS && ms <= 2 ? 0 : ms, args.at(1).AsInt());
            break;
        }
        case eOperation::IsFading:
            thread.UpdateCompareFlag(engine.ExecuteCommand(sa::COMMAND_GET_FADING_STATUS), command.neg);
            break;
        case eOperation::GetTime:
        {
            Require(args.size() == 2 && args[0].ptr && args[1].ptr, "clock requires two outputs");
            engine.ExecuteCommand(sa::COMMAND_GET_TIME_OF_DAY, sa::tScriptOutput{0}, sa::tScriptOutput{1});
            const auto hour = engine.GetResult(), minute = engine.GetResult(1);
            args[0].Set(hour);
            args[1].Set(minute);
            break;
        }
        default:
            return false;
        }
        return true;
    }
} // namespace stories::scm
