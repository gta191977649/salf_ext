#include "Renderer/PedLighting.h"
#include <cassert>
#include <limits>

void TestPedLighting()
{
    using stories::CPedLighting;
    using Colour = CPedLighting::Colour;
    CPedLighting::tLights lights{};
    // SkyGfx-VCS PedAudit sample, with SA's directional light already scaled.
    lights.m_Ambient = {79.35f / 255, 74.75f / 255, 70.15f / 255, .5f};
    lights.m_Directional = {81.f / 256, 78.f / 256, 83.f / 256, 1.f};
    assert(CPedLighting::Prepare(lights, 0));
    assert((lights.m_Ambient == Colour{126.f / 256, 118.f / 256, 112.f / 256, .5f}));
    constexpr int white[] = {103, 98, 97};
    for (int i = 0; i < 3; ++i)
        assert(int(128 * (lights.m_Ambient[i] + lights.m_Directional[i])) == white[i]);

    lights.m_Ambient = {1.f, -1.f, 2.f, 1.f};
    lights.m_Directional = {.249f, 1.f, -1.f, .75f};
    auto& extra = lights.m_Extra;
    extra[0] = {.5f, .25f, 0.f, 1.f};
    extra[1] = {0.f, 0.f, 1.f, 1.f};
    extra[2] = {0.f, .5f, .5f, .25f};
    extra[3] = {0.f, .75f, 0.f, 1.f};
    extra[4] = {0.f, 1.f, 1.f, 1.f};
    assert(CPedLighting::Prepare(lights, 4));
    assert((lights.m_Ambient == Colour{255.f / 256, 0.f, 255.f / 256, 1.f}));
    assert((lights.m_Directional == Colour{63.f / 256, 255.f / 256, 0.f, .75f}));
    assert((extra[0] == Colour{63.f / 256, 31.f / 256, 0.f, 1.f}));
    assert(extra[1][2] == 127.f / 256);
    assert((extra[2] == Colour{0.f, 0.f, 0.f, .25f}));
    assert(extra[3][1] == 95.f / 256);
    assert((extra[4] == Colour{0.f, 1.f, 1.f, 1.f}));

    // Reject malformed host lights without modifying any earlier channels.
    const auto saved = lights;
    assert(!CPedLighting::Prepare(lights, extra.size() + 1));
    extra.back()[2] = std::numeric_limits<float>::quiet_NaN();
    assert(!CPedLighting::Prepare(lights, extra.size()));
    assert(lights.m_Ambient == saved.m_Ambient && extra.front() == saved.m_Extra.front());
}
