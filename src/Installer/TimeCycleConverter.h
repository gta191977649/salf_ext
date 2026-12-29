#pragma once
#include "Installer/IsoReader.h"
#include <locale>
namespace stories::install
{
    struct tClimateData
    {
        Bytes original, weather;
        std::string dat;
    };
    tClimateData ExtractClimate(CISOReader& disc);
} // namespace stories::install
