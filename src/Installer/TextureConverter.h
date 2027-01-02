#pragma once
#include "Installer/ResourceDirectory.h"
namespace stories::install
{
    void NormalizeTextureAlpha(Bytes& txd);
    Bytes Raster(View data, size_t header, unsigned expected, unsigned height = 0);
    inline constexpr unsigned SplashCount = 12;
    Bytes GameTextMetrics(View game);
    inline constexpr char LibertyWeaponHud[] = ".install/source/weapon-hud-v1.txd";
    Bytes ConvertLibertyWeaponHud(CISOReader& disc);
    Bytes Splash(CISOReader& disc, unsigned index = 0);
    void Append(Bytes& out, View part);
    void Number(Bytes& out, u32 value, unsigned length = 4);
    Bytes Chunk(u32 id, View body);
    Bytes Dictionary(const std::string& name, View pixels, unsigned w, unsigned height = 0);
    struct tRadarAssets
    {
        Bytes dictionary, index, hud, empire, particles, fonts;
    };
    tRadarAssets RadarIcons(CISOReader& disc, const Text& labels);
    Bytes StreamDictionary(View source);
    Bytes Radar(const CResourceDirectory& directory, const std::function<void()>& poll);
} // namespace stories::install
