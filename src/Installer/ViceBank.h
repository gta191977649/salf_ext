#pragma once
#include "Installer/StoryPackage.h"
namespace stories::install
{
    class CViceBank
    {
        static void Rider(Bytes& bank);

    public:
        static void Convert(const fs::path& root, const fs::path& work, package::Aliases aliases,
                            const std::function<void()>& poll);
    };
} // namespace stories::install
