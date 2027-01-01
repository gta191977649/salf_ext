#pragma once
#include "Installer/IsoReader.h"

namespace stories::install
{
    struct tRoadGraph
    {
        Bytes roads, pedestrians, traffic;
    };

    tRoadGraph ConvertTraffic(CISOReader& disc);
    inline constexpr char FlightPath[] = ".install/source/flight-v1.dat";
    Bytes ConvertFlight(CISOReader& disc, bool liberty);
    inline constexpr char LibertyDrivers[] = ".install/source/drivers-v1.dat";
    inline constexpr unsigned LibertyPedSlots = 120;
    Bytes ConvertLibertyDrivers(CISOReader& disc);
} // namespace stories::install
