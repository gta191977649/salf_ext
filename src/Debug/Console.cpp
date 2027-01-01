#include "Debug/Console.h"
#include "Renderer/TimeCycle.h"
#include <misc/cpp/imgui_stdlib.h>
#include <algorithm>
#include <set>
#include <tuple>

namespace stories::debug
{
    void tOptionalWord::Parse(csys::String& input, size_t& start)
    {
        const auto [first, end] = input.NextPoi(start);
        m_Arg.m_Value.m_String = first == input.End() ? "" : input.m_String.substr(first, end - first);
    }

    int CDebugConsole::Number(std::string_view text, int max)
    {
        if (text.empty())
            return -1;
        int value = -1;
        const auto end = text.data() + text.size();
        const auto result = std::from_chars(text.data(), end, value);
        return result.ec == std::errc{} && result.ptr == end && value >= 0 && value <= max && text.front() != '-'
                   ? value
                   : -1;
    }

    int CDebugConsole::WeatherId(std::string_view text, bool vcs)
    {
        const int count = vcs ? int(std::size(CTimeCycle::names)) : 5;
        const auto key = VehicleKey(text);
        for (int i = 0; i < count; ++i)
            if (key == VehicleKey(CTimeCycle::names[i]))
                return i;
        return Number(text, count - 1);
    }

    std::string CDebugConsole::VehicleKey(std::string_view name)
    {
        std::string key;
        for (char c : name)
            if (c != ' ' && c != '-' && c != '_')
                key += c >= 'A' && c <= 'Z' ? char(c + 'a' - 'A') : c;
        return key;
    }

    // One insertion, deletion, substitution or adjacent transposition.
    static bool IsNearSpelling(std::string_view query, std::string_view name)
    {
        if (query.size() < 4)
            return false;
        if (query.size() > name.size())
            std::swap(query, name);
        if (name.size() > query.size() + 1)
            return false;
        size_t i = 0;
        while (i < query.size() && query[i] == name[i])
            ++i;
        if (query.size() != name.size())
            return query.substr(i) == name.substr(i + 1);
        return i == query.size() || query.substr(i + 1) == name.substr(i + 1) ||
               (i + 1 < query.size() && query[i] == name[i + 1] && query[i + 1] == name[i] &&
                query.substr(i + 2) == name.substr(i + 2));
    }

    std::vector<std::string> CDebugConsole::FindVehicles(std::string_view query) const
    {
        const auto key = VehicleKey(query);
        if (key.empty() && query.find_first_not_of(' ') != query.npos)
            return {};
        enum class eMatch { Exact, Prefix, Substring, Spelling, Abbreviation };
        std::vector<std::tuple<eMatch, size_t, std::string, int>> ranked;
        for (const auto& [name, id] : m_Vehicles)
        {
            const auto pos = name.find(key);
            if (pos != name.npos)
            {
                const auto kind = name == key ? eMatch::Exact : pos == 0 ? eMatch::Prefix : eMatch::Substring;
                ranked.emplace_back(kind, pos, name, id);
            }
            else if (IsNearSpelling(key, name))
                ranked.emplace_back(eMatch::Spelling, 0, name, id);
            else if (key.size() >= 3 && key.size() < name.size())
            {
                size_t matched = 0;
                for (char ch : name)
                    if (ch == key[matched] && ++matched == key.size())
                        break;
                if (matched == key.size())
                    ranked.emplace_back(eMatch::Abbreviation, name.size() - key.size(), name, id);
            }
        }
        std::sort(ranked.begin(), ranked.end());
        std::set<int> seen;
        std::vector<std::string> names;
        for (const auto& [kind, order, name, id] : ranked)
        {
            // Use approximate matches only when no literal fragment matched.
            if (kind >= eMatch::Spelling && std::get<0>(ranked.front()) < eMatch::Spelling)
                break;
            if (seen.insert(id).second)
                names.push_back(name);
        }
        return names;
    }

