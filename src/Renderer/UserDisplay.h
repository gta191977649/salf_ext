#pragma once
#include <cstdint>
#include <deque>
#include <optional>
#include <string>
#include <string_view>

namespace stories
{
    struct tOnscreenTimer
    {
        int index = -1;
        bool countdown = false;
        uint64_t owner = 0;
        std::string label;

        int Process(int value, unsigned dt);
    };

    class CPager
    {
    public:
        static constexpr int LetterSlots = 14;
        static constexpr unsigned MaxMessages = 8;
        static constexpr float HiddenOffset = 200.f;

        bool AddMessage(std::string_view text, uint16_t speed, uint16_t priority, std::optional<int> number = {});
        void ClearMessages();
        bool Process(unsigned dt, bool hidden);
        std::string Display() const;
        unsigned Count() const { return unsigned(m_Messages.size()); }
        bool IsDisplayed() const { return m_fOffset < HiddenOffset; }
        float Offset() const { return m_fOffset; }

    private:
        struct tMessage
        {
            std::string text;
            unsigned speed, priority;
            int first = -(LetterSlots + 10);
            unsigned elapsed = 0;
        };
        std::deque<tMessage> m_Messages;
        float m_fOffset = HiddenOffset;
        bool m_bOn = false;
    };
} // namespace stories
