#pragma once
#include "Installer/Installer.h"
#include "Installer/ResourceDirectory.h"

namespace stories::install
{
    void InstallModelArchive(CGameInstaller& installer, const CResourceDirectory& directory, const fs::path& raw);
}
