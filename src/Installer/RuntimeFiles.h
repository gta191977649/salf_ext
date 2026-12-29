#pragma once
#include "Core/General.h"

namespace stories::install
{
    // Check the base package before mounting overlays. Return the number of indexed IMG entries.
    unsigned ValidateRuntimeFiles(const fs::path& root);
    void ValidateOverlay(const fs::path& root);
} // namespace stories::install
