#include "Scripts/Script.h"
namespace stories::scm
{
    SCRIPT_VAR::SCRIPT_VAR(i32 x) : bits(x) {}

    SCRIPT_VAR SCRIPT_VAR::FromFloat(float x)
    {
        SCRIPT_VAR v;
        v.bits = std::bit_cast<u32>(x);
        return v;
    }

    i32 SCRIPT_VAR::AsInt() const
    {
        return std::bit_cast<i32>(bits);
    }

    float SCRIPT_VAR::AsFloat() const
    {
        return std::bit_cast<float>(bits);
    }

    int tScriptParam::AsInt() const
    {
        return val.AsInt();
    }

    float tScriptParam::AsFloat() const
    {
        return val.AsFloat();
    }

    void tScriptParam::Set(SCRIPT_VAR v) const
    {
        Require(ptr != nullptr, "expected writable variable");
        *ptr = v;
        written = true;
    }

    void CRunningScript::UpdateCompareFlag(bool value, bool neg)
    {
        m_nRawCondition = value;
        value = (value != neg);
        if (m_nLogic >= 1 && m_nLogic <= 8)
        {
            m_bCondition = m_bCondition && value;
            --m_nLogic;
        }
        else if (m_nLogic >= 21 && m_nLogic <= 28)
        {
            m_bCondition = m_bCondition || value;
            if (--m_nLogic == 20)
                m_nLogic = 0;
        }
        else
            m_bCondition = value;
    }

    CScriptVM::CScriptVM(const CScriptImage& im) : m_Image(im) {}

    CRunningScript& CScriptVM::StartNewScript(u32 ip, int mission)
    {
        Require(m_Active.size() < 512, "too many live threads");
        auto p = std::make_unique<CRunningScript>();
        p->m_nOwnerId = m_nNextOwnerId++;
        p->m_bMissionScoped = mission >= 0;
        p->m_nCurrentIP = ip;
        p->m_nMissionId = mission;
        m_Active.emplace_back(std::move(p));
        return *m_Active.back();
    }

    SCRIPT_VAR& CScriptVM::GetLocal(CRunningScript& t, int n)
    {
        Require(n >= 0 && n < int(t.m_aLocalVars.size()), "invalid local variable");
        return t.m_aLocalVars[n];
    }

    tScriptParam CScriptVM::ReadParameter(CRunningScript& t, u32& pc)
    {
        tScriptParam a;
        int ty = a.type = m_Image.Read<u8>(pc++);
        const bool lcs = m_Image.Profile().story == eStory::LCS;
        if (ty == 1 || ty == 2)
            return a;
        if (ty >= 3 && ty <= 5)
        {
            int len = ty - 2;
            for (int j = 0; j < len; j++)
                a.val.bits |= u32(m_Image.Read<u8>(pc++)) << ((4 - len + j) * 8);
        }
        else if (ty == 6 || ty == 9)
        {
            a.val.bits = m_Image.Read<u32>(pc);
            pc += 4;
        }
        else if (ty == 7)
            a.val = m_Image.Read<int8_t>(pc++);
        else if (ty == 8)
        {
            a.val = m_Image.Read<int16_t>(pc);
            pc += 2;
        }
        else if (!lcs && ty == 10)
        {
            for (;;)
            {
                char ch = m_Image.Read<char>(pc++);
                if (!ch)
                    break;
                Require(a.val.str.size() < 2048, "bad literal");
                a.val.str += ch;
            }
        }
        else if (ty >= (lcs ? 10 : 11))
        {
            // SLUS-21423 has no variable-length string tag. Its two timers start at
            // 0x0A, followed by 96 locals, 96 local arrays and 26 global blocks.
            const int timer = lcs ? 10 : 11;
            const int global = lcs ? 0xcc : 0xcd;
            bool glob = ty >= global, arr = ty >= 0xe6 || (ty >= timer + 98 && ty < global);
            int pos;
            if (glob)
                pos = ((ty - (arr ? 0xe6 : global)) << 8) | m_Image.Read<u8>(pc++);
            else
                pos = ty < timer + 2 ? 104 + ty - timer : t.m_nBase + ty - (arr ? timer + 98 : timer + 2);
            if (arr)
            {
                int which = m_Image.Read<u8>(pc++), count = m_Image.Read<u8>(pc++);
                int index = GetLocal(t, which + t.m_nBase).AsInt();
                if (lcs)
                {
                    // SLUS-21423 uses a signed upper limit in both array forms
                    // (0x10996C and 0x109A08). The final word is checked below.
                    Require(count > 0, "empty LCS array");
                    index = std::min(index, count - 1);
                }
                else if (index < 0 || index >= count)
                {
                    m_Invalid = {};
                    a.ptr = &m_Invalid;
                    return a;
                }
                pos += index;
            }
            a.index = pos;
            if (glob)
            {
                // LCS addresses the entire resident ScriptSpace in words.
                // Only the declared variable prefix can be a write target.
                if (lcs && u32(pos) >= m_Image.m_nModelTable / 4)
                {
                    Require(u32(pos) < m_Image.m_nMainSize / 4, "invalid LCS resident read");
                    a.val.bits = m_Image.Read<u32>(4u * pos);
                    return a;
                }
                Require(!lcs || pos >= 2, "invalid LCS global");
                Require(size_t(pos) < m_aScriptSpace.size(), "invalid global variable");
                a.ptr = &m_aScriptSpace[pos];
            }
            else
                a.ptr = &GetLocal(t, pos);
            a.val = *a.ptr;
        }
        else
            throw std::runtime_error("unexpected argument end");
        return a;
    }

