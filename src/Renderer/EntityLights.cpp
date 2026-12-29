#include "Renderer/EntityLights.h"

namespace stories
{
    float CEntityLights::CoronaRadius(float radius, float spriteSize)
    {
        // SLUS-21590 0x27DD80 treats negative radii as fixed sprite sizes.
        return radius > 0.f ? radius * spriteSize : -radius;
    }

    float CEntityLights::PointChannel(float channel, float spriteBrightness)
    {
        // The caller has already normalized the model channel by 256.
        return channel * spriteBrightness;
    }

    u8 CEntityLights::ShadowChannel(u8 channel, u8 strength)
    {
        // SLUS-21590 0x32E750 saturates before 0x389338 packs the GS vertex.
        const auto colour = u8(std::min(255.f, channel * (strength * 6.3f) / 256.f));
        // Additive shadows use ONE/ONE. Translate GS modulation (/128) to D3D9 (/255).
        return u8(((colour >> 2) * 255 + 64) / 128);
    }
} // namespace stories
