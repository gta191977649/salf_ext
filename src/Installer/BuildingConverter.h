#pragma once
#include "Installer/IsoReader.h"
#include "Core/ResourceManifest.h"

namespace stories::install
{
    struct tBreakFace
    {
        uint16_t vertex[3], material;
    };
    struct tBreakMaterial
    {
        char name[32]{}, mask[32]{};
        float diffuse[3]{1.f, 1.f, 1.f};
    };
    Bytes ConvertBreakable(View vertices, View uv, View colours, std::span<const tBreakFace> faces,
                           std::span<const tBreakMaterial> materials);
    Bytes ExtractEmpireModels(CISOReader& disc);
    Bytes ExtractBuildingData(CISOReader& disc);
    Bytes ExtractLibertyLods(CISOReader& disc);
    struct tOverrideEntry;
    std::map<std::string, Bytes> ConvertLibertyCranes(const CResourceManifest& manifest, std::ifstream& archive,
                                                     const std::vector<tOverrideEntry>& entries);
    std::map<size_t, std::string> ConvertPlacements(const CResourceManifest& manifest,
                                                    const std::map<std::string, std::string>& mods);
} // namespace stories::install
