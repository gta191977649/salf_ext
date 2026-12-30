#include "Debug/DebugLog.h"
#include <algorithm>
#include <atomic>
#include <mutex>

namespace stories::debug
{
    namespace
    {
        std::atomic_bool enabled{};
        std::mutex lock;
        std::deque<tFeedLine> pending;
    }

    void CDebugLog::Enable(bool value)
    {
        std::lock_guard guard(lock);
        enabled = value;
        if (!value)
            pending.clear();
    }

    void CDebugLog::Push(eFeedTone tone, std::string_view message)
    {
        if (!enabled || message.empty())
            return;
        message = message.substr(0, 512);
        std::lock_guard guard(lock);
        if (!enabled)
            return;
        for (auto& entry : pending)
            if (entry.tone == tone && entry.text == message)
            {
                ++entry.count;
                return;
            }
        if (pending.size() == CDebugFeed::HistoryCapacity)
        {
            // A busy spawning loop must not evict a more important diagnostic.
            const auto victim = std::find_if(pending.begin(), pending.end(), [](const auto& entry)
                                             { return entry.tone == eFeedTone::Success; });
            if (victim != pending.end())
                pending.erase(victim);
            else if (tone == eFeedTone::Success)
                return;
            else
                pending.pop_front();
        }
        pending.push_back({std::string(message), tone, 0, 1});
    }

    void CDebugLog::Warning(std::string_view message)
    {
        Push(eFeedTone::Warning, message);
    }

    void CDebugLog::Error(std::string_view message)
    {
        Push(eFeedTone::Error, message);
    }

    void CDebugLog::Created(std::string_view element)
    {
        if (enabled && !element.empty())
            Push(eFeedTone::Success, "CREATED " + std::string(element));
    }

    void CDebugLog::Drain(CDebugFeed& feed, std::uint64_t now, bool live)
    {
        if (!enabled)
            return;
        std::unique_lock guard(lock);
        if (pending.empty())
            return;
        std::deque<tFeedLine> batch;
        batch.swap(pending);
        guard.unlock();
        for (auto& entry : batch)
            feed.Add(std::move(entry.text), entry.tone, now, entry.count, live);
    }

    void CDebugLog::Forward(std::string_view line)
    {
        // SCM diagnostics already carry typed severity, thread and IP via Record.
        if (!enabled || line.empty() || (line.front() >= '0' && line.front() <= '9') ||
            line.starts_with("WARNING MISSING ") || line.starts_with("CONSOLE ") || line.starts_with("OPCODE "))
            return;
        auto token = [](std::string_view& s)
        {
            const auto start = s.find_first_not_of(" \t[]:");
            if (start == s.npos)
                return std::string_view{};
            s.remove_prefix(start);
            const auto word = s.substr(0, s.find_first_of(" \t:]"));
            s.remove_prefix(word.size());
            return word;
        };
        auto rest = line;
        const auto first = token(rest), second = token(rest);
        for (auto word : {first, second})
        {
            if (word == "ERROR" || word == "error" || word == "FATAL" || word == "HALT" || word == "FAIL" ||
                word == "refused" || word == "failed" || word == "FAILED" || word == "FAULT" || word == "BLOCKED")
                return Error(line);
            if (word == "WARNING" || word == "WARN" || word == "warning" || word == "fallback" ||
                word == "unavailable" || word == "rejected" || word == "unsupported")
                return Warning(line);
        }
        if (line.starts_with("AREA missing GXT ") || line.starts_with("INSTALL splash unavailable ") ||
            line.starts_with("SUN coronastar=SA fallback") || line.starts_with("CDSTREAM non-inheritable") ||
            line.starts_with("SPLASH native draw changed") || line.starts_with("PACK text closed=0"))
            Warning(line);
        else if (line.starts_with("MENU SALF refused"))
            Error(line);
    }

    CDebugLog::CBuffer::CBuffer(std::streambuf* sink) : m_Sink(sink)
    {
    }

    std::streamsize CDebugLog::CBuffer::xsputn(const char* s, std::streamsize n)
    {
        const auto written = m_Sink->sputn(s, n);
        if (!enabled)
        {
            m_Line.clear();
            return written;
        }
        std::string_view part(s, static_cast<size_t>(written));
        while (!part.empty())
        {
            const auto pos = part.find('\n');
            m_Line.append(part.substr(0, std::min(pos, 512 - m_Line.size())));
            if (pos == part.npos)
                break;
            Forward(m_Line);
            m_Line.clear();
            part.remove_prefix(pos + 1);
        }
        return written;
    }

    CDebugLog::CBuffer::int_type CDebugLog::CBuffer::overflow(int_type ch)
    {
        if (traits_type::eq_int_type(ch, traits_type::eof()))
            return traits_type::not_eof(ch);
        const char c = traits_type::to_char_type(ch);
        return xsputn(&c, 1) == 1 ? ch : traits_type::eof();
    }

    int CDebugLog::CBuffer::sync()
    {
        return m_Sink->pubsync();
    }
} // namespace stories::debug
