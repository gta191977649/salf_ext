#include "Installer/CollisionConverter.h"
#include "Installer/TextureConverter.h"

namespace stories::install
{
    // SLUS-21590 CColModel uses padded vectors and byte offsets into the compressed vertex array.
    // GTA SA COL3 uses packed floats and offsets relative to the size field (FileLoader.cpp).
    Bytes ConvertCollision(View data, u32 offset, std::string_view model, bool lcs)
    {
        Require(offset && offset <= data.size() && data.size() - offset >= 96 && !model.empty() &&
                    model.size() < 22,
                "invalid collision model " + std::string(model));
        const auto a = Word(data, offset + 48) & 65535, b = Word(data, offset + 48) >> 16,
                   c = Word(data, offset + 52) & 65535;
        const auto boxes = lcs ? b : a, triangles = lcs ? c : b, spheres = lcs ? a : c;
        Require(boxes || spheres || triangles, "empty collision model");
        auto array = [&](unsigned field, unsigned count, unsigned stride)
        {
            auto p = Word(data, offset + field + (lcs ? 4 : 0));
            if (!count)
                return View{};
            Require(p && p <= data.size() && count <= (data.size() - p) / stride, "invalid collision array");
            return data.subspan(p, count * stride);
        };
        const auto sphereData = array(56, spheres, 32), boxData = array(64, boxes, 48),
                   faces = array(76, triangles, 8);
        Bytes out = AsBytes("COL3");
        out.resize(8);
        out.insert(out.end(), model.begin(), model.end());
        out.resize(32);
        auto addFloats = [&](View bytes, u32 pos, unsigned count)
        {
            for (unsigned i = 0; i < count; ++i)
            {
                const auto bits = Word(bytes, pos + 4 * i);
                Require(std::isfinite(std::bit_cast<float>(bits)), "non-finite collision bounds");
                Number(out, bits);
            }
        };
        addFloats(data, offset + 16, 3);
        addFloats(data, offset + 32, 3);
        addFloats(data, offset, 4);
        Number(out, spheres, 2);
        Number(out, boxes, 2);
        Number(out, triangles, 2);
        Number(out, 0, 2);
        Number(out, 2);
        out.resize(120);
        auto mark = [&](unsigned at, u32 value) { memcpy(out.data() + at, &value, sizeof(value)); };
        if (spheres)
            mark(84, out.size() - 4);
        for (u32 i = 0; i < spheres; ++i)
        {
            addFloats(sphereData, i * 32, 4);
            Number(out, Word(sphereData, i * 32 + 16) & 65535);
        }
        if (boxes)
            mark(88, out.size() - 4);
        for (u32 i = 0; i < boxes; ++i)
        {
            addFloats(boxData, i * 48, 3);
            addFloats(boxData, i * 48 + 16, 3);
            Number(out, Word(boxData, i * 48 + 32) & 65535);
        }
        if (triangles)
        {
            Bytes converted;
            unsigned count = 0;
            for (u32 i = 0; i < triangles; ++i)
            {
                for (unsigned j = 0; j < 3; ++j)
                {
                    const unsigned index = Word(faces, i * 8 + 2 * j) & 65535;
                    Require(index % 6 == 0, "unaligned PS2 collision vertex");
                    count = std::max(count, index / 6 + 1);
                    Number(converted, index / 6, 2);
                }
                Number(converted, faces[i * 8 + 6], 2);
            }
            mark(96, out.size() - 4);
            Append(out, array(72, count, 6));
            out.resize((out.size() + 3) & ~size_t(3));
            mark(100, out.size() - 4);
            Append(out, converted);
        }
        mark(4, out.size() - 8);
        return out;
    }

    namespace
    {
        // Source surface IDs in vehicle CColModel records are shared by both Stories titles.
        u8 VehicleSurface(u8 material)
        {
            switch (material)
            {
            case 0:
                return 0;
            case 5:
                return 4; // pavement
            case 6:
                return 63; // car
            case 7:
                return 45; // glass
            case 8:
                return 66; // transparent cloth
            case 17:
                return 62; // pedestrian
            default:
                throw std::runtime_error("Unknown Stories vehicle surface " + std::to_string(material));
            }
        }

        // The legacy map decoder emits approximate SA IDs. Remap only outputs with
        // an unambiguous source. In particular, wet mud invokes SA's sand physics.
        u8 WorldSurface(u8 material)
        {
            switch (material)
            {
            case 24:
                return 6; // gravel
            case 26:
                return 25; // dry mud
            case 89:
                return 4; // pavement
            case 35:
                return 18; // steep cliff
            case 44:
                return 70; // wood bench
            case 12:
                return 34; // concrete beach
            case 30:
                return 33; // sand beach
            default:
                return material;
            }
        }

