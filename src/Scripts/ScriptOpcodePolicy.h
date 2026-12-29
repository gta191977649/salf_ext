#pragma once
#include "Core/General.h"

namespace stories::scm
{
    struct tScriptCommand;

    enum class eScriptSeverity : u8
    {
        None,
        Info,
        Warning,
        Error,
        Fatal
    };

    struct tOpcodeRule
    {
        eScriptSeverity severity = eScriptSeverity::Error;
        int arity = -1;
    };

    class CScriptOpcodePolicy
    {
    public:
        static eScriptSeverity Classify(const tScriptCommand& command);
        static const char* Name(eScriptSeverity severity);
        static bool RequiresContinuity(u32 opcode);
    };
} // namespace stories::scm
