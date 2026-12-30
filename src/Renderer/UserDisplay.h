#pragma once
#include <array>
#include <cstdint>
#include <deque>
#include <optional>
#include <string>
#include <string_view>

namespace stories
{
    struct tCounterColours
    {
        std::optional<std::array<uint8_t, 4>> colour, background;
    };

    struct tOnscreenTimer
    {
        int index = -1;
        bool countdown = false;
        uint64_t owner = 0;
        std::string label;
        tCounterColours colours{};

        uint64_t freezeOwner = 0;

        void Start(int variable, bool down, uint64_t script, const std::string& text, tCounterColours style);
        void Freeze(uint64_t script, bool enabled);
        void Clear();
        void Release(uint64_t script);
        int Process(int value, unsigned dt);
    };

    struct tCounterStyle
    {
        tCounterColours colours;
        std::string text;
        int type = 0, slot = 0, maximum = -1, maximumIndex = -1;
        uint64_t owner = 0;
        bool money = false;
    };

    struct tMissionDisplay
    {
        const char* label = nullptr;
        const tCounterColours* clockColours = nullptr;
        const tCounterStyle* styles[4]{};
        int time = 0, values[4]{}, maxima[4]{};
        bool countdown = false;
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
