#include "Renderer/Clouds.h"
#include "Renderer/Coronas.h"
#include "Platform/SA/Addresses.h"

namespace stories
{
    namespace
    {
        // SLUS-21590 ELF offsets 0x387180 and 0x387210. SLUS-21423 uses the
        // same layout at 0x38DB20 and 0x38DBB0, with the mask at 0x16BC80.
        constexpr CVector low[] = {{1.f, 0.f, 0.f},     {0.7f, -0.7f, 1.f},  {0.f, -1.f, 0.5f},
                                   {-0.7f, -0.7f, 0.f}, {-1.f, 0.f, 1.f},    {-0.7f, 0.7f, 0.3f},
                                   {0.f, 1.f, 0.9f},    {0.7f, 0.7f, 0.4f},  {0.8f, 0.4f, 1.3f},
                                   {-0.8f, 0.4f, 1.4f}, {0.4f, -0.8f, 1.2f}, {-0.4f, -0.8f, 1.7f}};
        constexpr CVector masked[] = {
            {0.f, 100.f, 2.f},     {60.f, 100.f, 1.f},    {72.f, 100.f, 0.f},   {48.f, 100.f, 0.3f},
            {21.f, 100.f, 0.7f},   {12.f, 100.f, 1.4f},   {9.f, 100.f, 1.7f},   {-3.f, 100.f, 0.24f},
            {-8.4f, 100.f, 0.7f},  {-18.f, 100.f, 1.3f},  {-15.f, 100.f, 1.6f}, {-36.f, 100.f, 1.f},
            {-40.f, 100.f, 1.2f},  {-48.f, 100.f, 0.3f},  {-60.f, 100.f, 0.7f}, {-24.f, 100.f, 1.4f},
            {100.f, -30.f, 0.f},   {100.f, 10.f, 0.1f},   {100.f, -25.f, 0.5f}, {100.f, -5.f, 0.4f},
            {100.f, 28.f, 0.55f},  {100.f, -10.f, 0.75f}, {100.f, 10.f, 1.f},   {100.f, 0.f, 1.4f},
            {100.f, 15.f, 1.7f},   {100.f, 40.f, 2.f},    {-30.f, -100.f, 2.f}, {-20.f, -100.f, 2.3f},
            {10.f, -100.f, 1.9f},  {30.f, -100.f, 2.4f},  {0.f, -100.f, 2.f},   {-100.f, -40.f, 2.f},
            {-100.f, -20.f, 1.5f}, {-100.f, 0.f, 1.2f},   {-100.f, 10.f, 1.7f}, {-100.f, 30.f, 1.5f},
            {-100.f, 35.f, 2.1f}};

        using RotateFn = void(__cdecl*)(CVector, float, float, u8, u8, u8, int16_t, float, float, u8);
        using GradientFn = void(__cdecl*)(CVector, float, float, u8, u8, u8, u8, u8, u8, float, float, float,
                                          float, u8);
        void Flush()
        {
            reinterpret_cast<void(__cdecl*)()>(sa::addr::FlushSpriteBuffer)();
        }
    } // namespace

    CClouds::tSunLight CClouds::SunLight(float dx, float dy, float roll, float cloudiness)
    {
        const float distance = std::sqrt(dx * dx + dy * dy);
        if (!(distance < 480.f))
            return {};
        const float strength = (1.f - distance / 480.f) * (1.f - cloudiness);
        tSunLight light{strength, 0.f, distance < 64.f, 0};
        if (distance < 213.f && strength > 0.f)
        {
            float bearing = std::atan2(dy, dx);
            if (bearing < 0.f)
                bearing += 6.2831855f;
            light.angle = 1.7f - bearing + roll;
            light.red = u8(strength * 200.f);
        }
        return light;
    }

    void CClouds::Update(float wind, float heading, float ticks)
    {
        if (!(ticks > 0.f))
            return;
        // SA measures game time in 50 Hz units. SkyGfx integrates the PS2 rates at 30 Hz.
        constexpr float step = 50.f / 30.f;
        m_fRotation += std::sin(heading - .85f) * wind * .001f * (ticks / step);
        m_fIndividual += unsigned((step * wind * .5f + .3f) * 60.f) * double(ticks) / step;
    }

