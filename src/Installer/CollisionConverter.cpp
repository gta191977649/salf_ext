#include "Installer/CollisionConverter.h"
#include "Installer/TextureConverter.h"

namespace stories::install
{
    // SLUS-21590 CColModel uses padded vectors and byte offsets into the compressed vertex array.
    // GTA SA COL3 uses packed floats and offsets relative to the size field (FileLoader.cpp).
    Bytes ConvertCollision(View data, u32 offset, std::string_view model)
    {
        Require(offset && offset <= data.size() && data.size() - offset >= 96 && !model.empty() &&
                    model.size() < 22,
                "invalid collision model " + std::string(model));
        const auto boxes = Word(data, offset + 48) & 65535, triangles = Word(data, offset + 48) >> 16,
                   spheres = Word(data, offset + 52) & 65535;
        Require(boxes || spheres || triangles, "empty collision model");
        auto array = [&](unsigned field, unsigned count, unsigned stride)
        {
            auto p = Word(data, offset + field);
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
} // namespace stories::install
