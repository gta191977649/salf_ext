#include "Scripts/ScriptFormat.h"
#include "StoryCatalog.h"

namespace stories::scm
{
    const char* Route(eOperation operation)
    {
        switch (operation)
        {
        case eOperation::Unknown:
            return "UNKNOWN";
        case eOperation::Missing:
            return "MISSING";
        case eOperation::VcsOnly:
            return "VCS";
        case eOperation::Nop:
        case eOperation::Wait:
        case eOperation::Assign:
        case eOperation::EqualInt:
        case eOperation::GoSub:
        case eOperation::Return:
        case eOperation::LaunchMission:
        case eOperation::Jump:
        case eOperation::JumpIfFalse:
        case eOperation::GreaterInt:
        case eOperation::GreaterEqualInt:
        case eOperation::ScriptName:
            return "VM";
        default:
            return "HOST";
        }
    }

    void tScriptFormat::Bind(u32 id, int arity, eOperation operation, eOperandForm form)
    {
        auto& slot = commands.at(id);
        Require(slot.arity == arity && slot.operation == eOperation::Unknown, "Invalid or duplicate SCM binding");
        slot.operation = operation;
        slot.form = form;
    }

    const tScriptFormat& GetScriptFormat(eStory story)
    {
        static const auto vcsFormat = []
        {
            tScriptFormat format;
            for (auto& item : VcsCatalog)
                format.commands.at(item.id) = {item.name, item.arity};
            BindVcs(format);
            return format;
        }();
        static const auto lcsFormat = []
        {
            tScriptFormat format;
            for (auto& item : LcsCatalog)
                format.commands.at(item.id) = {item.name, item.arity};
            BindLcs(format);
            return format;
        }();
        switch (story)
        {
        case eStory::VCS:
            return vcsFormat;
        case eStory::LCS:
            return lcsFormat;
        }
        throw std::invalid_argument("Unknown script format");
    }
} // namespace stories::scm
