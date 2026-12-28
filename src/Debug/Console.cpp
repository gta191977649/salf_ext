#include "Debug/Console.h"
#include <misc/cpp/imgui_stdlib.h>

namespace vcs
{
    int CDebugConsole::EditCallback(ImGuiInputTextCallbackData* data)
    {
        if (data->EventFlag != ImGuiInputTextFlags_CallbackHistory)
            return InputCallback(data);

        // ImGui repeats arrows while held. History is one step per physical press.
        if (!ImGui::IsKeyPressed(data->EventKey, false))
            return 0;
        auto& self = *static_cast<CDebugConsole*>(data->UserData);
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

    void CDebugConsole::EditLine(bool quick)
    {
        m_bEditingQuick = quick;
        const auto flags = ImGuiInputTextFlags_CallbackHistory | ImGuiInputTextFlags_CallbackCharFilter |
                           ImGuiInputTextFlags_CallbackCompletion | ImGuiInputTextFlags_EnterReturnsTrue |
                           ImGuiInputTextFlags_CallbackAlways;
        ImGui::SetNextItemWidth(-ImGui::GetStyle().ItemSpacing.x * 7);
        if (ImGui::IsWindowAppearing())
            ImGui::SetKeyboardFocusHere();
        const bool enter = ImGui::InputText("Input", &m_Buffer, flags, EditCallback, this);
        if (ImGui::IsItemEdited() && !m_WasPrevFrameTabCompletion)
            m_CmdSuggestions.clear();
        m_WasPrevFrameTabCompletion = false;
        ImGui::SetItemDefaultFocus();
        if (enter && !quick)
        {
            if (!m_Buffer.empty())
                System().RunCommand(m_Buffer);
            m_Buffer.clear();
            m_FullHistory = {};
            m_ScrollToBottom = true;
            ImGui::SetKeyboardFocusHere(-1);
        }
    }
} // namespace vcs
