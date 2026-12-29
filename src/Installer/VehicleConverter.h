#pragma once
#include "Installer/Installer.h"
namespace stories::install
{
    // Keep the PS2 positions available when a roster is installed after the disc is removed.
    inline constexpr char VehicleSource[] = ".install/source/vehicles.bin";
    inline constexpr char WeaponConfig[] = "data/vcs/weapon.dat";
    inline constexpr char VehicleConfig[] = "data/vcs/vehicles.ide";
    inline constexpr char HandlingConfig[] = "data/vcs/handling.cfg";
    void InstallVehicles(CGameInstaller& installer);
    void StageLegacyVehicles(CGameInstaller& installer);
} // namespace stories::install
