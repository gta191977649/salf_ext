#include "Installer/BuildingConverter.h"
#include "Installer/Overrides.h"
#include "Core/Vector.h"
#include <array>
#include <cfloat>
#include <cmath>
extern "C"
{
#include "../../vendor/puff/puff.h"
}

namespace stories::install
{
    Bytes ConvertBreakable(View vertices, View uv, View colours, std::span<const tBreakFace> faces,
                           std::span<const tBreakMaterial> materials)
    {
        // Build the SA Breakable plugin stream from the final bound mesh.
        // Texture names and face indices already reflect any model overrides.
        const size_t count = vertices.size() / 12;
        if (!count || count > UINT16_MAX || vertices.size() != count * 12 || faces.empty() ||
            faces.size() > UINT16_MAX || materials.empty() || materials.size() > UINT16_MAX ||
            (!uv.empty() && uv.size() != count * 8) || (!colours.empty() && colours.size() != count * 4))
            return {};
        // Non-null section marker followed by 0x34 bytes of BreakInfo_t.
        // The native reader fixes up the pointer fields on allocation.
        const u32 header[14] = {1, 0, u32(count), 0, 0, 0, u32(faces.size()), 0, 0, u32(materials.size())};
        Bytes result;
        result.reserve(sizeof(header) + 24 * count + 8 * faces.size() + 76 * materials.size());
        const auto append = [&](const void* data, size_t length) {
            auto p = static_cast<const u8*>(data);
            result.insert(result.end(), p, p + length);
        };
        append(header, sizeof(header));
        append(vertices.data(), vertices.size());
        if (uv.empty())
            result.insert(result.end(), count * 8, 0);
        else
            append(uv.data(), uv.size());
        if (colours.empty())
            result.insert(result.end(), count * 4, 255);
        else
            append(colours.data(), colours.size());
        for (const auto& face : faces)
        {
            if (face.material >= materials.size() || face.vertex[0] >= count || face.vertex[1] >= count ||
                face.vertex[2] >= count)
                return {};
            append(face.vertex, 6);
        }
        for (const auto& face : faces)
            append(&face.material, 2);
        for (const auto& material : materials)
            append(material.name, 32);
        for (const auto& material : materials)
            append(material.mask, 32);
        for (const auto& material : materials)
            append(material.diffuse, sizeof(material.diffuse));
        return result;
    }

    Bytes ExtractEmpireModels(CISOReader& disc)
    {
        // SLUS-21590 0x2E3638 loads six names per business, starting with
        // type one. 0x2E4EAC selects the damaged bank after the three scales.
        const auto elf = disc.Read(disc.Find("SLUS_215.90"));
        const auto game = disc.GameData();
        const auto table = Word(game, 0x3C), count = Word(game, 0x38);
        Require(count == 7941, "invalid model directory");
        std::map<uint32_t, unsigned> models;
        for (unsigned i = 0; i < count; ++i)
            if (const auto model = Word(game, table + 4 * i))
                models.emplace(Word(game, model + 8), i);
        std::ostringstream out;
        for (unsigned i = 6; i < 42; ++i)
        {
            const auto address = Word(elf, 0x488068 - 0xFF000 + 4 * i);
            Require(address >= 0xFF000 && address - 0xFF000 + 24ULL <= elf.size(), "invalid empire model name");
            const auto name = NameAt(elf, address - 0xFF000, 24);
            Require(name.starts_with("eb_"), "invalid empire model");
            uint32_t key = 0xffffffff;
            for (unsigned char c : name)
            {
                key ^= std::toupper(c);
                for (int bit = 0; bit < 8; ++bit)
                    key = (key >> 1) ^ ((key & 1) ? 0xedb88320u : 0u);
            }
            Require(models.contains(key), "unresolved empire model");
            const auto model = models.at(key);
            const int group = int16_t(Word(game, Word(game, table + model * 4) + 32));
            Require(group >= 0 && group < 63, "invalid empire point group");
            out << i / 6 << ' ' << i % 3 + 1 << ' ' << (i % 6 >= 3) << ' ' << model << ' ' << group << '\n';
        }
        return AsBytes(out.str());
    }

