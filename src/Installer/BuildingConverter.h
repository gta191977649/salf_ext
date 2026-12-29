#pragma once
#include "Installer/IsoReader.h"

namespace stories::install
{
    Bytes ExtractEmpireModels(CISOReader& disc);
    Bytes ExtractBuildingData(CISOReader& disc);
} // namespace stories::install
