#include "Debug/ScriptDebugger.h"
#include "Debug/DebugMenu.h"
#include <chrono>
#include <cstdio>

namespace stories::debug
{
    namespace
    {
        using namespace scm;
        // Decode only the four operand encodings emitted by CScriptEngine::Add.
        std::string DescribeCall(sa::eScriptCommands op, const sa::CScriptEngine& engine)
        {
            char buf[96];
            snprintf(buf, sizeof(buf), "%04X (", unsigned(op));
            std::string line(buf);
            const auto* data = engine.m_aData;
            size_t i = sizeof(op);
            while (i < engine.m_nOffset)
            {
                if (i > sizeof(op))
                    line += ", ";
                const int tag = data[i++];
                if (tag == 14 && i < engine.m_nOffset)
                {
                    unsigned n = data[i++];
                    if (i + n > engine.m_nOffset)
                        break;
                    line += '"';
                    line.append(reinterpret_cast<const char*>(data + i), n);
                    line += '"';
                    i += n;
                    continue;
                }
                if (tag == 3 && i + 2 <= engine.m_nOffset)
                {
                    uint16_t out;
                    memcpy(&out, data + i, 2);
                    i += 2;
                    if (out < 32)
                        snprintf(buf, sizeof(buf), "out%u=%d", unsigned(out), engine.GetResult(out));
                    else
                        snprintf(buf, sizeof(buf), "out%u", unsigned(out));
                }
                else if ((tag == 1 || tag == 6) && i + 4 <= engine.m_nOffset)
                {
                    int v;
                    memcpy(&v, data + i, 4);
                    i += 4;
                    if (tag == 6)
                        snprintf(buf, sizeof(buf), "%.7g", std::bit_cast<float>(v));
                    else
                        snprintf(buf, sizeof(buf), "%d", v);
                }
                else
                    break;
                line += buf;
            }
            return line + (engine.m_aThread[0xc5] ? ")  flag=1" : ")  flag=0");
        }
        bool Returning(eOperation op)
        {
            using enum eOperation;
            return op == Return || op == ReturnFalse || op == ReturnTrue || op == ReturnIfTrue ||
                   op == ReturnIfTrueAndSetConditionTrue;
        }
    } // namespace

    void CScriptDebugger::Start(scm::CTheScripts& scripts, const fs::path& directory)
    {
        m_pScripts = &scripts;
        m_Directory = directory;
        auto& image = scripts.m_VM.m_Image;
        m_Title = image.Profile().story == eStory::VCS ? "VCS" : "LCS";
        for (u32 i = 0; i < image.m_aArity.size(); ++i)
            if (auto name = image.Lookup(i).name; !name.empty())
                m_Names.emplace(i, name);
        scripts.m_BeforeTrace = [this](auto& t, const auto& d) { Before(t, d); };
    }

    void CScriptDebugger::Attach(CWorld& world)
    {
        world.m_ScriptEngine.m_Observe = [this](auto op, const auto& engine)
        {
            if (m_bExecuting && m_Pending)
            {
                // Death predicates also accept stale references. Reuse the handler's
                // actual validity check without issuing a second engine command.
                if (op == sa::COMMAND_DOES_CHAR_EXIST || op == sa::COMMAND_DOES_VEHICLE_EXIST)
                    m_Pending->subjectExists = engine.m_aThread[0xc5] != 0;
                m_Pending->sa.push_back(DescribeCall(op, engine));
            }
        };
        auto bind = [this](CScriptHandles& handles, int kind)
        { handles.m_Observe = [this, kind](int h, uint64_t owner, bool add) { Track(kind, h, owner, add); }; };
        bind(world.m_Peds.m_Peds, 0);
        bind(world.m_Vehicles.m_Cars, 1);
        bind(world.m_Objects.m_Objects, 2);
    }

    uint64_t CScriptDebugger::Frame(const scm::CRunningScript& t)
    {
        for (auto i = t.m_Stack.rbegin(); i != t.m_Stack.rend(); ++i)
            if (i->call)
                return i->debugId;
        return 0;
    }

    const scm::CRunningScript* CScriptDebugger::Thread(uint64_t id) const
    {
        for (auto& t : m_pScripts->m_VM.m_Active)
            if (t->m_nDebugId == id)
                return t.get();
        return nullptr;
    }

