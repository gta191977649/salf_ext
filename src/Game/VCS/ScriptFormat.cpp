#include "Scripts/ScriptFormat.h"
#include "Game/VCS/ScriptCommands.h"
#include "Game/VCS/ScriptSignatures.h"

namespace stories::scm
{
    void BindVcs(tScriptFormat& format)
    {
        using enum vcs::eScriptCommands;
        static_assert(std::size(vcs::operandCounts) == std::tuple_size_v<decltype(format.commands)>);
        for (size_t i = 0; i < format.commands.size(); ++i)
            format.commands[i].arity = int8_t(vcs::operandCounts[i]);
        format.Bind(COMMAND_GOTO, 1, eOperation::Jump);
        format.Bind(COMMAND_SCRIPT_NAME, 1, eOperation::ScriptName);
        format.Bind(COMMAND_GET_TIME_OF_DAY, 2, eOperation::GetTime);
        format.Bind(COMMAND_DO_FADE, 2, eOperation::Fade);
        format.Bind(COMMAND_GET_FADING_STATUS, 0, eOperation::IsFading);
        format.Bind(COMMAND_SET_TOTAL_NUMBER_OF_MISSIONS, 1, eOperation::MissionTotal);
        format.Bind(COMMAND_SET_PROGRESS_TOTAL, 1, eOperation::ProgressTotal);
        format.Bind(COMMAND_SET_MAX_WANTED_LEVEL, 1, eOperation::MaxWanted);
        format.Bind(COMMAND_DISABLE_ACCESS_TO_PAUSE_MENU, 1, eOperation::DisablePause);
        for (auto& item : format.commands)
            if (item.operation == eOperation::Unknown && item.arity != -2)
                item.operation = eOperation::VcsOnly;
        for (auto id : {COMMAND_ARGS_037A, COMMAND_ARGS_037B})
            format.commands[id].form = eOperandForm::Call;
        format.commands[COMMAND_START_NEW_SCRIPT].form = eOperandForm::Thread;
    }
} // namespace stories::scm
