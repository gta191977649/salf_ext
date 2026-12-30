#pragma once
#include "Installer/IsoReader.h"

namespace stories::install
{
    using tCarPalette = std::map<std::pair<int, int>, std::array<u32, 4>>;
    u32 ModelKey(std::string_view name);
    std::string_view VehicleName(u32 hash);
    Bytes ConvertCarColours(View game);
    tCarPalette ReadCarColours(std::istream& input, const std::map<u32, int>& keys, unsigned paletteSize = 128);
} // namespace stories::install
