#include "Installer/LeedsMesh.h"
#include "Installer/BlockTexture.h"
#include "Installer/TextureConverter.h"
#include <charconv>
#include <numbers>

namespace stories::install::leeds
{
    double Round(double value, int digits)
    {
        char text[80];
        const auto end = std::to_chars(text, text + sizeof text, value, std::chars_format::fixed, digits);
        Require(end.ec == std::errc{} && std::from_chars(text, end.ptr, value).ec == std::errc{},
                "Invalid geometry value");
        return value;
    }

    double Half(uint16_t h)
    {
        const int exponent = (h >> 10) & 31;
        Require(exponent != 31, "Invalid PS2 UV scale");
        const auto f = std::ldexp(double((h & 1023) + (exponent ? 1024 : 0)), exponent ? exponent - 25 : -24);
        return h & 32768 ? -f : f;
    }

    tRotation LocalRotation(const Matrix& matrix)
    {
        tRotation result{};
        auto dot = [](const Point& a, const Point& b)
        {
            double sum = 0, error = 0;
            for (unsigned i = 0; i < 3; ++i)
            {
                const auto v = a[i] * b[i], t = sum + v;
                error += std::abs(sum) >= std::abs(v) ? (sum - t) + v : (v - t) + sum;
                sum = t;
            }
            return sum + error;
        };
        for (unsigned i = 0; i < 3; ++i)
        {
            auto& axis = result.axes[i];
            std::copy_n(matrix.begin() + 4 * i, 3, axis.begin());
            const auto length = std::sqrt(dot(axis, axis));
            if (length < 1e-8)
                return {};
            for (auto& v : axis)
                v /= length;
        }
        auto& [a, b, c] = result.axes;
        if (std::abs(dot(a, b)) > .01 || std::abs(dot(b, c)) > .01 || std::abs(dot(c, a)) > .01)
            return {};
        if (dot(c, {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]}) < 0)
            for (auto& v : c)
                v = -v;
        const double h = std::sqrt(b[0] * b[0] + b[1] * b[1]);
        constexpr auto deg = 180 / std::numbers::pi;
        if (h < 1e-6)
            result.degrees = {b[2] > 0 ? 90. : -90., 0., std::atan2(a[1], a[0]) * deg};
        else
            result.degrees = {std::atan2(b[2], h) * deg, std::atan2(-a[2], c[2]) * deg,
                              std::atan2(-b[0], b[1]) * deg};
        result.valid = true;
        return result;
    }

    std::array<double, 4> Quaternion(const Point& degrees)
    {
        // Z-X-Y source rotation. SA conjugates the vector part on IPL load.
        constexpr auto rad = std::numbers::pi / 360;
        const auto x = degrees[0] * rad, y = degrees[1] * rad, z = degrees[2] * rad;
        const auto cx = std::cos(x), cy = std::cos(y), cz = std::cos(z);
        const auto sx = std::sin(x), sy = std::sin(y), sz = std::sin(z);
        return {cz * -sx * cy + sz * cx * sy, -cz * cx * sy - sz * sx * cy, -cz * sx * sy - sz * cx * cy,
                cz * cx * cy - sz * sx * sy};
    }

    namespace
    {
        uint16_t Short(View data, u32 p)
        {
            Require(p <= data.size() && data.size() - p >= 2, "Short PS2 vertex");
            return data[p] | (data[p + 1] << 8);
        }

        std::array<u8, 4> Colour(u32 value, const std::array<u8, 4>& tint)
        {
            auto result = tint;
            for (unsigned i = 0; i < 3; ++i)
                result[i] = ((value >> (5 * i)) & 31) * tint[i] / 31;
            if (!(value & 32768))
                result[3] = 0;
            return result;
        }
    } // namespace

    std::vector<tVertex> Mesh(View vif, double u, double v, bool prelit, bool normals, std::array<u8, 4> tint)
    {
        std::vector<tVertex> result;
        for (u32 at = 0; at < vif.size();)
        {
            const auto command = Word(vif, at);
            if (!command)
            {
                at += 4;
                continue;
            }
            Require(command == 0x6c018000, "Unexpected PS2 building packet");
            const auto count = Word(vif, at + 16) & 0x7fff;
            auto unpack = [&](u32 opcode, u32 stride)
            {
                auto cmd = Word(vif, at), n = (cmd >> 16) & 255;
                if (!n)
                    n = 256;
                const auto begin = at + 4;
                at = begin + ((n * stride + 3) & ~3u);
                Require((cmd & 0xff004000) == opcode && n >= count && at <= vif.size(), "Invalid PS2 VIF unpack");
                return begin;
            };
            at += 48;
            const auto pos = unpack(0x79000000, 6);
            at += 28;
            const auto uv = unpack(0x76004000, 2);
            const auto color = prelit ? unpack(0x6f000000, 2) : 0;
            if (normals)
                unpack(0x6a000000, 3);
            Require(Word(vif, at) == 0x14000006, "Missing PS2 MSCAL");
            at += 4;
            // Subsequent packets repeat the preceding strip's last two vertices.
            for (u32 i = result.empty() ? 0 : 2; i < count; ++i)
            {
                tVertex vertex;
                for (unsigned k = 0; k < 3; ++k)
                    vertex.pos[k] = int16_t(Short(vif, pos + 6 * i + 2 * k)) / 32767.;
                vertex.uv = {vif[uv + 2 * i] * u / 128, vif[uv + 2 * i + 1] * v / 128};
                vertex.rgba = prelit ? Colour(Short(vif, color + 2 * i), tint) : tint;
                result.push_back(vertex);
            }
        }
        return result;
    }

    tRaster Raster(View source, u32 pointer, int64_t base)
    {
        auto start = base + Word(source, pointer);
        const auto flags = Word(source, pointer + 4), depth = (flags >> 12) & 63, n = (flags >> 20) & 15;
        Require(start >= 0 && (flags & 63) <= 11 && ((flags >> 6) & 63) <= 11 && n && n <= 12 &&
                    (depth == 4 || depth == 8 || depth == 16 || depth == 32),
                "Invalid PS2 world raster");
        const auto width = 1u << (flags & 63), height = 1u << ((flags >> 6) & 63);
        std::vector<View> parts;
        for (u32 i = 0; i < n; ++i)
        {
            const auto size = (std::max(1u, width >> i) * std::max(1u, height >> i) * depth + 7) / 8;
            Require(start + size <= source.size(), "Truncated PS2 world raster");
            parts.push_back(source.subspan(start, size));
            start += size;
        }
        const auto paletteSize = depth <= 8 ? 4u << depth : 0;
        Require(start + paletteSize <= source.size(), "Short PS2 palette");
        const auto palette = source.subspan(start, paletteSize);
        tRaster raster{width, height};
        for (u32 i = 0; i < n; ++i)
        {
            const auto w = std::max(1u, width >> i), h = std::max(1u, height >> i);
            const auto raw = parts[i];
            const bool swizzled = (flags >> 24) & (1u << i);
            if (depth <= 8)
            {
                raster.levels.push_back(CBlockTexture::PaletteLevel(raw, palette, w, h, depth, swizzled));
                continue;
            }
            auto& rgba = raster.levels.emplace_back(w * h * 4);
            if (depth == 16)
            {
                for (u32 p = 0; p < w * h; ++p)
                {
                    auto color = Colour(Short(raw, p * 2), {255, 255, 255, 255});
                    memcpy(rgba.data() + 4 * p, color.data(), 4);
                }
                continue;
            }
            if (swizzled)
            {
                u32 p = 0;
                for (u32 y = 0; y < h; y += 8)
                    for (u32 x = 0; x < w; x += 4)
                        for (u32 row = y; row < std::min(h, y + 8); ++row)
                        {
                            const auto count = std::min(4u, w - x) * 4;
                            memcpy(rgba.data() + (row * w + x) * 4, raw.data() + p, count);
                            p += count;
                        }
            }
            else
                memcpy(rgba.data(), raw.data(), rgba.size());
            for (size_t j = 3; j < rgba.size(); j += 4)
                rgba[j] = std::min(255, rgba[j] * 255 / 128);
        }
        return raster;
    }

    Bytes Texture(const std::string& name, const tRaster& raster, bool completeMips)
    {
        std::vector<View> levels(raster.levels.begin(), raster.levels.end());
        std::vector<Bytes> extra;
        if (completeMips && levels.size() > 1)
        {
            auto w = std::max(1u, raster.width >> (levels.size() - 1)),
                 h = std::max(1u, raster.height >> (levels.size() - 1));
            // Match the two-pass BOX reduction used for the D3D9 mip tail.
            // Premultiply alpha once per level so hidden RGB cannot bleed through.
            while (w > 1 || h > 1)
            {
                const auto src = levels.back();
                const auto nw = std::max(1u, w / 2), nh = std::max(1u, h / 2);
                auto& pixels = extra.emplace_back(nw * nh * 4);
                for (u32 y = 0; y < nh; ++y)
                    for (u32 x = 0; x < nw; ++x)
                    {
                        auto dest = pixels.data() + 4 * (y * nw + x);
                        for (int k = 3; k >= 0; --k)
                        {
                            auto sample = [&](u32 i, u32 j)
                            {
                                const auto p = 4 * (std::min(h - 1, 2 * y + j) * w + std::min(w - 1, 2 * x + i));
                                return k == 3 ? int(src[p + 3]) : (src[p + k] * src[p + 3] + 127) / 255;
                            };
                            auto row = [&](u32 j) { return (sample(0, j) + sample(1, j) + 1) / 2; };
                            auto value = (row(0) + row(1) + 1) / 2;
                            dest[k] = k == 3 || !dest[3] ? value : std::min(255, value * 255 / dest[3]);
                        }
                    }
                levels.push_back(pixels);
                w = nw;
                h = nh;
            }
        }
        return CBlockTexture::EncodeLevels(name, raster.width, raster.height, levels);
    }

    tBounds Bounds(std::span<const Point> points)
    {
        Require(!points.empty(), "Missing world bounds");
        tBounds bounds{points.front(), points.front()};
        for (const auto& p : points)
            for (unsigned i = 0; i < 3; ++i)
            {
                bounds.low[i] = std::min(bounds.low[i], p[i]);
                bounds.high[i] = std::max(bounds.high[i], p[i]);
            }
        auto& c = bounds.center;
        for (unsigned i = 0; i < 3; ++i)
            c[i] = (bounds.low[i] + bounds.high[i]) * .5;
        for (const auto& p : points)
            bounds.radius = std::max(bounds.radius, std::hypot(p[0] - c[0], p[1] - c[1], p[2] - c[2]));
        return bounds;
    }

    tBounds tMesh::Bounds() const
    {
        std::vector<Point> points;
        points.reserve(vertices.size());
        for (const auto& v : vertices)
            points.push_back(v.pos);
        return leeds::Bounds(points);
    }

    namespace
    {
        Bytes Words(std::initializer_list<u32> values)
        {
            Bytes bytes(values.size() * 4);
            memcpy(bytes.data(), values.begin(), bytes.size());
            return bytes;
        }

        Bytes Material(const std::string& name, int filter)
        {
            constexpr u32 one = 0x3f800000;
            Bytes body = Chunk(1, Words({0, ~0u, 0, u32(!name.empty()), one, 0, one}));
            if (!name.empty())
            {
                auto texture = Chunk(1, Words({0x1100u | u32(filter)}));
                auto text = AsBytes(name);
                text.resize((text.size() + 4) & ~3u);
                Append(texture, Chunk(2, text));
                Append(texture, Chunk(2, Bytes(4)));
                Append(texture, Chunk(3, {}));
                Append(body, Chunk(6, texture));
            }
            Append(body, Chunk(3, {}));
            return Chunk(7, body);
        }
    } // namespace

    Bytes tMesh::Dff(const std::string& name, const tBounds& bounds, const std::vector<Bytes>& effects,
                     bool fragments) const
    {
        const bool visible = !faces.empty();
        Require(visible == !vertices.empty() && vertices.size() <= 65535 && materials.size() <= 65535,
                "Invalid SA mesh");
        auto geo = Words({visible ? 0x1004eu : 2u, faces.size(), vertices.size(), 1});
        geo.reserve(40 + 24 * vertices.size() + 8 * faces.size());
        for (const auto& v : vertices)
            Append(geo, v.rgba);
        auto real = [&](double f) { Number(geo, std::bit_cast<u32>(float(f))); };
        for (const auto& v : vertices)
            for (auto x : v.uv)
                real(x);
        std::map<u32, Bytes> groups;
        for (const auto& [a, b, c, m] : faces)
        {
            Require(a < vertices.size() && b < vertices.size() && c < vertices.size() && m < materials.size(),
                    "Bad world face");
            for (auto j : {b, a, m, c})
                Number(geo, j, 2);
            auto& group = groups[m];
            for (auto j : {a, b, c})
                Number(group, j);
        }
        for (auto x : bounds.center)
            real(x);
        real(bounds.radius);
        Number(geo, visible);
        Number(geo, 0);
        for (const auto& v : vertices)
            for (auto x : v.pos)
                real(x);
        auto data = Words({materials.size()});
        data.resize(data.size() + materials.size() * 4, 255);
        auto list = Chunk(1, data);
        for (const auto& [texture, filter] : materials)
            Append(list, Material(texture, filter));
        auto bin = Words({0, groups.size(), faces.size() * 3});
        for (const auto& [index, indices] : groups)
        {
            Number(bin, indices.size() / 4);
            Number(bin, index);
            Append(bin, indices);
        }
        auto extension = Chunk(0x50e, bin);
        if (!effects.empty())
        {
            auto bytes = Words({effects.size()});
            for (const auto& effect : effects)
                Append(bytes, effect);
            Append(extension, Chunk(0x253f2f8, bytes));
        }
        constexpr u32 one = 0x3f800000;
        if (fragments)
        {
            Require(faces.size() <= 65535, "Too many breakable faces");
            auto fragment =
                Words({1, 1, vertices.size(), 0, 0, 0, faces.size(), 0, 0, materials.size(), 0, 0, 0, 0});
            Append(fragment, View(geo).last(vertices.size() * 12));
            Append(fragment, View(geo).subspan(16 + 4 * vertices.size(), 8 * vertices.size()));
            Append(fragment, View(geo).subspan(16, vertices.size() * 4));
            for (const auto& face : faces)
                for (auto i : {face.a, face.b, face.c})
                    Number(fragment, i, 2);
            for (const auto& face : faces)
                Number(fragment, face.material, 2);
            for (const auto& [texture, filter] : materials)
            {
                Require(texture.size() < 32, "Long breakable texture");
                const auto end = fragment.size() + 32;
                Append(fragment, AsBytes(texture));
                fragment.resize(end);
            }
            fragment.resize(fragment.size() + 32 * materials.size());
            for (u32 i = 0; i < materials.size() * 3; ++i)
                Number(fragment, one);
            Append(extension, Chunk(0x253f2fd, fragment));
        }
        auto geometry = Chunk(1, geo);
        Append(geometry, Chunk(8, list));
        Append(geometry, Chunk(3, extension));
        auto frame = Chunk(1, Words({1, one, 0, 0, 0, one, 0, 0, 0, one, 0, 0, 0, ~0u, 0}));
        Append(frame, Chunk(3, Chunk(0x253f2fe, AsBytes(name))));
        auto geometries = Chunk(1, Words({1}));
        Append(geometries, Chunk(15, geometry));
        auto atomic = Chunk(1, Words({0, 0, visible ? 5u : 1u, 0}));
        Append(atomic, Chunk(3, {}));
        auto clump = Chunk(1, Words({1, 0, 0}));
        Append(clump, Chunk(14, frame));
        Append(clump, Chunk(26, geometries));
        Append(clump, Chunk(20, atomic));
        Append(clump, Chunk(3, {}));
        return Chunk(16, clump);
    }

    CNameRegistry::CNameRegistry(size_t limit) : m_Limit(limit) {}
    std::string CNameRegistry::Claim(const std::string& key, std::string preferred)
    {
        if (auto it = m_Keys.find(key); it != m_Keys.end())
            return it->second;
        for (auto& c : preferred)
        {
            const auto v = static_cast<unsigned char>(c);
            if (!std::isalnum(v) && c != '-')
                c = '_';
            else
                c = char(std::tolower(v));
        }
        auto candidate = preferred;
        if (m_Names.contains(candidate) || (m_Limit && candidate.size() > m_Limit))
        {
            const auto hash = Hash256(AsBytes(key));
            for (unsigned width = 5; width <= 12; ++width)
            {
                candidate = preferred.substr(0, m_Limit ? m_Limit - width - 1 : std::string::npos) + "_" +
                            hash.substr(0, width);
                if (!m_Names.contains(candidate))
                    break;
            }
        }
        Require(m_Names.insert(candidate).second, "Duplicate stream name");
        m_Keys.emplace(key, candidate);
        return candidate;
    }

    std::map<std::string, Bytes> PackTextures(std::map<std::string, std::vector<tTextureGroup>>& groups)
    {
        std::map<std::string, Bytes> assets;
        CNameRegistry filenames(19);
        for (auto& [source, entries] : groups)
        {
            std::set<std::string> used;
            std::vector<const Bytes*> textures;
            u32 first = 0, batch = 0, bytes = 40;
            auto flush = [&](u32 end)
            {
                auto name = filenames.Claim(source + ":" + std::to_string(batch++), source);
                auto body = Chunk(1, Words({0x20000u | textures.size()}));
                for (auto texture : textures)
                    Append(body, *texture);
                Append(body, Chunk(3, {}));
                assets.emplace(name + ".txd", Chunk(22, body));
                while (first < end)
                    entries[first++].name = name;
                textures.clear();
                used.clear();
                bytes = 40;
            };
            for (u32 i = 0; i < entries.size(); ++i)
            {
                u32 extra = 0;
                std::set<std::string> added;
                for (const auto& [key, native] : entries[i].required)
                    if (!used.contains(key) && added.insert(key).second)
                        extra += native->size();
                if (i > first && bytes + extra > 512 * 1024)
                    flush(i);
                for (const auto& [key, native] : entries[i].required)
                    if (used.insert(key).second)
                    {
                        textures.push_back(native);
                        bytes += native->size();
                    }
            }
            flush(entries.size());
        }
        return assets;
    }
} // namespace stories::install::leeds
