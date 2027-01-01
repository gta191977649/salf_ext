#include "Debug/ScriptDebugger.h"
#include "Debug/DebugMenu.h"

namespace stories::debug
{
    namespace
    {
        constexpr ImVec4 blue{.48f, .79f, 1.f, 1.f}, amber{1.f, .78f, .32f, 1.f}, red{1.f, .43f, .36f, 1.f};
        using Slot = CScriptDebugger::tSlot;
        using Event = CScriptDebugger::tEvent;
        std::string Label(const Slot& key)
        {
            return key.thread ? std::to_string(key.index) + "@" : "$" + std::to_string(key.index);
        }
        std::string Value(const scm::SCRIPT_VAR& v, int type)
        {
            if (!v.str.empty())
                return '"' + v.str + '"';
            char buf[80];
            if (type == 9 || (type >= 2 && type <= 5))
                snprintf(buf, sizeof(buf), "%.7g", v.AsFloat());
            else if (type > 9 && v.bits && std::isnormal(v.AsFloat()) && std::abs(v.AsFloat()) >= .00001f &&
                     std::abs(v.AsFloat()) < 1.e7f)
                snprintf(buf, sizeof(buf), "%d / %.7gf", v.AsInt(), v.AsFloat());
            else
                snprintf(buf, sizeof(buf), "%d", v.AsInt());
            return buf;
        }
        const char* Bool(bool v)
        {
            return v ? "TRUE" : "FALSE";
        }
        std::string Result(const Event& e)
        {
            if (e.status >= scm::eOpcodeStatus::Missing)
                return CDebugMenu::tag[int(e.status)];
            if (e.branch)
            {
                char buf[64];
                snprintf(buf, sizeof(buf), "%s %06X", e.taken ? "Jump" : "Next", e.next);
                return buf;
            }
            if (e.raw >= 0)
                return Bool(e.condition);
            if (e.wait && !e.args.empty())
                return std::to_string(e.args.front().before.AsInt()) + " ms";
            for (auto& a : e.args)
                if (a.written)
                    return Label(a.slot) + " = " + Value(a.after, a.type);
            return CDebugMenu::tag[int(e.status)];
        }
        // Collapse only complete, contiguous passes with identical control flow and results.
        // Keep every source event in the ring, including changes to the final iteration.
        size_t Fold(std::vector<const Event*>& rows)
        {
            const size_t n = rows.size();
            if (n < 2)
                return 1;
            for (size_t len = 1; len <= std::min<size_t>(64, n / 2); ++len)
            {
                if (rows[n - 1]->site.pc != rows[n - 1 - len]->site.pc)
                    continue;
                size_t count = 1;
                while (count + 1 <= n / len)
                {
                    bool match = true;
                    for (size_t i = 0; i < len; ++i)
                    {
                        const auto& a = *rows[n - 1 - i];
                        const auto& b = *rows[n - 1 - i - count * len];
                        if (a.site.pc != b.site.pc || a.next != b.next || a.status != b.status ||
                            a.status >= scm::eOpcodeStatus::Missing || a.raw != b.raw ||
                            a.condition != b.condition)
                        {
                            match = false;
                            break;
                        }
                    }
                    if (!match)
                        break;
                    ++count;
                }
                if (count > 1)
                {
                    rows.erase(rows.end() - count * len, rows.end() - len);
                    return count;
                }
            }
            return 1;
        }
    } // namespace

