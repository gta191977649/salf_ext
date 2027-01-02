#include "Installer/LibertyCollision.h"
#include "Installer/RwSection.h"
#include "Installer/TextureConverter.h"

namespace stories::install::liberty
{
    namespace
    {
        double Real(View v, u32 p)
        {
            return std::bit_cast<float>(Word(v, p));
        }
        Point VectorAt(View v, u32 p)
        {
            return {Real(v, p), Real(v, p + 4), Real(v, p + 8)};
        }
        double Distance(const Point& a, const Point& b)
        {
            return std::hypot(a[0] - b[0], a[1] - b[1], a[2] - b[2]);
        }
    } // namespace

    Point Local(const Point& point, const Matrix& m, const Point& center)
    {
        Point result;
        for (unsigned i = 0; i < 3; ++i)
            result[i] = point[0] * m[i] + point[1] * m[i + 4] + point[2] * m[i + 8] + m[i + 12] - center[i];
        return result;
    }

    leeds::tBounds ModelBounds(View model)
    {
        std::vector<Point> points;
        for (auto entry : tRwSection::Read(tRwSection::Find(tRwSection::Find(model, 16), 26)))
        {
            if (entry.type != 15)
                continue;
            auto geo = tRwSection::Find(entry.body, 1);
            auto flags = Word(geo, 0), uv = (flags >> 16) & 255;
            if (!uv)
                uv = flags & 128 ? 2 : bool(flags & 4);
            const Size offset = 16 + Size(Word(geo, 8)) * ((flags & 8 ? 4 : 0) + 8 * uv) + 8ull * Word(geo, 4);
            Require(Word(geo, 12) && offset + 16 <= geo.size(), "Missing LCS render bounds");
            auto center = VectorAt(geo, offset);
            auto radius = Real(geo, offset + 12);
            Require(radius >= 0 && std::isfinite(radius), "Invalid LCS render sphere");
            for (auto i : {-1, 1})
                for (auto j : {-1, 1})
                    for (auto k : {-1, 1})
                        points.push_back({center[0] + i * radius, center[1] + j * radius, center[2] + k * radius});
        }
        return leeds::Bounds(points);
    }

    leeds::tBounds CollisionBounds(View data)
    {
        return {VectorAt(data, 32), VectorAt(data, 44), VectorAt(data, 56), Real(data, 68)};
    }

    Bytes RenameCollision(View col, const std::string& name)
    {
        Require(col.size() >= 120 && name.size() < 22, "Invalid LCS collision");
        Bytes bytes(col.begin(), col.end());
        memset(bytes.data() + 8, 0, 22);
        memcpy(bytes.data() + 8, name.data(), name.size());
        return bytes;
    }

    u32 CLibertyCollision::Index(const Vertex& vertex)
    {
        auto [it, added] = m_Indices.emplace(vertex, m_Vertices.size());
        if (added)
            m_Vertices.push_back(vertex);
        return it->second;
    }

    void CLibertyCollision::Triangle(const Vertex& a, const Vertex& b, const Vertex& c, u8 surface)
    {
        // SA normalizes zero-area faces to +X, creating phantom contacts.
        const int64_t x = b[0] - a[0], y = b[1] - a[1], z = b[2] - a[2], u = c[0] - a[0], v = c[1] - a[1],
                      w = c[2] - a[2];
        if (y * w == z * v && z * u == x * w && x * v == y * u)
            return;
        m_Faces.push_back({Index(a), Index(b), Index(c), surface});
    }

    void CLibertyCollision::Add(View data, const Matrix& matrix, const Point& center)
    {
        const u32 spheres = Word(data, 72) & 65535, boxes = Word(data, 72) >> 16,
                  triangles = Word(data, 76) & 65535;
        auto vertex = [&](const Point& point)
        {
            const auto pos = Local(point, matrix, center);
            Vertex xyz;
            for (unsigned k = 0; k < 3; ++k)
            {
                auto v = std::nearbyint(pos[k] * 128);
                Require(v >= -32768 && v < 32768, "LCS collision outside quantized cell");
                xyz[k] = int16_t(v);
            }
            return xyz;
        };
        for (u32 i = 0; i < spheres; ++i)
        {
            auto p = 4 + Word(data, 84) + 20 * i;
            const auto material = Word(data, p + 16);
            m_Spheres.push_back(
                {Local(VectorAt(data, p), matrix, center), Real(data, p + 12), u8(material), u8(material >> 8)});
        }
        for (u32 i = 0; i < boxes; ++i)
        {
            const auto p = 4 + Word(data, 88) + 28 * i;
            const auto surface = u8(Word(data, p + 24));
            Vertex corners[8];
            for (int mask = 0; mask < 8; ++mask)
            {
                Point point;
                for (int j = 0; j < 3; ++j)
                    point[j] = Real(data, p + 4 * j + 12 * ((mask >> j) & 1));
                corners[mask] = vertex(point);
            }
            constexpr int sides[][4] = {{0, 2, 3, 1}, {4, 5, 7, 6}, {0, 1, 5, 4},
                                        {2, 6, 7, 3}, {0, 4, 6, 2}, {1, 3, 7, 5}};
            for (auto [a, b, c, d] : sides)
            {
                Triangle(corners[a], corners[b], corners[c], surface);
                Triangle(corners[a], corners[c], corners[d], surface);
            }
        }
        const auto points = 4 + Word(data, 96);
        auto read = [&](u32 index)
        {
            const auto p = points + 6 * index;
            const auto xy = Word(data, p), yz = Word(data, p + 2);
            return vertex({int16_t(xy) / 128., int16_t(xy >> 16) / 128., int16_t(yz >> 16) / 128.});
        };
        for (u32 i = 0; i < triangles; ++i)
        {
            const auto p = 4 + Word(data, 100) + 8 * i;
            auto ab = Word(data, p), cs = Word(data, p + 4);
            Triangle(read(ab & 65535), read(ab >> 16), read(cs & 65535), u8(cs >> 16));
        }
    }

