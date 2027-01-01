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
        case eOperation::AbsAnyFloat:
        case eOperation::AbsAnyInt:
        case eOperation::AddTimedFloatVarToFloatVar:
        case eOperation::AddTimedValToFloatVar:
        case eOperation::AreMeasurementsInMetres:
        case eOperation::BitwiseAnd:
        case eOperation::BitwiseOr:
        case eOperation::ConvertMetresToFeet:
        case eOperation::ConvertMetresToFeetInt:
        case eOperation::CsetVarFloatToVarInt:
        case eOperation::CsetVarIntToVarFloat:
        case eOperation::GetIntegerNumberInString:
        case eOperation::GotoIfTrue:
        case eOperation::HasDeatharrestBeenExecuted:
        case eOperation::IsBitwiseAndNotEqualToZero:
        case eOperation::IsEqualFloat001d:
        case eOperation::IsEqualFloat001e:
        case eOperation::IsEqualString001f:
        case eOperation::IsEqualString0020:
        case eOperation::Line:
        case eOperation::ReturnIfTrue:
        case eOperation::ReturnIfTrueAndSetConditionTrue:
        case eOperation::SetDeatharrestState:
        case eOperation::SubTimedFloatVarFromFloatVar:
        case eOperation::SubTimedValFromFloatVar:
        case eOperation::UnknownCheckCommand92ea:
        case eOperation::UnknownCommand6141:
        case eOperation::VcsBuildWorldGeometry:
        case eOperation::Nop:
        case eOperation::LibertyReleaseCommand1476:
        case eOperation::UnknownTimerCommand2151:
        case eOperation::MessageWait:
        case eOperation::Wait:
        case eOperation::Assign:
        case eOperation::AddInteger:
        case eOperation::Logic:
        case eOperation::SquareRoot:
        case eOperation::Sine:
        case eOperation::Cosine:
        case eOperation::SubtractInteger:
        case eOperation::MultiplyInteger:
        case eOperation::DivideInteger:
        case eOperation::AddFloat:
        case eOperation::SubtractFloat:
        case eOperation::MultiplyFloat:
        case eOperation::DivideFloat:
        case eOperation::GreaterFloat:
        case eOperation::GreaterEqualFloat:
        case eOperation::Terminate:
        case eOperation::StartScript:
        case eOperation::StartMissionThread:
        case eOperation::Call:
        case eOperation::CallNot:
        case eOperation::EqualInt:
        case eOperation::GoSub:
        case eOperation::ReturnTrue:
        case eOperation::ReturnFalse:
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
        Require(slot.arity == arity && slot.operation == eOperation::Unknown,
                "Invalid or duplicate SCM binding " + std::to_string(id) + " arity " + std::to_string(slot.arity) +
                    " vs " + std::to_string(arity));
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
