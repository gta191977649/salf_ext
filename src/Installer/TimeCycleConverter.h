#pragma once
#include "Installer/IsoReader.h"
#include <locale>
namespace vcs::install
{
    extern "C"
    {
#include "../../vendor/puff/puff.h"
    }
    struct tClimateData
    {
        Bytes original, weather;
        std::string dat;
    };
    Bytes ReadGameData(CISOReader& disc);
    tClimateData ExtractClimate(CISOReader& disc);
} // namespace vcs::install
