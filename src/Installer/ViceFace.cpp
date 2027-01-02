#include "Installer/ViceFace.h"
#include "Installer/ViceSkin.h"
#include "Installer/RwSection.h"
#include "Installer/TextureConverter.h"
#include "Installer/Installer.h"

namespace stories::install
{
    tMotionKey tViceTrack::Sample(double tick, const tPosition& rest, bool linear) const
    {
        const auto next = std::upper_bound(times.begin(), times.end(), tick);
        const auto i = next == times.begin() ? 0 : size_t(next - times.begin() - 1);
        auto result = motion.keys[i];
        result.tick = int(tick);
        if (!motion.translated)
            result.position = rest;
        if (next != times.end() && tick > times[i])
        {
            const auto& right = motion.keys[i + 1];
            const auto f = (tick - times[i]) / (times[i + 1] - times[i]);
            auto dot = motion::Dot(result.rotation, right.rotation);
            double a = 1 - f, b = f;
            if (!linear && std::abs(dot) < 1)
            {
                const double angle = std::acos(std::abs(dot));
                a = std::sin(a * angle);
                b = std::sin(b * angle);
            }
            if (dot < 0)
                b = -b;
            for (int j = 0; j < 4; ++j)
                result.rotation[j] = a * result.rotation[j] + b * right.rotation[j];
            if (motion.translated)
                for (int j = 0; j < 3; ++j)
                    result.position[j] += f * (right.position[j] - result.position[j]);
        }
        result.rotation = motion::Unit(result.rotation);
        return result;
    }

    namespace
    {
        using Mat = tViceMatrix;
        using Section = tRwSection;
        struct tInfluence
        {
            u32 slot, tag;
            float weight;
            bool face;
        };
        struct tVertex
        {
            tPosition point, normal;
            tInfluence influences[4];
            u32 count = 0;
            bool mixed = false;
        };
        float Real(View data, size_t at)
        {
            return std::bit_cast<float>(Word(data, at));
        }

        void RestoreOffset(tViceTrack& track)
        {
            // Some facial channels encode the first local position with a +10 bias.
            if (!track.motion.translated || track.motion.keys.size() < 2)
                return;
            auto& first = track.motion.keys.front().position;
            const auto& second = track.motion.keys[1].position;
            for (int i = 0; i < 3; ++i)
                if (std::abs(first[i] - 10) >= .25 || std::abs(second[i]) >= .25)
                    return;
            for (double& x : first)
                x -= 10;
        }
        void Pack(int16_t* dst, const tVertex& vertex, const std::vector<Mat>& transforms)
        {
            tPosition delta{}, normal{};
            Mat mix;
            for (u32 k = 0; k < vertex.count; ++k)
            {
                const auto& source = vertex.influences[k];
                auto& m = transforms[source.slot];
                if (!source.face)
                {
                    for (int j = 0; j < 3; ++j)
                        for (int i = 0; i < 3; ++i)
                            mix.r[j][i] += m.r[j][i] * source.weight;
                    continue;
                }
                auto dp = m.Apply(vertex.point), dn = m.Apply(vertex.normal, false);
                for (int i = 0; i < 3; ++i)
                {
                    delta[i] = float(delta[i] + dp[i] * source.weight);
                    normal[i] = float(normal[i] + dn[i] * source.weight);
                }
            }
            // Preserve mixed neck/body weights under the collapsed SA head transform.
            if (vertex.mixed)
            {
                auto inv = mix.Inverse();
                delta = inv.Apply(delta, false);
                normal = inv.Apply(normal, false);
            }
            double square = 0;
            for (int i = 0; i < 3; ++i)
            {
                const auto scaled = std::nearbyint(double(float(delta[i])) * 262144);
                if (!(scaled > -32768 && scaled < 32768))
                    throw std::runtime_error("VCS facial displacement overflow");
                dst[i] = int16_t(scaled);
                normal[i] = vertex.normal[i] + float(normal[i]);
                square += normal[i] * normal[i];
            }
            auto length = std::max(std::sqrt(square), 1e-8);
            for (int i = 0; i < 3; ++i)
                dst[3 + i] = int16_t(std::nearbyint(normal[i] / length * 32767));
        }
    } // namespace

