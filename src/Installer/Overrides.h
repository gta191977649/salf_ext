#pragma once
#include "Installer/Installer.h"
namespace stories::install
{
    using Overrides = std::map<std::string, std::string>;
    using Folders = std::map<std::string, unsigned>;
    using Enumerate = void (*)(void (*)(void*, const char*, unsigned), void*);
    std::string Lower(std::string text);
    Folders GetOverrides();
    struct tOverrideEntry
    {
        u32 sector;
        uint16_t blocks, compressed;
        char name[24];
        std::string GetKey() const;
    };
    static_assert(sizeof(tOverrideEntry) == 32);
    bool IsMemberPath(const fs::path& game, const std::string& relative);
    Overrides Resolve(const fs::path& game, const Folders& folders);
    bool ChunkValid(const fs::path& path, const std::string& name);

    // Only changed archives get a private streaming image. Neither their original
    // directories nor the sector tables of the SA host archives are modified.
    bool OverlayArchive(const fs::path& base, const std::string& archive, const Overrides& choices,
                        Overrides& used, const std::function<void(const std::string&)>& warn);
    Overrides MountOverrides(const fs::path& base, const Overrides& choices,
                             const std::function<void(const std::string&)>& warn);
} // namespace stories::install
