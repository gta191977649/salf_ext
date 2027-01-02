#include "Installer/TextureConverter.h"
#include "Installer/RwSection.h"
#include "Installer/ResourceImage.h"

namespace stories::install
{
    void NormalizeTextureAlpha(Bytes& txd)
    {
        // D3DFMT_X8R8G8B8 leaves the high byte undefined. Canonicalize every mip.
        for (const auto& entry : tRwSection::Read(tRwSection::Find(txd, 22)))
        {
            if (entry.type != 21)
                continue;
            const auto image = tRwSection::Find(entry.body, 1);
            const auto format = Word(image, 76), dimensions = Word(image, 80);
            Require(Word(image, 0) == 9 && (format == 21 || format == 22) && (Word(image, 84) & 255) == 32,
                    "Invalid native texture");
            unsigned width = dimensions & 65535, height = dimensions >> 16, at = 88;
            for (unsigned level = 0; level < image[85]; ++level)
            {
                const auto n = Word(image, at);
                at += 4;
                Require(n == 4ull * width * height && n <= image.size() - at, "Invalid mip");
                if (format == 22)
                {
                    const auto offset = image.data() - txd.data() + at;
                    for (unsigned k = 3; k < n; k += 4)
                        txd[offset + k] = 255;
                }
                at += n;
                width = std::max(1u, width / 2);
                height = std::max(1u, height / 2);
            }
        }
    }

    Bytes Raster(View data, size_t header, unsigned expected, unsigned height)
    {
        auto fmt = Word(data, header + 4), pos = Word(data, header + 8), flags = Word(data, header + 12);
        unsigned w = 1u << (flags & 15), h = 1u << ((flags >> 6) & 15);
        bool four = (fmt >> 16) == 0x45;
        Require((four || fmt >> 16 == 0x25) && w == expected && h == (height ? height : expected) &&
                    (fmt & 65535) == (four ? w / 2 : w),
                "PS2 raster dimensions");
        size_t end = size_t(pos) + (fmt & 65535) * h;
        Require(end + (four ? 64 : 1024) <= data.size(), "PS2 palette extent");
        Bytes bgra(w * h * 4);
        for (unsigned i = 0; i < w * h; i++)
        {
            auto index = four ? (data[pos + i / 2] >> (i % 2 * 4)) & 15 : data[pos + i];
            auto slot = four ? index : (index & ~24) | ((index & 8) << 1) | ((index & 16) >> 1);
            auto at = end + 4 * slot;
            for (int j = 0; j < 3; j++)
                bgra[i * 4 + j] = data[at + 2 - j];
            bgra[i * 4 + 3] = height ? u8(std::min(255, data[at + 3] * 255 / 128)) : 255;
        }
        return bgra;
    }

    Bytes GameTextMetrics(View game)
    {
        // The US GameText descriptor stores two counts, cell width and line height.
        // The main glyph table follows a relocatable pointer at +8 (SLUS 0x3E5D98).
        constexpr size_t font = 0x4CB998;
        Require(NameAt(game, font + 44, 16) == "GameText" && Word(game, font) == 0x400C3 &&
                    Word(game, font + 4) == 0x170013, "invalid PS2 GameText descriptor");
        const size_t offset = Word(game, font + 8), size = (Word(game, font) & 0xFFFF) * 14;
        Require(offset <= game.size() && size <= game.size() - offset, "truncated PS2 GameText table");
        const auto glyphs = game.subspan(offset, size);
        return Bytes(glyphs.begin(), glyphs.end());
    }

    Bytes Splash(CISOReader& disc, unsigned index)
    {
        Require(index < SplashCount, "invalid loading screen index");
        auto id = std::to_string(index);
        auto image = disc.Read(disc.Find("SPLASH/LOADSC" + id + ".XTX"));
        Require(image.size() == 263372 && NameAt(image, 0, 4) == "xet" && NameAt(image, 0x60, 32) == "loadsc" + id,
                "loading screen texture");
        return Raster(image, 0x40, 512);
    }

    void Append(Bytes& out, View part)
    {
        out.insert(out.end(), part.begin(), part.end());
    }

    void Number(Bytes& out, u32 value, unsigned length)
    {
        for (unsigned i = 0; i < length; i++)
            out.push_back(u8(value >> (8 * i)));
    }

