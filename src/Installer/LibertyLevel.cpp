#include "Installer/LibertyLevel.h"
#include "Installer/PackageTables.h"
#include "Installer/TextureConverter.h"
#include "Installer/StoryArchive.h"
extern "C"
{
#include "../../vendor/puff/puff.h"
}

namespace stories::install::liberty
{
    using namespace leeds;
    namespace
    {
        std::string Upper(std::string text)
        {
            for (auto& c : text)
                c = char(std::toupper(c));
            return text;
        }

        struct tCell
        {
            u32 x, y;
            int slot = -1, state = -1;
        };
        using Key = std::tuple<int, int, u32, u32, u32>;
    } // namespace

    CLibertyLevel::CLibertyLevel(CISOReader& disc, tRegion& region) : m_Disc(disc)
    {
        const auto path = "MODELS/" + Upper(region.name);
        m_Archive = disc.Find(path + ".IMG");
        const auto raw = disc.Read(disc.Find(path + ".LVZ"));
        Require(raw.size() > 6, "Truncated LCS level");
        m_Level.resize(16 << 20);
        unsigned long size = m_Level.size(), input = raw.size() - 6;
        Require(!puff(m_Level.data(), &size, raw.data() + 2, &input) && size >= 0x340 &&
                    Word(m_Level, 8) == size && NameAt(m_Level, 0, 4) == "DLRW",
                "Invalid LCS level");
        m_Level.resize(size);
        const auto table = Word(m_Level, 32), count = Word(m_Level, 0x19c);
        Require(table <= size && count <= (size - table) / 8, "Invalid LCS resource table");
        m_Resources.resize(count);
        for (u32 i = 0; i < count; ++i)
            if (auto p = Word(m_Level, table + i * 8))
            {
                Require(p >= 32 && p < size, "Invalid resident LCS resource");
                m_Resources[i] = {-1, p};
            }
        // The sector's 32-byte prefix is in the LVZ. Read one IMG sector at
        // a time to avoid a 302 MiB contiguous allocation in the 32-bit host.
        for (u32 at = Word(m_Level, 36); at <= size - 32 && Word(m_Level, at) == 0x57524c44; at += 32)
        {
            const auto length = Word(m_Level, at + 8), offset = Word(m_Level, at + 24);
            Require(length >= 40 && length <= (16 << 20) && Size(offset) + length - 32 <= m_Archive.size,
                    "Invalid LCS sector");
            m_Sectors.push_back({m_Archive.at + offset, length});
        }
        ReadInstances(region);
    }

    View CLibertyLevel::Sector(u32 sector) const
    {
        Require(sector < m_Sectors.size(), "Missing LCS sector");
        const auto& entry = m_Sectors[sector];
        m_Buffer.resize(entry.size);
        m_Disc.Fetch(entry.at, m_Buffer.data() + 32, entry.size - 32);
        return m_Buffer;
    }

