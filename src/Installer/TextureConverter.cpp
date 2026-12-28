#include "Installer/TextureConverter.h"
#include "Installer/TimeCycleConverter.h"
namespace vcs::install
{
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

    Bytes Splash(CISOReader& disc, unsigned index)
    {
        Require(index < SplashCount, "invalid loading screen index");
        auto id = std::to_string(index);
        auto image = disc.Read(disc.Find("SPLASH/LOADSC" + id + ".XTX"));
        Require(image.size() == 263372 && NameAt(image, 0, 4) == "xet" &&
                    NameAt(image, 0x60, 32) == "loadsc" + id, "loading screen texture");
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
            Require(!name.empty() && names.insert(name).second && names.size() <= expected, "duplicate HUD texture");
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
        auto game = ReadGameData(disc);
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
            Require(++count < 256 && link >= 8 && link <= game.size() - 40 &&
                    Word(game, link - 4) == head - 8, "bad HUD texture link");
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
            int legend = id == 30 ? 54 : id == 31 ? 55 : id >= 35 && id <= 47 ? id - 1 :
                         id <= 29 ? int(id) : -1;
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
        return {Chunk(22, body), AsBytes(index.str()), HudDictionary(game, head, 68),
                HudDictionary(empire, 0x28, 12), HudDictionary(game, 0x761f8, 131), HudDictionary(game, 0x10c, 4)};
    }

    Bytes Radar(CISOReader& disc, const std::function<void()>& poll)
    {
        auto img = disc.Find("GTA3PS2.IMG");
        // Walk 2048-byte sectors in batches. Only XTX records adjacent to a
        // radar dictionary are decoded, including records crossing a batch.
        Bytes block(512 * 1024);
        std::map<int, Bytes> tiles;
        for (u32 pos = 0; pos < img.size && tiles.size() < 64;)
        {
            poll();
            auto len = std::min<u32>(block.size(), img.size - pos);
            disc.Fetch(img.at + pos, block.data(), len);
            for (u32 k = 0; k + 48 < len; k += 2048)
            {
                if (memcmp(block.data() + k, "xet\0", 4))
                    continue;
                u32 n = Word(block, k + 8), end = Word(block, k + 12);
                if (end <= 128 || end > n || n > 0x5000 || n > img.size - pos - k)
                    continue;
                auto bytes = disc.Read({img.at + pos + k, n});
                for (unsigned at = 96; at + 48 <= end; at += 4)
                {
                    if (Word(bytes, at + 4) != 0x20)
                        continue;
                    auto name = NameAt(bytes, at + 16, 32);
                    if (name.size() != 7 || name.substr(0, 5) != "radar" || !isdigit((unsigned char)name[5]) ||
                        !isdigit((unsigned char)name[6]))
                        continue;
                    int tile = (name[5] - '0') * 10 + name[6] - '0';
                    if (tile < 64)
                        tiles[tile] = Raster(bytes, Word(bytes, at), 128);
                }
            }
            pos += len;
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
} // namespace vcs::install
