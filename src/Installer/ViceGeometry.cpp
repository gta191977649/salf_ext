#include "Installer/ViceGeometry.h"
#include "Installer/TextureConverter.h"
#include "Installer/StoryNames.h"
#include <format>
#include <regex>

namespace stories::install::vice
{
    using leeds::tBounds;
    using leeds::tMesh;
    namespace
    {
        std::string Signature(View data, int length)
        {
            u8 hash[20];
            BCRYPT_ALG_HANDLE algorithm = nullptr;
            BCRYPT_HASH_HANDLE handle = nullptr;
            auto rc = BCryptOpenAlgorithmProvider(&algorithm, BCRYPT_SHA1_ALGORITHM, nullptr, 0);
            if (!rc)
                rc = BCryptCreateHash(algorithm, &handle, nullptr, 0, nullptr, 0, 0);
            if (!rc)
                rc = BCryptHashData(handle, const_cast<u8*>(data.data()), data.size(), 0);
            if (!rc)
                rc = BCryptFinishHash(handle, hash, sizeof hash, 0);
            if (handle)
                BCryptDestroyHash(handle);
            if (algorithm)
                BCryptCloseAlgorithmProvider(algorithm, 0);
            Require(!rc, "Cannot hash VCS mesh");
            constexpr char hex[] = "0123456789abcdef";
            std::string result;
            for (int i = 0; i < length; ++i)
                result.push_back(hex[(hash[i / 2] >> (i % 2 ? 0 : 4)) & 15]);
            return result;
        }

        void SetFloat(Bytes& target, u32 at, double x)
        {
            const float v = float(x);
            Require(Size(at) + 4 <= target.size() && std::isfinite(v), "Invalid VCS world bound");
            memcpy(target.data() + at, &v, 4);
        }
        void SetVector(Bytes& target, u32 at, const Point& p)
        {
            for (int j = 0; j < 3; ++j)
                SetFloat(target, at + 4 * j, p[j]);
        }

        void FitCollision(Bytes& col, const std::string& name, tBounds bounds, const std::vector<Bytes>& effects,
                          int pivot)
        {
            auto& [lo, hi, center, radius] = bounds;
            auto expand = [&](const Point& point, double reach)
            {
                for (int i = 0; i < 3; ++i)
                {
                    lo[i] = std::min(lo[i], point[i] - reach);
                    hi[i] = std::max(hi[i], point[i] + reach);
                }
                radius = std::max(radius, Distance(center, point) + reach);
            };
            if (col.empty())
            {
                col = AsBytes("COL3");
                Number(col, 112);
                col.resize(120);
            }
            else
            {
                auto shift = [&](u32 p)
                {
                    if (pivot)
                        SetFloat(col, p + 4, Float(col, p + 4) - pivot / 128.);
                };
                for (u32 at : {32, 44, 56})
                    shift(at);
                for (int i = 0; i < 3; ++i)
                {
                    lo[i] = std::min(lo[i], Float(col, 32 + i * 4));
                    hi[i] = std::max(hi[i], Float(col, 44 + i * 4));
                }
                const auto old = Vector(col, 56);
                const auto r = Float(col, 68), dist = Distance(old, center);
                if (dist + radius <= r)
                {
                    center = old;
                    radius = r;
                }
                else if (dist + r > radius)
                {
                    const double combined = (dist + radius + r) / 2;
                    for (int i = 0; i < 3; ++i)
                        center[i] += (old[i] - center[i]) * ((combined - radius) / dist);
                    radius = combined;
                }
                // World contacts have no day/night nibble on PS2. SA needs both for dynamic-object lighting.
                for (u32 i = 0; i < HalfWord(col, 72); ++i)
                {
                    const auto at = 4 + Word(col, 84) + 20 * i;
                    shift(at);
                    expand(Vector(col, at), Float(col, at + 12));
                    col[at + 19] = 0x6f;
                }
                for (u32 i = 0; i < HalfWord(col, 74); ++i)
                {
                    const auto at = 4 + Word(col, 88) + 28 * i;
                    shift(at);
                    shift(at + 12);
                    const auto a = Vector(col, at), b = Vector(col, at + 12);
                    Point corner;
                    for (int j = 0; j < 3; ++j)
                    {
                        lo[j] = std::min(lo[j], a[j]);
                        hi[j] = std::max(hi[j], b[j]);
                        corner[j] = std::abs(a[j] - center[j]) >= std::abs(b[j] - center[j]) ? a[j] : b[j];
                    }
                    expand(corner, 0);
                    col[at + 27] = 0x6f;
                }
                const auto faces = Word(col, 100) + 4;
                for (auto p = Word(col, 96) + 4; p + 6 <= faces; p += 6)
                {
                    const int y = int16_t(HalfWord(col, p + 2)) - pivot;
                    Require(y >= INT16_MIN && y <= INT16_MAX, "VCS signal pivot exceeds COL grid");
                    col[p + 2] = u8(y);
                    col[p + 3] = u8(y >> 8);
                    expand({int16_t(HalfWord(col, p)) / 128., y / 128., int16_t(HalfWord(col, p + 4)) / 128.}, 0);
                }
                for (u32 i = 0; i < HalfWord(col, 76); ++i)
                    col[faces + 8 * i + 7] = 0x6f;
            }
            Require(name.size() < 22, "VCS collision name too long");
            memset(col.data() + 8, 0, 22);
            memcpy(col.data() + 8, name.data(), name.size());
            radius = float(std::max(.01, radius + .002));
            for (int i = 0; i < 3; ++i)
            {
                center[i] = float(center[i]);
                lo[i] = float(lo[i]);
                hi[i] = float(hi[i]);
            }
            const auto original = radius;
            for (const auto& fx : effects)
                if (!Word(fx, 12))
                    expand(Vector(fx, 0), std::max({Float(fx, 28), Float(fx, 32), Float(fx, 36)}));
            SetVector(col, 32, lo);
            SetVector(col, 44, hi);
            SetVector(col, 56, center);
            SetFloat(col, 68, radius + (radius > original ? .002 : 0));
        }

