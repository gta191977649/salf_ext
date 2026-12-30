#pragma once
#include "Debug/DebugFeed.h"
#include <streambuf>
#include <string_view>

namespace stories::debug
{
    class CDebugLog
    {
    public:
        static void Enable(bool enabled);
        static void Warning(std::string_view message);
        static void Error(std::string_view message);
        static void Created(std::string_view element);
        static void Forward(std::string_view line);
        static void Drain(CDebugFeed& feed, std::uint64_t now, bool live = true);

        // Mirror complete runtime lines without changing the original file output.
        class CBuffer final : public std::streambuf
        {
        public:
            explicit CBuffer(std::streambuf* sink);

        private:
            std::streambuf* m_Sink;
            std::string m_Line;
            std::streamsize xsputn(const char* s, std::streamsize n) override;
            int_type overflow(int_type ch) override;
            int sync() override;
        };

    private:
        static void Push(eFeedTone tone, std::string_view message);
    };
} // namespace stories::debug