    tScriptCommand CScriptVM::ReadCommand(CRunningScript& t)
    {
        tScriptCommand d;
        u32 p = d.pc = t.m_nCurrentIP;
        auto raw = m_Image.Read<uint16_t>(p);
        p += 2;
        d.op = raw & 0x7fff;
        d.neg = raw >> 15;
        Require(d.op < m_Image.m_aArity.size() && m_Image.m_aArity[d.op] != -2,
                "unknown opcode " + std::to_string(d.op));
        const auto& spec = m_Image.Lookup(d.op);
        d.operation = spec.operation;
        int n = m_Image.m_aArity[d.op];
        if (spec.form == eOperandForm::Call)
        {
            d.in = m_Image.Read<u8>(p++);
            d.out = m_Image.Read<u8>(p++);
            d.advance = m_Image.Read<u8>(p++);
            n = 1 + d.in + d.out;
        }
        Require(n <= 106, "excessive arguments");
        if (spec.form == eOperandForm::Name8 || spec.form == eOperandForm::IndexName8 ||
            spec.form == eOperandForm::PairName8 || spec.form == eOperandForm::TripleName8 ||
            spec.form == eOperandForm::TwoNames8 || spec.form == eOperandForm::FourArgsTwoNames8)
        {
            const bool twoKeys = spec.form == eOperandForm::TwoNames8 || spec.form == eOperandForm::FourArgsTwoNames8;
            const int prefix = spec.form == eOperandForm::FourArgsTwoNames8 ? 4
                               : spec.form == eOperandForm::TripleName8 ? 3
                               : spec.form == eOperandForm::PairName8 ? 2
                               : spec.form == eOperandForm::IndexName8 ? 1 : 0;
            Require(n >= prefix + (twoKeys ? 2 : 1), "Invalid named command arity");
            for (int i = 0; i < prefix; ++i)
                d.args.push_back(ReadParameter(t, p));
            for (int i = 0; i < (twoKeys ? 2 : 1); ++i)
            {
                auto bytes = m_Image.Read<std::array<char, 8>>(p);
                auto& name = d.args.emplace_back();
                name.type = 10;
                name.val.str.assign(bytes.begin(), std::find(bytes.begin(), bytes.end(), '\0'));
                p += bytes.size();
            }
            Require(n >= int(d.args.size()), "Invalid named command arity");
            while (d.args.size() < size_t(n))
                d.args.push_back(ReadParameter(t, p));
        }
        else if (n == -1)
        {
            Require(spec.form == eOperandForm::Thread, "unexpected variable command");
            while (m_Image.Read<u8>(p) != 0)
            {
                Require(d.args.size() < 105, "thread arity");
                d.args.push_back(ReadParameter(t, p));
            }
            ++p;
        }
        else
            for (int i = 0; i < n; ++i)
                d.args.push_back(ReadParameter(t, p));
        if (d.operation == eOperation::Assign || d.operation == eOperation::AddInteger ||
            d.operation == eOperation::SubtractInteger || d.operation == eOperation::MultiplyInteger ||
            d.operation == eOperation::DivideInteger || d.operation == eOperation::AddFloat ||
            d.operation == eOperation::SubtractFloat || d.operation == eOperation::MultiplyFloat ||
            d.operation == eOperation::DivideFloat)
            Require(d.args.at(0).ptr && d.args[0].ptr != &m_Invalid, "invalid assignment target");
        if (d.operation == eOperation::GetTime)
        {
            Require(d.args.size() == 2, "clock arity");
            for (const auto& output : d.args)
                Require(output.ptr && output.ptr != &m_Invalid, "invalid clock output");
        }
        if (!m_Image.m_Offsets.empty())
        {
            auto end = std::upper_bound(m_Image.m_Offsets.begin(), m_Image.m_Offsets.end(), d.pc);
            Require(end != m_Image.m_Offsets.end() && p <= *end, "command crosses segment boundary");
        }
        d.next = p;
        return d;
    }

