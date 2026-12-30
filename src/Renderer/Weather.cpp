#include "Core/GameResources.h"
#include "Installer/Overrides.h"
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
    void CWeather::Initialise(std::ostream& log, eStory story)
    {
        m_Story = story;
        if (story == eStory::VCS)
        {
            LoadWeather(ResourcePath("WEATHER"));
            m_State.old = m_State.next = m_aSequence[0];
        }
        else
        {
            // SLUS-21423 0x325538 samples the wind table at 0x39A2C0.
            m_aWind = {.25f, .7f, 1.f, 0.f, 0.f, 2.f, 0.f, 0.f};
        }
        LoadTimeCycle(VcsClimatePath(), story);
        log << "TIMECYC source=" << VcsClimatePath() << " rows=" << m_aTable.size()
            << " cycle=" << (story == eStory::VCS ? m_aSequence.size() : 0) << "\n";
        const auto other = story == eStory::VCS ? eStory::LCS : eStory::VCS;
        try
        {
            const auto path = install::TimeCyclePath(CFileMgr::Lab, other);
            auto foreign = std::make_unique<CTimeCycle>();
            foreign->LoadTimeCycle(path, other);
            m_Foreign = std::move(foreign);
            log << "TIMECYC alternate=" << path << "\n";
        }
        catch (const std::exception& error)
        {
            log << "TIMECYC alternate unavailable: " << error.what() << "\n";
        }
        m_Graphics = salf::Graphics(story).Resolve(bool(m_Foreign));
        log << std::flush;
    }

    eStory CWeather::Sky() const
    {
        return m_Graphics.m_Timecycle == eTimecycleSource::LCS ? eStory::LCS : eStory::VCS;
    }

    const CTimeCycle* CWeather::VisualTable() const
    {
        const auto source = m_Graphics.m_Timecycle;
        if ((source == eTimecycleSource::LCS) == (m_Story == eStory::LCS))
            return nullptr;
        return m_Foreign.get();
    }

    // Custom can mix Stories materials with native weather. Sample the final, live
    // CColourSet without feeding the converted values back into SA's timecycle.
    void CWeather::ReadHostColours(const Colours& c)
    {
        m_Current = {};
        auto& v = m_Current;
        for (int i = 0; i < 3; ++i)
        {
            v[i] = c.ambient[i] * 255.f;
            v[3 + i] = v[9 + i] = c.dynamic[i] * 255.f;
            v[12 + i] = c.illumination * 255.f;
            v[30 + i] = c.shadows[i];
            v[38 + i] = c.clouds[i];
            v[41 + i] = v[44 + i] = c.clouds[3 + i];
            v[47 + i] =
                std::clamp((c.post1[i] * c.post1[3] + c.post2[i] * c.post2[3]) / 255.f, 0.f, 255.f);
        }
        std::copy_n(c.sky, 6, v.begin() + 15);
        std::copy_n(c.sun, 6, v.begin() + 21);
        std::copy_n(c.water, 4, v.begin() + 50);
        v[27] = c.size * .1f;
        v[28] = c.sprites * .1f;
        v[29] = c.brightness * .1f;
        v[33] = c.clip;
        v[34] = c.fog;
        v[35] = float(c.highlight);
        v[36] = 20.f;
        v[37] = c.ground * .1f;
        v[54] = 40.f;
        v[55] = 2.f;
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

    float CWeather::Transition() const
    {
        if (m_Story == eStory::LCS)
            return std::clamp(*reinterpret_cast<const float*>(sa::addr::WeatherInterpolation), 0.f, 1.f);
        return HourFraction();
    }

    float CWeather::Wind() const
    {
        return std::lerp(m_aWind[m_State.old], m_aWind[m_State.next], Transition());
    }

    void CWeather::Apply(sa::CScriptEngine& sa, std::ostream& log)
    {
        unsigned ms = *reinterpret_cast<const u32*>(sa::addr::TimeInMilliseconds);
        int hour = *reinterpret_cast<const u8*>(sa::addr::ClockHours) % 24;
        const float f = HourFraction();
        const float dt = m_nLast ? std::min(100u, ms - m_nLast) * .001f : 0.f;
        m_nLast = ms;
        float transition = f;
        if (m_Story == eStory::LCS)
        {
            // The LCS adapter uses native SA weather commands. Observe them only.
            auto fromHost = [](uintptr_t address)
            {
                constexpr int map[] = {4, 0, 4, 0, 1, 0, 4, 1, 2, 3, 0, 4, 1, 4, 0, 1, 2, 4, 0, 1};
                auto id = *reinterpret_cast<const int16_t*>(address);
                return unsigned(id) < std::size(map) ? map[id] : 0;
            };
            m_State.old = fromHost(sa::addr::OldWeatherType);
            m_State.next = fromHost(sa::addr::NewWeatherType);
            transition = Transition();
            UpdatePalette(dt);
        }
        else
        {
            auto oldNext = m_State.next;
            Process(hour, dt);
            if (oldNext != m_State.next && m_State.forced < 0)
            {
                sa.ExecuteCommand(sa::COMMAND_FORCE_WEATHER_NOW, effects[m_State.next]);
                sa.ExecuteCommand(sa::COMMAND_RELEASE_WEATHER);
            }
        }
        const float underwater = std::clamp(*reinterpret_cast<const float*>(sa::addr::UnderWaterness), 0.f, 1.f);
        auto& c = *reinterpret_cast<Colours*>(sa::addr::CurrentColours);
        if (m_Graphics.m_Timecycle == eTimecycleSource::SA)
            ReadHostColours(c);
        else
            ApplyStoryColours(hour, f, underwater, transition, c);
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

    void CWeather::ApplyStoryColours(int hour, float f, float underwater, float transition, Colours& c)
    {
        const auto* source = VisualTable();
        m_Current = Sample(hour, f, underwater, source, transition);
        auto& v = m_Current;
        auto index = *reinterpret_cast<const u32*>(sa::addr::CurrentStoredValue) & 15u;
        auto light = SunDirection((hour + f) * 60.f, Sky());
        if (m_ExtraLight && m_fExtraBlend > 0.f)
        {
            const auto blended = light + (*m_ExtraLight - light) * std::clamp(m_fExtraBlend, 0.f, 1.f);
            const float length = blended.GetLength();
            light = length > .0001f ? blended * (1.f / length) : *m_ExtraLight;
        }
        reinterpret_cast<CVector*>(sa::addr::VectorToSun)[index] = light;
        if (m_Story == eStory::VCS)
        {
            auto weight = [&](int id)
            { return std::lerp(float(m_State.old == id), float(m_State.next == id), f); };
            float wet = weight(2) + weight(5);
            *reinterpret_cast<float*>(sa::addr::Wind) = Wind();
            *reinterpret_cast<float*>(sa::addr::Foggyness) = weight(3);
            *reinterpret_cast<float*>(sa::addr::ExtraSunnyness) = weight(4) + weight(7);
            *reinterpret_cast<float*>(sa::addr::WetRoads) = wet;
            *reinterpret_cast<float*>(sa::addr::Rain) =
                m_fExtraBlend > 0 ? 0.f : std::min(1.f - underwater, .5f * weight(2) + weight(5));
        }
        // Preserve the player's brightness correction from SA's native update.
        float ratio = 1;
        if (c.before[1] > .001f)
            ratio = std::clamp(c.ambient[1] / c.before[1], .2f, 3.f);
        auto rgb = [](float x) { return uint16_t(std::clamp(x + .5f, 0.f, 255.f)); };
        // SLUS-21423 0x1842A0 and 0x18431C select AmbBL/AmbObjBL
        // for scene lights. The sector draw at 0x200EA8 still reads Amb.
        const int ambient = m_Graphics.m_Timecycle == eTimecycleSource::LCS && m_Graphics.m_bTrails ? 6 : 0;
        for (int i = 0; i < 3; i++)
        {
            c.before[i] = v[ambient + i] / 255.f;
            c.ambient[i] = c.before[i] * ratio;
            c.dynamic[i] = v[ambient + i + 3] / 255.f;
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
        c.size = std::abs(v[27]);
        c.sprites = v[28];
        // Keep the VCSPC scale for other SA users such as vehicle lights. Entity
        // lights read the original VCS value from m_Current instead.
        const auto hostBrightness = [&](int index)
        {
            const auto& table = source && index < 6 * 24 ? source->m_aTable : m_aTable;
            return float(std::min(10, int(table[index][29] * 2.f)));
        };
        const auto hourly = [&](int weather)
        {
            return std::lerp(hostBrightness(weather * 24 + hour), hostBrightness(weather * 24 + (hour + 1) % 24),
                             f);
        };
        c.brightness = std::lerp(hourly(m_State.old), hourly(m_State.next), transition);
        if (m_nExtra >= 0 && m_nExtra < 24 && m_fExtraBlend > 0.f)
            c.brightness = std::lerp(c.brightness, hostBrightness(6 * 24 + m_nExtra), m_fExtraBlend);
        c.brightness = std::lerp(c.brightness, hourly(0), underwater);
        c.clip = std::lerp(v[33], c.clip, underwater);
        c.fog = std::lerp(v[34], c.fog, underwater);
        c.ground = v[37];
        c.post1[3] = c.post2[3] = v[54];
        c.highlight = int(v[35]);
        c.illumination = (v[12] + v[13] + v[14]) / 765.f;
    }

    void CWeather::Directional()
    {
        // SA computes a scalar directional light. VCS has three independent
        // channels. Retain SA's multiplier and light orientation.
        if (!m_bUpdated || m_Graphics.m_Timecycle == eTimecycleSource::SA)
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
