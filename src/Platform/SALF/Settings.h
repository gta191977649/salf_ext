#pragma once
#include "Renderer/GraphicsSettings.h"

namespace stories::salf
{
    const CGraphicsSettings& Graphics(eStory game);
    bool CycleGraphics(eStory game, eGraphicsRow row, int delta);
    bool DebugMode();
    void SetDebugMode(bool enabled);
    void SaveSettings();
    bool BindSettings(uintptr_t base);
    bool Enabled(const char* key);
    bool TrailsEnabled();
    bool SetTrails(bool enabled);
    int CurrentGame();
    bool IsSanAndreas();
} // namespace stories::salf
