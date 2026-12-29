#include "Scripts/ScriptFormat.h"
#include "Game/LCS/ScriptCommands.h"

namespace stories::scm
{
    void BindLcs(tScriptFormat& format)
    {
        using enum lcs::eScriptCommands;
        // The INI supplies names and counts only. Never guess a layout from a VCS ID.
        format.Bind(COMMAND_NOP, 0, eOperation::Nop);
        format.Bind(COMMAND_GOTO, 1, eOperation::Jump);
        format.Bind(COMMAND_GOTO_IF_FALSE, 1, eOperation::JumpIfFalse);
        format.Bind(COMMAND_IS_GREATER_INT_0023, 2, eOperation::GreaterInt);
        format.Bind(COMMAND_IS_GREATER_OR_EQUAL_INT_0029, 2, eOperation::GreaterEqualInt);
        format.Bind(COMMAND_SCRIPT_NAME, 1, eOperation::ScriptName, eOperandForm::Name8);
        format.Bind(COMMAND_GET_TIME_OF_DAY, 2, eOperation::GetTime);
        format.Bind(COMMAND_DO_FADE, 2, eOperation::Fade);
        format.Bind(COMMAND_GET_FADING_STATUS, 0, eOperation::IsFading);
        format.Bind(COMMAND_SET_TOTAL_NUMBER_OF_MISSIONS, 1, eOperation::MissionTotal);
        format.Bind(COMMAND_SET_PROGRESS_TOTAL, 1, eOperation::ProgressTotal);
        format.Bind(COMMAND_SET_MAX_WANTED_LEVEL, 1, eOperation::MaxWanted);
        format.Bind(COMMAND_DISABLE_ACCESS_TO_PAUSE_MENU, 1, eOperation::DisablePause);
        format.Bind(COMMAND_SET_CLOCK_EVENT, 3, eOperation::ClockWarning);
        format.Bind(COMMAND_WAIT, 1, eOperation::Wait);
        format.Bind(COMMAND_SET_VAR_INT, 2, eOperation::Assign);
        format.Bind(COMMAND_SET_VAR_FLOAT, 2, eOperation::Assign);
        format.Bind(COMMAND_IS_INT_VAR_EQUAL_TO_NUMBER, 2, eOperation::EqualInt);
        format.Bind(COMMAND_GOSUB, 1, eOperation::GoSub);
        format.Bind(COMMAND_GOSUB_FILE, 2, eOperation::GoSub);
        format.Bind(COMMAND_RETURN, 0, eOperation::Return);
        format.Bind(COMMAND_IS_E3_BUILD, 0, eOperation::IsE3Build);
        format.Bind(COMMAND_IS_MULTIPLAYER_ACTIVE, 0, eOperation::IsMultiplayer);
        format.Bind(COMMAND_LOAD_AND_LAUNCH_MISSION_INTERNAL, 1, eOperation::LaunchMission);
        format.Bind(COMMAND_SET_SHORTCUT_PICKUP_POINT, 4, eOperation::TaxiPickup);
        format.Bind(COMMAND_CREATE_OBJECT_NO_OFFSET, 5, eOperation::CreateObjectNoOffset);
    }
} // namespace stories::scm
