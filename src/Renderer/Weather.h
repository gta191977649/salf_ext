#pragma once
#include "Platform/SA/ScriptEngine.h"
#include "Renderer/TimeCycle.h"
#include "Renderer/GraphicsSettings.h"
namespace stories
{
    // The active title owns weather progression even with another visual table.
    extern "C" const char* VcsClimatePath();
    class CWeather : public CTimeCycle
    {
    public:
        struct Colours
        {
            float ambient[3], dynamic[3], before[3];
            uint16_t sky[6], sun[6];
            float size, sprites, brightness;
            int16_t shadows[3];
            float clip, fog, ground;
            uint16_t clouds[6];
            float water[4], post1[4], post2[4], cloudAlpha;
            int highlight;
            uint16_t waterFog;
            float illumination, lod;
        };
        static_assert(sizeof(Colours) == 172 && offsetof(Colours, clip) == 80 && offsetof(Colours, water) == 104);
        static_assert(offsetof(Colours, brightness) == 0x44);
        // These SA IDs enable compatible particle effects. Palette lookup and the
        // hourly weather list always use the original VCS ID, including 5 and 7.
        static constexpr int effects[8] = {1, 4, 8, 9, 0, 8, 1, 0};
        Row m_Current{};
        std::optional<CVector> m_ExtraLight;
        unsigned m_nLast = 0;
        int m_nDrunkLevel = 0;
        unsigned m_nDrunkStart = 0, m_nDrunkCycle = 0;
        void SetDrunkEffect(int level);
        int m_nPrevWeather = -1, m_nPrevHour = -1, m_nPrevPalette = -2;
        bool m_bUpdated = false, m_bNativePreset = false;
        eStory m_Story = eStory::VCS;
        tGraphicsOptions m_Graphics{};
        std::unique_ptr<CTimeCycle> m_Foreign;
        void Initialise(std::ostream& log, eStory story);
        const CTimeCycle* VisualTable() const;
        eStory Sky() const;
        void ReadHostColours(const Colours& colours);
        void ApplyStoryColours(int hour, float f, float underwater, float transition, Colours& colours);
        void Set(sa::CScriptEngine& sa, int id, bool now);
        void Restore(sa::CScriptEngine& sa);
        static float HourFraction();
        float Transition() const;
        float Wind() const;
        void Apply(sa::CScriptEngine& sa, std::ostream& log);
        void Directional();
    };

} // namespace stories
