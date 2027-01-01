#include "Renderer/GraphicsSettings.h"
#include <string_view>

namespace stories
{
    namespace
    {
        constexpr const char* styles[] = {"LCS-PS2", "LCS-PSP", "VCS-PS2", "VCS-PSP", "SA-PC", "Custom"};
        constexpr const char* vehicles[] = {"LCS", "VCS", "SA-PC"};
        constexpr const char* cycles[] = {"LCS", "VCS", "SA"};
        constexpr const char* filters[] = {"Off", "Leeds PS2", "Leeds PSP", "SA-PC"};
        constexpr const char* switches[] = {"Off", "On"};
        struct tChoice
        {
            const char* label;
            const char* key;
            const char* const* names;
            int count;
        };
        constexpr tChoice rows[] = {{"Visual-Style", "VisualStyle", styles, 6},
                                    {"Rendering-Pipeline", "BuildingPipe", styles, 5},
                                    {"Vehicle Pipeline", "VehiclePipe", vehicles, 3},
                                    {"Timecycle", "Timecycle", cycles, 3},
                                    {"Trails", "Trails", switches, 2},
                                    {"Blur", "Blur", switches, 2},
                                    {"Color Filter", "ColorFilter", filters, 4},
                                    {"PS2 Color Correction", "YCbCrCorrection", switches, 2}};
        static_assert(std::size(rows) == unsigned(eGraphicsRow::Count));

        unsigned Get(const tGraphicsOptions& o, eGraphicsRow row)
        {
            switch (row)
            {
            case eGraphicsRow::Buildings:
                return unsigned(o.m_Buildings);
            case eGraphicsRow::Vehicles:
                return unsigned(o.m_Vehicles);
            case eGraphicsRow::Timecycle:
                return unsigned(o.m_Timecycle);
            case eGraphicsRow::Trails:
                return o.m_bTrails;
            case eGraphicsRow::Blur:
                return o.m_bBlur;
            case eGraphicsRow::Filter:
                return unsigned(o.m_Filter);
            case eGraphicsRow::Correction:
                return o.m_bCorrection;
            default:
                return 0;
            }
        }
        void Set(tGraphicsOptions& o, eGraphicsRow row, int value)
        {
            switch (row)
            {
            case eGraphicsRow::Buildings:
                o.m_Buildings = eVisualStyle(value);
                break;
            case eGraphicsRow::Vehicles:
                o.m_Vehicles = eVehiclePipe(value);
                break;
            case eGraphicsRow::Timecycle:
                o.m_Timecycle = eTimecycleSource(value);
                break;
            case eGraphicsRow::Trails:
                o.m_bTrails = value != 0;
                break;
            case eGraphicsRow::Blur:
                o.m_bBlur = value != 0;
                break;
            case eGraphicsRow::Filter:
                o.m_Filter = eColourFilter(value);
                break;
            case eGraphicsRow::Correction:
                o.m_bCorrection = value != 0;
                break;
            default:
                break;
            }
        }
        const char* Section(eStory game)
        {
            return game == eStory::LCS ? "[LCS]" : "[VCS]";
        }
    } // namespace

    bool tGraphicsOptions::UsesFrameHistory(eStory story) const
    {
        return story == eStory::LCS ? m_bTrails : m_bBlur;
    }

    tGraphicsOptions CGraphicsSettings::Preset(eVisualStyle style)
    {
        using enum eVisualStyle;
        const bool psp = style == LcsPSP || style == VcsPSP;
        const bool lcs = style == LcsPS2 || style == LcsPSP;
        if (style == SaPC)
            return {SaPC, eVehiclePipe::SaPC, eTimecycleSource::SA, false, false, eColourFilter::SaPC, false};
        return {style,
                lcs ? eVehiclePipe::LCS : eVehiclePipe::VCS,
                lcs ? eTimecycleSource::LCS : eTimecycleSource::VCS,
                !psp,
                !psp && !lcs,
                psp ? eColourFilter::LeedsPSP : eColourFilter::LeedsPS2,
                false};
    }