    Bytes Chunk(u32 id, View body)
    {
        Bytes out;
        Number(out, id);
        Number(out, body.size());
        Number(out, 0x1803ffff);
        Append(out, body);
        return out;
    }

    Bytes Dictionary(const std::string& name, View pixels, unsigned w, unsigned height)
    {
        Bytes image;
        Number(image, 9);
        Number(image, 0x3302);
        Append(image, View((const u8*)name.data(), name.size()));
        image.resize(72);
        Number(image, 0x500);
        Number(image, 21);
        Number(image, w, 2);
        Number(image, height ? height : w, 2);
        Number(image, 0x01040120);
        Number(image, pixels.size());
        Append(image, pixels);
        Bytes texture = Chunk(1, image);
        Append(texture, Chunk(3, {}));
        Bytes body = Chunk(1, Bytes{1, 0, 2, 0});
        Append(body, Chunk(21, texture));
        Append(body, Chunk(3, {}));
        return Chunk(22, body);
    }

    Bytes ConvertLibertyWeaponHud(CISOReader& disc)
    {
        const auto game = disc.GameData();
        const CResourceImage image(game);
        const auto pool = image.Root(16, 12);
        const auto count = Word(game, pool + 8);
        Require(count && count < 65536, "Invalid LCS TXD count");
        const auto slots = image.Resolve(pool, count * 28);
        size_t head = 0;
        for (unsigned i = 0; i < count; ++i)
        {
            const auto slot = slots + 28 * i;
            if (NameAt(game, slot + 8, 20) == "hud")
            {
                head = image.Resolve(slot, 16) + 8;
                break;
            }
        }
        Require(head, "Missing LCS HUD dictionary");
        Bytes body = Chunk(1, Bytes{2, 0, 2, 0});
        std::set<std::string> needed{"fist", "gren_rem"};
        unsigned visited = 0;
        for (size_t link = image.Resolve(head, 8); link != head; link = image.Resolve(link, 8))
        {
            Require(++visited <= 256 && Word(game, link - 4) == head - 8, "Invalid LCS HUD link");
            const auto name = NameAt(game, link + 8, 32);
            if (!needed.erase(name))
                continue;
            // US LCS stores these icons as swizzled, single-level PSMT4.
            const auto raster = image.Resolve(link - 8, 8);
            const unsigned flags = Word(game, raster + 4);
            Require((flags >> 12) == 0x1104 && (flags & 63) >= 4 && (flags & 63) <= 8 &&
                        ((flags >> 6) & 63) >= 2 && ((flags >> 6) & 63) <= 8, "Unexpected LCS HUD raster");
            const unsigned w = 1u << (flags & 63), h = 1u << ((flags >> 6) & 63);
            const auto texels = image.Resolve(raster, w * h / 2 + 64);
            Bytes pixels(w * h * 4);
            for (unsigned y = 0; y < h; ++y)
                for (unsigned x = 0; x < w; ++x)
                {
                    const unsigned u = x ^ ((((y >> 1) ^ (y >> 2)) & 1) << 2);
                    const unsigned index = ((y & 1) | ((y >> 1) & ~1u)) * 2 * w +
                                           ((u & 7) | ((u >> 1) & ~7u)) * 4 + ((u >> 2) & 2) + ((y >> 1) & 1);
                    const unsigned colour = (game[texels + index / 2] >> (4 * (index & 1))) & 15;
                    const auto src = texels + w * h / 2 + 4 * colour;
                    const auto dest = (y * w + x) * 4;
                    for (unsigned c = 0; c < 3; ++c)
                        pixels[dest + c] = game[src + 2 - c];
                    pixels[dest + 3] = u8(std::min(255, game[src + 3] * 255 / 128));
                }
            const auto dictionary = Dictionary(name, pixels, w, h);
            Append(body, View(dictionary).subspan(28, dictionary.size() - 40));
        }
        Require(needed.empty(), "Incomplete LCS weapon HUD");
        Append(body, Chunk(3, {}));
        return Chunk(22, body);
    }

