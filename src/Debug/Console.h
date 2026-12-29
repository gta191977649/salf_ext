#pragma once
#include <imgui.h>
#ifdef ERROR
#undef ERROR
#endif
#include <imgui_console/imgui_console.h>
#include <charconv>
#include <deque>
#include <map>
#include <string_view>
#include <vector>

namespace stories::debug
{
    // Upstream window and registry with a shared T and F10 command editor.
    // Keep the command set local to the running VCS interpreter.
    class CDebugConsole final : public ImGuiConsole
    {
    public:
        CDebugConsole() : ImGuiConsole("VCS SCM Console")
        {
            m_Buffer.clear();
        }
        void Line(csys::ItemType kind, std::string text)
        {
            auto& lines = System().Items();
            if (lines.size() >= 1536)
                lines.erase(lines.begin(), lines.begin() + 512);
            lines.emplace_back(kind).m_Data = std::move(text);
            m_ScrollToBottom = true;
        }
        struct tHistoryCursor
        {
            size_t distance = 0;
            std::string draft;
        };
        tHistoryCursor m_FullHistory, m_QuickHistory;
        std::map<std::string, int> m_Vehicles;
        static std::string VehicleKey(std::string_view name);
        std::vector<std::string> FindVehicles(std::string_view query) const;
        void Complete(ImGuiInputTextCallbackData& data);
        void EditLine(bool quick);
        static int EditCallback(ImGuiInputTextCallbackData* data);
        bool m_bEditingQuick = false;
        std::vector<std::string> m_Matches;
        size_t m_nMatch = 0;
        std::string m_CompletedLine;
        int m_nCompletedCursor = 0;
        std::string m_QuickBuffer;
        void QuickInput()
        {
            // Share imgui-console history and completion without changing the F10 draft.
            m_Buffer.swap(m_QuickBuffer);
            EditLine(true);
            m_Buffer.swap(m_QuickBuffer);
        }
        bool m_bPreviousConsole = false;
        template <class F> void Tabs(bool& opcodes, bool& selectTab, F renderTable)
        {
            ImGui::PushStyleVar(ImGuiStyleVar_Alpha, m_WindowAlpha);
            bool visible = ImGui::Begin(m_ConsoleName.c_str(), nullptr, ImGuiWindowFlags_MenuBar);
            ImGui::PopStyleVar();
            if (visible)
            {
                MenuBar();
                if (ImGui::BeginTabBar("Debug"))
                {
                    const bool choose = selectTab, wantOpcodes = opcodes;
                    selectTab = false;
                    if (ImGui::BeginTabItem("Console", nullptr,
                                            choose && !wantOpcodes ? ImGuiTabItemFlags_SetSelected : 0))
                    {
                        if (!choose)
                            opcodes = false;
                        if (m_FilterBar)
                            FilterBar();
                        LogWindow();
                        ImGui::Separator();
                        if (!m_bPreviousConsole)
                            ImGui::SetKeyboardFocusHere();
                        m_bPreviousConsole = true;
                        EditLine(false);
                        ImGui::EndTabItem();
                    }
                    if (ImGui::BeginTabItem("SCM Opcodes", nullptr,
                                            choose && wantOpcodes ? ImGuiTabItemFlags_SetSelected : 0))
                    {
                        if (!choose)
                            opcodes = true;
                        m_bPreviousConsole = false;
                        renderTable();
                        ImGui::EndTabItem();
                    }
                    ImGui::EndTabBar();
                }
            }
            ImGui::End();
        }
        void Trim()
        {
            auto& lines = System().Items();
            if (lines.size() > 1536)
                lines.erase(lines.begin(), lines.end() - 1024);
        }
    };
} // namespace stories::debug