    void CDebugConsole::Complete(ImGuiInputTextCallbackData& data)
    {
        const std::string line(data.Buf, data.BufTextLen);
        const auto cursor = size_t(data.CursorPos);
        const auto first = std::min(cursor, line.find_first_not_of(' '));
        const auto split = line.find(' ', first);
        // Cycling must replace the entire previous completion, including any
        // argument separator the editor inserted (for example "car " vs "cars").
        const bool cycling = !m_Matches.empty() && line == m_CompletedLine && data.CursorPos == m_nCompletedCursor;
        const auto start = cycling ? m_nMatchStart
                           : cursor <= split ? first
                                             : std::min(cursor, line.find_first_not_of(' ', split));
        const bool command = start == first;
        const auto end = cycling ? cursor : std::min(line.size(), line.find(' ', start));
        if (cursor > end)
            return;
        if (cycling)
            m_nMatch = (m_nMatch + 1) % m_Matches.size();
        else
        {
            m_nMatchStart = start;
            m_Matches.clear();
            m_nMatch = 0;
            const auto verb = line.substr(first, split - first);
            const auto word = line.substr(start, cursor - start);
            if (command || verb == "help")
            {
                for (const auto& [name, handler] : System().Commands())
                    if (name.find(' ') == std::string::npos && name.starts_with(word))
                        m_Matches.push_back(name);
                std::sort(m_Matches.begin(), m_Matches.end());
            }
            else if (verb == "kill")
            {
                if (std::string_view("enemy").starts_with(word))
                    m_Matches.emplace_back("enemy");
            }
            else if (verb == "car" || verb == "vn")
                m_Matches = FindVehicles(word);
            else if (verb == "wea")
            {
                for (size_t i = 0; i < (m_bVcs ? std::size(CTimeCycle::names) : 5); ++i)
                {
                    auto name = VehicleKey(CTimeCycle::names[i]);
                    if (name.starts_with(VehicleKey(word)))
                        m_Matches.push_back(name);
                }
            }
            else if (verb == "god" || verb == "godemode" || verb == "godmode" || verb == "fps" || verb == "feed" ||
                     verb == "strict")
            {
                for (std::string_view mode : {"on", "off"})
                    if (mode.starts_with(word))
                        m_Matches.emplace_back(mode);
            }
            else
            {
                InputCallback(&data);
                return;
            }
        }
        if (m_Matches.empty())
            return;
        std::string choice = m_Matches[m_nMatch];
        if (command && end == line.size() && System().Commands().at(choice)->ArgumentCount())
            choice += ' ';
        data.DeleteChars(int(start), int(end - start));
        data.InsertChars(int(start), choice.c_str());
        m_CompletedLine.assign(data.Buf, data.BufTextLen);
        m_nCompletedCursor = data.CursorPos;
        if (m_Matches.size() == 1)
            m_Matches.clear();
    }

    int CDebugConsole::EditCallback(ImGuiInputTextCallbackData* data)
    {
        auto& self = *static_cast<CDebugConsole*>(data->UserData);
        if (data->EventFlag == ImGuiInputTextFlags_CallbackCompletion)
        {
            if (ImGui::IsKeyPressed(ImGuiKey_Tab, false))
                self.Complete(*data);
            return 0;
        }
        if (data->EventFlag != ImGuiInputTextFlags_CallbackHistory)
            return InputCallback(data);

        // ImGui repeats arrows while held. History is one step per physical press.
        if (!ImGui::IsKeyPressed(data->EventKey, false))
            return 0;
        auto& cursor = self.m_bEditingQuick ? self.m_QuickHistory : self.m_FullHistory;
        auto& history = self.System().History();
        const size_t size = history.Size();
        if (!size)
            return 0;
        if (data->EventKey == ImGuiKey_UpArrow)
        {
            if (cursor.distance >= size)
                return 0;
            if (!cursor.distance)
                cursor.draft.assign(data->Buf, data->BufTextLen);
            ++cursor.distance;
        }
        else if (cursor.distance)
            --cursor.distance;
        else
            return 0;

        // GetNewIndex already points at the last submitted command. The history
        // storage is circular and index zero is a valid command, never a sentinel.
        const auto& text = cursor.distance ? history[(history.GetNewIndex() + size + 1 - cursor.distance) % size]
                                           : cursor.draft;
        data->DeleteChars(0, data->BufTextLen);
        data->InsertChars(0, text.c_str());
        return 0;
    }

