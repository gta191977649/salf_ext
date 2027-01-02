#include "Platform/SALF/Settings.h"
#include "Platform/SALF/Offsets.h"
#include "Platform/SA/Host.h"
#include "Core/FileMgr.h"
#include <cstddef>
#include <fstream>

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
        const tApi* ReadApi(HMODULE module)
        {
            if (!module)
                return nullptr;
            auto exported = reinterpret_cast<const tApi* const*>(GetProcAddress(module, "SalfApiExport"));
            if (!exported || !*exported || (*exported)->size < sizeof(tApi) || (*exported)->version != 1 ||
                !(*exported)->currentGame || !(*exported)->setSetting)
                return nullptr;
            return *exported;
        }
        int(__cdecl* getTrails)();
        void(__thiscall* cleanup)(void*);
        std::string SettingsPath()
        {
            if (CFileMgr::MultiInstance)
                return std::string(CFileMgr::Profile) + "\\SASR.ini";
            return std::string(CFileMgr::Lab) + "\\scripts\\SASR.ini";
        }
        CGraphicsSettings liberty(eStory::LCS), vice(eStory::VCS);
        bool debugMode = false;
        bool dirty = false;

        void __fastcall AfterSave(void* config, void*)
        {
            cleanup(config);
            SaveSettings();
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

    bool DebugMode()
    {
        return debugMode;
    }

    void SetDebugMode(bool enabled)
    {
        debugMode = enabled;
        dirty = true;
    }

    void SaveSettings()
    {
        if (!dirty)
            return;
        const auto path = SettingsPath();
        const auto stagingPath = path + ".tmp";
        std::ofstream file(stagingPath);
        file << "; San Andreas Stories Runtime\n[General]\nDebugMode = " << (debugMode ? "On" : "Off") << "\n\n";
        liberty.Write(file);
        vice.Write(file);
        file.close();
        if (!file || !MoveFileExA(stagingPath.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
        {
            host::LogLine("SETTINGS failed to save %s", path.c_str());
            return;
        }
        dirty = false;
    }

    bool Enabled(const char* key)
    {
        std::ifstream input(std::string(CFileMgr::Lab) + "\\scripts\\SALF.ini");
        std::string line;
        while (std::getline(input, line))
        {
            char name[64]{};
            int value;
            if (std::sscanf(line.c_str(), " %63[^ =\t] = %d", name, &value) == 2 && !_stricmp(name, key))
                return value != 0;
        }
        return true;
    }

    bool BindSettings(uintptr_t base)
    {
        auto config = SettingsPath();
        if (GetFileAttributesA(config.c_str()) == INVALID_FILE_ATTRIBUTES)
        {
            if (CFileMgr::MultiInstance)
                config = std::string(CFileMgr::Lab) + "\\scripts\\SASR.ini";
            else
                CopyFileA((config + ".default").c_str(), config.c_str(), TRUE);
        }
        char mode[16]{};
        GetPrivateProfileStringA("General", "DebugMode", "Off", mode, sizeof(mode), config.c_str());
        debugMode = !_stricmp(mode, "On");
        std::ifstream profiles(config);
        liberty.Read(profiles);
        profiles.clear();
        profiles.seekg(0);
        vice.Read(profiles);
        host::LogLine("GRAPHICS LCS=%s VCS=%s", liberty.Value(eGraphicsRow::Style),
                      vice.Value(eGraphicsRow::Style));
        if (!base || !host::DirectsTo(base + offset::GetTrails, base + offset::GetConfig))
            return false;
        api = ReadApi(reinterpret_cast<HMODULE>(base));
        if (!api)
            return false;
        getTrails = reinterpret_cast<decltype(getTrails)>(base + offset::GetTrails);
        // Flush SASR settings when SALF saves its own settings.
        if (host::DirectsTo(base + offset::SaveConfigCleanupCall, base + offset::ConfigCleanup))
        {
            cleanup = reinterpret_cast<decltype(cleanup)>(base + offset::ConfigCleanup);
            host::Branch(base + offset::SaveConfigCleanupCall, uintptr_t(&AfterSave), 0xe8);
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

    int CurrentGame()
    {
        // The public title query is independent of the optional save/settings pages.
        static const auto* titles = ReadApi(GetModuleHandleA("SALF.asi"));
        const auto* active = api ? api : titles;
        return active ? active->currentGame() : -1;
    }

    bool IsSanAndreas()
    {
        return api && api->currentGame() == 0;
    }
} // namespace stories::salf
