#pragma once
#include "Debug/ScriptDebugger.h"
#include <cstdint>
#include <memory>
#include <deque>
#include <string>

namespace stories::debug
{
    enum class eFeedTone
    {
        Text,
        Command,
        Warning,
        Error,
        Success
    };

    struct tFeedLine
    {
        std::string text;
        eFeedTone tone;
        std::uint64_t time, count;
        std::shared_ptr<const CScriptDebugger::tEvent> event{};
        std::uint64_t batch = 0;
    };

    class CDebugFeed
    {
    public:
        static constexpr unsigned Capacity = 10, HistoryCapacity = 128, ScrollMs = 640;
        static constexpr unsigned HoldMs = 8000, FadeMs = 2000;

        void Add(std::string text, eFeedTone tone, std::uint64_t now, std::uint64_t count = 1, bool live = true);
        void Observe(scm::eOperation operation, CScriptDebugger& debugger);
        void FlushEvents(std::uint64_t now, bool live, const std::map<u32, std::string>& names);
        const CScriptDebugger::tEvent* FindEvent(std::uint64_t id) const;
        void Expire(std::uint64_t now);
        static float Alpha(std::uint64_t age);
        bool Page(bool older, std::uint64_t now, bool quick = false);
        void SetRows(std::size_t rows);
        std::size_t Rows() const
        {
            return m_Rows;
        }
        float ScrollEnd(std::uint64_t now) const;
        const std::deque<tFeedLine>& RenderLines(bool quick = false) const
        {
            return Browsing() ? m_Snapshot : (quick ? m_History : m_Lines);
        }
        void Live();
        bool Browsing() const
        {
            return !m_Page.empty();
        }
        bool HasHistory() const
        {
            return !m_History.empty();
        }
        float Opacity(const tFeedLine& line, std::uint64_t now) const;
        const std::deque<tFeedLine>& Lines() const
        {
            return Browsing() ? m_Page : m_Lines;
        }

    private:
        struct tSummary
        {
            scm::eOperation group;
            const char* category;
            tFeedLine row{};
            std::uint64_t count = 0, refreshed = 0, lastSeen = 0;
            std::optional<CScriptDebugger::tEvent> pending;
        };
        std::vector<tSummary> m_Summaries;
        std::set<std::pair<scm::eOperation, int>> m_Dead;
        std::deque<tFeedLine> m_Lines, m_History, m_Snapshot, m_Page;
        bool MakeRoom(bool automatic);
        std::size_t m_nEnd = 0;
        std::size_t m_Rows = Capacity;
        float m_StartEnd = 0.f;
        float m_fDurationMs = ScrollMs;
        bool m_bFadePage = false;
        std::uint64_t m_nPageTime = 0;
    };
} // namespace stories::debug