    bool CDebugConsole::EditLine(bool quick)
    {
        if (quick != m_bEditingQuick || ImGui::IsWindowAppearing())
            m_Matches.clear();
        m_bEditingQuick = quick;
        const auto flags = ImGuiInputTextFlags_CallbackHistory | ImGuiInputTextFlags_CallbackCharFilter |
                           ImGuiInputTextFlags_CallbackCompletion | ImGuiInputTextFlags_EnterReturnsTrue |
                           ImGuiInputTextFlags_CallbackAlways;
        const float sendWidth = ImGui::CalcTextSize("Send").x + 2.f * ImGui::GetStyle().FramePadding.x;
        ImGui::SetNextItemWidth(-sendWidth - ImGui::GetStyle().ItemSpacing.x);
        if (ImGui::IsWindowAppearing() || (!quick && m_bFocusFull))
        {
            ImGui::SetKeyboardFocusHere();
            if (!quick)
                m_bFocusFull = false;
        }
        const bool enter = ImGui::InputText("##Command", &m_Buffer, flags, EditCallback, this);
        if (ImGui::IsItemEdited() && !m_WasPrevFrameTabCompletion)
            m_CmdSuggestions.clear();
        m_WasPrevFrameTabCompletion = false;
        ImGui::SetItemDefaultFocus();
        // Restore keyboard focus while the command field is still the last item.
        // Waiting until the button is drawn loses the first key of a rapid follow-up.
        if (!quick && enter)
            ImGui::SetKeyboardFocusHere(-1);
        if (enter || !ImGui::IsItemActive())
        {
            m_Matches.clear();
            m_CompletedLine.clear();
        }
        else if (m_Buffer != m_CompletedLine)
        {
            // Preview candidates as the name changes. The first Tab selects
            // the first result, subsequent presses cycle the original search.
            m_Matches.clear();
            m_CompletedLine = m_Buffer;
            m_nCompletedCursor = -1;
            if (m_Buffer.starts_with("car ") || m_Buffer.starts_with("vn "))
            {
                const auto start = m_Buffer.find(' ') + 1;
                if (start < m_Buffer.size())
                    m_Matches = FindVehicles(std::string_view(m_Buffer).substr(start));
            }
        }
        if (!m_Matches.empty())
        {
            auto anchor = quick ? ImGui::GetItemRectMax() : ImGui::GetItemRectMin();
            anchor.x = ImGui::GetItemRectMin().x;
            ImGui::SetNextWindowPos(anchor, ImGuiCond_Always, {0.f, quick ? 0.f : 1.f});
            ImGui::BeginTooltip();
            const bool preview = m_nCompletedCursor < 0;
            if (preview)
                ImGui::Text("Tab  (%zu)", m_Matches.size());
            else
                ImGui::Text("Tab  %zu/%zu", m_nMatch + 1, m_Matches.size());
            for (size_t i = preview ? 0 : 1; i < std::min<size_t>(4, m_Matches.size()); ++i)
            {
                ImGui::SameLine();
                const size_t index = preview ? i : (m_nMatch + i) % m_Matches.size();
                ImGui::TextUnformatted(m_Matches[index].c_str());
            }
            ImGui::EndTooltip();
        }
        ImGui::SameLine();
        const bool send = ImGui::Button("Send", {sendWidth, 0.f}) || enter;
        if (send && !quick)
        {
            if (!m_Buffer.empty())
                System().RunCommand(m_Buffer);
            m_Buffer.clear();
            m_FullHistory = {};
            m_ScrollToBottom = true;
            m_bFocusFull = !enter;
        }
        return send;
    }
} // namespace stories::debug
