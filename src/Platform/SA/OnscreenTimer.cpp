#include "Core/Game.h"
#include "Debug/Probe.h"
#include "Platform/SA/Addresses.h"
#include "Platform/SA/Host.h"
#include "Renderer/Hud.h"
#include <bit>
#include <cstring>

namespace stories
{
    namespace
    {
        using namespace sa::addr;

        // US 1.0 CUserDisplay::OnscnTimer. Only expose this snapshot while
        // CHud draws it. SA must never advance a Stories SCM variable.
        struct tClock
        {
            u32 variable;
            char key[10], text[42];
            bool enabled, down;
            u32 beepSeconds;
        };
        struct tCounter
        {
            u32 variable, maximum;
            char key[10];
            uint16_t type;
            char text[42];
            bool enabled, flash;
            u8 colour;
        };
        struct tTimer
        {
            tClock clock;
            tCounter counters[4];
            bool display, paused;
        };
        static_assert(sizeof(tClock) == 0x40 && offsetof(tClock, enabled) == 0x38);
        static_assert(sizeof(tCounter) == 0x44 && offsetof(tCounter, colour) == 0x40);
        static_assert(sizeof(tTimer) == 0x154 && offsetof(tTimer, display) == 0x150);

        const tMissionDisplay* active = nullptr;
        using tLookup = const char*(__thiscall*)(void*, const char*);
        using tGetRGB = u32*(__thiscall*)(void*, u32*, int);
        void(__cdecl* drawTimers)();
        tLookup timerLabel, counterLabel;
        tGetRGB clockColour, counterColour, barColour;
        using tDrawRect = void(__cdecl*)(const void*, const u32*);
        tDrawRect drawBackground;
        const tCounterColours* barColours = nullptr;

        const char* __fastcall ClockLabel(void* self, void*, const char* key)
        {
            return active && active->label ? active->label : timerLabel(self, key);
        }

        const char* __fastcall CounterLabel(void* self, void*, const char* key)
        {
            if (active)
                for (const auto& counter : reinterpret_cast<const tTimer*>(OnscreenTimer)->counters)
                    if (counter.key == key && counter.colour < 4 && active->styles[counter.colour])
                        return active->styles[counter.colour]->text.c_str();
            return counterLabel(self, key);
        }

        // US AddCounter (0x44CDEC) assigns HUD_COLOUR_LIGHT_BLUE. Only
        // override that palette selection when the SCM explicitly supplied RGBA.
        template <bool Bar> u32* __fastcall Colour(void* self, void*, u32* result, int id)
        {
            const auto original = Bar ? barColour : counterColour;
            const auto slot = u8(id);
            if (!active || slot >= 4 || !active->styles[slot])
                return original(self, result, id);
            const auto& colours = active->styles[slot]->colours;
            if constexpr (Bar)
                barColours = &colours;
            if (!colours.colour)
                return original(self, result, 3);
            *result = std::bit_cast<u32>(*colours.colour);
            return result;
        }

        u32* __fastcall ClockColour(void* self, void*, u32* result, int id)
        {
            if (!active || !active->clockColours || !active->clockColours->colour)
                return clockColour(self, result, id);
            *result = std::bit_cast<u32>(*active->clockColours->colour);
            return result;
        }

        // DrawBarChart's last argument is an increment colour. The empty
        // section has its own DrawRect call and defaults to half-brightness.
        void __cdecl BarBackground(const void* rect, const u32* colour)
        {
            const auto* style = std::exchange(barColours, nullptr);
            if (active && style && style->background)
            {
                const auto rgba = std::bit_cast<u32>(*style->background);
                return drawBackground(rect, &rgba);
            }
            drawBackground(rect, colour);
        }

        void TraceCounter(CWorld& world, int index, int slot, int value, int percent)
        {
            static const bool monitor = CFileMgr::HasArgument(" -stories-campaign-test");
            if (!monitor)
                return;
            struct tSample
            {
                uint64_t next = 0;
                int index = -1;
                unsigned draws = 0;
            };
            static std::array<tSample, 4> samples{};
            auto& sample = samples.at(slot);
            ++sample.draws;
            const auto now = world.m_Scripts.m_VM.m_nClock;
            if (sample.index != index || now >= sample.next || now + 1000 < sample.next)
            {
                world.m_Scripts.m_Log << "TEST counter ms=" << now << " index=" << index << " raw=" << value
                                      << " percent=" << percent << " draws=" << sample.draws << std::endl;
                sample = {now + 1000, index, 0};
            }
        }

