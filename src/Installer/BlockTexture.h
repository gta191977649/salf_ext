#pragma once
#include "Installer/IsoReader.h"
namespace stories::install
{
    class CBlockTexture
    {
    public:
        static Bytes Encode(const std::string& name, unsigned width, unsigned height, View rgba);
        static Bytes EncodeLevels(const std::string& name, unsigned width, unsigned height,
                                  std::span<const View> levels);
        static Bytes PaletteLevel(View raw, View palette, unsigned w, unsigned h, unsigned depth, bool swizzled);
        static Bytes ReadPalette(View source, u32 raster);
        static Bytes Convert(View source, u32 raster, const std::string& name);
    };
} // namespace stories::install
