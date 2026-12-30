#pragma once
#include "Renderer/GraphicsSettings.h"

namespace stories::salf
{
    const CGraphicsSettings& Graphics(eStory game);
    bool CycleGraphics(eStory game, eGraphicsRow row, int delta);
    void SaveGraphics();
    bool BindSettings(uintptr_t base);
    bool TrailsEnabled();
    bool SetTrails(bool enabled);
    bool IsSanAndreas();
} // namespace stories::salf
