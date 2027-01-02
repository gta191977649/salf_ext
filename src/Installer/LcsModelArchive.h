#pragma once
#include "Installer/AnpBank.h"
#include "Installer/Installer.h"

namespace stories::install
{
    class CLcsModelArchive
    {
        static Bytes Object(View mesh, u32 model, unsigned damage);

    public:
        static tBindPose Convert(CISOReader& disc, const fs::path& root, const std::function<void()>& poll);
    };
} // namespace stories::install