        struct tLights
        {
            int pivot = 0;
            bool signal = false;
            std::vector<Bytes> effects;
        };

        tLights Lights(const CViceData& game, int model)
        {
            const auto data = game.data;
            const auto ptr = game.Model(model);
            const int index = int16_t(HalfWord(data, ptr + 24)), count = data[ptr + 17];
            tLights result;
            if (index < 0 || index + count > int(Word(data, 84)))
                return result;
            const auto at = Word(data, 88) + 64 * index;
            // SLUS-21590 0x313480 orders lamps by effect index. SA chooses a head by local Y sign.
            constexpr const char* colours[] = {"YGRYGR", "RYG", "RRYYGG", "RYGRYG"};
            constexpr int front[] = {0x1c, 0, 0x15, 7};
            const char* signal = nullptr;
            for (int j = 0; j < 4; ++j)
                if (HalfWord(data, Word(data, 92) + 2 + 2 * j) == model)
                {
                    signal = colours[j];
                    result.signal = true;
                    Require(count == int(strlen(signal)), "Invalid VCS traffic light");
                    if (front[j])
                    {
                        double left = -1e6, right = 1e6;
                        for (int i = 0; i < count; ++i)
                        {
                            const auto y = Float(data, at + 64 * i + 4);
                            if (front[j] & (1 << i))
                                left = std::max(left, y);
                            else
                                right = std::min(right, y);
                        }
                        result.pivot = int(std::nearbyint((left + right) * 64));
                        Require(left < result.pivot / 128. && right > result.pivot / 128.,
                                "Invalid signal separation");
                    }
                }
            for (int i = 0; i < count; ++i)
            {
                const auto p = at + i * 64;
                if (data[p + 20] != 0)
                    continue;
                Bytes fx(96);
                auto point = Vector(data, p);
                point[1] -= result.pivot / 128.;
                SetVector(fx, 0, point);
                fx[16] = 76;
                if (signal)
                {
                    const char c = signal[i];
                    fx[20] = c == 'G' ? 0 : 255;
                    fx[21] = c == 'G' ? 255 : c == 'Y' ? 128 : 0;
                    fx[23] = 255;
                }
                else
                    memcpy(fx.data() + 20, data.data() + p + 16, 4);
                memcpy(fx.data() + 24, data.data() + p + 24, 16);
                constexpr u8 modes[] = {0, 0, 1, 1, 5, 5, 4, 4, 3, 3, 1, 1, 7};
                const auto mode = data[p + 40];
                fx[40] = mode < std::size(modes) ? modes[mode] : 0;
                fx[41] = bool(data[p + 41]);
                fx[42] = data[p + 42];
                fx[43] = data[p + 43];
                fx[44] = (data[p + 44] & 31) | ((mode & 1) && mode < 12 ? 0x40 : 0x60);
                for (unsigned j = 0; j < 2; ++j)
                {
                    const auto tex = Word(data, p + 48 + 4 * j);
                    auto name = tex ? NameAt(data, tex + 16, 24) : "";
                    if (name == "null")
                        name.clear();
                    if (j == 0 && name.empty())
                    {
                        name = "coronastar";
                        if (!Float(data, p + 32))
                            fx[44] |= 8;
                    }
                    memcpy(fx.data() + 45 + j * 24, name.data(), name.size());
                }
                fx[93] = 100;
                result.effects.push_back(std::move(fx));
            }
            return result;
        }