    u32 CScriptVM::GetBranchTarget(const CRunningScript& t, int label) const
    {
        if (label >= 0)
        {
            Require(u32(label) < m_Image.m_nMainSize, "invalid main target");
            return u32(label);
        }
        Require(t.m_nMissionId >= 0 && size_t(t.m_nMissionId + 1) < m_Image.m_Offsets.size(),
                "no mission for relative jump");
        u32 begin = m_Image.m_Offsets[t.m_nMissionId], end = m_Image.m_Offsets[t.m_nMissionId + 1];
        Require(0u - u32(label) < end - begin, "invalid mission target");
        return begin - u32(label);
    }

    void CScriptVM::ReturnFromCall(CRunningScript& t)
    {
        Require(!t.m_Stack.empty(), "return stack empty");
        auto fr = t.m_Stack.back();
        t.m_Stack.pop_back();
        for (size_t i = 0; i < fr.outs.size(); ++i)
            *fr.outs[i] = GetLocal(t, t.m_nBase + fr.inputCount + int(i));
        t.m_nBase = fr.base;
        t.m_nCurrentIP = fr.ret;
        if (fr.neg)
            t.m_bCondition = !t.m_bCondition;
    }

    bool CScriptVM::InterruptForDeathArrest(CRunningScript& thread, SCRIPT_VAR& missionFlag)
    {
        // SLUS-21590 0x258C28 checks for exactly 1, then returns from the outermost
        // subroutine. The caller executes its own 009D, failure and cleanup code.
        const bool vcs = m_Image.Profile().story == eStory::VCS;
        if ((vcs ? missionFlag.AsInt() != 1 : !missionFlag.AsInt()) || thread.m_nMissionId < 0 ||
            thread.m_bFinished || thread.m_bSuspended || !thread.m_bDeathArrestEnabled ||
            thread.m_bDeathArrestExecuted || thread.m_Stack.empty())
            return false;
        thread.m_Stack.resize(1);
        ReturnFromCall(thread);
        thread.m_nLogic = 0;
        thread.m_bDeathArrestExecuted = true;
        thread.m_nWake = 0;
        thread.m_bSkipWakeTime = false;
        missionFlag = SCRIPT_VAR(0);
        return true;
    }

    CScriptVM::Run CScriptVM::ProcessNextCommand(CRunningScript& t)
    {
        return ProcessOneCommand(t, ReadCommand(t));
    }