    CGraphicsSettings::CGraphicsSettings(eStory game)
        : m_Game(game), m_Style(game == eStory::LCS ? eVisualStyle::LcsPS2 : eVisualStyle::VcsPS2),
          m_Current(Preset(m_Style)), m_Custom(m_Current)
    {
    }

    void CGraphicsSettings::Select(eVisualStyle style)
    {
        m_Style = style;
        m_Current = style == eVisualStyle::Custom ? m_Custom : Preset(style);
        // VCS keeps its combined Blur control even with the alternate PS2 style.
        if (m_Game == eStory::VCS && style == eVisualStyle::LcsPS2)
            m_Current.m_bBlur = true;
    }

    const char* CGraphicsSettings::Name(eVisualStyle style)
    {
        return styles[unsigned(style)];
    }
    const char* CGraphicsSettings::Label(eGraphicsRow row)
    {
        return rows[unsigned(row)].label;
    }
    const tGraphicsOptions& CGraphicsSettings::Options() const
    {
        return m_Current;
    }
    tGraphicsOptions CGraphicsSettings::Resolve(bool alternateAvailable) const
    {
        auto effective = m_Current;
        if (!alternateAvailable && effective.m_Timecycle != eTimecycleSource::SA)
            effective.m_Timecycle = m_Game == eStory::LCS ? eTimecycleSource::LCS : eTimecycleSource::VCS;
        return effective;
    }

    eVisualStyle CGraphicsSettings::Style() const
    {
        return m_Style;
    }
    const char* CGraphicsSettings::Value(eGraphicsRow row) const
    {
        return row == eGraphicsRow::Style ? Name(m_Style) : rows[unsigned(row)].names[Get(m_Current, row)];
    }

    bool CGraphicsSettings::Cycle(eGraphicsRow row, int delta)
    {
        if (unsigned(row) >= std::size(rows))
            return false;
        const int count = rows[unsigned(row)].count;
        if (delta % count == 0)
            return false;
        const int old = row == eGraphicsRow::Style ? int(m_Style) : int(Get(m_Current, row));
        const int value = (old + delta % count + count) % count;
        if (row == eGraphicsRow::Style)
            Select(eVisualStyle(value));
        else
        {
            Set(m_Current, row, value);
            m_Style = eVisualStyle::Custom;
            m_Custom = m_Current;
        }
        return true;
    }

    void CGraphicsSettings::Read(std::istream& input)
    {
        *this = CGraphicsSettings(m_Game);
        bool active = false;
        for (std::string line; std::getline(input, line);)
        {
            auto trim = [](std::string_view s)
            {
                auto first = s.find_first_not_of(" \r\t");
                return first == s.npos ? std::string_view{}
                                       : s.substr(first, s.find_last_not_of(" \r\t") - first + 1);
            };
            auto s = trim(line);
            if (s.starts_with('['))
            {
                active = s == Section(m_Game);
                continue;
            }
            auto sep = s.find('=');
            if (!active || sep == s.npos)
                continue;
            auto name = trim(s.substr(0, sep)), value = trim(s.substr(sep + 1));
            for (unsigned i = 0; i < std::size(rows); ++i)
            {
                const auto& row = rows[i];
                if (name != row.key)
                    continue;
                for (int k = 0; k < row.count; ++k)
                    if (value == row.names[k])
                    {
                        if (i == 0)
                            m_Style = eVisualStyle(k);
                        else
                            Set(m_Custom, eGraphicsRow(i), k);
                    }
            }
        }
        Select(m_Style);
    }

    void CGraphicsSettings::Write(std::ostream& output) const
    {
        output << Section(m_Game) << '\n' << rows[0].key << " = " << Name(m_Style) << "\n; Last Custom mix\n";
        for (unsigned i = 1; i < std::size(rows); ++i)
            output << rows[i].key << " = " << rows[i].names[Get(m_Custom, eGraphicsRow(i))] << '\n';
        output << '\n';
    }
} // namespace stories
