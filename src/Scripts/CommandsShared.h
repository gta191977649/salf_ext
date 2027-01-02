#pragma once
#include "Scripts/Script.h"
#include "Platform/SA/ScriptEngine.h"

namespace stories::scm
{
    bool ProcessSharedCommand(sa::CScriptEngine& engine, bool& pauseDisabled, CRunningScript& thread,
                              const tScriptCommand& command, eStory story);
} // namespace stories::scm