    CScriptVM::Run CScriptVM::ProcessOneCommand(CRunningScript& t, const tScriptCommand& d)
    {
        const bool vcsSource = m_Image.Profile().story == eStory::VCS;
        Require(d.operation != eOperation::Unknown && d.operation == m_Image.Lookup(d.op).operation,
                "invalid SCM operation");
        if (m_Before)
            m_Before(t, d);
        ++m_nSteps;
        const auto& a = d.args;
        auto test = [&](bool b) { t.UpdateCompareFlag(b, d.neg); };
        t.m_nCurrentIP = d.next;
        auto jump = [&]() { t.m_nCurrentIP = GetBranchTarget(t, a.at(0).AsInt()); };
        switch (d.operation)
        {
        case eOperation::LibertyReleaseCommand1476:
            // SLUS-21423 table 0x3BA140 selects 0x24DDB4. Return 0 without reading
            // operands or changing the comparison result. The unknown case returns -1.
            return Continue;
        case eOperation::Nop:
            return Continue;
        case eOperation::MessageWait:
        case eOperation::Wait:
            t.m_bSkipWakeTime = d.operation == eOperation::MessageWait && a.at(1).AsInt() != 0;
            t.m_nWake = m_nClock + std::max(0, a.at(0).AsInt());
            return Yield;
        case eOperation::Assign:
            a[0].Set(a[1].val);
            return Continue;
        case eOperation::AddInteger:
            a[0].Set(std::bit_cast<i32>(a[0].val.bits + a[1].val.bits));
            return Continue;
        case eOperation::SubtractInteger:
            a[0].Set(std::bit_cast<i32>(a[0].val.bits - a[1].val.bits));
            return Continue;
        case eOperation::DivideInteger:
            Require(a[1].AsInt() != 0, "divide by zero");
            a[0].Set(i32(int64_t(a[0].AsInt()) / a[1].AsInt()));
            return Continue;
        case eOperation::MultiplyInteger:
            a[0].Set(std::bit_cast<i32>(a[0].val.bits * a[1].val.bits));
            return Continue;
        case eOperation::AddFloat:
            a[0].Set(SCRIPT_VAR::FromFloat(a[0].AsFloat() + a[1].AsFloat()));
            return Continue;
        case eOperation::SubtractFloat:
            a[0].Set(SCRIPT_VAR::FromFloat(a[0].AsFloat() - a[1].AsFloat()));
            return Continue;
        case eOperation::MultiplyFloat:
            a[0].Set(SCRIPT_VAR::FromFloat(a[0].AsFloat() * a[1].AsFloat()));
            return Continue;
        case eOperation::DivideFloat:
            a[0].Set(SCRIPT_VAR::FromFloat(a[0].AsFloat() / a[1].AsFloat()));
            return Continue;
        case eOperation::SquareRoot:
            // SLUS-21423 0x25B668 uses EE SQRT.S (absolute radicand).
            Require(a[1].ptr, "Missing square root output");
            a[1].Set(SCRIPT_VAR::FromFloat(std::sqrt(std::abs(a[0].AsFloat()))));
            return Continue;
        case eOperation::Sine:
        case eOperation::Cosine:
        {
            Require(a.at(1).ptr && a[1].ptr != &m_Invalid, "Invalid trig output");
            const float radians = a[0].AsFloat() * (3.14159265358979323846f / 180.f);
            a[1].Set(
                SCRIPT_VAR::FromFloat(d.operation == eOperation::Sine ? std::sin(radians) : std::cos(radians)));
            return Continue;
        }
        case eOperation::GreaterFloat:
            test(a[0].AsFloat() > a[1].AsFloat());
            return Continue;
        case eOperation::GreaterEqualFloat:
            test(a[0].AsFloat() >= a[1].AsFloat());
            return Continue;
        case eOperation::Logic:
            t.m_nLogic = a[0].AsInt();
            Require((t.m_nLogic >= 0 && t.m_nLogic <= 8) || (t.m_nLogic >= 21 && t.m_nLogic <= 28),
                    "invalid logical group");
            t.m_bCondition = vcsSource ? t.m_nLogic < 20 : t.m_nLogic > 0 && t.m_nLogic <= 8;
            return Continue;
        case eOperation::Terminate:
            t.m_bFinished = true;
            return Done;
        case eOperation::StartScript:
        case eOperation::StartMissionThread:
        {
            auto& child = StartNewScript(GetBranchTarget(t, a.at(0).AsInt()));
            if (vcsSource)
            {
                child.m_Name = "thread";
                child.m_bResidentWorker = !t.m_bMissionScoped && t.m_nMissionId < 0;
                child.m_bRequiredForProgress = t.m_bResidentWorker && t.m_bRequiredForProgress;
            }
            child.m_bMissionScoped = d.operation == eOperation::StartMissionThread || t.m_bMissionScoped;
            if (t.m_bMissionScoped)
                child.m_nOwnerId = t.m_nOwnerId;
            for (size_t i = 1; i < a.size(); ++i)
                GetLocal(child, int(i - 1)) = a[i].val;
            return Continue;
        }
        case eOperation::Call:
        case eOperation::CallNot:
        {
            Require(t.m_Stack.size() < 16 && (vcsSource || t.m_nBase + d.advance + d.in + d.out <= 104),
                    "invalid SCM call frame");
            tScriptFrame frame{
                d.next, t.m_nBase, {}, d.in, (vcsSource && d.neg) != (d.operation == eOperation::CallNot), true};
            for (int i = 0; i < d.out; ++i)
            {
                auto ptr = a.at(1 + d.in + i).ptr;
                Require(ptr && ptr != &m_Invalid, "invalid SCM call output");
                frame.outs.push_back(ptr);
            }
            frame.debugId = m_nSteps;
            t.m_Stack.push_back(std::move(frame));
            t.m_nBase += d.advance;
            for (int i = 0; i < d.in; ++i)
                GetLocal(t, t.m_nBase + i) = a.at(1 + i).val;
            jump();
            return Continue;
        }
        case eOperation::EqualInt:
            test(a[0].AsInt() == a[1].AsInt());
            return Continue;
        case eOperation::GoSub:
            Require(t.m_Stack.size() < 16, "return stack full");
            t.m_Stack.push_back({d.next, t.m_nBase, {}, 0, vcsSource && d.neg});
            jump();
            return Continue;
        case eOperation::ReturnTrue:
        case eOperation::ReturnFalse:
            if (vcsSource)
                t.m_bCondition = d.operation == eOperation::ReturnTrue;
            else
                test(d.operation == eOperation::ReturnTrue);
            [[fallthrough]];
        case eOperation::Return:
            ReturnFromCall(t);
            return Continue;
        case eOperation::LaunchMission:
        {
            const auto id = a.at(0).AsInt();
            Require(id >= 0 && size_t(id) + 1 < m_Image.m_Offsets.size(), "invalid mission");
            // SLUS-21590 0x3B230C..0x3B2328. Both editions reserve two
            // words before the persistent globals. Reset the mission range
            // on every launch, including a segment already in the cache.
            const auto table = m_Image.m_nMissionTable;
            const auto first = 2u + m_Image.Read<uint16_t>(table + 8);
            const auto count = m_Image.Read<uint16_t>(table + 10);
            Require((first + count) * 4 == m_Image.m_nModelTable && first + count <= m_aScriptSpace.size(),
                    "invalid mission variable range");
            m_Image.LoadMission(id);
            std::fill_n(m_aScriptSpace.begin() + first, count, SCRIPT_VAR{});
            auto& mission = StartNewScript(m_Image.m_Offsets[id], id);
            if (vcsSource)
                mission.m_Name = "mission" + std::to_string(id);
            return Yield;
        }
        case eOperation::Jump:
            jump();
            return Continue;
        case eOperation::JumpIfFalse:
            if (!t.m_bCondition)
                jump();
            return Continue;
        case eOperation::GreaterInt:
            test(a[0].AsInt() > a[1].AsInt());
            return Continue;
        case eOperation::GreaterEqualInt:
            test(a[0].AsInt() >= a[1].AsInt());
            return Continue;
        case eOperation::ScriptName:
            t.m_Name = a[0].val.str;
            return Continue;
        case eOperation::AddTimedValToFloatVar:
        case eOperation::AddTimedFloatVarToFloatVar:
            a[0].Set(SCRIPT_VAR::FromFloat(a[0].AsFloat() + a[1].AsFloat() * m_fTimeStep));
            break;
        case eOperation::SubTimedValFromFloatVar:
        case eOperation::SubTimedFloatVarFromFloatVar:
            a[0].Set(SCRIPT_VAR::FromFloat(a[0].AsFloat() - a[1].AsFloat() * m_fTimeStep));
            break;
        case eOperation::IsEqualFloat001d:
        case eOperation::IsEqualFloat001e:
            test(a[0].AsFloat() == a[1].AsFloat());
            break;
        case eOperation::IsEqualString001f:
        case eOperation::IsEqualString0020:
            test(a[0].val.str == a[1].val.str);
            break;
        case eOperation::GotoIfTrue:
            if (t.m_bCondition)
                jump();
            break;
        case eOperation::CsetVarIntToVarFloat:
            a[0].Set(i32(a[1].AsFloat()));
            break;
        case eOperation::CsetVarFloatToVarInt:
            a[0].Set(SCRIPT_VAR::FromFloat(float(a[1].AsInt())));
            break;
        case eOperation::AbsAnyInt:
            if (a[0].AsInt() < 0)
                a[0].Set(i32(0u - a[0].val.bits));
            break;
        case eOperation::AbsAnyFloat:
            a[0].Set(SCRIPT_VAR::FromFloat(std::fabs(a[0].AsFloat())));
            break;
        // US 1.00 handlers 0x391338 and 0x391730 read the NOT bit at
        // 0x20C and feed !NOT into IF aggregation. The disc does not read
        // SA language or region settings to choose its distance unit.
        case eOperation::AreMeasurementsInMetres:
        case eOperation::UnknownCheckCommand92ea:
            test(true);
            break;
        case eOperation::ConvertMetresToFeet:
        case eOperation::ConvertMetresToFeetInt:
        {
            // SLUS-21590 0x100378 and 0x1003F0 both multiply in single
            // precision. The integer variant converts back with CVT.W.S.
            constexpr float scale = std::bit_cast<float>(0x40555555u);
            const bool integer = d.operation == eOperation::ConvertMetresToFeetInt;
            const float feet = (integer ? float(a.at(0).AsInt()) : a.at(0).AsFloat()) * scale;
            if (integer)
                a.at(1).Set(i32(std::clamp(double(feet), -2147483648., 2147483647.)));
            else
                a.at(1).Set(SCRIPT_VAR::FromFloat(feet));
            break;
        }
        case eOperation::BitwiseOr:
            a[2].Set(a[0].AsInt() | a[1].AsInt());
            break;
        case eOperation::BitwiseAnd:
            // Despite the Sanny mnemonic, 0x1008D0 complements the
            // mask before AND. The second input may alias the output.
            a[2].Set(~a[0].AsInt() & a[1].AsInt());
            break;
        case eOperation::IsBitwiseAndNotEqualToZero:
            test((a[0].AsInt() & a[1].AsInt()) != 0);
            break;
        case eOperation::GetIntegerNumberInString:
        {
            auto value = a.at(0).val;
            const auto number = a.at(1).AsInt(), width = a.at(2).AsInt(), start = a.at(3).AsInt();
            Require(number >= 0 && width > 0 && width <= 10 && start >= 0 &&
                        size_t(start) + size_t(width) <= value.str.size(),
                    "invalid SCM text label field");
            auto digits = std::to_string(number);
            Require(digits.size() <= size_t(width), "SCM label overflow");
            digits.insert(0, size_t(width) - digits.size(), '0');
            value.str.replace(start, width, digits);
            a[0].Set(value);
            break;
        }
        case eOperation::UnknownTimerCommand2151:
            // SLUS 0x333EA0 reads only the thread's NOT byte (0x20C) and combines
            // that byte directly with IF. There is no timer read or second inversion.
            t.UpdateCompareFlag(d.neg);
            break;
        case eOperation::SetDeatharrestState:
            t.m_bDeathArrestEnabled = a.at(0).AsInt() != 0;
            break;
        case eOperation::HasDeatharrestBeenExecuted:
            test(t.m_bDeathArrestExecuted);
            break;
        case eOperation::Line:
            // SLUS-21590 0x333CE8 consumes six debug operands without drawing in retail.
            Require(a.size() == 6, "invalid debug line");
            break;
        case eOperation::UnknownCommand6141:
        case eOperation::VcsBuildWorldGeometry:
            // The retail US handlers at 0x3916C0 and 0x21B258 both compare false.
            // The latter consumes one argument and performs no geometry operation.
            test(false);
            break;
        case eOperation::ReturnIfTrue:
        case eOperation::ReturnIfTrueAndSetConditionTrue:
            if (t.m_bCondition)
                ReturnFromCall(t);
            break;
        default:
            if (!m_Engine || !m_Engine(t, d))
            {
                t.m_nCurrentIP = d.pc;
                throw std::runtime_error("unsupported engine command");
            }
        }
        return Continue;
    }

