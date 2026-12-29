#include "Renderer/TimeCycle.h"
namespace stories
{
    CVector CTimeCycle::SunDirection(float minutes)
    {
        // SLUS-21590 remaps daylight in two quarter waves, slowing the sun at either horizon.
        constexpr float radians = .25f * .017453294f;
        if (minutes >= 360.f && minutes < 720.f)
            minutes = 360.f + 360.f * (1.f - std::cos((minutes - 360.f) * radians));
        else if (minutes >= 720.f && minutes < 1080.f)
            minutes = 720.f + 360.f * std::sin((minutes - 720.f) * radians);
        const float angle = minutes * radians;
        CVector direction{std::sin(angle), 1.f, .4f - std::cos(angle)};
        return direction * (1.f / direction.GetLength());
    }

    void CTimeCycle::LoadTimeCycle(const fs::path& path)
    {
        Require(fs::file_size(path) < 512 * 1024, "oversized timecyc.dat");
        std::ifstream in(path);
        std::string line;
        unsigned row = 0;
        while (std::getline(in, line))
        {
            auto comment = line.find("//");
            if (comment != std::string::npos)
                line.resize(comment);
            if (line.find_first_not_of(" \t\r") == std::string::npos)
                continue;
            Require(row < m_aTable.size(), "too many VCS timecycle rows");
            std::istringstream text(line);
            text.imbue(std::locale::classic());
            auto& v = m_aTable[row++];
            for (int i = 0; i < 56; i++)
            {
                float x = 0;
                Require(text >> x && std::isfinite(x) && x >= (i == 34 ? -32768.f : 0.f) &&
                            x <= ((i == 33 || i == 34) ? 32767.f : 255.f),
                        "invalid VCS timecycle value at row " + std::to_string(row));
                v[i] = x;
            }
            text >> std::ws;
            Require(text.eof() && v[33] > 0 && v[34] < v[33], "invalid VCS timecycle row");
        }
        Require(row == 192, "expected 8 x 24 timecycle rows");
    }

    void CTimeCycle::LoadWeather(const fs::path& path)
    {
        std::ifstream in(path, std::ios::binary);
        Require(in.read((char*)m_aSequence.data(), 512) && in.read((char*)m_aWind.data(), 32) && in.peek() == EOF,
                "weather.dat size");
        for (int w : m_aSequence)
            Require(IsValid(w) && w != 6, "invalid natural weather");
        for (float x : m_aWind)
            Require(std::isfinite(x) && x >= 0 && x <= 4, "invalid wind strength");
    }

    void CTimeCycle::Palette(int id, bool fade)
    {
        if (id >= 0)
            m_nExtra = id;
        m_bExtraOn = id >= 0;
        if (!fade)
            m_fExtraBlend = m_bExtraOn ? 1.f : 0.f;
    }

    void CTimeCycle::Force(int id, bool now)
    {
        Require(id == -1 || IsValid(id), "invalid VCS weather ID");
        m_State.forced = id;
        if (now && id >= 0)
            m_State.old = m_State.next = id;
    }

    void CTimeCycle::Process(int hour, float seconds)
    {
        if (m_State.hour < 0)
            m_State.hour = hour;
        if (m_State.hour != hour)
        {
            m_State.old = m_State.next;
            if (m_State.forced >= 0)
                m_State.next = m_State.forced;
            else
            {
                m_State.index = (m_State.index + 1) % 256;
                m_State.next = m_aSequence[m_State.index];
            }
            m_State.hour = hour;
        }
        m_fExtraBlend = std::clamp(m_fExtraBlend + (m_bExtraOn ? seconds : -seconds) * .5f, 0.f, 1.f);
        if (!m_bExtraOn && !m_fExtraBlend)
            m_nExtra = -1;
    }

    CTimeCycle::Row CTimeCycle::Sample(int hour, float fraction, float underwater) const
    {
        Row v{};
        for (unsigned field = 0; field < v.size(); field++)
        {
            auto channel = [&](int w)
            {
                return std::lerp(m_aTable[w * 24 + hour][field], m_aTable[w * 24 + (hour + 1) % 24][field],
                                 fraction);
            };
            v[field] = std::lerp(channel(m_State.old), channel(m_State.next), fraction);
        }
        if (m_nExtra >= 0 && m_nExtra < 24 && m_fExtraBlend > 0)
        {
            const auto& p = m_aTable[6 * 24 + m_nExtra];
            bool sky = p[15] || p[16] || p[17];
            for (int i = 0; i < 54; i++)
            {
                if (!sky && ((i >= 38 && i < 47) || i >= 50))
                    continue;
                v[i] = std::lerp(v[i], i >= 21 && i <= 27 ? 0.f : p[i], m_fExtraBlend);
            }
        }
        // VCSPC maps SA weather 20 to SUNNY_MIAMI and blends it after extra colours.
        if (underwater > 0.f)
        {
            const float blend = std::min(underwater, 1.f);
            for (unsigned i = 0; i < v.size(); ++i)
            {
                const float submerged = std::lerp(m_aTable[hour][i], m_aTable[(hour + 1) % 24][i], fraction);
                v[i] = std::lerp(v[i], submerged, blend);
            }
        }
        return v;
    }
} // namespace stories
