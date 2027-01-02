#pragma once
#include "Installer/IsoReader.h"

namespace stories::install
{
    Bytes ConvertCollision(View data, u32 offset, std::string_view model, bool lcs = false);
    void ConvertVehicleCollisions(CISOReader& disc, bool lcs, const fs::path& work);
    Bytes ConvertStoriesWorldCollision(View data, u32 offset, const std::string& model, bool lcs = true);
    void ConvertWorldSurfaces(Bytes& records);
} // namespace stories::install
