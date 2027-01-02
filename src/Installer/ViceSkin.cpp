#include "Installer/ViceSkin.h"
#include "Installer/PedSkin.h"
#include "Installer/RwSection.h"
#include "Installer/TextureConverter.h"
#include "Installer/VehicleRig.h"
#include <numeric>

namespace stories::install
{
    namespace
    {
        using Section = tRwSection;
        using Mat = tViceMatrix;
        constexpr u32 HAnim = 0x11e, NodeName = 0x253f2fe;
        float Real(View bytes, size_t p)
        {
            return std::bit_cast<float>(Word(bytes, p));
        }
        void Store(Bytes& data, size_t p, u32 v)
        {
            Require(p <= data.size() && data.size() - p >= 4, "Invalid skin offset");
            memcpy(data.data() + p, &v, 4);
        }
        size_t Matrices(View skin, u32 vertices)
        {
            Require(skin.size() >= 4 && vertices &&
                        4 + skin[1] + 20ull * vertices + skin[0] * 64 + 12 == skin.size(),
                    "Bad VCS skin");
            return 4 + skin[1] + 20 * vertices;
        }
        void Colours(Bytes& model, View info, View palette)
        {
            std::vector<u8> slots, used;
            for (size_t i = 0xb4; i < 0xe4; i += 8)
                if (Word(info, i))
                    slots.push_back(info[i + 4]);
            // SLUS-21590 00329630 uses these tagged materials for the first authored outfit.
            const std::map<u32, u8> markers{{0x3cff00, 0}, {0xaf00ff, 1}, {0xff003c, 2}, {0x3c00ff, 3}};
            for (auto& geo : Section::Read(Section::Find(Section::Find(model, 16), 26)))
                if (geo.type == 15)
                    for (auto& material : Section::Read(Section::Find(geo.body, 8)))
                    {
                        if (material.type != 7)
                            continue;
                        auto base = Section::Find(material.body, 1);
                        auto marker = markers.find(Word(base, 4) & 0xffffff);
                        if (marker == markers.end())
                            continue;
                        const auto slot = marker->second, id = info[0x49 + slot];
                        used.push_back(slot);
                        auto dst = model.data() + (base.data() - model.data()) + 4;
                        if (!info[0x47])
                            memset(dst, 255, 3);
                        else if (id < 0xf0)
                            memcpy(dst, palette.data() + 3 * id, 3);
                        else
                            memcpy(dst, info.data() + 3 * id - 0x237, 3);
                    }
            Require(slots == used, "VCS pedestrian material mismatch");
        }
    } // namespace

