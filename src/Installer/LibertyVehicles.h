#pragma once
#include "Installer/StoryLights.h"
namespace stories::install
{
    class CLibertyVehicles
    {
    public:
        static void Convert(const fs::path& root, const fs::path& work, View game, CStoryLights& lights,
                            const std::function<void()>& poll);
    };
} // namespace stories::install
