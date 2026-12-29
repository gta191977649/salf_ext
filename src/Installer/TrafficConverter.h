#pragma once
#include "Installer/IsoReader.h"

namespace stories::install
{
    struct tRoadGraph
    {
        Bytes roads, pedestrians, traffic;
    };

    tRoadGraph ConvertTraffic(CISOReader& disc);
} // namespace stories::install
