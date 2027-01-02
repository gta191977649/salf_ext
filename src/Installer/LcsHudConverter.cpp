#include "Installer/LcsHudConverter.h"
#include "Installer/LcsModelDecoder.h"
#include "Installer/BlockTexture.h"
#include "Installer/TextureConverter.h"
#include "Installer/ResourceImage.h"
extern "C"
{
#include "../../vendor/puff/puff.h"
}
namespace stories::install
{
    namespace
    {
        std::string LowerCase(std::string text)
        {
            for (auto& c : text)
                if (c >= 'A' && c <= 'Z')
                    c += 32;
            return text;
        }
        std::string TwoDigits(unsigned number)
        {
            return (number < 10 ? "0" : "") + std::to_string(number);
        }
        Bytes BeginDictionary(unsigned count)
        {
            Bytes header;
            Number(header, count, 2);
            Number(header, 2, 2);
            return Chunk(1, header);
        }
    } // namespace
    CLcsHudConverter::CLcsHudConverter(CISOReader& disc, std::function<void()> poll)
        : m_Disc(disc), m_Poll(std::move(poll))
    {
    }

    std::vector<std::pair<std::string, u32>> CLcsHudConverter::Images(const std::string& dictionary) const
    {
        const auto game = m_Disc.GameData();
        const CResourceImage image(game);
        const auto pool = image.Root(16, 12);
        const auto n = Word(game, pool + 8);
        Require(n && n <= 65536, "Invalid LCS texture pool");
        const auto slots = image.Resolve(pool, 28 * n);
        size_t head = 0;
        for (u32 i = 0; i < n; ++i)
        {
            const auto slot = slots + 28 * i;
            if (NameAt(game, slot + 8, 20) == dictionary)
            {
                Require(!head, "Duplicate resident TXD");
                head = image.Resolve(slot, 16) + 8;
            }
        }
        Require(head, "Missing LCS dictionary " + dictionary);
        std::set<std::string> names;
        std::vector<std::pair<std::string, u32>> textures;
        for (auto link = image.Resolve(head, 8); link != head; link = image.Resolve(link, 8))
        {
            Require(link >= 8 && Word(game, link - 4) == head - 8 && names.size() < 256,
                    "Invalid resident LCS texture");
            auto key = NameAt(game, link + 8, 32);
            Require(names.insert(key).second, "Duplicate LCS texture " + key);
            textures.emplace_back(key, image.Resolve(link - 8, 8));
        }
        return textures;
    }

    CLcsHudConverter::Inventory CLcsHudConverter::Convert(CGameInstaller& task) const
    {
        Inventory groups;
        auto write = [&](const std::string& group, const std::string& path, const Bytes& data)
        {
            task.Put(path, data);
            groups[group].emplace(path, group + " " + task.m_Expected.at(path) + " " +
                                            std::to_string(data.size()) + " " + path + "\n");
        };
        auto [tiles, index] = Radar();
        write("world", "data/radar.tsv", index);
        write("radar", "models/radar.img", tiles);
        auto [icons, labels] = Icons();
        write("radar", "data/lcsicons.tsv", labels);
        write("radar", "models/lcsicons.txd", icons);
        write("particles", "models/lcparticle.txd", Particles());
        return groups;
    }

    Bytes CLcsHudConverter::Particles() const
    {
        const auto images = Images("particle");
        Require(images.size() == 117, "Invalid LCS particle bank");
        Bytes body = BeginDictionary(images.size());
        for (const auto& [name, offset] : images)
        {
            m_Poll();
            Append(body, CBlockTexture::Convert(m_Disc.GameData(), offset, name));
        }
        Append(body, Chunk(3, {}));
        return Chunk(22, body);
    }

    std::pair<Bytes, Bytes> CLcsHudConverter::Icons() const
    {
        std::map<std::string, u32> icons;
        for (const auto& [key, offset] : Images("hud"))
            Require(icons.emplace(LowerCase(key), offset).second, "Duplicate LCS HUD icon");
        const auto labels = GxtTable(m_Disc.Read(m_Disc.Find("TEXT/ENGLISH.GXT")), "MAIN");
        std::map<unsigned, unsigned> legends{{1, 1}, {16, 13}, {19, 16}, {27, 22}, {30, 25}, {45, 53}};
        for (unsigned i = 31; i <= 42; ++i)
            legends[i] = i + 7;
        const auto exe = m_Disc.Read(m_Disc.Find("SLUS_214.23"));
        std::string rows;
        unsigned count = 0;
        auto body = BeginDictionary(36);
        // SLUS-21423 CRadar sprite bindings. Slots after 53 are the pause menu's animated arrows.
        for (unsigned i = 1; i <= 53; ++i)
        {
            const auto pos = 0x1656c + 20 * (i - 1), hi = Word(exe, pos), lo = Word(exe, pos + 16);
            Require((hi >> 16) == 0x3c05 && Word(exe, pos + 4) == 0x3c04003e &&
                        Word(exe, pos + 8) == 0x24849470 + 8 * i && Word(exe, pos + 12) == 0x0c0c829e &&
                        (lo >> 16) == 0x24a5,
                    "Unexpected LCS sprite binding");
            const auto at = ((hi & 65535) << 16) + int16_t(lo & 65535) - 0xff000;
            const auto key = LowerCase(NameAt(exe, at, 32));
            const bool present = icons.contains(key);
            if (present)
            {
                Append(body, CBlockTexture::Convert(m_Disc.GameData(), icons.at(key), key));
                ++count;
            }
            rows += std::to_string(i) + "\t" + key + (present ? "\t1\t" : "\t0\t");
            if (legends.contains(i))
                rows += labels.at("LG_" + TwoDigits(legends.at(i)));
            rows += "\r\n";
        }
        Require(count == 36, "Incomplete LCS sprite dictionary");
        Append(body, Chunk(3, {}));
        return {Chunk(22, body), AsBytes(rows)};
    }

