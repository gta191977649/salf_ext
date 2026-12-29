#pragma once
#include "Core/Story.h"
#include <string_view>

namespace stories::scm
{
    enum class eOperation : u8
    {
        Unknown,
        Missing,
        VcsOnly,
        Nop,
        Wait,
        Assign,
        EqualInt,
        GoSub,
        Return,
        LaunchMission,
        Jump,
        JumpIfFalse,
        GreaterInt,
        GreaterEqualInt,
        ScriptName,
        GetTime,
        Fade,
        IsFading,
        MissionTotal,
        ProgressTotal,
        MaxWanted,
        DisablePause,
        ClockWarning,
        IsE3Build,
        IsMultiplayer,
        TaxiPickup,
        CreateObjectNoOffset,
    };

    enum class eOperandForm : u8
    {
        Tagged,
        Name8,
        Call,
        Thread
    };

    struct tCommandSpec
    {
        std::string_view name;
        int8_t arity = -2;
        eOperation operation = eOperation::Unknown;
        eOperandForm form = eOperandForm::Tagged;
    };

    struct tScriptFormat
    {
        std::array<tCommandSpec, 2048> commands{};
        void Bind(u32 id, int arity, eOperation operation, eOperandForm form = eOperandForm::Tagged);
    };

    const tScriptFormat& GetScriptFormat(eStory story);
    const char* Route(eOperation operation);
    void BindVcs(tScriptFormat& format);
    void BindLcs(tScriptFormat& format);
} // namespace stories::scm