    const char* CScriptDebugger::Name(u32 op) const
    {
        auto it = m_Names.find(op);
        return it == m_Names.end() ? "UNKNOWN" : it->second.c_str();
    }

    void CScriptDebugger::Open()
    {
        if (m_OnOpen)
            m_OnOpen();
        m_bPinned = true;
    }

    void CScriptDebugger::Hold(const char* reason, uint64_t thread)
    {
        m_Reason = reason;
        m_Run = eRun::Held;
        m_nThread = thread;
        m_bShowPending = false;
        m_Selected.reset();
        m_nSelectedLife = 0;
        m_bFollow = true;
        Open();
        if (m_OnHold)
            m_OnHold();
    }

    void CScriptDebugger::Resume(eRun mode)
    {
        if (mode == eRun::Over || mode == eRun::Out)
        {
            m_nStepThread = m_Pending ? m_Pending->site.thread : m_nThread;
            auto* t = Thread(m_nStepThread);
            m_nStepDepth = t ? int(t->m_Stack.size()) : 0;
            if (mode == eRun::Out)
                --m_nStepDepth;
            if (!t || m_nStepDepth < 0)
                mode = eRun::Step;
        }
        if (mode == eRun::Frame)
            m_nFrameGoal = m_nFrame + 1;
        m_Run = mode;
    }

    void CScriptDebugger::Before(scm::CRunningScript& t, const scm::tScriptCommand& d)
    {
        using enum scm::eOperation;
        if (!t.m_nDebugId)
            t.m_nDebugId = ++m_nNextThread;
        auto& vm = m_pScripts->m_VM;
        auto& e = m_Pending.emplace();
        e.site = {m_nSequence + 1, t.m_nDebugId, vm.m_nClock, d.pc, d.op};
        e.name = t.m_Name;
        e.mission = t.m_nMissionId;
        e.logic = t.m_nLogic;
        e.neg = d.neg;
        e.condition = t.m_bCondition;
        e.branch = d.operation == JumpIfFalse || d.operation == Jump;
        e.wait = d.operation == Wait || d.operation == MessageWait;
        if (e.branch && !d.args.empty())
        {
            const int label = d.args[0].AsInt();
            if (label >= 0)
                e.target = u32(label);
            else if (t.m_nMissionId >= 0 && size_t(t.m_nMissionId) < vm.m_Image.m_Offsets.size())
                e.target = vm.m_Image.m_Offsets[t.m_nMissionId] - u32(label);
        }
        m_nDepth = int(t.m_Stack.size());
        const auto frame = Frame(t);
        e.args.reserve(d.args.size());
        for (auto& a : d.args)
        {
            auto& arg = e.args.emplace_back();
            arg.before = a.val;
            arg.type = a.type;
            if (!a.ptr || a.index < 0)
                continue;
            const bool global = size_t(a.index) < vm.m_aScriptSpace.size() && a.ptr == &vm.m_aScriptSpace[a.index];
            arg.slot = {global ? 0 : t.m_nDebugId, global || a.index >= 104 ? 0 : frame, a.index};
            auto w = m_Writers.find(arg.slot);
            if (w != m_Writers.end())
            {
                arg.origin = w->second.site;
                arg.entity = w->second.entity;
                if (arg.entity && m_Lives.at(arg.entity).handle != a.AsInt())
                    arg.entity = 0;
            }
        }
        // RETURN writes the caller's references directly. Snapshot them while the frame is valid.
        m_Returns.clear();
        if (Returning(d.operation) && !t.m_Stack.empty())
        {
            uint64_t caller = 0;
            for (size_t i = t.m_Stack.size() - 1; i > 0; --i)
                if (t.m_Stack[i - 1].call)
                {
                    caller = t.m_Stack[i - 1].debugId;
                    break;
                }
            for (auto* p : t.m_Stack.back().outs)
            {
                if (!p || p == &vm.m_Invalid)
                    continue;
                tArg out;
                out.before = *p;
                for (int i = 0; i < int(t.m_aLocalVars.size()); ++i)
                    if (p == &t.m_aLocalVars[i])
                        out.slot = {t.m_nDebugId, i >= 104 ? 0 : caller, i};
                if (out.slot.index < 0)
                    for (int i = 0; i < int(vm.m_aScriptSpace.size()); ++i)
                        if (p == &vm.m_aScriptSpace[i])
                        {
                            out.slot.index = i;
                            break;
                        }
                if (out.slot.index >= 0)
                    m_Returns.emplace_back(p, std::move(out));
            }
        }
        const bool stepTarget = (m_Run == eRun::Over || m_Run == eRun::Out) && t.m_nDebugId == m_nStepThread &&
                                int(t.m_Stack.size()) <= m_nStepDepth;
        if (m_Breakpoints.contains(d.pc))
            Hold("Breakpoint", t.m_nDebugId);
        else if (m_Run == eRun::Pause || m_Run == eRun::Step || stepTarget)
            Hold(m_Run == eRun::Pause ? "Paused" : "Step", t.m_nDebugId);
        m_bExecuting = true;
    }

