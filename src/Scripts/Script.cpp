#include "Scripts/Script.h"
#include "Game/VCS/ScriptCommands.h"
namespace stories::scm
{
    using enum stories::vcs::eScriptCommands;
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
    }

    void CRunningScript::UpdateCompareFlag(bool value, bool neg)
    {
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
                pos = ty < timer+2 ? 104 + ty - timer : t.m_nBase + ty - (arr ? timer+98 : timer+2);
            if (arr)
            {
                int which = m_Image.Read<u8>(pc++), count = m_Image.Read<u8>(pc++);
                int index = GetLocal(t, which + t.m_nBase).AsInt();
                if (index < 0 || index >= count)
                {
                    Require(!lcs, "invalid LCS array index");
                    m_Invalid = {};
                    a.ptr = &m_Invalid;
                    return a;
                }
                pos += index;
            }
            a.index = pos;
            if (glob)
            {
                if (lcs)
                    Require(pos >= 2 && u32(pos) < m_Image.m_nModelTable / 4, "invalid LCS global");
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
        if (spec.form == eOperandForm::Name8)
        {
            auto bytes = m_Image.Read<std::array<char, 8>>(p);
            auto& name = d.args.emplace_back();
            name.type = 10;
            name.val.str.assign(bytes.begin(), std::find(bytes.begin(), bytes.end(), '\0'));
            p += bytes.size();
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
        if (d.operation == eOperation::Assign)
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

    CScriptVM::Run CScriptVM::ProcessNextCommand(CRunningScript& t)
    {
        return ProcessOneCommand(t, ReadCommand(t));
    }

    CScriptVM::Run CScriptVM::ProcessOneCommand(CRunningScript& t, const tScriptCommand& d)
    {
        const bool vcsSource = m_Image.Profile().story == eStory::VCS;
        if (!vcsSource)
            Require(d.operation != eOperation::Unknown && d.operation != eOperation::VcsOnly &&
                        d.operation == m_Image.Lookup(d.op).operation, "invalid LCS operation");
        if (m_Before)
            m_Before(t, d);
        ++m_nSteps;
        const auto& a = d.args;
        const u32 op = d.op;
        auto test = [&](bool b) { t.UpdateCompareFlag(b, d.neg); };
        t.m_nCurrentIP = d.next;
        auto jump = [&]() { t.m_nCurrentIP = GetBranchTarget(t, a.at(0).AsInt()); };
        switch (d.operation)
        {
        case eOperation::Nop:
            return Continue;
        case eOperation::Wait:
            t.m_nWake = m_nClock + std::max(0, a.at(0).AsInt());
            return Yield;
        case eOperation::Assign:
            a[0].Set(a[1].val);
            return Continue;
        case eOperation::EqualInt:
            test(a[0].AsInt() == a[1].AsInt());
            return Continue;
        case eOperation::GoSub:
            Require(t.m_Stack.size() < 16, "return stack full");
            t.m_Stack.push_back({d.next, t.m_nBase, {}});
            jump();
            return Continue;
        case eOperation::Return:
            ReturnFromCall(t);
            return Continue;
        case eOperation::LaunchMission:
        {
            const auto id = a.at(0).AsInt();
            Require(id >= 0 && size_t(id)+1 < m_Image.m_Offsets.size(), "invalid LCS mission");
            const auto table = m_Image.m_nMissionTable;
            const auto first = 2u + m_Image.Read<uint16_t>(table+8);
            const auto count = m_Image.Read<uint16_t>(table+10);
            Require(first+count == m_Image.m_nModelTable/4 && first+count <= m_aScriptSpace.size(),
                    "invalid LCS mission variable range");
            m_Image.LoadMission(id);
            std::fill_n(m_aScriptSpace.begin()+first, count, SCRIPT_VAR{});
            StartNewScript(m_Image.m_Offsets[id], id);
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
        default:
            break;
        }
        if (!vcsSource)
        {
            if (m_Engine && m_Engine(t, d))
                return Continue;
            t.m_nCurrentIP = d.pc;
            throw std::runtime_error("unsupported LCS command");
        }
        switch (op)
        {
        case COMMAND_SIN:
        case COMMAND_COS:
        {
            const float radians = a.at(0).AsFloat() * (3.14159265358979323846f / 180.f);
            a.at(1).Set(SCRIPT_VAR::FromFloat(op == COMMAND_SIN ? std::sin(radians) : std::cos(radians)));
            break;
        }
        case COMMAND_NOP:
            break;
        case COMMAND_WAIT:
            t.m_nWake = m_nClock + std::max(0, a[0].AsInt());
            return Yield;
        case COMMAND_GOTO:
            jump();
            break;
        case COMMAND_ASSIGN_02E2:
        case COMMAND_SET_VAR_INT:
        case COMMAND_SET_VAR_FLOAT:
        case COMMAND_SET_VAR_TEXT_LABEL:
        case COMMAND_ASSIGN_0035:
        case COMMAND_ASSIGN_0036:
        case COMMAND_ASSIGN_0037:
            a[0].Set(a[1].val);
            break;
        case COMMAND_ADD_INT_0007:
        case COMMAND_ADD_INT_0029:
            a[0].Set(i32(a[0].val.bits + a[1].val.bits));
            break;
        case COMMAND_ADD_FLOAT_0008:
        case COMMAND_ADD_FLOAT_002A:
            a[0].Set(SCRIPT_VAR::FromFloat(a[0].AsFloat() + a[1].AsFloat()));
            break;
        case COMMAND_SUBTRACT_INT_0009:
        case COMMAND_SUBTRACT_INT_002B:
            a[0].Set(i32(a[0].val.bits - a[1].val.bits));
            break;
        case COMMAND_SUBTRACT_FLOAT_000A:
        case COMMAND_SUBTRACT_FLOAT_002C:
            a[0].Set(SCRIPT_VAR::FromFloat(a[0].AsFloat() - a[1].AsFloat()));
            break;
        case COMMAND_ADD_TIMED_VAL_TO_FLOAT_VAR:
        case COMMAND_ADD_TIMED_FLOAT_VAR_TO_FLOAT_VAR:
            a[0].Set(SCRIPT_VAR::FromFloat(a[0].AsFloat() + a[1].AsFloat() * m_fTimeStep));
            break;
        case COMMAND_SUB_TIMED_VAL_FROM_FLOAT_VAR:
        case COMMAND_SUB_TIMED_FLOAT_VAR_FROM_FLOAT_VAR:
            a[0].Set(SCRIPT_VAR::FromFloat(a[0].AsFloat() - a[1].AsFloat() * m_fTimeStep));
            break;
        case COMMAND_MULTIPLY_INT_000B:
        case COMMAND_MULTIPLY_INT_002D:
            a[0].Set(i32(a[0].val.bits * a[1].val.bits));
            break;
        case COMMAND_MULTIPLY_FLOAT_000C:
        case COMMAND_MULTIPLY_FLOAT_002E:
            a[0].Set(SCRIPT_VAR::FromFloat(a[0].AsFloat() * a[1].AsFloat()));
            break;
        case COMMAND_DIVIDE_INT_000D:
        case COMMAND_DIVIDE_INT_002F:
            Require(a[1].AsInt() != 0, "divide by zero");
            a[0].Set(i32(int64_t(a[0].AsInt()) / a[1].AsInt()));
            break;
        case COMMAND_DIVIDE_FLOAT_000E:
        case COMMAND_DIVIDE_FLOAT_0030:
            a[0].Set(SCRIPT_VAR::FromFloat(a[0].AsFloat() / a[1].AsFloat()));
            break;
        case COMMAND_IS_GREATER_INT_000F:
        case COMMAND_IS_GREATER_INT_0010:
        case COMMAND_IS_GREATER_INT_0011:
            test(a[0].AsInt() > a[1].AsInt());
            break;
        case COMMAND_IS_GREATER_FLOAT_0012:
        case COMMAND_IS_GREATER_FLOAT_0013:
        case COMMAND_IS_GREATER_FLOAT_0014:
            test(a[0].AsFloat() > a[1].AsFloat());
            break;
        case COMMAND_IS_GREATER_OR_EQUAL_INT_0015:
        case COMMAND_IS_GREATER_OR_EQUAL_INT_0016:
        case COMMAND_IS_GREATER_OR_EQUAL_INT_0017:
            test(a[0].AsInt() >= a[1].AsInt());
            break;
        case COMMAND_IS_GREATER_OR_EQUAL_FLOAT_0018:
        case COMMAND_IS_GREATER_OR_EQUAL_FLOAT_0019:
        case COMMAND_IS_GREATER_OR_EQUAL_FLOAT_001A:
            test(a[0].AsFloat() >= a[1].AsFloat());
            break;
        case COMMAND_IS_EQUAL_INT_001B:
        case COMMAND_IS_EQUAL_INT_02DB:
        case COMMAND_IS_EQUAL_INT_001C:
            test(a[0].AsInt() == a[1].AsInt());
            break;
        case COMMAND_IS_EQUAL_FLOAT_001D:
        case COMMAND_IS_EQUAL_FLOAT_001E:
            test(a[0].AsFloat() == a[1].AsFloat());
            break;
        case COMMAND_IS_EQUAL_STRING_001F:
        case COMMAND_IS_EQUAL_STRING_0020:
            test(a[0].val.str == a[1].val.str);
            break;
        case COMMAND_GOTO_IF_TRUE:
            if (t.m_bCondition)
                jump();
            break;
        case COMMAND_GOTO_IF_FALSE:
            if (!t.m_bCondition)
                jump();
            break;
        case COMMAND_TERMINATE_THIS_SCRIPT:
            t.m_bFinished = true;
            return Done;
        case COMMAND_START_NEW_SCRIPT:
        case COMMAND_LAUNCH_MISSION:
        {
            auto& child = StartNewScript(GetBranchTarget(t, a.at(0).AsInt()));
            child.m_Name = "thread";
            child.m_bResidentWorker = !t.m_bMissionScoped && t.m_nMissionId < 0;
            child.m_bRequiredForProgress = t.m_bResidentWorker && t.m_bRequiredForProgress;
            if (t.m_bMissionScoped)
            {
                child.m_bMissionScoped = true;
                child.m_nOwnerId = t.m_nOwnerId;
            }
            for (size_t i = 1; i < a.size(); i++)
                GetLocal(child, int(i - 1)) = a[i].val;
            break;
        }
        case COMMAND_GOSUB:
        case COMMAND_GOSUB_FILE:
        case COMMAND_ARGS_037A:
        case COMMAND_ARGS_037B:
        {
            Require(t.m_Stack.size() < 16, "return stack full");
            // SLUS-21590: 003B2578/003B2588 set stack bits 23 and 22.
            // 002561C8 inverts the returned predicate iff bit 22 is set.
            tScriptFrame f{t.m_nCurrentIP,
                           t.m_nBase,
                           {},
                           d.in,
                           d.neg != (d.op == COMMAND_ARGS_037A),
                           d.op == COMMAND_ARGS_037A || d.op == COMMAND_ARGS_037B};
            for (int n = 0; n < d.out; n++)
            {
                auto ptr = a.at(1 + d.in + n).ptr;
                Require(ptr, "call result is not a variable");
                f.outs.push_back(ptr);
            }
            t.m_Stack.push_back(f);
            t.m_nBase += d.advance;
            for (int n = 0; n < d.in; n++)
                GetLocal(t, t.m_nBase + n) = a.at(1 + n).val;
            jump();
            break;
        }
        case COMMAND_RETURN:
            ReturnFromCall(t);
            break;
        case COMMAND_CSET_VAR_INT_TO_VAR_FLOAT:
            a[0].Set(i32(a[1].AsFloat()));
            break;
        case COMMAND_CSET_VAR_FLOAT_TO_VAR_INT:
            a[0].Set(SCRIPT_VAR::FromFloat(float(a[1].AsInt())));
            break;
        case COMMAND_ABS_ANY_INT:
            if (a[0].AsInt() < 0)
                a[0].Set(i32(0u - a[0].val.bits));
            break;
        case COMMAND_ABS_ANY_FLOAT:
            a[0].Set(SCRIPT_VAR::FromFloat(std::fabs(a[0].AsFloat())));
            break;
        case COMMAND_RETURN_TRUE:
        case COMMAND_RETURN_FALSE:
            t.m_bCondition = (op == COMMAND_RETURN_TRUE);
            ReturnFromCall(t);
            break;
        case COMMAND_IF:
            t.m_nLogic = a[0].AsInt();
            t.m_bCondition = t.m_nLogic < 20;
            break;
        // US 1.00 handlers 0x391338 and 0x391730 read the NOT bit at
        // 0x20C and feed !NOT into IF aggregation. The disc does not read
        // SA language or region settings to choose its distance unit.
        case COMMAND_ARE_MEASUREMENTS_IN_METRES:
        case COMMAND_UNKNOWN_CHECK_COMMAND_92EA:
            test(true);
            break;
        case COMMAND_CONVERT_METRES_TO_FEET:
        case COMMAND_CONVERT_METRES_TO_FEET_INT:
        {
            // SLUS-21590 0x100378 and 0x1003F0 both multiply in single
            // precision. The integer variant converts back with CVT.W.S.
            constexpr float scale = std::bit_cast<float>(0x40555555u);
            const bool integer = d.op == COMMAND_CONVERT_METRES_TO_FEET_INT;
            const float feet = (integer ? float(a.at(0).AsInt()) : a.at(0).AsFloat()) * scale;
            if (integer)
                a.at(1).Set(i32(std::clamp(double(feet), -2147483648., 2147483647.)));
            else
                a.at(1).Set(SCRIPT_VAR::FromFloat(feet));
            break;
        }
        case COMMAND_BITWISE_OR:
            a[2].Set(a[0].AsInt() | a[1].AsInt());
            break;
        case COMMAND_BITWISE_AND:
            // Despite the Sanny mnemonic, 0x1008D0 complements the
            // mask before AND. The second input may alias the output.
            a[2].Set(~a[0].AsInt() & a[1].AsInt());
            break;
        case COMMAND_IS_BITWISE_AND_NOT_EQUAL_TO_ZERO:
            test((a[0].AsInt() & a[1].AsInt()) != 0);
            break;
        case COMMAND_GET_INTEGER_NUMBER_IN_STRING:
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
        case COMMAND_SET_DEATHARREST_STATE:
            t.m_bDeathArrestEnabled = a.at(0).AsInt() != 0;
            break;
        case COMMAND_HAS_DEATHARREST_BEEN_EXECUTED:
            test(t.m_bDeathArrestExecuted);
            break;
        case COMMAND_LINE:
            // SLUS-21590 0x333CE8 consumes six debug operands without drawing in retail.
            Require(a.size() == 6, "invalid debug line");
            break;
        case COMMAND_UNKNOWN_COMMAND_6141:
        case COMMAND_BUILD_WORLD_GEOMETRY:
            // The retail US handlers at 0x3916C0 and 0x21B258 both compare false.
            // The latter consumes one argument and performs no geometry operation.
            test(false);
            break;
        case COMMAND_SCRIPT_NAME:
            t.m_Name = a[0].val.str;
            break;
        case COMMAND_LOAD_AND_LAUNCH_MISSION_INTERNAL:
        {
            auto m = a[0].AsInt();
            Require(m >= 0 && size_t(m + 1) < m_Image.m_Offsets.size(), "invalid mission");
            m_Image.LoadMission(m);
            auto& child = StartNewScript(m_Image.m_Offsets[m], m);
            child.m_Name = "mission" + std::to_string(m);
            return Yield;
        }
        case COMMAND_RETURN_IF_TRUE:
        case COMMAND_RETURN_IF_TRUE_AND_SET_CONDITION_TRUE:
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
        m_Log << (im.m_Segments.empty() ? "scm_sha256=" : "resident_sha256=") << im.m_Checksum
              << " mode=" << (mode == eScriptMode::Gameplay ? "gameplay" :
                               mode == eScriptMode::Strict ? "strict" : "exploration only (unbound engine calls)")
              << "\n";
        m_VM.StartNewScript(0);
        m_VM.m_Before = [this](CRunningScript& t, const tScriptCommand& d)
        {
            const bool vcsSource = m_VM.m_Image.Profile().story == eStory::VCS;
            if (vcsSource && t.m_bResidentWorker && CScriptOpcodePolicy::RequiresContinuity(d.op))
                t.m_bRequiredForProgress = true;
            if (vcsSource && d.op == COMMAND_CREATE_PLAYER)
                m_nPlayerRequests++;
            if (vcsSource && d.op == COMMAND_LOAD_AND_LAUNCH_MISSION_INTERNAL)
                ++m_MissionRequests[d.args.at(0).AsInt()];
            const bool first = m_Visited.insert(d.pc).second;
            if (first || m_bFull || (vcsSource && d.op == COMMAND_REGISTER_MISSION_PASSED))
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
                    m_Log << CScriptOpcodePolicy::Name(m_Severity) << " MISSING " << Describe(t, d)
                          << " reason=" << (m_RejectReason.empty() ? "unsupported variant or command" : m_RejectReason)
                          << " action=continue\n" << std::flush;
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
            uint16_t(command.op | (command.neg ? 0x8000 : 0)), m_Status, m_Severity};
        if (m_Observe)
            m_Observe(thread, command, m_Status);
    }

    unsigned CScriptVM::AdvanceClock(unsigned elapsed)
    {
        // The US disc runs frame-counted WAIT 0 loops alongside real-time
        // timers. Keep the camera/world clock at host precision, but resume
        // the script scheduler on nominal PS2 frames. Do not replay missed
        // polls on a stall against an unchanged copy of the engine world.
        constexpr uint64_t framesPerSecond = 30;
        // Millisecond timestamps are truncated. The first two frame
        // boundaries are 33 and 66 ms, followed by 100 ms.
        const auto frame = [](uint64_t ms) { return (ms * framesPerSecond + framesPerSecond - 1) / 1000; };
        const auto before = frame(m_nClock);
        m_nClock += elapsed;
        const auto after = frame(m_nClock);
        if (before == after)
            return 0;
        return static_cast<unsigned>(after * 1000 / framesPerSecond - before * 1000 / framesPerSecond);
    }

    float CScriptVM::GetScriptFrameStep() const
    {
        // Convert the VM's 20 ms timer units to nominal 30 Hz script frames.
        return m_fTimeStep * (30.f / 50.f);
    }

    void CTheScripts::ProcessFrame(unsigned elapsed)
    {
        if (!m_bEnded)
            if (const unsigned step = m_VM.AdvanceClock(elapsed))
                RunThreads(step);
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
                            !t.m_bRequiredForProgress && !t.m_bMissionScoped &&
                            t.m_nMissionId < 0 && (m_Status == eOpcodeStatus::Missing || m_Status == eOpcodeStatus::Unknown) &&
                            m_CanSuspendWorker && m_CanSuspendWorker())
                        {
                            t.m_bSuspended = true;
                            m_Severity = eScriptSeverity::Error;
                            Trace(t, d);
                            m_Log << "SUSPENDED " << Describe(t, d) << " severity=ERROR reason=" << e.what() << "\n" << std::flush;
                            break;
                        }
                        m_Failure = Describe(t, d);
                        m_Severity = eScriptSeverity::Fatal;
                        Trace(t, d);
                        m_Log << (m_Status == eOpcodeStatus::Unknown ? "UNKNOWN " : "FAILED ") << Describe(t, d)
                              << "\n";
                        m_Log << "BLOCKED " << t.m_Name << " ip=" << std::hex << t.m_nCurrentIP << std::dec << " severity=FATAL " << e.what()
                              << " after " << m_Last << "\n"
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
