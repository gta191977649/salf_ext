#include "Renderer/TimeCycle.h"
namespace stories
{
    CVector CTimeCycle::SunDirection(float minutes, eStory sky)
    {
        // SLUS-21423 0x1B86D0 uses the same daylight remap as SLUS-21590 with a lower orbit.
        constexpr float radians = .25f * .017453294f;
        if (minutes >= 360.f && minutes < 720.f)
            minutes = 360.f + 360.f * (1.f - std::cos((minutes - 360.f) * radians));
        else if (minutes >= 720.f && minutes < 1080.f)
            minutes = 720.f + 360.f * std::sin((minutes - 720.f) * radians);
        const float angle = minutes * radians;
        const float elevation = sky == eStory::LCS ? .2f : .4f;
        CVector direction{std::sin(angle), 1.f, elevation - std::cos(angle)};
        return direction * (1.f / direction.GetLength());
    }

    void CTimeCycle::LoadTimeCycle(const fs::path& path, eStory story)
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
            Require(row < m_aTable.size(), "too many timecycle rows");
            std::istringstream text(line);
            text.imbue(std::locale::classic());
            auto& v = m_aTable[row++];
            // SLUS-21423 exports 52 columns. Supply independent effect controls
            // for the four VCS-only fields without shifting ground, tint or water.
            const bool liberty = story == eStory::LCS;
            if (liberty)
            {
                v[35] = 128.f;
                // The LCS camera draws three displaced copies and one tint
                // (0x194178 -> 0x1D17D8). It has no VCS radiosity stage.
                v[36] = 0.f;
                // SLUS-21423 0x194178 supplies the quad alpha and displacement.
                v[54] = 64.f;
                v[55] = .188f;
            }
            for (int column = 0; column < (liberty ? 52 : 56); ++column)
            {
                const int i = column + (liberty && column >= 35 ? 2 : 0);
                float x = 0;
                const bool sun = liberty && i == 27;
                const float minimum = i == 34 ? -32768.f : sun ? -12.8f : 0.f;
                Require(text >> x && std::isfinite(x) && x >= minimum &&
                            x <= ((i == 33 || i == 34) ? 32767.f : 255.f),
                        "invalid timecycle value at row " + std::to_string(row));
                // Published LCS tables store the original byte as unsigned tenths.
                // SLUS-21423 0x1B7DE8 sign-extends each knot BEFORE interpolation.
                v[i] = sun && x >= 12.8f && x <= 25.5f ? x - 25.6f : x;
            }
            text >> std::ws;
            Require(text.eof() && v[33] > 0 && v[34] < v[33], "invalid timecycle row");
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
        UpdatePalette(seconds);
    }

    void CTimeCycle::UpdatePalette(float seconds)
    {
        m_fExtraBlend = std::clamp(m_fExtraBlend + (m_bExtraOn ? seconds : -seconds) * .5f, 0.f, 1.f);
        if (!m_bExtraOn && !m_fExtraBlend)
            m_nExtra = -1;
    }

    bool CTimeCycle::OverridesSky() const
    {
        // CColourSet::Interpolate treats a zero SkyTop triplet as "ignore sky".
        // The room still supplies lighting and post effects, even during fades.
        if (unsigned(m_nExtra) >= 24 || m_fExtraBlend <= 0.f)
            return false;
        const auto& row = m_aTable[6 * 24 + m_nExtra];
        return row[15] || row[16] || row[17];
    }

    CTimeCycle::Row CTimeCycle::Sample(int hour, float fraction, float underwater, const CTimeCycle* source,
                                       float transition) const
    {
        const auto& table = source ? source->m_aTable : m_aTable;
        if (transition < 0.f)
            transition = fraction;
        Row v{};
        for (unsigned field = 0; field < v.size(); field++)
        {
            auto channel = [&](int w)
            {
                // Weather 7 is title-specific. Scripted palettes also belong to the active game.
                const auto& rows = w == 7 || w == 6 ? m_aTable : table;
                return std::lerp(rows[w * 24 + hour][field], rows[w * 24 + (hour + 1) % 24][field], fraction);
            };
            v[field] = std::lerp(channel(m_State.old), channel(m_State.next), transition);
        }
        if (m_nExtra >= 0 && m_nExtra < 24 && m_fExtraBlend > 0)
        {
            const auto& p = m_aTable[6 * 24 + m_nExtra];
            const bool sky = OverridesSky();
            for (int i = 0; i < 54; i++)
            {
                if (!sky && ((i >= 15 && i <= 27) || (i >= 38 && i < 47) || i >= 50))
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
                const float submerged = std::lerp(table[hour][i], table[(hour + 1) % 24][i], fraction);
                v[i] = std::lerp(v[i], submerged, blend);
            }
        }
        return v;
    }
} // namespace stories