    void CScriptDebugger::Controls()
    {
        auto* thread = Thread(m_nThread);
        char label[150];
        snprintf(label, sizeof(label), "%s  #%llu  %s", m_Title, m_nThread,
                 thread ? thread->m_Name.c_str() : "History");
        ImGui::SetNextItemWidth(ImGui::GetFontSize() * 13);
        if (ImGui::BeginCombo("##thread", label))
        {
            for (const auto& p : m_pScripts->m_VM.m_Active)
            {
                if (!p->m_nDebugId)
                    continue;
                snprintf(label, sizeof(label), "#%llu  %s   @%06X   %s", p->m_nDebugId, p->m_Name.c_str(),
                         p->m_nCurrentIP,
                         p->m_bSuspended                          ? "Suspended"
                         : p->m_nWake > m_pScripts->m_VM.m_nClock ? "Waiting"
                         : p->m_bMissionScoped                    ? "Mission"
                                                                  : "");
                if (ImGui::Selectable(label, m_nThread == p->m_nDebugId))
                {
                    m_bPinned = true;
                    m_nThread = p->m_nDebugId;
                    m_Selected.reset();
                    m_bShowPending = false;
                    m_nSelectedLife = 0;
                    m_bFollow = true;
                }
            }
            if (thread)
            {
                ImGui::Separator();
                ImGui::TextDisabled("Call stack / #%llu", thread->m_nDebugId);
                ImGui::Text("%06X   current   base %d", thread->m_nCurrentIP, thread->m_nBase);
                for (auto it = thread->m_Stack.rbegin(); it != thread->m_Stack.rend(); ++it)
                    ImGui::Text("%06X   %s return   base %d", it->ret, it->call ? "CALL" : "GOSUB", it->base);
            }
            ImGui::EndCombo();
        }
        const bool held = m_Run == eRun::Held;
        const bool halted = !m_pScripts->m_Failure.empty() || m_pScripts->m_bEnded;
        if (ImGui::GetContentRegionAvail().x > ImGui::GetFontSize() * 38)
            ImGui::SameLine();
        ImGui::TextColored(held ? amber : blue, "%s",
                           halted                ? "Stopped"
                           : held                ? m_Reason.c_str()
                           : m_Run == eRun::Live ? "Live"
                                                 : "Running...");
        ImGui::SameLine();
        ImGui::BeginDisabled(halted);
        if (ImGui::Button(held ? "Continue  F5" : "Pause"))
            Resume(held ? eRun::Live : eRun::Pause);
        ImGui::SameLine();
        ImGui::BeginDisabled(!held);
        if (ImGui::Button("Step  F9"))
            Resume(eRun::Step);
        ImGui::EndDisabled();
        ImGui::EndDisabled();
        ImGui::SameLine();
        if (ImGui::Button("More"))
            ImGui::OpenPopup("Tools");
        if (ImGui::BeginPopup("Tools"))
        {
            if (ImGui::MenuItem("Step over", nullptr, false, held))
                Resume(eRun::Over);
            if (ImGui::MenuItem("Step out", nullptr, false,
                                held && m_Pending && Thread(m_Pending->site.thread) &&
                                    !Thread(m_Pending->site.thread)->m_Stack.empty()))
                Resume(eRun::Out);
            if (ImGui::MenuItem("Advance one game frame", nullptr, false, held))
                Resume(eRun::Frame);
            ImGui::Separator();
            ImGui::MenuItem("Fold repeated paths", nullptr, &m_bFold);
            if (ImGui::MenuItem(m_bRecording ? "Stop recording" : "Record all threads"))
                Record(!m_bRecording);
            if (ImGui::BeginMenu("Breakpoints"))
            {
                ImGui::SetNextItemWidth(120);
                ImGui::InputText("Hex IP", m_Address, sizeof(m_Address), ImGuiInputTextFlags_CharsHexadecimal);
                if (ImGui::Button("Add"))
                {
                    u32 pc = 0;
                    const char* end = m_Address + strlen(m_Address);
                    const auto result = std::from_chars(m_Address, end, pc, 16);
                    auto& image = m_pScripts->m_VM.m_Image;
                    if (result.ec == std::errc{} && result.ptr == end &&
                        pc < (image.m_Offsets.empty() ? image.m_nMainSize : image.m_Offsets.back()))
                    {
                        m_Breakpoints.insert(pc);
                        m_Address[0] = 0;
                    }
                    else
                        m_Notice = "Enter a hex IP inside the SCM image";
                }
                for (auto i = m_Breakpoints.begin(); i != m_Breakpoints.end();)
                {
                    snprintf(label, sizeof(label), "Remove %06X", *i);
                    if (ImGui::MenuItem(label))
                        i = m_Breakpoints.erase(i);
                    else
                        ++i;
                }
                if (ImGui::MenuItem("Clear all"))
                    m_Breakpoints.clear();
                ImGui::EndMenu();
            }
            if (ImGui::BeginMenu("Elements"))
            {
                if (m_Lives.empty())
                    ImGui::TextDisabled("No observed entities");
                for (auto it = m_Lives.rbegin(); it != m_Lives.rend(); ++it)
                {
                    const auto& l = it->second;
                    snprintf(label, sizeof(label), "%s #%d   %s   ##%llu", l.kind.c_str(), l.handle,
                             l.state.c_str(), it->first);
                    if (ImGui::MenuItem(label))
                        m_nSelectedLife = it->first;
                }
                ImGui::EndMenu();
            }
            if (ImGui::MenuItem("Clear watches", nullptr, false, !m_Watches.empty()))
                m_Watches.clear();
            ImGui::EndPopup();
        }
        if (held && m_Pending && m_Pending->site.thread != m_nThread)
        {
            char where[112];
            snprintf(where, sizeof(where), "Return to stop  #%llu  %06X", m_Pending->site.thread,
                     m_Pending->site.pc);
            if (ImGui::SmallButton(where))
            {
                m_nThread = m_Pending->site.thread;
                m_Selected.reset();
                m_nSelectedLife = 0;
                m_bFollow = true;
            }
        }
        if (m_bRecording || !m_Notice.empty())
        {
            ImGui::TextColored(amber, "%s%s", m_bRecording ? "REC  " : "", m_Notice.c_str());
            if (!m_bRecording)
            {
                ImGui::SameLine();
                if (ImGui::SmallButton("Dismiss"))
                    m_Notice.clear();
            }
        }
    }