    Bytes ExtractLibertyLods(CISOReader& disc)
    {
        // SLUS-21423 0x2007B0 draws the current sector's 80-byte instances.
        // Retain membership before the worker flattens repeated references.
        struct tDraw
        {
            std::array<float, 12> basis;
            double x, y, z;
            double nearest = DBL_MAX;
            std::set<u32> sectors;
        };
        std::ostringstream out;
        for (std::string region : {"indust", "commer", "suburb", "underg"})
        {
            auto path = "MODELS/" + region;
            for (char& c : path)
                c = char(std::toupper(c));
            const auto raw = disc.Read(disc.Find(path + ".LVZ"));
            const auto archive = disc.Find(path + ".IMG");
            Require(raw.size() > 6, "Truncated LCS level");
            Bytes level(16 << 20);
            unsigned long size = level.size(), input = raw.size() - 6;
            Require(puff(level.data(), &size, raw.data() + 2, &input) == 0 && size >= 0x19C &&
                        NameAt(level, 0, 4) == "DLRW" && Word(level, 8) == size,
                    "Invalid LCS sector directory");
            level.resize(size);
            std::map<std::tuple<u32, u32, u32>, tDraw> draws;
            for (u32 y = 0; y < 46; ++y)
            {
                const auto row = 36 + y * 8, first = Word(level, row), end = Word(level, row + 8);
                Require(first <= end && end <= size && (end - first) % 32 == 0, "Invalid LCS sector row");
                auto x = Word(level, row + 4);
                for (auto h = first; h < end; h += 32, ++x)
                {
                    const auto length = Word(level, h + 8), offset = Word(level, h + 24);
                    // The 32-byte prefix resides in the LVZ directory, even at IMG offset zero.
                    Require(length >= 72 && Size(offset) + length - 32 <= archive.size,
                            "Invalid LCS sector extent");
                    const double ox = 100.0 * x - 1950 - 50 * (y & 1), oy = 86.6 * y - 1956.7;
                    u8 header[40];
                    disc.Fetch(archive.at + offset, header, sizeof header);
                    Require(x < 40, "Invalid LCS sector column");
                    for (u32 pass = 1; pass <= 6; ++pass)
                    {
                        const auto a = Word(header, 8 + pass * 4), b = Word(header, 12 + pass * 4);
                        Require(a <= b && a >= 32 && b <= length && (b - a) % 80 == 0, "Invalid LCS pass");
                        if (a == b)
                            continue;
                        Bytes list(b - a);
                        disc.Fetch(archive.at + offset - 32 + a, list.data(), b - a);
                        for (u32 p = 0; p < list.size(); p += 80)
                        {
                            const auto key = Word(list, p);
                            auto& draw = draws[{pass, key & 0x7FFF, key >> 16}];
                            float m[16];
                            std::memcpy(m, list.data() + p + 16, sizeof m);
                            if (draw.sectors.empty())
                            {
                                std::copy_n(m, 12, draw.basis.begin());
                                draw.x = ox + m[12];
                                draw.y = oy + m[13];
                                draw.z = m[14];
                            }
                            draw.nearest = std::min(draw.nearest, std::hypot(double(m[12]), double(m[13])));
                            draw.sectors.insert(y * 40 + x);
                        }
                    }
                }
            }
            // SLUS-21423 0x1FDF38 selects one staggered observer cell. A
            // pass-1 draw can replace parts of several different SA atomics.
            // Preserve each draw's actual membership before joining materials.
            for (const auto& [key, draw] : draws)
            {
                const auto [pass, id, rid] = key;
                out << "draw " << region << ' ' << pass << ' ' << id << ' ' << rid;
                for (auto sector : draw.sectors)
                    out << ' ' << sector;
                out << '\n';
            }
            // The exterior banks store detail and distant variants under
            // consecutive identities in the SAME pass. Ignore co-visible layers.
            for (const auto& [key, nearDraw] : draws)
            {
                const auto [pass, id, rid] = key;
                if (pass != 3 && pass != 6)
                    continue;
                for (auto it = draws.lower_bound({pass, id + 1, 0}); it != draws.end(); ++it)
                {
                    const auto [otherPass, otherId, otherRid] = it->first;
                    if (otherPass != pass || otherId != id + 1)
                        break;
                    const auto& farDraw = it->second;
                    if (rid == otherRid || nearDraw.basis != farDraw.basis ||
                        nearDraw.nearest >= farDraw.nearest ||
                        std::hypot(nearDraw.x - farDraw.x, nearDraw.y - farDraw.y, nearDraw.z - farDraw.z) >
                            0.00025 ||
                        std::any_of(nearDraw.sectors.begin(), nearDraw.sectors.end(),
                                    [&](u32 h) { return farDraw.sectors.contains(h); }))
                        continue;
                    out << region << ' ' << pass << ' ' << id << ' ' << rid << ' ' << otherId << ' ' << otherRid
                        << '\n';
                }
            }
        }
        return AsBytes(out.str());
    }

