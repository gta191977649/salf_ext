#pragma once
#include "Installer/IsoReader.h"

namespace vcs::install
{
    Bytes ExtractEmpireModels(CISOReader& disc);
    Bytes ExtractBuildingData(CISOReader& disc);
} // namespace vcs::install