    std::string Describe(const CRunningScript& t, const tScriptCommand& d)
    {
        std::ostringstream s;
        s << t.m_Name << " m=" << t.m_nMissionId << " ip=0x" << std::hex << d.pc << " op=" << std::setfill('0')
          << std::setw(4) << (d.op | (d.neg ? 0x8000 : 0)) << std::dec;
        for (auto& a : d.args)
        {
            s << ' ';
            if (a.ptr)
                s << (a.type >= 0xcd ? '$' : '@') << a.index << '=';
            if (a.type == 10 || !a.val.str.empty())
                s << '"' << a.val.str << '"';
            else if (a.type == 9 || (a.type >= 2 && a.type <= 5))
                s << a.AsFloat();
            else
                s << a.AsInt();
        }
        return s.str();
    }

    CTheScripts::CTheScripts(const CScriptImage& im, std::ostream& out, eScriptMode mode)
        : m_VM(im), m_Log(out), m_Mode(mode)
    {
        Require(im.Profile().story == eStory::VCS || mode == eScriptMode::Strict, "LCS requires strict execution");
        m_Log << (im.m_Segments.empty() ? "scm_sha256=" : "resident_sha256=") << im.m_Checksum << " mode="
              << (mode == eScriptMode::Gameplay ? "gameplay"
                  : mode == eScriptMode::Strict ? "strict"
                                                : "exploration only (unbound engine calls)")
              << "\n";
        m_VM.StartNewScript(0);
        m_VM.m_Before = [this](CRunningScript& t, const tScriptCommand& d)
        {
            const bool vcsSource = m_VM.m_Image.Profile().story == eStory::VCS;
            if (vcsSource && t.m_bResidentWorker && CScriptOpcodePolicy::RequiresContinuity(d.op))
                t.m_bRequiredForProgress = true;
            if (d.operation == eOperation::VcsCreatePlayer || d.operation == eOperation::CreatePlayer)
                m_nPlayerRequests++;
            if (d.operation == eOperation::LaunchMission)
                ++m_MissionRequests[d.args.at(0).AsInt()];
            const bool first = m_Visited.insert(d.pc).second;
            // Keep a branch from each LCS attempt even when the retry follows a previously visited path.
            if (!vcsSource && d.operation == eOperation::RegisterMissionGiven)
                t.m_bTraceMissionBranch = true;
            const bool branch = t.m_bTraceMissionBranch && d.operation == eOperation::JumpIfFalse &&
                                d.pc >= m_VM.m_Image.m_nMainSize;
            if (branch)
                t.m_bTraceMissionBranch = false;
            if (first || branch || m_bFull || d.operation == eOperation::RegisterMissionPassed)
            {
                m_Last = Describe(t, d);
                m_Log << m_VM.m_nClock << ' ' << m_Last << "\n";
            }
        };
        m_VM.m_Engine = [this](CRunningScript& t, const tScriptCommand& d)
        {
            m_Status = eOpcodeStatus::Host;
            m_RejectReason.clear();
            if (d.operation != eOperation::Missing && m_Dispatch && m_Dispatch(t, d))
                return true;
            m_Status = eOpcodeStatus::Missing;
            if (IsGameplay())
            {
                ++m_Unsupported[d.op];
                m_Severity = CScriptOpcodePolicy::Classify(d);
                if (m_Severity > eScriptSeverity::Warning)
                    return false;
                // Record the real missing invocation. No comparison, output,
                // branch target, stack entry or mission variable is fabricated.
                if (m_Reported.emplace(d.op, d.pc).second)
                    m_Log << CScriptOpcodePolicy::Name(m_Severity) << " MISSING " << Describe(t, d) << " reason="
                          << (m_RejectReason.empty() ? "unsupported variant or command" : m_RejectReason)
                          << " action=continue\n"
                          << std::flush;
                return true;
            }
            if (++m_Unsupported[d.op] == 1)
                m_Log << "UNBOUND " << Describe(t, d) << "\n";
            if (m_Mode != eScriptMode::Exploration)
                return false;
            // Exploration has no authority to certify a completed game event.
            m_Severity = eScriptSeverity::Error;
            t.UpdateCompareFlag(false, d.neg);
            return true;
        };
    }