    Bytes ExtractBuildingData(CISOReader& disc)
    {
        // Both US island LVZ files contain the same 180 swap bindings, in
        // entity order. Keep the first binding even when the scenery has
        // other layers sharing the same key and state.
        const auto raw = disc.Read(disc.Find("MAINLA.LVZ"));
        Require(Hash256(raw) == "6c7bab7a12d0b61ddd9c527ba5b4a6cf5f0e89593edda2fcf02a693a805e1e6e",
                "invalid building table source");
        Bytes level(5567320);
        unsigned long size = level.size(), input = raw.size() - 6;
        Require(puff(level.data(), &size, raw.data() + 2, &input) == 0 && size == level.size() &&
                    input == raw.size() - 6 && NameAt(level, 0, 4) == "DLRW" && Word(level, 8) == size &&
                    Word(level, 0x2D0) == 180,
                "invalid island building data");
        const auto game = disc.GameData();
        const auto pool = Word(game, 0x24), models = Word(game, 0x3C), groups = Word(game, 0x94);
        const auto base = Word(game, pool), swaps = Word(level, 0x2D4);
        Require(Word(game, groups) == 63 && Word(game, pool + 8) == 6858, "invalid building metadata");
        auto number = [&](size_t at)
        {
            const auto value = std::bit_cast<float>(Word(game, at));
            Require(std::isfinite(value), "invalid building coordinate");
            return value;
        };
        std::ostringstream out;
        out.imbue(std::locale::classic());
        out.precision(9);
        for (unsigned i = 0; i < 180; ++i)
        {
            const auto p = swaps + i * 28, id = Word(level, p), model = Word(level, p + 16);
            Require(id < 6858 && model < Word(game, 0x38), "bad building slot");
            const auto info = Word(game, models + model * 4);
            Require(info != 0, "missing swap model");
            const auto group = int16_t(Word(game, info + 0x20));
            Require(group >= -1 && group < 63, "invalid building group");
            out << Word(level, p + 4) << ' ' << Word(level, p + 8) << ' ' << id << ' ' << model << ' ' << group;
            const auto matrix = base + id * 96;
            for (unsigned row = 0; row < 4; ++row)
                for (unsigned axis = 0; axis < 3; ++axis)
                    out << ' ' << number(matrix + row * 16 + axis * 4);
            // LVZ records carry both sides of a replacement, even for
            // exterior-only swaps that have no room or entrance.
            const auto original = Word(level, p + 12);
            Require(original < Word(game, 0x38), "invalid base building");
            out << ' ' << original << '\n';
        }
        unsigned total = 0;
        for (unsigned i = 0; i < 63; ++i)
        {
            const auto count = Word(game, groups + i * 8 + 4), first = Word(game, groups + i * 8 + 8);
            Require(first + 48ULL * count <= game.size(), "invalid building points");
            for (unsigned j = 0; j < count; ++j)
            {
                const auto p = first + 48 * j;
                out << i << ' ' << unsigned(game[p]) << ' ' << unsigned(game[p+1]) << ' ' << unsigned(game[p+2])
                    << ' ' << number(p + 16) << ' ' << number(p + 20) << ' ' << number(p + 24)
                    << ' ' << number(p + 32) << '\n';
                ++total;
            }
        }
        Require(total == 1239, "incomplete building point data");
        return AsBytes(out.str());
    }

    namespace
    {
        struct tMapModel
        {
            std::string hours;
            float distance{};
            std::array<float, 4> sphere{};
            bool lod{};
        };

        // Use the bounds of the published collision bank, including offsets
        // introduced when geometry was rebased into local model coordinates.
        void ReadBounds(const fs::path& path, std::map<std::string, tMapModel>& models)
        {
            std::ifstream in(path, std::ios::binary);
            u32 header[2];
            if (!in.read((char*)header, 8) || header[0] != 0x32524556 || header[1] > 40000)
                return;
            std::vector<tOverrideEntry> entries(header[1]);
            if (!in.read((char*)entries.data(), entries.size() * 32))
                return;
            for (const auto& entry : entries)
            {
                if (entry.compressed || !NameAt(View((const u8*)entry.name, 24), 0, 24).ends_with(".col"))
                    continue;
                in.seekg(Size(entry.sector) * 2048);
                for (size_t left = size_t(entry.blocks) * 2048; left >= 120;)
                {
                    std::array<u8, 72> data;
                    if (!in.read((char*)data.data(), data.size()) || NameAt(data, 0, 4) != "COL3")
                        break;
                    const auto size = Word(data, 4);
                    if (size < 112 || size > left - 8)
                        break;
                    if (auto it = models.find(NameAt(data, 8, 22)); it != models.end())
                        memcpy(it->second.sphere.data(), data.data() + 56, 16);
                    in.seekg(size + 8 - data.size(), std::ios::cur);
                    left -= size + 8;
                }
            }
        }
    } // namespace

