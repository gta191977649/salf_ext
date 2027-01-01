#pragma once
#include "Core/Story.h"

namespace stories
{
    enum class eVisualStyle : u8
    {
        LcsPS2,
        LcsPSP,
        VcsPS2,
        VcsPSP,
        SaPC,
        Custom
    };
    enum class eVehiclePipe : u8
    {
        LCS,
        VCS,
        SaPC
    };
    enum class eTimecycleSource : u8
    {
        LCS,
        VCS,
        SA
    };
    enum class eColourFilter : u8
    {
        Off,
        LeedsPS2,
        LeedsPSP,
        SaPC
    };
    enum class eGraphicsRow : u8
    {
        Style,
        Buildings,
        Vehicles,
        Timecycle,
        Trails,
        Blur,
        Filter,
        Correction,
        Count
    };

    struct tGraphicsOptions
    {
        eVisualStyle m_Buildings = eVisualStyle::VcsPS2;
        eVehiclePipe m_Vehicles = eVehiclePipe::VCS;
        eTimecycleSource m_Timecycle = eTimecycleSource::VCS;
        bool m_bTrails = true;
        bool m_bBlur = true;
        eColourFilter m_Filter = eColourFilter::LeedsPS2;
        bool m_bCorrection = false;
        bool UsesFrameHistory(eStory story) const;
        bool operator==(const tGraphicsOptions&) const = default;
    };

    class CGraphicsSettings
    {
    public:
        explicit CGraphicsSettings(eStory game);
        static tGraphicsOptions Preset(eVisualStyle style);
        static const char* Label(eGraphicsRow row);
        static const char* Name(eVisualStyle style);
        const char* Value(eGraphicsRow row) const;
        bool Cycle(eGraphicsRow row, int delta);
        void Select(eVisualStyle style);
        void Read(std::istream& input);
        void Write(std::ostream& output) const;
        const tGraphicsOptions& Options() const;
        tGraphicsOptions Resolve(bool alternateAvailable) const;
        eVisualStyle Style() const;

    private:
        eStory m_Game;
        eVisualStyle m_Style;
        tGraphicsOptions m_Current, m_Custom;
    };
} // namespace stories
