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
    // imgui-console accepts custom argument readers. Omission is distinct from an
    // explicit token, including a quoted empty string (especially important for kill).
    struct tOptionalWord : csys::Arg<csys::String>
    {
        using Arg::Arg;
        void Parse(csys::String& input, size_t& start);
    };

    // Upstream window and registry with a shared T and F10 command editor.
    // Keep the command set local to the running Stories interpreter.
    class CDebugConsole final : public ImGuiConsole
    {
    public:
        CDebugConsole() : ImGuiConsole("Stories SCM Console")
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
        static int Number(std::string_view text, int max);
        static int WeatherId(std::string_view text, bool vcs);
        bool m_bVcs = true;
        void Complete(ImGuiInputTextCallbackData& data);
        bool EditLine(bool quick);
        bool m_bFocusFull = false;
        static int EditCallback(ImGuiInputTextCallbackData* data);
        bool m_bEditingQuick = false;
        std::vector<std::string> m_Matches;
        size_t m_nMatch = 0, m_nMatchStart = 0;
        std::string m_CompletedLine;
        int m_nCompletedCursor = 0;
        std::string m_QuickBuffer;
        bool QuickInput()
        {
            // Share imgui-console history and completion without changing the F10 draft.
            m_Buffer.swap(m_QuickBuffer);
            const bool send = EditLine(true);
            m_Buffer.swap(m_QuickBuffer);
            return send;
        }
        bool m_bPreviousConsole = false;
        template <class F, class G>
        void Tabs(bool& opcodes, bool& debugger, bool& selectTab, F renderTable, G renderDebugger)
        {
            const bool compact = debugger;
            if (compact)
                ImGui::SetNextWindowBgAlpha(1.f);
            ImGui::PushStyleVar(ImGuiStyleVar_Alpha, compact ? 1.f : m_WindowAlpha);
            bool visible = ImGui::Begin(m_ConsoleName.c_str(), nullptr, compact ? ImGuiWindowFlags_NoCollapse : ImGuiWindowFlags_MenuBar);
            ImGui::PopStyleVar();
            if (visible)
            {
                if (!compact)
                    MenuBar();
                if (ImGui::BeginTabBar("Debug"))
                {
                    const bool choose = selectTab, wantOpcodes = opcodes, wantDebugger = debugger;
                    selectTab = false;
                    if (ImGui::BeginTabItem("Console", nullptr,
                                            choose && !wantOpcodes && !wantDebugger ? ImGuiTabItemFlags_SetSelected
                                                                                    : 0))
                    {
                        if (!choose)
                            opcodes = debugger = false;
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
                        {
                            opcodes = true;
                            debugger = false;
                        }
                        m_bPreviousConsole = false;
                        renderTable();
                        ImGui::EndTabItem();
                    }
                    if (ImGui::BeginTabItem("SCM Debugger", nullptr,
                                            choose && wantDebugger ? ImGuiTabItemFlags_SetSelected : 0))
                    {
                        if (!choose)
                        {
                            debugger = true;
                            opcodes = false;
                        }
                        m_bPreviousConsole = false;
                        renderDebugger();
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
