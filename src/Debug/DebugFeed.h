#pragma once
#include <cstdint>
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
    };

    class CDebugFeed
    {
    public:
        static constexpr unsigned Capacity = 10, HistoryCapacity = 128, ScrollMs = 640;
        static constexpr unsigned HoldMs = 8000, FadeMs = 2000;

        void Add(std::string text, eFeedTone tone, std::uint64_t now, std::uint64_t count = 1, bool live = true);
        void Expire(std::uint64_t now);
        static float Alpha(std::uint64_t age);
        bool Page(bool older, std::uint64_t now, bool quick = false);
        void SetRows(std::size_t rows);
        std::size_t Rows() const { return m_Rows; }
        float ScrollEnd(std::uint64_t now) const;
        const std::deque<tFeedLine>& RenderLines(bool quick = false) const
        {
            return Browsing() ? m_Snapshot : (quick ? m_History : m_Lines);
        }
        void Live();
        bool Browsing() const { return !m_Page.empty(); }
        bool HasHistory() const { return !m_History.empty(); }
        float Opacity(const tFeedLine& line, std::uint64_t now) const;
        const std::deque<tFeedLine>& Lines() const { return Browsing() ? m_Page : m_Lines; }

    private:
        std::deque<tFeedLine> m_Lines, m_History, m_Snapshot, m_Page;
        std::size_t m_nEnd = 0;
        std::size_t m_Rows = Capacity;
        float m_StartEnd = 0.f;
        float m_fDurationMs = ScrollMs;
        bool m_bFadePage = false;
        std::uint64_t m_nPageTime = 0;
    };
} // namespace stories::debug