    void CLibertyLevel::ReadInstances(tRegion& region)
    {
        const auto first = Word(m_Level, 36);
        std::map<u32, tCell> cells;
        for (u32 y = 0; y < 46; ++y)
        {
            const u32 row = 36 + 8 * y, start = Word(m_Level, row), end = Word(m_Level, row + 8);
            Require(first <= start && start <= end && end <= m_Level.size() && (end - start) % 32 == 0,
                    "Invalid LCS cell row");
            auto x = Word(m_Level, row + 4);
            for (auto p = start; p < end; p += 32, ++x)
            {
                Require(x < 40, "Bad LCS cell column");
                region.coverage.set(y * 40 + x);
                cells.emplace((p - first) / 32, tCell{x, y});
            }
        }
        const auto interiors = Word(m_Level, 0x330), table = Word(m_Level, 0x334);
        Require(table <= m_Level.size() && interiors <= (m_Level.size() - table) / 6, "Bad LCS interiors");
        for (u32 i = 0; i < interiors; ++i)
        {
            const auto p = table + 6 * i, sector = Word(m_Level, p + 2) >> 16;
            Require(
                cells.emplace(sector, tCell{m_Level[p], m_Level[p + 1], m_Level[p + 2], m_Level[p + 3]}).second,
                "Repeated LCS interior");
        }
        Require(!cells.empty() && cells.rbegin()->first < m_Sectors.size(), "Truncated LCS cell grid");
        std::set<Key> seen;
        std::vector<std::vector<u32>> resources(m_Sectors.size());
        for (u32 i = 0; i < m_Sectors.size(); ++i)
        {
            const auto data = Sector(i);
            const auto list = Word(data, 32), n = Word(data, 36) & 65535;
            Require(!n || (list >= 32 && list <= data.size() && n <= (data.size() - list) / 8),
                    "Invalid LCS resource list");
            for (u32 j = 0; j < n; ++j)
            {
                const auto id = Word(data, list + 8 * j), ptr = Word(data, list + 8 * j + 4);
                if (!ptr)
                    continue;
                Require(id < m_Resources.size() && ptr >= 32 && ptr < data.size(), "Invalid streamed resource");
                if (!m_Resources[id].second)
                    m_Resources[id] = {int(i), ptr};
                resources[i].push_back(id);
            }
            if (!cells.contains(i))
                continue;
            const auto [x, y, slot, state] = cells.at(i);
            for (u32 layer = 0; layer < 7; ++layer)
            {
                const auto start = Word(data, 40 + layer * 4), end = Word(data, 44 + layer * 4);
                Require(start >= 32 && start <= end && end <= data.size() && (end - start) % 80 == 0,
                        "Invalid LCS draw list");
                for (auto pos = start; pos < end; pos += 80)
                {
                    const auto info = Word(data, pos), id = info & 0x7fff, rid = info >> 16;
                    if (!seen.emplace(slot, state, id, rid, layer).second)
                        continue;
                    tInstance instance{slot, state, id, rid, layer, i, (info >> 15) & 1};
                    auto& m = instance.matrix;
                    for (unsigned j = 0; j < 16; ++j)
                    {
                        m[j] = std::bit_cast<float>(Word(data, pos + 16 + 4 * j));
                        Require(j % 4 == 3 || std::isfinite(m[j]), "Invalid LCS world transform");
                    }
                    m[12] += 100. * x - 1950 - 50 * (y & 1);
                    m[13] += 86.6 * y - 1956.7;
                    region.instances.push_back(instance);
                }
            }
            const auto swaps = Word(data, 72) & 65535, offset = Word(data, 76);
            Require(!swaps || (offset >= 32 && offset <= data.size() && swaps <= (data.size() - offset) / 4),
                    "Bad LCS sector swaps");
            for (u32 j = 0; j < swaps; ++j)
            {
                const auto word = Word(data, offset + 4 * j);
                m_Swaps.push_back({i, word & 255, (word >> 8) & 255, word >> 16});
            }
        }
        std::erase_if(region.instances, [&](const tInstance& row)
                      { return row.slot >= 0 && seen.contains({-1, -1, row.id, row.resource, row.layer}); });
        std::map<u32, Pair> groups, times;
        std::map<u32, std::set<Pair>> childGroups, childTimes;
        const auto swaps = Word(m_Level, 0x320), at = Word(m_Level, 0x324);
        Require(at <= m_Level.size() && swaps <= (m_Level.size() - at) / 4, "Bad LCS swap table");
        auto window = [](u32 g, u32 s)
        {
            Require((g & 127) <= 24 && s <= 24, "Invalid LCS time window");
            return Pair{int(s), int(g & 127)};
        };
        for (u32 j = 0; j < swaps; ++j)
        {
            const auto w = Word(m_Level, at + 4 * j), g = w & 255, s = (w >> 8) & 255;
            if (g < 128)
                groups[w >> 16] = {int(g), int(s)};
            else if (g != 255)
                times[w >> 16] = window(g, s);
        }
        for (auto [sector, g, s, child] : m_Swaps)
        {
            Require(child < resources.size(), "Bad LCS child sector");
            for (auto rid : resources[child])
            {
                if (g < 128)
                    childGroups[rid].insert(Pair{int(g), int(s)});
                else if (g != 255)
                    childTimes[rid].insert(window(g, s));
            }
        }
        // A shared raster can occur in several swap windows. Only the
        // geometry entry and the instance's own state govern visibility.
        for (auto& row : region.instances)
        {
            const auto& states = childGroups[row.resource];
            const auto& hours = childTimes[row.resource];
            if (row.slot >= 0)
                row.swap = Pair{row.slot, row.state};
            else if (groups.contains(row.id))
                row.swap = groups.at(row.id);
            else if (states.size() == 1)
                row.swap = *states.begin();
            if (times.contains(row.id))
            {
                row.hours = times.at(row.id);
                Require(hours.empty() || hours.contains(*row.hours), "Conflicting LCS time windows");
            }
            else if (hours.size() == 1)
                row.hours = *hours.begin();
            else if (!hours.empty())
            {
                for (int h = 0; h < 24; ++h)
                    Require(std::ranges::any_of(hours,
                                                [&](auto interval)
                                                {
                                                    auto [on, off] = interval;
                                                    return on <= off ? (h >= on && h < off) : (h >= on || h < off);
                                                }),
                            "Disjoint LCS time windows");
            }
        }
    }

    CLibertyLevel::tResource CLibertyLevel::Resource(u32 id) const
    {
        Require(id < m_Resources.size() && m_Resources[id].second, "Missing LCS resource");
        auto [sector, ptr] = m_Resources[id];
        return {sector < 0 ? View(m_Level) : Sector(sector), ptr};
    }

