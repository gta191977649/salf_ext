#include "Platform/SA/Addresses.h"
#include "Platform/SALF/Settings.h"
#include "Renderer/Weather.h"
#include "Core/FileMgr.h"
#include <cmath>
#include <cstdlib>
#include <numbers>
#include <windows.h>
namespace stories
{
    void CWeather::Initialise(std::ostream& log)
    {
        auto root = fs::path(rootDir) / "data";
        LoadWeather(root / "weather.dat");
        LoadTimeCycle(VcsClimatePath());
        m_State.old = m_State.next = m_aSequence[0];
        log << "TIMECYC source=" << VcsClimatePath() << " rows=" << m_aTable.size()
            << " cycle=" << m_aSequence.size() << "\n"
            << std::flush;
    }

    void CWeather::Set(sa::CScriptEngine& sa, int id, bool now)
    {
        Force(id, now);
        if (id < 0)
            sa.ExecuteCommand(sa::COMMAND_RELEASE_WEATHER);
        else
            sa.ExecuteCommand(now ? sa::COMMAND_FORCE_WEATHER_NOW : sa::COMMAND_FORCE_WEATHER, effects[id]);
    }

    void CWeather::Restore(sa::CScriptEngine& sa)
    {
        if (!m_bStored)
            return;
        m_State = m_Saved;
        sa.ExecuteCommand(sa::COMMAND_FORCE_WEATHER_NOW, effects[m_State.next]);
        if (m_State.forced < 0)
            sa.ExecuteCommand(sa::COMMAND_RELEASE_WEATHER);
        else if (m_State.forced != m_State.next)
            sa.ExecuteCommand(sa::COMMAND_FORCE_WEATHER, effects[m_State.forced]);
    }

    void CWeather::SetDrunkEffect(int level)
    {
        m_nDrunkLevel = level;
        if (level)
        {
            // SLUS 0x167D78 chooses a new period on each oscillation.
            m_nDrunkStart = *reinterpret_cast<const u32*>(sa::addr::TimeInMilliseconds);
            m_nDrunkCycle = 8192 / level + std::rand() % (16384 / level - 8192 / level);
        }
    }

    float CWeather::HourFraction()
    {
        const int minute = *reinterpret_cast<const u8*>(sa::addr::ClockMinutes) % 60;
        const int second = std::min(59, int(*reinterpret_cast<const uint16_t*>(sa::addr::ClockSeconds)));
        return (minute + second / 60.f) / 60.f;
    }

