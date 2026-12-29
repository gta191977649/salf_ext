#pragma once
#include "Installer/Installer.h"

namespace stories::install
{
    inline constexpr char LcsDiscName[] = "Grand Theft Auto - Liberty City Stories (USA).iso";
    inline constexpr char LcsRevision[] = "LCS-SLUS21423-3";
    void InstallLcs(CGameInstaller& installer, bool verifyOnly = false);
} // namespace stories::install
