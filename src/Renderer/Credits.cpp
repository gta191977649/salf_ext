#include "Renderer/Credits.h"
#include <cstdio>
#include <string_view>

namespace stories
{
    bool CCredits::Start(const std::map<std::string, std::string>& table, unsigned section,
                         const std::array<unsigned, 256>& widths, unsigned height)
    {
        Stop();
        if (!section || section > 99 || !height || table.empty())
            return false;

        // SLUS 0x273180 walks CRxx_yy numerically. The TABL directory can contain
        // several sections in a single CREDxx table. Keep the leading blank lines.
        unsigned top = 0, entry = 1;
        for (size_t i = 0; i < table.size(); ++i)
        {
            char key[24];
            std::snprintf(key, sizeof key, "CR%02u_%02u", section, entry);
            auto item = table.find(key);
            if (item == table.end() && entry > 1)
            {
                entry = 1;
                std::snprintf(key, sizeof key, "CR%02u_01", ++section);
                item = table.find(key);
            }
            if (item == table.end())
            {
                Stop();
                return false;
            }
            ++entry;
            m_nLastBlock = top;
            std::string_view block(item->second);
            for (;;)
            {
                const auto end = block.find("~n~");
                auto row = block.substr(0, end);
                // Many GXT rows end in padding. Centre only the visible text,
                // but advance by one line for empty rows and spacer blocks.
                while (row.ends_with(' '))
                    row.remove_suffix(1);
                while (row.starts_with(' '))
                    row.remove_prefix(1);
                do
                {
                    unsigned length = 0;
                    size_t n = 0, space = 0;
                    while (n < row.size())
                    {
                        length += widths[static_cast<unsigned char>(row[n])];
                        if (length > 400 && n)
                            break;
                        if (row[n] == ' ')
                            space = n;
                        ++n;
                    }
                    if (n < row.size() && space)
                        n = space;
                    auto visible = row.substr(0, n);
                    while (visible.ends_with(' '))
                        visible.remove_suffix(1);
                    if (!visible.empty())
                        m_Lines.push_back({std::string(visible), top});
                    top += height;
                    row.remove_prefix(n);
                    while (!row.empty() && row.front() == ' ')
                        row.remove_prefix(1);
                } while (!row.empty());
                if (end == block.npos)
                    break;
                block.remove_prefix(end + 3);
            }
        }
        m_nScroll = 48000;
        return IsActive();
    }

    void CCredits::Process(unsigned dt, bool fastForward)
    {
        if (!IsActive())
            return;
        // SLUS 0x272F08 advances 1 or 20 units each 30 Hz display tick.
        m_nScroll += uint64_t(dt) * (fastForward ? 600 : 30);
        if (m_nScroll / 1000 > m_nLastBlock + 448 + 256)
            Stop();
    }

    void CCredits::Stop()
    {
        m_Lines.clear();
        m_nScroll = 0;
        m_nLastBlock = 0;
    }
} // namespace stories
