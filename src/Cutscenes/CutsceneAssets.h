#pragma once
#include "Core/General.h"
namespace stories
{
    struct tCutsceneAssets
    {
        std::string key, folder, block;
        int area = 0;
        unsigned frames = 0, count = 0;
    };
    std::vector<tCutsceneAssets> ReadCutsceneIndex(const fs::path& data);
    tCutsceneAssets GetCutsceneAssets(const std::string& key);
} // namespace stories