    namespace
    {
        // The LCS converter writes one uncompressed RenderWare geometry per sector DFF.
        View GeometryPoints(View data)
        {
            for (u32 type : {16u, 26u, 15u, 1u})
            {
                while (data.size() >= 12 && Word(data, 0) != type)
                {
                    const auto length = Size(Word(data, 4)) + 12;
                    if (length > data.size())
                        return {};
                    data = data.subspan(length);
                }
                if (data.size() < 12 || Word(data, 4) > data.size() - 12)
                    return {};
                data = data.subspan(12, Word(data, 4));
            }
            if (data.size() < 16 || Word(data, 12) != 1)
                return {};
            const auto flags = Word(data, 0);
            const Size count = Word(data, 8);
            const Size stride = ((flags & 8) ? 4 : 0) + 8 * ((flags >> 16) & 255);
            const Size offset = 16 + count * stride + 8ULL * Word(data, 4) + 24;
            if ((flags & 0x1000000) || offset + 12ULL * count > data.size() || !Word(data, offset - 8))
                return {};
            return data.subspan(offset, count * sizeof(CVector));
        }

        Bytes ReadGeometry(std::ifstream& in, const tOverrideEntry& entry)
        {
            Bytes model(Size(entry.blocks) * 2048);
            Require(!entry.compressed && in.seekg(Size(entry.sector) * 2048).read(
                        reinterpret_cast<char*>(model.data()), model.size()), "Invalid LCS sector geometry");
            return model;
        }
    }

