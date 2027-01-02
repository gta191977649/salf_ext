#pragma once
#include "Installer/ResourceDirectory.h"

namespace stories::install
{
    class CLcsModelDecoder
    {
    public:
        static Bytes Decode(Bytes source);
    };
} // namespace stories::install
