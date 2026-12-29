#include "Scripts/ScriptOpcodePolicy.h"
#include "Game/VCS/ScriptCommands.h"
#include "Scripts/Script.h"
#include "ScriptOpcodeRules.h"

namespace stories::scm
{
    using enum stories::vcs::eScriptCommands;
    eScriptSeverity CScriptOpcodePolicy::Classify(const tScriptCommand& command)
    {
        if (command.op >= OpcodeRules.size())
            return eScriptSeverity::Fatal;
        const auto rule = OpcodeRules[command.op];
        if (rule.arity < 0)
            return eScriptSeverity::Error;
        if (command.args.size() != size_t(rule.arity))
            return eScriptSeverity::Fatal;
        if ((command.neg || command.out) && rule.severity <= eScriptSeverity::Warning)
            return eScriptSeverity::Fatal;
        return rule.severity;
    }

    const char* CScriptOpcodePolicy::Name(eScriptSeverity severity)
    {
        static constexpr const char* names[] = {"-", "INFO", "WARNING", "ERROR", "FATAL"};
        return names[unsigned(severity)];
    }

    bool CScriptOpcodePolicy::RequiresContinuity(u32 opcode)
    {
        // Resident workers can also own story entry points and player control.
        // Once they do, a suspension could leave a permanent lock or lost trigger.
        return opcode == COMMAND_SET_PLAYER_CONTROL || opcode == COMMAND_SWITCH_WIDESCREEN ||
               opcode == COMMAND_LOAD_CUTSCENE || opcode == COMMAND_START_CUTSCENE ||
               opcode == COMMAND_LOAD_AND_LAUNCH_MISSION_INTERNAL || opcode == COMMAND_ACTIVATE_SAVE_MENU ||
               opcode == COMMAND_ADD_SPHERE || opcode == COMMAND_ADD_SPHERE_0172 ||
               opcode == COMMAND_ADD_SPRITE_BLIP_FOR_CONTACT_POINT || opcode == COMMAND_REGISTER_MISSION_PASSED;
    }
} // namespace stories::scm
