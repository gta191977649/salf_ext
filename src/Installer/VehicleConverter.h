#pragma once
#include "Installer/Installer.h"
namespace vcs::install
{
    // Keep the PS2 positions available when a roster is installed after the disc is removed.
    inline constexpr char VehicleSource[] = ".install/source/vehicles.bin";
    void InstallVehicles(CGameInstaller& installer);
} // namespace vcs::install