    static Bytes HudDictionary(View source, u32 head, unsigned expected)
    {
        Bytes body = Chunk(1, Bytes{0, 0, 2, 0});
        std::set<std::string> names;
        for (u32 link = Word(source, head); link != head; link = Word(source, link))
        {
            Require(link >= 8 && link <= source.size() - 40 && Word(source, link - 4) == head - 8,
                    "invalid texture dictionary link");
            auto name = NameAt(source, link + 8, 32);
            // The US particle bank has two distinct footprint rasters with the same key.
            if (head == 0x761f8 && name == "footprint" && names.contains(name))
                name = "footprint2";
            Require(!name.empty() && names.insert(name).second && names.size() <= expected,
                    "duplicate HUD texture");
            auto raster = Word(source, link - 8);
            Require(raster <= source.size() - 16, "invalid HUD raster");
            auto flags = Word(source, raster + 12);
            unsigned w = 1u << (flags & 15), h = 1u << ((flags >> 6) & 15);
            Require(w <= 256 && h <= 256, "invalid HUD raster dimensions");
            auto image = Dictionary(name, Raster(source, raster, w, h), w, h);
            Append(body, View(image).subspan(28, image.size() - 40));
        }
        Require(names.size() == expected, "incomplete HUD dictionary");
        body[12] = u8(names.size());
        Append(body, Chunk(3, {}));
        return Chunk(22, body);
    }

    tRadarAssets RadarIcons(CISOReader& disc, const Text& labels)
    {
        auto game = disc.GameData();
        auto exe = disc.Read(disc.Find("SLUS_215.90"));
        Require(Hash256(exe) == exeHash, "unexpected VCS radar table");
        // The USA HUD texture list is circular. Links point eight bytes into RslTexture.
        constexpr u32 head = 0x287b8;
        std::map<std::string, u32> rasters;
        auto normalise = [](std::string name)
        {
            for (char& ch : name)
                ch = char(std::tolower(static_cast<unsigned char>(ch)));
            return name;
        };
        unsigned count = 0;
        for (u32 link = Word(game, head); link != head; link = Word(game, link))
        {
            Require(++count < 256 && link >= 8 && link <= game.size() - 40 && Word(game, link - 4) == head - 8,
                    "bad HUD texture link");
            rasters.emplace(normalise(NameAt(game, link + 8, 32)), Word(game, link - 8));
        }

        Bytes body = Chunk(1, Bytes{0, 0, 2, 0});
        std::ostringstream index;
        unsigned loaded = 0;
        for (u32 id = 1; id <= 54; id++)
        {
            // SLUS-21590 binds CSprite2d entries in order using four-word records.
            size_t pc = 0x11ab8 + (id - 1) * 16;
            Require(Word(exe, pc) == 0x3c05004a && Word(exe, pc + 4) == 0x260419ec + id * 4 &&
                        Word(exe, pc + 8) == 0x0c0f7ef2 && Word(exe, pc + 12) >> 16 == 0x24a5,
                    "unexpected radar sprite record");
            auto name = normalise(NameAt(exe, 0x3a1000 + int16_t(Word(exe, pc + 12)), 32));
            auto it = rasters.find(name);
            if (it != rasters.end())
            {
                auto flags = Word(game, it->second + 12);
                unsigned w = 1u << (flags & 15), h = 1u << ((flags >> 6) & 15);
                Require(w <= 32 && h <= 32, "invalid radar icon size");
                auto image = Dictionary(name, Raster(game, it->second, w, h), w, h);
                // Keep just the native texture chunk of the single-texture dictionary.
                Append(body, View(image).subspan(28, image.size() - 40));
                loaded++;
            }
            int legend = id == 30 ? 54 : id == 31 ? 55 : id >= 35 && id <= 47 ? id - 1 : id <= 29 ? int(id) : -1;
            auto key = std::string("LG_") + (legend < 10 ? "0" : "") + std::to_string(legend);
            index << id << '\t' << name << '\t' << (it != rasters.end()) << '\t'
                  << (labels.contains(key) ? labels.at(key) : "") << '\n';
        }
        Require(loaded == 49, "incomplete US radar dictionary");
        body[12] = u8(loaded);
        Append(body, Chunk(3, {}));
        auto empire = disc.Read(disc.Find("EMPHUD.XTX"));
        Require(Hash256(empire) == "198437695d7030056026612367bb879d6ee1cac647a2be44b30c9d504a26877f",
                "invalid US empire HUD");
        return {Chunk(22, body),
                AsBytes(index.str()),
                HudDictionary(game, head, 68),
                HudDictionary(empire, 0x28, 12),
                HudDictionary(game, 0x761f8, 131),
                HudDictionary(game, 0x10c, 4)};
    }