    void CScriptDebugger::After(const scm::CRunningScript& t, const scm::tScriptCommand& d,
                                scm::eOpcodeStatus status)
    {
        using enum scm::eOperation;
        m_bExecuting = false;
        const bool decoded = m_Pending.has_value();
        auto& vm = m_pScripts->m_VM;
        if (!decoded)
        {
            auto& failed = m_Pending.emplace();
            failed.site = {m_nSequence + 1, t.m_nDebugId, vm.m_nClock, d.pc, d.op};
            failed.name = t.m_Name;
            failed.mission = t.m_nMissionId;
            failed.neg = d.neg;
        }
        auto& e = *m_Pending;
        ++m_nSequence;
        e.next = t.m_nCurrentIP;
        e.status = status;
        e.severity = m_pScripts->m_Severity;
        e.taken = e.branch && (d.operation == Jump || !e.condition) && status == scm::eOpcodeStatus::VM;
        e.condition = t.m_bCondition;
        if (decoded)
            e.raw = t.m_nRawCondition;
        auto write = [&](tArg& arg, const scm::SCRIPT_VAR& value, uint64_t life)
        {
            arg.after = value;
            arg.written = true;
            arg.entity = life;
            m_Writers[arg.slot] = {e.site, life};
        };
        for (size_t i = 0; i < e.args.size(); ++i)
        {
            auto& arg = e.args[i];
            auto& a = d.args[i];
            if (arg.slot.index < 0)
                continue;
            if (!a.written && a.val.bits == a.ptr->bits && a.val.str == a.ptr->str)
                continue;
            uint64_t life = 0;
            if (d.operation == Assign && e.args.size() > 1)
                life = e.args[1].entity;
            for (auto id : e.entities)
                if (m_Lives.at(id).handle == a.ptr->AsInt() && m_Lives.at(id).created)
                    life = id;
            write(arg, *a.ptr, life);
        }
        if (decoded && status == scm::eOpcodeStatus::VM && Returning(d.operation) &&
            int(t.m_Stack.size()) < m_nDepth)
            for (auto& [p, out] : m_Returns)
            {
                write(out, *p, 0);
                e.args.push_back(std::move(out));
            }
        m_Returns.clear();
        if (decoded && int(t.m_Stack.size()) < m_nDepth)
        {
            const auto active = Frame(t);
            auto it = m_Writers.lower_bound({t.m_nDebugId, active + 1, -1});
            while (it != m_Writers.end() && it->first.thread == t.m_nDebugId)
                it = m_Writers.erase(it);
        }
        if (status == scm::eOpcodeStatus::VM && (d.operation == Call || d.operation == CallNot))
        {
            for (int i = 0; i < d.in; ++i)
                m_Writers[{t.m_nDebugId, Frame(t), t.m_nBase + i}] = {e.site, e.args[1 + i].entity};
        }
        if (status == scm::eOpcodeStatus::VM &&
            (d.operation == StartMissionThread || d.operation == StartScript) && !vm.m_Active.empty())
        {
            auto& child = *vm.m_Active.back();
            if (!child.m_nDebugId)
                child.m_nDebugId = ++m_nNextThread;
            for (size_t i = 1; i < e.args.size(); ++i)
                m_Writers[{child.m_nDebugId, 0, int(i - 1)}] = {e.site, e.args[i].entity};
        }
        if (status == scm::eOpcodeStatus::VM && d.operation == LaunchMission)
        {
            const auto table = vm.m_Image.m_nMissionTable;
            const int first = 2 + vm.m_Image.Read<uint16_t>(table + 8);
            const int end = first + vm.m_Image.Read<uint16_t>(table + 10);
            for (int i = first; i < end; ++i)
                m_Writers[{0, 0, i}] = {e.site, 0};
        }
        if (m_bRecording)
            Write(e);
        if (!m_nThread)
            m_nThread = t.m_nDebugId;
        m_History.push_back(std::move(e));
        m_Pending.reset();
        if (m_History.size() > 8192)
            m_History.pop_front();
        if (status >= scm::eOpcodeStatus::Missing)
        {
            if (status >= scm::eOpcodeStatus::Unknown || t.m_bSuspended)
                m_nThread = t.m_nDebugId;
            if (status >= scm::eOpcodeStatus::Unknown)
                return;
        }
        if (t.m_bFinished)
        {
            auto it = m_Writers.lower_bound({t.m_nDebugId, 0, -1});
            while (it != m_Writers.end() && it->first.thread == t.m_nDebugId)
                it = m_Writers.erase(it);
        }
        const bool ended = t.m_bFinished || t.m_bSuspended;
        if ((m_Run == eRun::Step && (m_History.back().wait || ended || d.operation == LaunchMission)) ||
            ((m_Run == eRun::Over || m_Run == eRun::Out) && t.m_nDebugId == m_nStepThread && ended))
            Hold(ended ? "Thread ended" : "Yield", t.m_nDebugId);
    }