    void CTheScripts::Trace(const CRunningScript& thread, const tScriptCommand& command)
    {
        m_Recent[m_nTrace++ % m_Recent.size()] = {command.pc, thread.m_nMissionId,
                                                  uint16_t(command.op | (command.neg ? 0x8000 : 0)), m_Status,
                                                  m_Severity};
        if (m_Observe)
            m_Observe(thread, command, m_Status);
    }

    unsigned CScriptVM::AdvanceClock(unsigned elapsed)
    {
        // The US disc runs frame-counted WAIT 0 loops alongside real-time
        // timers. Keep the camera/world clock at host precision, but resume
        // the script scheduler on nominal PS2 frames. Do not replay missed
        // polls on a stall against an unchanged copy of the engine world.
        // Millisecond timestamps are truncated. The first two frame
        // boundaries are 33 and 66 ms, followed by 100 ms.
        const auto frame = [](uint64_t ms) { return (ms * FramesPerSecond + FramesPerSecond - 1) / 1000; };
        const auto before = frame(m_nClock);
        m_nClock += elapsed;
        const auto after = frame(m_nClock);
        if (before == after)
            return 0;
        return static_cast<unsigned>(after * 1000 / FramesPerSecond - before * 1000 / FramesPerSecond);
    }

    float CScriptVM::GetScriptFrameStep() const
    {
        // Convert the VM's 20 ms timer units to nominal 30 Hz script frames.
        return m_fTimeStep * (FramesPerSecond / 50.f);
    }

