#include "Renderer/WaterLevel.h"
#include <algorithm>
#include <array>
#include <cassert>
#include <cmath>
#include <cstdio>

void TestPedLighting();

namespace
{
    void TestWater()
    {
        using stories::CWaterLevel;
        // Reproduce SA's camera test across the surface, including both render thresholds.
        for (float eye : {5.3f, 5.92f, 5.99f, 6.f, 6.05f, 6.57f, 6.7f})
        {
            const auto immersion = [](float depth) { return std::clamp(.5f + depth / 1.2f, 0.f, 1.f); };
            const float expected = immersion(6.f - eye);
            for (int i = -100; i <= 100; ++i)
            {
                const float probe = eye + .4f * (i / 100.f);
                const float level = CWaterLevel::CameraWaterHeight(6.f, eye, probe);
                const float actual = immersion(level - probe);
                assert(std::abs(actual - expected) < 1.e-5f);
                assert((actual > 0.f) == (expected > 0.f));
                assert((actual >= .535f) == (expected >= .535f));
            }
        }
        std::puts("PASS water camera immersion and draw order across 7 heights and 201 pitch samples");
        assert(CWaterLevel::GetWaterAlpha(120, 15.f) == 200);
        assert(CWaterLevel::GetWaterAlpha(120, 25.f) == 227);
        assert(CWaterLevel::GetWaterAlpha(120, 35.f) == 255);
        assert(CWaterLevel::GetBlendAlpha(200) == 199);
        assert(CWaterLevel::GetBlendAlpha(227) == 225);
        assert(CWaterLevel::GetBlendAlpha(255) == 253);

        stories::CTimeCycle::Row row{};
        row[50] = 43.5f;
        row[51] = 102.f;
        row[52] = 135.f;
        CWaterLevel water;
        for (unsigned input = 0; input < 256; ++input)
        {
            row[53] = float(input);
            unsigned prior = 0;
            for (int step = -4; step <= 160; ++step)
            {
                water.SetWaterColour(row, step * .25f);
                unsigned alpha = water.m_nAlpha;
                assert(alpha >= prior && alpha >= input && alpha >= 200);
                prior = alpha;
                unsigned second = alpha / 2;
                unsigned first = 256 * second / (256 - second);
                std::array<CWaterLevel::tVertex, 3> vertices{};
                vertices[0].colour = first << 24;
                vertices[1].colour = second << 24;
                vertices[2].colour = 0x22123456;
                vertices[0].position[2] = 6.f;
                vertices[1].v = .375f;
                assert(water.Shade(vertices) == 2);
                assert((vertices[0].colour & 0xffffff) == 0x2b6687);
                assert((vertices[1].colour & 0xffffff) == 0x2b6687);
                assert(vertices[0].position[2] == 6.f && vertices[1].v == .375f);
                assert(vertices[2].colour == 0x22123456);
                unsigned a = vertices[0].colour >> 24, b = vertices[1].colour >> 24;
                assert(b + (a * (255 - b) + 127) / 255 == CWaterLevel::GetBlendAlpha(uint8_t(alpha)));
            }
        }
        std::puts("PASS water: 256 alpha inputs, 165 heights, two-layer opacity, colour, geometry and edge fades");

        // SLUS-21423, sunny noon. The table supplies alpha 80 but the draw submits 255.
        row[50] = 100.f;
        row[51] = 108.f;
        row[52] = 123.f;
        row[53] = 80.f;
        water.UpdateLiberty(row, {0, 0, 11}, .25f, 1024);
        assert(water.m_nAlpha == 255);
        const auto crest = water.LibertyWave(0, 0);
        assert(std::abs(crest - .375f) < 1.e-5f);
        assert(water.LibertyWave(-32, 32) == crest);
        assert(water.LibertyWave(2, 0) != water.LibertyWave(2, 2));
        std::array<CWaterLevel::tVertex, 4> sea{};
        sea[0].colour = sea[1].colour = 252u << 24;
        sea[1].position[0] = 160;
        sea[2].colour = 127u << 24;
        sea[3].colour = 33u << 24;
        assert(water.ShadeLiberty(sea, false) == 3);
        assert(sea[0].colour == 0xff646c7a && sea[0].position[2] == crest);
        assert(sea[1].position[2] == 0 && sea[1].u == 5);
        assert(water.IsDetail(sea[2]) && sea[3].colour >> 24 == 33);
        water.ShadeLiberty(sea, true);
        assert(sea[0].colour >> 24 == 255 && sea[1].colour >> 24 == 0);
        assert(sea[0].position[2] == crest);
        water.UpdateLiberty(row, {}, .25f, 1057);
        sea[0] = {};
        water.ShadeLiberty({sea.data(), 1}, false);
        assert(std::abs(sea[0].u - .99f * .000725f) < 1.e-7f && sea[0].u == sea[0].v);
        water.UpdateLiberty(row, {}, 1.f, 5120);
        assert(std::abs(water.LibertyWave(0, 0) - .75f) < 1.e-5f);
        std::puts("PASS LCS opaque surface, periodic wave grid, UV scroll and reflection range");
    }
} // namespace

int main()
{
    TestWater();
    TestPedLighting();
    std::puts("PASS player lighting, local light ranking and input guards");
}