    void CClouds::Render(const CTimeCycle::Row& time, float coverage) const
    {
        using namespace sa::addr;
        const float fog = *reinterpret_cast<const float*>(Foggyness);
        const float extra = *reinterpret_cast<const float*>(ExtraSunnyness);
        const u8 alpha = u8(160.f - 160.f * std::clamp(std::max(fog, extra), 0.f, 1.f));
        if (!alpha)
            return;
        const auto lens = CCoronas::SkyProjection();
        if (!(lens.x > 0.f && lens.y > 0.f))
            return;
        const auto camera = CCoronas::CameraPosition();
        const float roll = *reinterpret_cast<const float*>(CameraRoll);
        const float shade = 1.f - std::max({fog, coverage, extra});
        float unused;
        if (shade > 0.f)
        {
            for (unsigned layer = 0; layer < 3; ++layer)
            {
                CCoronas batch;
                if (!batch.Begin(0, false, m_apRasters[layer]))
                    continue;
                for (unsigned i = layer; i < std::size(low); i += 3)
                {
                    const auto v = low[i];
                    CVector p;
                    if (!CCoronas::Project({camera.x + 800 * v.x, camera.y + 800 * v.y, 40 + 60 * v.z}, p, unused,
                                           false))
                        continue;
                    const float rz = 1.f / p.z;
                    reinterpret_cast<RotateFn>(BufferedDimension)(p, lens.x * rz * 320, lens.y * rz * 40,
                                                                  u8(time[38] * shade), u8(time[39] * shade),
                                                                  u8(time[40] * shade), 255, rz, roll, 255);
                }
                Flush();
            }
        }
        const auto index = *reinterpret_cast<const u32*>(CurrentStoredValue) & 15u;
        const auto direction = reinterpret_cast<const CVector*>(VectorToSun)[index];
        CVector sun;
        const bool projected = CCoronas::Project(camera + direction * 150.f, sun, unused, true);
        const float sn = std::sin(float(m_fRotation)), cs = std::cos(float(m_fRotation));
        const float spin = (uint64_t(m_fIndividual + .5) & 0xffff) * (6.28f / 65536.f) + roll;
        struct tHighlight
        {
            CVector screen;
            tSunLight light;
        };
        tHighlight highlights[std::size(masked)];
        unsigned count = 0;
        {
            CCoronas batch;
            if (!batch.Begin(0, false, m_apRasters[4], true))
                return;
            for (const auto v : masked)
            {
                const float x = 2 * v.x, y = 2 * v.y;
                CVector p;
                if (!CCoronas::Project({camera.x + cs * x + sn * y, camera.y + sn * x - cs * y, 40 + 40 * v.z}, p,
                                       unused, false))
                    continue;
                const auto light = projected ? SunLight((p.x - sun.x) * 480 / lens.x, (p.y - sun.y) * 448 / lens.y,
                                                        roll, std::max(coverage, fog))
                                             : tSunLight{};
                if (light.blocked)
                    *reinterpret_cast<bool*>(SunBlockedByClouds) = true;
                if (light.red)
                    highlights[count++] = {p, light};
                auto colour = [&](int i, float target)
                { return u8(std::lerp(float(u8(time[i])), target, light.strength)); };
                const float rz = 1.f / p.z;
                reinterpret_cast<GradientFn>(BufferedTwoColours)(
                    p, lens.x * rz * 55, lens.y * rz * 55, colour(41, 255), colour(42, 190), colour(43, 190),
                    colour(44, 255), colour(45, 190), colour(46, 190), 0.f, -1.f, rz, spin, alpha);
            }
            Flush();
        }
        CCoronas batch;
        if (count && batch.Begin(0, false, m_apRasters[3]))
        {
            for (unsigned i = 0; i < count; ++i)
            {
                const auto& [p, light] = highlights[i];
                const float rz = 1.f / p.z;
                reinterpret_cast<RotateFn>(BufferedAspect)(p, lens.x * rz * 30, lens.y * rz * 30, light.red, 0, 0,
                                                           255, rz, light.angle, 255);
            }
            Flush();
        }
    }
} // namespace stories