        void MapSurfaces(Bytes& data, u8 (*convert)(u8))
        {
            size_t pos = 0;
            while (data.size() - pos >= 8 && Word(data, pos))
            {
                const auto size = Word(data, pos + 4);
                Require(NameAt(data, pos, 4) == "COL3" && size >= 112 && size <= data.size() - pos - 8,
                        "Invalid Stories COL3 record");
                const auto block = View(data).subspan(pos, size + 8);
                auto map = [&](unsigned count, unsigned field, unsigned stride, unsigned material)
                {
                    if (!count)
                        return;
                    const auto start = Word(block, field);
                    Require(start >= 116 && start <= size + 4 && count <= (size + 4 - start) / stride,
                            "Invalid Stories collision span");
                    for (unsigned i = 0; i < count; ++i)
                    {
                        auto& value = data[pos + 4 + start + i * stride + material];
                        value = convert(value);
                    }
                };
                map(Word(block, 72) & 65535, 84, 20, 16);
                map(Word(block, 72) >> 16, 88, 28, 24);
                map(Word(block, 76) & 65535, 100, 8, 6);
                pos += size + 8;
            }
            Require(pos && std::all_of(data.begin() + pos, data.end(), [](u8 b) { return b == 0; }),
                    "Invalid Stories collision padding");
        }
    } // namespace

    Bytes ConvertStoriesWorldCollision(View data, u32 offset, const std::string& model, bool lcs)
    {
        Require(offset >= 32 && offset <= data.size() && data.size() - offset >= 96,
                "Invalid Stories world collision");
        if (!Word(data, offset + 48) && !(Word(data, offset + 52) & 65535))
            return {};
        auto result = ConvertCollision(data, offset, model, lcs);
        // Preserve the intermediate material IDs of the signed-off world bank.
        // ConvertWorldSurfaces applies the final SA adjustments during publication.
        MapSurfaces(result,
                    [](u8 value) -> u8
                    {
                        constexpr u8 materials[]{0,  1,  9,  24, 26, 89, 51, 45, 52, 50, 51, 51,
                                                 52, 53, 52, 56, 55, 67, 33, 39, 42, 44, 43, 58,
                                                 58, 41, 35, 58, 51, 0,  61, 0,  54, 30, 12};
                        if (value == 0xab || value == 0xff)
                            return 0;
                        Require(value < std::size(materials), "Unknown Stories world material");
                        return materials[value];
                    });
        return result;
    }

    void ConvertWorldSurfaces(Bytes& records)
    {
        MapSurfaces(records, WorldSurface);
    }

    void ConvertVehicleCollisions(CISOReader& disc, bool lcs, const fs::path& work)
    {
        const auto data = disc.GameData();
        const auto dir = work / "vehicle-cols";
        Require(fs::create_directory(dir), "Cannot stage vehicle collisions");
        const u32 first = lcs ? 130 : 170, last = lcs ? 216 : 280;
        auto model = [&](u32 id) { return Word(data, Word(data, 60) + 4 * id); };
        for (u32 id = first; id <= last; ++id)
        {
            const auto p = model(id);
            auto address = Word(data, p + 20);
            // The LCS cinematic helicopter has no collision. The mesh decoder
            // fits boxes to its solid components when assembling that clump.
            if (!address && lcs && id == 198)
                continue;
            if (!address && !lcs)
            {
                // A shared chassis must match the entire attachment table and wheel ID.
                unsigned matches = 0;
                for (u32 other = first; other <= last; ++other)
                {
                    const auto q = model(other);
                    Require(p && q && p + 626 <= data.size() && q + 626 <= data.size(), "Invalid chassis");
                    if (Word(data, q + 20) && !memcmp(data.data() + p + 84, data.data() + q + 84, 260) &&
                        !memcmp(data.data() + p + 624, data.data() + q + 624, 2))
                    {
                        address = Word(data, q + 20);
                        ++matches;
                    }
                }
                Require(matches == 1, "Ambiguous shared vehicle collision");
            }
            const auto key = (lcs ? "lsv" : "vs") + std::to_string(id);
            auto col = ConvertCollision(data, address, key, lcs);
            MapSurfaces(col, VehicleSurface);
            std::ofstream out(dir / (key + ".col"), std::ios::binary);
            out.write(reinterpret_cast<const char*>(col.data()), col.size());
            out.close();
            Require(bool(out), "Cannot stage vehicle collision " + key);
        }
    }
} // namespace stories::install
