#pragma once
#include "Installer/IsoReader.h"

namespace stories::install
{
    struct tMissionPackFile
    {
        const char* name;
        View data;
    };

    extern const tMissionPackFile MissionPackFiles[3];
    void PrepareMissionPack(const fs::path& profile);
    void PrepareLcsBootstrap(const fs::path& profile, const fs::path& root);
} // namespace stories::install
