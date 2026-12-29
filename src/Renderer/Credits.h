#pragma once
#include <array>
#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace stories
{
    class CCredits
    {
    public:
        struct tLine
        {
            std::string text;
            unsigned top;
        };

        bool Start(const std::map<std::string, std::string>& table, unsigned section,
                   const std::array<unsigned, 256>& widths, unsigned height);
        void Process(unsigned dt, bool fastForward);
        void Stop();
        bool IsActive() const { return !m_Lines.empty(); }
        const std::vector<tLine>& Lines() const { return m_Lines; }
        int Scroll() const { return int(m_nScroll / 1000); }

    private:
        std::vector<tLine> m_Lines;
        uint64_t m_nScroll = 0;
        unsigned m_nLastBlock = 0;
    };
} // namespace stories
