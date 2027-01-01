#pragma once
#include <array>
#include <cstdint>

namespace stories
{
    // Original SFX0 SDT indices, before packing the PC bank.
    struct tCollisionSounds
    {
        std::array<uint16_t, 35> impacts;
        std::array<uint16_t, 4> loops;
    };

    struct tScrape
    {
        int sound, frequency, volume;
    };

    class CSoundEffects
    {
    public:
        // The base SA-format bank has 400 slots. The auxiliary bank holds
        // front-end sounds followed by the six PS2 material banks.
        static constexpr int SurfaceBase = 400;
        static int Resolve(bool liberty, int slot, int id, const tCollisionSounds& collision, int feet = 0,
                           unsigned seed = 0);
        static bool Repeats(int slot, int id);
        static tScrape Scrape(bool liberty, unsigned surface, float speedSquared, bool starting);
        static int VehicleImpact(float impulse, bool pedestrian, int& volume);
    };
} // namespace stories