    // VCS RslTexList uses a circular list. A node is embedded eight bytes into its texture.
    static void VisitTextures(View source, const std::function<void(const std::string&, u32)>& visit)
    {
        constexpr u32 head = 40;
        const u32 end = Word(source, 12);
        Require(Word(source, 0) == 0x746578 && end >= 48 && end <= source.size(), "invalid XTX resource");
        u32 previous = head;
        for (u32 p = Word(source, head); p != head; p = Word(source, p))
        {
            Require(p >= 40 && p <= end - 40 && Word(source, p + 4) == previous && Word(source, p - 4) == 32,
                    "bad XTX texture link");
            auto name = NameAt(source, p + 8, 32);
            auto raster = Word(source, p - 8);
            Require(!name.empty() && raster <= end - 16, "bad XTX raster");
            const auto flags = Word(source, raster + 12);
            auto depth = (flags >> 12) & 63;
            Require((depth == 4 || depth == 8) && (flags >> 20) == 1 && (flags & 63) <= 8 &&
                        ((flags >> 6) & 63) <= 8,
                    "unsupported VCS XTX texture format");
            visit(name, raster);
            previous = p;
        }
        Require(Word(source, head + 4) == previous, "truncated XTX list");
    }

    Bytes StreamDictionary(View source)
    {
        Bytes body = Chunk(1, Bytes{0, 0, 2, 0});
        unsigned count = 0;
        VisitTextures(source,
                      [&](const std::string& name, u32 raster)
                      {
                          const auto flags = Word(source, raster + 12);
                          const auto w = 1u << (flags & 63), h = 1u << ((flags >> 6) & 63);
                          auto image =
                              Dictionary(name, Raster(source.first(Word(source, 12)), raster, w, h), w, h);
                          Append(body, View(image).subspan(28, image.size() - 40));
                          Require(++count <= 65535, "too many XTX rasters");
                      });
        body[12] = u8(count);
        body[13] = u8(count >> 8);
        Append(body, Chunk(3, {}));
        return Chunk(22, body);
    }

    Bytes Radar(const CResourceDirectory& directory, const std::function<void()>& poll)
    {
        std::map<int, Bytes> tiles;
        for (const auto& entry : directory.Entries())
        {
            if (entry.type != eResourceType::Texture)
                continue;
            poll();
            auto bytes = directory.Read(entry);
            VisitTextures(bytes,
                          [&](const std::string& name, u32 raster)
                          {
                              if (name.size() != 7 || !name.starts_with("radar") ||
                                  !isdigit((unsigned char)name[5]) || !isdigit((unsigned char)name[6]))
                                  return;
                              const int tile = (name[5] - '0') * 10 + name[6] - '0';
                              Require(tile < 64 && tiles.emplace(tile, Raster(bytes, raster, 128)).second,
                                      "invalid radar tile");
                          });
        }
        Require(tiles.size() == 64, "incomplete PS2 radar");
        Bytes outer;
        for (int i = 0; i < 16; i++)
            Append(outer, View(tiles.at(0)).first(4));
        Bytes imgOut = {'V', 'E', 'R', '2'};
        Number(imgOut, 144);
        imgOut.resize(3 * 2048);
        for (int i = 0; i < 144; i++)
        {
            int x = i % 12 - 2, y = i / 12 - 2;
            bool inside = x >= 0 && x < 8 && y >= 0 && y < 8;
            std::string name = std::string("radar") + (i < 10 ? "0" : "") + std::to_string(i);
            auto file = Dictionary(name, inside ? tiles.at(8 * y + x) : outer, inside ? 128 : 4);
            Bytes row;
            Number(row, imgOut.size() / 2048);
            Number(row, (file.size() + 2047) / 2048);
            auto key = name + ".txd";
            row.insert(row.end(), key.begin(), key.end());
            memcpy(imgOut.data() + 8 + 32 * i, row.data(), row.size());
            Append(imgOut, file);
            imgOut.resize((imgOut.size() + 2047) & ~size_t(2047));
        }
        return imgOut;
    }
} // namespace stories::install