    void CScriptDebugger::Life(uint64_t id)
    {
        const auto& life = m_Lives.at(id);
        if (ImGui::SmallButton("Back"))
            m_nSelectedLife = 0;
        ImGui::SameLine();
        ImGui::TextColored(blue, "%s #%d   /   lifetime %llu   /   %s", life.kind.c_str(), life.handle, id,
                           life.state.c_str());
        for (auto& [site, state] : life.changes)
        {
            ImGui::PushID(&site);
            if (site.id)
            {
                char buf[160];
                snprintf(buf, sizeof(buf), "%llu ms   #%llu  %06X  %s", site.time, site.thread, site.pc,
                         Name(site.op));
                if (ImGui::SmallButton(buf))
                    Select(site.id);
                ImGui::SameLine();
                if (m_History.empty() || site.id < m_History.front().site.id)
                {
                    ImGui::TextDisabled("Snapshot expired");
                    ImGui::SameLine();
                }
            }
            else
                ImGui::TextDisabled("World observation at %llu ms", site.time);
            ImGui::TextUnformatted(state.c_str());
            ImGui::PopID();
        }
        ImGui::Separator();
        ImGui::TextDisabled("Recent references");
        int shown = 0;
        for (auto it = m_History.rbegin(); it != m_History.rend() && shown < 32; ++it)
        {
            if (!std::any_of(it->args.begin(), it->args.end(), [id](auto& a) { return a.entity == id; }))
                continue;
            char buf[180];
            snprintf(buf, sizeof(buf), "%llu ms    %06X  %s   #%llu", it->site.time, it->site.pc,
                     Name(it->site.op), it->site.id);
            if (ImGui::Selectable(buf))
                Select(it->site.id);
            ++shown;
        }
    }

    void CScriptDebugger::Details(const tEvent& e)
    {
        const bool next = m_bShowPending;
        if (ImGui::SmallButton("Close"))
        {
            m_Selected.reset();
            m_bShowPending = false;
            m_bFollow = true;
            return;
        }
        ImGui::SameLine();
        ImGui::TextColored(blue, "%s %04X  %s%s  /  %s  /  %llu ms  #%llu", m_Title, e.site.op,
                           e.neg ? "NOT " : "", Name(e.site.op), next ? "Next" : CDebugMenu::tag[int(e.status)],
                           e.site.time, e.site.id);
        ImGui::TextDisabled("%s   Thread #%llu   Mission %d    IP %06X", e.name.c_str(), e.site.thread, e.mission,
                            e.site.pc);
        if (!next && e.raw >= 0)
            ImGui::Text("Raw %s   NOT %s   %s   Final %s", Bool(e.raw), e.neg ? "on" : "off",
                        e.logic >= 21 ? "OR"
                        : e.logic     ? "AND"
                                      : "Single",
                        Bool(e.condition));
        if (e.branch)
            ImGui::Text("Target %06X   %s", e.target, next ? "Not executed" : Result(e).c_str());
        for (size_t i = 0; i < e.args.size(); ++i)
        {
            const auto& a = e.args[i];
            ImGui::PushID(int(i));
            if (a.slot.index >= 0)
            {
                const bool watching = m_Watches.contains(a.slot);
                if (ImGui::SmallButton((Label(a.slot) + (watching ? "  unwatch" : "  watch")).c_str()))
                {
                    if (watching)
                        m_Watches.erase(a.slot);
                    else
                        m_Watches.insert(a.slot);
                }
            }
            else
                ImGui::TextDisabled("arg %u", unsigned(i));
            ImGui::SameLine();
            ImGui::Text("%s", Value(a.before, a.type).c_str());
            if (a.written)
            {
                ImGui::SameLine();
                ImGui::TextColored(blue, "-> %s", Value(a.after, a.type).c_str());
            }
            if (a.entity)
            {
                auto& life = m_Lives.at(a.entity);
                ImGui::SameLine();
                if (ImGui::SmallButton((life.kind + " #" + std::to_string(life.handle)).c_str()))
                    m_nSelectedLife = a.entity;
            }
            if (a.origin.id)
            {
                char text[128];
                snprintf(text, sizeof(text), "Previous write  %06X  %s", a.origin.pc, Name(a.origin.op));
                ImGui::SameLine();
                if (ImGui::SmallButton(text))
                {
                    auto id = a.origin.id;
                    ImGui::PopID();
                    Select(id);
                    return;
                }
            }
            ImGui::PopID();
        }
        for (auto& call : e.sa)
            ImGui::TextWrapped("SA %s", call.c_str());
        if (!next && e.sa.empty())
            ImGui::TextDisabled("No SA script command observed");
    }