    bool CTheScripts::ProcessFrame(unsigned elapsed)
    {
        if (m_bEnded)
            return false;
        const unsigned step = m_VM.AdvanceClock(elapsed);
        if (!step)
            return false;
        RunThreads(step);
        return true;
    }

    // Explicit VM steps are also used to drain initialization before the
    // first game frame and by the offline instruction tests.
    void CTheScripts::Process(unsigned delta)
    {
        if (m_bEnded)
            return;
        m_VM.m_nClock += delta;
        RunThreads(delta);
    }

    void CTheScripts::RunThreads(unsigned delta)
    {
        if (m_BeginFrame)
            m_BeginFrame();
        // SLUS-21590 0x3B1A48 / 0x3B1AD0 scale by the game timestep in 20 ms units.
        // Keep sub-frame precision at high frame rates and the PS2 stall ceiling.
        m_VM.m_fTimeStep = std::min(float(delta) / 20.f, 10.f / 3.f);
        // Init missions run to a yield/return before their caller resumes.
        size_t count = m_VM.m_Active.size();
        try
        {
            for (size_t i = count; i > 0; --i)
            {
                auto& t = *m_VM.m_Active[i - 1];
                if (t.m_bFinished || t.m_bSuspended)
                    continue;
                t.m_aLocalVars[104].bits += delta;
                t.m_aLocalVars[105].bits += delta;
                if (t.m_nWake > m_VM.m_nClock)
                    continue;
                t.m_bSkipWakeTime = false;
                for (int n = 0;; ++n)
                {
                    tScriptCommand d;
                    d.pc = t.m_nCurrentIP;
                    bool decoded = false;
                    m_Status = eOpcodeStatus::VM;
                    m_Severity = eScriptSeverity::None;
                    try
                    {
                        Require(n < 50000, "per-thread instruction budget exceeded");
                        d = m_VM.ReadCommand(t);
                        decoded = true;
                        t.m_nRawCondition = -1;
                        if (m_BeforeTrace)
                            m_BeforeTrace(t, d);
                        auto result = m_VM.ProcessOneCommand(t, d);
                        Trace(t, d);
                        if (result != CScriptVM::Continue)
                            break;
                    }
                    catch (const std::exception& e)
                    {
                        if (!decoded)
                        {
                            d.op = 0xffff;
                            try
                            {
                                auto raw = m_VM.m_Image.Read<uint16_t>(d.pc);
                                d.op = raw & 0x7fff;
                                d.neg = raw >> 15;
                                if (d.op >= m_VM.m_Image.m_aArity.size() || m_VM.m_Image.m_aArity[d.op] == -2)
                                    m_Status = eOpcodeStatus::Unknown;
                            }
                            catch (const std::exception&)
                            {
                            }
                        }
                        if (m_Status != eOpcodeStatus::Unknown && m_Status != eOpcodeStatus::Missing)
                            m_Status = eOpcodeStatus::Fault;
                        t.m_nCurrentIP = d.pc;
                        // Hold only a separately scheduled resident worker. Keep its
                        // locals, stack and IP intact for F10. Faults remain fatal.
                        if (IsGameplay() && m_Severity != eScriptSeverity::Fatal && t.m_bResidentWorker &&
                            !t.m_bRequiredForProgress && !t.m_bMissionScoped && t.m_nMissionId < 0 &&
                            (m_Status == eOpcodeStatus::Missing || m_Status == eOpcodeStatus::Unknown) &&
                            m_CanSuspendWorker && m_CanSuspendWorker())
                        {
                            t.m_bSuspended = true;
                            m_Severity = eScriptSeverity::Error;
                            Trace(t, d);
                            m_Log << "SUSPENDED " << Describe(t, d) << " severity=ERROR reason=" << e.what()
                                  << "\n"
                                  << std::flush;
                            break;
                        }
                        m_Failure = Describe(t, d);
                        m_Severity = eScriptSeverity::Fatal;
                        Trace(t, d);
                        m_Log << (m_Status == eOpcodeStatus::Unknown ? "UNKNOWN " : "FAILED ") << Describe(t, d)
                              << "\n";
                        m_Log << "BLOCKED " << t.m_Name << " ip=" << std::hex << t.m_nCurrentIP << std::dec
                              << " severity=FATAL " << e.what() << " after " << m_Last << "\n"
                              << std::flush;
                        throw;
                    }
                }
            }
            std::erase_if(m_VM.m_Active, [](auto& t) { return t->m_bFinished; });
            if (m_VM.m_Active.empty())
                m_bEnded = true;
        }
        catch (...)
        {
            m_bEnded = true;
            throw;
        }
    }

    int CTheScripts::GetMissionRequests(int id) const
    {
        auto it = m_MissionRequests.find(id);
        return it == m_MissionRequests.end() ? 0 : it->second;
    }
    void CTheScripts::PrintReport()
    {
        m_Log << "steps=" << m_VM.m_nSteps << " unique=" << m_Visited.size()
              << " player_requests=" << m_nPlayerRequests << " soldier_requests=" << GetMissionRequests(7)
              << " active=" << m_VM.m_Active.size() << " unbound_types=" << m_Unsupported.size() << "\n";
        for (auto& [op, n] : m_Unsupported)
            m_Log << "missing " << std::hex << op << " " << std::dec << n << "\n";
        for (auto& t : m_VM.m_Active)
            m_Log << "live " << t->m_Name << " " << t->m_nMissionId << " " << std::hex << t->m_nCurrentIP
                  << std::dec << "\n";
        m_Log << std::flush;
    }
} // namespace stories::scm
