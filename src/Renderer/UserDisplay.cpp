#include "Renderer/UserDisplay.h"
#include <algorithm>

namespace stories
{
    void tScriptText::SetFlag(eFlag flag, bool enabled)
    {
        flags = enabled ? flags | flag : flags & ~flag;
    }

    // SLUS 0x3DF600 sets a display-wide pause byte, independent of clock creation.
    void tOnscreenTimer::Freeze(uint64_t script, bool enabled)
    {
        freezeOwner = enabled ? script : 0;
    }

    void tOnscreenTimer::Start(int variable, bool down, uint64_t script, const std::string& text,
                               tCounterColours style)
    {
        *this = {variable, down, script, text, style, freezeOwner};
    }

    void tOnscreenTimer::Clear()
    {
        *this = {-1, false, 0, {}, {}, freezeOwner};
    }

    void tOnscreenTimer::Release(uint64_t script)
    {
        if (owner == script)
            Clear();
        if (freezeOwner == script)
            freezeOwner = 0;
    }

    int tOnscreenTimer::Process(int value, unsigned dt)
    {
        // SLUS-21590 0x3963A4 counts up with flag zero. A countdown
        // releases the timer slot on underflow and leaves zero in SCM.
        if (freezeOwner)
            return value;
        const int64_t next = int64_t(value) + (countdown ? -int64_t(dt) : int64_t(dt));
        if (countdown && next < 0)
            Clear();
        return int(std::clamp<int64_t>(next, 0, INT32_MAX));
    }

    bool CPager::AddMessage(std::string_view text, uint16_t speed, uint16_t priority, std::optional<int> number)
    {
        // Expand before measuring the scroll length. The active GXT table can
        // be replaced while an earlier message is still in the queue.
        std::string line;
        for (size_t i = 0; i < text.size(); ++i)
        {
            if (text[i] == '~' && i + 2 < text.size() && text[i + 2] == '~')
            {
                if (text[i + 1] == '1' && number)
                    line += std::to_string(*number);
                if (text[i + 1] == 'n' || text[i + 1] == 'N')
                    line += ' ';
                i += 2;
            }
            else
                line += static_cast<unsigned char>(text[i]) < ' ' ? ' ' : text[i];
        }
        if (line.empty())
            return false;
        // SLUS-21590 uses priority insertion for plain messages and appends
        // numbered messages at the first free slot.
        auto pos = m_Messages.end();
        if (!number)
            pos = std::find_if(m_Messages.begin(), m_Messages.end(),
                               [priority](const auto& msg) { return msg.priority < priority; });
        if (pos == m_Messages.end() && Count() == MaxMessages)
            return false;
        m_Messages.insert(pos, tMessage{std::move(line), std::max(1u, unsigned(speed)), priority});
        if (Count() > MaxMessages)
            m_Messages.pop_back();
        return true;
    }

    void CPager::ClearMessages()
    {
        m_Messages.clear();
        m_bOn = false;
    }

    bool CPager::Process(unsigned dt, bool hidden)
    {
        if (hidden)
        {
            if (!m_Messages.empty())
            {
                m_Messages.front().first = -(LetterSlots + 10);
                m_Messages.front().elapsed = 0;
            }
            // Hiding the HUD restarts the scroll, not the notification sound.
            m_fOffset = HiddenOffset;
            return false;
        }
        // Consume elapsed game time, including the remainder on slow frames.
        const float step = dt / 20.f;
        while (dt && !m_Messages.empty())
        {
            auto& msg = m_Messages.front();
            const unsigned remaining = unsigned(int(msg.text.size()) - msg.first) * msg.speed - msg.elapsed;
            if (dt < remaining)
            {
                msg.elapsed += dt;
                msg.first += int(msg.elapsed / msg.speed);
                msg.elapsed %= msg.speed;
                break;
            }
            dt -= remaining;
            m_Messages.pop_front();
        }
        const bool start = !m_bOn && !m_Messages.empty();
        m_bOn = !m_Messages.empty();
        if (m_bOn)
            m_fOffset = std::max(0.f, m_fOffset - std::min(6.f, m_fOffset * .06f) * step);
        else
            m_fOffset = std::min(HiddenOffset, m_fOffset + std::max(1.2f, m_fOffset * .06f) * step);
        return start;
    }

    std::string CPager::Display() const
    {
        if (!m_bOn || m_Messages.empty() || m_fOffset >= HiddenOffset)
            return {};
        const auto& msg = m_Messages.front();
        const auto spaces = std::clamp(-msg.first, 0, LetterSlots);
        return std::string(spaces, ' ') + msg.text.substr(std::max(msg.first, 0), LetterSlots - spaces);
    }
} // namespace stories
