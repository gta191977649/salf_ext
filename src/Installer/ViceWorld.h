#pragma once
#include "Installer/IsoReader.h"

namespace stories::install
{
    class CViceWorld
    {
    public:
        static void Convert(CISOReader& disc, const fs::path& host, const fs::path& work,
                            const std::function<void()>& poll);
    };
} // namespace stories::install
