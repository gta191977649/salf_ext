#include "Renderer/PedLighting.h"
#include <algorithm>
#include <cmath>

namespace stories
{
    namespace
    {
        bool IsValidColour(const CPedLighting::Colour& colour)
        {
            return std::all_of(colour.begin(), colour.end(), [](float x) { return std::isfinite(x); });
        }

        int LightByte(float value)
        {
            return int(std::clamp(value, 0.f, 1.f) * 255.f);
        }
    } // namespace

    bool CPedLighting::Prepare(tLights& lights, std::size_t extraCount, eStory story, float contact,
                               const Colour& brightness)
    {
        if (!std::isfinite(contact) || contact < 0.f || !IsValidColour(brightness) ||
            extraCount > lights.m_Extra.size() || !IsValidColour(lights.m_Ambient) ||
            !IsValidColour(lights.m_Directional))
            return false;

        // VCS retains the three largest local light peaks, keeping earlier ties.
        // SA has already evaluated position, occlusion, distance and the cone.
        std::array<int, MaxExtraLights> peaks{};
        for (std::size_t i = 0; i < extraCount; ++i)
        {
            const auto& colour = lights.m_Extra[i];
            if (!IsValidColour(colour))
                return false;
            peaks[i] = LightByte(std::max({colour[0], colour[1], colour[2]}));
        }
        for (std::size_t i = 0; i < extraCount; ++i)
        {
            unsigned rank = 0;
            for (std::size_t j = 0; j < extraCount; ++j)
                if (peaks[j] > peaks[i] || (peaks[j] == peaks[i] && j < i))
                    ++rank;
            for (int c = 0; c < 3; ++c)
                lights.m_Extra[i][c] = rank < 3 ? LightByte(lights.m_Extra[i][c] * .5f) / 256.f : 0.f;
        }

        // SA scales the frame lights by surface brightness before adding the
        // display offset. Keep the independent shadow and local light terms.
        const float surface = .95f * contact + .05f;
        for (int c = 0; c < 3; ++c)
        {
            // SLUS-21423 0x184E68 and SLUS-21590 0x1A70B0 truncate before gain.
            const int ambient = LightByte((lights.m_Ambient[c] - brightness[c]) / surface);
            const int scaled = story == eStory::LCS ? ambient * 2 : ambient * 8 / 5;
            lights.m_Ambient[c] = std::min(255, scaled) / 256.f + brightness[c];
            // SA already applies 255/256 to its frame directional light.
            lights.m_Directional[c] =
                std::min(255, int(std::clamp(lights.m_Directional[c] / surface, 0.f, 1.f) * 256.f)) / 256.f;
        }
        return true;
    }
} // namespace stories
