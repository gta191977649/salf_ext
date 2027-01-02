#include "Installer/StoryLights.h"
#include "Installer/RwSection.h"
#include "Installer/TextureConverter.h"
#include "Installer/Installer.h"
#include <bit>
#include <cmath>
#include <algorithm>

namespace stories::install
{
    void CStoryLights::Collect(const fs::path& root, View game)
    {
        using Point = std::array<double, 3>;
        struct tLight
        {
            Point pos;
            Bytes data;
        };
        std::map<u32, std::vector<tLight>> lights;
        const auto count = Word(game, 84), table = Word(game, 88);
        Require(count && table + 64ull * count <= game.size(), "Invalid LCS light array");
        constexpr u8 modes[]{0, 0, 1, 2, 3, 3, 4, 4, 5, 5, 6, 6, 7, 8, 9};
        for (u32 id = 0; id < Word(game, 56); ++id)
        {
            const auto model = Word(game, Word(game, 60) + 4 * id);
            if (!model)
                continue;
            const u32 n = Word(game, model + 17) & 255, first = Word(game, model + 24) & 65535;
            Require(!n || first + n <= count, "Invalid LCS effect range");
            for (u32 i = 0; i < n; i++)
            {
                const auto at = table + (first + i) * 64;
                if (game[at + 20])
                    continue;
                auto& effect = lights[id].emplace_back();
                for (int j = 0; j < 3; ++j)
                    effect.pos[j] = std::bit_cast<float>(Word(game, at + 4 * j));
                auto& data = effect.data;
                Number(data, Word(game, at + 16));
                Append(data, game.subspan(at + 24, 16));
                auto mode = game[at + 40];
                Require(mode < std::size(modes) && game[at + 44] < 8, "Unsupported LCS effect flags");
                data.push_back(modes[mode]);
                Append(data, game.subspan(at + 41, 3));
                data.push_back(game[at + 44] | ((mode < 12 && (mode & 1)) ? 0x40 : 0x60));
                for (auto field : {48, 52})
                {
                    auto tex = NameAt(game, Word(game, at + field) + 16, 32);
                    Require(tex.size() && tex.size() < 24, "Bad light texture");
                    const auto base = data.size();
                    data.resize(base + 24);
                    memcpy(data.data() + base, tex.data(), tex.size());
                }
                data.resize(76);
            }
        }
        const auto maps = root / "data/maps";
        std::set<std::string> physical;
        std::ifstream ide(maps / "lcworld.ide");
        for (std::string line; std::getline(ide, line);)
        {
            std::replace(line.begin(), line.end(), ',', ' ');
            std::istringstream row(line);
            std::string id, name, txd;
            int distance, flags;
            if (row >> id >> name >> txd >> distance >> flags && name.starts_with("lcb") && distance == 166 &&
                (!flags || flags == 0x200000))
                physical.insert(name);
        }
        std::vector<std::pair<Point, std::string>> cells;
        std::set<Point> seen;
        std::ifstream world(root / "data/lcworld.dat");
        for (std::string line; std::getline(world, line);)
        {
            if (!line.starts_with("IPL "))
                continue;
            std::ifstream page(maps / fs::path(line.substr(4)).filename());
            for (std::string entry; std::getline(page, entry);)
            {
                std::replace(entry.begin(), entry.end(), ',', ' ');
                std::istringstream row(entry);
                std::string id, name;
                int area, lod;
                double q;
                Point p;
                if (row >> id >> name >> area >> p[0] >> p[1] >> p[2] >> q >> q >> q >> q >> lod && !area &&
                    lod == -1 && physical.contains(name) && seen.insert(p).second)
                    cells.emplace_back(p, name);
            }
            Require(page.eof(), "Missing light placement page");
        }
        Require(!cells.empty(), "No exterior LCS cells");
        std::set<u32> buildings;
        std::ifstream bindings(maps / "bindings.tsv");
        for (std::string line; std::getline(bindings, line);)
        {
            std::istringstream row(line);
            std::string role;
            u32 id;
            if (row >> role >> id && role == "building")
                buildings.insert(id);
        }
        std::ifstream entities(maps / "entities.tsv");
        for (std::string line; std::getline(entities, line);)
        {
            std::istringstream row(line);
            u32 pool, slot, model, level, area;
            if (!(row >> pool >> slot >> model >> level >> area) || area || !lights.contains(model))
                continue;
            std::array<double, 16> m{};
            for (auto& v : m)
                Require(bool(row >> v), "Bad light transform");
            const bool movable = pool == 2 || buildings.contains(model);
            const auto key = (pool == 2 ? "lcm" : "lcp") + std::to_string(model) + ".dff";
            if (movable && m_Effects.contains(key))
                continue;
            for (auto& light : lights.at(model))
            {
                auto p = light.pos;
                auto target = key;
                if (!movable)
                {
                    auto v = p;
                    for (int i = 0; i < 3; ++i)
                        p[i] = v[0] * m[i] + v[1] * m[i + 4] + v[2] * m[i + 8] + m[i + 12];
                    const auto& cell = *std::ranges::min_element(cells, {},
                                                                 [&](auto& item)
                                                                 {
                                                                     auto x = p[0] - item.first[0],
                                                                          y = p[1] - item.first[1];
                                                                     return x * x + y * y;
                                                                 });
                    target = cell.second + ".dff";
                    for (int j = 0; j < 3; ++j)
                        p[j] -= cell.first[j];
                }
                auto& out = m_Effects[target];
                for (auto x : p)
                    Number(out, std::bit_cast<u32>(float(x)));
                Number(out, 0);
                Number(out, light.data.size());
                Append(out, light.data);
            }
        }
        Require(!m_Effects.empty(), "Missing LCS 2DFX records");
    }

    void CStoryLights::Attach(const std::string& name, Bytes& data)
    {
        auto node = m_Effects.extract(name);
        if (!node)
            return;
        auto& effects = node.mapped();
        Require(Word(data, 0) == 16 && Word(data, 4) <= data.size() - 12 && effects.size() / 96 <= 255,
                "Bad 2DFX clump");
        data.resize(12 + Word(data, 4));
        View body = View(data).subspan(12);
        std::vector<size_t> offsets{4};
        for (u32 tag : {26, 15, 3})
        {
            body = tRwSection::Find(body, tag);
            offsets.push_back(body.data() - data.data() - 8);
        }
        for (auto& child : tRwSection::Read(body))
            Require(child.type != 0x253f2f8, "Duplicate light effects");
        Bytes plugin;
        Number(plugin, 0x253f2f8);
        Number(plugin, 4 + effects.size());
        Number(plugin, Word(data, offsets.back() + 4));
        Number(plugin, effects.size() / 96);
        Append(plugin, effects);
        const auto at = body.data() + body.size() - data.data();
        for (auto offset : offsets)
        {
            const u32 size = Word(data, offset) + plugin.size();
            memcpy(data.data() + offset, &size, 4);
        }
        data.insert(data.begin() + at, plugin.begin(), plugin.end());
    }
    void CStoryLights::Verify() const
    {
        Require(m_Effects.empty(), "Unbound LCS light effects");
    }
} // namespace stories::install
