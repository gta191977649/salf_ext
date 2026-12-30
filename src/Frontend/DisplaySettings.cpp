#include "Frontend/DisplaySettings.h"
#include "Frontend/SavePages.h"
#include "Core/Game.h"
#include "Platform/SA/Host.h"
#include "Platform/SALF/Offsets.h"
#include "Platform/SALF/Settings.h"

namespace stories::host::setup
{
    namespace
    {
        using namespace salf::offset;
        constexpr int graphics = 1, trails = 4;

        constexpr int firstStoryRow = -10;
        constexpr int storyCount = int(eGraphicsRow::Count);
        constexpr const char* help[] = {"Set all effects at once or recall your last Custom mix.",
                                        "Choose the lighting for buildings and other world geometry.",
                                        "Choose vehicle shading and reflections.",
                                        "Choose lighting, colors, fog start and far clip.",
                                        "Add a glow around bright areas.",
                                        "Soften the image and leave motion trails.",
                                        "Tint the scene before drawing the HUD.",
                                        "Simulate PS2 analog video colors on a CRT."};
        static_assert(std::size(help) == storyCount);
        eStory ActiveStory()
        {
            return lcsSelected ? eStory::LCS : eStory::VCS;
        }

        bool Fallback()
        {
            const auto& game = Current();
            const auto& profile = salf::Graphics(ActiveStory());
            const bool available = game && game->m_pWorld && game->m_pWorld->m_Weather.m_Foreign;
            return profile.Resolve(available).m_Timecycle != profile.Options().m_Timecycle;
        }

        // SALF 1.0.0 allocates 16 rows and a parallel array of setting IDs on both paths.
        struct tSettingRow
        {
            const char* label;
            const char* value;
            float x, y;
            int alignment, action;
            std::byte style[12];
        };
        static_assert(sizeof(tSettingRow) == 0x24 && offsetof(tSettingRow, action) == 0x14);

        bool IsGraphicsPage()
        {
            return *reinterpret_cast<const int*>(salfBase + SettingsCategory) == graphics;
        }

        int __cdecl BuildRows(tSettingRow* rows, int* ids)
        {
            const int count = reinterpret_cast<decltype(&BuildRows)>(salfBase + BuildSettings)(rows, ids);
            if ((!selected && !lcsSelected) || !IsGraphicsPage() || count < 3 || count + storyCount - 1 > 16 ||
                ids[count - 1] != -1 || ids[count - 2] != trails)
                return count;
            const auto back = rows[count - 1];
            const auto toggle = rows[count - 2];
            const int extras = count - 2;
            const int last = storyCount + extras;
            const float start = rows[0].y;
            std::copy_backward(rows, rows + extras, rows + last);
            std::copy_backward(ids, ids + extras, ids + last);
            const auto& profile = salf::Graphics(ActiveStory());
            for (int i = 0; i < storyCount; ++i)
            {
                const auto key = eGraphicsRow(i);
                rows[i] = toggle;
                rows[i].label = profile.Label(key);
                rows[i].value = profile.Value(key);
                if (key == eGraphicsRow::Timecycle && Fallback())
                    rows[i].value = lcsSelected ? "VCS (using LCS)" : "LCS (using VCS)";
                ids[i] = firstStoryRow - i;
            }
            const float step = std::min(30.f, (back.y - start) / last);
            for (int i = 0; i < last; ++i)
                rows[i].y = start + i * step;
            rows[last] = back;
            ids[last] = -1;
            return last + 1;
        }

        const char* __cdecl Help(const int* ids, int count)
        {
            const int selected = *reinterpret_cast<const int*>(salfBase + SettingsSelection);
            if (IsGraphicsPage() && selected >= 0 && selected < count)
            {
                const int id = ids[selected];
                if (id <= firstStoryRow && id > firstStoryRow - storyCount)
                {
                    if (id == firstStoryRow - int(eGraphicsRow::Timecycle) && Fallback())
                        return "Table unavailable. Using the current game's lighting until it is installed.";
                    return help[firstStoryRow - id];
                }
                if (ids[selected] == trails)
                    return "Enable motion trails outside Stories.";
            }
            return reinterpret_cast<decltype(&Help)>(salfBase + SettingsHelp)(ids, count);
        }

        bool __cdecl Cycle(int id, int delta)
        {
            if ((selected || lcsSelected) && IsGraphicsPage() && id <= firstStoryRow &&
                id > firstStoryRow - storyCount)
                return salf::CycleGraphics(ActiveStory(), eGraphicsRow(firstStoryRow - id), delta);
            return reinterpret_cast<decltype(&Cycle)>(salfBase + CycleSetting)(id, delta);
        }
    } // namespace

    void CDisplaySettings::Install()
    {
        using namespace salf::offset;
        if (!salf::BindSettings(salfBase) ||
            !DirectsTo(salfBase + DrawSettingsRowsCall, salfBase + BuildSettings) ||
            !DirectsTo(salfBase + InputSettingsRowsCall, salfBase + BuildSettings) ||
            !DirectsTo(salfBase + SettingsHelpCall, salfBase + SettingsHelp) ||
            !DirectsTo(salfBase + CycleSettingCall, salfBase + CycleSetting) ||
            !DirectsTo(salfBase + SettingValueCall, salfBase + SettingValue))
        {
            LogLine("DISPLAY unsupported SALF settings interface");
            return;
        }
        Branch(salfBase + DrawSettingsRowsCall, uintptr_t(&BuildRows), 0xe8);
        Branch(salfBase + InputSettingsRowsCall, uintptr_t(&BuildRows), 0xe8);
        Branch(salfBase + SettingsHelpCall, uintptr_t(&Help), 0xe8);
        Branch(salfBase + CycleSettingCall, uintptr_t(&Cycle), 0xe8);
    }
} // namespace stories::host::setup