        // ProcessForDisplay reads 32-bit byte offsets from ScriptSpace. The
        // values live through this synchronous call only, never in SA globals.
        u32 Variable(const int& value)
        {
            return reinterpret_cast<uintptr_t>(&value) - TimerScriptBase;
        }

        void __cdecl Draw()
        {
            const auto& game = Current();
            if (!game || !game->m_pWorld || game->m_bStopped || (!host::selected && !host::lcsSelected))
                return drawTimers();
            auto& world = *game->m_pWorld;
            const auto& timer = world.m_OnscreenTimer;
            if (world.m_bHudHidden || world.m_CutsceneMgr.m_bPlaying)
                return drawTimers();

            tMissionDisplay display;
            const auto& vars = world.m_Scripts.m_VM.m_aScriptSpace;
            if (timer.index >= 0)
            {
                display.time = std::max(0, vars.at(timer.index).AsInt());
                display.label = timer.label.c_str();
                display.clockColours = &timer.colours;
                display.countdown = timer.countdown;
            }
            for (const auto& [index, style] : world.m_Counters)
            {
                const auto slot = style.slot;
                display.styles[slot] = &style;
                const auto value = vars.at(index).AsInt();
                display.values[slot] = style.type == 1 ? std::clamp(value, 0, 100) : value;
                display.maxima[slot] =
                    style.maximumIndex >= 0 ? vars.at(style.maximumIndex).AsInt() : style.maximum;
                if (style.type == 1)
                    TraceCounter(world, index, slot, value, display.values[slot]);
            }
            if (!display.label && world.m_Counters.empty() &&
                (!host::probe::enabled || !host::probe::SampleMissionDisplay(display)))
                return drawTimers();

            tTimer frame{};
            if (display.label)
            {
                frame.clock.variable = Variable(display.time);
                frame.clock.down = display.countdown;
                frame.clock.key[0] = 'T';
            }
            for (unsigned slot = 0; slot < std::size(frame.counters); ++slot)
            {
                const auto* style = display.styles[slot];
                if (!style)
                    continue;
                auto& entry = frame.counters[slot];
                entry.key[0] = 'C';
                entry.colour = u8(slot);
                entry.type = style->type == 1 ? 1 : display.maxima[slot] >= 0 || style->type == 2 ? 2 : 0;
                entry.variable = Variable(display.values[slot]);
                entry.maximum = Variable(display.maxima[slot]);
            }
            reinterpret_cast<void(__thiscall*)(tTimer*)>(ProcessTimersForDisplay)(&frame);
            for (auto& entry : frame.counters)
            {
                if (entry.enabled && entry.type != 1 && display.styles[entry.colour]->money)
                {
                    const auto length = std::strlen(entry.text);
                    std::memmove(entry.text + 1, entry.text, length + 1);
                    entry.text[0] = '$';
                }
                entry.variable = entry.maximum = 0;
            }
            frame.clock.variable = 0;
            auto& native = *reinterpret_cast<tTimer*>(OnscreenTimer);
            const auto previous = std::exchange(native, frame);
            active = &display;
            drawTimers();
            active = nullptr;
            barColours = nullptr;
            native = previous;
        }
    } // namespace

    void CHud::InstallMissionTimers()
    {
        auto hook = [](uintptr_t site, uintptr_t expected, auto& original, auto replacement)
        {
            original =
                reinterpret_cast<std::remove_reference_t<decltype(original)>>(host::OriginalCall(site, expected));
            host::Branch(site, uintptr_t(replacement), 0xE8);
        };
        hook(TimerLabelCall, GetText, timerLabel, &ClockLabel);
        hook(CounterLabelCall, GetText, counterLabel, &CounterLabel);
        hook(ClockColourCall, GetHudRGB, clockColour, &ClockColour);
        hook(BarBackgroundCall, DrawSolidRect, drawBackground, &BarBackground);
        hook(CounterColourCall, GetHudRGB, counterColour, &Colour<false>);
        hook(BarColourCall, GetHudRGB, barColour, &Colour<true>);
        hook(DrawMissionTimersCall, DrawMissionTimers, drawTimers, &Draw);
    }
} // namespace stories