    std::map<std::string, Bytes> ConvertLibertyCranes(const CResourceManifest& manifest, std::ifstream& archive,
                                                     const std::vector<tOverrideEntry>& entries)
    {
        // The static sector passes also contain the movable crane. Leave the
        // tower and unrelated geometry in shared batches intact. Match both
        // detail levels against the separately mounted original arm mesh.
        std::string member;
        int source = -1;
        std::ifstream bindings(manifest.Get("MODEL_BINDINGS").absolute);
        for (std::string line; std::getline(bindings, line);)
        {
            std::istringstream row(line);
            std::string kind, old, name, hash, original;
            int slot, id;
            if (row >> kind >> id >> slot >> old >> name >> hash >> original && original == "crusher_crane")
            {
                member = name + ".dff";
                source = id;
                break;
            }
        }
        if (member.empty())
            return {};
        Bytes model;
        for (const auto& img : manifest.m_Archives)
        {
            if (!img.owned)
                continue;
            std::ifstream file(img.path.absolute, std::ios::binary);
            u32 header[2];
            if (!file.read((char*)header, 8) || header[0] != 0x32524556 || header[1] > 40000)
                continue;
            std::vector<tOverrideEntry> directory(header[1]);
            if (!file.read((char*)directory.data(), directory.size() * sizeof(tOverrideEntry)))
                continue;
            for (const auto& entry : directory)
                if (entry.GetKey() == member)
                {
                    model = ReadGeometry(file, entry);
                    break;
                }
            if (!model.empty())
                break;
        }
        const auto points = GeometryPoints(model);
        if (points.empty())
            return {};
        std::vector<CVector> arm(points.size() / sizeof(CVector));
        std::memcpy(arm.data(), points.data(), points.size());
        auto low = arm.front(), high = arm.front();
        for (const auto v : arm)
        {
            low = {std::min(low.x, v.x), std::min(low.y, v.y), std::min(low.z, v.z)};
            high = {std::max(high.x, v.x), std::max(high.y, v.y), std::max(high.z, v.z)};
        }
        std::vector<CVector> pivots;
        std::ifstream entities(manifest.Get("ENTITIES").absolute);
        for (std::string line; std::getline(entities, line);)
        {
            std::istringstream row(line);
            int pool, index, slot, level, area;
            if (!(row >> pool >> index >> slot >> level >> area) || pool || slot != source)
                continue;
            float matrix[16];
            for (auto& v : matrix)
                Require(bool(row >> v), "Invalid crane placement");
            pivots.push_back({matrix[12], matrix[13], matrix[14]});
        }
        std::map<std::string, CVector> origins;
        for (const auto& [key, path] : manifest.m_Placements)
        {
            std::ifstream in(path.absolute);
            for (std::string line; std::getline(in, line);)
            {
                if (line.find("lcb") == std::string::npos)
                    continue;
                std::replace(line.begin(), line.end(), ',', ' ');
                std::istringstream row(line);
                int modelId, area;
                std::string name;
                CVector origin;
                if (row >> modelId >> name >> area >> origin.x >> origin.y >> origin.z && !area)
                    for (auto pivot : pivots)
                        if ((origin - pivot).GetLength() < 128.f)
                            origins.emplace(name + ".dff", pivot - origin);
            }
        }
        std::map<std::string, Bytes> converted;
        for (const auto& entry : entries)
        {
            const auto found = origins.find(entry.GetKey());
            if (found == origins.end())
                continue;
            auto data = ReadGeometry(archive, entry);
            const auto vertices = GeometryPoints(data);
            if (vertices.empty())
                continue;
            const auto offset = vertices.data() - data.data();
            std::vector<size_t> matched;
            for (size_t i = 0; i < vertices.size(); i += sizeof(CVector))
            {
                CVector p;
                std::memcpy(&p, vertices.data() + i, sizeof p);
                const auto local = p - found->second;
                // SLUS-21423 sector quantisation and alternate placement
                // rotations move the tip up to 0.304 m from its source.
                constexpr float tolerance = .32f;
                if (local.x < low.x - tolerance || local.x > high.x + tolerance ||
                    local.y < low.y - tolerance || local.y > high.y + tolerance ||
                    local.z < low.z - tolerance || local.z > high.z + tolerance)
                    continue;
                if (std::ranges::any_of(arm, [&](CVector v) { return (v - local).GetLength() < tolerance; }))
                    matched.push_back(i);
            }
            if (matched.empty())
                continue;
            // Collapse the duplicate vertices in both the triangle and
            // BinMesh passes without changing indices, materials or UVs.
            for (auto i : matched)
                std::memcpy(data.data() + offset + i, &found->second, sizeof(CVector));
            converted.emplace(found->first, std::move(data));
        }
        return converted;
    }