    void CScriptDebugger::EndFrame()
    {
        InspectEntities();
        if (!Thread(m_nThread) && !m_Selected && !m_pScripts->m_VM.m_Active.empty())
        {
            m_bPinned = false;
            m_nThread = m_pScripts->m_VM.m_Active.front()->m_nDebugId;
        }
        if (!m_bPinned && !m_Selected)
        {
            for (const auto& t : m_pScripts->m_VM.m_Active)
                if (t->m_nMissionId >= 0 && t->m_nDebugId)
                {
                    m_nThread = t->m_nDebugId;
                    break;
                }
        }
        if (m_Run == eRun::Frame && m_nFrame >= m_nFrameGoal)
            Hold("Frame", m_nThread);
        else if (m_Run == eRun::Pause)
            Hold("Paused", m_nThread);
        else if ((m_Run == eRun::Over || m_Run == eRun::Out) && !Thread(m_nStepThread))
            Hold("Thread ended", m_nThread);
    }

    void CScriptDebugger::Track(int kind, int handle, uint64_t owner, bool registered)
    {
        if (handle < 0)
            return;
        const auto key = std::pair{kind, handle};
        const auto site = m_bExecuting && m_Pending ? m_Pending->site : tSite{};
        const auto op = m_bExecuting && m_Pending ? m_pScripts->m_VM.m_Image.Lookup(site.op).operation
                                                  : scm::eOperation::Unknown;
        using enum scm::eOperation;
        const bool created =
            registered && ((kind == 0 && (op == CreateChar || op == CreateCharAsPassenger ||
                                          op == CreateCharInsideCar || op == CreateRandomChar ||
                                          op == CreateRandomCharAsDriver || op == CreateRandomCharAsPassenger)) ||
                           (kind == 1 && op == CreateCar) ||
                           (kind == 2 && (op == CreateObject || op == CreateObjectNoOffset ||
                                          op == VcsCreateObject || op == VcsCreateObjectNoOffset)));
        auto& id = m_Handles[key];
        if (!id || created)
        {
            if (id)
                m_Lives.at(id).state = "Handle reused";
            id = ++m_nNextLife;
            auto& life = m_Lives[id];
            life.kind = kind == 0 ? "Ped" : kind == 1 ? "Vehicle" : "Object";
            life.handle = handle;
            life.first = site;
            life.created = created;
        }
        auto& life = m_Lives.at(id);
        life.last = site;
        life.state =
            registered ? (owner ? "Owned by #" + std::to_string(owner) : "Ownership released") : "Unregistered";
        if (life.changes.empty() || life.changes.back().second != life.state)
            life.changes.emplace_back(site, life.state);
        if (site.id)
            m_Pending->entities.push_back(id);
    }

    void CScriptDebugger::InspectEntities()
    {
        // Look up known native references only. Never issue extra script commands while observing.
        static constexpr uintptr_t pools[] = {sa::addr::GetPed, sa::addr::GetVehicle, sa::addr::GetObjectFromPool};
        for (auto it = m_Handles.begin(); it != m_Handles.end();)
        {
            auto& life = m_Lives.at(it->second);
            if (reinterpret_cast<void*(__cdecl*)(int)>(pools[it->first.first])(life.handle))
            {
                ++it;
                continue;
            }
            life.state = "Handle no longer valid";
            tSite sample;
            sample.time = m_pScripts->m_VM.m_nClock;
            life.changes.emplace_back(sample, life.state);
            it = m_Handles.erase(it);
        }
    }