        // Each airport conveyor is a detached strip with two pairs of landing edges.
        void Escalators(const tMesh& mesh, bool up, std::vector<Bytes>& effects)
        {
            std::map<unsigned, std::map<Point, std::set<Point>>> graphs;
            for (auto& f : mesh.faces)
            {
                const Point points[] = {mesh.vertices[f.a].pos, mesh.vertices[f.b].pos, mesh.vertices[f.c].pos};
                for (auto& p : points)
                    graphs[f.material][p].insert(points, points + 3);
            }
            std::vector<std::array<Point, 4>> lanes;
            for (auto& [_, graph] : graphs)
                while (!graph.empty())
                {
                    std::set<Point> pending{graph.begin()->first};
                    std::vector<Point> points;
                    while (!pending.empty())
                    {
                        auto p = pending.extract(pending.begin()).value();
                        auto node = graph.extract(p);
                        if (node.empty())
                            continue;
                        points.push_back(p);
                        for (auto& next : node.mapped())
                            if (graph.contains(next))
                                pending.insert(next);
                    }
                    if (points.size() != 8)
                        continue;
                    std::sort(points.begin(), points.end(), [](auto& a, auto& b) { return a[2] < b[2]; });
                    double rise = points[7][2] - points[0][2];
                    if (rise <= 5.5 || rise >= 6.5 || points[3][2] - points[0][2] > .1 ||
                        points[7][2] - points[4][2] > .1)
                        continue;
                    Point dir{};
                    for (int j = 0; j < 2; ++j)
                        for (int i = 0; i < 4; ++i)
                            dir[j] += points[i + 4][j] - points[i][j];
                    auto depth = [&](auto& p) { return p[0] * dir[0] + p[1] * dir[1]; };
                    for (int j : {0, 4})
                        std::sort(points.begin() + j, points.begin() + j + 4,
                                  [&](auto& a, auto& b) { return depth(a) < depth(b); });
                    std::array<Point, 4> centers;
                    bool valid = true;
                    for (int j = 0; j < 4; ++j)
                    {
                        auto& a = points[2 * j];
                        auto& b = points[2 * j + 1];
                        double width = Distance(a, b);
                        valid &= width > 1.30 && width < 1.42;
                        for (int k = 0; k < 3; ++k)
                            centers[j][k] = (a[k] + b[k]) * .5;
                        centers[j][2] += .09;
                    }
                    if (valid)
                        lanes.push_back(centers);
                }
            Require(lanes.size() == 3, "Invalid VCS airport escalators");
            std::sort(lanes.begin(), lanes.end());
            for (auto& lane : lanes)
            {
                auto& fx = effects.emplace_back(60);
                SetVector(fx, 0, lane[0]);
                fx[12] = 10;
                fx[16] = 40;
                for (int i = 1; i < 4; ++i)
                    SetVector(fx, 8 + 12 * i, lane[i]);
                fx[56] = up;
            }
        }

