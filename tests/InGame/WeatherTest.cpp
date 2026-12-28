#include "Platform/SA/Addresses.h"
#include "Core/Game.h"
#include "Renderer/Coronas.h"
namespace vcs
{
    void CGame::ClimateProbe(unsigned ms)
    {
        constexpr unsigned end = 25;
        if (!m_pWorld->m_bHandedOff || m_nClimateStep >= end * 2 + 1)
            return;
        if (!m_nClimateStart)
            m_nClimateStart = ms;
        if (ms - m_nClimateStart < 4800 + m_nClimateStep * 450)
            return;
        auto& b = *m_pWorld;
        unsigned i = m_nClimateStep / 2;
        if (m_nClimateStep % 2 == 0)
        {
            if (i == end)
            {
                b.m_ScriptEngine.ExecuteCommand(sa::COMMAND_RESTORE_CAMERA_JUMPCUT);
                b.m_Weather.Restore(b.m_ScriptEngine);
                b.m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_TIME_OF_DAY, m_nSavedHour, m_nSavedMinute);
                ++m_nClimateStep;
                return;
            }
            if (i >= 10)
            {
                // Look across the water west of Fort Baxter. Keep the player and mission untouched.
                constexpr float heights[] = {14.f, 14.f, 7.f,  6.05f, 4.f,  9.f,  12.f, 12.f,
                                             14.f, 14.f, 17.f, 17.f,  19.f, 14.f, 25.5f};
                constexpr int minutes[] = {360,  360,  360, 360, 360, 360, 335, 395,
                                           1080, 1120, 360, 503, 360, 503, 360};
                static_assert(std::size(heights) == end - 10 && std::size(minutes) == end - 10);
                const int time = minutes[i - 10];
                CVector eye{-1880.f, -140.f, heights[i - 10]};
                // Look through the palms at the south side of Fort Baxter.
                if (i == 20 || i == 21)
                    eye = {-1596.f, -315.f, eye.z};
                else if (i == 22)
                    eye = {-1554.f, -308.f, eye.z};
                else if (i == 24)
                    eye = {-1553.f, -303.f, eye.z};
                auto direction = CTimeCycle::SunDirection(float(time));
                if (i == 11)
                    direction = {.25f, 1.f, .2f};
                else if (i >= 12 && i <= 15)
                    direction = {1.f, .25f, .03f};
                b.m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_TIME_OF_DAY, time / 60, time % 60);
                b.m_Weather.Set(b.m_ScriptEngine, i == 21 || i == 23 ? 0 : 4, true);
                b.m_Camera.Aim(b.m_ScriptEngine, {eye, eye + direction * 100.f});
                ++m_nClimateStep;
                return;
            }
            if (!i)
            {
                m_nSavedHour = *reinterpret_cast<u8*>(sa::addr::ClockHours);
                m_nSavedMinute = *reinterpret_cast<u8*>(sa::addr::ClockMinutes);
                b.m_Weather.m_Saved = b.m_Weather.m_State;
                b.m_Weather.m_bStored = true;
            }
            b.m_ScriptEngine.ExecuteCommand(sa::COMMAND_SET_TIME_OF_DAY, i == 8 ? 6 : i == 9 ? 23 : 12, 0);
            b.m_Weather.Set(b.m_ScriptEngine, i < 8 ? int(i) : 4, true);
        }
        else if (i >= 10)
        {
            const auto sun = m_SunIntensity;
            m_Output << "WATERLINE TEST shot=" << i << " cameraZ=" << CCoronas::CameraPosition().z
                     << " underwater=" << *reinterpret_cast<const float*>(sa::addr::UnderWaterness)
                     << " sun=" << *reinterpret_cast<const float*>(sa::addr::SunScreenX) << ","
                     << *reinterpret_cast<const float*>(sa::addr::SunScreenY)
                     << " postfx=" << m_PostEffects.FramesRendered() << " solarAlpha=" << int(sun.core) << ","
                     << int(sun.halo) << " masked=" << *reinterpret_cast<const bool*>(sa::addr::SunBlockedByClouds)
                     << " fov=" << *reinterpret_cast<const float*>(sa::addr::DrawFov)
                     << " aspect=" << *reinterpret_cast<const float*>(sa::addr::DrawAspectRatio) << "\n"
                     << std::flush;
            VcsSnapshot(630000 + i);
        }
        else
        {
            auto& c = *reinterpret_cast<const CWeather::Colours*>(sa::addr::CurrentColours);
            m_Output << "WEATHER TEST id=" << b.m_Weather.m_State.next << " h=" << b.m_Weather.m_State.hour
                     << " sky=" << c.sky[0] << "," << c.sky[1] << "," << c.sky[2] << " clip=" << c.clip
                     << " postfx=" << m_PostEffects.FramesRendered() << "\n"
                     << std::flush;
            VcsSnapshot(630000 + i);
        }
        m_nClimateStep++;
    }
} // namespace vcs