    void CScriptDebugger::Created(int handle)
    {
        if (!m_History.empty())
            m_Created[m_nSequence] = {m_History.back().site, handle};
    }

    void CScriptDebugger::Select(const tEvent& event)
    {
        m_nSelectedLife = 0;
        m_bShowPending = false;
        m_Selected = event;
        m_nThread = event.site.thread;
        m_bFollow = false;
        if (!m_bRecording)
            m_Notice.clear();
    }

    void CScriptDebugger::Select(uint64_t id)
    {
        m_nSelectedLife = 0;
        m_bShowPending = false;
        m_Selected.reset();
        for (auto i = m_History.rbegin(); i != m_History.rend(); ++i)
            if (i->site.id == id)
            {
                Select(*i);
                return;
            }
        for (auto& [key, life] : m_Lives)
            if (life.first.id == id && id)
            {
                m_nSelectedLife = key;
                return;
            }
        m_Notice = "Event details expired";
        if (auto i = m_Created.find(id); i != m_Created.end())
        {
            const auto& [site, handle] = i->second;
            char text[240];
            snprintf(text, sizeof(text), " | %s @%06X  handle=%d  thread #%llu", Name(site.op), site.pc, handle,
                     site.thread);
            m_Notice += text;
        }
    }

    void CScriptDebugger::Record(bool on)
    {
        if (!on)
        {
            if (m_File.is_open())
                m_File.close();
            m_bRecording = false;
            if (!m_File)
                m_Notice = "Trace write failed. Recording incomplete.";
            return;
        }
        if (m_bRecording)
            return;
        const auto path =
            m_Directory / (std::string(m_Title) + "-trace-" + std::to_string(GetCurrentProcessId()) + "-" +
                           std::to_string(std::chrono::system_clock::now().time_since_epoch().count()) + ".tsv");
        m_File.clear();
        m_TracePath = path.string();
        m_File.open(path);
        m_File << "# " << m_Title << " SCM " << m_pScripts->m_VM.m_Image.m_Checksum << " build " << __DATE__ << " "
               << __TIME__ << "\n";
        m_File << "event\tclock_ms\tthread\tname\tmission\tpc_hex\top_hex\tcommand\tstatus\tseverity\tnext_"
                  "hex\traw\tcondition\targs\tsa\tentities\n";
        m_bRecording = bool(m_File);
        m_Notice = m_bRecording ? path.filename().string() : "Cannot start trace";
        if (!m_bRecording)
            m_File.close();
    }

    void CScriptDebugger::Write(const tEvent& e)
    {
        auto& s = m_File;
        const auto& x = e.site;
        s << x.id << '\t' << x.time << '\t' << x.thread << '\t' << e.name << '\t' << e.mission << '\t' << std::hex
          << x.pc << '\t' << (x.op | (e.neg ? 0x8000 : 0)) << '\t' << Name(x.op) << '\t'
          << CDebugMenu::tag[int(e.status)] << '\t' << scm::CScriptOpcodePolicy::Name(e.severity) << '\t' << e.next
          << std::dec << '\t' << e.raw << '\t' << e.condition << '\t';
        for (auto& a : e.args)
        {
            if (a.slot.index >= 0)
                s << (a.slot.thread ? '@' : '$') << a.slot.index << '=';
            s << a.type << ':' << a.before.bits;
            if (!a.before.str.empty())
                s << std::quoted(a.before.str);
            if (a.written)
                s << "->" << a.after.bits << std::quoted(a.after.str);
            s << ' ';
        }
        s << '\t';
        for (auto& call : e.sa)
            s << call << "; ";
        s << '\t';
        for (auto id : e.entities)
        {
            auto& life = m_Lives.at(id);
            s << life.kind << '#' << life.handle << '/' << id << ' ' << life.state << "; ";
        }
        s << '\n';
        if (e.status >= scm::eOpcodeStatus::Missing || x.id % 512 == 0)
            s.flush();
        if (!s)
            Record(false);
    }
} // namespace stories::debug
