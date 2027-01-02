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

        constexpr int debugRow = -2, firstStoryRow = -10;
        constexpr int storyCount = int(eGraphicsRow::Count);
        constexpr int options = 33;
        struct tMenuPage
        {
            char title[8];
            u8 previous, parentRow;
            tSaveMenuEntry entries[12];
        };
        static_assert(sizeof(tMenuPage) == 226);
        auto& page = reinterpret_cast<tMenuPage*>(sa::addr::MenuScreens)[options];
        tMenuPage saved{};
        int nativeRow = -1;
        bool opened = false;
        bool nativeSlots = false;
        eStory profileTitle = eStory::VCS;
        char captions[storyCount + 1][96]{};
        using tLookup = const char*(__thiscall*)(void*, const char*);
        tLookup heading, entry;

        const char* __fastcall MenuText(void* self, void*, const char* key)
        {
            if (!strcmp(key, "SASROPT"))
                return "STORIES SETTINGS";
            if (opened && !strncmp(key, "SASROW", 6) && key[6] >= '0' && key[6] <= '0' + storyCount)
            {
                const int index = key[6] - '0';
                if (!index)
                    return profileTitle == eStory::VCS ? "GAME   VICE CITY STORIES"
                                                       : "GAME   LIBERTY CITY STORIES";
                const auto& profile = salf::Graphics(profileTitle);
                const auto option = eGraphicsRow(index - 1);
                snprintf(captions[index], sizeof captions[index], "%s    %s", profile.Label(option),
                         profile.Value(option));
                return captions[index];
            }
            return entry(self, key);
        }

        const char* __fastcall Heading(void* self, void*, const char* key)
        {
            if (opened && screen == options)
                return "STORIES SETTINGS";
            if (nativeSlots && (screen == 9 || screen == 10 || screen == 16))
            {
                const char* title = Slots().m_nPage ? (Slots().m_Story == eStory::LCS ? "LCS" : "VCS") : "SA";
                static char label[96];
                snprintf(label, sizeof label, "%s  %s", heading(self, key), title);
                return label;
            }
            return heading(self, key);
        }

        void InstallNative()
        {
            if (!Matches(sa::addr::MenuHeadingText, "\xe8") || !Matches(sa::addr::MenuEntryText, "\xe8") ||
                memcmp(page.title, "FET_OPT", 8))
            {
                LogLine("DISPLAY options page=%.8s heading=%x entry=%x", page.title,
                        *reinterpret_cast<u8*>(sa::addr::MenuHeadingText),
                        *reinterpret_cast<u8*>(sa::addr::MenuEntryText));
                return;
            }
            entry = reinterpret_cast<tLookup>(OriginalCall(sa::addr::MenuEntryText, sa::addr::GetText));
            for (int i = 1; i < 11; ++i)
            {
                auto& item = page.entries[i];
                if (item.action != 2 || page.entries[i + 1].action)
                    continue;
                page.entries[i + 1] = item;
                item = page.entries[0];
                item.x = item.y = 0;
                item.target = options;
                memcpy(item.key, "SASROPT", 8);
                nativeRow = i;
                Branch(sa::addr::MenuEntryText, uintptr_t(&MenuText), 0xe8);
                LogLine("DISPLAY STORIES SETTINGS row=%d", i);
                return;
            }
        }

        void CloseSettings()
        {
            page = saved;
            opened = false;
            salf::SaveSettings();
            if (screen == options)
                row = nativeRow;
        }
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
            // SALF 1.0.0 uses a negative category for the root. Action 0 cycles a
            // value, 1 opens a category and 2 goes back. Both paths use this list.
            if (*reinterpret_cast<const int*>(salfBase + SettingsCategory) < 0 && count >= 3 && count < 16 &&
                ids[count - 1] == -1 && rows[count - 1].action == 2)
            {
                rows[count] = rows[count - 1];
                ids[count] = -1;
                auto& toggle = rows[count - 1];
                toggle = rows[count - 2];
                toggle.y += rows[1].y - rows[0].y;
                toggle.action = 0;
                toggle.label = "DEBUG MODE";
                toggle.value = debug::CDebugMenu::Enabled() ? "ON" : "OFF";
                ids[count - 1] = debugRow;
                return count + 1;
            }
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
            if (selected >= 0 && selected < count && ids[selected] == debugRow)
                return "Show FPS and debug messages in Stories and enable the F10 console.";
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
            if (id == debugRow)
            {
                const auto& game = Current();
                debug::CDebugMenu::SetEnabled(!debug::CDebugMenu::Enabled(), game ? &game->m_View : nullptr);
                return true;
            }
            if ((selected || lcsSelected) && IsGraphicsPage() && id <= firstStoryRow &&
                id > firstStoryRow - storyCount)
                return salf::CycleGraphics(ActiveStory(), eGraphicsRow(firstStoryRow - id), delta);
            return reinterpret_cast<decltype(&Cycle)>(salfBase + CycleSetting)(id, delta);
        }
    } // namespace

    bool CDisplaySettings::HasNativePage()
    {
        return nativeRow >= 0;
    }

    void CDisplaySettings::Update()
    {
        if (opened && (screen != options || !menu[0x5c]))
            CloseSettings();
    }

    bool CDisplaySettings::Option(int direction, int accept)
    {
        if (screen != options || !HasNativePage())
            return false;
        if (!opened)
        {
            if (row != nativeRow)
                return false;
            if (direction || !accept)
                return true;
            saved = page;
            profileTitle = ActiveStory();
            page = {};
            memcpy(page.title, "SASROPT", 8);
            page.previous = saved.previous;
            page.parentRow = u8(nativeRow);
            for (int i = 0; i <= storyCount; ++i)
            {
                auto& item = page.entries[i];
                item = saved.entries[0];
                item.x = 320;
                item.y = short(108 + 27 * i);
                item.target = options;
                snprintf(item.key, sizeof item.key, "SASROW%d", i);
            }
            page.entries[storyCount + 1] = saved.entries[nativeRow + 1];
            row = 0;
            opened = true;
            return true;
        }
        if (direction || accept)
        {
            if (!row)
                profileTitle = profileTitle == eStory::VCS ? eStory::LCS : eStory::VCS;
            else if (row > 0 && row <= storyCount)
            {
                if (salf::CycleGraphics(profileTitle, eGraphicsRow(row - 1), direction < 0 ? -1 : 1))
                    salf::SaveSettings();
            }
            else if (accept)
                CloseSettings();
        }
        return true;
    }

    void CDisplaySettings::Install()
    {
        using namespace salf::offset;
        nativeSlots = !salfBase || !salf::Enabled("SavePages");
        if (nativeSlots || !salfBase || !salf::Enabled("SettingsMenu"))
        {
            heading = reinterpret_cast<tLookup>(OriginalCall(sa::addr::MenuHeadingText, sa::addr::GetText));
            Branch(sa::addr::MenuHeadingText, uintptr_t(&Heading), 0xe8);
        }
        if (!salf::BindSettings(salfBase) || !salf::Enabled("SettingsMenu") ||
            !DirectsTo(salfBase + DrawSettingsRowsCall, salfBase + BuildSettings) ||
            !DirectsTo(salfBase + InputSettingsRowsCall, salfBase + BuildSettings) ||
            !DirectsTo(salfBase + SettingsHelpCall, salfBase + SettingsHelp) ||
            !DirectsTo(salfBase + CycleSettingCall, salfBase + CycleSetting) ||
            !DirectsTo(salfBase + SettingValueCall, salfBase + SettingValue))
        {
            InstallNative();
            if (!HasNativePage())
                LogLine("DISPLAY no compatible settings menu");
            return;
        }
        Branch(salfBase + DrawSettingsRowsCall, uintptr_t(&BuildRows), 0xe8);
        Branch(salfBase + InputSettingsRowsCall, uintptr_t(&BuildRows), 0xe8);
        Branch(salfBase + SettingsHelpCall, uintptr_t(&Help), 0xe8);
        Branch(salfBase + CycleSettingCall, uintptr_t(&Cycle), 0xe8);
    }
} // namespace stories::host::setup
