#pragma once
#include "Installer/IsoReader.h"

namespace stories::install
{
    class CViceScenes
    {
    public:
        static void Convert(CISOReader& disc, const fs::path& work, View player, Bytes poses,
                            const std::function<void()>& poll);
    };
} // namespace stories::install