    void CWeather::Apply(sa::CScriptEngine& sa, std::ostream& log)
    {
        unsigned ms = *reinterpret_cast<const u32*>(sa::addr::TimeInMilliseconds);
        int hour = *reinterpret_cast<const u8*>(sa::addr::ClockHours) % 24;
        const float f = HourFraction();
        auto oldNext = m_State.next;
        Process(hour, m_nLast ? std::min(100u, ms - m_nLast) * .001f : 0.f);
        m_nLast = ms;
        if (oldNext != m_State.next && m_State.forced < 0)
        {
            sa.ExecuteCommand(sa::COMMAND_FORCE_WEATHER_NOW, effects[m_State.next]);
            sa.ExecuteCommand(sa::COMMAND_RELEASE_WEATHER);
        }
        const float underwater = std::clamp(*reinterpret_cast<const float*>(sa::addr::UnderWaterness), 0.f, 1.f);
        m_Current = Sample(hour, f, underwater);
        auto& v = m_Current;
        if (!salf::TrailsEnabled())
            std::copy_n(v.begin(), 6, v.begin() + 6);
        auto index = *reinterpret_cast<const u32*>(sa::addr::CurrentStoredValue) & 15u;
        auto light = SunDirection((hour + f) * 60.f);
        if (m_ExtraLight && m_fExtraBlend > 0.f)
        {
            const auto blended = light + (*m_ExtraLight - light) * std::clamp(m_fExtraBlend, 0.f, 1.f);
            const float length = blended.GetLength();
            light = length > .0001f ? blended * (1.f / length) : *m_ExtraLight;
        }
        reinterpret_cast<CVector*>(sa::addr::VectorToSun)[index] = light;
        auto weight = [&](int id) { return std::lerp(float(m_State.old == id), float(m_State.next == id), f); };
        float wet = weight(2) + weight(5);
        *reinterpret_cast<float*>(sa::addr::Wind) = std::lerp(m_aWind[m_State.old], m_aWind[m_State.next], f);
        *reinterpret_cast<float*>(sa::addr::Foggyness) = weight(3);
        *reinterpret_cast<float*>(sa::addr::ExtraSunnyness) = weight(4) + weight(7);
        *reinterpret_cast<float*>(sa::addr::WetRoads) = wet;
        *reinterpret_cast<float*>(sa::addr::Rain) =
            m_fExtraBlend > 0 ? 0.f : std::min(1.f - underwater, .5f * weight(2) + weight(5));
        auto& c = *reinterpret_cast<Colours*>(sa::addr::CurrentColours);
        // Preserve the player's brightness correction from SA's native update.
        float ratio = 1;
        if (c.before[1] > .001f)
            ratio = std::clamp(c.ambient[1] / c.before[1], .2f, 3.f);
        auto rgb = [](float x) { return uint16_t(std::clamp(x + .5f, 0.f, 255.f)); };
        for (int i = 0; i < 3; i++)
        {
            c.before[i] = v[i] / 255.f;
            c.ambient[i] = c.before[i] * ratio;
            c.dynamic[i] = v[i + 3] / 255.f;
            c.shadows[i] = rgb(v[30 + i]);
            c.clouds[i] = rgb(v[38 + i]);
            c.clouds[i + 3] = rgb(v[44 + i]);
            c.post1[i] = 0;
            c.post2[i] = v[47 + i];
        }
        for (int i = 0; i < 6; i++)
        {
            // SA's sun reflection reads these colours even below the water plane.
            c.sky[i] = rgb(std::lerp(v[15 + i], v[50 + i % 3], underwater));
            c.sun[i] = rgb(v[21 + i] * (1.f - underwater));
        }
        for (int i = 0; i < 4; i++)
            c.water[i] = v[50 + i];
        c.size = v[27];
        c.sprites = v[28];
        // Keep the VCSPC scale for other SA users such as vehicle lights. Entity
        // lights read the original VCS value from m_Current instead.
        const auto hostBrightness = [&](int index) { return float(std::min(10, int(m_aTable[index][29] * 2.f))); };
        const auto hourly = [&](int weather)
        {
            return std::lerp(hostBrightness(weather * 24 + hour), hostBrightness(weather * 24 + (hour + 1) % 24),
                             f);
        };
        c.brightness = std::lerp(hourly(m_State.old), hourly(m_State.next), f);
        if (m_nExtra >= 0 && m_nExtra < 24 && m_fExtraBlend > 0.f)
            c.brightness = std::lerp(c.brightness, hostBrightness(6 * 24 + m_nExtra), m_fExtraBlend);
        c.brightness = std::lerp(c.brightness, hourly(0), underwater);
        c.clip = std::lerp(v[33], c.clip, underwater);
        c.fog = std::lerp(v[34], c.fog, underwater);
        c.ground = v[37];
        c.post1[3] = c.post2[3] = v[54];
        if (m_nDrunkLevel)
        {
            if (ms - m_nDrunkStart >= m_nDrunkCycle)
                SetDrunkEffect(m_nDrunkLevel);
            // Map the PS2 colour override to the second SA timecycle pass.
            const float phase = 2.f * std::numbers::pi_v<float> * (ms - m_nDrunkStart) / m_nDrunkCycle;
            const float centre = 255.f - m_nDrunkLevel * 12.f;
            const float offset = std::cos(phase) * m_nDrunkLevel * 10.f;
            c.post2[0] = std::clamp(centre + offset, 0.f, 255.f);
            c.post2[1] = std::clamp(centre - offset, 0.f, 255.f);
            c.post2[2] = 255.f;
        }
        c.highlight = int(v[35]);
        c.illumination = (v[12] + v[13] + v[14]) / 765.f;
        m_bUpdated = true;
        if (m_nPrevWeather != m_State.next || m_nPrevHour != hour || m_nPrevPalette != m_nExtra)
        {
            const int minute = *reinterpret_cast<const u8*>(sa::addr::ClockMinutes) % 60;
            log << "CLIMATE hour=" << hour << " minute=" << minute << " old=" << m_State.old
                << " next=" << m_State.next << " forced=" << m_State.forced << " palette=" << m_nExtra
                << " sky=" << c.sky[0] << "," << c.sky[1] << "," << c.sky[2] << " clip=" << c.clip
                << " fog=" << c.fog << "\n"
                << std::flush;
            m_nPrevWeather = m_State.next;
            m_nPrevHour = hour;
            m_nPrevPalette = m_nExtra;
        }
    }

    void CWeather::Directional()
    {
        // SA computes a scalar directional light. VCS has three independent
        // channels. Retain SA's multiplier and light orientation.
        if (!m_bUpdated)
            return;
        auto lamp = *reinterpret_cast<void**>(sa::addr::DirectionalLight);
        if (!lamp)
            return;
        float avg = (m_Current[12] + m_Current[13] + m_Current[14]) / 3;
        if (avg <= 0)
            return;
        auto color = reinterpret_cast<float*>(sa::addr::LightColour);
        float mult = color[0] / avg;
        for (int i = 0; i < 3; i++)
            color[i] = m_Current[12 + i] * mult;
        reinterpret_cast<void*(__cdecl*)(void*, const float*)>(sa::addr::LightSetColor)(lamp, color);
    }
} // namespace stories
