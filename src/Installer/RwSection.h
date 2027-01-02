#pragma once
#include "Installer/IsoReader.h"

namespace stories::install
{
    struct tRwSection
    {
        u32 type;
        View raw;
        View body;
        static std::vector<tRwSection> Read(View bytes);
        static View Find(View bytes, u32 type);
    };
} // namespace stories::install
