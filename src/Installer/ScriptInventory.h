#pragma once
#include "Scripts/ScriptImage.h"
#include <functional>
#include <iosfwd>
namespace stories::install
{
    class CScriptInventory
    {
    public:
        static size_t Write(const scm::CScriptImage& image, std::ostream& output,
                            const std::function<void()>& poll, int segment = -2, bool fromHeader = true);
    };
} // namespace stories::install