    void CScriptDebugger::Draw()
    {
        ++m_nDraws;
        if (!m_pScripts)
        {
            ImGui::TextDisabled("Waiting for a script session");
            return;
        }
        Controls();
        auto& vm = m_pScripts->m_VM;
        const auto* t = Thread(m_nThread);
        std::vector<const tEvent*> rows;
        for (auto i = m_History.rbegin(); i != m_History.rend() && rows.size() < 512; ++i)
            if (i->site.thread == m_nThread)
                rows.push_back(&*i);
        std::reverse(rows.begin(), rows.end());
        const auto repeats = m_bFold ? Fold(rows) : 1;
        const bool pending = m_Pending && m_Pending->site.thread == m_nThread;
        if (t && t->m_nWake > vm.m_nClock)
            ImGui::TextColored(amber, "WAIT   %llu ms remaining", t->m_nWake - vm.m_nClock);
        else if (t && t->m_bSuspended)
            ImGui::TextColored(red, "Thread suspended at %06X", t->m_nCurrentIP);
        else
        {
            const auto last = std::find_if(rows.rbegin(), rows.rend(), [](auto* e)
                                           { return e->raw >= 0 || e->status >= scm::eOpcodeStatus::Missing; });
            if (last != rows.rend())
            {
                const auto& e = **last;
                ImGui::Text("Last check   %s%s  %s", e.neg ? "NOT " : "", Name(e.site.op), Result(e).c_str());
                for (auto& a : e.args)
                    if (a.entity)
                    {
                        auto& life = m_Lives.at(a.entity);
                        ImGui::SameLine();
                        if (ImGui::SmallButton((life.kind + " #" + std::to_string(life.handle)).c_str()))
                            m_nSelectedLife = a.entity;
                        break;
                    }
            }
            else
                ImGui::TextDisabled("Recent execution");
        }
        if (repeats > 1)
        {
            ImGui::SameLine();
            ImGui::TextColored(amber, "  Path x%u in view", unsigned(repeats));
        }
        if (!m_bFollow)
        {
            ImGui::SameLine();
            if (ImGui::SmallButton("Follow"))
            {
                m_bFollow = true;
                m_bShowPending = false;
                m_Selected.reset();
                m_nSelectedLife = 0;
            }
        }
        for (auto& w : m_Watches)
        {
            auto* owner = Thread(w.thread);
            const auto* v = !w.thread                                               ? &vm.m_aScriptSpace[w.index]
                            : owner && (w.index >= 104 || Frame(*owner) == w.frame) ? &owner->m_aLocalVars[w.index]
                                                                                    : nullptr;
            ImGui::PushID(&w);
            ImGui::TextColored(blue, "Watch  %s  %s", Label(w).c_str(),
                               v ? Value(*v, 11).c_str() : "out of scope");
            if (w.thread)
            {
                ImGui::SameLine();
                ImGui::TextDisabled("thread #%llu", w.thread);
            }
            auto i = m_Writers.find(w);
            if (i != m_Writers.end())
            {
                ImGui::SameLine();
                auto& s = i->second.site;
                if (ImGui::SmallButton(Name(s.op)))
                    Select(s.id);
                ImGui::SameLine();
                ImGui::TextDisabled("@%06X", s.pc);
            }
            ImGui::PopID();
        }
        if (pending)
            rows.push_back(&*m_Pending);
        const bool detail = m_Selected || m_nSelectedLife || (pending && m_bShowPending);
        const float fs = ImGui::GetFontSize();
        const float height = std::max(4 * fs, ImGui::GetContentRegionAvail().y * (detail ? .51f : 1.f));
        if (ImGui::BeginTable("Execution", 4,
                              ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY | ImGuiTableFlags_Resizable,
                              {0, height}))
        {
            ImGui::TableSetupScrollFreeze(0, 1);
            ImGui::TableSetupColumn("IP / Break", ImGuiTableColumnFlags_WidthFixed, fs * 5.8f);
            ImGui::TableSetupColumn("Code", ImGuiTableColumnFlags_WidthFixed, fs * 3.4f);
            ImGui::TableSetupColumn("Instruction", ImGuiTableColumnFlags_WidthStretch, 1.85f);
            ImGui::TableSetupColumn("Result", ImGuiTableColumnFlags_WidthStretch, 1);
            ImGui::TableHeadersRow();
            if (rows.empty())
            {
                ImGui::TableNextRow();
                ImGui::TableSetColumnIndex(2);
                ImGui::TextDisabled("No samples for this thread yet");
            }
            ImGuiListClipper clip;
            clip.Begin(int(rows.size()));
            if (m_bFollow && rows.size())
                clip.IncludeItemByIndex(int(rows.size()) - 1);
            while (clip.Step())
                for (int i = clip.DisplayStart; i < clip.DisplayEnd; ++i)
                {
                    const auto& e = *rows[i];
                    bool next = pending && i == int(rows.size()) - 1;
                    auto pc = e.site.pc;
                    ImGui::PushID(i);
                    ImGui::TableNextRow();
                    ImGui::TableSetColumnIndex(0);
                    bool bp = m_Breakpoints.contains(pc);
                    char buf[128];
                    snprintf(buf, sizeof(buf), "%s%06X", next ? "> " : bp ? "* " : "  ", pc);
                    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0, 0, 0, 0));
                    if (next)
                        ImGui::TableSetBgColor(ImGuiTableBgTarget_RowBg0, IM_COL32(34, 70, 104, 255));
                    if (bp)
                        ImGui::PushStyleColor(ImGuiCol_Text, red);
                    if (ImGui::SmallButton(buf))
                    {
                        if (bp)
                            m_Breakpoints.erase(pc);
                        else
                            m_Breakpoints.insert(pc);
                    }
                    ImGui::PopStyleColor(bp ? 2 : 1);
                    if (ImGui::IsItemHovered())
                        ImGui::SetTooltip("Toggle breakpoint at %06X", pc);
                    ImGui::TableSetColumnIndex(1);
                    ImGui::TextColored(ImVec4(.72f, .77f, .82f, 1.f), "%04X", e.site.op);
                    ImGui::TableSetColumnIndex(2);
                    snprintf(buf, sizeof(buf), "%s%s", e.neg ? "NOT " : "", Name(e.site.op));
                    const float columnWidth = ImGui::GetContentRegionAvail().x;
                    if (ImGui::Selectable(buf, next || (m_Selected && m_Selected->site.id == e.site.id)))
                    {
                        m_nSelectedLife = 0;
                        m_bShowPending = next;
                        m_Selected.reset();
                        if (!next)
                            m_Selected = e;
                        m_bFollow = false;
                    }
                    if (ImGui::IsItemHovered() && ImGui::CalcTextSize(buf).x > columnWidth)
                        ImGui::SetTooltip("%s", buf);
                    ImGui::TableSetColumnIndex(3);
                    if (next)
                        ImGui::TextColored(amber, "Next");
                    else if (e.status >= scm::eOpcodeStatus::Missing)
                        ImGui::TextColored(red, "%s", Result(e).c_str());
                    else
                        ImGui::TextUnformatted(Result(e).c_str());
                    if (m_bFollow && i + 1 == int(rows.size()))
                        ImGui::SetScrollHereY(1.f);
                    ImGui::PopID();
                }
            if (ImGui::IsWindowHovered() && ImGui::GetIO().MouseWheel > 0)
                m_bFollow = false;
            ImGui::EndTable();
        }
        if (detail)
        {
            ImGui::BeginChild("Inspector", {0, 0});
            if (m_nSelectedLife)
                Life(m_nSelectedLife);
            else if (m_bShowPending && pending)
                Details(*m_Pending);
            else if (m_Selected)
                Details(*m_Selected);
            ImGui::EndChild();
        }
    }
} // namespace stories::debug