        unsigned Flags(unsigned raw, const std::string& name, bool last)
        {
            unsigned result = 0x200000 | (last ? 4 : 0);
            constexpr std::pair<int, int> bits[] = {{4, 1},       {0x40, 4},     {0x80, 8},     {0x400, 64},
                                                    {0x800, 128}, {0x2000, 512}, {0x4000, 1024}};
            for (auto [bit, sa] : bits)
                if (raw & bit)
                    result |= sa;
            if (!(raw & 0x6010))
            {
                static const std::regex palm("veg_pal(m|wee)[a-z0-9]*|[a-z]+_offpalm"),
                    tree("veg_tree[a-z0-9]*|[a-z]+_tree[0-9]+_[0-9]+");
                if (std::regex_match(name, palm))
                    result |= 0x4000;
                else if (std::regex_match(name, tree))
                    result |= 0x2000;
            }
            return result;
        }
    } // namespace

    CViceGeometry::CViceGeometry(const CViceData& game) : m_Game(game) {}

    CViceGeometry::tMaterial CViceGeometry::Texture(View data, u32 raster, bool level, bool* translucent)
    {
        auto source = leeds::Raster(data, raster + 8);
        if (translucent)
            for (size_t p = 3; p < source.levels[0].size(); p += 4)
                if (source.levels[0][p] < 255)
                {
                    *translucent = true;
                    break;
                }
        Bytes pixels;
        for (unsigned i = 0; i < source.levels.size(); ++i)
        {
            if (level)
                Append(pixels, AsBytes(std::format("({}, {})", std::max(1u, source.width >> i),
                                                   std::max(1u, source.height >> i))));
            Append(pixels, source.levels[i]);
        }
        const auto name = "t" + Signature(pixels, 16);
        if (!m_Textures.contains(name))
            m_Textures.emplace(name, leeds::Texture(name, source));
        return {name, source.levels.size() > 1 ? 6 : 2};
    }

    std::vector<CViceGeometry::tStrip> CViceGeometry::Strips(CViceLevel& level, int land, int geometry)
    {
        auto [data, at] = level.Resource(geometry);
        const u32 count = HalfWord(data, at), head = HalfWord(data, at + 2);
        Require(count && count <= 2048 && head >= 24 * count, "Invalid VCS world geometry");
        u32 packet = at + 4 + head;
        std::vector<tStrip> strips;
        for (u32 i = 0; i < count; ++i)
        {
            const auto rec = at + 4 + 24 * i, size = Word(data, rec) >> 1;
            Require(Size(packet) + size <= data.size(), "Short VCS world mesh");
            auto verts = leeds::Mesh(data.subspan(packet, size), leeds::Half(HalfWord(data, rec + 6)),
                                     leeds::Half(HalfWord(data, rec + 8)));
            strips.push_back({std::move(verts), {"", 2}, HalfWord(data, rec + 4)});
            packet += size;
        }
        // Resource views alias the current sector. Resolve texture references after
        // the last geometry packet is decoded, before changing sectors.
        for (auto& strip : strips)
        {
            auto [it, fresh] = m_Rasters.try_emplace({land, strip.raster}, tMaterial{"", 2});
            if (fresh)
            {
                auto [bytes, addr] = level.Resource(strip.raster);
                if (addr)
                    it->second = Texture(bytes, addr, true);
            }
            strip.material = it->second;
        }
        return strips;
    }

