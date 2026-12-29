#pragma once
#include "Core/General.h"

namespace stories
{
    class CEntityLights
    {
    public:
        static float CoronaRadius(float radius, float spriteSize);
        static float PointChannel(float channel, float spriteBrightness);
        static u8 ShadowChannel(u8 channel, u8 strength);
    };
} // namespace stories
