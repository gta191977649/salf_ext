#pragma once
#include "Installer/IsoReader.h"

namespace stories::install
{
    class CViceActors
    {
    public:
        static void Convert(CISOReader& disc, const fs::path& host, const fs::path& work,
                            const std::function<void()>& poll);
        static void Write(const fs::path& path, View data);
        static std::string Lower(std::string name);
    };
} // namespace stories::install
