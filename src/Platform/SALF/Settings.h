#pragma once
#include <cstdint>

namespace stories::salf
{
    bool BindSettings(uintptr_t base);
    bool TrailsEnabled();
    bool SetTrails(bool enabled);
    bool IsSanAndreas();
    bool YCbCrCorrectionEnabled();
    bool SetYCbCrCorrection(bool enabled);
    bool CanSaveYCbCrCorrection();
} // namespace stories::salf
