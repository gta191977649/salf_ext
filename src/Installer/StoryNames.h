#pragma once
#include "Core/General.h"
#include <utility>

namespace stories::install
{
    class CStoryNames
    {
    public:
        static std::string Lookup(u32 key);
        static std::string Vice(u32 key);
        static std::pair<u32, u32> Link(u32 key);
    };
} // namespace stories::install