    std::map<size_t, std::string> ConvertPlacements(const CResourceManifest& manifest,
                                                    const std::map<std::string, std::string>& mods)
    {
        // Never infer render pairs from LCS physical proxies. Sector batches
        // can have the same origin even when their surfaces are unrelated.
        const bool vcs = manifest.m_Story == eStory::VCS;
        std::map<std::string, tMapModel> models;
        std::ifstream bindings(manifest.Get("MODEL_BINDINGS").absolute);
        for (std::string line; std::getline(bindings, line);)
        {
            std::istringstream row(line);
            std::string kind, old, name, hash, original;
            int source, slot;
            if (row >> kind >> source >> slot >> old >> name && source >= 0 && kind != "weapon" &&
                !mods.contains(name + ".dff"))
            {
                row >> hash >> original;
                models[name].lod = name.starts_with("lod") || original.starts_with("lod");
            }
        }
        for (const auto& file : manifest.m_Definitions)
        {
            std::ifstream in(file);
            for (std::string line; std::getline(in, line);)
            {
                std::replace(line.begin(), line.end(), ',', ' ');
                std::istringstream row(line);
                int slot;
                std::string name, txd;
                unsigned flags;
                float distance;
                if (row >> slot >> name >> txd >> distance >> flags && models.contains(name))
                {
                    auto& model = models.at(name);
                    model.distance = distance;
                    std::getline(row, model.hours);
                }
            }
        }
        if (vcs)
            for (const auto& img : manifest.m_Archives)
                if (img.owned)
                    ReadBounds(img.path.absolute, models);

        struct tRow
        {
            std::string prefix;
            size_t page;
            int parent, index{};
            tMapModel* model{};
            tRow* lod{};
            tRow* copy{};
            bool children{};
        };
        std::map<size_t, std::vector<tRow>> pages;
        std::map<std::array<double, 7>, std::vector<tRow*>> groups;
        std::set<size_t> changed;
        for (const auto& [key, path] : manifest.m_Placements)
        {
            // Limit conversion to generated, plain inst pages. Keep custom
            // sections, binary IPLs and mixed lists entirely in the host.
            std::ifstream in(path.absolute);
            std::string line;
            if (!std::getline(in, line) || line != "inst")
                continue;
            auto& rows = pages[key];
            std::vector<std::array<double, 7>> transforms;
            while (std::getline(in, line) && line != "end" && rows.size() < 4096)
            {
                const auto comma = line.rfind(',');
                if (comma == std::string::npos)
                    break;
                auto prefix = line.substr(0, comma);
                std::replace(line.begin(), line.end(), ',', ' ');
                std::istringstream row(line);
                int slot, area, parent;
                std::string name;
                std::array<double, 7> m;
                row >> slot >> name >> area;
                for (auto& v : m)
                    row >> v;
                if (!(row >> parent) || !(row >> std::ws).eof() || parent < -1 ||
                    !std::ranges::all_of(m, [](double v) { return std::isfinite(v); }))
                    break;
                transforms.push_back(m);
                rows.push_back({std::move(prefix), key, parent});
                if (!area && models.contains(name) && models.at(name).distance > 0)
                    rows.back().model = &models.at(name);
            }
            if (line != "end" || !(in >> std::ws).eof() ||
                std::ranges::any_of(rows, [&](const auto& r) { return r.parent >= int(rows.size()); }))
            {
                pages.erase(key);
                continue;
            }
            for (size_t i = 0; i < rows.size(); ++i)
            {
                auto& row = rows[i];
                if (row.parent >= 0)
                {
                    row.lod = &rows[row.parent];
                    row.lod->children = true;
                }
                if (row.model)
                    groups[transforms[i]].push_back(&row);
            }
        }

        for (const auto& [transform, group] : groups)
        {
            std::map<std::pair<tMapModel*, tRow*>, tRow*> unique;
            for (auto* row : group)
            {
                auto [it, added] = unique.try_emplace({row->model, row->lod}, row);
                if (!added && it->second->page == row->page)
                {
                    row->copy = it->second;
                    it->second->children |= row->children;
                    changed.insert(row->page);
                }
            }
            if (!vcs)
                continue;
            // reLCS Renderer: compare bound centres and radii. Require the
            // same exterior transform, time window and an unambiguous pair.
            std::map<tRow*, std::vector<tRow*>> options;
            std::map<tRow*, int> uses;
            for (auto* distant : group)
            {
                const auto& f = *distant->model;
                if (distant->copy || distant->children || distant->lod || !f.lod || f.distance <= 300 || !(f.sphere[3] > 0))
                    continue;
                for (auto* detail : group)
                {
                    const auto& n = *detail->model;
                    if (detail->copy || detail->children || detail->lod || n.lod || n.distance > 300 || n.hours != f.hours)
                        continue;
                    const auto& a = f.sphere;
                    const auto& b = n.sphere;
                    if (b[3] >= .6f * a[3] && b[3] <= 1.6f * a[3] &&
                        std::hypot(a[0] - b[0], a[1] - b[1], a[2] - b[2]) < std::max(3.f, .1f * a[3]))
                    {
                        options[distant].push_back(detail);
                        ++uses[detail];
                    }
                }
            }
            for (auto& [distant, candidates] : options)
            {
                if (candidates.size() != 1 || uses[candidates.front()] != 1)
                    continue;
                auto* detail = candidates.front();
                changed.insert(distant->page);
                changed.insert(detail->page);
                distant->page = detail->page;
                detail->lod = distant;
            }
        }
        // SA LinkLods indexes only the current IPL. Rebuild all local indices
        // after eliminating exact copies or moving a previously unlinked LOD.
        std::map<size_t, std::vector<tRow*>> output;
        for (auto& [key, rows] : pages)
            for (auto& row : rows)
                if (!row.copy)
                {
                    auto& dest = output[row.page];
                    row.index = int(dest.size());
                    dest.push_back(&row);
                }
        std::map<size_t, std::string> result;
        for (auto key : changed)
        {
            if (output[key].size() >= 4096)
                return {};
            std::ostringstream text;
            text << "inst\n";
            for (auto* row : output[key])
            {
                auto* lod = row->lod;
                if (lod && lod->copy)
                    lod = lod->copy;
                Require(!lod || lod->page == key, "Cross-page Stories LOD");
                text << row->prefix << ", " << (lod ? lod->index : -1) << '\n';
            }
            result.emplace(key, text.str() + "end\n");
        }
        return result;
    }

} // namespace stories::install
