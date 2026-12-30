#include "Platform/SALF/Settings.h"
#include "Platform/SALF/Offsets.h"
#include "Platform/SA/Host.h"
#include "Core/FileMgr.h"
#include <cstddef>
#include <cstdio>

namespace stories::salf
{
    namespace
    {
        // SalfApiExport points to a pointer to the versioned x86 function table.
        struct tApi
        {
            uint32_t size, version;
            void* reserved;
            int(__cdecl* currentGame)();
            std::byte other[0x168 - 0x10];
            int(__cdecl* setSetting)(int, int);
        };
        static_assert(offsetof(tApi, currentGame) == 0x0c && offsetof(tApi, setSetting) == 0x168);
        const tApi* api;
        int(__cdecl* getTrails)();
        void(__thiscall* cleanup)(void*);
        constexpr char configPath[] = VCS_LAB_ROOT "\\scripts\\SALF.ini";
        bool yCbCrCorrection = false;
        constexpr char graphicsPath[] = VCS_LAB_ROOT "\\scripts\\SALF.STORIES.ini";
        constexpr char stagingPath[] = VCS_LAB_ROOT "\\scripts\\SALF.STORIES.ini.tmp";
        CGraphicsSettings liberty(eStory::LCS), vice(eStory::VCS);
        bool dirty = false;

        int(__cdecl* displaySetting)(bool);

        void PreserveYCbCrCorrection()
        {
            if (!displaySetting || displaySetting(false) >= 0)
                return;
            if (auto* file = std::fopen(configPath, "a"))
            {
                std::fprintf(file,
                             "\n; Vice City Stories\n; PS2 Color Correction (0 = off, 1 = on).\n"
                             "VCS.YCbCrCorrection                = %d\n",
                             int(yCbCrCorrection));
                std::fclose(file);
            }
        }

        void __fastcall AfterSave(void* config, void*)
        {
            cleanup(config);
            PreserveYCbCrCorrection();
            SaveGraphics();
        }
    } // namespace

    const CGraphicsSettings& Graphics(eStory game)
    {
        return game == eStory::LCS ? liberty : vice;
    }

    bool CycleGraphics(eStory game, eGraphicsRow row, int delta)
    {
        auto& settings = game == eStory::LCS ? liberty : vice;
        if (!settings.Cycle(row, delta))
            return false;
        dirty = true;
        return true;
    }

    void SaveGraphics()
    {
        if (!dirty)
            return;
        std::ofstream file(stagingPath);
        liberty.Write(file);
        vice.Write(file);
        file.close();
        if (!file || !MoveFileExA(stagingPath, graphicsPath, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
        {
            host::LogLine("GRAPHICS failed to save %s", graphicsPath);
            return;
        }
        dirty = false;
    }

    bool BindSettings(uintptr_t base)
    {
        if (!base || !host::DirectsTo(base + offset::GetTrails, base + offset::GetConfig))
            return false;
        auto exported =
            reinterpret_cast<const tApi* const*>(GetProcAddress(reinterpret_cast<HMODULE>(base), "SalfApiExport"));
        if (!exported || !*exported || (*exported)->size < sizeof(tApi) || (*exported)->version != 1 ||
            !(*exported)->currentGame || !(*exported)->setSetting)
            return false;
        api = *exported;
        std::ifstream profiles(graphicsPath);
        liberty.Read(profiles);
        profiles.clear();
        profiles.seekg(0);
        vice.Read(profiles);
        host::LogLine("GRAPHICS LCS=%s VCS=%s", liberty.Value(eGraphicsRow::Style),
                      vice.Value(eGraphicsRow::Style));
        getTrails = reinterpret_cast<decltype(getTrails)>(base + offset::GetTrails);
        if (auto display = GetModuleHandleA("VCSDisplay.asi"))
            displaySetting =
                reinterpret_cast<decltype(displaySetting)>(GetProcAddress(display, "VcsDisplaySetting"));
        const int setting = displaySetting ? displaySetting(true) : -1;
        yCbCrCorrection = setting == 1;
        host::LogLine("DISPLAY VCS.YCbCrCorrection=%d source=%d", yCbCrCorrection, setting);
        // SALF serializes only its own keys on startup and when the settings page closes.
        if (host::DirectsTo(base + offset::SaveConfigCleanupCall, base + offset::ConfigCleanup))
        {
            cleanup = reinterpret_cast<decltype(cleanup)>(base + offset::ConfigCleanup);
            host::Branch(base + offset::SaveConfigCleanupCall, uintptr_t(&AfterSave), 0xe8);
            PreserveYCbCrCorrection();
        }
        return true;
    }

    bool TrailsEnabled()
    {
        return !api || getTrails() != 0;
    }

    bool SetTrails(bool enabled)
    {
        // SALF 1.0.0 global setting 4 invokes the title callback and saves SALF.ini.
        return api && api->setSetting(4, enabled) && TrailsEnabled() == enabled;
    }

    bool IsSanAndreas()
    {
        return api && api->currentGame() == 0;
    }
} // namespace stories::salf