    void CLibertyLevel::Strips(u32 id, const std::function<void(View, View)>& visit) const
    {
        auto [data, p] = Resource(id);
        const auto word = Word(data, p), count = word & 65535, header = word >> 16;
        u32 cursor = p + 4 + header;
        Require(count <= 2048 && header >= count * 22 && cursor <= data.size(), "Bad LCS geometry header");
        for (u32 i = 0; i < count; ++i)
        {
            auto mesh = data.subspan(p + 4 + i * 22, 22);
            auto length = (Word(mesh, 0) >> 16) & 32767;
            Require(length <= data.size() - cursor, "Truncated LCS geometry");
            visit(mesh, data.subspan(cursor, length));
            cursor += length;
        }
    }

    tRaster CLibertyLevel::Raster(u32 id) const
    {
        auto [data, p] = Resource(id);
        return leeds::Raster(data, p);
    }

    std::string CLibertyLevel::Signature(u32 id)
    {
        // Buffer strip headers before opening a raster in another sector.
        Bytes contents;
        std::vector<std::pair<u32, u32>> offsets;
        Strips(id,
               [&](View head, View vif)
               {
                   offsets.emplace_back(Word(head, 0) & 65535, contents.size());
                   contents.resize(contents.size() + 32);
                   Append(contents, head.subspan(2, 8));
                   Append(contents, vif);
               });
        for (auto [tid, at] : offsets)
        {
            auto& hash = m_Images[tid];
            if (hash.empty())
                hash = RawDigest(Raster(tid).levels.front());
            memcpy(contents.data() + at, hash.data(), 32);
        }
        return Hash256(contents);
    }

    std::vector<tStrip> CLibertyLevel::Mesh(u32 id) const
    {
        std::vector<tStrip> strips;
        Strips(id,
               [&](View head, View vif)
               {
                   const auto uv = Word(head, 4);
                   strips.push_back({Word(head, 0) & 65535, int16_t(Word(head, 8)),
                                     leeds::Mesh(vif, Half(uv), Half(uv >> 16))});
               });
        return strips;
    }

    const tTexture& CLibertyLevel::Texture(u32 id, const std::string& region, bool runtime)
    {
        auto [it, added] = m_Textures.try_emplace(id);
        if (added)
        {
            auto [data, p] = Resource(id);
            auto raster = leeds::Raster(data, p);
            auto& t = it->second;
            t.name = "lc" + (runtime ? region.substr(0, 3) : region) + std::to_string(id);
            t.native = leeds::Texture(t.name, raster, runtime);
            t.maximum = int(raster.levels.size()) - 1;
            t.clamp = (Word(data, p + 4) >> 18) & 3;
        }
        return it->second;
    }

    void Write(const fs::path& path, const std::string& text)
    {
        Safe(path);
        std::ofstream out(path);
        out << text;
        out.close();
        Require(out.good() && !text.empty(), "Cannot write " + path.string());
    }

    void WriteArchive(const fs::path& path, const Assets& members)
    {
        CStoryArchive archive(path, members.size());
        for (const auto& [name, data] : members)
            archive.Add(name, data);
        archive.Close();
    }
    void Pages(const fs::path& root, const std::string& base, const std::vector<std::string>& rows, u32 count,
               std::string& list)
    {
        for (u32 start = 0; start < rows.size(); start += count)
        {
            const auto file = base + std::to_string(start / count) + ".ipl";
            std::string text = "inst\n";
            for (u32 i = start; i < rows.size() && i < start + count; ++i)
                text += rows[i] + "\n";
            Write(root / "data/maps" / file, text + "end\n");
            list += "IPL UPDATE\\GTALCS\\DATA\\MAPS\\" + Upper(file) + "\n";
        }
    }

    std::string Placement(const Matrix& matrix, const char* sep, Basis* scale)
    {
        const auto frame = LocalRotation(matrix);
        std::string row = CPackageTables::Decimal(matrix[12]);
        for (int j = 13; j <= 14; ++j)
            row += sep + CPackageTables::Decimal(matrix[j]);
        if (scale)
        {
            for (unsigned i = 0; i < 3; ++i)
            {
                if (!frame.valid)
                    std::copy_n(matrix.begin() + 4 * i, 3, (*scale)[i].begin());
                else
                {
                    double value = 0;
                    for (unsigned j = 0; j < 3; ++j)
                        value += matrix[4 * i + j] * frame.axes[i][j];
                    (*scale)[i][i] = Round(value, 4);
                }
            }
        }
        // IPL rotations are read into floats. Use that precision here so
        // x86 and x64 math-library rounding cannot change the receipt.
        if (frame.valid)
            for (auto v : Quaternion(frame.degrees))
                row += sep + CPackageTables::Decimal(float(v));
        else
            for (auto v : {"0", "0", "0", "1"})
            {
                row += sep;
                row += v;
            }
        return row;
    }

