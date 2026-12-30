#pragma once
#include "Installer/IsoReader.h"

namespace stories::install
{
    Bytes ConvertCollision(View data, u32 offset, std::string_view model, bool lcs = false);
    void ConvertVehicleCollisions(CISOReader& disc, bool lcs, const fs::path& work);
    void ConvertWorldSurfaces(Bytes& records);
} // namespace stories::install