    const CViceGeometry::tProp& CViceGeometry::Prop(int model, bool shared)
    {
        auto [item, fresh] = m_Props.try_emplace({model, shared});
        auto& prop = item->second;
        if (!fresh)
            return prop;
        const auto data = m_Game.Stream(model);
        if (data.size() < 4 || NameAt(data, 0, 4) != "ldm")
            return prop;
        const auto atomic = Word(data, 32);
        Require(HalfWord(data, 30) && atomic < data.size() && data[atomic] == 1, "Invalid VCS prop");
        const auto geom = Word(data, atomic + 20), materials = Word(data, geom + 12), meta = geom + 32;
        const auto flags = Word(data, meta + 20), count = Word(data, meta + 16) >> 20;
        const auto scale = Vector(data, meta + 40), center = Vector(data, meta + 52);
        Require(count && count <= 2048 && !(flags & 16), "Unsupported VCS prop clump");
        for (u32 i = 0; i < count; ++i)
        {
            const auto strip = meta + 64 + 48 * i, packet = meta + 64 + 48 * count + Word(data, strip + 28);
            const auto mat = HalfWord(data, strip + 34);
            Require(mat < Word(data, geom + 16), "Invalid prop material");
            const auto p = Word(data, materials + 4 * mat), tex = Word(data, p),
                       length = (Word(data, packet) & 65535) * 16;
            Require(tex < data.size(), "Invalid VCS prop texture pointer");
            const std::string name = tex ? Lower(NameAt(data, tex, std::min<size_t>(32, data.size() - tex))) : "";
            if (!name.empty())
                prop.missing.insert(name);
            Require(Size(packet) + 16 + length <= data.size(), "Truncated VCS prop");
            std::array<u8, 4> tint = std::bit_cast<std::array<u8, 4>>(Word(data, p + 4));
            auto vertices = leeds::Mesh(View(data).subspan(packet + 16, length), Float(data, strip + 16),
                                        Float(data, strip + 20), flags & 8, flags & 2, tint);
            for (auto& vertex : vertices)
                for (int j = 0; j < 3; ++j)
                    vertex.pos[j] = vertex.pos[j] * scale[j] + center[j];
            prop.strips.push_back({std::move(vertices), {name, 2}});
        }
        const auto game = m_Game.data;
        std::map<std::string, tMaterial> names;
        auto read = [&](View bank, u32 offset)
        {
            const auto root = offset + 8;
            std::set<u32> seen;
            for (auto link = Word(bank, root); link != root && !prop.missing.empty(); link = Word(bank, link))
            {
                Require(link >= 8 && Size(link) + 72 <= bank.size() && seen.insert(link).second,
                        "Invalid prop dictionary");
                const auto name = Lower(NameAt(bank, link + 8, 32));
                if (prop.missing.erase(name))
                    names[name] = Texture(bank, Word(bank, link - 8), false, &prop.translucent);
            }
        };
        for (int slot : {int(int16_t(HalfWord(game, m_Game.Model(model) + 30))), 317})
            if (slot >= 0 && !prop.missing.empty())
            {
                const auto bank = m_Game.Stream(Word(game, Word(game, 124) + 8) + slot);
                if (!bank.empty() && NameAt(bank, 0, 4) == "xet")
                    read(bank, 32);
            }
        if (shared && !prop.missing.empty())
            read(game, Word(game, Word(game, Word(game, 96)) + 56));
        for (auto& strip : prop.strips)
        {
            auto it = names.find(strip.material.first);
            strip.material = it == names.end() ? tMaterial{"", 2} : it->second;
        }
        return prop;
    }

    tPlacement CViceGeometry::Place(tKey key, Hours hours, double distance) const
    {
        const auto data = m_Game.data;
        const auto p = m_Game.Model(key.model);
        const int oid = key.tier == eTier::High ? int16_t(HalfWord(data, p + 26)) : -1;
        // Map ObjectData classes to the closest stock SA impact response and
        // breakable plugin requirements, retaining the original inertia below.
        static const std::map<int, int> roots{
            {6, 990},   {7, 1297},  {8, 1290},  {9, 1226},  {10, 1315}, {11, 1315}, {12, 1232}, {13, 1231},
            {15, 1235}, {16, 1300}, {17, 1291}, {18, 1211}, {25, 1227}, {28, 1233}, {30, 1280}, {31, 1297},
            {32, 1220}, {33, 1221}, {34, 1230}, {35, 996},  {36, 1293}, {73, 1251}, {79, 1289}, {80, 1288},
            {81, 1287}, {82, 1286}, {83, 1285}, {84, 1294}, {86, 1270}};
        int root = roots.contains(oid) ? roots.at(oid) : 0;
        int damage = oid;
        if (key.tier == eTier::High && (key.model == 448 || key.model == 530))
        {
            damage = key.model == 448 ? 7 : 8;
            root = damage == 7 ? 1223 : 1290;
        }
        auto linked = m_Game.models.find(Word(data, p + 60));
        const int related = linked == m_Game.models.end() ? -1 : linked->second;
        const bool fragments = (damage >= 7 && damage <= 13) || damage == 30 || damage == 31 ||
                               (damage >= 79 && damage <= 84) || damage == 86;
        return {key, -1, {}, {}, {}, hours, distance, related, oid, root, -1, -1, fragments};
    }

