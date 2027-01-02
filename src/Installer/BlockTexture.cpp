#include "Installer/BlockTexture.h"
#include "Installer/TextureConverter.h"
#include "../../vendor/pillow/Imaging.h"
namespace stories::install
{
    Bytes CBlockTexture::Encode(const std::string& name, unsigned width, unsigned height, View rgba)
    {
        return EncodeLevels(name, width, height, {&rgba, 1});
    }

    Bytes CBlockTexture::EncodeLevels(const std::string& name, unsigned width, unsigned height,
                                      std::span<const View> levels)
    {
        Require(width && height && width <= 2048 && height <= 2048 && !levels.empty() && levels.size() <= 12 &&
                    !name.empty() && name.size() < 32,
                "Invalid PS2 texture");
        bool alpha = false;
        for (auto rgba : levels)
            for (size_t i = 3; i < rgba.size(); i += 4)
                if (rgba[i] != 255)
                {
                    alpha = true;
                    break;
                }
        const auto mip = levels.size() > 1;
        Bytes header;
        Number(header, 9);
        Number(header, mip ? 0x1106 : 0x1102);
        Append(header, AsBytes(name));
        header.resize(72);
        Number(header, (alpha ? 0x300 : 0x200) | (mip ? 0x8000 : 0));
        Append(header, AsBytes(alpha ? "DXT5" : "DXT1"));
        Number(header, width, 2);
        Number(header, height, 2);
        Number(header, (alpha ? 0x09040010 : 0x08040010) | (levels.size() << 8));
        for (auto rgba : levels)
        {
            Require(rgba.size() == width * height * 4, "Invalid PS2 mip extent");
            std::vector<const u8*> rows(height);
            for (unsigned y = 0; y < height; ++y)
                rows[y] = rgba.data() + y * 4 * width;
            const auto n = ((width + 3) / 4) * ((height + 3) / 4) * (alpha ? 16 : 8);
            // The encoder reserves one complete block of slack at the end of each output buffer.
            Bytes blocks(n + 16);
            SasrImage image{"RGBA", 4, rows.data()};
            SasrEncoder state{alpha ? 3 : 1, int(width), int(height)};
            const auto written = ImagingBcnEncode(&image, &state, blocks.data(), int(blocks.size()));
            Require(state.errcode == IMAGING_CODEC_END && written == n, "Cannot encode DXT blocks");
            Number(header, n);
            Append(header, View(blocks).first(n));
            width = std::max(1u, width / 2);
            height = std::max(1u, height / 2);
        }
        auto native = Chunk(1, header);
        Append(native, Chunk(3, {}));
        return Chunk(21, native);
    }

    Bytes CBlockTexture::ReadPalette(View source, u32 raster)
    {
        const auto start = Word(source, raster), flags = Word(source, raster + 4);
        const auto depth = (flags >> 12) & 63, levels = (flags >> 20) & 15;
        Require((flags & 63) <= 11 && ((flags >> 6) & 63) <= 11 && levels == 1 && (depth == 4 || depth == 8),
                "Unsupported PS2 palette raster");
        const auto w = 1u << (flags & 63), h = 1u << ((flags >> 6) & 63);
        const u32 size = (w * h * depth + 7) / 8;
        Require(Size(start) + size + 4 * (1u << depth) <= source.size(), "Invalid PS2 palette range");
        auto raw = source.subspan(start, size);
        auto palette = source.subspan(start + size, 4u << depth);
        return PaletteLevel(raw, palette, w, h, depth, flags & 0x1000000);
    }

    Bytes CBlockTexture::PaletteLevel(View raw, View palette, unsigned w, unsigned h, unsigned depth,
                                      bool swizzled)
    {
        Require(w && h && w <= 2048 && h <= 2048 && (depth == 4 || depth == 8) &&
                    raw.size() == (w * h * depth + 7) / 8 && palette.size() == (4u << depth),
                "Invalid PS2 palette mip");
        Bytes result(w * h * 4);
        for (unsigned y = 0; y < h; ++y)
            for (unsigned x = 0; x < w; ++x)
            {
                unsigned index = y * w + x;
                if (swizzled)
                {
                    const auto u = x ^ ((((y >> 1) ^ (y >> 2)) & 1) << 2);
                    index = (((y & 1) | ((y >> 1) & ~1u)) * 2 * w) | (((u & 7) | ((u >> 1) & ~7u)) * 4) |
                            ((u >> 2) & 2) | ((y >> 1) & 1);
                    Require(index < w * h, "Bad swizzled texel");
                }
                auto slot = depth == 4 ? (raw[index / 2] >> ((index & 1) * 4)) & 15 : raw[index];
                if (depth == 8)
                    slot = (slot & ~24) | ((slot & 8) << 1) | ((slot & 16) >> 1);
                const auto at = (y * w + x) * 4;
                memcpy(result.data() + at, palette.data() + 4 * slot, 3);
                result[at + 3] = u8(std::min(255, palette[4 * slot + 3] * 255 / 128));
            }
        return result;
    }

    Bytes CBlockTexture::Convert(View source, u32 raster, const std::string& name)
    {
        const auto flags = Word(source, raster + 4);
        const auto pixels = ReadPalette(source, raster);
        return Encode(name, 1u << (flags & 63), 1u << ((flags >> 6) & 63), pixels);
    }
} // namespace stories::install
