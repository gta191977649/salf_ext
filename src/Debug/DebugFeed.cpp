#include "Debug/DebugFeed.h"
#include <algorithm>
#include <cmath>
#include <utility>

namespace stories::debug
{
    void CDebugFeed::Expire(std::uint64_t now)
    {
        if (Browsing() && now - m_nPageTime >= HoldMs + FadeMs)
            Live();
        std::erase_if(m_Lines, [now](const auto& line) { return now - line.time >= HoldMs + FadeMs; });
    }

    float CDebugFeed::Alpha(std::uint64_t age)
    {
        if (age <= HoldMs)
            return 1.f;
        if (age >= HoldMs + FadeMs)
            return 0.f;
        return float(HoldMs + FadeMs - age) / FadeMs;
    }

    void CDebugFeed::Live()
    {
        m_Page.clear();
        m_Snapshot.clear();
        m_nEnd = 0;
    }

    bool CDebugFeed::MakeRoom(bool automatic)
    {
        if (m_Lines.size() < m_Rows)
            return true;
        // Automatic actions cannot displace diagnostics, watch output or replies.
        auto it = std::find_if(m_Lines.begin(), m_Lines.end(),
                               [](const auto& line) { return line.event && line.tone != eFeedTone::Warning; });
        if (it != m_Lines.end())
            m_Lines.erase(it);
        else if (automatic)
            return false;
        else
            m_Lines.pop_front();
        return true;
    }

    void CDebugFeed::SetRows(std::size_t rows)
    {
        rows = std::clamp(rows, std::size_t{1}, std::size_t{Capacity});
        if (m_Rows == rows)
            return;
        Live();
        m_Rows = rows;
        while (m_Lines.size() > m_Rows)
            m_Lines.pop_front();
    }

    float CDebugFeed::ScrollEnd(std::uint64_t now) const
    {
        if (!Browsing())
            return float(m_Lines.size());
        const float t = std::min(1.f, float(now - m_nPageTime) / m_fDurationMs);
        // Cubic Bezier with linear time and vertical controls 0, 0, 1, 1.
        const float eased = t * t * (3.f - 2.f * t);
        return m_StartEnd + (float(m_nEnd) - m_StartEnd) * eased;
    }

    bool CDebugFeed::Page(bool older, std::uint64_t now, bool quick)
    {
        Expire(now);
        if (!HasHistory())
            return false;
        const bool first = !Browsing();
        const float position = ScrollEnd(now);
        if (first)
        {
            // Anchor a read-only view. New calls still update the live counters.
            m_Snapshot = m_History;
            m_nEnd = m_Snapshot.size();
            m_StartEnd = float(m_nEnd);
            if (older && (quick || m_Lines.size() == m_Rows) && m_nEnd > m_Rows)
                m_nEnd = std::max(m_nEnd - m_Rows, m_Rows);
        }
        else if (older)
        {
            if (m_nEnd > m_Rows)
                m_nEnd = std::max(m_nEnd - m_Rows, m_Rows);
            else
                return true;
        }
        else if (m_nEnd == m_Snapshot.size())
        {
            // A second Page Down must not skip the last part of the animation.
            if (position < float(m_nEnd))
                return true;
            Live();
            return true;
        }
        else
            m_nEnd = std::min(m_nEnd + m_Rows, m_Snapshot.size());
        if (!first)
            m_StartEnd = position;
        // Rapid presses can put the destination several pages ahead. Never
        // squeeze the remaining distance into a single page's animation.
        const float pages = std::abs(float(m_nEnd) - m_StartEnd) / float(m_Rows);
        m_fDurationMs = ScrollMs * std::max(0.5f, pages);
        m_bFadePage = first && m_Lines.empty();
        auto end = m_Snapshot.begin() + m_nEnd;
        m_Page.assign(end - std::min(m_Rows, m_nEnd), end);
        m_nPageTime = now;
        return true;
    }

    float CDebugFeed::Opacity(const tFeedLine& line, std::uint64_t now) const
    {
        if (!Browsing())
            return Alpha(now - line.time);
        const auto age = now - m_nPageTime;
        return m_bFadePage ? std::min(float(age) / 180.f, Alpha(age)) : Alpha(age);
    }

    void CDebugFeed::Add(std::string text, eFeedTone tone, std::uint64_t now, std::uint64_t count, bool live)
    {
        if (text.size() > 512)
            text.resize(512);
        for (char& ch : text)
            if (static_cast<unsigned char>(ch) < 32)
                ch = ' ';
        auto end = text.find_last_not_of(' ');
        if (end == std::string::npos || !count)
            return;
        text.resize(end + 1);
        Expire(now);
        // Keep diagnostics available to T without enabling the gameplay overlay.
        if (!live)
        {
            size_t remaining = m_Rows;
            for (auto it = m_History.rbegin(); it != m_History.rend() && remaining; ++it, --remaining)
                if (!it->event && it->tone == tone && it->text == text && now - it->time < HoldMs + FadeMs)
                {
                    it->time = now;
                    it->count += count;
                    return;
                }
            if (m_History.size() == HistoryCapacity)
                m_History.pop_front();
            m_History.push_back({std::move(text), tone, now, count});
            return;
        }
        // Keep the line in place even when different call sites alternate.
        for (auto& line : m_Lines)
            if (!line.event && line.tone == tone && line.text == text)
            {
                line.time = now;
                line.count += count;
                for (auto it = m_History.rbegin(); it != m_History.rend(); ++it)
                    if (!it->event && it->tone == tone && it->text == text)
                    {
                        it->time = now;
                        it->count = line.count;
                        break;
                    }
                return;
            }
        MakeRoom(false);
        m_Lines.push_back({std::move(text), tone, now, count});
        if (m_History.size() == HistoryCapacity)
            m_History.pop_front();
        m_History.push_back(m_Lines.back());
    }
} // namespace stories::debug
