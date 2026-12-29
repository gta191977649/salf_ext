#include "Frontend/DisplaySettings.h"
#include "Frontend/SavePages.h"
#include "Platform/SALF/Offsets.h"
#include "Platform/SALF/Settings.h"

namespace stories::host::setup
{
    namespace
    {
        using namespace salf::offset;
        constexpr int graphics = 1, trails = 4, colourFilter = -2;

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
            if (!IsGraphicsPage() || count < 3 || count >= 16 || ids[count - 1] != -1 ||
                ids[count - 2] != trails || !salf::CanSaveYCbCrCorrection())
                return count;

            // Keep Back at its native anchor and inherit the switch layout and localized values.
            rows[count] = rows[count - 1];
            ids[count] = ids[count - 1];
            auto& filter = rows[count - 1];
            filter = rows[count - 2];
            filter.y += filter.y - rows[count - 3].y;
            filter.label = "PS2 Color Correction";
            filter.value = reinterpret_cast<const char*(__cdecl*)(int, int)>(salfBase + SettingValue)(
                trails, salf::YCbCrCorrectionEnabled());
            ids[count - 1] = colourFilter;
            return count + 1;
        }

        const char* __cdecl Help(const int* ids, int count)
        {
            const int selected = *reinterpret_cast<const int*>(salfBase + SettingsSelection);
            if (IsGraphicsPage() && selected >= 0 && selected < count)
            {
                if (ids[selected] == colourFilter)
                    return "Simulate PS2 analog video colors on a CRT.";
                if (ids[selected] == trails)
                    return "Enable motion trails for all games.";
            }
            return reinterpret_cast<decltype(&Help)>(salfBase + SettingsHelp)(ids, count);
        }

        bool __cdecl Cycle(int id, int delta)
        {
            if (id == colourFilter && IsGraphicsPage())
                return delta % 2 != 0 && salf::SetYCbCrCorrection(!salf::YCbCrCorrectionEnabled());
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
