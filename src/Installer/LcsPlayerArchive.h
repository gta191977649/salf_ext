#pragma once
#include "Installer/Installer.h"

namespace stories::install
{
    class CLcsPlayerArchive
    {
    public:
        static void Convert(const fs::path& host, const fs::path& models, const fs::path& output,
                            const std::function<void()>& poll);
    };
} // namespace stories::install