    std::pair<Bytes, Bytes> CLcsHudConverter::Radar() const
    {
        std::string rows = "region\tindex\toffset\tbytes\ttile\r\n";
        std::map<unsigned, Bytes> tiles;
        std::map<std::string, Bytes> seen;
        // Each LVZ points to the tile header. Its IMG supplies the texture data.
        for (const std::string name : {"INDUST", "COMMER", "SUBURB", "UNDERG"})
        {
            const auto raw = m_Disc.Read(m_Disc.Find("MODELS/" + name + ".LVZ"));
            const auto image = m_Disc.Find("MODELS/" + name + ".IMG");
            Require(raw.size() > 6, "Invalid LVZ");
            Bytes level(16 * 1024 * 1024);
            unsigned long size = level.size(), input = raw.size() - 6;
            Require(puff(level.data(), &size, raw.data() + 2, &input) == 0 && size >= 0x340 &&
                        Word(level, 8) == size && NameAt(level, 0, 4) == "DLRW",
                    "Invalid LCS level header");
            level.resize(size);
            const auto count = Word(level, 0x338), table = Word(level, 0x33c);
            Require(table <= size && count <= (size - table) / 32, "Invalid LCS radar records");
            for (u32 i = 0; i < count; ++i)
            {
                const auto at = table + 32 * i, length = Word(level, at + 8), offset = Word(level, at + 24);
                Require(Word(level, at) == 0x746578 && (length == 64 || length == 8440) && offset <= image.size &&
                            length - 32 <= image.size - offset,
                        "Invalid LCS radar tile");
                rows += LowerCase(name) + "\t" + std::to_string(i) + "\t" + std::to_string(offset) + "\t" +
                        std::to_string(length) + "\t";
                if (length != 64)
                {
                    Bytes tile(length);
                    memcpy(tile.data(), level.data() + at, 32);
                    m_Disc.Fetch(image.at + offset, tile.data() + 32, length - 32);
                    const auto label = NameAt(tile, Word(tile, 40) + 8, 32);
                    Require(label.size() == 7 && label.starts_with("radar") &&
                                label.find_first_not_of("0123456789", 5) == std::string::npos,
                            "Unexpected radar name");
                    rows += label;
                    auto hash = RawDigest(View(tile).subspan(64, 0x2080 - 64));
                    const auto [item, added] = seen.emplace(label, hash);
                    Require(item->second == hash, "Inconsistent LCS radar tile");
                    if (added)
                    {
                        m_Poll();
                        const unsigned id = 10 * (label[5] - '0') + label[6] - '0';
                        Require(id < 64 && id != 4, "Invalid source tile index");
                        auto data = CLcsModelDecoder::Decode(std::move(tile));
                        NormalizeTextureAlpha(data);
                        Require(Word(data, 132) == 0x00800080 && Word(data, 140) == 65536 &&
                                    NameAt(data, 60, 32) == label,
                                "Invalid LCS radar image");
                        tiles.emplace(id, std::move(data));
                    }
                }
                rows += "\r\n";
            }
        }
        Require(tiles.size() == 63, "Incomplete LCS radar grid");
        // The 8 x 8 source grid lacks water square 04. Pad SA's 12 x 12 grid with its neighbour.
        const auto& water = tiles.at(3);
        for (unsigned i = 0; i < 128 * 128; ++i)
            Require(Word(water, 144 + 4 * i) == 0x00ffffff, "Expected LCS water tile");
        Bytes img = AsBytes("VER2");
        Number(img, 144);
        img.resize(3 * 2048);
        for (int i = 0; i < 144; ++i)
        {
            const int x = i % 12 - 2, y = i / 12 - 2;
            const int id = (x >= 0 && x < 8 && y >= 0 && y < 8) ? y * 8 + x : 4;
            const auto& tile = id == 4 ? water : tiles.at(id);
            const auto name = "radar" + TwoDigits(i);
            const auto at = img.size();
            const u32 sector = at / 2048, count = (tile.size() + 2047) / 2048;
            auto entry = img.data() + 8 + 32 * i;
            memcpy(entry, &sector, 4);
            memcpy(entry + 4, &count, 4);
            memcpy(entry + 8, (name + ".txd").c_str(), name.size() + 4);
            Append(img, tile);
            memset(img.data() + at + 60, 0, 32);
            memcpy(img.data() + at + 60, name.data(), name.size());
            img.resize(at + count * 2048);
        }
        return {std::move(img), AsBytes(rows)};
    }
} // namespace stories::install