    void CLibertyLevel::Export(const tRegion& region, const fs::path& root, int& next, std::string& list,
                               const std::function<void()>& poll)
    {
        struct tModel
        {
            int slot = -1;
            std::string name = "empty";
            u32 distance = 0;
        };
        std::map<std::pair<u32, Basis>, tModel> models;
        std::vector<tModel*> order;
        std::map<std::string, std::vector<tTextureGroup>> groups;
        auto& batch = groups["lc" + region.name];
        Assets assets;
        std::vector<std::string> instances;
        std::ostringstream records, swaps;
        records << "slot\tstate\tinstance\tresource\tpass\tsector\tflag\tid\tmodel\tx\ty\tz\tqx\tqy\tqz\tqw\n";
        for (const auto& row : region.instances)
        {
            Basis axes{};
            auto transform = Placement(row.matrix, "\t", &axes);
            auto [it, added] = models.try_emplace({row.resource, axes});
            auto& model = it->second;
            if (added)
            {
                if (models.size() % 32 == 1)
                    poll();
                tMesh mesh;
                tTextureGroup group;
                std::map<tVertex, u32> vertices;
                for (const auto& strip : Mesh(row.resource))
                {
                    const auto& t = Texture(strip.texture, region.name, false);
                    group.required.emplace_back(t.name, &t.native);
                    const auto mat = mesh.materials.size();
                    mesh.materials.emplace_back(t.name, t.maximum ? 6 : 2);
                    std::vector<u32> indices;
                    for (auto v : strip.vertices)
                    {
                        auto [index, fresh] = vertices.emplace(v, vertices.size());
                        if (fresh)
                        {
                            const auto p = v.pos;
                            for (unsigned i = 0; i < 3; ++i)
                                v.pos[i] = 0. + p[0] * axes[0][i] + p[1] * axes[1][i] + p[2] * axes[2][i];
                            mesh.vertices.push_back(v);
                        }
                        indices.push_back(index->second);
                    }
                    for (u32 i = 2; i < indices.size(); ++i)
                    {
                        auto a = indices[i - 2], b = indices[i - 1], c = indices[i];
                        if (i & 1)
                            std::swap(b, c);
                        if (a != b && b != c && c != a)
                            mesh.faces.push_back({a, b, c, mat});
                    }
                }
                if (!mesh.faces.empty())
                {
                    Require(next >= 1100, "LCS regional model capacity");
                    model.slot = next--;
                    model.name = "lc" + region.name.substr(0, 3) + std::to_string(models.size() - 1);
                    assets.emplace_back(model.name + ".dff", mesh.Dff(model.name, mesh.Bounds()));
                    order.push_back(&model);
                    batch.push_back(std::move(group));
                }
            }
            records << row.slot << '\t' << row.state << '\t' << row.id << '\t' << row.resource << '\t' << row.layer
                    << '\t' << row.sector << '\t' << row.flag << '\t' << model.slot << '\t' << model.name << '\t'
                    << transform << '\n';
            if (model.slot < 0)
                continue;
            constexpr u32 distances[] = {900, 500, 300, 250, 250, 250, 250};
            model.distance = std::max(model.distance, distances[row.layer]);
            if (row.slot < 0)
            {
                std::string text = std::to_string(model.slot) + ", " + model.name + ", 0, ";
                for (char c : transform)
                    if (c == '\t')
                        text += ", ";
                    else
                        text += c;
                instances.push_back(text + ", -1");
            }
        }
        for (auto& [name, data] : PackTextures(groups))
            assets.emplace_back(name, std::move(data));
        WriteArchive(root / "models" / (region.name + ".img"), assets);
        m_Textures.clear();
        std::string definitions = "objs\n";
        for (unsigned i = 0; i < order.size(); ++i)
        {
            auto& model = *order[i];
            definitions += std::to_string(model.slot) + ", " + model.name + ", " + batch[i].name + ", " +
                           std::to_string(model.distance) + ", 0\n";
        }
        swaps << "sector\tslot\tstate\tchild\n";
        for (auto [sector, g, s, c] : m_Swaps)
            swaps << sector << '\t' << g << '\t' << s << '\t' << c << '\n';
        const auto maps = root / "data/maps";
        Write(maps / (region.name + ".ide"), definitions + "end\n");
        Write(maps / (region.name + ".tsv"), records.str());
        Write(maps / (region.name + ".swaps"), swaps.str());
        Pages(root, region.name, instances, 2000, list);
    }
} // namespace stories::install::liberty
