#pragma once
#include "Core/Story.h"
#include "Core/Vector.h"
#include <locale>
namespace stories
{
    class CTimeCycle
    {
    public:
        using Row = std::array<float, 56>;
        static CVector SunDirection(float minutes, eStory sky = eStory::VCS);
        std::array<Row, 192> m_aTable{};
        std::array<uint16_t, 256> m_aSequence{};
        std::array<float, 8> m_aWind{};
        static constexpr const char* names[] = {"SUNNY",      "CLOUDY",    "RAINY",        "FOGGY",
                                                "EXTRASUNNY", "HURRICANE", "EXTRACOLOURS", "ULTRASUNNY"};
        static constexpr bool IsValid(int id)
        {
            return id >= 0 && id < 8;
        }
        void LoadTimeCycle(const fs::path& path, eStory story = eStory::VCS);
        void LoadWeather(const fs::path& path);
        struct State
        {
            int old = 0, next = 0, forced = -1, index = 0, hour = -1;
        };
        State m_State{}, m_Saved{};
        bool m_bStored = false;
        int m_nExtra = -1;
        float m_fExtraBlend = 0;
        bool m_bExtraOn = false;
        void Palette(int id, bool fade);
        void Force(int id, bool now);
        void Process(int hour, float seconds);
        void UpdatePalette(float seconds);
        bool OverridesSky() const;
        Row Sample(int hour, float fraction, float underwater = 0.f, const CTimeCycle* source = nullptr,
                   float transition = -1.f) const;
    };
} // namespace stories
