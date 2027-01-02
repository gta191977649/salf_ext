#pragma once
#include "Installer/Installer.h"
namespace stories::install
{
    // Keep the PS2 positions available when a roster is installed after the disc is removed.
    inline constexpr char VehicleSource[] = ".install/source/vehicles.bin";
    inline constexpr char WeaponConfig[] = "data/weapon.dat";
    inline constexpr char ViceWeaponFields[] = ".install/source/weapon-fields-v1.tsv";
    Bytes ConvertViceWeaponFields(CISOReader& disc);
    inline constexpr char VehicleConfig[] = "data/vehicles.tsv";
    inline constexpr char HandlingConfig[] = ".install/source/handling.ps2";
    inline constexpr char VehiclePhysics[] = ".install/source/dynamics.tsv";
    inline constexpr char TyreLimits[] = ".install/source/tyres-v1.dat";
    Bytes ConvertTyreLimits(CISOReader& disc, bool lcs);
    void FinalizeVehiclePackage(const fs::path& work, bool lcs, const std::function<void()>& poll);
    bool ConvertMovingParts(std::span<u8> dff, int role);
    Bytes ConvertVehiclePhysics(CISOReader& disc, bool lcs);
    void MigrateVehicleTables(CGameInstaller& installer, bool lcs);
    void InstallVehicles(CGameInstaller& installer);
    void StageLegacyVehicles(CGameInstaller& installer);
} // namespace stories::install