    std::vector<CLibertyCollision> CLibertyCollision::Parts() const
    {
        // SA ProcessColModels has fixed buffers for sphere transforms and face candidates.
        std::vector<CLibertyCollision> parts(
            std::max((m_Spheres.size() + 127) / 128, (m_Faces.size() + 599) / 600));
        for (size_t i = 0; i < m_Spheres.size(); ++i)
            parts[i / 128].m_Spheres.push_back(m_Spheres[i]);
        for (size_t i = 0; i < m_Faces.size(); ++i)
        {
            auto& f = m_Faces[i];
            parts[i / 600].Triangle(m_Vertices[f.a], m_Vertices[f.b], m_Vertices[f.c], f.material);
        }
        return parts;
    }

    leeds::tBounds CLibertyCollision::Bounds() const
    {
        std::vector<Point> points;
        for (auto p : m_Vertices)
            points.push_back({p[0] / 128., p[1] / 128., p[2] / 128.});
        for (const auto& s : m_Spheres)
            for (auto sign : {-1, 1})
            {
                auto p = s.center;
                for (auto& v : p)
                    v += sign * s.radius;
                points.push_back(p);
            }
        return leeds::Bounds(points);
    }

    Bytes CLibertyCollision::Encode(const std::string& name, leeds::tBounds bounds, bool fit) const
    {
        Require(name.size() < 22 && m_Spheres.size() <= 128 && m_Faces.size() <= 600,
                "Invalid LCS collision cell");
        auto out = AsBytes("COL3");
        out.resize(8);
        Append(out, AsBytes(name));
        out.resize(72);
        Number(out, m_Spheres.size(), 2);
        Number(out, 0, 2);
        Number(out, m_Faces.size());
        Number(out, m_Faces.empty() && m_Spheres.empty() ? 0 : 2);
        out.resize(120);
        auto mark = [&](u32 p, u32 n) { memcpy(out.data() + p, &n, 4); };
        if (!m_Spheres.empty())
            mark(84, 116);
        for (auto& sphere : m_Spheres)
        {
            for (auto v : sphere.center)
                Number(out, std::bit_cast<u32>(float(v)));
            Number(out, std::bit_cast<u32>(float(sphere.radius)));
            Number(out, sphere.material | (sphere.piece << 8) | 0x6f000000);
        }
        if (!m_Faces.empty())
        {
            mark(96, out.size() - 4);
            for (auto& point : m_Vertices)
                for (auto v : point)
                    Number(out, v, 2);
            out.resize((out.size() + 3) & ~3u);
            mark(100, out.size() - 4);
            for (auto f : m_Faces)
            {
                for (auto v : {f.a, f.b, f.c})
                    Number(out, v, 2);
                Number(out, f.material | 0x6f00, 2);
            }
        }
        mark(4, out.size() - 8);
        auto& [low, high, center, radius] = bounds;
        if (fit)
        {
            // Include the serialized float32 sphere and all quantized primitives.
            Point rounded;
            for (int j = 0; j < 3; ++j)
                rounded[j] = float(center[j]);
            const double separation = Distance(center, rounded), old = float(radius);
            if (separation + radius <= old)
            {
                center = rounded;
                radius = old;
            }
            else if (separation + old > radius)
            {
                auto combined = (separation + radius + old) / 2;
                auto ratio = (combined - radius) / separation;
                for (unsigned j = 0; j < 3; ++j)
                    center[j] += (rounded[j] - center[j]) * ratio;
                radius = combined;
            }
            for (u32 i = 0; i < m_Spheres.size(); ++i)
            {
                auto p = VectorAt(out, 120 + i * 20);
                auto r = m_Spheres[i].radius;
                for (int k = 0; k < 3; ++k)
                {
                    low[k] = std::min(low[k], p[k] - r);
                    high[k] = std::max(high[k], p[k] + r);
                }
                radius = std::max(radius, Distance(center, p) + r);
            }
            for (auto p : m_Vertices)
                radius = std::max(radius, Distance(center, {p[0] / 128., p[1] / 128., p[2] / 128.}));
            radius = std::max(.01, radius + .002);
        }
        u32 at = 32;
        for (auto point : {low, high, center})
            for (auto v : point)
            {
                mark(at, std::bit_cast<u32>(float(v)));
                at += 4;
            }
        mark(68, std::bit_cast<u32>(float(radius)));
        return out;
    }
} // namespace stories::install::liberty
