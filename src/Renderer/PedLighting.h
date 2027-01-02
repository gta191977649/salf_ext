#pragma once
#include "Core/Story.h"
#include <array>
#include <cstddef>

namespace stories
{
    class CPedLighting
    {
    public:
        using Colour = std::array<float, 4>;
        static constexpr std::size_t MaxExtraLights = 6;

        struct tLights
        {
            Colour m_Ambient{}, m_Directional{};
            std::array<Colour, MaxExtraLights> m_Extra{};
        };

        static bool Prepare(tLights& lights, std::size_t extraCount, eStory story, float contact,
                            const Colour& brightness);
    };
} // namespace stories