    tPosition tViceMatrix::Apply(const tPosition& point, bool translate) const
    {
        tPosition result{};
        for (int i = 0; i < 3; ++i)
            result[i] = (r[i][0] * point[0] + r[i][1] * point[1] + r[i][2] * point[2]) + (translate ? p[i] : 0.);
        return result;
    }
    tViceMatrix tViceMatrix::operator*(const Mat& local) const
    {
        Mat out;
        for (int i = 0; i < 3; ++i)
            for (int j = 0; j < 3; ++j)
                out.r[i][j] = r[i][0] * local.r[0][j] + r[i][1] * local.r[1][j] + r[i][2] * local.r[2][j];
        out.p = Apply(local.p);
        return out;
    }
    tViceMatrix tViceMatrix::Inverse() const
    {
        Mat inv;
        for (int i = 0; i < 3; ++i)
            for (int j = 0; j < 3; ++j)
            {
                auto a = (i + 1) % 3, b = (i + 2) % 3, c = (j + 1) % 3, d = (j + 2) % 3;
                inv.r[j][i] = r[a][c] * r[b][d] - r[a][d] * r[b][c];
            }
        const double det = r[0][0] * inv.r[0][0] + r[0][1] * inv.r[1][0] + r[0][2] * inv.r[2][0];
        if (!(std::abs(det) > 1.e-12))
            throw std::runtime_error("Singular VCS bind matrix");
        for (auto& row : inv.r)
            for (auto& x : row)
                x /= det;
        inv.p = inv.Apply({-p[0], -p[1], -p[2]}, false);
        return inv;
    }
    tViceMatrix tViceMatrix::Read(View data, size_t at, size_t stride)
    {
        Mat m;
        for (int j = 0; j < 3; ++j)
        {
            for (int i = 0; i < 3; ++i)
                m.r[i][j] = Real(data, at + j * stride + 4 * i);
            m.p[j] = Real(data, at + 3 * stride + 4 * j);
        }
        return m;
    }
    void tViceMatrix::Write(Bytes& data, size_t at, size_t stride) const
    {
        for (int j = 0; j < 3; ++j)
        {
            for (int i = 0; i < 3; ++i)
                Store(data, at + j * stride + 4 * i, std::bit_cast<u32>(float(r[i][j])));
            Store(data, at + 3 * stride + 4 * j, std::bit_cast<u32>(float(p[j])));
        }
    }
    tViceMatrix tViceMatrix::Rotation(tRotation q)
    {
        const auto [x, y, z, w] = q;
        return {{{1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w)},
                 {2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w)},
                 {2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y)}}};
    }
    tRotation tViceMatrix::Quaternion() const
    {
        const double tr = r[0][0] + r[1][1] + r[2][2];
        tRotation d{1 + 2 * r[0][0] - tr, 1 + 2 * r[1][1] - tr, 1 + 2 * r[2][2] - tr, 1 + tr};
        int i = std::max_element(d.begin(), d.end()) - d.begin();
        tRotation q{};
        q[i] = std::sqrt(d[i]) / 2;
        auto f = 1 / (4 * q[i]);
        if (i == 3)
            for (int x = 0; x < 3; ++x)
                q[x] = (r[(x + 2) % 3][(x + 1) % 3] - r[(x + 1) % 3][(x + 2) % 3]) * f;
        else
        {
            int j = (i + 1) % 3, k = (i + 2) % 3;
            q[j] = (r[i][j] + r[j][i]) * f;
            q[k] = (r[i][k] + r[k][i]) * f;
            q[3] = (r[k][j] - r[j][k]) * f;
        }
        q = motion::Unit(q);
        for (auto& v : q)
            v = std::nearbyint(v * 1e7) / 1e7;
        return q;
    }

    tViceSkeleton::tViceSkeleton(View model)
    {
        auto parts = Section::Read(Section::Find(Section::Find(model, 16), 14));
        Require(parts.size() > 1 && parts.front().type == 1, "Bad VCS actor frame list");
        auto header = parts.front().body;
        const auto count = Word(header, 0);
        Require(count + 1ull == parts.size() && 4 + 56ull * count == header.size(), "Bad VCS frame count");
        for (u32 i = 0; i < count; ++i)
        {
            const size_t at = 4 + i * 56;
            tFrame frame{-1, int(Word(header, at + 48)), Mat::Read(header, at, 12), {}};
            Require(frame.parent >= -1 && frame.parent < int(i), "Bad actor frame parent");
            for (auto& plug : Section::Read(parts[i + 1].body))
            {
                if (plug.type == NodeName)
                    frame.name = plug.body;
                if (plug.type != HAnim)
                    continue;
                frame.tag = int(Word(plug.body, 4));
                tags[frame.tag] = i;
                const auto n = Word(plug.body, 8);
                if (!n)
                    continue;
                Require(plug.body.size() == 20 + 12ull * n && n <= 255, "Invalid actor palette");
                for (u32 j = 0; j < n; ++j)
                {
                    const auto slot = Word(plug.body, 24 + 12 * j);
                    Require(slot < n && slots.emplace(Word(plug.body, 20 + 12 * j), slot).second,
                            "Bad actor binding");
                }
            }
            frames.push_back(frame);
        }
    }
    int tViceSkeleton::Parent(u32 tag) const
    {
        auto i = frames.at(tags.at(tag)).parent;
        while (i >= 0 && frames.at(i).tag == -1)
            i = frames.at(i).parent;
        return i < 0 ? -1 : frames.at(i).tag;
    }

    Bytes CViceSkin::Pedestrian(Bytes model, View info, View palette, const tRotation& neutral)
    {
        if (!info.empty())
            Colours(model, info, palette);
        model = CPedSkin().Convert(model);
        if (info.empty())
            return model;
        tViceSkeleton skeleton(model);
        Require(skeleton.Parent(8) == 5, "Bad jaw parent");
        // The VCS jaw rests at +90 degrees around local Y. Cancel the local basis
        // change in every inverse bind so weighted lips retain their original pivot.
        Mat basis = Mat::Rotation(motion::Unit({0, 1, 0, 1})).Inverse() * Mat::Rotation(neutral);
        auto clump = Section::Find(model, 16);
        auto frames = Section::Find(Section::Find(clump, 14), 1);
        auto jaw = frames.data() - model.data() + 4 + 56 * skeleton.tags.at(8);
        (Mat::Read(model, jaw, 12) * basis).Write(model, jaw, 12);
        for (const auto& geo : Section::Read(Section::Find(clump, 26)))
        {
            if (geo.type != 15)
                continue;
            auto skin = Section::Find(Section::Find(geo.body, 3), 0x116);
            auto at = skin.data() - model.data() + Matrices(skin, Word(Section::Find(geo.body, 1), 8)) +
                      64 * skeleton.slots.at(8);
            (basis.Inverse() * Mat::Read(model, at, 16)).Write(model, at, 16);
        }
        return model;
    }

    namespace
    {
        Bytes Frame(const Mat& m, int parent)
        {
            Bytes data(56);
            m.Write(data, 0, 12);
            Store(data, 48, u32(parent));
            return data;
        }
        Bytes Single(u32 n)
        {
            Bytes data;
            Number(data, n);
            return data;
        }
        void TransformPoint(Bytes& data, size_t at, const Mat& m, bool translate)
        {
            auto point = m.Apply({Real(data, at), Real(data, at + 4), Real(data, at + 8)}, translate);
            for (int i = 0; i < 3; ++i)
                Store(data, at + 4 * i, std::bit_cast<u32>(float(point[i])));
        }

        Bytes Rigid(View clump, const tViceSkeleton& skeleton)
        {
            std::vector<std::pair<u32, u32>> atoms;
            for (auto& part : Section::Read(clump))
                if (part.type == 20)
                {
                    const auto header = Section::Find(part.body, 1);
                    atoms.emplace_back(Word(header, 0), Word(header, 4));
                }
            Bytes meshes;
            u32 count = 0;
            for (auto& geo : Section::Read(Section::Find(clump, 26)))
            {
                if (geo.type != 15)
                    continue;
                const auto [offset, n] = CVehicleRig::Layout(geo.raw);
                auto raw = Section::Find(geo.body, 1);
                Bytes data(raw.begin(), raw.end());
                Bytes plugins;
                Mat local;
                bool skinned = false;
                for (auto& plug : Section::Read(Section::Find(geo.body, 3)))
                    if (plug.type == 0x116)
                    {
                        local = Mat::Read(plug.body, Matrices(plug.body, n), 16);
                        skinned = true;
                    }
                    else
                        Append(plugins, plug.raw);
                if (!skinned)
                {
                    auto atom =
                        std::find_if(atoms.begin(), atoms.end(), [&](auto a) { return a.second == count; });
                    Require(atom != atoms.end(), "Missing prop frame");
                    for (int i = int(atom->first); i >= 0; i = skeleton.frames.at(i).parent)
                        local = skeleton.frames.at(i).local * local;
                }
                TransformPoint(data, offset - 24, local, true);
                const bool normals = Word(data, offset - 4) != 0;
                Require(offset + 12ull * n * (normals ? 2 : 1) == data.size(), "Bad VCS prop geometry");
                for (u32 i = 0; i < n; ++i)
                {
                    TransformPoint(data, offset + 12 * i, local, true);
                    if (normals)
                        TransformPoint(data, offset + 12 * (n + i), local, false);
                }
                auto body = Chunk(1, data);
                Append(body, Chunk(8, Section::Find(geo.body, 8)));
                Append(body, Chunk(3, plugins));
                Append(meshes, Chunk(15, body));
                ++count;
            }
            auto head = Single(atoms.size());
            head.resize(12);
            auto body = Chunk(1, head);
            auto fr = Single(1);
            Append(fr, Frame({}, -1));
            auto fl = Chunk(1, fr);
            Append(fl, Chunk(3, {}));
            Append(body, Chunk(14, fl));
            auto list = Chunk(1, Single(count));
            Append(list, meshes);
            Append(body, Chunk(26, list));
            for (auto [f, g] : atoms)
            {
                Bytes a;
                for (u32 x : {0u, g, 5u, 0u})
                    Number(a, x);
                auto atom = Chunk(1, a);
                Append(atom, Chunk(3, {}));
                Append(body, Chunk(20, atom));
            }
            Append(body, Chunk(3, {}));
            return Chunk(16, body);
        }

        using Slots = std::map<u32, u32>;
        Slots Map(const tViceSkeleton& src, bool body)
        {
            Slots result;
            if (body)
            {
                for (auto [tag, flags] : CPedSkin::Bones)
                    result[tag] = tag;
                result[44] = 6;
                result[54] = 7;
                result[2001] = 44;
                result[2002] = 54;
            }
            // Animated vehicle components use independent SA branches.
            else if (src.tags.contains(51))
                result = {{0, 0}, {1, 5}, {31, 8}, {2002, 6}, {51, 43}, {2000, 53}, {2001, 24}, {2, 34}};
            else if (src.tags.contains(34))
                result = {{0, 0}, {5, 5}, {31, 34}, {34, 24}, {2000, 43}};
            else
                result = {{0, 0}, {2, 5}, {21, 24}, {31, 34}, {2000, 43}};
            std::erase_if(result, [&](const auto& p) { return !src.tags.contains(p.first); });
            return result;
        }
        struct tWeights
        {
            std::array<u8, 4> ids{};
            std::array<float, 4> values{};
            unsigned count = 0;
        };
        tWeights Weights(View skin, u32 count, u32 v, const Slots& lut)
        {
            const auto p = 4 + skin[1] + v * 4;
            float dense[32]{};
            for (u32 i = 0; i < 4; ++i)
            {
                const auto w = Real(skin, 4 + skin[1] + 4 * count + 16 * v + 4 * i);
                if (w > 0)
                    dense[lut.at(skin[p + i])] += w;
            }
            tWeights out;
            for (u8 i = 0; i < 32; ++i)
            {
                if (dense[i] <= 0)
                    continue;
                auto j = out.count++;
                while (j > 0 && out.values[j - 1] < dense[i])
                {
                    out.ids[j] = out.ids[j - 1];
                    out.values[j] = out.values[j - 1];
                    --j;
                }
                out.values[j] = dense[i];
                out.ids[j] = i;
            }
            Require(out.count && std::abs(std::accumulate(out.values.begin(), out.values.end(), 0.) - 1) < 2e-5,
                    "Bad actor weight");
            return out;
        }

        Bytes Reskin(View skin, u32 count, const Slots& lut, View inverses)
        {
            Matrices(skin, count);
            Bytes ids, weights;
            std::set<u8> used;
            unsigned maxWeights = 0;
            for (u32 i = 0; i < count; ++i)
            {
                const auto w = Weights(skin, count, i, lut);
                used.insert(w.ids.begin(), w.ids.begin() + w.count);
                maxWeights = std::max(maxWeights, w.count);
                Append(ids, w.ids);
                for (auto value : w.values)
                    Number(weights, std::bit_cast<u32>(value));
            }
            Bytes result{32, u8(used.size()), u8(maxWeights), 0};
            result.insert(result.end(), used.begin(), used.end());
            Append(result, ids);
            Append(result, weights);
            Append(result, inverses);
            result.resize(result.size() + 12);
            return result;
        }
    } // namespace

    void CViceSkin::CollapseFace(Bytes& model, const std::vector<u32>& selected)
    {
        tViceSkeleton skeleton(model);
        auto geo = Section::Find(Section::Find(Section::Find(model, 16), 26), 15);
        auto skin = Section::Find(Section::Find(geo, 3), 0x116);
        auto n = Word(Section::Find(geo, 1), 8);
        Matrices(skin, n);
        Slots lut;
        for (auto [tag, i] : skeleton.slots)
            lut[i] = tag == 6 || tag == 7 || tag == 8 ? skeleton.slots.at(5) : i;
        for (auto v : selected)
        {
            Require(v < n, "Invalid face vertex");
            const auto w = Weights(skin, n, v, lut);
            const auto p = skin.data() - model.data() + 4 + skin[1];
            memcpy(model.data() + p + 4 * v, w.ids.data(), 4);
            memcpy(model.data() + p + 4 * n + 16 * v, w.values.data(), 16);
        }
    }

    Bytes CViceSkin::Actor(View model, const tViceSkeleton& donor, const std::set<u32>& active, tViceRig& rig)
    {
        auto clump = Section::Find(model, 16);
        tViceSkeleton src(model);
        rig.ped = std::ranges::any_of(active, [&](u32 tag) { return tag && src.tags.contains(tag); });
        const auto body = src.tags.contains(1) && src.tags.contains(2) && src.tags.contains(3) &&
                          src.tags.contains(4) && src.tags.contains(5) && src.tags.contains(41) &&
                          src.tags.contains(51);
        rig.mapping = Map(src, body);
        if (!rig.ped)
            return Rigid(clump, src);
        auto geometry = Section::Find(clump, 26);
        auto first = Section::Find(geometry, 15);
        auto skin = Section::Find(Section::Find(first, 3), 0x116);
        auto at = Matrices(skin, Word(Section::Find(first, 1), 8));
        Require(skin[0] == src.slots.size(), "Wrong VCS actor palette");
        std::map<u32, Mat> inverse, world;
        for (auto [tag, slot] : src.slots)
            inverse[tag] = Mat::Read(skin, at + slot * 64, 16);
        Slots original, ids;
        for (auto [from, to] : rig.mapping)
            original[to] = from;
        Bytes hierarchy;
        for (u32 a : {256, 0, 32, 0x3000, 36})
            Number(hierarchy, a);
        for (auto [tag, flags] : CPedSkin::Bones)
        {
            const u32 slot = ids.size();
            ids.emplace(tag, slot);
            Number(hierarchy, tag);
            Number(hierarchy, slot);
            Number(hierarchy, flags);
        }
        auto records = Single(34);
        Append(records, Frame({}, -1));
        Append(records, Frame({}, 0));
        Bytes extensions, inverses;
        for (const auto* label : {"scene_root", "cutscene_mesh"})
            Append(extensions, Chunk(3, Chunk(NodeName, AsBytes(label))));
        for (auto [tag, flags] : CPedSkin::Bones)
        {
            auto& ref = donor.frames.at(donor.tags.at(tag));
            auto parent = donor.Parent(tag);
            Mat local;
            if (original.contains(tag))
            {
                const auto source = original.at(tag);
                world[tag] = inverse.at(source).Inverse();
                local = parent < 0 ? world.at(tag) : world.at(parent).Inverse() * world.at(tag);
                const auto p = src.Parent(source);
                auto rest = (inverse.contains(p) ? inverse.at(p) * world.at(tag) : world.at(tag)).p;
                for (auto& v : rest)
                    v = std::nearbyint(v * 1e7) / 1e7;
                rig.local[source] = rest;
            }
            else
            {
                if (body)
                    local = ref.local;
                world[tag] = parent < 0 ? local : world.at(parent) * local;
            }
            rig.bind[tag] = local.Quaternion();
            const auto start = inverses.size();
            inverses.resize(start + 64);
            world.at(tag).Inverse().Write(inverses, start, 16);
            Store(inverses, start + 60, 0x3f800000);
            Append(records, Frame(local, parent < 0 ? 0 : 2 + ids.at(parent)));
            Bytes node;
            if (!tag)
                node = hierarchy;
            else
                for (u32 v : {256u, tag, 0u})
                    Number(node, v);
            auto ext = Chunk(HAnim, node);
            Append(ext, Chunk(NodeName, ref.name));
            Append(extensions, Chunk(3, ext));
        }
        auto frames = Chunk(1, records);
        Append(frames, extensions);
        const Slots detail{{45, 6}, {55, 7}, {38, 8}, {39, 8}, {47, 8},  {48, 8},
                           {28, 8}, {29, 8}, {57, 8}, {58, 8}, {2000, 0}};
        Slots lut;
        for (auto [tag, slot] : src.slots)
        {
            Require(body || rig.mapping.contains(tag), "Unmapped prop node");
            lut[slot] = ids.at(rig.mapping.contains(tag) ? rig.mapping.at(tag)
                               : detail.contains(tag)    ? detail.at(tag)
                                                         : 5);
        }
        Bytes geos;
        for (auto& geo : Section::Read(geometry))
        {
            if (geo.type != 15)
            {
                Append(geos, geo.raw);
                continue;
            }
            Bytes updated;
            auto n = Word(Section::Find(geo.body, 1), 8);
            for (auto& item : Section::Read(geo.body))
            {
                if (item.type != 3)
                {
                    Append(updated, item.raw);
                    continue;
                }
                Bytes plugins;
                for (auto& plug : Section::Read(item.body))
                    if (plug.type == 0x116)
                        Append(plugins, Chunk(0x116, Reskin(plug.body, n, lut, inverses)));
                    else
                        Append(plugins, plug.raw);
                Append(updated, Chunk(3, plugins));
            }
            Append(geos, Chunk(15, updated));
        }
        Bytes out;
        for (auto& part : Section::Read(clump))
        {
            if (part.type == 14)
                Append(out, Chunk(14, frames));
            else if (part.type == 26)
                Append(out, Chunk(26, geos));
            else
            {
                auto start = out.size();
                Append(out, part.raw);
                if (part.type == 20)
                    Store(out, start + 24, 1);
            }
        }
        return Chunk(16, out);
    }

    double CViceSkin::Radius(View model)
    {
        double radius = 0;
        for (auto& geo : Section::Read(Section::Find(Section::Find(model, 16), 26)))
        {
            if (geo.type != 15)
                continue;
            const auto p = CVehicleRig::Layout(geo.raw).first;
            const double x = Real(geo.raw, p), y = Real(geo.raw, p + 4), z = Real(geo.raw, p + 8);
            radius = std::max(radius, std::sqrt(x * x + y * y + z * z) + Real(geo.raw, p + 12));
        }
        Require(radius > 0 && radius < 100, "Invalid office prop bounds");
        return radius;
    }
} // namespace stories::install