    tVisual CViceGeometry::Stream(tKey key, const Matrix& matrix, bool script)
    {
        return Make(key, {{tPart{0, 4, matrix}}, 0, false}, nullptr, nullptr, script);
    }

    tVisual CViceGeometry::Make(tKey key, const tGroup& group, CViceLevel* level, const Point* spawn, bool script)
    {
        const auto& first = group.parts.front();
        const auto data = m_Game.data;
        const auto p = m_Game.Model(key.model);
        const auto raw = HalfWord(data, p + 58);
        const auto& primary = first.matrix;
        auto position = [](const Matrix& m) { return Point{m[12], m[13], m[14]}; };
        const Matrix* transform = &primary;
        if (level)
            if (auto it = m_Game.entities.find(key.entity);
                it != m_Game.entities.end() && (it->second.model == key.model || group.swapped) &&
                Distance(position(primary), position(it->second.matrix)) < 250)
                transform = &it->second.matrix;
        const auto frame = leeds::LocalRotation(*transform);
        Require(frame.valid, "Skewed VCS model frame");
        auto origin = position(*transform);
        auto lights = key.tier == eTier::High ? Lights(m_Game, key.model) : tLights{};
        bool last = false;
        tMesh mesh;
        std::map<leeds::tVertex, u32> indices;
        auto add = [&](const Matrix& matrix, const tStrip& strip)
        {
            auto it = std::find(mesh.materials.begin(), mesh.materials.end(), strip.material);
            const auto mat = u32(it - mesh.materials.begin());
            if (it == mesh.materials.end())
                mesh.materials.push_back(strip.material);
            u32 a = 0, b = 0, n = 0;
            for (auto v : strip.vertices)
            {
                if (lights.signal && !level)
                    v.pos[1] -= lights.pivot / 128.;
                else
                {
                    auto world = Apply(matrix, v.pos);
                    for (int j = 0; j < 3; ++j)
                        world[j] -= origin[j];
                    for (int j = 0; j < 3; ++j)
                    {
                        const auto& axis = frame.axes[j];
                        v.pos[j] = 0.;
                        for (int k = 0; k < 3; ++k)
                            v.pos[j] += axis[k] * world[k];
                    }
                }
                for (auto& x : v.pos)
                    x = leeds::Round(x, 5);
                auto [entry, added] = indices.try_emplace(v, mesh.vertices.size());
                if (added)
                    mesh.vertices.push_back(v);
                const auto c = entry->second;
                if (n >= 2 && a != b && a != c && b != c)
                    mesh.faces.push_back({a, n & 1 ? c : b, n & 1 ? b : c, mat});
                ++n;
                a = b;
                b = c;
            }
        };
        auto col =
            (key.tier == eTier::High || key.tier == eTier::Underwater) ? m_Game.Collision(key.model) : Bytes{};
        bool collisionOnly = false;
        tBounds bounds;
        if (level)
        {
            for (const auto& part : group.parts)
            {
                last |= part.pass == 6 || part.pass == 7;
                for (auto& strip : Strips(*level, group.land, part.geometry))
                    add(part.matrix, strip);
            }
        }
        else
        {
            const auto& prop = Prop(key.model, key.entity < 0);
            Require(!script || prop.missing.empty(), "Missing script object textures");
            last = key.entity < 0 && prop.translucent;
            for (auto& strip : prop.strips)
                add(primary, strip);
            if (script && prop.strips.empty())
            {
                const auto ptr = Word(data, p + 20);
                Require(ptr && !col.empty() && !Word(data, p + 40) && m_Game.Stream(key.model).empty(),
                        "Missing VCS script mesh");
                bounds = {Vector(data, ptr + 16), Vector(data, ptr + 32), Vector(data, ptr),
                          Float(data, ptr + 12)};
                mesh.vertices.resize(3, leeds::tVertex{bounds.center});
                mesh.faces.push_back({0, 1, 2, 0});
                mesh.materials.emplace_back("", 2);
                collisionOnly = true;
                lights = {};
            }
        }
        if (mesh.faces.empty())
            return {};
        Require(data[p + 16] == 1 || data[p + 16] == 3, "Unexpected VCS map atomic");
        if (!collisionOnly)
            bounds = mesh.Bounds();
        if (key.tier == eTier::High && (key.model == 1262 || key.model == 1267))
            Escalators(mesh, key.model == 1262, lights.effects);
        auto hours = first.hours;
        if (hours.first < 0 && data[p + 16] == 3)
            hours = {int(Word(data, p + 64)), int(Word(data, p + 68))};
        Require(hours.first < 0 || (hours.first <= 24 && hours.second >= 0 && hours.second <= 24),
                "Invalid VCS time model");
        double distance = 0;
        for (int i = 0; i < std::min(3, int(data[p + 56])); ++i)
        {
            const auto value = Float(data, p + 44 + 4 * i);
            if (value > distance && value < 10000)
                distance = value;
        }
        if (!distance)
            distance = key.tier == eTier::SuperLod ? 1200 : key.tier == eTier::Lod ? 500 : 200;
        distance = leeds::Round(distance, 2);
        if (collisionOnly)
        {
            Require(distance > 0 && distance <= 1 && bounds.radius > 0, "Invalid VCS collision-only model");
            distance = 4;
        }
        tVisual result{};
        auto& row = result.placement;
        row = Place(key, hours, distance);
        auto& name = row.name;
        const auto preferred = (spawn ? "bx" : script ? "vco" : "vcw") + std::to_string(key.model);
        if (script)
            name = preferred;
        else
        {
            auto hash = "p" + Signature(mesh.Dff("ps2_vcs", bounds, lights.effects, row.fragments), 14);
            if (spawn)
                name = m_Base.Claim(hash, preferred);
            else if (m_Owners.try_emplace(hash, preferred).first->second == preferred)
                name = m_City.Claim(hash, preferred);
            else
            {
                result.variant = true;
                name = m_City.Claim(hash + ":" + preferred, "vca" + preferred.substr(3));
            }
        }
        for (auto& [texture, filter] : mesh.materials)
        {
            if (texture.empty())
                continue;
            if (level && !(raw & 128))
            {
                auto target = "vcsw_" + texture;
                if (!m_Textures.contains(target))
                {
                    auto& native = m_Textures[target] = m_Textures.at(texture);
                    Require(native.size() >= 64, "Short VCS texture");
                    memset(native.data() + 32, 0, 32);
                    memcpy(native.data() + 32, target.data(), target.size());
                }
                texture = target;
            }
            result.textures.required.emplace_back(texture, &m_Textures.at(texture));
        }
        result.dff = mesh.Dff(name, bounds, lights.effects, row.fragments);
        result.contacts = !col.empty();
        FitCollision(col, name, bounds, lights.effects, lights.pivot);
        result.col = std::move(col);
        for (int i = 0; i < 3; ++i)
        {
            if (lights.signal)
                origin[i] += frame.axes[1][i] * lights.pivot / 128.;
            row.pos[i] = leeds::Round(origin[i], 6);
        }
        auto angles = frame.degrees;
        for (auto& a : angles)
            a = leeds::Round(a, 6);
        row.rotation = leeds::Quaternion(angles);
        if (spawn)
        {
            for (int i = 0; i < 2; ++i)
            {
                double low = origin[i], high = origin[i];
                for (int j = 0; j < 3; ++j)
                {
                    const auto x = frame.axes[j][i] * bounds.low[j], y = frame.axes[j][i] * bounds.high[j];
                    low += std::min(x, y);
                    high += std::max(x, y);
                }
                result.spawnDistance =
                    std::hypot(result.spawnDistance, std::max({0., low - (*spawn)[i], (*spawn)[i] - high}));
            }
        }
        const unsigned flags = Flags(raw, Lower(CStoryNames::Vice(Word(data, p + 8))), last);
        if (!spawn && !script && key.tier == eTier::High && (raw & 16))
            row.key.tier = eTier::Lod;
        const double draw = spawn                                   ? std::clamp(distance, 60., 300.)
                            : script || row.key.tier != eTier::High ? distance
                                                                    : std::min(299., distance);
        result.model = {key.model, -1, name, "generic", distance, draw, flags, hours};
        return result;
    }
} // namespace stories::install::vice