    void CViceFace::Bake(View model, Bytes& mesh, tViceTracks& tracks, const fs::path& file, u32 frames,
                         const std::function<void()>& poll)
    {
        tViceSkeleton skeleton(model);
        const auto geometry = Section::Find(Section::Find(Section::Find(model, 16), 26), 15);
        const auto raw = Section::Find(geometry, 1);
        const auto flags = Word(raw, 0), triangles = Word(raw, 4), vertices = Word(raw, 8);
        Require((flags == 0x10037 || flags == 0x10077) && Word(raw, 12) == 1 && vertices < 65536 &&
                    raw.size() == 40 + 8ull * triangles + 32ull * vertices,
                "Bad facial geometry");
        const auto start = 40 + 8 * (vertices + triangles);
        const auto skin = Section::Find(Section::Find(geometry, 3), 0x116);
        Require(skin.size() >= 4 && skin[0] == skeleton.slots.size() &&
                    4 + skin[1] + vertices * 20 + skin[0] * 64 + 12 == skin.size(),
                "Bad facial skin");
        const auto ids = 4u + skin[1], weights = ids + 4 * vertices, matrices = weights + 16 * vertices;
        std::vector<Mat> inverse(skin[0]), world(skeleton.frames.size()), rel(skeleton.frames.size()),
            transforms(skin[0]);
        std::vector<u32> tags(skin[0]);
        for (auto [tag, slot] : skeleton.slots)
        {
            inverse.at(slot) = Mat::Read(skin, matrices + 64 * slot, 16);
            tags.at(slot) = tag;
        }
        const auto head = skeleton.slots.at(5);
        const auto headBind = inverse.at(head).Inverse();
        const auto headFrame = skeleton.tags.at(5);
        std::set<int> face;
        std::vector<tViceTrack*> channels;
        for (auto& frame : skeleton.frames)
        {
            auto parent = frame.parent < 0 ? -1 : skeleton.frames.at(frame.parent).tag;
            if (parent == 5 || face.contains(parent))
            {
                Require(tracks.contains(frame.tag) && skeleton.slots.contains(frame.tag),
                        "Incomplete VCS face rig");
                face.insert(frame.tag);
                RestoreOffset(tracks.at(frame.tag));
            }
            channels.push_back(tracks.contains(frame.tag) ? &tracks.at(frame.tag) : nullptr);
        }

        std::vector<u32> selected;
        std::vector<tVertex> points;
        std::set<u32> used;
        for (u32 v = 0; v < vertices; ++v)
        {
            tVertex vertex;
            bool active = false;
            for (u32 i = 0; i < 4; ++i)
            {
                auto index = 4 * v + i;
                auto w = Real(skin, weights + 4 * index);
                if (w <= 0)
                    continue;
                auto slot = skin[ids + index];
                if (slot == head)
                    continue;
                auto tag = tags.at(slot);
                bool facial = face.contains(tag);
                vertex.influences[vertex.count++] = {slot, tag, w, facial};
                active |= facial;
                vertex.mixed |= !facial;
            }
            if (!active)
                continue;
            std::sort(vertex.influences, vertex.influences + vertex.count,
                      [](const auto& a, const auto& b) { return a.tag < b.tag; });
            for (u32 k = 0; k < vertex.count; ++k)
                used.insert(vertex.influences[k].slot);
            for (int i = 0; i < 3; ++i)
            {
                vertex.point[i] = Real(raw, start + 12 * v + 4 * i);
                vertex.normal[i] = Real(raw, start + 12 * (vertices + v) + 4 * i);
            }
            selected.push_back(v);
            points.push_back(vertex);
        }
        Require(!selected.empty() && selected.size() <= 4096, "Bad facial vertex count");
        CViceSkin::CollapseFace(mesh, selected);
        Bytes header = AsBytes("FAC1");
        for (u32 i : {vertices, u32(selected.size()), frames, 60u, 262144u})
            Number(header, i);
        for (auto v : selected)
            Number(header, v, 2);
        for (auto v : selected)
            Append(header, raw.subspan(start + 12 * v, 12));
        Safe(file);
        std::ofstream output(file, std::ios::binary);
        output.write(reinterpret_cast<const char*>(header.data()), header.size());
        std::vector<int16_t> packed(points.size() * 6);
        for (u32 tick = 0; tick < frames; ++tick)
        {
            if (!(tick % 256))
                poll();
            for (size_t i = 0; i < skeleton.frames.size(); ++i)
            {
                const auto& frame = skeleton.frames[i];
                auto m = frame.local;
                if (channels[i])
                {
                    auto sample = channels[i]->Sample(tick, m.p);
                    m = Mat::Rotation(sample.rotation);
                    m.p = sample.position;
                }
                world[i] = frame.parent < 0 ? m : world[frame.parent] * m;
                if (face.contains(frame.tag))
                    rel[i] = rel[frame.parent] * m;
            }
            const auto inverseHead = (world[headFrame] * inverse[head]).Inverse();
            for (auto slot : used)
            {
                const auto tag = tags[slot], i = skeleton.tags.at(tag);
                auto& matrix = transforms[slot];
                matrix = (face.contains(tag) ? headBind * rel[i] : inverseHead * world[i]) * inverse[slot];
                for (int a = 0; a < 3; ++a)
                    matrix.r[a][a] -= 1;
            }
            for (size_t i = 0; i < points.size(); ++i)
                Pack(packed.data() + 6 * i, points[i], transforms);
            output.write(reinterpret_cast<const char*>(packed.data()), packed.size() * 2);
        }
        output.close();
        Require(bool(output), "Failed to write VCS facial animation");
    }
} // namespace stories::install
