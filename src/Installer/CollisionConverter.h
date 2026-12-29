#pragma once
#include "Installer/IsoReader.h"

namespace stories::install
{
    Bytes ConvertCollision(View data, u32 offset, std::string_view model);
}
