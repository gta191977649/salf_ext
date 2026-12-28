#pragma once
#include <cstdint>

namespace vcs::salf
{
    bool BindSettings(uintptr_t base);
    bool TrailsEnabled();
    bool SetTrails(bool enabled);
    bool IsSanAndreas();
    bool YPbPrEnabled();
    bool SetYPbPr(bool enabled);
    bool CanSaveYPbPr();
} // namespace vcs::salf
