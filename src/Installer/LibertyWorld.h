#pragma once
#include "Installer/IsoReader.h"

namespace stories::install
{
    std::string LibertyObjectProfile(View game, u32 ptr, u32 flags, bool garage);
    void ConvertLibertyWorld(CISOReader& disc, const fs::path& decoder, const fs::path& models,
                             const std::function<void(unsigned, const std::string&)>& report);
} // namespace stories::install
